#include <ime/ime_win32_tsf.h>

#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "TSF backend test failed: %s at line %d\n", #condition, __LINE__); \
        return 1; \
    } \
} while (0)

static ime_result describe(void *userdata, ime_document_info *out)
{
    (void)userdata;
    *out = (ime_document_info){0};
    return IME_OK;
}

static ime_result read_document(void *userdata, uint64_t revision, ime_range range, char *out)
{
    (void)userdata; (void)revision; (void)range; (void)out;
    return IME_REJECTED;
}

static ime_result apply(void *userdata, const ime_transaction *transaction, uint64_t *revision)
{
    (void)userdata; (void)transaction; (void)revision;
    return IME_REJECTED;
}

int main(void)
{
    HWND window = CreateWindowExW(0, L"STATIC", L"TSF backend test", WS_OVERLAPPED,
        0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    CHECK(window != NULL);
    ime_runtime *runtime = NULL;
    ime_surface *surface = NULL;
    const ime_config config = {sizeof(config), IME_BACKEND_WIN32_TSF};
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    CHECK(ime_win32_tsf_attach(runtime, window, &surface) == IME_OK);
    ime_surface *duplicate = NULL;
    CHECK(ime_win32_tsf_attach(runtime, window, &duplicate) == IME_BUSY && duplicate == NULL);
    ime_client client = {.struct_size = sizeof(client), .get_document_info = describe,
        .get_text = read_document, .apply_transaction = apply};
    ime_context *plain = NULL;
    ime_context *sensitive = NULL;
    CHECK(ime_context_create(surface, &client, &plain) == IME_OK);
    client.input_purpose = IME_INPUT_SENSITIVE;
    client.get_text = NULL;
    CHECK(ime_context_create(surface, &client, &sensitive) == IME_OK);
    CHECK(ime_context_focus(plain) == IME_OK);
    CHECK((ime_context_get_capabilities(plain) & IME_CAP_SURROUNDING_TEXT) != 0);
    CHECK(ime_context_notify_layout_changed(plain) == IME_OK);
    const MSG translated = {.hwnd = window, .message = WM_CHAR, .wParam = 'x'};
    CHECK(!ime_win32_tsf_handle_key(surface, &translated));
    CHECK(ime_context_focus(sensitive) == IME_OK);
    CHECK(ime_context_get_capabilities(sensitive) == 0);
    const MSG key = {.hwnd = window, .message = WM_KEYDOWN, .wParam = 'X'};
    CHECK(!ime_win32_tsf_handle_key(surface, &key));
    CHECK(ime_context_focus(plain) == IME_OK && ime_context_reset(plain) == IME_OK);
    CHECK((ime_context_get_capabilities(plain) & IME_CAP_PREEDIT) != 0);
    CHECK(ime_context_destroy(plain) == IME_OK && ime_context_destroy(sensitive) == IME_OK);
    CHECK(ime_surface_destroy(surface) == IME_OK && ime_runtime_destroy(runtime) == IME_OK);
    CHECK(DestroyWindow(window));
    return 0;
}
