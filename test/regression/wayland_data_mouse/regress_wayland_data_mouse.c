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
#include "events/SDL_mouse_c.h"
#include "video/SDL_sysvideo.h"

#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>

#include "../../testautomation_memory.h"
#include "compositor.h"
#include "regression.h"

#ifdef HAVE_TEST_BUS
#include "testbus.h"

#include "core/linux/SDL_dbus.h"
#endif

/* Optional protocols, compiled into SDL */
extern const struct wl_interface wl_data_device_manager_interface;
extern const struct wl_interface wl_data_offer_interface;
extern const struct wl_interface wp_fractional_scale_manager_v1_interface;
extern const struct wl_interface wp_viewporter_interface;
extern const struct wl_interface zwp_tablet_manager_v2_interface;
extern const struct wl_interface zwp_tablet_tool_v2_interface;
extern const struct wl_interface zwp_tablet_v2_interface;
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
    return SDL_PeepEvents(events, count, SDL_GETEVENT, SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST);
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

/* Where the client waits for the data of drops */
static int receive_fds[2];
static int num_receive_fds;

static void keep_receive_fds(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "receive") == 0) {
        REQUIRE(num_receive_fds < (int)SDL_arraysize(receive_fds));
        receive_fds[num_receive_fds++] = dup(args[1].h);
    }
}

/* Another client has needed some time, and sends its data now. */
static void send_slow_data(int index, const char *data)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    const size_t size = strlen(data);
    int fd = -1;

    while (fd < 0) {
        REQUIRE(SDL_GetTicks() < end);
        LockCompositor();
        if (index < num_receive_fds) {
            fd = receive_fds[index];
        }
        UnlockCompositor();
        SDL_Delay(1);
    }
    REQUIRE(write(fd, data, size) == (ssize_t)size);
    close(fd);
}

static int SDLCALL send_after_delay(void *data)
{
    SDL_Delay(200);
    send_slow_data(0, (const char *)data);
    return 0;
}

static bool SDLCALL pump_events_when_complete(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DROP_COMPLETE) {
        SDL_PumpEvents();
    }
    return true;
}

typedef struct ExpectedDrop
{
    Uint32 type;
    SDL_Window *window;
    float x, y;
    const char *data;
} ExpectedDrop;

/* Waits for these events, and checks that there are no others. */
static void expect_drop_events(const ExpectedDrop *expected, int count, int line)
{
    const int failures = regression_failures;
    SDL_Event event;
    int i = 0;

    while (i < count) {
        if (!SDL_WaitEventTimeout(&event, 5000)) {
            break;
        }
        if (event.type < SDL_EVENT_DROP_FIRST || event.type > SDL_EVENT_DROP_LAST) {
            continue;
        }
        CHECK_INT(event.type, expected[i].type);
        CHECK_INT(event.drop.windowID, SDL_GetWindowID(expected[i].window));
        if (event.type != SDL_EVENT_DROP_BEGIN) {
            CHECK_INT((int)event.drop.x, (int)expected[i].x);
            CHECK_INT((int)event.drop.y, (int)expected[i].y);
        }
        if (expected[i].data) {
            CHECK(event.drop.data && SDL_strcmp(event.drop.data, expected[i].data) == 0);
        }
        ++i;
    }
    CHECK_INT(i, count);
    settle();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    if (regression_failures != failures) {
        printf("  in the events expected in line %d\n", line);
        REQUIRE(!"wrong events");
    }
}

#define EXPECT_DROP_EVENTS(...)                                                  \
    do {                                                                         \
        const ExpectedDrop expected_[] = { __VA_ARGS__ };                        \
        expect_drop_events(expected_, (int)SDL_arraysize(expected_), __LINE__);  \
    } while (0)

/* The user drops a file, and drags something else before the first client has sent the name of the file. The application
 * can only tell the two apart if each has its own events, with its own positions, from DROP_BEGIN to DROP_COMPLETE.
 */
static void drag_during_slow_drop(void)
{
    static char slow_uri[] = "file:///slow\r\n";
    SDL_Window *window, *other;
    SDL_Thread *thread;
    Uint64 start;
    int i;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    other = create_window(320, 240, 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SetRequestHook(keep_receive_fds);

    /* Nothing else happens, or only something that has no events */
    drag_enter(window, "text/uri-list");
    drag_motion();
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_POSITION, window, 30, 40 });
    send_slow_data(0, "file:///first\r\nfile:///second\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_FILE, window, 30, 40, "/first" }, { SDL_EVENT_DROP_FILE, window, 30, 40, "/second" }, { SDL_EVENT_DROP_COMPLETE, window, 30, 40 });
    num_receive_fds = 0;
    drag_enter(window, "text/plain");
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 });
    drag_across(window, "application/x-unknown");
    send_slow_data(0, "first line\nsecond line");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_TEXT, window, 10, 20, "first line" }, { SDL_EVENT_DROP_TEXT, window, 10, 20, "second line" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });

    /* The application sleeps when the data arrives. It must wake up at once, not when SDL polls something else after 3 seconds. */
    num_receive_fds = 0;
    drag_enter(window, "text/uri-list");
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 });
    start = SDL_GetTicks();
    thread = SDL_CreateThread(send_after_delay, "slow client", slow_uri);
    REQUIRE(thread != NULL);
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_FILE, window, 10, 20, "/slow" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
    CHECK(SDL_GetTicks() - start < 2500);
    SDL_WaitThread(thread, NULL);

    /* The other drag is in the same window, or in another one */
    for (i = 0; i < 2; ++i) {
        SDL_Window *second = i ? other : window;

        num_receive_fds = 0;
        drag_enter(window, "text/uri-list");
        drag_drop();
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 });
        drag_enter(second, "text/uri-list");
        drag_motion();
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, window, 10, 20 },
                           { SDL_EVENT_DROP_BEGIN, second }, { SDL_EVENT_DROP_POSITION, second, 10, 20 }, { SDL_EVENT_DROP_POSITION, second, 30, 40 });
        send_slow_data(0, "file:///slow\r\n");
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, second, 30, 40 },
                           { SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_FILE, window, 10, 20, "/slow" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 },
                           { SDL_EVENT_DROP_BEGIN, second }, { SDL_EVENT_DROP_POSITION, second, 30, 40 });
        drag_leave();
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, second, 30, 40 });
    }

    /* It's over before the data arrives */
    num_receive_fds = 0;
    drag_enter(window, "text/uri-list");
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 });
    drag_enter(window, "text/uri-list");
    drag_motion();
    drag_leave();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, window, 10, 20 },
                       { SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_POSITION, window, 30, 40 }, { SDL_EVENT_DROP_COMPLETE, window, 30, 40 });
    send_slow_data(0, "file:///slow\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_FILE, window, 10, 20, "/slow" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });

    /* It's dropped too, and its client is slow as well */
    num_receive_fds = 0;
    drag_enter(window, "text/uri-list");
    drag_drop();
    drag_enter(window, "text/uri-list");
    drag_motion();
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 },
                       { SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_POSITION, window, 30, 40 });
    send_slow_data(0, "file:///first\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, window, 30, 40 },
                       { SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_FILE, window, 10, 20, "/first" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
    send_slow_data(1, "file:///second\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 30, 40 }, { SDL_EVENT_DROP_FILE, window, 30, 40, "/second" }, { SDL_EVENT_DROP_COMPLETE, window, 30, 40 });

    /* An event watch pumps events at the end of the drop */
    num_receive_fds = 0;
    drag_enter(window, "text/uri-list");
    drag_drop();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 });
    CHECK(SDL_AddEventWatch(pump_events_when_complete, NULL));
    send_slow_data(0, "file:///slow\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_FILE, window, 10, 20, "/slow" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
    SDL_RemoveEventWatch(pump_events_when_complete, NULL);

    /* The window is gone when the data arrives */
    num_receive_fds = 0;
    drag_enter(window, "text/uri-list");
    drag_drop();
    drag_enter(other, "text/uri-list");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 },
                       { SDL_EVENT_DROP_BEGIN, other }, { SDL_EVENT_DROP_POSITION, other, 10, 20 });
    send_slow_data(0, "file:///slow\r\n");
    SDL_DestroyWindow(window);
    drag_motion();
    drag_leave();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_POSITION, other, 30, 40 }, { SDL_EVENT_DROP_COMPLETE, other, 30, 40 });

    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();
    stop_video();
}

/* The compositor removes the seat of a drop before the application has got the files. The drop still comes to an end. */
static void seat_removed_after_drop(void)
{
    static const char uri[] = "file:///tmp/file.txt\r\n";
    CompositorGlobal *seat;
    SDL_Window *window;
    SDL_Event event;

    AddGlobal(&wl_data_device_manager_interface, 3);
    seat = AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    LockCompositor();
    offered_type = "text/uri-list";
    offered_data = uri;
    offered_size = sizeof(uri) - 1;
    SetRequestHook(send_offered_data);
    UnlockCompositor();

    drag_enter(window, "text/uri-list");
    LockCompositor();
    SendEvent(FindObject("wl_data_device", 0), "drop");
    SendEvent(FindObject("wl_data_device", 0), "leave");
    RemoveGlobal(seat);
    UnlockCompositor();
    do {
        REQUIRE(SDL_WaitEventTimeout(&event, 5000));
    } while (event.type != SDL_EVENT_DROP_COMPLETE);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(window));
    settle();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    stop_video();
}

/* The compositor removes the seat while something is dragged over a window. The application must not wait for the drop. */
static void seat_removed_during_drag(void)
{
    CompositorGlobal *seat;
    SDL_Window *window;

    AddGlobal(&wl_data_device_manager_interface, 3);
    seat = AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    drag_enter(window, "text/uri-list");
    drag_motion();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_POSITION, window, 30, 40 });
    LockCompositor();
    RemoveGlobal(seat);
    UnlockCompositor();
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_COMPLETE, window, 30, 40 });

    /* The drag of another seat is over before that seat is removed */
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    seat = AddSeat("seat1", SEAT_POINTER, 8);
    UnlockCompositor();
    settle();
    drag_across(window, "text/uri-list");
    LockCompositor();
    RemoveGlobal(seat);
    UnlockCompositor();
    settle();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    stop_video();
}

/* There isn't enough memory to get the files. The drop still comes to an end. */
static void drop_out_of_memory(void)
{
    struct wl_event_queue *queue;
    SDL_Window *window;
    int i;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SetRequestHook(keep_receive_fds);
    queue = wl_display_create_queue(get_display());

    /* Neither the data of the drop nor the job that receives the files can be allocated */
    for (i = 0; i < 2; ++i) {
        drag_enter(window, "text/uri-list");
        LockCompositor();
        SendEvent(FindObject("wl_data_device", 0), "drop");
        UnlockCompositor();
        REQUIRE(wl_display_roundtrip_queue(get_display(), queue) >= 0);
        FailAllocation(i);
        SDL_PumpEvents();
        CHECK(RestoreAllocations());
        drag_leave();
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
        LockCompositor();
        CHECK_INT(num_receive_fds, 0);
        CHECK_INT(CountObjects("wl_data_offer"), 0);
        UnlockCompositor();
    }
    wl_event_queue_destroy(queue);

    drag_enter(window, "text/uri-list");
    drag_drop();
    send_slow_data(0, "file:///file\r\n");
    EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_FILE, window, 10, 20, "/file" }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
    stop_video();
}

/* An event watch pumps events at DROP_COMPLETE when a drop fails to allocate. */
static void drop_out_of_memory_with_event_watch(void)
{
    struct wl_event_queue *queue;
    SDL_Window *window;
    int i;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SetRequestHook(keep_receive_fds);
    queue = wl_display_create_queue(get_display());
    CHECK(SDL_AddEventWatch(pump_events_when_complete, NULL));

    for (i = 0; i < 2; ++i) {
        drag_enter(window, "text/uri-list");
        LockCompositor();
        SendEvent(FindObject("wl_data_device", 0), "drop");
        SendEvent(FindObject("wl_data_device", 0), "leave");
        UnlockCompositor();
        REQUIRE(wl_display_roundtrip_queue(get_display(), queue) >= 0);
        FailAllocation(i);
        SDL_PumpEvents();
        CHECK(RestoreAllocations());
        EXPECT_DROP_EVENTS({ SDL_EVENT_DROP_BEGIN, window }, { SDL_EVENT_DROP_POSITION, window, 10, 20 }, { SDL_EVENT_DROP_COMPLETE, window, 10, 20 });
        LockCompositor();
        CHECK_INT(num_receive_fds, 0);
        CHECK_INT(CountObjects("wl_data_offer"), 0);
        UnlockCompositor();
    }

    SDL_RemoveEventWatch(pump_events_when_complete, NULL);
    wl_event_queue_destroy(queue);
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

/* The application clears the primary selection of another client. A compositor may support it without the clipboard. */
static void clear_primary_selection_without_clipboard(void)
{
    struct wl_resource *offer;
    char *text;

    AddGlobal(&zwp_primary_selection_device_manager_v1_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();

    LockCompositor();
    offered_type = "text/plain;charset=utf-8";
    offered_data = "other client";
    offered_size = strlen(offered_data);
    SetRequestHook(send_offered_data);
    offer = CreateServerObject(&zwp_primary_selection_offer_v1_interface, 1);
    SendEvent(FindObject("zwp_primary_selection_device_v1", 0), "data_offer", offer);
    SendEvent(offer, "offer", offered_type);
    SendEvent(FindObject("zwp_primary_selection_device_v1", 0), "selection", offer);
    UnlockCompositor();
    settle();

    CHECK(SDL_HasPrimarySelectionText());
    text = SDL_GetPrimarySelectionText();
    CHECK(text && SDL_strcmp(text, "other client") == 0);
    SDL_free(text);

    CHECK(SDL_SetPrimarySelectionText(""));
    CHECK(!SDL_HasPrimarySelectionText());
    text = SDL_GetPrimarySelectionText();
    CHECK(text && text[0] == '\0');
    SDL_free(text);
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

/* An image of a cursor theme. Images with the same size are the frames of an animation. */
typedef struct ThemeImage
{
    Uint32 size;
    Uint32 delay;
    Uint32 id; /* The color of its pixels */
} ThemeImage;

static char created_paths[16][256];
static int num_created_paths;

static void remove_created_paths(void)
{
    while (num_created_paths > 0) {
        remove(created_paths[--num_created_paths]);
    }
}

static void create_directory(const char *path)
{
    REQUIRE(mkdir(path, 0700) == 0);
    REQUIRE(num_created_paths < (int)SDL_arraysize(created_paths));
    SDL_strlcpy(created_paths[num_created_paths++], path, sizeof(created_paths[0]));
}

static void write_values(FILE *file, const Uint32 *values, int count)
{
    int i;

    for (i = 0; i < count; ++i) {
        const Uint32 value = SDL_Swap32LE(values[i]);
        REQUIRE(fwrite(&value, sizeof(value), 1, file) == 1);
    }
}

/* Creates a theme that only has the default cursor, in the format of libXcursor. It's removed at the end of the test. */
static void create_theme(const char *name, const ThemeImage *images, int count)
{
    static char directory[32]; /* Relative to the working directory, whose path can be long */
    const Uint32 header[] = { 0x72756358, 16, 0x10000, count };
    Uint32 position = 16 + 12 * count;
    char path[256];
    FILE *file;
    int i;
    Uint32 j;

    if (!directory[0]) {
        snprintf(directory, sizeof(directory), "themes-%d", (int)getpid());
        atexit(remove_created_paths);
        create_directory(directory);
        // Older libwayland-cursor treats relative search paths as rooted at /.
        char *absolute = realpath(directory, NULL);
        REQUIRE(absolute != NULL);
        REQUIRE(setenv("XCURSOR_PATH", absolute, 1) == 0);
        free(absolute);
    }
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    create_directory(path);
    snprintf(path, sizeof(path), "%s/%s/cursors", directory, name);
    create_directory(path);
    snprintf(path, sizeof(path), "%s/%s/cursors/default", directory, name);
    file = fopen(path, "wb");
    REQUIRE(file != NULL && num_created_paths < (int)SDL_arraysize(created_paths));
    SDL_strlcpy(created_paths[num_created_paths++], path, sizeof(created_paths[0]));

    write_values(file, header, SDL_arraysize(header));
    for (i = 0; i < count; ++i) {
        const Uint32 entry[] = { 0xfffd0002, images[i].size, position };
        write_values(file, entry, SDL_arraysize(entry));
        position += 4 * (9 + images[i].size * images[i].size);
    }
    for (i = 0; i < count; ++i) {
        const Uint32 size = images[i].size;
        const Uint32 chunk[] = { 36, 0xfffd0002, size, 1, size, size, 0, 0, images[i].delay };
        write_values(file, chunk, SDL_arraysize(chunk));
        for (j = 0; j < size * size; ++j) {
            write_values(file, &images[i].id, 1);
        }
    }
    REQUIRE(fclose(file) == 0);
}

/* What the compositor shows as the cursor */
typedef struct CursorContent
{
    Uint32 id;     /* The color of the first pixel */
    int width;     /* In pixels */
    int dst_width; /* In logical units, or 0 if it's the same */
} CursorContent;

static struct
{
    struct wl_resource *surface;
    struct wl_resource *attached_surface;
    Uint32 viewport;
    CursorContent pending, shown;
    Uint32 shown_ids; /* One bit for each image that was shown */
    bool entering;    /* The pointer has entered a window, but the client hasn't set the cursor yet */
} cursor;

/* Use this when the windows are complete, because it takes all surfaces and viewports for those of a cursor. */
static void watch_cursor(struct wl_resource *resource, const char *interface, const char *request, const union wl_argument *args)
{
    if (strcmp(request, "set_cursor") == 0) {
        cursor.surface = (struct wl_resource *)args[1].o;
        if (cursor.entering) {
            /* Until now, the client could still show images of the previous cursor */
            cursor.entering = false;
            cursor.shown_ids = 0;
        }
    } else if (strcmp(request, "get_viewport") == 0) {
        cursor.viewport = args[0].n;
    } else if (strcmp(interface, "wp_viewport") == 0 && wl_resource_get_id(resource) == cursor.viewport) {
        if (strcmp(request, "set_destination") == 0) {
            cursor.pending.dst_width = args[0].i;
        } else if (strcmp(request, "destroy") == 0) {
            cursor.pending.dst_width = 0;
        }
    } else if (strcmp(interface, "wl_surface") == 0 && strcmp(request, "attach") == 0) {
        struct wl_shm_buffer *buffer = args[0].o ? wl_shm_buffer_get((struct wl_resource *)args[0].o) : NULL;

        cursor.attached_surface = resource;
        cursor.pending.width = 0;
        cursor.pending.id = 0;
        if (buffer) {
            wl_shm_buffer_begin_access(buffer);
            cursor.pending.width = wl_shm_buffer_get_width(buffer);
            cursor.pending.id = *(const Uint32 *)wl_shm_buffer_get_data(buffer) & 0xFFFFFF;
            wl_shm_buffer_end_access(buffer);
        }
    } else if (strcmp(interface, "wl_surface") == 0 && strcmp(request, "commit") == 0) {
        if (resource == cursor.surface && resource == cursor.attached_surface) {
            cursor.shown = cursor.pending;
            cursor.shown_ids |= 1u << (cursor.shown.id & 31);
        }
    }
}

static void check_cursor(Uint32 id, int width, int logical_width)
{
    LockCompositor();
    CHECK_INT(cursor.shown.id, id);
    CHECK_INT(cursor.shown.width, width);
    CHECK_INT(cursor.shown.dst_width ? cursor.shown.dst_width : cursor.shown.width, logical_width);
    UnlockCompositor();
}

/* Waits until all of these images have been shown, and returns everything that was shown. */
static Uint32 wait_for_images(Uint32 expected)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    Uint32 shown;

    do {
        settle();
        LockCompositor();
        shown = cursor.shown_ids;
        UnlockCompositor();
    } while ((shown & expected) != expected && SDL_GetTicks() < end);
    return shown;
}

/* Waits until all of these images have been shown, and no others. */
static void check_animation(Uint32 expected)
{
    CHECK_INT(wait_for_images(expected), expected);
}

/* The pointer enters the window. If it's there already, it leaves the window before. */
static void enter_window(SDL_Window *window)
{
    struct wl_resource *pointer;

    LockCompositor();
    pointer = FindObject("wl_pointer", 0);
    if (SDL_GetMouseFocus() == window) {
        SendEvent(pointer, "leave", NextSerial(), get_surface(window));
        SendEvent(pointer, "frame");
    }
    cursor.entering = true;
    SendEvent(pointer, "enter", NextSerial(), get_surface(window), 10.0, 10.0);
    SendEvent(pointer, "frame");
    UnlockCompositor();
    settle();
    CHECK(SDL_GetMouseFocus() == window);
    LockCompositor();
    CHECK(!cursor.entering);
    UnlockCompositor();
}

/* The cursor in this window is watched from now on. */
static SDL_Window *create_watched_window(void)
{
    SDL_Window *window = create_window(320, 240, 0);

    LockCompositor();
    SDL_zero(cursor);
    SetRequestHook(watch_cursor);
    UnlockCompositor();
    return window;
}

static SDL_Window *start_cursor_test(const char *theme)
{
    if (theme) {
        setenv("XCURSOR_THEME", theme, 1);
    }
    AddGlobal(&wp_fractional_scale_manager_v1_interface, 1);
    AddGlobal(&wp_viewporter_interface, 1);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    return create_watched_window();
}

/* The user moves the window to a display with another scale, or changes the scale of the display. */
static void set_window_scale(double scale)
{
    LockCompositor();
    SendEvent(FindObject("wp_fractional_scale_v1", 0), "preferred_scale", (uint32_t)(scale * 120));
    UnlockCompositor();
    settle();
}

static void system_cursor_after_scale_change(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 48, 0, 2 } };
    SDL_Window *window;
    int i;

    create_theme("static", images, SDL_arraysize(images));
    window = start_cursor_test("static");
    for (i = 0; i < 2; ++i) {
        set_window_scale(2);
        enter_window(window);
        check_cursor(2, 48, 24);

        set_window_scale(1);
        enter_window(window);
        check_cursor(1, 24, 24);
    }
    stop_video();
}

/* The theme has more frames in the larger size, as if they were drawn for a smoother animation. */
static void animated_cursor_after_scale_change(void)
{
    static const ThemeImage images[] = {
        { 24, 30, 1 }, { 24, 30, 2 },
        { 48, 10, 3 }, { 48, 10, 4 }, { 48, 10, 5 }, { 48, 10, 6 }, { 48, 10, 7 }, { 48, 10, 8 }
    };
    SDL_Window *window;
    int i;

    create_theme("animated", images, SDL_arraysize(images));
    window = start_cursor_test("animated");
    for (i = 0; i < 2; ++i) {
        set_window_scale(1);
        enter_window(window);
        check_animation(0x006);

        set_window_scale(2);
        enter_window(window);
        check_animation(0x1F8);
    }
    stop_video();
}

/* Checks that the images were shown, that no others are shown, and that the animation has stopped on the last one. */
static void check_stopped_animation(Uint32 expected, Uint32 last)
{
    int i;

    check_animation(expected);
    for (i = 0; i < 10; ++i) {
        SDL_Delay(10);
        settle();
    }
    LockCompositor();
    CHECK_INT(cursor.shown_ids, expected);
    CHECK_INT(cursor.shown.id, last);
    UnlockCompositor();
}

static void theme_without_delays(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 24, 0, 2 }, { 24, 0, 3 } };
    static const ThemeImage images_with_end[] = { { 24, 20, 1 }, { 24, 20, 2 }, { 24, 0, 3 } };
    SDL_Window *window;

    create_theme("no-delays", images, SDL_arraysize(images));
    create_theme("end", images_with_end, SDL_arraysize(images_with_end));
    window = start_cursor_test("no-delays");
    enter_window(window);
    check_stopped_animation(1u << 1, 1);

    /* Another scale has other images, so this reads the theme again */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XCURSOR_THEME", "end", true);
    set_window_scale(2);
    enter_window(window);
    check_stopped_animation((1u << 1) | (1u << 2) | (1u << 3), 3);
    stop_video();
}

/* Shows an animated cursor whose frames have the IDs 1 and 2. */
static SDL_Cursor *show_animated_cursor(Uint32 first_duration, Uint32 second_duration)
{
    SDL_CursorFrameInfo frames[2];
    SDL_Cursor *result;
    int i;

    for (i = 0; i < 2; ++i) {
        frames[i].surface = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(frames[i].surface != NULL);
        SDL_FillSurfaceRect(frames[i].surface, NULL, 0xFF000001 + i);
        frames[i].duration = i ? second_duration : first_duration;
    }
    result = SDL_CreateAnimatedCursor(frames, 2, 0, 0);
    REQUIRE(result != NULL);
    for (i = 0; i < 2; ++i) {
        SDL_DestroySurface(frames[i].surface);
    }

    settle(); /* The compositor still has to handle the previous cursor */
    LockCompositor();
    cursor.shown_ids = 0;
    UnlockCompositor();
    CHECK(SDL_SetCursor(result));
    return result;
}

static void cursor_with_long_frames(void)
{
    static const struct
    {
        Uint32 durations[2];
        Uint32 last;
    } tests[] = {
        { { 0x80000000, 0x80000000 }, 1 },
        { { 20, 0xFFFFFFEC }, 2 },
        { { 0xFFFFFFFF, 0xFFFFFFFF }, 1 },
        { { 20, 0xFFFFFFFF }, 2 },
        { { 20, 0 }, 2 },
        { { 0, 20 }, 1 },
        { { 0, 0 }, 1 },
    };
    SDL_Window *window = start_cursor_test(NULL);
    SDL_Cursor *animated;
    int i;

    enter_window(window);
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        animated = show_animated_cursor(tests[i].durations[0], tests[i].durations[1]);
        check_stopped_animation((tests[i].last == 1) ? 0x2 : 0x6, tests[i].last);
        SDL_DestroyCursor(animated);
    }

    /* The animation repeats if no frame is that long */
    animated = show_animated_cursor(20, 20);
    for (i = 0; i < 3; ++i) {
        LockCompositor();
        cursor.shown_ids = 0;
        UnlockCompositor();
        check_animation(0x6);
    }
    SDL_DestroyCursor(animated);
    stop_video();
}

/* Creates a surface with one color. */
static SDL_Surface *create_image(int size, Uint32 id)
{
    SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_ARGB8888);

    REQUIRE(surface != NULL);
    SDL_FillSurfaceRect(surface, NULL, 0xFF000000 | id);
    return surface;
}

static void cursor_images_for_scales(void)
{
    static const struct
    {
        double scale;
        int size; /* The size of the best image. If there is none with the right size, it's the next larger one. */
    } tests[] = {
        { 1.0, 21 },
        { 1.25, 26 },
        { 1.5, 32 },
        { 1.75, 42 },
        { 2.0, 42 },
        { 2.5, 63 },
        { 3.0, 63 },
        { 4.0, 63 },
        { 1.0, 21 },
    };
    static const int sizes[] = { 63, 26, 42, 32 };
    SDL_Window *window = start_cursor_test(NULL);
    SDL_Surface *surface = create_image(21, 21);
    SDL_Cursor *custom;
    int i;

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        SDL_Surface *image = create_image(sizes[i], sizes[i]);
        CHECK(SDL_AddSurfaceAlternateImage(surface, image));
        SDL_DestroySurface(image);
    }
    custom = SDL_CreateColorCursor(surface, 0, 0);
    SDL_DestroySurface(surface);
    REQUIRE(custom != NULL);
    CHECK(SDL_SetCursor(custom));

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        set_window_scale(tests[i].scale);
        enter_window(window);
        check_cursor(tests[i].size, tests[i].size, 21);
    }
    SDL_DestroyCursor(custom);
    stop_video();
}

static void cursor_images_with_equal_sizes(void)
{
    static const int counts[] = { 5, 12, 13, 20, 31 };
    SDL_Window *window = start_cursor_test(NULL);
    int i, j;

    set_window_scale(2);
    enter_window(window);
    for (i = 0; i < (int)SDL_arraysize(counts); ++i) {
        SDL_Surface *surface = create_image(20, 20);
        SDL_Cursor *custom;

        for (j = 1; j < counts[i]; ++j) {
            const int size = (j == counts[i] / 2) ? 40 : 20;
            SDL_Surface *image = create_image(size, size);
            CHECK(SDL_AddSurfaceAlternateImage(surface, image));
            SDL_DestroySurface(image);
        }
        custom = SDL_CreateColorCursor(surface, 0, 0);
        SDL_DestroySurface(surface);
        REQUIRE(custom != NULL);
        CHECK(SDL_SetCursor(custom));
        settle();
        check_cursor(40, 40, 20);
        SDL_DestroyCursor(custom);
    }
    stop_video();
}

/* The cursor doesn't change if there isn't enough memory for the new one. */
static void system_cursor_out_of_memory(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 48, 0, 3 }, { 48, 0, 3 } };
    SDL_Window *window;
    SDL_Surface *surface;
    SDL_Cursor *custom, *text;
    int failures = 0;
    bool failed;

    create_theme("two-images", images, SDL_arraysize(images));
    window = start_cursor_test("two-images");
    enter_window(window);
    check_cursor(1, 24, 24);
    set_window_scale(2); /* The next system cursor needs the theme in another size */
    surface = create_image(16, 2);
    custom = SDL_CreateColorCursor(surface, 0, 0);
    SDL_DestroySurface(surface);
    text = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    REQUIRE(custom != NULL && text != NULL);
    CHECK(SDL_SetCursor(custom));
    enter_window(window);
    check_cursor(2, 16, 16);

    for (;;) {
        FailAllocation(failures);
        SDL_SetCursor(text);
        failed = RestoreAllocations();
        settle();
        if (!failed) {
            break;
        }
        ++failures;
        check_cursor(2, 16, 16);
        CHECK(SDL_SetCursor(custom));
    }
    CHECK(failures >= 2); /* At least the theme and the images can't be stored */
    check_cursor(3, 48, 24);

    SDL_DestroyCursor(text);
    SDL_DestroyCursor(custom);
    stop_video();
}

/* The memory for the images of a cursor can't be larger than 2 GB. With 4 of these images, the size wraps around to a small one. */
static void huge_cursor_images(void)
{
    const int size = 16384;
    const size_t memory_size = (size_t)size * size * 4;
    /* Pages that are only read don't need memory */
#ifdef MAP_NORESERVE
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void *pixels = mmap(NULL, memory_size, PROT_READ, map_flags, -1, 0);
    SDL_Surface *surface, *huge;
    SDL_Cursor *custom;
    int i;

    if (pixels == MAP_FAILED) {
        SKIP("not enough address space");
    }
    huge = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_ARGB8888, pixels, size * 4);
    REQUIRE(huge != NULL);
    surface = create_image(16, 1);
    start_cursor_test(NULL);

    /* SDL_CreateColorCursor() would copy the images before it calls this */
    for (i = 1; i <= 4; ++i) {
        CHECK(SDL_AddSurfaceAlternateImage(surface, huge));
        if (i >= 2) {
            SDL_ClearError();
            CHECK(SDL_GetMouse()->CreateCursor(surface, 0, 0) == NULL);
            CHECK(SDL_GetError()[0] != '\0');
        }
    }

    SDL_RemoveSurfaceAlternateImages(surface);
    custom = SDL_GetMouse()->CreateCursor(surface, 0, 0);
    REQUIRE(custom != NULL);
    SDL_GetMouse()->FreeCursor(custom);

    SDL_DestroySurface(surface);
    SDL_DestroySurface(huge);
    munmap(pixels, memory_size);
    stop_video();
}

#ifdef HAVE_TEST_BUS

/* The cursor theme in the settings of the desktop */
static const char *cursor_theme;

static void append_setting(DBusMessageIter *iter, int type, const void *value)
{
    const char signature[] = { (char)type, '\0' };
    DBusMessageIter variant;

    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, signature, &variant);
    dbus_message_iter_append_basic(&variant, type, value);
    dbus_message_iter_close_container(iter, &variant);
}

static bool handle_settings_call(DBusConnection *service, DBusMessage *call)
{
    const char *group, *key;
    DBusMessage *reply;
    DBusMessageIter iter, variant;

    if (!dbus_message_is_method_call(call, "org.freedesktop.portal.Settings", "Read") ||
        !dbus_message_get_args(call, NULL, DBUS_TYPE_STRING, &group, DBUS_TYPE_STRING, &key, DBUS_TYPE_INVALID) ||
        strcmp(group, "org.gnome.desktop.interface") != 0 || strcmp(key, "cursor-theme") != 0) {
        return false;
    }
    reply = dbus_message_new_method_return(call);
    dbus_message_iter_init_append(reply, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_VARIANT, DBUS_TYPE_VARIANT_AS_STRING, &variant);
    append_setting(&variant, DBUS_TYPE_STRING, &cursor_theme);
    dbus_message_iter_close_container(&iter, &variant);
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static void change_setting(const char *key, int type, const void *value)
{
    const char *group = "org.gnome.desktop.interface";
    DBusMessage *signal = dbus_message_new_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged");
    DBusMessageIter iter;

    dbus_message_iter_init_append(signal, &iter);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &group);
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &key);
    append_setting(&iter, type, value);
    SendTestServiceSignal(signal);
}

static void change_theme_setting(const char *theme)
{
    cursor_theme = theme;
    change_setting("cursor-theme", DBUS_TYPE_STRING, &cursor_theme);
}

static void start_settings_portal(const char *theme)
{
    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    cursor_theme = theme;
    REQUIRE(StartTestService("org.freedesktop.portal.Desktop", handle_settings_call));
}

/* Waits until this image is the cursor. */
static void wait_for_cursor_with_size(Uint32 id, int size)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    bool shown;

    do {
        settle();
        LockCompositor();
        shown = (cursor.shown.id == id);
        UnlockCompositor();
    } while (!shown && SDL_GetTicks() < end);
    check_cursor(id, size, size);
}

static void wait_for_cursor(Uint32 id)
{
    wait_for_cursor_with_size(id, 24);
}

static SDL_HitTestResult SDLCALL hit_left_border(SDL_Window *window, const SDL_Point *area, void *data)
{
    return SDL_HITTEST_RESIZE_LEFT;
}

static void add_pen(void)
{
    struct wl_resource *seat = FindObject("zwp_tablet_seat_v2", 0);
    struct wl_resource *tablet = CreateServerObject(&zwp_tablet_v2_interface, 1);
    struct wl_resource *tool = CreateServerObject(&zwp_tablet_tool_v2_interface, 1);

    SendEvent(seat, "tablet_added", tablet);
    SendEvent(tablet, "done");
    SendEvent(seat, "tool_added", tool);
    SendEvent(tool, "type", 0x140u);
    SendEvent(tool, "done");
}

static void pen_enter(SDL_Window *window)
{
    struct wl_resource *tool = FindObject("zwp_tablet_tool_v2", 0);

    SendEvent(tool, "proximity_in", NextSerial(), FindObject("zwp_tablet_v2", 0), get_surface(window));
    SendEvent(tool, "motion", 10.0, 10.0);
    SendEvent(tool, "frame", CompositorTime());
}

/* The user picks another cursor theme in the settings while the application is running. */
static void change_cursor_theme(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 24, 0, 2 } };
    static const char *const themes[] = { "first", "second" };
    SDL_Window *window;
    SDL_Cursor *text;
    struct wl_resource *pointer;

    create_theme(themes[0], &images[0], 1);
    create_theme(themes[1], &images[1], 1);
    start_settings_portal(themes[0]);
    AddGlobal(&zwp_tablet_manager_v2_interface, 1);
    window = start_cursor_test(NULL);
    text = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    enter_window(window);
    check_cursor(1, 24, 24);

    /* The cursor changes right away, and it's still there when the pointer returns */
    change_theme_setting(themes[1]);
    wait_for_cursor(2);
    enter_window(window);
    check_cursor(2, 24, 24);

    /* The default cursor isn't in use now, but it was before */
    CHECK(SDL_SetCursor(text));
    settle();
    check_cursor(2, 24, 24);
    change_theme_setting(themes[0]);
    wait_for_cursor(1);
    CHECK(SDL_SetCursor(SDL_GetDefaultCursor()));
    settle();
    check_cursor(1, 24, 24);

    /* The cursor for a border of the window */
    CHECK(SDL_SetWindowHitTest(window, hit_left_border, NULL));
    enter_window(window);
    check_cursor(1, 24, 24);
    change_theme_setting(themes[1]);
    wait_for_cursor(2);
    CHECK(SDL_SetWindowHitTest(window, NULL, NULL));
    enter_window(window);
    check_cursor(2, 24, 24);

    /* The cursor of a pen */
    LockCompositor();
    pointer = FindObject("wl_pointer", 0);
    SendEvent(pointer, "leave", NextSerial(), get_surface(window));
    SendEvent(pointer, "frame");
    add_pen();
    UnlockCompositor();
    settle();
    LockCompositor();
    pen_enter(window);
    UnlockCompositor();
    settle();
    check_cursor(2, 24, 24);
    change_theme_setting(themes[0]);
    wait_for_cursor(1);

    StopTestService();
    stop_video();
}

static void change_animated_cursor_theme(void)
{
    static const ThemeImage images[] = {
        { 24, 10, 1 }, { 24, 10, 2 }, { 24, 10, 3 }, { 24, 10, 4 }, { 24, 10, 5 }, { 24, 10, 6 }, { 24, 10, 7 }, { 24, 10, 8 }
    };
    SDL_Window *window;
    int i;

    create_theme("two-frames", images, 2);
    create_theme("six-frames", images + 2, 6);
    start_settings_portal("two-frames");
    window = start_cursor_test(NULL);
    enter_window(window);
    check_animation(0x006);

    for (i = 0; i < 2; ++i) {
        change_theme_setting("six-frames");
        CHECK_INT(wait_for_images(0x1F8) & 0x1F8, 0x1F8);
        enter_window(window);
        check_animation(0x1F8);

        change_theme_setting("two-frames");
        CHECK_INT(wait_for_images(0x006) & 0x006, 0x006);
        enter_window(window);
        check_animation(0x006);
    }

    StopTestService();
    stop_video();
}

/* The user picks another cursor size in the settings while the application is running. */
static void change_cursor_size(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 48, 0, 2 }, { 64, 0, 3 } };
    static const int order[] = { 1, 2, 0 };
    static const dbus_int32_t last_size = 48;
    SDL_Window *window;
    int i;

    create_theme("sizes", images, SDL_arraysize(images));
    start_settings_portal("sizes");
    window = start_cursor_test(NULL);
    enter_window(window);
    check_cursor(1, 24, 24);

    for (i = 0; i < (int)SDL_arraysize(order); ++i) {
        const ThemeImage *image = &images[order[i]];
        const dbus_int32_t size = (dbus_int32_t)image->size;

        change_setting("cursor-size", DBUS_TYPE_INT32, &size);
        wait_for_cursor_with_size(image->id, size);
        enter_window(window);
        check_cursor(image->id, size, size);
    }

    /* A hidden cursor stays hidden */
    CHECK(SDL_HideCursor());
    settle();
    check_cursor(0, 0, 0);
    change_setting("cursor-size", DBUS_TYPE_INT32, &last_size);
    for (i = 0; i < 10; ++i) {
        SDL_Delay(5);
        settle();
    }
    check_cursor(0, 0, 0);
    CHECK(SDL_ShowCursor());
    settle();
    check_cursor(2, 48, 48);

    StopTestService();
    stop_video();
}

static int seen_signals;

static DBusHandlerResult count_signals(DBusConnection *connection, DBusMessage *message, void *data)
{
    if (dbus_message_is_signal(message, "org.freedesktop.portal.Settings", "SettingChanged")) {
        ++seen_signals;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* The application restarts the video subsystem, and keeps the event subsystem. */
static void change_theme_after_video_restart(void)
{
    static const ThemeImage images[] = { { 24, 0, 1 }, { 24, 0, 2 } };
    static const char *const themes[] = { "first", "second" };
    static const char *const match = "type='signal',interface='org.freedesktop.portal.Settings'";
    const Uint64 end = SDL_GetTicks() + 10000;
    DBusConnection *connection;
    bool connected;

    create_theme(themes[0], &images[0], 1);
    create_theme(themes[1], &images[1], 1);
    start_settings_portal(themes[0]);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    enter_window(start_cursor_test(NULL));
    check_cursor(1, 24, 24);
    LockCompositor();
    SetRequestHook(NULL);
    UnlockCompositor();
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    /* Without video, nothing in SDL handles the signal, so it gets to a filter that was added later */
    connection = SDL_DBus_GetContext()->session_conn;
    dbus_bus_add_match(connection, match, NULL);
    REQUIRE(dbus_connection_add_filter(connection, count_signals, NULL, NULL));
    dbus_connection_flush(connection);
    change_theme_setting(themes[1]);
    while (seen_signals == 0 && SDL_GetTicks() < end) {
        SDL_PumpEvents();
        SDL_Delay(1);
    }
    CHECK_INT(seen_signals, 1);
    dbus_connection_remove_filter(connection, count_signals, NULL);
    dbus_bus_remove_match(connection, match, NULL);

    do {
        SDL_Delay(1);
        LockCompositor();
        connected = (CountObjects("wl_compositor") > 0);
        UnlockCompositor();
    } while (connected);
    start_video();
    enter_window(create_watched_window());
    check_cursor(2, 24, 24);
    change_theme_setting(themes[0]);
    wait_for_cursor(1);

    StopTestService();
    stop_video();
}

static int num_portal_files;

static bool handle_documents_call(DBusConnection *service, DBusMessage *call)
{
    static const char *const files[] = { "/tmp/first.txt", "/tmp/second.txt" };
    const char *const *list = files;
    DBusMessage *reply;

    if (!dbus_message_is_method_call(call, "org.freedesktop.portal.FileTransfer", "RetrieveFiles")) {
        return false;
    }
    reply = dbus_message_new_method_return(call);
    dbus_message_append_args(reply, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &list, num_portal_files, DBUS_TYPE_INVALID);
    dbus_connection_send(service, reply, NULL);
    dbus_message_unref(reply);
    return true;
}

static void (*free_file_list)(char **list);
static int freed_file_lists;

static void count_freed_file_list(char **list)
{
    ++freed_file_lists;
    free_file_list(list);
}

/* Files from another client, which the desktop portal provides. The list is empty if there is a directory among them. */
static void drop_with_file_portal(void)
{
    static const char portal_type[] = "application/vnd.portal.filetransfer";
    static const int counts[] = { 2, 0, 1 };
    SDL_DBusContext *dbus;
    SDL_Window *window;
    int i;

    if (!StartTestBus()) {
        SKIP("dbus-daemon isn't available");
    }
    REQUIRE(StartTestService("org.freedesktop.portal.Documents", handle_documents_call));
    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();
    window = create_window(320, 240, 0);
    dbus = SDL_DBus_GetContext();
    REQUIRE(dbus != NULL);
    free_file_list = dbus->free_string_array;
    dbus->free_string_array = count_freed_file_list;

    LockCompositor();
    offered_type = portal_type;
    offered_data = "key";
    offered_size = 4;
    SetRequestHook(send_offered_data);
    UnlockCompositor();
    for (i = 0; i < (int)SDL_arraysize(counts); ++i) {
        num_portal_files = counts[i];
        drag_enter(window, portal_type);
        drag_drop();
        CHECK_INT(finish_drop(window), counts[i]);
        CHECK_INT(freed_file_lists, i + 1);
    }

    StopTestService();
    stop_video();
}

#endif /* HAVE_TEST_BUS */

/* Dockable window MIME offers must bound-check untrusted payloads and deliver DROP_WINDOW for same-process drags. */
static void dockable_window_drag_bounds_and_drop(void)
{
    static const char dock_mime[] = "application/x-sdl3-dockable-window";
    SDL_Window *target, *dragged;
    SDL_PropertiesID props;
    char oversized[512];
    char valid_payload[64];
    SDL_Event events[8];
    int count;

    AddGlobal(&wl_data_device_manager_interface, 3);
    AddSeat("seat0", SEAT_POINTER, 8);
    start_video();

    target = create_window(200, 200, 0);
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 100);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 100);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_DOCKABLE_BOOLEAN, true);
    dragged = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(dragged != NULL);
    REQUIRE(SDL_GetWindowSurface(dragged) != NULL);
    REQUIRE(SDL_UpdateWindowSurface(dragged));
    settle();

    /* 1. Oversized untrusted payload (>256 bytes, no NUL) must not overflow stack or leak, and must be declined. */
    SDL_memset(oversized, 'A', sizeof(oversized));
    oversized[0] = '9';
    oversized[1] = ':';
    LockCompositor();
    offered_type = dock_mime;
    offered_data = oversized;
    offered_size = sizeof(oversized);
    SetRequestHook(send_offered_data);
    UnlockCompositor();

    SDL_FlushEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST);
    drag_enter(target, dock_mime);
    drag_motion();
    drag_drop();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();

    /* 2. Foreign-process payload (wrong PID) must be declined cleanly on both drop and leave. */
    SDL_snprintf(valid_payload, sizeof(valid_payload), "%u:999999999", (unsigned)SDL_GetWindowID(dragged));
    LockCompositor();
    offered_data = valid_payload;
    offered_size = SDL_strlen(valid_payload);
    UnlockCompositor();

    drag_enter(target, dock_mime);
    drag_leave();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();

    drag_enter(target, dock_mime);
    drag_drop();
    CHECK(!SDL_HasEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST));
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();

    /* 3. Valid same-process payload delivers DROP_BEGIN, DROP_POSITION, DROP_WINDOW, DROP_COMPLETE and destroys offer. */
    SDL_snprintf(valid_payload, sizeof(valid_payload), "%u:%" SDL_PRIu64, (unsigned)SDL_GetWindowID(dragged), (Uint64)getpid());
    LockCompositor();
    offered_data = valid_payload;
    offered_size = SDL_strlen(valid_payload);
    UnlockCompositor();

    drag_enter(target, dock_mime);
    drag_motion();
    drag_drop();

    count = take_drop_events(events, SDL_arraysize(events));
    CHECK_INT(count, 5);
    if (count == 5) {
        CHECK_INT(events[0].type, SDL_EVENT_DROP_BEGIN);
        CHECK_INT(events[0].drop.windowID, SDL_GetWindowID(target));
        CHECK_INT(events[1].type, SDL_EVENT_DROP_POSITION);
        CHECK_INT(events[1].drop.windowID, SDL_GetWindowID(target));
        CHECK_INT(events[1].drop.dropWindowID, SDL_GetWindowID(dragged));
        CHECK_INT(events[2].type, SDL_EVENT_DROP_POSITION);
        CHECK_INT(events[2].drop.dropWindowID, SDL_GetWindowID(dragged));
        CHECK_INT((int)events[2].drop.x, 30);
        CHECK_INT((int)events[2].drop.y, 40);
        CHECK_INT(events[3].type, SDL_EVENT_DROP_WINDOW);
        CHECK_INT(events[3].drop.windowID, SDL_GetWindowID(target));
        CHECK_INT(events[3].drop.dropWindowID, SDL_GetWindowID(dragged));
        CHECK_INT(events[4].type, SDL_EVENT_DROP_COMPLETE);
        CHECK_INT(events[4].drop.windowID, SDL_GetWindowID(target));
    }
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();

    /* 4. Destroying dragged window mid-drag must clear offer->userdata with zero UAF on drop
     *    and still close the in-progress drop sequence with SDL_EVENT_DROP_COMPLETE. */
    SDL_FlushEvents(SDL_EVENT_DROP_FIRST, SDL_EVENT_DROP_LAST);
    drag_enter(target, dock_mime);
    SDL_DestroyWindow(dragged);
    settle();
    drag_drop();
    count = take_drop_events(events, SDL_arraysize(events));
    CHECK(count >= 2);
    if (count >= 2) {
        CHECK_INT(events[0].type, SDL_EVENT_DROP_BEGIN);
        CHECK_INT(events[count - 1].type, SDL_EVENT_DROP_COMPLETE);
        CHECK_INT(events[count - 1].drop.windowID, SDL_GetWindowID(target));
    }
    LockCompositor();
    CHECK_INT(CountObjects("wl_data_offer"), 0);
    UnlockCompositor();

    SDL_DestroyWindow(target);
    stop_video();
}

static const RegressionCase cases[] = {
    { "declined_drag_after_drag", declined_drag_after_drag },
    { "destroy_window_during_drag", destroy_window_during_drag },
    { "drop_without_file_portal", drop_without_file_portal },
    { "drag_during_slow_drop", drag_during_slow_drop },
    { "seat_removed_after_drop", seat_removed_after_drop },
    { "seat_removed_during_drag", seat_removed_during_drag },
    { "drop_out_of_memory", drop_out_of_memory },
    { "drop_out_of_memory_with_event_watch", drop_out_of_memory_with_event_watch },
    { "selection_out_of_memory", selection_out_of_memory },
    { "clear_primary_selection_without_clipboard", clear_primary_selection_without_clipboard },
    { "set_selection_out_of_memory", set_selection_out_of_memory },
    { "system_cursor_after_scale_change", system_cursor_after_scale_change },
    { "animated_cursor_after_scale_change", animated_cursor_after_scale_change },
    { "theme_without_delays", theme_without_delays },
    { "cursor_with_long_frames", cursor_with_long_frames },
    { "cursor_images_for_scales", cursor_images_for_scales },
    { "cursor_images_with_equal_sizes", cursor_images_with_equal_sizes },
    { "huge_cursor_images", huge_cursor_images },
    { "system_cursor_out_of_memory", system_cursor_out_of_memory },
    { "dockable_window_drag_bounds_and_drop", dockable_window_drag_bounds_and_drop },
#ifdef HAVE_TEST_BUS
    { "change_cursor_theme", change_cursor_theme },
    { "change_animated_cursor_theme", change_animated_cursor_theme },
    { "change_cursor_size", change_cursor_size },
    { "change_theme_after_video_restart", change_theme_after_video_restart },
    { "drop_with_file_portal", drop_with_file_portal },
#endif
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
