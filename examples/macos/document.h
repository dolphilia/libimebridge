#ifndef IME_DEMO_DOCUMENT_H
#define IME_DEMO_DOCUMENT_H

#include <ime/ime_types.h>
#include <stdbool.h>

typedef struct {
    char *bytes;
    size_t length;
} ime_demo_text;

typedef struct {
    ime_demo_text text;
    ime_selection selection;
} ime_demo_snapshot;

typedef struct {
    ime_demo_snapshot committed;
    ime_demo_text preedit;
    ime_range replacement;
    ime_selection preedit_selection;
    bool preedit_selection_visible;
    uint64_t revision;
    size_t commits;
} ime_demo_document;

/* Owned text buffers use free(). A NULL preedit buffer means there is no
 * composition. Undo snapshots receive ownership of the old committed buffer. */
ime_result ime_demo_document_init(ime_demo_document *document, const char *initial_text, ime_selection selection);
void ime_demo_document_free(ime_demo_document *document);
void ime_demo_document_select(ime_demo_document *document, ime_selection selection);
ime_result ime_demo_document_get_text(const ime_demo_document *document, uint64_t revision,
                                      ime_range range, char *out);
ime_result ime_demo_document_visible(const ime_demo_document *document, ime_demo_text *out);
ime_result ime_demo_document_restore(ime_demo_document *document, ime_string text, ime_selection selection,
                                     ime_demo_snapshot *previous);
ime_result ime_demo_document_apply(ime_demo_document *document, const ime_transaction *transaction,
                                   ime_demo_snapshot *undo);

#endif
