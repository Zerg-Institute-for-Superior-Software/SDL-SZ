/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Builds the YUV conversion for LoongArch SX with C versions of the intrinsics */
#include "SDL_internal.h"

#undef SDL_LSX_INTRINSICS
#define SDL_LSX_INTRINSICS 1

#include "video/yuv2rgb/yuv_rgb_lsx.c"

#include "regression.h"

#if defined(SDL_HAVE_YUV) && SDL_BYTEORDER == SDL_LIL_ENDIAN

typedef void (*ConvertFunction)(uint32_t width, uint32_t height,
                                const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
                                uint8_t *rgb, uint32_t rgb_stride,
                                YCbCrType yuv_type);

/* 16 levels of each channel, every color fills 2x2 pixels */
#define WIDTH  64
#define HEIGHT 256

static Uint8 y_plane[WIDTH * HEIGHT];
static Uint8 u_plane[WIDTH * HEIGHT / 4];
static Uint8 v_plane[WIDTH * HEIGHT / 4];
static Uint8 expected[WIDTH * HEIGHT * 4];
static Uint8 actual[WIDTH * HEIGHT * 4];

static void clamp_colors(void)
{
    static const struct {
        const char *name;
        ConvertFunction c_function;
        ConvertFunction lsx_function;
        int bytes_per_pixel;
        int blue;
    } functions[] = {
        { "rgb24", yuv420_rgb24_std, yuv420_rgb24_lsx, 3, 2 },
        { "rgba", yuv420_rgba_std, yuv420_rgba_lsx, 4, 1 },
        { "bgra", yuv420_bgra_std, yuv420_bgra_lsx, 4, 3 },
        { "argb", yuv420_argb_std, yuv420_argb_lsx, 4, 0 },
        { "abgr", yuv420_abgr_std, yuv420_abgr_lsx, 4, 2 },
    };
    static const YCbCrType types[] = { YCBCR_601_FULL, YCBCR_601_LIMITED, YCBCR_709_FULL, YCBCR_709_LIMITED };
    int i, j, k, x, y;

    for (y = 0; y < HEIGHT; ++y) {
        for (x = 0; x < WIDTH; ++x) {
            const int color = (y / 2) * (WIDTH / 2) + x / 2;
            y_plane[y * WIDTH + x] = (Uint8)((color / 256) * 17);
            u_plane[color] = (Uint8)(((color / 16) % 16) * 17);
            v_plane[color] = (Uint8)((color % 16) * 17);
        }
    }

    for (i = 0; i < (int)SDL_arraysize(functions); ++i) {
        const int pitch = WIDTH * functions[i].bytes_per_pixel;

        for (j = 0; j < (int)SDL_arraysize(types); ++j) {
            int differences = 0;

            memset(expected, 0, sizeof(expected));
            memset(actual, 0, sizeof(actual));
            functions[i].c_function(WIDTH, HEIGHT, y_plane, u_plane, v_plane, WIDTH, WIDTH / 2, expected, pitch, types[j]);
            functions[i].lsx_function(WIDTH, HEIGHT, y_plane, u_plane, v_plane, WIDTH, WIDTH / 2, actual, pitch, types[j]);
            for (k = 0; k < pitch * HEIGHT; ++k) {
                if (actual[k] != expected[k]) {
                    ++differences;
                }
            }
            printf("%s, type %d\n", functions[i].name, (int)types[j]);
            CHECK_INT(differences, 0);

            /* The last color has the maximum of all channels */
            CHECK_INT(actual[pitch * HEIGHT - functions[i].bytes_per_pixel + functions[i].blue], 255);
        }
    }
}

#else

static void clamp_colors(void)
{
    SKIP("The fake intrinsics need a little-endian machine and a build with YUV support");
}

#endif

static const RegressionCase cases[] = {
    { "clamp_colors", clamp_colors },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
