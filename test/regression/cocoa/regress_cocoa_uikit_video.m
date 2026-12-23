/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Displays and windows on iOS */

#include "SDL_internal.h"

/* The library has a function with this name for the other systems */
#undef SDL_OnApplicationDidChangeStatusBarOrientation
#define SDL_OnApplicationDidChangeStatusBarOrientation UIKit_OnApplicationDidChangeStatusBarOrientation
extern void SDL_OnApplicationDidChangeStatusBarOrientation(void);

#define SDL_PLATFORM_IOS        1
#define SDL_VIDEO_DRIVER_UIKIT  1

#include "../../../src/video/uikit/SDL_uikitmodes.m"

#include "../regression.h"

UIInterfaceOrientation UIKit_GetInterfaceOrientation(void)
{
    return UIInterfaceOrientationPortrait;
}

UIWindowScene *UIKit_GetActiveWindowScene(void)
{
    return nil;
}

UIWindowScene *UIKit_GetWindowSceneForScreen(UIScreen *screen)
{
    return nil;
}

bool UIKit_HasExternalDisplayAccessory(void)
{
    return false;
}

/* A video driver with the functions that are tested here. It has the place of the dummy driver. */

static void Test_PumpEvents(SDL_VideoDevice *_this)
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
        device->VideoInit = UIKit_InitModes;
        device->VideoQuit = UIKit_QuitModes;
        device->GetDisplayModes = UIKit_GetDisplayModes;
        device->SetDisplayMode = UIKit_SetDisplayMode;
        device->GetDisplayUsableBounds = UIKit_GetDisplayUsableBounds;
        device->PumpEvents = Test_PumpEvents;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "uikit", "SDL UIKit video driver",
    Test_CreateDevice,
    NULL,
    false
};

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

static UIScreenMode *create_mode(CGFloat w, CGFloat h)
{
    UIScreenMode *mode = [[UIScreenMode alloc] init];

    mode.size = CGSizeMake(w, h);
    return mode;
}

static void init_video(void)
{
    [UIScreen setFakeScreens:@[ [[UIScreen alloc] initWithFakeModes:@[ create_mode(400, 800) ]] ]];
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "uikit", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

static void check_num_displays(int expected)
{
    int num_displays = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&num_displays);

    CHECK(displays != NULL);
    CHECK_INT(num_displays, expected);
    SDL_free(displays);
}

static void check_num_modes(SDL_DisplayID display, int expected)
{
    int num_modes = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &num_modes);

    CHECK(modes != NULL);
    CHECK_INT(num_modes, expected);
    SDL_free(modes);
}

/* The objects that belong to the modes of a display are released when it is removed. */
static void test_remove_display(void)
{
    int i;

    @autoreleasepool {
        init_video();
        check_num_displays(1);
        check_num_modes(SDL_GetPrimaryDisplay(), 2); /* Landscape as well */
    }
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 1);
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 3);
    CHECK_INT(FakeObjC_CountObjects("UIScreenMode"), 1);

    for (i = 0; i < 2; ++i) {
        @autoreleasepool {
            UIScreen *screen = [[UIScreen alloc] initWithFakeModes:@[ create_mode(1920, 1080), create_mode(1280, 720) ]];
            SDL_VideoDisplay *display;

            [[NSNotificationCenter defaultCenter] postNotificationName:UIScreenDidConnectNotification object:screen];
            check_num_displays(2);
            display = UIKit_GetVideoDisplayForScreen(screen);
            REQUIRE(display != NULL);
            check_num_modes(display->id, 2);
            CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 6);

            [[NSNotificationCenter defaultCenter] postNotificationName:UIScreenDidDisconnectNotification object:screen];
            check_num_displays(1);
        }
        CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 1);
        CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 3);
        CHECK_INT(FakeObjC_CountObjects("UIScreenMode"), 1);
    }

    SDL_Quit();
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 0);
}

static const RegressionCase cases[] = {
    { "remove_display", test_remove_display },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
