#include <ime/ime_x11.h>

#include "../../core/ime_internal.h"
#include "../../core/unicode.h"

#include <langinfo.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    ime_surface *surface;
    Display *display;
    Window window;
    XIM im;
    XIC ic;
    XFontSet font;
    XIMStyle style;
    long filter_events;
    bool lost_im;
} xim_surface;

static ime_context *focused(const xim_surface *state)
{
    ime_context *context = state->surface != NULL ? state->surface->runtime->focused : NULL;
    return context != NULL && context->surface == state->surface && !context->discarding
        ? context : NULL;
}

static ime_range replacement_range(const ime_context *context, ime_document_info document)
{
    if (ime_has_preedit(context)) {
        return context->preedit.replacement;
    }
    const ime_selection selection = document.selection;
    return selection.anchor <= selection.cursor
        ? (ime_range){selection.anchor, selection.cursor}
        : (ime_range){selection.cursor, selection.anchor};
}

static void update_preedit(ime_context *context, ime_string text, size_t caret, bool visible)
{
    ime_document_info document;
    if (ime_get_document(context, &document) != IME_OK ||
        (ime_has_preedit(context) && document.revision != context->preedit_revision)) {
        return;
    }
    ime_edit edit = {.type = IME_EDIT_CLEAR_PREEDIT};
    if (text.length != 0) {
        edit = (ime_edit){.type = IME_EDIT_SET_PREEDIT,
            .data.preedit = {text, replacement_range(context, document), {caret, caret}, visible}};
    } else if (!ime_has_preedit(context)) {
        return;
    }
    const ime_transaction transaction = {document.revision, &edit, 1};
    ime_apply(context, context->generation, &transaction);
}

static void apply_commit(ime_context *context, ime_string text)
{
    ime_document_info document;
    const bool marked = ime_has_preedit(context);
    if (ime_get_document(context, &document) != IME_OK ||
        (marked && document.revision != context->preedit_revision)) {
        return;
    }
    const ime_range range = replacement_range(context, document);
    if (text.length > UINT64_MAX - range.start) {
        return;
    }
    const uint64_t caret = range.start + text.length;
    const ime_edit edits[] = {
        {.type = IME_EDIT_CLEAR_PREEDIT},
        {.type = IME_EDIT_REPLACE, .data.replace = {range, text}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {caret, caret}}
    };
    const ime_transaction transaction = {document.revision, edits + !marked, marked ? 3 : 2};
    ime_apply(context, context->generation, &transaction);
}

static bool byte_offset(ime_string text, size_t characters, size_t *out)
{
    size_t offset = 0;
    for (size_t i = 0; i < characters; ++i) {
        uint32_t scalar;
        size_t width;
        if (offset >= text.length ||
            !ime_utf8_decode(text.text + offset, text.length - offset, &scalar, &width)) {
            return false;
        }
        offset += width;
    }
    *out = offset;
    return true;
}

static size_t count_characters(ime_string text)
{
    size_t count = 0;
    for (size_t i = 0; i < text.length; ++i) {
        count += !ime_utf8_is_continuation((unsigned char)text.text[i]);
    }
    return count;
}

static bool append_im_text(const XIMText *text, char *bytes, size_t *length)
{
    *length = 0;
    if (text == NULL || text->length == 0) {
        return true;
    }
    if (text->encoding_is_wchar) {
        for (size_t i = 0; i < text->length; ++i) {
            const size_t width = ime_utf8_encode((uint32_t)text->string.wide_char[i], bytes + *length);
            if (width == 0) {
                return false;
            }
            *length += width;
        }
        return true;
    }
    const char *source = text->string.multi_byte;
    const size_t available = strlen(source);
    if (!byte_offset((ime_string){source, available}, text->length, length)) {
        return false;
    }
    memcpy(bytes, source, *length);
    return true;
}

static int preedit_start(XIC ic, XPointer userdata, XPointer call_data)
{
    (void)ic;
    (void)userdata;
    (void)call_data;
    return -1;
}

static ime_context *callback_context(XIC ic, XPointer userdata)
{
    xim_surface *state = (void *)userdata;
    return state->ic == ic ? focused(state) : NULL;
}

static void preedit_done(XIC ic, XPointer userdata, XPointer call_data)
{
    (void)call_data;
    ime_context *context = callback_context(ic, userdata);
    if (context != NULL) {
        update_preedit(context, (ime_string){0}, 0, false);
    }
}

static void preedit_draw(XIC ic, XPointer userdata, XPointer call_data)
{
    ime_context *context = callback_context(ic, userdata);
    const XIMPreeditDrawCallbackStruct *draw = (void *)call_data;
    if (context == NULL || draw == NULL || draw->chg_first < 0 ||
        draw->chg_length < 0 || draw->caret < 0) {
        return;
    }
    const ime_string current = context->preedit.text;
    size_t caret;
    if (draw->text != NULL &&
        (draw->text->encoding_is_wchar ? draw->text->string.wide_char == NULL
                                     : draw->text->string.multi_byte == NULL)) {
        if (byte_offset(current, (size_t)draw->caret, &caret)) {
            update_preedit(context, current, caret, true);
        }
        return;
    }
    size_t start, end;
    if (!byte_offset(current, (size_t)draw->chg_first, &start) ||
        !byte_offset(current, (size_t)draw->chg_first + (size_t)draw->chg_length, &end)) {
        return;
    }
    const size_t retained = current.length - (end - start);
    const size_t capacity = draw->text != NULL ? (size_t)draw->text->length * 4 : 0;
    if (retained > SIZE_MAX - capacity) {
        return;
    }
    char *buffer = malloc(retained + capacity + (retained + capacity == 0));
    if (buffer == NULL) {
        return;
    }
    size_t inserted;
    if (append_im_text(draw->text, buffer + start, &inserted)) {
        if (start != 0) {
            memcpy(buffer, current.text, start);
        }
        if (end != current.length) {
            memcpy(buffer + start + inserted, current.text + end, current.length - end);
        }
        const ime_string text = {buffer, retained + inserted};
        if (byte_offset(text, (size_t)draw->caret, &caret)) {
            update_preedit(context, text, caret, true);
        }
    }
    free(buffer);
}

static void preedit_caret(XIC ic, XPointer userdata, XPointer call_data)
{
    ime_context *context = callback_context(ic, userdata);
    XIMPreeditCaretCallbackStruct *request = (void *)call_data;
    if (context == NULL || request == NULL || !ime_has_preedit(context)) {
        return;
    }
    const ime_string text = context->preedit.text;
    const size_t current = count_characters((ime_string){text.text, context->preedit.selection.cursor});
    const size_t count = count_characters(text);
    size_t position = current;
    switch (request->direction) {
    case XIMForwardChar:  position += current < count; break;
    case XIMBackwardChar: position -= current > 0; break;
    case XIMLineStart:    position = 0; break;
    case XIMLineEnd:      position = count; break;
    case XIMAbsolutePosition:
        if (request->position >= 0 && (size_t)request->position <= count) {
            position = (size_t)request->position;
        }
        break;
    default: break;
    }
    size_t caret;
    if (position <= INT_MAX && byte_offset(text, position, &caret)) {
        request->position = (int)position;
        update_preedit(context, text, caret, request->style != XIMIsInvisible);
    }
}

static XIC create_ic(xim_surface *state, XIMStyle style)
{
    XVaNestedList attributes = NULL;
    if ((style & XIMPreeditCallbacks) != 0) {
        /* Xlib uses the generic XIMProc slot for the int-valued start callback. */
        XIMCallback start = {(XPointer)state, (XIMProc)(void (*)(void))preedit_start};
        XIMCallback done = {(XPointer)state, (XIMProc)preedit_done};
        XIMCallback draw = {(XPointer)state, (XIMProc)preedit_draw};
        XIMCallback caret = {(XPointer)state, (XIMProc)preedit_caret};
        attributes = XVaCreateNestedList(0, XNPreeditStartCallback, &start, XNPreeditDoneCallback,
            &done, XNPreeditDrawCallback, &draw, XNPreeditCaretCallback, &caret, NULL);
    } else if ((style & XIMPreeditPosition) != 0) {
        if (state->font == NULL) {
            char **missing = NULL;
            int missing_count;
            char *default_string;
            state->font = XCreateFontSet(state->display, "fixed", &missing, &missing_count,
                &default_string);
            if (missing != NULL) {
                XFreeStringList(missing);
            }
        }
        if (state->font == NULL) {
            return NULL;
        }
        XPoint spot = {0, 0};
        attributes = XVaCreateNestedList(0, XNSpotLocation, &spot, XNFontSet, state->font, NULL);
    }
    if ((style & (XIMPreeditCallbacks | XIMPreeditPosition)) != 0 && attributes == NULL) {
        return NULL;
    }
    XIC ic = attributes != NULL
        ? XCreateIC(state->im, XNInputStyle, style, XNClientWindow, state->window,
            XNFocusWindow, state->window, XNPreeditAttributes, attributes, NULL)
        : XCreateIC(state->im, XNInputStyle, style, XNClientWindow, state->window,
            XNFocusWindow, state->window, NULL);
    if (attributes != NULL) {
        XFree(attributes);
    }
    return ic;
}

static void im_destroyed(XIM im, XPointer userdata, XPointer call_data)
{
    (void)im;
    (void)call_data;
    xim_surface *state = (void *)userdata;
    state->ic = NULL;
    state->im = NULL;
    state->lost_im = true;
}

static bool open_im(xim_surface *state)
{
    state->im = XOpenIM(state->display, NULL, NULL, NULL);
    if (state->im == NULL) {
        return false;
    }
    XIMCallback destroyed = {(XPointer)state, im_destroyed};
    XIMStyles *styles = NULL;
    if (XSetIMValues(state->im, XNDestroyCallback, &destroyed, NULL) == NULL &&
        XGetIMValues(state->im, XNQueryInputStyle, &styles, NULL) == NULL && styles != NULL) {
        static const XIMStyle preferred[] = {XIMPreeditCallbacks, XIMPreeditPosition,
            XIMPreeditNothing, XIMPreeditNone};
        for (size_t i = 0; i < sizeof(preferred) / sizeof(preferred[0]) && state->ic == NULL; ++i) {
            for (unsigned short j = 0; j < styles->count_styles && state->ic == NULL; ++j) {
                const XIMStyle style = styles->supported_styles[j];
                if (style == (preferred[i] | XIMStatusNothing) ||
                    style == (preferred[i] | XIMStatusNone)) {
                    state->ic = create_ic(state, style);
                    if (state->ic != NULL) {
                        state->style = style;
                    }
                }
            }
        }
    }
    if (styles != NULL) {
        XFree(styles);
    }
    if (state->ic == NULL) {
        if (state->im != NULL) {
            XCloseIM(state->im);
            state->im = NULL;
        }
        return false;
    }
    XGetICValues(state->ic, XNFilterEvents, &state->filter_events, NULL);
    return true;
}

static void layout_changed(ime_context *context)
{
    xim_surface *state = context->surface->native;
    if (!ime_is_focused(context) || state->ic == NULL || (state->style & XIMPreeditPosition) == 0) {
        return;
    }
    ime_document_info document;
    if (ime_get_document(context, &document) != IME_OK) {
        return;
    }
    const uint64_t caret = document.selection.cursor;
    ime_range actual;
    ime_rect rect;
    if (ime_get_rect(context, (ime_range){caret, caret}, &actual, &rect) != IME_OK ||
        actual.start > caret || actual.end < caret || !(rect.height >= 0)) {
        return;
    }
    const double bottom = rect.y + rect.height;
    if (!(rect.x >= SHRT_MIN && rect.x <= SHRT_MAX && bottom >= SHRT_MIN && bottom <= SHRT_MAX)) {
        return;
    }
    XPoint spot = {(short)rect.x, (short)bottom};
    XVaNestedList attributes = XVaCreateNestedList(0, XNSpotLocation, &spot, NULL);
    if (attributes != NULL) {
        XSetICValues(state->ic, XNPreeditAttributes, attributes, NULL);
        XFree(attributes);
    }
}

static void discard(ime_context *context)
{
    xim_surface *state = context->surface->native;
    if (state->ic != NULL) {
        XIC ic = state->ic;
        char *result = Xutf8ResetIC(ic);
        if (result != NULL) {
            XFree(result);
        }
        if (state->ic == ic) {
            XUnsetICFocus(ic);
        }
        if (state->ic == ic) {
            XDestroyIC(ic);
            state->ic = NULL;
        }
    }
}

static void focus_changed(ime_context *context, bool active)
{
    if (!active) {
        return;
    }
    xim_surface *state = context->surface->native;
    if (state->im != NULL && state->ic == NULL) {
        state->ic = create_ic(state, state->style);
    }
    if (state->ic != NULL) {
        layout_changed(context);
    }
    if (state->ic != NULL) {
        XSetICFocus(state->ic);
    }
}

static void close_im(xim_surface *state)
{
    state->surface = NULL;
    if (state->ic != NULL) {
        XDestroyIC(state->ic);
    }
    if (state->im != NULL) {
        XCloseIM(state->im);
    }
    if (state->font != NULL) {
        XFreeFontSet(state->display, state->font);
    }
    free(state);
}

static void release_surface(ime_surface *surface)
{
    close_im(surface->native);
}

static ime_capabilities capabilities(const ime_context *context)
{
    const xim_surface *state = context->surface->native;
    if (state->im == NULL) {
        return 0;
    }
    ime_capabilities flags = 0;
    if ((state->style & XIMPreeditCallbacks) != 0) {
        flags |= IME_CAP_PREEDIT | IME_CAP_NATIVE_CANDIDATE_UI;
    }
    if ((state->style & XIMPreeditPosition) != 0) {
        flags |= IME_CAP_NATIVE_CANDIDATE_UI;
        if (context->client.get_text_rect != NULL) {
            flags |= IME_CAP_CANDIDATE_POSITION;
        }
    }
    return flags;
}

const ime_backend_ops ime_x11_xim_ops = {
    .release_surface = release_surface,
    .discard = discard,
    .focus_changed = focus_changed,
    .layout_changed = layout_changed,
    .capabilities = capabilities
};

ime_result ime_x11_attach(ime_runtime *runtime, Display *display, Window window, ime_surface **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (runtime == NULL || display == NULL || window == None) {
        return IME_INVALID_ARGUMENT;
    }
    if (runtime->ops != &ime_x11_xim_ops ||
        strcasecmp(nl_langinfo(CODESET), "UTF-8") != 0 || !XSupportsLocale()) {
        return IME_UNSUPPORTED;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    xim_surface *state = calloc(1, sizeof(*state));
    if (state == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    state->display = display;
    state->window = window;
    if (!open_im(state)) {
        close_im(state);
        return IME_UNSUPPORTED;
    }
    result = ime_create_surface(runtime, state, &state->surface);
    if (result != IME_OK) {
        close_im(state);
        return result;
    }
    *out = state->surface;
    return IME_OK;
}

long ime_x11_filter_events(const ime_surface *surface)
{
    if (surface == NULL || surface->runtime->ops != &ime_x11_xim_ops) {
        return 0;
    }
    const xim_surface *state = surface->native;
    return state->filter_events;
}

static Bool lookup_key(xim_surface *state, ime_context *context, XKeyPressedEvent *event, KeySym *keysym)
{
    char stack[128];
    char *buffer = stack;
    Status status;
    int count = Xutf8LookupString(state->ic, event, buffer, sizeof(stack), keysym, &status);
    if (status == XBufferOverflow && count > 0 && state->ic != NULL) {
        buffer = malloc((size_t)count);
        if (buffer == NULL) {
            return True;
        }
        count = Xutf8LookupString(state->ic, event, buffer, count, keysym, &status);
    }
    Bool handled = False;
    if ((status == XLookupChars || status == XLookupBoth) && count > 0) {
        const unsigned char first = (unsigned char)buffer[0];
        if (event->keycode == 0 || (first >= 0x20 && first != 0x7f)) {
            apply_commit(context, (ime_string){buffer, (size_t)count});
            handled = True;
        }
    }
    if (buffer != stack) {
        free(buffer);
    }
    return handled;
}

Bool ime_x11_handle_event(ime_surface *surface, XEvent *event, KeySym *keysym)
{
    KeySym ignored;
    if (keysym == NULL) {
        keysym = &ignored;
    }
    *keysym = NoSymbol;
    if (surface == NULL || event == NULL || surface->runtime->ops != &ime_x11_xim_ops ||
        ime_check_mutation(surface->runtime) != IME_OK) {
        return False;
    }
    xim_surface *state = surface->native;
    if (event->xany.display != state->display) {
        return False;
    }
    ++surface->runtime->native_depth;
    Bool handled = XFilterEvent(event, None);
    ime_context *context = focused(state);
    if (!handled && context != NULL && state->ic != NULL && event->type == KeyPress &&
        event->xkey.window == state->window) {
        handled = lookup_key(state, context, &event->xkey, keysym);
    }
    --surface->runtime->native_depth;
    if (state->lost_im) {
        state->lost_im = false;
        if (context != NULL) {
            ime_context_reset(context);
        }
    }
    return handled;
}
