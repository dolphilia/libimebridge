#include "ime_internal.h"
#include "unicode.h"

#include <stdlib.h>
#include <string.h>

static const ime_backend_ops headless_ops = {0};

static ime_result check_callback(const ime_runtime *runtime)
{
    if (runtime->ops->check_thread != NULL) {
        ime_result result = runtime->ops->check_thread(runtime);
        if (result != IME_OK) {
            return result;
        }
    }
    return runtime->callback_depth == 0 ? IME_OK : IME_BUSY;
}

ime_result ime_check_mutation(const ime_runtime *runtime)
{
    const ime_result result = check_callback(runtime);
    return result == IME_OK && runtime->native_depth != 0 ? IME_BUSY : result;
}

ime_result ime_runtime_create(const ime_config *config, ime_runtime **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (config != NULL && config->struct_size < sizeof(ime_config)) {
        return IME_INVALID_ARGUMENT;
    }
    ime_backend backend = config != NULL ? config->backend : IME_BACKEND_AUTO;
    const ime_backend_ops *ops = &headless_ops;
    switch (backend) {
    case IME_BACKEND_AUTO:
#ifdef IME_HAS_MACOS
        ops = &ime_macos_ops;
#elif defined(IME_HAS_WIN32_IMM32)
        ops = &ime_win32_imm32_ops;
#elif defined(IME_HAS_WIN32_TSF)
        ops = &ime_win32_tsf_ops;
#else
#ifdef IME_HAS_WAYLAND
        if (getenv("WAYLAND_DISPLAY") != NULL || getenv("WAYLAND_SOCKET") != NULL) {
            ops = &ime_wayland_ops;
        }
#endif
#ifdef IME_HAS_X11_XIM
        if (ops == &headless_ops && getenv("DISPLAY") != NULL) {
            ops = &ime_x11_xim_ops;
        }
#endif
#endif
        break;
    case IME_BACKEND_MACOS:
#ifdef IME_HAS_MACOS
        ops = &ime_macos_ops;
        break;
#else
        return IME_UNSUPPORTED;
#endif
    case IME_BACKEND_WIN32_IMM32:
#ifdef IME_HAS_WIN32_IMM32
        ops = &ime_win32_imm32_ops;
        break;
#else
        return IME_UNSUPPORTED;
#endif
    case IME_BACKEND_WIN32_TSF:
#ifdef IME_HAS_WIN32_TSF
        ops = &ime_win32_tsf_ops;
        break;
#else
        return IME_UNSUPPORTED;
#endif
    case IME_BACKEND_WAYLAND:
#ifdef IME_HAS_WAYLAND
        ops = &ime_wayland_ops;
        break;
#else
        return IME_UNSUPPORTED;
#endif
    case IME_BACKEND_X11_XIM:
#ifdef IME_HAS_X11_XIM
        ops = &ime_x11_xim_ops;
        break;
#else
        return IME_UNSUPPORTED;
#endif
    case IME_BACKEND_NONE:
        break;
    default:
        return IME_UNSUPPORTED;
    }

    if (ops->check_thread != NULL) {
        ime_result result = ops->check_thread(NULL);
        if (result != IME_OK) {
            return result;
        }
    }
    ime_runtime *runtime = calloc(1, sizeof(*runtime));
    if (runtime == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    runtime->ops = ops;
    *out = runtime;
    return IME_OK;
}

ime_result ime_runtime_destroy(ime_runtime *runtime)
{
    if (runtime == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    if (runtime->surface_count != 0) {
        return IME_BUSY;
    }
    if (runtime->ops->release_runtime != NULL) {
        ++runtime->native_depth;
        runtime->ops->release_runtime(runtime);
        --runtime->native_depth;
    }
    free(runtime);
    return IME_OK;
}

ime_result ime_create_surface(ime_runtime *runtime, void *native, ime_surface **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (runtime == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    ime_surface *surface = calloc(1, sizeof(*surface));
    if (surface == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    surface->runtime = runtime;
    surface->native = native;
    ++runtime->surface_count;
    *out = surface;
    return IME_OK;
}

ime_result ime_surface_create(ime_runtime *runtime, ime_surface **out)
{
    if (runtime != NULL && runtime->ops != &headless_ops) {
        if (out != NULL) {
            *out = NULL;
        }
        return IME_UNSUPPORTED;
    }
    return ime_create_surface(runtime, NULL, out);
}

ime_result ime_surface_destroy(ime_surface *surface)
{
    if (surface == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    if (surface->context_count != 0) {
        return IME_BUSY;
    }
    if (runtime->ops->release_surface != NULL) {
        runtime->ops->release_surface(surface);
    }
    --runtime->surface_count;
    free(surface);
    return IME_OK;
}

ime_result ime_context_create(ime_surface *surface, const ime_client *client, ime_context **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (surface == NULL || client == NULL || client->struct_size < sizeof(ime_client) ||
        client->get_document_info == NULL || client->apply_transaction == NULL ||
        client->input_purpose > IME_INPUT_SENSITIVE ||
        (client->input_purpose == IME_INPUT_TEXT && client->get_text == NULL)) {
        return IME_INVALID_ARGUMENT;
    }
    ime_result result = ime_check_mutation(surface->runtime);
    if (result != IME_OK) {
        return result;
    }
    ime_context *context = calloc(1, sizeof(*context));
    if (context == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    context->surface = surface;
    context->client = *client;
    ++surface->context_count;
    *out = context;
    return IME_OK;
}

bool ime_is_focused(const ime_context *context)
{
    return context != NULL && context->surface->runtime->focused == context && !context->discarding;
}

bool ime_has_preedit(const ime_context *context)
{
    return context->preedit_storage != NULL;
}

ime_result ime_get_document(ime_context *context, ime_document_info *out)
{
    ime_runtime *runtime = context->surface->runtime;
    ++runtime->callback_depth;
    ime_result result = context->client.get_document_info(context->client.userdata, out);
    --runtime->callback_depth;
    if (result == IME_OK &&
        (out->selection.anchor > out->length || out->selection.cursor > out->length)) {
        return IME_INVALID_ARGUMENT;
    }
    return result;
}

ime_result ime_read_document(ime_context *context, uint64_t revision, ime_range range, char *out)
{
    if (context->client.input_purpose == IME_INPUT_SENSITIVE || context->client.get_text == NULL) {
        return IME_UNSUPPORTED;
    }
    if (range.start > range.end || range.end - range.start > SIZE_MAX ||
        (range.start != range.end && out == NULL)) {
        return IME_INVALID_ARGUMENT;
    }
    if (range.start == range.end) {
        return IME_OK;
    }
    ime_runtime *runtime = context->surface->runtime;
    ++runtime->callback_depth;
    ime_result result = context->client.get_text(context->client.userdata, revision, range, out);
    --runtime->callback_depth;
    return result;
}

ime_result ime_get_rect(ime_context *context, ime_range range, ime_range *actual, ime_rect *out)
{
    if (context->client.get_text_rect == NULL) {
        return IME_NO_LAYOUT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ++runtime->callback_depth;
    ime_result result = context->client.get_text_rect(context->client.userdata, range, actual, out);
    --runtime->callback_depth;
    return result;
}

ime_result ime_hit_test(ime_context *context, ime_point point, uint64_t *out)
{
    if (context->client.hit_test == NULL) {
        return IME_NO_LAYOUT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ++runtime->callback_depth;
    ime_result result = context->client.hit_test(context->client.userdata, point, out);
    --runtime->callback_depth;
    return result;
}

/* Follow a position backwards through already validated replacements. */
static ime_result check_boundary(ime_context *context, const ime_document_info *document,
    const ime_edit *edits, size_t preceding, uint64_t length, uint64_t offset)
{
    if (offset > length) {
        return IME_INVALID_ARGUMENT;
    }
    if (offset == 0 || offset == length) {
        return IME_OK;
    }
    while (preceding > 0) {
        const ime_edit *edit = &edits[--preceding];
        if (edit->type != IME_EDIT_REPLACE || offset < edit->data.replace.range.start) {
            continue;
        }
        uint64_t relative = offset - edit->data.replace.range.start;
        ime_string inserted = edit->data.replace.text;
        if (relative < inserted.length) {
            return ime_utf8_is_continuation((unsigned char)inserted.text[relative])
                ? IME_INVALID_TEXT : IME_OK;
        }
        offset = edit->data.replace.range.end + (relative - inserted.length);
    }
    if (offset == document->length) {
        return IME_OK;
    }
    if (context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return offset == document->selection.anchor || offset == document->selection.cursor
            ? IME_OK : IME_UNSUPPORTED;
    }
    char byte;
    ime_result result = ime_read_document(context, document->revision,
        (ime_range){offset, offset + 1}, &byte);
    if (result != IME_OK) {
        return result;
    }
    return ime_utf8_is_continuation((unsigned char)byte) ? IME_INVALID_TEXT : IME_OK;
}

static ime_result check_pair(ime_context *context, const ime_document_info *document,
    const ime_edit *edits, size_t preceding, uint64_t length, uint64_t first, uint64_t second)
{
    ime_result result = check_boundary(context, document, edits, preceding, length, first);
    if (result == IME_OK && first != second) {
        result = check_boundary(context, document, edits, preceding, length, second);
    }
    return result;
}

static bool valid_preedit_selection(ime_preedit preedit)
{
    uint64_t anchor = preedit.selection.anchor;
    uint64_t cursor = preedit.selection.cursor;
    return preedit.selection_visible <= 1 && anchor <= preedit.text.length &&
        cursor <= preedit.text.length &&
        (anchor == preedit.text.length ||
            !ime_utf8_is_continuation((unsigned char)preedit.text.text[anchor])) &&
        (cursor == preedit.text.length ||
            !ime_utf8_is_continuation((unsigned char)preedit.text.text[cursor]));
}

static ime_result validate_edits(ime_context *context, const ime_document_info *document,
    const ime_transaction *transaction, const ime_preedit **next)
{
    uint64_t length = document->length;
    bool stale_preedit = *next != NULL && context->preedit_revision != document->revision;
    for (size_t index = 0; index < transaction->edit_count; ++index) {
        const ime_edit *edit = &transaction->edits[index];
        ime_result result;
        switch (edit->type) {
        case IME_EDIT_REPLACE: {
            ime_range range = edit->data.replace.range;
            ime_string text = edit->data.replace.text;
            if (*next != NULL || range.start > range.end || range.end > length) {
                return stale_preedit ? IME_STALE : IME_INVALID_ARGUMENT;
            }
            if (!ime_utf8_validate(text)) {
                return IME_INVALID_TEXT;
            }
            result = check_pair(context, document, transaction->edits, index, length,
                range.start, range.end);
            length -= range.end - range.start;
            if (text.length > UINT64_MAX - length) {
                return IME_OVERFLOW;
            }
            length += text.length;
            break;
        }
        case IME_EDIT_SET_SELECTION:
            if (*next != NULL) {
                return stale_preedit ? IME_STALE : IME_INVALID_ARGUMENT;
            }
            result = check_pair(context, document, transaction->edits, index, length,
                edit->data.selection.anchor, edit->data.selection.cursor);
            break;
        case IME_EDIT_SET_PREEDIT: {
            const ime_preedit *preedit = &edit->data.preedit;
            ime_range range = preedit->replacement;
            if (range.start > range.end || range.end > length || preedit->text.length == 0) {
                return IME_INVALID_ARGUMENT;
            }
            if (!ime_utf8_validate(preedit->text) || !valid_preedit_selection(*preedit)) {
                return IME_INVALID_TEXT;
            }
            if (preedit->text.length > UINT64_MAX - (length - (range.end - range.start))) {
                return IME_OVERFLOW;
            }
            result = check_pair(context, document, transaction->edits, index, length,
                range.start, range.end);
            *next = preedit;
            stale_preedit = false;
            break;
        }
        case IME_EDIT_CLEAR_PREEDIT:
            *next = NULL;
            stale_preedit = false;
            result = IME_OK;
            break;
        default:
            return IME_INVALID_ARGUMENT;
        }
        if (result != IME_OK) {
            return result;
        }
    }
    return stale_preedit ? IME_STALE : IME_OK;
}

ime_result ime_apply(ime_context *context, uint64_t generation, const ime_transaction *transaction)
{
    ime_runtime *runtime = context->surface->runtime;
    /* Backends may receive edits synchronously while dispatching a native event.
       Host callbacks must still return before another transaction can start. */
    ime_result result = check_callback(runtime);
    if (result != IME_OK) {
        return result;
    }
    if (!ime_is_focused(context) || generation != context->generation) {
        return IME_STALE;
    }
    if (transaction == NULL || transaction->edits == NULL || transaction->edit_count == 0) {
        return IME_INVALID_ARGUMENT;
    }
    ime_document_info document;
    result = ime_get_document(context, &document);
    if (result != IME_OK) {
        return result;
    }
    if (transaction->base_revision != document.revision) {
        return IME_STALE;
    }

    const ime_preedit *next = ime_has_preedit(context) ? &context->preedit : NULL;
    result = validate_edits(context, &document, transaction, &next);
    if (result != IME_OK) {
        return result;
    }

    char *storage = NULL;
    if (next != NULL && next != &context->preedit) {
        storage = malloc(next->text.length);
        if (storage == NULL) {
            return IME_OUT_OF_MEMORY;
        }
        memcpy(storage, next->text.text, next->text.length);
    }
    uint64_t revision = document.revision;
    ++runtime->callback_depth;
    result = context->client.apply_transaction(context->client.userdata, transaction, &revision);
    --runtime->callback_depth;
    if (result != IME_OK) {
        free(storage);
        return result;
    }

    if (next != &context->preedit) {
        free(context->preedit_storage);
        context->preedit_storage = storage;
        context->preedit = next != NULL ? *next : (ime_preedit){0};
        context->preedit.text.text = storage;
    }
    context->preedit_revision = revision;
    return IME_OK;
}

static ime_result end_session(ime_context *context)
{
    if (context->generation == UINT64_MAX) {
        return IME_OVERFLOW;
    }
    if (ime_has_preedit(context)) {
        ime_document_info document;
        ime_result result = ime_get_document(context, &document);
        if (result != IME_OK) {
            return result;
        }
        const ime_edit clear = {.type = IME_EDIT_CLEAR_PREEDIT};
        const ime_transaction transaction = {document.revision, &clear, 1};
        result = ime_apply(context, context->generation, &transaction);
        if (result != IME_OK) {
            return result;
        }
    }
    ++context->generation;
    ime_runtime *runtime = context->surface->runtime;
    const ime_backend_ops *ops = runtime->ops;
    if (ops->discard != NULL) {
        context->discarding = true;
        ++runtime->native_depth;
        ops->discard(context);
        --runtime->native_depth;
        context->discarding = false;
    }
    return IME_OK;
}

static void backend_focus_changed(ime_context *context, bool focused)
{
    ime_runtime *runtime = context->surface->runtime;
    if (runtime->ops->focus_changed != NULL) {
        ++runtime->native_depth;
        runtime->ops->focus_changed(context, focused);
        --runtime->native_depth;
    }
}

ime_result ime_context_focus(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK || runtime->focused == context) {
        return result;
    }
    if (context->generation == UINT64_MAX) {
        return IME_OVERFLOW;
    }
    ime_context *previous = runtime->focused;
    if (previous != NULL) {
        result = end_session(previous);
        if (result != IME_OK) {
            return result;
        }
    }
    ++context->generation;
    runtime->focused = context;
    if (previous != NULL) {
        backend_focus_changed(previous, false);
    }
    backend_focus_changed(context, true);
    return IME_OK;
}

ime_result ime_context_blur(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result == IME_OK && runtime->focused == context) {
        result = end_session(context);
        if (result == IME_OK) {
            runtime->focused = NULL;
            backend_focus_changed(context, false);
        }
    }
    return result;
}

ime_result ime_context_reset(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result == IME_OK && runtime->focused == context) {
        result = end_session(context);
        if (result == IME_OK) {
            backend_focus_changed(context, true);
        }
    }
    return result;
}

static ime_result commit_preedit(ime_context *context)
{
    ime_document_info document;
    ime_result result = ime_get_document(context, &document);
    if (result != IME_OK) {
        return result;
    }
    /* Applying the transaction releases the preedit storage, so copy first. */
    const size_t length = context->preedit.text.length;
    const ime_range range = context->preedit.replacement;
    char *text = malloc(length);
    if (text == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    memcpy(text, context->preedit.text.text, length);
    const uint64_t cursor = range.start + length;
    const ime_edit edits[] = {
        {.type = IME_EDIT_CLEAR_PREEDIT},
        {.type = IME_EDIT_REPLACE, .data.replace = {range, {text, length}}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {cursor, cursor}}
    };
    const ime_transaction transaction = {document.revision, edits, 3};
    result = ime_apply(context, context->generation, &transaction);
    free(text);
    return result;
}

ime_result ime_context_commit(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result == IME_OK && runtime->focused == context && ime_has_preedit(context) &&
        context->preedit.text.length != 0) {
        result = commit_preedit(context);
    }
    return result == IME_OK ? ime_context_reset(context) : result;
}

ime_result ime_context_notify_text_changed(ime_context *context)
{
    return ime_context_reset(context);
}

ime_result ime_context_notify_layout_changed(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    ime_result result = ime_check_mutation(runtime);
    if (result == IME_OK && runtime->ops->layout_changed != NULL) {
        ++runtime->native_depth;
        runtime->ops->layout_changed(context);
        --runtime->native_depth;
    }
    return result;
}

ime_result ime_context_destroy(ime_context *context)
{
    if (context == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    ime_result result = ime_context_blur(context);
    if (result != IME_OK) {
        return result;
    }
    ime_surface *surface = context->surface;
    ime_runtime *runtime = surface->runtime;
    if (runtime->ops->release_context != NULL) {
        ++runtime->native_depth;
        runtime->ops->release_context(context);
        --runtime->native_depth;
    }
    --surface->context_count;
    free(context->preedit_storage);
    free(context);
    return IME_OK;
}

ime_capabilities ime_context_get_capabilities(const ime_context *context)
{
    if (context == NULL) {
        return 0;
    }
    const ime_backend_ops *ops = context->surface->runtime->ops;
    return ops->capabilities != NULL ? ops->capabilities(context) : 0;
}
