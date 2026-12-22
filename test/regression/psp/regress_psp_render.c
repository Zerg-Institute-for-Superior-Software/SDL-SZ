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

/* Blocks that are freed while reuse_memory is true are used for the next allocations of the same size, the last one first */
static bool reuse_memory;
static Uint8 *free_blocks[256];
static int num_free_blocks;

static void *SDLCALL GuardedMalloc(size_t size)
{
    Uint8 *block = NULL;
    int i;

    for (i = num_free_blocks - 1; i >= 0; --i) {
        if (memcmp(free_blocks[i], &size, sizeof(size)) == 0) {
            block = free_blocks[i];
            --num_free_blocks;
            memmove(&free_blocks[i], &free_blocks[i + 1], (num_free_blocks - i) * sizeof(free_blocks[0]));
            break;
        }
    }
    if (!block) {
        block = (Uint8 *)malloc(HEADER_SIZE + size + GUARD_SIZE);
    }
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
        if (reuse_memory && num_free_blocks < (int)SDL_arraysize(free_blocks)) {
            free_blocks[num_free_blocks++] = block;
        } else {
            free(block);
        }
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

/* Destroys a texture and creates one with the same address */
static SDL_Texture *ReplaceTexture(SDL_Texture *texture, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h)
{
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Texture *result;

    CHECK(SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format));
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, access));
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w));
    CHECK(SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h));

    reuse_memory = true;
    SDL_DestroyTexture(texture);
    result = SDL_CreateTextureWithProperties(renderer, props);
    reuse_memory = false;
    REQUIRE(result == texture);
    CHECK(SDL_SetTextureBlendMode(result, SDL_BLENDMODE_NONE));
    CHECK(SDL_SetTextureScaleMode(result, SDL_SCALEMODE_NEAREST));

    while (num_free_blocks > 0) {
        free(free_blocks[--num_free_blocks]);
    }
    SDL_DestroyProperties(props);
    return result;
}

static void CheckColor(const char *name, u32 color, int w, int h)
{
    int wrong = 0;
    int x, y;

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const u32 pixel = FakePSP_ReadPixel(x, y) & 0x00FFFFFF;
            if (pixel != color && wrong++ == 0) {
                printf("%s: pixel %d,%d is 0x%06x, expected 0x%06x\n", name, x, y, (unsigned int)pixel, (unsigned int)color);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

static void replace_drawn_texture(void)
{
    static const SDL_TextureAccess accesses[] = { SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING, SDL_TEXTUREACCESS_TARGET };
    static const char *names[] = { "static texture", "streaming texture", "render target" };
    SDL_Texture *texture;
    int i, j;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(accesses); ++i) {
        for (j = 0; j < (int)SDL_arraysize(formats); ++j) {
            texture = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, 64, 64);
            UpdateTexture(texture, 0, 0, 64, 64, 1);
            DrawTexture(texture);
            CheckTexture("first texture", SDL_PIXELFORMAT_ABGR8888, 64, 64);

            texture = ReplaceTexture(texture, formats[j], accesses[i], 64, 64);
            UpdateTexture(texture, 0, 0, 64, 64, 2);
            DrawTexture(texture);
            CheckTexture(names[i], formats[j], 64, 64);

            texture = ReplaceTexture(texture, formats[j], accesses[i], 20, 30);
            UpdateTexture(texture, 0, 0, 20, 30, 3);
            DrawTexture(texture);
            CheckTexture(names[i], formats[j], 20, 30);
            SDL_DestroyTexture(texture);

            FillScreen(255, 0, 0);
            CHECK(SDL_FlushRenderer(renderer));
            CheckColor("rectangle after destroying the texture", GU_RGBA(255, 0, 0, 0), PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
        }
    }

    texture = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 64, 64);
    CHECK(SDL_SetRenderTarget(renderer, texture));
    FillScreen(0, 255, 0);
    CHECK(SDL_FlushRenderer(renderer));
    CheckColor("first render target", GU_RGBA(0, 255, 0, 0), 64, 64);

    texture = ReplaceTexture(texture, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 100, 100);
    CHECK(SDL_SetRenderTarget(renderer, texture));
    FillScreen(0, 0, 255);
    CHECK(SDL_FlushRenderer(renderer));
    CheckColor("second render target", GU_RGBA(0, 0, 255, 0), 100, 100);
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    DrawTexture(texture);
    CheckColor("second render target on the screen", GU_RGBA(0, 0, 255, 0), 100, 100);
    SDL_DestroyTexture(texture);
    DestroyRenderer();
}

/* Nothing else is drawn before and after the render target moves */
static void move_drawn_render_target(void)
{
    int i;

    CreateRenderer();
    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = CreateTexture(formats[i], SDL_TEXTUREACCESS_TARGET, 64, 64);
        SDL_Texture *big[2];

        UpdateTexture(texture, 0, 0, 64, 64, 1);
        DrawTexture(texture);
        CHECK(IsInVram(texture));
        CheckTexture("in video memory", formats[i], 64, 64);

        SpillTargets(big);
        CHECK(!IsInVram(texture));
        DrawTexture(texture);
        CheckTexture("moved to system memory", formats[i], 64, 64);

        CHECK(SDL_SetRenderTarget(renderer, texture));
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 255, SDL_ALPHA_OPAQUE));
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_SetRenderTarget(renderer, NULL));
        CHECK(IsInVram(texture));
        DrawTexture(texture);
        CheckColor("moved back to video memory", GU_RGBA(255, 0, 255, 0), 64, 64);

        SDL_DestroyTexture(big[0]);
        SDL_DestroyTexture(big[1]);
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer();
}

/* A new render target can also take the place of the current one */
static void move_current_render_target(void)
{
    SDL_Texture *texture;
    SDL_Texture *big[2];
    int i;

    CreateRenderer();
    for (i = 0; i < 2; ++i) {
        FillScreen(0, 0, 0);
        texture = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 64, 64);
        CHECK(SDL_SetRenderTarget(renderer, texture));
        FillScreen(255, 0, 0);
        CHECK(SDL_FlushRenderer(renderer));
        CheckColor("render target", GU_RGBA(255, 0, 0, 0), 64, 64);

        SpillTargets(big);
        CHECK(!IsInVram(texture));
        if (i == 0) {
            FillScreen(0, 255, 0);
            CHECK(SDL_FlushRenderer(renderer));
            CheckColor("render target after it was moved", GU_RGBA(0, 255, 0, 0), 64, 64);
            CHECK(SDL_SetRenderTarget(renderer, NULL));
            DrawTexture(texture);
            CheckColor("render target on the screen", GU_RGBA(0, 255, 0, 0), 64, 64);
        } else {
            CHECK(SDL_SetRenderTarget(renderer, NULL));
            DrawTexture(texture);
            CheckColor("render target on the screen", GU_RGBA(255, 0, 0, 0), 64, 64);
        }

        SDL_DestroyTexture(big[0]);
        SDL_DestroyTexture(big[1]);
        SDL_DestroyTexture(texture);
    }
    DestroyRenderer();
}

#define TRIANGLE_SIZE 200

/* Draws a triangle with a red, a green and a blue corner */
static void DrawTriangle(float alpha)
{
    SDL_Vertex vertices[3];

    SDL_zeroa(vertices);
    vertices[0].color.r = 1.0f;
    vertices[0].color.a = alpha;
    vertices[1].position.x = TRIANGLE_SIZE;
    vertices[1].color.g = 1.0f;
    vertices[1].color.a = alpha;
    vertices[2].position.y = TRIANGLE_SIZE;
    vertices[2].color.b = 1.0f;
    vertices[2].color.a = alpha;
    CHECK(SDL_RenderGeometry(renderer, NULL, vertices, 3, NULL, 0));
    CHECK(SDL_FlushRenderer(renderer));
}

static void CheckTriangle(const char *name, float alpha, u32 background)
{
    int wrong = 0;
    int x, y, i;

    for (y = 0; y < TRIANGLE_SIZE; ++y) {
        for (x = 0; x < TRIANGLE_SIZE - 1 - y; ++x) {
            const u32 pixel = FakePSP_ReadPixel(x, y);
            float corners[3];

            corners[1] = ((float)x + 0.5f) / TRIANGLE_SIZE;
            corners[2] = ((float)y + 0.5f) / TRIANGLE_SIZE;
            corners[0] = 1.0f - corners[1] - corners[2];
            for (i = 0; i < 3; ++i) {
                const float value = (float)((pixel >> (i * 8)) & 0xFF);
                const float old_value = (float)((background >> (i * 8)) & 0xFF);
                const float expected = 255.0f * corners[i] * alpha + old_value * (1.0f - alpha);

                if (SDL_fabsf(value - expected) > 2.0f && wrong++ == 0) {
                    printf("%s: channel %d of pixel %d,%d is %g, expected %g\n", name, i, x, y, value, expected);
                }
            }
        }
    }
    CHECK_INT(wrong, 0);
}

/* Geometry without a texture must not use the state of the last command, or change it for the next one */
static void untextured_geometry(void)
{
    const u32 background = GU_RGBA(40, 80, 120, 0);
    SDL_Texture *texture;

    CreateRenderer();
    texture = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, 64, 64);
    UpdateTexture(texture, 0, 0, 64, 64, 1);

    printf("opaque triangle after a texture\n");
    CHECK(SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE));
    DrawTexture(texture);
    DrawTriangle(1.0f);
    CheckTriangle("opaque triangle", 1.0f, background);

    printf("translucent triangle after an opaque rectangle\n");
    FillScreen(40, 80, 120);
    CHECK(SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND));
    DrawTriangle(0.5f);
    CheckTriangle("translucent triangle", 0.5f, background);

    printf("opaque rectangle after the triangle\n");
    CHECK(SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE));
    FillScreen(40, 80, 120);
    CHECK(SDL_FlushRenderer(renderer));
    CheckColor("rectangle", background, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);

    printf("texture after a triangle\n");
    DrawTriangle(1.0f);
    CheckTriangle("opaque triangle", 1.0f, background);
    DrawTexture(texture);
    CheckTexture("texture", SDL_PIXELFORMAT_ABGR8888, 64, 64);

    printf("translucent rectangle after an opaque triangle\n");
    FillScreen(0, 0, 0);
    DrawTriangle(1.0f);
    CHECK(SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND));
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 0));
    CHECK(SDL_RenderFillRect(renderer, NULL));
    CHECK(SDL_FlushRenderer(renderer));
    CheckTriangle("invisible rectangle", 1.0f, background);
    DestroyRenderer();
}

/* Everything is black, except for this rectangle */
static void CheckVisible(const char *name, const SDL_Rect *visible, int w, int h)
{
    int wrong = 0;
    int x, y;

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const SDL_Point point = { x, y };
            const u32 pixel = FakePSP_ReadPixel(x, y) & 0x00FFFFFF;
            const u32 color = SDL_PointInRect(&point, visible) ? 0x00FFFFFF : 0;

            if (pixel != color && wrong++ == 0) {
                printf("%s: pixel %d,%d is 0x%06x, expected 0x%06x\n", name, x, y, (unsigned int)pixel, (unsigned int)color);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

/* Fills an area that is much larger than all targets and viewports. The rectangle is relative to the viewport. */
static void FillEverything(void)
{
    static const SDL_FRect rect = { -600.0f, -600.0f, 1500.0f, 1500.0f };

    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE));
    CHECK(SDL_RenderFillRect(renderer, &rect));
    CHECK(SDL_FlushRenderer(renderer));
}

static void ResetView(void)
{
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    CHECK(SDL_SetRenderClipRect(renderer, NULL));
    FillScreen(0, 0, 0);
}

#define NO_RECT { 0, 0, -1, -1 }

/* The clip rectangle is relative to the viewport, and only what is in both of them and in the target is visible */
static void clip_rect(void)
{
    static const struct
    {
        const char *name;
        SDL_Rect viewport;
        SDL_Rect clip;
        SDL_Rect visible;
    } tests[] = {
        { "nothing set", NO_RECT, NO_RECT, { 0, 0, 480, 272 } },
        { "clip", NO_RECT, { 20, 30, 50, 40 }, { 20, 30, 50, 40 } },
        { "clip over the left and top edges", NO_RECT, { -5, -10, 50, 40 }, { 0, 0, 45, 30 } },
        { "clip over the right and bottom edges", NO_RECT, { 450, 250, 100, 90 }, { 450, 250, 30, 22 } },
        { "very large clip", NO_RECT, { 0, 0, 100000, 100000 }, { 0, 0, 480, 272 } },
        { "clip outside of the target", NO_RECT, { 500, 10, 20, 20 }, { 0, 0, 0, 0 } },
        { "empty clip", NO_RECT, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
        { "empty clip in the target", NO_RECT, { 10, 10, 0, 20 }, { 0, 0, 0, 0 } },
        { "viewport", { 100, 50, 80, 60 }, NO_RECT, { 100, 50, 80, 60 } },
        { "viewport at 0,0", { 0, 0, 80, 60 }, NO_RECT, { 0, 0, 80, 60 } },
        { "viewport over the left and top edges", { -30, -20, 100, 100 }, NO_RECT, { 0, 0, 70, 80 } },
        { "viewport over the right and bottom edges", { 440, 240, 300, 100 }, NO_RECT, { 440, 240, 40, 32 } },
        { "viewport outside of the target", { 10, 300, 50, 50 }, NO_RECT, { 0, 0, 0, 0 } },
        { "clip in the viewport", { 100, 50, 80, 60 }, { 10, 15, 30, 20 }, { 110, 65, 30, 20 } },
        { "clip as large as the viewport", { 100, 50, 80, 60 }, { 0, 0, 80, 60 }, { 100, 50, 80, 60 } },
        { "clip over the right edge of the viewport", { 100, 50, 80, 60 }, { 10, 10, 120, 30 }, { 110, 60, 70, 30 } },
        { "clip over the bottom edge of the viewport", { 100, 50, 80, 60 }, { 10, 10, 30, 51 }, { 110, 60, 30, 50 } },
        { "clip over the edges of a viewport at 0,0", { 0, 0, 50, 50 }, { 10, 10, 100, 100 }, { 10, 10, 40, 40 } },
        { "clip larger than the viewport", { 100, 50, 80, 60 }, { -5, -5, 200, 200 }, { 100, 50, 80, 60 } },
        { "clip right of the viewport", { 100, 50, 80, 60 }, { 90, 10, 20, 20 }, { 0, 0, 0, 0 } },
        { "clip left of the viewport", { 100, 50, 80, 60 }, { -50, 10, 20, 20 }, { 0, 0, 0, 0 } },
        { "empty clip in the viewport", { 100, 50, 80, 60 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    };
    static const SDL_Rect small_target = { 0, 0, 120, 70 };
    SDL_Texture *neighbor, *target;
    int i;

    CreateRenderer();
    /* This is behind the screen in the video memory */
    neighbor = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 128, 64);
    target = CreateTexture(SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, small_target.w, small_target.h);
    UpdateTexture(neighbor, 0, 0, 128, 64, 1);
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        const SDL_Rect *viewport = (tests[i].viewport.w >= 0) ? &tests[i].viewport : NULL;
        const SDL_Rect *clip = (tests[i].clip.w >= 0) ? &tests[i].clip : NULL;
        SDL_Rect visible;

        ResetView();
        CHECK(SDL_SetRenderViewport(renderer, viewport));
        CHECK(SDL_SetRenderClipRect(renderer, clip));
        FillEverything();
        CheckVisible(tests[i].name, &tests[i].visible, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_SetRenderClipRect(renderer, NULL));

        CHECK(SDL_SetRenderTarget(renderer, target));
        ResetView();
        CHECK(SDL_SetRenderViewport(renderer, viewport));
        CHECK(SDL_SetRenderClipRect(renderer, clip));
        FillEverything();
        SDL_GetRectIntersection(&tests[i].visible, &small_target, &visible);
        CheckVisible(tests[i].name, &visible, small_target.w, small_target.h);
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        CHECK(SDL_SetRenderTarget(renderer, NULL));
    }
    ResetView();
    DrawTexture(neighbor);
    CheckTexture("texture behind the screen", SDL_PIXELFORMAT_ABGR8888, 128, 64);
    DestroyRenderer();
}

static void remove_clip_rect(void)
{
    static const SDL_Rect viewport = { 100, 50, 80, 60 };
    static const SDL_Rect clip = { 10, 10, 20, 30 };
    static const SDL_Rect clip_in_target = { 110, 60, 20, 30 };
    static const SDL_Rect everything = { 0, 0, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT };
    int i;

    CreateRenderer();
    for (i = 0; i < 2; ++i) {
        ResetView();
        CHECK(SDL_SetRenderViewport(renderer, &viewport));
        CHECK(SDL_SetRenderClipRect(renderer, &clip));
        FillEverything();
        CheckVisible("clip in the viewport", &clip_in_target, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        FillEverything();
        CheckVisible("viewport after removing the clip", &viewport, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        FillEverything();
        CheckVisible("nothing set", &everything, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);

        ResetView();
        CHECK(SDL_SetRenderClipRect(renderer, &clip));
        FillEverything();
        CheckVisible("clip", &clip, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        FillEverything();
        CheckVisible("nothing set", &everything, PSP_SCREEN_WIDTH, PSP_SCREEN_HEIGHT);
    }
    DestroyRenderer();
}

static const RegressionCase cases[] = {
    { "small_textures", small_textures },
    { "small_render_targets", small_render_targets },
    { "update_drawn_texture", update_drawn_texture },
    { "replace_drawn_texture", replace_drawn_texture },
    { "move_drawn_render_target", move_drawn_render_target },
    { "move_current_render_target", move_current_render_target },
    { "untextured_geometry", untextured_geometry },
    { "clip_rect", clip_rect },
    { "remove_clip_rect", remove_clip_rect },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    REQUIRE(SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree));
    return RunRegressionCases(argc, argv, cases);
}
