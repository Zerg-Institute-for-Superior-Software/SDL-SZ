/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vita renderer, which draws with the software version of GXM in fakegxm.c. The window is one of the dummy driver. */

#include "SDL_internal.h"

#include "fakegxm.h"

#include "../regression.h"

#define SCREEN_W 960
#define SCREEN_H 544

static SDL_Renderer *create_renderer(void)
{
    SDL_Window *window;
    SDL_Renderer *renderer;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("", SCREEN_W, SCREEN_H, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, "VITA gxm");
    if (!renderer && gxm_no_low_memory) {
        SKIP("there is no memory below 4 GB");
    }
    REQUIRE(renderer != NULL);
    return renderer;
}

static void quit(void)
{
    SDL_Quit();
    CHECK_INT(gxm_faults, 0);
}

/* Expects a color in a rectangle of what was drawn last, and another one around it */
static void check_rect(int x, int y, int w, int h, SDL_Color inside, SDL_Color outside)
{
    int num_wrong = 0;
    SDL_Point position;
    Uint8 pixel[4];

    REQUIRE(gxm_get_pixel(0, 0, pixel));
    for (position.y = 0; gxm_get_pixel(0, position.y, pixel); ++position.y) {
        for (position.x = 0; gxm_get_pixel(position.x, position.y, pixel); ++position.x) {
            const SDL_Rect rect = { x, y, w, h };
            const SDL_Color expected = SDL_PointInRect(&position, &rect) ? inside : outside;

            if (pixel[0] != expected.r || pixel[1] != expected.g || pixel[2] != expected.b || pixel[3] != expected.a) {
                if (num_wrong++ == 0) {
                    printf("The pixel at %d,%d is %d,%d,%d,%d, expected %d,%d,%d,%d\n", position.x, position.y,
                           pixel[0], pixel[1], pixel[2], pixel[3], expected.r, expected.g, expected.b, expected.a);
                }
            }
        }
    }
    CHECK_INT(num_wrong, 0);
}

/* fakegxm.c shows Y as red, U as green and V as blue */
static void update_nv12(SDL_Texture *texture, const SDL_Rect *rect, Uint8 y, Uint8 u, Uint8 v, bool one_block)
{
    const int pitch = rect->w + 6;
    const int uv_h = rect->h / 2;
    Uint8 *pixels = (Uint8 *)SDL_malloc(pitch * (rect->h + uv_h));
    Uint8 *uv_pixels = pixels + pitch * rect->h;
    int i;

    REQUIRE(pixels != NULL);
    SDL_memset(pixels, y, pitch * rect->h);
    for (i = 0; i < pitch * uv_h; i += 2) {
        uv_pixels[i] = u;
        uv_pixels[i + 1] = v;
    }
    if (one_block) {
        CHECK(SDL_UpdateTexture(texture, rect, pixels, pitch));
    } else {
        CHECK(SDL_UpdateNVTexture(texture, rect, pixels, pitch, uv_pixels, pitch));
    }
    SDL_free(pixels);
}

static void nv12_partial_update(void)
{
    static const SDL_Rect all = { 0, 0, SCREEN_W, SCREEN_H };
    static const SDL_Rect rects[] = { { 0, 0, 20, 10 }, { 16, 0, 20, 10 }, { 0, 8, 20, 10 }, { 200, 100, 32, 16 } };
    static const SDL_Color old_color = { 10, 20, 30, 255 };
    static const SDL_Color new_color = { 110, 120, 130, 255 };
    SDL_Renderer *renderer = create_renderer();
    int i;

    for (i = 0; i < (int)SDL_arraysize(rects) * 2; ++i) {
        const SDL_Rect *rect = &rects[i / 2];
        const bool one_block = (i % 2) != 0;
        SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_NV12, SDL_TEXTUREACCESS_STATIC, SCREEN_W, SCREEN_H);

        printf("%s with %d,%d %dx%d\n", one_block ? "SDL_UpdateTexture()" : "SDL_UpdateNVTexture()", rect->x, rect->y, rect->w, rect->h);
        REQUIRE(texture != NULL);
        CHECK(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
        update_nv12(texture, &all, old_color.r, old_color.g, old_color.b, one_block);
        update_nv12(texture, rect, new_color.r, new_color.g, new_color.b, one_block);
        CHECK(SDL_RenderTexture(renderer, texture, NULL, NULL));
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(rect->x, rect->y, rect->w, rect->h, new_color, old_color);
        SDL_DestroyTexture(texture);
    }
    quit();
}

static const RegressionCase cases[] = {
    { "nv12_partial_update", nv12_partial_update },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
