/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the KMSDRM driver with the video subsystem on top, on the graphics card in fakekms.c.
   The driver and SDL_egl.c are included to build them against that card. */

#include "SDL_internal.h"

#undef SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC
#undef SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC_GBM

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/linux/SDL_evdev.h"
#include "video/SDL_vulkan_internal.h"

#include "fakekms.h"

/* The input devices of this computer aren't used. */

static bool InitInput(void)
{
    return true;
}

static void DoNothing(void)
{
}

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define SDL_LoadObject                   FakeKMS_LoadObject
#define SDL_LoadFunction                 FakeKMS_LoadFunction
#define SDL_UnloadObject                 FakeKMS_UnloadObject
#define SDL_EVDEV_Init                   InitInput
#define SDL_EVDEV_Quit                   DoNothing
#define SDL_EVDEV_Poll                   DoNothing
#define SDL_EVDEV_SetVTSwitchCallbacks   FakeKMS_SetVTSwitchCallbacks
#define open                             FakeKMS_open

#include "video/SDL_egl.c"
#include "video/kmsdrm/SDL_kmsdrmdyn.c"
#include "video/kmsdrm/SDL_kmsdrmevents.c"
#include "video/kmsdrm/SDL_kmsdrmmouse.c"
#include "video/kmsdrm/SDL_kmsdrmopengles.c"
#include "video/kmsdrm/SDL_kmsdrmvideo.c"
#include "video/kmsdrm/SDL_kmsdrmvulkan.c"

#undef open

#include "regression.h"

/* The driver has three ways to show a frame */
typedef enum SwapMethod
{
    SWAP_LEGACY,          /* page flips, without the atomic interface of the kernel */
    SWAP_DOUBLE_BUFFERED, /* atomic commits that wait for the display */
    SWAP_FENCED,          /* atomic commits with fences */
    NUM_SWAP_METHODS
} SwapMethod;

static void Init(SwapMethod method)
{
    fakekms.atomic = (method != SWAP_LEGACY);
    fakekms.native_fences = (method == SWAP_FENCED);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "kmsdrm", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_KMSDRM_DEVICE_INDEX, "0", SDL_HINT_OVERRIDE);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        printf("SDL_InitSubSystem: %s\n", SDL_GetError());
        REQUIRE(!"the driver works with the fake card");
    }
}

static void Quit(void)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static SDL_Window *CreateWindow(SDL_WindowFlags flags)
{
    SDL_Window *window = SDL_CreateWindow("", 640, 480, flags);

    if (!window) {
        printf("SDL_CreateWindow: %s\n", SDL_GetError());
        REQUIRE(window != NULL);
    }
    return window;
}

static SDL_GLContext CreateContext(SDL_Window *window)
{
    SDL_GLContext context = SDL_GL_CreateContext(window);

    if (!context) {
        printf("SDL_GL_CreateContext: %s\n", SDL_GetError());
        REQUIRE(context != NULL);
    }
    return context;
}

/* Draws a frame and tells whether it has reached the display */
static bool ShowFrame(SDL_Window *window, int display)
{
    const int num_frames = fakekms.num_frames;

    if (!SDL_GL_SwapWindow(window)) {
        printf("SDL_GL_SwapWindow: %s\n", SDL_GetError());
        return false;
    }
    return fakekms.num_frames == num_frames + 1 && fakekms.screens[display].frame == fakekms.num_frames;
}

/* A window without a renderer or OpenGL doesn't have anything to do with the graphics of the other windows. */
static void second_window(void)
{
    int method;

    for (method = 0; method < NUM_SWAP_METHODS; ++method) {
        SDL_Window *window, *second;
        SDL_GLContext context;

        Init((SwapMethod)method);
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));

        second = CreateWindow(0);
        CHECK_INT(fakekms.screens[0].frame, fakekms.num_frames);
        CHECK(fakekms.screens[0].cursor != NULL);
        CHECK(ShowFrame(window, 0));

        SDL_DestroyWindow(second);
        CHECK_INT(fakekms.screens[0].frame, fakekms.num_frames);
        CHECK(ShowFrame(window, 0));

        /* The card is given back with the last window that uses it, even if there are others. */
        second = CreateWindow(0);
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_gbm_surfaces, 0);
        CHECK_INT(fakekms.num_gbm_devices, 0);
        CHECK(!FakeKMS_IsMaster());
        CHECK_INT(fakekms.screens[0].frame, 0);

        /* And it can be used again. */
        window = CreateWindow(SDL_WINDOW_OPENGL);
        context = CreateContext(window);
        CHECK(ShowFrame(window, 0));
        SDL_DestroyWindow(second);
        CHECK(ShowFrame(window, 0));

        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        CHECK_INT(fakekms.num_gbm_devices, 0);
        Quit();
    }
    CHECK_INT(fakekms.num_errors, 0);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "second_window", second_window },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
