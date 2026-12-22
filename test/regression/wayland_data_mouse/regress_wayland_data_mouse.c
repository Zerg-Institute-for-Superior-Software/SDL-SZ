/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Drag and drop, the clipboard and cursors of the Wayland backend, driven by a compositor in this process */

#include "SDL_internal.h"
#include "video/SDL_sysvideo.h"

#include <unistd.h>
#include <wayland-client.h>

#include "../../testautomation_memory.h"
#include "compositor.h"
#include "regression.h"

/* Optional protocols, compiled into SDL */
extern const struct wl_interface wl_data_device_manager_interface;
extern const struct wl_interface wl_data_offer_interface;
extern const struct wl_interface zwp_primary_selection_device_manager_v1_interface;
extern const struct wl_interface zwp_primary_selection_offer_v1_interface;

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

static SDL_Window *create_window(int w, int h, SDL_WindowFlags flags)
{
    SDL_Window *window = SDL_CreateWindow("test", w, h, flags);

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

/* Tells the client about data of another client. */
static struct wl_resource *create_offer(const char *mime_type)
{
    struct wl_resource *offer = CreateServerObject(&wl_data_offer_interface, 3);

    SendEvent(FindObject("wl_data_device", 0), "data_offer", offer);
    SendEvent(offer, "offer", mime_type);
    return offer;
}

/* What the other client sends for a type. It sends nothing for other types. */
static const char *offered_type;
static const char *offered_data;
static size_t offered_size;

static void send_offered_data(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "receive") == 0 && offered_type && strcmp(args[0].s, offered_type) == 0) {
        REQUIRE(write(args[1].h, offered_data, offered_size) == (ssize_t)offered_size);
    }
}

/* The user drags something from another client into the window. */
static void drag_enter(SDL_Window *window, const char *mime_type)
{
    LockCompositor();
    SendEvent(FindObject("wl_data_device", 0), "enter", NextSerial(), get_surface(window), 10.0, 20.0, create_offer(mime_type));
    UnlockCompositor();
    settle();
}

static void drag_motion(void)
{
    LockCompositor();
    SendEvent(FindObject("wl_data_device", 0), "motion", CompositorTime(), 30.0, 40.0);
    UnlockCompositor();
    settle();
}

static void drag_leave(void)
{
    LockCompositor();
    SendEvent(FindObject("wl_data_device", 0), "leave");
    UnlockCompositor();
    settle();
}

static void drag_drop(void)
{
    LockCompositor();
    SendEvent(FindObject("wl_data_device", 0), "drop");
    SendEvent(FindObject("wl_data_device", 0), "leave");
    UnlockCompositor();
    settle();
}

static int take_drop_events(SDL_Event *events, int count)
{
    return SDL_PeepEvents(events, count, SDL_GETEVENT, SDL_EVENT_DROP_FILE, SDL_EVENT_DROP_POSITION);
}

static void check_drop_events(SDL_Window *window, const Uint32 *types, int count)
{
    SDL_Event events[8];
    int i;

    CHECK_INT(take_drop_events(events, SDL_arraysize(events)), count);
    for (i = 0; i < count; ++i) {
        CHECK_INT(events[i].type, types[i]);
        CHECK_INT(events[i].drop.windowID, SDL_GetWindowID(window));
    }
}

static void drag_across(SDL_Window *window, const char *mime_type)
{
    static const Uint32 accepted[] = { SDL_EVENT_DROP_BEGIN, SDL_EVENT_DROP_POSITION, SDL_EVENT_DROP_POSITION, SDL_EVENT_DROP_COMPLETE };
    const bool supported = (strcmp(mime_type, "text/uri-list") == 0);

    drag_enter(window, mime_type);
    drag_motion();
    drag_leave();
    check_drop_events(window, accepted, supported ? SDL_arraysize(accepted) : 0);
}

/* Reads the events of a drop until it's complete. Returns the number of files and texts. */
static int finish_drop(SDL_Window *window)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    SDL_Event event;
    int count = 0;
    int offers;

    do {
        REQUIRE(SDL_WaitEventTimeout(&event, 5000));
        if (event.type == SDL_EVENT_DROP_FILE || event.type == SDL_EVENT_DROP_TEXT) {
            ++count;
        }
    } while (event.type != SDL_EVENT_DROP_COMPLETE);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(window));

    /* The thread that sent the events is only done with the window when it destroys the offer */
    do {
        settle();
        LockCompositor();
        offers = CountObjects("wl_data_offer");
        UnlockCompositor();
    } while (offers > 0 && SDL_GetTicks() < end);
    CHECK_INT(offers, 0);
    return count;
}

/* An application with two windows gets data that it can't use dragged across one of them. */
static void declined_drag_after_drag(void)
{
    SDL_Window *first, *second;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    first = create_window(320, 240, 0);
    second = create_window(320, 240, 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    drag_across(second, "application/x-unknown");
    drag_across(first, "text/uri-list");
    drag_across(second, "application/x-unknown");
    drag_across(second, "text/uri-list");
    drag_across(first, "application/x-unknown");

    /* The same after a drop instead of a drag that only passes by */
    drag_enter(first, "text/uri-list");
    drag_drop();
    finish_drop(first);
    drag_across(second, "application/x-unknown");

    /* The first window isn't there any more */
    drag_across(first, "text/uri-list");
    SDL_DestroyWindow(first);
    drag_across(second, "application/x-unknown");
    drag_across(second, "text/uri-list");

    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();
    stop_video();
}

/* The application closes a window that the user drags something across. */
static void destroy_window_during_drag(void)
{
    static const Uint32 entered[] = { SDL_EVENT_DROP_BEGIN, SDL_EVENT_DROP_POSITION };
    SDL_Window *window, *other;
    int i;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    other = create_window(320, 240, 0);

    for (i = 0; i < 2; ++i) {
        window = create_window(320, 240, 0);
        drag_enter(window, "text/uri-list");
        check_drop_events(window, entered, SDL_arraysize(entered));

        SDL_DestroyWindow(window);
        if (i == 0) {
            drag_leave();
        } else {
            drag_motion();
            drag_drop();
        }
        check_drop_events(window, NULL, 0);
        drag_across(other, "text/uri-list");
    }

    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();
    stop_video();
}

/* Files from another client, which the desktop portal can't provide. There is no portal in this test. */
static void drop_without_file_portal(void)
{
    static const char uri[] = "file:///tmp/file.txt\r\n";
    static const char portal_type[] = "application/vnd.portal.filetransfer";
    struct wl_resource *offer;
    SDL_Window *window;

#ifndef HAVE_DBUS_DBUS_H
    SKIP("SDL was built without D-Bus");
#endif
    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    SetRequestHook(send_offered_data);

    /* The other client has only the key for the portal, or not even that */
    drag_enter(window, portal_type);
    drag_drop();
    CHECK_INT(finish_drop(window), 0);

    LockCompositor();
    offered_type = portal_type;
    offered_data = "key";
    offered_size = 4;
    UnlockCompositor();
    drag_enter(window, portal_type);
    drag_drop();
    CHECK_INT(finish_drop(window), 0);

    /* It has names of files too */
    LockCompositor();
    offered_type = "text/uri-list";
    offered_data = uri;
    offered_size = sizeof(uri) - 1;
    offer = create_offer(portal_type);
    SendEvent(offer, "offer", "text/uri-list");
    SendEvent(FindObject("wl_data_device", 0), "enter", NextSerial(), get_surface(window), 10.0, 20.0, offer);
    UnlockCompositor();
    settle();
    drag_drop();
    CHECK_INT(finish_drop(window), 1);

    settle();
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();
    stop_video();
}

/* The clipboard and the primary selection of another client don't fit into the memory. */
static void selection_out_of_memory(void)
{
    static const char type[] = "text/plain;charset=utf-8";
    static char text[6000];
    struct wl_resource *offer;
    bool failed;
    int i;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddGlobal(&zwp_primary_selection_device_manager_v1_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();

    SDL_memset(text, 'x', sizeof(text) - 1);
    LockCompositor();
    offered_type = type;
    offered_data = text;
    offered_size = sizeof(text) - 1;
    SetRequestHook(send_offered_data);
    SendEvent(FindObject("wl_data_device", 0), "selection", create_offer(type));
    offer = CreateServerObject(&zwp_primary_selection_offer_v1_interface, 1);
    SendEvent(FindObject("zwp_primary_selection_device_v1", 0), "data_offer", offer);
    SendEvent(offer, "offer", type);
    SendEvent(FindObject("zwp_primary_selection_device_v1", 0), "selection", offer);
    UnlockCompositor();
    settle();

    i = 0;
    do {
        size_t size = 0;
        void *data;

        SDL_ClearError();
        FailAllocation(i++);
        data = SDL_GetClipboardData(type, &size);
        failed = RestoreAllocations();
        if (failed) {
            CHECK(data == NULL);
            CHECK_INT(size, 0);
            CHECK(SDL_GetError()[0] != '\0');
        } else {
            CHECK_INT(size, sizeof(text) - 1);
            CHECK(data && SDL_memcmp(data, text, sizeof(text)) == 0);
        }
        SDL_free(data);
    } while (failed);
    CHECK(i > 2);

    i = 0;
    do {
        char *data;

        SDL_ClearError();
        FailAllocation(i++);
        data = SDL_GetPrimarySelectionText();
        failed = RestoreAllocations();
        if (failed) {
            CHECK(data && data[0] == '\0');
            CHECK(SDL_GetError()[0] != '\0');
        } else {
            CHECK(data && SDL_strcmp(data, text) == 0);
        }
        SDL_free(data);
    } while (failed);
    CHECK(i > 2);

    stop_video();
}

/* The application sets the primary selection when there isn't enough memory. */
static void set_selection_out_of_memory(void)
{
    SDL_VideoDevice *device;
    int failures = 0;
    bool failed, result;
    char *text;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddGlobal(&zwp_primary_selection_device_manager_v1_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();

    /* This is what SDL_SetPrimarySelectionText() calls */
    device = SDL_GetVideoDevice();
    for (;;) {
        SDL_ClearError();
        FailAllocation(failures);
        result = device->SetPrimarySelectionText(device, "text");
        failed = RestoreAllocations();
        if (!failed) {
            break;
        }
        CHECK(!result);
        CHECK(SDL_GetError()[0] != '\0');
        ++failures;
    }
    CHECK(result);
    CHECK(failures >= 2); /* At least the copy of the text and the source can't be allocated */

    text = SDL_GetPrimarySelectionText();
    CHECK(text && SDL_strcmp(text, "text") == 0);
    SDL_free(text);
    stop_video();
}

static const RegressionCase cases[] = {
    { "declined_drag_after_drag", declined_drag_after_drag },
    { "destroy_window_during_drag", destroy_window_during_drag },
    { "drop_without_file_portal", drop_without_file_portal },
    { "selection_out_of_memory", selection_out_of_memory },
    { "set_selection_out_of_memory", set_selection_out_of_memory },
    { NULL, NULL }
};

/* Keeps the user's session and settings out of the test. This is for libraries too, so it changes the real environment. */
static void set_environment(void)
{
    setenv("WAYLAND_DISPLAY", "regression", 1);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" TEST_DIR "/none", 1);
    setenv("XCURSOR_PATH", TEST_DIR, 1);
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
    StartCompositor();
    return RunRegressionCases(argc, argv, cases);
}
