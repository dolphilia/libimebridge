#ifndef IME_H
#define IME_H

#include <ime/ime_export.h>
#include "ime_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Keep all calls on the runtime's UI thread. AppKit requires the main thread. */
IME_EXPORT ime_result ime_runtime_create(const ime_config *config, ime_runtime **out);
IME_EXPORT ime_result ime_runtime_destroy(ime_runtime *runtime);

/* Creates a headless surface on IME_BACKEND_NONE. Native backends have attach APIs. */
IME_EXPORT ime_result ime_surface_create(ime_runtime *runtime, ime_surface **out);
IME_EXPORT ime_result ime_surface_destroy(ime_surface *surface);

/* The callback table is copied. userdata remains borrowed until context destruction. */
IME_EXPORT ime_result ime_context_create(ime_surface *surface, const ime_client *client,
    ime_context **out);
/* Destruction runs child first. Mutating calls made from host callbacks return IME_BUSY. */
IME_EXPORT ime_result ime_context_destroy(ime_context *context);
IME_EXPORT ime_result ime_context_focus(ime_context *context);
IME_EXPORT ime_result ime_context_blur(ime_context *context);
IME_EXPORT ime_result ime_context_reset(ime_context *context);
/* Ends a composition by keeping its text: the preedit replaces its range and
 * the caret moves after it, in one transaction. Use before the host moves the
 * caret or gives up focus. reset, by contrast, discards the preedit. Without a
 * preedit this behaves as reset. A rejected transaction leaves it composing. */
IME_EXPORT ime_result ime_context_commit(ime_context *context);
/* Inform the runtime after a host-side document or selection edit, or after relayout. */
IME_EXPORT ime_result ime_context_notify_text_changed(ime_context *context);
IME_EXPORT ime_result ime_context_notify_layout_changed(ime_context *context);
IME_EXPORT ime_capabilities ime_context_get_capabilities(const ime_context *context);

#ifdef __cplusplus
}
#endif

#endif
