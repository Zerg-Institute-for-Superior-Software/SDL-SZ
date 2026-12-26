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
#include "video/directx/SDL_d3d12.h"
#include <d3d9.h>
#include <d3d11.h>
#ifdef HAVE_DXGI1_6_H
#include <dxgi1_6.h>
#endif
#include <winternl.h>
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

static void Clear(Uint8 r, Uint8 g, Uint8 b)
{
    SDL_SetRenderDrawColor(renderer, r, g, b, 255);
    SDL_RenderClear(renderer);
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
    Uint8 *luma = AllocateGuarded((size_t)w * h);
    const Uint8 *plane1 = pixels + w * h;
    const Uint8 *plane2 = plane1 + chroma_size;
    SDL_Texture *texture1 = CreateImageTexture(image, format);
    SDL_Texture *texture2 = CreateImageTexture(image, format);

    printf("%s %d,%d %dx%d\n", SDL_GetPixelFormatName(format), x, y, w, h);
    fflush(stdout);

    REQUIRE(PackPart(changed, format, &rect, pixels, w) == size);
    SDL_memcpy(luma, pixels, (size_t)w * h);
    CopyPart(image, changed, &rect);

    CHECK(SDL_UpdateTexture(texture1, &rect, pixels, w));
    CHECK_INT(CountDifferences(texture1, image), 0);

    if (HasInterleavedChroma(format)) {
        CHECK(SDL_UpdateNVTexture(texture2, &rect, luma, w, plane1, chroma_w * 2));
    } else {
        CHECK(SDL_UpdateYUVTexture(texture2, &rect, luma, w,
                                   swapped ? plane2 : plane1, chroma_w, swapped ? plane1 : plane2, chroma_w));
    }
    CHECK_INT(CountDifferences(texture2, image), 0);

    SDL_DestroyTexture(texture1);
    SDL_DestroyTexture(texture2);
    SDL_free(image);
    SDL_free(changed);
}

/* Removes the device, like a driver update does */
static void LoseD3D12Device(void)
{
    static const GUID iid = { 0x8b4f173b, 0x2fea, 0x4b80, { 0x8f, 0x58, 0x43, 0x07, 0x19, 0x1a, 0xb9, 0x5d } };
    ID3D12Device *device = (ID3D12Device *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D12_DEVICE_POINTER, NULL);
    ID3D12Device5 *device5 = NULL;

    REQUIRE(device != NULL);
    if (FAILED(ID3D12Device_QueryInterface(device, &iid, (void **)&device5))) {
        SKIP("this version of Windows can't remove a device");
    }
    ID3D12Device5_RemoveDevice(device5);
    ID3D12Device5_Release(device5);
    REQUIRE(FAILED(ID3D12Device_GetDeviceRemovedReason(device)));
}

/* Removes the software device with a copy from far outside of a texture */
static void LoseD3D11Device(void)
{
    ID3D11Device *device = (ID3D11Device *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, NULL);
    const D3D11_BOX box = { 0, 0, 0, 100000, 100000, 1 };
    ID3D11DeviceContext *context = NULL;
    ID3D11Texture2D *src = NULL;
    ID3D11Texture2D *dst = NULL;
    D3D11_TEXTURE2D_DESC desc;
    D3D11_MAPPED_SUBRESOURCE mapped;

    REQUIRE(device != NULL);
    SDL_zero(desc);
    desc.Width = 16;
    desc.Height = 16;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    REQUIRE(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &src)));
    desc.Width = 4096;
    desc.Height = 4096;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    REQUIRE(SUCCEEDED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &dst)));

    ID3D11Device_GetImmediateContext(device, &context);
    ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)dst, 0, 0, 0, 0, (ID3D11Resource *)src, 0, &box);
    if (SUCCEEDED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)dst, 0, D3D11_MAP_READ, 0, &mapped))) {
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)dst, 0);
    }
    ID3D11Texture2D_Release(src);
    ID3D11Texture2D_Release(dst);
    ID3D11DeviceContext_Release(context);

    if (SUCCEEDED(ID3D11Device_GetDeviceRemovedReason(device))) {
        SKIP("the device couldn't be removed");
    }
}

/* Returns SDL_EVENT_RENDER_DEVICE_RESET or SDL_EVENT_RENDER_DEVICE_LOST if there was exactly one such event */
static Uint32 GetDeviceEvent(void)
{
    SDL_Event event;
    Uint32 type = 0;
    int count = 0;

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_RENDER_DEVICE_RESET || event.type == SDL_EVENT_RENDER_DEVICE_LOST) {
            type = event.type;
            ++count;
        }
    }
    return (count == 1) ? type : 0;
}

/* Presents the frame in which the device was lost, and checks that the renderer works again */
static void CheckRecovery(void)
{
    SDL_Surface *surface;

    SDL_RenderPresent(renderer);
    CHECK_INT(GetDeviceEvent(), SDL_EVENT_RENDER_DEVICE_RESET);

    Clear(0, 0, 255);
    SDL_RenderPresent(renderer);
    Clear(255, 0, 0);
    surface = ReadPixels();
    CHECK_INT(GetSurfacePixel(surface, 3, 3), 0xFF0000);
    SDL_DestroySurface(surface);
    CHECK_INT(GetDeviceEvent(), 0);
}

/* Memory functions that put the pixel buffer of a locked YUV texture in front of an unreadable page */
static SDL_malloc_func original_malloc;
static SDL_free_func original_free;
static void *guarded_buffer;
static bool guard_buffer;

static void *SDLCALL GuardingMalloc(size_t size)
{
    if (guard_buffer && size == sizeof(YUVImage)) {
        guard_buffer = false;
        guarded_buffer = AllocateGuarded(size);
        return guarded_buffer;
    }
    return original_malloc(size);
}

static void SDLCALL GuardingFree(void *mem)
{
    if (!mem || mem != guarded_buffer) {
        original_free(mem);
    }
}

/* Locks parts of a texture one after another, and checks that exactly these parts change */
static void CheckPartialLocks(SDL_PixelFormat format)
{
    static const SDL_Rect rects[] = {
        { IMAGE_W / 2, 0, IMAGE_W / 2, IMAGE_H },
        { 0, 0, IMAGE_W, IMAGE_H },
        { 0, 16, IMAGE_W, 8 },
        { 4, 40, 10, 6 },
        { 21, 33, 7, 5 },
        { 48, 48, 16, 16 },
        { 0, 0, IMAGE_W, IMAGE_H }
    };
    YUVImage *image = CreateImage(1);
    SDL_Texture *texture = CreateImageTexture(image, format);
    int i;

    for (i = 0; i < SDL_arraysize(rects); ++i) {
        YUVImage *changed = CreateImage(2 + i);
        void *pixels = NULL;
        int pitch = 0;

        printf("%s %d,%d %dx%d\n", SDL_GetPixelFormatName(format), rects[i].x, rects[i].y, rects[i].w, rects[i].h);
        fflush(stdout);
        guard_buffer = (i == 0);
        REQUIRE(SDL_LockTexture(texture, &rects[i], &pixels, &pitch));
        REQUIRE(!guard_buffer);
        PackPart(changed, format, &rects[i], (Uint8 *)pixels, pitch);
        SDL_UnlockTexture(texture);
        CopyPart(image, changed, &rects[i]);
        CHECK_INT(CountDifferences(texture, image), 0);
        SDL_free(changed);
    }
    SDL_DestroyTexture(texture);
    SDL_free(image);
}

static void SetGuardingMemoryFunctions(void)
{
    SDL_calloc_func original_calloc;
    SDL_realloc_func original_realloc;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(GuardingMalloc, original_calloc, original_realloc, GuardingFree));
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

/* Draws a texture with an odd size and a single color, magnified and filtered */
static void CheckOddSizeEdges(SDL_PixelFormat format)
{
    Uint8 *luma = AllocateGuarded(5 * 5);
    Uint8 *chroma = AllocateGuarded(6 * 3);
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING, 5, 5);
    SDL_Surface *surface;
    int x, y;
    int differences = 0;

    REQUIRE(texture != NULL);
    SDL_memset(luma, 200, 5 * 5);
    SDL_memset(chroma, 128, 6 * 3);
    CHECK(SDL_UpdateNVTexture(texture, NULL, luma, 5, chroma, 6));
    REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR));
    REQUIRE(SDL_RenderClear(renderer));
    REQUIRE(SDL_RenderTexture(renderer, texture, NULL, NULL));
    surface = ReadPixels();
    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            if (GetSurfacePixel(surface, x, y) != GetSurfacePixel(surface, 0, 0)) {
                ++differences;
            }
        }
    }
    CHECK_INT(differences, 0);
    SDL_DestroySurface(surface);
    SDL_DestroyTexture(texture);
}

#define P010_SIZE 16

static SDL_Texture *CreateP010Texture(const Uint16 *luma, const Uint16 *chroma)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Texture *texture;

    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_P010);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_BT709_LIMITED);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, P010_SIZE);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, P010_SIZE);
    texture = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    if (texture) {
        REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));
        REQUIRE(SDL_UpdateNVTexture(texture, NULL, (const Uint8 *)luma, P010_SIZE * 2, (const Uint8 *)chroma, P010_SIZE * 2));
    }
    return texture;
}

/* P010 is like NV12 with two bytes per sample. Compares a partial update with a texture that was updated as a whole. */
static void CheckOddP010Update(void)
{
    static const SDL_Rect rect = { 1, 7, 7, 3 };
    Uint16 luma[P010_SIZE * P010_SIZE];
    Uint16 chroma[P010_SIZE * P010_SIZE / 2];
    Uint16 *part = (Uint16 *)AllocateGuarded(7 * 3 * sizeof(*part));
    Uint16 *part_chroma = (Uint16 *)AllocateGuarded(8 * 2 * sizeof(*part_chroma));
    SDL_Texture *texture, *reference;
    SDL_Surface *actual, *expected;
    Uint64 seed = 1;
    int differences = 0;
    int i, x, y;

    for (i = 0; i < (int)SDL_arraysize(luma); ++i) {
        luma[i] = (Uint16)((256 + SDL_rand_r(&seed, 512)) << 6);
    }
    for (i = 0; i < (int)SDL_arraysize(chroma); ++i) {
        chroma[i] = 512 << 6;
    }
    texture = CreateP010Texture(luma, chroma);
    if (!texture) {
        printf("P010 is not supported: %s\n", SDL_GetError());
        return;
    }

    for (y = 0; y < rect.h; ++y) {
        for (x = 0; x < rect.w; ++x) {
            part[y * rect.w + x] = (Uint16)((256 + SDL_rand_r(&seed, 512)) << 6);
            luma[(rect.y + y) * P010_SIZE + rect.x + x] = part[y * rect.w + x];
        }
    }
    for (i = 0; i < 8 * 2; ++i) {
        part_chroma[i] = 512 << 6;
    }
    CHECK(SDL_UpdateNVTexture(texture, &rect, (const Uint8 *)part, rect.w * 2, (const Uint8 *)part_chroma, 8 * 2));
    reference = CreateP010Texture(luma, chroma);
    REQUIRE(reference != NULL);

    actual = DrawTexture(texture);
    expected = DrawTexture(reference);
    for (y = 0; y < P010_SIZE; ++y) {
        for (x = 0; x < P010_SIZE; ++x) {
            if (GetSurfacePixel(actual, x, y) != GetSurfacePixel(expected, x, y)) {
                ++differences;
            }
        }
    }
    CHECK_INT(differences, 0);
    SDL_DestroySurface(actual);
    SDL_DestroySurface(expected);
    SDL_DestroyTexture(texture);
    SDL_DestroyTexture(reference);
}

/* Locking an empty part may fail, but it must not change anything */
static void CheckEmptyLocks(SDL_PixelFormat format)
{
    static const SDL_Rect rects[] = { { 8, 8, 0, 4 }, { 8, 8, 4, 0 }, { 8, 8, 0, 0 } };
    YUVImage *image = CreateImage(1);
    SDL_Texture *texture = CreateImageTexture(image, format);
    int i;

    for (i = 0; i < (int)SDL_arraysize(rects); ++i) {
        void *pixels;
        int pitch;

        if (SDL_LockTexture(texture, &rects[i], &pixels, &pitch)) {
            SDL_UnlockTexture(texture);
        }
    }
    CHECK_INT(CountDifferences(texture, image), 0);
    SDL_DestroyTexture(texture);
    SDL_free(image);
}

/* Updates parts of NV12 textures where the luma needs padding, because such textures have an even size */
static void CheckOddUpdates(void)
{
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 0, 8, IMAGE_W, 3);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 0, 57, IMAGE_W, 7);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 8, 0, 3, IMAGE_H);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV21, 8, 8, 5, 7);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 9, 11, 7, 3);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 9, 11, 8, 4);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 9, 12, 1, 1);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 9, 12, 7, 2);
    CheckPartialUpdate(SDL_PIXELFORMAT_NV12, 8, 9, 4, 3);
    CheckOddSizeEdges(SDL_PIXELFORMAT_NV12);
    CheckOddP010Update();
    CheckEmptyLocks(SDL_PIXELFORMAT_NV12);
}

/* The padding was read from behind the caller's pixels, and overwrote pixels next to the updated part */
static void d3d12_update_nv12_odd_size(void)
{
    OpenRenderer("direct3d12");
    CheckOddUpdates();
    CloseRenderer();
}

/* The padding was never written, but overwrote pixels next to the updated part. An odd position removed the device. */
static void d3d11_update_nv12_odd_size(void)
{
    OpenRenderer("direct3d11");
    CheckOddUpdates();
    CloseRenderer();
}

/* The pixels of a locked part started at its place in a buffer for the whole texture, so the chroma went past the end */
static void d3d9_lock_yuv_part(void)
{
    SetGuardingMemoryFunctions();
    OpenRenderer("direct3d");
    CheckPartialLocks(SDL_PIXELFORMAT_IYUV);
    CheckPartialLocks(SDL_PIXELFORMAT_YV12);
    CloseRenderer();
}

static void d3d11_lock_yuv_part(void)
{
    SetGuardingMemoryFunctions();
    OpenRenderer("direct3d11");
    CheckPartialLocks(SDL_PIXELFORMAT_IYUV);
    CheckPartialLocks(SDL_PIXELFORMAT_NV12);
    CloseRenderer();
}

static void d3d12_lock_yuv_part(void)
{
    SetGuardingMemoryFunctions();
    OpenRenderer("direct3d12");
    CheckPartialLocks(SDL_PIXELFORMAT_IYUV);
    CheckPartialLocks(SDL_PIXELFORMAT_NV12);
    CloseRenderer();
}

/* The upload buffers of the lost frame kept the device alive, so a new one couldn't be created */
static void d3d12_device_lost_after_update(void)
{
    static const Uint32 pixels[16 * 16];
    SDL_Texture *texture;

    OpenRenderer("direct3d12");
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 16, 16);
    REQUIRE(texture != NULL);
    Clear(0, 0, 0);
    LoseD3D12Device();
    CheckRecovery();
    SDL_DestroyTexture(texture);

    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 16, 16);
    REQUIRE(texture != NULL);
    Clear(0, 0, 0);
    CHECK(SDL_UpdateTexture(texture, NULL, pixels, 16 * 4));
    CHECK(SDL_RenderTexture(renderer, texture, NULL, NULL));
    LoseD3D12Device();
    CheckRecovery();
    CloseRenderer();
}

/* Uses a render target that belonged to the lost device */
static void CheckOldRenderTarget(void (*lose_device)(void))
{
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 16, 16);

    REQUIRE(target != NULL);
    CHECK(SDL_SetRenderTarget(renderer, target));
    CHECK(SDL_SetRenderTarget(renderer, NULL));

    Clear(0, 0, 0);
    lose_device();
    SDL_RenderPresent(renderer);
    CHECK_INT(GetDeviceEvent(), SDL_EVENT_RENDER_DEVICE_RESET);
    CHECK(!SDL_SetRenderTarget(renderer, target));
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    SDL_DestroyTexture(target);

    target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 16, 16);
    REQUIRE(target != NULL);
    CHECK(SDL_SetRenderTarget(renderer, target));
    CHECK(SDL_SetRenderTarget(renderer, NULL));
}

static void d3d11_set_target_after_device_lost(void)
{
    OpenRenderer("direct3d11");
    CheckOldRenderTarget(LoseD3D11Device);
    CloseRenderer();
}

static void d3d12_set_target_after_device_lost(void)
{
    OpenRenderer("direct3d12");
    CheckOldRenderTarget(LoseD3D12Device);
    CloseRenderer();
}

/* A lost device can't create the vertex buffer that a big frame needs */
static void d3d12_device_lost_before_big_frame(void)
{
    static SDL_FPoint points[20000];

    OpenRenderer("direct3d12");
    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);
    LoseD3D12Device();
    Clear(0, 0, 0);
    CHECK(SDL_RenderPoints(renderer, points, SDL_arraysize(points)));
    CheckRecovery();
    CHECK(SDL_RenderPoints(renderer, points, SDL_arraysize(points)));
    CHECK(SDL_FlushRenderer(renderer));
    CloseRenderer();
}

/* Loses the device while the program holds a reference to the swap chain, so there can't be a new one for the window */
static IUnknown *LoseDeviceForever(const char *swapchain_property, void (*lose_device)(void))
{
    IUnknown *swapchain = (IUnknown *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), swapchain_property, NULL);

    REQUIRE(swapchain != NULL);
    IUnknown_AddRef(swapchain);
    LoadLibraryA("dxgi.dll"); /* The renderer unloads the libraries, but the swap chain still needs them */
    LoadLibraryA("d3d11.dll");
    LoadLibraryA("d3d12.dll");
    Clear(0, 0, 0);
    lose_device();
    SDL_RenderPresent(renderer);
    CHECK_INT(GetDeviceEvent(), SDL_EVENT_RENDER_DEVICE_LOST);
    return swapchain;
}

static void d3d11_vsync_after_failed_recovery(void)
{
    IUnknown *swapchain;

    OpenRenderer("direct3d11");
    CHECK(SDL_SetRenderVSync(renderer, 1));
    CHECK(SDL_SetRenderVSync(renderer, 0));
    swapchain = LoseDeviceForever(SDL_PROP_RENDERER_D3D11_SWAPCHAIN_POINTER, LoseD3D11Device);
    SDL_SetRenderVSync(renderer, 1);
    SDL_SetRenderVSync(renderer, 0);
    CHECK(SDL_RenderReadPixels(renderer, NULL) == NULL);
    IUnknown_Release(swapchain);
    CloseRenderer();
}

static void d3d12_read_after_failed_recovery(void)
{
    IUnknown *swapchain;

    OpenRenderer("direct3d12");
    swapchain = LoseDeviceForever(SDL_PROP_RENDERER_D3D12_SWAPCHAIN_POINTER, LoseD3D12Device);
    SDL_SetRenderVSync(renderer, 1);
    SDL_SetRenderVSync(renderer, 0);
    CHECK(SDL_RenderReadPixels(renderer, NULL) == NULL);
    IUnknown_Release(swapchain);
    CloseRenderer();
}

#define RESIZED_W (IMAGE_W + 40)
#define RESIZED_H (IMAGE_H + 30)

static void ResizeWindow(void)
{
    REQUIRE(SDL_SetWindowSize(window, RESIZED_W, RESIZED_H));
    REQUIRE(SDL_SyncWindow(window));
}

/* Checks that the back buffer has the new size of the window */
static void CheckResizedBuffer(void)
{
    SDL_Surface *surface;

    Clear(0, 255, 0);
    surface = ReadPixels();
    REQUIRE(surface->w == RESIZED_W);
    REQUIRE(surface->h == RESIZED_H);
    CHECK_INT(GetSurfacePixel(surface, RESIZED_W - 1, RESIZED_H - 1), 0x00FF00);
    SDL_DestroySurface(surface);
}

/* Loses the device and resizes the window before the next frame */
static void CheckResizeAfterDeviceLost(void (*lose_device)(void))
{
    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);
    lose_device();
    ResizeWindow();
    Clear(0, 0, 0);
    SDL_DestroySurface(SDL_RenderReadPixels(renderer, NULL));
    Clear(0, 0, 0);
    CheckRecovery();
    CheckResizedBuffer();
}

/* The swap chain can't be resized while the program holds a reference to a back buffer */
static void CheckFailedResize(const char *swapchain_property, const GUID *buffer_iid)
{
    IDXGISwapChain *swapchain = (IDXGISwapChain *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), swapchain_property, NULL);
    IUnknown *buffer = NULL;

    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);
    REQUIRE(swapchain != NULL);
    REQUIRE(SUCCEEDED(IDXGISwapChain_GetBuffer(swapchain, 0, buffer_iid, (void **)&buffer)));
    ResizeWindow();
    Clear(0, 0, 0);
    SDL_DestroySurface(SDL_RenderReadPixels(renderer, NULL));
    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);

    IUnknown_Release(buffer);
    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);
    CheckResizedBuffer();
    CHECK_INT(GetDeviceEvent(), 0);
}

static void d3d12_resize_after_device_lost(void)
{
    OpenRenderer("direct3d12");
    CheckResizeAfterDeviceLost(LoseD3D12Device);
    CloseRenderer();
}

static void d3d12_failed_resize(void)
{
    static const GUID iid = { 0x696442be, 0xa72e, 0x4059, { 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad } };

    OpenRenderer("direct3d12");
    CheckFailedResize(SDL_PROP_RENDERER_D3D12_SWAPCHAIN_POINTER, &iid);
    CloseRenderer();
}

static void d3d11_resize_after_device_lost(void)
{
    OpenRenderer("direct3d11");
    CheckResizeAfterDeviceLost(LoseD3D11Device);
    CloseRenderer();
}

static void d3d11_failed_resize(void)
{
    static const GUID iid = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };

    OpenRenderer("direct3d11");
    CheckFailedResize(SDL_PROP_RENDERER_D3D11_SWAPCHAIN_POINTER, &iid);
    CloseRenderer();
}

static SDL_Texture *CreateSolidTexture(Uint32 color)
{
    Uint32 pixels[4 * 4];
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, 4, 4);

    REQUIRE(texture != NULL);
    SDL_memset4(pixels, color, SDL_arraysize(pixels));
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
    return texture;
}

static void DrawTextureAt(SDL_Texture *texture, int x, int y, int w, int h)
{
    SDL_FRect rect;

    rect.x = (float)x;
    rect.y = (float)y;
    rect.w = (float)w;
    rect.h = (float)h;
    CHECK(SDL_RenderTexture(renderer, texture, NULL, &rect));
}

static void d3d11_resize_during_render_target(void)
{
    static const Uint32 pixels[4 * 4];
    SDL_Texture *target, *red, *green;
    SDL_Surface *surface;

    OpenRenderer("direct3d11");
    target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, 32, 32);
    REQUIRE(target != NULL);
    red = CreateSolidTexture(0xFF0000);
    green = CreateSolidTexture(0x00FF00);
    Clear(0, 0, 0);
    REQUIRE(SDL_SetRenderTarget(renderer, target));
    Clear(0, 0, 0);
    DrawTextureAt(red, 0, 0, 8, 8);
    /* This draws the queued commands first. SDL_FlushRenderer() would also reset the cached state. */
    CHECK(SDL_UpdateTexture(red, NULL, pixels, 4 * sizeof(*pixels)));
    ResizeWindow();
    DrawTextureAt(green, 16, 16, 8, 8);

    surface = ReadPixels();
    CHECK_INT(GetSurfacePixel(surface, 4, 4), 0xFF0000);
    CHECK_INT(GetSurfacePixel(surface, 20, 20), 0x00FF00);
    SDL_DestroySurface(surface);
    REQUIRE(SDL_SetRenderTarget(renderer, NULL));
    surface = ReadPixels();
    CHECK_INT(surface->w, RESIZED_W);
    CHECK_INT(GetSurfacePixel(surface, 20, 20), 0x000000);
    SDL_DestroySurface(surface);
    CloseRenderer();
}

/* Creating a texture with this colorspace fails after the renderer has allocated its data */
#define UNSUPPORTED_COLORSPACE \
    SDL_DEFINE_COLORSPACE(SDL_COLOR_TYPE_YCBCR, SDL_COLOR_RANGE_LIMITED, SDL_COLOR_PRIMARIES_BT709, \
                          SDL_TRANSFER_CHARACTERISTICS_BT709, SDL_MATRIX_COEFFICIENTS_YCGCO, SDL_CHROMA_LOCATION_LEFT)

static void FailToCreateTexture(SDL_PixelFormat format)
{
    SDL_PropertiesID props = SDL_CreateProperties();

    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, UNSUPPORTED_COLORSPACE);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    REQUIRE(SDL_CreateTextureWithProperties(renderer, props) == NULL);
    SDL_DestroyProperties(props);
}

/* Checks that every texture still shows its own color */
static void CheckSolidTextures(SDL_Texture **textures, const Uint32 *colors, int count)
{
    SDL_Surface *surface;
    int i;

    Clear(0, 0, 0);
    for (i = 0; i < count; ++i) {
        DrawTextureAt(textures[i], i * 8, 0, 8, 8);
    }
    surface = ReadPixels();
    for (i = 0; i < count; ++i) {
        CHECK_INT(GetSurfacePixel(surface, i * 8 + 4, 4), colors[i]);
    }
    SDL_DestroySurface(surface);
}

static void d3d12_textures_after_failed_creation(void)
{
    static const Uint32 colors[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF };
    SDL_Texture *textures[SDL_arraysize(colors)];
    int i;

    OpenRenderer("direct3d12");
    textures[0] = CreateSolidTexture(colors[0]);
    for (i = 1; i < (int)SDL_arraysize(colors); ++i) {
        FailToCreateTexture((i & 1) ? SDL_PIXELFORMAT_IYUV : SDL_PIXELFORMAT_NV12);
        textures[i] = CreateSolidTexture(colors[i]);
    }
    CheckSolidTextures(textures, colors, SDL_arraysize(colors));
    CloseRenderer();
}

/* The number of shader resource views that the D3D12 renderer can have at a time */
#define MAX_D3D12_VIEWS 16384

/* Creates textures until it fails and returns the last one. Each needs three views. */
static SDL_Texture *CreateTooManyTextures(SDL_PropertiesID props)
{
    static const char * const names[][2] = {
        { SDL_PROP_TEXTURE_CREATE_D3D12_TEXTURE_POINTER, SDL_PROP_TEXTURE_D3D12_TEXTURE_POINTER },
        { SDL_PROP_TEXTURE_CREATE_D3D12_TEXTURE_U_POINTER, SDL_PROP_TEXTURE_D3D12_TEXTURE_U_POINTER },
        { SDL_PROP_TEXTURE_CREATE_D3D12_TEXTURE_V_POINTER, SDL_PROP_TEXTURE_D3D12_TEXTURE_V_POINTER }
    };
    SDL_Texture *last = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STATIC, 16, 16);
    int i;

    /* The others use the resources of the first one, to make this quick */
    REQUIRE(last != NULL);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_IYUV);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    for (i = 0; i < (int)SDL_arraysize(names); ++i) {
        SDL_SetPointerProperty(props, names[i][0], SDL_GetPointerProperty(SDL_GetTextureProperties(last), names[i][1], NULL));
    }
    for (i = 0; i < MAX_D3D12_VIEWS / 3; ++i) {
        SDL_Texture *texture = SDL_CreateTextureWithProperties(renderer, props);
        if (!texture) {
            break;
        }
        last = texture;
    }
    REQUIRE(i < MAX_D3D12_VIEWS / 3);
    return last;
}

static void d3d12_too_many_textures(void)
{
    static const Uint32 colors[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00 };
    SDL_Texture *textures[SDL_arraysize(colors)];
    SDL_Texture *indexed;
    SDL_Palette *palette;
    SDL_PropertiesID props;

    OpenRenderer("direct3d12");
    textures[0] = CreateSolidTexture(colors[0]);
    props = SDL_CreateProperties();
    REQUIRE(props != 0);

    /* Leave two free views. The texture that needs three has to give them back. */
    SDL_DestroyTexture(CreateTooManyTextures(props));
    textures[1] = CreateSolidTexture(colors[1]);
    CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);
    textures[2] = CreateSolidTexture(colors[2]);

    /* The texture gets the last view and there is none for its palette */
    indexed = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, 4, 4);
    REQUIRE(indexed != NULL);
    palette = SDL_CreatePalette(256);
    REQUIRE(palette != NULL);
    CHECK(!SDL_SetTexturePalette(indexed, palette));
    CHECK(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, 4, 4) == NULL);
    SDL_DestroyTexture(indexed);
    SDL_DestroyPalette(palette);
    textures[3] = CreateSolidTexture(colors[3]);
    CHECK(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, 4, 4) == NULL);
    CheckSolidTextures(textures, colors, SDL_arraysize(colors));

    /* There aren't more views after a reset */
    LoseD3D12Device();
    CheckRecovery();
    CreateTooManyTextures(props);

    SDL_DestroyProperties(props);
    CloseRenderer();
}

#define SCALED_W 32
#define SCALED_H 8

static const SDL_ScaleMode scale_modes[] = {
    SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_PIXELART, SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_NEAREST
};

/* Draws the texture with each scale mode, one below the other, and optionally another texture in between */
static SDL_Surface *DrawScaleModes(SDL_Texture *texture, SDL_Texture *other)
{
    int i;

    Clear(0, 0, 0);
    for (i = 0; i < (int)SDL_arraysize(scale_modes); ++i) {
        if (other) {
            DrawTextureAt(other, 0, IMAGE_H - 8, 8, 8);
        }
        CHECK(SDL_SetTextureScaleMode(texture, scale_modes[i]));
        DrawTextureAt(texture, 0, i * SCALED_H, SCALED_W, SCALED_H);
    }
    return ReadPixels();
}

static void d3d9_palette_scale_modes(void)
{
    static const SDL_Color colors[] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 } };
    static const Uint8 pixels[] = { 0, 2 };
    SDL_Texture *texture, *other;
    SDL_Palette *palette;
    SDL_Surface *expected, *surface;
    int i, x;

    OpenRenderer("direct3d");
    other = CreateSolidTexture(0xFFFFFF);
    palette = SDL_CreatePalette(256);
    REQUIRE(palette != NULL);
    REQUIRE(SDL_SetPaletteColors(palette, colors, 0, SDL_arraysize(colors)));
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, 2, 1);
    REQUIRE(texture != NULL);
    REQUIRE(SDL_SetTexturePalette(texture, palette));
    REQUIRE(SDL_UpdateTexture(texture, NULL, pixels, 2));

    expected = DrawScaleModes(texture, other);
    surface = DrawScaleModes(texture, NULL);
    for (i = 0; i < (int)SDL_arraysize(scale_modes); ++i) {
        const int y = i * SCALED_H + SCALED_H / 2;
        const Uint32 middle = GetSurfacePixel(expected, SCALED_W / 2, y);
        int differences = 0;

        printf("scale mode %d: %06x\n", (int)scale_modes[i], (unsigned int)middle);
        if (scale_modes[i] == SDL_SCALEMODE_LINEAR) {
            /* Red and blue are mixed, the green between them in the palette isn't used */
            CHECK((middle & 0xFF0000) != 0 && (middle & 0x00FF00) == 0 && (middle & 0x0000FF) != 0);
        } else {
            CHECK_INT(middle, 0x0000FF);
        }
        for (x = 0; x < SCALED_W; ++x) {
            if (GetSurfacePixel(surface, x, y) != GetSurfacePixel(expected, x, y)) {
                ++differences;
            }
        }
        CHECK_INT(differences, 0);
    }
    SDL_DestroySurface(expected);
    SDL_DestroySurface(surface);
    SDL_DestroyPalette(palette);
    CloseRenderer();
}

/* Replaces a method of a COM object and returns the original one */
static void *ReplaceMethod(void *slot, void *method)
{
    void *original;
    DWORD protection;

    SDL_memcpy(&original, slot, sizeof(original));
    REQUIRE(VirtualProtect(slot, sizeof(method), PAGE_READWRITE, &protection));
    SDL_memcpy(slot, &method, sizeof(method));
    VirtualProtect(slot, sizeof(method), protection, &protection);
    return original;
}

/* A program can't make Direct3D 9 lose the device without disturbing the desktop, so this fakes it */
typedef HRESULT (STDMETHODCALLTYPE *D3D9ResetFunc)(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *params);
typedef HRESULT (STDMETHODCALLTYPE *D3D9DeviceFunc)(IDirect3DDevice9 *device);

static HRESULT d3d9_state = D3D_OK;
static D3D9ResetFunc RealD3D9Reset;
static D3D9DeviceFunc RealD3D9BeginScene;
static D3D9DeviceFunc RealD3D9TestCooperativeLevel;

static HRESULT STDMETHODCALLTYPE FakeD3D9Reset(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *params)
{
    HRESULT result;

    if (d3d9_state == D3DERR_DEVICELOST) {
        return D3DERR_DEVICELOST;
    }
    result = RealD3D9Reset(device, params);
    if (SUCCEEDED(result)) {
        d3d9_state = D3D_OK;
    }
    return result;
}

static HRESULT STDMETHODCALLTYPE FakeD3D9BeginScene(IDirect3DDevice9 *device)
{
    return FAILED(d3d9_state) ? d3d9_state : RealD3D9BeginScene(device);
}

static HRESULT STDMETHODCALLTYPE FakeD3D9TestCooperativeLevel(IDirect3DDevice9 *device)
{
    return FAILED(d3d9_state) ? d3d9_state : RealD3D9TestCooperativeLevel(device);
}

static void d3d9_read_from_lost_device(void)
{
    IDirect3DDevice9 *device;
    SDL_Surface *surface;

    OpenRenderer("direct3d");
    device = (IDirect3DDevice9 *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D9_DEVICE_POINTER, NULL);
    REQUIRE(device != NULL);
    Clear(0, 0, 0);
    SDL_RenderPresent(renderer);
    RealD3D9Reset = (D3D9ResetFunc)ReplaceMethod((void *)&device->lpVtbl->Reset, (void *)FakeD3D9Reset);
    RealD3D9BeginScene = (D3D9DeviceFunc)ReplaceMethod((void *)&device->lpVtbl->BeginScene, (void *)FakeD3D9BeginScene);
    RealD3D9TestCooperativeLevel = (D3D9DeviceFunc)ReplaceMethod((void *)&device->lpVtbl->TestCooperativeLevel, (void *)FakeD3D9TestCooperativeLevel);

    d3d9_state = D3DERR_DEVICELOST;
    Clear(0, 0, 0);
    CHECK(SDL_RenderReadPixels(renderer, NULL) == NULL);
    CHECK(SDL_RenderReadPixels(renderer, NULL) == NULL);
    SDL_RenderPresent(renderer);

    /* The renderer recovers when the device is available again */
    d3d9_state = D3DERR_DEVICENOTRESET;
    SDL_RenderPresent(renderer);
    CHECK_INT(d3d9_state, D3D_OK);
    Clear(255, 0, 0);
    surface = ReadPixels();
    CHECK_INT(GetSurfacePixel(surface, 1, 1), 0xFF0000);
    SDL_DestroySurface(surface);

    ReplaceMethod((void *)&device->lpVtbl->Reset, (void *)RealD3D9Reset);
    ReplaceMethod((void *)&device->lpVtbl->BeginScene, (void *)RealD3D9BeginScene);
    ReplaceMethod((void *)&device->lpVtbl->TestCooperativeLevel, (void *)RealD3D9TestCooperativeLevel);
    CloseRenderer();
}

typedef NTSTATUS (NTAPI *NtQueryObjectFunc)(HANDLE handle, OBJECT_INFORMATION_CLASS info_class, void *info, ULONG size, ULONG *length);

/* Counts the event handles with the access rights that the D3D12 renderer asks for, other code uses EVENT_ALL_ACCESS */
static int CountFenceEvents(void)
{
    static const WCHAR name[] = L"Event";
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    NtQueryObjectFunc QueryObject;
    ULONG_PTR value;
    int count = 0;

    REQUIRE(ntdll != NULL);
    QueryObject = (NtQueryObjectFunc)(void *)GetProcAddress(ntdll, "NtQueryObject");
    REQUIRE(QueryObject != NULL);
    for (value = 4; value < 0x10000; value += 4) {
        PUBLIC_OBJECT_BASIC_INFORMATION basic;
        union
        {
            PUBLIC_OBJECT_TYPE_INFORMATION info;
            Uint8 storage[1024];
        } type;

        if (QueryObject((HANDLE)value, ObjectBasicInformation, &basic, sizeof(basic), NULL) >= 0 &&
            basic.GrantedAccess == (EVENT_MODIFY_STATE | SYNCHRONIZE) &&
            QueryObject((HANDLE)value, ObjectTypeInformation, &type, sizeof(type), NULL) >= 0 &&
            type.info.TypeName.Length == sizeof(name) - sizeof(*name) &&
            SDL_memcmp(type.info.TypeName.Buffer, name, type.info.TypeName.Length) == 0) {
            ++count;
        }
    }
    return count;
}

static void d3d12_fence_event_leak(void)
{
    int before, during;

    OpenRenderer("direct3d12");
    CloseRenderer();
    before = CountFenceEvents();

    OpenRenderer("direct3d12");
    during = CountFenceEvents();
    CHECK_INT(during, before + 1);
    Clear(0, 0, 0);
    LoseD3D12Device();
    CheckRecovery();
    CHECK_INT(CountFenceEvents(), during);
    CloseRenderer();
    CHECK_INT(CountFenceEvents(), before);
}

typedef HRESULT (STDMETHODCALLTYPE *D3D12MapFunc)(ID3D12Resource *resource, UINT subresource, const D3D12_RANGE *range, void **data);

static D3D12MapFunc RealD3D12Map;
static int d3d12_map_failures;

static HRESULT STDMETHODCALLTYPE FakeD3D12Map(ID3D12Resource *resource, UINT subresource, const D3D12_RANGE *range, void **data)
{
    if (d3d12_map_failures > 0) {
        --d3d12_map_failures;
        return E_OUTOFMEMORY;
    }
    return RealD3D12Map(resource, subresource, range, data);
}

static void d3d12_lock_after_failed_map(void)
{
    static const GUID iid = { 0x696442be, 0xa72e, 0x4059, { 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad } };
    ID3D12Device *device;
    ID3D12Resource *buffer = NULL;
    D3D12_HEAP_PROPERTIES heap;
    D3D12_RESOURCE_DESC desc;
    SDL_Texture *texture;
    SDL_Surface *surface;
    void *pixels;
    int pitch, y;

    OpenRenderer("direct3d12");
    device = (ID3D12Device *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D12_DEVICE_POINTER, NULL);
    REQUIRE(device != NULL);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 8, 8);
    REQUIRE(texture != NULL);

    /* All upload buffers share the methods of this one */
    SDL_zero(heap);
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    SDL_zero(desc);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = 256;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    REQUIRE(SUCCEEDED(ID3D12Device_CreateCommittedResource(device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &iid, (void **)&buffer)));
    RealD3D12Map = (D3D12MapFunc)ReplaceMethod((void *)&buffer->lpVtbl->Map, (void *)FakeD3D12Map);

    d3d12_map_failures = 1;
    CHECK(!SDL_LockTexture(texture, NULL, &pixels, &pitch));
    CHECK_INT(d3d12_map_failures, 0);
    REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
    for (y = 0; y < 8; ++y) {
        SDL_memset4((Uint8 *)pixels + y * pitch, 0x0000FF, 8);
    }
    SDL_UnlockTexture(texture);
    Clear(0, 0, 0);
    DrawTextureAt(texture, 0, 0, 8, 8);
    surface = ReadPixels();
    CHECK_INT(GetSurfacePixel(surface, 4, 4), 0x0000FF);
    SDL_DestroySurface(surface);

    ReplaceMethod((void *)&buffer->lpVtbl->Map, (void *)RealD3D12Map);
    ID3D12Resource_Release(buffer);
    CloseRenderer();
}

typedef HRESULT (STDMETHODCALLTYPE *D3D12CloseFunc)(ID3D12GraphicsCommandList *list);
typedef HRESULT (STDMETHODCALLTYPE *PresentFunc)(IDXGISwapChain4 *swapchain, UINT interval, UINT flags);

static D3D12CloseFunc RealD3D12Close;
static PresentFunc RealPresent;
static int d3d12_close_failures;
static HRESULT present_error = S_OK;

static HRESULT STDMETHODCALLTYPE FakeD3D12Close(ID3D12GraphicsCommandList *list)
{
    HRESULT result = RealD3D12Close(list);

    if (d3d12_close_failures > 0) {
        --d3d12_close_failures;
        return E_OUTOFMEMORY;
    }
    return result;
}

static HRESULT STDMETHODCALLTYPE FakePresent(IDXGISwapChain4 *swapchain, UINT interval, UINT flags)
{
    HRESULT result = present_error;

    present_error = S_OK;
    return FAILED(result) ? result : RealPresent(swapchain, interval, flags);
}

/* Updates the texture more often than the renderer has upload buffers, and checks that the last update is shown */
static void CheckManyUpdates(SDL_Texture *texture)
{
    Uint32 pixels[4 * 4];
    SDL_Surface *surface;
    int i;

    for (i = 1; i <= 100; ++i) {
        SDL_memset4(pixels, i, SDL_arraysize(pixels));
        SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels));
    }
    Clear(0, 0, 0);
    DrawTextureAt(texture, 0, 0, 8, 8);
    surface = ReadPixels();
    CHECK_INT(GetSurfacePixel(surface, 4, 4), 100);
    SDL_DestroySurface(surface);
}

static void d3d12_update_after_failed_batch(void)
{
    static const GUID allocator_iid = { 0x6102dee4, 0xaf59, 0x4b09, { 0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24 } };
    static const GUID list_iid = { 0x5b160d0f, 0xac1b, 0x4185, { 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55 } };
    ID3D12Device *device;
    ID3D12CommandAllocator *allocator = NULL;
    ID3D12GraphicsCommandList *list = NULL;
    SDL_Texture *texture;

    OpenRenderer("direct3d12");
    device = (ID3D12Device *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D12_DEVICE_POINTER, NULL);
    REQUIRE(device != NULL);
    texture = CreateSolidTexture(0xFF0000);

    /* All command lists share the methods of this one */
    REQUIRE(SUCCEEDED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT, &allocator_iid, (void **)&allocator)));
    REQUIRE(SUCCEEDED(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL, &list_iid, (void **)&list)));
    RealD3D12Close = (D3D12CloseFunc)ReplaceMethod((void *)&list->lpVtbl->Close, (void *)FakeD3D12Close);

    d3d12_close_failures = 1;
    CheckManyUpdates(texture);
    CHECK_INT(d3d12_close_failures, 0);

    ReplaceMethod((void *)&list->lpVtbl->Close, (void *)RealD3D12Close);
    ID3D12GraphicsCommandList_Release(list);
    ID3D12CommandAllocator_Release(allocator);
    CloseRenderer();
}

static void CheckFailedPresents(void)
{
    IDXGISwapChain4 *swapchain;
    SDL_Texture *texture;

    swapchain = (IDXGISwapChain4 *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D12_SWAPCHAIN_POINTER, NULL);
    REQUIRE(swapchain != NULL);
    texture = CreateSolidTexture(0xFF0000);
    Clear(0, 0, 0);
    REQUIRE(SDL_RenderPresent(renderer));
    RealPresent = (PresentFunc)ReplaceMethod((void *)&swapchain->lpVtbl->Present, (void *)FakePresent);

    Clear(0, 0, 0);
    present_error = E_OUTOFMEMORY;
    SDL_RenderPresent(renderer);
    CHECK_INT(present_error, S_OK);
    CheckManyUpdates(texture);
    CHECK(SDL_RenderPresent(renderer));

    /* The size of the buffers has to change */
    Clear(0, 0, 0);
    present_error = DXGI_ERROR_INVALID_CALL;
    SDL_RenderPresent(renderer);
    CHECK_INT(present_error, S_OK);
    CheckManyUpdates(texture);
    CHECK(SDL_RenderPresent(renderer));

    ReplaceMethod((void *)&swapchain->lpVtbl->Present, (void *)RealPresent);
}

static void d3d12_update_after_failed_present(void)
{
    OpenRenderer("direct3d12");
    CheckFailedPresents();
    CloseRenderer();
}

/* The debug layer ends the process if the renderer makes a mistake */
static void d3d12_failed_present_with_debug_layer(void)
{
    SDL_Texture *texture;

    if (!LoadLibraryA("d3d12SDKLayers.dll")) {
        SKIP("the debug layer isn't installed");
    }
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D11_DEBUG, "1");
    OpenRenderer("direct3d12");
    CheckFailedPresents();

    texture = CreateSolidTexture(0xFF0000);
    Clear(0, 0, 0);
    DrawTextureAt(texture, 0, 0, 8, 8);
    LoseD3D12Device();
    CheckRecovery();
    CloseRenderer();
}

/* Changing the viewport while no clip rect is active must update the D3D12
   scissor rectangle to the new viewport dimensions instead of keeping the
   previous viewport's size cached in currentCliprect. */
static void d3d12_viewport_resets_scissor_rect(void)
{
    const SDL_Rect quadrant = { 0, 0, IMAGE_W / 2, IMAGE_H / 2 };
    const SDL_Rect shifted = { IMAGE_W / 2, IMAGE_H / 2, IMAGE_W / 2, IMAGE_H / 2 };
    const SDL_Rect clip_small = { 4, 4, 8, 8 };
    SDL_Surface *surface;
    Uint8 r = 0, g = 0, b = 0, a = 0;

    OpenRenderer("direct3d12");

    /* 1. Draw in a small quadrant viewport (clip rect disabled). */
    Clear(0, 0, 0);
    REQUIRE(SDL_SetRenderViewport(renderer, &quadrant));
    REQUIRE(SDL_SetRenderClipRect(renderer, NULL));
    REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));

    /* 2. Reset viewport to full target WITHOUT calling SDL_SetRenderClipRect,
          then fill the entire target green. All 4 quadrants must be green. */
    REQUIRE(SDL_SetRenderViewport(renderer, NULL));
    REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));

    surface = SDL_RenderReadPixels(renderer, NULL);
    REQUIRE(surface != NULL);
    REQUIRE(SDL_ReadSurfacePixel(surface, 8, 8, &r, &g, &b, &a));
    CHECK_INT(r, 0);
    CHECK_INT(g, 255);
    CHECK_INT(b, 0);
    REQUIRE(SDL_ReadSurfacePixel(surface, IMAGE_W - 8, IMAGE_H - 8, &r, &g, &b, &a));
    CHECK_INT(r, 0);
    CHECK_INT(g, 255);
    CHECK_INT(b, 0);
    SDL_DestroySurface(surface);

    /* 3. Verify an explicit clip rect still stays relative to a new viewport. */
    Clear(0, 0, 0);
    REQUIRE(SDL_SetRenderViewport(renderer, &quadrant));
    REQUIRE(SDL_SetRenderClipRect(renderer, &clip_small));
    REQUIRE(SDL_SetRenderViewport(renderer, &shifted));
    REQUIRE(SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));

    REQUIRE(SDL_SetRenderViewport(renderer, NULL));
    surface = SDL_RenderReadPixels(renderer, NULL);
    REQUIRE(surface != NULL);
    /* Inside shifted viewport + clip_small -> red */
    REQUIRE(SDL_ReadSurfacePixel(surface, IMAGE_W / 2 + 6, IMAGE_H / 2 + 6, &r, &g, &b, &a));
    CHECK_INT(r, 255);
    CHECK_INT(g, 0);
    CHECK_INT(b, 0);
    /* Outside clip_small within shifted viewport -> black */
    REQUIRE(SDL_ReadSurfacePixel(surface, IMAGE_W / 2 + 20, IMAGE_H / 2 + 20, &r, &g, &b, &a));
    CHECK_INT(r, 0);
    CHECK_INT(g, 0);
    CHECK_INT(b, 0);
    SDL_DestroySurface(surface);

    CloseRenderer();
}

/* D3D11 must use FLIP_DISCARD on Windows 10+, skip redundant ResizeBuffers, and
 * resize synchronously when an application draws inside a resize event watch registered
 * before the renderer was created. */
typedef struct D3D11LiveResizeCtx
{
    SDL_Window *window;
    SDL_Renderer *renderer;
    int callback_draws;
    int bad_dimensions;
} D3D11LiveResizeCtx;

static bool SDLCALL D3D11LiveResizeWatch(void *userdata, SDL_Event *event)
{
    D3D11LiveResizeCtx *ctx = (D3D11LiveResizeCtx *)userdata;
    if ((event->type == SDL_EVENT_WINDOW_RESIZED || event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) &&
        ctx->renderer && event->window.windowID == SDL_GetWindowID(ctx->window)) {
        int expected_w = 0, expected_h = 0;
        SDL_Surface *surface;

        SDL_GetWindowSizeInPixels(ctx->window, &expected_w, &expected_h);
        SDL_SetRenderDrawColor(ctx->renderer, 0, 200, 100, 255);
        SDL_RenderClear(ctx->renderer);
        surface = SDL_RenderReadPixels(ctx->renderer, NULL);
        if (!surface || surface->w != expected_w || surface->h != expected_h) {
            ++ctx->bad_dimensions;
        }
        SDL_DestroySurface(surface);
        SDL_RenderPresent(ctx->renderer);
        ++ctx->callback_draws;
    }
    return true;
}

static void d3d11_live_resize_and_flip_discard(void)
{
    static const int sizes[][2] = { { 128, 96 }, { 200, 140 }, { 96, 72 }, { 160, 120 } };
    D3D11LiveResizeCtx ctx;
    IDXGISwapChain1 *swapchain;
    DXGI_SWAP_CHAIN_DESC1 desc;
    int i;

    SDL_zero(ctx);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D11_WARP, "1");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("", IMAGE_W, IMAGE_H, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    ctx.window = window;

    /* Register the app event watch BEFORE creating the renderer so the app sees
     * resize events before SDL_RendererEventWatch does. */
    REQUIRE(SDL_AddEventWatch(D3D11LiveResizeWatch, &ctx));

    renderer = SDL_CreateRenderer(window, "direct3d11");
    if (!renderer) {
        SDL_RemoveEventWatch(D3D11LiveResizeWatch, &ctx);
        SDL_DestroyWindow(window);
        window = NULL;
        SDL_Quit();
        SKIP("direct3d11 renderer is not available");
    }
    ctx.renderer = renderer;

    swapchain = (IDXGISwapChain1 *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_SWAPCHAIN_POINTER, NULL);
    REQUIRE(swapchain != NULL);
    SDL_zero(desc);
    REQUIRE(SUCCEEDED(IDXGISwapChain1_GetDesc1(swapchain, &desc)));
    CHECK_INT((int)desc.SwapEffect, (int)DXGI_SWAP_EFFECT_FLIP_DISCARD);

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        REQUIRE(SDL_SetWindowSize(window, sizes[i][0], sizes[i][1]));
        REQUIRE(SDL_SyncWindow(window));
        SDL_zero(desc);
        REQUIRE(SUCCEEDED(IDXGISwapChain1_GetDesc1(swapchain, &desc)));
        CHECK_INT((int)desc.Width, sizes[i][0]);
        CHECK_INT((int)desc.Height, sizes[i][1]);
    }
    CHECK(ctx.callback_draws >= (int)SDL_arraysize(sizes));
    CHECK_INT(ctx.bad_dimensions, 0);

    CHECK(SDL_SetRenderVSync(renderer, 0));
    Clear(10, 20, 30);
    CHECK(SDL_RenderPresent(renderer));
    CHECK(SDL_SetRenderVSync(renderer, 1));
    Clear(30, 40, 50);
    CHECK(SDL_RenderPresent(renderer));

    SDL_RemoveEventWatch(D3D11LiveResizeWatch, &ctx);
    CloseRenderer();
}

static void d3d11_generate_texture_mipmap(void)
{
    SDL_PropertiesID props;
    SDL_Texture *plain;
    SDL_Texture *mip_tex;
    SDL_Texture *stream_mip;
    Uint8 pixels[16 * 16 * 4];
    int x, y;
    void *locked_pixels = NULL;
    int locked_pitch = 0;

    OpenRenderer("direct3d11");
    if (!renderer) {
        SKIP("direct3d11 renderer is not available");
    }

    /* Without SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, D3D11 rejects mipmap generation cleanly */
    plain = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 16, 16);
    REQUIRE(plain != NULL);
    CHECK(!SDL_GenerateTextureMipmap(plain));
    SDL_DestroyTexture(plain);

    /* With SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, D3D11 generates full mip chain and samples it */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, true);
    mip_tex = SDL_CreateTextureWithProperties(renderer, props);
    REQUIRE(mip_tex != NULL);

    for (y = 0; y < 16; ++y) {
        for (x = 0; x < 16; ++x) {
            Uint8 *p = &pixels[(y * 16 + x) * 4];
            const bool red = (((x + y) & 1) == 0);
            p[0] = red ? 255 : 0;
            p[1] = 0;
            p[2] = red ? 0 : 255;
            p[3] = 255;
        }
    }
    REQUIRE(SDL_UpdateTexture(mip_tex, NULL, pixels, 16 * 4));
    REQUIRE(SDL_SetTextureScaleMode(mip_tex, SDL_SCALEMODE_LINEAR));
    REQUIRE(SDL_GenerateTextureMipmap(mip_tex));

    {
        SDL_FRect dst = { 4.0f, 4.0f, 1.0f, 1.0f };
        SDL_Rect sample = { 4, 4, 1, 1 };
        SDL_Surface *readback;
        Uint8 r = 0, g = 0, b = 0, a = 0;

        Clear(0, 255, 0);
        REQUIRE(SDL_RenderTexture(renderer, mip_tex, NULL, &dst));
        readback = SDL_RenderReadPixels(renderer, &sample);
        REQUIRE(readback != NULL);
        REQUIRE(SDL_ReadSurfacePixel(readback, 0, 0, &r, &g, &b, &a));
        CHECK(r >= 100 && r <= 155);
        CHECK(g <= 20);
        CHECK(b >= 100 && b <= 155);
        SDL_DestroySurface(readback);
    }

    /* Partial subrect update on a mipmapped texture must succeed (staging MipLevels must be 1) */
    {
        SDL_Rect subrect = { 2, 2, 4, 4 };
        Uint8 subpixels[4 * 4 * 4];
        SDL_memset(subpixels, 0xFF, sizeof(subpixels));
        REQUIRE(SDL_UpdateTexture(mip_tex, &subrect, subpixels, 4 * 4));
        REQUIRE(SDL_GenerateTextureMipmap(mip_tex));
    }

    /* Streaming mipmapped texture: lock rejects mipmap generation, unlock + generate succeeds */
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
    stream_mip = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    REQUIRE(stream_mip != NULL);
    REQUIRE(SDL_LockTexture(stream_mip, NULL, &locked_pixels, &locked_pitch));
    CHECK(!SDL_GenerateTextureMipmap(stream_mip));
    SDL_memset(locked_pixels, 0xFF, (size_t)locked_pitch * 16);
    SDL_UnlockTexture(stream_mip);
    CHECK(SDL_GenerateTextureMipmap(stream_mip));

    SDL_DestroyTexture(stream_mip);
    SDL_DestroyTexture(mip_tex);
    CloseRenderer();
}

static void gpu_generate_texture_mipmap(void)
{
    SDL_PropertiesID props;
    SDL_Texture *mip_tex;
    Uint8 pixels[16 * 16 * 4];
    int x, y;

    OpenRenderer("gpu");
    if (!renderer) {
        SKIP("gpu renderer is not available");
    }

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, true);
    mip_tex = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    REQUIRE(mip_tex != NULL);

    for (y = 0; y < 16; ++y) {
        for (x = 0; x < 16; ++x) {
            Uint8 *p = &pixels[(y * 16 + x) * 4];
            const bool red = (((x + y) & 1) == 0);
            p[0] = red ? 255 : 0;
            p[1] = 0;
            p[2] = red ? 0 : 255;
            p[3] = 255;
        }
    }
    REQUIRE(SDL_UpdateTexture(mip_tex, NULL, pixels, 16 * 4));
    REQUIRE(SDL_SetTextureScaleMode(mip_tex, SDL_SCALEMODE_LINEAR));
    REQUIRE(SDL_GenerateTextureMipmap(mip_tex));

    /* Draw 16x16 checkerboard downscaled to 1x1 and verify real GPU mipmap averaging (~purple) */
    {
        SDL_FRect dst = { 4.0f, 4.0f, 1.0f, 1.0f };
        SDL_Rect sample = { 4, 4, 1, 1 };
        SDL_Surface *readback;
        Uint8 r = 0, g = 0, b = 0, a = 0;

        Clear(0, 255, 0);
        REQUIRE(SDL_RenderTexture(renderer, mip_tex, NULL, &dst));
        readback = SDL_RenderReadPixels(renderer, &sample);
        REQUIRE(readback != NULL);
        REQUIRE(SDL_ReadSurfacePixel(readback, 0, 0, &r, &g, &b, &a));
        CHECK(r >= 100 && r <= 155);
        CHECK(g <= 20);
        CHECK(b >= 100 && b <= 155);
        SDL_DestroySurface(readback);
    }

    SDL_DestroyTexture(mip_tex);
    CloseRenderer();
}

/* Verify SDL_HINT_RENDER_DIRECT3D11_GPU_PREFERENCE selects the DXGI 1.6 preferred adapter */
static void d3d11_gpu_preference_selection(void)
{
    static const struct
    {
        const char *hint_value;
#ifdef HAVE_DXGI1_6_H
        DXGI_GPU_PREFERENCE expected_pref;
#endif
    } modes[] = {
        { NULL
#ifdef HAVE_DXGI1_6_H
          , DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE
#endif
        },
        { "high_performance"
#ifdef HAVE_DXGI1_6_H
          , DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE
#endif
        },
        { "minimum_power"
#ifdef HAVE_DXGI1_6_H
          , DXGI_GPU_PREFERENCE_MINIMUM_POWER
#endif
        },
        { "unspecified"
#ifdef HAVE_DXGI1_6_H
          , DXGI_GPU_PREFERENCE_UNSPECIFIED
#endif
        }
    };
    size_t i;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DIRECT3D11_WARP, "0", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("", IMAGE_W, IMAGE_H, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        ID3D11Device *d3d_device;

        if (modes[i].hint_value) {
            CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DIRECT3D11_GPU_PREFERENCE, modes[i].hint_value, SDL_HINT_OVERRIDE));
        } else {
            SDL_ResetHint(SDL_HINT_RENDER_DIRECT3D11_GPU_PREFERENCE);
        }

        renderer = SDL_CreateRenderer(window, "direct3d11");
        if (!renderer) {
            if (i == 0) {
                SDL_DestroyWindow(window);
                window = NULL;
                SDL_Quit();
                SKIP("direct3d11 non-WARP adapter is not available");
            }
            REQUIRE(renderer != NULL);
        }

        d3d_device = (ID3D11Device *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, NULL);
        REQUIRE(d3d_device != NULL);

#ifdef HAVE_DXGI1_6_H
        {
            static const GUID iid_IDXGIDevice = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
            static const GUID iid_IDXGIAdapter = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
            static const GUID iid_IDXGIFactory6 = { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };
            IDXGIDevice *dxgi_device = NULL;
            IDXGIAdapter *actual_adapter = NULL;
            IDXGIFactory6 *factory6 = NULL;

            if (SUCCEEDED(ID3D11Device_QueryInterface(d3d_device, &iid_IDXGIDevice, (void **)&dxgi_device)) && dxgi_device) {
                if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi_device, &actual_adapter)) && actual_adapter) {
                    if (SUCCEEDED(IDXGIAdapter_GetParent(actual_adapter, &iid_IDXGIFactory6, (void **)&factory6)) && factory6) {
                        IDXGIAdapter *expected_adapter = NULL;
                        if (SUCCEEDED(IDXGIFactory6_EnumAdapterByGpuPreference(factory6, 0, modes[i].expected_pref, &iid_IDXGIAdapter, (void **)&expected_adapter)) && expected_adapter) {
                            DXGI_ADAPTER_DESC actual_desc;
                            DXGI_ADAPTER_DESC expected_desc;
                            if (SUCCEEDED(IDXGIAdapter_GetDesc(actual_adapter, &actual_desc)) &&
                                SUCCEEDED(IDXGIAdapter_GetDesc(expected_adapter, &expected_desc))) {
                                CHECK(actual_desc.AdapterLuid.LowPart == expected_desc.AdapterLuid.LowPart);
                                CHECK(actual_desc.AdapterLuid.HighPart == expected_desc.AdapterLuid.HighPart);
                            }
                            IDXGIAdapter_Release(expected_adapter);
                        }
                        IDXGIFactory6_Release(factory6);
                    }
                    IDXGIAdapter_Release(actual_adapter);
                }
                IDXGIDevice_Release(dxgi_device);
            }
        }
#endif

        /* Smoke-test rendering and readback on the chosen adapter */
        {
            SDL_Surface *surface;
            Clear(0, 128, 255);
            surface = ReadPixels();
            CHECK_INT(GetSurfacePixel(surface, 2, 2), 0x0080FF);
            SDL_DestroySurface(surface);
        }

        SDL_DestroyRenderer(renderer);
        renderer = NULL;
    }

    SDL_ResetHint(SDL_HINT_RENDER_DIRECT3D11_GPU_PREFERENCE);
    SDL_DestroyWindow(window);
    window = NULL;
    SDL_Quit();
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "d3d9_update_odd_row", d3d9_update_odd_row },
        { "d3d12_update_nv12_position", d3d12_update_nv12_position },
        { "d3d12_update_nv12_odd_size", d3d12_update_nv12_odd_size },
        { "d3d11_update_nv12_odd_size", d3d11_update_nv12_odd_size },
        { "d3d9_lock_yuv_part", d3d9_lock_yuv_part },
        { "d3d11_lock_yuv_part", d3d11_lock_yuv_part },
        { "d3d12_lock_yuv_part", d3d12_lock_yuv_part },
        { "d3d12_device_lost_after_update", d3d12_device_lost_after_update },
        { "d3d11_set_target_after_device_lost", d3d11_set_target_after_device_lost },
        { "d3d12_set_target_after_device_lost", d3d12_set_target_after_device_lost },
        { "d3d12_device_lost_before_big_frame", d3d12_device_lost_before_big_frame },
        { "d3d11_vsync_after_failed_recovery", d3d11_vsync_after_failed_recovery },
        { "d3d12_read_after_failed_recovery", d3d12_read_after_failed_recovery },
        { "d3d12_resize_after_device_lost", d3d12_resize_after_device_lost },
        { "d3d12_failed_resize", d3d12_failed_resize },
        { "d3d11_resize_after_device_lost", d3d11_resize_after_device_lost },
        { "d3d11_failed_resize", d3d11_failed_resize },
        { "d3d11_resize_during_render_target", d3d11_resize_during_render_target },
        { "d3d11_live_resize_and_flip_discard", d3d11_live_resize_and_flip_discard },
        { "d3d12_textures_after_failed_creation", d3d12_textures_after_failed_creation },
        { "d3d12_too_many_textures", d3d12_too_many_textures },
        { "d3d9_palette_scale_modes", d3d9_palette_scale_modes },
        { "d3d9_read_from_lost_device", d3d9_read_from_lost_device },
        { "d3d12_fence_event_leak", d3d12_fence_event_leak },
        { "d3d12_lock_after_failed_map", d3d12_lock_after_failed_map },
        { "d3d12_update_after_failed_batch", d3d12_update_after_failed_batch },
        { "d3d12_update_after_failed_present", d3d12_update_after_failed_present },
        { "d3d12_failed_present_with_debug_layer", d3d12_failed_present_with_debug_layer },
        { "d3d12_viewport_resets_scissor_rect", d3d12_viewport_resets_scissor_rect },
        { "d3d11_generate_texture_mipmap", d3d11_generate_texture_mipmap },
        { "gpu_generate_texture_mipmap", gpu_generate_texture_mipmap },
        { "d3d11_gpu_preference_selection", d3d11_gpu_preference_selection },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
