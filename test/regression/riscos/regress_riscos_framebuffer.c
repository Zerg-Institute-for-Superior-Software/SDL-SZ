/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The window surfaces of the RISC OS video driver, in a video device that takes the place of the dummy driver. */

#include "SDL_internal.h"

#include <kernel.h>
#include <swis.h>

#include "../../../src/events/SDL_windowevents_c.h"
#include "../../../src/video/SDL_sysvideo.h"
#include "../../../src/video/riscos/SDL_riscosframebuffer_c.h"
#include "../../../src/video/riscos/SDL_riscoswindow.h"

#include "../regression.h"

static SDL_Window *test_window;
static bool sprite_fails;
static int num_drawn;

/* The memory of the sprites that couldn't be created */
static void *failed_areas[8];
static int failed_area_frees[8];
static int num_failed_areas;

#ifdef SDL_INPUT_LINUXEV
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

_kernel_oserror *_kernel_swi(int no, _kernel_swi_regs *in, _kernel_swi_regs *out)
{
    static _kernel_oserror error = { 0x82, "Not enough memory in sprite area" };
    /* The registers can't hold a pointer of the host */
    sprite_area *area = test_window->internal->fb_area;

    CHECK_INT(no, OS_SpriteOp);
    if (in->r[0] == 256 + 15) { /* Create a sprite */
        const int width = in->r[4], height = in->r[5];
        sprite_header *sprite;

        if (sprite_fails) {
            REQUIRE(num_failed_areas < (int)SDL_arraysize(failed_areas));
            failed_areas[num_failed_areas++] = area;
            return &error;
        }
        CHECK_INT(area->size, 16 + 44 + width * height * 4);
        sprite = (sprite_header *)((Uint8 *)area + area->start);
        SDL_zerop(sprite);
        sprite->next = area->size - area->start;
        sprite->width = width - 1;
        sprite->height = height - 1;
        sprite->image_offset = sizeof(*sprite);
        area->count = 1;
        area->end = area->size;
    } else {
        CHECK_INT(in->r[0], 512 + 34); /* Draw the sprite */
        CHECK(area != NULL && area->count == 1);
        ++num_drawn;
    }
    return NULL;
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;

/* Keeps the memory of the failed sprites until the end, so nothing else gets the same address */
static void SDLCALL checked_free(void *memory)
{
    int i;

    for (i = 0; i < num_failed_areas; ++i) {
        if (memory == failed_areas[i]) {
            ++failed_area_frees[i];
            return;
        }
    }
    real_free(memory);
}

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;

    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XBGR8888;
    mode.w = 640;
    mode.h = 480;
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
    test_window = window;
    return RISCOS_CreateWindow(_this, window, create_props);
}

static void Test_SetWindowSize(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, window->pending.w, window->pending.h);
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
        device->SetWindowSize = Test_SetWindowSize;
        device->DestroyWindow = RISCOS_DestroyWindow;
        device->CreateWindowFramebuffer = RISCOS_CreateWindowFramebuffer;
        device->UpdateWindowFramebuffer = RISCOS_UpdateWindowFramebuffer;
        device->DestroyWindowFramebuffer = RISCOS_DestroyWindowFramebuffer;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "riscos", "SDL RISC OS video driver",
    Test_CreateDevice,
    NULL,
    false
};

static void check_window_surface(SDL_Window *window, int w, int h)
{
    SDL_Surface *surface = SDL_GetWindowSurface(window);

    REQUIRE(surface != NULL);
    CHECK_INT(surface->w, w);
    CHECK_INT(surface->h, h);
    CHECK(SDL_FillSurfaceRect(surface, NULL, 0xFFFFFFFF));
    num_drawn = 0;
    CHECK(SDL_UpdateWindowSurface(window));
    CHECK_INT(num_drawn, 1);
}

static void check_no_window_surface(SDL_Window *window)
{
    SDL_ClearError();
    CHECK(SDL_GetWindowSurface(window) == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "Not enough memory in sprite area") != NULL);
}

/* The memory of a sprite that the system can't create is freed once, whatever the application does next. */
static void test_sprite_errors(void)
{
    SDL_Window *window;
    int i;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(real_malloc, real_calloc, real_realloc, checked_free));

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "riscos", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    /* Try again after an error */
    window = SDL_CreateWindow("test", 320, 200, 0);
    REQUIRE(window != NULL);
    sprite_fails = true;
    check_no_window_surface(window);
    check_no_window_surface(window);
    sprite_fails = false;
    check_window_surface(window, 320, 200);

    /* The window had a surface before the error */
    CHECK(SDL_SetWindowSize(window, 400, 300));
    check_window_surface(window, 400, 300);
    CHECK(SDL_SetWindowSize(window, 500, 400));
    sprite_fails = true;
    check_no_window_surface(window);
    SDL_DestroyWindow(window);

    /* The window never had a surface */
    window = SDL_CreateWindow("test", 320, 200, 0);
    REQUIRE(window != NULL);
    check_no_window_surface(window);
    SDL_DestroyWindow(window);
    SDL_Quit();

    CHECK_INT(num_failed_areas, 4);
    for (i = 0; i < num_failed_areas; ++i) {
        CHECK_INT(failed_area_frees[i], 1);
        real_free(failed_areas[i]);
    }
}

static const RegressionCase cases[] = {
    { "sprite_errors", test_sprite_errors },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
