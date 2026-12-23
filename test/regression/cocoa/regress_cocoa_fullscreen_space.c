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
    if (state ? window->fullscreen_exclusive : (window->last_fullscreen_exclusive_display != 0)) {
        return false;
    }
    if (state != in_space) {
        in_space = state;
        SDL_SendWindowEvent(window, state ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    }
    return true;
}

static SDL_FullscreenResult Test_SetWindowFullscreen(SDL_VideoDevice *device, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    SDL_SendWindowEvent(window, fullscreen ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    return SDL_FULLSCREEN_SUCCEEDED;
}

static bool Test_SetDisplayMode(SDL_VideoDevice *device, SDL_VideoDisplay *display, SDL_DisplayMode *mode)
{
    monitor_w = mode->w;
    return true;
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

static const RegressionCase cases[] = {
    { "desktop_change", test_desktop_change },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
