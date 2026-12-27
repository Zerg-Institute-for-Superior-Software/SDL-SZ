/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_StretchSurface() with pixels next to memory that can't be accessed. */
#include "SDL_internal.h"
#include "video/SDL_surface_c.h"

#include "regression.h"

#ifdef SDL_PLATFORM_WINDOWS
#include "../../../src/core/windows/SDL_windows.h"
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

/* Returns a page of memory between two pages that can't be accessed. It is never freed. */
static Uint8 *create_guarded_page(int *size)
{
    char *pages;
    size_t page_size;

#ifdef SDL_PLATFORM_WINDOWS
    SYSTEM_INFO info;
    DWORD old_protection;

    GetSystemInfo(&info);
    page_size = info.dwPageSize;
    pages = (char *)VirtualAlloc(NULL, 3 * page_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(pages != NULL);
    REQUIRE(VirtualProtect(pages, page_size, PAGE_NOACCESS, &old_protection));
    REQUIRE(VirtualProtect(pages + 2 * page_size, page_size, PAGE_NOACCESS, &old_protection));
#else
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    pages = (char *)mmap(NULL, 3 * page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    REQUIRE(pages != (char *)MAP_FAILED);
    REQUIRE(mprotect(pages, page_size, PROT_NONE) == 0);
    REQUIRE(mprotect(pages + 2 * page_size, page_size, PROT_NONE) == 0);
#endif

    *size = (int)page_size;
    return (Uint8 *)(pages + page_size);
}

/* Stretches one column of a surface with 2 rows, and compares that with stretching two equal columns */
static void check_one_column(SDL_Surface *src, int x, int w, int h)
{
    const SDL_Rect rect = { x, 0, 1, 2 };
    SDL_Surface *two_columns = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *expected = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *dst = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    int row;

    REQUIRE(two_columns != NULL && expected != NULL && dst != NULL);
    for (row = 0; row < 2; ++row) {
        Uint32 *pixels = (Uint32 *)((Uint8 *)two_columns->pixels + row * two_columns->pitch);
        pixels[0] = pixels[1] = ((const Uint32 *)((const Uint8 *)src->pixels + row * src->pitch))[x];
    }
    CHECK(SDL_StretchSurface(two_columns, NULL, expected, NULL, SDL_SCALEMODE_LINEAR));

    CHECK(SDL_StretchSurface(src, &rect, dst, NULL, SDL_SCALEMODE_LINEAR));
    for (row = 0; row < h; ++row) {
        CHECK(memcmp((Uint8 *)dst->pixels + row * dst->pitch, (Uint8 *)expected->pixels + row * expected->pitch, w * 4) == 0);
    }

    SDL_DestroySurface(two_columns);
    SDL_DestroySurface(expected);
    SDL_DestroySurface(dst);
}

static void linear_one_pixel_wide(void)
{
    const Uint32 pixels[2][3] = {
        { 0x12345678, 0xFF0080F1, 0xFEDCBA98 },
        { 0x87654321, 0x33FF0310, 0x01234567 },
    };
    SDL_Surface *surface;
    Uint8 *page;
    int page_size;
    int w, h;

    /* The other columns don't matter */
    surface = SDL_CreateSurfaceFrom(3, 2, SDL_PIXELFORMAT_ARGB8888, (void *)pixels, 12);
    REQUIRE(surface != NULL);
    for (w = 1; w <= 9; ++w) {
        for (h = 1; h <= 9; ++h) {
            check_one_column(surface, 0, w, h);
            check_one_column(surface, 1, w, h);
            check_one_column(surface, 2, w, h);
        }
    }
    SDL_DestroySurface(surface);

    /* There is nothing in front of the first pixel, and nothing behind the last one */
    page = create_guarded_page(&page_size);
    surface = SDL_CreateSurfaceFrom(1, 2, SDL_PIXELFORMAT_ARGB8888, page, page_size - 4);
    REQUIRE(surface != NULL);
    memcpy(page, &pixels[0][1], 4);
    memcpy(page + page_size - 4, &pixels[1][1], 4);
    for (w = 1; w <= 9; ++w) {
        for (h = 1; h <= 9; ++h) {
            check_one_column(surface, 0, w, h);
        }
    }
    SDL_DestroySurface(surface);
}

static void linear_large_source_no_step_overflow(void)
{
    /* src_w >= 32768 with dst_w == 1 previously overflowed signed 32-bit step in get_scaler_datas() */
    const int src_w = 40000;
    SDL_Surface *src = SDL_CreateSurface(src_w, 2, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *dst = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(src != NULL && dst != NULL);

    for (int y = 0; y < 2; ++y) {
        Uint32 *row = (Uint32 *)((Uint8 *)src->pixels + (size_t)y * (size_t)src->pitch);
        for (int x = 0; x < src_w; ++x) {
            row[x] = (x == 0) ? 0xFF000000u : 0xFF11AA55u;
        }
    }

    CHECK(SDL_StretchSurface(src, NULL, dst, NULL, SDL_SCALEMODE_LINEAR));
    const Uint32 out_px = *(const Uint32 *)dst->pixels;
    CHECK(out_px == 0xFF11AA55u);

    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
}

static void nearest_2x_and_row_reuse(void)
{
    SDL_Surface *src = SDL_CreateSurface(17, 13, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *dst = SDL_CreateSurface(34, 26, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(src != NULL && dst != NULL);

    for (int y = 0; y < 13; ++y) {
        Uint32 *row = (Uint32 *)((Uint8 *)src->pixels + (size_t)y * (size_t)src->pitch);
        for (int x = 0; x < 17; ++x) {
            row[x] = 0xFF000000u | ((Uint32)(y * 19) << 16) | ((Uint32)(x * 13) << 8) | (Uint32)(x ^ y);
        }
    }

    CHECK(SDL_StretchSurface(src, NULL, dst, NULL, SDL_SCALEMODE_NEAREST));
    for (int y = 0; y < 26; ++y) {
        const Uint32 *srow = (const Uint32 *)((const Uint8 *)src->pixels + (size_t)(y / 2) * (size_t)src->pitch);
        const Uint32 *drow = (const Uint32 *)((const Uint8 *)dst->pixels + (size_t)y * (size_t)dst->pitch);
        for (int x = 0; x < 34; ++x) {
            CHECK(drow[x] == srow[x / 2]);
        }
    }

    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
}

static void bmp_int32_min_and_bad_compression(void)
{
    /* Minimal 54-byte BMP header + 4 bytes payload */
    Uint8 bmp[58];
    SDL_zero(bmp);
    bmp[0] = 'B';
    bmp[1] = 'M';
    bmp[2] = sizeof(bmp);
    bmp[10] = 54; /* bfOffBits */
    bmp[14] = 40; /* biSize */
    bmp[18] = 1;  /* biWidth = 1 */
    /* biHeight = INT32_MIN (0x80000000) */
    bmp[25] = 0x80;
    bmp[26] = 1;  /* biPlanes */
    bmp[28] = 24; /* biBitCount */

    SDL_IOStream *io = SDL_IOFromConstMem(bmp, sizeof(bmp));
    REQUIRE(io != NULL);
    SDL_Surface *surf = SDL_LoadBMP_IO(io, true);
    CHECK(surf == NULL);

    /* Valid height = 1, 8bpp, but unsupported biCompression = 4 (BI_JPEG) */
    bmp[22] = 1;
    bmp[25] = 0;
    bmp[28] = 8;
    bmp[30] = 4; /* BI_JPEG */
    io = SDL_IOFromConstMem(bmp, sizeof(bmp));
    REQUIRE(io != NULL);
    surf = SDL_LoadBMP_IO(io, true);
    CHECK(surf == NULL);
}

static void yuv_p010_chroma_clamp(void)
{
    /* Pure blue (0,0,1023) and pure red (1023,0,0) in XBGR2101010 under full-range BT.601 */
    const Uint32 rgb[4] = {
        (1023u << 20), /* pure blue */
        (1023u << 20),
        (1023u << 20),
        (1023u << 20),
    };
    Uint16 p010[6];
    SDL_zero(p010);

    CHECK(SDL_ConvertPixelsAndColorspace(2, 2,
                                         SDL_PIXELFORMAT_XBGR2101010, SDL_COLORSPACE_SRGB, 0, rgb, 8,
                                         SDL_PIXELFORMAT_P010, SDL_COLORSPACE_JPEG, 0, p010, 4));
    /* U plane is at p010[4]; must clamp to (1023 << 6) = 0xFFC0, never wrap to 0 */
    CHECK(p010[4] == (Uint16)(1023u << 6));

    const Uint32 red[4] = { 1023u, 1023u, 1023u, 1023u };
    SDL_zero(p010);
    CHECK(SDL_ConvertPixelsAndColorspace(2, 2,
                                         SDL_PIXELFORMAT_XBGR2101010, SDL_COLORSPACE_SRGB, 0, red, 8,
                                         SDL_PIXELFORMAT_P010, SDL_COLORSPACE_JPEG, 0, p010, 4));
    /* V plane is at p010[5]; must clamp to (1023 << 6) = 0xFFC0, never wrap to 0 */
    CHECK(p010[5] == (Uint16)(1023u << 6));
}

static void premultiply_and_unpremultiply_exact(void)
{
    /* Exhaustively check all 256x256 (a, c) pairs with 1-byte unaligned src/dst buffers */
    Uint8 src_storage[256 * 256 * 4 + 4];
    Uint8 dst_storage[256 * 256 * 4 + 4];
    Uint8 *src_unaligned = src_storage + 1;
    Uint8 *dst_unaligned = dst_storage + 3;

    for (Uint32 a = 0; a < 256; ++a) {
        for (Uint32 c = 0; c < 256; ++c) {
            const Uint32 px = (a << 24) | (c << 16) | ((255u - c) << 8) | ((c ^ a) & 0xFFu);
            SDL_memcpy(src_unaligned + ((size_t)a * 256u + c) * 4u, &px, 4u);
        }
    }

    CHECK(SDL_PremultiplyAlpha(256, 256, SDL_PIXELFORMAT_ARGB8888, src_unaligned, 256 * 4,
                               SDL_PIXELFORMAT_ARGB8888, dst_unaligned, 256 * 4, false));

    for (Uint32 a = 0; a < 256; ++a) {
        for (Uint32 c = 0; c < 256; ++c) {
            Uint32 got = 0;
            SDL_memcpy(&got, dst_unaligned + ((size_t)a * 256u + c) * 4u, 4u);
            const Uint32 exp_r = (a * c) / 255u;
            const Uint32 exp_g = (a * (255u - c)) / 255u;
            const Uint32 exp_b = (a * ((c ^ a) & 0xFFu)) / 255u;
            const Uint32 exp_px = (a << 24) | (exp_r << 16) | (exp_g << 8) | exp_b;
            CHECK(got == exp_px);
        }
    }

    /* A caller's lock doesn't provide missing pixel storage. */
    SDL_Surface *empty = SDL_CreateSurfaceFrom(4, 2, SDL_PIXELFORMAT_ARGB8888, NULL, 0);
    REQUIRE(empty != NULL);
    REQUIRE(SDL_LockSurface(empty));
    CHECK(!SDL_UnPremultiplySurfaceAlpha(empty));
    CHECK(SDL_MUSTLOCK(empty));
    SDL_UnlockSurface(empty);
    CHECK(!SDL_MUSTLOCK(empty));
    SDL_DestroySurface(empty);

    /* Check SDL_UnPremultiplySurfaceAlpha bit-exactness against division for all (a, c) */
    SDL_Surface *surf = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surf != NULL);
    for (Uint32 a = 0; a < 256; ++a) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)a * (size_t)surf->pitch);
        for (Uint32 c = 0; c < 256; ++c) {
            row[c] = (a << 24) | (c << 16) | (c << 8) | c;
        }
    }
    CHECK(SDL_UnPremultiplySurfaceAlpha(surf));
    for (Uint32 a = 1; a < 255; ++a) {
        const Uint32 *row = (const Uint32 *)((const Uint8 *)surf->pixels + (size_t)a * (size_t)surf->pitch);
        for (Uint32 c = 0; c < 256; ++c) {
            Uint32 exp_c = (c * 255u + a / 2u) / a;
            if (exp_c > 255u) {
                exp_c = 255u;
            }
            const Uint32 exp_px = (a << 24) | (exp_c << 16) | (exp_c << 8) | exp_c;
            CHECK(row[c] == exp_px);
        }
    }
    SDL_DestroySurface(surf);
}

static const RegressionCase cases[] = {
    { "linear_one_pixel_wide", linear_one_pixel_wide },
    { "linear_large_source_no_step_overflow", linear_large_source_no_step_overflow },
    { "nearest_2x_and_row_reuse", nearest_2x_and_row_reuse },
    { "bmp_int32_min_and_bad_compression", bmp_int32_min_and_bad_compression },
    { "yuv_p010_chroma_clamp", yuv_p010_chroma_clamp },
    { "premultiply_and_unpremultiply_exact", premultiply_and_unpremultiply_exact },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
