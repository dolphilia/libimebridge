#include "document.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "line %d: %s\n", __LINE__, #expression); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

int main(void)
{
    const char initial[] = "A😀B";
    const char reading[] = "にほん";
    const char committed[] = "日本";
    ime_demo_document document;
    CHECK(ime_demo_document_init(&document, initial, (ime_selection){1, 5}) == IME_OK);

    ime_demo_snapshot undo;
    const ime_edit mark = {.type = IME_EDIT_SET_PREEDIT, .data.preedit = {
        .text = {reading, sizeof(reading) - 1}, .replacement = {1, 5},
        .selection = {sizeof(reading) - 1, sizeof(reading) - 1}, .selection_visible = 1,
    }};
    const ime_transaction preedit = {.base_revision = 0, .edits = &mark, .edit_count = 1};
    CHECK(ime_demo_document_apply(&document, &preedit, &undo) == IME_OK);
    CHECK(!undo.text.bytes && document.revision == 0 && document.commits == 0);
    CHECK(strcmp(document.committed.text.bytes, initial) == 0);
    ime_demo_text visible;
    CHECK(ime_demo_document_visible(&document, &visible) == IME_OK);
    CHECK(strcmp(visible.bytes, "AにほんB") == 0);
    free(visible.bytes);

    const ime_edit replace = {.type = IME_EDIT_REPLACE, .data.replace = {
        .range = {1, 5}, .text = {committed, sizeof(committed) - 1},
    }};
    const ime_edit invalid_edits[] = {replace, {.type = IME_EDIT_SET_PREEDIT}, {.type = UINT32_MAX}};
    const ime_transaction invalid = {.base_revision = 0, .edits = invalid_edits, .edit_count = 3};
    CHECK(ime_demo_document_apply(&document, &invalid, &undo) == IME_INVALID_ARGUMENT);
    CHECK(strcmp(document.committed.text.bytes, initial) == 0 && strcmp(document.preedit.bytes, reading) == 0);
    CHECK(!undo.text.bytes && document.revision == 0 && document.commits == 0);

    const ime_edit commit_edits[] = {
        replace, {.type = IME_EDIT_CLEAR_PREEDIT},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {sizeof(committed), sizeof(committed)}},
    };
    const ime_transaction commit = {.base_revision = 0, .edits = commit_edits, .edit_count = 3};
    CHECK(ime_demo_document_apply(&document, &commit, &undo) == IME_OK);
    CHECK(strcmp(document.committed.text.bytes, "A日本B") == 0 && !document.preedit.bytes);
    CHECK(document.revision == 1 && document.commits == 1);
    CHECK(undo.selection.anchor == 1 && undo.selection.cursor == 5 && strcmp(undo.text.bytes, initial) == 0);
    char slice[sizeof(committed)] = {0};
    CHECK(ime_demo_document_get_text(&document, 0, (ime_range){1, sizeof(committed)}, slice) == IME_STALE);
    CHECK(ime_demo_document_get_text(&document, 1, (ime_range){1, sizeof(committed)}, slice) == IME_OK);
    CHECK(strcmp(slice, committed) == 0);

    ime_demo_snapshot redo;
    CHECK(ime_demo_document_restore(&document, (ime_string){undo.text.bytes, undo.text.length},
                                    undo.selection, &redo) == IME_OK);
    CHECK(strcmp(document.committed.text.bytes, initial) == 0 && strcmp(redo.text.bytes, "A日本B") == 0);
    CHECK(document.revision == 2 && document.committed.selection.cursor == 5);
    free(undo.text.bytes);
    free(redo.text.bytes);
    ime_demo_document_free(&document);
    return EXIT_SUCCESS;
}
