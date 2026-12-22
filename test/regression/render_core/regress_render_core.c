/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests SDL_render.c with a software renderer on the dummy video driver. Some functions of the
 * renderer or video driver are replaced to get results that they don't have on their own.
 */
#include "SDL_internal.h"
#include "render/SDL_sysrender.h"
#include "video/SDL_sysvideo.h"

#include "regression.h"

#define OUTPUT_SIZE 32

static SDL_Renderer *CreateRenderer(void)
{
    SDL_Window *window;
    SDL_Renderer *renderer;

    if (!SDL_Init(SDL_INIT_VIDEO) || SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") != 0) {
        SKIP("the dummy video driver is not available");
    }
    window = SDL_CreateWindow("regress_render_core", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
    if (!renderer) {
        SKIP("the software renderer is not available");
    }
    return renderer;
}

static void DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_Window *window = SDL_GetRenderWindow(renderer);

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static bool window_surface_supports_vsync;
static int window_surface_vsync;

static bool FakeSetWindowFramebufferVSync(SDL_VideoDevice *_this, SDL_Window *window, int vsync)
{
    if (!window_surface_supports_vsync) {
        return SDL_Unsupported();
    }
    window_surface_vsync = vsync;
    return true;
}

static void CheckVSync(SDL_Renderer *renderer, int vsync, bool simulated)
{
    int actual = -1;

    REQUIRE(SDL_SetRenderVSync(renderer, vsync));
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, vsync);
    CHECK_INT(SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_VSYNC_NUMBER, -1), vsync);
    CHECK(renderer->simulate_vsync == simulated);
}

/* The renderer didn't remember the vsync that it had set for the window surface */
static void vsync_of_window_surface(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Surface *surface;
    SDL_Window *window, *other_window;
    int actual = -1;

    SDL_GetVideoDevice()->SetWindowFramebufferVSync = FakeSetWindowFramebufferVSync;

    /* Without support in the video driver, vsync is simulated */
    window_surface_supports_vsync = false;
    CheckVSync(renderer, 1, true);
    CheckVSync(renderer, 0, false);
    CHECK(!SDL_SetRenderVSync(renderer, 2));
    CheckVSync(renderer, 1, true);

    window_surface_supports_vsync = true;
    CheckVSync(renderer, 1, false);
    CHECK_INT(window_surface_vsync, 1);
    CheckVSync(renderer, 2, false);
    CHECK_INT(window_surface_vsync, 2);
    CheckVSync(renderer, 0, false);
    CHECK_INT(window_surface_vsync, 0);
    CheckVSync(renderer, SDL_RENDERER_VSYNC_ADAPTIVE, false);
    CHECK_INT(window_surface_vsync, SDL_RENDERER_VSYNC_ADAPTIVE);

    /* Another window gets the same vsync */
    CheckVSync(renderer, 1, false);
    window_surface_vsync = 0;
    window = SDL_GetRenderWindow(renderer);
    other_window = SDL_CreateWindow("regress_render_core", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    REQUIRE(other_window != NULL);
    REQUIRE(SDL_SetSoftwareRendererWindow(renderer, other_window));
    CHECK_INT(window_surface_vsync, 1);
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, 1);
    SDL_DestroyWindow(window);

    DestroyRenderer(renderer);

    /* A surface has no vsync, so it can only be turned off */
    surface = SDL_CreateSurface(OUTPUT_SIZE, OUTPUT_SIZE, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    REQUIRE(renderer != NULL);
    CheckVSync(renderer, 0, false);
    CHECK(!SDL_SetRenderVSync(renderer, 1));
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, 0);
    DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "vsync_of_window_surface", vsync_of_window_surface },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
