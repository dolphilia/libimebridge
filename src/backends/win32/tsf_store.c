#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <olectl.h>
#include <msctf.h>
#include "tsf_store.h"
#include "tsf_lock.h"
#include "../../core/virtual_text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ITextStoreACP iface;
    ITfContextOwnerCompositionSink composition_sink;
    LONG refs;
    ITextStoreACPSink *sink;
    IUnknown *sink_identity;
    ime_context *context;
    HWND window;
    ITfCompositionView *composition;
    ime_tsf_lock lock;
    DWORD sink_mask;
    ime_range empty_replacement;
    bool empty_mark;
    bool interim_selection;
} text_store;

enum { view_cookie = 1 };

static ULONG STDMETHODCALLTYPE add_ref(ITextStoreACP *iface)
{
    return (ULONG)InterlockedIncrement(&((text_store *)iface)->refs);
}

static void release_sink(text_store *store)
{
    ITextStoreACPSink *sink = store->sink;
    IUnknown *identity = store->sink_identity;
    store->sink = NULL;
    store->sink_identity = NULL;
    store->sink_mask = 0;
    if (sink != NULL) {
        ITextStoreACPSink_Release(sink);
        IUnknown_Release(identity);
    }
}

static void release_composition(text_store *store)
{
    ITfCompositionView *composition = store->composition;
    store->composition = NULL;
    store->empty_mark = false;
    if (composition != NULL) {
        ITfCompositionView_Release(composition);
    }
}

static ULONG STDMETHODCALLTYPE release(ITextStoreACP *iface)
{
    text_store *store = (text_store *)iface;
    const ULONG remaining = (ULONG)InterlockedDecrement(&store->refs);
    if (remaining == 0) {
        release_sink(store);
        release_composition(store);
        free(store);
    }
    return remaining;
}

static HRESULT STDMETHODCALLTYPE query_interface(ITextStoreACP *iface, REFIID iid, void **out)
{
    if (out == NULL) {
        return E_POINTER;
    }
    *out = NULL;
    if (IsEqualIID(iid, &IID_ITfContextOwnerCompositionSink)) {
        *out = &((text_store *)iface)->composition_sink;
    } else if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_ITextStoreACP)) {
        *out = iface;
    } else {
        return E_NOINTERFACE;
    }
    add_ref(iface);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE advise_sink(ITextStoreACP *iface, REFIID iid,
    IUnknown *candidate, DWORD mask)
{
    if (candidate == NULL) {
        return E_INVALIDARG;
    }
    if (!IsEqualIID(iid, &IID_ITextStoreACPSink)) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    IUnknown *identity = NULL;
    HRESULT hr = IUnknown_QueryInterface(candidate, &IID_IUnknown, (void **)&identity);
    if (FAILED(hr)) {
        return hr;
    }
    if (store->sink != NULL) {
        const bool same = identity == store->sink_identity;
        IUnknown_Release(identity);
        if (same) {
            store->sink_mask = mask;
        }
        return same ? S_OK : CONNECT_E_ADVISELIMIT;
    }
    hr = IUnknown_QueryInterface(candidate, &IID_ITextStoreACPSink, (void **)&store->sink);
    if (SUCCEEDED(hr)) {
        store->sink_identity = identity;
        store->sink_mask = mask;
    } else {
        IUnknown_Release(identity);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE unadvise_sink(ITextStoreACP *iface, IUnknown *candidate)
{
    text_store *store = (text_store *)iface;
    IUnknown *identity = NULL;
    if (candidate == NULL ||
        FAILED(IUnknown_QueryInterface(candidate, &IID_IUnknown, (void **)&identity))) {
        return E_INVALIDARG;
    }
    const bool same = identity == store->sink_identity;
    IUnknown_Release(identity);
    if (!same) {
        return CONNECT_E_NOCONNECTION;
    }
    release_sink(store);
    return S_OK;
}

static HRESULT grant(text_store *store, ime_tsf_access access)
{
    ITextStoreACPSink *sink = store->sink;
    ITextStoreACPSink_AddRef(sink);
    const HRESULT hr = ITextStoreACPSink_OnLockGranted(sink,
        access == IME_TSF_READWRITE ? TS_LF_READWRITE : TS_LF_READ);
    ITextStoreACPSink_Release(sink);
    ime_tsf_end_grant(&store->lock);
    return hr;
}

static HRESULT STDMETHODCALLTYPE request_lock(ITextStoreACP *iface, DWORD flags, HRESULT *session)
{
    text_store *store = (text_store *)iface;
    const DWORD lock = flags & TS_LF_READWRITE;
    if (session == NULL || (lock != TS_LF_READ && lock != TS_LF_READWRITE)) {
        return E_INVALIDARG;
    }
    *session = E_FAIL;
    if (store->sink == NULL || !ime_is_focused(store->context) ||
        store->context->surface->runtime->callback_depth != 0) {
        return E_FAIL;
    }
    const ime_tsf_access requested = lock == TS_LF_READWRITE ? IME_TSF_READWRITE : IME_TSF_READ;
    switch (ime_tsf_request_lock(&store->lock, requested, (flags & TS_LF_SYNC) != 0)) {
    case IME_TSF_ASYNC:
        *session = TS_S_ASYNC;
        return S_OK;
    case IME_TSF_SYNC_DENIED:
        *session = TS_E_SYNCHRONOUS;
        return S_OK;
    case IME_TSF_GRANTED:
        break;
    }
    add_ref(iface);
    ime_runtime *runtime = store->context->surface->runtime;
    ++runtime->native_depth;
    *session = grant(store, requested);
    while (store->sink != NULL && store->context != NULL) {
        const ime_tsf_access next = ime_tsf_grant_pending(&store->lock);
        if (next == IME_TSF_UNLOCKED) {
            break;
        }
        grant(store, next);
    }
    --runtime->native_depth;
    release(iface);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_status(ITextStoreACP *iface, TS_STATUS *status)
{
    if (status == NULL) {
        return E_INVALIDARG;
    }
    const text_store *store = (const text_store *)iface;
    *status = (TS_STATUS){store->context != NULL ? 0 : TS_SD_READONLY, TS_SS_NOHIDDENTEXT};
    return S_OK;
}

static HRESULT open_view(text_store *store, ime_tsf_access access, ime_virtual_text *text)
{
    if (access != IME_TSF_UNLOCKED && !ime_tsf_has_access(&store->lock, access)) {
        return TS_E_NOLOCK;
    }
    if (!ime_is_focused(store->context)) {
        return TS_E_NOLOCK;
    }
    if (ime_virtual_open(store->context, text) != IME_OK) {
        return E_FAIL;
    }
    if (store->empty_mark) {
        const ime_range range = store->empty_replacement;
        if (range.end > text->length || text->has_preedit) {
            return E_FAIL;
        }
        text->preedit.replacement = range;
        text->has_preedit = true;
        text->length -= range.end - range.start;
    }
    return S_OK;
}

static HRESULT to_acp(const ime_virtual_text *text, uint64_t bytes, LONG *acp)
{
    uint64_t units;
    if (ime_virtual_utf8_to_utf16(text, bytes, &units) != IME_OK || units > LONG_MAX) {
        return TS_E_INVALIDPOS;
    }
    *acp = (LONG)units;
    return S_OK;
}

static HRESULT to_range(const ime_virtual_text *text, LONG start, LONG end, ime_range *range)
{
    if (start < 0 || end < start ||
        ime_virtual_utf16_to_utf8(text, (uint64_t)start, &range->start) != IME_OK ||
        ime_virtual_utf16_to_utf8(text, (uint64_t)end, &range->end) != IME_OK) {
        return TS_E_INVALIDPOS;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE query_insert(ITextStoreACP *iface, LONG start, LONG end,
    ULONG count, LONG *out_start, LONG *out_end)
{
    if (out_start == NULL || out_end == NULL) {
        return E_INVALIDARG;
    }
    ime_virtual_text text;
    ime_range range;
    HRESULT hr = open_view((text_store *)iface, IME_TSF_UNLOCKED, &text);
    if (SUCCEEDED(hr)) {
        hr = to_range(&text, start, end, &range);
    }
    if (SUCCEEDED(hr)) {
        LONG document_end;
        hr = to_acp(&text, text.length, &document_end);
        if (SUCCEEDED(hr) && count > (ULONG)(LONG_MAX - (document_end - (end - start)))) {
            hr = TS_E_INVALIDPOS;
        }
    }
    if (SUCCEEDED(hr)) {
        *out_start = start;
        *out_end = end;
    }
    return hr;
}

static HRESULT selection_acp(text_store *store, const ime_virtual_text *text, TS_SELECTION_ACP *out)
{
    ime_selection selection = text->document.selection;
    if (text->has_preedit) {
        selection = text->preedit.selection;
        selection.anchor += text->preedit.replacement.start;
        selection.cursor += text->preedit.replacement.start;
    }
    const bool forward = selection.cursor >= selection.anchor;
    out->style = (TS_SELECTIONSTYLE){forward ? TS_AE_END : TS_AE_START, store->interim_selection};
    HRESULT hr = to_acp(text, forward ? selection.anchor : selection.cursor, &out->acpStart);
    return SUCCEEDED(hr) ? to_acp(text, forward ? selection.cursor : selection.anchor, &out->acpEnd) : hr;
}

static HRESULT STDMETHODCALLTYPE get_selection(ITextStoreACP *iface, ULONG index, ULONG capacity,
    TS_SELECTION_ACP *out, ULONG *count)
{
    if (count == NULL || (capacity != 0 && out == NULL)) {
        return E_INVALIDARG;
    }
    *count = 0;
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    HRESULT hr = open_view(store, IME_TSF_READ, &text);
    if (SUCCEEDED(hr) && capacity != 0 && (index == TS_DEFAULT_SELECTION || index == 0)) {
        hr = selection_acp(store, &text, out);
        *count = SUCCEEDED(hr) ? 1 : 0;
    }
    return hr;
}

static HRESULT apply(text_store *store, uint64_t revision, const ime_edit *edits, size_t count)
{
    const ime_transaction transaction = {revision, edits, count};
    const ime_result result = ime_apply(store->context, store->context->generation, &transaction);
    if (result == IME_OK) {
        return S_OK;
    }
    if (result == IME_OUT_OF_MEMORY) {
        return E_OUTOFMEMORY;
    }
    return result == IME_INVALID_TEXT || result == IME_INVALID_ARGUMENT ? TS_E_INVALIDPOS : E_FAIL;
}

static HRESULT STDMETHODCALLTYPE set_selection(ITextStoreACP *iface, ULONG count,
    const TS_SELECTION_ACP *selection)
{
    if (count != 1 || selection == NULL) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    HRESULT hr = open_view(store, IME_TSF_READWRITE, &text);
    ime_range range;
    if (SUCCEEDED(hr)) {
        hr = to_range(&text, selection->acpStart, selection->acpEnd, &range);
    }
    if (FAILED(hr)) {
        return hr;
    }
    const bool reverse = selection->style.ase == TS_AE_START;
    ime_selection selected = reverse ? (ime_selection){range.end, range.start}
                                     : (ime_selection){range.start, range.end};
    ime_edit edit = {.type = IME_EDIT_SET_SELECTION, .data.selection = selected};
    if (text.has_preedit) {
        const uint64_t base = text.preedit.replacement.start;
        if (range.start < base || range.end > base + text.preedit.text.length) {
            return TS_E_INVALIDPOS;
        }
        if (store->empty_mark) {
            return S_OK;
        }
        selected.anchor -= base;
        selected.cursor -= base;
        edit = (ime_edit){.type = IME_EDIT_SET_PREEDIT, .data.preedit = text.preedit};
        edit.data.preedit.selection = selected;
    }
    hr = apply(store, text.document.revision, &edit, 1);
    if (SUCCEEDED(hr)) {
        store->interim_selection = selection->style.fInterimChar != FALSE;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE get_text(ITextStoreACP *iface, LONG start, LONG end,
    WCHAR *buffer, ULONG capacity, ULONG *count, TS_RUNINFO *runs, ULONG runs_capacity,
    ULONG *run_count, LONG *next)
{
    if (count == NULL || run_count == NULL || next == NULL ||
        (capacity != 0 && buffer == NULL) || (runs_capacity != 0 && runs == NULL)) {
        return E_INVALIDARG;
    }
    *count = 0;
    *run_count = 0;
    ime_virtual_text text;
    HRESULT hr = open_view((text_store *)iface, IME_TSF_READ, &text);
    LONG document_end;
    if (SUCCEEDED(hr)) {
        hr = to_acp(&text, text.length, &document_end);
    }
    if (FAILED(hr)) {
        return hr;
    }
    if (end == -1) {
        end = document_end;
    }
    if (start < 0 || end < start || end > document_end) {
        return TS_E_INVALIDPOS;
    }
    size_t returned = 0;
    if (capacity != 0) {
        if (ime_virtual_read_utf16(&text, (uint64_t)start, (uint64_t)end, buffer,
            (size_t)capacity, &returned) != IME_OK) {
            return E_FAIL;
        }
        *count = (ULONG)returned;
    } else if (runs_capacity != 0) {
        returned = (size_t)(end - start);
    }
    if (runs_capacity != 0 && returned != 0) {
        runs[0] = (TS_RUNINFO){(ULONG)returned, TS_RT_PLAIN};
        *run_count = 1;
    }
    *next = start + (LONG)returned;
    return S_OK;
}

static HRESULT replace_preedit(text_store *store, const ime_virtual_text *text, ime_range range,
    ime_string input)
{
    const uint64_t mark_start = text->preedit.replacement.start;
    const uint64_t mark_end = mark_start + text->preedit.text.length;
    const uint64_t begin = text->has_preedit && mark_start < range.start ? mark_start : range.start;
    const uint64_t end = text->has_preedit && mark_end > range.end ? mark_end : range.end;
    const uint64_t before = range.start - begin;
    const uint64_t after = end - range.end;
    const ime_range replacement = {begin, text->has_preedit
        ? text->preedit.replacement.end + (end - mark_end) : end};
    if (before + after > SIZE_MAX - input.length) {
        return E_OUTOFMEMORY;
    }
    const size_t length = (size_t)(before + after) + input.length;
    if (length == 0) {
        const ime_edit clear = {.type = IME_EDIT_CLEAR_PREEDIT};
        const HRESULT hr = ime_has_preedit(store->context)
            ? apply(store, text->document.revision, &clear, 1) : S_OK;
        if (SUCCEEDED(hr)) {
            store->empty_mark = true;
            store->empty_replacement = replacement;
        }
        return hr;
    }
    char *buffer = malloc(length);
    if (buffer == NULL) {
        return E_OUTOFMEMORY;
    }
    const uint64_t caret = before + input.length;
    HRESULT hr = E_FAIL;
    if (ime_virtual_read(text, (ime_range){begin, range.start}, buffer) == IME_OK &&
        ime_virtual_read(text, (ime_range){range.end, end}, buffer + caret) == IME_OK) {
        if (input.length != 0) {
            memcpy(buffer + before, input.text, input.length);
        }
        const ime_edit mark = {.type = IME_EDIT_SET_PREEDIT, .data.preedit = {
            {buffer, length}, replacement, {caret, caret}, true}};
        hr = apply(store, text->document.revision, &mark, 1);
        if (SUCCEEDED(hr)) {
            store->empty_mark = false;
        }
    }
    free(buffer);
    return hr;
}

static HRESULT replace_text(text_store *store, const ime_virtual_text *text, LONG start, LONG end,
    const WCHAR *source, ULONG count, TS_TEXTCHANGE *change)
{
    ime_range range;
    HRESULT hr = to_range(text, start, end, &range);
    if (FAILED(hr)) {
        return hr;
    }
    LONG document_end;
    hr = to_acp(text, text->length, &document_end);
    if (FAILED(hr) || count > (ULONG)(LONG_MAX - (document_end - (end - start)))) {
        return TS_E_INVALIDPOS;
    }
    int length = 0;
    char *buffer = NULL;
    if (count != 0) {
        length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source, (int)count,
            NULL, 0, NULL, NULL);
        if (length == 0) {
            return TS_E_INVALIDPOS;
        }
        buffer = malloc((size_t)length);
        if (buffer == NULL) {
            return E_OUTOFMEMORY;
        }
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source, (int)count,
            buffer, length, NULL, NULL) != length) {
            free(buffer);
            return TS_E_INVALIDPOS;
        }
    }
    const uint64_t cursor = range.start + (uint64_t)length;
    const ime_edit edits[] = {
        {.type = IME_EDIT_REPLACE, .data.replace = {range, {buffer, (size_t)length}}},
        {.type = IME_EDIT_SET_SELECTION, .data.selection = {cursor, cursor}}
    };
    hr = store->composition != NULL
        ? replace_preedit(store, text, range, edits[0].data.replace.text)
        : apply(store, text->document.revision, edits, 2);
    free(buffer);
    if (SUCCEEDED(hr)) {
        store->interim_selection = false;
        *change = (TS_TEXTCHANGE){start, end, start + (LONG)count};
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE set_text(ITextStoreACP *iface, DWORD flags, LONG start, LONG end,
    const WCHAR *source, ULONG count, TS_TEXTCHANGE *change)
{
    (void)flags;
    if ((source == NULL && count != 0) || change == NULL) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    const HRESULT hr = open_view(store, IME_TSF_READWRITE, &text);
    return SUCCEEDED(hr) ? replace_text(store, &text, start, end, source, count, change) : hr;
}

static HRESULT STDMETHODCALLTYPE insert_text(ITextStoreACP *iface, DWORD flags, const WCHAR *source,
    ULONG count, LONG *start, LONG *end, TS_TEXTCHANGE *change)
{
    const bool query = (flags & TS_IAS_QUERYONLY) != 0;
    const bool no_query = (flags & TS_IAS_NOQUERY) != 0;
    if ((query && no_query) || (!no_query && (start == NULL || end == NULL)) ||
        (!query && (change == NULL || (count != 0 && source == NULL)))) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    HRESULT hr = open_view(store, query ? IME_TSF_READ : IME_TSF_READWRITE, &text);
    TS_SELECTION_ACP selection;
    if (SUCCEEDED(hr)) {
        hr = selection_acp(store, &text, &selection);
    }
    if (SUCCEEDED(hr) && !query) {
        hr = replace_text(store, &text, selection.acpStart, selection.acpEnd, source, count, change);
    }
    if (SUCCEEDED(hr) && !no_query) {
        *start = query ? selection.acpStart : change->acpNewEnd;
        *end = query ? selection.acpEnd : change->acpNewEnd;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE get_formatted(ITextStoreACP *iface, LONG start, LONG end,
    IDataObject **out)
{
    (void)iface; (void)start; (void)end;
    if (out == NULL) {
        return E_INVALIDARG;
    }
    *out = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE get_embedded(ITextStoreACP *iface, LONG position, REFGUID service,
    REFIID iid, IUnknown **out)
{
    (void)iface; (void)position; (void)service; (void)iid;
    if (out == NULL) {
        return E_INVALIDARG;
    }
    *out = NULL;
    return TS_E_NOOBJECT;
}

static HRESULT STDMETHODCALLTYPE query_embedded(ITextStoreACP *iface, const GUID *service,
    const FORMATETC *format, BOOL *insertable)
{
    (void)iface; (void)service; (void)format;
    if (insertable == NULL) {
        return E_INVALIDARG;
    }
    *insertable = FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE insert_embedded(ITextStoreACP *iface, DWORD flags, LONG start,
    LONG end, IDataObject *object, TS_TEXTCHANGE *change)
{
    (void)iface; (void)flags; (void)start; (void)end; (void)object; (void)change;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE insert_embedded_at_selection(ITextStoreACP *iface, DWORD flags,
    IDataObject *object, LONG *start, LONG *end, TS_TEXTCHANGE *change)
{
    (void)iface; (void)flags; (void)object; (void)start; (void)end; (void)change;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE request_attrs(ITextStoreACP *iface, DWORD flags,
    ULONG count, const TS_ATTRID *filter)
{
    (void)iface; (void)flags; (void)count; (void)filter;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE request_attrs_at(ITextStoreACP *iface, LONG position, ULONG count,
    const TS_ATTRID *filter, DWORD flags)
{
    (void)position;
    return request_attrs(iface, flags, count, filter);
}

static HRESULT STDMETHODCALLTYPE find_transition(ITextStoreACP *iface, LONG start, LONG halt,
    ULONG count, const TS_ATTRID *filter, DWORD flags, LONG *next, BOOL *found, LONG *offset)
{
    (void)iface; (void)start; (void)count; (void)filter; (void)flags;
    if (next == NULL || found == NULL || offset == NULL) {
        return E_INVALIDARG;
    }
    *next = halt;
    *found = FALSE;
    *offset = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE retrieve_attrs(ITextStoreACP *iface, ULONG capacity,
    TS_ATTRVAL *attrs, ULONG *count)
{
    (void)iface; (void)capacity; (void)attrs;
    if (count == NULL) {
        return E_INVALIDARG;
    }
    *count = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_end(ITextStoreACP *iface, LONG *end)
{
    if (end == NULL) {
        return E_INVALIDARG;
    }
    ime_virtual_text text;
    const HRESULT hr = open_view((text_store *)iface, IME_TSF_READ, &text);
    return SUCCEEDED(hr) ? to_acp(&text, text.length, end) : hr;
}

static HRESULT STDMETHODCALLTYPE get_view(ITextStoreACP *iface, TsViewCookie *view)
{
    (void)iface;
    if (view == NULL) {
        return E_INVALIDARG;
    }
    *view = view_cookie;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_wnd(ITextStoreACP *iface, TsViewCookie view, HWND *window)
{
    if (view != view_cookie || window == NULL) {
        return E_INVALIDARG;
    }
    *window = ((text_store *)iface)->window;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_screen_ext(ITextStoreACP *iface, TsViewCookie view, RECT *rect)
{
    const text_store *store = (const text_store *)iface;
    RECT client;
    POINT origin = {0, 0};
    if (view != view_cookie || rect == NULL) {
        return E_INVALIDARG;
    }
    if (!GetClientRect(store->window, &client) || !ClientToScreen(store->window, &origin)) {
        return TS_E_NOLAYOUT;
    }
    *rect = (RECT){origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_from_point(ITextStoreACP *iface, TsViewCookie view,
    const POINT *screen, DWORD flags, LONG *position)
{
    (void)flags;
    if (view != view_cookie || screen == NULL || position == NULL) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    const HRESULT hr = open_view(store, IME_TSF_READ, &text);
    if (FAILED(hr)) {
        return hr;
    }
    POINT client = *screen;
    const UINT dpi = GetDpiForWindow(store->window);
    uint64_t offset;
    if (dpi == 0 || !ScreenToClient(store->window, &client) ||
        ime_hit_test(store->context, (ime_point){client.x * (96.0 / dpi), client.y * (96.0 / dpi)},
            &offset) != IME_OK) {
        return TS_E_NOLAYOUT;
    }
    return to_acp(&text, offset, position);
}

static HRESULT STDMETHODCALLTYPE get_text_ext(ITextStoreACP *iface, TsViewCookie view,
    LONG start, LONG end, RECT *out, BOOL *clipped)
{
    if (view != view_cookie || out == NULL || clipped == NULL) {
        return E_INVALIDARG;
    }
    text_store *store = (text_store *)iface;
    ime_virtual_text text;
    HRESULT hr = open_view(store, IME_TSF_READ, &text);
    ime_range requested;
    if (SUCCEEDED(hr)) {
        hr = to_range(&text, start, end, &requested);
    }
    if (FAILED(hr)) {
        return hr;
    }
    ime_range actual;
    ime_rect rect;
    POINT origin = {0, 0};
    const UINT dpi = GetDpiForWindow(store->window);
    if (dpi == 0 || !ClientToScreen(store->window, &origin) ||
        ime_get_rect(store->context, requested, &actual, &rect) != IME_OK) {
        return TS_E_NOLAYOUT;
    }
    const double scale = dpi / 96.0;
    const double left = origin.x + rect.x * scale;
    const double top = origin.y + rect.y * scale;
    const double right = origin.x + (rect.x + rect.width) * scale;
    const double bottom = origin.y + (rect.y + rect.height) * scale;
    if (!(left >= LONG_MIN && left <= right && right <= LONG_MAX &&
          top >= LONG_MIN && top <= bottom && bottom <= LONG_MAX)) {
        return TS_E_NOLAYOUT;
    }
    *out = (RECT){(LONG)left, (LONG)top, (LONG)right, (LONG)bottom};
    *clipped = actual.start > requested.start || actual.end < requested.end;
    return S_OK;
}

static text_store *composition_store(ITfContextOwnerCompositionSink *iface)
{
    return (text_store *)((char *)iface - offsetof(text_store, composition_sink));
}

static HRESULT STDMETHODCALLTYPE composition_query(ITfContextOwnerCompositionSink *iface,
    REFIID iid, void **out)
{
    return query_interface(&composition_store(iface)->iface, iid, out);
}

static ULONG STDMETHODCALLTYPE composition_add_ref(ITfContextOwnerCompositionSink *iface)
{
    return add_ref(&composition_store(iface)->iface);
}

static ULONG STDMETHODCALLTYPE composition_release(ITfContextOwnerCompositionSink *iface)
{
    return release(&composition_store(iface)->iface);
}

static HRESULT STDMETHODCALLTYPE composition_start(ITfContextOwnerCompositionSink *iface,
    ITfCompositionView *view, BOOL *allowed)
{
    if (view == NULL || allowed == NULL) {
        return E_INVALIDARG;
    }
    text_store *store = composition_store(iface);
    *allowed = store->composition == NULL && ime_is_focused(store->context);
    if (*allowed) {
        ITfCompositionView_AddRef(view);
        store->composition = view;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE composition_update(ITfContextOwnerCompositionSink *iface,
    ITfCompositionView *view, ITfRange *range)
{
    (void)iface; (void)view; (void)range;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE composition_end(ITfContextOwnerCompositionSink *iface,
    ITfCompositionView *view)
{
    text_store *store = composition_store(iface);
    if (view == NULL || view != store->composition) {
        return E_INVALIDARG;
    }
    release_composition(store);
    ime_context *context = store->context;
    if (!ime_is_focused(context) || !ime_has_preedit(context)) {
        return S_OK;
    }
    const ime_preedit mark = context->preedit;
    const uint64_t start = mark.replacement.start;
    const ime_edit edits[] = {
        {.type = IME_EDIT_CLEAR_PREEDIT},
        {.type = IME_EDIT_REPLACE, .data.replace = {mark.replacement, mark.text}},
        {.type = IME_EDIT_SET_SELECTION,
            .data.selection = {start + mark.selection.anchor, start + mark.selection.cursor}}
    };
    return apply(store, context->preedit_revision, edits, 3);
}

static ITfContextOwnerCompositionSinkVtbl composition_vtable = {
    composition_query, composition_add_ref, composition_release,
    composition_start, composition_update, composition_end
};

static ITextStoreACPVtbl vtable = {
    query_interface, add_ref, release, advise_sink, unadvise_sink, request_lock,
    get_status, query_insert, get_selection, set_selection, get_text, set_text,
    get_formatted, get_embedded, query_embedded, insert_embedded, insert_text,
    insert_embedded_at_selection, request_attrs, request_attrs_at, request_attrs_at,
    find_transition, retrieve_attrs, get_end, get_view, get_from_point, get_text_ext,
    get_screen_ext, get_wnd
};

ITextStoreACP *ime_tsf_store_create(ime_context *context, HWND window)
{
    if (context == NULL || context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return NULL;
    }
    text_store *store = calloc(1, sizeof(*store));
    if (store == NULL) {
        return NULL;
    }
    store->iface.lpVtbl = &vtable;
    store->composition_sink.lpVtbl = &composition_vtable;
    store->refs = 1;
    store->context = context;
    store->window = window;
    return &store->iface;
}

void ime_tsf_store_disconnect(ITextStoreACP *iface)
{
    text_store *store = (text_store *)iface;
    store->context = NULL;
    store->window = NULL;
    store->lock.pending = IME_TSF_UNLOCKED;
    release_composition(store);
}

void ime_tsf_store_notify_layout(ITextStoreACP *iface)
{
    text_store *store = (text_store *)iface;
    ITextStoreACPSink *sink = store->sink;
    if (sink != NULL && (store->sink_mask & TS_AS_LAYOUT_CHANGE) != 0) {
        ITextStoreACPSink_AddRef(sink);
        ITextStoreACPSink_OnLayoutChange(sink, TS_LC_CHANGE, view_cookie);
        ITextStoreACPSink_Release(sink);
    }
}
