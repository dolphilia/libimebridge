#define COBJMACROS
#include <ime/ime_win32_tsf.h>
#include <initguid.h>
#include <msctf.h>

#include "tsf_store.h"

#include <stdlib.h>

typedef struct {
    ITfThreadMgr *thread;
    ITfKeystrokeMgr *keys;
    TfClientId client;
    DWORD owner_thread;
} tsf_runtime;

typedef struct {
    HWND window;
    ITextStoreACP *store;
    ITfDocumentMgr *document;
} tsf_surface;

static const WCHAR surface_property[] = L"libimebridge.Win32";

static ime_result check_thread(const ime_runtime *runtime)
{
    const tsf_runtime *state = runtime != NULL ? runtime->native : NULL;
    return state == NULL || state->owner_thread == GetCurrentThreadId() ? IME_OK : IME_WRONG_THREAD;
}

static void release_runtime(ime_runtime *runtime)
{
    tsf_runtime *state = runtime->native;
    if (state != NULL) {
        ITfKeystrokeMgr_Release(state->keys);
        ITfThreadMgr_Deactivate(state->thread);
        ITfThreadMgr_Release(state->thread);
        CoUninitialize();
        runtime->native = NULL;
        free(state);
    }
}

static ime_result start_runtime(ime_runtime *runtime)
{
    tsf_runtime *state = runtime->native;
    if (state != NULL) {
        return state->owner_thread == GetCurrentThreadId() ? IME_OK : IME_WRONG_THREAD;
    }
    state = calloc(1, sizeof(*state));
    if (state == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        free(state);
        return IME_UNSUPPORTED;
    }
    hr = CoCreateInstance(&CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER,
        &IID_ITfThreadMgr, (void **)&state->thread);
    if (SUCCEEDED(hr)) {
        hr = ITfThreadMgr_QueryInterface(state->thread, &IID_ITfKeystrokeMgr, (void **)&state->keys);
    }
    if (SUCCEEDED(hr)) {
        hr = ITfThreadMgr_Activate(state->thread, &state->client);
    }
    if (FAILED(hr)) {
        if (state->keys != NULL) {
            ITfKeystrokeMgr_Release(state->keys);
        }
        if (state->thread != NULL) {
            ITfThreadMgr_Release(state->thread);
        }
        CoUninitialize();
        free(state);
        return IME_UNSUPPORTED;
    }
    state->owner_thread = GetCurrentThreadId();
    runtime->native = state;
    return IME_OK;
}

static void close_document(tsf_runtime *runtime, tsf_surface *state)
{
    if (state->store != NULL) {
        ITextStoreACP *store = state->store;
        ITfDocumentMgr *document = state->document;
        state->store = NULL;
        state->document = NULL;
        ime_tsf_store_disconnect(store);
        ITfDocumentMgr *focused = NULL;
        if (SUCCEEDED(ITfThreadMgr_GetFocus(runtime->thread, &focused)) && focused != NULL) {
            if (focused == document) {
                ITfThreadMgr_SetFocus(runtime->thread, NULL);
            }
            ITfDocumentMgr_Release(focused);
        }
        ITfDocumentMgr_Pop(document, TF_POPF_ALL);
        ITfDocumentMgr_Release(document);
        ITextStoreACP_Release(store);
    }
}

static void discard(ime_context *context)
{
    ime_surface *surface = context->surface;
    close_document(surface->runtime->native, surface->native);
}

static void focus_changed(ime_context *context, bool active)
{
    if (!active || context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return;
    }
    ime_surface *surface = context->surface;
    tsf_runtime *runtime = surface->runtime->native;
    tsf_surface *state = surface->native;
    ITextStoreACP *store = ime_tsf_store_create(context, state->window);
    if (store == NULL) {
        return;
    }
    ITfDocumentMgr *document = NULL;
    ITfContext *native_context = NULL;
    TfEditCookie cookie;
    HRESULT hr = ITfThreadMgr_CreateDocumentMgr(runtime->thread, &document);
    if (SUCCEEDED(hr)) {
        hr = ITfDocumentMgr_CreateContext(document, runtime->client, 0,
            (IUnknown *)store, &native_context, &cookie);
    }
    if (SUCCEEDED(hr)) {
        hr = ITfDocumentMgr_Push(document, native_context);
    }
    if (native_context != NULL) {
        ITfContext_Release(native_context);
    }
    if (FAILED(hr)) {
        ime_tsf_store_disconnect(store);
        if (document != NULL) {
            ITfDocumentMgr_Release(document);
        }
        ITextStoreACP_Release(store);
        return;
    }
    state->store = store;
    state->document = document;
    if (FAILED(ITfThreadMgr_SetFocus(runtime->thread, document))) {
        close_document(runtime, state);
    }
}

static void release_surface(ime_surface *surface)
{
    tsf_surface *state = surface->native;
    close_document(surface->runtime->native, state);
    if (GetPropW(state->window, surface_property) == (HANDLE)state) {
        RemovePropW(state->window, surface_property);
    }
    free(state);
}

static void layout_changed(ime_context *context)
{
    tsf_surface *state = context->surface->native;
    if (ime_is_focused(context) && state->store != NULL) {
        ime_tsf_store_notify_layout(state->store);
    }
}

static ime_capabilities capabilities(const ime_context *context)
{
    const tsf_surface *state = context->surface->native;
    if (context->client.input_purpose == IME_INPUT_SENSITIVE ||
        (ime_is_focused(context) && state->store == NULL)) {
        return 0;
    }
    ime_capabilities flags = IME_CAP_PREEDIT | IME_CAP_SURROUNDING_TEXT |
        IME_CAP_REPLACE_TEXT | IME_CAP_NATIVE_CANDIDATE_UI;
    if (context->client.get_text_rect != NULL) {
        flags |= IME_CAP_CANDIDATE_POSITION | IME_CAP_TEXT_GEOMETRY;
    }
    return flags;
}

const ime_backend_ops ime_win32_tsf_ops = {
    .check_thread = check_thread,
    .release_runtime = release_runtime,
    .release_surface = release_surface,
    .discard = discard,
    .focus_changed = focus_changed,
    .layout_changed = layout_changed,
    .capabilities = capabilities
};

ime_result ime_win32_tsf_attach(ime_runtime *runtime, HWND window, ime_surface **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (runtime == NULL || window == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    if (runtime->ops != &ime_win32_tsf_ops || !IsWindowUnicode(window)) {
        return IME_UNSUPPORTED;
    }
    if (GetWindowThreadProcessId(window, NULL) != GetCurrentThreadId()) {
        return IME_WRONG_THREAD;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    if (GetPropW(window, surface_property) != NULL) {
        return IME_BUSY;
    }
    tsf_surface *state = calloc(1, sizeof(*state));
    if (state == NULL) {
        return IME_OUT_OF_MEMORY;
    }
    state->window = window;
    if (!SetPropW(window, surface_property, (HANDLE)state)) {
        free(state);
        return IME_REJECTED;
    }
    ++runtime->native_depth;
    result = start_runtime(runtime);
    --runtime->native_depth;
    if (result == IME_OK) {
        result = ime_create_surface(runtime, state, out);
    }
    if (result != IME_OK) {
        RemovePropW(window, surface_property);
        free(state);
    }
    return result;
}

BOOL ime_win32_tsf_handle_key(ime_surface *surface, const MSG *message)
{
    if (surface == NULL || message == NULL || surface->runtime->ops != &ime_win32_tsf_ops) {
        return FALSE;
    }
    tsf_surface *state = surface->native;
    ime_runtime *runtime = surface->runtime;
    const tsf_runtime *native = runtime->native;
    if (native->owner_thread != GetCurrentThreadId() || ime_check_mutation(runtime) != IME_OK ||
        state->store == NULL || message->hwnd != state->window) {
        return FALSE;
    }
    const bool down = message->message == WM_KEYDOWN || message->message == WM_SYSKEYDOWN;
    if (!down && message->message != WM_KEYUP && message->message != WM_SYSKEYUP) {
        return FALSE;
    }
    BOOL eaten = FALSE;
    ++runtime->native_depth;
    HRESULT hr = down
        ? ITfKeystrokeMgr_TestKeyDown(native->keys, message->wParam, message->lParam, &eaten)
        : ITfKeystrokeMgr_TestKeyUp(native->keys, message->wParam, message->lParam, &eaten);
    if (SUCCEEDED(hr) && eaten) {
        hr = down
            ? ITfKeystrokeMgr_KeyDown(native->keys, message->wParam, message->lParam, &eaten)
            : ITfKeystrokeMgr_KeyUp(native->keys, message->wParam, message->lParam, &eaten);
    }
    --runtime->native_depth;
    return SUCCEEDED(hr) && eaten;
}
