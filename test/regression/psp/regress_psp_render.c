/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The PSP renderer. SDL_render.c is built again, with this renderer in its list. */

#include "SDL_internal.h"

#include "../../../src/render/SDL_sysrender.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The renderer has two functions with assembly code: MathAbs() with one output and MathSincos() with two of them */
#define ABS                               result = SDL_fabsf(x)
#define SINCOS                            (*s = SDL_sinf(r), *c = SDL_cosf(r))
#define SELECT_CODE(arg1, arg2, code, ...) code
#define volatile(...)                     SELECT_CODE(__VA_ARGS__, SINCOS, ABS, unused)
#define __asm__

#include "../../../src/render/psp/SDL_render_psp.c"

#undef __asm__
#undef volatile

#include "regression.h"

/* Memory with a guard zone behind each block */

#define HEADER_SIZE 32
#define GUARD_SIZE  8192
#define GUARD_BYTE  0xA5

static int damaged_blocks;

static void *SDLCALL GuardedMalloc(size_t size)
{
    Uint8 *block = (Uint8 *)malloc(HEADER_SIZE + size + GUARD_SIZE);
    if (!block) {
        return NULL;
    }
    memcpy(block, &size, sizeof(size));
    memset(block + HEADER_SIZE, 0xCD, size);
    memset(block + HEADER_SIZE + size, GUARD_BYTE, GUARD_SIZE);
    return block + HEADER_SIZE;
}

static void *SDLCALL GuardedCalloc(size_t nmemb, size_t size)
{
    void *mem = GuardedMalloc(nmemb * size);
    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL GuardedFree(void *mem)
{
    if (mem) {
        Uint8 *block = (Uint8 *)mem - HEADER_SIZE;
        const Uint8 *guard;
        size_t size;
        int i;

        memcpy(&size, block, sizeof(size));
        guard = (Uint8 *)mem + size;
        for (i = 0; i < GUARD_SIZE; ++i) {
            if (guard[i] != GUARD_BYTE) {
                printf("byte %d behind a block of %d bytes was overwritten\n", i, (int)size);
                ++damaged_blocks;
                break;
            }
        }
        memset(mem, 0xDD, size);
        free(block);
    }
}

static void *SDLCALL GuardedRealloc(void *mem, size_t size)
{
    void *result = GuardedMalloc(size);
    if (mem && result) {
        size_t old_size;
        memcpy(&old_size, (Uint8 *)mem - HEADER_SIZE, sizeof(old_size));
        memcpy(result, mem, SDL_min(old_size, size));
        GuardedFree(mem);
    }
    return result;
}

static SDL_Renderer *renderer;

/* What a texture should contain, in its own format */
static Uint32 contents[PSP_SCREEN_HEIGHT][PSP_SCREEN_WIDTH];

static const SDL_PixelFormat formats[] = {
    SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_BGR565, SDL_PIXELFORMAT_ABGR1555, SDL_PIXELFORMAT_ABGR4444
};

static void CreateRenderer(void)
{
    SDL_Window *window;

    if (!FakePSP_Init()) {
        SKIP("the address of the video memory isn't free");
    }
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("", PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, "PSP");
    REQUIRE(renderer != NULL);
}

static void DestroyRenderer(void)
{
    SDL_Quit();
    renderer = NULL;
    CHECK_INT(damaged_blocks, 0);
}

static SDL_Texture *CreateTexture(SDL_PixelFormat format, SDL_TextureAccess access, int w, int h)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, access, w, h);

    REQUIRE(texture != NULL);
    CHECK_INT(texture->format, format);
    CHECK(SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE));
    CHECK(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
    return texture;
}

/* Gives a part of the texture new pixels, and another color to each of them */
static void UpdateTexture(SDL_Texture *texture, int left, int top, int w, int h, int seed)
{
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(texture->format);
    const SDL_Rect rect = { left, top, w, h };
    const int pitch = (w + 3) * details->bytes_per_pixel;
    Uint8 *pixels = (Uint8 *)SDL_calloc(h, pitch);
    int x, y;

    REQUIRE(pixels != NULL);
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            Uint8 *dst = pixels + y * pitch + x * details->bytes_per_pixel;
            const Uint32 index = ((Uint32)y * PSP_SCREEN_WIDTH + x) * 16 + seed;
            const Uint32 pixel = ((index * 2654435761u) >> (32 - details->bits_per_pixel)) | details->Amask;

            if (details->bytes_per_pixel == 4) {
                *(Uint32 *)dst = pixel;
            } else {
                *(Uint16 *)dst = (Uint16)pixel;
            }
            contents[top + y][left + x] = pixel;
        }
    }
    CHECK(SDL_UpdateTexture(texture, &rect, pixels, pitch));
    SDL_free(pixels);
}

static void DrawTexture(SDL_Texture *texture)
{
    const SDL_FRect dstrect = { 0.0f, 0.0f, (float)texture->w, (float)texture->h };

    CHECK(SDL_RenderTexture(renderer, texture, NULL, &dstrect));
    CHECK(SDL_FlushRenderer(renderer));
}

static void FillScreen(Uint8 r, Uint8 g, Uint8 b)
{
    CHECK(SDL_SetRenderDrawColor(renderer, r, g, b, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderFillRect(renderer, NULL));
}

/* Compares what was drawn with the contents of the texture */
static void CheckTexture(const char *name, SDL_PixelFormat format, int w, int h)
{
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(format);
    int wrong = 0;
    int x, y;

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const u32 color = FakePSP_ReadPixel(x, y);
            const Uint32 pixel = SDL_MapRGBA(details, NULL, color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF, SDL_ALPHA_OPAQUE);

            if (pixel != contents[y][x] && wrong++ == 0) {
                printf("%s, %s, %dx%d: pixel %d,%d is 0x%08x, expected 0x%08x\n", name, SDL_GetPixelFormatName(format), w, h, x, y, (unsigned int)pixel, (unsigned int)contents[y][x]);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

/* These are at least 16 pixels wide or high, but some have less than 16 bytes in a row or less than 8 rows */
static const SDL_Point small_sizes[] = {
    { 64, 2 }, { 256, 1 }, { 2, 64 }, { 3, 100 }, { 16, 4 }, { 4, 16 }, { 1, 16 }, { 16, 8 }, { 100, 5 }, { 64, 64 }, { 33, 20 }, { 300, 200 }
};

static void small_textures(void)
{
    int i, j;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        for (j = 0; j < (int)SDL_arraysize(small_sizes); ++j) {
            const int w = small_sizes[j].x;
            const int h = small_sizes[j].y;
            SDL_Texture *texture = CreateTexture(formats[i], SDL_TEXTUREACCESS_STATIC, w, h);

            UpdateTexture(texture, 0, 0, w, h, 1);
            FillScreen(0, 0, 0);
            DrawTexture(texture);
            CheckTexture("static texture", formats[i], w, h);
            SDL_DestroyTexture(texture);
        }
    }
    DestroyRenderer();
}

/* Creates render targets until all other ones have to leave the video memory */
static void SpillTargets(SDL_Texture *big[2])
{
    int i;

    for (i = 0; i < 2; ++i) {
        big[i] = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 256, 512);
    }
}

static bool IsInVram(SDL_Texture *texture)
{
    return InVram(((PSP_TextureData *)texture->internal)->data);
}

static void small_render_targets(void)
{
    int i, j;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        for (j = 0; j < (int)SDL_arraysize(small_sizes); ++j) {
            const int w = small_sizes[j].x;
            const int h = small_sizes[j].y;
            SDL_Texture *texture = CreateTexture(formats[i], SDL_TEXTUREACCESS_TARGET, w, h);
            SDL_Texture *big[2];

            UpdateTexture(texture, 0, 0, w, h, 1);
            FillScreen(0, 0, 0);
            DrawTexture(texture);
            CHECK(IsInVram(texture));
            CheckTexture("render target", formats[i], w, h);

            FillScreen(0, 0, 0);
            CHECK(SDL_FlushRenderer(renderer));
            SpillTargets(big);
            CHECK(!IsInVram(texture));
            DrawTexture(texture);
            CheckTexture("render target in system memory", formats[i], w, h);

            /* This moves it back */
            FillScreen(0, 0, 0);
            CHECK(SDL_SetRenderTarget(renderer, texture));
            CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE));
            CHECK(SDL_RenderPoint(renderer, 0.0f, 0.0f));
            CHECK(SDL_SetRenderTarget(renderer, NULL));
            CHECK(IsInVram(texture));
            contents[0][0] = SDL_MapRGBA(SDL_GetPixelFormatDetails(formats[i]), NULL, 255, 255, 255, SDL_ALPHA_OPAQUE);
            DrawTexture(texture);
            CheckTexture("render target back in video memory", formats[i], w, h);

            SDL_DestroyTexture(big[0]);
            SDL_DestroyTexture(big[1]);
            SDL_DestroyTexture(texture);
        }
    }
    DestroyRenderer();
}

static void CheckUpdates(SDL_Texture *texture, const char *name)
{
    const int w = texture->w;
    const int h = texture->h;
    const SDL_Rect rects[] = {
        { 0, 0, w, h },
        { 3, 5, w / 2, h / 2 },
        { 0, h / 2 - 1, w, 2 },
        { w / 3, 0, 1, h },
        { w - 1, h - 1, 1, 1 },
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(rects); ++i) {
        UpdateTexture(texture, rects[i].x, rects[i].y, rects[i].w, rects[i].h, i + 2);
        DrawTexture(texture);
        CheckTexture(name, texture->format, w, h);
    }
}

/* The renderer changes the layout of the pixels when it draws a texture for the first time */
static void update_drawn_texture(void)
{
    static const SDL_Point sizes[] = { { 64, 64 }, { 40, 24 }, { 8, 16 }, { 300, 200 } };
    int i, j;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        for (j = 0; j < (int)SDL_arraysize(sizes); ++j) {
            const int w = sizes[j].x;
            const int h = sizes[j].y;
            SDL_Texture *texture;
            SDL_Texture *big[2];

            texture = CreateTexture(formats[i], SDL_TEXTUREACCESS_STATIC, w, h);
            UpdateTexture(texture, 0, 0, w, h, 1);
            FillScreen(0, 0, 0);
            DrawTexture(texture);
            CheckTexture("static texture", formats[i], w, h);
            CheckUpdates(texture, "static texture");
            SDL_DestroyTexture(texture);

            texture = CreateTexture(formats[i], SDL_TEXTUREACCESS_TARGET, w, h);
            UpdateTexture(texture, 0, 0, w, h, 1);
            SpillTargets(big);
            CHECK(!IsInVram(texture));
            FillScreen(0, 0, 0);
            CheckUpdates(texture, "render target in system memory");
            SDL_DestroyTexture(big[0]);
            SDL_DestroyTexture(big[1]);
            SDL_DestroyTexture(texture);
        }
    }
    DestroyRenderer();
}

static const RegressionCase cases[] = {
    { "small_textures", small_textures },
    { "small_render_targets", small_render_targets },
    { "update_drawn_texture", update_drawn_texture },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    REQUIRE(SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree));
    return RunRegressionCases(argc, argv, cases);
}
