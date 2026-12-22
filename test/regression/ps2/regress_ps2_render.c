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

static const RegressionCase cases[] = {
    { "render_target", render_target },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
