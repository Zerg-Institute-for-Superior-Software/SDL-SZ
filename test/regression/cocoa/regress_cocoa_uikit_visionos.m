/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Displays on visionOS. The file is compiled so that variables that aren't initialized have a pattern in them. */

#include "SDL_internal.h"

#define SDL_PLATFORM_IOS        1
#define SDL_PLATFORM_VISIONOS   1
#define SDL_VIDEO_DRIVER_UIKIT  1

#include "../../../src/video/uikit/SDL_uikitmodes.m"

#include "../regression.h"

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

/* The display has the values that UIKit_AddDisplay() sets, and the default for everything else. */
static void test_display_defaults(void)
{
    SDL_DisplayID *displays;
    SDL_DisplayID id;
    SDL_DisplayMode **modes;
    SDL_Rect bounds;
    char name[16];
    int num_displays = 0, num_modes = -1;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "uikit", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    displays = SDL_GetDisplays(&num_displays);
    CHECK(displays != NULL);
    CHECK_INT(num_displays, 1);
    SDL_free(displays);

    id = SDL_GetPrimaryDisplay();
    REQUIRE(SDL_GetDisplayBounds(id, &bounds));
    CHECK_INT(bounds.x, 0);
    CHECK_INT(bounds.y, 0);
    CHECK_INT(bounds.w, 1280);
    CHECK_INT(bounds.h, 720);
    CHECK_INT(SDL_GetNaturalDisplayOrientation(id), SDL_ORIENTATION_LANDSCAPE);
    CHECK(SDL_GetBooleanProperty(SDL_GetDisplayProperties(id), SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false));

    SDL_snprintf(name, sizeof(name), "%u", (unsigned int)id);
    CHECK(SDL_strcmp(SDL_GetDisplayName(id), name) == 0);
    CHECK_INT(SDL_GetCurrentDisplayOrientation(id), SDL_ORIENTATION_LANDSCAPE);
    CHECK(SDL_GetDisplayContentScale(id) == 1.0f);
    modes = SDL_GetFullscreenDisplayModes(id, &num_modes);
    CHECK(modes != NULL);
    CHECK_INT(num_modes, 0);
    SDL_free(modes);

    SDL_Quit();
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 0);
}

static const RegressionCase cases[] = {
    { "display_defaults", test_display_defaults },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
