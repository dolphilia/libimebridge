#include "document.h"

#include <stdlib.h>
#include <string.h>

static ime_string text_view(ime_demo_text text)
{
    return (ime_string){text.bytes, text.length};
}

static ime_result replace_text(ime_string source, ime_range range, ime_string insert, ime_demo_text *out)
{
    if (range.start > range.end || range.end > source.length || (insert.length && !insert.text)) {
        return IME_INVALID_ARGUMENT;
    }
    const size_t start = (size_t)range.start;
    const size_t end = (size_t)range.end;
    const size_t retained = source.length - (end - start);
    if (insert.length >= SIZE_MAX - retained) return IME_OVERFLOW;
    const size_t length = retained + insert.length;
    char *bytes = malloc(length + 1);
    if (!bytes) return IME_OUT_OF_MEMORY;
    if (start) memcpy(bytes, source.text, start);
    if (insert.length) memcpy(bytes + start, insert.text, insert.length);
    if (end < source.length) memcpy(bytes + start + insert.length, source.text + end, source.length - end);
    bytes[length] = '\0';
    *out = (ime_demo_text){bytes, length};
    return IME_OK;
}

static ime_result copy_text(ime_string text, ime_demo_text *out)
{
    return replace_text((ime_string){0}, (ime_range){0}, text, out);
}

ime_result ime_demo_document_init(ime_demo_document *document, const char *initial_text, ime_selection selection)
{
    *document = (ime_demo_document){.committed.selection = selection};
    return copy_text((ime_string){initial_text, strlen(initial_text)}, &document->committed.text);
}

void ime_demo_document_free(ime_demo_document *document)
{
    free(document->committed.text.bytes);
    free(document->preedit.bytes);
}

void ime_demo_document_select(ime_demo_document *document, ime_selection selection)
{
    document->committed.selection = selection;
    ++document->revision;
}

ime_result ime_demo_document_get_text(const ime_demo_document *document, uint64_t revision,
                                      ime_range range, char *out)
{
    if (revision != document->revision || range.start > range.end || range.end > document->committed.text.length) {
        return IME_STALE;
    }
    if (range.end > range.start) memcpy(out, document->committed.text.bytes + range.start, range.end - range.start);
    return IME_OK;
}

ime_result ime_demo_document_visible(const ime_demo_document *document, ime_demo_text *out)
{
    const ime_string committed = text_view(document->committed.text);
    if (!document->preedit.bytes) return copy_text(committed, out);
    return replace_text(committed, document->replacement, text_view(document->preedit), out);
}

ime_result ime_demo_document_restore(ime_demo_document *document, ime_string text, ime_selection selection,
                                     ime_demo_snapshot *previous)
{
    ime_demo_text restored;
    const ime_result result = copy_text(text, &restored);
    if (result != IME_OK) return result;
    *previous = document->committed;
    document->committed = (ime_demo_snapshot){restored, selection};
    ++document->revision;
    return IME_OK;
}

ime_result ime_demo_document_apply(ime_demo_document *document, const ime_transaction *transaction,
                                   ime_demo_snapshot *undo)
{
    if (document->revision != transaction->base_revision) return IME_STALE;
    *undo = (ime_demo_snapshot){0};
    ime_demo_document edited = *document;
    ime_result result = IME_OK;
    for (size_t i = 0; result == IME_OK && i < transaction->edit_count; ++i) {
        const ime_edit *edit = &transaction->edits[i];
        switch (edit->type) {
        case IME_EDIT_REPLACE: {
            ime_demo_text next;
            result = replace_text(text_view(edited.committed.text), edit->data.replace.range,
                                  edit->data.replace.text, &next);
            if (result == IME_OK) {
                if (edited.committed.text.bytes != document->committed.text.bytes) free(edited.committed.text.bytes);
                edited.committed.text = next;
            }
            break;
        }
        case IME_EDIT_SET_SELECTION:
            edited.committed.selection = edit->data.selection;
            break;
        case IME_EDIT_SET_PREEDIT: {
            const ime_preedit preedit = edit->data.preedit;
            ime_demo_text next;
            result = copy_text(preedit.text, &next);
            if (result == IME_OK) {
                if (edited.preedit.bytes != document->preedit.bytes) free(edited.preedit.bytes);
                edited.preedit = next;
                edited.replacement = preedit.replacement;
                edited.preedit_selection = preedit.selection;
                edited.preedit_selection_visible = preedit.selection_visible != 0;
            }
            break;
        }
        case IME_EDIT_CLEAR_PREEDIT:
            if (edited.preedit.bytes != document->preedit.bytes) free(edited.preedit.bytes);
            edited.preedit = (ime_demo_text){0};
            break;
        default:
            result = IME_INVALID_ARGUMENT;
        }
    }
    const bool replaced = edited.committed.text.bytes != document->committed.text.bytes;
    const bool preedit_changed = edited.preedit.bytes != document->preedit.bytes;
    if (result != IME_OK) {
        if (replaced) free(edited.committed.text.bytes);
        if (preedit_changed) free(edited.preedit.bytes);
        return result;
    }
    if (replaced) {
        *undo = document->committed;
        ++edited.commits;
    }
    if (replaced || edited.committed.selection.anchor != document->committed.selection.anchor ||
        edited.committed.selection.cursor != document->committed.selection.cursor) {
        ++edited.revision;
    }
    if (preedit_changed) free(document->preedit.bytes);
    *document = edited;
    return IME_OK;
}
