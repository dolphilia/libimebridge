#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0a00
#endif

#include <ime/ime_win32.h>
#ifdef IME_EXAMPLE_TSF
#include <ime/ime_win32_tsf.h>
#endif

#include <stdbool.h>
#include <string.h>

enum { text_capacity = 1024, field_height = 40 };

typedef struct {
    HWND window;
    unsigned index;
    ime_context *context;
    ime_document_info document;
    char text[text_capacity];
    ime_preedit mark;
    char marked_text[text_capacity];
} editor;

typedef struct {
    ime_runtime *runtime;
    ime_surface *surface;
    editor fields[2];
    unsigned active;
    bool tsf;
    WCHAR high_surrogate;
} demo;

static UINT dpi_for(HWND window)
{
    UINT dpi = GetDpiForWindow(window);
    return dpi != 0 ? dpi : 96;
}

static int pixels(HWND window, int dip)
{
    return MulDiv(dip, (int)dpi_for(window), 96);
}

static int top(const editor *field)
{
    return 52 + (int)field->index * 66;
}

static ime_range selection_range(ime_selection selection)
{
    if (selection.anchor < selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

static size_t visible_text(const editor *field, char out[2 * text_capacity])
{
    if (field->mark.text.length == 0) {
        memcpy(out, field->text, (size_t)field->document.length);
        return (size_t)field->document.length;
    }
    const ime_range marked = field->mark.replacement;
    size_t tail = (size_t)(field->document.length - marked.end);
    memcpy(out, field->text, (size_t)marked.start);
    memcpy(out + marked.start, field->marked_text, field->mark.text.length);
    memcpy(out + marked.start + field->mark.text.length, field->text + marked.end, tail);
    return (size_t)marked.start + field->mark.text.length + tail;
}

static HFONT editor_font(HWND window)
{
    return CreateFontW(-pixels(window, 18), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static int text_width(HDC dc, const char *utf8, size_t length)
{
    if (length == 0) {
        return 0;
    }
    WCHAR wide[2 * text_capacity];
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, (int)length,
        wide, (int)(sizeof(wide) / sizeof(wide[0])));
    SIZE extent;
    return units != 0 && GetTextExtentPoint32W(dc, wide, units, &extent) ? extent.cx : 0;
}

static ime_result get_info(void *userdata, ime_document_info *out)
{
    *out = ((editor *)userdata)->document;
    return IME_OK;
}

static ime_result get_text(void *userdata, uint64_t revision, ime_range range, char *out)
{
    editor *field = userdata;
    if (revision != field->document.revision || range.start > range.end ||
        range.end > field->document.length) {
        return IME_STALE;
    }
    memcpy(out, field->text + range.start, (size_t)(range.end - range.start));
    return IME_OK;
}

static ime_result apply(void *userdata, const ime_transaction *transaction, uint64_t *out_revision)
{
    editor *field = userdata;
    if (transaction->base_revision != field->document.revision) {
        return IME_STALE;
    }
    editor next = *field;
    bool committed = false;
    for (size_t index = 0; index < transaction->edit_count; ++index) {
        const ime_edit *edit = &transaction->edits[index];
        switch (edit->type) {
        case IME_EDIT_CLEAR_PREEDIT:
            next.mark = (ime_preedit){0};
            break;
        case IME_EDIT_SET_PREEDIT:
            if (edit->data.preedit.text.length >= sizeof(next.marked_text)) {
                return IME_REJECTED;
            }
            next.mark = edit->data.preedit;
            memcpy(next.marked_text, next.mark.text.text, next.mark.text.length);
            next.mark.text.text = field->marked_text;
            break;
        case IME_EDIT_REPLACE: {
            const ime_range range = edit->data.replace.range;
            const ime_string text = edit->data.replace.text;
            const size_t tail = (size_t)(next.document.length - range.end);
            if (text.length >= sizeof(next.text) - (size_t)range.start - tail) {
                return IME_REJECTED;
            }
            memmove(next.text + range.start + text.length, next.text + range.end, tail + 1);
            if (text.length != 0) {
                memcpy(next.text + range.start, text.text, text.length);
            }
            next.document.length = range.start + text.length + tail;
            committed = true;
            break;
        }
        case IME_EDIT_SET_SELECTION:
            next.document.selection = edit->data.selection;
            committed = true;
            break;
        default:
            return IME_REJECTED;
        }
    }
    if (committed) {
        ++next.document.revision;
    }
    *field = next;
    *out_revision = field->document.revision;
    InvalidateRect(field->window, NULL, FALSE);
    return IME_OK;
}

static ime_result get_rect(void *userdata, ime_range range, ime_range *actual, ime_rect *out)
{
    const editor *field = userdata;
    char visible[2 * text_capacity];
    size_t length = visible_text(field, visible);
    if (range.start > range.end || range.end > length) {
        return IME_NO_LAYOUT;
    }
    HDC dc = GetDC(field->window);
    HFONT font = editor_font(field->window);
    if (dc == NULL || font == NULL) {
        if (dc != NULL) {
            ReleaseDC(field->window, dc);
        }
        if (font != NULL) {
            DeleteObject(font);
        }
        return IME_NO_LAYOUT;
    }
    HGDIOBJ previous = SelectObject(dc, font);
    const int left = text_width(dc, visible, (size_t)range.start);
    const int right = text_width(dc, visible, (size_t)range.end);
    const double scale = 96.0 / dpi_for(field->window);
    *actual = range;
    *out = (ime_rect){24 + left * scale, top(field) + 6, (right - left) * scale, 24};
    SelectObject(dc, previous);
    DeleteObject(font);
    ReleaseDC(field->window, dc);
    return IME_OK;
}

static void paint_field(HDC dc, const editor *field, bool active)
{
    HWND hwnd = field->window;
    RECT client;
    GetClientRect(hwnd, &client);
    RECT frame = {pixels(hwnd, 16), pixels(hwnd, top(field)),
        client.right - pixels(hwnd, 16), pixels(hwnd, top(field) + field_height)};
    FrameRect(dc, &frame, GetSysColorBrush(active ? COLOR_HIGHLIGHT : COLOR_BTNSHADOW));

    char visible[2 * text_capacity];
    size_t length = visible_text(field, visible);
    WCHAR wide[2 * text_capacity];
    int units = length == 0 ? 0 : MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, visible,
        (int)length, wide, (int)(sizeof(wide) / sizeof(wide[0])));
    int x = pixels(hwnd, 24);
    int y = pixels(hwnd, top(field) + 6);
    ime_selection selection = field->document.selection;
    if (field->mark.text.length != 0) {
        const uint64_t start = field->mark.replacement.start;
        selection = (ime_selection){start + field->mark.selection.anchor, start + field->mark.selection.cursor};
        MoveToEx(dc, x + text_width(dc, visible, (size_t)start), y + pixels(hwnd, 24), NULL);
        LineTo(dc, x + text_width(dc, visible, (size_t)start + field->mark.text.length), y + pixels(hwnd, 24));
    }
    if (active) {
        ime_range selected = selection_range(selection);
        int left = x + text_width(dc, visible, (size_t)selected.start);
        int right = x + text_width(dc, visible, (size_t)selected.end);
        RECT highlight = {left, y, right == left ? left + 1 : right, y + pixels(hwnd, 24)};
        FillRect(dc, &highlight, GetSysColorBrush(right == left ? COLOR_WINDOWTEXT : COLOR_GRADIENTACTIVECAPTION));
    }
    if (units > 0) {
        TextOutW(dc, x, y, wide, units);
    }
}

static void focus_field(demo *app, unsigned index)
{
    if (ime_context_focus(app->fields[index].context) == IME_OK) {
        if (app->active != index) {
            app->high_surrogate = 0;
        }
        app->active = index;
        InvalidateRect(app->fields[index].window, NULL, FALSE);
    }
}

static void replace_text(editor *field, ime_range range, ime_string text)
{
    const uint64_t caret = range.start + text.length;
    const ime_edit edits[] = {
        {.type = IME_EDIT_REPLACE, .data.replace = {range, text}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {caret, caret}}
    };
    const ime_transaction transaction = {field->document.revision, edits, 2};
    uint64_t revision;
    if (apply(field, &transaction, &revision) == IME_OK) {
        ime_context_notify_text_changed(field->context);
    }
}

static void backspace(editor *field)
{
    if (field->mark.text.length != 0) {
        return;
    }
    ime_range range = selection_range(field->document.selection);
    if (range.start == range.end && range.start != 0) {
        do {
            --range.start;
        } while (range.start > 0 && ((unsigned char)field->text[range.start] & 0xc0u) == 0x80u);
    }
    if (range.start != range.end) {
        replace_text(field, range, (ime_string){0});
    }
}

static void plain_character(demo *app, WCHAR value)
{
    const WCHAR high = app->high_surrogate;
    app->high_surrogate = 0;
    if (value >= 0xd800 && value <= 0xdbff) {
        app->high_surrogate = value;
        return;
    }
    if (value < 0x20 || value == 0x7f || (value >= 0xdc00 && value <= 0xdfff && high == 0)) {
        return;
    }
    const bool pair = value >= 0xdc00 && value <= 0xdfff;
    const WCHAR wide[] = {pair ? high : value, value};
    char bytes[4];
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, pair ? 2 : 1,
        bytes, (int)sizeof(bytes), NULL, NULL);
    editor *field = &app->fields[app->active];
    if (count > 0 && field->mark.text.length == 0) {
        replace_text(field, selection_range(field->document.selection), (ime_string){bytes, (size_t)count});
    }
}

static void release_demo(demo *app)
{
    for (unsigned index = 0; index < 2; ++index) {
        if (app->fields[index].context != NULL) {
            ime_context_destroy(app->fields[index].context);
            app->fields[index].context = NULL;
        }
    }
    if (app->surface != NULL) {
        ime_surface_destroy(app->surface);
        app->surface = NULL;
    }
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    demo *app = (demo *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        CREATESTRUCTW *create = (CREATESTRUCTW *)lparam;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)create->lpCreateParams);
    }
#ifdef IME_EXAMPLE_IMM32
    LRESULT result;
    if (app != NULL && !app->tsf &&
        ime_win32_handle_message(app->surface, message, wparam, &lparam, &result)) {
        return result;
    }
#endif
    if (app == NULL || app->surface == NULL) {
        return DefWindowProcW(window, message, wparam, lparam);
    }
    switch (message) {
    case WM_SETFOCUS:
        focus_field(app, app->active);
        return 0;
    case WM_KILLFOCUS:
        if (app->tsf) {
            app->high_surrogate = 0;
            ime_context_blur(app->fields[app->active].context);
        }
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        focus_field(app, HIWORD(lparam) < pixels(window, top(&app->fields[1])) ? 0 : 1);
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            ime_context_reset(app->fields[app->active].context);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wparam == '\t') {
            focus_field(app, 1 - app->active);
        } else if (wparam == '\b') {
            backspace(&app->fields[app->active]);
        } else if (app->tsf) {
            plain_character(app, (WCHAR)wparam);
        }
        return 0;
    case WM_DPICHANGED: {
        const RECT *rect = (const RECT *)lparam;
        SetWindowPos(window, NULL, rect->left, rect->top, rect->right - rect->left,
            rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        FillRect(dc, &paint.rcPaint, GetSysColorBrush(COLOR_WINDOW));
        HFONT font = editor_font(window);
        HGDIOBJ previous = font != NULL ? SelectObject(dc, font) : NULL;
        SetBkMode(dc, TRANSPARENT);
        const WCHAR instructions[] = L"Tab switches fields. Esc cancels composition.";
        TextOutW(dc, pixels(window, 16), pixels(window, 15), instructions,
            (int)(sizeof(instructions) / sizeof(instructions[0])) - 1);
        paint_field(dc, &app->fields[0], GetFocus() == window && app->active == 0);
        paint_field(dc, &app->fields[1], GetFocus() == window && app->active == 1);
        if (font != NULL) {
            SelectObject(dc, previous);
            DeleteObject(font);
        }
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DESTROY:
        release_demo(app);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static ime_result attach(demo *app, HWND window)
{
#ifdef IME_EXAMPLE_TSF
    if (app->tsf) {
        return ime_win32_tsf_attach(app->runtime, window, &app->surface);
    }
#endif
#ifdef IME_EXAMPLE_IMM32
    return ime_win32_attach(app->runtime, window, &app->surface);
#else
    return IME_UNSUPPORTED;
#endif
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR arguments, int show)
{
    (void)previous;
    (void)arguments;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW window_class = {0};
    window_class.hInstance = instance;
    window_class.lpfnWndProc = window_proc;
    window_class.lpszClassName = L"LibimebridgeWin32";
    window_class.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    if (RegisterClassW(&window_class) == 0) {
        return 1;
    }

    demo app = {0};
#ifdef IME_EXAMPLE_TSF
#ifdef IME_EXAMPLE_IMM32
    app.tsf = strcmp(arguments, "--tsf") == 0;
#else
    app.tsf = true;
#endif
#endif
    const ime_config config = {sizeof(config),
        app.tsf ? IME_BACKEND_WIN32_TSF : IME_BACKEND_WIN32_IMM32};
    if (ime_runtime_create(&config, &app.runtime) != IME_OK) {
        return 1;
    }
    HWND window = CreateWindowExW(0, window_class.lpszClassName,
        app.tsf ? L"libimebridge — Win32 TSF" : L"libimebridge — Win32 IMM32",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 550, 250, NULL, NULL, instance, &app);
    if (window == NULL || attach(&app, window) != IME_OK) {
        if (window != NULL) {
            DestroyWindow(window);
        }
        ime_runtime_destroy(app.runtime);
        return 1;
    }
    for (unsigned index = 0; index < 2; ++index) {
        editor *field = &app.fields[index];
        field->index = index;
        field->window = window;
        const char initial[] = "A\xf0\x9f\x98\x80" "B";
        memcpy(field->text, initial, sizeof(initial));
        field->document = (ime_document_info){0, sizeof(initial) - 1, {1, 5}};
        const ime_client client = {sizeof(client), field, get_info, get_text, apply, get_rect, NULL, IME_INPUT_TEXT};
        if (ime_context_create(app.surface, &client, &field->context) != IME_OK) {
            DestroyWindow(window);
            ime_runtime_destroy(app.runtime);
            return 1;
        }
    }
    ShowWindow(window, show);
    MSG message;
    BOOL more;
    while ((more = GetMessageW(&message, NULL, 0, 0)) > 0) {
#ifdef IME_EXAMPLE_TSF
        if (app.tsf && ime_win32_tsf_handle_key(app.surface, &message)) {
            continue;
        }
#endif
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (app.surface != NULL) {
        DestroyWindow(window);
    }
    ime_runtime_destroy(app.runtime);
    return more < 0 ? 1 : (int)message.wParam;
}
