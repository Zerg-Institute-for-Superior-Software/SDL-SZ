/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The video driver of the 3DS, with fake screens. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define SDL_VIDEO_DRIVER_N3DS 1
#define FAKE_LIBCTRU_VIDEO    1
#define N3DS_bootstrap        DUMMY_bootstrap

static bool fail_driver_malloc;

static void *DriverMalloc(size_t size)
{
    return fail_driver_malloc ? NULL : SDL_malloc(size);
}

#pragma push_macro("SDL_malloc")
#undef SDL_malloc
#define SDL_malloc DriverMalloc
#include "../../../src/video/n3ds/SDL_n3dsvideo.c"
#pragma pop_macro("SDL_malloc")
#include "../../../src/video/n3ds/SDL_n3dsframebuffer.c"

#include "../regression.h"
#include "../../testautomation_memory.h"

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

FakeScreen fake_screens[2];
bool fake_is_3d = false;
int fake_flush_count = 0;
u32 fake_last_flush_size = 0;
int fake_swap_count = 0;
gfxScreen_t fake_last_swap_screen = GFX_TOP;
bool fake_last_swap_stereo = false;

void N3DS_SwkbInit(void)
{
}

void N3DS_SwkbQuit(void)
{
}

bool N3DS_HasScreenKeyboardSupport(SDL_VideoDevice *_this)
{
    return false;
}

bool N3DS_StartTextInput(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    return true;
}

bool N3DS_StopTextInput(SDL_VideoDevice *_this, SDL_Window *window)
{
    return true;
}

void N3DS_InitTouch(void)
{
}

void N3DS_QuitTouch(void)
{
}

void N3DS_PumpEvents(SDL_VideoDevice *_this)
{
}

static SDL_Window *create_window(SDL_DisplayID display)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Window *window;

    CHECK(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_UNDEFINED_DISPLAY(display)));
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_UNDEFINED_DISPLAY(display)));
    window = SDL_CreateWindowWithProperties(props);
    REQUIRE(window != NULL);
    CHECK_INT(SDL_GetDisplayForWindow(window), display);
    SDL_DestroyProperties(props);
    return window;
}

/* Fills the window with a color and checks that all of it can be seen on the screen */
static void check_drawing_side(SDL_Window *window, SDL_Surface *surface, gfxScreen_t screen, gfx3dSide_t side)
{
    static int color = 0x10;
    u8 *target_pixels = (screen == GFX_TOP && side == GFX_RIGHT) ? fake_screens[GFX_TOP].right_pixels : fake_screens[screen].pixels;
    int size, i, wrong = 0;

    REQUIRE(surface != NULL);
    CHECK_INT(surface->w, (screen == GFX_TOP) ? 400 : 320);
    CHECK_INT(surface->h, 240);

    size = surface->pitch * surface->h;
    CHECK_INT(size, surface->w * surface->h * fake_bytes_per_pixel(fake_screens[screen].format));

    ++color;
    memset(surface->pixels, color, size);
    memset(target_pixels, 0, sizeof(fake_screens[screen].pixels));
    CHECK(SDL_UpdateWindowSurface(window));
    for (i = 0; i < (int)sizeof(fake_screens[screen].pixels); ++i) {
        wrong += (target_pixels[i] != ((i < size) ? color : 0));
    }
    CHECK_INT(wrong, 0);
}

static void check_drawing(SDL_Window *window, SDL_Surface *surface, gfxScreen_t screen)
{
    check_drawing_side(window, surface, screen, GFX_LEFT);
}

/* All modes of a screen have the same size */
static void format_change(void)
{
    SDL_DisplayID *displays;
    SDL_Window *windows[2];
    int count = 0;
    int i, j;

    fake_is_3d = false;
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "n3ds", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    displays = SDL_GetDisplays(&count);
    REQUIRE(displays != NULL);
    REQUIRE(count == 3);
    windows[0] = create_window(displays[0]); /* top left */
    windows[1] = create_window(displays[2]); /* bottom */

    for (i = 0; i < 2; ++i) {
        SDL_DisplayID disp = (i == 0) ? displays[0] : displays[2];
        SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(disp, &count);
        SDL_Surface *other_surface = SDL_GetWindowSurface(windows[!i]);

        REQUIRE(modes != NULL);
        CHECK_INT(count, 5);
        for (j = 0; j < count; ++j) {
            printf("%s, %s\n", SDL_GetDisplayName(disp), SDL_GetPixelFormatName(modes[j]->format));
            CHECK(SDL_SetWindowFullscreenMode(windows[i], modes[j]));
            CHECK_INT(SDL_GetWindowPixelFormat(windows[i]), modes[j]->format);
            fake_last_flush_size = 0;
            check_drawing(windows[i], SDL_GetWindowSurface(windows[i]), (gfxScreen_t)i);
            CHECK_INT((int)fake_last_flush_size, ((i == 0) ? 400 : 320) * 240 * fake_bytes_per_pixel(fake_screens[i].format));

            /* The app can go on with this surface, nothing changed for it */
            check_drawing(windows[!i], other_surface, (gfxScreen_t)!i);
        }
        SDL_free(modes);
    }
    SDL_free(displays);
    SDL_Quit();
}

/* Verify stereoscopic 3D display discovery, bounds, synchronized dual-eye swaps, and teardown */
static void stereo_3d(void)
{
    SDL_DisplayID *displays;
    SDL_Window *top_left, *top_right, *bottom;
    SDL_Rect bounds;
    int count = 0;

    fake_is_3d = false;
    fake_flush_count = 0;
    fake_swap_count = 0;
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "n3ds", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    displays = SDL_GetDisplays(&count);
    REQUIRE(displays != NULL);
    REQUIRE(count == 3);

    CHECK(SDL_strcmp(SDL_GetDisplayName(displays[0]), "N3DS top screen") == 0);
    CHECK(SDL_strcmp(SDL_GetDisplayName(displays[1]), "N3DS right screen") == 0);
    CHECK(SDL_strcmp(SDL_GetDisplayName(displays[2]), "N3DS bottom screen") == 0);

    CHECK(SDL_GetDisplayBounds(displays[0], &bounds));
    CHECK_INT(bounds.x, 0);
    CHECK_INT(bounds.y, 0);
    CHECK_INT(bounds.w, 400);
    CHECK_INT(bounds.h, 240);

    CHECK(SDL_GetDisplayBounds(displays[1], &bounds));
    CHECK_INT(bounds.x, 0);
    CHECK_INT(bounds.y, 480);
    CHECK_INT(bounds.w, 400);
    CHECK_INT(bounds.h, 240);

    CHECK(SDL_GetDisplayBounds(displays[2], &bounds));
    CHECK_INT(bounds.x, 0);
    CHECK_INT(bounds.y, 240);
    CHECK_INT(bounds.w, 320);
    CHECK_INT(bounds.h, 240);

    top_left = create_window(displays[0]);
    top_right = create_window(displays[1]);
    bottom = create_window(displays[2]);

    /* 2D mode: left eye swaps with stereo=false, right eye flushes without swapping GFX_TOP */
    fake_swap_count = 0;
    check_drawing_side(top_left, SDL_GetWindowSurface(top_left), GFX_TOP, GFX_LEFT);
    CHECK_INT(fake_swap_count, 1);
    CHECK_INT(fake_last_swap_screen, GFX_TOP);
    CHECK(!fake_last_swap_stereo);

    fake_swap_count = 0;
    check_drawing_side(top_right, SDL_GetWindowSurface(top_right), GFX_TOP, GFX_RIGHT);
    CHECK_INT(fake_swap_count, 0);

    /* Enable 3D stereoscopy: must wait for BOTH top eyes before swapping GFX_TOP with stereo=true */
    gfxSet3D(true);
    fake_flush_count = 0;
    fake_swap_count = 0;

    check_drawing_side(top_left, SDL_GetWindowSurface(top_left), GFX_TOP, GFX_LEFT);
    CHECK_INT(fake_swap_count, 0);

    /* Bottom screen still swaps immediately with stereo=false even while 3D is active */
    check_drawing_side(bottom, SDL_GetWindowSurface(bottom), GFX_BOTTOM, GFX_LEFT);
    CHECK_INT(fake_swap_count, 1);
    CHECK_INT(fake_last_swap_screen, GFX_BOTTOM);
    CHECK(!fake_last_swap_stereo);

    /* Updating right eye completes the stereo pair -> flushes both eyes and performs 1 stereo swap */
    fake_flush_count = 0;
    fake_swap_count = 0;
    check_drawing_side(top_right, SDL_GetWindowSurface(top_right), GFX_TOP, GFX_RIGHT);
    CHECK_INT(fake_flush_count, 2);
    CHECK_INT(fake_swap_count, 1);
    CHECK_INT(fake_last_swap_screen, GFX_TOP);
    CHECK(fake_last_swap_stereo);

    /* Destroying a ready top-left window clears its stale ready flag */
    fake_swap_count = 0;
    check_drawing_side(top_left, SDL_GetWindowSurface(top_left), GFX_TOP, GFX_LEFT);
    CHECK_INT(fake_swap_count, 0);
    SDL_DestroyWindow(top_left);
    check_drawing_side(top_right, SDL_GetWindowSurface(top_right), GFX_TOP, GFX_RIGHT);
    CHECK_INT(fake_swap_count, 0);

    fake_is_3d = false;
    SDL_free(displays);
    SDL_Quit();
}

/* Lets each of the allocations of SDL_GetWindowSurface() fail, one after the other */
static void surface_without_memory(void)
{
    SDL_Window *window;
    SDL_Surface *surface;
    bool failed = true;
    int i;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "n3ds", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = create_window(SDL_GetPrimaryDisplay());

    for (i = 0; failed && i < 100; ++i) {
        FailAllocation(i);
        surface = SDL_GetWindowSurface(window);
        failed = RestoreAllocations();
        if (surface) {
            /* The pixels belong to this one */
            const SDL_Surface *owner = (SDL_Surface *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), N3DS_SURFACE, NULL);

            printf("surface with allocation %d %s\n", i, failed ? "failing" : "working");
            REQUIRE(owner != NULL);
            CHECK(owner->pixels == surface->pixels);
            check_drawing(window, surface, GFX_TOP);
        } else {
            CHECK(failed);
        }
        CHECK(SDL_DestroyWindowSurface(window));
    }
    CHECK(!failed);
    SDL_Quit();
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    SDL_AddAtomicInt(&allocations, memory ? 1 : 0);
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = real_calloc(count, size);
    SDL_AddAtomicInt(&allocations, memory ? 1 : 0);
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = real_realloc(memory, size);
    SDL_AddAtomicInt(&allocations, (result && !memory) ? 1 : 0);
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    SDL_AddAtomicInt(&allocations, memory ? -1 : 0);
    real_free(memory);
}

/* The driver doesn't have enough memory for the screens */
static void failed_init(void)
{
    int i, before = 0;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    for (i = 0; i < 6; ++i) {
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "n3ds", SDL_HINT_OVERRIDE);
        fail_driver_malloc = true;
        {
            const bool inited = SDL_Init(SDL_INIT_VIDEO);
            (void)inited;
        }
        CHECK(SDL_GetPrimaryDisplay() == 0);
        fail_driver_malloc = false;
        SDL_Quit();
        if (i == 2) {
            before = SDL_GetAtomicInt(&allocations);
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&allocations), before);
}

static const RegressionCase cases[] = {
    { "format_change", format_change },
    { "stereo_3d", stereo_3d },
    { "surface_without_memory", surface_without_memory },
    { "failed_init", failed_init },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
