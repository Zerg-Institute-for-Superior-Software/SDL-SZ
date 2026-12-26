/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Fills surfaces with more than 4 GB of pixels and no gaps between the rows. */

#include "SDL_internal.h"

#include <sys/mman.h>
#include <unistd.h>

#include "regression.h"

#define PIXELS_SIZE (((size_t)4 << 30) + ((size_t)64 << 20))
#define WINDOW_SIZE ((size_t)4 << 20)

/* Maps the same 4 MB again and again, so the pixels don't need 4 GB of memory.
 * Only the first and the last part of the pixels have their own memory. The part
 * after the pixels can't be accessed. */
static Uint8 *MapPixels(void)
{
    const size_t last = PIXELS_SIZE - WINDOW_SIZE;
    size_t position;
    FILE *file;
    Uint8 *pixels;

    if (sizeof(void *) < 8) {
        SKIP("the address space is too small");
    }
    file = tmpfile();
    if (!file || ftruncate(fileno(file), (off_t)(3 * WINDOW_SIZE)) != 0) {
        SKIP("can't create a temporary file");
    }
#ifdef MAP_NORESERVE
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    pixels = (Uint8 *)mmap(NULL, PIXELS_SIZE + WINDOW_SIZE, PROT_NONE, map_flags, -1, 0);
    if (pixels == MAP_FAILED) {
        SKIP("can't reserve the address space");
    }
    for (position = 0; position < PIXELS_SIZE; position += WINDOW_SIZE) {
        const int window = (position == 0) ? 0 : (position == last) ? 2 : 1;
        if (mmap(pixels + position, WINDOW_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fileno(file), (off_t)(window * WINDOW_SIZE)) == MAP_FAILED) {
            SKIP("can't map the pixels");
        }
    }
    return pixels;
}

/* Returns the number of 32-bit values that differ in a part of the pixels */
static int CountWrongValues(const Uint8 *pixels, Uint32 expected)
{
    const Uint32 *values = (const Uint32 *)pixels;
    size_t i;
    int wrong = 0;

    for (i = 0; i < WINDOW_SIZE / sizeof(*values); ++i) {
        wrong += (values[i] != expected);
    }
    return wrong;
}

static void FillAndCheck(SDL_PixelFormat format, int w, int h, Uint32 color, Uint32 expected)
{
    Uint8 *pixels = MapPixels();
    SDL_Surface *surface;

    REQUIRE((size_t)w * h * SDL_BYTESPERPIXEL(format) == PIXELS_SIZE);
    surface = SDL_CreateSurfaceFrom(w, h, format, pixels, w * SDL_BYTESPERPIXEL(format));
    REQUIRE(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, color));
    SDL_DestroySurface(surface);

    CHECK_INT(CountWrongValues(pixels, expected), 0);
    CHECK_INT(CountWrongValues(pixels + PIXELS_SIZE / 2, expected), 0);
    CHECK_INT(CountWrongValues(pixels + PIXELS_SIZE - WINDOW_SIZE, expected), 0);
}

static void fill_4gb_with_32_bits_per_pixel(void)
{
    FillAndCheck(SDL_PIXELFORMAT_ARGB8888, 16384, 66560, 0x11223344, 0x11223344);
}

static void fill_4gb_with_16_bits_per_pixel(void)
{
    FillAndCheck(SDL_PIXELFORMAT_RGB565, 32768, 66560, 0x1234, 0x12341234);
}

static const RegressionCase cases[] = {
    { "fill_4gb_with_32_bits_per_pixel", fill_4gb_with_32_bits_per_pixel },
    { "fill_4gb_with_16_bits_per_pixel", fill_4gb_with_16_bits_per_pixel },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
