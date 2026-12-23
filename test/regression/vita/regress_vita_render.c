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

#include "../../../src/video/SDL_surface_c.h"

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

/* The formulas in SDL_blendmode.h */
static float blend_color(SDL_BlendMode mode, float src, float dst, float src_alpha)
{
    switch (mode) {
    case SDL_BLENDMODE_BLEND:
        return src * src_alpha + dst * (1.0f - src_alpha);
    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
        return src + dst * (1.0f - src_alpha);
    case SDL_BLENDMODE_ADD:
        return src * src_alpha + dst;
    case SDL_BLENDMODE_ADD_PREMULTIPLIED:
        return src + dst;
    case SDL_BLENDMODE_MOD:
        return src * dst;
    case SDL_BLENDMODE_MUL:
        return src * dst + dst * (1.0f - src_alpha);
    default:
        return src;
    }
}

static float blend_alpha(SDL_BlendMode mode, float src_alpha, float dst_alpha)
{
    switch (mode) {
    case SDL_BLENDMODE_NONE:
        return src_alpha;
    case SDL_BLENDMODE_BLEND:
    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
        return src_alpha + dst_alpha * (1.0f - src_alpha);
    default:
        return dst_alpha;
    }
}

static void check_pixel(int x, int y, const float expected[4])
{
    Uint8 pixel[4];
    int i;

    REQUIRE(gxm_get_pixel(x, y, pixel));
    for (i = 0; i < 4; ++i) {
        if (SDL_fabsf(pixel[i] - SDL_min(expected[i], 1.0f) * 255.0f) > 1.0f) {
            printf("The pixel at %d,%d is %d,%d,%d,%d, expected %.0f,%.0f,%.0f,%.0f\n", x, y, pixel[0], pixel[1], pixel[2], pixel[3],
                   expected[0] * 255.0f, expected[1] * 255.0f, expected[2] * 255.0f, expected[3] * 255.0f);
            CHECK(!"wrong color");
            return;
        }
    }
}

static void blend_modes(void)
{
    static const struct
    {
        const char *name;
        SDL_BlendMode mode;
    } modes[] = {
        { "NONE", SDL_BLENDMODE_NONE },
        { "BLEND", SDL_BLENDMODE_BLEND },
        { "BLEND_PREMULTIPLIED", SDL_BLENDMODE_BLEND_PREMULTIPLIED },
        { "ADD", SDL_BLENDMODE_ADD },
        { "ADD_PREMULTIPLIED", SDL_BLENDMODE_ADD_PREMULTIPLIED },
        { "MOD", SDL_BLENDMODE_MOD },
        { "MUL", SDL_BLENDMODE_MUL }
    };
    static const Uint8 src[4] = { 100, 40, 20, 128 };
    static const Uint8 dst[4] = { 50, 200, 120, 90 };
    static const SDL_FRect fill_rect = { 10.0f, 10.0f, 10.0f, 10.0f };
    static const SDL_FRect copy_rect = { 30.0f, 10.0f, 10.0f, 10.0f };
    SDL_Renderer *renderer = create_renderer();
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 1, 1);
    int i, j;

    REQUIRE(texture != NULL);
    CHECK(SDL_UpdateTexture(texture, NULL, src, sizeof(src)));

    for (i = 0; i < (int)SDL_arraysize(modes); ++i) {
        const SDL_BlendMode mode = modes[i].mode;
        const float src_alpha = src[3] / 255.0f;
        float expected[4];

        printf("%s\n", modes[i].name);
        for (j = 0; j < 3; ++j) {
            expected[j] = blend_color(mode, src[j] / 255.0f, dst[j] / 255.0f, src_alpha);
        }
        expected[3] = blend_alpha(mode, src_alpha, dst[3] / 255.0f);

        CHECK(SDL_SetRenderDrawColor(renderer, dst[0], dst[1], dst[2], dst[3]));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderDrawBlendMode(renderer, mode));
        CHECK(SDL_SetRenderDrawColor(renderer, src[0], src[1], src[2], src[3]));
        CHECK(SDL_RenderFillRect(renderer, &fill_rect));
        CHECK(SDL_SetTextureBlendMode(texture, mode));
        CHECK(SDL_RenderTexture(renderer, texture, NULL, &copy_rect));
        CHECK(SDL_FlushRenderer(renderer));
        check_pixel(15, 15, expected);
        check_pixel(35, 15, expected);
    }
    quit();
}

/* There are more vertices than 16-bit indices, but not too many for the memory of a frame. Every pixel is drawn once. */
static void many_vertices(void)
{
    enum { NUM_POINTS = SCREEN_W * 84, NUM_LINE_POINTS = SCREEN_W * 42, RECTS_W = 500, NUM_RECTS = RECTS_W * 28 };
    static SDL_FPoint points[NUM_POINTS];
    static SDL_FRect rects[NUM_RECTS];
    static const SDL_Color white = { 255, 255, 255, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer;
    int i, mode;

    for (i = 0; i < NUM_POINTS; ++i) {
        const int x = i % SCREEN_W;
        const int y = i / SCREEN_W;

        points[i].x = ((y % 2) ? (SCREEN_W - 1 - x) : x) + 0.5f;
        points[i].y = y + 0.5f;
    }
    for (i = 0; i < NUM_RECTS; ++i) {
        rects[i].x = (float)(i % RECTS_W);
        rects[i].y = (float)(i / RECTS_W);
        rects[i].w = 1.0f;
        rects[i].h = 1.0f;
    }

    SDL_SetHint(SDL_HINT_RENDER_LINE_METHOD, "2"); /* those of the renderer */
    renderer = create_renderer();
    for (mode = 0; mode < 3; ++mode) {
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255));
        if (mode == 0) {
            printf("points\n");
            CHECK(SDL_RenderPoints(renderer, points, NUM_POINTS));
            CHECK(SDL_FlushRenderer(renderer));
            check_rect(0, 0, SCREEN_W, NUM_POINTS / SCREEN_W, white, black);
        } else if (mode == 1) {
            printf("lines\n");
            CHECK(SDL_RenderLines(renderer, points, NUM_LINE_POINTS));
            CHECK(SDL_FlushRenderer(renderer));
            check_rect(0, 0, SCREEN_W, NUM_LINE_POINTS / SCREEN_W, white, black);
        } else {
            printf("rectangles\n");
            CHECK(SDL_RenderFillRects(renderer, rects, NUM_RECTS));
            CHECK(SDL_FlushRenderer(renderer));
            check_rect(0, 0, RECTS_W, NUM_RECTS / RECTS_W, white, black);
        }
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

/* The vertices of a frame have 2 MB, and each one of a point or line has 24 bytes */
#define MAX_POINTS (2 * 1024 * 1024 / 24)

static void too_many_vertices(void)
{
    static SDL_FPoint points[MAX_POINTS + 1];
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    static const SDL_FRect rect = { 10.0f, 20.0f, 30.0f, 40.0f };
    SDL_Renderer *renderer;
    int i;

    for (i = 0; i < (int)SDL_arraysize(points); ++i) {
        points[i].x = points[i].y = 0.5f;
    }

    SDL_SetHint(SDL_HINT_RENDER_LINE_METHOD, "2"); /* those of the renderer */
    renderer = create_renderer();
    for (i = 0; i < 3; ++i) {
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255));
        SDL_ClearError();
        CHECK(!SDL_RenderPoints(renderer, points, (int)SDL_arraysize(points)));
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        CHECK(!SDL_RenderLines(renderer, points, (int)SDL_arraysize(points)));
        CHECK(*SDL_GetError() != '\0');
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255));
        CHECK(SDL_RenderFillRect(renderer, &rect));
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(10, 20, 30, 40, green, black);
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

/* The masks of the viewport and the clip rectangle are in the same memory, and have eight vertices each */
static void too_many_vertices_to_clip(void)
{
    static const int num_left[] = { 10, 14, 20 }; /* enough for one mask, for half of the other one, and for two */
    static const SDL_Rect viewport = { 100, 100, 20, 20 };
    static const SDL_Rect clip_rect = { 10, 20, 30, 40 };
    static const SDL_FRect rect = { 200.0f, 200.0f, 30.0f, 40.0f };
    static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
    static const float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
    static const float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    static SDL_FPoint points[MAX_POINTS];
    SDL_Renderer *renderer = create_renderer();
    int i;

    for (i = 0; i < (int)SDL_arraysize(num_left); ++i) {
        printf("%d vertices left\n", num_left[i]);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_RenderPoints(renderer, points, MAX_POINTS - 3 * 6 - num_left[i])); /* the rectangles have six each */

        CHECK(SDL_SetRenderViewport(renderer, &viewport));
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255));
        CHECK(SDL_RenderFillRect(renderer, NULL));

        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_SetRenderClipRect(renderer, &clip_rect));
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255));
        CHECK(SDL_RenderFillRect(renderer, NULL));

        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255));
        CHECK(SDL_RenderFillRect(renderer, &rect));
        CHECK(SDL_FlushRenderer(renderer));

        check_pixel(110, 110, red);
        check_pixel(95, 110, black);
        check_pixel(15, 25, num_left[i] == 20 ? green : black);
        check_pixel(5, 5, black);
        check_pixel(210, 210, blue);
        check_pixel(195, 210, black);
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

/* A picture that is different in every square of 16x16 pixels */
static void draw_squares(SDL_Renderer *renderer, Uint8 blue)
{
    int i;

    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, blue, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_ADD));
    for (i = 0; i < SCREEN_W / 16; ++i) {
        const SDL_FRect column = { i * 16.0f, 0.0f, 16.0f, SCREEN_H };

        CHECK(SDL_SetRenderDrawColor(renderer, (Uint8)(i * 4), 0, 0, 255));
        CHECK(SDL_RenderFillRect(renderer, &column));
    }
    for (i = 0; i < SCREEN_H / 16; ++i) {
        const SDL_FRect row = { 0.0f, i * 16.0f, SCREEN_W, 16.0f };

        CHECK(SDL_SetRenderDrawColor(renderer, 0, (Uint8)(i * 7), 0, 255));
        CHECK(SDL_RenderFillRect(renderer, &row));
    }
}

static void check_read_pixels(SDL_Renderer *renderer, const SDL_Rect *rect, Uint8 blue)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, rect);
    const int left = rect ? rect->x : 0;
    const int top = rect ? rect->y : 0;
    int num_wrong = 0;
    int x, y;

    REQUIRE(surface != NULL);
    CHECK_INT(surface->w, rect ? rect->w : SCREEN_W);
    CHECK_INT(surface->h, rect ? rect->h : SCREEN_H);
    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            const int expected_r = (left + x) / 16 * 4;
            const int expected_g = (top + y) / 16 * 7;
            Uint8 r, g, b, a;

            REQUIRE(SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a));
            if (r != expected_r || g != expected_g || b != blue || a != 255) {
                if (num_wrong++ == 0) {
                    printf("The pixel at %d,%d of the surface is %d,%d,%d,%d, expected %d,%d,%d,255\n", x, y, r, g, b, a, expected_r, expected_g, blue);
                }
            }
        }
    }
    CHECK_INT(num_wrong, 0);
    SDL_DestroySurface(surface);
}

static void read_pixels_of_rect(void)
{
    static const SDL_Rect rects[] = { { 0, 0, 100, 50 }, { 0, 500, 100, 44 }, { 33, 50, 200, 70 }, { 700, 1, 1, 1 } };
    SDL_Renderer *renderer = create_renderer();
    int i;

    /* All buffers have the same picture */
    for (i = 0; i < 4; ++i) {
        draw_squares(renderer, 99);
        CHECK(SDL_RenderPresent(renderer));
    }
    printf("everything\n");
    check_read_pixels(renderer, NULL, 99);
    for (i = 0; i < (int)SDL_arraysize(rects); ++i) {
        printf("%d,%d %dx%d\n", rects[i].x, rects[i].y, rects[i].w, rects[i].h);
        check_read_pixels(renderer, &rects[i], 99);
    }
    quit();
}

static void read_pixels_before_present(void)
{
    SDL_Renderer *renderer = create_renderer();
    int i;

    for (i = 0; i < 5; ++i) {
        const Uint8 blue = (Uint8)(50 + i * 40);

        printf("frame %d\n", i);
        draw_squares(renderer, blue);
        check_read_pixels(renderer, NULL, blue);
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

/* This is much more than the viewport */
static void fill_everything(SDL_Renderer *renderer, SDL_Color color)
{
    static const SDL_FRect rect = { -2000.0f, -2000.0f, 5000.0f, 5000.0f };

    CHECK(SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a));
    CHECK(SDL_RenderFillRect(renderer, &rect));
}

static void two_viewports(void)
{
    static const struct
    {
        SDL_Rect first;
        SDL_Rect second;
    } viewports[] = {
        { { 0, 0, 500, SCREEN_H }, { 500, 0, 460, SCREEN_H } }, /* side by side */
        { { 0, 0, SCREEN_W, 300 }, { 0, 300, SCREEN_W, 244 } }, /* one above the other */
        { { 500, 0, 460, SCREEN_H }, { 0, 0, 500, SCREEN_H } }
    };
    static const SDL_Color red = { 255, 0, 0, 255 };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Rect target_second = { 0, 0, 1000, 600 };
    static const SDL_Rect target_first = { 1000, 0, 200, 600 };
    SDL_Renderer *renderer = create_renderer();
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 1200, 600);
    int i;

    for (i = 0; i < (int)SDL_arraysize(viewports); ++i) {
        const SDL_Rect *second = &viewports[i].second;

        printf("%d,%d and then %d,%d\n", viewports[i].first.x, viewports[i].first.y, second->x, second->y);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderViewport(renderer, &viewports[i].first));
        fill_everything(renderer, red);
        CHECK(SDL_SetRenderViewport(renderer, second));
        fill_everything(renderer, green);
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(second->x, second->y, second->w, second->h, green, red);
        CHECK(SDL_RenderPresent(renderer));
    }

    printf("a target that is larger than the screen\n");
    REQUIRE(target != NULL);
    CHECK(SDL_SetRenderTarget(renderer, target));
    CHECK(SDL_SetRenderViewport(renderer, &target_first));
    fill_everything(renderer, red);
    CHECK(SDL_SetRenderViewport(renderer, &target_second));
    fill_everything(renderer, green);
    CHECK(SDL_FlushRenderer(renderer));
    check_rect(0, 0, 1000, 600, green, red);
    quit();
}

static void clip_rect_larger_than_viewport(void)
{
    static const SDL_Rect viewports[] = { { 0, 0, 80, 60 }, { 100, 50, 80, 60 } };
    static const struct
    {
        SDL_Rect clip_rect;
        SDL_Rect expected; /* relative to the viewport */
    } tests[] = {
        { { 10, 10, 20, 30 }, { 10, 10, 20, 30 } },
        { { 10, 10, 120, 30 }, { 10, 10, 70, 30 } },
        { { 10, 10, 20, 100 }, { 10, 10, 20, 50 } },
        { { -20, -10, 50, 40 }, { 0, 0, 30, 30 } },
        { { -20, -10, 500, 400 }, { 0, 0, 80, 60 } },
        { { 10, 10, 1 << 30, 1 << 30 }, { 10, 10, 70, 50 } },
        { { -50, 10, 20, 20 }, { 0, 0, 0, 0 } },
        { { 10, -50, 20, 20 }, { 0, 0, 0, 0 } },
        { { 90, 10, 20, 20 }, { 0, 0, 0, 0 } },
        { { 10, 70, 20, 20 }, { 0, 0, 0, 0 } }
    };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer = create_renderer();
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(viewports); ++i) {
        for (j = 0; j < (int)SDL_arraysize(tests); ++j) {
            const SDL_Rect *viewport = &viewports[i];
            const SDL_Rect *clip_rect = &tests[j].clip_rect;
            const SDL_Rect *expected = &tests[j].expected;

            printf("%d,%d %dx%d in the viewport at %d,%d\n", clip_rect->x, clip_rect->y, clip_rect->w, clip_rect->h, viewport->x, viewport->y);
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
            CHECK(SDL_RenderClear(renderer));
            CHECK(SDL_SetRenderViewport(renderer, viewport));
            CHECK(SDL_SetRenderClipRect(renderer, clip_rect));
            fill_everything(renderer, green);
            CHECK(SDL_SetRenderClipRect(renderer, NULL));
            CHECK(SDL_SetRenderViewport(renderer, NULL));
            CHECK(SDL_FlushRenderer(renderer));
            check_rect(viewport->x + expected->x, viewport->y + expected->y, expected->w, expected->h, green, black);
        }
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

static void no_clip_rect_in_viewport(void)
{
    static const SDL_Rect viewport = { 100, 50, 80, 60 };
    static const SDL_Rect clip_rect = { 10, 10, 20, 20 };
    static const SDL_Color red = { 255, 0, 0, 255 };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer = create_renderer();
    int i;

    for (i = 0; i < 2; ++i) {
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderViewport(renderer, &viewport));
        CHECK(SDL_SetRenderClipRect(renderer, &clip_rect));
        fill_everything(renderer, red);
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        fill_everything(renderer, green);
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(viewport.x, viewport.y, viewport.w, viewport.h, green, black);
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

static void empty_clip_rect(void)
{
    static const SDL_Rect viewports[] = { { 0, 0, SCREEN_W, SCREEN_H }, { 100, 50, 80, 60 } };
    static const SDL_Rect clip_rect = { 0, 0, 0, 0 };
    static const SDL_Color red = { 255, 0, 0, 255 };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer = create_renderer();
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(viewports); ++i) {
        const SDL_Rect *viewport = &viewports[i];

        printf("in the viewport at %d,%d\n", viewport->x, viewport->y);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderViewport(renderer, viewport));
        for (j = 0; j < 3; ++j) {
            CHECK(SDL_SetRenderClipRect(renderer, NULL));
            fill_everything(renderer, green);
            CHECK(SDL_SetRenderClipRect(renderer, &clip_rect));
            fill_everything(renderer, red);
        }
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(viewport->x, viewport->y, viewport->w, viewport->h, green, black);
        CHECK(SDL_RenderPresent(renderer));
    }
    quit();
}

static void clip_rect_in_two_targets(void)
{
    static const SDL_Rect clip_rect = { 10, 20, 30, 40 };
    static const SDL_Color colors[] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 255, 255, 0, 255 } };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer = create_renderer();
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, SCREEN_W, SCREEN_H);
    int i;

    REQUIRE(target != NULL);
    for (i = 0; i < 2; ++i) {
        CHECK(SDL_SetRenderTarget(renderer, i ? NULL : target));
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderClipRect(renderer, &clip_rect));
    }
    for (i = 0; i < (int)SDL_arraysize(colors); ++i) {
        printf("%s\n", (i % 2) ? "texture" : "window");
        CHECK(SDL_SetRenderTarget(renderer, (i % 2) ? target : NULL));
        fill_everything(renderer, colors[i]);
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(10, 20, 30, 40, colors[i], black);
    }
    quit();
}

/* The viewport of the window has the size of the texture */
static void same_viewport_in_two_targets(void)
{
    static const SDL_Rect viewport = { 0, 0, 100, 80 };
    static const SDL_Rect other_viewport = { 10, 20, 30, 40 };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color blue = { 0, 0, 255, 255 };
    static const SDL_Color black = { 0, 0, 0, 255 };
    SDL_Renderer *renderer = create_renderer();
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, viewport.w, viewport.h);
    int i;

    REQUIRE(target != NULL);
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_SetRenderViewport(renderer, &viewport));

    for (i = 0; i < 2; ++i) {
        printf("texture\n");
        CHECK(SDL_SetRenderTarget(renderer, target));
        CHECK(SDL_SetRenderViewport(renderer, &other_viewport));
        fill_everything(renderer, green);
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        fill_everything(renderer, blue);
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(0, 0, viewport.w, viewport.h, blue, blue);

        printf("window\n");
        CHECK(SDL_SetRenderTarget(renderer, NULL));
        fill_everything(renderer, green);
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(viewport.x, viewport.y, viewport.w, viewport.h, green, black);
    }
    quit();
}

static void clear_with_viewport(void)
{
    static const SDL_Rect viewport = { 100, 50, 80, 60 };
    static const SDL_Color green = { 0, 255, 0, 255 };
    static const SDL_Color blue = { 0, 0, 255, 255 };
    SDL_Renderer *renderer = create_renderer();
    int i;

    for (i = 0; i < 2; ++i) {
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderViewport(renderer, &viewport));
        fill_everything(renderer, green);
        if (i == 0) {
            CHECK(SDL_SetRenderViewport(renderer, NULL));
        }
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_FlushRenderer(renderer));
        check_rect(0, 0, SCREEN_W, SCREEN_H, blue, blue);
    }

    /* The viewport is still used for what comes next */
    fill_everything(renderer, green);
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255));
    CHECK(SDL_RenderClear(renderer));
    fill_everything(renderer, green);
    CHECK(SDL_FlushRenderer(renderer));
    check_rect(viewport.x, viewport.y, viewport.w, viewport.h, green, blue);
    quit();
}

/* The texture has a black and a white pixel */
static void draw_quad(SDL_Renderer *renderer, SDL_Texture *texture, float x, float max_u)
{
    static const int indices[] = { 0, 1, 2, 2, 3, 0 };
    SDL_Vertex vertices[4];
    int i;

    SDL_zeroa(vertices);
    for (i = 0; i < 4; ++i) {
        const bool right = (i == 1 || i == 2);
        const bool bottom = (i >= 2);

        vertices[i].position.x = right ? (x + 40.0f) : x;
        vertices[i].position.y = bottom ? 40.0f : 0.0f;
        vertices[i].color.r = vertices[i].color.g = vertices[i].color.b = vertices[i].color.a = 1.0f;
        vertices[i].tex_coord.x = right ? max_u : 0.0f;
        vertices[i].tex_coord.y = bottom ? 1.0f : 0.0f;
    }
    CHECK(SDL_RenderGeometry(renderer, texture, vertices, 4, indices, 6));
}

static void scale_and_address_modes(void)
{
    static const Uint8 pixels[2][4] = { { 0, 0, 0, 255 }, { 255, 255, 255, 255 } };
    static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    static const float gray[4] = { 0.525f, 0.525f, 0.525f, 1.0f }; /* 20.5 of 40 pixels are 0.525 texels after the center of the first one */
    SDL_Renderer *renderer = create_renderer();
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 2, 1);
    int i;

    REQUIRE(texture != NULL);
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, sizeof(pixels)));
    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255));
    CHECK(SDL_RenderClear(renderer));

    for (i = 0; i < 4; ++i) {
        CHECK(SDL_SetTextureScaleMode(texture, (i % 2) ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST));
        draw_quad(renderer, texture, i * 40.0f, 1.0f);
    }
    CHECK(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
    for (i = 4; i < 8; ++i) {
        const SDL_TextureAddressMode mode = (i % 2) ? SDL_TEXTURE_ADDRESS_WRAP : SDL_TEXTURE_ADDRESS_CLAMP;

        CHECK(SDL_SetRenderTextureAddressMode(renderer, mode, SDL_TEXTURE_ADDRESS_CLAMP));
        draw_quad(renderer, texture, i * 40.0f, 2.0f);
    }
    CHECK(SDL_FlushRenderer(renderer));

    for (i = 0; i < 4; ++i) {
        printf("%s\n", (i % 2) ? "linear" : "nearest");
        check_pixel(i * 40 + 5, 20, black);
        check_pixel(i * 40 + 20, 20, (i % 2) ? gray : white);
        check_pixel(i * 40 + 35, 20, white);
    }
    for (i = 4; i < 8; ++i) {
        printf("%s\n", (i % 2) ? "wrap" : "clamp");
        check_pixel(i * 40 + 5, 20, black);
        check_pixel(i * 40 + 15, 20, white);
        check_pixel(i * 40 + 25, 20, (i % 2) ? black : white);
        check_pixel(i * 40 + 35, 20, white);
    }
    quit();
}

static const RegressionCase cases[] = {
    { "blend_modes", blend_modes },
    { "many_vertices", many_vertices },
    { "nv12_partial_update", nv12_partial_update },
    { "read_pixels_of_rect", read_pixels_of_rect },
    { "read_pixels_before_present", read_pixels_before_present },
    { "too_many_vertices", too_many_vertices },
    { "too_many_vertices_to_clip", too_many_vertices_to_clip },
    { "two_viewports", two_viewports },
    { "clip_rect_larger_than_viewport", clip_rect_larger_than_viewport },
    { "no_clip_rect_in_viewport", no_clip_rect_in_viewport },
    { "empty_clip_rect", empty_clip_rect },
    { "clip_rect_in_two_targets", clip_rect_in_two_targets },
    { "same_viewport_in_two_targets", same_viewport_in_two_targets },
    { "clear_with_viewport", clear_with_viewport },
    { "scale_and_address_modes", scale_and_address_modes },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
