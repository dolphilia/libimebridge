#include <ime/ime_win32.h>

#include <imm.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "Win32 message test failed: %s at line %d\n", #condition, __LINE__); \
        return 1; \
    } \
} while (0)

typedef struct {
    char text[64];
    ime_document_info info;
    unsigned commits;
} document;

static ime_surface *surface;
static LPARAM forwarded_context;
static unsigned forwarded_chars;

static ime_result get_document(void *userdata, ime_document_info *out)
{
    *out = ((document *)userdata)->info;
    return IME_OK;
}

static ime_result get_text(void *userdata, uint64_t revision, ime_range range, char *out)
{
    document *doc = userdata;
    if (doc->info.revision != revision || range.start > range.end || range.end > doc->info.length) {
        return IME_STALE;
    }
    memcpy(out, doc->text + range.start, (size_t)(range.end - range.start));
    return IME_OK;
}

static ime_result apply(void *userdata, const ime_transaction *transaction, uint64_t *out_revision)
{
    document *doc = userdata;
    if (transaction->base_revision != doc->info.revision || transaction->edit_count != 2 ||
        transaction->edits[0].type != IME_EDIT_REPLACE || transaction->edits[1].type != IME_EDIT_SET_SELECTION) {
        return IME_REJECTED;
    }
    const ime_edit *edit = &transaction->edits[0];
    const ime_range range = edit->data.replace.range;
    const ime_string text = edit->data.replace.text;
    size_t length = (size_t)(doc->info.length - range.end + range.start) + text.length;
    if (length >= sizeof(doc->text)) {
        return IME_REJECTED;
    }
    memmove(doc->text + range.start + text.length, doc->text + range.end,
        (size_t)(doc->info.length - range.end) + 1);
    memcpy(doc->text + range.start, text.text, text.length);
    doc->info.length = length;
    doc->info.selection = transaction->edits[1].data.selection;
    *out_revision = ++doc->info.revision;
    ++doc->commits;
    return IME_OK;
}

static ime_result get_rect(void *userdata, ime_range range, ime_range *actual, ime_rect *out)
{
    document *doc = userdata;
    if (range.start != doc->info.selection.cursor || range.end != range.start) {
        return IME_NO_LAYOUT;
    }
    *actual = range;
    *out = (ime_rect){12, 24, 0, 16};
    return IME_OK;
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    LRESULT result;
    if (ime_win32_handle_message(surface, message, wparam, &lparam, &result)) {
        return result;
    }
    if (message == WM_IME_SETCONTEXT) {
        forwarded_context = lparam;
        return 0;
    }
    if (message == WM_CHAR) {
        ++forwarded_chars;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

int main(void)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW window_class = {0};
    window_class.hInstance = instance;
    window_class.lpfnWndProc = window_proc;
    window_class.lpszClassName = L"ImeBridgeMessageTest";
    CHECK(RegisterClassW(&window_class) != 0);
    HWND hwnd = CreateWindowExW(0, window_class.lpszClassName, L"IME test", WS_OVERLAPPED,
        0, 0, 100, 100, NULL, NULL, instance, NULL);
    CHECK(hwnd != NULL);

    ime_runtime *runtime = NULL;
    const ime_config config = {sizeof(config), IME_BACKEND_WIN32_IMM32};
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    CHECK(ime_win32_attach(runtime, hwnd, &surface) == IME_OK);
    ime_surface *duplicate = NULL;
    CHECK(ime_win32_attach(runtime, hwnd, &duplicate) == IME_BUSY && duplicate == NULL);

    document first = {"A\xf0\x9f\x98\x80" "B", {0, 6, {1, 5}}, 0};
    document second = {"C", {0, 1, {1, 1}}, 0};
    ime_client client = {sizeof(client), &first, get_document, get_text, apply, get_rect, NULL, IME_INPUT_TEXT};
    ime_context *one = NULL;
    ime_context *two = NULL;
    CHECK(ime_context_create(surface, &client, &one) == IME_OK);
    client.userdata = &second;
    CHECK(ime_context_create(surface, &client, &two) == IME_OK);
    CHECK(ime_context_focus(one) == IME_OK);
    CHECK(ime_context_get_capabilities(one) ==
        (IME_CAP_PREEDIT | IME_CAP_NATIVE_CANDIDATE_UI | IME_CAP_CANDIDATE_POSITION));
    COMPOSITIONFORM positioning = {0};
    CHECK(SendMessageW(hwnd, WM_IME_REQUEST, IMR_COMPOSITIONWINDOW, (LPARAM)&positioning) == 1);
    CHECK(positioning.dwStyle == CFS_POINT && positioning.ptCurrentPos.x == positioning.rcArea.left &&
        positioning.ptCurrentPos.y == positioning.rcArea.top && positioning.rcArea.right > positioning.rcArea.left &&
        positioning.rcArea.bottom > positioning.rcArea.top);

    SendMessageW(hwnd, WM_CHAR, 0xd83d, 1);
    CHECK(first.commits == 0);
    SendMessageW(hwnd, WM_CHAR, 0xde80, 1);
    CHECK(first.commits == 1 && strcmp(first.text, "A\xf0\x9f\x9a\x80" "B") == 0);
    SendMessageW(hwnd, WM_CHAR, 'x', 3);
    CHECK(first.commits == 2 && strcmp(first.text, "A\xf0\x9f\x9a\x80xxxB") == 0);
    SendMessageW(hwnd, WM_CHAR, '\t', 1);
    CHECK(forwarded_chars == 1 && first.commits == 2);
    SendMessageW(hwnd, WM_CHAR, 0xd83d, 1);
    CHECK(ime_context_focus(two) == IME_OK);
    SendMessageW(hwnd, WM_CHAR, 0xde80, 1);
    CHECK(second.commits == 0 && strcmp(second.text, "C") == 0);

    CHECK(SendMessageW(hwnd, WM_UNICHAR, UNICODE_NOCHAR, 0) == TRUE && second.commits == 0);
    SendMessageW(hwnd, WM_UNICHAR, 0x1f600, 1);
    SendMessageW(hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(hwnd, WM_IME_CHAR, 0x65e5, 1);
    SendMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
    CHECK(second.commits == 2 && strcmp(second.text, "C\xf0\x9f\x98\x80\xe6\x97\xa5") == 0);
    CHECK(forwarded_chars == 1);

    SendMessageW(hwnd, WM_IME_SETCONTEXT, TRUE, ISC_SHOWUICOMPOSITIONWINDOW | ISC_SHOWUICANDIDATEWINDOW);
    CHECK(((ULONG_PTR)forwarded_context & ISC_SHOWUICOMPOSITIONWINDOW) == 0);
    CHECK(((ULONG_PTR)forwarded_context & ISC_SHOWUICANDIDATEWINDOW) == ISC_SHOWUICANDIDATEWINDOW);
    SendMessageW(hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
    CHECK(ime_context_focus(one) == IME_OK);
    SendMessageW(hwnd, WM_IME_CHAR, 0x65e5, 1);
    SendMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
    CHECK(first.commits == 2 && second.commits == 2);

    CHECK(DestroyWindow(hwnd));
    CHECK(ime_context_get_capabilities(one) == 0);
    CHECK(ime_context_destroy(one) == IME_OK && ime_context_destroy(two) == IME_OK);
    CHECK(ime_surface_destroy(surface) == IME_OK && ime_runtime_destroy(runtime) == IME_OK);
    CHECK(UnregisterClassW(window_class.lpszClassName, instance));
    puts("Win32 message test passed");
    return 0;
}
