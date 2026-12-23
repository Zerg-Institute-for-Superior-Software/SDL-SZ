/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the video subsystem that are only for fullscreen Spaces on macOS */

#include "SDL_internal.h"

#undef SDL_PLATFORM_MACOS
#undef SDL_VIDEO_DRIVER_COCOA
#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

/* This has all functions of SDL_video.c, so the linker doesn't take the ones in the library */
#include "../../../src/video/SDL_video.c"

#include "../regression.h"

#define DESKTOP_W 1024
#define DESKTOP_H 768

/* Whether the window is in a fullscreen Space */
static bool in_space;

/* The value of the hint SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES */
static bool allow_spaces = true;

/* Whether the window covers a screen without a Space */
static bool covers_screen;

/* This one is gone when the mode of a monitor has changed */
static SDL_DisplayID display_to_unplug;

/* This one is gone when the window has left its Space */
static SDL_DisplayID display_to_unplug_after_space;

/* The width of the mode that the monitor is in */
static int monitor_w;

bool Cocoa_IsWindowInFullscreenSpace(SDL_Window *window)
{
    return in_space;
}

bool Cocoa_IsWindowInFullscreenSpaceTransition(SDL_Window *window)
{
    return false;
}

bool Cocoa_IsShowingModalDialog(SDL_Window *window)
{
    return false;
}

bool Cocoa_SetWindowFullscreenSpace(SDL_Window *window, bool state, bool blocking)
{
    /* A window that has set a mode is never in a Space */
    if (!allow_spaces || (state ? window->fullscreen_exclusive : (window->last_fullscreen_exclusive_display != 0))) {
        return false;
    }
    if (state != in_space) {
        in_space = state;
        SDL_SendWindowEvent(window, state ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    }
    if (!state && blocking && display_to_unplug_after_space) {
        /* The real function calls SDL_PumpEvents() while it waits */
        SDL_DelVideoDisplay(display_to_unplug_after_space, true);
        display_to_unplug_after_space = 0;
    }
    return true;
}

static SDL_FullscreenResult Test_SetWindowFullscreen(SDL_VideoDevice *device, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    CHECK(SDL_GetVideoDisplay(display->id) == display); /* It exists */
    covers_screen = (fullscreen != SDL_FULLSCREEN_OP_LEAVE);
    SDL_SendWindowEvent(window, fullscreen ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    return SDL_FULLSCREEN_SUCCEEDED;
}

static bool Test_SetDisplayMode(SDL_VideoDevice *device, SDL_VideoDisplay *display, SDL_DisplayMode *mode)
{
    monitor_w = mode->w;
    if (display_to_unplug) {
        SDL_DelVideoDisplay(display_to_unplug, true);
        display_to_unplug = 0;
    }
    return true;
}

static bool Test_SetWindowPosition(SDL_VideoDevice *device, SDL_Window *window)
{
    return true; /* Fullscreen windows don't move */
}

static void create_mode(SDL_DisplayMode *mode, int w, int h)
{
    SDL_zerop(mode);
    mode->format = SDL_PIXELFORMAT_XRGB8888;
    mode->w = w;
    mode->h = h;
}

static bool Test_GetDisplayModes(SDL_VideoDevice *device, SDL_VideoDisplay *display)
{
    SDL_DisplayMode mode;

    create_mode(&mode, 640, 480);
    return SDL_AddFullscreenDisplayMode(display, &mode);
}

static bool Test_VideoInit(SDL_VideoDevice *device)
{
    SDL_DisplayMode mode;

    create_mode(&mode, DESKTOP_W, DESKTOP_H);
    monitor_w = DESKTOP_W;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void Test_VideoQuit(SDL_VideoDevice *device)
{
}

static void Test_PumpEvents(SDL_VideoDevice *device)
{
}

static void Test_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *Test_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));

    if (device) {
        device->VideoInit = Test_VideoInit;
        device->VideoQuit = Test_VideoQuit;
        device->GetDisplayModes = Test_GetDisplayModes;
        device->SetDisplayMode = Test_SetDisplayMode;
        device->SetWindowFullscreen = Test_SetWindowFullscreen;
        device->SetWindowPosition = Test_SetWindowPosition;
        device->PumpEvents = Test_PumpEvents;
        device->free = Test_DeleteDevice;
        device->device_caps = VIDEO_DEVICE_CAPS_SENDS_FULLSCREEN_DIMENSIONS;
    }
    return device;
}

VideoBootStrap COCOA_bootstrap = {
    "cocoa", "SDL Cocoa video driver",
    Test_CreateDevice,
    NULL,
    false
};

/* The driver reports the mode of a monitor whenever it changes. */
static void report_monitor_mode(SDL_DisplayID display, int w, int h)
{
    SDL_DisplayMode mode;

    create_mode(&mode, w, h);
    monitor_w = w;
    SDL_SetDesktopDisplayMode(SDL_GetVideoDisplay(display), &mode);
}

/* The app switches from a fullscreen mode to a fullscreen Space, and then the user changes the size of the desktop. */
static void test_desktop_change(void)
{
    SDL_DisplayID display;
    const SDL_DisplayMode *desktop;
    SDL_DisplayMode mode;
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    display = SDL_GetPrimaryDisplay();
    desktop = SDL_GetDesktopDisplayMode(display);
    REQUIRE(desktop != NULL);
    window = SDL_CreateWindow("test", 200, 100, 0);
    REQUIRE(window != NULL);

    REQUIRE(SDL_GetClosestFullscreenDisplayMode(display, 640, 480, 0.0f, false, &mode));
    REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    CHECK(!in_space);
    CHECK_INT(monitor_w, 640);

    /* This mode isn't the desktop */
    report_monitor_mode(display, 640, 480);
    CHECK_INT(desktop->w, DESKTOP_W);

    CHECK(SDL_SetWindowFullscreenMode(window, NULL));
    CHECK(in_space);
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);
    CHECK_INT(monitor_w, DESKTOP_W);
    report_monitor_mode(display, 800, 600);
    CHECK_INT(desktop->w, 800);
    CHECK_INT(desktop->h, 600);

    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!in_space);
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
    report_monitor_mode(display, 1280, 720);
    CHECK_INT(desktop->w, 1280);
    CHECK_INT(desktop->h, 720);

    SDL_Quit();
}

/* Keeps the memory of a display after it was freed, to see whether something is written to it */
static Uint8 freed_byte;

static SDL_free_func original_free;
static void *watched_display;
static bool watched_display_freed;

static void SDLCALL WatchedFree(void *mem)
{
    if (mem && mem == watched_display) {
        SDL_memset(mem, freed_byte, sizeof(SDL_VideoDisplay));
        watched_display_freed = true;
        return;
    }
    original_free(mem);
}

static bool FreedDisplayWasChanged(void)
{
    const Uint8 *bytes = (const Uint8 *)watched_display;
    bool changed = false;

    REQUIRE(watched_display_freed);
    for (size_t i = 0; i < sizeof(SDL_VideoDisplay); ++i) {
        if (bytes[i] != freed_byte) {
            changed = true;
        }
    }
    watched_display_freed = false;
    watched_display = NULL;
    original_free((void *)bytes);
    return changed;
}

/* The app switches from a fullscreen mode to the size of the desktop. A monitor is unplugged while the mode changes: the
   one with the mode, or the one where the window shall go. */
static void test_remove_display_while_changing_mode(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchedFree));

    for (int i = 0; i < 8; ++i) {
        const bool unplug_target = (i & 1) != 0;
        SDL_DisplayID first, second;
        SDL_DisplayMode mode;
        SDL_Window *window;

        allow_spaces = (i & 2) == 0;
        freed_byte = (i & 4) ? 0 : 0xDD; /* With zeros, the freed display looks like one without a fullscreen window */
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        first = SDL_GetPrimaryDisplay();
        create_mode(&mode, DESKTOP_W, DESKTOP_H);
        second = SDL_AddBasicVideoDisplay(&mode);
        REQUIRE(second != 0);
        window = SDL_CreateWindow("test", 200, 100, 0);
        REQUIRE(window != NULL);

        REQUIRE(SDL_GetClosestFullscreenDisplayMode(unplug_target ? first : second, 640, 480, 0.0f, false, &mode));
        REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));
        REQUIRE(SDL_SetWindowFullscreen(window, true));
        REQUIRE(covers_screen && !in_space && monitor_w == 640);
        if (unplug_target) {
            REQUIRE(SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(second), SDL_WINDOWPOS_CENTERED_DISPLAY(second)));
        }

        watched_display = SDL_GetVideoDisplay(second);
        display_to_unplug = second;
        CHECK(SDL_SetWindowFullscreenMode(window, NULL));
        CHECK(display_to_unplug == 0);
        CHECK(!FreedDisplayWasChanged());
        CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);
        CHECK_INT(in_space, allow_spaces);
        CHECK_INT(SDL_GetDisplayForWindow(window), first);
        CHECK_INT(monitor_w, DESKTOP_W);

        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
        CHECK(!in_space);
        SDL_Quit();
    }
}

/* The app switches from a fullscreen Space to a mode of the second monitor. A monitor is unplugged while the window leaves
   the Space: the second one, or the one with the Space. */
static void test_remove_display_while_leaving_space(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchedFree));

    for (int i = 0; i < 4; ++i) {
        const bool unplug_target = (i & 1) == 0;
        SDL_DisplayID first, second;
        SDL_DisplayMode mode;
        SDL_Window *window;

        freed_byte = (i & 2) ? 0xDD : 0; /* With zeros, the freed display looks like one without a fullscreen window */
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        first = SDL_GetPrimaryDisplay();
        create_mode(&mode, DESKTOP_W, DESKTOP_H);
        second = SDL_AddBasicVideoDisplay(&mode);
        REQUIRE(second != 0);
        window = SDL_CreateWindow("test", 200, 100, 0);
        REQUIRE(window != NULL);
        REQUIRE(SDL_SetWindowFullscreen(window, true));
        REQUIRE(in_space && SDL_GetDisplayForWindow(window) == first);

        covers_screen = false;
        REQUIRE(SDL_GetClosestFullscreenDisplayMode(second, 640, 480, 0.0f, false, &mode));
        display_to_unplug_after_space = unplug_target ? second : first;
        watched_display = SDL_GetVideoDisplay(display_to_unplug_after_space);
        CHECK(SDL_SetWindowFullscreenMode(window, &mode));
        CHECK(display_to_unplug_after_space == 0);
        CHECK(!FreedDisplayWasChanged());
        CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);

        /* Without its monitor, there is no mode to set */
        CHECK_INT(in_space, unplug_target);
        CHECK_INT(covers_screen, !unplug_target);
        CHECK_INT(monitor_w, unplug_target ? DESKTOP_W : 640);
        CHECK_INT(SDL_GetDisplayForWindow(window), unplug_target ? first : second);

        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
        CHECK(!in_space);
        CHECK_INT(monitor_w, DESKTOP_W);
        SDL_Quit();
    }
}

static const RegressionCase cases[] = {
    { "desktop_change", test_desktop_change },
    { "remove_display_while_changing_mode", test_remove_display_while_changing_mode },
    { "remove_display_while_leaving_space", test_remove_display_while_leaving_space },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
