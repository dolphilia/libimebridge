#include "demo.h"

#include <libcocoa/editor_view.h>
#include <libcocoa/interface.h>
#include <libcocoa/windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const libcocoa_text_range unspecified = {LIBCOCOA_TEXT_NOT_FOUND, 0};

static void require(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "AppKit self-test failed: %s\n", message);
        exit(EXIT_FAILURE);
    }
}

static double monotonic_seconds(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) abort();
    return (double)now.tv_sec + now.tv_nsec / 1e9;
}

static bool activate_editor(demo_window *window, demo_editor *editor)
{
    libcocoa_application_activate();
    libcocoa_window_focus(window->window);
    const double deadline = monotonic_seconds() + 2.5;
    while (!libcocoa_window_is_key(window->window) && monotonic_seconds() < deadline) {
        libcocoa_run_loop_step(0.05);
    }
    libcocoa_window_focus_view(window->window, editor->view);
    const bool focused = libcocoa_editor_view_focused(editor->view, true);
    if (!focused) {
        fprintf(stderr, "Activation state: key=%d responder=%d\n", libcocoa_window_is_key(window->window),
                libcocoa_editor_view_focused(editor->view, false));
    }
    return focused;
}

static bool equal_range(libcocoa_text_range range, size_t location, size_t length)
{
    return range.location == location && range.length == length;
}

static bool prefix(const demo_editor *editor, const char *text)
{
    return !strncmp(editor->document.committed.text.bytes, text, strlen(text));
}

static bool mark_equals(const demo_editor *editor, const char *text)
{
    const char *preedit = editor->document.preedit.bytes;
    return !strcmp(preedit ? preedit : "", text);
}

static void mark(libcocoa_ref input, const char *text, size_t cursor, libcocoa_text_range replacement)
{
    libcocoa_text_input_mark(input, libcocoa_string_from_utf8(text), false,
                             (libcocoa_text_range){cursor, 0}, replacement);
}

static void insert(libcocoa_ref input, const char *text, libcocoa_text_range replacement)
{
    libcocoa_text_input_insert(input, libcocoa_string_from_utf8(text), replacement);
}

static bool substring_matches(libcocoa_ref input, libcocoa_text_range proposed, libcocoa_text_range *actual, const char *text)
{
    libcocoa_ref substring = libcocoa_text_input_copy_substring(input, proposed, actual);
    const char *bytes = libcocoa_string_utf8(substring);
    const bool matches = bytes && !strcmp(bytes, text);
    libcocoa_release(substring);
    return matches;
}

static void test_window_switch(demo_app *app)
{
    demo_editor *top = &app->primary.editors[0], *bottom = &app->primary.editors[1];
    libcocoa_ref previous = bottom->input;
    mark(previous, "旧", 1, unspecified);
    require(libcocoa_text_input_has_mark(previous), "preedit before switching windows");

    demo_app_open_second(app);
    demo_window *second = &app->secondary;
    demo_editor *other = &second->editors[0];
    libcocoa_ref current = libcocoa_retain(other->input);
    require(second->window && current && activate_editor(second, other), "focus the second window");
    require(libcocoa_text_input_current(current), "AppKit activated the second input context");
    const long level = libcocoa_window_set_floating_level(second->window, 1);
    require(libcocoa_text_input_window_level(current) == level, "candidate accessory uses the host window level");

    libcocoa_ref foreign_key = libcocoa_key_down_event(app->primary.window, "q", 12);
    require(foreign_key && !libcocoa_text_input_handle_event(current, foreign_key), "input from another window is ignored");
    libcocoa_release(foreign_key);
    require(mark_equals(bottom, ""), "switching windows cancelled the previous preedit");
    insert(previous, "遅延", unspecified);
    require(prefix(bottom, "AQねB") && prefix(other, "A😀B"), "late commit cannot reach either document after switching windows");

    const libcocoa_text_range caret = {1, 0};
    const libcocoa_text_rect before = libcocoa_text_input_screen_rect(current, caret, NULL);
    libcocoa_window_offset(second->window, 20, 10);
    const libcocoa_text_rect after = libcocoa_text_input_screen_rect(current, caret, NULL);
    require(before.height > 0 && after.height > 0 && fabs(after.x - before.x - 20) < 1 &&
            fabs(after.y - before.y - 10) < 1, "screen geometry after moving a window");

    mark(current, "向こう", 3, unspecified);
    insert(current, "外", (libcocoa_text_range){2, 1});
    require(!libcocoa_text_input_has_mark(current) && prefix(other, "A向外うB") && other->document.commits == 1,
            "a replacement inside the visible mark commits in one transaction");
    mark(current, "仮", 1, unspecified);
    require(libcocoa_text_input_has_mark(current), "preedit in the second window");
    libcocoa_window_close(second->window);
    insert(current, "遅延", unspecified);
    require(!second->surface && !libcocoa_text_input_attached(current) && mark_equals(other, "") &&
            prefix(other, "A向外うB"), "closing a window discards its composition");
    libcocoa_release(current);
    require(activate_editor(&app->primary, top) && libcocoa_text_input_current(top->input),
            "AppKit activated the first window again");
}

void demo_app_self_test(demo_app *app)
{
    demo_editor *top = &app->primary.editors[0], *bottom = &app->primary.editors[1];
    require(activate_editor(&app->primary, top), "initial responder");
    libcocoa_ref input = libcocoa_retain(top->input);
    require(equal_range(libcocoa_text_input_selected_range(input), 1, 2), "UTF-16 selected emoji");
    libcocoa_text_range actual;
    require(substring_matches(input, (libcocoa_text_range){2, 0}, &actual, "😀") && equal_range(actual, 1, 2),
            "query inside a surrogate pair");
    libcocoa_text_input_mark(input, libcocoa_string_from_utf8("にほん"), true, (libcocoa_text_range){3, 0}, unspecified);
    require(libcocoa_text_input_has_mark(input) && equal_range(libcocoa_text_input_marked_range(input), 1, 3), "marked range");
    require(prefix(top, "A😀B") && mark_equals(top, "にほん"), "preedit stayed out of committed text");
    require(substring_matches(input, (libcocoa_text_range){0, 5}, &actual, "AにほんB"), "virtual document");
    require(equal_range(actual, 0, 5), "actual substring range");
    const libcocoa_text_rect rect = libcocoa_text_input_screen_rect(input, (libcocoa_text_range){2, 0}, &actual);
    require(rect.height > 0 && equal_range(actual, 2, 0), "screen geometry");
    require(libcocoa_text_input_screen_index(input, rect.x, rect.y + rect.height / 2) == 2, "hit test");
    mark(input, "本", 1, (libcocoa_text_range){1, 2});
    require(mark_equals(top, "に本"), "replacement relative to marked text");
    libcocoa_text_input_cancel(input);
    require(!libcocoa_text_input_has_mark(input) && prefix(top, "A😀B") && !top->document.commits, "cancel");
    mark(input, "にほん", 3, unspecified);
    insert(input, "日本", unspecified);
    require(prefix(top, "A日本B") && top->document.commits == 1, "commit once");

    const char *text = top->document.committed.text.bytes;
    const char *later = strstr(text, "1\n2");
    require(later != NULL, "scroll marker retained");
    const libcocoa_text_range later_caret = demo_editor_native_range(top, (ime_range){later - text, later - text});
    const libcocoa_text_rect before = libcocoa_text_input_screen_rect(input, later_caret, NULL);
    libcocoa_editor_scroll_to(top->scroll, 0, 20);
    const libcocoa_text_rect after = libcocoa_text_input_screen_rect(input, later_caret, NULL);
    require(before.height > 0 && after.height > 0 && after.y > before.y, "screen geometry after scrolling");

    mark(input, "x", 1, unspecified);
    require(libcocoa_window_focus_view(app->primary.window, bottom->view), "focus the bottom editor");
    insert(input, "old", unspecified);
    require(!libcocoa_text_input_has_mark(input) && prefix(top, "A日本B") && prefix(bottom, "A😀B"), "focus isolation");
    insert(bottom->input, "Q", unspecified);
    require(prefix(bottom, "AQB"), "ordinary text");
    mark(bottom->input, "ね", 1, unspecified);
    libcocoa_text_input_unmark(bottom->input);
    require(!libcocoa_text_input_has_mark(bottom->input) && prefix(bottom, "AQねB"), "accept marked text");

    test_window_switch(app);
    demo_app_disconnect(app);
    require(!libcocoa_text_input_has_mark(input) && !libcocoa_text_input_attached(input), "retained bridge is inert after detach");
    libcocoa_release(input);
    puts("AppKit self-test passed");
}
