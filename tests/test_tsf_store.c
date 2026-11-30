#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <msctf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tsf_store.h"

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "TSF store test failed: %s at line %d\n", #condition, __LINE__); \
        exit(1); \
    } \
} while (0)

typedef struct {
    char text[64];
    ime_document_info info;
    ime_context *context;
    unsigned changes;
} document;

typedef struct {
    ITextStoreACPSink iface;
    ULONG refs;
    ITextStoreACP *store;
    document *doc;
    unsigned grants;
    bool composition;
    bool cancel;
} test_sink;

static ime_result describe(void *data, ime_document_info *out)
{
    *out = ((document *)data)->info;
    return IME_OK;
}

static ime_result read_doc(void *data, uint64_t revision, ime_range range, char *out)
{
    const document *doc = data;
    CHECK(revision == doc->info.revision && range.start <= range.end && range.end <= doc->info.length);
    memcpy(out, doc->text + range.start, (size_t)(range.end - range.start));
    return IME_OK;
}

static ime_result apply(void *data, const ime_transaction *transaction, uint64_t *revision)
{
    document *doc = data;
    CHECK(ime_context_reset(doc->context) == IME_BUSY);
    CHECK(transaction->base_revision == doc->info.revision);
    bool changed = false;
    for (size_t i = 0; i < transaction->edit_count; ++i) {
        const ime_edit *edit = &transaction->edits[i];
        if (edit->type == IME_EDIT_REPLACE) {
            const ime_range range = edit->data.replace.range;
            const ime_string text = edit->data.replace.text;
            const size_t tail = (size_t)(doc->info.length - range.end);
            const size_t length = (size_t)range.start + text.length + tail;
            CHECK(length < sizeof(doc->text));
            memmove(doc->text + range.start + text.length, doc->text + range.end, tail + 1);
            if (text.length != 0) {
                memcpy(doc->text + range.start, text.text, text.length);
            }
            doc->info.length = length;
            changed = true;
        } else if (edit->type == IME_EDIT_SET_SELECTION) {
            doc->info.selection = edit->data.selection;
            changed = true;
        } else {
            CHECK(edit->type == IME_EDIT_SET_PREEDIT || edit->type == IME_EDIT_CLEAR_PREEDIT);
        }
    }
    doc->changes += changed;
    doc->info.revision += changed;
    *revision = doc->info.revision;
    return IME_OK;
}

static ULONG STDMETHODCALLTYPE sink_add_ref(ITextStoreACPSink *iface)
{
    return ++((test_sink *)iface)->refs;
}

static ULONG STDMETHODCALLTYPE sink_release(ITextStoreACPSink *iface)
{
    return --((test_sink *)iface)->refs;
}

static HRESULT STDMETHODCALLTYPE sink_query(ITextStoreACPSink *iface, REFIID iid, void **out)
{
    if (out == NULL) {
        return E_POINTER;
    }
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_ITextStoreACPSink)) {
        return E_NOINTERFACE;
    }
    sink_add_ref(iface);
    *out = iface;
    return S_OK;
}

static void composition_lock(test_sink *sink)
{
    ITextStoreACP *store = sink->store;
    const TS_SELECTION_ACP selected = {1, 3, {TS_AE_END, FALSE}};
    CHECK(ITextStoreACP_SetSelection(store, 1, &selected) == S_OK);
    const WCHAR input[] = {0x5909, 0x63db};
    TS_TEXTCHANGE change;
    CHECK(ITextStoreACP_SetText(store, 0, 1, 3, input, 2, &change) == S_OK);
    CHECK(ime_has_preedit(sink->doc->context) && sink->doc->context->preedit.text.length == 6);
    CHECK(strcmp(sink->doc->text, "A\xe6\x97\xa5\xe6\x9c\xac" "B") == 0);
    if (sink->cancel) {
        CHECK(ITextStoreACP_SetText(store, 0, 1, 3, NULL, 0, &change) == S_OK);
        CHECK(!ime_has_preedit(sink->doc->context));
    }
    WCHAR text[8];
    ULONG count, run_count;
    LONG next;
    CHECK(ITextStoreACP_GetText(store, 0, -1, text, 8, &count, NULL, 0, &run_count, &next) == S_OK);
    if (sink->cancel) {
        CHECK(count == 2 && next == 2 && text[0] == 'A' && text[1] == 'B');
    } else {
        CHECK(count == 4 && next == 4 && text[0] == 'A' && text[1] == input[0] &&
            text[2] == input[1] && text[3] == 'B');
    }
}

static HRESULT STDMETHODCALLTYPE on_lock(ITextStoreACPSink *iface, DWORD flags)
{
    test_sink *sink = (test_sink *)iface;
    ITextStoreACP *store = sink->store;
    LONG end, next;
    ULONG count, run_count;
    TS_RUNINFO run;
    WCHAR text[8];
    ++sink->grants;
    if (sink->composition) {
        CHECK(flags == TS_LF_READWRITE);
        composition_lock(sink);
        return S_OK;
    }
    CHECK(ITextStoreACP_GetEndACP(store, &end) == S_OK && end == 4);
    if (flags == TS_LF_READ) {
        TS_SELECTION_ACP selection;
        CHECK(ITextStoreACP_GetSelection(store, TS_DEFAULT_SELECTION, 1, &selection, &count) == S_OK);
        CHECK(count == 1 && selection.acpStart == 1 && selection.acpEnd == 3 &&
            selection.style.ase == TS_AE_START);
        CHECK(ITextStoreACP_GetText(store, 0, -1, text, 2, &count, &run, 1, &run_count, &next) == S_OK);
        CHECK(count == 2 && run_count == 1 && run.type == TS_RT_PLAIN && run.uCount == 2 &&
            next == 2 && text[0] == L'A' && text[1] == 0xd83d);
        CHECK(ITextStoreACP_GetText(store, next, -1, text, 8, &count, NULL, 0,
            &run_count, &next) == S_OK);
        CHECK(count == 2 && run_count == 0 && next == 4 && text[0] == 0xde00 && text[1] == L'B');
        CHECK(ITextStoreACP_SetSelection(store, 1, &selection) == TS_E_NOLOCK);
        HRESULT session;
        CHECK(ITextStoreACP_RequestLock(store, TS_LF_SYNC | TS_LF_READWRITE, &session) == S_OK &&
            session == TS_E_SYNCHRONOUS);
        CHECK(ITextStoreACP_RequestLock(store, TS_LF_READWRITE, &session) == S_OK &&
            session == TS_S_ASYNC);
    } else {
        CHECK(flags == TS_LF_READWRITE);
        const WCHAR input[] = {0x65e5, 0x672c};
        TS_TEXTCHANGE change;
        CHECK(ITextStoreACP_SetText(store, 0, 2, 3, input, 2, &change) == TS_E_INVALIDPOS);
        const WCHAR invalid[] = {0xd800};
        CHECK(ITextStoreACP_SetText(store, 0, 1, 3, invalid, 1, &change) == TS_E_INVALIDPOS);
        LONG start;
        CHECK(ITextStoreACP_InsertTextAtSelection(store, TS_IAS_QUERYONLY, NULL, 2, &start,
            &end, NULL) == S_OK && start == 1 && end == 3 && sink->doc->changes == 0);
        CHECK(ITextStoreACP_InsertTextAtSelection(store, TS_IAS_NOQUERY,
            input, 2, NULL, NULL, &change) == S_OK);
        CHECK(change.acpStart == 1 && change.acpOldEnd == 3 && change.acpNewEnd == 3);
        CHECK(ITextStoreACP_GetText(store, 0, -1, text, 8, &count, &run, 1, &run_count, &next) == S_OK);
        CHECK(count == 4 && next == 4 && text[0] == 'A' && text[1] == input[0] &&
            text[2] == input[1] && text[3] == 'B');
        CHECK(ime_context_blur(sink->doc->context) == IME_BUSY);
    }
    return S_OK;
}

static ITextStoreACPSinkVtbl sink_vtable = {
    .QueryInterface = sink_query, .AddRef = sink_add_ref, .Release = sink_release,
    .OnLockGranted = on_lock
};

typedef struct {
    ITfCompositionView iface;
    ULONG refs;
} test_composition;

static ULONG STDMETHODCALLTYPE composition_add_ref(ITfCompositionView *iface)
{
    return ++((test_composition *)iface)->refs;
}

static ULONG STDMETHODCALLTYPE composition_release(ITfCompositionView *iface)
{
    return --((test_composition *)iface)->refs;
}

static ITfCompositionViewVtbl composition_vtable = {
    .AddRef = composition_add_ref, .Release = composition_release
};

static void test_composition_session(test_sink *sink, bool cancel)
{
    ITfContextOwnerCompositionSink *owner = NULL;
    CHECK(ITextStoreACP_QueryInterface(sink->store, &IID_ITfContextOwnerCompositionSink,
        (void **)&owner) == S_OK);
    test_composition view = {{&composition_vtable}, 1};
    BOOL allowed;
    CHECK(ITfContextOwnerCompositionSink_OnStartComposition(owner, &view.iface, &allowed) == S_OK &&
        allowed && view.refs == 2);
    sink->composition = true;
    sink->cancel = cancel;
    HRESULT session;
    CHECK(ITextStoreACP_RequestLock(sink->store, TS_LF_SYNC | TS_LF_READWRITE, &session) == S_OK &&
        session == S_OK);
    CHECK(ITfContextOwnerCompositionSink_OnEndComposition(owner, &view.iface) == S_OK && view.refs == 1);
    CHECK(!ime_has_preedit(sink->doc->context));
    const char *expected = cancel ? "A\xe6\x97\xa5\xe6\x9c\xac" "B"
                                  : "A\xe5\xa4\x89\xe6\x8f\x9b" "B";
    CHECK(strcmp(sink->doc->text, expected) == 0);
    ITfContextOwnerCompositionSink_Release(owner);
}

static void test_thread_manager(ITextStoreACP *store)
{
    CHECK(SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)));
    ITfThreadMgr *thread = NULL;
    CHECK(CoCreateInstance(&CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER, &IID_ITfThreadMgr,
        (void **)&thread) == S_OK);
    TfClientId client;
    CHECK(ITfThreadMgr_Activate(thread, &client) == S_OK);
    ITfDocumentMgr *manager = NULL;
    CHECK(ITfThreadMgr_CreateDocumentMgr(thread, &manager) == S_OK);
    ITfContext *context = NULL;
    TfEditCookie cookie;
    CHECK(ITfDocumentMgr_CreateContext(manager, client, 0, (IUnknown *)store, &context, &cookie) == S_OK);
    CHECK(ITfDocumentMgr_Push(manager, context) == S_OK);
    CHECK(ITfThreadMgr_SetFocus(thread, manager) == S_OK);
    CHECK(ITfThreadMgr_SetFocus(thread, NULL) == S_OK);
    CHECK(ITfDocumentMgr_Pop(manager, TF_POPF_ALL) == S_OK);
    ITfContext_Release(context);
    ITfDocumentMgr_Release(manager);
    CHECK(ITfThreadMgr_Deactivate(thread) == S_OK);
    ITfThreadMgr_Release(thread);
    CoUninitialize();
}

int main(void)
{
    HWND window = CreateWindowExW(0, L"STATIC", L"TSF store test", WS_OVERLAPPED,
        0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    CHECK(window != NULL);
    ime_runtime *runtime = NULL;
    ime_surface *surface = NULL;
    const ime_config config = {sizeof(config), IME_BACKEND_NONE};
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    CHECK(ime_surface_create(runtime, &surface) == IME_OK);
    document doc = {.text = "A\xf0\x9f\x98\x80" "B", .info = {0, 6, {5, 1}}};
    const ime_client client = {.struct_size = sizeof(client), .userdata = &doc,
        .get_document_info = describe, .get_text = read_doc, .apply_transaction = apply};
    CHECK(ime_context_create(surface, &client, &doc.context) == IME_OK);
    CHECK(ime_context_focus(doc.context) == IME_OK);
    ITextStoreACP *store = ime_tsf_store_create(doc.context, window);
    CHECK(store != NULL);
    LONG end;
    CHECK(ITextStoreACP_GetEndACP(store, &end) == TS_E_NOLOCK);
    test_sink sink = {.iface = {&sink_vtable}, .refs = 1, .store = store, .doc = &doc};
    CHECK(ITextStoreACP_AdviseSink(store, &IID_ITextStoreACPSink, (IUnknown *)&sink.iface, 0) == S_OK);
    HRESULT session;
    CHECK(ITextStoreACP_RequestLock(store, TS_LF_SYNC | TS_LF_READ, &session) == S_OK && session == S_OK);
    CHECK(sink.grants == 2 && doc.changes == 1 &&
        strcmp(doc.text, "A\xe6\x97\xa5\xe6\x9c\xac" "B") == 0);
    CHECK(ITextStoreACP_GetEndACP(store, &end) == TS_E_NOLOCK);
    test_composition_session(&sink, true);
    test_composition_session(&sink, false);
    CHECK(ITextStoreACP_UnadviseSink(store, (IUnknown *)&sink.iface) == S_OK && sink.refs == 1);

    test_thread_manager(store);
    ime_tsf_store_disconnect(store);
    CHECK(ime_context_destroy(doc.context) == IME_OK);
    TS_STATUS status;
    CHECK(ITextStoreACP_GetStatus(store, &status) == S_OK && (status.dwDynamicFlags & TS_SD_READONLY));
    CHECK(ITextStoreACP_GetEndACP(store, &end) == TS_E_NOLOCK);
    CHECK(ITextStoreACP_Release(store) == 0);
    CHECK(ime_surface_destroy(surface) == IME_OK && ime_runtime_destroy(runtime) == IME_OK);
    CHECK(DestroyWindow(window));
    return 0;
}
