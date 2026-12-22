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
#define N3DS_bootstrap        DUMMY_bootstrap

#include "../../../src/video/n3ds/SDL_n3dsvideo.c"
#include "../../../src/video/n3ds/SDL_n3dsframebuffer.c"

#include "../regression.h"

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

FakeScreen fake_screens[2];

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
static void check_drawing(SDL_Window *window, SDL_Surface *surface, gfxScreen_t screen)
{
    static int color = 0x10;
    int size, i, wrong = 0;

    REQUIRE(surface != NULL);
    CHECK_INT(surface->w, (screen == GFX_TOP) ? 400 : 320);
    CHECK_INT(surface->h, 240);

    size = surface->pitch * surface->h;
    CHECK_INT(size, surface->w * surface->h * fake_bytes_per_pixel(fake_screens[screen].format));

    ++color;
    memset(surface->pixels, color, size);
    memset(fake_screens[screen].pixels, 0, sizeof(fake_screens[screen].pixels));
    CHECK(SDL_UpdateWindowSurface(window));
    for (i = 0; i < (int)sizeof(fake_screens[screen].pixels); ++i) {
        wrong += (fake_screens[screen].pixels[i] != ((i < size) ? color : 0));
    }
    CHECK_INT(wrong, 0);
}

/* All modes of a screen have the same size */
static void format_change(void)
{
    SDL_DisplayID *displays;
    SDL_Window *windows[2];
    int count = 0;
    int i, j;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "n3ds", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    displays = SDL_GetDisplays(&count);
    REQUIRE(displays != NULL);
    REQUIRE(count == 2);
    for (i = 0; i < 2; ++i) {
        windows[i] = create_window(displays[i]);
    }

    for (i = 0; i < 2; ++i) {
        SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(displays[i], &count);
        SDL_Surface *other_surface = SDL_GetWindowSurface(windows[!i]);

        REQUIRE(modes != NULL);
        CHECK_INT(count, 5);
        for (j = 0; j < count; ++j) {
            printf("%s, %s\n", SDL_GetDisplayName(displays[i]), SDL_GetPixelFormatName(modes[j]->format));
            CHECK(SDL_SetWindowFullscreenMode(windows[i], modes[j]));
            CHECK_INT(SDL_GetWindowPixelFormat(windows[i]), modes[j]->format);
            check_drawing(windows[i], SDL_GetWindowSurface(windows[i]), (gfxScreen_t)i);

            /* The app can go on with this surface, nothing changed for it */
            check_drawing(windows[!i], other_surface, (gfxScreen_t)!i);
        }
        SDL_free(modes);
    }
    SDL_free(displays);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "format_change", format_change },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
