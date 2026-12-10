#include "ime_internal.h"
#include "text_input_state.h"
#include "tsf_lock.h"
#include "unicode.h"
#include "virtual_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)
#define TEXT(literal) ((ime_string){literal, sizeof(literal) - 1})

typedef struct {
    char text[6200];
    char preedit[32];
    ime_document_info info;
    size_t undo_count;
    size_t apply_count;
    size_t read_count;
    ime_context *reentry;
    bool reject;
} test_document;

static test_document selection_document(void)
{
    return (test_document){
        .text = "A😀B",
        .info = {.revision = 3, .length = sizeof("A😀B") - 1, .selection = {5, 1}}
    };
}

static ime_result get_info(void *userdata, ime_document_info *out)
{
    test_document *document = userdata;
    *out = document->info;
    return IME_OK;
}

static ime_result get_text(void *userdata, uint64_t revision, ime_range range, char *out)
{
    test_document *document = userdata;
    ++document->read_count;
    if (revision != document->info.revision || range.end > document->info.length) {
        return IME_STALE;
    }
    memcpy(out, document->text + range.start, (size_t)(range.end - range.start));
    return IME_OK;
}

static ime_result apply_transaction(void *userdata, const ime_transaction *transaction,
    uint64_t *revision)
{
    test_document *document = userdata;
    ++document->apply_count;
    if (document->reentry != NULL) {
        CHECK(ime_context_reset(document->reentry) == IME_BUSY);
        CHECK(ime_context_destroy(document->reentry) == IME_BUSY);
    }
    if (document->reject || transaction->base_revision != document->info.revision) {
        return IME_REJECTED;
    }

    test_document next = *document;
    bool changed_text = false;
    bool changed_selection = false;
    for (size_t index = 0; index < transaction->edit_count; ++index) {
        const ime_edit *edit = &transaction->edits[index];
        switch (edit->type) {
        case IME_EDIT_CLEAR_PREEDIT:
            next.preedit[0] = '\0';
            break;
        case IME_EDIT_SET_PREEDIT: {
            ime_string text = edit->data.preedit.text;
            CHECK(text.length < sizeof(next.preedit));
            memcpy(next.preedit, text.text, text.length);
            next.preedit[text.length] = '\0';
            break;
        }
        case IME_EDIT_REPLACE: {
            ime_range range = edit->data.replace.range;
            ime_string text = edit->data.replace.text;
            CHECK(range.end <= next.info.length);
            uint64_t length = next.info.length - (range.end - range.start) + text.length;
            CHECK(length < sizeof(next.text));
            memmove(next.text + range.start + text.length, next.text + range.end,
                (size_t)(next.info.length - range.end + 1));
            if (text.length != 0) {
                memcpy(next.text + range.start, text.text, text.length);
            }
            next.info.length = length;
            changed_text = true;
            break;
        }
        case IME_EDIT_SET_SELECTION:
            next.info.selection = edit->data.selection;
            changed_selection = true;
            break;
        default:
            CHECK(false);
        }
    }
    if (changed_text || changed_selection) {
        ++next.info.revision;
    }
    if (changed_text) {
        ++next.undo_count;
    }
    *document = next;
    *revision = next.info.revision;
    return IME_OK;
}

static ime_context *make_context(ime_surface *surface, test_document *document,
    ime_input_purpose purpose)
{
    ime_client client = {
        .struct_size = sizeof(client), .userdata = document, .get_document_info = get_info,
        .get_text = get_text, .apply_transaction = apply_transaction, .input_purpose = purpose
    };
    ime_context *context = NULL;
    CHECK(ime_context_create(surface, &client, &context) == IME_OK);
    return context;
}

static void test_unicode(void)
{
    const ime_string value = TEXT("あ😀A");
    const size_t bytes[] = {0, 3, 7, 8};
    const size_t units[] = {0, 1, 3, 4};
    for (size_t n = 0; n < sizeof(bytes) / sizeof(bytes[0]); ++n) {
        size_t offset;
        CHECK(ime_utf8_to_utf16_offset(value, bytes[n], &offset) && offset == units[n]);
        CHECK(ime_utf16_to_utf8_offset(value, units[n], &offset) && offset == bytes[n]);
    }
    size_t offset;
    CHECK(!ime_utf8_to_utf16_offset(value, 4, &offset));
    CHECK(!ime_utf16_to_utf8_offset(value, 2, &offset));
    CHECK(!ime_utf16_to_utf8_offset(value, SIZE_MAX, &offset));
    CHECK(ime_utf8_validate(TEXT("e\xcc\x81\0z")));
    CHECK(ime_utf8_validate((ime_string){NULL, 0}));
    CHECK(!ime_utf8_validate(TEXT("\xc0\xaf")));
    CHECK(!ime_utf8_validate(TEXT("\xed\xa0\x80")));
    CHECK(!ime_utf8_validate(TEXT("\xf4\x90\x80\x80")));
    CHECK(!ime_utf8_validate(TEXT("\xf0\x9f\x98")));
    char encoded[4];
    CHECK(ime_utf8_encode(0x1f600, encoded) == 4 && memcmp(encoded, "😀", 4) == 0);
    CHECK(ime_utf8_encode(0xd800, encoded) == 0);
}

static void test_transactions(ime_surface *surface)
{
    test_document document = selection_document();
    test_document second = selection_document();
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    ime_context *other = make_context(surface, &second, IME_INPUT_TEXT);
    CHECK(ime_surface_destroy(surface) == IME_BUSY);
    CHECK(ime_context_focus(context) == IME_OK);
    document.reentry = context;
    const ime_edit marked = {.type = IME_EDIT_SET_PREEDIT,
        .data.preedit = {TEXT("にほん"), {1, 5}, {9, 9}, 1}};
    const ime_transaction preedit = {3, &marked, 1};
    const uint64_t first_generation = context->generation;
    CHECK(ime_apply(context, first_generation, &preedit) == IME_OK);
    CHECK(ime_has_preedit(context));
    CHECK(strcmp(document.text, "A😀B") == 0 && strcmp(document.preedit, "にほん") == 0);
    CHECK(document.undo_count == 0 && document.info.revision == 3);
    CHECK(ime_context_reset(context) == IME_OK);
    CHECK(!ime_has_preedit(context) && document.preedit[0] == '\0');
    CHECK(strcmp(document.text, "A😀B") == 0 && document.undo_count == 0);
    CHECK(ime_apply(context, first_generation, &preedit) == IME_STALE);

    /* commit keeps the composed text. */
    test_document kept = selection_document();
    ime_context *committing = make_context(surface, &kept, IME_INPUT_TEXT);
    CHECK(ime_context_commit(NULL) == IME_INVALID_ARGUMENT);
    CHECK(ime_context_commit(committing) == IME_OK && kept.apply_count == 0);
    CHECK(ime_context_focus(committing) == IME_OK);
    CHECK(ime_context_commit(committing) == IME_OK && kept.apply_count == 0);
    CHECK(ime_apply(committing, committing->generation, &preedit) == IME_OK);
    kept.reject = true;
    CHECK(ime_context_commit(committing) == IME_REJECTED);
    CHECK(ime_has_preedit(committing) && strcmp(kept.text, "A😀B") == 0);
    kept.reject = false;
    CHECK(ime_context_commit(committing) == IME_OK);
    CHECK(!ime_has_preedit(committing) && kept.preedit[0] == '\0');
    CHECK(strcmp(kept.text, "AにほんB") == 0 && kept.undo_count == 1);
    CHECK(kept.info.selection.anchor == 10 && kept.info.selection.cursor == 10);
    CHECK(ime_context_destroy(committing) == IME_OK);
    CHECK(ime_context_focus(context) == IME_OK);

    const ime_edit commit_edits[] = {
        {.type = IME_EDIT_CLEAR_PREEDIT},
        {.type = IME_EDIT_REPLACE, .data.replace = {{1, 5}, TEXT("日本")}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {7, 7}}
    };
    const ime_transaction commit = {3, commit_edits, 3};
    CHECK(ime_apply(context, context->generation, &preedit) == IME_OK);
    document.reject = true;
    CHECK(ime_apply(context, context->generation, &commit) == IME_REJECTED);
    CHECK(ime_has_preedit(context) && strcmp(document.text, "A😀B") == 0);
    document.reject = false;
    CHECK(ime_apply(context, context->generation, &commit) == IME_OK);
    CHECK(!ime_has_preedit(context) && strcmp(document.text, "A日本B") == 0);
    CHECK(document.info.selection.anchor == 7 && document.info.selection.cursor == 7);
    CHECK(document.undo_count == 1 && document.info.revision == 4);
    CHECK(ime_apply(context, context->generation, &commit) == IME_STALE);

    CHECK(ime_context_focus(other) == IME_OK);
    CHECK(ime_apply(context, context->generation, &preedit) == IME_STALE);
    CHECK(strcmp(second.text, "A😀B") == 0 && second.apply_count == 0);
    CHECK(ime_context_destroy(context) == IME_OK);
    CHECK(ime_context_destroy(other) == IME_OK);
}

static void test_sequential_ranges(ime_surface *surface)
{
    test_document document = selection_document();
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    CHECK(ime_context_focus(context) == IME_OK);
    ime_edit edits[] = {
        {.type = IME_EDIT_REPLACE, .data.replace = {{1, 5}, TEXT("あ")}},
        {.type = IME_EDIT_REPLACE, .data.replace = {{2, 4}, TEXT("X")}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {2, 2}}
    };
    const ime_transaction transaction = {3, edits, 3};
    CHECK(ime_apply(context, context->generation, &transaction) == IME_INVALID_TEXT);
    CHECK(document.apply_count == 0 && strcmp(document.text, "A😀B") == 0);
    edits[1].data.replace.range.start = 1;
    CHECK(ime_apply(context, context->generation, &transaction) == IME_OK);
    CHECK(strcmp(document.text, "AXB") == 0 && document.undo_count == 1);
    CHECK(ime_context_destroy(context) == IME_OK);
}

static void test_sensitive(ime_surface *surface)
{
    test_document document = selection_document();
    ime_context *context = make_context(surface, &document, IME_INPUT_SENSITIVE);
    CHECK(ime_context_focus(context) == IME_OK);
    char byte;
    CHECK(ime_read_document(context, 3, (ime_range){1, 2}, &byte) == IME_UNSUPPORTED);
    const ime_edit edits[] = {
        {.type = IME_EDIT_REPLACE, .data.replace = {{1, 5}, TEXT("x")}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {2, 2}}
    };
    const ime_transaction transaction = {3, edits, 2};
    CHECK(ime_apply(context, context->generation, &transaction) == IME_OK);
    CHECK(document.read_count == 0 && strcmp(document.text, "AxB") == 0);
    CHECK(ime_context_destroy(context) == IME_OK);
}

static void test_virtual_document(ime_surface *surface)
{
    test_document document = selection_document();
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    CHECK(ime_context_focus(context) == IME_OK);
    const ime_edit marked = {.type = IME_EDIT_SET_PREEDIT,
        .data.preedit = {TEXT("にほん"), {1, 5}, {0, 9}, 1}};
    const ime_transaction transaction = {document.info.revision, &marked, 1};
    CHECK(ime_apply(context, context->generation, &transaction) == IME_OK);
    ime_virtual_text visible;
    CHECK(ime_virtual_open(context, &visible) == IME_OK && visible.length == 11);
    char bytes[11];
    CHECK(ime_virtual_read(&visible, (ime_range){0, visible.length}, bytes) == IME_OK);
    CHECK(memcmp(bytes, "AにほんB", sizeof(bytes)) == 0);
    uint64_t offset;
    CHECK(ime_virtual_utf8_to_utf16(&visible, 10, &offset) == IME_OK && offset == 4);
    CHECK(ime_virtual_utf16_to_utf8(&visible, 2, &offset) == IME_OK && offset == 4);
    CHECK(ime_virtual_utf8_to_utf16(&visible, 2, &offset) == IME_INVALID_TEXT);
    ++document.info.revision;
    CHECK(ime_virtual_open(context, &visible) == IME_STALE);
    CHECK(ime_context_notify_text_changed(context) == IME_OK);
    CHECK(ime_virtual_open(context, &visible) == IME_OK && visible.length == document.info.length);
    CHECK(ime_context_destroy(context) == IME_OK);
}

static void test_wayland_done(ime_surface *surface)
{
    test_document document = {.text = "Aあ😀B", .info = {5, 9, {4, 4}}};
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    CHECK(ime_context_focus(context) == IME_OK);
    ime_wayland_surrounding sent;
    CHECK(ime_wayland_get_surrounding(context, &sent) == IME_OK);
    CHECK(strcmp(sent.text, "Aあ😀B") == 0 && sent.selection.cursor == 4);
    ime_wayland_pending pending = {.before_length = 3, .after_length = 4,
        .has_commit = true, .commit = TEXT("日本"), .preedit = TEXT("ご"), .cursor_begin = -1, .cursor_end = -1};
    CHECK(document.apply_count == 0);
    bool update_state = true;
    CHECK(ime_wayland_apply_done(context, &sent, &pending, 11, 12, &update_state) == IME_OK);
    CHECK(!update_state && document.apply_count == 1 && document.undo_count == 1);
    CHECK(strcmp(document.text, "A日本B") == 0 && strcmp(document.preedit, "ご") == 0);
    CHECK(context->preedit.replacement.start == 7 && context->preedit.selection_visible == 0);
    CHECK(ime_wayland_apply_done(context, &sent, &pending, 12, 12, &update_state) == IME_STALE);
    CHECK(ime_wayland_get_surrounding(context, &sent) == IME_OK);
    CHECK(strcmp(sent.text, "A日本B") == 0 && sent.selection.cursor == 7);
    pending = (ime_wayland_pending){0};
    CHECK(ime_wayland_apply_done(context, &sent, &pending, 12, 12, &update_state) == IME_OK);
    CHECK(update_state && !ime_has_preedit(context));
    CHECK(ime_context_reset(context) == IME_OK);
    CHECK(ime_wayland_apply_done(context, &sent, &pending, 12, 12, &update_state) == IME_STALE);
    CHECK(!update_state);
    CHECK(ime_context_destroy(context) == IME_OK);
}

static void test_wayland_surrounding(ime_surface *surface)
{
    test_document document = {.text = "A", .info = {8, 6001, {4001, 3997}}};
    for (size_t offset = 1; offset < document.info.length; offset += 4) {
        memcpy(document.text + offset, "😀", 4);
    }
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    CHECK(ime_context_focus(context) == IME_OK);
    ime_wayland_surrounding sent;
    CHECK(ime_wayland_get_surrounding(context, &sent) == IME_OK);
    CHECK(strlen(sent.text) <= 4000 && ime_utf8_validate((ime_string){sent.text, strlen(sent.text)}));
    CHECK(sent.document_range.start + sent.selection.anchor == 4001);
    CHECK(sent.document_range.start + sent.selection.cursor == 3997);
    document.info.selection = (ime_selection){1, 5001};
    ++document.info.revision;
    CHECK(ime_wayland_get_surrounding(context, &sent) == IME_UNSUPPORTED);

    document.info.selection = (ime_selection){1025, 1021};
    ++document.info.revision;
    ime_virtual_text visible;
    CHECK(ime_virtual_open(context, &visible) == IME_OK);
    uint64_t offset;
    CHECK(ime_virtual_utf8_to_utf16(&visible, 1025, &offset) == IME_OK && offset == 513);
    CHECK(ime_virtual_utf16_to_utf8(&visible, 513, &offset) == IME_OK && offset == 1025);
    CHECK(ime_virtual_utf8_to_utf16(&visible, 1024, &offset) == IME_INVALID_TEXT);
    CHECK(ime_context_destroy(context) == IME_OK);
}

static void test_tsf_lock(ime_surface *surface)
{
    test_document document = selection_document();
    ime_context *context = make_context(surface, &document, IME_INPUT_TEXT);
    CHECK(ime_context_focus(context) == IME_OK);
    ime_tsf_lock lock = {0};
    CHECK(!ime_tsf_has_access(&lock, IME_TSF_READ));
    CHECK(ime_tsf_request_lock(&lock, IME_TSF_READ, true) == IME_TSF_GRANTED);
    CHECK(ime_tsf_has_access(&lock, IME_TSF_READ) && !ime_tsf_has_access(&lock, IME_TSF_READWRITE));
    CHECK(ime_tsf_request_lock(&lock, IME_TSF_READWRITE, false) == IME_TSF_ASYNC);
    CHECK(ime_tsf_request_lock(&lock, IME_TSF_READWRITE, true) == IME_TSF_SYNC_DENIED);
    CHECK(ime_tsf_grant_pending(&lock) == IME_TSF_UNLOCKED);
    ime_tsf_end_grant(&lock);
    CHECK(ime_tsf_grant_pending(&lock) == IME_TSF_READWRITE);
    CHECK(ime_tsf_has_access(&lock, IME_TSF_READ) && ime_tsf_has_access(&lock, IME_TSF_READWRITE));

    const ime_edit edits[] = {
        {.type = IME_EDIT_REPLACE, .data.replace = {{1, 5}, TEXT("日本")}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {7, 7}}
    };
    const ime_transaction transaction = {document.info.revision, edits, 2};
    CHECK(ime_apply(context, context->generation, &transaction) == IME_OK);
    ime_document_info updated;
    char bytes[8];
    CHECK(ime_get_document(context, &updated) == IME_OK && updated.length == sizeof(bytes));
    CHECK(ime_read_document(context, updated.revision, (ime_range){0, updated.length}, bytes) == IME_OK);
    CHECK(memcmp(bytes, "A日本B", sizeof(bytes)) == 0);
    ime_tsf_end_grant(&lock);
    CHECK(!ime_tsf_has_access(&lock, IME_TSF_READ));
    CHECK(ime_tsf_grant_pending(&lock) == IME_TSF_UNLOCKED);
    CHECK(ime_context_destroy(context) == IME_OK);
}

int main(void)
{
    test_unicode();
    const ime_config config = {sizeof(config), IME_BACKEND_NONE};
    ime_runtime *runtime;
    ime_surface *surface;
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    CHECK(ime_surface_create(runtime, &surface) == IME_OK);
    CHECK(ime_runtime_destroy(runtime) == IME_BUSY);
    test_transactions(surface);
    test_sequential_ranges(surface);
    test_sensitive(surface);
    test_virtual_document(surface);
    test_wayland_done(surface);
    test_wayland_surrounding(surface);
    test_tsf_lock(surface);
    CHECK(ime_surface_destroy(surface) == IME_OK);
    CHECK(ime_runtime_destroy(runtime) == IME_OK);
    return EXIT_SUCCESS;
}
