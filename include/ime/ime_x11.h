#ifndef IME_X11_H
#define IME_X11_H

#include <ime/ime.h>
#include <X11/Xlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The host sets the UTF-8 locale and XSetLocaleModifiers before attaching.
   Keep display and window alive until ime_surface_destroy. Use one attachment
   per window. Set logical focus on FocusIn and clear it on FocusOut. */
IME_EXPORT ime_result ime_x11_attach(ime_runtime *runtime, Display *display, Window window,
    ime_surface **out);

/* Include this mask in the window's normal event selection. */
IME_EXPORT long ime_x11_filter_events(const ime_surface *surface);

/* Call once, before ordinary X event handling, for events on the attachment.
   True consumes the event. False leaves the event to the host. This function
   calls XFilterEvent. It optionally returns the KeySym from Xutf8LookupString. */
IME_EXPORT Bool ime_x11_handle_event(ime_surface *surface, XEvent *event, KeySym *keysym);

#ifdef __cplusplus
}
#endif

#endif
