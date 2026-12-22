/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Windows and displays of the Wayland backend, driven by a compositor in this process */

#include "SDL_internal.h"

#include <wayland-client.h>

#include "compositor.h"
#include "regression.h"

/* libwayland doesn't free an object that is destroyed while an event with it is in a queue. */
static bool objects_leak;

/* LeakSanitizer calls this, if the test is built with it. */
extern int __lsan_is_turned_off(void);

int __lsan_is_turned_off(void)
{
    return objects_leak;
}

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

static void draw(SDL_Window *window)
{
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    REQUIRE(SDL_UpdateWindowSurface(window));
    settle();
}

static SDL_Window *create_window(int w, int h)
{
    SDL_Window *window = SDL_CreateWindow("test", w, h, 0);

    REQUIRE(window != NULL);
    draw(window);
    return window;
}

static struct wl_resource *get_surface(SDL_Window *window)
{
    struct wl_proxy *surface = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);

    REQUIRE(surface != NULL);
    return FindObjectByID(wl_proxy_get_id(surface));
}

static int take_events(Uint32 type)
{
    SDL_Event events[8];
    return SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, type, type);
}

/* The displays are sorted from left to right. */
static SDL_DisplayID get_second_display(void)
{
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    const SDL_DisplayID result = (count >= 2) ? displays[1] : 0;

    SDL_free(displays);
    return result;
}

/* The user unplugs the monitor that a window is on. The compositor tells the window that it has left the output,
 * or that it has entered it, after it told the client that the output is gone. */
static void move_window_around_removal(bool enter_before, const char *event)
{
    CompositorGlobal *output;
    SDL_Window *window;

    objects_leak = true;
    output = AddOutput("TEST-2", OUTPUT_WIDTH, 0, 1280, 720, 1);
    start_video();
    window = create_window(320, 240);
    CHECK(get_second_display() != 0);

    LockCompositor();
    SendEvent(get_surface(window), "enter", FindObject("wl_output", 0));
    if (enter_before) {
        SendEvent(get_surface(window), "enter", FindObject("wl_output", 1));
    }
    UnlockCompositor();
    settle();
    CHECK(SDL_GetDisplayForWindow(window) == (enter_before ? get_second_display() : SDL_GetPrimaryDisplay()));

    LockCompositor();
    RemoveGlobal(output);
    SendEvent(get_surface(window), event, FindObject("wl_output", 1));
    UnlockCompositor();
    settle();
    CHECK_INT(take_events(SDL_EVENT_DISPLAY_REMOVED), 1);
    CHECK_INT(get_second_display(), 0);
    CHECK_INT(SDL_GetDisplayForWindow(window), SDL_GetPrimaryDisplay());
    draw(window);

    stop_video();
}

static void leave_removed_output(void)
{
    move_window_around_removal(true, "leave");
}

static void enter_removed_output(void)
{
    move_window_around_removal(false, "enter");
}

static const RegressionCase cases[] = {
    { "leave_removed_output", leave_removed_output },
    { "enter_removed_output", enter_removed_output },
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
