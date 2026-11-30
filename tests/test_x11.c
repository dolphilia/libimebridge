#include <ime/ime_x11.h>

#include <X11/keysym.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "X11 event test failed: %s at line %d\n", #condition, __LINE__); \
        return 1; \
    } \
} while (0)

typedef struct {
    char text[32];
    ime_document_info info;
    unsigned transactions;
} document;

static ime_result describe(void *userdata, ime_document_info *out)
{
    *out = ((document *)userdata)->info;
    return IME_OK;
}

static ime_result apply(void *userdata, const ime_transaction *transaction, uint64_t *revision)
{
    document *doc = userdata;
    if (transaction->base_revision != doc->info.revision || transaction->edit_count != 2 ||
        transaction->edits[0].type != IME_EDIT_REPLACE ||
        transaction->edits[1].type != IME_EDIT_SET_SELECTION) {
        return IME_REJECTED;
    }
    const ime_range range = transaction->edits[0].data.replace.range;
    const ime_string text = transaction->edits[0].data.replace.text;
    const size_t tail = (size_t)(doc->info.length - range.end);
    const size_t length = (size_t)range.start + text.length + tail;
    if (length >= sizeof(doc->text)) {
        return IME_REJECTED;
    }
    memmove(doc->text + range.start + text.length, doc->text + range.end, tail + 1);
    memcpy(doc->text + range.start, text.text, text.length);
    doc->info.length = length;
    doc->info.selection = transaction->edits[1].data.selection;
    *revision = ++doc->info.revision;
    ++doc->transactions;
    return IME_OK;
}

static Bool key(ime_surface *surface, Display *display, Window window, int type,
    KeySym symbol, unsigned int modifiers, KeySym *result)
{
    XEvent event = {0};
    event.xkey = (XKeyEvent){.type = type, .display = display, .window = window,
        .root = DefaultRootWindow(display), .keycode = XKeysymToKeycode(display, symbol),
        .state = modifiers, .same_screen = True};
    return ime_x11_handle_event(surface, &event, result);
}

int main(void)
{
    Display *display = XOpenDisplay(NULL);
    CHECK(display != NULL);
    Window window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 140, 80, 0, 0, 0);
    CHECK(window != None);
    ime_runtime *runtime = NULL;
    const ime_config config = {sizeof(config), IME_BACKEND_X11_XIM};
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    ime_surface *surface = NULL;
    CHECK(setlocale(LC_CTYPE, "C") != NULL);
    CHECK(ime_x11_attach(runtime, display, window, &surface) == IME_UNSUPPORTED && surface == NULL);
    CHECK(setlocale(LC_CTYPE, "") != NULL && XSetLocaleModifiers("") != NULL);
    CHECK(ime_x11_attach(runtime, display, window, &surface) == IME_OK);
    XSelectInput(display, window, KeyPressMask | KeyReleaseMask | ime_x11_filter_events(surface));
    XMapWindow(display, window);
    XSync(display, False);

    document first = {"A😀B", {0, 6, {1, 5}}, 0};
    document second = {"C", {0, 1, {1, 1}}, 0};
    ime_client client = {.struct_size = sizeof(client), .userdata = &first,
        .get_document_info = describe, .apply_transaction = apply, .input_purpose = IME_INPUT_SENSITIVE};
    ime_context *one = NULL, *two = NULL;
    CHECK(ime_context_create(surface, &client, &one) == IME_OK);
    client.userdata = &second;
    CHECK(ime_context_create(surface, &client, &two) == IME_OK);
    CHECK(ime_context_focus(one) == IME_OK && ime_context_get_capabilities(one) == 0);
    CHECK(key(surface, display, window, KeyPress, XK_x, 0, NULL));
    CHECK(strcmp(first.text, "AxB") == 0 && first.transactions == 1);
    KeySym symbol;
    CHECK(!key(surface, display, window, KeyPress, XK_Tab, 0, &symbol) && symbol == XK_Tab);
    CHECK(!key(surface, display, window, KeyPress, XK_x, ControlMask, &symbol));
    CHECK(!key(surface, display, window, KeyRelease, XK_x, 0, NULL));
    CHECK(first.transactions == 1);
    CHECK(ime_context_focus(two) == IME_OK);
    CHECK(key(surface, display, window, KeyPress, XK_y, 0, NULL));
    CHECK(strcmp(second.text, "Cy") == 0 && second.transactions == 1 && first.transactions == 1);
    CHECK(ime_context_blur(two) == IME_OK);
    CHECK(!key(surface, display, window, KeyPress, XK_z, 0, NULL) && second.transactions == 1);
    CHECK(ime_context_destroy(one) == IME_OK && ime_context_destroy(two) == IME_OK);
    CHECK(ime_surface_destroy(surface) == IME_OK && ime_runtime_destroy(runtime) == IME_OK);
    XDestroyWindow(display, window);
    XCloseDisplay(display);
    return 0;
}
