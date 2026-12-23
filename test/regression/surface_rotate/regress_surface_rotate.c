/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Regression tests for the documentation of SDL_RotateSurface() */

#include <SDL3/SDL.h>

#include "regression.h"

/* Reads the color that the documentation of SDL_RotateSurface() gives for the background */
static SDL_Color ReadDocumentedBackground(void)
{
    char *header = (char *)SDL_LoadFile(SDL_SURFACE_HEADER, NULL);
    char *next, *end, *comment = NULL;
    int r = -1, g = -1, b = -1, a = -1;
    SDL_Color color;

    REQUIRE(header != NULL);
    end = SDL_strstr(header, "SDLCALL SDL_RotateSurface(");
    REQUIRE(end != NULL);
    *end = '\0';
    for (next = header; (next = SDL_strstr(next, "/**")) != NULL; ++next) {
        comment = next;
    }
    REQUIRE(comment != NULL);
    comment = SDL_strstr(comment, "RGBA ");
    REQUIRE(comment != NULL);
    REQUIRE(SDL_sscanf(comment, "RGBA %d/%d/%d/%d", &r, &g, &b, &a) == 4);
    SDL_free(header);

    color.r = (Uint8)r;
    color.g = (Uint8)g;
    color.b = (Uint8)b;
    color.a = (Uint8)a;
    return color;
}

static void CheckBackground(SDL_PixelFormat format, SDL_BlendMode mode, const SDL_Color *colorkey, SDL_Color expected)
{
    SDL_Surface *surface = SDL_CreateSurface(16, 16, format);
    SDL_Surface *rotated;
    SDL_Color color;

    printf("%s, blend mode 0x%x%s\n", SDL_GetPixelFormatName(format), (unsigned int)mode, colorkey ? ", with a colorkey" : "");
    REQUIRE(surface != NULL);
    REQUIRE(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 200, 100, 50, 255)));
    REQUIRE(SDL_SetSurfaceBlendMode(surface, mode));
    if (colorkey) {
        REQUIRE(SDL_SetSurfaceColorKey(surface, true, SDL_MapSurfaceRGBA(surface, colorkey->r, colorkey->g, colorkey->b, colorkey->a)));
    }
    rotated = SDL_RotateSurface(surface, 45.0f);
    REQUIRE(rotated != NULL);
    REQUIRE(rotated->w > 16 && rotated->h > 16);

    /* The corner is outside of the original surface, the center isn't */
    REQUIRE(SDL_ReadSurfacePixel(rotated, 0, 0, &color.r, &color.g, &color.b, &color.a));
    CHECK_INT(color.r, expected.r);
    CHECK_INT(color.g, expected.g);
    CHECK_INT(color.b, expected.b);
    CHECK_INT(color.a, expected.a);
    REQUIRE(SDL_ReadSurfacePixel(rotated, rotated->w / 2, rotated->h / 2, &color.r, &color.g, &color.b, &color.a));
    CHECK_INT(color.r, 200);
    CHECK_INT(color.g, 100);
    CHECK_INT(color.b, 50);
    CHECK_INT(color.a, 255);

    SDL_DestroySurface(rotated);
    SDL_DestroySurface(surface);
}

/* The background has the documented color */
static void documented_background(void)
{
    static const SDL_BlendMode modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD };
    const SDL_Color documented = ReadDocumentedBackground();
    const SDL_Color opaque = { documented.r, documented.g, documented.b, 255 };
    const SDL_Color colorkey = { 10, 20, 30, 255 };
    int i;

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        CheckBackground(SDL_PIXELFORMAT_ARGB8888, modes[i], NULL, documented);
        CheckBackground(SDL_PIXELFORMAT_RGBA32, modes[i], NULL, documented);
        CheckBackground(SDL_PIXELFORMAT_XRGB8888, modes[i], NULL, opaque);
        CheckBackground(SDL_PIXELFORMAT_RGB24, modes[i], NULL, opaque);
        CheckBackground(SDL_PIXELFORMAT_ARGB8888, modes[i], &colorkey, colorkey);
        CheckBackground(SDL_PIXELFORMAT_RGB24, modes[i], &colorkey, colorkey);
    }
}

static const RegressionCase cases[] = {
    { "documented_background", documented_background },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
