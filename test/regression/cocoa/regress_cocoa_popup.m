/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The keyboard focus of popup windows on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoavideo.h"
#include "../../../src/events/SDL_events_c.h"

#include "../regression.h"

/* The functions of SDL_cocoawindow.m that are tested here, see CMakeLists.txt */
#include "cocoapopup_functions.h"

/* A video driver with these functions. It has the place of the dummy driver. */

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;

    SDL_zero(mode);
    mode.w = 1440;
    mode.h = 900;
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void Test_VideoQuit(SDL_VideoDevice *_this)
{
}

static void Test_PumpEvents(SDL_VideoDevice *_this)
{
}

static bool Test_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props)
{
    return true;
}

static void Test_ShowWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    /* Cocoa_ShowWindow() also does this */
    if ((window->flags & SDL_WINDOW_POPUP_MENU) && !(window->flags & SDL_WINDOW_NOT_FOCUSABLE)) {
        Cocoa_SetKeyboardFocus(window, true);
    }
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
        device->PumpEvents = Test_PumpEvents;
        device->CreateSDLWindow = Test_CreateWindow;
        device->ShowWindow = Test_ShowWindow;
        device->SetWindowFocusable = Cocoa_SetWindowFocusable;
        device->free = Test_DeleteDevice;
        device->device_caps = VIDEO_DEVICE_CAPS_HAS_POPUP_WINDOW_SUPPORT;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "cocoa", "SDL Cocoa video driver",
    Test_CreateDevice,
    NULL,
    false
};

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

/* What the delegate of the toplevel window does when it gets or loses the key status, in
 * windowDidBecomeKey and windowDidResignKey
 */
static void set_app_active(SDL_Window *window, bool active)
{
    if (active) {
        Cocoa_SetKeyboardFocus(window->keyboard_focus ? window->keyboard_focus : window, true);
    } else {
        SDL_SetKeyboardFocus(NULL);
    }
}

/* A popup menu loses the keyboard focus while another application is active. */
static void test_unfocusable_popup_of_inactive_app(void)
{
    SDL_Window *window;
    SDL_Window *popup;
    SDL_Window *submenu;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("", 400, 300, 0);
    REQUIRE(window != NULL);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == window);

    popup = SDL_CreatePopupWindow(window, 10, 10, 100, 100, SDL_WINDOW_POPUP_MENU);
    REQUIRE(popup != NULL);
    CHECK(SDL_GetKeyboardFocus() == popup);

    /* The popup gets the focus back, as long as it's focusable. */
    set_app_active(window, false);
    CHECK(SDL_GetKeyboardFocus() == NULL);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == popup);

    set_app_active(window, false);
    CHECK(SDL_SetWindowFocusable(popup, false));
    CHECK(SDL_GetKeyboardFocus() == NULL);
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == window);

    CHECK(SDL_SetWindowFocusable(popup, true));
    CHECK(SDL_GetKeyboardFocus() == popup);
    CHECK(SDL_SetWindowFocusable(popup, false));
    CHECK(SDL_GetKeyboardFocus() == window);
    CHECK(SDL_SetWindowFocusable(popup, true));

    /* Only the popup that has the focus gives it away. */
    submenu = SDL_CreatePopupWindow(popup, 10, 10, 100, 100, SDL_WINDOW_POPUP_MENU);
    REQUIRE(submenu != NULL);
    CHECK(SDL_GetKeyboardFocus() == submenu);
    set_app_active(window, false);
    CHECK(SDL_SetWindowFocusable(popup, false));
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == submenu);
    set_app_active(window, false);
    CHECK(SDL_SetWindowFocusable(submenu, false));
    set_app_active(window, true);
    CHECK(SDL_GetKeyboardFocus() == window);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "unfocusable_popup_of_inactive_app", test_unfocusable_popup_of_inactive_app },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
