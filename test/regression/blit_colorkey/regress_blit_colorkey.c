/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Regression tests for 2bpp and 4bpp matching-format color-key blit fast paths */
#include "SDL_internal.h"
#include "video/SDL_surface_c.h"
#include "regression.h"

typedef struct ColorKeyCase
{
    SDL_PixelFormat src_fmt;
    SDL_PixelFormat dst_fmt;
    Uint32 ckey;
    Uint32 src_pixels[6];
    Uint32 dst_init;
    Uint32 expected[6];
} ColorKeyCase;

static Uint32 ReadPixel(const SDL_Surface *surface, int x, int y)
{
    const Uint8 *p = (const Uint8 *)surface->pixels + y * surface->pitch + x * surface->fmt->bytes_per_pixel;
    if (surface->fmt->bytes_per_pixel == 2) {
        Uint16 v = 0;
        SDL_memcpy(&v, p, sizeof(v));
        return v;
    } else {
        Uint32 v = 0;
        SDL_memcpy(&v, p, sizeof(v));
        return v;
    }
}

static void WritePixel(SDL_Surface *surface, int x, int y, Uint32 pixel)
{
    Uint8 *p = (Uint8 *)surface->pixels + y * surface->pitch + x * surface->fmt->bytes_per_pixel;
    if (surface->fmt->bytes_per_pixel == 2) {
        Uint16 v = (Uint16)pixel;
        SDL_memcpy(p, &v, sizeof(v));
    } else {
        SDL_memcpy(p, &pixel, sizeof(pixel));
    }
}

static void RunColorKeyMatrix(bool unaligned)
{
    /* Covers:
     * - 2bpp RGB->RGB, RGB->RGBA (with stray X bits!), RGBA->RGB, RGBA->RGBA
     * - 4bpp RGB->RGB, RGB->RGBA (with stray X bits!), RGBA->RGB, RGBA->RGBA
     * - 10-bit 4bpp XBGR2101010 <-> ABGR2101010 (2-bit alpha!)
     */
    static const ColorKeyCase matrix[] = {
        /* RGB565 -> RGB565 */
        {
            SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB565,
            0xF81Fu,
            { 0xF81Fu, 0x07E0u, 0x001Fu, 0xF81Fu, 0xFFFFu, 0x1234u },
            0xAAAAu,
            { 0xAAAAu, 0x07E0u, 0x001Fu, 0xAAAAu, 0xFFFFu, 0x1234u }
        },
        /* XRGB1555 -> ARGB1555: colorkey ignores stray X bit (0x8000), output sets A=1 */
        {
            SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_ARGB1555,
            0x7C1Fu,
            { 0x7C1Fu, 0xFC1Fu, 0x03E0u, 0x83E0u, 0x001Fu, 0xFFFFu },
            0x1111u,
            { 0x1111u, 0x1111u, 0x83E0u, 0x83E0u, 0x801Fu, 0xFFFFu }
        },
        /* ARGB1555 -> XRGB1555: colorkey ignores alpha bit, output clears X bit */
        {
            SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_XRGB1555,
            0x03E0u,
            { 0x03E0u, 0x83E0u, 0x801Fu, 0x001Fu, 0xFC00u, 0x7C00u },
            0x5555u,
            { 0x5555u, 0x5555u, 0x001Fu, 0x001Fu, 0x7C00u, 0x7C00u }
        },
        /* ARGB1555 -> ARGB1555: preserves per-pixel alpha bit */
        {
            SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ARGB1555,
            0x001Fu,
            { 0x001Fu, 0x801Fu, 0x83E0u, 0x03E0u, 0xFC00u, 0x7C00u },
            0x2222u,
            { 0x2222u, 0x2222u, 0x83E0u, 0x03E0u, 0xFC00u, 0x7C00u }
        },
        /* XRGB4444 -> ARGB4444: ignores stray X nibble, sets A=0xF */
        {
            SDL_PIXELFORMAT_XRGB4444, SDL_PIXELFORMAT_ARGB4444,
            0x0F0Fu,
            { 0x0F0Fu, 0xAF0Fu, 0x0123u, 0x5123u, 0x0FFFu, 0x3000u },
            0x4444u,
            { 0x4444u, 0x4444u, 0xF123u, 0xF123u, 0xFFFFu, 0xF000u }
        },
        /* ARGB4444 -> ARGB4444: copies alpha nibble verbatim */
        {
            SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_ARGB4444,
            0x0F0Fu,
            { 0x0F0Fu, 0xAF0Fu, 0x2123u, 0x9123u, 0x0FFFu, 0xF000u },
            0x4444u,
            { 0x4444u, 0x4444u, 0x2123u, 0x9123u, 0x0FFFu, 0xF000u }
        },
        /* XRGB8888 -> ARGB8888: ignores stray X byte, sets A=0xFF */
        {
            SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888,
            0x00FF00FFu,
            { 0x00FF00FFu, 0xAAFF00FFu, 0x00112233u, 0x77112233u, 0xFF445566u, 0x00000000u },
            0x12345678u,
            { 0x12345678u, 0x12345678u, 0xFF112233u, 0xFF112233u, 0xFF445566u, 0xFF000000u }
        },
        /* ARGB8888 -> XRGB8888: ignores alpha on key match, clears X byte */
        {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888,
            0x00112233u,
            { 0x00112233u, 0xFF112233u, 0x80445566u, 0xFF778899u, 0x00AABBCCu, 0xDEADBEEFu },
            0x00555555u,
            { 0x00555555u, 0x00555555u, 0x00445566u, 0x00778899u, 0x00AABBCCu, 0x00ADBEEFu }
        },
        /* ARGB8888 -> ARGB8888: copies per-pixel alpha verbatim */
        {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888,
            0x00112233u,
            { 0x00112233u, 0x80112233u, 0x80445566u, 0x00778899u, 0xFFAABBCCu, 0x12345678u },
            0x99887766u,
            { 0x99887766u, 0x99887766u, 0x80445566u, 0x00778899u, 0xFFAABBCCu, 0x12345678u }
        },
        /* BGRA8888 -> BGRX8888: ignores alpha byte on key match, clears X byte */
        {
            SDL_PIXELFORMAT_BGRA8888, SDL_PIXELFORMAT_BGRX8888,
            0x11223300u,
            { 0x11223300u, 0x112233FFu, 0x44556680u, 0x778899FFu, 0xAABBCC00u, 0xDDEEFF12u },
            0x55555500u,
            { 0x55555500u, 0x55555500u, 0x44556600u, 0x77889900u, 0xAABBCC00u, 0xDDEEFF00u }
        },
        /* RGBX8888 -> RGBA8888: ignores stray X low byte, sets A=0xFF in low byte */
        {
            SDL_PIXELFORMAT_RGBX8888, SDL_PIXELFORMAT_RGBA8888,
            0x11223300u,
            { 0x11223300u, 0x11223399u, 0x44556600u, 0x44556677u, 0xAABBCCFFu, 0x00000042u },
            0x55667788u,
            { 0x55667788u, 0x55667788u, 0x445566FFu, 0x445566FFu, 0xAABBCCFFu, 0x000000FFu }
        },
        /* RGBA5551 -> RGBA5551: copies 1-bit low alpha verbatim */
        {
            SDL_PIXELFORMAT_RGBA5551, SDL_PIXELFORMAT_RGBA5551,
            0xF83Eu,
            { 0xF83Eu, 0xF83Fu, 0x07C0u, 0x07C1u, 0x003Eu, 0x003Fu },
            0x3333u,
            { 0x3333u, 0x3333u, 0x07C0u, 0x07C1u, 0x003Eu, 0x003Fu }
        },
        /* XBGR1555 -> ABGR1555: ignores stray high X bit, sets high alpha bit = 1 */
        {
            SDL_PIXELFORMAT_XBGR1555, SDL_PIXELFORMAT_ABGR1555,
            0x7C1Fu,
            { 0x7C1Fu, 0xFC1Fu, 0x03E0u, 0x83E0u, 0x001Fu, 0x0000u },
            0x3333u,
            { 0x3333u, 0x3333u, 0x83E0u, 0x83E0u, 0x801Fu, 0x8000u }
        }
    };
    const int w = 6;
    const int h = 3;
    size_t i;

    for (i = 0; i < SDL_arraysize(matrix); ++i) {
        const ColorKeyCase *tc = &matrix[i];
        Uint8 src_storage[256];
        Uint8 dst_storage[256];
        SDL_Surface *src = NULL;
        SDL_Surface *dst = NULL;
        int x, y;

        SDL_zeroa(src_storage);
        SDL_zeroa(dst_storage);

        if (unaligned) {
            const int src_bpp = SDL_BYTESPERPIXEL(tc->src_fmt);
            const int dst_bpp = SDL_BYTESPERPIXEL(tc->dst_fmt);
            src = SDL_CreateSurfaceFrom(w, h, tc->src_fmt, src_storage + 1, w * src_bpp + 1);
            dst = SDL_CreateSurfaceFrom(w, h, tc->dst_fmt, dst_storage + 1, w * dst_bpp + 1);
        } else {
            src = SDL_CreateSurface(w, h, tc->src_fmt);
            dst = SDL_CreateSurface(w, h, tc->dst_fmt);
        }
        REQUIRE(src != NULL && dst != NULL);

        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                WritePixel(src, x, y, tc->src_pixels[x]);
                WritePixel(dst, x, y, tc->dst_init);
            }
        }

        REQUIRE(SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE));
        REQUIRE(SDL_SetSurfaceColorKey(src, true, tc->ckey));
        REQUIRE(SDL_BlitSurface(src, NULL, dst, NULL));

        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                const Uint32 got = ReadPixel(dst, x, y);
                if (got != tc->expected[x]) {
                    printf("case %u (%s -> %s, unaligned=%d) at (%d,%d): got 0x%08x, expected 0x%08x\n",
                           (unsigned int)i,
                           SDL_GetPixelFormatName(tc->src_fmt),
                           SDL_GetPixelFormatName(tc->dst_fmt),
                           (int)unaligned, x, y, (unsigned int)got, (unsigned int)tc->expected[x]);
                }
                CHECK(got == tc->expected[x]);
            }
        }

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }
}

static void matching_2bpp_and_4bpp(void)
{
    RunColorKeyMatrix(false);
}

static void unaligned_matching_blits(void)
{
    RunColorKeyMatrix(true);
}

static const RegressionCase cases[] = {
    { "matching_2bpp_and_4bpp", matching_2bpp_and_4bpp },
    { "unaligned_matching_blits", unaligned_matching_blits },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
