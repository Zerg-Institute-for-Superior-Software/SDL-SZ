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

#define MAX_WIDTH  320
#define MAX_HEIGHT 240

/* What the screen or the render target should look like */
static Uint16 expected[MAX_HEIGHT][MAX_WIDTH];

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
            const Uint16 pixel = *gRenderer->GetCurrentBitmap()->FakePixel(x, y) & 0x0FFF; /* the other bits aren't used */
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

/* Draws a different color for each pixel nearby */
static void draw_pattern(int w, int h)
{
    int x, y;

    clear();
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const int r = x & 15;
            const int g = y & 15;
            const int b = ((x >> 4) + (y >> 4)) & 15;

            CHECK(SDL_SetRenderDrawColor(renderer, r * 17, g * 17, b * 17, SDL_ALPHA_OPAQUE));
            CHECK(SDL_RenderPoint(renderer, (float)x, (float)y));
            expected[y][x] = (r << 8) | (g << 4) | b;
        }
    }
    check_pixels();
}

static void check_read_pixels(int x, int y, int w, int h)
{
    const SDL_Rect rect = { x, y, w, h };
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, &rect);
    int wrong = 0;
    int i, j;

    REQUIRE(surface != NULL);
    CHECK_INT(surface->format, SDL_PIXELFORMAT_XRGB4444);
    CHECK_INT(surface->w, w);
    CHECK_INT(surface->h, h);
    for (j = 0; j < h; ++j) {
        const Uint16 *row = (const Uint16 *)((const Uint8 *)surface->pixels + j * surface->pitch);
        for (i = 0; i < w; ++i) {
            if ((row[i] & 0x0FFF) != expected[y + j][x + i] && wrong++ == 0) {
                printf("read pixel %d,%d is 0x%04x, expected 0x%04x\n", x + i, y + j, row[i], expected[y + j][x + i]);
            }
        }
    }
    CHECK_INT(wrong, 0);
    SDL_DestroySurface(surface);
}

static void read_pixels(void)
{
    static const SDL_Point sizes[] = { { 64, 32 }, { 33, 50 }, { 176, 20 } };
    int i;

    create_renderer();
    printf("screen\n");
    draw_pattern(NGAGE_SCREEN_WIDTH, NGAGE_SCREEN_HEIGHT);
    check_read_pixels(0, 0, NGAGE_SCREEN_WIDTH, NGAGE_SCREEN_HEIGHT);
    check_read_pixels(21, 34, 40, 50);

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        const int w = sizes[i].x;
        const int h = sizes[i].y;
        SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB4444, SDL_TEXTUREACCESS_TARGET, w, h);

        printf("render target, %dx%d\n", w, h);
        REQUIRE(texture != NULL);
        REQUIRE(SDL_SetRenderTarget(renderer, texture));
        draw_pattern(w, h);
        check_read_pixels(0, 0, w, h);
        check_read_pixels(5, 7, 20, 10);
        CHECK(SDL_SetRenderTarget(renderer, NULL));
    }
    SDL_Quit();
}

/* These are closed, so it doesn't matter whether a line includes its last pixel */
static void connected_lines(void)
{
    static const SDL_FPoint rectangle[] = {
        { 10.0f, 10.0f }, { 40.0f, 10.0f }, { 40.0f, 30.0f }, { 10.0f, 30.0f }, { 10.0f, 10.0f }
    };
    static const SDL_FPoint two_rectangles[] = {
        { 50.0f, 50.0f }, { 50.0f, 20.0f }, { 20.0f, 20.0f }, { 20.0f, 50.0f }, { 80.0f, 50.0f }, { 80.0f, 90.0f }, { 50.0f, 90.0f }, { 50.0f, 50.0f }
    };

    create_renderer();
    printf("one rectangle, %d points\n", (int)SDL_arraysize(rectangle));
    clear();
    CHECK(SDL_RenderLines(renderer, rectangle, SDL_arraysize(rectangle)));
    expect_rect(10, 10, 31, 21, WHITE);
    expect_rect(11, 11, 29, 19, 0);
    check_pixels();

    printf("two rectangles, %d points\n", (int)SDL_arraysize(two_rectangles));
    clear();
    CHECK(SDL_RenderLines(renderer, two_rectangles, SDL_arraysize(two_rectangles)));
    expect_rect(20, 20, 31, 31, WHITE);
    expect_rect(21, 21, 29, 29, 0);
    expect_rect(50, 50, 31, 41, WHITE);
    expect_rect(51, 51, 29, 39, 0);
    check_pixels();
    SDL_Quit();
}

/* Draws all colors through a color mod. Pixels of ARGB4444 textures are either drawn or not. */
static void check_color_mod(SDL_PixelFormat format, float r, float g, float b, SDL_FlipMode flip)
{
    static Uint16 pixels[16 * 16];
    static const Uint16 background = 0x0369;
    const SDL_FRect dstrect = { 40.0f, 50.0f, 16.0f, 16.0f };
    const float mod[3] = { r, g, b };
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STATIC, 16, 16);
    int wrong = 0;
    int i, j;

    printf("%s, color mod %g %g %g, flip %d\n", SDL_GetPixelFormatName(format), r, g, b, (int)flip);
    REQUIRE(texture != NULL);
    for (i = 0; i < (int)SDL_arraysize(pixels); ++i) {
        const int alpha = (format == SDL_PIXELFORMAT_ARGB4444 && i % 5 == 0) ? 0 : 15;
        pixels[i] = (Uint16)((alpha << 12) | ((i & 15) << 8) | ((i >> 4) << 4) | ((i * 7) & 15));
    }
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, 16 * sizeof(Uint16)));
    CHECK(SDL_SetTextureColorModFloat(texture, r, g, b));
    CHECK(SDL_SetRenderDrawColor(renderer, 0x33, 0x66, 0x99, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrect, 0.0, NULL, flip));
    CHECK(SDL_FlushRenderer(renderer));

    for (i = 0; i < (int)SDL_arraysize(pixels); ++i) {
        const int x = (flip == SDL_FLIP_HORIZONTAL) ? 15 - (i & 15) : (i & 15);
        const Uint16 pixel = *gRenderer->GetCurrentBitmap()->FakePixel(40 + x, 50 + (i >> 4));
        bool good = true;

        if (pixels[i] & 0xF000) {
            for (j = 0; j < 3; ++j) {
                const float want = SDL_min(((pixels[i] >> (8 - j * 4)) & 15) * mod[j], 15.0f);
                const int value = (pixel >> (8 - j * 4)) & 15;
                good = good && (value > want - 1.0f) && (value < want + 1.0f);
            }
        } else {
            good = (pixel == background);
        }
        if (!good && wrong++ == 0) {
            printf("0x%04x is drawn as 0x%04x\n", pixels[i], pixel);
        }
    }
    CHECK_INT(wrong, 0);
    SDL_DestroyTexture(texture);
}

static void color_mod(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB4444, SDL_PIXELFORMAT_ARGB4444 };
    static const SDL_FlipMode flips[] = { SDL_FLIP_NONE, SDL_FLIP_HORIZONTAL };
    int i, j;

    create_renderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        for (j = 0; j < (int)SDL_arraysize(flips); ++j) {
            check_color_mod(formats[i], 1.0f, 1.0f, 1.0f, flips[j]);
            check_color_mod(formats[i], 1.0f, 0.0f, 0.0f, flips[j]);
            check_color_mod(formats[i], 0.0f, 1.0f, 0.0f, flips[j]);
            check_color_mod(formats[i], 0.0f, 0.0f, 1.0f, flips[j]);
            check_color_mod(formats[i], 0.5f, 0.75f, 0.25f, flips[j]);
            check_color_mod(formats[i], 2.0f, 4.0f, 3.0f, flips[j]);
        }
    }
    SDL_Quit();
}

/* What counts is the state that a texture has when it is drawn, not the one it has when SDL runs the queued commands */
static void texture_state_changes(void)
{
    static const SDL_FlipMode flips[] = { SDL_FLIP_NONE, SDL_FLIP_HORIZONTAL };
    static Uint16 pixels[16 * 16];
    SDL_FRect dstrects[4];
    SDL_Texture *texture;
    int i;

    /* The upper half is transparent */
    for (i = 0; i < (int)SDL_arraysize(pixels); ++i) {
        pixels[i] = (i < 8 * 16) ? 0x0F8F : 0xFFFF;
    }
    for (i = 0; i < (int)SDL_arraysize(dstrects); ++i) {
        dstrects[i].x = 10.0f + i * 40.0f;
        dstrects[i].y = 20.0f;
        dstrects[i].w = 16.0f;
        dstrects[i].h = 16.0f;
    }

    create_renderer();
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB4444, SDL_TEXTUREACCESS_STATIC, 16, 16);
    REQUIRE(texture != NULL);
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, 16 * sizeof(Uint16)));

    for (i = 0; i < (int)SDL_arraysize(flips); ++i) {
        printf("flip %d\n", (int)flips[i]);
        clear();

        CHECK(SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND));
        CHECK(SDL_SetTextureColorModFloat(texture, 1.0f, 0.0f, 0.0f));
        CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrects[0], 0.0, NULL, flips[i]));
        CHECK(SDL_SetTextureColorModFloat(texture, 0.0f, 1.0f, 0.0f));
        CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrects[1], 0.0, NULL, flips[i]));
        CHECK(SDL_SetTextureColorModFloat(texture, 1.0f, 1.0f, 1.0f));
        CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrects[2], 0.0, NULL, flips[i]));
        CHECK(SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE));
        CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrects[3], 0.0, NULL, flips[i]));

        expect_rect(10, 28, 16, 8, 0x0F00);
        expect_rect(50, 28, 16, 8, 0x00F0);
        expect_rect(90, 28, 16, 8, WHITE);
        expect_rect(130, 20, 16, 8, 0x0F8F);
        expect_rect(130, 28, 16, 8, WHITE);
        check_pixels();
    }
    SDL_Quit();
}

/* Fills everything that can be drawn to */
static void fill(void)
{
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderFillRect(renderer, NULL));
}

/* The clip rectangle is relative to the viewport. Nothing outside of both can be drawn, but SDL_RenderClear() ignores them. */
static void check_clip_rect(int w, int h)
{
    static const struct
    {
        const char *name;
        SDL_Rect viewport;
        SDL_Rect clip;
        SDL_Rect visible;
    } tests[] = {
        { "clip in the viewport", { 20, 30, 100, 80 }, { 10, 15, 30, 20 }, { 30, 45, 30, 20 } },
        { "clip larger than the viewport", { 20, 30, 100, 80 }, { -5, -5, 200, 200 }, { 20, 30, 100, 80 } },
        { "clip partly in the viewport", { 20, 30, 100, 80 }, { 80, 70, 50, 50 }, { 100, 100, 20, 10 } },
        { "clip outside of the viewport", { 20, 30, 100, 80 }, { 110, 10, 20, 20 }, { 0, 0, 0, 0 } },
    };
    const SDL_FRect large = { -10.0f, -10.0f, 400.0f, 400.0f };
    int i;

    printf("target of %dx%d, no viewport\n", w, h);
    clear();
    fill();
    expect_rect(0, 0, w, h, WHITE);
    check_pixels();

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        const SDL_Rect *viewport = &tests[i].viewport;
        const SDL_Rect *visible = &tests[i].visible;

        printf("viewport\n");
        clear();
        CHECK(SDL_SetRenderViewport(renderer, viewport));
        CHECK(SDL_RenderFillRect(renderer, &large));
        expect_rect(viewport->x, viewport->y, viewport->w, viewport->h, WHITE);
        check_pixels();

        printf("%s\n", tests[i].name);
        clear();
        CHECK(SDL_SetRenderClipRect(renderer, &tests[i].clip));
        CHECK(SDL_RenderFillRect(renderer, &large));
        expect_rect(visible->x, visible->y, visible->w, visible->h, WHITE);
        check_pixels();

        printf("clear\n");
        CHECK(SDL_RenderClear(renderer));
        expect_rect(0, 0, w, h, WHITE);
        check_pixels();

        printf("clear between two rectangles\n");
        CHECK(SDL_RenderFillRect(renderer, &large));
        clear();
        CHECK(SDL_RenderFillRect(renderer, &large));
        expect_rect(visible->x, visible->y, visible->w, visible->h, WHITE);
        check_pixels();

        printf("another viewport\n");
        clear();
        CHECK(SDL_RenderFillRect(renderer, &large));
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_SetRenderClipRect(renderer, &tests[0].clip));
        clear();
        CHECK(SDL_RenderFillRect(renderer, &large));
        expect_rect(tests[0].clip.x, tests[0].clip.y, tests[0].clip.w, tests[0].clip.h, WHITE);
        check_pixels();
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
    }
}

static void clip_rect(void)
{
    static const SDL_Point sizes[] = { { 150, 140 }, { MAX_WIDTH, MAX_HEIGHT } };
    static const SDL_Rect top = { 0, 0, NGAGE_SCREEN_WIDTH, 100 };
    int i;

    create_renderer();
    check_clip_rect(NGAGE_SCREEN_WIDTH, NGAGE_SCREEN_HEIGHT);
    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB4444, SDL_TEXTUREACCESS_TARGET, sizes[i].x, sizes[i].y);

        REQUIRE(texture != NULL);
        REQUIRE(SDL_SetRenderTarget(renderer, texture));
        check_clip_rect(sizes[i].x, sizes[i].y);
        CHECK(SDL_SetRenderTarget(renderer, NULL));
    }

    printf("frame rate display outside of the viewport\n");
    CHECK(SDL_SetHint(SDL_HINT_RENDER_NGAGE_SHOW_FPS, "1"));
    clear();
    CHECK(SDL_SetRenderViewport(renderer, &top));
    CHECK(SDL_RenderFillRect(renderer, NULL));
    CHECK(SDL_RenderPresent(renderer));
    expect_rect(top.x, top.y, top.w, top.h, WHITE);
    expect_rect(3, 191, 45, 14, 0x00FF); /* a black box with a cyan border */
    expect_rect(4, 192, 43, 12, 0);
    check_pixels();
    SDL_Quit();
}

static void draw_triangle(const SDL_FPoint *points, float x)
{
    static const SDL_FColor colors[3] = {
        { 1.0f, 0.0f, 0.5f, 1.0f }, { 0.0f, 1.0f, 0.5f, 1.0f }, { 0.5f, 0.5f, 1.0f, 1.0f }
    };
    SDL_Vertex vertices[3];
    int i;

    SDL_zeroa(vertices);
    for (i = 0; i < 3; ++i) {
        vertices[i].position.x = points[i].x + x;
        vertices[i].position.y = points[i].y;
        vertices[i].color = colors[i];
    }
    CHECK(SDL_RenderGeometry(renderer, NULL, vertices, 3, NULL, 0));
}

/* The part of a triangle that is on the screen must look like that part of the whole triangle */
static void triangles_off_screen(void)
{
    static const struct
    {
        const char *name;
        SDL_FPoint points[3];
    } tests[] = {
        { "on the screen", { { 20.0f, 20.0f }, { 150.0f, 60.0f }, { 60.0f, 200.0f } } },
        { "partly left", { { -80.0f, 20.0f }, { 100.0f, 60.0f }, { 10.0f, 200.0f } } },
        { "partly right", { { 120.0f, 20.0f }, { 300.0f, 60.0f }, { 200.0f, 200.0f } } },
        { "on both sides", { { -100.0f, 20.0f }, { 300.0f, 60.0f }, { 50.0f, 200.0f } } },
        { "left", { { -100.0f, 20.0f }, { -20.0f, 60.0f }, { -10.0f, 200.0f } } },
        { "right", { { 200.0f, 20.0f }, { 340.0f, 60.0f }, { 200.0f, 200.0f } } },
    };
    SDL_Texture *whole;
    int i, x, y;

    create_renderer();
    whole = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB4444, SDL_TEXTUREACCESS_TARGET, NGAGE_SCREEN_WIDTH * 3, NGAGE_SCREEN_HEIGHT);
    REQUIRE(whole != NULL);
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        printf("%s\n", tests[i].name);
        CHECK(SDL_SetRenderTarget(renderer, whole));
        clear();
        draw_triangle(tests[i].points, (float)NGAGE_SCREEN_WIDTH);
        CHECK(SDL_FlushRenderer(renderer));
        for (y = 0; y < NGAGE_SCREEN_HEIGHT; ++y) {
            for (x = 0; x < NGAGE_SCREEN_WIDTH; ++x) {
                expected[y][x] = *gRenderer->GetCurrentBitmap()->FakePixel(x + NGAGE_SCREEN_WIDTH, y);
            }
        }

        CHECK(SDL_SetRenderTarget(renderer, NULL));
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE));
        CHECK(SDL_RenderClear(renderer));
        draw_triangle(tests[i].points, 0.0f);
        check_pixels();
    }
    SDL_Quit();
}

/* The renderer doesn't use the system to draw ARGB4444 textures and triangles, but writes the pixels itself */
static void clip_direct_drawing(void)
{
    static const struct
    {
        const char *name;
        bool triangles;
        float red;
        SDL_FlipMode flip;
    } tests[] = {
        { "texture", false, 1.0f, SDL_FLIP_NONE },
        { "texture with a color mod", false, 0.0f, SDL_FLIP_NONE },
        { "flipped texture", false, 1.0f, SDL_FLIP_HORIZONTAL },
        { "triangles", true, 1.0f, SDL_FLIP_NONE },
    };
    static const SDL_Rect viewport = { 20, 30, 100, 80 };
    static const SDL_Rect clip = { 70, 40, 20, 25 };
    static const SDL_FRect dstrect = { 60.0f, 50.0f, 64.0f, 64.0f };
    static const SDL_Rect visible_in_viewport = { 80, 80, 40, 30 };
    static const SDL_Rect visible_in_clip = { 90, 80, 20, 15 };
    static const int indices[6] = { 0, 1, 2, 0, 2, 3 };
    static Uint16 pixels[64 * 64];
    SDL_Vertex vertices[4];
    SDL_Texture *texture;
    int i, j;

    create_renderer();
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB4444, SDL_TEXTUREACCESS_STATIC, 64, 64);
    REQUIRE(texture != NULL);
    memset(pixels, 0xFF, sizeof(pixels));
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, 64 * sizeof(Uint16)));

    SDL_zeroa(vertices);
    for (i = 0; i < 4; ++i) {
        vertices[i].position.x = dstrect.x + ((i == 1 || i == 2) ? dstrect.w : 0.0f);
        vertices[i].position.y = dstrect.y + ((i >= 2) ? dstrect.h : 0.0f);
        vertices[i].color.r = 1.0f;
        vertices[i].color.g = 1.0f;
        vertices[i].color.b = 1.0f;
        vertices[i].color.a = 1.0f;
    }

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        for (j = 0; j < 2; ++j) {
            const SDL_Rect *visible = j ? &visible_in_clip : &visible_in_viewport;

            printf("%s, %s\n", tests[i].name, j ? "clip rectangle" : "viewport");
            clear();
            CHECK(SDL_SetRenderViewport(renderer, &viewport));
            CHECK(SDL_SetRenderClipRect(renderer, j ? &clip : NULL));
            if (tests[i].triangles) {
                CHECK(SDL_RenderGeometry(renderer, NULL, vertices, 4, indices, 6));
            } else {
                CHECK(SDL_SetTextureColorModFloat(texture, tests[i].red, 1.0f, 1.0f));
                CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrect, 0.0, NULL, tests[i].flip));
            }
            expect_rect(visible->x, visible->y, visible->w, visible->h, (tests[i].red == 0.0f) ? 0x00FF : WHITE);
            check_pixels();
        }
    }
    SDL_Quit();
}

static void draw_rotated(SDL_Texture *texture, double angle)
{
    const SDL_FRect dstrect = { 40.0f, 50.0f, 16.0f, 16.0f };

    CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrect, angle, NULL, SDL_FLIP_NONE));
    CHECK(SDL_FlushRenderer(renderer));
}

/* The angle is stored as a 16.16 fixed point number, so it has to stay below 32768 degrees */
static void rotation_by_many_turns(void)
{
    static const double directions[] = { 0.0, 30.0, 90.0, 180.0, 270.0, 300.0, -30.0, -90.0 };
    static const double turns[] = { 1.0, 90.0, 100.0, 100000.0 };
    static Uint16 pixels[16 * 16];
    SDL_Texture *texture;
    int i, j, x, y;

    for (i = 0; i < (int)SDL_arraysize(pixels); ++i) {
        pixels[i] = (Uint16)(0xF008 | ((i & 15) << 8) | ((i >> 4) << 4));
    }

    create_renderer();
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB4444, SDL_TEXTUREACCESS_STATIC, 16, 16);
    REQUIRE(texture != NULL);
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, 16 * sizeof(Uint16)));

    for (i = 0; i < (int)SDL_arraysize(directions); ++i) {
        for (j = 0; j < (int)SDL_arraysize(turns); ++j) {
            const double full_turns = (directions[i] < 0.0) ? -360.0 * turns[j] : 360.0 * turns[j];

            printf("%g degrees and %g turns\n", directions[i], turns[j]);
            draw_rotated(texture, directions[i]);
            for (y = 0; y < NGAGE_SCREEN_HEIGHT; ++y) {
                for (x = 0; x < NGAGE_SCREEN_WIDTH; ++x) {
                    expected[y][x] = *gRenderer->GetCurrentBitmap()->FakePixel(x, y) & 0x0FFF;
                }
            }
            CHECK(expected[58][48] != 0);

            draw_rotated(texture, directions[i] + full_turns);
            check_pixels();
        }
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "fill_rects_in_viewport", fill_rects_in_viewport },
    { "read_pixels", read_pixels },
    { "connected_lines", connected_lines },
    { "color_mod", color_mod },
    { "texture_state_changes", texture_state_changes },
    { "triangles_off_screen", triangles_off_screen },
    { "clip_rect", clip_rect },
    { "clip_direct_drawing", clip_direct_drawing },
    { "rotation_by_many_turns", rotation_by_many_turns },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
