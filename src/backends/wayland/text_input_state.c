#include "text_input_state.h"
#include "../../core/unicode.h"

#include <string.h>

static ime_range ordered(ime_selection selection)
{
    if (selection.anchor <= selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

ime_result ime_wayland_get_surrounding(ime_context *context, ime_wayland_surrounding *out)
{
    if (context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return IME_UNSUPPORTED;
    }
    if (!ime_is_focused(context)) {
        return IME_STALE;
    }
    ime_document_info document;
    ime_result result = ime_get_document(context, &document);
    if (result != IME_OK) {
        return result;
    }
    ime_selection selection = document.selection;
    if (ime_has_preedit(context)) {
        if (context->preedit_revision != document.revision ||
            context->preedit.replacement.start != context->preedit.replacement.end) {
            return IME_STALE;
        }
        selection.anchor = context->preedit.replacement.start;
        selection.cursor = selection.anchor;
    }
    const ime_range selected = ordered(selection);
    const uint64_t selected_length = selected.end - selected.start;
    if (selected_length > IME_WAYLAND_SURROUNDING_LIMIT) {
        return IME_UNSUPPORTED;
    }

    const uint64_t left = (IME_WAYLAND_SURROUNDING_LIMIT - selected_length) / 2;
    uint64_t start = selected.start > left ? selected.start - left : 0;
    const uint64_t available = document.length - start;
    uint64_t end = start + (available < IME_WAYLAND_SURROUNDING_LIMIT
        ? available : IME_WAYLAND_SURROUNDING_LIMIT);
    if (end == document.length && end > IME_WAYLAND_SURROUNDING_LIMIT) {
        start = end - IME_WAYLAND_SURROUNDING_LIMIT;
    }
    /* Include three trailing bytes so a cut in a four-byte scalar can be detected. */
    char window[IME_WAYLAND_SURROUNDING_LIMIT + 3];
    const uint64_t tail = document.length - end;
    result = ime_read_document(context, document.revision,
        (ime_range){start, end + (tail < 3 ? tail : 3)}, window);
    if (result != IME_OK) {
        return result;
    }
    const uint64_t base = start;
    while (start < end && ime_utf8_is_continuation((unsigned char)window[start - base])) {
        ++start;
    }
    if (end < document.length) {
        while (end > start && ime_utf8_is_continuation((unsigned char)window[end - base])) {
            --end;
        }
    }
    if (start > selected.start || end < selected.end) {
        return IME_INVALID_TEXT;
    }

    const ime_string text = {window + (start - base), (size_t)(end - start)};
    if (!ime_utf8_validate(text) || memchr(text.text, '\0', text.length) != NULL) {
        return IME_INVALID_TEXT;
    }
    memcpy(out->text, text.text, text.length);
    out->text[text.length] = '\0';
    out->document_range = (ime_range){start, end};
    out->selection = (ime_selection){selection.anchor - start, selection.cursor - start};
    out->revision = document.revision;
    out->generation = context->generation;
    return IME_OK;
}

ime_result ime_wayland_apply_done(ime_context *context, const ime_wayland_surrounding *sent,
    const ime_wayland_pending *pending, uint32_t serial, uint32_t sent_commits, bool *update_state)
{
    *update_state = false;
    if (!ime_is_focused(context) || context->generation != sent->generation) {
        return IME_STALE;
    }
    ime_document_info document;
    ime_result result = ime_get_document(context, &document);
    if (result != IME_OK) {
        return result;
    }
    if (document.revision != sent->revision) {
        return IME_STALE;
    }
    const uint64_t width = sent->document_range.end - sent->document_range.start;
    const ime_range relative = ordered(sent->selection);
    if (relative.end > width || pending->before_length > relative.start ||
        pending->after_length > width - relative.end) {
        return IME_INVALID_ARGUMENT;
    }

    const uint64_t base = sent->document_range.start;
    const ime_range selected = {base + relative.start, base + relative.end};
    const uint64_t start = selected.start - pending->before_length;
    const uint64_t end = selected.end + pending->after_length;
    const bool new_mark = pending->preedit.length != 0;
    ime_selection selection = {base + sent->selection.anchor, base + sent->selection.cursor};
    ime_edit edits[5];
    size_t count = 0;
    if (ime_has_preedit(context)) {
        edits[count++] = (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT};
    }
    if (pending->has_commit || (new_mark && selected.start != selected.end)) {
        const ime_string commit = pending->has_commit ? pending->commit : (ime_string){0};
        if (commit.length > UINT64_MAX - start) {
            return IME_OVERFLOW;
        }
        edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE, .data.replace = {{start, end}, commit}};
        selection = (ime_selection){start + commit.length, start + commit.length};
        edits[count++] = (ime_edit){.type = IME_EDIT_SET_SELECTION, .data.selection = selection};
    } else if (pending->before_length != 0 || pending->after_length != 0) {
        if (pending->after_length != 0) {
            edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE, .data.replace.range = {selected.end, end}};
        }
        if (pending->before_length != 0) {
            edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE, .data.replace.range = {start, selected.start}};
        }
        selection.anchor -= pending->before_length;
        selection.cursor -= pending->before_length;
        edits[count++] = (ime_edit){.type = IME_EDIT_SET_SELECTION, .data.selection = selection};
    }

    if (new_mark) {
        const bool hidden = pending->cursor_begin == -1 && pending->cursor_end == -1;
        if (!hidden && (pending->cursor_begin < 0 || pending->cursor_end < 0)) {
            return IME_INVALID_ARGUMENT;
        }
        const ime_selection cursor = hidden ? (ime_selection){0, 0} :
            (ime_selection){(uint64_t)pending->cursor_begin, (uint64_t)pending->cursor_end};
        const ime_range replacement = {selection.cursor, selection.cursor};
        edits[count++] = (ime_edit){.type = IME_EDIT_SET_PREEDIT,
            .data.preedit = {pending->preedit, replacement, cursor, !hidden}};
    }
    if (count != 0) {
        const ime_transaction transaction = {sent->revision, edits, count};
        result = ime_apply(context, sent->generation, &transaction);
    }
    *update_state = result == IME_OK && serial == sent_commits;
    return result;
}
