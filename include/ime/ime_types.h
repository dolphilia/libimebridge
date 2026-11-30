#ifndef IME_TYPES_H
#define IME_TYPES_H

#include <stddef.h>
#include <stdint.h>

typedef struct ime_runtime ime_runtime;
typedef struct ime_surface ime_surface;
typedef struct ime_context ime_context;

typedef int32_t ime_result;
enum {
    IME_OK,
    IME_INVALID_ARGUMENT,
    IME_OUT_OF_MEMORY,
    IME_UNSUPPORTED,
    IME_BUSY,
    IME_STALE,
    IME_INVALID_TEXT,
    IME_NO_LAYOUT,
    IME_REJECTED,
    IME_WRONG_THREAD,
    IME_OVERFLOW
};

typedef uint32_t ime_backend;
enum {
    IME_BACKEND_AUTO,
    IME_BACKEND_NONE,
    IME_BACKEND_MACOS,
    IME_BACKEND_WIN32_IMM32,
    IME_BACKEND_WAYLAND,
    IME_BACKEND_X11_XIM,
    IME_BACKEND_WIN32_TSF
};

typedef uint64_t ime_capabilities;
enum {
    IME_CAP_PREEDIT = 1u << 0,
    IME_CAP_CANDIDATE_POSITION = 1u << 1,
    IME_CAP_SURROUNDING_TEXT = 1u << 2,
    IME_CAP_REPLACE_TEXT = 1u << 3,
    IME_CAP_TEXT_GEOMETRY = 1u << 4,
    IME_CAP_NATIVE_CANDIDATE_UI = 1u << 5
};

typedef struct {
    uint32_t struct_size;
    ime_backend backend;
} ime_config;

typedef struct {
    const char *text;
    size_t length;
} ime_string;

/* Text positions are zero-based UTF-8 byte offsets. Ranges are half-open. */
typedef struct { uint64_t start, end; } ime_range;
typedef struct { uint64_t anchor, cursor; } ime_selection;
typedef struct { double x, y; } ime_point;
typedef struct { double x, y, width, height; } ime_rect;

typedef struct {
    uint64_t revision;
    uint64_t length;
    ime_selection selection;
} ime_document_info;

typedef struct {
    ime_string text;
    ime_range replacement; /* In the committed document. */
    ime_selection selection; /* Relative to text. */
    uint32_t selection_visible;
} ime_preedit;

typedef uint32_t ime_edit_type;
enum { IME_EDIT_REPLACE, IME_EDIT_SET_SELECTION, IME_EDIT_SET_PREEDIT, IME_EDIT_CLEAR_PREEDIT };

typedef struct {
    ime_edit_type type;
    union {
        struct { ime_range range; ime_string text; } replace;
        ime_selection selection;
        ime_preedit preedit;
    } data;
} ime_edit;

typedef struct {
    uint64_t base_revision;
    const ime_edit *edits;
    size_t edit_count;
} ime_transaction;

typedef uint32_t ime_input_purpose;
enum { IME_INPUT_TEXT, IME_INPUT_SENSITIVE };

typedef struct {
    uint32_t struct_size;
    void *userdata;
    /* The document is well-formed UTF-8. Change revision after any text or selection edit. */
    ime_result (*get_document_info)(void *userdata, ime_document_info *out);
    /* Fill exactly range.end - range.start bytes. Raw reads may split a code point. */
    ime_result (*get_text)(void *userdata, uint64_t revision, ime_range range, char *out);
    /* Apply in order and atomically. On success set out_revision. Preedit alone is transient.
       Transaction data is borrowed only until this callback returns. */
    ime_result (*apply_transaction)(void *userdata, const ime_transaction *transaction,
        uint64_t *out_revision);
    /* Geometry uses the visible text, including preedit, in logical units from surface top-left. */
    ime_result (*get_text_rect)(void *userdata, ime_range range, ime_range *actual, ime_rect *out);
    ime_result (*hit_test)(void *userdata, ime_point point, uint64_t *out_offset);
    ime_input_purpose input_purpose;
} ime_client;

#endif
