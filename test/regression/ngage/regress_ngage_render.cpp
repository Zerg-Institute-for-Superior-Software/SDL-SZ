/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The N-Gage renderer. SDL_render.c is built again, with this renderer in its list. */

extern "C" {
#include "SDL_internal.h"
}

#include "../../../src/render/ngage/SDL_render_ngage_c.hpp"

#include "../regression.h"

#define WHITE 0x0FFF

CRenderer *gRenderer;

static SDL_Renderer *renderer;

/* What the screen or the render target should look like */
static Uint16 expected[NGAGE_SCREEN_HEIGHT][NGAGE_SCREEN_WIDTH];

static void create_renderer(void)
{
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    gRenderer = CRenderer::NewL();
    window = SDL_CreateWindow("", NGAGE_SCREEN_WIDTH, NGAGE_SCREEN_HEIGHT, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, "N-Gage");
    REQUIRE(renderer != NULL);
}

/* Clears everything to black and draws with white from then on */
static void clear(void)
{
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE));
    SDL_zeroa(expected);
}

static void expect_rect(int x, int y, int w, int h, Uint16 color)
{
    int i, j;

    for (j = y; j < y + h; ++j) {
        for (i = x; i < x + w; ++i) {
            expected[j][i] = color;
        }
    }
}

static void check_pixels(void)
{
    const TSize size = gRenderer->GetCurrentBitmap()->SizeInPixels();
    int wrong = 0;
    int x, y;

    CHECK(SDL_FlushRenderer(renderer));
    for (y = 0; y < size.iHeight; ++y) {
        for (x = 0; x < size.iWidth; ++x) {
            const Uint16 pixel = *gRenderer->GetCurrentBitmap()->FakePixel(x, y);
            if (pixel != expected[y][x] && wrong++ == 0) {
                printf("pixel %d,%d is 0x%04x, expected 0x%04x\n", x, y, pixel, expected[y][x]);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

static void fill_rects_in_viewport(void)
{
    static const SDL_Rect viewports[] = {
        { 0, 0, NGAGE_SCREEN_WIDTH, NGAGE_SCREEN_HEIGHT },
        { 20, 30, 120, 120 },
        { 20, 0, 120, 120 },
        { 0, 30, 120, 120 },
    };
    static const SDL_FRect rects[] = {
        { 5.0f, 5.0f, 10.0f, 20.0f },
        { 30.0f, 0.0f, 5.0f, 5.0f },
        { 0.0f, 40.0f, 60.0f, 1.0f },
        { 70.0f, 50.0f, 10.0f, 10.0f },
    };
    int i, j, count;

    create_renderer();
    for (i = 0; i < (int)SDL_arraysize(viewports); ++i) {
        for (count = 1; count <= (int)SDL_arraysize(rects); ++count) {
            printf("viewport at %d,%d, %d rectangles\n", viewports[i].x, viewports[i].y, count);
            clear();
            CHECK(SDL_SetRenderViewport(renderer, &viewports[i]));
            CHECK(SDL_RenderFillRects(renderer, rects, count));
            for (j = 0; j < count; ++j) {
                expect_rect(viewports[i].x + (int)rects[j].x, viewports[i].y + (int)rects[j].y, (int)rects[j].w, (int)rects[j].h, WHITE);
            }
            check_pixels();
        }
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "fill_rects_in_viewport", fill_rects_in_viewport },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
