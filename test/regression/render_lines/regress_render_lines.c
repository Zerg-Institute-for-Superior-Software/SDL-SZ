/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Diagonal lines with a render scale are drawn as one rectangle per point. The software
 * renderer drops rectangles that are smaller than a pixel and the other renderers need a
 * GPU, so these tests look at the rectangles that the backend is told to draw.
 */
#include "SDL_internal.h"
#include "render/SDL_sysrender.h"

#include "regression.h"

#define OUTPUT_W 100
#define OUTPUT_H 80

static bool (*RealQueueFillRects)(SDL_Renderer *renderer, SDL_RenderCommand *cmd, const SDL_FRect *rects, int count);
static int num_rects;
static SDL_FRect first_rect;
static SDL_FRect last_rect;

static bool RecordFillRects(SDL_Renderer *renderer, SDL_RenderCommand *cmd, const SDL_FRect *rects, int count)
{
    if (count > 0) {
        if (num_rects == 0) {
            first_rect = rects[0];
        }
        last_rect = rects[count - 1];
        num_rects += count;
    }
    return RealQueueFillRects(renderer, cmd, rects, count);
}

static SDL_Renderer *CreateRecordingRenderer(SDL_Surface **surface)
{
    SDL_Renderer *renderer;

    *surface = SDL_CreateSurface(OUTPUT_W, OUTPUT_H, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(*surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(*surface);
    if (!renderer) {
        SKIP("SDL was built without the software renderer");
    }
    RealQueueFillRects = renderer->QueueFillRects;
    REQUIRE(RealQueueFillRects != NULL);
    renderer->QueueFillRects = RecordFillRects;
    return renderer;
}

/* Checks the rectangle of a point, which has the size of the scale */
static void CheckPoint(const SDL_FRect *rect, int x, int y, float scale_x, float scale_y)
{
    CHECK_INT(SDL_lroundf(rect->x / scale_x), x);
    CHECK_INT(SDL_lroundf(rect->y / scale_y), y);
    CHECK(rect->w == scale_x);
    CHECK(rect->h == scale_y);
}

static const SDL_FPoint scales[] = {
    { 2.0f, 2.0f }, { 0.5f, 0.5f }, { 0.25f, 0.25f }, { 0.125f, 0.125f }, { 0.01f, 0.01f }, { 0.5f, 2.0f }, { 2.0f, 0.5f }
};

/* A line that is completely visible is drawn from its first to its last point */
static void scaled_diagonal_lines(void)
{
    SDL_Surface *surface;
    SDL_Renderer *renderer = CreateRecordingRenderer(&surface);
    int i, j;

    for (i = 0; i < SDL_arraysize(scales); ++i) {
        /* The last point that is visible with this scale */
        const int right = (int)SDL_lroundf(OUTPUT_W / scales[i].x) - 1;
        const int bottom = (int)SDL_lroundf(OUTPUT_H / scales[i].y) - 1;
        const SDL_Point lines[][2] = {
            { { 0, 0 }, { right, bottom } },
            { { right, bottom }, { 0, 0 } },
            { { 0, bottom }, { right, 0 } },
            { { right * 3 / 4, bottom * 2 / 3 }, { right, bottom } } /* only in the last quarter */
        };

        CHECK(SDL_SetRenderScale(renderer, scales[i].x, scales[i].y));
        for (j = 0; j < SDL_arraysize(lines); ++j) {
            const SDL_Point *a = &lines[j][0];
            const SDL_Point *b = &lines[j][1];
            const int before = regression_failures;

            num_rects = 0;
            CHECK(SDL_RenderLine(renderer, (float)a->x, (float)a->y, (float)b->x, (float)b->y));
            CHECK_INT(num_rects, SDL_max(SDL_abs(b->x - a->x), SDL_abs(b->y - a->y)) + 1);
            if (num_rects > 0) {
                CheckPoint(&first_rect, a->x, a->y, scales[i].x, scales[i].y);
                CheckPoint(&last_rect, b->x, b->y, scales[i].x, scales[i].y);
            }
            if (regression_failures != before) {
                printf("    for %d,%d to %d,%d with scale %g,%g: %s\n", a->x, a->y, b->x, b->y, scales[i].x, scales[i].y, SDL_GetError());
            }
        }
        CHECK(SDL_FlushRenderer(renderer));
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

/* A line that goes far beyond the output is cut there, so that it doesn't need millions of points */
static void long_diagonal_lines(void)
{
    SDL_Surface *surface;
    SDL_Renderer *renderer = CreateRecordingRenderer(&surface);
    int i;

    for (i = 0; i < SDL_arraysize(scales); ++i) {
        const int visible = (int)SDL_lroundf(SDL_min(OUTPUT_W / scales[i].x, OUTPUT_H / scales[i].y));
        const int limit = (int)SDL_lroundf(SDL_max(OUTPUT_W / SDL_min(scales[i].x, 1.0f), OUTPUT_H / SDL_min(scales[i].y, 1.0f)));
        const int before = regression_failures;

        CHECK(SDL_SetRenderScale(renderer, scales[i].x, scales[i].y));
        num_rects = 0;
        CHECK(SDL_RenderLine(renderer, -1000000.0f, -1000000.0f, 1000000.0f, 1000000.0f));
        CHECK(num_rects >= visible);
        CHECK(num_rects <= limit);
        if (num_rects > 0) {
            CheckPoint(&first_rect, 0, 0, scales[i].x, scales[i].y);
        }
        if (regression_failures != before) {
            printf("    with scale %g,%g: %d points, visible %d, limit %d: %s\n", scales[i].x, scales[i].y, num_rects, visible, limit, SDL_GetError());
        }
        CHECK(SDL_FlushRenderer(renderer));
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

static const RegressionCase cases[] = {
    { "scaled_diagonal_lines", scaled_diagonal_lines },
    { "long_diagonal_lines", long_diagonal_lines },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
