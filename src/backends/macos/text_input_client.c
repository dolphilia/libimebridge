#include <ime/ime_macos.h>
#include <libcocoa/panels.h>
#include <libcocoa/text_input.h>

#include "../../core/ime_internal.h"
#include "../../core/unicode.h"
#include "../../core/virtual_text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

libcocoa_ref ime_macos_client_class(void);

static libcocoa_text_range missing_range(void)
{
    return (libcocoa_text_range){LIBCOCOA_TEXT_NOT_FOUND, 0};
}

static ime_range selection_range(ime_selection selection)
{
    if (selection.anchor <= selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

static bool native_to_virtual(const ime_virtual_text *text, libcocoa_text_range native, ime_range *out)
{
    return native.location != LIBCOCOA_TEXT_NOT_FOUND && native.length <= SIZE_MAX - native.location &&
        ime_virtual_utf16_to_utf8(text, native.location, &out->start) == IME_OK &&
        ime_virtual_utf16_to_utf8(text, (native.location + native.length), &out->end) == IME_OK;
}

static bool virtual_to_native(const ime_virtual_text *text, ime_range range, libcocoa_text_range *out)
{
    uint64_t start, end;
    if (range.start > range.end ||
        ime_virtual_utf8_to_utf16(text, range.start, &start) != IME_OK ||
        ime_virtual_utf8_to_utf16(text, range.end, &end) != IME_OK || end >= LIBCOCOA_TEXT_NOT_FOUND) {
        return false;
    }
    *out = (libcocoa_text_range){(size_t)start, (size_t)(end - start)};
    return true;
}

static bool query_range(const ime_virtual_text *text, libcocoa_text_range proposed, ime_range *out)
{
    if (proposed.location == LIBCOCOA_TEXT_NOT_FOUND) {
        return false;
    }
    const uint64_t start = proposed.location;
    const uint64_t end = proposed.length > UINT64_MAX - start ? UINT64_MAX : start + proposed.length;
    ime_result start_result = ime_virtual_utf16_to_utf8(text, start, &out->start);
    if (start_result == IME_INVALID_TEXT && start > 0) {
        start_result = ime_virtual_utf16_to_utf8(text, start - 1, &out->start);
    }
    if (start_result != IME_OK) {
        return false;
    }
    ime_result end_result = ime_virtual_utf16_to_utf8(text, end, &out->end);
    if (end_result == IME_INVALID_TEXT && end < UINT64_MAX) {
        end_result = ime_virtual_utf16_to_utf8(text, end + 1, &out->end);
    }
    if (end_result == IME_INVALID_ARGUMENT) {
        out->end = text->length;
        return true;
    }
    return end_result == IME_OK;
}

static ime_result apply_native_edits(ime_context *context, const ime_virtual_text *text,
    const ime_edit *edits, size_t count)
{
    const ime_transaction transaction = {text->document.revision, edits, count};
    return ime_apply(context, context->generation, &transaction);
}

static bool active(void *userdata)
{
    ime_context *context = userdata;
    return ime_is_focused(context) && context->surface->runtime->callback_depth == 0;
}

static bool has_mark(void *userdata)
{
    return ime_has_preedit(userdata);
}

static libcocoa_text_range marked_range(void *userdata)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    libcocoa_text_range range = missing_range();
    if (context != NULL && ime_has_preedit(context) && ime_virtual_open(context, &text) == IME_OK) {
        const uint64_t start = text.preedit.replacement.start;
        virtual_to_native(&text, (ime_range){start, start + text.preedit.text.length}, &range);
    }
    return range;
}

static libcocoa_text_range selected_range(void *userdata)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    libcocoa_text_range range = missing_range();
    if (context == NULL || ime_virtual_open(context, &text) != IME_OK) {
        return range;
    }
    ime_range selection = selection_range(text.document.selection);
    if (text.preedit.text.length != 0) {
        selection = selection_range(text.preedit.selection);
        selection.start += text.preedit.replacement.start;
        selection.end += text.preedit.replacement.start;
    }
    virtual_to_native(&text, selection, &range);
    return range;
}

static void set_mark(void *userdata, const char *bytes, size_t size,
                     libcocoa_text_range selected, libcocoa_text_range replace)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    if (ime_virtual_open(context, &text) != IME_OK) {
        return;
    }
    const ime_string incoming = {bytes, size};
    ime_selection selection = {0, 0};
    const bool visible = selected.location != LIBCOCOA_TEXT_NOT_FOUND;
    if (visible) {
        size_t start, end;
        if (selected.length > SIZE_MAX - selected.location ||
            !ime_utf16_to_utf8_offset(incoming, selected.location, &start) ||
            !ime_utf16_to_utf8_offset(incoming, (selected.location + selected.length), &end)) {
            return;
        }
        selection = (ime_selection){start, end};
    }

    ime_range target = selection_range(text.document.selection);
    ime_string marked = incoming;
    char *partial = NULL;
    if (text.preedit.text.length != 0) {
        target = text.preedit.replacement;
        if (replace.location != LIBCOCOA_TEXT_NOT_FOUND) {
            size_t start, end;
            ime_string old = text.preedit.text;
            if (replace.length > SIZE_MAX - replace.location ||
                !ime_utf16_to_utf8_offset(old, replace.location, &start) ||
                !ime_utf16_to_utf8_offset(old, (replace.location + replace.length), &end) ||
                incoming.length > SIZE_MAX - (old.length - (end - start))) {
                return;
            }
            const size_t length = old.length - (end - start) + incoming.length;
            if (length) {
                partial = malloc(length);
                if (!partial) {
                    return;
                }
                if (start) memcpy(partial, old.text, start);
                if (incoming.length) memcpy(partial + start, incoming.text, incoming.length);
                if (end < old.length) {
                    memcpy(partial + start + incoming.length, old.text + end, old.length - end);
                }
            }
            marked = (ime_string){partial, length};
            selection.anchor += start;
            selection.cursor += start;
        }
    }

    if (marked.length == 0 && text.preedit.text.length == 0) {
        return;
    }
    const ime_edit edit = marked.length == 0 ? (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT} :
        (ime_edit){.type = IME_EDIT_SET_PREEDIT,
            .data.preedit = {marked, target, selection, visible}};
    apply_native_edits(context, &text, &edit, 1);
    free(partial);
}

static void insert(void *userdata, const char *bytes, size_t size,
                   libcocoa_text_range replacement)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    if (ime_virtual_open(context, &text) != IME_OK) {
        return;
    }

    ime_edit edits[4];
    size_t count = 0;
    ime_range target = selection_range(text.document.selection);
    const bool marked = text.preedit.text.length != 0;
    if (replacement.location != LIBCOCOA_TEXT_NOT_FOUND && !native_to_virtual(&text, replacement, &target)) {
        return;
    }
    if (marked) {
        edits[count++] = (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT};
        const ime_range original = text.preedit.replacement;
        if (replacement.location == LIBCOCOA_TEXT_NOT_FOUND ||
            (target.start == original.start && target.end == original.start + text.preedit.text.length)) {
            target = original;
        } else {
            /* Materialize the visible mark before editing a different range in that view. */
            edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE,
                .data.replace = {original, text.preedit.text}};
        }
    }
    if (size > UINT64_MAX - target.start) {
        return;
    }
    const uint64_t cursor = target.start + size;
    edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE,
        .data.replace = {target, {bytes, size}}};
    edits[count++] = (ime_edit){.type = IME_EDIT_SET_SELECTION, .data.selection = {cursor, cursor}};
    apply_native_edits(context, &text, edits, count);
}

static void unmark(void *userdata)
{
    ime_context *context = userdata;
    if (ime_has_preedit(context)) {
        ime_string text = context->preedit.text;
        char *copy = malloc(text.length);
        if (copy) {
            memcpy(copy, text.text, text.length);
            insert(context, copy, text.length, missing_range());
            free(copy);
        }
    }
}

static libcocoa_ref substring(void *userdata, libcocoa_text_range proposed, libcocoa_text_range *actual)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    ime_range span;
    libcocoa_text_range native;
    if (ime_virtual_open(context, &text) != IME_OK ||
        !query_range(&text, proposed, &span) || !virtual_to_native(&text, span, &native) ||
        span.end - span.start > SIZE_MAX) {
        return NULL;
    }
    const size_t length = (size_t)(span.end - span.start);
    char *bytes = malloc(length ? length : 1);
    if (!bytes) return NULL;
    libcocoa_ref string = NULL;
    if (ime_virtual_read(&text, span, bytes) == IME_OK) {
        string = libcocoa_string_from_bytes(bytes, length);
        if (string) *actual = native;
    }
    free(bytes);
    return string;
}

static bool text_rect(void *userdata, libcocoa_text_range range, libcocoa_text_range *actual,
                      libcocoa_text_rect *result)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    ime_range requested, covered;
    ime_rect rect;
    if (ime_virtual_open(context, &text) != IME_OK || !query_range(&text, range, &requested) ||
        ime_get_rect(context, requested, &covered, &rect) != IME_OK ||
        !virtual_to_native(&text, covered, actual) ||
        !isfinite(rect.x) || !isfinite(rect.y) || !isfinite(rect.width) || !isfinite(rect.height) ||
        rect.height < 0) {
        return false;
    }
    *result = (libcocoa_text_rect){rect.x, rect.y, rect.width, rect.height};
    return true;
}

static size_t text_index(void *userdata, double x, double y)
{
    ime_context *context = userdata;
    ime_virtual_text text;
    uint64_t offset, units;
    if (ime_virtual_open(context, &text) != IME_OK ||
        ime_hit_test(context, (ime_point){x, y}, &offset) != IME_OK ||
        ime_virtual_utf8_to_utf16(&text, offset, &units) != IME_OK ||
        units >= LIBCOCOA_TEXT_NOT_FOUND) {
        return LIBCOCOA_TEXT_NOT_FOUND;
    }
    return (size_t)units;
}

static ime_result check_main_thread(const ime_runtime *runtime)
{
    (void)runtime;
    return libcocoa_is_main_thread() ? IME_OK : IME_WRONG_THREAD;
}

static void release_surface(ime_surface *surface)
{
    libcocoa_release(surface->native);
}

static void release_context(ime_context *context)
{
    libcocoa_ref client = context->native;
    context->native = NULL;
    libcocoa_text_input_detach(client);
    libcocoa_release(client);
}

static void discard(ime_context *context)
{
    libcocoa_text_input_discard(context->native);
}

static void layout_changed(ime_context *context)
{
    libcocoa_text_input_layout_changed(context->native);
}

static ime_capabilities capabilities(const ime_context *context)
{
    if (context->native == NULL) {
        return 0;
    }
    ime_capabilities caps = IME_CAP_PREEDIT | IME_CAP_REPLACE_TEXT | IME_CAP_NATIVE_CANDIDATE_UI |
        IME_CAP_SURROUNDING_TEXT;
    if (context->client.get_text_rect != NULL) {
        caps |= IME_CAP_CANDIDATE_POSITION;
        if (context->client.hit_test != NULL) {
            caps |= IME_CAP_TEXT_GEOMETRY;
        }
    }
    return caps;
}

const ime_backend_ops ime_macos_ops = {
    .check_thread = check_main_thread, .release_surface = release_surface,
    .release_context = release_context, .discard = discard, .layout_changed = layout_changed,
    .capabilities = capabilities
};

ime_result ime_macos_attach(ime_runtime *runtime, ime_macos_view_ref root, ime_surface **out)
{
    if (out == NULL) return IME_INVALID_ARGUMENT;
    *out = NULL;
    if (runtime == NULL || root == NULL) return IME_INVALID_ARGUMENT;
    if (runtime->ops != &ime_macos_ops) return IME_UNSUPPORTED;
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) return result;
    libcocoa_ref weak = libcocoa_weak_create(root);
    if (!weak) return IME_OUT_OF_MEMORY;
    result = ime_create_surface(runtime, weak, out);
    if (result != IME_OK) libcocoa_release(weak);
    return result;
}

ime_result ime_macos_bind(ime_context *context, ime_macos_view_ref view, ime_macos_input_ref *out)
{
    if (out == NULL) return IME_INVALID_ARGUMENT;
    *out = NULL;
    if (context == NULL || view == NULL) return IME_INVALID_ARGUMENT;
    ime_runtime *runtime = context->surface->runtime;
    if (runtime->ops != &ime_macos_ops || context->client.input_purpose == IME_INPUT_SENSITIVE)
        return IME_UNSUPPORTED;
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) return result;
    if (context->native != NULL) return IME_BUSY;

    libcocoa_ref root = libcocoa_weak_lock(context->surface->native);
    if (!libcocoa_view_contains(root, view)) {
        libcocoa_release(root);
        return IME_INVALID_ARGUMENT;
    }
    static const libcocoa_text_client callbacks = {
        .active = active, .has_mark = has_mark, .marked_range = marked_range,
        .selected_range = selected_range, .set_mark = set_mark, .insert = insert,
        .unmark = unmark, .substring = substring, .rect = text_rect, .index = text_index
    };
    libcocoa_ref client_class = ime_macos_client_class();
    libcocoa_ref client = client_class ? libcocoa_text_input_create(client_class, root, view, &callbacks, context) : NULL;
    libcocoa_release(root);
    if (!client) return IME_OUT_OF_MEMORY;
    context->native = client;
    *out = client;
    return IME_OK;
}
