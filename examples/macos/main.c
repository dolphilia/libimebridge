#include "demo.h"

#include <libcocoa/canvas.h>
#include <libcocoa/editor_view.h>
#include <libcocoa/interface.h>
#include <libcocoa/windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void disconnect_window(demo_window *window)
{
    libcocoa_window_remove_observer(window->close_observer);
    window->close_observer = NULL;
    for (size_t i = 0; i < window->editor_count; ++i) demo_editor_disconnect(&window->editors[i]);
    if (window->surface && ime_surface_destroy(window->surface) != IME_OK) abort();
    window->surface = NULL;
}

static void free_window(demo_window *window)
{
    disconnect_window(window);
    for (size_t i = 0; i < window->editor_count; ++i) demo_editor_free(&window->editors[i]);
    libcocoa_release(window->root);
    libcocoa_release(window->window);
    *window = (demo_window){0};
}

void demo_app_disconnect(demo_app *app)
{
    if (app->secondary.surface) libcocoa_window_close(app->secondary.window);
    disconnect_window(&app->primary);
    if (app->runtime && ime_runtime_destroy(app->runtime) != IME_OK) abort();
    app->runtime = NULL;
}

static void close_primary(void *context) { demo_app_disconnect(context); }
static void close_secondary(void *context) { disconnect_window(context); }

static bool make_window(demo_window *window, demo_app *app, bool primary)
{
    window->window = libcocoa_window_create(LIBCOCOA_WINDOW_STANDARD, primary ? 660 : 380, primary ? 560 : 240,
                                           primary ? "libimebridge — macOS" : "libimebridge — Second Window");
    if (!window->window) return false;
    window->editor_count = primary ? 2 : 1;
    if (!demo_editor_init(&window->editors[0], primary ? "top" : "second-window", app->trace) ||
        (primary && !demo_editor_init(&window->editors[1], "bottom", app->trace))) return false;
    const libcocoa_ref scrolls[] = {window->editors[0].scroll, window->editors[1].scroll};
    window->root = libcocoa_stack_create(true, primary ? 8 : 0, scrolls, window->editor_count);
    if (!window->root) return false;
    libcocoa_stack_fill_equally(window->root, primary ? 12 : 0);
    libcocoa_window_set_content(window->window, window->root);
    if (ime_macos_attach(app->runtime, window->root, &window->surface) != IME_OK) return false;
    for (size_t i = 0; i < window->editor_count; ++i) {
        if (demo_editor_connect(&window->editors[i], window->surface, window->root) != IME_OK) return false;
    }
    return true;
}

void demo_app_open_second(void *context)
{
    demo_app *app = context;
    demo_window *window = &app->secondary;
    if (!app->runtime) return;
    if (!window->surface) {
        free_window(window);
        if (!make_window(window, app, false)) {
            fputs("Could not attach the second window\n", stderr);
            free_window(window);
            return;
        }
        window->close_observer = libcocoa_window_observe_close(window->window, close_secondary, window);
        libcocoa_window_place_from_left(window->window, app->primary.window, 30, -30);
    }
    libcocoa_window_focus(window->window);
    libcocoa_window_focus_view(window->window, window->editors[0].view);
}

static demo_editor *focused_editor(demo_app *app)
{
    for (size_t i = 0; i < app->primary.editor_count; ++i) {
        demo_editor *editor = &app->primary.editors[i];
        if (editor->context && libcocoa_editor_view_focused(editor->view, true)) return editor;
    }
    demo_editor *second = &app->secondary.editors[0];
    return second->context && libcocoa_editor_view_focused(second->view, true) ? second : NULL;
}

static void select_all(void *context)
{
    demo_editor *editor = focused_editor(context);
    if (editor) demo_editor_select_all(editor);
}

static bool undo_available(void *context)
{
    demo_editor *editor = focused_editor(context);
    return editor && libcocoa_editor_view_can_undo(editor->view);
}

static void undo(void *context)
{
    demo_editor *editor = focused_editor(context);
    if (editor && libcocoa_editor_view_can_undo(editor->view)) libcocoa_editor_view_undo(editor->view);
}

static void run_self_test(void *context)
{
    demo_app *app = context;
    libcocoa_timer_stop(app->timer);
    app->timer = NULL;
    demo_app_self_test(app);
    libcocoa_application_terminate(NULL);
}

static void start(void *context)
{
    demo_app *app = context;
    libcocoa_menu_command("Edit", "Undo", "z", undo, undo_available, app);
    libcocoa_menu_command("Edit", "Select All", "a", select_all, NULL, app);
    libcocoa_menu_command("Window", "Open Second Window", "n", demo_app_open_second, NULL, app);

    demo_window *window = &app->primary;
    if (ime_runtime_create(NULL, &app->runtime) != IME_OK || !make_window(window, app, true)) {
        fputs("Could not initialize AppKit backend\n", stderr);
        exit(EXIT_FAILURE);
    }
    window->close_observer = libcocoa_window_observe_close(window->window, close_primary, app);
    libcocoa_window_minimum(window->window, 320, 280);
    libcocoa_editor_view_next_focus(window->editors[0].view, window->editors[1].view);
    libcocoa_editor_view_next_focus(window->editors[1].view, window->editors[0].view);
    libcocoa_window_center(window->window);
    libcocoa_window_focus(window->window);
    libcocoa_window_focus_view(window->window, window->editors[0].view);
    if (app->self_test) app->timer = libcocoa_timer_start(0.5, run_self_test, app);
}

static void shutdown(void *context)
{
    demo_app *app = context;
    if (app->timer) libcocoa_timer_stop(app->timer);
    demo_app_disconnect(app);
    free_window(&app->secondary);
    free_window(&app->primary);
}

int main(int argc, char **argv)
{
    demo_app app = {0};
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--self-test")) app.self_test = true;
        if (!strcmp(argv[i], "--trace-input")) app.trace = true;
    }
    const libcocoa_application_callbacks callbacks = {
        .quit_title = "Quit IME Bridge", .quit_after_last_window = true,
        .start = start, .shutdown = shutdown, .context = &app,
    };
    libcocoa_application_run(&callbacks);
    return EXIT_SUCCESS;
}
