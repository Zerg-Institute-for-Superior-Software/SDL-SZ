/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the Direct3D renderers. They draw into a hidden window. */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"
#include "render/SDL_sysrender.h"
#include "video/SDL_surface_c.h"

#include "regression.h"

/* The window and the textures of the upload tests have this size */
#define IMAGE_W 64
#define IMAGE_H 64

static SDL_Window *window;
static SDL_Renderer *renderer;

static void OpenRenderer(const char *driver)
{
    /* Direct3D needs a window handle, which the dummy driver doesn't have */
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D11_WARP, "1");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("", IMAGE_W, IMAGE_H, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) {
        printf("%s: %s\n", driver, SDL_GetError());
        SKIP("the renderer is not available");
    }
}

static void CloseRenderer(void)
{
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    renderer = NULL;
    window = NULL;
}

/* Allocates memory that ends where an unreadable page starts */
static Uint8 *AllocateGuarded(size_t size)
{
    const size_t page = 4096;
    const size_t used = (size + page - 1) / page * page;
    DWORD old_protection;
    Uint8 *memory = (Uint8 *)VirtualAlloc(NULL, used + page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    REQUIRE(memory != NULL);
    REQUIRE(VirtualProtect(memory + used, page, PAGE_NOACCESS, &old_protection));
    return memory + used - size;
}

/* An image with 4:2:0 chroma, the reference for what a texture should show */
typedef struct YUVImage
{
    Uint8 y[IMAGE_H][IMAGE_W];
    Uint8 u[IMAGE_H / 2][IMAGE_W / 2];
    Uint8 v[IMAGE_H / 2][IMAGE_W / 2];
} YUVImage;

static YUVImage *CreateImage(Uint64 seed)
{
    YUVImage *image = (YUVImage *)SDL_malloc(sizeof(*image));
    Uint8 *bytes = (Uint8 *)image;
    size_t i;

    REQUIRE(image != NULL);
    for (i = 0; i < sizeof(*image); ++i) {
        bytes[i] = (Uint8)(64 + SDL_rand_r(&seed, 128));
    }
    return image;
}

static void CopyPart(YUVImage *dst, const YUVImage *src, const SDL_Rect *rect)
{
    int x, y;

    for (y = rect->y; y < rect->y + rect->h; ++y) {
        for (x = rect->x; x < rect->x + rect->w; ++x) {
            dst->y[y][x] = src->y[y][x];
        }
    }
    for (y = rect->y / 2; y < rect->y / 2 + (rect->h + 1) / 2; ++y) {
        for (x = rect->x / 2; x < rect->x / 2 + (rect->w + 1) / 2; ++x) {
            dst->u[y][x] = src->u[y][x];
            dst->v[y][x] = src->v[y][x];
        }
    }
}

static bool HasInterleavedChroma(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_NV12 || format == SDL_PIXELFORMAT_NV21;
}

/* Writes a part of the image the way SDL_UpdateTexture() expects it, and returns the number of bytes */
static size_t PackPart(const YUVImage *image, SDL_PixelFormat format, const SDL_Rect *rect, Uint8 *pixels, int pitch)
{
    const int chroma_w = (rect->w + 1) / 2;
    const int chroma_h = (rect->h + 1) / 2;
    const int chroma_pitch = (pitch + 1) / 2;
    const bool swapped = (format == SDL_PIXELFORMAT_YV12 || format == SDL_PIXELFORMAT_NV21);
    const Uint8 *plane1 = swapped ? &image->v[0][0] : &image->u[0][0];
    const Uint8 *plane2 = swapped ? &image->u[0][0] : &image->v[0][0];
    Uint8 *dst = pixels;
    int x, y;

    plane1 += (rect->y / 2) * (IMAGE_W / 2) + rect->x / 2;
    plane2 += (rect->y / 2) * (IMAGE_W / 2) + rect->x / 2;

    for (y = 0; y < rect->h; ++y) {
        SDL_memcpy(dst, &image->y[rect->y + y][rect->x], rect->w);
        dst += pitch;
    }
    if (HasInterleavedChroma(format)) {
        for (y = 0; y < chroma_h; ++y) {
            for (x = 0; x < chroma_w; ++x) {
                dst[x * 2 + 0] = plane1[y * (IMAGE_W / 2) + x];
                dst[x * 2 + 1] = plane2[y * (IMAGE_W / 2) + x];
            }
            dst += chroma_pitch * 2;
        }
    } else {
        for (y = 0; y < chroma_h; ++y) {
            SDL_memcpy(dst, plane1 + y * (IMAGE_W / 2), chroma_w);
            dst += chroma_pitch;
        }
        for (y = 0; y < chroma_h; ++y) {
            SDL_memcpy(dst, plane2 + y * (IMAGE_W / 2), chroma_w);
            dst += chroma_pitch;
        }
    }
    return dst - pixels;
}

/* Creates a texture that shows the image */
static SDL_Texture *CreateImageTexture(const YUVImage *image, SDL_PixelFormat format)
{
    const SDL_Rect all = { 0, 0, IMAGE_W, IMAGE_H };
    Uint8 *pixels = (Uint8 *)SDL_malloc(sizeof(*image));
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING, IMAGE_W, IMAGE_H);

    REQUIRE(texture != NULL);
    REQUIRE(pixels != NULL);
    REQUIRE(PackPart(image, format, &all, pixels, IMAGE_W) == sizeof(*image));
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, IMAGE_W));
    REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
    SDL_free(pixels);
    return texture;
}

/* Returns the pixels of the current render target */
static SDL_Surface *ReadPixels(void)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
    SDL_Surface *converted;

    if (!surface) {
        printf("SDL_RenderReadPixels(): %s\n", SDL_GetError());
    }
    REQUIRE(surface != NULL);
    converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(converted != NULL);
    SDL_DestroySurface(surface);
    return converted;
}

static Uint32 GetSurfacePixel(SDL_Surface *surface, int x, int y)
{
    const Uint8 *row = (const Uint8 *)surface->pixels + y * surface->pitch;

    return ((const Uint32 *)row)[x] & 0xFFFFFF;
}

static SDL_Surface *DrawTexture(SDL_Texture *texture)
{
    const SDL_FRect rect = { 0.0f, 0.0f, (float)texture->w, (float)texture->h };

    REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
    REQUIRE(SDL_RenderClear(renderer));
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, &rect));
    return ReadPixels();
}

/* Counts the pixels where the texture doesn't show the image */
static int CountDifferences(SDL_Texture *texture, const YUVImage *image)
{
    SDL_Texture *reference = CreateImageTexture(image, texture->format);
    SDL_Surface *actual = DrawTexture(texture);
    SDL_Surface *expected = DrawTexture(reference);
    int differences = 0;
    int x, y;

    for (y = 0; y < IMAGE_H; ++y) {
        for (x = 0; x < IMAGE_W; ++x) {
            if (GetSurfacePixel(actual, x, y) != GetSurfacePixel(expected, x, y)) {
                if (!differences) {
                    printf("first difference at %d,%d: %06x instead of %06x\n", x, y,
                           (unsigned int)GetSurfacePixel(actual, x, y), (unsigned int)GetSurfacePixel(expected, x, y));
                }
                ++differences;
            }
        }
    }
    SDL_DestroySurface(actual);
    SDL_DestroySurface(expected);
    SDL_DestroyTexture(reference);
    return differences;
}

/* Updates a part of a texture in the two ways that SDL has, and checks that exactly this part changes */
static void CheckPartialUpdate(SDL_PixelFormat format, int x, int y, int w, int h)
{
    const SDL_Rect rect = { x, y, w, h };
    const int chroma_w = (w + 1) / 2;
    const int chroma_size = chroma_w * ((h + 1) / 2);
    const size_t size = (size_t)w * h + 2 * chroma_size;
    const bool swapped = (format == SDL_PIXELFORMAT_YV12);
    YUVImage *image = CreateImage(1);
    YUVImage *changed = CreateImage(2);
    Uint8 *pixels = AllocateGuarded(size);
    const Uint8 *plane1 = pixels + w * h;
    const Uint8 *plane2 = plane1 + chroma_size;
    SDL_Texture *texture1 = CreateImageTexture(image, format);
    SDL_Texture *texture2 = CreateImageTexture(image, format);

    printf("%s %d,%d %dx%d\n", SDL_GetPixelFormatName(format), x, y, w, h);
    fflush(stdout);

    REQUIRE(PackPart(changed, format, &rect, pixels, w) == size);
    CopyPart(image, changed, &rect);

    CHECK(SDL_UpdateTexture(texture1, &rect, pixels, w));
    CHECK_INT(CountDifferences(texture1, image), 0);

    if (HasInterleavedChroma(format)) {
        CHECK(SDL_UpdateNVTexture(texture2, &rect, pixels, w, plane1, chroma_w * 2));
    } else {
        CHECK(SDL_UpdateYUVTexture(texture2, &rect, pixels, w,
                                   swapped ? plane2 : plane1, chroma_w, swapped ? plane1 : plane2, chroma_w));
    }
    CHECK_INT(CountDifferences(texture2, image), 0);

    SDL_DestroyTexture(texture1);
    SDL_DestroyTexture(texture2);
    SDL_free(image);
    SDL_free(changed);
}

/* The second chroma plane was written one row too low, and past its end at the bottom of the texture */
static void d3d9_update_odd_row(void)
{
    OpenRenderer("direct3d");
    CheckPartialUpdate(SDL_PIXELFORMAT_IYUV, 0, 8, IMAGE_W, 6);
    CheckPartialUpdate(SDL_PIXELFORMAT_IYUV, 0, 9, IMAGE_W, 6);
    CheckPartialUpdate(SDL_PIXELFORMAT_YV12, 0, 9, IMAGE_W, 6);
    CheckPartialUpdate(SDL_PIXELFORMAT_YV12, 11, 13, 9, 7);
    CheckPartialUpdate(SDL_PIXELFORMAT_IYUV, 0, 1, IMAGE_W, IMAGE_H - 1);
    CloseRenderer();
}

/* The chroma of a part was written at twice its position */
static void d3d12_update_nv12_position(void)
{
    OpenRenderer("direct3d12");
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 0, 0, 16, 16);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 4, 6, 8, 10);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV21, 0, 20, IMAGE_W, 4);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 48, 0, 16, 16);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 48, 48, 16, 16);
    CloseRenderer();
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "d3d9_update_odd_row", d3d9_update_odd_row },
        { "d3d12_update_nv12_position", d3d12_update_nv12_position },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
