#ifndef IME_WIN32_H
#define IME_WIN32_H

#include <ime/ime.h>

#ifdef _WIN32
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The window must be Unicode and owned by the calling GUI thread.
   The host owns the HWND and explicitly focuses the logical editing context. */
IME_EXPORT ime_result ime_win32_attach(ime_runtime *runtime, HWND window, ime_surface **out);

/* Call from the owning WndProc before processing input, including WM_KILLFOCUS
   and WM_NCDESTROY. TRUE means return *result. Otherwise continue normal
   processing using *lparam, which may be adjusted for WM_IME_SETCONTEXT.
   Character commands such as Tab, Backspace and Enter remain with the host. */
IME_EXPORT BOOL ime_win32_handle_message(ime_surface *surface, UINT message, WPARAM wparam,
    LPARAM *lparam, LRESULT *result);

#ifdef __cplusplus
}
#endif
#endif /* _WIN32 */
#endif
