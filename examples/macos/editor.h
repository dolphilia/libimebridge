#ifndef IME_DEMO_EDITOR_H
#define IME_DEMO_EDITOR_H

#include <ime/ime_macos.h>
#include <libcocoa/text_input.h>
#include "document.h"

typedef struct {
    ime_demo_document document;
    ime_demo_text visible;
    ime_context *context;
    libcocoa_ref root;
    libcocoa_ref scroll;
    libcocoa_ref view;
    libcocoa_ref input;
    libcocoa_ref layout;
    libcocoa_ref visible_string;
    const char *tag;
    bool trace;
} demo_editor;

bool demo_editor_init(demo_editor *editor, const char *tag, bool trace);
ime_result demo_editor_connect(demo_editor *editor, ime_surface *surface, libcocoa_ref root);
void demo_editor_disconnect(demo_editor *editor);
void demo_editor_free(demo_editor *editor);
void demo_editor_select_all(demo_editor *editor);
libcocoa_text_range demo_editor_native_range(const demo_editor *editor, ime_range range);

#endif
