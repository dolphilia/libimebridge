#ifndef IME_WAYLAND_TEXT_INPUT_STATE_H
#define IME_WAYLAND_TEXT_INPUT_STATE_H

#include "../../core/ime_internal.h"

enum { IME_WAYLAND_SURROUNDING_LIMIT = 4000 };

typedef struct {
    char text[IME_WAYLAND_SURROUNDING_LIMIT + 1];
    ime_range document_range;
    ime_selection selection;
    uint64_t revision;
    uint64_t generation;
} ime_wayland_surrounding;

/* The listener owns these strings until it consumes or resets its pending state. */
typedef struct {
    uint32_t before_length;
    uint32_t after_length;
    bool has_commit;
    ime_string commit;
    ime_string preedit;
    int32_t cursor_begin;
    int32_t cursor_end;
} ime_wayland_pending;

ime_result ime_wayland_get_surrounding(ime_context *context, ime_wayland_surrounding *out);
ime_result ime_wayland_apply_done(ime_context *context, const ime_wayland_surrounding *sent,
    const ime_wayland_pending *pending, uint32_t serial, uint32_t sent_commits, bool *update_state);

#endif
