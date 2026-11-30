#include <ime/ime_wayland.h>

#include "text-input-v3-server.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <wayland-client.h>
#include <wayland-server.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "Wayland protocol test failed: %s at line %d\n", #condition, __LINE__); \
        exit(1); \
    } \
} while (0)

typedef struct {
    struct wl_resource *surface;
    struct wl_resource *input;
    uint32_t serial;
    unsigned enables, disables, surrounding_count;
    int32_t cursor, anchor;
    int32_t x, y, width, height;
    uint32_t hint, purpose;
    char surrounding[64];
} compositor;

typedef struct {
    struct wl_compositor *compositor;
    struct wl_seat *seat;
    uint32_t manager_name, manager_version;
} globals;

typedef struct {
    char text[64];
    char preedit[32];
    ime_document_info info;
    unsigned transactions;
} document;

static ime_result get_document(void *userdata, ime_document_info *out)
{
    *out = ((document *)userdata)->info;
    return IME_OK;
}

static ime_result read_document(void *userdata, uint64_t revision, ime_range range, char *out)
{
    document *doc = userdata;
    CHECK(doc->info.revision == revision && range.start <= range.end && range.end <= doc->info.length);
    memcpy(out, doc->text + range.start, (size_t)(range.end - range.start));
    return IME_OK;
}

static ime_result apply(void *userdata, const ime_transaction *transaction, uint64_t *out_revision)
{
    document *doc = userdata;
    CHECK(transaction->base_revision == doc->info.revision);
    bool changed = false;
    for (size_t i = 0; i < transaction->edit_count; ++i) {
        const ime_edit *edit = &transaction->edits[i];
        switch (edit->type) {
        case IME_EDIT_REPLACE: {
            const ime_range range = edit->data.replace.range;
            const ime_string text = edit->data.replace.text;
            CHECK(range.start <= range.end && range.end <= doc->info.length);
            const size_t tail = (size_t)(doc->info.length - range.end);
            const size_t length = (size_t)range.start + text.length + tail;
            CHECK(length < sizeof(doc->text));
            memmove(doc->text + range.start + text.length, doc->text + range.end, tail + 1);
            if (text.length != 0) {
                memcpy(doc->text + range.start, text.text, text.length);
            }
            doc->info.length = length;
            changed = true;
            break;
        }
        case IME_EDIT_SET_SELECTION:
            doc->info.selection = edit->data.selection;
            changed = true;
            break;
        case IME_EDIT_SET_PREEDIT: {
            const ime_string text = edit->data.preedit.text;
            CHECK(text.length < sizeof(doc->preedit));
            memcpy(doc->preedit, text.text, text.length);
            doc->preedit[text.length] = '\0';
            break;
        }
        case IME_EDIT_CLEAR_PREEDIT:
            doc->preedit[0] = '\0';
            break;
        default:
            CHECK(false);
        }
    }
    if (changed) {
        ++doc->info.revision;
    }
    ++doc->transactions;
    *out_revision = doc->info.revision;
    return IME_OK;
}

static ime_result get_rect(void *userdata, ime_range range, ime_range *actual, ime_rect *out)
{
    (void)userdata;
    CHECK(range.start == range.end);
    *actual = range;
    *out = (ime_rect){(double)range.start + 12.25, 24, 0, 15.5};
    return IME_OK;
}

static void destroy_resource(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    wl_resource_destroy(resource);
}

static void create_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
    compositor *server = wl_resource_get_user_data(resource);
    static const struct wl_surface_interface requests = {.destroy = destroy_resource};
    server->surface = wl_resource_create(client, &wl_surface_interface, 1, id);
    CHECK(server->surface != NULL);
    wl_resource_set_implementation(server->surface, &requests, NULL, NULL);
}

static void bind_compositor(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
    static const struct wl_compositor_interface requests = {.create_surface = create_surface};
    struct wl_resource *resource = wl_resource_create(client, &wl_compositor_interface, (int)version, id);
    CHECK(resource != NULL);
    wl_resource_set_implementation(resource, &requests, data, NULL);
}

static void bind_seat(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *resource = wl_resource_create(client, &wl_seat_interface, (int)version, id);
    CHECK(resource != NULL);
    wl_seat_send_capabilities(resource, 0);
}

static void enable(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    ++server->enables;
    server->surrounding[0] = '\0';
}

static void disable(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    ++server->disables;
}

static void surrounding(struct wl_client *client, struct wl_resource *resource,
    const char *text, int32_t cursor, int32_t anchor)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    CHECK(strlen(text) < sizeof(server->surrounding));
    strcpy(server->surrounding, text);
    server->cursor = cursor;
    server->anchor = anchor;
    ++server->surrounding_count;
}

static void cause(struct wl_client *client, struct wl_resource *resource, uint32_t change_cause)
{
    (void)client;
    (void)resource;
    CHECK(change_cause == ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
}

static void content_type(struct wl_client *client, struct wl_resource *resource,
    uint32_t hint, uint32_t purpose)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    server->hint = hint;
    server->purpose = purpose;
}

static void cursor_rect(struct wl_client *client, struct wl_resource *resource,
    int32_t x, int32_t y, int32_t width, int32_t height)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    server->x = x;
    server->y = y;
    server->width = width;
    server->height = height;
}

static void commit(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    compositor *server = wl_resource_get_user_data(resource);
    ++server->serial;
}

static void get_input(struct wl_client *client, struct wl_resource *resource,
    uint32_t id, struct wl_resource *seat)
{
    (void)seat;
    static const struct zwp_text_input_v3_interface requests = {
        .destroy = destroy_resource, .enable = enable, .disable = disable,
        .set_surrounding_text = surrounding, .set_text_change_cause = cause,
        .set_content_type = content_type, .set_cursor_rectangle = cursor_rect, .commit = commit
    };
    compositor *server = wl_resource_get_user_data(resource);
    server->input = wl_resource_create(client, &zwp_text_input_v3_interface, 1, id);
    CHECK(server->input != NULL && server->surface != NULL);
    wl_resource_set_implementation(server->input, &requests, server, NULL);
    zwp_text_input_v3_send_enter(server->input, server->surface);
}

static void bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
    static const struct zwp_text_input_manager_v3_interface requests = {
        .destroy = destroy_resource, .get_text_input = get_input
    };
    struct wl_resource *resource =
        wl_resource_create(client, &zwp_text_input_manager_v3_interface, (int)version, id);
    CHECK(resource != NULL);
    wl_resource_set_implementation(resource, &requests, data, NULL);
}

static void handle_global(void *data, struct wl_registry *registry, uint32_t name,
    const char *interface, uint32_t version)
{
    globals *found = data;
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        found->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 1);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        found->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
    } else if (strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0) {
        found->manager_name = name;
        found->manager_version = version;
    }
}

static void handle_sync(void *data, struct wl_callback *callback, uint32_t serial)
{
    (void)serial;
    *(bool *)data = true;
    wl_callback_destroy(callback);
}

/* Advance both ends of a socketpair without a compositor process or a thread. */
static void exchange(struct wl_display *server, struct wl_display *client)
{
    static const struct wl_callback_listener listener = {.done = handle_sync};
    bool done = false;
    struct wl_callback *barrier = wl_display_sync(client);
    CHECK(barrier != NULL && wl_callback_add_listener(barrier, &listener, &done) == 0);
    CHECK(wl_display_flush(client) >= 0);
    CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(server), 0) == 0);
    wl_display_flush_clients(server);
    while (!done) {
        CHECK(wl_display_dispatch(client) >= 0);
    }
}

int main(void)
{
    compositor server = {0};
    struct wl_display *server_display = wl_display_create();
    CHECK(server_display != NULL);
    CHECK(wl_global_create(server_display, &wl_compositor_interface, 1, &server, bind_compositor));
    CHECK(wl_global_create(server_display, &wl_seat_interface, 1, NULL, bind_seat));
    CHECK(wl_global_create(server_display, &zwp_text_input_manager_v3_interface, 1,
        &server, bind_manager));
    int sockets[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    CHECK(wl_client_create(server_display, sockets[0]) != NULL);
    struct wl_display *client_display = wl_display_connect_to_fd(sockets[1]);
    CHECK(client_display != NULL);
    struct wl_registry *registry = wl_display_get_registry(client_display);
    static const struct wl_registry_listener registry_listener = {.global = handle_global};
    globals found = {0};
    CHECK(wl_registry_add_listener(registry, &registry_listener, &found) == 0);
    exchange(server_display, client_display);
    CHECK(found.compositor && found.seat && found.manager_version == 1);
    struct wl_surface *native_surface = wl_compositor_create_surface(found.compositor);
    CHECK(native_surface != NULL);

    ime_runtime *runtime = NULL;
    const ime_config config = {sizeof(config), IME_BACKEND_WAYLAND};
    CHECK(ime_runtime_create(&config, &runtime) == IME_OK);
    ime_surface *surface = NULL;
    CHECK(ime_wayland_attach(runtime, registry, 0, 0, found.seat, native_surface, &surface) ==
        IME_UNSUPPORTED && surface == NULL);
    CHECK(ime_wayland_attach(runtime, registry, found.manager_name, found.manager_version,
        found.seat, native_surface, &surface) == IME_OK);
    document first = {.text = "A漢B", .info = {0, 5, {4, 4}}};
    document second = {.text = "secret", .info = {0, 6, {0, 6}}};
    ime_client client = {sizeof(client), &first, get_document, read_document, apply, get_rect,
        NULL, IME_INPUT_TEXT};
    ime_context *one = NULL;
    ime_context *two = NULL;
    CHECK(ime_context_create(surface, &client, &one) == IME_OK);
    client.userdata = &second;
    client.get_text = NULL;
    client.input_purpose = IME_INPUT_SENSITIVE;
    CHECK(ime_context_create(surface, &client, &two) == IME_OK);
    CHECK((ime_context_get_capabilities(two) & IME_CAP_SURROUNDING_TEXT) == 0);
    CHECK(ime_context_focus(one) == IME_OK);
    exchange(server_display, client_display);
    CHECK(server.enables == 0);
    exchange(server_display, client_display);
    CHECK(server.enables == 1 && server.serial == 1 && strcmp(server.surrounding, "A漢B") == 0);
    CHECK(server.cursor == 4 && server.anchor == 4);
    CHECK(server.x == 16 && server.y == 24 && server.width == 1 && server.height == 16);

    zwp_text_input_v3_send_preedit_string(server.input, "にほん", 9, 9);
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    CHECK(first.transactions == 1 && strcmp(first.preedit, "にほん") == 0);
    exchange(server_display, client_display);
    CHECK(server.serial == 2 && server.x == 25);

    CHECK(ime_context_notify_layout_changed(one) == IME_OK);
    zwp_text_input_v3_send_delete_surrounding_text(server.input, 3, 0);
    zwp_text_input_v3_send_commit_string(server.input, "日");
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    CHECK(first.transactions == 2 && strcmp(first.text, "A日B") == 0 && first.preedit[0] == '\0');
    exchange(server_display, client_display);
    CHECK(server.serial == 3 && strcmp(server.surrounding, "A漢B") == 0);
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    exchange(server_display, client_display);
    CHECK(server.serial == 4 && strcmp(server.surrounding, "A日B") == 0);
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    exchange(server_display, client_display);
    CHECK(server.serial == 4 && first.transactions == 2);

    const unsigned surrounding_count = server.surrounding_count;
    CHECK(ime_context_focus(two) == IME_OK);
    zwp_text_input_v3_send_commit_string(server.input, "old");
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    CHECK(second.transactions == 0 && strcmp(second.text, "secret") == 0);
    CHECK(server.disables == 1 && server.enables == 2 && server.serial == 6);
    CHECK(server.surrounding_count == surrounding_count && server.surrounding[0] == '\0');
    CHECK(server.purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD);
    CHECK((server.hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA) != 0);
    zwp_text_input_v3_send_commit_string(server.input, "🙂");
    zwp_text_input_v3_send_preedit_string(server.input, "次", -1, -1);
    zwp_text_input_v3_send_done(server.input, server.serial);
    exchange(server_display, client_display);
    CHECK(second.transactions == 1 && strcmp(second.text, "🙂") == 0 &&
        strcmp(second.preedit, "次") == 0);
    zwp_text_input_v3_send_leave(server.input, server.surface);
    exchange(server_display, client_display);
    CHECK(second.transactions == 2 && second.preedit[0] == '\0');
    CHECK(server.disables == 1 && server.surrounding_count == surrounding_count);
    zwp_text_input_v3_send_enter(server.input, server.surface);
    exchange(server_display, client_display);
    exchange(server_display, client_display);
    CHECK(server.enables == 3 && server.surrounding_count == surrounding_count);

    CHECK(ime_context_destroy(one) == IME_OK && ime_context_destroy(two) == IME_OK);
    CHECK(ime_surface_destroy(surface) == IME_OK && ime_runtime_destroy(runtime) == IME_OK);
    wl_surface_destroy(native_surface);
    wl_seat_destroy(found.seat);
    wl_compositor_destroy(found.compositor);
    wl_registry_destroy(registry);
    exchange(server_display, client_display);
    wl_display_disconnect(client_display);
    wl_display_destroy_clients(server_display);
    wl_display_destroy(server_display);
    return 0;
}
