#ifndef IME_INTERNAL_H
#define IME_INTERNAL_H

#include <ime/ime.h>

#include <stdbool.h>

typedef struct {
    ime_result (*check_thread)(const ime_runtime *runtime);
    void (*release_runtime)(ime_runtime *runtime);
    void (*release_surface)(ime_surface *surface);
    void (*release_context)(ime_context *context);
    void (*discard)(ime_context *context);
    void (*focus_changed)(ime_context *context, bool focused);
    void (*layout_changed)(ime_context *context);
    ime_capabilities (*capabilities)(const ime_context *context);
} ime_backend_ops;

struct ime_runtime {
    const ime_backend_ops *ops;
    void *native;
    ime_context *focused;
    size_t surface_count;
    unsigned callback_depth;
    unsigned native_depth;
};

struct ime_surface {
    ime_runtime *runtime;
    void *native;
    size_t context_count;
};

struct ime_context {
    ime_surface *surface;
    ime_client client;
    void *native;
    uint64_t generation;
    uint64_t preedit_revision;
    ime_preedit preedit;
    char *preedit_storage;
    bool discarding;
};

ime_result ime_check_mutation(const ime_runtime *runtime);
ime_result ime_create_surface(ime_runtime *runtime, void *native, ime_surface **out);
bool ime_is_focused(const ime_context *context);
bool ime_has_preedit(const ime_context *context);
ime_result ime_get_document(ime_context *context, ime_document_info *out);
ime_result ime_read_document(ime_context *context, uint64_t revision, ime_range range, char *out);
ime_result ime_get_rect(ime_context *context, ime_range range, ime_range *actual, ime_rect *out);
ime_result ime_hit_test(ime_context *context, ime_point point, uint64_t *out);
ime_result ime_apply(ime_context *context, uint64_t generation, const ime_transaction *transaction);

#ifdef IME_HAS_MACOS
extern const ime_backend_ops ime_macos_ops;
#endif
#ifdef IME_HAS_WIN32_IMM32
extern const ime_backend_ops ime_win32_imm32_ops;
#endif
#ifdef IME_HAS_WIN32_TSF
extern const ime_backend_ops ime_win32_tsf_ops;
#endif
#ifdef IME_HAS_WAYLAND
extern const ime_backend_ops ime_wayland_ops;
#endif
#ifdef IME_HAS_X11_XIM
extern const ime_backend_ops ime_x11_xim_ops;
#endif

#endif
