#ifndef IME_TSF_STORE_H
#define IME_TSF_STORE_H

#include <windows.h>
#include <textstor.h>

#include "../../core/ime_internal.h"

/* The owner disconnects the UI-thread context before destroying it. COM may
   retain the object after that point. */
ITextStoreACP *ime_tsf_store_create(ime_context *context, HWND window);
void ime_tsf_store_disconnect(ITextStoreACP *iface);
void ime_tsf_store_notify_layout(ITextStoreACP *iface);

#endif
