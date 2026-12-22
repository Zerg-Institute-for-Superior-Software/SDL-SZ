/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Input handling of the Wayland backend, driven by a compositor in this process */

#include "SDL_internal.h"

#include <wayland-client.h>

#include "compositor.h"
#include "regression.h"
#include "../../testautomation_memory.h"

/* Optional protocols, compiled into SDL */
extern const struct wl_interface wl_data_device_manager_interface;
extern const struct wl_interface wp_fractional_scale_manager_v1_interface;
extern const struct wl_interface wp_viewporter_interface;
extern const struct wl_interface xdg_activation_v1_interface;
extern const struct wl_interface zwp_pointer_constraints_v1_interface;
extern const struct wl_interface zwp_primary_selection_device_manager_v1_interface;
extern const struct wl_interface zwp_relative_pointer_manager_v1_interface;
extern const struct wl_interface zwp_text_input_manager_v3_interface;
extern const struct wl_interface zwp_pointer_gestures_v1_interface;
extern const struct wl_interface zwp_tablet_manager_v2_interface;
extern const struct wl_interface zwp_tablet_pad_group_v2_interface;
extern const struct wl_interface zwp_tablet_pad_ring_v2_interface;
extern const struct wl_interface zwp_tablet_pad_strip_v2_interface;
extern const struct wl_interface zwp_tablet_pad_v2_interface;
extern const struct wl_interface zwp_tablet_tool_v2_interface;
extern const struct wl_interface zwp_tablet_v2_interface;
extern const struct wl_interface zxdg_output_manager_v1_interface;

#if defined(__SANITIZE_ADDRESS__)
#define HAVE_ASAN
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_ASAN
#endif
#endif

#ifndef HAVE_ASAN
/* Memory functions that never use a block twice and fill freed blocks and the space after a block
 * with a pattern that isn't a valid pointer, so using such memory fails without AddressSanitizer too. */
#define POISON     0xDD
#define GUARD_SIZE 64

typedef union BlockHeader
{
    size_t size;
    char align[16];
} BlockHeader;

static void *SDLCALL poison_malloc(size_t size)
{
    BlockHeader *block = malloc(sizeof(*block) + size + GUARD_SIZE);
    if (!block) {
        return NULL;
    }
    block->size = size;
    memset((char *)(block + 1) + size, POISON, GUARD_SIZE);
    return block + 1;
}

static void *SDLCALL poison_calloc(size_t count, size_t size)
{
    void *mem = poison_malloc(count * size);
    if (mem) {
        memset(mem, 0, count * size);
    }
    return mem;
}

static void SDLCALL poison_free(void *mem)
{
    if (mem) {
        memset(mem, POISON, ((BlockHeader *)mem - 1)->size);
    }
}

static void *SDLCALL poison_realloc(void *mem, size_t size)
{
    void *result = poison_malloc(size);
    if (result && mem) {
        const size_t old_size = ((BlockHeader *)mem - 1)->size;
        memcpy(result, mem, (old_size < size) ? old_size : size);
        poison_free(mem);
    }
    return result;
}
#endif /* !HAVE_ASAN */

static struct wl_display *get_display(void)
{
    return SDL_GetPointerProperty(SDL_GetGlobalProperties(), SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, NULL);
}

/* Returns when SDL has handled everything that the compositor has sent, and the compositor has handled all requests. */
static void settle(void)
{
    struct wl_display *display = get_display();
    struct wl_event_queue *queue = wl_display_create_queue(display);
    int i;

    for (i = 0; i < 3; ++i) {
        REQUIRE(wl_display_roundtrip_queue(display, queue) >= 0);
        SDL_PumpEvents();
    }
    wl_event_queue_destroy(queue);
}

/* Call this after the compositor has got its globals. */
static void start_video(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);

    ConnectToCompositor();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("SDL_Init: %s\n", SDL_GetError());
        REQUIRE(!"SDL_Init() failed");
    }
    settle();
}

static void stop_video(void)
{
    settle();
    CHECK_INT(wl_display_get_error(get_display()), 0);
    SDL_Quit();
    StopCompositor();
}

static SDL_Window *create_window(int w, int h)
{
    SDL_Window *window = SDL_CreateWindow("test", w, h, 0);

    REQUIRE(window != NULL);
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    REQUIRE(SDL_UpdateWindowSurface(window));
    settle();
    return window;
}

static struct wl_resource *get_surface(SDL_Window *window)
{
    struct wl_proxy *surface = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);

    REQUIRE(surface != NULL);
    return FindObjectByID(wl_proxy_get_id(surface));
}

static void handle_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        *(struct wl_compositor **)data = wl_registry_bind(registry, name, &wl_compositor_interface, 1);
    }
}

static void handle_global_remove(void *data, struct wl_registry *registry, uint32_t name)
{
}

static const struct wl_registry_listener registry_listener = { handle_global, handle_global_remove };

/* Creates a surface on SDL's connection the way another toolkit in the application does. */
static struct wl_surface *create_foreign_surface(void)
{
    struct wl_display *display = get_display();
    struct wl_event_queue *queue = wl_display_create_queue(display);
    struct wl_display *wrapper = wl_proxy_create_wrapper(display);
    struct wl_registry *registry;
    struct wl_compositor *compositor = NULL;
    struct wl_surface *surface;

    wl_proxy_set_queue((struct wl_proxy *)wrapper, queue);
    registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);
    wl_registry_add_listener(registry, &registry_listener, &compositor);
    REQUIRE(wl_display_roundtrip_queue(display, queue) >= 0);
    REQUIRE(compositor != NULL);

    surface = wl_compositor_create_surface(compositor);
    wl_proxy_set_queue((struct wl_proxy *)surface, NULL);
    REQUIRE(wl_display_roundtrip_queue(display, queue) >= 0);

    wl_compositor_destroy(compositor);
    wl_registry_destroy(registry);
    wl_event_queue_destroy(queue);
    return surface;
}

static void pointer_enter(struct wl_resource *pointer, struct wl_resource *surface, double x, double y)
{
    SendEvent(pointer, "enter", NextSerial(), surface, x, y);
    SendEvent(pointer, "frame");
}

static void pointer_leave(struct wl_resource *pointer, struct wl_resource *surface)
{
    SendEvent(pointer, "leave", NextSerial(), surface);
    SendEvent(pointer, "frame");
}

/* The last frame of a two-finger scroll: the fingers left the touchpad. */
static void pointer_axis_stop(struct wl_resource *pointer)
{
    SendEvent(pointer, "axis_source", 1u);
    SendEvent(pointer, "axis_stop", CompositorTime(), 0u);
    SendEvent(pointer, "frame");
}

static int take_wheel_events(SDL_Event *events, int count)
{
    return SDL_PeepEvents(events, count, SDL_GETEVENT, SDL_EVENT_MOUSE_WHEEL, SDL_EVENT_MOUSE_WHEEL);
}

static void axis_stop_without_focus(void)
{
    SDL_Event events[4];
    SDL_Window *window;
    struct wl_surface *foreign;
    struct wl_resource *pointer, *surface;

    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240);
    foreign = create_foreign_surface();

    LockCompositor();
    pointer = FindObject("wl_pointer", 0);
    surface = get_surface(window);

    /* A scroll over the window, with the stop event that follows it */
    pointer_enter(pointer, surface, 10.0, 10.0);
    SendEvent(pointer, "axis_source", 1u);
    SendEvent(pointer, "axis", CompositorTime(), 0u, 20.0);
    SendEvent(pointer, "frame");
    pointer_axis_stop(pointer);
    UnlockCompositor();
    settle();
    CHECK_INT(take_wheel_events(events, SDL_arraysize(events)), 2);
    CHECK_INT(events[0].wheel.windowID, SDL_GetWindowID(window));
    CHECK(events[0].wheel.y == -2.0f);
    CHECK(events[1].wheel.x == 0.0f && events[1].wheel.y == 0.0f);

    /* The same over a surface that belongs to somebody else, like the title bar that libdecor draws */
    LockCompositor();
    pointer_leave(pointer, surface);
    pointer_enter(pointer, FindObjectByID(wl_proxy_get_id((struct wl_proxy *)foreign)), 10.0, 10.0);
    SendEvent(pointer, "axis_source", 1u);
    SendEvent(pointer, "axis", CompositorTime(), 0u, 20.0);
    SendEvent(pointer, "frame");
    pointer_axis_stop(pointer);
    UnlockCompositor();
    settle();
    CHECK_INT(take_wheel_events(events, SDL_arraysize(events)), 0);

    /* The pointer crosses the window and scrolls, all in one frame */
    LockCompositor();
    pointer_leave(pointer, FindObjectByID(wl_proxy_get_id((struct wl_proxy *)foreign)));
    pointer_enter(pointer, surface, 10.0, 10.0);
    SendEvent(pointer, "axis_source", 1u);
    SendEvent(pointer, "axis", CompositorTime(), 0u, 20.0);
    SendEvent(pointer, "leave", NextSerial(), surface);
    SendEvent(pointer, "enter", NextSerial(), FindObjectByID(wl_proxy_get_id((struct wl_proxy *)foreign)), 10.0, 10.0);
    SendEvent(pointer, "frame");
    UnlockCompositor();
    settle();
    CHECK_INT(take_wheel_events(events, SDL_arraysize(events)), 0);

    wl_surface_destroy(foreign);
    stop_video();
}

static int take_events(Uint32 type)
{
    SDL_Event events[8];
    return SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, type, type);
}

static void destroy_window_during(const char *gesture, Uint32 begin, Uint32 end)
{
    SDL_Window *window = create_window(320, 240);
    struct wl_resource *surface;

    LockCompositor();
    surface = get_surface(window);
    pointer_enter(FindObject("wl_pointer", 0), surface, 10.0, 10.0);
    SendEvent(FindObject(gesture, 0), "begin", NextSerial(), CompositorTime(), surface, 2u);
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(begin), 1);
    CHECK_INT(take_events(end), 0);

    SDL_DestroyWindow(window);
    settle();
    CHECK_INT(take_events(end), 1);

    /* The compositor ends the gesture when the fingers are lifted */
    LockCompositor();
    SendEvent(FindObject(gesture, 0), "end", NextSerial(), CompositorTime(), 1);
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(end), 0);
}

static void destroy_window_during_gesture(void)
{
    AddGlobal(&zwp_pointer_gestures_v1_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    destroy_window_during("zwp_pointer_gesture_pinch_v1", SDL_EVENT_PINCH_BEGIN, SDL_EVENT_PINCH_END);
    destroy_window_during("zwp_pointer_gesture_hold_v1", SDL_EVENT_HOLD_BEGIN, SDL_EVENT_HOLD_END);
    stop_video();
}

/* Older compositors don't have the hold gesture, and end the connection if a client asks for it. */
static void gestures_without_hold(void)
{
    SDL_Window *window;

    AddGlobal(&zwp_pointer_gestures_v1_interface, 2);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240);
    LockCompositor();
    CHECK_INT(CountObjects("zwp_pointer_gesture_hold_v1"), 0);
    pointer_enter(FindObject("wl_pointer", 0), get_surface(window), 10.0, 10.0);
    SendEvent(FindObject("zwp_pointer_gesture_pinch_v1", 0), "begin", NextSerial(), CompositorTime(), get_surface(window), 2u);
    SendEvent(FindObject("zwp_pointer_gesture_pinch_v1", 0), "end", NextSerial(), CompositorTime(), 0);
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_PINCH_BEGIN), 1);
    CHECK_INT(take_events(SDL_EVENT_PINCH_END), 1);
    stop_video();
}

/* The user disconnects a touchpad and connects it again. */
static void gesture_after_pointer_returns(void)
{
    static const char *const gestures[] = { "zwp_pointer_gesture_pinch_v1", "zwp_pointer_gesture_hold_v1" };
    SDL_Window *window;
    struct wl_resource *surface;
    int i, j;

    AddGlobal(&zwp_pointer_gestures_v1_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    SendEvent(FindObject("wl_seat", 0), "capabilities", 0u);
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("wl_pointer"), 0);
    CHECK_INT(CountObjects(gestures[0]), 0);
    CHECK_INT(CountObjects(gestures[1]), 0);
    SendEvent(FindObject("wl_seat", 0), "capabilities", SEAT_POINTER);
    UnlockCompositor();
    settle();

    /* The events are for all objects that the client has. */
    LockCompositor();
    surface = get_surface(window);
    pointer_enter(FindObject("wl_pointer", 0), surface, 10.0, 10.0);
    for (i = 0; i < 2; ++i) {
        for (j = 0; j < CountObjects(gestures[i]); ++j) {
            SendEvent(FindObject(gestures[i], j), "begin", NextSerial(), CompositorTime(), surface, 2u);
        }
        for (j = 0; j < CountObjects(gestures[i]); ++j) {
            SendEvent(FindObject(gestures[i], j), "end", NextSerial(), CompositorTime(), 0);
        }
    }
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_PINCH_BEGIN), 1);
    CHECK_INT(take_events(SDL_EVENT_PINCH_END), 1);
    CHECK_INT(take_events(SDL_EVENT_HOLD_BEGIN), 1);
    CHECK_INT(take_events(SDL_EVENT_HOLD_END), 1);
    stop_video();
}

static int set_cursor_requests;

static void count_set_cursor(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "set_cursor") == 0) {
        ++set_cursor_requests;
    }
}

/* A window that the application gives a role itself. SDL doesn't wait for the compositor when it destroys one. */
static SDL_Window *create_custom_window(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Window *window;

    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_WAYLAND_SURFACE_ROLE_CUSTOM_BOOLEAN, true);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 320);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 240);
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);
    settle();
    return window;
}

/* Maximizes the only window, which isn't resizable. SDL puts a second surface behind it to fill the space around it. */
static struct wl_resource *show_border(void)
{
    struct wl_array states;
    struct wl_resource *border;
    int surfaces;

    LockCompositor();
    surfaces = CountObjects("wl_surface");
    wl_array_init(&states);
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 1; /* maximized */
    *(uint32_t *)wl_array_add(&states, sizeof(uint32_t)) = 4; /* activated */
    SendEvent(FindObject("xdg_toplevel", 0), "configure", 640, 480, &states);
    SendEvent(FindObject("xdg_surface", 0), "configure", NextSerial());
    wl_array_release(&states);
    UnlockCompositor();
    settle();

    LockCompositor();
    CHECK_INT(CountObjects("wl_surface"), surfaces + 1);
    border = FindObject("wl_surface", surfaces);
    UnlockCompositor();
    return border;
}

static void destroy_window_before_frame(void)
{
    SDL_Window *window;
    struct wl_resource *pointer, *border;

    AddGlobal(&wp_viewporter_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    LockCompositor();
    pointer = FindObject("wl_pointer", 0);
    SetRequestHook(count_set_cursor);
    UnlockCompositor();

    /* The pointer enters a window, and the end of the frame arrives later */
    window = create_custom_window();
    LockCompositor();
    SendEvent(pointer, "enter", NextSerial(), get_surface(window), 10.0, 10.0);
    UnlockCompositor();
    settle();
    CHECK(SDL_GetMouseFocus() == NULL);
    LockCompositor();
    SendEvent(pointer, "frame");
    UnlockCompositor();
    settle();
    CHECK(SDL_GetMouseFocus() == window);
    CHECK(set_cursor_requests > 0);
    SDL_DestroyWindow(window);
    settle();
    CHECK(SDL_GetMouseFocus() == NULL);

    /* The window is destroyed in between, so there is nothing left to enter */
    window = create_custom_window();
    LockCompositor();
    set_cursor_requests = 0;
    SendEvent(pointer, "enter", NextSerial(), get_surface(window), 10.0, 10.0);
    UnlockCompositor();
    settle();
    SDL_DestroyWindow(window);
    LockCompositor();
    SendEvent(pointer, "frame");
    UnlockCompositor();
    SDL_PumpEvents(); /* Right away, before the memory of the surface is used again */
    settle();
    CHECK(SDL_GetMouseFocus() == NULL);
    CHECK_INT(set_cursor_requests, 0);

    /* The same with the space around the window */
    window = create_window(320, 240);
    border = show_border();
    LockCompositor();
    set_cursor_requests = 0;
    SendEvent(pointer, "enter", NextSerial(), border, 5.0, 5.0);
    UnlockCompositor();
    settle();
    SDL_DestroyWindow(window);
    LockCompositor();
    SendEvent(pointer, "frame");
    UnlockCompositor();
    SDL_PumpEvents();
    settle();
    CHECK_INT(set_cursor_requests, 0);

    stop_video();
}

static void keyboard_enter(struct wl_resource *keyboard, struct wl_resource *surface)
{
    struct wl_array keys;

    wl_array_init(&keys);
    SendEvent(keyboard, "enter", NextSerial(), surface, &keys);
    SendEvent(keyboard, "modifiers", NextSerial(), 0u, 0u, 0u, 0u);
}

/* The compositor takes away a seat while its keyboard has the focus, for example when a remote desktop session ends. */
static void remove_focused_seat(bool text_input)
{
    CompositorGlobal *seat;
    SDL_Window *window;

    if (text_input) {
        AddGlobal(&zwp_text_input_manager_v3_interface, 1);
    } else {
        AddGlobal(&wl_data_device_manager_interface, 3);
    }
    seat = AddSeat("seat0", SEAT_KEYBOARD | SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240);
    if (text_input) {
        CHECK(SDL_StartTextInput(window));
    }

    LockCompositor();
    pointer_enter(FindObject("wl_pointer", 0), get_surface(window), 10.0, 10.0);
    keyboard_enter(FindObject("wl_keyboard", 0), get_surface(window));
    UnlockCompositor();
    settle();
    CHECK(SDL_GetKeyboardFocus() == window);
    CHECK(SDL_GetMouseFocus() == window);

    LockCompositor();
    RemoveGlobal(seat);
    UnlockCompositor();
    settle();
    CHECK(SDL_GetKeyboardFocus() == NULL);
    CHECK(SDL_GetMouseFocus() == NULL);
    LockCompositor();
    CHECK_INT(CountObjects("wl_seat"), 0);
    CHECK_INT(CountObjects("wl_data_device"), 0);
    CHECK_INT(CountObjects("zwp_text_input_v3"), 0);
    UnlockCompositor();

    stop_video();
}

static void remove_seat_with_data_device(void)
{
    remove_focused_seat(false);
}

static void remove_seat_with_text_input(void)
{
    remove_focused_seat(true);
}

static CompositorGlobal *second_seat;

/* Creates a window and clicks into it with the second of two seats, which makes that seat the current one. */
static SDL_Window *start_with_second_seat(void)
{
    SDL_Window *window;
    struct wl_resource *pointer;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddGlobal(&zwp_primary_selection_device_manager_v1_interface, 1);
    AddGlobal(&xdg_activation_v1_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    second_seat = AddSeat("remote", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    pointer = FindObject("wl_pointer", 1);
    pointer_enter(pointer, get_surface(window), 10.0, 10.0);
    SendEvent(pointer, "button", NextSerial(), CompositorTime(), 0x110u, 1u);
    SendEvent(pointer, "frame");
    SendEvent(pointer, "button", NextSerial(), CompositorTime(), 0x110u, 0u);
    SendEvent(pointer, "frame");
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_MOUSE_BUTTON_UP), 1);
    return window;
}

static void remove_second_seat(void)
{
    LockCompositor();
    RemoveGlobal(second_seat);
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("wl_seat"), 1);
    UnlockCompositor();
}

static void remove_last_clicked_seat(void)
{
    SDL_Window *window = start_with_second_seat();

    remove_second_seat();
    CHECK(SDL_RaiseWindow(window));
    CHECK(SDL_SetClipboardText("text"));
    CHECK(SDL_HasClipboardText());
    CHECK(SDL_SetPrimarySelectionText("text"));
    CHECK(SDL_HasPrimarySelectionText());
    stop_video();
}

static void remove_clipboard_seat(void)
{
    start_with_second_seat();
    CHECK(SDL_SetClipboardText("text"));
    CHECK(SDL_HasClipboardText());

    remove_second_seat();
    CHECK(!SDL_HasClipboardText());
    CHECK(SDL_SetClipboardText("text"));
    CHECK(SDL_HasClipboardText());
    stop_video();
}

static void remove_primary_selection_seat(void)
{
    start_with_second_seat();
    CHECK(SDL_SetPrimarySelectionText("text"));
    CHECK(SDL_HasPrimarySelectionText());

    remove_second_seat();
    CHECK(!SDL_HasPrimarySelectionText());
    CHECK(SDL_SetPrimarySelectionText("text"));
    CHECK(SDL_HasPrimarySelectionText());
    stop_video();
}

#define KEYMAP(keycodes, symbols) \
    "xkb_keymap {\n" \
    "xkb_keycodes { minimum = 8; maximum = 255; " keycodes " };\n" \
    "xkb_types {\n" \
    "type \"ONE_LEVEL\" { modifiers = none; level_name[1] = \"Any\"; };\n" \
    "type \"TWO_LEVEL\" { modifiers = Shift; map[Shift] = 2; level_name[1] = \"Base\"; level_name[2] = \"Shift\"; };\n" \
    "};\n" \
    "xkb_compatibility { interpret Any+AnyOf(all) { action = SetMods(modifiers=modMapMods,clearLocks); }; };\n" \
    "xkb_symbols { " symbols " };\n" \
    "};\n"

/* The codes in key events. The ones in a keymap are 8 higher. */
#define KEY_1 2
#define KEY_E 18
#define KEY_Y 21
#define KEY_DEAD_ACUTE 26
#define KEY_LEFTSHIFT 42

static void send_keymap(struct wl_resource *keyboard, const char *keymap)
{
    const uint32_t size = (uint32_t)strlen(keymap) + 1;
    FILE *file = tmpfile();

    REQUIRE(file != NULL);
    REQUIRE(fwrite(keymap, 1, size, file) == size && fflush(file) == 0);
    SendEvent(keyboard, "keymap", 1u, fileno(file), size);
    fclose(file);
}

static void send_key(struct wl_resource *keyboard, uint32_t key, bool down)
{
    SendEvent(keyboard, "key", NextSerial(), CompositorTime(), key, down ? 1u : 0u);
}

/* Presses and releases a key, and returns the keycode that SDL reports. */
static SDL_Keycode type_key(uint32_t key)
{
    SDL_Event events[2];

    LockCompositor();
    send_key(FindObject("wl_keyboard", 0), key, true);
    send_key(FindObject("wl_keyboard", 0), key, false);
    UnlockCompositor();
    settle();
    REQUIRE(SDL_PeepEvents(events, 2, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 2);
    CHECK_INT(events[0].type, SDL_EVENT_KEY_DOWN);
    CHECK_INT(events[1].type, SDL_EVENT_KEY_UP);
    CHECK_INT(events[1].key.key, events[0].key.key);
    return events[0].key.key;
}

/* The second layout is active when the compositor switches to a keymap that has only one. */
static void key_after_smaller_keymap(void)
{
    static const char two_layouts[] = KEYMAP("<Y> = 29;",
        "name[group1] = \"US\"; name[group2] = \"German\"; "
        "key <Y> { type[group1] = \"ONE_LEVEL\", type[group2] = \"ONE_LEVEL\", symbols[group1] = [ y ], symbols[group2] = [ z ] };");
    static const char one_layout[] = KEYMAP("<Y> = 29;", "name[group1] = \"German\"; key <Y> { [ z ] };");
    /* Tools that type text use a layout without a name, with a key for every character. */
    static const char virtual_keyboard[] = KEYMAP("<K1> = 10;", "key <K1> { [ EuroSign ] };");
    struct wl_resource *keyboard;
    SDL_Window *window;

    AddSeat("seat0", SEAT_KEYBOARD, 8);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    keyboard = FindObject("wl_keyboard", 0);
    send_keymap(keyboard, two_layouts);
    keyboard_enter(keyboard, get_surface(window));
    UnlockCompositor();
    settle();
    CHECK_INT(type_key(KEY_Y), SDLK_Y);

    LockCompositor();
    SendEvent(keyboard, "modifiers", NextSerial(), 0u, 0u, 0u, 1u);
    UnlockCompositor();
    settle();
    CHECK_INT(type_key(KEY_Y), SDLK_Z);

    LockCompositor();
    send_keymap(keyboard, virtual_keyboard);
    UnlockCompositor();
    settle();
    CHECK_INT(type_key(KEY_1), 0x20AC);

    LockCompositor();
    send_keymap(keyboard, one_layout);
    UnlockCompositor();
    settle();
    CHECK_INT(type_key(KEY_Y), SDLK_Z);

    LockCompositor();
    SendEvent(keyboard, "modifiers", NextSerial(), 0u, 0u, 0u, 0u);
    UnlockCompositor();
    settle();
    CHECK_INT(type_key(KEY_Y), SDLK_Z);

    stop_video();
}

static struct wl_resource *tablet, *tablet_tool;

static void add_tablet(void)
{
    struct wl_resource *seat = FindObject("zwp_tablet_seat_v2", 0);

    tablet = CreateServerObject(&zwp_tablet_v2_interface, 1);
    SendEvent(seat, "tablet_added", tablet);
    SendEvent(tablet, "name", "tablet");
    SendEvent(tablet, "done");
    tablet_tool = CreateServerObject(&zwp_tablet_tool_v2_interface, 1);
    SendEvent(seat, "tool_added", tablet_tool);
    SendEvent(tablet_tool, "type", 0x140u); /* A pen */
    SendEvent(tablet_tool, "capability", 2u); /* Pressure */
    SendEvent(tablet_tool, "done");
}

static void pen_frame(void)
{
    SendEvent(tablet_tool, "frame", CompositorTime());
}

static void pen_enter(SDL_Window *window, double x, double y)
{
    SendEvent(tablet_tool, "proximity_in", NextSerial(), tablet, get_surface(window));
    SendEvent(tablet_tool, "motion", x, y);
    pen_frame();
}

static void pen_down(void)
{
    SendEvent(tablet_tool, "down", NextSerial());
    SendEvent(tablet_tool, "pressure", 30000u);
    pen_frame();
}

static void pen_up(void)
{
    SendEvent(tablet_tool, "up");
    pen_frame();
}

static void pen_leave(void)
{
    SendEvent(tablet_tool, "proximity_out");
    pen_frame();
}

static void check_pen_stroke(SDL_Window *window)
{
    static const Uint32 expected[] = {
        SDL_EVENT_PEN_PROXIMITY_IN, SDL_EVENT_PEN_MOTION, SDL_EVENT_PEN_DOWN, SDL_EVENT_PEN_UP, SDL_EVENT_PEN_PROXIMITY_OUT
    };
    SDL_Event events[16];
    int i, count;

    LockCompositor();
    pen_enter(window, 30.0, 40.0);
    pen_down();
    pen_up();
    pen_leave();
    UnlockCompositor();
    settle();
    count = SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_PEN_PROXIMITY_IN, SDL_EVENT_PEN_MOTION);
    CHECK_INT(count, SDL_arraysize(expected));
    for (i = 0; i < count && i < (int)SDL_arraysize(expected); ++i) {
        CHECK_INT(events[i].type, expected[i]);
        CHECK_INT(events[i].pproximity.windowID, SDL_GetWindowID(window));
    }
}

static int take_pen_events(void)
{
    SDL_Event events[16];
    return SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_PEN_PROXIMITY_IN, SDL_EVENT_PEN_AXIS);
}

/* The user closes a window with a keyboard shortcut while the pen is over it. */
static void destroy_window_under_pen(void)
{
    SDL_Window *window, *other;

    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    AddSeat("seat0", 0, 8);
    start_video();
    window = create_window(320, 240);
    other = create_window(320, 240);
    LockCompositor();
    add_tablet();
    UnlockCompositor();
    check_pen_stroke(other);

    LockCompositor();
    pen_enter(window, 10.0, 20.0);
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_PEN_PROXIMITY_IN), 1);
    CHECK_INT(take_events(SDL_EVENT_PEN_PROXIMITY_OUT), 0);
    take_pen_events();

    SDL_DestroyWindow(window);
    CHECK_INT(take_events(SDL_EVENT_PEN_PROXIMITY_OUT), 1);
    CHECK_INT(take_pen_events(), 0);
    LockCompositor();
    SendEvent(tablet_tool, "pressure", 10u);
    pen_frame();
    pen_leave();
    UnlockCompositor();
    settle();
    CHECK_INT(take_pen_events(), 0);

    check_pen_stroke(other);
    stop_video();
}

static void destroy_window_during_pen_stroke(void)
{
    SDL_Window *window, *other;

    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    AddSeat("seat0", 0, 8);
    start_video();
    window = create_window(320, 240);
    other = create_window(320, 240);

    LockCompositor();
    add_tablet();
    pen_enter(window, 10.0, 20.0);
    pen_down();
    SendEvent(tablet_tool, "button", NextSerial(), 0x14bu, 1u); /* BTN_STYLUS */
    pen_frame();
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_PEN_DOWN), 1);
    CHECK_INT(take_events(SDL_EVENT_PEN_BUTTON_DOWN), 1);
    CHECK_INT(take_events(SDL_EVENT_MOUSE_BUTTON_DOWN), 2);
    CHECK(SDL_GetMouseFocus() == window);
    take_pen_events();

    SDL_DestroyWindow(window);
    CHECK_INT(take_events(SDL_EVENT_PEN_UP), 1);
    CHECK_INT(take_events(SDL_EVENT_PEN_BUTTON_UP), 1);
    CHECK_INT(take_events(SDL_EVENT_PEN_PROXIMITY_OUT), 1);
    CHECK_INT(take_events(SDL_EVENT_MOUSE_BUTTON_UP), 2);
    CHECK_INT(take_pen_events(), 0);
    CHECK(SDL_GetMouseFocus() == NULL);

    LockCompositor();
    SendEvent(tablet_tool, "button", NextSerial(), 0x14bu, 0u);
    pen_up();
    pen_leave();
    UnlockCompositor();
    settle();
    CHECK_INT(take_pen_events(), 0);

    check_pen_stroke(other);
    stop_video();
}

/* The client has to destroy the object of a tablet that is gone, but not earlier. */
static void remove_tablet(void)
{
    CompositorGlobal *seat;
    SDL_Window *window;
    struct wl_resource *first;

    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    seat = AddSeat("seat0", 0, 8);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    add_tablet();
    first = tablet;
    UnlockCompositor();
    check_pen_stroke(window);

    /* The user connects a second tablet, disconnects the first one and uses the second one. */
    LockCompositor();
    add_tablet();
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("zwp_tablet_v2"), 2);
    SendEvent(first, "removed");
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("zwp_tablet_v2"), 1);
    UnlockCompositor();
    check_pen_stroke(window);

    LockCompositor();
    RemoveGlobal(seat);
    UnlockCompositor();
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("zwp_tablet_v2"), 0);
    CHECK_INT(CountObjects("zwp_tablet_tool_v2"), 0);
    CHECK_INT(CountObjects("zwp_tablet_seat_v2"), 0);
    UnlockCompositor();

    stop_video();
}

static void add_pad_group(struct wl_resource *pad)
{
    static uint32_t buttons[] = { 0, 1 };
    struct wl_resource *group = CreateServerObject(&zwp_tablet_pad_group_v2_interface, 1);
    struct wl_resource *control;
    struct wl_array array;

    array.data = buttons;
    array.size = sizeof(buttons);
    array.alloc = 0;
    SendEvent(pad, "group", group);
    SendEvent(group, "buttons", &array);
    control = CreateServerObject(&zwp_tablet_pad_ring_v2_interface, 1);
    SendEvent(group, "ring", control);
    control = CreateServerObject(&zwp_tablet_pad_strip_v2_interface, 1);
    SendEvent(group, "strip", control);
    control = CreateServerObject(&zwp_tablet_pad_strip_v2_interface, 1);
    SendEvent(group, "strip", control);
    SendEvent(group, "modes", 1u);
    SendEvent(group, "done");
}

/* The buttons, rings and strips of a tablet aren't supported, but the client has to destroy their objects too. */
static void tablet_with_buttons(void)
{
    SDL_Window *window;
    int i;

    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    AddSeat("seat0", 0, 8);
    start_video();
    window = create_window(320, 240);

    for (i = 0; i < 3; ++i) {
        struct wl_resource *pad;

        LockCompositor();
        add_tablet();
        pad = CreateServerObject(&zwp_tablet_pad_v2_interface, 1);
        SendEvent(FindObject("zwp_tablet_seat_v2", 0), "pad_added", pad);
        SendEvent(pad, "path", "/dev/input/event0");
        SendEvent(pad, "buttons", 4u);
        add_pad_group(pad);
        add_pad_group(pad);
        SendEvent(pad, "done");
        UnlockCompositor();
        settle();
        check_pen_stroke(window);

        LockCompositor();
        if (CountObjects("zwp_tablet_pad_v2") > 0) {
            SendEvent(FindObject("zwp_tablet_pad_v2", 0), "removed");
        }
        SendEvent(tablet_tool, "removed");
        SendEvent(tablet, "removed");
        UnlockCompositor();
        settle();
        LockCompositor();
        CHECK_INT(CountObjects("zwp_tablet_pad_v2"), 0);
        CHECK_INT(CountObjects("zwp_tablet_pad_group_v2"), 0);
        CHECK_INT(CountObjects("zwp_tablet_pad_ring_v2"), 0);
        CHECK_INT(CountObjects("zwp_tablet_pad_strip_v2"), 0);
        CHECK_INT(CountObjects("zwp_tablet_tool_v2"), 0);
        CHECK_INT(CountObjects("zwp_tablet_v2"), 0);
        UnlockCompositor();
    }

    stop_video();
}

/* An allocator that counts the blocks in use */
static SDL_malloc_func block_malloc;
static SDL_calloc_func block_calloc;
static SDL_realloc_func block_realloc;
static SDL_free_func block_free;
static SDL_AtomicInt num_blocks;

static void *SDLCALL counting_malloc(size_t size)
{
    void *mem = block_malloc(size);

    SDL_AddAtomicInt(&num_blocks, mem ? 1 : 0);
    return mem;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *mem = block_calloc(count, size);

    SDL_AddAtomicInt(&num_blocks, mem ? 1 : 0);
    return mem;
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    void *result = block_realloc(mem, size);

    SDL_AddAtomicInt(&num_blocks, (result && !mem) ? 1 : 0);
    return result;
}

static void SDLCALL counting_free(void *mem)
{
    SDL_AddAtomicInt(&num_blocks, mem ? -1 : 0);
    block_free(mem);
}

static void add_tablet_tool(int seat, uint32_t type)
{
    struct wl_resource *tool;

    LockCompositor();
    tool = CreateServerObject(&zwp_tablet_tool_v2_interface, 1);
    SendEvent(FindObject("zwp_tablet_seat_v2", seat), "tool_added", tool);
    SendEvent(tool, "type", type);
    SendEvent(tool, "done");
    UnlockCompositor();
}

/* Quits while tools are there and returns how many blocks of memory are left. */
static int quit_with_tools(int num_pens, int num_other_tools)
{
    int num_clients = 1;
    int i;

    start_video();
    for (i = 0; i < num_pens; ++i) {
        add_tablet_tool(i & 1, 0x140); /* A pen */
    }
    for (i = 0; i < num_other_tools; ++i) {
        add_tablet_tool(i & 1, 0x146); /* A mouse, which works only on the tablet */
    }
    settle();
    LockCompositor();
    CHECK_INT(CountObjects("zwp_tablet_tool_v2"), num_pens + num_other_tools);
    UnlockCompositor();
    CHECK_INT(wl_display_get_error(get_display()), 0);
    SDL_Quit();

    while (num_clients > 0) {
        SDL_Delay(1);
        LockCompositor();
        num_clients = CountObjects("wl_compositor");
        UnlockCompositor();
    }
    return SDL_GetAtomicInt(&num_blocks);
}

static void quit_with_tablet_tools(void)
{
    int expected;

    SDL_GetMemoryFunctions(&block_malloc, &block_calloc, &block_realloc, &block_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    AddSeat("seat0", 0, 8);
    AddSeat("seat1", 0, 8);
    quit_with_tools(0, 0);
    expected = quit_with_tools(0, 0);
    CHECK_INT(quit_with_tools(3, 0), expected);
    CHECK_INT(quit_with_tools(0, 1), expected);
    CHECK_INT(quit_with_tools(4, 5), expected);
    StopCompositor();
}

/* Sends both events of a key at once and returns the number of KEY_DOWN events. */
static int press_and_release_key(uint32_t press_time, uint32_t release_time)
{
    struct wl_resource *keyboard;

    LockCompositor();
    keyboard = FindObject("wl_keyboard", 0);
    SendEvent(keyboard, "key", NextSerial(), press_time, KEY_Y, 1u);
    SendEvent(keyboard, "key", NextSerial(), release_time, KEY_Y, 0u);
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_KEY_UP), 1);
    return take_events(SDL_EVENT_KEY_DOWN);
}

static void key_release_older_than_press(void)
{
    static const char keymap[] = KEYMAP("<Y> = 29;", "name[group1] = \"US\"; key <Y> { [ y ] };");
    struct wl_resource *keyboard;
    SDL_Window *window;
    uint32_t now;

    AddSeat("seat0", SEAT_KEYBOARD, 8);
    start_video();
    window = create_window(320, 240);
    LockCompositor();
    keyboard = FindObject("wl_keyboard", 0);
    send_keymap(keyboard, keymap);
    SendEvent(keyboard, "repeat_info", 1, 600); /* One per second, after 600 ms */
    keyboard_enter(keyboard, get_surface(window));
    UnlockCompositor();
    settle();

    now = CompositorTime();
    CHECK_INT(press_and_release_key(now, now + 2), 1);
    CHECK_INT(press_and_release_key(now, now), 1);
    CHECK_INT(press_and_release_key(now, now + 700), 2);
    CHECK_INT(press_and_release_key(now, now + 1700), 3);

    /* The time of the events comes from different clocks if a second keyboard or a tool releases the key. */
    CHECK_INT(press_and_release_key(now, now - 1), 1);
    CHECK_INT(press_and_release_key(now + 5000, now), 1);

    /* The time starts again at 0 after 49.7 days. */
    CHECK_INT(press_and_release_key(0xFFFFFFF0u, 0xFFFFFFF0u + 300u), 1);
    CHECK_INT(press_and_release_key(0xFFFFFFF0u, 0xFFFFFFF0u + 700u), 2);

    stop_video();
}

static struct wl_resource *start_text_input(int repeat_rate, int repeat_delay)
{
    static const char keymap[] = KEYMAP("<E> = 26; <ACUTE> = 34; <LFSH> = 50;",
        "name[group1] = \"US intl\"; key <E> { type = \"TWO_LEVEL\", [ e, E ] }; key <ACUTE> { [ dead_acute ] }; "
        "key <LFSH> { repeat = No, [ Shift_L ] }; modifier_map Shift { <LFSH> };");
    struct wl_resource *keyboard;
    SDL_Window *window;

    AddSeat("seat0", SEAT_KEYBOARD, 8);
    start_video();
    window = create_window(320, 240);
    REQUIRE(SDL_StartTextInput(window));

    LockCompositor();
    keyboard = FindObject("wl_keyboard", 0);
    send_keymap(keyboard, keymap);
    SendEvent(keyboard, "repeat_info", repeat_rate, repeat_delay);
    keyboard_enter(keyboard, get_surface(window));
    UnlockCompositor();
    settle();
    return keyboard;
}

static void send_shift(struct wl_resource *keyboard, bool down)
{
    send_key(keyboard, KEY_LEFTSHIFT, down);
    SendEvent(keyboard, "modifiers", NextSerial(), down ? 1u : 0u, 0u, 0u, 0u);
}

/* Checks the text of all text events since the last call. */
static void check_text(const char *expected)
{
    char text[64];
    SDL_Event event;

    text[0] = '\0';
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) == 1) {
        SDL_strlcat(text, event.text.text, sizeof(text));
    }
    if (strcmp(text, expected) != 0) {
        printf("The text is \"%s\", expected \"%s\"\n", text, expected);
        CHECK(!"unexpected text");
    }
}

/* A fast typist presses Shift before the dead key is up again. */
static void shift_before_dead_key_release(void)
{
    struct wl_resource *keyboard = start_text_input(1, 600);
    uint32_t now;

    LockCompositor();
    send_key(keyboard, KEY_DEAD_ACUTE, true);
    send_key(keyboard, KEY_DEAD_ACUTE, false);
    send_shift(keyboard, true);
    send_key(keyboard, KEY_E, true);
    send_key(keyboard, KEY_E, false);
    send_shift(keyboard, false);
    UnlockCompositor();
    settle();
    check_text("\xC3\x89");

    LockCompositor();
    send_key(keyboard, KEY_DEAD_ACUTE, true);
    send_shift(keyboard, true);
    send_key(keyboard, KEY_DEAD_ACUTE, false);
    send_key(keyboard, KEY_E, true);
    send_key(keyboard, KEY_E, false);
    send_shift(keyboard, false);
    UnlockCompositor();
    settle();
    check_text("\xC3\x89");

    /* Shift still changes the text of a letter that repeats. The repeats that are due are sent before the release. */
    LockCompositor();
    now = CompositorTime();
    SendEvent(keyboard, "key", NextSerial(), now, KEY_E, 1u);
    SendEvent(keyboard, "key", NextSerial(), now + 700, KEY_E, 0u);
    SendEvent(keyboard, "key", NextSerial(), now, KEY_E, 1u);
    send_shift(keyboard, true);
    SendEvent(keyboard, "key", NextSerial(), now + 700, KEY_E, 0u);
    UnlockCompositor();
    settle();
    check_text("eeeE");

    stop_video();
}

static void shift_while_dead_key_repeats(void)
{
    struct wl_resource *keyboard = start_text_input(100, 1);

    LockCompositor();
    send_key(keyboard, KEY_DEAD_ACUTE, true);
    send_shift(keyboard, true);
    UnlockCompositor();
    settle();
    SDL_Delay(30);
    settle();
    CHECK(take_events(SDL_EVENT_KEY_DOWN) > 2);
    check_text("");

    stop_video();
}

/* The requests that confine and warp the pointer, in surface coordinates */
static SDL_Rect last_region, confine_region;
static int confine_requests, lock_requests, warp_requests;
static double warp_x, warp_y;
static bool warp_pending;

static void watch_pointer_constraints(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(interface, "wl_region") == 0 && strcmp(request, "add") == 0) {
        last_region.x = args[0].i;
        last_region.y = args[1].i;
        last_region.w = args[2].i;
        last_region.h = args[3].i;
    } else if (strcmp(request, "confine_pointer") == 0) {
        confine_region = last_region;
        ++confine_requests;
    } else if (strcmp(request, "lock_pointer") == 0) {
        ++lock_requests;
    } else if (strcmp(request, "set_cursor_position_hint") == 0) {
        warp_x = wl_fixed_to_double(args[0].f);
        warp_y = wl_fixed_to_double(args[1].f);
        warp_pending = true;
        ++warp_requests;
    } else if (warp_pending && strcmp(interface, "zwp_locked_pointer_v1") == 0 && strcmp(request, "destroy") == 0) {
        /* The end of the lock moves the pointer to the position in the hint */
        SendEvent(FindObject("wl_pointer", 0), "motion", CompositorTime(), warp_x, warp_y);
        SendEvent(FindObject("wl_pointer", 0), "frame");
        warp_pending = false;
    }
}

static void check_confine_region(int x, int y, int w, int h)
{
    /* If the pointer had to move there first, SDL requests it again at the new position. */
    CHECK_INT(confine_requests, 1 + warp_requests);
    CHECK_INT(confine_region.x, x);
    CHECK_INT(confine_region.y, y);
    CHECK_INT(confine_region.w, w);
    CHECK_INT(confine_region.h, h);
}

static void check_warp(double x, double y)
{
    CHECK_INT(warp_requests, 1);
    CHECK(warp_x == x);
    CHECK(warp_y == y);
    CHECK(warp_x >= confine_region.x && warp_x < confine_region.x + confine_region.w);
    CHECK(warp_y >= confine_region.y && warp_y < confine_region.y + confine_region.h);
}

/* Moves the pointer to a position of the surface and confines it. */
static void set_mouse_rect(SDL_Window *window, double x, double y, const SDL_Rect *rect)
{
    CHECK(SDL_SetWindowMouseRect(window, NULL));
    settle();
    LockCompositor();
    SendEvent(FindObject("wl_pointer", 0), "motion", CompositorTime(), x, y);
    SendEvent(FindObject("wl_pointer", 0), "frame");
    UnlockCompositor();
    settle();

    LockCompositor();
    confine_requests = 0;
    lock_requests = 0;
    warp_requests = 0;
    SetRequestHook(watch_pointer_constraints);
    UnlockCompositor();
    CHECK(SDL_SetWindowMouseRect(window, rect));
    settle();
}

/* Creates a window with keyboard and pointer focus. */
static SDL_Window *start_with_pointer_constraints(void)
{
    SDL_Window *window;

    AddGlobal(&zwp_pointer_constraints_v1_interface, 1);
    AddSeat("seat0", SEAT_POINTER | SEAT_KEYBOARD, 8);
    start_video();
    window = create_window(320, 240);
    LockCompositor();
    keyboard_enter(FindObject("wl_keyboard", 0), get_surface(window));
    pointer_enter(FindObject("wl_pointer", 0), get_surface(window), 10.0, 10.0);
    UnlockCompositor();
    settle();
    return window;
}

static void mouse_rect_in_emulated_mode(void)
{
    static const SDL_Rect rect = { 600, 250, 200, 150 };
    SDL_DisplayMode mode;
    SDL_Window *window;
    float x, y;

    AddGlobal(&wp_viewporter_interface, 1);
    AddGlobal(&zxdg_output_manager_v1_interface, 3);
    window = start_with_pointer_constraints();
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 1280, 720, 0.0f, false, &mode));
    REQUIRE(mode.w == 1280 && mode.h == 720);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_SyncWindow(window));

    /* The surface is 1920x1080, so window coordinates are 2/3 of the ones that the compositor uses. */
    set_mouse_rect(window, 1050.0, 510.0, &rect);
    SDL_GetMouseState(&x, &y);
    CHECK_INT(SDL_lroundf(x), 700);
    CHECK_INT(SDL_lroundf(y), 340);
    check_confine_region(900, 375, 300, 225);
    CHECK_INT(warp_requests, 0);

    set_mouse_rect(window, 300.0, 150.0, &rect);
    check_confine_region(900, 375, 300, 225);
    check_warp(900.75, 375.75);

    set_mouse_rect(window, 1800.0, 900.0, &rect);
    check_confine_region(900, 375, 300, 225);
    check_warp(1199.25, 599.25);

    stop_video();
}

static void mouse_rect_in_high_dpi_window(void)
{
    static const SDL_Rect rect = { 11, 21, 100, 90 };
    SDL_Window *window;
    float x, y;

    AddGlobal(&wp_fractional_scale_manager_v1_interface, 1);
    AddGlobal(&wp_viewporter_interface, 1);
    AddGlobal(&zxdg_output_manager_v1_interface, 3);
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1");
    window = start_with_pointer_constraints();
    LockCompositor();
    SendEvent(FindObject("wp_fractional_scale_v1", 0), "preferred_scale", 240u); /* 200% */
    UnlockCompositor();
    settle();

    /* The window has pixel coordinates, two for each unit of the compositor. */
    set_mouse_rect(window, 50.0, 50.0, &rect);
    SDL_GetMouseState(&x, &y);
    CHECK_INT(SDL_lroundf(x), 100);
    CHECK_INT(SDL_lroundf(y), 100);
    check_confine_region(5, 10, 51, 46);
    CHECK_INT(warp_requests, 0);

    set_mouse_rect(window, 150.0, 110.0, &rect);
    check_confine_region(5, 10, 51, 46);
    check_warp(55.25, 55.25);

    set_mouse_rect(window, 1.0, 1.0, &rect);
    check_confine_region(5, 10, 51, 46);
    check_warp(5.75, 10.75);

    stop_video();
}

/* Most window coordinates have no exact equivalent on the surface here, and the compositor only knows the rounded ones. */
static void mouse_rect_in_fractional_window(void)
{
    static const SDL_Rect rect = { 101, 53, 100, 90 };
    SDL_Window *window;
    float x, y;

    AddGlobal(&wp_fractional_scale_manager_v1_interface, 1);
    AddGlobal(&wp_viewporter_interface, 1);
    AddGlobal(&zxdg_output_manager_v1_interface, 3);
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1");
    window = start_with_pointer_constraints();
    LockCompositor();
    SendEvent(FindObject("wp_fractional_scale_v1", 0), "preferred_scale", 180u); /* 150% */
    UnlockCompositor();
    settle();

    /* The position that the compositor reports after the warp is inside of the rect, so there is nothing left to do. */
    set_mouse_rect(window, 10.0, 10.0, &rect);
    settle();
    CHECK_INT(warp_requests, 1);
    SDL_GetMouseState(&x, &y);
    CHECK_INT(SDL_floorf(x), 101);
    CHECK_INT(SDL_floorf(y), 53);

    stop_video();
}

/* A slider lets the pointer move along a line. */
static void mouse_rect_with_one_row_or_column(void)
{
    static const SDL_Rect row = { 20, 30, 100, 1 };
    static const SDL_Rect column = { 20, 30, 1, 100 };
    static const SDL_Rect pixel = { 20, 30, 1, 1 };
    SDL_Window *window = start_with_pointer_constraints();

    set_mouse_rect(window, 20.0, 30.0, &row);
    check_confine_region(20, 30, 100, 1);
    CHECK_INT(lock_requests, 0);

    set_mouse_rect(window, 20.0, 30.0, &column);
    check_confine_region(20, 30, 1, 100);
    CHECK_INT(lock_requests, 0);

    /* There is nowhere to go here, so the pointer is locked to stop it from moving within the pixel. */
    set_mouse_rect(window, 20.0, 30.0, &pixel);
    CHECK_INT(confine_requests, 0);
    CHECK_INT(lock_requests, 1);

    stop_video();
}

static void count_confine_requests(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "confine_pointer") == 0) {
        ++confine_requests;
    }
}

static void ignore_constraints(void)
{
    LockCompositor();
    confine_requests = 0;
    SetRequestHook(count_confine_requests);
    SetPointerConstraints(false);
    UnlockCompositor();
}

static void check_confinement_is_tried_again(const SDL_Rect *rect)
{
    const double x = rect->x + rect->w / 2;
    const double y = rect->y + rect->h / 2;

    settle();
    CHECK_INT(confine_requests, 1);

    /* The user moves the pointer into the rectangle. */
    LockCompositor();
    SetPointerConstraints(true);
    SendEvent(FindObject("wl_pointer", 0), "motion", CompositorTime(), x, y);
    SendEvent(FindObject("wl_pointer", 0), "frame");
    UnlockCompositor();
    settle();
    CHECK_INT(confine_requests, 2);

    /* That was enough. */
    LockCompositor();
    SendEvent(FindObject("wl_pointer", 0), "motion", CompositorTime(), x + 1.0, y);
    SendEvent(FindObject("wl_pointer", 0), "frame");
    UnlockCompositor();
    settle();
    CHECK_INT(confine_requests, 2);
}

/* Some compositors confine the pointer only if it's already in the region. They don't have to move it there, so SDL tries
 * it again when the pointer moves. An earlier constraint doesn't change that. */
static void mouse_rect_after_other_constraint(void)
{
    static const SDL_Rect rects[] = { { 20, 20, 50, 50 }, { 200, 100, 50, 50 }, { 100, 180, 50, 50 } };
    SDL_Window *window;

    AddGlobal(&zwp_relative_pointer_manager_v1_interface, 1);
    window = start_with_pointer_constraints();
    ignore_constraints();
    CHECK(SDL_SetWindowMouseRect(window, &rects[0]));
    check_confinement_is_tried_again(&rects[0]);

    ignore_constraints();
    CHECK(SDL_SetWindowMouseRect(window, &rects[1]));
    check_confinement_is_tried_again(&rects[1]);

    /* This needs a lock, and the pointer is confined again afterwards. */
    ignore_constraints();
    SDL_WarpMouseInWindow(window, 210.0f, 110.0f);
    check_confinement_is_tried_again(&rects[1]);

    CHECK(SDL_SetWindowMouseRect(window, NULL));
    CHECK(SDL_SetWindowRelativeMouseMode(window, true));
    settle();
    CHECK(SDL_SetWindowRelativeMouseMode(window, false));
    settle();
    ignore_constraints();
    CHECK(SDL_SetWindowMouseRect(window, &rects[2]));
    check_confinement_is_tried_again(&rects[2]);

    stop_video();
}

static bool take_finger_event(Uint32 type, SDL_TouchFingerEvent *finger)
{
    SDL_Event event;

    SDL_zerop(finger);
    if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) != 1) {
        return false;
    }
    *finger = event.tfinger;
    return true;
}

static void touch_motion(double x, double y)
{
    LockCompositor();
    SendEvent(FindObject("wl_touch", 0), "motion", CompositorTime(), 0, x, y);
    SendEvent(FindObject("wl_touch", 0), "frame");
    UnlockCompositor();
    settle();
}

static void touch_down(SDL_Window *window, double x, double y)
{
    LockCompositor();
    SendEvent(FindObject("wl_touch", 0), "down", NextSerial(), CompositorTime(), get_surface(window), 0, x, y);
    SendEvent(FindObject("wl_touch", 0), "frame");
    UnlockCompositor();
    settle();
}

static void touch_up(void)
{
    LockCompositor();
    SendEvent(FindObject("wl_touch", 0), "up", NextSerial(), CompositorTime(), 0);
    SendEvent(FindObject("wl_touch", 0), "frame");
    UnlockCompositor();
    settle();
}

/* The same position has the same normalized coordinates in all events, and they are in the range of 0 to 1. */
static void touch_coordinates(void)
{
    SDL_TouchFingerEvent down, finger;
    SDL_Window *window;

    AddSeat("seat0", SEAT_TOUCH, 8);
    start_video();
    window = create_window(320, 240);

    /* A finger that rests in the middle, and then moves to the first and the last pixel */
    touch_down(window, 160.5, 120.25);
    CHECK(take_finger_event(SDL_EVENT_FINGER_DOWN, &down));
    CHECK(down.x > 0.5f && down.x < 0.51f);
    CHECK(down.y > 0.5f && down.y < 0.51f);
    touch_motion(160.5, 120.25);
    CHECK(!take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    touch_motion(0.0, 0.0);
    CHECK(take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    CHECK(finger.x == 0.0f && finger.y == 0.0f);
    CHECK(finger.dx == -down.x && finger.dy == -down.y);
    touch_motion(319.0, 239.0);
    CHECK(take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    CHECK(finger.x == 1.0f && finger.y == 1.0f);

    /* It can leave the window, which isn't hidden from the application. */
    touch_motion(-32.0, 480.0);
    CHECK(take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    CHECK(finger.x < -0.09f && finger.y > 1.9f);
    touch_up();
    CHECK(take_finger_event(SDL_EVENT_FINGER_UP, &finger));

    /* A finger in the bottom right corner */
    touch_down(window, 319.75, 239.75);
    CHECK(take_finger_event(SDL_EVENT_FINGER_DOWN, &down));
    CHECK(down.x > 0.99f && down.x <= 1.0f);
    CHECK(down.y > 0.99f && down.y <= 1.0f);
    touch_motion(319.75, 239.75);
    CHECK(!take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    touch_up();
    CHECK(take_finger_event(SDL_EVENT_FINGER_UP, &finger));
    CHECK(finger.x == down.x && finger.y == down.y);

    stop_video();
}

/* If SDL runs out of memory, a touch can get lost, but the next one works. */
static void touch_without_memory(void)
{
    SDL_TouchFingerEvent finger;
    SDL_Window *window;
    int num_touches = 0;
    bool failed;

    AddSeat("seat0", SEAT_TOUCH, 8);
    start_video();
    window = create_window(320, 240);

    do {
        FailAllocation(num_touches);
        touch_down(window, 10.0, 10.0);
        failed = RestoreAllocations();
        touch_up();
        CHECK(SDL_GetMouseFocus() == NULL);
        SDL_FlushEvents(SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED);

        touch_down(window, 20.0, 20.0);
        CHECK(take_finger_event(SDL_EVENT_FINGER_DOWN, &finger));
        CHECK(SDL_GetMouseFocus() == window);
        touch_up();
        CHECK(take_finger_event(SDL_EVENT_FINGER_UP, &finger));
        CHECK(SDL_GetMouseFocus() == NULL);
        ++num_touches;
    } while (failed && num_touches < 100);
    CHECK(num_touches > 1);
    CHECK(!failed);

    stop_video();
}

/* Touches in the space around a window aren't for the window, but SDL keeps track of them. */
static void touch_on_border(bool destroy)
{
    SDL_TouchFingerEvent finger;
    SDL_Window *window;
    struct wl_resource *touch, *border;

    AddGlobal(&wp_viewporter_interface, 1);
    AddSeat("seat0", SEAT_TOUCH, 8);
    start_video();
    window = create_window(320, 240);
    border = show_border();
    LockCompositor();
    touch = FindObject("wl_touch", 0);
    SendEvent(touch, "down", NextSerial(), CompositorTime(), border, 0, 5.0, 5.0);
    SendEvent(touch, "frame");
    UnlockCompositor();
    settle();
    CHECK(!take_finger_event(SDL_EVENT_FINGER_DOWN, &finger));

    if (destroy) {
        SDL_DestroyWindow(window);
        touch_motion(6.0, 5.0);
        touch_up();
    } else {
        LockCompositor();
        SendEvent(touch, "cancel");
        UnlockCompositor();
        settle();

        /* The window has the mouse focus as long as it's touched. */
        touch_down(window, 10.0, 10.0);
        CHECK(take_finger_event(SDL_EVENT_FINGER_DOWN, &finger));
        CHECK(SDL_GetMouseFocus() == window);
        touch_up();
        CHECK(take_finger_event(SDL_EVENT_FINGER_UP, &finger));
        CHECK(SDL_GetMouseFocus() == NULL);
    }
    CHECK(!take_finger_event(SDL_EVENT_FINGER_MOTION, &finger));
    CHECK(!take_finger_event(SDL_EVENT_FINGER_UP, &finger));
    CHECK(!take_finger_event(SDL_EVENT_FINGER_CANCELED, &finger));
    stop_video();
}

static void cancel_touch_on_border(void)
{
    touch_on_border(false);
}

static void destroy_window_during_border_touch(void)
{
    touch_on_border(true);
}

static bool dropped_repeat;

/* Drops the first repeat, but only after the next one is due. */
static bool SDLCALL drop_first_repeat(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.repeat && !dropped_repeat) {
        dropped_repeat = true;
        SDL_Delay(100);
        return false;
    }
    return true;
}

/* The next key repeat has to end the wait for events, even if it was due before the wait started. */
static void key_repeat_due_before_wait(void)
{
    static const char keymap[] = KEYMAP("<Y> = 29;", "name[group1] = \"US\"; key <Y> { [ y ] };");
    struct wl_resource *keyboard;
    SDL_Window *window;
    SDL_Event event;

    AddSeat("seat0", SEAT_KEYBOARD, 8);
    start_video();
    window = create_window(320, 240);

    LockCompositor();
    keyboard = FindObject("wl_keyboard", 0);
    send_keymap(keyboard, keymap);
    SendEvent(keyboard, "repeat_info", 25, 300); /* Every 40 ms, after 300 ms */
    keyboard_enter(keyboard, get_surface(window));
    UnlockCompositor();
    settle();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_SetEventFilter(drop_first_repeat, NULL);
    LockCompositor();
    send_key(keyboard, KEY_Y, true);
    UnlockCompositor();
    REQUIRE(SDL_WaitEventTimeout(&event, 5000));
    CHECK_INT(event.type, SDL_EVENT_KEY_DOWN);
    CHECK(!event.key.repeat);

    SDL_zero(event);
    CHECK(SDL_WaitEventTimeout(&event, 1500));
    CHECK_INT(event.type, SDL_EVENT_KEY_DOWN);
    CHECK(event.key.repeat);
    CHECK(dropped_repeat);
    SDL_SetEventFilter(NULL, NULL);

    stop_video();
}

/* SDL doesn't change the mode of the output for exclusive fullscreen, so this is the user's choice. */
static void output_mode_change_in_exclusive_fullscreen(void)
{
    const SDL_DisplayID display = 1;
    const SDL_DisplayMode *desktop;
    SDL_DisplayMode mode;
    SDL_Window *window;
    SDL_Rect bounds;

    AddGlobal(&wp_viewporter_interface, 1);
    start_video();
    window = create_window(320, 240);
    REQUIRE(SDL_GetPrimaryDisplay() == display);
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(display, 1280, 720, 0.0f, false, &mode));
    REQUIRE(mode.w == 1280 && mode.h == 720);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);

    LockCompositor();
    SendEvent(FindObject("wl_output", 0), "mode", 3u, 2560, 1440, 60000);
    SendEvent(FindObject("wl_output", 0), "done");
    UnlockCompositor();
    settle();

    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(SDL_SyncWindow(window));
    desktop = SDL_GetDesktopDisplayMode(display);
    REQUIRE(desktop != NULL);
    CHECK_INT(desktop->w, 2560);
    CHECK_INT(desktop->h, 1440);
    CHECK(SDL_GetDisplayBounds(display, &bounds));
    CHECK_INT(bounds.w, 2560);
    CHECK_INT(bounds.h, 1440);

    stop_video();
}

static const RegressionCase cases[] = {
    { "axis_stop_without_focus", axis_stop_without_focus },
    { "destroy_window_during_gesture", destroy_window_during_gesture },
    { "gestures_without_hold", gestures_without_hold },
    { "gesture_after_pointer_returns", gesture_after_pointer_returns },
    { "destroy_window_before_frame", destroy_window_before_frame },
    { "remove_seat_with_data_device", remove_seat_with_data_device },
    { "remove_seat_with_text_input", remove_seat_with_text_input },
    { "remove_last_clicked_seat", remove_last_clicked_seat },
    { "remove_clipboard_seat", remove_clipboard_seat },
    { "remove_primary_selection_seat", remove_primary_selection_seat },
    { "key_after_smaller_keymap", key_after_smaller_keymap },
    { "destroy_window_under_pen", destroy_window_under_pen },
    { "destroy_window_during_pen_stroke", destroy_window_during_pen_stroke },
    { "remove_tablet", remove_tablet },
    { "tablet_with_buttons", tablet_with_buttons },
    { "quit_with_tablet_tools", quit_with_tablet_tools },
    { "key_release_older_than_press", key_release_older_than_press },
    { "key_repeat_due_before_wait", key_repeat_due_before_wait },
    { "shift_before_dead_key_release", shift_before_dead_key_release },
    { "shift_while_dead_key_repeats", shift_while_dead_key_repeats },
    { "mouse_rect_in_emulated_mode", mouse_rect_in_emulated_mode },
    { "mouse_rect_in_high_dpi_window", mouse_rect_in_high_dpi_window },
    { "mouse_rect_in_fractional_window", mouse_rect_in_fractional_window },
    { "mouse_rect_with_one_row_or_column", mouse_rect_with_one_row_or_column },
    { "output_mode_change_in_exclusive_fullscreen", output_mode_change_in_exclusive_fullscreen },
    { "mouse_rect_after_other_constraint", mouse_rect_after_other_constraint },
    { "touch_coordinates", touch_coordinates },
    { "touch_without_memory", touch_without_memory },
    { "cancel_touch_on_border", cancel_touch_on_border },
    { "destroy_window_during_border_touch", destroy_window_during_border_touch },
    { NULL, NULL }
};

/* Keeps the user's session and settings out of the test. This is for libraries too, so it changes the real environment. */
static void set_environment(void)
{
    setenv("WAYLAND_DISPLAY", "regression", 1);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" TEST_DIR "/none", 1);
    setenv("XCURSOR_PATH", TEST_DIR, 1);
    setenv("XCOMPOSEFILE", TEST_DIR "/compose", 1);
    setenv("XKB_CONFIG_ROOT", TEST_DIR, 1);
    setenv("LC_ALL", "C", 1);
    unsetenv("SDL_IM_MODULE");
    unsetenv("XCURSOR_SIZE");
    unsetenv("XCURSOR_THEME");
    unsetenv("XDG_ACTIVATION_TOKEN");
    unsetenv("XDG_CURRENT_DESKTOP");
    unsetenv("XMODIFIERS");
}

int main(int argc, char *argv[])
{
    set_environment();
#ifndef HAVE_ASAN
    REQUIRE(SDL_SetMemoryFunctions(poison_malloc, poison_calloc, poison_realloc, poison_free));
#endif
    StartCompositor();
    return RunRegressionCases(argc, argv, cases);
}
