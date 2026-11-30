#ifndef IME_WIN32_TSF_H
#define IME_WIN32_TSF_H

#include <ime/ime.h>

#ifdef _WIN32
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Attach a Unicode HWND on its owning UI thread using IME_BACKEND_WIN32_TSF.
   Use one TSF runtime per UI thread. Its COM apartment must be STA. Notify
   actual window focus changes and destroy the attachment before its HWND.
   The runtime holds its own COM initialization until destruction. */
IME_EXPORT ime_result ime_win32_tsf_attach(ime_runtime *runtime, HWND window, ime_surface **out);

/* Call for queued key messages before TranslateMessage and DispatchMessage.
   TRUE consumes the message. The host handles unconsumed keys and WM_CHAR. */
IME_EXPORT BOOL ime_win32_tsf_handle_key(ime_surface *surface, const MSG *message);

#ifdef __cplusplus
}
#endif
#endif

#endif
