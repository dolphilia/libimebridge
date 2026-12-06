#ifndef IME_MACOS_DEMO_H
#define IME_MACOS_DEMO_H

#include "editor.h"

typedef struct demo_app demo_app;

typedef struct {
    libcocoa_ref window;
    libcocoa_ref root;
    libcocoa_ref close_observer;
    ime_surface *surface;
    demo_editor editors[2];
    size_t editor_count;
} demo_window;

struct demo_app {
    ime_runtime *runtime;
    demo_window primary;
    demo_window secondary;
    libcocoa_ref timer;
    bool self_test;
    bool trace;
};

void demo_app_open_second(void *context);
void demo_app_disconnect(demo_app *app);
void demo_app_self_test(demo_app *app);

#endif
