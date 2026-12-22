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

static const RegressionCase cases[] = {
    { "linear_one_pixel_wide", linear_one_pixel_wide },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
