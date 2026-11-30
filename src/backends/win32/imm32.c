#include <ime/ime_win32.h>

#include "../../core/ime_internal.h"
#include "../../core/unicode.h"

#include <imm.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    HWND hwnd;
    WCHAR high_surrogate;
    UINT high_message;
    DWORD candidate_mask;
    bool composing;
    bool ignoring_ime;
    bool handled_result;
} win32_surface;

static const WCHAR surface_property[] = L"libimebridge.Win32";

static ime_context *focused_context(ime_surface *surface)
{
    ime_context *focused = surface->runtime->focused;
    return ime_is_focused(focused) && focused->surface == surface ? focused : NULL;
}

static ime_range selection_range(ime_selection selection)
{
    if (selection.anchor < selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

/* On a result followed by a new mark, publish both in one transaction. */
static ime_result apply_input(ime_context *context, const ime_string *committed,
    const ime_preedit *preedit)
{
    ime_document_info document;
    ime_result result = ime_get_document(context, &document);
    if (result != IME_OK) {
        return result;
    }
    const bool had_mark = ime_has_preedit(context);
    if (had_mark && context->preedit_revision != document.revision) {
        return IME_STALE;
    }

    ime_range target = had_mark ? context->preedit.replacement : selection_range(document.selection);
    ime_edit edits[4];
    size_t count = 0;
    if (had_mark && (committed != NULL || preedit == NULL)) {
        edits[count++] = (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT};
    }
    if (committed != NULL && committed->length != 0) {
        if (committed->length > UINT64_MAX - target.start) {
            return IME_OVERFLOW;
        }
        edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE, .data.replace = {target, *committed}};
        const uint64_t cursor = target.start + committed->length;
        edits[count++] = (ime_edit){.type = IME_EDIT_SET_SELECTION, .data.selection = {cursor, cursor}};
        target = (ime_range){cursor, cursor};
    }
    if (preedit != NULL) {
        ime_edit mark = {.type = IME_EDIT_SET_PREEDIT, .data.preedit = *preedit};
        mark.data.preedit.replacement = target;
        edits[count++] = mark;
    }
    const ime_transaction transaction = {document.revision, edits, count};
    return count == 0 ? IME_OK : ime_apply(context, context->generation, &transaction);
}

static bool read_composition(HIMC himc, DWORD index, ime_string *out)
{
    *out = (ime_string){0};
    const LONG requested = ImmGetCompositionStringW(himc, index, NULL, 0);
    if (requested <= 0) {
        return requested == 0;
    }
    if (requested % (LONG)sizeof(WCHAR) != 0) {
        return false;
    }
    WCHAR *wide = malloc((size_t)requested);
    if (wide == NULL) {
        return false;
    }
    const LONG actual = ImmGetCompositionStringW(himc, index, wide, (DWORD)requested);
    if (actual < 0 || actual > requested || actual % (LONG)sizeof(WCHAR) != 0) {
        free(wide);
        return false;
    }
    if (actual == 0) {
        free(wide);
        return true;
    }
    const int units = (int)(actual / (LONG)sizeof(WCHAR));
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, units, NULL, 0,
        NULL, NULL);
    if (bytes <= 0) {
        free(wide);
        return false;
    }
    char *utf8 = malloc((size_t)bytes);
    if (utf8 == NULL || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, units,
        utf8, bytes, NULL, NULL) != bytes) {
        free(utf8);
        free(wide);
        return false;
    }
    free(wide);
    *out = (ime_string){utf8, (size_t)bytes};
    return true;
}

static bool composition_rect(ime_context *context, HWND hwnd, RECT *pixels)
{
    ime_document_info document;
    if (ime_get_document(context, &document) != IME_OK) {
        return false;
    }
    uint64_t caret = document.selection.cursor;
    if (ime_has_preedit(context)) {
        if (context->preedit_revision != document.revision) {
            return false;
        }
        caret = context->preedit.replacement.start + context->preedit.selection.cursor;
    }
    ime_rect logical;
    ime_range actual;
    if (ime_get_rect(context, (ime_range){caret, caret}, &actual, &logical) != IME_OK ||
        logical.width < 0 || logical.height < 0) {
        return false;
    }

    typedef UINT (WINAPI *get_window_dpi)(HWND);
    HMODULE user = GetModuleHandleW(L"user32.dll");
    get_window_dpi get_dpi = user != NULL
        ? (get_window_dpi)(void (*)(void))GetProcAddress(user, "GetDpiForWindow") : NULL;
    const UINT dpi = get_dpi != NULL ? get_dpi(hwnd) : 0;
    const double scale = dpi != 0 ? dpi / 96.0 : 1.0;
    const double left = floor(logical.x * scale);
    const double top = floor(logical.y * scale);
    const double right = ceil((logical.x + logical.width) * scale);
    const double bottom = ceil((logical.y + logical.height) * scale);
    if (!isfinite(left) || !isfinite(top) || !isfinite(right) || !isfinite(bottom) ||
        left < LONG_MIN || top < LONG_MIN || right > LONG_MAX || bottom > LONG_MAX) {
        return false;
    }
    *pixels = (RECT){(LONG)left, (LONG)top, (LONG)right, (LONG)bottom};
    if (pixels->right == pixels->left && pixels->right < LONG_MAX) {
        ++pixels->right;
    }
    if (pixels->bottom == pixels->top && pixels->bottom < LONG_MAX) {
        ++pixels->bottom;
    }
    return true;
}

static void update_candidates(ime_context *context, HWND hwnd, DWORD mask)
{
    RECT rect;
    if (!composition_rect(context, hwnd, &rect)) {
        return;
    }
    HIMC himc = ImmGetContext(hwnd);
    if (himc == NULL) {
        return;
    }
    if ((mask & 15u) == 0) {
        mask = 1;
    }
    for (DWORD index = 0; index < 4; ++index) {
        if ((mask & (1u << index)) != 0) {
            CANDIDATEFORM form = {index, CFS_EXCLUDE, {rect.left, rect.bottom}, rect};
            ImmSetCandidateWindow(himc, &form);
        }
    }
    ImmReleaseContext(hwnd, himc);
}

static BOOL handle_composition(win32_surface *state, ime_context *context, LPARAM flags)
{
    if (state->ignoring_ime) {
        return TRUE;
    }
    if (flags == 0) {
        state->composing = false;
        apply_input(context, NULL, NULL);
        return TRUE;
    }
    state->composing = true;
    const bool has_result = (flags & GCS_RESULTSTR) != 0;
    const bool has_mark = (flags & (GCS_COMPSTR | GCS_CURSORPOS | GCS_COMPATTR | GCS_COMPCLAUSE)) != 0;
    if (!has_result && !has_mark) {
        return TRUE;
    }

    HIMC himc = ImmGetContext(state->hwnd);
    if (himc == NULL) {
        return !has_result;
    }
    ime_string result = {0};
    ime_preedit mark = {0};
    const bool result_read = has_result && read_composition(himc, GCS_RESULTSTR, &result);
    const bool mark_read = has_mark && read_composition(himc, GCS_COMPSTR, &mark.text);
    if (mark_read && mark.text.length != 0) {
        const LONG cursor = ImmGetCompositionStringW(himc, GCS_CURSORPOS, NULL, 0);
        size_t offset;
        if (cursor < 0 || !ime_utf16_to_utf8_offset(mark.text, (size_t)cursor, &offset)) {
            offset = mark.text.length;
        }
        mark.selection = (ime_selection){offset, offset};
        mark.selection_visible = 1;
    }
    ImmReleaseContext(state->hwnd, himc);

    const BOOL handled = !has_result || result_read;
    if (handled && (result_read || mark_read)) {
        /* Once read, the host owns the result, including transaction rejection. */
        state->handled_result |= result_read;
        apply_input(context, result_read ? &result : NULL, mark.text.length > 0 ? &mark : NULL);
    }
    free((void *)result.text);
    free((void *)mark.text.text);
    return handled;
}

static BOOL handle_character(win32_surface *state, ime_context *context, UINT message,
    WPARAM value, LPARAM extra, LRESULT *result)
{
    if (message == WM_IME_CHAR && (state->handled_result || state->ignoring_ime)) {
        return TRUE;
    }
    if (message == WM_UNICHAR && value == UNICODE_NOCHAR) {
        *result = TRUE;
        return TRUE;
    }
    if (value < 0x20 || value == 0x7f || value > 0x10ffff) {
        state->high_surrogate = 0;
        return FALSE;
    }
    uint32_t scalar = (uint32_t)value;
    if (message != WM_UNICHAR) {
        if (scalar > 0xffff) {
            state->high_surrogate = 0;
            return TRUE;
        }
        if (scalar >= 0xd800 && scalar <= 0xdbff) {
            state->high_surrogate = (WCHAR)scalar;
            state->high_message = message;
            return TRUE;
        }
        if (scalar >= 0xdc00 && scalar <= 0xdfff) {
            const WCHAR high = state->high_surrogate;
            state->high_surrogate = 0;
            if (high == 0 || message != state->high_message) {
                return TRUE;
            }
            scalar = 0x10000u + ((uint32_t)high - 0xd800u) * 0x400u + (scalar - 0xdc00u);
        }
    }
    state->high_surrogate = 0;
    char unit[4];
    const size_t width = ime_utf8_encode(scalar, unit);
    if (width == 0) {
        return TRUE;
    }
    const WORD repeat = LOWORD(extra);
    if (repeat <= 1) {
        const ime_string text = {unit, width};
        apply_input(context, &text, NULL);
        return TRUE;
    }

    const size_t length = width * repeat;
    char *repeated = malloc(length);
    if (repeated != NULL) {
        for (size_t offset = 0; offset < length; offset += width) {
            memcpy(repeated + offset, unit, width);
        }
        const ime_string text = {repeated, length};
        apply_input(context, &text, NULL);
        free(repeated);
    }
    return TRUE;
}

static void forget_window(win32_surface *state)
{
    if (state->hwnd != NULL && GetPropW(state->hwnd, surface_property) == (HANDLE)state) {
        RemovePropW(state->hwnd, surface_property);
    }
    state->hwnd = NULL;
}

static void release_surface(ime_surface *surface)
{
    win32_surface *state = surface->native;
    forget_window(state);
    free(state);
}

static void discard(ime_context *context)
{
    win32_surface *state = context->surface->native;
    state->high_surrogate = 0;
    state->candidate_mask = 0;
    if (!state->composing || state->hwnd == NULL) {
        return;
    }
    state->composing = false;
    state->ignoring_ime = true;
    HIMC himc = ImmGetContext(state->hwnd);
    if (himc != NULL) {
        ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmReleaseContext(state->hwnd, himc);
    }
}

static void layout_changed(ime_context *context)
{
    win32_surface *state = context->surface->native;
    if (ime_is_focused(context) && state->hwnd != NULL &&
        (state->composing || state->candidate_mask != 0)) {
        update_candidates(context, state->hwnd, state->candidate_mask);
    }
}

static ime_capabilities capabilities(const ime_context *context)
{
    const win32_surface *state = context->surface->native;
    if (state->hwnd == NULL || context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return 0;
    }
    return IME_CAP_PREEDIT | IME_CAP_NATIVE_CANDIDATE_UI |
        (context->client.get_text_rect != NULL ? IME_CAP_CANDIDATE_POSITION : 0);
}

const ime_backend_ops ime_win32_imm32_ops = {
    .release_surface = release_surface, .discard = discard, .layout_changed = layout_changed,
    .capabilities = capabilities
};

ime_result ime_win32_attach(ime_runtime *runtime, HWND window, ime_surface **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (runtime == NULL || window == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    if (runtime->ops != &ime_win32_imm32_ops || !IsWindowUnicode(window)) {
        return IME_UNSUPPORTED;
    }
    if (GetWindowThreadProcessId(window, NULL) != GetCurrentThreadId()) {
        return IME_WRONG_THREAD;
    }
    const ime_result allowed = ime_check_mutation(runtime);
    if (allowed != IME_OK) {
        return allowed;
    }
    if (GetPropW(window, surface_property) != NULL) {
        return IME_BUSY;
    }
    win32_surface *state = calloc(1, sizeof(*state));
    if (state == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    state->hwnd = window;
    if (!SetPropW(window, surface_property, (HANDLE)state)) {
        free(state);
        return IME_REJECTED;
    }
    const ime_result result = ime_create_surface(runtime, state, out);
    if (result != IME_OK) {
        forget_window(state);
        free(state);
    }
    return result;
}

BOOL ime_win32_handle_message(ime_surface *surface, UINT message, WPARAM wparam,
    LPARAM *lparam, LRESULT *result)
{
    if (surface == NULL || surface->runtime->ops != &ime_win32_imm32_ops ||
        lparam == NULL || result == NULL) {
        return FALSE;
    }
    win32_surface *state = surface->native;
    if (state->hwnd == NULL || GetWindowThreadProcessId(state->hwnd, NULL) != GetCurrentThreadId()) {
        return FALSE;
    }
    *result = 0;
    ime_context *context = focused_context(surface);
    if (message == WM_KILLFOCUS || message == WM_NCDESTROY) {
        if (context != NULL) {
            ime_context_blur(context);
        }
        if (message == WM_NCDESTROY) {
            forget_window(state);
        }
        return FALSE;
    }
    if (context == NULL || surface->runtime->native_depth != 0) {
        return state->ignoring_ime && (message == WM_IME_STARTCOMPOSITION ||
            message == WM_IME_COMPOSITION || message == WM_IME_CHAR || message == WM_IME_ENDCOMPOSITION);
    }
    if (context->client.input_purpose == IME_INPUT_SENSITIVE &&
        message != WM_CHAR && message != WM_UNICHAR) {
        return FALSE;
    }
    switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        state->handled_result = false;
        return FALSE;
    case WM_IME_SETCONTEXT:
        if (wparam != 0) {
            *lparam = (LPARAM)((ULONG_PTR)*lparam & ~(ULONG_PTR)ISC_SHOWUICOMPOSITIONWINDOW);
        }
        return FALSE;
    case WM_IME_STARTCOMPOSITION:
        state->ignoring_ime = false;
        state->handled_result = false;
        state->composing = true;
        state->high_surrogate = 0;
        update_candidates(context, state->hwnd, state->candidate_mask);
        return TRUE;
    case WM_IME_COMPOSITION: {
        BOOL handled = handle_composition(state, context, *lparam);
        if (handled && state->composing) {
            update_candidates(context, state->hwnd, state->candidate_mask);
        }
        return handled;
    }
    case WM_IME_ENDCOMPOSITION:
        state->composing = false;
        if (!state->ignoring_ime && ime_has_preedit(context)) {
            apply_input(context, NULL, NULL);
        }
        return TRUE;
    case WM_IME_NOTIFY:
        if (wparam == IMN_OPENCANDIDATE && !state->ignoring_ime) {
            const DWORD mask = (DWORD)*lparam & 15u;
            state->candidate_mask |= mask != 0 ? mask : 1;
            update_candidates(context, state->hwnd, state->candidate_mask);
        } else if (wparam == IMN_CLOSECANDIDATE) {
            const DWORD mask = (DWORD)*lparam & 15u;
            state->candidate_mask &= ~mask;
            if (mask == 0) {
                state->candidate_mask = 0;
            }
        }
        return FALSE;
    case WM_IME_REQUEST: {
        RECT rect;
        if (wparam != IMR_COMPOSITIONWINDOW || *lparam == 0 || state->ignoring_ime ||
            !composition_rect(context, state->hwnd, &rect)) {
            return FALSE;
        }
        COMPOSITIONFORM *form = (COMPOSITIONFORM *)*lparam;
        *form = (COMPOSITIONFORM){CFS_POINT, {rect.left, rect.top}, rect};
        *result = 1;
        return TRUE;
    }
    case WM_DPICHANGED:
        layout_changed(context);
        return FALSE;
    case WM_CHAR:
    case WM_UNICHAR:
    case WM_IME_CHAR:
        return handle_character(state, context, message, wparam, *lparam, result);
    default:
        return FALSE;
    }
}
