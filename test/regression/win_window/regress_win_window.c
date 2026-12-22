/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the windows of the Windows video driver. They are real, but nobody sees them. */

#include "SDL_internal.h"

#include "video/windows/SDL_windowsvideo.h"

#include "regression.h"

/* A window station has its own desktops, input focus and clipboard. Only the one of the user is ever shown. */
static void UseHiddenDesktop(void)
{
    HWINSTA station = CreateWindowStationW(NULL, 0, WINSTA_ALL_ACCESS, NULL);
    HDESK desktop;

    if (!station || !SetProcessWindowStation(station)) {
        SKIP("can't create a window station");
    }
    desktop = CreateDesktopW(L"Default", NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!desktop || !SetThreadDesktop(desktop)) {
        SKIP("can't create a desktop");
    }
}

static SDL_VideoDevice *InitVideo(void)
{
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE));
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("the Windows video driver isn't available");
    }
    return SDL_GetVideoDevice();
}

/* Keeps the memory of the video device, to see if it's still used. */
static void (*original_free_device)(SDL_VideoDevice *device);
static bool device_freed;

static void FreeDeviceHook(SDL_VideoDevice *device)
{
    device_freed = true;
}

static void nolegacy_hint_after_quit(void)
{
    SDL_VideoDevice *video;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    video = InitVideo();
    original_free_device = video->free;
    video->free = FreeDeviceHook;

    CHECK(!video->internal->raw_mouse_flag_nolegacy);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "1"));
    CHECK(video->internal->raw_mouse_flag_nolegacy);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "0"));
    CHECK(!video->internal->raw_mouse_flag_nolegacy);

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    REQUIRE(device_freed);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "1"));
    CHECK(!video->internal->raw_mouse_flag_nolegacy);

    original_free_device(video);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "nolegacy_hint_after_quit", nolegacy_hint_after_quit },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    UseHiddenDesktop();
    return RunRegressionCases(argc, argv, cases);
}
