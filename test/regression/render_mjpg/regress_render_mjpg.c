/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* MJPG images are decoded to NV12 if the renderer supports that format. The software
 * renderer doesn't and the others need a GPU, so NV12 is added to the software renderer
 * and these tests look at the pixels that the backend gets.
 */
#include "SDL_internal.h"
#include "render/SDL_sysrender.h"

#include "regression.h"

/* An image with 4:2:0 subsampling and a size of up to 16x16 pixels, which all have the same color */
#define JPEG_Y  192
#define JPEG_U  64
#define JPEG_V  192
#define JPEG_HEIGHT_OFFSET  77
#define JPEG_WIDTH_OFFSET   79

static const Uint8 jpeg_data[] = {
    0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10,
    0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x00, 0x03, 0x11, 0x00, 0xFF, 0xC4, 0x00, 0x15, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07,
    0x00, 0xFF, 0xC4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x00,
    0x03, 0x00, 0x00, 0x3F, 0x00, 0x40, 0x49, 0x0F, 0xC8, 0x0F, 0xFF, 0xD9
};

/* Every block of memory knows its size and has some space after it, so that an overflow is harmless */
#define GUARD_SIZE 4096
#define GUARD_BYTE 0xC5

typedef union
{
    size_t size;
    Uint8 alignment[32];
} BlockHeader;

static void *SDLCALL GuardedMalloc(size_t size)
{
    BlockHeader *block = (BlockHeader *)malloc(sizeof(*block) + size + GUARD_SIZE);
    if (!block) {
        return NULL;
    }
    block->size = size;
    memset((Uint8 *)(block + 1) + size, GUARD_BYTE, GUARD_SIZE);
    return block + 1;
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
        free((BlockHeader *)mem - 1);
    }
}

static void *SDLCALL GuardedRealloc(void *mem, size_t size)
{
    void *new_mem = GuardedMalloc(size);
    if (new_mem && mem) {
        memcpy(new_mem, mem, SDL_min(size, ((BlockHeader *)mem - 1)->size));
        GuardedFree(mem);
    }
    return new_mem;
}

static bool (*RealUpdateTexture)(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch);
static int num_updates;

/* Checks the pixels of static textures, which come from a temporary buffer */
static bool CheckedUpdateTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch)
{
    ++num_updates;
    if (texture->format != SDL_PIXELFORMAT_NV12) {
        return RealUpdateTexture(renderer, texture, rect, pixels, pitch);
    }

    const Uint8 *luma = (const Uint8 *)pixels;
    const Uint8 *chroma = luma + (size_t)pitch * rect->h;
    const int chroma_pitch = 2 * ((pitch + 1) / 2);
    const int chroma_w = (rect->w + 1) / 2;
    const int chroma_h = (rect->h + 1) / 2;
    const size_t size = ((const BlockHeader *)pixels - 1)->size;
    int x, y, wrong_luma = 0, wrong_chroma = 0, changed_guard = 0;

    printf("%dx%d pixels with a pitch of %d in a buffer of %d bytes\n", rect->w, rect->h, pitch, (int)size);
    CHECK(pitch >= rect->w);
    CHECK(size >= (size_t)pitch * rect->h + (size_t)chroma_pitch * chroma_h);
    for (x = 0; x < GUARD_SIZE; ++x) {
        changed_guard += (luma[size + x] != GUARD_BYTE);
    }
    CHECK_INT(changed_guard, 0);

    for (y = 0; y < rect->h; ++y) {
        for (x = 0; x < rect->w; ++x) {
            wrong_luma += (luma[y * pitch + x] != JPEG_Y);
        }
    }
    for (y = 0; y < chroma_h; ++y) {
        for (x = 0; x < chroma_w; ++x) {
            wrong_chroma += (chroma[y * chroma_pitch + 2 * x] != JPEG_U);
            wrong_chroma += (chroma[y * chroma_pitch + 2 * x + 1] != JPEG_V);
        }
    }
    CHECK_INT(wrong_luma, 0);
    CHECK_INT(wrong_chroma, 0);
    return true;
}

static SDL_Renderer *CreateTestRenderer(SDL_Surface **surface, bool nv12)
{
    SDL_Renderer *renderer;

    *surface = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(*surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(*surface);
    if (!renderer) {
        SKIP("SDL was built without the software renderer");
    }
    if (nv12) {
        REQUIRE(SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_NV12));
    }
    RealUpdateTexture = renderer->UpdateTexture;
    REQUIRE(RealUpdateTexture != NULL);
    renderer->UpdateTexture = CheckedUpdateTexture;
    return renderer;
}

static SDL_Texture *CreateMJPGTexture(SDL_Renderer *renderer, SDL_TextureAccess access, int w, int h, SDL_PixelFormat native_format)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_MJPG, access, w, h);
    REQUIRE(texture != NULL);
    REQUIRE(texture->native != NULL);
    if (native_format) {
        REQUIRE(texture->native->format == native_format);
    }
    return texture;
}

/* The buffer for the pixels of a static NV12 texture has room for the chroma samples */
static void nv12_buffer(void)
{
    const SDL_Point sizes[] = { { 16, 16 }, { 13, 15 }, { 8, 3 }, { 1, 1 } };
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree));
    renderer = CreateTestRenderer(&surface, true);
    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        SDL_Texture *texture = CreateMJPGTexture(renderer, SDL_TEXTUREACCESS_STATIC, sizes[i].x, sizes[i].y, SDL_PIXELFORMAT_NV12);
        Uint8 jpeg[sizeof(jpeg_data)];

        memcpy(jpeg, jpeg_data, sizeof(jpeg));
        jpeg[JPEG_HEIGHT_OFFSET] = (Uint8)sizes[i].y;
        jpeg[JPEG_WIDTH_OFFSET] = (Uint8)sizes[i].x;
        num_updates = 0;
        CHECK(SDL_UpdateTexture(texture, NULL, jpeg, (int)sizeof(jpeg)));
        CHECK_INT(num_updates, 1);
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

/* An update with an image that can't be decoded fails, and nothing is uploaded */
static void broken_images(void)
{
    const SDL_TextureAccess access[] = { SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING };
    Uint8 broken[sizeof(jpeg_data)];
    Uint8 small[sizeof(jpeg_data)];
    int i, j;

    REQUIRE(SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree));

    /* The start of a JPEG file is missing */
    memcpy(broken, jpeg_data, sizeof(broken));
    broken[0] = 0;

    /* The image doesn't have the size of the texture */
    memcpy(small, jpeg_data, sizeof(small));
    small[JPEG_HEIGHT_OFFSET] = 8;

    for (i = 0; i < 2; ++i) {
        SDL_Surface *surface;
        SDL_Renderer *renderer = CreateTestRenderer(&surface, i == 1);

        for (j = 0; j < (int)SDL_arraysize(access); ++j) {
            SDL_Texture *texture = CreateMJPGTexture(renderer, access[j], 16, 16, i == 1 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_UNKNOWN);
            const int updates = (access[j] == SDL_TEXTUREACCESS_STATIC) ? 1 : 0;

            printf("%s texture, decoded to %s\n", updates ? "static" : "streaming", SDL_GetPixelFormatName(texture->native->format));
            num_updates = 0;
            CHECK(SDL_UpdateTexture(texture, NULL, jpeg_data, (int)sizeof(jpeg_data)));
            CHECK_INT(num_updates, updates);

            SDL_ClearError();
            CHECK(!SDL_UpdateTexture(texture, NULL, broken, (int)sizeof(broken)));
            CHECK(*SDL_GetError() != '\0');

            SDL_ClearError();
            CHECK(!SDL_UpdateTexture(texture, NULL, small, (int)sizeof(small)));
            CHECK(*SDL_GetError() != '\0');

            CHECK_INT(num_updates, updates);
            SDL_DestroyTexture(texture);
        }
        SDL_DestroyRenderer(renderer);
        SDL_DestroySurface(surface);
    }
}

static const RegressionCase cases[] = {
    { "nv12_buffer", nv12_buffer },
    { "broken_images", broken_images },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
#ifdef SDL_DISABLE_STB
    SKIP("SDL was built without STB image support");
#endif
    return RunRegressionCases(argc, argv, cases);
}
