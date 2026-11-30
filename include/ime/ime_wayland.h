#ifndef IME_WAYLAND_H
#define IME_WAYLAND_H

#include <ime/ime.h>

#ifdef __cplusplus
extern "C" {
#endif

struct wl_registry;
struct wl_seat;
struct wl_surface;

/* Use the name and version for zwp_text_input_manager_v3 from this registry.
   A missing global (version zero) returns IME_UNSUPPORTED. The host owns the
   registry, seat, surface and event dispatch, all on the same UI thread.
   Destroy the ime_surface before its borrowed Wayland objects. Use one
   runtime per seat and at most one attachment per seat/surface pair. */
IME_EXPORT ime_result ime_wayland_attach(ime_runtime *runtime, struct wl_registry *registry,
    uint32_t manager_name, uint32_t manager_version, struct wl_seat *seat,
    struct wl_surface *native_surface, ime_surface **out);

#ifdef __cplusplus
}
#endif

#endif
