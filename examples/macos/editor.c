#include "editor.h"

#include <libcocoa/editor_view.h>
#include <libcocoa/text_layout.h>
#include <stdio.h>
#include <stdlib.h>

static const char initial_text[] = "A😀B\n\nこの欄では IME で入力できます。\n"
    "Tab またはクリックで入力欄を切り替えます。\n"
    "下へスクロールして候補表示の位置を確認できます。\n\n"
    "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n";

static const libcocoa_text_range unspecified = {LIBCOCOA_TEXT_NOT_FOUND, 0};

static ime_range sorted_selection(ime_selection selection)
{
    return selection.anchor <= selection.cursor ? (ime_range){selection.anchor, selection.cursor} :
        (ime_range){selection.cursor, selection.anchor};
}

libcocoa_text_range demo_editor_native_range(const demo_editor *editor, ime_range range)
{
    const size_t start = libcocoa_utf16_length(editor->visible.bytes, range.start);
    return (libcocoa_text_range){start, libcocoa_utf16_length(editor->visible.bytes, range.end) - start};
}

static uint64_t byte_at_character(const demo_editor *editor, size_t character)
{
    const libcocoa_text_range grapheme = libcocoa_string_grapheme(editor->visible_string, character);
    if (grapheme.location != LIBCOCOA_TEXT_NOT_FOUND) character = grapheme.location;
    return libcocoa_string_utf8_offset(editor->visible_string, character);
}

static void refresh(demo_editor *editor)
{
    ime_demo_text visible;
    if (ime_demo_document_visible(&editor->document, &visible) != IME_OK) abort();
    free(editor->visible.bytes);
    libcocoa_release(editor->visible_string);
    editor->visible = visible;
    editor->visible_string = libcocoa_retain(libcocoa_string_from_bytes(visible.bytes, visible.length));
    libcocoa_text_range underline = unspecified;
    const ime_demo_document *document = &editor->document;
    if (document->preedit.bytes) {
        const uint64_t start = document->replacement.start;
        underline = demo_editor_native_range(editor, (ime_range){start, start + document->preedit.length});
    }
    if (!libcocoa_text_layout_set_text(editor->layout, visible.bytes, visible.length, underline)) abort();
    libcocoa_editor_view_update(editor->view, true);
}

static double resize(void *context, double width)
{
    demo_editor *editor = context;
    return libcocoa_text_layout_resize(editor->layout, width);
}

static void draw(void *context, libcocoa_text_rect dirty)
{
    const demo_editor *editor = context;
    const ime_demo_document *document = &editor->document;
    ime_selection selection = document->committed.selection;
    if (document->preedit.bytes) {
        const uint64_t start = document->replacement.start;
        selection = (ime_selection){start + document->preedit_selection.anchor, start + document->preedit_selection.cursor};
    }
    const bool show_caret = libcocoa_editor_view_focused(editor->view, true) &&
        (!document->preedit.bytes || document->preedit_selection_visible);
    libcocoa_text_layout_draw(editor->layout, dirty, demo_editor_native_range(editor, sorted_selection(selection)),
                              libcocoa_editor_view_focused(editor->view, false), show_caret);
}

static bool focus(void *context, bool gained)
{
    demo_editor *editor = context;
    if (!editor->context) return true;
    return (gained ? ime_context_focus(editor->context) : ime_context_blur(editor->context)) == IME_OK;
}

static void geometry_changed(void *context)
{
    demo_editor *editor = context;
    if (editor->context) ime_context_notify_layout_changed(editor->context);
}

static void set_selection(demo_editor *editor, ime_selection selection)
{
    ime_demo_document_select(&editor->document, selection);
    ime_context_notify_text_changed(editor->context);
    libcocoa_editor_view_update(editor->view, false);
}

static uint64_t offset_at_point(const demo_editor *editor, double x, double y)
{
    libcocoa_editor_view_layout(editor->view);
    return byte_at_character(editor, libcocoa_text_layout_character(editor->layout, x, y));
}

static void click(void *context, double x, double y, bool extend)
{
    demo_editor *editor = context;
    ime_context_reset(editor->context);
    const uint64_t offset = offset_at_point(editor, x, y);
    set_selection(editor, (ime_selection){extend ? editor->document.committed.selection.anchor : offset, offset});
}

static void move_cursor(demo_editor *editor, bool right, bool extend)
{
    ime_context_reset(editor->context);
    const ime_demo_snapshot committed = editor->document.committed;
    const ime_selection selection = committed.selection;
    if (!extend && selection.anchor != selection.cursor) {
        const ime_range selected = sorted_selection(selection);
        const uint64_t next = right ? selected.end : selected.start;
        set_selection(editor, (ime_selection){next, next});
        return;
    }
    libcocoa_ref string = libcocoa_string_from_bytes(committed.text.bytes, committed.text.length);
    size_t cursor = libcocoa_utf16_length(committed.text.bytes, selection.cursor);
    if (right && cursor < libcocoa_string_utf16_length(string)) {
        const libcocoa_text_range next = libcocoa_string_grapheme(string, cursor);
        cursor = next.location + next.length;
    } else if (!right && cursor) {
        cursor = libcocoa_string_grapheme(string, cursor - 1).location;
    }
    const uint64_t next = libcocoa_string_utf8_offset(string, cursor);
    set_selection(editor, (ime_selection){extend ? selection.anchor : next, next});
}

void demo_editor_select_all(demo_editor *editor)
{
    ime_context_reset(editor->context);
    set_selection(editor, (ime_selection){0, editor->document.committed.text.length});
}

static void delete_backward(demo_editor *editor)
{
    ime_context_reset(editor->context);
    libcocoa_text_range selection = demo_editor_native_range(editor, sorted_selection(editor->document.committed.selection));
    if (!selection.length && selection.location) {
        selection = libcocoa_string_grapheme(editor->visible_string, selection.location - 1);
    }
    if (selection.length) libcocoa_text_input_insert(editor->input, libcocoa_string_from_utf8(""), selection);
}

static void command(void *context, libcocoa_edit_command action)
{
    demo_editor *editor = context;
    switch (action) {
        case LIBCOCOA_EDIT_LEFT: move_cursor(editor, false, false); break;
        case LIBCOCOA_EDIT_RIGHT: move_cursor(editor, true, false); break;
        case LIBCOCOA_EDIT_EXTEND_LEFT: move_cursor(editor, false, true); break;
        case LIBCOCOA_EDIT_EXTEND_RIGHT: move_cursor(editor, true, true); break;
        case LIBCOCOA_EDIT_SELECT_ALL: demo_editor_select_all(editor); break;
        case LIBCOCOA_EDIT_CANCEL: ime_context_reset(editor->context); break;
        case LIBCOCOA_EDIT_NEWLINE:
            libcocoa_text_input_insert(editor->input, libcocoa_string_from_utf8("\n"), unspecified);
            break;
        case LIBCOCOA_EDIT_DELETE_BACKWARD: delete_backward(editor); break;
    }
}

typedef struct {
    demo_editor *editor;
    ime_demo_snapshot snapshot;
} undo_action;

static void register_undo(demo_editor *editor, ime_demo_snapshot snapshot);

static void free_undo(void *context)
{
    undo_action *action = context;
    free(action->snapshot.text.bytes);
    free(action);
}

static void restore(void *context)
{
    const undo_action *action = context;
    demo_editor *editor = action->editor;
    ime_context_reset(editor->context);
    ime_demo_snapshot previous;
    const ime_demo_text text = action->snapshot.text;
    if (ime_demo_document_restore(&editor->document, (ime_string){text.bytes, text.length},
                                   action->snapshot.selection, &previous) != IME_OK) return;
    register_undo(editor, previous);
    ime_context_notify_text_changed(editor->context);
    refresh(editor);
}

static void register_undo(demo_editor *editor, ime_demo_snapshot snapshot)
{
    undo_action *action = malloc(sizeof(*action));
    if (!action) {
        free(snapshot.text.bytes);
        return;
    }
    *action = (undo_action){editor, snapshot};
    libcocoa_editor_view_register_undo(editor->view, restore, free_undo, action);
}

static ime_result get_document(void *context, ime_document_info *out)
{
    const demo_editor *editor = context;
    const ime_demo_document *document = &editor->document;
    *out = (ime_document_info){document->revision, document->committed.text.length, document->committed.selection};
    return IME_OK;
}

static ime_result get_text(void *context, uint64_t revision, ime_range range, char *out)
{
    const demo_editor *editor = context;
    return ime_demo_document_get_text(&editor->document, revision, range, out);
}

static ime_result edit_document(void *context, const ime_transaction *transaction, uint64_t *revision)
{
    demo_editor *editor = context;
    ime_demo_document *document = &editor->document;
    ime_demo_snapshot undo;
    const ime_result result = ime_demo_document_apply(document, transaction, &undo);
    if (result != IME_OK) return result;
    if (undo.text.bytes) register_undo(editor, undo);
    *revision = document->revision;
    refresh(editor);
    if (editor->trace) {
        libcocoa_ref source = libcocoa_text_input_copy_source(editor->input);
        const char *source_name = libcocoa_string_utf8(source);
        printf("editor=%s source=%s transaction=%zu marked-bytes=%zu commits=%zu revision=%llu\n", editor->tag,
               source_name ? source_name : "unknown", transaction->edit_count, document->preedit.length,
               document->commits, (unsigned long long)document->revision);
        fflush(stdout);
        libcocoa_release(source);
    }
    return IME_OK;
}

static ime_result text_rect(void *context, ime_range range, ime_range *actual, ime_rect *out)
{
    const demo_editor *editor = context;
    if (!editor->root || range.end > editor->visible.length) return IME_NO_LAYOUT;
    libcocoa_editor_view_layout(editor->view);
    const libcocoa_text_range characters = demo_editor_native_range(editor, range);
    libcocoa_text_range covered;
    libcocoa_text_rect box, root_box;
    if (!libcocoa_text_layout_first_rect(editor->layout, characters, &covered, &box) ||
        !libcocoa_editor_view_rect_in_root(editor->view, editor->root, box, &root_box)) return IME_NO_LAYOUT;
    *actual = (ime_range){range.start, covered.length ? byte_at_character(editor, covered.location + covered.length) : range.start};
    *out = (ime_rect){root_box.x, root_box.y, root_box.width, root_box.height};
    if (editor->trace) {
        printf("editor=%s layout=ok range=%llu:%llu rect=%.1f,%.1f,%.1f,%.1f\n", editor->tag,
               (unsigned long long)actual->start, (unsigned long long)actual->end, out->x, out->y, out->width, out->height);
        fflush(stdout);
    }
    return IME_OK;
}

static ime_result hit_test(void *context, ime_point point, uint64_t *out)
{
    const demo_editor *editor = context;
    double x, y;
    if (!libcocoa_editor_view_point_from_root(editor->view, editor->root, point.x, point.y, &x, &y)) return IME_NO_LAYOUT;
    *out = offset_at_point(editor, x, y);
    return IME_OK;
}

bool demo_editor_init(demo_editor *editor, const char *tag, bool trace)
{
    static const libcocoa_editor_view_callbacks callbacks = {resize, draw, focus, geometry_changed, click, command};
    editor->tag = tag;
    editor->trace = trace;
    if (ime_demo_document_init(&editor->document, initial_text, (ime_selection){1, 5}) != IME_OK) return false;
    editor->layout = libcocoa_text_layout_create(17, 12, 22);
    if (!editor->layout) return false;
    editor->scroll = libcocoa_editor_scroll_create(620, 250, &callbacks, editor, &editor->view);
    if (!editor->scroll) return false;
    libcocoa_editor_view_set_identifier(editor->view, tag);
    refresh(editor);
    return true;
}

ime_result demo_editor_connect(demo_editor *editor, ime_surface *surface, libcocoa_ref root)
{
    editor->root = root;
    const ime_client client = {
        .struct_size = sizeof(client), .userdata = editor, .get_document_info = get_document, .get_text = get_text,
        .apply_transaction = edit_document, .get_text_rect = text_rect, .hit_test = hit_test, .input_purpose = IME_INPUT_TEXT,
    };
    ime_result result = ime_context_create(surface, &client, &editor->context);
    if (result != IME_OK) return result;
    ime_macos_input_ref input;
    result = ime_macos_bind(editor->context, editor->view, &input);
    if (result == IME_OK) {
        editor->input = input;
        libcocoa_editor_view_input(editor->view, input);
    }
    return result;
}

void demo_editor_disconnect(demo_editor *editor)
{
    if (editor->context && ime_context_destroy(editor->context) != IME_OK) abort();
    editor->context = NULL;
    editor->input = NULL;
    editor->root = NULL;
    libcocoa_editor_view_invalidate(editor->view);
}

void demo_editor_free(demo_editor *editor)
{
    demo_editor_disconnect(editor);
    libcocoa_release(editor->scroll);
    libcocoa_release(editor->visible_string);
    libcocoa_release(editor->layout);
    free(editor->visible.bytes);
    ime_demo_document_free(&editor->document);
    *editor = (demo_editor){0};
}
