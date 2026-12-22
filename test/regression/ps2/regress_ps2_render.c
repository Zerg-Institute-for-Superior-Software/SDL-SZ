/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The PS2 renderer. SDL_render.c is built again, with this renderer in its list. */

#include "SDL_internal.h"

#include "../../../src/render/SDL_sysrender.h"

#include "gsKit.h"

#include "regression.h"

#define SCREEN_WIDTH  640
#define SCREEN_HEIGHT 448

static SDL_Renderer *renderer;

/* What the screen should look like, with red in the lowest byte */
static Uint32 expected[SCREEN_HEIGHT][SCREEN_WIDTH];

static void CreateRenderer(void)
{
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("", SCREEN_WIDTH, SCREEN_HEIGHT, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, "PS2 gsKit");
    REQUIRE(renderer != NULL);
}

static void Clear(Uint8 r, Uint8 g, Uint8 b)
{
    const Uint32 color = r | (g << 8) | (b << 16);
    int x, y;

    CHECK(SDL_SetRenderDrawColor(renderer, r, g, b, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderClear(renderer));
    for (y = 0; y < SCREEN_HEIGHT; ++y) {
        for (x = 0; x < SCREEN_WIDTH; ++x) {
            expected[y][x] = color;
        }
    }
}

static void ExpectRect(const SDL_Rect *rect, Uint32 color)
{
    int x, y;

    for (y = rect->y; y < rect->y + rect->h; ++y) {
        for (x = rect->x; x < rect->x + rect->w; ++x) {
            expected[y][x] = color;
        }
    }
}

/* Textures are multiplied with a color of 127/128, so their pixels aren't exact */
static void CheckScreen(const char *name)
{
    int wrong = 0;
    int x, y, i;

    CHECK(SDL_FlushRenderer(renderer));
    for (y = 0; y < SCREEN_HEIGHT; ++y) {
        for (x = 0; x < SCREEN_WIDTH; ++x) {
            const Uint32 pixel = FakeGS_ReadPixel(x, y) & 0x00FFFFFF;
            bool good = true;

            for (i = 0; i < 3; ++i) {
                const int difference = (int)((pixel >> (i * 8)) & 0xFF) - (int)((expected[y][x] >> (i * 8)) & 0xFF);
                good = good && SDL_abs(difference) <= 3;
            }
            if (!good && wrong++ == 0) {
                printf("%s: pixel %d,%d is 0x%06x, expected 0x%06x\n", name, x, y, (unsigned int)pixel, (unsigned int)expected[y][x]);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

/* Drawing to a texture isn't implemented, and it must not go to the screen instead */
static void render_target(void)
{
    static const SDL_TextureAccess accesses[] = { SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING };
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_ABGR1555, SDL_PIXELFORMAT_ARGB8888 };
    SDL_Texture *texture;
    int i, j;

    CreateRenderer();
    Clear(10, 20, 30);
    CheckScreen("clear");
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        SDL_ClearError();
        texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_TARGET, 32, 32);
        if (texture) {
            if (SDL_SetRenderTarget(renderer, texture)) {
                CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE));
                CHECK(SDL_RenderFillRect(renderer, NULL));
                CheckScreen("drawing to a texture");
                CHECK(SDL_SetRenderTarget(renderer, NULL));
            }
            SDL_DestroyTexture(texture);
        } else {
            CHECK(*SDL_GetError() != '\0');
        }

        for (j = 0; j < (int)SDL_arraysize(accesses); ++j) {
            texture = SDL_CreateTexture(renderer, formats[i], accesses[j], 32, 32);
            CHECK(texture != NULL);
            SDL_DestroyTexture(texture);
        }
    }
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    SDL_Quit();
}

#define NO_RECT { 0, 0, -1, -1 }

/* The clip rectangle is relative to the viewport, and only what is in both of them and on the screen is visible */
static const struct
{
    const char *name;
    SDL_Rect viewport;
    SDL_Rect clip;
    SDL_Rect visible;
} view_tests[] = {
    { "nothing set", NO_RECT, NO_RECT, { 0, 0, 640, 448 } },
    { "viewport", { 100, 50, 80, 60 }, NO_RECT, { 100, 50, 80, 60 } },
    { "another viewport", { 300, 200, 90, 70 }, NO_RECT, { 300, 200, 90, 70 } },
    { "clip", NO_RECT, { 20, 30, 50, 40 }, { 20, 30, 50, 40 } },
    { "another clip", NO_RECT, { 200, 210, 60, 30 }, { 200, 210, 60, 30 } },
    { "clip in the viewport", { 100, 50, 80, 60 }, { 10, 15, 30, 20 }, { 110, 65, 30, 20 } },
    { "another clip in the viewport", { 100, 50, 80, 60 }, { 5, 25, 60, 30 }, { 105, 75, 60, 30 } },
    { "same clip in another viewport", { 300, 200, 90, 70 }, { 5, 25, 60, 30 }, { 305, 225, 60, 30 } },
    { "viewport without a clip", { 300, 200, 90, 70 }, NO_RECT, { 300, 200, 90, 70 } },
    { "clip over the edges of the viewport", { 100, 50, 80, 60 }, { 10, 20, 100, 100 }, { 110, 70, 70, 40 } },
    { "clip larger than the viewport", { 100, 50, 80, 60 }, { -5, -5, 200, 200 }, { 100, 50, 80, 60 } },
    { "clip outside of the viewport", { 100, 50, 80, 60 }, { 90, 10, 20, 20 }, { 0, 0, 0, 0 } },
    { "empty clip", { 100, 50, 80, 60 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    { "empty clip without a viewport", NO_RECT, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    { "clip without a height", NO_RECT, { 10, 0, 50, 0 }, { 0, 0, 0, 0 } },
    { "clip without a width", NO_RECT, { 0, 10, 0, 50 }, { 0, 0, 0, 0 } },
    { "clip over the edges of the screen", NO_RECT, { -5, 400, 50, 100 }, { 0, 400, 45, 48 } },
    { "very large clip", NO_RECT, { 0, 0, 100000, 100000 }, { 0, 0, 640, 448 } },
    { "viewport over the left and top edges", { -30, -20, 100, 100 }, NO_RECT, { 0, 0, 70, 80 } },
    { "viewport over the right and bottom edges", { 600, 400, 100, 100 }, NO_RECT, { 600, 400, 40, 48 } },
    { "viewport above the screen", { 30, -50, 100, 50 }, NO_RECT, { 0, 0, 0, 0 } },
    { "clip in a viewport over the edges", { -30, -20, 100, 100 }, { 20, 10, 50, 50 }, { 0, 0, 40, 40 } },
};

static void SetView(int i)
{
    CHECK(SDL_SetRenderViewport(renderer, (view_tests[i].viewport.w >= 0) ? &view_tests[i].viewport : NULL));
    CHECK(SDL_SetRenderClipRect(renderer, (view_tests[i].clip.w >= 0) ? &view_tests[i].clip : NULL));
}

/* Fills an area that is much larger than the screen and all viewports. It is relative to the viewport. */
static void FillEverything(Uint32 color)
{
    static const SDL_FRect rect = { -700.0f, -700.0f, 1500.0f, 1500.0f };

    CHECK(SDL_SetRenderDrawColor(renderer, color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderFillRect(renderer, &rect));
}

static void viewport_and_clip_rect(void)
{
    int i;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(view_tests); ++i) {
        Clear(0, 0, 0);
        SetView(i);
        FillEverything(0xFFFFFF);
        ExpectRect(&view_tests[i].visible, 0xFFFFFF);
        CheckScreen(view_tests[i].name);

        /* This ignores the viewport and the clip rectangle, but it must not change them */
        Clear(255, 0, 0);
        CheckScreen("clear");
        FillEverything(0x00FF00);
        ExpectRect(&view_tests[i].visible, 0x00FF00);
        CheckScreen(view_tests[i].name);
    }
    SDL_Quit();
}

/* Each command has to use what was set when it was issued */
static void queued_viewports_and_clip_rects(void)
{
    int i;

    CreateRenderer();
    Clear(0, 0, 0);
    for (i = 0; i < (int)SDL_arraysize(view_tests); ++i) {
        const Uint32 color = 0x100000 + (i + 1) * 0x000A05;
        SetView(i);
        FillEverything(color);
        ExpectRect(&view_tests[i].visible, color);
    }
    CheckScreen("first to last");

    /* The first ones aren't used because they would cover everything */
    Clear(0, 0, 0);
    for (i = (int)SDL_arraysize(view_tests) - 1; i >= 5; --i) {
        const Uint32 color = 0x001000 + (i + 1) * 0x0A0005;
        SetView(i);
        if (i == 10) {
            Clear(50, 100, 150);
        }
        FillEverything(color);
        ExpectRect(&view_tests[i].visible, color);
    }
    CheckScreen("last to first");
    SDL_Quit();
}

#define TEXTURE_SIZE 16

typedef struct
{
    SDL_Texture *texture;
    Uint8 pixels[TEXTURE_SIZE][TEXTURE_SIZE][4]; /* What should be in it: red, green, blue, alpha */
} TextureModel;

static void InitTexture(TextureModel *model, SDL_PixelFormat format, SDL_TextureAccess access)
{
    SDL_zerop(model);
    model->texture = SDL_CreateTexture(renderer, format, access, TEXTURE_SIZE, TEXTURE_SIZE);
    REQUIRE(model->texture != NULL);
    CHECK(SDL_SetTextureBlendMode(model->texture, SDL_BLENDMODE_BLEND));
    CHECK(SDL_SetTextureScaleMode(model->texture, SDL_SCALEMODE_NEAREST));
}

/* Writes an area with all kinds of alpha to memory with the format of the texture */
static void WritePixels(TextureModel *model, const SDL_Rect *rect, int seed, void *pixels, int pitch)
{
    static const Uint8 alphas[] = { 255, 0, 128, 64, 1, 254, 192 };
    int x, y;

    for (y = rect->y; y < rect->y + rect->h; ++y) {
        for (x = rect->x; x < rect->x + rect->w; ++x) {
            Uint8 *pixel = model->pixels[y][x];
            pixel[0] = (Uint8)(40 + seed * 8);
            pixel[1] = (Uint8)(x * 16);
            pixel[2] = (Uint8)(240 - y * 16);
            pixel[3] = alphas[(x + y * 3 + seed) % SDL_arraysize(alphas)];
            if (model->texture->format == SDL_PIXELFORMAT_ABGR1555) {
                pixel[3] = (pixel[3] >= 128) ? 255 : 0;
            }
        }
    }
    CHECK(SDL_ConvertPixels(rect->w, rect->h, SDL_PIXELFORMAT_RGBA32, model->pixels[rect->y][rect->x], sizeof(model->pixels[0]),
                            model->texture->format, pixels, pitch));
}

static void UpdateTexture(TextureModel *model, const SDL_Rect *rect, int seed)
{
    Uint8 pixels[TEXTURE_SIZE * TEXTURE_SIZE * 4];
    const int pitch = rect->w * SDL_BYTESPERPIXEL(model->texture->format);

    WritePixels(model, rect, seed, pixels, pitch);
    CHECK(SDL_UpdateTexture(model->texture, rect, pixels, pitch));
}

static void CheckTexture(TextureModel *model, const char *name)
{
    static const int background[] = { 40, 80, 160 };
    const SDL_FRect rect = { 30.0f, 20.0f, TEXTURE_SIZE, TEXTURE_SIZE };
    int x, y, i;

    Clear(40, 80, 160);
    CHECK(SDL_RenderTexture(renderer, model->texture, NULL, &rect));
    for (y = 0; y < TEXTURE_SIZE; ++y) {
        for (x = 0; x < TEXTURE_SIZE; ++x) {
            const Uint8 *pixel = model->pixels[y][x];
            Uint32 color = 0;
            for (i = 0; i < 3; ++i) {
                color |= (Uint32)((pixel[i] * pixel[3] + background[i] * (255 - pixel[3])) / 255) << (i * 8);
            }
            expected[20 + y][30 + x] = color;
        }
    }
    CheckScreen(name);
}

static void lock_texture_with_alpha(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR1555 };
    static const SDL_Rect all = { 0, 0, TEXTURE_SIZE, TEXTURE_SIZE };
    static const SDL_Rect part = { 3, 5, 7, 4 };
    static const SDL_Rect other_part = { 8, 2, 8, 14 };
    TextureModel textures[2];
    void *pixels[2];
    int pitches[2];
    int i;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        InitTexture(&textures[0], formats[i], SDL_TEXTUREACCESS_STATIC);
        UpdateTexture(&textures[0], &all, 1);
        CheckTexture(&textures[0], "static texture");
        UpdateTexture(&textures[0], &part, 2);
        CheckTexture(&textures[0], "part of a static texture");
        SDL_DestroyTexture(textures[0].texture);

        InitTexture(&textures[0], formats[i], SDL_TEXTUREACCESS_STREAMING);
        InitTexture(&textures[1], formats[i], SDL_TEXTUREACCESS_STREAMING);
        CHECK(SDL_LockTexture(textures[0].texture, NULL, &pixels[0], &pitches[0]));
        WritePixels(&textures[0], &all, 3, pixels[0], pitches[0]);
        SDL_UnlockTexture(textures[0].texture);
        CheckTexture(&textures[0], "locked texture");
        UpdateTexture(&textures[1], &all, 4);
        CheckTexture(&textures[1], "updated texture");

        /* The rest of them must not change */
        CHECK(SDL_LockTexture(textures[0].texture, &part, &pixels[0], &pitches[0]));
        CHECK(SDL_LockTexture(textures[1].texture, &other_part, &pixels[1], &pitches[1]));
        WritePixels(&textures[1], &other_part, 5, pixels[1], pitches[1]);
        WritePixels(&textures[0], &part, 6, pixels[0], pitches[0]);
        SDL_UnlockTexture(textures[0].texture);
        SDL_UnlockTexture(textures[1].texture);
        CheckTexture(&textures[0], "locked part");
        CheckTexture(&textures[1], "other locked part");
        UpdateTexture(&textures[0], &other_part, 7);
        CheckTexture(&textures[0], "updated part");
        SDL_DestroyTexture(textures[0].texture);
        SDL_DestroyTexture(textures[1].texture);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "render_target", render_target },
    { "viewport_and_clip_rect", viewport_and_clip_rect },
    { "queued_viewports_and_clip_rects", queued_viewports_and_clip_rects },
    { "lock_texture_with_alpha", lock_texture_with_alpha },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
