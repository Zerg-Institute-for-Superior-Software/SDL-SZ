/**
 * Original code: automated SDL surface test written by Edgar Simo "bobbens"
 * Adapted/rewritten for test lib by Andreas Schiffler
 */

#include <stdio.h>
#ifndef _MSC_VER
#include <unistd.h>
#endif
#include <sys/stat.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_images.h"


#define CHECK_FUNC(FUNC, PARAMS)    \
{                                   \
    bool result = FUNC PARAMS;  \
    if (!result) {                  \
        SDLTest_AssertCheck(result, "Validate result from %s, expected: true, got: false, %s", #FUNC, SDL_GetError()); \
    }                               \
}

/* ================= Test Case Implementation ================== */

/* Shared test surface */

static SDL_Surface *referenceSurface = NULL;
static SDL_Surface *testSurface = NULL;

/* Fixture */

/* Create a 32-bit writable surface for blitting tests */
static void SDLCALL surfaceSetUp(void **arg)
{
    int result;
    SDL_BlendMode blendMode = SDL_BLENDMODE_NONE;
    SDL_BlendMode currentBlendMode;

    referenceSurface = SDLTest_ImageBlit(); /* For size info */
    testSurface = SDL_CreateSurface(referenceSurface->w, referenceSurface->h, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(testSurface != NULL, "Check that testSurface is not NULL");
    if (testSurface != NULL) {
        /* Disable blend mode for target surface */
        result = SDL_SetSurfaceBlendMode(testSurface, blendMode);
        SDLTest_AssertCheck(result == true, "Validate result from SDL_SetSurfaceBlendMode, expected: true, got: %i", result);
        result = SDL_GetSurfaceBlendMode(testSurface, &currentBlendMode);
        SDLTest_AssertCheck(result == true, "Validate result from SDL_GetSurfaceBlendMode, expected: true, got: %i", result);
        SDLTest_AssertCheck(currentBlendMode == blendMode, "Validate blendMode, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32, blendMode, currentBlendMode);

        /* Clear the target surface */
        result = SDL_FillSurfaceRect(testSurface, NULL, SDL_MapSurfaceRGBA(testSurface, 0, 0, 0, 255));
        SDLTest_AssertCheck(result == true, "Validate result from SDL_FillSurfaceRect, expected: true, got: %i", result);
    }
}

static void SDLCALL surfaceTearDown(void *arg)
{
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;
    SDL_DestroySurface(testSurface);
    testSurface = NULL;
}

static void DitherPalette(SDL_Palette *palette)
{
    int i;

    for (i = 0; i < palette->ncolors; i++) {
        int r, g, b;
        /* map each bit field to the full [0, 255] interval,
           so 0 is mapped to (0, 0, 0) and 255 to (255, 255, 255) */
        r = i & 0xe0;
        r |= r >> 3 | r >> 6;
        palette->colors[i].r = (Uint8)r;
        g = (i << 3) & 0xe0;
        g |= g >> 3 | g >> 6;
        palette->colors[i].g = (Uint8)g;
        b = i & 0x3;
        b |= b << 2;
        b |= b << 4;
        palette->colors[i].b = (Uint8)b;
        palette->colors[i].a = SDL_ALPHA_OPAQUE;
    }
}

/**
 * Helper that blits in a specific blend mode, -1 for color mod, -2 for alpha mod
 */
static void testBlitBlendModeWithFormats(int mode, SDL_PixelFormat src_format, SDL_PixelFormat dst_format)
{
    /* Allow up to 1 delta from theoretical value to account for rounding error */
    const int MAXIMUM_ERROR = 1;
    int ret;
    SDL_Surface *src;
    SDL_Surface *dst;
    Uint32 color;
    Uint8 srcR = 10, srcG = 128, srcB = 240, srcA = 100;
    Uint8 dstR = 128, dstG = 128, dstB = 128, dstA = 128;
    Uint8 expectedR, expectedG, expectedB, expectedA;
    Uint8 actualR, actualG, actualB, actualA;
    int deltaR, deltaG, deltaB, deltaA;

    /* Create dst surface */
    dst = SDL_CreateSurface(9, 1, dst_format);
    SDLTest_AssertCheck(dst != NULL, "Verify dst surface is not NULL");
    if (dst == NULL) {
        return;
    }

    /* Clear surface. */
    if (SDL_ISPIXELFORMAT_INDEXED(dst_format)) {
        SDL_Palette *palette = SDL_CreateSurfacePalette(dst);
        DitherPalette(palette);
        palette->colors[0].r = dstR;
        palette->colors[0].g = dstG;
        palette->colors[0].b = dstB;
        palette->colors[0].a = dstA;
        color = 0;
    } else {
        color = SDL_MapSurfaceRGBA(dst, dstR, dstG, dstB, dstA);
        SDLTest_AssertPass("Call to SDL_MapSurfaceRGBA()");
    }
    ret = SDL_FillSurfaceRect(dst, NULL, color);
    SDLTest_AssertPass("Call to SDL_FillSurfaceRect()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_FillSurfaceRect, expected: true, got: %i", ret);
    SDL_GetRGBA(color, SDL_GetPixelFormatDetails(dst->format), SDL_GetSurfacePalette(dst), &dstR, &dstG, &dstB, &dstA);

    /* Create src surface */
    src = SDL_CreateSurface(9, 1, src_format);
    SDLTest_AssertCheck(src != NULL, "Verify src surface is not NULL");
    if (src == NULL) {
        return;
    }
    if (SDL_ISPIXELFORMAT_INDEXED(src_format)) {
        SDL_Palette *palette = SDL_CreateSurfacePalette(src);
        palette->colors[0].r = srcR;
        palette->colors[0].g = srcG;
        palette->colors[0].b = srcB;
        palette->colors[0].a = srcA;
    }

    /* Reset alpha modulation */
    ret = SDL_SetSurfaceAlphaMod(src, 255);
    SDLTest_AssertPass("Call to SDL_SetSurfaceAlphaMod()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceAlphaMod(), expected: true, got: %i", ret);

    /* Reset color modulation */
    ret = SDL_SetSurfaceColorMod(src, 255, 255, 255);
    SDLTest_AssertPass("Call to SDL_SetSurfaceColorMod()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceColorMod(), expected: true, got: %i", ret);

    /* Reset color key */
    ret = SDL_SetSurfaceColorKey(src, false, 0);
    SDLTest_AssertPass("Call to SDL_SetSurfaceColorKey()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceColorKey(), expected: true, got: %i", ret);

    /* Clear surface. */
    color = SDL_MapSurfaceRGBA(src, srcR, srcG, srcB, srcA);
    SDLTest_AssertPass("Call to SDL_MapSurfaceRGBA()");
    ret = SDL_FillSurfaceRect(src, NULL, color);
    SDLTest_AssertPass("Call to SDL_FillSurfaceRect()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_FillSurfaceRect, expected: true, got: %i", ret);
    SDL_GetRGBA(color, SDL_GetPixelFormatDetails(src->format), SDL_GetSurfacePalette(src), &srcR, &srcG, &srcB, &srcA);

    /* Set blend mode. */
    if (mode >= 0) {
        ret = SDL_SetSurfaceBlendMode(src, (SDL_BlendMode)mode);
        SDLTest_AssertPass("Call to SDL_SetSurfaceBlendMode()");
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceBlendMode(..., %i), expected: true, got: %i", mode, ret);
    } else {
        ret = SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_BLEND);
        SDLTest_AssertPass("Call to SDL_SetSurfaceBlendMode()");
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceBlendMode(..., %i), expected: true, got: %i", mode, ret);
    }

    /* Test blend mode. */
#define FLOAT(X)    ((float)X / 255.0f)
    switch (mode) {
    case -1:
        /* Set color mod. */
        ret = SDL_SetSurfaceColorMod(src, srcR, srcG, srcB);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_SetSurfaceColorMod, expected: true, got: %i", ret);
        expectedR = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcR) * FLOAT(srcR)) * FLOAT(srcA) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcG) * FLOAT(srcG)) * FLOAT(srcA) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcB) * FLOAT(srcB)) * FLOAT(srcA) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case -2:
        /* Set alpha mod. */
        ret = SDL_SetSurfaceAlphaMod(src, srcA);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_SetSurfaceAlphaMod, expected: true, got: %i", ret);
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstR) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstG) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstB) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstA) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_NONE:
        expectedR = srcR;
        expectedG = srcG;
        expectedB = srcB;
        expectedA = SDL_ISPIXELFORMAT_ALPHA(dst_format) ? srcA : 255;
        break;
    case SDL_BLENDMODE_BLEND:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(srcA) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(srcA) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(srcA) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_ADD:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(srcA) + FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(srcA) + FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(srcA) + FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_ADD_PREMULTIPLIED:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) + FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) + FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) + FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_MOD:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_MUL:
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(dstR) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(dstG) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(dstB) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    default:
        SDLTest_LogError("Invalid blending mode: %d", mode);
        return;
    }

    if (SDL_ISPIXELFORMAT_INDEXED(dst_format)) {
        SDL_Palette *palette = SDL_GetSurfacePalette(dst);
        palette->colors[1].r = expectedR;
        palette->colors[1].g = expectedG;
        palette->colors[1].b = expectedB;
        palette->colors[1].a = expectedA;
    }

    /* Blitting. */
    ret = SDL_BlitSurface(src, NULL, dst, NULL);
    SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_BlitSurface, expected: true, got: %i: %s", ret, !ret ? SDL_GetError() : "success");
    if (ret) {
        SDL_ReadSurfacePixel(dst, 0, 0, &actualR, &actualG, &actualB, &actualA);
        deltaR = SDL_abs((int)actualR - expectedR);
        deltaG = SDL_abs((int)actualG - expectedG);
        deltaB = SDL_abs((int)actualB - expectedB);
        deltaA = SDL_abs((int)actualA - expectedA);
        SDLTest_AssertCheck(
            deltaR <= MAXIMUM_ERROR &&
            deltaG <= MAXIMUM_ERROR &&
            deltaB <= MAXIMUM_ERROR &&
            deltaA <= MAXIMUM_ERROR,
            "Checking %s -> %s blit results, expected %d,%d,%d,%d, got %d,%d,%d,%d",
            SDL_GetPixelFormatName(src_format),
            SDL_GetPixelFormatName(dst_format),
            expectedR, expectedG, expectedB, expectedA, actualR, actualG, actualB, actualA);
    }

    /* Clean up */
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
}

static void testBlitBlendMode(int mode)
{
    const SDL_PixelFormat src_formats[] = {
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888
    };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            testBlitBlendModeWithFormats(mode, src_formats[i], dst_formats[j]);
        }
    }
}

/* Helper to check that a file exists */
static void AssertFileExist(const char *filename)
{
    SDLTest_AssertCheck(SDL_GetPathInfo(filename, NULL), "Verify file '%s' exists", filename);
}

/* Test case functions */

/**
 * Tests creating surface with invalid format
 */
static int SDLCALL surface_testInvalidFormat(void *arg)
{
    SDL_Surface *surface;

    surface = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_UNKNOWN);
    SDLTest_AssertCheck(surface == NULL, "Verify SDL_CreateSurface(SDL_PIXELFORMAT_UNKNOWN) returned NULL");
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(32, 32, SDL_PIXELFORMAT_UNKNOWN, NULL, 0);
    SDLTest_AssertCheck(surface == NULL, "Verify SDL_CreateSurfaceFrom(SDL_PIXELFORMAT_UNKNOWN) returned NULL");
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests sprite saving and loading
 */
static int SDLCALL surface_testSaveLoad(void *arg)
{
    int ret;
    const char *sampleFilename = "testSaveLoad.tmp";
    SDL_Surface *face;
    SDL_Surface *rface;
    SDL_IOStream *stream;
    Uint8 r, g, b, a;
    Uint8 ref_r, ref_g, ref_b, ref_a;

    /* Create sample surface */
    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Save a BMP surface */
    ret = SDL_SaveBMP(face, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed BMP surface */
    rface = SDL_LoadBMP(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadBMP()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(face->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", face->w, rface->w);
        SDLTest_AssertCheck(face->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", face->h, rface->h);
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDL_ReadSurfacePixel(face, 0, 0, &ref_r, &ref_g, &ref_b, &ref_a);
        SDLTest_AssertCheck(r == ref_r &&
                            g == ref_g &&
                            b == ref_b &&
                            a == ref_a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            ref_r, ref_g, ref_b, ref_a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Save a PNG surface */
    ret = SDL_SavePNG(face, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Save a BMP surface */
    ret = SDL_SaveBMP_IO(face, stream, false);
    SDLTest_AssertPass("Call to SDL_SaveBMP_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Load a indexed BMP surface */
    rface = SDL_LoadBMP_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadBMP_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(face->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", face->w, rface->w);
        SDLTest_AssertCheck(face->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", face->h, rface->h);
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDL_ReadSurfacePixel(face, 0, 0, &ref_r, &ref_g, &ref_b, &ref_a);
        SDLTest_AssertCheck(r == ref_r &&
                            g == ref_g &&
                            b == ref_b &&
                            a == ref_a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            ref_r, ref_g, ref_b, ref_a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Save a PNG surface */
    ret = SDL_SavePNG_IO(face, stream, false);
    SDLTest_AssertPass("Call to SDL_SavePNG_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG_IO, expected: true, got: %i", ret);

    SDL_CloseIO(stream);
    SDL_DestroySurface(face);

    return TEST_COMPLETED;
}

/**
 * Tests 8-bit sprite saving and loading
 */
static int SDLCALL surface_testIndexed8SaveLoad(void *arg)
{
    int ret;
    const char *sampleFilename = "testSaveLoad.tmp";
    SDL_Surface *indexed_surface_nopal = NULL;
    SDL_Surface *indexed_surface_pal = NULL;
    SDL_Surface *rface;
    SDL_Palette *palette;
    const SDL_Color palette_colors[] = {
        { 0x00, 0x00, 0x00, SDL_ALPHA_OPAQUE },    /* Black */
        { 0xff, 0x00, 0x00, SDL_ALPHA_OPAQUE },    /* Red */
        { 0x00, 0xff, 0x00, SDL_ALPHA_OPAQUE },    /* Green */
        { 0x00, 0x00, 0xff, SDL_ALPHA_OPAQUE }     /* Blue */
    };
    SDL_IOStream *stream;
    Uint8 r, g, b, a;

    /* Create a 8-bit surface without palette */
    indexed_surface_nopal = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(indexed_surface_nopal != NULL, "SDL_CreateSurface(SDL_PIXELFORMAT_INDEX8)");
    if (!indexed_surface_nopal) {
        return TEST_ABORTED;
    }

    /* Create a 8-bit surface with palette */
    indexed_surface_pal = SDL_CreateSurface(3, 3, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(indexed_surface_pal != NULL, "Verify 8-bit surface is not NULL");
    if (indexed_surface_pal == NULL) {
        return TEST_ABORTED;
    }
    palette = SDL_CreatePalette(SDL_arraysize(palette_colors));
    SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
    if (palette == NULL) {
        return TEST_ABORTED;
    }
    SDL_SetPaletteColors(palette, palette_colors, 0, SDL_arraysize(palette_colors));
    SDL_SetSurfacePalette(indexed_surface_pal, palette);
    SDL_DestroyPalette(palette);
    /* Set a few pixels */
    if (indexed_surface_pal) {
        Uint8 *pixels = indexed_surface_pal->pixels;
        pixels[0] = 2; /* Green */
        pixels[(indexed_surface_pal->h - 1) * indexed_surface_pal->pitch + indexed_surface_pal->w - 1] = 3; /* Blue */
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as BMP: should fail */
    ret = SDL_SaveBMP(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SaveBMP(indexed surface without palette), expected: false, got: %i", ret);
    SDLTest_AssertCheck(!SDL_GetPathInfo(sampleFilename, NULL), "No file is created after trying to save a indexed surface without palette");

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as BMP: should succeed */
    ret = SDL_SaveBMP(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed BMP surface */
    rface = SDL_LoadBMP(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadBMP()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX8, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as PNG: should fail */
    ret = SDL_SavePNG(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SavePNG(indexed surface without palette), expected: false, got: %i", ret);

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as PNG: should succeed */
    ret = SDL_SavePNG(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed PNG surface */
    rface = SDL_LoadPNG(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadPNG()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Cannot save a indexed surface without palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SaveBMP_IO(indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SaveBMP_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test reloading the indexed BMP */
    rface = SDL_LoadBMP_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadBMP_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX8, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    /* Save and reload as a PNG */
    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Test saving a indexed surface without palette as a PNG: should fail */
    ret = SDL_SavePNG_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SavePNG_IO (indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a PNG: should succeed */
    ret = SDL_SavePNG_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SavePNG_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    rface = SDL_LoadPNG_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadPNG_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX8, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    SDL_DestroySurface(indexed_surface_nopal);
    SDL_DestroySurface(indexed_surface_pal);

    return TEST_COMPLETED;
}

/**
 * Tests 4-bit sprite saving and loading
 */
static int SDLCALL surface_testIndexed4SaveLoad(void *arg)
{
    int ret;
    const char *sampleFilename = "testSaveLoad.tmp";
    SDL_Surface *indexed_surface_nopal = NULL;
    SDL_Surface *indexed_surface_pal = NULL;
    SDL_Surface *rface;
    SDL_Palette *palette;
    const SDL_Color palette_colors[] = {
        { 0x00, 0x00, 0x00, SDL_ALPHA_OPAQUE },    /* Black */
        { 0xff, 0x00, 0x00, SDL_ALPHA_OPAQUE },    /* Red */
        { 0x00, 0xff, 0x00, SDL_ALPHA_OPAQUE },    /* Green */
        { 0x00, 0x00, 0xff, SDL_ALPHA_OPAQUE }     /* Blue */
    };
    SDL_IOStream *stream;
    Uint8 r, g, b, a;

    /* Create a 4-bit MSB surface without palette */
    indexed_surface_nopal = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_INDEX4MSB);
    SDLTest_AssertCheck(indexed_surface_nopal != NULL, "SDL_CreateSurface(SDL_PIXELFORMAT_INDEX4MSB)");
    if (!indexed_surface_nopal) {
        return TEST_ABORTED;
    }

    /* Create a 4-bit MSB surface with palette */
    indexed_surface_pal = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX4MSB);
    SDLTest_AssertCheck(indexed_surface_pal != NULL, "Verify 4-bit surface is not NULL");
    if (indexed_surface_pal == NULL) {
        return TEST_ABORTED;
    }
    palette = SDL_CreatePalette(SDL_arraysize(palette_colors));
    SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
    if (palette == NULL) {
        return TEST_ABORTED;
    }
    SDL_SetPaletteColors(palette, palette_colors, 0, SDL_arraysize(palette_colors));
    SDL_SetSurfacePalette(indexed_surface_pal, palette);
    SDL_DestroyPalette(palette);
    /* Set a few pixels */
    if (indexed_surface_pal) {
        Uint8 *pixels = indexed_surface_pal->pixels;
        /* (0,0) => Green, (1,0) => Red */
        pixels[0] = (2 << 4) | (1 << 0);

        /* (w-2,h-1) => Blue, (w-1,h-1) => Red */
        pixels[(indexed_surface_pal->h - 1) * indexed_surface_pal->pitch + (indexed_surface_pal->w - 1) / 2] = (3 << 4) | (1 << 0);
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as BMP: should fail */
    ret = SDL_SaveBMP(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SaveBMP(indexed surface without palette), expected: false, got: %i", ret);
    SDLTest_AssertCheck(!SDL_GetPathInfo(sampleFilename, NULL), "No file is created after trying to save a indexed surface without palette");

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as BMP: should succeed */
    ret = SDL_SaveBMP(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed BMP surface */
    rface = SDL_LoadBMP(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadBMP() (%s)", SDL_GetError());
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX4MSB, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as PNG: should fail */
    ret = SDL_SavePNG(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SavePNG(indexed surface without palette), expected: false, got: %i", ret);

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as PNG: should succeed */
    ret = SDL_SavePNG(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed PNG surface */
    rface = SDL_LoadPNG(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadPNG()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Cannot save a indexed surface without palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SaveBMP_IO(indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SaveBMP_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test reloading the indexed BMP */
    rface = SDL_LoadBMP_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadBMP_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX4MSB, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    /* Save and reload as a PNG */
    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Test saving a indexed surface without palette as a PNG: should fail */
    ret = SDL_SavePNG_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SavePNG_IO (indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a PNG: should succeed */
    ret = SDL_SavePNG_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SavePNG_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    rface = SDL_LoadPNG_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadPNG_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX8, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[2].r &&
                            g == palette_colors[2].g &&
                            b == palette_colors[2].b &&
                            a == palette_colors[2].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[2].r, palette_colors[2].g, palette_colors[2].b, palette_colors[2].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[3].r &&
                            g == palette_colors[3].g &&
                            b == palette_colors[3].b &&
                            a == palette_colors[3].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[3].r, palette_colors[3].g, palette_colors[3].b, palette_colors[3].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    SDL_DestroySurface(indexed_surface_nopal);
    SDL_DestroySurface(indexed_surface_pal);

    return TEST_COMPLETED;
}

/**
 * Tests 1-bit sprite saving and loading
 */
static int SDLCALL surface_testIndexed1SaveLoad(void *arg)
{
    int ret;
    const char *sampleFilename = "testSaveLoad.tmp";
    SDL_Surface *indexed_surface_nopal = NULL;
    SDL_Surface *indexed_surface_pal = NULL;
    SDL_Surface *rface;
    SDL_Palette *palette;
    const SDL_Color palette_colors[] = {
        { 0x00, 0x00, 0xff, SDL_ALPHA_OPAQUE },    /* Blue */
        { 0xff, 0x00, 0x00, SDL_ALPHA_OPAQUE },    /* Red */
    };
    SDL_IOStream *stream;
    Uint8 r, g, b, a;

    /* Create a 1-bit MSB surface without palette */
    indexed_surface_nopal = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_INDEX1MSB);
    SDLTest_AssertCheck(indexed_surface_nopal != NULL, "SDL_CreateSurface(SDL_PIXELFORMAT_INDEX1MSB)");
    if (!indexed_surface_nopal) {
        return TEST_ABORTED;
    }

    /* Create a 1-bit MSB surface with palette */
    indexed_surface_pal = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_INDEX1MSB);
    SDLTest_AssertCheck(indexed_surface_pal != NULL, "Verify 1-bit surface is not NULL");
    if (indexed_surface_pal == NULL) {
        return TEST_ABORTED;
    }
    palette = SDL_CreatePalette(SDL_arraysize(palette_colors));
    SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
    if (palette == NULL) {
        return TEST_ABORTED;
    }
    SDL_SetPaletteColors(palette, palette_colors, 0, SDL_arraysize(palette_colors));
    SDL_SetSurfacePalette(indexed_surface_pal, palette);
    SDL_DestroyPalette(palette);
    /* Set a few pixels */
    if (indexed_surface_pal) {
        Uint8 *pixels = indexed_surface_pal->pixels;
        /* (0,0) => Red, (1,0) => Blue, (2,0) => Blue, (3,0) => Red, (4,0) => Blue, (5,0) => Blue, (6,0) => Red, (7,0) => Red */
        pixels[0] = (1 << 7) | (0 << 6) | (0 << 5) | (1 << 4) | (0 << 3) | (0 << 2) | (1 << 1) | (1 << 0);

        /* (w-8,h-1) => Red, (w-7,h-1) => Blue, (w-6,h-1) => Blue, (w-5,h-1) => Red, (w-4,h-1) => Blue, (w-3,h-1) => Blue, (w-2,h-1) => Red, (w-1,h-1) => Blue */
        pixels[(indexed_surface_pal->h - 1) * indexed_surface_pal->pitch + (indexed_surface_pal->w - 1) / 8] = (1 << 7) | (0 << 6) | (0 << 5) | (1 << 4) | (0 << 3) | (0 << 2) | (1 << 1) | (0 << 1);
    }
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 0, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[0,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 1, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[1,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 2, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[2,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 3, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[3,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 4, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[4,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 5, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[5,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 6, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[6,0], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, 7, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[7,0], got (%d,%d,%d,%d)", r, g, b, a);

    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 8, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[w-8,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 7, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[w-7,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 6, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[w-6,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 5, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[w-5,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 4, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[w-4,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 3, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[w-3,h-1], got (%d,%d,%d,%d)", r, g, b, a);
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 2, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[1].r && g == palette_colors[1].g && b == palette_colors[1].b && a == palette_colors[1].a, "Check input color[w-2,h-1], got (%d,%d,%d,%d)", r, g, b, a);;
    ret = SDL_ReadSurfacePixel(indexed_surface_pal, indexed_surface_pal->w - 1, indexed_surface_pal->h - 1, &r, &g, &b, &a);
    SDLTest_AssertCheck(r == palette_colors[0].r && g == palette_colors[0].g && b == palette_colors[0].b && a == palette_colors[0].a, "Check input color[w-1,h-1], got (%d,%d,%d,%d)", r, g, b, a);

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as BMP: should fail */
    ret = SDL_SaveBMP(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SaveBMP(indexed surface without palette), expected: false, got: %i", ret);
    SDLTest_AssertCheck(!SDL_GetPathInfo(sampleFilename, NULL), "No file is created after trying to save a indexed surface without palette");

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as BMP: should succeed */
    ret = SDL_SaveBMP(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SaveBMP()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed BMP surface */
    rface = SDL_LoadBMP(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadBMP() (%s)", SDL_GetError());
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX1MSB, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface without palette as PNG: should fail */
    ret = SDL_SavePNG(indexed_surface_nopal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG() using an indexed surface without palette");
    SDLTest_AssertCheck(ret == false, "Verify result of SDL_SavePNG(indexed surface without palette), expected: false, got: %i", ret);

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    /* Test saving an indexed surface with palette as PNG: should succeed */
    ret = SDL_SavePNG(indexed_surface_pal, sampleFilename);
    SDLTest_AssertPass("Call to SDL_SavePNG()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG, expected: true, got: %i", ret);
    AssertFileExist(sampleFilename);

    /* Load a indexed PNG surface */
    rface = SDL_LoadPNG(sampleFilename);
    SDLTest_AssertPass("Call to SDL_LoadPNG()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    /* Delete test file; ignore errors */
    SDL_RemovePath(sampleFilename);

    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Cannot save a indexed surface without palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SaveBMP_IO(indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a BMP */
    ret = SDL_SaveBMP_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SaveBMP_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test reloading the indexed BMP */
    rface = SDL_LoadBMP_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadBMP_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadBMP_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX1MSB, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    /* Save and reload as a PNG */
    stream = SDL_IOFromDynamicMem();
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return TEST_ABORTED;
    }

    /* Test saving a indexed surface without palette as a PNG: should fail */
    ret = SDL_SavePNG_IO(indexed_surface_nopal, stream, false);
    SDLTest_AssertCheck(ret == false, "Verify result from SDL_SavePNG_IO (indexed surface without palette), expected: false, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    /* Test saving a indexed surface with palette as a PNG: should succeed */
    ret = SDL_SavePNG_IO(indexed_surface_pal, stream, false);
    SDLTest_AssertPass("Call to SDL_SavePNG_IO()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SavePNG_IO, expected: true, got: %i", ret);

    SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);

    rface = SDL_LoadPNG_IO(stream, false);
    SDLTest_AssertPass("Call to SDL_LoadPNG_IO()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_LoadPNG_IO is not NULL");
    if (rface != NULL) {
        SDLTest_AssertCheck(indexed_surface_pal->w == rface->w, "Verify width of loaded surface, expected: %i, got: %i", indexed_surface_pal->w, rface->w);
        SDLTest_AssertCheck(indexed_surface_pal->h == rface->h, "Verify height of loaded surface, expected: %i, got: %i", indexed_surface_pal->h, rface->h);
        SDLTest_AssertCheck(rface->format == SDL_PIXELFORMAT_INDEX8, "Verify format of loaded surface, expected: %s, got: %s", SDL_GetPixelFormatName(indexed_surface_pal->format), SDL_GetPixelFormatName(rface->format));
        SDL_ReadSurfacePixel(rface, 0, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, 1, 0, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 2, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[1].r &&
                            g == palette_colors[1].g &&
                            b == palette_colors[1].b &&
                            a == palette_colors[1].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[1].r, palette_colors[1].g, palette_colors[1].b, palette_colors[1].a,
                            r, g, b, a);
        SDL_ReadSurfacePixel(rface, rface->w - 1, rface->h - 1, &r, &g, &b, &a);
        SDLTest_AssertCheck(r == palette_colors[0].r &&
                            g == palette_colors[0].g &&
                            b == palette_colors[0].b &&
                            a == palette_colors[0].a,
                            "Verify color of loaded surface, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                            palette_colors[0].r, palette_colors[0].g, palette_colors[0].b, palette_colors[0].a,
                            r, g, b, a);
        SDL_DestroySurface(rface);
        rface = NULL;
    }

    SDL_CloseIO(stream);
    stream = NULL;

    SDL_DestroySurface(indexed_surface_nopal);
    SDL_DestroySurface(indexed_surface_pal);

    return TEST_COMPLETED;
}

/**
 *  Tests tiled blitting.
 */
static int SDLCALL surface_testBlitTiled(void *arg)
{
    SDL_Surface *face = NULL;
    SDL_Surface *testSurface2x = NULL;
    SDL_Surface *referenceSurface2x = NULL;
    int ret = 0;

    /* Create sample surface */
    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* Tiled blit - 1.0 scale */
    {
        ret = SDL_BlitSurfaceTiled(face, NULL, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_BlitSurfaceTiled expected: true, got: %i", ret);

        /* See if it's the same */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDLTest_ImageBlitTiled();
        ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* Tiled blit - 2.0 scale */
    {
        testSurface2x = SDL_CreateSurface(testSurface->w * 2, testSurface->h * 2, testSurface->format);
        SDLTest_AssertCheck(testSurface != NULL, "Check that testSurface2x is not NULL");
        ret = SDL_FillSurfaceRect(testSurface2x, NULL, SDL_MapSurfaceRGBA(testSurface2x, 0, 0, 0, 255));
        SDLTest_AssertCheck(ret == true, "Validate result from SDL_FillSurfaceRect, expected: true, got: %i", ret);

        ret = SDL_BlitSurfaceTiledWithScale(face, NULL, 2.0f, SDL_SCALEMODE_NEAREST, testSurface2x, NULL);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_BlitSurfaceTiledWithScale, expected: true, got: %i", ret);

        /* See if it's the same */
        referenceSurface2x = SDL_CreateSurface(referenceSurface->w * 2, referenceSurface->h * 2, referenceSurface->format);
        SDL_BlitSurfaceScaled(referenceSurface, NULL, referenceSurface2x, NULL, SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_BlitSurfaceScaled, expected: true, got: %i", ret);
        ret = SDLTest_CompareSurfaces(testSurface2x, referenceSurface2x, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* Tiled blit - very small scale */
    {
        float tiny_scale = 0.01f;
        ret = SDL_BlitSurfaceTiledWithScale(face, NULL, tiny_scale, SDL_SCALEMODE_NEAREST, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Expected SDL_BlitSurfaceTiledWithScale to succeed with very small scale: %f, got: %i", tiny_scale, ret);
    }

    /* Clean up. */
    SDL_DestroySurface(face);
    SDL_DestroySurface(testSurface2x);
    SDL_DestroySurface(referenceSurface2x);

    return TEST_COMPLETED;
}

/**
 *  Tests converting a surface with a colorkey that isn't in its palette anymore.
 */
static int SDLCALL surface_testConvertColorkeyOutsidePalette(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_Color colors[4] = {
        { 0x00, 0x00, 0x00, 0xff }, { 0xff, 0x00, 0x00, 0xff }, { 0x00, 0xff, 0x00, 0xff }, { 0x00, 0x00, 0xff, 0xff }
    };
    const int key_in_palette = 1;
    SDL_Surface *src, *dst;
    SDL_Palette *palette;
    Uint8 r, g, b, a;
    int i, x;

    src = SDL_CreateSurface(SDL_arraysize(colors), 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
    palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");
    if (!src || !palette) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
    for (x = 0; x < src->w; ++x) {
        ((Uint8 *)src->pixels)[x] = (Uint8)x;
    }

    /* The colorkey is valid for the first palette, but not for the second one */
    SDLTest_AssertCheck(SDL_CreateSurfacePalette(src) != NULL, "SDL_CreateSurfacePalette()");
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 200));
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        dst = SDL_ConvertSurfaceAndColorspace(src, formats[i], SDL_ISPIXELFORMAT_INDEXED(formats[i]) ? palette : NULL, SDL_COLORSPACE_SRGB, 0);
        SDLTest_AssertCheck(dst != NULL, "Convert to %s", SDL_GetPixelFormatName(formats[i]));
        if (!dst) {
            continue;
        }
        SDLTest_AssertCheck(!SDL_SurfaceHasColorKey(dst), "The converted surface should not have a colorkey");
        for (x = 0; x < dst->w; ++x) {
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &r, &g, &b, &a));
            SDLTest_AssertCheck(r == colors[x].r && g == colors[x].g && b == colors[x].b && a == 0xff,
                                "Pixel %d, expected: 0x%.2x,0x%.2x,0x%.2x,0xff, got: 0x%.2x,0x%.2x,0x%.2x,0x%.2x",
                                x, colors[x].r, colors[x].g, colors[x].b, r, g, b, a);
        }
        SDL_DestroySurface(dst);
    }

    /* A colorkey in the palette still works */
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key_in_palette));
    dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurface()");
    if (dst) {
        for (x = 0; x < dst->w; ++x) {
            const Uint8 expected = (x == key_in_palette) ? 0x00 : 0xff;
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, NULL, NULL, NULL, &a));
            SDLTest_AssertCheck(a == expected, "Alpha of pixel %d, expected: %d, got: %d", x, expected, a);
        }
        SDL_DestroySurface(dst);
    }

    SDL_DestroySurface(src);
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 *  Tests converting the colorkey of surfaces in all formats that have a palette.
 */
static int SDLCALL surface_testConvertColorkeyIndexed(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_Color colors[2] = {
        { 0x11, 0x22, 0x33, 0xff }, { 0x44, 0x55, 0x66, 0xff }
    };
    const Uint32 rgb[2] = { 0x112233, 0x445566 };
    /* The same colors in a different order */
    const SDL_Color dst_colors[3] = {
        { 0x00, 0x00, 0x00, 0xff }, { 0x44, 0x55, 0x66, 0xff }, { 0x11, 0x22, 0x33, 0xff }
    };
    const Uint32 dst_index[2] = { 2, 1 };
    SDL_Palette *palette, *dst_palette;
    SDL_Surface *src, *dst;
    Uint32 key, dst_key;
    int i;

    palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");
    dst_palette = SDL_CreatePalette(SDL_arraysize(dst_colors));
    SDLTest_AssertCheck(dst_palette != NULL, "SDL_CreatePalette()");
    if (!palette || !dst_palette) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
    CHECK_FUNC(SDL_SetPaletteColors, (dst_palette, dst_colors, 0, SDL_arraysize(dst_colors)));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (key = 0; key < 2; ++key) {
            src = SDL_CreateSurface(8, 1, formats[i]);
            SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
            if (!src) {
                continue;
            }
            CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key));

            dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_XRGB8888);
            SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurface(SDL_PIXELFORMAT_XRGB8888)");
            dst_key = 0;
            CHECK_FUNC(SDL_GetSurfaceColorKey, (dst, &dst_key));
            SDLTest_AssertCheck((dst_key & 0xFFFFFF) == rgb[key], "Colorkey %d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32, (int)key, rgb[key], dst_key & 0xFFFFFF);
            SDL_DestroySurface(dst);

            dst = SDL_ConvertSurfaceAndColorspace(src, SDL_PIXELFORMAT_INDEX8, dst_palette, SDL_COLORSPACE_SRGB, 0);
            SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurfaceAndColorspace(SDL_PIXELFORMAT_INDEX8)");
            dst_key = 0;
            CHECK_FUNC(SDL_GetSurfaceColorKey, (dst, &dst_key));
            SDLTest_AssertCheck(dst_key == dst_index[key], "Colorkey %d, expected: %d, got: %d", (int)key, (int)dst_index[key], (int)dst_key);
            SDL_DestroySurface(dst);

            SDL_DestroySurface(src);
        }
    }

    SDL_DestroyPalette(palette);
    SDL_DestroyPalette(dst_palette);

    return TEST_COMPLETED;
}

/* Memory functions that check whether a palette has the expected colors */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    const SDL_Palette *palette;
    const SDL_Color *expected;
    int num_calls;
    int num_changed;
} palette_watch;

static void CheckWatchedPalette(void)
{
    const SDL_Palette *palette = palette_watch.palette;

    ++palette_watch.num_calls;
    if (SDL_memcmp(palette->colors, palette_watch.expected, palette->ncolors * sizeof(*palette->colors)) != 0) {
        ++palette_watch.num_changed;
    }
}

static void *SDLCALL PaletteWatchMalloc(size_t size)
{
    CheckWatchedPalette();
    return palette_watch.malloc_func(size);
}

static void *SDLCALL PaletteWatchCalloc(size_t nmemb, size_t size)
{
    CheckWatchedPalette();
    return palette_watch.calloc_func(nmemb, size);
}

static void *SDLCALL PaletteWatchRealloc(void *mem, size_t size)
{
    CheckWatchedPalette();
    return palette_watch.realloc_func(mem, size);
}

static void SDLCALL PaletteWatchFree(void *mem)
{
    CheckWatchedPalette();
    palette_watch.free_func(mem);
}

/**
 *  Tests that converting a surface doesn't change its palette, not even temporarily.
 *
 *  The palette can be shared with a surface that is used on another thread, which could see the
 *  change at any time. This thread can only look at it when the conversion allocates memory.
 */
static int SDLCALL surface_testConvertKeepsPalette(void *arg)
{
    const struct {
        const char *name;
        SDL_Color colors[2];
        bool colorkey;      /* The colorkey is 1 */
        Uint8 expected[2];  /* The alpha of the converted colors */
    } tests[] = {
        { "palette without alpha", { { 0x11, 0x22, 0x33, 0x00 }, { 0x44, 0x55, 0x66, 0x00 } }, false, { 0xff, 0xff } },
        { "palette without alpha, with colorkey", { { 0x11, 0x22, 0x33, 0x00 }, { 0x44, 0x55, 0x66, 0x00 } }, true, { 0xff, 0x00 } },
        { "opaque palette with colorkey", { { 0x11, 0x22, 0x33, 0xff }, { 0x44, 0x55, 0x66, 0xff } }, true, { 0xff, 0x00 } },
        { "palette with alpha", { { 0x11, 0x22, 0x33, 0x80 }, { 0x44, 0x55, 0x66, 0xff } }, false, { 0x80, 0xff } },
    };
    SDL_Surface *src, *dst;
    SDL_Palette *palette;
    Uint8 r, g, b, a;
    int i, x;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        src = SDL_CreateSurface(2, 1, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
        palette = SDL_CreatePalette(2);
        SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");
        if (!src || !palette) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetPaletteColors, (palette, tests[i].colors, 0, 2));
        CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, tests[i].colorkey, 1));
        ((Uint8 *)src->pixels)[0] = 0;
        ((Uint8 *)src->pixels)[1] = 1;

        palette_watch.palette = palette;
        palette_watch.expected = tests[i].colors;
        palette_watch.num_calls = 0;
        palette_watch.num_changed = 0;
        SDL_GetMemoryFunctions(&palette_watch.malloc_func, &palette_watch.calloc_func, &palette_watch.realloc_func, &palette_watch.free_func);
        SDL_SetMemoryFunctions(PaletteWatchMalloc, PaletteWatchCalloc, PaletteWatchRealloc, PaletteWatchFree);
        dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_ARGB8888);
        SDL_SetMemoryFunctions(palette_watch.malloc_func, palette_watch.calloc_func, palette_watch.realloc_func, palette_watch.free_func);

        SDLTest_AssertCheck(palette_watch.num_calls > 0, "The conversion should allocate memory");
        SDLTest_AssertCheck(palette_watch.num_changed == 0, "Convert a surface with a %s, the palette should not change during the conversion", tests[i].name);
        SDLTest_AssertCheck(SDL_memcmp(palette->colors, tests[i].colors, sizeof(tests[i].colors)) == 0, "The palette should be the same after the conversion");
        SDLTest_AssertCheck(SDL_GetSurfacePalette(src) == palette, "The surface should still use the palette");

        SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurface()");
        if (dst) {
            for (x = 0; x < dst->w; ++x) {
                CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(r == tests[i].colors[x].r && g == tests[i].colors[x].g && b == tests[i].colors[x].b && a == tests[i].expected[x],
                                    "Pixel %d, expected: 0x%.2x,0x%.2x,0x%.2x,0x%.2x, got: 0x%.2x,0x%.2x,0x%.2x,0x%.2x", x,
                                    tests[i].colors[x].r, tests[i].colors[x].g, tests[i].colors[x].b, tests[i].expected[x], r, g, b, a);
            }
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(src);
        SDL_DestroyPalette(palette);
    }

    return TEST_COMPLETED;
}

/* Memory functions that fail once, and that keep freed memory until the end to find double frees */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int countdown;          /* The number of allocations until one fails */
    bool failed;
    void *freed[256];
    int num_freed;
    int num_double_frees;
} failing_memory;

static bool FailingMemoryShouldFail(void)
{
    if (SDL_GetCurrentThreadID() != failing_memory.thread) {
        return false;
    }
    if (failing_memory.countdown-- == 0) {
        failing_memory.failed = true;
        return true;
    }
    return false;
}

static void *SDLCALL FailingMemoryMalloc(size_t size)
{
    return FailingMemoryShouldFail() ? NULL : failing_memory.malloc_func(size);
}

static void *SDLCALL FailingMemoryCalloc(size_t nmemb, size_t size)
{
    return FailingMemoryShouldFail() ? NULL : failing_memory.calloc_func(nmemb, size);
}

static void *SDLCALL FailingMemoryRealloc(void *mem, size_t size)
{
    return FailingMemoryShouldFail() ? NULL : failing_memory.realloc_func(mem, size);
}

static void SDLCALL FailingMemoryFree(void *mem)
{
    int i;

    if (!mem || SDL_GetCurrentThreadID() != failing_memory.thread || failing_memory.num_freed == SDL_arraysize(failing_memory.freed)) {
        failing_memory.free_func(mem);
        return;
    }
    for (i = 0; i < failing_memory.num_freed; ++i) {
        if (failing_memory.freed[i] == mem) {
            ++failing_memory.num_double_frees;
            return;
        }
    }
    failing_memory.freed[failing_memory.num_freed++] = mem;
}

/* Let an allocation of this thread fail after a number of successful ones */
static void BeginFailingMemory(int countdown)
{
    failing_memory.thread = SDL_GetCurrentThreadID();
    failing_memory.countdown = countdown;
    failing_memory.failed = false;
    failing_memory.num_freed = 0;
    failing_memory.num_double_frees = 0;
    SDL_GetMemoryFunctions(&failing_memory.malloc_func, &failing_memory.calloc_func, &failing_memory.realloc_func, &failing_memory.free_func);
    SDL_SetMemoryFunctions(FailingMemoryMalloc, FailingMemoryCalloc, FailingMemoryRealloc, FailingMemoryFree);
}

/* Returns true if an allocation failed */
static bool EndFailingMemory(void)
{
    int i;

    SDL_SetMemoryFunctions(failing_memory.malloc_func, failing_memory.calloc_func, failing_memory.realloc_func, failing_memory.free_func);
    for (i = 0; i < failing_memory.num_freed; ++i) {
        failing_memory.free_func(failing_memory.freed[i]);
    }
    return failing_memory.failed;
}

/**
 *  Tests that empty surfaces and blocks of pixels can be converted to all kinds of formats.
 */
static int SDLCALL surface_testConvertEmpty(void *arg)
{
    static const struct {
        int w, h;
    } sizes[] = { { 0, 0 }, { 0, 4 }, { 4, 0 } };
    static const struct {
        SDL_PixelFormat src;
        SDL_PixelFormat dst;
    } formats[] = {
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB4444 },
        { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB1555 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA64 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA64_FLOAT },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA128_FLOAT },
        { SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_ARGB8888 }
    };
    Uint32 pixels[64], converted_pixels[64];
    int i, j;

    SDL_zeroa(pixels);
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(sizes); ++j) {
            const int w = sizes[j].w;
            const int h = sizes[j].h;
            SDL_Surface *src, *dst;

            SDL_memset(converted_pixels, 0x55, sizeof(converted_pixels));
            CHECK_FUNC(SDL_ConvertPixels, (w, h, formats[i].src, pixels, 64, formats[i].dst, converted_pixels, 64));
            SDLTest_AssertCheck(converted_pixels[0] == 0x55555555, "Convert %dx%d pixels from %s to %s, expected: nothing written, got: 0x%08" SDL_PRIx32, w, h,
                                SDL_GetPixelFormatName(formats[i].src), SDL_GetPixelFormatName(formats[i].dst), converted_pixels[0]);

            src = SDL_CreateSurfaceFrom(w, h, formats[i].src, pixels, 64);
            SDLTest_AssertCheck(src != NULL, "Create a surface with size %dx%d", w, h);
            dst = SDL_ConvertSurface(src, formats[i].dst);
            SDLTest_AssertCheck(dst != NULL && dst->w == w && dst->h == h, "Convert a surface with size %dx%d from %s to %s, expected: %dx%d, got: %dx%d", w, h,
                                SDL_GetPixelFormatName(formats[i].src), SDL_GetPixelFormatName(formats[i].dst), w, h, dst ? dst->w : -1, dst ? dst->h : -1);
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }

    return TEST_COMPLETED;
}

/**
 *  Tests that converting a surface to a format with a palette cleans up correctly if it runs out of memory.
 */
static int SDLCALL surface_testConvertToPaletteOutOfMemory(void *arg)
{
    SDL_Surface *src, *image, *dst;
    SDL_Palette *palette;
    bool failed = true;
    int i, num_colors;

    src = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
    image = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");
    if (!src || !image) {
        return TEST_ABORTED;
    }
    /* These are copied after the pixels were converted */
    CHECK_FUNC(SDL_AddSurfaceAlternateImage, (src, image));
    CHECK_FUNC(SDL_SetNumberProperty, (SDL_GetSurfaceProperties(src), "test", 1));

    for (i = 0; failed && i < 1000; ++i) {
        BeginFailingMemory(i);
        dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_INDEX8);
        palette = SDL_GetSurfacePalette(dst);
        num_colors = palette ? palette->ncolors : 0;
        SDL_DestroySurface(dst);
        failed = EndFailingMemory();

        SDLTest_AssertCheck(failing_memory.num_double_frees == 0, "Convert with failing allocation %d, expected no double frees, got: %d", i, failing_memory.num_double_frees);
        if (!failed) {
            SDLTest_AssertCheck(num_colors == 256, "The converted surface should have a palette with 256 colors, got: %d", num_colors);
        }
    }
    SDLTest_AssertCheck(!failed, "The conversion should work when no allocation fails");

    SDL_DestroySurface(src);
    SDL_DestroySurface(image);

    return TEST_COMPLETED;
}

/**
 *  Tests that converting between formats with a palette never gives a surface without one.
 */
static int SDLCALL surface_testConvertPaletteAllocationFailure(void *arg)
{
    SDL_Surface *src, *dst;
    bool failed = true;
    bool converted, has_palette;
    int i;

    src = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX4LSB);
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
    if (!src) {
        return TEST_ABORTED;
    }
    SDLTest_AssertCheck(SDL_CreateSurfacePalette(src) != NULL, "SDL_CreateSurfacePalette()");

    for (i = 0; failed && i < 1000; ++i) {
        BeginFailingMemory(i);
        dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_INDEX8);
        converted = (dst != NULL);
        has_palette = (SDL_GetSurfacePalette(dst) != NULL);
        SDL_DestroySurface(dst);
        failed = EndFailingMemory();

        if (failed) {
            SDLTest_AssertCheck(!converted || has_palette, "Convert with failing allocation %d, expected an error or a surface with a palette", i);
        } else {
            SDLTest_AssertCheck(converted && has_palette, "Convert without failing allocations, expected a surface with a palette");
        }
    }
    SDLTest_AssertCheck(!failed, "The conversion should work when no allocation fails");

    SDL_DestroySurface(src);

    return TEST_COMPLETED;
}

/**
 *  Tests converting surfaces with additional color properties.
 */
static int SDLCALL surface_testConvertColorProperties(void *arg)
{
    /* The green value of a white pixel in SDL_COLORSPACE_HDR10 (SMPTE ST 2084) with 10 bits */
    const struct {
        float white_point;  /* in nits, 0 for the default of 203 */
        int expected;
    } tests[] = {
        { 0.0f, 594 },
        { 100.0f, 520 },
        { 203.0f, 594 }
    };
    const float float_pixel[4] = { 0.5f, 0.25f, 1.5f, 1.0f };
    SDL_Surface *white, *dst, *surface, *linear;
    SDL_PropertiesID props;
    Uint32 white_pixel = 0xFFFFFFFF;
    Uint32 pixel, key;
    float r, g, b, a, value;
    int i, green;

    white = SDL_CreateSurfaceFrom(1, 1, SDL_PIXELFORMAT_XRGB8888, &white_pixel, sizeof(white_pixel));
    SDLTest_AssertCheck(white != NULL, "SDL_CreateSurfaceFrom()");
    if (!white) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetSurfaceColorKey, (white, true, SDL_MapSurfaceRGB(white, 0xff, 0xff, 0xff)));

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        props = SDL_CreateProperties();
        if (tests[i].white_point > 0.0f) {
            CHECK_FUNC(SDL_SetFloatProperty, (props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, tests[i].white_point));
        }

        pixel = 0;
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (1, 1, SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB, 0, &white_pixel, sizeof(white_pixel),
                                                    SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_HDR10, props, &pixel, sizeof(pixel)));
        green = (int)((pixel >> 10) & 0x3FF);
        SDLTest_AssertCheck(SDL_abs(green - tests[i].expected) <= 1, "Convert pixels with white point %g, expected: %d, got: %d", tests[i].white_point, tests[i].expected, green);

        dst = SDL_ConvertSurfaceAndColorspace(white, SDL_PIXELFORMAT_XRGB2101010, NULL, SDL_COLORSPACE_HDR10, props);
        SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurfaceAndColorspace()");
        if (dst) {
            pixel = *(Uint32 *)dst->pixels;
            green = (int)((pixel >> 10) & 0x3FF);
            SDLTest_AssertCheck(SDL_abs(green - tests[i].expected) <= 1, "Convert surface with white point %g, expected: %d, got: %d", tests[i].white_point, tests[i].expected, green);
            value = SDL_GetFloatProperty(SDL_GetSurfaceProperties(dst), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0.0f);
            SDLTest_AssertCheck(value == tests[i].white_point, "White point of the converted surface, expected: %g, got: %g", tests[i].white_point, value);
            key = 0;
            CHECK_FUNC(SDL_GetSurfaceColorKey, (dst, &key));
            SDLTest_AssertCheck(((key ^ pixel) & 0x3FFFFFFF) == 0, "The colorkey should match the pixel, got: 0x%.8" SDL_PRIx32 " and 0x%.8" SDL_PRIx32, key, pixel);
            SDL_DestroySurface(dst);
        }
        SDL_DestroyProperties(props);
    }
    SDL_DestroySurface(white);

    /* A copy has the same pixels and properties */
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA128_FLOAT);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    if (!surface) {
        return TEST_ABORTED;
    }
    SDL_memcpy(surface->pixels, float_pixel, sizeof(float_pixel));
    CHECK_FUNC(SDL_SetFloatProperty, (SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 2.0f));
    dst = SDL_DuplicateSurface(surface);
    SDLTest_AssertCheck(dst != NULL, "SDL_DuplicateSurface()");
    if (dst) {
        CHECK_FUNC(SDL_ReadSurfacePixelFloat, (dst, 0, 0, &r, &g, &b, &a));
        SDLTest_AssertCheck(SDL_fabsf(r - float_pixel[0]) < 0.001f && SDL_fabsf(g - float_pixel[1]) < 0.001f && SDL_fabsf(b - float_pixel[2]) < 0.001f && SDL_fabsf(a - float_pixel[3]) < 0.001f,
                            "Pixel of the copy, expected: %g,%g,%g,%g, got: %g,%g,%g,%g", float_pixel[0], float_pixel[1], float_pixel[2], float_pixel[3], r, g, b, a);
        value = SDL_GetFloatProperty(SDL_GetSurfaceProperties(dst), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0.0f);
        SDLTest_AssertCheck(value == 2.0f, "White point of the copy, expected: 2, got: %g", value);
        SDL_DestroySurface(dst);
    }
    SDL_DestroySurface(surface);

    /* The white point in nits doesn't apply to another colorspace */
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_XRGB2101010);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    if (!surface) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, SDL_COLORSPACE_HDR10));
    CHECK_FUNC(SDL_SetFloatProperty, (SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 100.0f));
    *(Uint32 *)surface->pixels = ((Uint32)520 << 20) | ((Uint32)520 << 10) | 520;
    dst = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA128_FLOAT);
    SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurface()");
    if (dst) {
        const float *pixels = (const float *)dst->pixels;
        SDLTest_AssertCheck(SDL_fabsf(pixels[1] - 1.0f) < 0.02f, "White in SDL_COLORSPACE_SRGB_LINEAR, expected: 1, got: %g", pixels[1]);
        SDL_DestroySurface(dst);
    }

    /* A new white point in the same colorspace doesn't change how the image looks */
    props = SDL_CreateProperties();
    CHECK_FUNC(SDL_SetFloatProperty, (props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 200.0f));
    dst = SDL_ConvertSurfaceAndColorspace(surface, SDL_PIXELFORMAT_XBGR2101010, NULL, SDL_COLORSPACE_HDR10, props);
    SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurfaceAndColorspace()");
    if (dst) {
        linear = SDL_ConvertSurface(dst, SDL_PIXELFORMAT_RGBA128_FLOAT);
        SDLTest_AssertCheck(linear != NULL, "SDL_ConvertSurface()");
        if (linear) {
            const float *pixels = (const float *)linear->pixels;
            SDLTest_AssertCheck(SDL_fabsf(pixels[1] - 1.0f) < 0.1f, "White after changing the white point, expected: 1, got: %g", pixels[1]);
            SDL_DestroySurface(linear);
        }
        SDL_DestroySurface(dst);
    }
    SDL_DestroyProperties(props);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests scaled blits with a source rectangle that is much larger than the source
 */
static int SDLCALL surface_testBlitScaledLargeSourceRect(void *arg)
{
    const int size = 4096;
    /* The source starts in the middle of all these source rectangles, so it has to start in the middle of the destination */
    const int offsets[] = { -4096, -100000, -409600, -614400, -100000000 };
    int i, j, k;

    for (i = 0; i < 2; ++i) {
        const bool vertical = (i == 1);
        SDL_Surface *src = SDL_CreateSurface(vertical ? 1 : size, vertical ? size : 1, SDL_PIXELFORMAT_INDEX8);
        SDL_Surface *dst = SDL_CreateSurface(vertical ? 1 : size, vertical ? size : 1, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create %dx%d surfaces", vertical ? 1 : size, vertical ? size : 1);
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        DitherPalette(SDL_CreateSurfacePalette(src));
        CHECK_FUNC(SDL_SetSurfacePalette, (dst, SDL_GetSurfacePalette(src)));
        CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, 0xFF));

        for (j = 0; j < SDL_arraysize(offsets); ++j) {
            const int length = -2 * offsets[j];
            /* The exact length of the scaled source is not an integer in most cases */
            const double scaled = (double)size * size / length;
            int first = -1;
            int count = 0;
            SDL_Rect srcrect = { 0, 0, 1, 1 };

            if (vertical) {
                srcrect.y = offsets[j];
                srcrect.h = length;
            } else {
                srcrect.x = offsets[j];
                srcrect.w = length;
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
            CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, NULL, SDL_SCALEMODE_NEAREST));
            for (k = 0; k < size; ++k) {
                if (((Uint8 *)dst->pixels)[k * (vertical ? dst->pitch : 1)] != 0) {
                    if (first < 0) {
                        first = k;
                    }
                    ++count;
                }
            }
            SDLTest_AssertCheck(SDL_fabs(count - scaled) <= 1.0, "Source rectangle {%d,%d,%d,%d}, expected length: %g, got: %d", srcrect.x, srcrect.y, srcrect.w, srcrect.h, scaled, count);
            SDLTest_AssertCheck(first == size / 2, "Source rectangle {%d,%d,%d,%d}, expected start: %d, got: %d", srcrect.x, srcrect.y, srcrect.w, srcrect.h, size / 2, first);
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a clipped scaled blit doesn't change the source, and draws the right part of it
 */
static int SDLCALL surface_testBlitScaledClippedRLE(void *arg)
{
    const Uint32 image[8] = {
        0x111111, 0x222222, 0x333333, 0x444444,
        0x555555, 0x666666, 0x777777, 0xFF00FF
    };
    const Uint32 key = 0xFF00FF;
    const Uint32 background = 0xABCDEF;
    const SDL_Rect srcrect = { 1, 1, 2, 1 };
    const SDL_Rect dstrect = { -2, 1, 4, 2 };
    Uint32 pixels[8];
    SDL_Surface *src, *dst;
    int i, x, y;

    dst = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    /* Without RLE, with RLE, and with RLE and pixels that belong to the application */
    for (i = 0; i < 3; ++i) {
        const char *name = (i == 0) ? "no RLE" : (i == 1) ? "RLE" : "RLE and preallocated pixels";

        if (i == 2) {
            src = SDL_CreateSurfaceFrom(4, 2, SDL_PIXELFORMAT_XRGB8888, pixels, 4 * (int)sizeof(pixels[0]));
        } else {
            src = SDL_CreateSurface(4, 2, SDL_PIXELFORMAT_XRGB8888);
        }
        SDLTest_AssertCheck(src != NULL, "Create a surface with %s", name);
        if (!src) {
            continue;
        }
        SDL_memcpy(src->pixels, image, sizeof(image));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key));
        CHECK_FUNC(SDL_SetSurfaceRLE, (src, (i > 0)));

        /* This is when the surface is encoded */
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));

        /* Only the right half of the scaled image is visible */
        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
        CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, &dstrect, SDL_SCALEMODE_NEAREST));
        for (y = 0; y < dst->h; ++y) {
            for (x = 0; x < dst->w; ++x) {
                const Uint32 expected = (x < 2 && (y == 1 || y == 2)) ? image[4 + 2] : background;
                const Uint32 actual = ((Uint32 *)((Uint8 *)dst->pixels + y * dst->pitch))[x] & 0xFFFFFF;
                SDLTest_AssertCheck(actual == expected, "Scaled blit with %s, pixel %d,%d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32, name, x, y, expected, actual);
            }
        }

        /* The source still has all of its pixels */
        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
        for (x = 0; x < SDL_arraysize(image); ++x) {
            const Uint32 expected = (image[x] == key) ? background : image[x];
            const Uint32 actual = ((Uint32 *)((Uint8 *)dst->pixels + (x / 4) * dst->pitch))[x % 4] & 0xFFFFFF;
            SDLTest_AssertCheck(actual == expected, "Blit after the scaled blit with %s, pixel %d,%d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32, name, x % 4, x / 4, expected, actual);
        }
        CHECK_FUNC(SDL_LockSurface, (src));
        SDLTest_AssertCheck(src->pixels && SDL_memcmp(src->pixels, image, sizeof(image)) == 0, "The source pixels should not change");
        SDL_UnlockSurface(src);
        SDL_DestroySurface(src);
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests a clipped scaled blit from one part of a surface to another part of it
 */
static int SDLCALL surface_testBlitScaledClippedSelf(void *arg)
{
    const int size = 8;
    const Uint32 guard = 0xDEADBEEF;
    const SDL_Rect srcrect = { 1, 2, 3, 3 };
    const SDL_Rect dstrect = { 4, 5, 6, 6 }; /* The surface ends in the middle of it */
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    Uint32 pixels[8 * 16]; /* The second half is not a part of the surface */
    Uint32 expected[8 * 16];
    SDL_Surface *surface;
    int i, x, y;

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (y = 0; y < 16; ++y) {
            for (x = 0; x < size; ++x) {
                Uint32 color = guard;
                if (y < size) {
                    /* The scaled part has a single color with the linear mode, so that the result isn't filtered */
                    color = 0x010000 * x + 0x000100 * y;
                    if (modes[i] == SDL_SCALEMODE_LINEAR && x >= 1 && x < 4 && y >= 2 && y < 5) {
                        color = 0x123456;
                    }
                }
                pixels[y * size + x] = color;
            }
        }
        SDL_memcpy(expected, pixels, sizeof(expected));
        for (y = 5; y < size; ++y) {
            for (x = 4; x < size; ++x) {
                expected[y * size + x] = pixels[(2 + (y - 5) / 2) * size + 1 + (x - 4) / 2];
            }
        }

        surface = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_XRGB8888, pixels, size * (int)sizeof(pixels[0]));
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
        if (!surface) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_BlitSurfaceScaled, (surface, &srcrect, surface, &dstrect, modes[i]));
        SDL_DestroySurface(surface);

        for (y = 0; y < 16; ++y) {
            for (x = 0; x < size; ++x) {
                const Uint32 mask = (y < size) ? 0x00FFFFFF : 0xFFFFFFFF;
                if ((pixels[y * size + x] & mask) != (expected[y * size + x] & mask)) {
                    SDLTest_AssertCheck(false, "Scale mode %d, pixel %d,%d%s, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32,
                                        (int)modes[i], x, y, (y < size) ? "" : " after the end of the surface", expected[y * size + x], pixels[y * size + x]);
                }
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests linear scaled blits from surfaces with a colorkey
 */
static int SDLCALL surface_testBlitScaledLinearColorkey(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_RGB565,
    };
    const int num_alpha_formats = 3; /* The first ones in the list can have translucent pixels */
    static const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_ARGB8888,
    };
    /* Results for green on the background color, see SDL_blendmode.h and the table at SDL_BlitSurface() */
    static const struct
    {
        const char *name;
        SDL_BlendMode mode;
        Uint8 alpha;
        Uint8 alpha_mod;
        SDL_Color expected;
    } blends[] = {
        { "NONE", SDL_BLENDMODE_NONE, 255, 255, { 0, 255, 0, 255 } },
        { "NONE with alpha mod", SDL_BLENDMODE_NONE, 255, 128, { 0, 255, 0, 128 } },
        { "NONE with alpha", SDL_BLENDMODE_NONE, 136, 255, { 0, 255, 0, 136 } },
        { "BLEND", SDL_BLENDMODE_BLEND, 255, 255, { 0, 255, 0, 255 } },
        { "BLEND with alpha mod", SDL_BLENDMODE_BLEND, 255, 128, { 8, 144, 24, 255 } },
        { "BLEND with alpha", SDL_BLENDMODE_BLEND, 136, 255, { 7, 151, 22, 255 } },
        { "BLEND_PREMULTIPLIED", SDL_BLENDMODE_BLEND_PREMULTIPLIED, 255, 255, { 0, 255, 0, 255 } },
        { "ADD", SDL_BLENDMODE_ADD, 255, 255, { 16, 255, 48, 255 } },
        { "ADD_PREMULTIPLIED", SDL_BLENDMODE_ADD_PREMULTIPLIED, 255, 255, { 16, 255, 48, 255 } },
        { "MOD", SDL_BLENDMODE_MOD, 255, 255, { 0, 32, 0, 255 } },
        { "MUL", SDL_BLENDMODE_MUL, 255, 255, { 0, 32, 0, 255 } },
    };
    const SDL_Color background = { 16, 32, 48, 255 };
    /* The source rectangle has 4 pixels with the colorkey around 4x4 green ones, everything else is green */
    const SDL_Rect srcrect = { 2, 3, 12, 12 };
    const SDL_Rect sprite = { 6, 7, 4, 4 };
    const SDL_Rect dstrect = { 1, 1, 48, 48 };
    int i, j, k, rle, x, y;

    for (j = 0; j < SDL_arraysize(blends); ++j) {
        const int num_formats = (blends[j].alpha != 255) ? num_alpha_formats : SDL_arraysize(formats);

        for (i = 0; i < num_formats; ++i) {
            for (rle = 0; rle < 2; ++rle) {
                SDL_Surface *src = SDL_CreateSurface(20, 20, formats[i]);
                Uint32 key, green;

                SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
                if (!src) {
                    return TEST_ABORTED;
                }
                if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                    SDL_Color colors[2] = { { 255, 0, 255, 255 }, { 0, 255, 0, 255 } };
                    colors[1].a = blends[j].alpha;
                    CHECK_FUNC(SDL_SetPaletteColors, (SDL_CreateSurfacePalette(src), colors, 0, 2));
                    key = 0;
                    green = 1;
                } else {
                    key = SDL_MapSurfaceRGB(src, 255, 0, 255);
                    green = SDL_MapSurfaceRGBA(src, 0, 255, 0, blends[j].alpha);
                }
                CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, green));
                CHECK_FUNC(SDL_FillSurfaceRect, (src, &srcrect, key));
                CHECK_FUNC(SDL_FillSurfaceRect, (src, &sprite, green));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key));
                CHECK_FUNC(SDL_SetSurfaceRLE, (src, rle != 0));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, blends[j].mode));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, blends[j].alpha_mod));

                for (k = 0; k < SDL_arraysize(dst_formats); ++k) {
                    const bool dst_alpha = SDL_ISPIXELFORMAT_ALPHA(dst_formats[k]);
                    /* The edges can't be blended if the alpha has to be copied */
                    const bool copies_alpha = SDL_ISPIXELFORMAT_ALPHA(formats[i]) || blends[j].alpha != 255 || (blends[j].alpha_mod != 255 && dst_alpha);
                    const bool blended_edges = (blends[j].mode == SDL_BLENDMODE_BLEND || blends[j].mode == SDL_BLENDMODE_ADD ||
                                                (blends[j].mode == SDL_BLENDMODE_NONE && !copies_alpha));
                    SDL_Surface *dst = SDL_CreateSurface(50, 50, dst_formats[k]);
                    int wrong_key = 0, wrong_edge = 0, wrong_sprite = 0;

                    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(dst_formats[k]));
                    if (!dst) {
                        SDL_DestroySurface(src);
                        return TEST_ABORTED;
                    }
                    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background.r, background.g, background.b)));
                    CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, &dstrect, SDL_SCALEMODE_LINEAR));

                    for (y = 0; y < dst->h; ++y) {
                        for (x = 0; x < dst->w; ++x) {
                            /* The distance from the center of the sprite, its edge is at 8 and is filtered up to 2 pixels away */
                            const int distance = SDL_max(SDL_abs(2 * x + 1 - dst->w), SDL_abs(2 * y + 1 - dst->h)) / 2;
                            Uint8 r = 0, g = 0, b = 0, a = 0;

                            if (!SDL_ReadSurfacePixel(dst, x, y, &r, &g, &b, &a)) {
                                ++wrong_key;
                            }
                            if (distance > 10) {
                                if (r != background.r || g != background.g || b != background.b || a != background.a) {
                                    ++wrong_key;
                                }
                            } else if (distance < 5) {
                                const SDL_Color *expected = &blends[j].expected;
                                const int expected_alpha = dst_alpha ? expected->a : 255;
                                if (SDL_abs(r - expected->r) > 1 || SDL_abs(g - expected->g) > 1 || SDL_abs(b - expected->b) > 1 || SDL_abs(a - expected_alpha) > 1) {
                                    ++wrong_sprite;
                                }
                            } else if (blended_edges) {
                                /* There's no red in the sprite. The colorkey is at most half visible with half of the alpha. */
                                if (r > 255 / 4 + background.r) {
                                    ++wrong_edge;
                                }
                            }
                        }
                    }
                    SDLTest_AssertCheck(wrong_key == 0 && wrong_edge == 0 && wrong_sprite == 0,
                                        "%s%s to %s, %s: wrong pixels in the area with the colorkey: %d, at the edge: %d, in the sprite: %d, expected: 0, 0, 0",
                                        SDL_GetPixelFormatName(formats[i]), rle ? " with RLE" : "", SDL_GetPixelFormatName(dst_formats[k]),
                                        blends[j].name, wrong_key, wrong_edge, wrong_sprite);
                    SDL_DestroySurface(dst);
                }
                SDL_DestroySurface(src);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that scaled blits of formats with less than 8 bits per pixel use the blend mode
 */
static int SDLCALL surface_testBlitScaledBitmapBlendMode(void *arg)
{
    static const struct
    {
        SDL_PixelFormat format;
        Uint8 filled; /* A byte with all pixels set to index 1 */
    } formats[] = {
        { SDL_PIXELFORMAT_INDEX1LSB, 0xFF },
        { SDL_PIXELFORMAT_INDEX1MSB, 0xFF },
        { SDL_PIXELFORMAT_INDEX2LSB, 0x55 },
        { SDL_PIXELFORMAT_INDEX2MSB, 0x55 },
        { SDL_PIXELFORMAT_INDEX4LSB, 0x11 },
        { SDL_PIXELFORMAT_INDEX4MSB, 0x11 },
    };
    /* Results for a gray of 64 on a gray of 100, see the formulas in SDL_blendmode.h */
    static const struct
    {
        const char *name;
        SDL_BlendMode mode;
        Uint8 alpha;
        bool colorkey;
        int expected;
    } blends[] = {
        { "NONE", SDL_BLENDMODE_NONE, 128, false, 64 },
        { "NONE with a colorkey", SDL_BLENDMODE_NONE, 128, true, 64 },
        { "NONE with a colorkey and opaque colors", SDL_BLENDMODE_NONE, 255, true, 64 },
        { "BLEND", SDL_BLENDMODE_BLEND, 128, false, 82 },
        { "BLEND with a colorkey", SDL_BLENDMODE_BLEND, 128, true, 82 },
        { "BLEND_PREMULTIPLIED", SDL_BLENDMODE_BLEND_PREMULTIPLIED, 128, false, 114 },
        { "BLEND_PREMULTIPLIED with a colorkey", SDL_BLENDMODE_BLEND_PREMULTIPLIED, 128, true, 114 },
        { "ADD", SDL_BLENDMODE_ADD, 128, false, 132 },
        { "ADD with a colorkey", SDL_BLENDMODE_ADD, 128, true, 132 },
        { "ADD_PREMULTIPLIED with a colorkey", SDL_BLENDMODE_ADD_PREMULTIPLIED, 128, true, 164 },
        { "MOD", SDL_BLENDMODE_MOD, 255, false, 25 },
        { "MOD with a colorkey", SDL_BLENDMODE_MOD, 255, true, 25 },
        { "MUL", SDL_BLENDMODE_MUL, 128, false, 75 },
        { "MUL with a colorkey", SDL_BLENDMODE_MUL, 128, true, 75 },
    };
    static const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const int w = 16, h = 2;
    int i, j, k, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(blends); ++j) {
            SDL_Color colors[2] = { { 200, 200, 200, 255 }, { 64, 64, 64, 255 } };
            SDL_Surface *src = SDL_CreateSurface(w, h, formats[i].format);
            SDL_Surface *dst = SDL_CreateSurface(2 * w, 2 * h, SDL_PIXELFORMAT_XRGB8888);
            SDL_Palette *palette = src ? SDL_CreateSurfacePalette(src) : NULL;

            SDLTest_AssertCheck(src && dst && palette, "Create the surfaces");
            if (!src || !dst || !palette) {
                SDL_DestroySurface(src);
                SDL_DestroySurface(dst);
                return TEST_ABORTED;
            }

            /* The left half has the index 0, the right half has the index 1 */
            colors[1].a = blends[j].alpha;
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, 2));
            for (y = 0; y < h; ++y) {
                const int size = w * SDL_BITSPERPIXEL(formats[i].format) / 8;
                Uint8 *row = (Uint8 *)src->pixels + y * src->pitch;
                SDL_memset(row, 0, size / 2);
                SDL_memset(row + size / 2, formats[i].filled, size / 2);
            }
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, blends[j].mode));
            if (blends[j].colorkey) {
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
            }

            for (k = 0; k < SDL_arraysize(modes); ++k) {
                SDL_BlendMode mode = SDL_BLENDMODE_INVALID;
                Uint8 r = 0, g = 0, b = 0, a = 0;

                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, 100, 100, 100)));
                CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, NULL, modes[k]));

                /* These pixels are far enough from the edge for the linear mode */
                CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 2 * w - 4, 1, &r, &g, &b, &a));
                SDLTest_AssertCheck(SDL_abs(r - blends[j].expected) <= 1 && r == g && r == b,
                                    "%s, %s, scale mode %d, expected: %d, got: %d,%d,%d",
                                    SDL_GetPixelFormatName(formats[i].format), blends[j].name, (int)modes[k], blends[j].expected, r, g, b);
                if (blends[j].colorkey) {
                    CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 4, 1, &r, &g, &b, &a));
                    SDLTest_AssertCheck(r == 100 && g == 100 && b == 100,
                                        "%s, %s, scale mode %d, pixel with the colorkey, expected: 100, got: %d,%d,%d",
                                        SDL_GetPixelFormatName(formats[i].format), blends[j].name, (int)modes[k], r, g, b);
                }

                CHECK_FUNC(SDL_GetSurfaceBlendMode, (src, &mode));
                SDLTest_AssertCheck(mode == blends[j].mode, "The blend mode of the source is unchanged");
            }

            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests clipped scaled blits from formats with less than 8 bits per pixel
 */
static int SDLCALL surface_testBlitScaledClippedBitmap(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB,
        SDL_PIXELFORMAT_INDEX1MSB,
        SDL_PIXELFORMAT_INDEX2LSB,
        SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB,
        SDL_PIXELFORMAT_INDEX4MSB,
    };
    static const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_Rect srcrect = { 3, 1, 9, 5 };
    const SDL_Rect dstrect = { -5, 2, 18, 10 }; /* Clipped at the left and at the bottom */
    const SDL_Rect fullrect = { 5, 2, 18, 10 };
    const int shift = 10; /* From dstrect to fullrect */
    const Uint32 background = 0x123456;
    int i, j, x, y, colorkey;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int bits = SDL_BITSPERPIXEL(formats[i]);
        const bool msb = (SDL_PIXELORDER(formats[i]) == SDL_BITMAPORDER_1234);
        SDL_Surface *src = SDL_CreateSurface(24, 8, formats[i]);
        SDL_Surface *dst = SDL_CreateSurface(15, 9, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *full = SDL_CreateSurface(30, 20, SDL_PIXELFORMAT_XRGB8888);
        SDL_Palette *palette = src ? SDL_CreateSurfacePalette(src) : NULL;
        Uint32 seed = 12345;

        SDLTest_AssertCheck(src && dst && full && palette, "Create the surfaces");
        if (!src || !dst || !full || !palette) {
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
            SDL_DestroySurface(full);
            return TEST_ABORTED;
        }

        for (x = 0; x < palette->ncolors; ++x) {
            SDL_Color color;
            color.r = (Uint8)(x * 16);
            color.g = (Uint8)(255 - x * 16);
            color.b = (Uint8)(x * 5 + 3);
            color.a = SDL_ALPHA_OPAQUE;
            CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, x, 1));
        }
        for (y = 0; y < src->h; ++y) {
            for (x = 0; x < src->w * bits / 8; ++x) {
                seed = seed * 1103515245 + 12345;
                ((Uint8 *)src->pixels)[y * src->pitch + x] = (Uint8)(seed >> 16);
            }
        }

        for (colorkey = 0; colorkey < 2; ++colorkey) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, colorkey != 0, 1));

            for (j = 0; j < SDL_arraysize(modes); ++j) {
                int wrong = 0;

                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
                CHECK_FUNC(SDL_FillSurfaceRect, (full, NULL, background));
                CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, full, &fullrect, modes[j]));
                CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, &dstrect, modes[j]));

                for (y = 0; y < dst->h; ++y) {
                    for (x = 0; x < dst->w; ++x) {
                        const Uint32 got = ((Uint32 *)((Uint8 *)dst->pixels + y * dst->pitch))[x] & 0xFFFFFF;
                        Uint32 expected = ((Uint32 *)((Uint8 *)full->pixels + y * full->pitch))[x + shift] & 0xFFFFFF;

                        if (modes[j] == SDL_SCALEMODE_NEAREST) {
                            /* Calculate the color from the pixels of the source */
                            expected = background;
                            if (x < dstrect.x + dstrect.w && y >= dstrect.y) {
                                const int bit = (srcrect.x + (x - dstrect.x) / 2) * bits;
                                const Uint8 value = ((Uint8 *)src->pixels)[(srcrect.y + (y - dstrect.y) / 2) * src->pitch + bit / 8];
                                const int index = (value >> (msb ? (8 - bits - bit % 8) : (bit % 8))) & ((1 << bits) - 1);
                                if (!colorkey || index != 1) {
                                    const SDL_Color *color = &palette->colors[index];
                                    expected = ((Uint32)color->r << 16) | ((Uint32)color->g << 8) | color->b;
                                }
                            }
                        }
                        if (got != expected) {
                            if (!wrong) {
                                SDLTest_LogError("%s, scale mode %d, colorkey %d, pixel %d,%d: expected 0x%.6" SDL_PRIx32 ", got 0x%.6" SDL_PRIx32,
                                                 SDL_GetPixelFormatName(formats[i]), (int)modes[j], colorkey, x, y, expected, got);
                            }
                            ++wrong;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "%s, scale mode %d, colorkey %d: wrong pixels, expected: 0, got: %d",
                                    SDL_GetPixelFormatName(formats[i]), (int)modes[j], colorkey, wrong);
            }
        }

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
        SDL_DestroySurface(full);
    }

    return TEST_COMPLETED;
}

/**
 * Tests clipped scaled blits from YUV formats
 */
static int SDLCALL surface_testBlitScaledClippedYUV(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12,
        SDL_PIXELFORMAT_IYUV,
        SDL_PIXELFORMAT_YUY2,
    };
    static const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_Rect left = { 0, 0, 8, 16 };
    const SDL_Rect srcrect = { 4, 2, 8, 8 };
    const SDL_Rect dstrect = { 8, 8, 16, 16 }; /* Clipped at the right and at the bottom */
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *rgb = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *dst = SDL_CreateSurface(20, 20, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *full = SDL_CreateSurface(24, 24, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *src;

        SDLTest_AssertCheck(rgb && dst && full, "Create the surfaces");
        if (!rgb || !dst || !full) {
            SDL_DestroySurface(rgb);
            SDL_DestroySurface(dst);
            SDL_DestroySurface(full);
            return TEST_ABORTED;
        }

        CHECK_FUNC(SDL_FillSurfaceRect, (rgb, NULL, 0x2060C0));
        CHECK_FUNC(SDL_FillSurfaceRect, (rgb, &left, 0xC08020));
        src = SDL_ConvertSurface(rgb, formats[i]);
        SDLTest_AssertCheck(src != NULL, "Convert to %s", SDL_GetPixelFormatName(formats[i]));
        SDL_DestroySurface(rgb);
        if (!src) {
            SDL_DestroySurface(dst);
            SDL_DestroySurface(full);
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            int wrong = 0;
            Uint8 r = 0, g = 0, b = 0;

            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
            CHECK_FUNC(SDL_FillSurfaceRect, (full, NULL, 0));
            CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, full, &dstrect, modes[j]));
            CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, &dstrect, modes[j]));

            for (y = 0; y < dst->h; ++y) {
                for (x = 0; x < dst->w; ++x) {
                    const Uint32 got = ((Uint32 *)((Uint8 *)dst->pixels + y * dst->pitch))[x] & 0xFFFFFF;
                    const Uint32 expected = ((Uint32 *)((Uint8 *)full->pixels + y * full->pitch))[x] & 0xFFFFFF;
                    if (got != expected) {
                        ++wrong;
                    }
                }
            }
            SDLTest_AssertCheck(wrong == 0, "%s, scale mode %d: wrong pixels, expected: 0, got: %d",
                                SDL_GetPixelFormatName(formats[i]), (int)modes[j], wrong);

            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 9, 12, &r, &g, &b, NULL));
            SDLTest_AssertCheck(SDL_abs(r - 0xC0) <= 8 && SDL_abs(g - 0x80) <= 8 && SDL_abs(b - 0x20) <= 8,
                                "%s, scale mode %d, left color, expected: about 192,128,32, got: %d,%d,%d",
                                SDL_GetPixelFormatName(formats[i]), (int)modes[j], r, g, b);
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 19, 12, &r, &g, &b, NULL));
            SDLTest_AssertCheck(SDL_abs(r - 0x20) <= 8 && SDL_abs(g - 0x60) <= 8 && SDL_abs(b - 0xC0) <= 8,
                                "%s, scale mode %d, right color, expected: about 32,96,192, got: %d,%d,%d",
                                SDL_GetPixelFormatName(formats[i]), (int)modes[j], r, g, b);
        }

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
        SDL_DestroySurface(full);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the alpha mod isn't used in scaled blits of bitmaps without blending, with and without a colorkey
 */
static int SDLCALL surface_testBlitScaledBitmapAlphaMod(void *arg)
{
    static const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888 };
    const SDL_Color colors[2] = { { 200, 200, 200, 255 }, { 64, 64, 64, 255 } };
    SDL_Surface *src = SDL_CreateSurface(16, 2, SDL_PIXELFORMAT_INDEX4MSB);
    SDL_Palette *palette = src ? SDL_CreateSurfacePalette(src) : NULL;
    int i, y, colorkey, blend, format;

    SDLTest_AssertCheck(src && palette, "Create the source");
    if (!src || !palette) {
        SDL_DestroySurface(src);
        return TEST_ABORTED;
    }

    /* The left half has the index 0, the right half has the index 1 */
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, 2));
    for (y = 0; y < src->h; ++y) {
        Uint8 *row = (Uint8 *)src->pixels + y * src->pitch;
        SDL_memset(row, 0x00, 4);
        SDL_memset(row + 4, 0x11, 4);
    }
    CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, 128));

    for (format = 0; format < SDL_arraysize(formats); ++format) {
        SDL_Surface *dst = SDL_CreateSurface(32, 4, formats[format]);
        SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
        if (!dst) {
            continue;
        }

        for (blend = 0; blend < 2; ++blend) {
            /* The alpha mod still has to be used with blending: 64 * 128 / 255 + 100 * 127 / 255 */
            const int expected = blend ? 82 : 64;
            /* Without blending the alpha mod is the new alpha of the destination */
            const int expected_alpha = (!blend && SDL_ISPIXELFORMAT_ALPHA(formats[format])) ? 128 : 255;

            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
            for (colorkey = 0; colorkey < 2; ++colorkey) {
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, colorkey != 0, 0));
                for (i = 0; i < SDL_arraysize(modes); ++i) {
                    Uint8 r = 0, g = 0, b = 0, a = 0;

                    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, 100, 100, 100)));
                    CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, NULL, modes[i]));
                    CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 28, 1, &r, &g, &b, &a));
                    SDLTest_AssertCheck(SDL_abs(r - expected) <= 1 && r == g && r == b,
                                        "%s, blending %d, colorkey %d, scale mode %d, expected: %d, got: %d,%d,%d",
                                        SDL_GetPixelFormatName(formats[format]), blend, colorkey, (int)modes[i], expected, r, g, b);
                    SDLTest_AssertCheck(SDL_abs(a - expected_alpha) <= 1, "%s, blending %d, colorkey %d, scale mode %d, expected alpha: %d, got: %d",
                                        SDL_GetPixelFormatName(formats[format]), blend, colorkey, (int)modes[i], expected_alpha, a);
                    if (colorkey) {
                        CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 4, 1, &r, &g, &b, NULL));
                        SDLTest_AssertCheck(r == 100 && g == 100 && b == 100,
                                            "%s, blending %d, scale mode %d, pixel with the colorkey, expected: 100, got: %d,%d,%d",
                                            SDL_GetPixelFormatName(formats[format]), blend, (int)modes[i], r, g, b);
                    }
                }
            }
        }
        SDL_DestroySurface(dst);
    }

    SDL_DestroySurface(src);

    return TEST_COMPLETED;
}

/**
 *  Tests tiled blitting from surfaces and rectangles without any pixels.
 */
static int SDLCALL surface_testBlitTiledEmptySource(void *arg)
{
    const SDL_Point sizes[] = {
        { 0, 0 }, { 4, 0 }, { 0, 4 }
    };
    const Uint32 color = 0xFF112233;
    const SDL_Rect empty = { 1, 1, 0, 2 };
    Uint32 pixels[4 * 4];
    SDL_Surface *src, *dst;
    int i, j;
    bool ok;

    dst = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, color));
    SDL_memset(pixels, 0xFF, sizeof(pixels));

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        /* A surface that isn't empty except for its size */
        src = SDL_CreateSurfaceFrom(sizes[i].x, sizes[i].y, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * (int)sizeof(pixels[0]));
        SDLTest_AssertCheck(src != NULL, "SDL_CreateSurfaceFrom(%d, %d)", sizes[i].x, sizes[i].y);
        ok = SDL_BlitSurfaceTiled(src, NULL, dst, NULL);
        SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiled() with a %dx%d source", sizes[i].x, sizes[i].y);
        ok = SDL_BlitSurfaceTiledWithScale(src, NULL, 2.0f, SDL_SCALEMODE_NEAREST, dst, NULL);
        SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiledWithScale() with a %dx%d source", sizes[i].x, sizes[i].y);
        SDL_DestroySurface(src);

        /* This one has no pixel memory either, so the calls may also report an error */
        src = SDL_CreateSurface(sizes[i].x, sizes[i].y, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface(%d, %d)", sizes[i].x, sizes[i].y);
        SDL_BlitSurfaceTiled(src, NULL, dst, NULL);
        SDLTest_AssertPass("SDL_BlitSurfaceTiled() with a %dx%d source without pixels", sizes[i].x, sizes[i].y);
        SDL_BlitSurfaceTiledWithScale(src, NULL, 2.0f, SDL_SCALEMODE_NEAREST, dst, NULL);
        SDLTest_AssertPass("SDL_BlitSurfaceTiledWithScale() with a %dx%d source without pixels", sizes[i].x, sizes[i].y);
        SDL_DestroySurface(src);
    }

    src = SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * (int)sizeof(pixels[0]));
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurfaceFrom()");
    ok = SDL_BlitSurfaceTiled(src, &empty, dst, NULL);
    SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiled() with an empty source rectangle");
    ok = SDL_BlitSurfaceTiledWithScale(src, &empty, 2.0f, SDL_SCALEMODE_NEAREST, dst, NULL);
    SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiledWithScale() with an empty source rectangle");

    for (i = 0; i < dst->h; ++i) {
        const Uint32 *row = (const Uint32 *)((const Uint8 *)dst->pixels + i * dst->pitch);
        for (j = 0; j < dst->w; ++j) {
            if (row[j] != color) {
                SDLTest_AssertCheck(false, "The destination should not change, pixel at %d,%d is 0x%.8" SDL_PRIx32, j, i, row[j]);
            }
        }
    }

    ok = SDL_BlitSurfaceTiled(src, NULL, dst, NULL);
    SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiled() with a 4x4 source");
    SDLTest_AssertCheck(*(Uint32 *)dst->pixels == 0xFFFFFFFF, "The first pixel should be white, got: 0x%.8" SDL_PRIx32, *(Uint32 *)dst->pixels);

    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 *  Tests scaled tiled blitting when the space for the last tile is smaller than one scaled pixel.
 */
static int SDLCALL surface_testBlitTiledSmallRemainder(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_RGBA64
    };
    const SDL_ScaleMode modes[] = {
        SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR
    };
    const SDL_Color colors[] = {
        { 0x00, 0x00, 0x00, 0xff }, { 0xff, 0xff, 0xff, 0xff }
    };
    const float scale = 3.0f;
    const int tile_size = 4;
    const int dst_size = 26; /* Two tiles and two pixels */
    SDL_Surface *image, *tile, *dst;
    SDL_Palette *palette;
    int i, j, x, y, wrong;
    Uint8 r, g, b;
    bool ok;

    /* The first row and the first column are white, the rest is black */
    image = SDL_CreateSurface(tile_size, tile_size, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");
    palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");
    dst = SDL_CreateSurface(dst_size, dst_size, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!image || !palette || !dst) {
        return TEST_ABORTED;
    }
    for (y = 0; y < tile_size; ++y) {
        for (x = 0; x < tile_size; ++x) {
            const SDL_Color *color = &colors[(x == 0 || y == 0) ? 1 : 0];
            CHECK_FUNC(SDL_WriteSurfacePixel, (image, x, y, color->r, color->g, color->b, color->a));
        }
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        tile = SDL_ConvertSurfaceAndColorspace(image, formats[i], SDL_ISPIXELFORMAT_INDEXED(formats[i]) ? palette : NULL, SDL_COLORSPACE_SRGB, 0);
        SDLTest_AssertCheck(tile != NULL, "Convert the tile to %s", SDL_GetPixelFormatName(formats[i]));
        if (!tile) {
            continue;
        }

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, 0xff, 0x00, 0x00)));
            ok = SDL_BlitSurfaceTiledWithScale(tile, NULL, scale, modes[j], dst, NULL);
            SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiledWithScale(%s, %s)", SDL_GetPixelFormatName(formats[i]), (modes[j] == SDL_SCALEMODE_LINEAR) ? "linear" : "nearest");

            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 7, 7, &r, &g, &b, NULL));
            SDLTest_AssertCheck(r == 0x00 && g == 0x00 && b == 0x00, "Pixel at 7,7, expected: 0,0,0, got: %d,%d,%d", r, g, b);

            wrong = 0;
            for (y = 0; y < dst_size; ++y) {
                for (x = 0; x < dst_size; ++x) {
                    if (x >= dst_size - 2 || y >= dst_size - 2) {
                        CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, y, &r, &g, &b, NULL));
                        if (r != 0xff || g != 0xff || b != 0xff) {
                            ++wrong;
                        }
                    }
                }
            }
            SDLTest_AssertCheck(wrong == 0, "The last two rows and columns should be white, %d pixels are not", wrong);
        }
        SDL_DestroySurface(tile);
    }

    SDL_DestroySurface(image);
    SDL_DestroySurface(dst);
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

static const Uint8 COLOR_SEPARATION = 85;

static void Fill9GridReferenceSurface(SDL_Surface *surface, int left_width, int right_width, int top_height, int bottom_height)
{
    SDL_Rect rect;

    // Upper left
    rect.x = 0;
    rect.y = 0;
    rect.w = left_width;
    rect.h = top_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 1 * COLOR_SEPARATION, 1 * COLOR_SEPARATION, 0));

    // Top
    rect.x = left_width;
    rect.y = 0;
    rect.w = surface->w - left_width - right_width;
    rect.h = top_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 2 * COLOR_SEPARATION, 1 * COLOR_SEPARATION, 0));

    // Upper right
    rect.x = surface->w - right_width;
    rect.y = 0;
    rect.w = right_width;
    rect.h = top_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 3 * COLOR_SEPARATION, 1 * COLOR_SEPARATION, 0));

    // Left
    rect.x = 0;
    rect.y = top_height;
    rect.w = left_width;
    rect.h = surface->h - top_height - bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 1 * COLOR_SEPARATION, 2 * COLOR_SEPARATION, 0));

    // Center
    rect.x = left_width;
    rect.y = top_height;
    rect.w = surface->w - right_width - left_width;
    rect.h = surface->h - top_height - bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 2 * COLOR_SEPARATION, 2 * COLOR_SEPARATION, 0));

    // Right
    rect.x = surface->w - right_width;
    rect.y = top_height;
    rect.w = right_width;
    rect.h = surface->h - top_height - bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 3 * COLOR_SEPARATION, 2 * COLOR_SEPARATION, 0));

    // Lower left
    rect.x = 0;
    rect.y = surface->h - bottom_height;
    rect.w = left_width;
    rect.h = bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 1 * COLOR_SEPARATION, 3 * COLOR_SEPARATION, 0));

    // Bottom
    rect.x = left_width;
    rect.y = surface->h - bottom_height;
    rect.w = surface->w - left_width - right_width;
    rect.h = bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 2 * COLOR_SEPARATION, 3 * COLOR_SEPARATION, 0));

    // Lower right
    rect.x = surface->w - right_width;
    rect.y = surface->h - bottom_height;
    rect.w = right_width;
    rect.h = bottom_height;
    SDL_FillSurfaceRect(surface, &rect, SDL_MapSurfaceRGB(surface, 3 * COLOR_SEPARATION, 3 * COLOR_SEPARATION, 0));
}

/**
 *  Tests 9-grid blitting.
 */
static int SDLCALL surface_testBlit9Grid(void *arg)
{
    SDL_Surface *source = NULL;
    int x, y;
    int ret = 0;

    /* Create source surface */
    source = SDL_CreateSurface(3, 3, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(source != NULL, "Verify source surface is not NULL");
    for (y = 0; y < 3; ++y) {
        for (x = 0; x < 3; ++x) {
            SDL_WriteSurfacePixel(source, x, y, (Uint8)((1 + x) * COLOR_SEPARATION), (Uint8)((1 + y) * COLOR_SEPARATION), 0, 255);
        }
    }

    /* 9-grid blit - 1.0 scale */
    {
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(testSurface->w, testSurface->h, testSurface->format);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 1, 1, 1);

        ret = SDL_BlitSurface9Grid(source, NULL, 1, 1, 1, 1, 0.0f, SDL_SCALEMODE_NEAREST, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Validate result from SDL_BlitSurface9Grid, expected: true, got: %i", ret);

        ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* 9-grid blit - 2.0 scale */
    {
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(testSurface->w, testSurface->h, testSurface->format);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 2, 2, 2);

        ret = SDL_BlitSurface9Grid(source, NULL, 1, 1, 1, 1, 2.0f, SDL_SCALEMODE_NEAREST, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Validate result from SDL_BlitSurface9Grid, expected: true, got: %i", ret);

        ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* Clean up. */
    SDL_DestroySurface(source);

    /* Create complex source surface */
    source = SDL_CreateSurface(5, 5, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(source != NULL, "Verify source surface is not NULL");
    SDL_WriteSurfacePixel(source, 0, 0, (Uint8)((1) * COLOR_SEPARATION), (Uint8)((1) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 1, 0, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((1) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 2, 0, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((1) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 3, 0, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((1) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 4, 0, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((1) * COLOR_SEPARATION), 0, 255);

    SDL_WriteSurfacePixel(source, 0, 1, (Uint8)((1) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 1, 1, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 2, 1, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 3, 1, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 4, 1, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);

    SDL_WriteSurfacePixel(source, 0, 2, (Uint8)((1) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 1, 2, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 2, 2, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 3, 2, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 4, 2, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((2) * COLOR_SEPARATION), 0, 255);

    SDL_WriteSurfacePixel(source, 0, 3, (Uint8)((1) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 1, 3, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 2, 3, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 3, 3, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 4, 3, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);

    SDL_WriteSurfacePixel(source, 0, 4, (Uint8)((1) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 1, 4, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 2, 4, (Uint8)((2) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 3, 4, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);
    SDL_WriteSurfacePixel(source, 4, 4, (Uint8)((3) * COLOR_SEPARATION), (Uint8)((3) * COLOR_SEPARATION), 0, 255);

    /* complex 9-grid blit - 1.0 scale */
    {
        SDLTest_Log("complex 9-grid blit - 1.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(testSurface->w, testSurface->h, testSurface->format);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 2, 1, 2);

        ret = SDL_BlitSurface9Grid(source, NULL, 1, 2, 1, 2, 0.0f, SDL_SCALEMODE_NEAREST, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Validate result from SDL_BlitSurface9Grid, expected: true, got: %i", ret);

        ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* complex 9-grid blit - 2.0 scale */
    {
        SDLTest_Log("complex 9-grid blit - 2.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(testSurface->w, testSurface->h, testSurface->format);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 4, 2, 4);

        ret = SDL_BlitSurface9Grid(source, NULL, 1, 2, 1, 2, 2.0f, SDL_SCALEMODE_NEAREST, testSurface, NULL);
        SDLTest_AssertCheck(ret == true, "Validate result from SDL_BlitSurface9Grid, expected: true, got: %i", ret);

        ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    }

    /* Clean up. */
    SDL_DestroySurface(source);

    return TEST_COMPLETED;
}

/**
 *  Tests blitting between multiple surfaces of the same format
 */
static int SDLCALL surface_testBlitMultiple(void *arg)
{
    SDL_Surface *source, *surface;
    SDL_Palette *palette;
    Uint8 *pixels;

    palette = SDL_CreatePalette(2);
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");
    palette->colors[0].r = 0;
    palette->colors[0].g = 0;
    palette->colors[0].b = 0;
    palette->colors[1].r = 0xFF;
    palette->colors[1].g = 0;
    palette->colors[1].b = 0;

    source = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(source != NULL, "SDL_CreateSurface()");
    SDL_SetSurfacePalette(source, palette);
    *(Uint8 *)source->pixels = 1;

    /* Set up a blit to a surface using the palette */
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    SDL_SetSurfacePalette(surface, palette);
    pixels = (Uint8 *)surface->pixels;
    *pixels = 0;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    /* Set up a blit to another surface using the same palette */
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    SDL_SetSurfacePalette(surface, palette);
    pixels = (Uint8 *)surface->pixels;
    *pixels = 0;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    /* Set up a blit to new surface with a different format */
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    pixels = (Uint8 *)surface->pixels;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 0xFF, "Expected *pixels == 0xFF got 0x%.2X", *pixels);

    /* Set up a blit to another surface with the same format */
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    pixels = (Uint8 *)surface->pixels;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 0xFF, "Expected *pixels == 0xFF got 0x%.2X", *pixels);

    SDL_DestroyPalette(palette);
    SDL_DestroySurface(source);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 *  Helpers for pixels with 8 bits or less in rows of an indexed format
 */
static Uint8 GetIndexedPixel(const Uint8 *row, SDL_PixelFormat format, int x)
{
    const int bits = SDL_BITSPERPIXEL(format);
    const int offset = (x * bits) % 8;
    const int shift = (SDL_PIXELORDER(format) == SDL_BITMAPORDER_4321) ? offset : (8 - bits - offset);

    return (Uint8)((row[x * bits / 8] >> shift) & ((1 << bits) - 1));
}

static const SDL_PixelFormat bitmapFormats[] = {
    SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB,
    SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
    SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB
};

/**
 *  Tests copying pixels with less than 8 bits to a buffer with another pitch
 */
static int SDLCALL surface_testConvertPixelsBitmap(void *arg)
{
    const int src_pitch = 5, dst_pitch = 7, height = 3;
    Uint8 src[5 * 3], dst[7 * 3];
    int i, j, width, x, y;

    for (i = 0; i < SDL_arraysize(src); ++i) {
        src[i] = (Uint8)(0x1B + 0x35 * i);
    }

    for (i = 0; i < SDL_arraysize(bitmapFormats); ++i) {
        const SDL_PixelFormat format = bitmapFormats[i];
        const int dst_pixels = dst_pitch * 8 / SDL_BITSPERPIXEL(format);

        for (width = 1; width <= 10; ++width) {
            /* Everything outside of the block has to stay the same */
            for (j = 0; j < 2; ++j) {
                const Uint8 background = (j == 0) ? 0x00 : 0xFF;
                int wrong = 0;

                SDL_memset(dst, background, sizeof(dst));
                CHECK_FUNC(SDL_ConvertPixels, (width, height, format, src, src_pitch, format, dst, dst_pitch));
                for (y = 0; y < height; ++y) {
                    for (x = 0; x < dst_pixels; ++x) {
                        const Uint8 expected = GetIndexedPixel((x < width) ? &src[y * src_pitch] : &background, format, (x < width) ? x : 0);
                        if (GetIndexedPixel(&dst[y * dst_pitch], format, x) != expected) {
                            ++wrong;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Copy %d %s pixels on 0x%.2x, wrong pixels, expected: 0, got: %d", width, SDL_GetPixelFormatName(format), background, wrong);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 *  Tests clearing surfaces with less than 8 bits per pixel
 */
static int SDLCALL surface_testClearBitmap(void *arg)
{
    const int pitch = 7, height = 3;
    Uint8 pixels[7 * 4];
    SDL_Surface *surface;
    SDL_Palette *palette;
    int i, j, index, width, x, y;

    for (i = 0; i < SDL_arraysize(bitmapFormats); ++i) {
        const SDL_PixelFormat format = bitmapFormats[i];
        const int ncolors = 1 << SDL_BITSPERPIXEL(format);
        const int row_pixels = pitch * 8 / SDL_BITSPERPIXEL(format);

        for (width = 1; width <= 10; ++width) {
            surface = SDL_CreateSurfaceFrom(width, height, format, pixels, pitch);
            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%d, %d, %s)", width, height, SDL_GetPixelFormatName(format));
            palette = SDL_CreateSurfacePalette(surface);
            SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
            if (!palette) {
                SDL_DestroySurface(surface);
                return TEST_ABORTED;
            }
            for (index = 0; index < ncolors; ++index) {
                palette->colors[index].r = (Uint8)(index * 0x11);
                palette->colors[index].g = (Uint8)(0xff - index * 0x11);
                palette->colors[index].b = 0x80;
            }

            for (index = 0; index < ncolors; ++index) {
                const SDL_Color *color = &palette->colors[index];

                /* Everything outside of the surface has to stay the same */
                for (j = 0; j < 2; ++j) {
                    const Uint8 background = (j == 0) ? 0x00 : 0xFF;
                    int wrong = 0;

                    SDL_memset(pixels, background, sizeof(pixels));
                    CHECK_FUNC(SDL_ClearSurface, (surface, color->r / 255.0f, color->g / 255.0f, color->b / 255.0f, 1.0f));
                    for (y = 0; y < (int)sizeof(pixels) / pitch; ++y) {
                        for (x = 0; x < row_pixels; ++x) {
                            const Uint8 expected = (y < height && x < width) ? (Uint8)index : GetIndexedPixel(&background, format, 0);
                            if (GetIndexedPixel(&pixels[y * pitch], format, x) != expected) {
                                ++wrong;
                            }
                        }
                    }
                    SDLTest_AssertCheck(wrong == 0, "Clear %s with width %d and index %d on 0x%.2x, wrong pixels, expected: 0, got: %d", SDL_GetPixelFormatName(format), width, index, background, wrong);
                }
            }
            SDL_DestroySurface(surface);
        }

        /* This does nothing, the same as with other formats */
        surface = SDL_CreateSurfaceFrom(4, 4, format, NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom() without pixels");
        CHECK_FUNC(SDL_ClearSurface, (surface, 1.0f, 1.0f, 1.0f, 1.0f));
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 *  Tests writing single pixels with less than 8 bits
 */
static int SDLCALL surface_testWriteBitmapPixel(void *arg)
{
    const int width = 9, height = 2;
    SDL_Surface *surface;
    SDL_Palette *palette;
    int i, j, x, y, other_x, other_y, use_float;

    for (i = 0; i <= SDL_arraysize(bitmapFormats); ++i) {
        /* INDEX8 always worked, it has to behave the same way */
        const SDL_PixelFormat format = (i < SDL_arraysize(bitmapFormats)) ? bitmapFormats[i] : SDL_PIXELFORMAT_INDEX8;
        const int last_index = (1 << SDL_BITSPERPIXEL(format)) - 1;

        surface = SDL_CreateSurface(width, height, format);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(format));
        palette = SDL_CreateSurfacePalette(surface);
        SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
        if (!palette) {
            SDL_DestroySurface(surface);
            return TEST_ABORTED;
        }
        for (j = 0; j < palette->ncolors; ++j) {
            palette->colors[j].r = (Uint8)(0xff - j);
            palette->colors[j].g = (Uint8)j;
            palette->colors[j].b = 0x80;
        }

        for (use_float = 0; use_float < 2; ++use_float) {
            for (j = 0; j < 2; ++j) {
                /* Write the first index on a background with the last one, and the other way around */
                const Uint8 index = (Uint8)(j ? last_index : 0);
                const Uint8 background = (Uint8)(last_index - index);
                const SDL_Color color = palette->colors[index];
                int wrong = 0, wrong_read = 0;

                for (y = 0; y < height; ++y) {
                    for (x = 0; x < width; ++x) {
                        Uint8 r, g, b, a;

                        SDL_memset(surface->pixels, background ? 0xFF : 0x00, (size_t)surface->h * surface->pitch);
                        if (use_float) {
                            CHECK_FUNC(SDL_WriteSurfacePixelFloat, (surface, x, y, color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, 1.0f));
                        } else {
                            CHECK_FUNC(SDL_WriteSurfacePixel, (surface, x, y, color.r, color.g, color.b, 0xff));
                        }
                        for (other_y = 0; other_y < height; ++other_y) {
                            for (other_x = 0; other_x < width; ++other_x) {
                                const Uint8 expected = (other_x == x && other_y == y) ? index : background;
                                if (GetIndexedPixel((const Uint8 *)surface->pixels + other_y * surface->pitch, format, other_x) != expected) {
                                    ++wrong;
                                }
                            }
                        }
                        CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, &a));
                        if (r != color.r || g != color.g || b != color.b || a != 0xff) {
                            ++wrong_read;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0 && wrong_read == 0, "%s() with %s and index %d, wrong pixels and colors, expected: 0 and 0, got: %d and %d",
                                    use_float ? "SDL_WriteSurfacePixelFloat" : "SDL_WriteSurfacePixel", SDL_GetPixelFormatName(format), index, wrong, wrong_read);
            }
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 *  Tests copying a block of pixels between two images with the same size and format
 */
static int SDLCALL surface_testConvertPixelsBlock(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    const int image_w = 8, image_h = 6;
    const SDL_Rect blocks[] = {
        { 0, 0, 3, 2 }, /* At the start of the image */
        { 2, 1, 4, 3 }, /* In the middle */
        { 5, 4, 3, 2 }, /* At the end, there must not be any access after the last pixel */
        { 0, 2, 8, 3 }, /* Whole rows */
        { 0, 0, 8, 6 }, /* The whole image */
        { 1, 1, 0, 2 }, /* Nothing */
        { 1, 1, 2, 0 }
    };
    const int guard_size = 8 * 16;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int bpp = SDL_BYTESPERPIXEL(formats[i]);
        const int pitch = image_w * bpp;
        const int size = pitch * image_h;
        Uint8 *src = (Uint8 *)SDL_malloc(size);
        Uint8 *dst = (Uint8 *)SDL_malloc(size + guard_size);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "SDL_malloc()");
        if (!src || !dst) {
            SDL_free(src);
            SDL_free(dst);
            return TEST_ABORTED;
        }
        for (k = 0; k < size; ++k) {
            src[k] = (Uint8)(k % 251);
        }

        for (j = 0; j < SDL_arraysize(blocks); ++j) {
            const SDL_Rect *block = &blocks[j];
            const int offset = block->y * pitch + block->x * bpp;
            int missing = 0, outside = 0;

            SDL_memset(dst, 0xFF, size + guard_size);
            CHECK_FUNC(SDL_ConvertPixels, (block->w, block->h, formats[i], src + offset, pitch, formats[i], dst + offset, pitch));
            for (k = 0; k < size + guard_size; ++k) {
                const SDL_Point point = { (k % pitch) / bpp, k / pitch };
                if (k < size && SDL_PointInRect(&point, block)) {
                    if (dst[k] != src[k]) {
                        ++missing;
                    }
                } else if (dst[k] != 0xFF) {
                    ++outside;
                }
            }
            SDLTest_AssertCheck(missing == 0 && outside == 0, "Copy %s block %d,%d %dx%d, expected 0 wrong bytes inside and outside, got: %d and %d",
                                SDL_GetPixelFormatName(formats[i]), block->x, block->y, block->w, block->h, missing, outside);
        }
        SDL_free(src);
        SDL_free(dst);
    }

    return TEST_COMPLETED;
}

/**
 *  Tests operations on surfaces with NULL pixels
 */
static int SDLCALL surface_testSurfaceNULLPixels(void *arg)
{
    SDL_Surface *a, *b, *face;
    bool result;

    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* Test blitting with NULL pixels */
    a = SDL_CreateSurfaceFrom(face->w, face->h, SDL_PIXELFORMAT_ARGB8888, NULL, 0);
    SDLTest_AssertCheck(a != NULL, "Verify result from SDL_CreateSurfaceFrom() with NULL pixels is not NULL");
    result = SDL_BlitSurface(a, NULL, face, NULL);
    SDLTest_AssertCheck(!result, "Verify result from SDL_BlitSurface() with src having NULL pixels is false");
    result = SDL_BlitSurface(face, NULL, a, NULL);
    SDLTest_AssertCheck(!result, "Verify result from SDL_BlitSurface() with dst having NULL pixels is false");

    b = SDL_CreateSurfaceFrom(face->w * 2, face->h * 2, SDL_PIXELFORMAT_ARGB8888, NULL, 0);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_CreateSurfaceFrom() with NULL pixels is not NULL");
    result = SDL_BlitSurfaceScaled(b, NULL, face, NULL, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(!result, "Verify result from SDL_BlitSurfaceScaled() with src having NULL pixels is false");
    result = SDL_BlitSurfaceScaled(face, NULL, b, NULL, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(!result, "Verify result from SDL_BlitSurfaceScaled() with dst having NULL pixels is false");
    SDL_DestroySurface(b);
    b = NULL;

    /* Test conversion with NULL pixels */
    b = SDL_ConvertSurfaceAndColorspace(a, SDL_PIXELFORMAT_ABGR8888, NULL, SDL_COLORSPACE_UNKNOWN, 0);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_ConvertSurfaceAndColorspace() with NULL pixels is not NULL");
    SDL_DestroySurface(b);
    b = NULL;

    /* Test duplication with NULL pixels */
    b = SDL_DuplicateSurface(a);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_DuplicateSurface() with NULL pixels is not NULL");
    SDL_DestroySurface(b);
    b = NULL;

    /* Test scaling with NULL pixels */
    b = SDL_ScaleSurface(a, a->w * 2, a->h * 2, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_ScaleSurface() with NULL pixels is not NULL");
    SDLTest_AssertCheck(b->pixels == NULL, "Verify pixels from SDL_ScaleSurface() is NULL");
    SDL_DestroySurface(b);
    b = NULL;

    /* Test filling surface with NULL pixels */
    result = SDL_FillSurfaceRect(a, NULL, 0);
    SDLTest_AssertCheck(result, "Verify result from SDL_FillSurfaceRect() with dst having NULL pixels is true");

    /* Clean up. */
    SDL_DestroySurface(face);
    SDL_DestroySurface(a);
    SDL_DestroySurface(b);

    return TEST_COMPLETED;
}

/**
 *  Tests tiled blitting with surfaces that have no pixels at the moment
 */
static int SDLCALL surface_testBlitTiledNULLPixels(void *arg)
{
    const Uint32 color = 0xFF112233;
    SDL_Surface *valid, *invalid, *dst;
    bool ok;

    valid = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(valid != NULL, "SDL_CreateSurface()");
    invalid = SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_ARGB8888, NULL, 0);
    SDLTest_AssertCheck(invalid != NULL, "SDL_CreateSurfaceFrom() with NULL pixels");
    dst = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!valid || !invalid || !dst) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_FillSurfaceRect, (valid, NULL, color));

    ok = SDL_BlitSurfaceTiled(invalid, NULL, dst, NULL);
    SDLTest_AssertCheck(!ok, "SDL_BlitSurfaceTiled() with src having NULL pixels should fail");
    ok = SDL_BlitSurfaceTiled(valid, NULL, invalid, NULL);
    SDLTest_AssertCheck(!ok, "SDL_BlitSurfaceTiled() with dst having NULL pixels should fail");
    ok = SDL_BlitSurfaceTiledWithScale(invalid, NULL, 2.0f, SDL_SCALEMODE_NEAREST, dst, NULL);
    SDLTest_AssertCheck(!ok, "SDL_BlitSurfaceTiledWithScale() with src having NULL pixels should fail");
    ok = SDL_BlitSurfaceTiledWithScale(valid, NULL, 2.0f, SDL_SCALEMODE_NEAREST, invalid, NULL);
    SDLTest_AssertCheck(!ok, "SDL_BlitSurfaceTiledWithScale() with dst having NULL pixels should fail");

    /* The pixels of an RLE surface are not available after the first blit, but it can be used */
    CHECK_FUNC(SDL_SetSurfaceRLE, (valid, true));
    CHECK_FUNC(SDL_BlitSurface, (valid, NULL, dst, NULL));
    SDLTest_AssertCheck(!valid->pixels || !SDL_MUSTLOCK(valid), "An RLE surface has no pixels after it was used");
    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
    ok = SDL_BlitSurfaceTiled(valid, NULL, dst, NULL);
    SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiled() with an RLE surface");
    SDLTest_AssertCheck(*(Uint32 *)dst->pixels == color, "First pixel, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, color, *(Uint32 *)dst->pixels);
    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
    ok = SDL_BlitSurfaceTiledWithScale(valid, NULL, 2.0f, SDL_SCALEMODE_NEAREST, dst, NULL);
    SDLTest_AssertCheck(ok, "SDL_BlitSurfaceTiledWithScale() with an RLE surface");
    SDLTest_AssertCheck(*(Uint32 *)dst->pixels == color, "First pixel, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, color, *(Uint32 *)dst->pixels);

    SDL_DestroySurface(valid);
    SDL_DestroySurface(invalid);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 *  Tests operations on surfaces with RLE pixels
 */
static int SDLCALL surface_testSurfaceRLEPixels(void *arg)
{
    SDL_Surface *face, *a, *b, *tmp;
    int ret;
    bool result;

    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* RLE encoding only works for 32-bit surfaces with alpha in the high bits */
    if (face->format != SDL_PIXELFORMAT_ARGB8888) {
        tmp = SDL_ConvertSurface(face, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(tmp != NULL, "Verify tmp surface is not NULL");
        if (tmp == NULL) {
            return TEST_ABORTED;
        }
        SDL_DestroySurface(face);
        face = tmp;
    }

    /* Create a temporary surface to trigger RLE encoding during blit */
    tmp = SDL_DuplicateSurface(face);
    SDLTest_AssertCheck(tmp != NULL, "Verify result from SDL_DuplicateSurface() with RLE pixels is not NULL");

    result = SDL_SetSurfaceRLE(face, true);
    SDLTest_AssertCheck(result, "Verify result from SDL_SetSurfaceRLE() is true");

    /* Test duplication with RLE pixels */
    a = SDL_DuplicateSurface(face);
    SDLTest_AssertCheck(a != NULL, "Verify result from SDL_DuplicateSurface() with RLE pixels is not NULL");
    SDLTest_AssertCheck(SDL_SurfaceHasRLE(a), "Verify result from SDL_DuplicateSurface() with RLE pixels has RLE set");
    ret = SDLTest_CompareSurfaces(a, face, 0);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);

    /* Verify that blitting from an RLE surface does RLE encode it */
    SDLTest_AssertCheck(!SDL_MUSTLOCK(a), "Verify initial RLE surface does not need to be locked");
    SDLTest_AssertCheck(a->pixels != NULL, "Verify initial RLE surface has pixels available");
    result = SDL_BlitSurface(a, NULL, tmp, NULL);
    SDLTest_AssertCheck(result, "Verify result from SDL_BlitSurface() with RLE surface is true");
    SDLTest_AssertCheck(SDL_MUSTLOCK(a), "Verify RLE surface after blit needs to be locked");
    SDLTest_AssertCheck(a->pixels == NULL, "Verify RLE surface after blit does not have pixels available");
    ret = SDLTest_CompareSurfaces(tmp, face, 0);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);

    /* Test scaling with RLE pixels */
    b = SDL_ScaleSurface(a, a->w * 2, a->h * 2, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_ScaleSurface() is not NULL");
    SDLTest_AssertCheck(SDL_SurfaceHasRLE(b), "Verify result from SDL_ScaleSurface() with RLE pixels has RLE set");

    /* Test scaling blitting with RLE pixels */
    result = SDL_BlitSurfaceScaled(a, NULL, b, NULL, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(result, "Verify result from SDL_BlitSurfaceScaled() with src having RLE pixels is true");
    SDL_BlitSurface(a, NULL, tmp, NULL);
    SDL_DestroySurface(b);
    b = NULL;

    /* Test conversion with RLE pixels */
    b = SDL_ConvertSurfaceAndColorspace(a, SDL_PIXELFORMAT_ABGR8888, NULL, SDL_COLORSPACE_UNKNOWN, 0);
    SDLTest_AssertCheck(b != NULL, "Verify result from SDL_ConvertSurfaceAndColorspace() with RLE pixels is not NULL");
    SDLTest_AssertCheck(SDL_SurfaceHasRLE(b), "Verify result from SDL_ConvertSurfaceAndColorspace() with RLE pixels has RLE set");
    ret = SDLTest_CompareSurfacesIgnoreTransparentPixels(b, face, 0);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    SDL_BlitSurface(a, NULL, tmp, NULL);
    SDL_DestroySurface(b);
    b = NULL;

#if 0 /* This will currently fail, you must lock the surface first */
    /* Test filling surface with RLE pixels */
    result = SDL_FillSurfaceRect(a, NULL, 0);
    SDLTest_AssertCheck(result, "Verify result from SDL_FillSurfaceRect() with dst having RLE pixels is true");
#endif

    /* Make sure the RLE surface still needs to be locked after surface operations */
    SDLTest_AssertCheck(a->pixels == NULL, "Verify RLE surface after operations does not have pixels available");

    /* Clean up. */
    SDL_DestroySurface(face);
    SDL_DestroySurface(a);
    SDL_DestroySurface(b);
    SDL_DestroySurface(tmp);

    return TEST_COMPLETED;
}

/**
 *  Tests surface conversion.
 */
static int SDLCALL surface_testSurfaceConversion(void *arg)
{
    SDL_Surface *rface = NULL, *face = NULL;
    int ret = 0;

    /* Create sample surface */
    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* Set transparent pixel as the pixel at (0,0) */
    if (SDL_GetSurfacePalette(face)) {
        ret = SDL_SetSurfaceColorKey(face, true, *(Uint8 *)face->pixels);
        SDLTest_AssertPass("Call to SDL_SetSurfaceColorKey()");
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceColorKey, expected: true, got: %i", ret);
    }

    /* Convert to 32 bit to compare. */
    rface = SDL_ConvertSurface(face, testSurface->format);
    SDLTest_AssertPass("Call to SDL_ConvertSurface()");
    SDLTest_AssertCheck(rface != NULL, "Verify result from SDL_ConvertSurface is not NULL");

    /* Compare surface. */
    ret = SDLTest_CompareSurfaces(rface, face, 0);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);

    /* Clean up. */
    SDL_DestroySurface(face);
    SDL_DestroySurface(rface);

    return TEST_COMPLETED;
}

/**
 *  Tests surface conversion across all pixel formats.
 */
static int SDLCALL surface_testCompleteSurfaceConversion(void *arg)
{
    Uint32 pixel_formats[] = {
        SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_RGB332,
        SDL_PIXELFORMAT_XRGB4444,
        SDL_PIXELFORMAT_XBGR4444,
        SDL_PIXELFORMAT_XRGB1555,
        SDL_PIXELFORMAT_XBGR1555,
        SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_RGBA4444,
        SDL_PIXELFORMAT_ABGR4444,
        SDL_PIXELFORMAT_BGRA4444,
        SDL_PIXELFORMAT_ARGB1555,
        SDL_PIXELFORMAT_RGBA5551,
        SDL_PIXELFORMAT_ABGR1555,
        SDL_PIXELFORMAT_BGRA5551,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_BGR565,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_RGBX8888,
        SDL_PIXELFORMAT_XBGR8888,
        SDL_PIXELFORMAT_BGRX8888,
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_BGRA8888,
#if 0 /* We aren't testing HDR10 colorspace conversion */
        SDL_PIXELFORMAT_XRGB2101010,
        SDL_PIXELFORMAT_XBGR2101010,
        SDL_PIXELFORMAT_ARGB2101010,
        SDL_PIXELFORMAT_ABGR2101010,
#endif
    };
    SDL_Surface *face = NULL, *cvt1, *cvt2, *final;
    const SDL_PixelFormatDetails *fmt1, *fmt2;
    int i, j, ret = 0;

    /* Create sample surface */
    face = SDLTest_ImageFace();
    SDLTest_AssertCheck(face != NULL, "Verify face surface is not NULL");
    if (face == NULL) {
        return TEST_ABORTED;
    }

    /* Set transparent pixel as the pixel at (0,0) */
    if (SDL_GetSurfacePalette(face)) {
        ret = SDL_SetSurfaceColorKey(face, true, *(Uint8 *)face->pixels);
        SDLTest_AssertPass("Call to SDL_SetSurfaceColorKey()");
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetSurfaceColorKey, expected: true, got: %i", ret);
    }

    for (i = 0; i < SDL_arraysize(pixel_formats); ++i) {
        for (j = 0; j < SDL_arraysize(pixel_formats); ++j) {
            fmt1 = SDL_GetPixelFormatDetails(pixel_formats[i]);
            SDLTest_AssertCheck(fmt1 != NULL, "SDL_GetPixelFormatDetails(%s[0x%08" SDL_PRIx32 "]) should return a non-null pixel format",
                                SDL_GetPixelFormatName(pixel_formats[i]), pixel_formats[i]);
            cvt1 = SDL_ConvertSurface(face, fmt1->format);
            SDLTest_AssertCheck(cvt1 != NULL, "SDL_ConvertSurface(..., %s[0x%08" SDL_PRIx32 "]) should return a non-null surface",
                                SDL_GetPixelFormatName(pixel_formats[i]), pixel_formats[i]);

            fmt2 = SDL_GetPixelFormatDetails(pixel_formats[j]);
            SDLTest_AssertCheck(fmt2 != NULL, "SDL_GetPixelFormatDetails(%s[0x%08" SDL_PRIx32 "]) should return a non-null pixel format",
                                SDL_GetPixelFormatName(pixel_formats[i]), pixel_formats[i]);
            cvt2 = SDL_ConvertSurface(cvt1, fmt2->format);
            SDLTest_AssertCheck(cvt2 != NULL, "SDL_ConvertSurface(..., %s[0x%08" SDL_PRIx32 "]) should return a non-null surface",
                                SDL_GetPixelFormatName(pixel_formats[i]), pixel_formats[i]);

            if (fmt1 && fmt2 &&
                fmt1->bytes_per_pixel == SDL_BYTESPERPIXEL(face->format) &&
                fmt2->bytes_per_pixel == SDL_BYTESPERPIXEL(face->format) &&
                SDL_ISPIXELFORMAT_ALPHA(fmt1->format) == SDL_ISPIXELFORMAT_ALPHA(face->format) &&
                SDL_ISPIXELFORMAT_ALPHA(fmt2->format) == SDL_ISPIXELFORMAT_ALPHA(face->format)) {
                final = SDL_ConvertSurface(cvt2, face->format);
                SDL_assert(final != NULL);

                /* Compare surface. */
                ret = SDLTest_CompareSurfaces(face, final, 0);
                SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
                SDL_DestroySurface(final);
            }

            SDL_DestroySurface(cvt1);
            SDL_DestroySurface(cvt2);
        }
    }

    /* Clean up. */
    SDL_DestroySurface(face);

    return TEST_COMPLETED;
}

/**
 * Tests converting surfaces with a colorkey to and from formats that are too large for a colorkey
 */
static int SDLCALL surface_testConvertColorkeyWideFormat(void *arg)
{
    const SDL_PixelFormat src_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565
    };
    const SDL_Colorspace src_colorspaces[] = {
        SDL_COLORSPACE_SRGB, SDL_COLORSPACE_SRGB_LINEAR
    };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_RGB48, SDL_PIXELFORMAT_BGR48_FLOAT, SDL_PIXELFORMAT_RGB96_FLOAT,
        SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_ARGB64, SDL_PIXELFORMAT_BGRA64, SDL_PIXELFORMAT_ABGR64,
        SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_PIXELFORMAT_ARGB64_FLOAT,
        SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_PIXELFORMAT_ABGR128_FLOAT,
        SDL_PIXELFORMAT_ARGB8888 /* For comparison, this one is small enough */
    };
    SDL_Surface *src, *dst;
    Uint32 key;
    float r, g, b, a;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        for (j = 0; j < SDL_arraysize(src_colorspaces); ++j) {
            src = SDL_CreateSurface(2, 1, src_formats[i]);
            SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
            if (!src) {
                return TEST_ABORTED;
            }
            CHECK_FUNC(SDL_SetSurfaceColorspace, (src, src_colorspaces[j]));
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, 0, 0, 0x80, 0x00, 0xff, 0xff));
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, 1, 0, 0x00, 0xff, 0x00, 0xff));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, 0x80, 0x00, 0xff)));

            for (k = 0; k < SDL_arraysize(dst_formats); ++k) {
                const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(dst_formats[k]);

                dst = SDL_ConvertSurface(src, dst_formats[k]);
                SDLTest_AssertCheck(dst != NULL, "Convert %s with colorspace 0x%x to %s",
                                    SDL_GetPixelFormatName(src_formats[i]), (unsigned int)src_colorspaces[j],
                                    SDL_GetPixelFormatName(dst_formats[k]));
                if (!dst) {
                    continue;
                }
                SDLTest_AssertCheck(!SDL_SurfaceHasColorKey(dst), "The converted surface should not have a colorkey");

                CHECK_FUNC(SDL_ReadSurfacePixelFloat, (dst, 0, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(a == (has_alpha ? 0.0f : 1.0f), "Alpha of the keyed pixel, expected: %g, got: %g", has_alpha ? 0.0f : 1.0f, a);
                SDLTest_AssertCheck(r > 0.1f && r < 0.9f && g < 0.001f && b > 0.999f, "Color of the keyed pixel, got: %g,%g,%g", r, g, b);

                CHECK_FUNC(SDL_ReadSurfacePixelFloat, (dst, 1, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(r < 0.001f && g > 0.999f && b < 0.001f && a == 1.0f, "Color of the other pixel, expected: 0,1,0,1, got: %g,%g,%g,%g", r, g, b, a);
                SDL_DestroySurface(dst);
            }
            SDL_DestroySurface(src);
        }
    }

    /* A colorkey on a surface with such a format doesn't match any pixel */
    src = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA64);
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
    if (!src) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_WriteSurfacePixel, (src, 0, 0, 0x00, 0xff, 0x00, 0xff));
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
    dst = SDL_DuplicateSurface(src);
    SDLTest_AssertCheck(dst != NULL, "SDL_DuplicateSurface()");
    if (dst) {
        SDLTest_AssertCheck(SDL_memcmp(dst->pixels, src->pixels, 8) == 0, "The duplicate should have the same pixel");
        SDL_DestroySurface(dst);
    }
    dst = SDL_ConvertSurface(src, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "Convert SDL_PIXELFORMAT_RGBA64 to SDL_PIXELFORMAT_XRGB8888");
    if (dst) {
        key = 0;
        SDLTest_AssertCheck(!SDL_GetSurfaceColorKey(dst, &key), "The converted surface should not have a colorkey, got: 0x%.8" SDL_PRIx32, key);
        SDL_DestroySurface(dst);
    }
    SDL_DestroySurface(src);

    return TEST_COMPLETED;
}

/**
 * Tests that a new colorspace of a surface is used for blits, even if it was blitted before
 */
static int SDLCALL surface_testBlitChangedColorspace(void *arg)
{
    const struct {
        SDL_Colorspace colorspace;
        int expected; /* The color 128 as SDL_COLORSPACE_SRGB */
    } steps[] = {
        { SDL_COLORSPACE_SRGB, 128 },
        { SDL_COLORSPACE_SRGB_LINEAR, 188 }, /* 255 * (1.055 * (128 / 255) ^ (1 / 2.4) - 0.055) */
        { SDL_COLORSPACE_SRGB, 128 },
    };
    const struct {
        SDL_PixelFormat src;
        SDL_PixelFormat dst;
    } formats[] = {
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XRGB8888 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24 },
        { SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_ABGR8888 },
    };
    int i, j, scale;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (scale = 1; scale <= 2; ++scale) {
            SDL_Surface *src = SDL_CreateSurface(2, 2, formats[i].src);
            SDL_Surface *dst = SDL_CreateSurface(2 * scale, 2 * scale, formats[i].dst);
            SDLTest_AssertCheck(src != NULL && dst != NULL, "Create %s and %s surfaces", SDL_GetPixelFormatName(formats[i].src), SDL_GetPixelFormatName(formats[i].dst));
            if (!src || !dst) {
                return TEST_ABORTED;
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, SDL_MapSurfaceRGB(src, 128, 128, 128)));

            for (j = 0; j < SDL_arraysize(steps); ++j) {
                Uint8 r = 0, g = 0, b = 0;

                CHECK_FUNC(SDL_SetSurfaceColorspace, (src, steps[j].colorspace));
                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
                CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, NULL, SDL_SCALEMODE_NEAREST));
                CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, NULL));
                SDLTest_AssertCheck(SDL_abs(r - steps[j].expected) <= 1 && g == r && b == r,
                                    "%s to %s, scale %d, step %d, expected: %d, got: %d,%d,%d",
                                    SDL_GetPixelFormatName(formats[i].src), SDL_GetPixelFormatName(formats[i].dst), scale, j, steps[j].expected, r, g, b);
            }
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that creating a YUV surface fails if it is too large, instead of creating a small buffer
 */
static int SDLCALL surface_testCreateYUVHuge(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        int w, h;
    } tests[] = {
        /* A plane needs a multiple of 4 GB */
        { SDL_PIXELFORMAT_I444, 65536, 65536 },
        { SDL_PIXELFORMAT_I4FL, 65536, 32768 },
        { SDL_PIXELFORMAT_IYUV, 131072, 131072 },
        { SDL_PIXELFORMAT_YV12, 131072, 131072 },
        { SDL_PIXELFORMAT_I0FL, 131072, 65536 },
        { SDL_PIXELFORMAT_NV12, 131072, 131072 },
        { SDL_PIXELFORMAT_NV21, 131072, 131072 },
        { SDL_PIXELFORMAT_P010, 131072, 65536 },
        /* Every plane has less than 2 GB, but all of them together have 4 GB and 61922 bytes */
        { SDL_PIXELFORMAT_I444, 37838, 37837 },
        /* The number of pixel pairs is a multiple of 4 GB */
        { SDL_PIXELFORMAT_YUY2, 131072, 65536 },
        /* The size of the pixel pairs is a multiple of 4 GB */
        { SDL_PIXELFORMAT_YUY2, 65536, 32768 },
        { SDL_PIXELFORMAT_UYVY, 65536, 32768 },
        { SDL_PIXELFORMAT_YVYU, 65536, 32768 },
    };
    const struct {
        SDL_PixelFormat format;
        int pitch;
        size_t size;
    } small_tests[] = {
        /* The size of a surface with 5x3 pixels */
        { SDL_PIXELFORMAT_I444, 5, 3 * 5 * 3 },
        { SDL_PIXELFORMAT_I4FL, 10, 3 * 10 * 3 },
        { SDL_PIXELFORMAT_IYUV, 5, 5 * 3 + 2 * 3 * 2 },
        { SDL_PIXELFORMAT_I0FL, 10, 10 * 3 + 2 * 6 * 2 },
        { SDL_PIXELFORMAT_NV12, 5, 5 * 3 + 6 * 2 },
        { SDL_PIXELFORMAT_P010, 10, 10 * 3 + 12 * 2 },
        { SDL_PIXELFORMAT_YUY2, 12, 12 * 3 },
    };
    SDL_Surface *surface;
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_ClearError();
        surface = SDL_CreateSurface(tests[i].w, tests[i].h, tests[i].format);
        SDLTest_AssertCheck(surface == NULL, "SDL_CreateSurface(%d, %d, %s) should fail", tests[i].w, tests[i].h, SDL_GetPixelFormatName(tests[i].format));
        SDLTest_AssertCheck(*SDL_GetError() != '\0', "There should be an error message, got: '%s'", SDL_GetError());
        SDL_DestroySurface(surface);
    }

    for (i = 0; i < SDL_arraysize(small_tests); ++i) {
        surface = SDL_CreateSurface(5, 3, small_tests[i].format);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(5, 3, %s)", SDL_GetPixelFormatName(small_tests[i].format));
        if (surface) {
            SDLTest_AssertCheck(surface->pitch == small_tests[i].pitch, "Pitch, expected: %d, got: %d", small_tests[i].pitch, surface->pitch);
            SDL_memset(surface->pixels, 0x80, small_tests[i].size);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Convert many YUV colors to RGB and compare the result with the equations of the standards
 *
 * The image consists of 2x2 blocks with the same color, blocks_w is the number of blocks in a row.
 */
static void checkYUVToRGB(SDL_PixelFormat format, int blocks_w)
{
    const struct {
        const char *name;
        SDL_Colorspace colorspace;
        float y_offset, y_scale, r_v, g_u, g_v, b_u;
    } colorspaces[] = {
        { "JPEG", SDL_COLORSPACE_JPEG, 0.0f, 1.0f, 1.402f, -0.344136f, -0.714136f, 1.772f },
        { "BT.601 limited", SDL_COLORSPACE_BT601_LIMITED, 16.0f, 255.0f / 219.0f, 1.596027f, -0.391762f, -0.812968f, 2.017232f },
        { "BT.709 limited", SDL_COLORSPACE_BT709_LIMITED, 16.0f, 255.0f / 219.0f, 1.792741f, -0.213249f, -0.532909f, 2.112402f },
    };
    /* The factors of the conversion have a precision of 6 bits */
    const int MAXIMUM_ERROR = 5;
    const int levels = 16;
    const int blocks = levels * levels * levels;
    const int blocks_h = (blocks + blocks_w - 1) / blocks_w;
    const int w = 2 * blocks_w, h = 2 * blocks_h;
    const bool packed = (format == SDL_PIXELFORMAT_YUY2);
    const int pitch = packed ? 2 * w : w;
    const size_t chroma_size = (format == SDL_PIXELFORMAT_I444) ? (size_t)w * h : (size_t)blocks_w * blocks_h;
    const size_t size = packed ? (size_t)pitch * h : (size_t)w * h + 2 * chroma_size;
    Uint8 *yuv = (Uint8 *)SDL_calloc(1, size);
    Uint32 *rgb = (Uint32 *)SDL_calloc((size_t)w * h, sizeof(*rgb));
    int i, j, x, y;

    SDLTest_AssertCheck(yuv != NULL && rgb != NULL, "Allocate %dx%d pixels", w, h);
    if (!yuv || !rgb) {
        SDL_free(yuv);
        SDL_free(rgb);
        return;
    }

#define BLOCK_Y(block) ((((block) / (levels * levels)) % levels) * 17)
#define BLOCK_U(block) ((((block) / levels) % levels) * 17)
#define BLOCK_V(block) (((block) % levels) * 17)

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const int block = (y / 2) * blocks_w + x / 2;
            const Uint8 Y = (Uint8)BLOCK_Y(block);
            const Uint8 U = (Uint8)BLOCK_U(block);
            const Uint8 V = (Uint8)BLOCK_V(block);
            Uint8 *chroma = yuv + (size_t)w * h;

            if (packed) {
                yuv[y * pitch + 2 * x] = Y;
                yuv[y * pitch + 2 * x + 1] = (x & 1) ? V : U;
                continue;
            }
            yuv[y * pitch + x] = Y;
            if (format == SDL_PIXELFORMAT_I444) {
                chroma[y * w + x] = U;
                chroma[chroma_size + y * w + x] = V;
            } else if (format == SDL_PIXELFORMAT_NV12) {
                chroma[2 * block] = U;
                chroma[2 * block + 1] = V;
            } else {
                chroma[block] = U;
                chroma[chroma_size + block] = V;
            }
        }
    }

    for (i = 0; i < SDL_arraysize(colorspaces); ++i) {
        int failures = 0, first = 0;

        SDL_memset(rgb, 0, (size_t)w * h * sizeof(*rgb));
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (w, h, format, colorspaces[i].colorspace, 0, yuv, pitch, SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB, 0, rgb, w * 4));
        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                const int block = (y / 2) * blocks_w + x / 2;
                const float Y = ((float)BLOCK_Y(block) - colorspaces[i].y_offset) * colorspaces[i].y_scale;
                const float U = (float)BLOCK_U(block) - 128.0f;
                const float V = (float)BLOCK_V(block) - 128.0f;
                const float expected[3] = {
                    Y + V * colorspaces[i].r_v,
                    Y + U * colorspaces[i].g_u + V * colorspaces[i].g_v,
                    Y + U * colorspaces[i].b_u
                };
                for (j = 0; j < 3; ++j) {
                    const int actual = (rgb[y * w + x] >> (16 - 8 * j)) & 0xFF;
                    if (SDL_abs(actual - (int)SDL_lroundf(SDL_clamp(expected[j], 0.0f, 255.0f))) > MAXIMUM_ERROR) {
                        if (failures == 0) {
                            first = y * w + x;
                        }
                        ++failures;
                        break;
                    }
                }
            }
        }
        if (failures > 0) {
            const int block = (first / w / 2) * blocks_w + (first % w) / 2;
            SDLTest_Log("The first wrong pixel is %d,%d, YUV %d,%d,%d was converted to 0x%.6x", first % w, first / w, BLOCK_Y(block), BLOCK_U(block), BLOCK_V(block), (unsigned int)(rgb[first] & 0xFFFFFF));
        }
        SDLTest_AssertCheck(failures == 0, "Wrong pixels in a %dx%d image after the conversion from %s with colorspace %s, expected: 0, got: %d",
                            w, h, SDL_GetPixelFormatName(format), colorspaces[i].name, failures);
    }

#undef BLOCK_Y
#undef BLOCK_U
#undef BLOCK_V

    SDL_free(yuv);
    SDL_free(rgb);
}

/**
 * Tests converting YUV colors to RGB that have to be clamped, with images that are too narrow for the SIMD code
 */
static int SDLCALL surface_testConvertYUVClamp(void *arg)
{
    checkYUVToRGB(SDL_PIXELFORMAT_IYUV, 8);
    checkYUVToRGB(SDL_PIXELFORMAT_NV12, 8);
    checkYUVToRGB(SDL_PIXELFORMAT_YUY2, 8);
    checkYUVToRGB(SDL_PIXELFORMAT_I444, 8);
    return TEST_COMPLETED;
}

/**
 * Tests converting YUV colors to RGB that have to be clamped, with images that are wide enough for the SIMD code
 */
static int SDLCALL surface_testConvertYUVClampWide(void *arg)
{
    checkYUVToRGB(SDL_PIXELFORMAT_IYUV, 32);
    checkYUVToRGB(SDL_PIXELFORMAT_NV12, 32);
    checkYUVToRGB(SDL_PIXELFORMAT_YUY2, 32);
    checkYUVToRGB(SDL_PIXELFORMAT_I444, 32);
    return TEST_COMPLETED;
}

/**
 * Tests that converting an empty block of YUV pixels to RGB doesn't write anything
 */
static int SDLCALL surface_testConvertYUVEmpty(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        int w, h;
    } tests[] = {
        /* Images with a width of 32 are converted by the SIMD code */
        { SDL_PIXELFORMAT_IYUV, 16, 0 },
        { SDL_PIXELFORMAT_IYUV, 32, 0 },
        { SDL_PIXELFORMAT_IYUV, 0, 2 },
        { SDL_PIXELFORMAT_IYUV, 0, 0 },
        { SDL_PIXELFORMAT_NV12, 0, 2 },
        { SDL_PIXELFORMAT_NV12, 16, 0 },
        { SDL_PIXELFORMAT_NV12, 32, 0 },
        { SDL_PIXELFORMAT_YUY2, 0, 2 },
        { SDL_PIXELFORMAT_YUY2, 16, 0 },
        { SDL_PIXELFORMAT_YUY2, 32, 0 },
        { SDL_PIXELFORMAT_I444, 0, 2 },
        { SDL_PIXELFORMAT_I444, 32, 0 },
    };
    /* The second format is converted with a temporary image */
    const SDL_PixelFormat dst_formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB4444 };
    static Uint8 src[64 * 6];
    static Uint8 dst[128 * 2];
    int i, j;
    size_t k;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            int changed = 0;
            bool converted;

            SDL_memset(src, 0x80, sizeof(src));
            SDL_memset(dst, 0x5A, sizeof(dst));
            converted = SDL_ConvertPixels(tests[i].w, tests[i].h, tests[i].format, src, 64, dst_formats[j], dst, 128);
            for (k = 0; k < sizeof(dst); ++k) {
                if (dst[k] != 0x5A) {
                    ++changed;
                }
            }
            SDLTest_AssertCheck(converted && changed == 0, "Convert %dx%d pixels from %s to %s, expected: true and 0 changed bytes, got: %s and %d changed bytes",
                                tests[i].w, tests[i].h, SDL_GetPixelFormatName(tests[i].format), SDL_GetPixelFormatName(dst_formats[j]), converted ? "true" : "false", changed);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the position of the chroma samples only depends on the pitch, and not on the width of the converted block
 */
static int SDLCALL surface_testConvertYUVOddPitch(void *arg)
{
    const struct {
        SDL_PixelFormat yuv_format;
        SDL_Colorspace yuv_colorspace;
        SDL_PixelFormat rgb_format;
        SDL_Colorspace rgb_colorspace;
        Uint32 colors[2];
    } tests[] = {
        { SDL_PIXELFORMAT_IYUV, SDL_COLORSPACE_JPEG, SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB, { 0x00204080, 0x00C08040 } },
        { SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_JPEG, SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB, { 0x00204080, 0x00C08040 } },
        { SDL_PIXELFORMAT_P010, SDL_COLORSPACE_BT2020_FULL, SDL_PIXELFORMAT_XBGR2101010, SDL_COLORSPACE_HDR10, { 0x08010200, 0x30020100 } },
    };
    enum { WIDTH = 5, HEIGHT = 6 };
    Uint32 rgb[WIDTH * HEIGHT];
    Uint32 complete[WIDTH * HEIGHT];
    Uint32 part[WIDTH * HEIGHT];
    Uint8 yuv[128];
    Uint8 copy[128];
    int i, w, x, y;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const char *name = SDL_GetPixelFormatName(tests[i].yuv_format);
        const int pitch = WIDTH * SDL_BYTESPERPIXEL(tests[i].yuv_format);

        /* 2x2 blocks with two colors, like a chessboard */
        for (y = 0; y < HEIGHT; ++y) {
            for (x = 0; x < WIDTH; ++x) {
                rgb[y * WIDTH + x] = tests[i].colors[(x / 2 + y / 2) & 1];
            }
        }
        SDL_zeroa(yuv);
        SDL_zeroa(complete);
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, tests[i].rgb_format, tests[i].rgb_colorspace, 0, rgb, WIDTH * 4,
                                                    tests[i].yuv_format, tests[i].yuv_colorspace, 0, yuv, pitch))
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, tests[i].yuv_format, tests[i].yuv_colorspace, 0, yuv, pitch,
                                                    tests[i].rgb_format, tests[i].rgb_colorspace, 0, complete, WIDTH * 4))

        for (w = 1; w < WIDTH; ++w) {
            /* A block without padding, as wide as the chroma samples need it */
            const int copy_pitch = ((w + 1) / 2) * 2 * SDL_BYTESPERPIXEL(tests[i].yuv_format);
            int differences = 0, copy_differences = 0, write_differences = 0;

            /* Read a part */
            SDL_zeroa(part);
            CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (w, HEIGHT, tests[i].yuv_format, tests[i].yuv_colorspace, 0, yuv, pitch,
                                                        tests[i].rgb_format, tests[i].rgb_colorspace, 0, part, WIDTH * 4))
            for (y = 0; y < HEIGHT; ++y) {
                for (x = 0; x < w; ++x) {
                    differences += (part[y * WIDTH + x] != complete[y * WIDTH + x]);
                }
            }

            /* Copy a part and read it */
            SDL_zeroa(copy);
            SDL_zeroa(part);
            CHECK_FUNC(SDL_ConvertPixels, (w, HEIGHT, tests[i].yuv_format, yuv, pitch, tests[i].yuv_format, copy, copy_pitch))
            CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (w, HEIGHT, tests[i].yuv_format, tests[i].yuv_colorspace, 0, copy, copy_pitch,
                                                        tests[i].rgb_format, tests[i].rgb_colorspace, 0, part, WIDTH * 4))
            for (y = 0; y < HEIGHT; ++y) {
                for (x = 0; x < w; ++x) {
                    copy_differences += (part[y * WIDTH + x] != complete[y * WIDTH + x]);
                }
            }

            /* Write a part and read complete rows */
            SDL_zeroa(copy);
            SDL_zeroa(part);
            CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (w, HEIGHT, tests[i].rgb_format, tests[i].rgb_colorspace, 0, rgb, WIDTH * 4,
                                                        tests[i].yuv_format, tests[i].yuv_colorspace, 0, copy, pitch))
            CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, tests[i].yuv_format, tests[i].yuv_colorspace, 0, copy, pitch,
                                                        tests[i].rgb_format, tests[i].rgb_colorspace, 0, part, WIDTH * 4))
            for (y = 0; y < HEIGHT; ++y) {
                for (x = 0; x < w; ++x) {
                    write_differences += (part[y * WIDTH + x] != complete[y * WIDTH + x]);
                }
            }

            SDLTest_AssertCheck(differences == 0 && copy_differences == 0 && write_differences == 0,
                                "The first %d columns of a %dx%d %s image with a pitch of %d, expected: 0 different pixels, got: %d if they are read, %d if they are copied, %d if they are written",
                                w, WIDTH, HEIGHT, name, pitch, differences, copy_differences, write_differences);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests converting YUV formats with 16-bit samples if the pitch isn't a multiple of the sample size
 */
static int SDLCALL surface_testConvertYUVUnalignedPitch(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_P010, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I4FL };
    const struct {
        SDL_PixelFormat format;
        SDL_Colorspace colorspace;
    } outputs[] = {
        { SDL_PIXELFORMAT_XBGR2101010, SDL_COLORSPACE_HDR10 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB }
    };
    const struct {
        int offset; /* Where the first row starts */
        int padding;
    } layouts[] = { { 0, 1 }, { 0, 3 }, { 1, 2 } };
    enum { WIDTH = 5, HEIGHT = 4, PITCH = 12, SAMPLES = PITCH / 2 * HEIGHT * 3 };
    const SDL_Colorspace colorspace = SDL_COLORSPACE_BT2020_FULL;
    Uint16 yuv[SAMPLES], copied[SAMPLES];
    Uint16 memory[SAMPLES * 2];
    Uint32 rgb[WIDTH * HEIGHT], expected_rgb[WIDTH * HEIGHT];
    int i, j, layout, differences;

    for (layout = 0; layout < SDL_arraysize(layouts); ++layout) {
        const int pitch = PITCH + layouts[layout].padding;
        Uint8 *unaligned = (Uint8 *)memory + layouts[layout].offset;

        /* Read rows with an odd number of bytes, or from an odd address */
        for (i = 0; i < SDL_arraysize(formats); ++i) {
            const int shift = (formats[i] == SDL_PIXELFORMAT_P010) ? 6 : 0;

            for (j = 0; j < SAMPLES; ++j) {
                yuv[j] = (Uint16)(((j * 97 + 200) & 1023) << shift);
            }
            CHECK_FUNC(SDL_ConvertPixels, (WIDTH, HEIGHT, formats[i], yuv, PITCH, formats[i], unaligned, pitch));
            for (j = 0; j < SDL_arraysize(outputs); ++j) {
                SDL_zeroa(rgb);
                SDL_zeroa(expected_rgb);
                CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, formats[i], colorspace, 0, yuv, PITCH,
                                                            outputs[j].format, outputs[j].colorspace, 0, expected_rgb, WIDTH * 4));
                CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, formats[i], colorspace, 0, unaligned, pitch,
                                                            outputs[j].format, outputs[j].colorspace, 0, rgb, WIDTH * 4));
                SDLTest_AssertCheck(SDL_memcmp(rgb, expected_rgb, sizeof(rgb)) == 0, "Convert %s with a pitch of %d and an offset of %d to %s, expected: the same pixels as with a pitch of %d",
                                    SDL_GetPixelFormatName(formats[i]), pitch, layouts[layout].offset, SDL_GetPixelFormatName(outputs[j].format), PITCH);
            }
        }

        /* Write the same kind of rows */
        for (j = 0; j < WIDTH * HEIGHT; ++j) {
            rgb[j] = (Uint32)j * 0x09E37799;
        }
        SDL_zeroa(yuv);
        SDL_zeroa(copied);
        SDL_memset(memory, 0xA5, sizeof(memory));
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, outputs[0].format, outputs[0].colorspace, 0, rgb, WIDTH * 4,
                                                    SDL_PIXELFORMAT_P010, colorspace, 0, yuv, PITCH));
        CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (WIDTH, HEIGHT, outputs[0].format, outputs[0].colorspace, 0, rgb, WIDTH * 4,
                                                    SDL_PIXELFORMAT_P010, colorspace, 0, unaligned, pitch));
        CHECK_FUNC(SDL_ConvertPixels, (WIDTH, HEIGHT, SDL_PIXELFORMAT_P010, unaligned, pitch, SDL_PIXELFORMAT_P010, copied, PITCH));
        SDLTest_AssertCheck(SDL_memcmp(copied, yuv, sizeof(yuv)) == 0, "Convert to P010 with a pitch of %d and an offset of %d, expected: the same samples as with a pitch of %d",
                            pitch, layouts[layout].offset, PITCH);

        differences = 0;
        for (i = 0; i < HEIGHT; ++i) {
            for (j = WIDTH * 2; j < pitch; ++j) {
                differences += (unaligned[i * pitch + j] != 0xA5);
            }
        }
        SDLTest_AssertCheck(differences == 0, "Bytes between the rows, expected: 0 changed, got: %d", differences);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that converting packed YUV formats with an odd width doesn't use the luma sample behind the last column
 */
static int SDLCALL surface_testConvertPackedYUVOddWidth(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        int y, u, v; /* The offsets of the first samples */
    } src_formats[] = {
        { SDL_PIXELFORMAT_YUY2, 0, 1, 3 },
        { SDL_PIXELFORMAT_UYVY, 1, 0, 2 },
        { SDL_PIXELFORMAT_YVYU, 0, 3, 1 },
    };
    const struct {
        SDL_PixelFormat format;
        int u, v, step; /* The offsets of the first samples in the chroma planes with 3x2 samples, and the distance between two samples */
    } dst_formats[] = {
        { SDL_PIXELFORMAT_IYUV, 0, 6, 1 },
        { SDL_PIXELFORMAT_YV12, 6, 0, 1 },
        { SDL_PIXELFORMAT_NV12, 0, 1, 2 },
        { SDL_PIXELFORMAT_NV21, 1, 0, 2 },
    };
    enum { WIDTH = 5, HEIGHT = 3, SRC_PITCH = 12 };
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        Uint8 src[SRC_PITCH * HEIGHT];

        /* The luma samples behind the last column have the value 0xFF */
        SDL_memset(src, 0xFF, sizeof(src));
        for (y = 0; y < HEIGHT; ++y) {
            for (x = 0; x < WIDTH; ++x) {
                src[y * SRC_PITCH + 2 * x + src_formats[i].y] = (Uint8)(10 * y + x);
                if ((x & 1) == 0) {
                    src[y * SRC_PITCH + 2 * x + src_formats[i].u] = (Uint8)(100 + 2 * y + 10 * (x / 2));
                    src[y * SRC_PITCH + 2 * x + src_formats[i].v] = (Uint8)(200 + 2 * y + 10 * (x / 2));
                }
            }
        }

        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            Uint8 dst[WIDTH * HEIGHT + 2 * 3 * 2 + 1];
            const Uint8 *chroma = &dst[WIDTH * HEIGHT];
            int wrong_luma = 0, wrong_chroma = 0;

            SDL_memset(dst, 0x5A, sizeof(dst));
            CHECK_FUNC(SDL_ConvertPixels, (WIDTH, HEIGHT, src_formats[i].format, src, SRC_PITCH, dst_formats[j].format, dst, WIDTH))
            for (y = 0; y < HEIGHT; ++y) {
                for (x = 0; x < WIDTH; ++x) {
                    wrong_luma += (dst[y * WIDTH + x] != 10 * y + x);
                }
            }
            for (y = 0; y < (HEIGHT + 1) / 2; ++y) {
                for (x = 0; x < (WIDTH + 1) / 2; ++x) {
                    /* The average of two rows, or the last row */
                    const int expected = 4 * y + 10 * x + (y == 0 ? 1 : 0);
                    const int position = (y * 3 + x) * dst_formats[j].step;
                    wrong_chroma += (chroma[dst_formats[j].u + position] != 100 + expected);
                    wrong_chroma += (chroma[dst_formats[j].v + position] != 200 + expected);
                }
            }
            SDLTest_AssertCheck(wrong_luma == 0 && wrong_chroma == 0, "Convert %dx%d pixels from %s to %s, expected: 0 wrong samples, got: %d wrong luma samples and %d wrong chroma samples",
                                WIDTH, HEIGHT, SDL_GetPixelFormatName(src_formats[i].format), SDL_GetPixelFormatName(dst_formats[j].format), wrong_luma, wrong_chroma);
            SDLTest_AssertCheck(dst[sizeof(dst) - 1] == 0x5A, "Byte after the pixels, expected: 0x5a, got: 0x%.2x", dst[sizeof(dst) - 1]);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that unsupported conversions between YUV formats with 8 and 16 bits fail
 */
static int SDLCALL surface_testConvertYUVUnsupported(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        bool supported; /* Can be converted from and to the packed formats */
    } planar_formats[] = {
        { SDL_PIXELFORMAT_IYUV, true },
        { SDL_PIXELFORMAT_YV12, true },
        { SDL_PIXELFORMAT_NV12, true },
        { SDL_PIXELFORMAT_NV21, true },
        { SDL_PIXELFORMAT_P010, false },
        { SDL_PIXELFORMAT_I0FL, false },
        { SDL_PIXELFORMAT_I4FL, false },
    };
    const SDL_PixelFormat packed_formats[] = { SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU };
    /* The colorspace of a conversion between YUV formats has to be the same */
    const SDL_Colorspace colorspace = SDL_COLORSPACE_BT2020_FULL;
    Uint8 src[128];
    Uint8 dst[128];
    int i, j, k;
    size_t n;

    SDL_memset(src, 0x80, sizeof(src));
    for (i = 0; i < SDL_arraysize(planar_formats); ++i) {
        for (j = 0; j < SDL_arraysize(packed_formats); ++j) {
            for (k = 0; k < 2; ++k) {
                const SDL_PixelFormat src_format = (k == 0) ? planar_formats[i].format : packed_formats[j];
                const SDL_PixelFormat dst_format = (k == 0) ? packed_formats[j] : planar_formats[i].format;
                int changed = 0;
                bool converted;

                SDL_memset(dst, 0x5A, sizeof(dst));
                SDL_ClearError();
                converted = SDL_ConvertPixelsAndColorspace(4, 4, src_format, colorspace, 0, src, 8, dst_format, colorspace, 0, dst, 8);
                SDLTest_AssertCheck(converted == planar_formats[i].supported, "Convert from %s to %s, expected: %s, got: %s, %s",
                                    SDL_GetPixelFormatName(src_format), SDL_GetPixelFormatName(dst_format), planar_formats[i].supported ? "true" : "false", converted ? "true" : "false", SDL_GetError());
                for (n = 0; n < sizeof(dst); ++n) {
                    changed += (dst[n] != 0x5A);
                }
                SDLTest_AssertCheck((changed > 0) == planar_formats[i].supported, "Changed bytes, expected: %s0, got: %d", planar_formats[i].supported ? "more than " : "", changed);
                if (!planar_formats[i].supported) {
                    SDLTest_AssertCheck(*SDL_GetError() != '\0', "There should be an error message");
                }
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests sprite loading. A failure case.
 */
static int SDLCALL surface_testLoadFailure(void *arg)
{
    SDL_Surface *face = SDL_LoadBMP("nonexistent.bmp");
    SDLTest_AssertCheck(face == NULL, "SDL_CreateLoadBmp");

    return TEST_COMPLETED;
}

/* The compression methods of BMP files */
#define BMP_RGB  0
#define BMP_RLE8 1
#define BMP_RLE4 2

/**
 * Helper that creates a stream with a BMP file, bitmaps with up to 8 bits per pixel get a gray palette
 */
static SDL_IOStream *CreateBMPStream(int width, int height, int bpp, Uint32 compression, const Uint8 *data, size_t data_size)
{
    const int ncolors = (bpp <= 8) ? (1 << bpp) : 0;
    const Uint32 offset = 14 + 40 + ncolors * 4;
    SDL_IOStream *stream = SDL_IOFromDynamicMem();
    bool result;
    int i;

    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    if (stream == NULL) {
        return NULL;
    }

    result = SDL_WriteU8(stream, 'B') &&
             SDL_WriteU8(stream, 'M') &&
             SDL_WriteU32LE(stream, offset + (Uint32)data_size) &&
             SDL_WriteU32LE(stream, 0) &&
             SDL_WriteU32LE(stream, offset) &&
             SDL_WriteU32LE(stream, 40) &&
             SDL_WriteS32LE(stream, width) &&
             SDL_WriteS32LE(stream, height) &&
             SDL_WriteU16LE(stream, 1) &&
             SDL_WriteU16LE(stream, (Uint16)bpp) &&
             SDL_WriteU32LE(stream, compression) &&
             SDL_WriteU32LE(stream, (Uint32)data_size) &&
             SDL_WriteS32LE(stream, 0) &&
             SDL_WriteS32LE(stream, 0) &&
             SDL_WriteU32LE(stream, ncolors) &&
             SDL_WriteU32LE(stream, 0);
    for (i = 0; i < ncolors; ++i) {
        result = result && SDL_WriteU32LE(stream, (i * 255 / (ncolors - 1)) * 0x010101);
    }
    if (data_size > 0) {
        result = result && SDL_WriteIO(stream, data, data_size) == data_size;
    }
    result = result && SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET) == 0;
    SDLTest_AssertCheck(result == true, "Verify that the BMP file was written");
    return stream;
}

/**
 * Helper that checks the pixels of an INDEX8 or INDEX4MSB surface
 */
static void CheckIndexedPixels(SDL_Surface *surface, const Uint8 *expected, const char *description)
{
    int x, y;
    int wrong = 0;

    for (y = 0; y < surface->h; ++y) {
        const Uint8 *row = (const Uint8 *)surface->pixels + y * surface->pitch;
        for (x = 0; x < surface->w; ++x) {
            const int want = expected[y * surface->w + x];
            int actual;
            if (surface->format == SDL_PIXELFORMAT_INDEX8) {
                actual = row[x];
            } else {
                actual = (x & 1) ? (row[x / 2] & 0x0F) : (row[x / 2] >> 4);
            }
            if (actual != want && wrong++ == 0) {
                SDLTest_Log("%s: pixel %d,%d is 0x%x, expected 0x%x", description, x, y, (unsigned int)actual, (unsigned int)want);
            }
        }
    }
    SDLTest_AssertCheck(wrong == 0, "%s: verify pixels, expected: 0 wrong pixels, got: %d", description, wrong);
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static void *SDLCALL GarbageMalloc(size_t size)
{
    void *mem = original_malloc(size);
    if (mem) {
        SDL_memset(mem, 0xAA, size);
    }
    return mem;
}

/**
 * Tests that the pixels an RLE compressed BMP file leaves out are cleared
 */
static int SDLCALL surface_testLoadBMPRLEUnsetPixels(void *arg)
{
    static const Uint8 empty_data[] = {
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle8_data[] = {
        3, 0x22,        /* 3 pixels */
        0, 0,           /* end of line */
        0, 2, 4, 1,     /* move by 4,1 */
        2, 0x11,        /* 2 pixels */
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle4_data[] = {
        4, 0x12,
        0, 0,
        0, 2, 4, 1,
        2, 0x34,
        0, 1
    };
    static const Uint8 empty_pixels[4 * 8] = { 0 };
    static const Uint8 rle8_pixels[4 * 8] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x11, 0x11, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x22, 0x22, 0x22, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    static const Uint8 rle4_pixels[4 * 8] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 3, 4, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        1, 2, 1, 2, 0, 0, 0, 0
    };
    const struct {
        const char *description;
        int bpp;
        Uint32 compression;
        const Uint8 *data;
        size_t data_size;
        const Uint8 *pixels;
    } files[] = {
        { "Empty RLE8 bitmap", 8, BMP_RLE8, empty_data, sizeof(empty_data), empty_pixels },
        { "Empty RLE4 bitmap", 4, BMP_RLE4, empty_data, sizeof(empty_data), empty_pixels },
        { "RLE8 bitmap", 8, BMP_RLE8, rle8_data, sizeof(rle8_data), rle8_pixels },
        { "RLE4 bitmap", 4, BMP_RLE4, rle4_data, sizeof(rle4_data), rle4_pixels },
    };
    int i;

    for (i = 0; i < SDL_arraysize(files); ++i) {
        SDL_Surface *surface;
        SDL_IOStream *stream = CreateBMPStream(8, 4, files[i].bpp, files[i].compression, files[i].data, files[i].data_size);
        if (stream == NULL) {
            return TEST_ABORTED;
        }

        /* Make sure that new memory isn't zero by chance */
        SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
        SDL_SetMemoryFunctions(GarbageMalloc, original_calloc, original_realloc, original_free);
        surface = SDL_LoadBMP_IO(stream, true);
        SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);

        SDLTest_AssertCheck(surface != NULL, "%s: verify result from SDL_LoadBMP_IO is not NULL", files[i].description);
        if (surface != NULL) {
            CheckIndexedPixels(surface, files[i].pixels, files[i].description);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/* A stream with a BMP file of any size that only sets the first pixel of the first and the last row, to keep the memory of the surface unused */
typedef struct {
    Uint8 header[14 + 40];
    Sint64 last_row;
    Sint64 position;
} HugeBMPStream;

static Sint64 SDLCALL HugeBMPStreamSeek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    HugeBMPStream *data = (HugeBMPStream *)userdata;
    if (whence == SDL_IO_SEEK_CUR) {
        offset += data->position;
    }
    data->position = offset;
    return data->position;
}

static size_t SDLCALL HugeBMPStreamRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    static const Uint8 pixel[4] = { 0x11, 0x22, 0x33, 0x44 };
    HugeBMPStream *data = (HugeBMPStream *)userdata;
    if (data->position < (Sint64)sizeof(data->header)) {
        size = SDL_min(size, sizeof(data->header) - (size_t)data->position);
        SDL_memcpy(ptr, data->header + data->position, size);
    } else if (data->position == (Sint64)sizeof(data->header) || data->position == data->last_row) {
        SDL_memcpy(ptr, pixel, SDL_min(size, sizeof(pixel)));
    }
    data->position += size;
    return size;
}

/**
 * Tests loading BMP files with 2 GB of pixels or more
 */
static int SDLCALL surface_testLoadBMPHuge(void *arg)
{
    static const struct {
        int width;
        int height;
        int bpp;
    } truncated[] = {
        { 1024, 16, 32 },
        { 26760, 26760, 24 },
        { 32768, 16384, 32 },
    };
    static const Uint8 rle8_data[] = {
        4, 7,           /* 4 pixels */
        0, 1            /* end of bitmap */
    };
    SDL_IOStreamInterface iface;
    HugeBMPStream data;
    SDL_Surface *surface;
    SDL_IOStream *stream;
    int i;

    /* These files end after the header. If there isn't enough memory for the surface, loading them has to fail as well. */
    for (i = 0; i < SDL_arraysize(truncated); ++i) {
        stream = CreateBMPStream(truncated[i].width, truncated[i].height, truncated[i].bpp, BMP_RGB, NULL, 0);
        if (stream == NULL) {
            return TEST_ABORTED;
        }
        surface = SDL_LoadBMP_IO(stream, true);
        SDLTest_AssertCheck(surface == NULL, "Verify that a %dx%d BMP with %d bpp and without pixels can't be loaded",
                            truncated[i].width, truncated[i].height, truncated[i].bpp);
        SDL_DestroySurface(surface);
    }

    /* A complete file */
    stream = CreateBMPStream(32768, 16384, 32, BMP_RGB, NULL, 0);
    if (stream == NULL) {
        return TEST_ABORTED;
    }
    SDL_zero(data);
    SDL_ReadIO(stream, data.header, sizeof(data.header));
    SDL_CloseIO(stream);
    data.last_row = sizeof(data.header) + (Sint64)16383 * 32768 * 4;
    SDL_INIT_INTERFACE(&iface);
    iface.seek = HugeBMPStreamSeek;
    iface.read = HugeBMPStreamRead;
    surface = SDL_LoadBMP_IO(SDL_OpenIO(&iface, &data), true);
    if (surface != NULL) {
        const Sint64 expected = sizeof(data.header) + (Sint64)16384 * 32768 * 4;
        const Uint32 top = *(const Uint32 *)surface->pixels;
        const Uint32 bottom = *(const Uint32 *)((const Uint8 *)surface->pixels + (size_t)(surface->h - 1) * surface->pitch);
        SDLTest_AssertCheck(data.position == expected, "Verify how much of a 32768x16384 bitmap was read, expected: %" SDL_PRIs64 " bytes, got: %" SDL_PRIs64, expected, data.position);
        SDLTest_AssertCheck(top == 0x44332211 && bottom == 0x44332211, "Verify first pixel in the top and bottom row, expected: 0x44332211,0x44332211, got: 0x%08" SDL_PRIx32 ",0x%08" SDL_PRIx32, top, bottom);
        SDL_DestroySurface(surface);
    } else {
        SDLTest_Log("Not enough memory for a 32768x16384 surface: %s", SDL_GetError());
    }

    stream = CreateBMPStream(65536, 32768, 8, BMP_RLE8, rle8_data, sizeof(rle8_data));
    if (stream == NULL) {
        return TEST_ABORTED;
    }
    surface = SDL_LoadBMP_IO(stream, true);
    if (surface != NULL) {
        const Uint8 *row = (const Uint8 *)surface->pixels + (size_t)(surface->h - 1) * surface->pitch;
        SDLTest_AssertCheck(row[0] == 7 && row[1] == 7 && row[2] == 7 && row[3] == 7 && row[4] == 0,
                            "Verify pixels of a 65536x32768 RLE8 bitmap, expected: 7,7,7,7,0, got: %d,%d,%d,%d,%d",
                            row[0], row[1], row[2], row[3], row[4]);
        SDL_DestroySurface(surface);
    } else {
        SDLTest_Log("Not enough memory for a 65536x32768 surface: %s", SDL_GetError());
    }

    return TEST_COMPLETED;
}

/**
 * Tests that run lengths and offsets in RLE compressed BMP files are counted in pixels
 */
static int SDLCALL surface_testLoadBMPRLE(void *arg)
{
    /* The examples from the "Bitmap Compression" page of the Windows documentation */
    static const Uint8 rle8_data[] = {
        3, 0x04, 5, 0x06, 0, 3, 0x45, 0x56, 0x67, 0, 2, 0x78,
        0, 2, 5, 1,     /* move by 5,1 */
        2, 0x78,
        0, 0,           /* end of line */
        9, 0x1E,
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle8_pixels[3 * 20] = {
        0x1E, 0x1E, 0x1E, 0x1E, 0x1E, 0x1E, 0x1E, 0x1E, 0x1E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x78, 0x78,
        0x04, 0x04, 0x04, 0x06, 0x06, 0x06, 0x06, 0x06, 0x45, 0x56, 0x67, 0x78, 0x78, 0, 0, 0, 0, 0, 0, 0
    };
    static const Uint8 rle4_data[] = {
        3, 0x04, 5, 0x06, 0, 6, 0x45, 0x56, 0x67, 0, 4, 0x78,
        0, 2, 5, 1,     /* move by 5,1 */
        4, 0x78,
        0, 0,           /* end of line */
        9, 0x1E,
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle4_pixels[3 * 27] = {
        0x1, 0xE, 0x1, 0xE, 0x1, 0xE, 0x1, 0xE, 0x1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x7, 0x8, 0x7, 0x8,
        0x0, 0x4, 0x0, 0x0, 0x6, 0x0, 0x6, 0x0, 0x4, 0x5, 0x5, 0x6, 0x6, 0x7, 0x7, 0x8, 0x7, 0x8, 0, 0, 0, 0, 0, 0, 0, 0, 0
    };
    /* Uncompressed runs with an odd number of pixels, with and without a padding byte, and small offsets */
    static const Uint8 rle4_odd_data[] = {
        3, 0x12, 3, 0x34, 0, 3, 0x56, 0x70, 0, 5, 0x89, 0xAB, 0xC0, 0, 1, 0xD0,
        0, 2, 1, 0,     /* move by 1,0 */
        2, 0xEF,
        0, 0,           /* end of line */
        2, 0x11,
        0, 2, 2, 0,     /* move by 2,0 */
        2, 0x99,
        0, 2, 3, 0,     /* move by 3,0 */
        10, 0x23,
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle4_odd_pixels[2 * 19] = {
        0x1, 0x1, 0, 0, 0x9, 0x9, 0, 0, 0, 0x2, 0x3, 0x2, 0x3, 0x2, 0x3, 0x2, 0x3, 0x2, 0x3,
        0x1, 0x2, 0x1, 0x3, 0x4, 0x3, 0x5, 0x6, 0x7, 0x8, 0x9, 0xA, 0xB, 0xC, 0xD, 0, 0xE, 0xF, 0
    };
    /* Runs that go past the right edge are cut off */
    static const Uint8 rle8_long_data[] = {
        2, 1,
        0, 0,
        3, 2, 0, 9, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0,
        0, 0,
        40, 12,
        0, 1
    };
    static const Uint8 rle8_long_pixels[3 * 6] = {
        12, 12, 12, 12, 12, 12,
        2, 2, 2, 3, 4, 5,
        1, 1, 0, 0, 0, 0
    };
    static const Uint8 rle4_long_data[] = {
        2, 0x11,
        0, 0,
        3, 0x23, 0, 9, 0x45, 0x67, 0x89, 0xAB, 0xC0, 0,
        0, 0,
        40, 0xDE,
        0, 1
    };
    static const Uint8 rle4_long_pixels[3 * 5] = {
        0xD, 0xE, 0xD, 0xE, 0xD,
        0x2, 0x3, 0x2, 0x4, 0x5,
        0x1, 0x1, 0, 0, 0
    };
    const struct {
        const char *description;
        int width;
        int height;
        int bpp;
        Uint32 compression;
        const Uint8 *data;
        size_t data_size;
        const Uint8 *pixels;
    } files[] = {
        { "RLE8 example", 20, 3, 8, BMP_RLE8, rle8_data, sizeof(rle8_data), rle8_pixels },
        { "RLE4 example", 27, 3, 4, BMP_RLE4, rle4_data, sizeof(rle4_data), rle4_pixels },
        { "RLE4 with odd runs", 19, 2, 4, BMP_RLE4, rle4_odd_data, sizeof(rle4_odd_data), rle4_odd_pixels },
        { "RLE8 with long runs", 6, 3, 8, BMP_RLE8, rle8_long_data, sizeof(rle8_long_data), rle8_long_pixels },
        { "RLE4 with long runs", 5, 3, 4, BMP_RLE4, rle4_long_data, sizeof(rle4_long_data), rle4_long_pixels },
    };
    int i;

    for (i = 0; i < SDL_arraysize(files); ++i) {
        SDL_Surface *surface;
        SDL_IOStream *stream = CreateBMPStream(files[i].width, files[i].height, files[i].bpp, files[i].compression, files[i].data, files[i].data_size);
        if (stream == NULL) {
            return TEST_ABORTED;
        }
        surface = SDL_LoadBMP_IO(stream, true);
        SDLTest_AssertCheck(surface != NULL, "%s: verify result from SDL_LoadBMP_IO is not NULL", files[i].description);
        if (surface != NULL) {
            CheckIndexedPixels(surface, files[i].pixels, files[i].description);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that RLE compressed BMP files are only loaded if the bit depth matches the compression
 */
static int SDLCALL surface_testLoadBMPRLEBitDepth(void *arg)
{
    static const int depths[] = { 1, 2, 4, 8, 16, 24, 32 };
    static const Uint8 rle_data[] = {
        4, 0x12,        /* 4 pixels */
        0, 1            /* end of bitmap */
    };
    static const Uint8 rle8_pixels[2 * 8] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0x12, 0x12, 0x12, 0x12, 0, 0, 0, 0
    };
    static const Uint8 rle4_pixels[2 * 8] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        1, 2, 1, 2, 0, 0, 0, 0
    };
    int i, rle8;

    for (i = 0; i < SDL_arraysize(depths); ++i) {
        for (rle8 = 0; rle8 < 2; ++rle8) {
            const bool valid = (depths[i] == (rle8 ? 8 : 4));
            const char *name = rle8 ? "RLE8" : "RLE4";
            SDL_Surface *surface;
            SDL_IOStream *stream = CreateBMPStream(8, 2, depths[i], rle8 ? BMP_RLE8 : BMP_RLE4, rle_data, sizeof(rle_data));
            if (stream == NULL) {
                return TEST_ABORTED;
            }

            SDL_ClearError();
            surface = SDL_LoadBMP_IO(stream, true);
            SDLTest_AssertCheck((surface != NULL) == valid, "Load a BMP file with %s compression and %d bpp, expected: %s, got: %s",
                                name, depths[i], valid ? "a surface" : "NULL", surface ? SDL_GetPixelFormatName(surface->format) : "NULL");
            SDLTest_AssertCheck(surface != NULL || *SDL_GetError(), "Verify that there is an error message, got: '%s'", SDL_GetError());
            if (surface != NULL && valid) {
                CheckIndexedPixels(surface, rle8 ? rle8_pixels : rle4_pixels, name);
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a surface can still be used after saving it has failed
 */
static int SDLCALL surface_testSaveBMPWriteError(void *arg)
{
    /* These formats are saved directly, without a converted copy of the surface */
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_INDEX8
    };
    static Uint8 buffer[14 + 124 + 256 * 4 + 4 * 4 * 4];
    SDL_Surface *dst;
    int i;

    dst = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "Verify dst surface is not NULL");
    if (dst == NULL) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        int size, needed;
        int saved = 0;
        int locked = 0;
        SDL_IOStream *stream;
        bool result;
        SDL_Surface *src = SDL_CreateSurface(4, 4, formats[i]);
        SDLTest_AssertCheck(src != NULL, "Verify %s surface is not NULL", name);
        if (src == NULL) {
            break;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            SDL_CreateSurfacePalette(src);
        }

        stream = SDL_IOFromMem(buffer, sizeof(buffer));
        result = SDL_SaveBMP_IO(src, stream, false);
        SDLTest_AssertCheck(result == true, "Verify result from SDL_SaveBMP_IO with a %s surface, expected: true, got: %i", name, result);
        needed = (int)SDL_SeekIO(stream, 0, SDL_IO_SEEK_CUR);
        SDL_CloseIO(stream);
        SDLTest_AssertCheck(!SDL_MUSTLOCK(src), "Verify that the %s surface is unlocked after saving it", name);

        /* Let the stream run full at each possible position */
        for (size = 1; size < needed; ++size) {
            result = SDL_SaveBMP_IO(src, SDL_IOFromMem(buffer, size), true);
            if (result) {
                ++saved;
            }
            if (SDL_MUSTLOCK(src)) {
                ++locked;
            }
        }
        SDLTest_AssertCheck(saved == 0, "Verify that saving to a stream with less than %d bytes fails, got: %d successful calls", needed, saved);
        SDLTest_AssertCheck(locked == 0, "Verify that the %s surface is unlocked after a failed save, got: locked after %d calls", name, locked);
        result = SDL_BlitSurface(src, NULL, dst, NULL);
        SDLTest_AssertCheck(result == true, "Verify result from SDL_BlitSurface after a failed save, expected: true, got: %i, %s", result, SDL_GetError());

        SDL_DestroySurface(src);
    }

    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/* A stream that discards the data and only keeps its size */
typedef struct {
    Sint64 position;
    Sint64 size;
    int close_calls;
} DiscardStream;

static Sint64 SDLCALL DiscardStreamSeek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    DiscardStream *data = (DiscardStream *)userdata;
    if (whence == SDL_IO_SEEK_CUR) {
        offset += data->position;
    } else if (whence == SDL_IO_SEEK_END) {
        offset += data->size;
    }
    data->position = offset;
    return data->position;
}

static size_t SDLCALL DiscardStreamWrite(void *userdata, const void *ptr, size_t size, SDL_IOStatus *status)
{
    DiscardStream *data = (DiscardStream *)userdata;
    data->position += size;
    data->size = SDL_max(data->size, data->position);
    return size;
}

static bool SDLCALL DiscardStreamClose(void *userdata)
{
    DiscardStream *data = (DiscardStream *)userdata;
    ++data->close_calls;
    return true;
}

static SDL_IOStream *OpenDiscardStream(DiscardStream *data)
{
    SDL_IOStreamInterface iface;
    SDL_IOStream *stream;

    SDL_INIT_INTERFACE(&iface);
    iface.seek = DiscardStreamSeek;
    iface.write = DiscardStreamWrite;
    iface.close = DiscardStreamClose;

    SDL_zerop(data);
    stream = SDL_OpenIO(&iface, data);
    SDLTest_AssertCheck(stream != NULL, "Verify iostream is not NULL");
    return stream;
}

/**
 * Tests that SDL_SaveBMP_IO closes the stream if the surface can't be saved
 */
static int SDLCALL surface_testSaveBMPCloseIO(void *arg)
{
    /* BMP files can't have the pixel order of INDEX4LSB, see the documentation of SDL_SaveBMP_IO() */
    static const struct {
        SDL_PixelFormat format;
        bool saved;
    } surfaces[] = {
        { SDL_PIXELFORMAT_UNKNOWN, false },
        { SDL_PIXELFORMAT_INDEX4LSB, false },
        { SDL_PIXELFORMAT_BGR24, true },
    };
    int i;

    for (i = 0; i < SDL_arraysize(surfaces); ++i) {
        const char *name = "NULL";
        SDL_Surface *surface = NULL;
        DiscardStream data;
        SDL_IOStream *stream;
        bool result;

        if (surfaces[i].format != SDL_PIXELFORMAT_UNKNOWN) {
            name = SDL_GetPixelFormatName(surfaces[i].format);
            surface = SDL_CreateSurface(4, 4, surfaces[i].format);
            SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
            if (surface == NULL) {
                return TEST_ABORTED;
            }
            if (SDL_ISPIXELFORMAT_INDEXED(surfaces[i].format)) {
                SDL_CreateSurfacePalette(surface);
            }
        }

        stream = OpenDiscardStream(&data);
        result = SDL_SaveBMP_IO(surface, stream, false);
        SDLTest_AssertCheck(result == surfaces[i].saved, "Verify result from SDL_SaveBMP_IO with a %s surface, expected: %i, got: %i", name, surfaces[i].saved, result);
        SDLTest_AssertCheck(data.close_calls == 0, "Verify that the stream is open without closeio, expected: 0 calls to close, got: %d", data.close_calls);
        SDL_CloseIO(stream);

        stream = OpenDiscardStream(&data);
        result = SDL_SaveBMP_IO(surface, stream, true);
        SDLTest_AssertCheck(result == surfaces[i].saved, "Verify result from SDL_SaveBMP_IO with a %s surface, expected: %i, got: %i", name, surfaces[i].saved, result);
        SDLTest_AssertCheck(data.close_calls == 1, "Verify that the stream is closed with closeio, expected: 1 call to close, got: %d", data.close_calls);
        if (data.close_calls == 0) {
            SDL_CloseIO(stream);
        }

        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a surface without pixels can't be saved as BMP
 */
static int SDLCALL surface_testSaveBMPNULLPixels(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX1MSB
    };
    static const char *descriptions[] = { "no pixels", "size 0x0", "pixels", "RLE encoded pixels" };
    int i, j, locked;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        for (j = 0; j < SDL_arraysize(descriptions); ++j) {
            /* An empty surface has no pixels either, but nothing is missing in the file */
            const bool saved = (j > 0);
            const char *description = descriptions[j];
            SDL_Surface *surface = (j == 0) ? SDL_CreateSurfaceFrom(5, 3, formats[i], NULL, 0) :
                                   (j == 1) ? SDL_CreateSurface(0, 0, formats[i]) : SDL_CreateSurface(5, 3, formats[i]);

            SDLTest_AssertCheck(surface != NULL, "Create a %s surface with %s", name, description);
            if (surface == NULL) {
                return TEST_ABORTED;
            }
            if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                SDL_CreateSurfacePalette(surface);
            }
            if (j == 3 && SDL_BITSPERPIXEL(formats[i]) >= 8) {
                SDL_Surface *dst = SDL_CreateSurface(5, 3, formats[i]);
                SDLTest_AssertCheck(dst != NULL, "Create a %s surface", name);
                if (dst) {
                    CHECK_FUNC(SDL_SetSurfacePalette, (dst, SDL_GetSurfacePalette(surface)));
                    CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 1));
                    CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
                    CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
                    SDL_DestroySurface(dst);
                }
            }
            for (locked = 0; locked < 2; ++locked) {
                bool success;

                if (locked) {
                    CHECK_FUNC(SDL_LockSurface, (surface));
                }
                SDL_ClearError();
                success = SDL_SaveBMP_IO(surface, SDL_IOFromDynamicMem(), true);
                SDLTest_AssertCheck(success == saved, "Verify result from SDL_SaveBMP_IO with a %s surface with %s, locked %d, expected: %i, got: %i", name, description, locked, saved, success);
                SDLTest_AssertCheck(saved || *SDL_GetError(), "Verify that there is an error message, got: '%s'", SDL_GetError());
                if (locked) {
                    SDL_UnlockSurface(surface);
                }
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/* Memory functions that count the memory blocks this thread allocates and doesn't free */
static SDL_ThreadID counting_thread;
static int allocated_blocks;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = original_malloc(size);
    if (mem && SDL_GetCurrentThreadID() == counting_thread) {
        ++allocated_blocks;
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = original_calloc(nmemb, size);
    if (mem && SDL_GetCurrentThreadID() == counting_thread) {
        ++allocated_blocks;
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *newmem = original_realloc(mem, size);
    if (!mem && newmem && SDL_GetCurrentThreadID() == counting_thread) {
        ++allocated_blocks;
    }
    return newmem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem && SDL_GetCurrentThreadID() == counting_thread) {
        --allocated_blocks;
    }
    original_free(mem);
}

/**
 * Tests that SDL_SaveBMP doesn't leak memory if the file can't be opened
 */
static int SDLCALL surface_testSaveBMPOpenError(void *arg)
{
    const char *filename = "nonexistent-directory/testSaveBMP.bmp";
    SDL_Surface *surface;
    int saved = 0;
    int i;

    /* This format has to be converted before it can be saved */
    surface = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_RGB565);
    SDLTest_AssertCheck(surface != NULL, "Verify surface is not NULL");
    if (surface == NULL) {
        return TEST_ABORTED;
    }

    /* The first call allocates memory that SDL keeps, like the error message of the thread */
    if (SDL_SaveBMP(surface, filename)) {
        ++saved;
    }

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    counting_thread = SDL_GetCurrentThreadID();
    allocated_blocks = 0;
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
    for (i = 0; i < 10; ++i) {
        if (SDL_SaveBMP(surface, filename)) {
            ++saved;
        }
    }
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);

    SDLTest_AssertCheck(saved == 0, "Verify that SDL_SaveBMP can't save to a directory that doesn't exist, got: %d successful calls", saved);
    SDLTest_AssertCheck(allocated_blocks == 0, "Verify that no memory is left after 10 failed calls to SDL_SaveBMP, expected: 0 blocks, got: %d", allocated_blocks);

    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that the size of the pixels in the header of a saved BMP file matches the file
 */
static int SDLCALL surface_testSaveBMPImageSize(void *arg)
{
    /* The rows of a BMP file are padded to 4 bytes, no matter what the pitch of the surface is */
    static const struct {
        SDL_PixelFormat format;
        int width;
        int pitch;
        Uint32 row_size;
    } surfaces[] = {
        { SDL_PIXELFORMAT_BGR24, 3, 9, 12 },
        { SDL_PIXELFORMAT_BGR24, 3, 12, 12 },
        { SDL_PIXELFORMAT_BGR24, 3, 768, 12 },
        { SDL_PIXELFORMAT_BGRA32, 16, 64, 64 },
        { SDL_PIXELFORMAT_BGRA32, 16, 1024, 64 },
        { SDL_PIXELFORMAT_INDEX8, 5, 5, 8 },
        { SDL_PIXELFORMAT_INDEX8, 5, 16, 8 },
        { SDL_PIXELFORMAT_INDEX4MSB, 9, 5, 8 },
    };
    static Uint8 pixels[4 * 1024];
    const int height = 4;
    int i;

    for (i = 0; i < SDL_arraysize(surfaces); ++i) {
        const char *name = SDL_GetPixelFormatName(surfaces[i].format);
        const Uint32 expected = height * surfaces[i].row_size;
        Uint32 pixel_offset = 0;
        Uint32 image_size = 0;
        Sint64 file_size;
        SDL_IOStream *stream;
        bool result;
        SDL_Surface *surface = SDL_CreateSurfaceFrom(surfaces[i].width, height, surfaces[i].format, pixels, surfaces[i].pitch);
        SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(surfaces[i].format)) {
            SDL_CreateSurfacePalette(surface);
        }

        stream = SDL_IOFromDynamicMem();
        result = SDL_SaveBMP_IO(surface, stream, false);
        SDLTest_AssertCheck(result == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", result);

        file_size = SDL_GetIOSize(stream);
        SDL_SeekIO(stream, 10, SDL_IO_SEEK_SET);
        SDL_ReadU32LE(stream, &pixel_offset);
        SDL_SeekIO(stream, 34, SDL_IO_SEEK_SET);
        SDL_ReadU32LE(stream, &image_size);
        SDL_CloseIO(stream);

        SDLTest_AssertCheck(file_size == (Sint64)pixel_offset + expected, "Verify size of the file, expected: %" SDL_PRIu32 " + %" SDL_PRIu32 ", got: %" SDL_PRIs64, pixel_offset, expected, file_size);
        SDLTest_AssertCheck(image_size == expected, "Verify biSizeImage of a %d pixel wide %s surface with pitch %d, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32,
                            surfaces[i].width, name, surfaces[i].pitch, expected, image_size);

        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests saving surfaces with 2 GB of pixels or more, and very wide ones
 */
static int SDLCALL surface_testSaveBMPHuge(void *arg)
{
    /* All sizes in a BMP file have 32 bits, so 4 GB is too much */
    static const struct {
        int width;
        int height;
        bool saved;
    } surfaces[] = {
        { 16384, 1024, true },
        { 134217728, 1, true },
        { 32768, 16384, true },
        { 32768, 32767, true },
        { 32768, 32768, false },
    };
    static Uint32 pixel;
    int i;

    for (i = 0; i < SDL_arraysize(surfaces); ++i) {
        const int width = surfaces[i].width;
        const int height = surfaces[i].height;
        const Sint64 image_size = (Sint64)width * height * 4;
        DiscardStream data;
        SDL_IOStream *stream;
        SDL_Surface *surface;
        bool result;

        if ((Uint64)image_size > SDL_SIZE_MAX - (size_t)&pixel) {
            SDLTest_Log("Skipping a %dx%d surface, it doesn't fit in the address space", width, height);
            continue;
        }

        /* Neither saving this format nor the stream read the pixels, so the test doesn't need the memory for them */
        surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_BGRA32, &pixel, width * 4);
        SDLTest_AssertCheck(surface != NULL, "Verify %dx%d surface is not NULL", width, height);
        if (surface == NULL) {
            return TEST_ABORTED;
        }

        stream = OpenDiscardStream(&data);
        result = SDL_SaveBMP_IO(surface, stream, true);
        SDLTest_AssertCheck(result == surfaces[i].saved, "Verify result from SDL_SaveBMP_IO with a %dx%d surface, expected: %i, got: %i", width, height, surfaces[i].saved, result);
        if (surfaces[i].saved) {
            const Sint64 expected = 14 + 124 + image_size;
            SDLTest_AssertCheck(data.size == expected, "Verify size of the file, expected: %" SDL_PRIs64 ", got: %" SDL_PRIs64, expected, data.size);
        }

        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that loading an incomplete BMP file sets an error message
 */
static int SDLCALL surface_testLoadBMPTruncated(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_INDEX8
    };
    static Uint8 buffer[14 + 124 + 256 * 4 + 4 * 4 * 4];
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        int size, file_size;
        int loaded = 0;
        int without_error = 0;
        int first_without_error = 0;
        SDL_IOStream *stream;
        bool result;
        SDL_Surface *surface = SDL_CreateSurface(3, 4, formats[i]);
        SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            SDL_CreateSurfacePalette(surface);
        }
        stream = SDL_IOFromMem(buffer, sizeof(buffer));
        result = SDL_SaveBMP_IO(surface, stream, false);
        SDLTest_AssertCheck(result == true, "Verify result from SDL_SaveBMP_IO, expected: true, got: %i", result);
        file_size = (int)SDL_TellIO(stream);
        SDL_CloseIO(stream);
        SDL_DestroySurface(surface);

        surface = SDL_LoadBMP_IO(SDL_IOFromConstMem(buffer, file_size), true);
        SDLTest_AssertCheck(surface != NULL, "Verify that the complete %s file of %d bytes can be loaded", name, file_size);
        SDL_DestroySurface(surface);

        for (size = 1; size < file_size; ++size) {
            SDL_ClearError();
            surface = SDL_LoadBMP_IO(SDL_IOFromConstMem(buffer, size), true);
            if (surface != NULL) {
                ++loaded;
                SDL_DestroySurface(surface);
            } else if (*SDL_GetError() == '\0') {
                if (without_error++ == 0) {
                    first_without_error = size;
                }
            }
        }
        SDLTest_AssertCheck(loaded == 0, "Verify that incomplete %s files can't be loaded, got: %d loaded files", name, loaded);
        SDLTest_AssertCheck(without_error == 0, "Verify that SDL_LoadBMP_IO sets an error for incomplete %s files, got: %d of %d files without an error, the first one has %d bytes",
                            name, without_error, file_size - 1, first_without_error);
    }

    return TEST_COMPLETED;
}

/* A JPEG file, each block of 8x8 samples of a component has a single value */
typedef struct {
    int width;
    int height;
    int num_components;     /* 1 for grayscale, 3 for YCbCr, 4 with another component that isn't a color */
    int h[4];               /* The sampling factors, a component with the largest ones has the full size of the image */
    int v[4];
} JPEGLayout;

static void GetJPEGSubsampling(const JPEGLayout *layout, int component, int *hs, int *vs)
{
    int i, max_h = 1, max_v = 1;

    for (i = 0; i < layout->num_components; ++i) {
        max_h = SDL_max(max_h, layout->h[i]);
        max_v = SDL_max(max_v, layout->v[i]);
    }
    *hs = max_h / layout->h[component];
    *vs = max_v / layout->v[component];
}

/* The value of a block, the neighbors of a block are very different */
static Uint8 GetJPEGBlock(int component, int block_x, int block_y)
{
    return (Uint8)(20 + component * 75 + block_x * 37 + block_y * 101);
}

/* The value of a component at a pixel of the image */
static Uint8 GetJPEGSample(const JPEGLayout *layout, int component, int x, int y)
{
    int hs, vs;

    if (component >= layout->num_components) {
        return 128; /* no color */
    }
    GetJPEGSubsampling(layout, component, &hs, &vs);
    return GetJPEGBlock(component, x / (8 * hs), y / (8 * vs));
}

typedef struct {
    SDL_IOStream *stream;
    Uint32 bits;
    int num_bits;
} JPEGBitWriter;

static void WriteJPEGBits(JPEGBitWriter *writer, int value, int num_bits)
{
    while (num_bits--) {
        writer->bits = (writer->bits << 1) | ((value >> num_bits) & 1);
        if (++writer->num_bits == 8) {
            SDL_WriteU8(writer->stream, (Uint8)writer->bits);
            if ((writer->bits & 0xFF) == 0xFF) {
                SDL_WriteU8(writer->stream, 0);
            }
            writer->num_bits = 0;
        }
    }
}

/**
 * Helper that creates a JPEG file, returns its size
 */
static int WriteJPEG(const JPEGLayout *layout, Uint8 *buffer, int buffer_size)
{
    SDL_IOStream *stream = SDL_IOFromMem(buffer, buffer_size);
    JPEGBitWriter writer;
    int dc[4] = { 0, 0, 0, 0 };
    int max_h = 1, max_v = 1;
    int i, x, y, mcu_x, mcu_y;
    int size;

    SDL_WriteU16BE(stream, 0xFFD8);     /* start of image */

    SDL_WriteU16BE(stream, 0xFFDB);     /* quantization table: all 8, so the first coefficient of a block is the average minus 128 */
    SDL_WriteU16BE(stream, 2 + 1 + 64);
    SDL_WriteU8(stream, 0);
    for (i = 0; i < 64; ++i) {
        SDL_WriteU8(stream, 8);
    }

    SDL_WriteU16BE(stream, 0xFFC0);     /* start of frame */
    SDL_WriteU16BE(stream, (Uint16)(8 + 3 * layout->num_components));
    SDL_WriteU8(stream, 8);
    SDL_WriteU16BE(stream, (Uint16)layout->height);
    SDL_WriteU16BE(stream, (Uint16)layout->width);
    SDL_WriteU8(stream, (Uint8)layout->num_components);
    for (i = 0; i < layout->num_components; ++i) {
        SDL_WriteU8(stream, (Uint8)(i + 1));
        SDL_WriteU8(stream, (Uint8)((layout->h[i] << 4) | layout->v[i]));
        SDL_WriteU8(stream, 0);
        max_h = SDL_max(max_h, layout->h[i]);
        max_v = SDL_max(max_v, layout->v[i]);
    }

    SDL_WriteU16BE(stream, 0xFFC4);     /* Huffman table for the first coefficient: 12 codes with 4 bits */
    SDL_WriteU16BE(stream, 2 + 1 + 16 + 12);
    SDL_WriteU8(stream, 0x00);
    for (i = 1; i <= 16; ++i) {
        SDL_WriteU8(stream, (i == 4) ? 12 : 0);
    }
    for (i = 0; i < 12; ++i) {
        SDL_WriteU8(stream, (Uint8)i);
    }

    SDL_WriteU16BE(stream, 0xFFC4);     /* Huffman table for the other coefficients: only "end of block" with 1 bit */
    SDL_WriteU16BE(stream, 2 + 1 + 16 + 1);
    SDL_WriteU8(stream, 0x10);
    for (i = 1; i <= 16; ++i) {
        SDL_WriteU8(stream, (i == 1) ? 1 : 0);
    }
    SDL_WriteU8(stream, 0x00);

    SDL_WriteU16BE(stream, 0xFFDA);     /* start of scan */
    SDL_WriteU16BE(stream, (Uint16)(6 + 2 * layout->num_components));
    SDL_WriteU8(stream, (Uint8)layout->num_components);
    for (i = 0; i < layout->num_components; ++i) {
        SDL_WriteU8(stream, (Uint8)(i + 1));
        SDL_WriteU8(stream, 0x00);
    }
    SDL_WriteU8(stream, 0);
    SDL_WriteU8(stream, 63);
    SDL_WriteU8(stream, 0);

    SDL_zero(writer);
    writer.stream = stream;
    for (mcu_y = 0; mcu_y * 8 * max_v < layout->height; ++mcu_y) {
        for (mcu_x = 0; mcu_x * 8 * max_h < layout->width; ++mcu_x) {
            for (i = 0; i < layout->num_components; ++i) {
                for (y = 0; y < layout->v[i]; ++y) {
                    for (x = 0; x < layout->h[i]; ++x) {
                        const int value = GetJPEGBlock(i, mcu_x * layout->h[i] + x, mcu_y * layout->v[i] + y) - 128;
                        const int diff = value - dc[i];
                        int num_bits = 0;
                        while (SDL_abs(diff) >> num_bits) {
                            ++num_bits;
                        }
                        WriteJPEGBits(&writer, num_bits, 4);
                        WriteJPEGBits(&writer, (diff >= 0) ? diff : (diff + (1 << num_bits) - 1), num_bits);
                        WriteJPEGBits(&writer, 0, 1);
                        dc[i] = value;
                    }
                }
            }
        }
    }
    WriteJPEGBits(&writer, 0x7F, 7);    /* padding */

    SDL_WriteU16BE(stream, 0xFFD9);     /* end of image */

    size = (int)SDL_TellIO(stream);
    SDLTest_AssertCheck(SDL_GetIOStatus(stream) == SDL_IO_STATUS_READY, "Verify that the JPEG file was written, %d bytes", size);
    SDL_CloseIO(stream);
    return size;
}

/**
 * Helper that checks the pixels of an image in a YUV format that was converted from a JPEG file
 */
static void CheckJPEGPixels(const JPEGLayout *layout, SDL_PixelFormat format, const Uint8 *pixels, int pitch, const char *description)
{
    int wrong[3] = { 0, 0, 0 };
    int i, x, y;

    for (y = 0; y < layout->height; ++y) {
        for (x = 0; x < layout->width; ++x) {
            const Uint8 *row = pixels + y * pitch;
            const Uint8 *chroma = pixels + layout->height * pitch;
            const Uint8 *sample[3];

            switch (format) {
            case SDL_PIXELFORMAT_NV12:
            case SDL_PIXELFORMAT_NV21:
                chroma += (y / 2) * (2 * ((pitch + 1) / 2)) + (x / 2) * 2;
                sample[0] = row + x;
                sample[1] = chroma + ((format == SDL_PIXELFORMAT_NV12) ? 0 : 1);
                sample[2] = chroma + ((format == SDL_PIXELFORMAT_NV12) ? 1 : 0);
                break;
            case SDL_PIXELFORMAT_IYUV:
                chroma += (y / 2) * ((pitch + 1) / 2) + (x / 2);
                sample[0] = row + x;
                sample[1] = chroma;
                sample[2] = chroma + ((layout->height + 1) / 2) * ((pitch + 1) / 2);
                break;
            case SDL_PIXELFORMAT_YUY2:
                sample[0] = row + x * 2;
                sample[1] = row + (x / 2) * 4 + 1;
                sample[2] = row + (x / 2) * 4 + 3;
                break;
            case SDL_PIXELFORMAT_YVYU:
                sample[0] = row + x * 2;
                sample[1] = row + (x / 2) * 4 + 3;
                sample[2] = row + (x / 2) * 4 + 1;
                break;
            case SDL_PIXELFORMAT_UYVY:
                sample[0] = row + x * 2 + 1;
                sample[1] = row + (x / 2) * 4 + 0;
                sample[2] = row + (x / 2) * 4 + 2;
                break;
            default:
                SDLTest_AssertCheck(false, "%s: format isn't supported by the test", description);
                return;
            }
            for (i = 0; i < 3; ++i) {
                /* Pixels with the same U and V are always in the same block */
                const int expected = GetJPEGSample(layout, i, x, y);
                if (SDL_abs(*sample[i] - expected) > 1) {
                    if (wrong[i]++ == 0) {
                        SDLTest_Log("%s: %c of pixel %d,%d is %d, expected %d", description, "YUV"[i], x, y, *sample[i], expected);
                    }
                }
            }
        }
    }
    SDLTest_AssertCheck(wrong[0] == 0 && wrong[1] == 0 && wrong[2] == 0, "%s: verify pixels, expected: 0,0,0 wrong values for Y,U,V, got: %d,%d,%d",
                        description, wrong[0], wrong[1], wrong[2]);
}

/* Memory functions that check whether this thread writes past the end of its memory blocks */
#define GUARD_SIZE 16384
static SDL_ThreadID guard_thread;
static int damaged_guards;
static struct {
    Uint8 *mem;
    size_t size;
} guarded_blocks[32];

static void *SDLCALL GuardMalloc(size_t size)
{
    int i;

    if (SDL_GetCurrentThreadID() == guard_thread) {
        for (i = 0; i < SDL_arraysize(guarded_blocks); ++i) {
            if (!guarded_blocks[i].mem) {
                Uint8 *mem = (Uint8 *)original_malloc(size + GUARD_SIZE);
                if (mem) {
                    SDL_memset(mem + size, 0xA5, GUARD_SIZE);
                    guarded_blocks[i].mem = mem;
                    guarded_blocks[i].size = size;
                }
                return mem;
            }
        }
    }
    return original_malloc(size);
}

static void *SDLCALL GuardCalloc(size_t nmemb, size_t size)
{
    void *mem = GuardMalloc(nmemb * size);
    if (mem) {
        SDL_memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL GuardFree(void *mem)
{
    int i, j;

    if (mem && SDL_GetCurrentThreadID() == guard_thread) {
        for (i = 0; i < SDL_arraysize(guarded_blocks); ++i) {
            if (guarded_blocks[i].mem == mem) {
                for (j = 0; j < GUARD_SIZE; ++j) {
                    if (guarded_blocks[i].mem[guarded_blocks[i].size + j] != 0xA5) {
                        ++damaged_guards;
                        break;
                    }
                }
                guarded_blocks[i].mem = NULL;
                break;
            }
        }
    }
    original_free(mem);
}

static void *SDLCALL GuardRealloc(void *mem, size_t size)
{
    int i;

    if (!mem) {
        return GuardMalloc(size);
    }
    if (SDL_GetCurrentThreadID() == guard_thread) {
        for (i = 0; i < SDL_arraysize(guarded_blocks); ++i) {
            if (guarded_blocks[i].mem == mem) {
                void *newmem = GuardMalloc(size);
                if (newmem) {
                    SDL_memcpy(newmem, mem, SDL_min(size, guarded_blocks[i].size));
                    GuardFree(mem);
                }
                return newmem;
            }
        }
    }
    return original_realloc(mem, size);
}

static void BeginMemoryGuards(void)
{
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    guard_thread = SDL_GetCurrentThreadID();
    damaged_guards = 0;
    SDL_zeroa(guarded_blocks);
    SDL_SetMemoryFunctions(GuardMalloc, GuardCalloc, GuardRealloc, GuardFree);
}

/* Blocks that are still allocated can be checked with GuardFree() */
static void EndMemoryGuards(void)
{
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
}

static Uint8 jpeg_buffer[65536];

/**
 * Helper that converts an MJPG image to a YUV format with padding after each row, and checks the pixels and all writes to memory
 */
static void CheckMJPGConversion(const JPEGLayout *layout, SDL_PixelFormat format, int padding)
{
    const bool packed = (format == SDL_PIXELFORMAT_YUY2 || format == SDL_PIXELFORMAT_UYVY || format == SDL_PIXELFORMAT_YVYU);
    const int pitch = (packed ? ((layout->width + 1) / 2) * 4 : layout->width) + padding;
    const int chroma_size = packed ? 0 : 2 * ((pitch + 1) / 2) * ((layout->height + 1) / 2);
    const int jpeg_size = WriteJPEG(layout, jpeg_buffer, sizeof(jpeg_buffer));
    char description[128];
    Uint8 *pixels;
    bool result = false;

    (void)SDL_snprintf(description, sizeof(description), "%dx%d JPEG with %d components, sampling %dx%d,%dx%d,%dx%d to %s with pitch %d",
                       layout->width, layout->height, layout->num_components,
                       layout->h[0], layout->v[0], layout->h[1], layout->v[1], layout->h[2], layout->v[2],
                       SDL_GetPixelFormatName(format), pitch);

    BeginMemoryGuards();
    pixels = (Uint8 *)SDL_calloc(1, layout->height * pitch + chroma_size);
    if (pixels) {
        /* Conversions between YUV formats need the same colorspace on both sides */
        result = SDL_ConvertPixelsAndColorspace(layout->width, layout->height,
                                                SDL_PIXELFORMAT_MJPG, SDL_COLORSPACE_JPEG, 0, jpeg_buffer, jpeg_size,
                                                format, SDL_COLORSPACE_JPEG, 0, pixels, pitch);
    }
    EndMemoryGuards();
    SDLTest_AssertCheck(result == true, "%s: verify result from SDL_ConvertPixelsAndColorspace, expected: true, got: %i, %s", description, result, SDL_GetError());
    if (result) {
        CheckJPEGPixels(layout, format, pixels, pitch, description);
    }

    GuardFree(pixels);
    SDLTest_AssertCheck(damaged_guards == 0, "%s: verify memory, expected: 0 blocks with writes past their end, got: %d", description, damaged_guards);
}

/**
 * Tests converting MJPG images to packed YUV formats
 */
static int SDLCALL surface_testConvertMJPGToPacked(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21, SDL_PIXELFORMAT_IYUV,
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU
    };
    static const JPEGLayout layouts[] = {
        { 64, 48, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 64, 48, 3, { 2, 1, 1 }, { 1, 1, 1 } },
        { 64, 48, 1, { 1 }, { 1 } },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(layouts); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            CheckMJPGConversion(&layouts[i], formats[j], 0);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests converting MJPG images with a width that isn't a multiple of the block size
 */
static int SDLCALL surface_testConvertMJPGWidth(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YUY2
    };
    static const JPEGLayout layouts[] = {
        { 432, 240, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 424, 240, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 424, 240, 3, { 2, 1, 1 }, { 1, 1, 1 } },
        { 34, 30, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 34, 30, 3, { 2, 1, 1 }, { 1, 1, 1 } },
        { 34, 30, 3, { 1, 1, 1 }, { 1, 1, 1 } },
        { 34, 30, 1, { 1 }, { 1 } },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(layouts); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            CheckMJPGConversion(&layouts[i], formats[j], 0);
            CheckMJPGConversion(&layouts[i], formats[j], 8);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests converting MJPG images with all kinds of chroma subsampling
 */
static int SDLCALL surface_testConvertMJPGSubsampling(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YUY2
    };
    static const JPEGLayout samplings[] = {
        /* 4:2:0, 4:2:2, 4:4:4, 4:4:0 */
        { 0, 0, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 0, 0, 3, { 2, 1, 1 }, { 1, 1, 1 } },
        { 0, 0, 3, { 1, 1, 1 }, { 1, 1, 1 } },
        { 0, 0, 3, { 1, 1, 1 }, { 2, 1, 1 } },
        /* 4:1:1, 4:1:0 and other high ratios */
        { 0, 0, 3, { 4, 1, 1 }, { 1, 1, 1 } },
        { 0, 0, 3, { 4, 1, 1 }, { 2, 1, 1 } },
        { 0, 0, 3, { 1, 1, 1 }, { 4, 1, 1 } },
        { 0, 0, 3, { 3, 1, 1 }, { 1, 1, 1 } },
        { 0, 0, 3, { 1, 1, 1 }, { 3, 1, 1 } },
        /* Not all chroma planes have the same size */
        { 0, 0, 3, { 2, 1, 2 }, { 2, 2, 1 } },
        { 0, 0, 3, { 4, 1, 2 }, { 1, 1, 1 } },
        /* The luma plane is smaller than the image */
        { 0, 0, 3, { 1, 2, 2 }, { 1, 2, 2 } },
        { 0, 0, 3, { 1, 2, 1 }, { 1, 1, 2 } },
        { 0, 0, 3, { 1, 4, 1 }, { 1, 1, 1 } },
        { 0, 0, 3, { 1, 3, 1 }, { 1, 1, 1 } },
        /* The sampling factors don't matter without chroma */
        { 0, 0, 1, { 1 }, { 1 } },
    };
    static const SDL_Point sizes[] = {
        { 96, 96 }, { 50, 38 }, { 2, 2 }
    };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(samplings); ++i) {
        for (j = 0; j < SDL_arraysize(sizes); ++j) {
            JPEGLayout layout = samplings[i];
            layout.width = sizes[j].x;
            layout.height = sizes[j].y;
            for (k = 0; k < SDL_arraysize(formats); ++k) {
                CheckMJPGConversion(&layout, formats[k], 0);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Helper that adds an Adobe marker with a color transform to a JPEG file, returns the new size
 */
static int AddAdobeMarker(Uint8 *buffer, int size, Uint8 transform)
{
    static const Uint8 marker[] = {
        0xFF, 0xEE, 0, 14, 'A', 'd', 'o', 'b', 'e', 0, 100, 0, 0, 0, 0
    };

    /* It's right after the start of the image */
    SDL_memmove(buffer + 2 + sizeof(marker) + 1, buffer + 2, size - 2);
    SDL_memcpy(buffer + 2, marker, sizeof(marker));
    buffer[2 + sizeof(marker)] = transform;
    return size + (int)sizeof(marker) + 1;
}

/**
 * Tests that MJPG images with other colors than YCbCr aren't converted to YUV formats with wrong colors
 */
static int SDLCALL surface_testConvertMJPGColorTransform(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YUY2
    };
    static const JPEGLayout ycbcr = { 16, 16, 3, { 1, 1, 1 }, { 1, 1, 1 } };
    static const JPEGLayout four_components = { 16, 16, 4, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } };
    static const struct {
        const char *name;
        const JPEGLayout *layout;
        Uint8 transform;
        bool converted;
    } images[] = {
        { "RGB", &ycbcr, 0, false },
        { "YCbCr", &ycbcr, 1, true },
        { "CMYK", &four_components, 0, false },
        { "YCCK", &four_components, 2, false }
    };
    static Uint8 pixels[16 * 16 * 4];
    int i, j;

    for (i = 0; i < SDL_arraysize(images); ++i) {
        const int size = AddAdobeMarker(jpeg_buffer, WriteJPEG(images[i].layout, jpeg_buffer, sizeof(jpeg_buffer) - 64), images[i].transform);
        bool result;

        for (j = 0; j < SDL_arraysize(formats); ++j) {
            SDL_ClearError();
            result = SDL_ConvertPixelsAndColorspace(16, 16, SDL_PIXELFORMAT_MJPG, SDL_COLORSPACE_JPEG, 0, jpeg_buffer, size,
                                                    formats[j], SDL_COLORSPACE_JPEG, 0, pixels, (formats[j] == SDL_PIXELFORMAT_YUY2) ? 32 : 16);
            SDLTest_AssertCheck(result == images[i].converted, "Convert a JPEG with %s colors to %s, expected: %d, got: %d", images[i].name,
                                SDL_GetPixelFormatName(formats[j]), images[i].converted, result);
            SDLTest_AssertCheck(result || *SDL_GetError(), "Verify that there is an error message, got: '%s'", SDL_GetError());
        }

        /* All of them can be converted to RGB */
        result = SDL_ConvertPixels(16, 16, SDL_PIXELFORMAT_MJPG, jpeg_buffer, size, SDL_PIXELFORMAT_RGB24, pixels, 16 * 3);
        SDLTest_AssertCheck(result == true, "Convert a JPEG with %s colors to RGB24, expected: true, got: %i, %s", images[i].name, result, SDL_GetError());
        if (images[i].layout == &four_components && images[i].transform == 0) {
            /* The four components are stored inverted, so the colors are multiplied by the last one */
            const int r = GetJPEGBlock(0, 0, 0) * GetJPEGBlock(3, 0, 0) / 255;
            const int g = GetJPEGBlock(1, 0, 0) * GetJPEGBlock(3, 0, 0) / 255;
            const int b = GetJPEGBlock(2, 0, 0) * GetJPEGBlock(3, 0, 0) / 255;
            SDLTest_AssertCheck(SDL_abs(pixels[0] - r) <= 2 && SDL_abs(pixels[1] - g) <= 2 && SDL_abs(pixels[2] - b) <= 2,
                                "Verify first pixel, expected: %d,%d,%d, got: %d,%d,%d", r, g, b, pixels[0], pixels[1], pixels[2]);
        }
    }

    /* Without the marker the first three components are YCbCr and the last one is ignored, like in a conversion to RGB */
    for (j = 0; j < SDL_arraysize(formats); ++j) {
        CheckMJPGConversion(&four_components, formats[j], 0);
    }

    return TEST_COMPLETED;
}

/**
 * Tests converting MJPG images to planar formats with an odd pitch
 */
static int SDLCALL surface_testConvertMJPGOddPitch(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YUY2
    };
    static const JPEGLayout layouts[] = {
        { 32, 32, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 33, 17, 3, { 2, 1, 1 }, { 2, 1, 1 } },
        { 33, 17, 1, { 1 }, { 1 } },
        { 1, 1, 3, { 2, 1, 1 }, { 2, 1, 1 } },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(layouts); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            CheckMJPGConversion(&layouts[i], formats[j], 0);
            if (formats[j] != SDL_PIXELFORMAT_YUY2) {
                CheckMJPGConversion(&layouts[i], formats[j], 1);
            }
        }
    }

    return TEST_COMPLETED;
}

/* A stream with the first bytes of a file, reading more returns 0 and the given status */
typedef struct {
    const Uint8 *data;
    size_t size;
    size_t position;
    SDL_IOStatus end_status;
} IncompleteStream;

static Sint64 SDLCALL IncompleteStreamSeek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    IncompleteStream *data = (IncompleteStream *)userdata;
    if (whence == SDL_IO_SEEK_CUR) {
        offset += data->position;
    } else if (whence == SDL_IO_SEEK_END) {
        offset += data->size;
    }
    data->position = (size_t)SDL_clamp(offset, 0, (Sint64)data->size);
    return data->position;
}

static size_t SDLCALL IncompleteStreamRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    IncompleteStream *data = (IncompleteStream *)userdata;
    size = SDL_min(size, data->size - data->position);
    if (size == 0) {
        *status = data->end_status;
        return 0;
    }
    SDL_memcpy(ptr, data->data + data->position, size);
    data->position += size;
    return size;
}

/* This is used by a thread that may never end */
static struct {
    SDL_Semaphore *done;
    int file_size;
    SDL_IOStatus end_status;
    int size;
    int wrong_results;
    int without_error;
} incomplete_jpegs;

static int SDLCALL LoadIncompleteJPEGs(void *arg)
{
    static const SDL_IOStatus end_statuses[] = {
        SDL_IO_STATUS_EOF, SDL_IO_STATUS_ERROR, SDL_IO_STATUS_NOT_READY
    };
    int i;

    for (i = 0; i < SDL_arraysize(end_statuses); ++i) {
        incomplete_jpegs.end_status = end_statuses[i];
        for (incomplete_jpegs.size = 0; incomplete_jpegs.size <= incomplete_jpegs.file_size; ++incomplete_jpegs.size) {
            SDL_IOStreamInterface iface;
            IncompleteStream data;
            SDL_Surface *surface;

            SDL_INIT_INTERFACE(&iface);
            iface.seek = IncompleteStreamSeek;
            iface.read = IncompleteStreamRead;
            data.data = jpeg_buffer;
            data.size = incomplete_jpegs.size;
            data.position = 0;
            data.end_status = end_statuses[i];
            surface = SDL_LoadJPG_IO(SDL_OpenIO(&iface, &data), true);
            if ((surface != NULL) != (incomplete_jpegs.size == incomplete_jpegs.file_size)) {
                ++incomplete_jpegs.wrong_results;
            }
            if (surface == NULL && *SDL_GetError() == '\0') {
                ++incomplete_jpegs.without_error;
            }
            SDL_DestroySurface(surface);
        }
    }

    if (incomplete_jpegs.done != NULL) {
        SDL_SignalSemaphore(incomplete_jpegs.done);
    }
    return 0;
}

/**
 * Tests that loading a JPEG file ends if its stream fails
 */
static int SDLCALL surface_testLoadJPGReadError(void *arg)
{
    static const JPEGLayout layout = { 24, 24, 3, { 2, 1, 1 }, { 2, 1, 1 } };
    SDL_Thread *thread = NULL;

    SDL_zero(incomplete_jpegs);
    incomplete_jpegs.file_size = WriteJPEG(&layout, jpeg_buffer, sizeof(jpeg_buffer));
    incomplete_jpegs.done = SDL_CreateSemaphore(0);
    if (incomplete_jpegs.done != NULL) {
        thread = SDL_CreateThread(LoadIncompleteJPEGs, "LoadJPG", NULL);
    }
    if (thread == NULL) {
        SDLTest_Log("Can't create a thread, an error would block this test: %s", SDL_GetError());
        LoadIncompleteJPEGs(NULL);
    } else if (!SDL_WaitSemaphoreTimeout(incomplete_jpegs.done, 10000)) {
        SDLTest_AssertCheck(false, "SDL_LoadJPG_IO didn't return in time, read %d of %d bytes and then status %d", incomplete_jpegs.size, incomplete_jpegs.file_size, (int)incomplete_jpegs.end_status);
        SDL_DetachThread(thread);
        return TEST_COMPLETED;
    }
    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(incomplete_jpegs.done);

    SDLTest_AssertCheck(incomplete_jpegs.wrong_results == 0, "Verify that only the complete file can be loaded, expected: 0 wrong results, got: %d", incomplete_jpegs.wrong_results);
    SDLTest_AssertCheck(incomplete_jpegs.without_error == 0, "Verify that SDL_LoadJPG_IO sets an error, expected: 0 failed calls without an error, got: %d", incomplete_jpegs.without_error);

    return TEST_COMPLETED;
}

/**
 * Tests loading progressive JPEG files
 */
static int SDLCALL surface_testLoadJPGProgressive(void *arg)
{
    /* A grayscale image with 24x24 pixels, made with cjpeg */
    static const Uint8 baseline[] = {
        0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
        0xff, 0xdb, 0x00, 0x43, 0x00, 0x10, 0x0b, 0x0c, 0x0e, 0x0c, 0x0a, 0x10, 0x0e, 0x0d, 0x0e, 0x12, 0x11, 0x10, 0x13, 0x18,
        0x28, 0x1a, 0x18, 0x16, 0x16, 0x18, 0x31, 0x23, 0x25, 0x1d, 0x28, 0x3a, 0x33, 0x3d, 0x3c, 0x39, 0x33, 0x38, 0x37, 0x40,
        0x48, 0x5c, 0x4e, 0x40, 0x44, 0x57, 0x45, 0x37, 0x38, 0x50, 0x6d, 0x51, 0x57, 0x5f, 0x62, 0x67, 0x68, 0x67, 0x3e, 0x4d,
        0x71, 0x79, 0x70, 0x64, 0x78, 0x5c, 0x65, 0x67, 0x63, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x18, 0x00, 0x18, 0x01, 0x01,
        0x11, 0x00, 0xff, 0xc4, 0x00, 0x18, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x04, 0x05, 0x06, 0x01, 0x02, 0xff, 0xc4, 0x00, 0x24, 0x10, 0x00, 0x02, 0x01, 0x03, 0x02, 0x06, 0x03,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x00, 0x11, 0x21, 0x04, 0x05, 0x12, 0x13, 0x31,
        0x32, 0x41, 0x81, 0x61, 0x71, 0x91, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00, 0x42, 0x88, 0x66, 0x65,
        0x8e, 0x3c, 0xb1, 0x3e, 0x29, 0xac, 0x7b, 0x72, 0xac, 0x5c, 0x2c, 0xec, 0x5b, 0xf2, 0xb8, 0x3a, 0x73, 0xa7, 0x37, 0x3d,
        0xa7, 0xa5, 0xe8, 0x4d, 0x9e, 0xd1, 0xee, 0x30, 0x99, 0x30, 0x09, 0x2b, 0xec, 0x8b, 0x0a, 0xa7, 0x3a, 0x72, 0x5f, 0x88,
        0x0c, 0x50, 0x5b, 0xba, 0x81, 0x0c, 0x61, 0x7b, 0x8b, 0x5e, 0xde, 0xaa, 0x6d, 0x4f, 0x33, 0x03, 0xef, 0x34, 0xce, 0x1d,
        0xd7, 0x5b, 0x1c, 0x62, 0x2e, 0x7b, 0x1b, 0x62, 0xe4, 0x03, 0xd7, 0xe4, 0xe6, 0xb0, 0xcb, 0x23, 0x39, 0x79, 0x9c, 0xbb,
        0x1f, 0x35, 0xff, 0xd9,
    };
    /* The same image, made from the first one with jpegtran -progressive, which doesn't change any pixels */
    static const Uint8 progressive[] = {
        0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
        0xff, 0xdb, 0x00, 0x43, 0x00, 0x10, 0x0b, 0x0c, 0x0e, 0x0c, 0x0a, 0x10, 0x0e, 0x0d, 0x0e, 0x12, 0x11, 0x10, 0x13, 0x18,
        0x28, 0x1a, 0x18, 0x16, 0x16, 0x18, 0x31, 0x23, 0x25, 0x1d, 0x28, 0x3a, 0x33, 0x3d, 0x3c, 0x39, 0x33, 0x38, 0x37, 0x40,
        0x48, 0x5c, 0x4e, 0x40, 0x44, 0x57, 0x45, 0x37, 0x38, 0x50, 0x6d, 0x51, 0x57, 0x5f, 0x62, 0x67, 0x68, 0x67, 0x3e, 0x4d,
        0x71, 0x79, 0x70, 0x64, 0x78, 0x5c, 0x65, 0x67, 0x63, 0xff, 0xc2, 0x00, 0x0b, 0x08, 0x00, 0x18, 0x00, 0x18, 0x01, 0x01,
        0x11, 0x00, 0xff, 0xc4, 0x00, 0x17, 0x00, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01, 0x03, 0x04, 0x05, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x82, 0xa0, 0x9d,
        0x44, 0x66, 0xd4, 0x3f, 0xff, 0xc4, 0x00, 0x1b, 0x10, 0x00, 0x02, 0x02, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x12, 0x02, 0x21, 0x31, 0x11, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00,
        0x01, 0x05, 0x02, 0xe8, 0xa3, 0xd5, 0x6a, 0x43, 0xa9, 0x2a, 0x4b, 0xce, 0x8a, 0x5c, 0xd2, 0xf5, 0x9f, 0xff, 0xc4, 0x00,
        0x18, 0x10, 0x00, 0x03, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x10,
        0x11, 0x00, 0x21, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x06, 0x3f, 0x02, 0x81, 0x8a, 0x82, 0x97, 0x77, 0x7f, 0xff,
        0xc4, 0x00, 0x1a, 0x10, 0x00, 0x03, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x11, 0x31, 0x21, 0x91, 0xa1, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x21, 0x4a, 0xd6, 0x82,
        0x14, 0x36, 0xe9, 0xd0, 0x78, 0x23, 0x54, 0x5c, 0xb6, 0x88, 0x73, 0x04, 0xa3, 0xaf, 0x59, 0xff, 0xda, 0x00, 0x08, 0x01,
        0x01, 0x00, 0x00, 0x00, 0x10, 0x56, 0xff, 0x00, 0xff, 0xc4, 0x00, 0x1d, 0x10, 0x01, 0x00, 0x02, 0x02, 0x02, 0x03, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x11, 0x21, 0x31, 0x41, 0x81, 0x61, 0x71, 0x91, 0xff,
        0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x10, 0x7c, 0x81, 0x3c, 0x4b, 0x49, 0x7c, 0x45, 0x2b, 0x76, 0xd5, 0xca,
        0x2b, 0x01, 0x5e, 0xc9, 0x44, 0x53, 0x51, 0x88, 0x40, 0x6c, 0xb5, 0x75, 0x16, 0x87, 0xbc, 0xc1, 0x97, 0xab, 0x16, 0x83,
        0xbf, 0x2e, 0x62, 0xcb, 0x5b, 0x99, 0xff, 0xd9,
    };
    /* The same with a restart marker after every 3 blocks */
    static const Uint8 progressive_restart[] = {
        0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
        0xff, 0xdb, 0x00, 0x43, 0x00, 0x10, 0x0b, 0x0c, 0x0e, 0x0c, 0x0a, 0x10, 0x0e, 0x0d, 0x0e, 0x12, 0x11, 0x10, 0x13, 0x18,
        0x28, 0x1a, 0x18, 0x16, 0x16, 0x18, 0x31, 0x23, 0x25, 0x1d, 0x28, 0x3a, 0x33, 0x3d, 0x3c, 0x39, 0x33, 0x38, 0x37, 0x40,
        0x48, 0x5c, 0x4e, 0x40, 0x44, 0x57, 0x45, 0x37, 0x38, 0x50, 0x6d, 0x51, 0x57, 0x5f, 0x62, 0x67, 0x68, 0x67, 0x3e, 0x4d,
        0x71, 0x79, 0x70, 0x64, 0x78, 0x5c, 0x65, 0x67, 0x63, 0xff, 0xc2, 0x00, 0x0b, 0x08, 0x00, 0x18, 0x00, 0x18, 0x01, 0x01,
        0x11, 0x00, 0xff, 0xc4, 0x00, 0x17, 0x00, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x04, 0x01, 0x05, 0x03, 0xff, 0xdd, 0x00, 0x04, 0x00, 0x03, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00,
        0x00, 0x00, 0x01, 0x02, 0xa7, 0xff, 0xd0, 0x1e, 0xa7, 0x0f, 0xff, 0xd1, 0xce, 0x54, 0xff, 0xc4, 0x00, 0x1b, 0x10, 0x00,
        0x02, 0x02, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x12, 0x02,
        0x21, 0x31, 0x11, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x05, 0x02, 0xe8, 0xa3, 0xd5, 0x6a, 0x7f, 0xff, 0xd0,
        0x87, 0x52, 0x54, 0x97, 0x9f, 0xff, 0xd1, 0xe8, 0xa5, 0xcd, 0x2f, 0x59, 0xff, 0xc4, 0x00, 0x18, 0x10, 0x00, 0x03, 0x01,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x11, 0x10, 0x21, 0xff, 0xda,
        0x00, 0x08, 0x01, 0x01, 0x00, 0x06, 0x3f, 0x02, 0x8b, 0x7f, 0xff, 0xd0, 0x57, 0x11, 0xff, 0xd1, 0x25, 0x3a, 0x7f, 0xff,
        0xc4, 0x00, 0x1a, 0x10, 0x00, 0x03, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x11, 0x31, 0x21, 0x91, 0xa1, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x21, 0x4a, 0xd6, 0x82,
        0x14, 0x36, 0xe9, 0xd0, 0x7f, 0xff, 0xd0, 0xf0, 0x46, 0xa8, 0xb9, 0x6d, 0x3f, 0xff, 0xd1, 0x43, 0x98, 0x25, 0x1d, 0x7a,
        0xcf, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x10, 0x5f, 0xff, 0xd0, 0xbf, 0xff, 0xd1, 0xbf, 0xff, 0xc4,
        0x00, 0x1d, 0x10, 0x01, 0x00, 0x02, 0x02, 0x02, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x11, 0x21, 0x31, 0x41, 0x81, 0x61, 0x71, 0x91, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x10, 0x7c,
        0x81, 0x3c, 0x4b, 0x49, 0x7c, 0x45, 0x2b, 0x76, 0xd5, 0xcf, 0xff, 0xd0, 0xa2, 0xb0, 0x15, 0xec, 0x94, 0x45, 0x35, 0x18,
        0x84, 0x06, 0xcb, 0x57, 0x53, 0xff, 0xd1, 0x5a, 0x1e, 0xf3, 0x06, 0x5e, 0xac, 0x5a, 0x0e, 0xfc, 0xb9, 0x8b, 0x2d, 0x6e,
        0x67, 0xff, 0xd9,
    };
    static const struct {
        const char *name;
        const Uint8 *data;
        size_t size;
    } files[] = {
        { "progressive", progressive, sizeof(progressive) },
        { "progressive with restart markers", progressive_restart, sizeof(progressive_restart) },
    };
    SDL_Surface *expected;
    int i;

    expected = SDL_LoadJPG_IO(SDL_IOFromConstMem(baseline, sizeof(baseline)), true);
    SDLTest_AssertCheck(expected != NULL, "Verify that the baseline JPEG file can be loaded, %s", SDL_GetError());
    if (expected == NULL) {
        return TEST_ABORTED;
    }
    SDLTest_AssertCheck(expected->w == 24 && expected->h == 24, "Verify size, expected: 24x24, got: %dx%d", expected->w, expected->h);

    for (i = 0; i < SDL_arraysize(files); ++i) {
        SDL_Surface *surface = SDL_LoadJPG_IO(SDL_IOFromConstMem(files[i].data, files[i].size), true);
        SDLTest_AssertCheck(surface != NULL, "Verify that the %s JPEG file can be loaded, %s", files[i].name, SDL_GetError());
        if (surface != NULL) {
            const int ret = SDLTest_CompareSurfaces(surface, expected, 0);
            SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces for the %s and the baseline file, expected: 0, got: %i", files[i].name, ret);
            SDL_DestroySurface(surface);
        }
    }
    SDL_DestroySurface(expected);

    return TEST_COMPLETED;
}

/**
 * Tests that SDL_SavePNG_IO fails if the stream can't take the whole file
 */
static int SDLCALL surface_testSavePNGWriteError(void *arg)
{
    static Uint8 buffer[1024];
    SDL_Surface *surface;
    SDL_Surface *loaded;
    SDL_IOStream *stream;
    bool result;
    int size, needed;
    int saved = 0;
    int saved_and_closed = 0;

    surface = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGB24);
    SDLTest_AssertCheck(surface != NULL, "Verify surface is not NULL");
    if (surface == NULL) {
        return TEST_ABORTED;
    }

    stream = SDL_IOFromMem(buffer, sizeof(buffer));
    result = SDL_SavePNG_IO(surface, stream, false);
    needed = (int)SDL_TellIO(stream);
    SDL_CloseIO(stream);
    SDLTest_AssertCheck(result == true, "Verify result from SDL_SavePNG_IO with enough space, expected: true, got: %i", result);

    /* Let the stream run full at each possible position */
    for (size = 1; size < needed; ++size) {
        stream = SDL_IOFromMem(buffer, size);
        if (SDL_SavePNG_IO(surface, stream, false)) {
            ++saved;
        }
        SDL_CloseIO(stream);
        if (SDL_SavePNG_IO(surface, SDL_IOFromMem(buffer, size), true)) {
            ++saved_and_closed;
        }
    }
    SDLTest_AssertCheck(saved == 0, "Verify that saving to a stream with less than %d bytes fails, expected: 0 successful calls, got: %d", needed, saved);
    SDLTest_AssertCheck(saved_and_closed == 0, "Verify that saving to a stream with less than %d bytes and closing it fails, expected: 0 successful calls, got: %d", needed, saved_and_closed);

    /* The file fits exactly */
    result = SDL_SavePNG_IO(surface, SDL_IOFromMem(buffer, needed), true);
    SDLTest_AssertCheck(result == true, "Verify result from SDL_SavePNG_IO to a stream with %d bytes, expected: true, got: %i", needed, result);
    loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(buffer, needed), true);
    SDLTest_AssertCheck(loaded != NULL, "Verify that the saved file can be loaded");

    SDL_DestroySurface(loaded);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper that saves a surface as PNG to memory and loads it
 */
static SDL_Surface *SaveAndLoadPNG(SDL_Surface *surface)
{
    SDL_Surface *loaded = NULL;
    SDL_IOStream *stream = SDL_IOFromDynamicMem();
    const bool result = SDL_SavePNG_IO(surface, stream, false);

    SDLTest_AssertCheck(result == true, "Verify result from SDL_SavePNG_IO with a %s surface, expected: true, got: %i, %s", SDL_GetPixelFormatName(surface->format), result, SDL_GetError());
    if (result) {
        SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);
        loaded = SDL_LoadPNG_IO(stream, false);
        SDLTest_AssertCheck(loaded != NULL, "Verify result from SDL_LoadPNG_IO is not NULL");
    }
    SDL_CloseIO(stream);
    return loaded;
}

/**
 * Tests loading PNG files with a palette that has less than 256 colors
 */
static int SDLCALL surface_testLoadPNGSmallPalette(void *arg)
{
    static const struct {
        int ncolors;
        int num_transparent;    /* The number of transparent colors at the start of the palette */
        int num_translucent;    /* The number of translucent colors after them */
        bool colorkey;
        SDL_BlendMode blend_mode;
    } palettes[] = {
        { 2, 0, 0, false, SDL_BLENDMODE_NONE },
        { 16, 0, 0, false, SDL_BLENDMODE_NONE },
        { 254, 0, 0, false, SDL_BLENDMODE_NONE },
        { 255, 0, 0, false, SDL_BLENDMODE_NONE },
        { 256, 0, 0, false, SDL_BLENDMODE_NONE },
        /* These still have transparent pixels */
        { 16, 1, 0, true, SDL_BLENDMODE_NONE },
        { 16, 2, 0, false, SDL_BLENDMODE_BLEND },
        { 16, 0, 1, false, SDL_BLENDMODE_BLEND },
        { 256, 1, 0, true, SDL_BLENDMODE_NONE },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(palettes); ++i) {
        const int ncolors = palettes[i].ncolors;
        SDL_Color colors[256];
        SDL_Palette *palette;
        SDL_Surface *surface;
        SDL_Surface *loaded;
        SDL_BlendMode blend_mode = SDL_BLENDMODE_INVALID;
        Uint32 key = 0;
        bool colorkey;
        int wrong_colors = 0;

        /* Unused colors are opaque white */
        SDL_memset(colors, 0xFF, sizeof(colors));
        for (j = 0; j < ncolors; ++j) {
            colors[j].r = (Uint8)j;
            colors[j].g = (Uint8)(j * 7);
            colors[j].b = (Uint8)(j * 13);
            if (j < palettes[i].num_transparent) {
                colors[j].a = SDL_ALPHA_TRANSPARENT;
            } else if (j < palettes[i].num_transparent + palettes[i].num_translucent) {
                colors[j].a = 100;
            }
        }

        surface = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(surface != NULL, "Verify surface is not NULL");
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        palette = SDL_CreatePalette(ncolors);
        SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
        CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, ncolors));
        CHECK_FUNC(SDL_SetSurfacePalette, (surface, palette));
        SDL_DestroyPalette(palette);

        loaded = SaveAndLoadPNG(surface);
        SDL_DestroySurface(surface);
        if (loaded == NULL) {
            continue;
        }

        CHECK_FUNC(SDL_GetSurfaceBlendMode, (loaded, &blend_mode));
        SDLTest_AssertCheck(blend_mode == palettes[i].blend_mode, "%d colors, %d transparent, %d translucent: verify blend mode, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32,
                            ncolors, palettes[i].num_transparent, palettes[i].num_translucent, palettes[i].blend_mode, blend_mode);
        colorkey = SDL_SurfaceHasColorKey(loaded);
        SDLTest_AssertCheck(colorkey == palettes[i].colorkey, "%d colors, %d transparent, %d translucent: verify that there is a colorkey, expected: %i, got: %i",
                            ncolors, palettes[i].num_transparent, palettes[i].num_translucent, palettes[i].colorkey, colorkey);
        if (colorkey) {
            CHECK_FUNC(SDL_GetSurfaceColorKey, (loaded, &key));
            SDLTest_AssertCheck(key == 0, "Verify colorkey, expected: 0, got: %" SDL_PRIu32, key);
        }

        palette = SDL_GetSurfacePalette(loaded);
        SDLTest_AssertCheck(palette != NULL && palette->ncolors == 256, "Verify that the loaded surface has a palette with 256 colors");
        if (palette != NULL) {
            for (j = 0; j < palette->ncolors; ++j) {
                const SDL_Color *color = &palette->colors[j];
                if (SDL_memcmp(color, &colors[j], sizeof(*color)) != 0) {
                    if (wrong_colors++ == 0) {
                        SDLTest_Log("Color %d is %d,%d,%d,%d, expected %d,%d,%d,%d", j, color->r, color->g, color->b, color->a, colors[j].r, colors[j].g, colors[j].b, colors[j].a);
                    }
                }
            }
        }
        SDLTest_AssertCheck(wrong_colors == 0, "%d colors: verify palette, expected: 0 wrong colors, got: %d", ncolors, wrong_colors);

        SDL_DestroySurface(loaded);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the data after an image in a stream can be read after loading the image
 */
static int SDLCALL surface_testLoadPNGStreamPosition(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_MJPG
    };
    static const JPEGLayout layout = { 20, 10, 3, { 2, 1, 1 }, { 2, 1, 1 } };
    /* The loader reads small blocks, so the amount of data after the image matters */
    static const int trailer_sizes[] = { 0, 1, 60, 1000 };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        SDL_Surface *surface = NULL;

        if (formats[i] != SDL_PIXELFORMAT_MJPG) {
            surface = SDL_CreateSurface(20, 10, formats[i]);
            SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
            if (surface == NULL) {
                return TEST_ABORTED;
            }
            if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                SDL_CreateSurfacePalette(surface);
            }
        }

        for (j = 0; j < SDL_arraysize(trailer_sizes); ++j) {
            SDL_IOStream *stream = SDL_IOFromDynamicMem();
            Sint64 ends[2];
            int wrong_bytes = 0;

            /* Something else, two images, and more data */
            SDL_WriteU32LE(stream, 0x12345678);
            for (k = 0; k < SDL_arraysize(ends); ++k) {
                if (surface != NULL) {
                    CHECK_FUNC(SDL_SavePNG_IO, (surface, stream, false));
                } else {
                    const int size = WriteJPEG(&layout, jpeg_buffer, sizeof(jpeg_buffer));
                    SDL_WriteIO(stream, jpeg_buffer, size);
                }
                ends[k] = SDL_TellIO(stream);
            }
            for (k = 0; k < trailer_sizes[j]; ++k) {
                SDL_WriteU8(stream, (Uint8)(k + 1));
            }

            SDL_SeekIO(stream, 4, SDL_IO_SEEK_SET);
            for (k = 0; k < SDL_arraysize(ends); ++k) {
                SDL_Surface *loaded = (surface != NULL) ? SDL_LoadPNG_IO(stream, false) : SDL_LoadJPG_IO(stream, false);
                const Sint64 position = SDL_TellIO(stream);
                SDLTest_AssertCheck(loaded != NULL, "Verify that %s image %d can be loaded, %s", name, k, SDL_GetError());
                SDLTest_AssertCheck(position == ends[k], "Verify position in the stream after %s image %d with %d bytes after both images, expected: %" SDL_PRIs64 ", got: %" SDL_PRIs64,
                                    name, k, trailer_sizes[j], ends[k], position);
                SDL_DestroySurface(loaded);
            }
            for (k = 0; k < trailer_sizes[j]; ++k) {
                Uint8 value = 0;
                if (!SDL_ReadU8(stream, &value) || value != (Uint8)(k + 1)) {
                    ++wrong_bytes;
                }
            }
            SDLTest_AssertCheck(wrong_bytes == 0, "Verify %d bytes after the %s images, expected: 0 wrong bytes, got: %d", trailer_sizes[j], name, wrong_bytes);
            SDL_CloseIO(stream);
        }

        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Helper that sets a pixel of a surface with 1, 2, 4 or 8 bits per pixel
 */
static void SetIndexedPixel(SDL_Surface *surface, int x, int y, int index)
{
    const int bpp = SDL_BITSPERPIXEL(surface->format);
    const int pixels_per_byte = 8 / bpp;
    Uint8 *p = (Uint8 *)surface->pixels + y * surface->pitch + x / pixels_per_byte;
    int shift = (x % pixels_per_byte) * bpp;

    if (surface->format == SDL_PIXELFORMAT_INDEX1MSB || surface->format == SDL_PIXELFORMAT_INDEX2MSB || surface->format == SDL_PIXELFORMAT_INDEX4MSB) {
        /* The first pixel is in the highest bits */
        shift = 8 - bpp - shift;
    }
    *p = (Uint8)((*p & ~(((1 << bpp) - 1) << shift)) | (index << shift));
}

/**
 * Tests that saving indexed surfaces as PNG doesn't change the colors
 */
static int SDLCALL surface_testSavePNGIndexedColors(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8
    };
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        const int ncolors = 1 << SDL_BITSPERPIXEL(formats[i]);
        int white;
        SDL_Surface *surface = SDL_CreateSurface(13, 5, formats[i]);

        SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        for (y = 0; y < surface->h; ++y) {
            for (x = 0; x < surface->w; ++x) {
                SetIndexedPixel(surface, x, y, (x * 7 + y * 3 + x * y) % ncolors);
            }
        }

        /* A palette with any colors, and one that only has white */
        for (white = 0; white < 2; ++white) {
            SDL_Palette *palette = SDL_CreatePalette(ncolors);
            SDL_Surface *loaded;
            int wrong_colors = 0;

            SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
            for (j = 0; j < ncolors && !white; ++j) {
                SDL_Color color;
                color.r = (Uint8)(123 + j * 13);
                color.g = (Uint8)(45 - j * 11);
                color.b = (Uint8)(67 + j * 7);
                color.a = SDL_ALPHA_OPAQUE;
                CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, j, 1));
            }
            CHECK_FUNC(SDL_SetSurfacePalette, (surface, palette));

            loaded = SaveAndLoadPNG(surface);
            if (loaded != NULL) {
                SDLTest_AssertCheck(loaded->w == surface->w && loaded->h == surface->h, "Verify size, expected: %dx%d, got: %dx%d", surface->w, surface->h, loaded->w, loaded->h);
                for (y = 0; y < loaded->h; ++y) {
                    for (x = 0; x < loaded->w; ++x) {
                        const SDL_Color *expected = &palette->colors[(x * 7 + y * 3 + x * y) % ncolors];
                        SDL_Color color;
                        SDL_zero(color);
                        SDL_ReadSurfacePixel(loaded, x, y, &color.r, &color.g, &color.b, &color.a);
                        if (SDL_memcmp(&color, expected, sizeof(color)) != 0) {
                            if (wrong_colors++ == 0) {
                                SDLTest_Log("%s: color of pixel %d,%d is %d,%d,%d,%d, expected %d,%d,%d,%d", name, x, y, color.r, color.g, color.b, color.a, expected->r, expected->g, expected->b, expected->a);
                            }
                        }
                    }
                }
                SDLTest_AssertCheck(wrong_colors == 0, "Verify pixels of a saved %s surface, expected: 0 wrong colors, got: %d", name, wrong_colors);
                SDL_DestroySurface(loaded);
            }
            SDL_DestroyPalette(palette);
        }
        SDL_DestroySurface(surface);

        /* A surface without pixels can't be saved */
        surface = SDL_CreateSurfaceFrom(13, 5, formats[i], NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "Verify %s surface without pixels is not NULL", name);
        if (surface != NULL) {
            bool result;
            SDL_CreateSurfacePalette(surface);
            result = SDL_SavePNG_IO(surface, SDL_IOFromDynamicMem(), true);
            SDLTest_AssertCheck(result == false, "Verify result from SDL_SavePNG_IO with a %s surface without pixels, expected: false, got: %i", name, result);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that surfaces with a colorkey are saved as PNG with transparent pixels
 */
static int SDLCALL surface_testSavePNGColorkey(void *arg)
{
    static const struct {
        SDL_PixelFormat format;
        int ncolors;            /* The size of the palette, 0 without a palette */
        Uint32 key;             /* The pixels have the colors 0, 1, 2, ..., this one is transparent */
        Uint8 alpha;            /* The alpha value of color 1 */
    } surfaces[] = {
        { SDL_PIXELFORMAT_RGB24, 0, 1, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_ARGB8888, 0, 3, 100 },
        { SDL_PIXELFORMAT_RGBA32, 0, 1, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_RGBA32, 0, 3, 100 },
        { SDL_PIXELFORMAT_INDEX8, 256, 0, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_INDEX8, 256, 1, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_INDEX8, 4, 3, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_INDEX8, 4, 3, 100 },
        { SDL_PIXELFORMAT_INDEX4MSB, 16, 1, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_INDEX2LSB, 4, 2, SDL_ALPHA_OPAQUE },
        { SDL_PIXELFORMAT_INDEX1MSB, 2, 1, SDL_ALPHA_OPAQUE },
        /* The palette was replaced after the colorkey was set, no pixel can have this color */
        { SDL_PIXELFORMAT_INDEX8, 4, 100, SDL_ALPHA_OPAQUE },
    };
    int i, x;

    for (i = 0; i < SDL_arraysize(surfaces); ++i) {
        const char *name = SDL_GetPixelFormatName(surfaces[i].format);
        const int ncolors = surfaces[i].ncolors;
        SDL_Surface *surface = SDL_CreateSurface(4, 1, surfaces[i].format);
        SDL_Surface *loaded;
        Uint32 key = surfaces[i].key;

        SDLTest_AssertCheck(surface != NULL, "Verify %s surface is not NULL", name);
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        if (ncolors == 0) {
            key = SDL_MapSurfaceRGB(surface, (Uint8)key, (Uint8)key, (Uint8)key);
        }
        CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));
        if (ncolors > 0) {
            SDL_Palette *palette = SDL_CreatePalette(ncolors);
            SDLTest_AssertCheck(palette != NULL, "Verify palette is not NULL");
            for (x = 0; x < ncolors; ++x) {
                SDL_Color color;
                color.r = color.g = color.b = (Uint8)x;
                color.a = (x == 1) ? surfaces[i].alpha : SDL_ALPHA_OPAQUE;
                CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, x, 1));
            }
            CHECK_FUNC(SDL_SetSurfacePalette, (surface, palette));
            SDL_DestroyPalette(palette);
            for (x = 0; x < surface->w; ++x) {
                SetIndexedPixel(surface, x, 0, x % ncolors);
            }
        } else {
            for (x = 0; x < surface->w; ++x) {
                CHECK_FUNC(SDL_WriteSurfacePixel, (surface, x, 0, (Uint8)x, (Uint8)x, (Uint8)x, (x == 1) ? surfaces[i].alpha : SDL_ALPHA_OPAQUE));
            }
        }

        BeginMemoryGuards();
        loaded = SaveAndLoadPNG(surface);
        EndMemoryGuards();
        SDLTest_AssertCheck(damaged_guards == 0, "Verify memory, expected: 0 blocks with writes past their end, got: %d", damaged_guards);
        if (loaded != NULL) {
            for (x = 0; x < surface->w; ++x) {
                const Uint8 value = (Uint8)((ncolors > 0) ? (x % ncolors) : x);
                const Uint8 expected = (value == surfaces[i].key) ? SDL_ALPHA_TRANSPARENT : (value == 1) ? surfaces[i].alpha : SDL_ALPHA_OPAQUE;
                Uint8 r = 0, g = 0, b = 0, a = 0;
                CHECK_FUNC(SDL_ReadSurfacePixel, (loaded, x, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(a == expected, "Verify alpha of pixel %d of a saved %s surface with %d colors and color %" SDL_PRIu32 " as colorkey, expected: %d, got: %d",
                                    x, name, ncolors, surfaces[i].key, expected, a);
                if (expected != SDL_ALPHA_TRANSPARENT) {
                    SDLTest_AssertCheck(r == value && g == value && b == value, "Verify color of pixel %d, expected: %d,%d,%d, got: %d,%d,%d", x, value, value, value, r, g, b);
                }
            }
            SDL_DestroySurface(loaded);
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests saving surfaces as PNG that have been RLE encoded by a blit
 */
static int SDLCALL surface_testSavePNGRLE(void *arg)
{
    /* These formats are saved directly, without a converted copy of the surface */
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_INDEX8
    };
    int i, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        /* Surfaces with alpha are only encoded for some formats, and the ones with a palette only for the same format */
        SDL_Surface *surface = SDL_CreateSurface(16, 4, formats[i]);
        SDL_Surface *dst = SDL_CreateSurface(16, 4, SDL_ISPIXELFORMAT_INDEXED(formats[i]) ? formats[i] : SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *original;
        SDL_Surface *loaded;
        bool blitted;
        int ret;

        SDLTest_AssertCheck(surface != NULL && dst != NULL, "Verify %s surfaces are not NULL", name);
        if (surface == NULL || dst == NULL) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            CHECK_FUNC(SDL_SetSurfacePalette, (dst, SDL_CreateSurfacePalette(surface)));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 0));
        }
        for (y = 0; y < surface->h; ++y) {
            for (x = 0; x < surface->w; ++x) {
                const bool transparent = (x / 3 + y) % 2 == 0;
                if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                    SetIndexedPixel(surface, x, y, transparent ? 0 : (x + y * 16));
                } else {
                    CHECK_FUNC(SDL_WriteSurfacePixel, (surface, x, y, (Uint8)(x * 16), (Uint8)(y * 60), 200, transparent ? 0 : 255));
                }
            }
        }
        original = SaveAndLoadPNG(surface);

        CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
        CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
        SDLTest_AssertCheck(surface->pixels == NULL, "Verify that the %s surface was encoded by the blit", name);

        loaded = SaveAndLoadPNG(surface);
        if (original != NULL && loaded != NULL) {
            ret = SDLTest_CompareSurfaces(loaded, original, 0);
            SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces for the %s surface saved before and after the blit, expected: 0, got: %i", name, ret);
        }

        /* The surface isn't left locked */
        blitted = SDL_BlitSurface(surface, NULL, dst, NULL);
        SDLTest_AssertCheck(blitted == true, "Verify result from SDL_BlitSurface after saving the surface, expected: true, got: %i, %s", blitted, SDL_GetError());

        SDL_DestroySurface(original);
        SDL_DestroySurface(loaded);
        SDL_DestroySurface(surface);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests saving surfaces as PNG that are larger than 65535 pixels in one direction
 */
static int SDLCALL surface_testSavePNGLargeSize(void *arg)
{
    static const struct {
        int width;
        int height;
        bool load;              /* The largest one is over the limit of the loader */
    } sizes[] = {
        { 65535, 2, true },
        { 65536, 2, true },
        { 70000, 1, true },
        { 1, 65535, true },
        { 1, 70000, true },
        { 0x1020304, 1, false },
    };
    int i, x, y;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        const int width = sizes[i].width;
        const int height = sizes[i].height;
        SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_INDEX8);
        SDL_IOStream *stream;
        Uint32 saved_width = 0;
        Uint32 saved_height = 0;

        SDLTest_AssertCheck(surface != NULL, "Verify %dx%d surface is not NULL", width, height);
        if (surface == NULL) {
            return TEST_ABORTED;
        }
        SDL_CreateSurfacePalette(surface);
        for (y = 0; y < height; ++y) {
            Uint8 *row = (Uint8 *)surface->pixels + y * surface->pitch;
            for (x = 0; x < width; ++x) {
                row[x] = (Uint8)((x + y) / 300);
            }
        }

        stream = SDL_IOFromDynamicMem();
        CHECK_FUNC(SDL_SavePNG_IO, (surface, stream, false));

        /* The size follows the signature, and the length and the name of the first chunk */
        SDL_SeekIO(stream, 16, SDL_IO_SEEK_SET);
        CHECK_FUNC(SDL_ReadU32BE, (stream, &saved_width));
        CHECK_FUNC(SDL_ReadU32BE, (stream, &saved_height));
        SDLTest_AssertCheck(saved_width == (Uint32)width && saved_height == (Uint32)height, "Verify size in the file, expected: %dx%d, got: %" SDL_PRIu32 "x%" SDL_PRIu32, width, height, saved_width, saved_height);

        if (sizes[i].load) {
            SDL_Surface *loaded;

            SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);
            loaded = SDL_LoadPNG_IO(stream, false);
            SDLTest_AssertCheck(loaded != NULL, "Verify result from SDL_LoadPNG_IO is not NULL");
            if (loaded != NULL) {
                SDLTest_AssertCheck(loaded->w == width && loaded->h == height, "Verify size of the loaded surface, expected: %dx%d, got: %dx%d", width, height, loaded->w, loaded->h);
                if (loaded->w == width && loaded->h == height) {
                    const int ret = SDLTest_CompareSurfaces(loaded, surface, 0);
                    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
                }
                SDL_DestroySurface(loaded);
            }
        }

        SDL_CloseIO(stream);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blitting from a zero sized source rectangle
 */
static int SDLCALL surface_testBlitZeroSource(void *arg)
{
    SDL_Surface *src = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    SDL_Surface *dst = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    SDL_Rect srcrect = { 0, 0, 0, 0 };
    int ret;

    SDLTest_AssertPass("Call to SDL_BlitSurfaceScaled() with zero sized source rectangle");
    SDL_FillSurfaceRect(src, NULL, SDL_MapSurfaceRGB(src, 255, 255, 255));
    SDL_BlitSurfaceScaled(src, &srcrect, dst, NULL, SDL_SCALEMODE_NEAREST);
    ret = SDLTest_CompareSurfaces(dst, src, 0);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests some blitting routines.
 */
static int SDLCALL surface_testBlit(void *arg)
{
    /* Basic blitting */
    testBlitBlendMode(SDL_BLENDMODE_NONE);

    return TEST_COMPLETED;
}

/**
 * Tests some blitting routines with color mod
 */
static int SDLCALL surface_testBlitColorMod(void *arg)
{
    /* Basic blitting with color mod */
    testBlitBlendMode(-1);

    return TEST_COMPLETED;
}

/**
 * Tests some blitting routines with alpha mod
 */
static int SDLCALL surface_testBlitAlphaMod(void *arg)
{
    /* Basic blitting with alpha mod */
    testBlitBlendMode(-2);

    return TEST_COMPLETED;
}

/**
 * Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendBlend(void *arg)
{
    /* Blend blitting */
    testBlitBlendMode(SDL_BLENDMODE_BLEND);

    return TEST_COMPLETED;
}

/**
 * @brief Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendPremultiplied(void *arg)
{
   /* Blend premultiplied blitting */
   testBlitBlendMode(SDL_BLENDMODE_BLEND_PREMULTIPLIED);

   return TEST_COMPLETED;
}

/**
 * Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendAdd(void *arg)
{
    /* Add blitting */
    testBlitBlendMode(SDL_BLENDMODE_ADD);

    return TEST_COMPLETED;
}

/**
 * Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendAddPremultiplied(void *arg)
{
    /* Add premultiplied blitting */
    testBlitBlendMode(SDL_BLENDMODE_ADD_PREMULTIPLIED);

    return TEST_COMPLETED;
}

/**
 * Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendMod(void *arg)
{
    /* Mod blitting */
    testBlitBlendMode(SDL_BLENDMODE_MOD);

    return TEST_COMPLETED;
}

/**
 * Tests some more blitting routines.
 */
static int SDLCALL surface_testBlitBlendMul(void *arg)
{
    /* Mod blitting */
    testBlitBlendMode(SDL_BLENDMODE_MUL);

    return TEST_COMPLETED;
}

/**
 * Tests that blending surfaces without alpha channel but with alpha mod gives the right alpha values in the destination
 */
static int SDLCALL surface_testBlitAlphaModDestinationAlpha(void *arg)
{
    static const struct {
        SDL_PixelFormat src;
        SDL_PixelFormat dst;
    } formats[] = {
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_XBGR8888, SDL_PIXELFORMAT_ABGR8888 },
        { SDL_PIXELFORMAT_RGBX8888, SDL_PIXELFORMAT_RGBA8888 },
        { SDL_PIXELFORMAT_BGRX8888, SDL_PIXELFORMAT_BGRA8888 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_BGRA8888 },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XRGB8888 }
    };
    static const Uint8 alpha_mods[] = { 0, 64, 127, 128, 200 };
    static const Uint8 dst_alphas[] = { 0, 100, 255, 128, 1 };
    enum { WIDTH = 11 }; /* More than two vectors with four pixels, and some that remain */
    int i, j, x, c;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(WIDTH, 1, formats[i].src);
        SDL_Surface *dst = SDL_CreateSurface(WIDTH, 1, formats[i].dst);
        const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(formats[i].src);
        const bool dst_has_alpha = SDL_ISPIXELFORMAT_ALPHA(formats[i].dst);

        SDLTest_AssertCheck(src != NULL && dst != NULL && details != NULL, "Verify that the surfaces were created");
        if (src == NULL || dst == NULL || details == NULL) {
            return TEST_ABORTED;
        }
        for (x = 0; x < WIDTH; ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, (Uint8)(x * 25), 255, (Uint8)(255 - x * 20), 255));
            if (details->bytes_per_pixel == 4 && (x & 1)) {
                /* The unused bits can have any value */
                ((Uint32 *)src->pixels)[x] ^= ~(details->Rmask | details->Gmask | details->Bmask);
            }
        }

        for (j = 0; j < SDL_arraysize(alpha_mods); ++j) {
            const float alpha = alpha_mods[j] / 255.0f;

            for (x = 0; x < WIDTH; ++x) {
                CHECK_FUNC(SDL_WriteSurfacePixel, (dst, x, 0, 40, (Uint8)(x * 12), 200, dst_alphas[x % SDL_arraysize(dst_alphas)]));
            }
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
            CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[j]));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
            for (x = 0; x < WIDTH; ++x) {
                const Uint8 from[4] = { (Uint8)(x * 25), 255, (Uint8)(255 - x * 20), 255 };
                const Uint8 to[4] = { 40, (Uint8)(x * 12), 200, dst_has_alpha ? dst_alphas[x % SDL_arraysize(dst_alphas)] : 255 };
                int expected[4];
                Uint8 actual[4];
                bool matches = true;

                CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &actual[0], &actual[1], &actual[2], &actual[3]));
                for (c = 0; c < 4; ++c) {
                    expected[c] = (int)SDL_roundf(from[c] * alpha + to[c] * (1.0f - alpha));
                    if (SDL_abs(actual[c] - expected[c]) > 1) {
                        matches = false;
                    }
                }
                SDLTest_AssertCheck(matches, "%s to %s, alpha mod %d, pixel %d with alpha %d, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                                    SDL_GetPixelFormatName(formats[i].src), SDL_GetPixelFormatName(formats[i].dst), alpha_mods[j], x, to[3],
                                    expected[0], expected[1], expected[2], expected[3], actual[0], actual[1], actual[2], actual[3]);
            }
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Helper that blends 16-bit pixels with an alpha mod of 128, for all alignments of the pixels in the two surfaces
 */
static void CheckBlitHalfAlphaMod(SDL_PixelFormat format)
{
    static const Uint16 from[] = { 0x8000, 0x0000, 0x8000, 0xFFFF, 0x7FFF, 0x8421, 0x83E0, 0xFC1F, 0x9234 };
    static const Uint16 to[] = { 0x0000, 0x8000, 0x8000, 0x8000, 0xFFFF, 0x0000, 0x7FFF, 0x8000, 0x4321 };
    enum { COUNT = SDL_arraysize(from) };
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(format);
    int src_x, dst_x, i, c;

    for (src_x = 0; src_x < 2; ++src_x) {
        for (dst_x = 0; dst_x < 2; ++dst_x) {
            const SDL_Rect srcrect = { src_x, 0, COUNT, 1 };
            const SDL_Rect dstrect = { dst_x, 0, COUNT, 1 };
            SDL_Surface *src = SDL_CreateSurface(COUNT + 1, 1, format);
            SDL_Surface *dst = SDL_CreateSurface(COUNT + 1, 1, format);

            SDLTest_AssertCheck(src != NULL && dst != NULL && details != NULL, "Verify that the surfaces were created");
            if (src != NULL && dst != NULL && details != NULL) {
                const Uint32 masks[] = { details->Rmask, details->Gmask, details->Bmask };
                const Uint8 shifts[] = { details->Rshift, details->Gshift, details->Bshift };

                SDL_memcpy((Uint16 *)src->pixels + src_x, from, sizeof(from));
                SDL_memcpy((Uint16 *)dst->pixels + dst_x, to, sizeof(to));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, 128));
                CHECK_FUNC(SDL_BlitSurface, (src, &srcrect, dst, &dstrect));
                for (i = 0; i < COUNT; ++i) {
                    const Uint16 pixel = ((const Uint16 *)dst->pixels)[dst_x + i];
                    int expected[3], actual[3];
                    bool matches = true;

                    for (c = 0; c < SDL_arraysize(masks); ++c) {
                        const int s = (int)((from[i] & masks[c]) >> shifts[c]);
                        const int d = (int)((to[i] & masks[c]) >> shifts[c]);
                        expected[c] = (s * 128 + d * 127) / 255;
                        actual[c] = (int)((pixel & masks[c]) >> shifts[c]);
                        if (SDL_abs(actual[c] - expected[c]) > 1) {
                            matches = false;
                        }
                    }
                    SDLTest_AssertCheck(matches, "%s, blend 0x%04x at x = %d over 0x%04x at x = %d, expected channels: %d,%d,%d, got: %d,%d,%d", SDL_GetPixelFormatName(format),
                                        from[i], src_x + i, to[i], dst_x + i, expected[0], expected[1], expected[2], actual[0], actual[1], actual[2]);
                }
            }
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }
}

/**
 * Tests that the unused bit of 15-bit pixels doesn't change the colors when blending with alpha mod
 */
static int SDLCALL surface_testBlitAlphaModUnusedBit(void *arg)
{
    CheckBlitHalfAlphaMod(SDL_PIXELFORMAT_XRGB1555);
    CheckBlitHalfAlphaMod(SDL_PIXELFORMAT_XBGR1555);

    return TEST_COMPLETED;
}

/**
 * Tests blending 16-bit pixels with an alpha mod of 128, which has a special blitter
 */
static int SDLCALL surface_testBlitAlphaMod16Bit(void *arg)
{
    CheckBlitHalfAlphaMod(SDL_PIXELFORMAT_RGB565);
    CheckBlitHalfAlphaMod(SDL_PIXELFORMAT_BGR565);

    return TEST_COMPLETED;
}

/**
 * Tests all blend modes with formats that have more than 8 bits per channel
 */
static int SDLCALL surface_testBlitBlendWideFormat(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_RGBA64_FLOAT,
        SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    static const struct {
        SDL_BlendMode mode;
        const char *name;
    } modes[] = {
        { SDL_BLENDMODE_NONE, "none" },
        { SDL_BLENDMODE_BLEND, "blend" },
        { SDL_BLENDMODE_BLEND_PREMULTIPLIED, "blend premultiplied" },
        { SDL_BLENDMODE_ADD, "add" },
        { SDL_BLENDMODE_ADD_PREMULTIPLIED, "add premultiplied" },
        { SDL_BLENDMODE_MOD, "mod" },
        { SDL_BLENDMODE_MUL, "mul" }
    };
    static const float colors[][4] = {
        { 0.0f, 0.0f, 0.0f, 0.0f },
        { 0.5f, 0.25f, 0.0f, 0.5f },
        { 0.5f, 0.0f, 0.25f, 1.0f }
    };
    static const float background[4] = { 0.25f, 0.5f, 0.75f, 0.5f };
    int i, j, k, x, c;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(colors), 1, formats[i]);
            SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(colors), 1, formats[j]);

            SDLTest_AssertCheck(src != NULL && dst != NULL, "Verify that the surfaces were created");
            if (src == NULL || dst == NULL) {
                return TEST_ABORTED;
            }
            /* Without a conversion of the colors the results are easy to calculate */
            CHECK_FUNC(SDL_SetSurfaceColorspace, (src, SDL_COLORSPACE_SRGB_LINEAR));
            CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, SDL_COLORSPACE_SRGB_LINEAR));
            for (x = 0; x < SDL_arraysize(colors); ++x) {
                CHECK_FUNC(SDL_WriteSurfacePixelFloat, (src, x, 0, colors[x][0], colors[x][1], colors[x][2], colors[x][3]));
            }

            for (k = 0; k < SDL_arraysize(modes); ++k) {
                for (x = 0; x < SDL_arraysize(colors); ++x) {
                    CHECK_FUNC(SDL_WriteSurfacePixelFloat, (dst, x, 0, background[0], background[1], background[2], background[3]));
                }
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, modes[k].mode));
                CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
                for (x = 0; x < SDL_arraysize(colors); ++x) {
                    const float alpha = colors[x][3];
                    float expected[4], actual[4];
                    bool matches = true;

                    for (c = 0; c < 4; ++c) {
                        const float s = colors[x][c];
                        const float d = background[c];
                        switch (modes[k].mode) {
                        case SDL_BLENDMODE_BLEND:
                            expected[c] = ((c == 3) ? s : s * alpha) + d * (1.0f - alpha);
                            break;
                        case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
                            expected[c] = s + d * (1.0f - alpha);
                            break;
                        case SDL_BLENDMODE_ADD:
                            expected[c] = (c == 3) ? d : s * alpha + d;
                            break;
                        case SDL_BLENDMODE_ADD_PREMULTIPLIED:
                            expected[c] = (c == 3) ? d : s + d;
                            break;
                        case SDL_BLENDMODE_MOD:
                            expected[c] = (c == 3) ? d : s * d;
                            break;
                        case SDL_BLENDMODE_MUL:
                            expected[c] = (c == 3) ? d : s * d + d * (1.0f - alpha);
                            break;
                        default:
                            expected[c] = s;
                            break;
                        }
                    }
                    CHECK_FUNC(SDL_ReadSurfacePixelFloat, (dst, x, 0, &actual[0], &actual[1], &actual[2], &actual[3]));
                    for (c = 0; c < 4; ++c) {
                        if (SDL_fabsf(actual[c] - expected[c]) > 0.01f) {
                            matches = false;
                        }
                    }
                    SDLTest_AssertCheck(matches, "%s to %s, mode %s, pixel %d, expected: %.3f,%.3f,%.3f,%.3f, got: %.3f,%.3f,%.3f,%.3f",
                                        SDL_GetPixelFormatName(formats[i]), SDL_GetPixelFormatName(formats[j]), modes[k].name, x,
                                        expected[0], expected[1], expected[2], expected[3], actual[0], actual[1], actual[2], actual[3]);
                }
            }
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }

    return TEST_COMPLETED;
}

static const SDL_Color small_palette_colors[] = {
    { 255, 0, 255, 255 },
    { 0, 0, 0, 255 },
    { 255, 255, 255, 255 },
    { 255, 0, 0, 255 },
    { 128, 0, 0, 255 },
    { 0, 0, 255, 255 },
    { 128, 0, 127, 255 },
    { 0, 0, 128, 255 }
};

/**
 * Helper that blits a row of pixels to an INDEX8 surface with the small palette and checks the indices
 *
 * Pixels that have the RGB values of the color key get it, if there is one.
 */
static void CheckBlitToSmallPalette(SDL_PixelFormat format, SDL_BlendMode mode, Uint8 alpha_mod, const SDL_Color *key,
                                    const SDL_Color *colors, int num_colors, Uint8 background, const Uint8 *expected)
{
    SDL_Surface *src = SDL_CreateSurface(num_colors, 1, format);
    SDL_Surface *dst = SDL_CreateSurface(num_colors, 1, SDL_PIXELFORMAT_INDEX8);
    SDL_Palette *palette = SDL_CreatePalette(SDL_arraysize(small_palette_colors));
    int i;

    SDLTest_AssertCheck(src != NULL && dst != NULL && palette != NULL, "Verify that the surfaces and the palette were created");
    if (src != NULL && dst != NULL && palette != NULL) {
        CHECK_FUNC(SDL_SetPaletteColors, (palette, small_palette_colors, 0, SDL_arraysize(small_palette_colors)));
        CHECK_FUNC(SDL_SetSurfacePalette, (dst, palette));
        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
        for (i = 0; i < num_colors; ++i) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, i, 0, colors[i].r, colors[i].g, colors[i].b, colors[i].a));
        }
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, mode));
        CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mod));
        if (key) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, key->r, key->g, key->b)));
        }
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
        for (i = 0; i < num_colors; ++i) {
            const Uint8 actual = ((const Uint8 *)dst->pixels)[i];
            SDLTest_AssertCheck(actual == expected[i], "%s, blend mode 0x%x, alpha mod %d, %s: blit %d,%d,%d,%d over index %d, expected: index %d, got: %d",
                                SDL_GetPixelFormatName(format), (unsigned int)mode, alpha_mod, key ? "color key" : "no color key",
                                colors[i].r, colors[i].g, colors[i].b, colors[i].a, background, expected[i], actual);
        }
    }
    SDL_DestroyPalette(palette);
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
}

/**
 * Tests that blitting RGB pixels with a color key to a surface with a palette gives the nearest colors of that palette
 */
static int SDLCALL surface_testBlitColorkeyToPalette(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_ARGB1555,
        SDL_PIXELFORMAT_RGB332
    };
    static const SDL_Color colors[] = {
        { 255, 0, 0, 255 },
        { 0, 0, 255, 255 },
        { 0, 0, 0, 255 },
        { 255, 255, 255, 255 },
        { 255, 0, 0, 255 }
    };
    static const Uint8 over_black[] = { 1, 5, 1, 2, 1 };
    static const Uint8 over_blue[] = { 5, 5, 1, 2, 5 };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        CheckBlitToSmallPalette(formats[i], SDL_BLENDMODE_NONE, 255, &colors[0], colors, SDL_arraysize(colors), 1, over_black);
        CheckBlitToSmallPalette(formats[i], SDL_BLENDMODE_NONE, 255, &colors[0], colors, SDL_arraysize(colors), 5, over_blue);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that INDEX8 surfaces with a color key only leave out the pixels with that index, for scaled blits and all kinds of modulation and blending
 */
static int SDLCALL surface_testBlitIndex8Colorkey(void *arg)
{
    static const struct {
        const char *name;
        SDL_BlendMode blend;
        Uint8 color_mod;
        Uint8 alpha_mod;
        Uint32 red;
        Uint32 blue;
        Uint32 magenta;
    } modes[] = {
        { "copy", SDL_BLENDMODE_NONE, 255, 255, 0xFFFF0000, 0xFF0000FF, 0xFFFF00FF },
        { "color mod", SDL_BLENDMODE_NONE, 128, 255, 0xFF800000, 0xFF000080, 0xFF800080 },
        { "alpha mod", SDL_BLENDMODE_NONE, 255, 128, 0x80FF0000, 0x800000FF, 0x80FF00FF },
        { "blend", SDL_BLENDMODE_BLEND, 255, 255, 0xFFFF0000, 0xFF0000FF, 0xFFFF00FF },
        { "blend premultiplied", SDL_BLENDMODE_BLEND_PREMULTIPLIED, 255, 255, 0xFFFF0000, 0xFF0000FF, 0xFFFF00FF },
        { "add", SDL_BLENDMODE_ADD, 255, 255, 0xFFFF4060, 0xFF2040FF, 0xFFFF40FF },
        { "add premultiplied", SDL_BLENDMODE_ADD_PREMULTIPLIED, 255, 255, 0xFFFF4060, 0xFF2040FF, 0xFFFF40FF },
        { "mod", SDL_BLENDMODE_MOD, 255, 255, 0xFF200000, 0xFF000060, 0xFF200060 },
        { "mul", SDL_BLENDMODE_MUL, 255, 255, 0xFF200000, 0xFF000060, 0xFF200060 }
    };
    static const Uint32 background = 0xFF204060;
    static const Uint8 indices[] = { 3, 5, 0, 3 }; /* red, blue, magenta, red */
    SDL_Surface *src = SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_INDEX8);
    SDL_Surface *dst = SDL_CreateSurface(8, 2, SDL_PIXELFORMAT_ARGB8888);
    SDL_Palette *palette = SDL_CreatePalette(SDL_arraysize(small_palette_colors));
    int i, scale, key, x, y;

    SDLTest_AssertCheck(src != NULL && dst != NULL && palette != NULL, "Verify that the surfaces and the palette were created");
    if (src == NULL || dst == NULL || palette == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, small_palette_colors, 0, SDL_arraysize(small_palette_colors)));
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
    SDL_memcpy(src->pixels, indices, sizeof(indices));

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (scale = 1; scale <= 2; ++scale) {
            for (key = -1; key <= 5; key += 3) { /* no key, then index 2 which isn't used, then index 5 */
                const SDL_Rect dstrect = { 0, 0, 4 * scale, scale };
                const Uint32 expected[] = {
                    modes[i].red,
                    key == 5 ? background : modes[i].blue,
                    modes[i].magenta,
                    modes[i].red
                };
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, modes[i].blend));
                CHECK_FUNC(SDL_SetSurfaceColorMod, (src, modes[i].color_mod, modes[i].color_mod, modes[i].color_mod));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, modes[i].alpha_mod));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, key >= 0, key >= 0 ? key : 0));
                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
                CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, &dstrect, SDL_SCALEMODE_NEAREST));
                for (y = 0; y < dstrect.h; ++y) {
                    const Uint32 *row = (const Uint32 *)((const Uint8 *)dst->pixels + y * dst->pitch);
                    for (x = 0; x < dstrect.w; ++x) {
                        SDLTest_AssertCheck(row[x] == expected[x / scale], "%s, scale %d, color key %d, pixel %d,%d, expected: 0x%08" SDL_PRIx32 ", got: 0x%08" SDL_PRIx32,
                                            modes[i].name, scale, key, x, y, expected[x / scale], row[x]);
                    }
                }
            }
        }
    }

    SDL_DestroyPalette(palette);
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests that blits to wide formats and other colorspaces leave out the pixels with the color key
 */
static int SDLCALL surface_testBlitColorkeyWideFormat(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_RGB332,
        SDL_PIXELFORMAT_XRGB2101010,
        SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_INDEX4LSB,
        SDL_PIXELFORMAT_INDEX4MSB
    };
    static const struct {
        SDL_PixelFormat format;
        SDL_Colorspace colorspace;
    } targets[] = {
        { SDL_PIXELFORMAT_RGBA64, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_SRGB_LINEAR },
        { SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB_LINEAR }
    };
    static const struct {
        int scale;
        bool rle;
    } modes[] = { { 1, false }, { 1, true }, { 2, false } };
    static const Uint8 indices[] = { 3, 5, 1, 2, 3 }; /* red, blue, black, white, red */
    static const Uint8 keys[] = { 3, 1, 0 }; /* magenta isn't used */
    enum { WIDTH = SDL_arraysize(indices) };
    SDL_Palette *palette = SDL_CreatePalette(SDL_arraysize(small_palette_colors));
    SDL_Surface *src, *dst;
    int i, j, k, m, x, y, blend;

    SDLTest_AssertCheck(palette != NULL, "Verify that the palette was created");
    if (palette == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, small_palette_colors, 0, SDL_arraysize(small_palette_colors)));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool indexed = SDL_ISPIXELFORMAT_INDEXED(formats[i]);
        const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(formats[i]);

        src = SDL_CreateSurface(WIDTH, 1, formats[i]);
        SDLTest_AssertCheck(src != NULL && details != NULL, "Create a surface with format %s", SDL_GetPixelFormatName(formats[i]));
        if (src == NULL || details == NULL) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetSurfaceColorspace, (src, SDL_COLORSPACE_SRGB));
        if (indexed) {
            CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
        }
        for (x = 0; x < WIDTH; ++x) {
            const SDL_Color *color = &small_palette_colors[indices[x]];
            if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
                ((Uint8 *)src->pixels)[x] = indices[x];
            } else if (indexed) {
                const bool high = ((x & 1) == 0) == (formats[i] == SDL_PIXELFORMAT_INDEX4MSB);
                ((Uint8 *)src->pixels)[x / 2] |= high ? (indices[x] << 4) : indices[x];
            } else {
                CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, color->r, color->g, color->b, 255));
                if (details->bytes_per_pixel == 4 && x == WIDTH - 1) {
                    /* The alpha value and unused bits don't matter for the color key */
                    ((Uint32 *)src->pixels)[x] ^= ~(details->Rmask | details->Gmask | details->Bmask);
                }
            }
        }

        for (j = 0; j < SDL_arraysize(targets); ++j) {
            const int bpp = SDL_BYTESPERPIXEL(targets[j].format);
            for (blend = 0; blend < 2; ++blend) {
                if (blend && SDL_ISPIXELFORMAT_ALPHA(formats[i])) {
                    continue; /* The color key is documented to be ignored */
                }
                for (m = 0; m < SDL_arraysize(modes); ++m) {
                    const int scale = modes[m].scale;
                    const SDL_Rect dstrect = { 0, 0, WIDTH * scale, scale };
                    SDL_Surface *without_key;
                    Uint8 background[16];

                    if (scale > 1 && SDL_BITSPERPIXEL(formats[i]) < 8) {
                        continue; /* These are converted to another format first */
                    }
                    dst = SDL_CreateSurface(dstrect.w, dstrect.h, targets[j].format);
                    without_key = SDL_CreateSurface(dstrect.w, dstrect.h, targets[j].format);
                    SDLTest_AssertCheck(dst != NULL && without_key != NULL, "Create surfaces with format %s", SDL_GetPixelFormatName(targets[j].format));
                    if (dst == NULL || without_key == NULL) {
                        return TEST_ABORTED;
                    }
                    CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, targets[j].colorspace));
                    CHECK_FUNC(SDL_SetSurfaceColorspace, (without_key, targets[j].colorspace));
                    CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
                    CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, blend ? 128 : 255));

                    CHECK_FUNC(SDL_ClearSurface, (without_key, 0.25f, 0.5f, 0.75f, 1.0f));
                    SDL_memcpy(background, without_key->pixels, bpp);
                    CHECK_FUNC(SDL_SetSurfaceRLE, (src, false));
                    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, false, 0));
                    CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, without_key, &dstrect, SDL_SCALEMODE_NEAREST));

                    CHECK_FUNC(SDL_SetSurfaceRLE, (src, modes[m].rle));
                    for (k = 0; k < SDL_arraysize(keys); ++k) {
                        const SDL_Color *color = &small_palette_colors[keys[k]];
                        int wrong_key_pixels = 0, wrong_other_pixels = 0;

                        CHECK_FUNC(SDL_ClearSurface, (dst, 0.25f, 0.5f, 0.75f, 1.0f));
                        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, indexed ? keys[k] : SDL_MapSurfaceRGB(src, color->r, color->g, color->b)));
                        CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, &dstrect, SDL_SCALEMODE_NEAREST));
                        for (y = 0; y < dstrect.h; ++y) {
                            for (x = 0; x < dstrect.w; ++x) {
                                const Uint8 *actual = (const Uint8 *)dst->pixels + y * dst->pitch + x * bpp;
                                const Uint8 *drawn = (const Uint8 *)without_key->pixels + y * without_key->pitch + x * bpp;
                                if (indices[x / scale] == keys[k]) {
                                    wrong_key_pixels += (SDL_memcmp(actual, background, bpp) != 0);
                                } else {
                                    wrong_other_pixels += (SDL_memcmp(actual, drawn, bpp) != 0 || SDL_memcmp(actual, background, bpp) == 0);
                                }
                            }
                        }
                        SDLTest_AssertCheck(wrong_key_pixels == 0 && wrong_other_pixels == 0,
                                            "%s to %s, blend %d, scale %d, RLE %d, color key %d,%d,%d, expected: 0 pixels with the key drawn, 0 other pixels wrong, got: %d, %d",
                                            SDL_GetPixelFormatName(formats[i]), SDL_GetPixelFormatName(targets[j].format), blend, scale, modes[m].rle, color->r, color->g, color->b,
                                            wrong_key_pixels, wrong_other_pixels);
                    }
                    SDL_DestroySurface(dst);
                    SDL_DestroySurface(without_key);
                }
            }
        }
        SDL_DestroySurface(src);
    }
    SDL_DestroyPalette(palette);

    /* White pixels don't have the color key 0, also if they are too large for a color key */
    src = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA64);
    dst = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(src != NULL && dst != NULL, "Verify that the surfaces were created");
    if (src == NULL || dst == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_ClearSurface, (src, 1.0f, 1.0f, 1.0f, 1.0f));
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_NONE));
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
    CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
    SDLTest_AssertCheck((*(Uint32 *)dst->pixels & 0x00FFFFFF) == 0x00FFFFFF, "White RGBA64 pixel with color key 0, expected: 0xffffff, got: 0x%06" SDL_PRIx32, *(Uint32 *)dst->pixels & 0x00FFFFFF);
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/* Allocates more than enough for the size and fills all of it, so reads after the end of small blocks give a known value */
static void *SDLCALL PaddedGarbageMalloc(size_t size)
{
    void *mem = original_malloc(size + 1024);
    if (mem) {
        SDL_memset(mem, 0xAA, size + 1024);
    }
    return mem;
}

/**
 * Tests that pixels with an index outside of the palette are transparent black for all blits
 */
static int SDLCALL surface_testBlitIndexOutsidePalette(void *arg)
{
    static const Uint8 indices[] = { 2, 4, 200, 255 };
    static const Uint8 dst_indices[] = { 3, 4, 200, 255 };
    static const Uint8 dst_expected[] = { 3, 1, 1, 1 };
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA64 };
    SDL_Surface *src, *dst, *converted;
    SDL_Palette *palette;
    int i, x;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(PaddedGarbageMalloc, original_calloc, original_realloc, original_free);
    palette = SDL_CreatePalette(4);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    src = SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_INDEX8);
    dst = SDL_CreateSurface(8, 1, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(src != NULL && dst != NULL && palette != NULL, "Verify that the surfaces and the palette were created");
    if (src == NULL || dst == NULL || palette == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, small_palette_colors, 0, 4));
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
    SDL_memcpy(src->pixels, indices, sizeof(indices));

    /* The unscaled blit uses a lookup table, the scaled one reads the palette */
    for (i = 1; i <= 2; ++i) {
        const SDL_Rect dstrect = { 0, 0, 4 * i, 1 };
        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0x12345678));
        CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, &dstrect, SDL_SCALEMODE_NEAREST));
        for (x = 0; x < dstrect.w; ++x) {
            const Uint32 actual = ((const Uint32 *)dst->pixels)[x];
            const Uint32 expected = (x < i) ? 0xFFFFFFFF : 0x00000000;
            SDLTest_AssertCheck(actual == expected, "Scale %d, index %d in a palette with 4 colors, expected: 0x%08" SDL_PRIx32 ", got: 0x%08" SDL_PRIx32, i, indices[x / i], expected, actual);
        }
    }
    SDL_DestroySurface(dst);

    converted = SDL_ConvertSurface(src, SDL_PIXELFORMAT_RGBA64);
    SDLTest_AssertCheck(converted != NULL, "Convert INDEX8 to RGBA64");
    if (converted) {
        const Uint16 *pixels = (const Uint16 *)converted->pixels;
        for (x = 0; x < 4; ++x) {
            const Uint16 expected = (x == 0) ? 0xFFFF : 0;
            const Uint16 *actual = &pixels[x * 4];
            SDLTest_AssertCheck(actual[0] == expected && actual[1] == expected && actual[2] == expected && actual[3] == expected,
                                "Index %d in RGBA64, expected: all channels 0x%04x, got: 0x%04x,0x%04x,0x%04x,0x%04x", indices[x], expected, actual[0], actual[1], actual[2], actual[3]);
        }
        SDL_DestroySurface(converted);
    }
    SDL_DestroySurface(src);

    /* Add black to pixels with such an index */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        src = SDL_CreateSurface(4, 1, formats[i]);
        dst = SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Verify that the surfaces were created");
        if (src == NULL || dst == NULL) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_ClearSurface, (src, 0.0f, 0.0f, 0.0f, 1.0f));
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_ADD));
        CHECK_FUNC(SDL_SetSurfacePalette, (dst, palette));
        SDL_memcpy(dst->pixels, dst_indices, sizeof(dst_indices));
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
        for (x = 0; x < 4; ++x) {
            const Uint8 actual = ((const Uint8 *)dst->pixels)[x];
            SDLTest_AssertCheck(actual == dst_expected[x], "Add black in %s to index %d, expected: index %d, got: %d", SDL_GetPixelFormatName(formats[i]), dst_indices[x], dst_expected[x], actual);
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 * Tests that pixels with an index outside of the palette are transparent if the surface is blended
 */
static int SDLCALL surface_testBlitBlendIndexOutsidePalette(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24 };
    static const Uint8 indices[] = { 1, 2, 3, 4, 200, 255 };
    static const struct {
        Uint8 alpha;
        bool key;
    } modes[] = { { 255, false }, { 128, false }, { 128, true } };
    static const SDL_Color background = { 32, 64, 96, 255 };
    SDL_Surface *src, *dst;
    SDL_Palette *palette;
    int i, j, x;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(PaddedGarbageMalloc, original_calloc, original_realloc, original_free);
    palette = SDL_CreatePalette(4);
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
    src = SDL_CreateSurface(SDL_arraysize(indices), 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(src != NULL && palette != NULL, "Verify that the surface and the palette were created");
    if (src == NULL || palette == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, small_palette_colors, 0, 4));
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
    SDL_memcpy(src->pixels, indices, sizeof(indices));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            const Uint8 alpha = modes[j].alpha;
            const bool key = modes[j].key;

            dst = SDL_CreateSurface(SDL_arraysize(indices), 1, formats[i]);
            SDLTest_AssertCheck(dst != NULL, "Create a surface with format %s", SDL_GetPixelFormatName(formats[i]));
            if (dst == NULL) {
                return TEST_ABORTED;
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background.r, background.g, background.b)));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, key, 1));
            CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
            for (x = 0; x < SDL_arraysize(indices); ++x) {
                SDL_Color expected = background;
                Uint8 r, g, b, a;

                if (indices[x] < 4 && !(key && indices[x] == 1)) {
                    const SDL_Color *color = &small_palette_colors[indices[x]];
                    expected.r = (Uint8)((color->r * alpha + background.r * (255 - alpha)) / 255);
                    expected.g = (Uint8)((color->g * alpha + background.g * (255 - alpha)) / 255);
                    expected.b = (Uint8)((color->b * alpha + background.b * (255 - alpha)) / 255);
                }
                CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(SDL_abs(r - expected.r) <= 1 && SDL_abs(g - expected.g) <= 1 && SDL_abs(b - expected.b) <= 1 && a == expected.a,
                                    "INDEX8 to %s, alpha mod %d, %s, index %d in a palette with 4 colors, expected: %d,%d,%d,%d, got: %d,%d,%d,%d", SDL_GetPixelFormatName(formats[i]), alpha,
                                    key ? "color key 1" : "no color key", indices[x], expected.r, expected.g, expected.b, expected.a, r, g, b, a);
            }
            SDL_DestroySurface(dst);
        }
    }
    SDL_DestroySurface(src);
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 * Tests that blits which convert the colorspace don't crash if an INDEX8 surface has no palette
 */
static int SDLCALL surface_testBlitMissingPalette(void *arg)
{
    SDL_Surface *index8 = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX8);
    SDL_Surface *linear = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX8);
    SDL_Surface *wide = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA64);
    bool blitted;

    SDLTest_AssertCheck(index8 != NULL && linear != NULL && wide != NULL, "Verify that the surfaces were created");
    if (index8 == NULL || linear == NULL || wide == NULL) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetSurfaceColorspace, (linear, SDL_COLORSPACE_SRGB_LINEAR));

    blitted = SDL_BlitSurface(index8, NULL, linear, NULL);
    SDLTest_AssertPass("Blit INDEX8 without palette to INDEX8 without palette and another colorspace, result: %d", blitted);
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (wide, SDL_BLENDMODE_BLEND));
    blitted = SDL_BlitSurface(wide, NULL, index8, NULL);
    SDLTest_AssertPass("Blend RGBA64 to INDEX8 without palette, result: %d", blitted);

    SDL_DestroySurface(index8);
    SDL_DestroySurface(linear);
    SDL_DestroySurface(wide);

    return TEST_COMPLETED;
}

/**
 * Tests that blending to a surface with a palette gives the nearest colors of that palette
 */
static int SDLCALL surface_testBlitBlendToPalette(void *arg)
{
    static const SDL_PixelFormat alpha_formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_BGRA8888,
        SDL_PIXELFORMAT_ARGB4444
    };
    static const SDL_PixelFormat opaque_formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_XBGR8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGB565
    };
    static const SDL_Color colors[] = {
        { 255, 0, 0, 255 },
        { 255, 0, 0, 128 },
        { 0, 0, 255, 128 },
        { 255, 0, 0, 0 },
        { 255, 255, 255, 255 },
        { 0, 0, 0, 128 }
    };
    static const Uint8 over_black[] = { 3, 4, 7, 1, 2, 1 };
    static const Uint8 over_blue[] = { 3, 6, 5, 5, 2, 7 };
    static const SDL_Color opaque_colors[] = {
        { 255, 0, 0, 255 },
        { 0, 0, 255, 255 },
        { 0, 0, 0, 255 }
    };
    static const Uint8 half_over_black[] = { 4, 7, 1 };
    static const Uint8 half_over_blue[] = { 6, 5, 7 };
    int i;

    for (i = 0; i < SDL_arraysize(alpha_formats); ++i) {
        CheckBlitToSmallPalette(alpha_formats[i], SDL_BLENDMODE_BLEND, 255, NULL, colors, SDL_arraysize(colors), 1, over_black);
        CheckBlitToSmallPalette(alpha_formats[i], SDL_BLENDMODE_BLEND, 255, NULL, colors, SDL_arraysize(colors), 5, over_blue);
    }
    for (i = 0; i < SDL_arraysize(opaque_formats); ++i) {
        CheckBlitToSmallPalette(opaque_formats[i], SDL_BLENDMODE_BLEND, 128, NULL, opaque_colors, SDL_arraysize(opaque_colors), 1, half_over_black);
        CheckBlitToSmallPalette(opaque_formats[i], SDL_BLENDMODE_BLEND, 128, NULL, opaque_colors, SDL_arraysize(opaque_colors), 5, half_over_blue);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that blending to a surface with a palette leaves out the pixels with the color key
 */
static int SDLCALL surface_testBlitBlendColorkeyToPalette(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_XBGR8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGB565
    };
    static const SDL_Color colors[] = {
        { 255, 0, 0, 255 },
        { 0, 0, 255, 255 },
        { 0, 0, 0, 255 },
        { 255, 0, 0, 255 }
    };
    static const Uint8 half_over_black[] = { 1, 7, 1, 1 };
    static const Uint8 half_over_blue[] = { 5, 5, 7, 5 };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        CheckBlitToSmallPalette(formats[i], SDL_BLENDMODE_BLEND, 128, &colors[0], colors, SDL_arraysize(colors), 1, half_over_black);
        CheckBlitToSmallPalette(formats[i], SDL_BLENDMODE_BLEND, 128, &colors[0], colors, SDL_arraysize(colors), 5, half_over_blue);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blitting bitmaps
 */
static int SDLCALL surface_testBlitBitmap(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB,
        SDL_PIXELFORMAT_INDEX1MSB,
        SDL_PIXELFORMAT_INDEX2LSB,
        SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB,
        SDL_PIXELFORMAT_INDEX4MSB
    };
    const struct
    {
        const char *name;
        SDL_BlendMode blend;
        Uint8 alpha;
        bool colorkey;
        Uint32 expected;
    } modes[] = {
        { "copy", SDL_BLENDMODE_NONE, 0xFF, false, 0xFFFFFFFF },
        { "blend alpha mod", SDL_BLENDMODE_BLEND, 0x80, false, 0x80808080 },
        { "blend alpha mod colorkey", SDL_BLENDMODE_BLEND, 0x80, true, 0x80808080 }
    };
    Uint8 pixel;
    int i, j, k;
    bool result;
    SDL_Surface *dst = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
    SDL_Color colors[] = {
        { 0x00, 0x00, 0x00, 0xFF },
        { 0xFF, 0xFF, 0xFF, 0xFF }
    };
    SDL_Palette *palette;
    Uint32 value;

    palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette() != NULL, result = %p", palette);

    result = SDL_SetPaletteColors(palette, colors, 0, SDL_arraysize(colors));
    SDLTest_AssertCheck(result, "SDL_SetPaletteColors, result = %s", result ? "true" : "false");

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_PixelFormat format = formats[i];
        int bpp = SDL_BITSPERPIXEL(format);
        int width = (8 / bpp);

        if (SDL_PIXELORDER(format) == SDL_BITMAPORDER_1234) {
            switch (bpp) {
            case 1:
                pixel = 0x80;
                break;
            case 2:
                pixel = 0x40;
                break;
            case 4:
                pixel = 0x10;
                break;
            default:
                SDL_assert(!"Unexpected bpp");
                break;
            }
        } else {
            pixel = 0x01;
        }
        for (j = 0; j < width; ++j) {
            SDL_Rect rect = { j, 0, 1, 1 };
            SDL_Surface *src = SDL_CreateSurfaceFrom(width, 1, format, &pixel, 1);
            SDL_SetSurfacePalette(src, palette);
            for (k = 0; k < SDL_arraysize(modes); ++k) {
                SDL_SetSurfaceBlendMode(src, modes[k].blend);
                SDL_SetSurfaceAlphaMod(src, modes[k].alpha);
                SDL_SetSurfaceColorKey(src, modes[k].colorkey, 0);
                *(Uint32 *)dst->pixels = 0;
                result = SDL_BlitSurface(src, &rect, dst, NULL);
                SDLTest_AssertCheck(result, "SDL_BlitSurface(%s pixel %d, %s), result = %s", SDL_GetPixelFormatName(format), j, modes[k].name, result ? "true" : "false");
                value = *(Uint32 *)dst->pixels;
                SDLTest_AssertCheck(value == modes[k].expected, "Expected value == 0x%" SDL_PRIx32 ", actually = 0x%" SDL_PRIx32, modes[k].expected, value);
            }
            SDL_DestroySurface(src);

            if (SDL_PIXELORDER(format) == SDL_BITMAPORDER_1234) {
                pixel >>= bpp;
            } else {
                pixel <<= bpp;
            }
        }
    }
    SDL_DestroyPalette(palette);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/* Helpers for surfaces with less than 8 bits per pixel, their rows are all different */
static const SDL_PixelFormat sub_byte_formats[] = {
    SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB,
    SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
    SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB
};

static SDL_Color GetBitmapColor(int index)
{
    SDL_Color color;

    color.r = (Uint8)(((index & 1) ? 0xAA : 0x00) + ((index & 8) ? 0x55 : 0x00));
    color.g = (index & 2) ? 0xFF : 0x00;
    color.b = (index & 4) ? 0xEE : 0x00;
    color.a = 0xFF;
    return color;
}

static int GetBitmapIndex(SDL_PixelFormat format, int x, int y)
{
    return (((x * 37 + y * 101 + 11) * (x + 3 * y + 5)) >> 3) & ((1 << SDL_BITSPERPIXEL(format)) - 1);
}

static SDL_Surface *CreateBitmapSurface(SDL_PixelFormat format, int w, int h)
{
    const int bpp = SDL_BITSPERPIXEL(format);
    SDL_Surface *surface = SDL_CreateSurface(w, h, format);
    SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
    int i, x, y;

    SDLTest_AssertCheck(surface != NULL && palette != NULL, "Create a %s surface with a palette", SDL_GetPixelFormatName(format));
    if (!surface || !palette) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    for (i = 0; i < palette->ncolors; ++i) {
        const SDL_Color color = GetBitmapColor(i);
        CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, i, 1));
    }
    SDL_memset(surface->pixels, 0, (size_t)h * surface->pitch);
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const int bit = (x * bpp) % 8;
            const int shift = (SDL_PIXELORDER(format) == SDL_BITMAPORDER_4321) ? bit : (8 - bpp - bit);
            ((Uint8 *)surface->pixels)[y * surface->pitch + (x * bpp) / 8] |= (Uint8)(GetBitmapIndex(format, x, y) << shift);
        }
    }
    return surface;
}

/**
 * Tests blitting a part of a bitmap that has several rows and doesn't start at a byte boundary
 */
static int SDLCALL surface_testBlitBitmapRows(void *arg)
{
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB8888
    };
    const struct
    {
        const char *name;
        int alpha;
        bool colorkey;
        bool same_palette;
    } modes[] = {
        { "copy", 0xFF, false, false },
        { "copy with the same palette", 0xFF, false, true },
        { "colorkey", 0xFF, true, false },
        { "colorkey with the same palette", 0xFF, true, true },
        { "blend alpha mod", 0x80, false, false },
        { "blend alpha mod colorkey", 0x80, true, false }
    };
    const int w = 11, h = 5;
    const int key = 1;
    const Uint8 background = 0x40;
    int i, j, k, offset, clip, x, y;

    for (i = 0; i < SDL_arraysize(sub_byte_formats); ++i) {
        SDL_Surface *src = CreateBitmapSurface(sub_byte_formats[i], 32, h + 1);
        if (!src) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            const bool indexed = SDL_ISPIXELFORMAT_INDEXED(dst_formats[j]);
            SDL_Surface *dst = SDL_CreateSurface(w, h, dst_formats[j]);
            SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(dst_formats[j]));
            if (!dst) {
                SDL_DestroySurface(src);
                return TEST_ABORTED;
            }

            for (k = 0; k < SDL_arraysize(modes); ++k) {
                int wrong = 0;

                if (indexed) {
                    SDL_Palette *palette;

                    if (modes[k].alpha != 0xFF) {
                        /* Blending with a palette isn't supported here */
                        continue;
                    }
                    palette = SDL_CreateSurfacePalette(dst);
                    SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
                    for (x = 0; x < 16; ++x) {
                        const SDL_Color color = GetBitmapColor(x);
                        CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, modes[k].same_palette ? x : (100 + x), 1));
                    }
                } else if (modes[k].same_palette) {
                    continue;
                }
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, modes[k].colorkey, key));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, (Uint8)modes[k].alpha));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, (modes[k].alpha != 0xFF) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));

                for (offset = 0; offset < 10; ++offset) {
                    /* The offset is in the source rectangle, or the left side of the bitmap is cut off */
                    for (clip = 0; clip < 2; ++clip) {
                        const SDL_Rect srcrect = { offset, 1, w, h };
                        const SDL_Rect dstrect = { -offset, -1, 0, 0 };

                        if (indexed) {
                            SDL_memset(dst->pixels, 0xFF, (size_t)dst->h * dst->pitch);
                        } else {
                            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background, background, background)));
                        }
                        if (clip) {
                            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, &dstrect));
                        } else {
                            CHECK_FUNC(SDL_BlitSurface, (src, &srcrect, dst, NULL));
                        }

                        for (y = 0; y < h; ++y) {
                            for (x = 0; x < w; ++x) {
                                const int index = GetBitmapIndex(sub_byte_formats[i], offset + x, 1 + y);
                                const bool skipped = (modes[k].colorkey && index == key);
                                bool ok;

                                if (indexed) {
                                    const int actual = ((Uint8 *)dst->pixels)[y * dst->pitch + x];
                                    ok = (actual == (skipped ? 0xFF : (modes[k].same_palette ? index : (100 + index))));
                                } else {
                                    const SDL_Color color = GetBitmapColor(index);
                                    const int alpha = skipped ? 0 : modes[k].alpha;
                                    const int tolerance = 9; /* The lowest 3 bits are lost in RGB565 */
                                    Uint8 r, g, b;
                                    CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, y, &r, &g, &b, NULL));
                                    ok = (SDL_abs(r - (color.r * alpha + background * (255 - alpha)) / 255) <= tolerance &&
                                          SDL_abs(g - (color.g * alpha + background * (255 - alpha)) / 255) <= tolerance &&
                                          SDL_abs(b - (color.b * alpha + background * (255 - alpha)) / 255) <= tolerance);
                                }
                                if (!ok) {
                                    ++wrong;
                                }
                            }
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Blit parts of a bitmap from %s to %s, %s, number of wrong pixels, expected: 0, got: %d",
                                    SDL_GetPixelFormatName(sub_byte_formats[i]), SDL_GetPixelFormatName(dst_formats[j]), modes[k].name, wrong);
            }
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(src);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blitting and converting bitmaps to formats with more than 8 bits per channel and to other colorspaces
 */
static int SDLCALL surface_testBlitBitmapDeepColor(void *arg)
{
    const struct
    {
        SDL_PixelFormat format;
        SDL_Colorspace colorspace;
    } targets[] = {
        { SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_ABGR2101010, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_HDR10 },
        { SDL_PIXELFORMAT_RGB48, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_ARGB64, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_COLORSPACE_SRGB_LINEAR },
        { SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_SRGB_LINEAR },
        { SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB_LINEAR },
        { SDL_PIXELFORMAT_RGB565, SDL_COLORSPACE_SRGB_LINEAR }
    };
    const Uint8 alphas[] = { 0xFF, 0x80 };
    const int offsets[] = { 0, 1, 3, 6 };
    const int w = 11, h = 3;
    int i, j, k, m, n, x, y;

    for (i = 0; i < SDL_arraysize(sub_byte_formats); ++i) {
        SDL_Surface *src[2]; /* The bitmap, and the same picture without a palette */

        src[0] = CreateBitmapSurface(sub_byte_formats[i], 24, h + 1);
        src[1] = SDL_CreateSurface(24, h + 1, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(src[1] != NULL, "SDL_CreateSurface()");
        if (!src[0] || !src[1]) {
            return TEST_ABORTED;
        }
        for (y = 0; y < src[1]->h; ++y) {
            for (x = 0; x < src[1]->w; ++x) {
                const SDL_Color color = GetBitmapColor(GetBitmapIndex(sub_byte_formats[i], x, y));
                CHECK_FUNC(SDL_WriteSurfacePixel, (src[1], x, y, color.r, color.g, color.b, 0xFF));
            }
        }

        for (j = 0; j < SDL_arraysize(targets); ++j) {
            const char *format_name = SDL_GetPixelFormatName(targets[j].format);
            const size_t pixel_size = SDL_BYTESPERPIXEL(targets[j].format);
            SDL_Surface *dst[2];

            for (k = 0; k < SDL_arraysize(alphas); ++k) {
                for (n = 0; n < SDL_arraysize(offsets); ++n) {
                    const int offset = offsets[n];
                    const SDL_Rect srcrect = { offset, 1, w, h };
                    int wrong = 0;

                    for (m = 0; m < 2; ++m) {
                        dst[m] = SDL_CreateSurface(w, h, targets[j].format);
                        SDLTest_AssertCheck(dst[m] != NULL, "SDL_CreateSurface(%s)", format_name);
                        if (!dst[m]) {
                            return TEST_ABORTED;
                        }
                        CHECK_FUNC(SDL_SetSurfaceColorspace, (dst[m], targets[j].colorspace));
                        CHECK_FUNC(SDL_ClearSurface, (dst[m], 0.5f, 0.5f, 0.5f, 1.0f));
                        CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src[m], alphas[k]));
                        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src[m], (alphas[k] != 0xFF) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
                        CHECK_FUNC(SDL_BlitSurface, (src[m], &srcrect, dst[m], NULL));
                    }
                    for (y = 0; y < h; ++y) {
                        if (SDL_memcmp((Uint8 *)dst[0]->pixels + y * dst[0]->pitch, (Uint8 *)dst[1]->pixels + y * dst[1]->pitch, w * pixel_size) != 0) {
                            ++wrong;
                        }
                    }
                    SDLTest_AssertCheck(wrong == 0, "Blit %s to %s with colorspace 0x%x, alpha mod %d, offset %d, number of rows that differ from an RGB surface, expected: 0, got: %d",
                                        SDL_GetPixelFormatName(sub_byte_formats[i]), format_name, (unsigned int)targets[j].colorspace, alphas[k], offset, wrong);

                    if (alphas[k] == 0xFF && targets[j].colorspace == SDL_COLORSPACE_SRGB) {
                        wrong = 0;
                        for (y = 0; y < h; ++y) {
                            for (x = 0; x < w; ++x) {
                                const SDL_Color color = GetBitmapColor(GetBitmapIndex(sub_byte_formats[i], offset + x, 1 + y));
                                Uint8 r, g, b, a;
                                CHECK_FUNC(SDL_ReadSurfacePixel, (dst[0], x, y, &r, &g, &b, &a));
                                if (r != color.r || g != color.g || b != color.b || a != 0xFF) {
                                    ++wrong;
                                }
                            }
                        }
                        SDLTest_AssertCheck(wrong == 0, "Number of pixels that differ from the palette, expected: 0, got: %d", wrong);
                    }
                    SDL_DestroySurface(dst[0]);
                    SDL_DestroySurface(dst[1]);
                }
            }

            /* The same for a conversion */
            for (m = 0; m < 2; ++m) {
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src[m], 0xFF));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src[m], SDL_BLENDMODE_NONE));
                dst[m] = SDL_ConvertSurfaceAndColorspace(src[m], targets[j].format, NULL, targets[j].colorspace, 0);
                SDLTest_AssertCheck(dst[m] != NULL, "Convert %s to %s with colorspace 0x%x", SDL_GetPixelFormatName(src[m]->format), format_name, (unsigned int)targets[j].colorspace);
            }
            if (dst[0] && dst[1]) {
                int wrong = 0;
                for (y = 0; y < dst[0]->h; ++y) {
                    if (SDL_memcmp((Uint8 *)dst[0]->pixels + y * dst[0]->pitch, (Uint8 *)dst[1]->pixels + y * dst[1]->pitch, dst[0]->w * pixel_size) != 0) {
                        ++wrong;
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Number of rows that differ from a converted RGB surface, expected: 0, got: %d", wrong);
            }
            SDL_DestroySurface(dst[0]);
            SDL_DestroySurface(dst[1]);
        }
        SDL_DestroySurface(src[0]);
        SDL_DestroySurface(src[1]);
    }

    return TEST_COMPLETED;
}

/* Allocates more memory than requested and fills it, so that reads after the end of the requested size give a known value */
static void *SDLCALL OversizedMalloc(size_t size)
{
    void *mem = original_malloc(size + 256);
    if (mem) {
        SDL_memset(mem, 0xAA, size + 256);
    }
    return mem;
}

/**
 * Tests blitting bitmaps with pixels that have an index outside of the palette, they are black
 */
static int SDLCALL surface_testBlitBitmapSmallPalette(void *arg)
{
    const struct
    {
        const char *name;
        int alpha;
        bool colorkey;
    } modes[] = {
        { "copy", 0xFF, false },
        { "colorkey", 0xFF, true },
        { "blend alpha mod", 0x80, false },
        { "blend alpha mod colorkey", 0x80, true }
    };
    const int w = 13, h = 3;
    const int key = 0;
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(sub_byte_formats); ++i) {
        const SDL_PixelFormat format = sub_byte_formats[i];
        const int ncolors = (1 << SDL_BITSPERPIXEL(format)) / 2;
        SDL_Surface *src = CreateBitmapSurface(format, w, h);
        SDL_Surface *dst = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
        SDL_Palette *palette;

        SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
        SDL_SetMemoryFunctions(OversizedMalloc, original_calloc, original_realloc, original_free);
        palette = SDL_CreatePalette(ncolors);
        SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);

        SDLTest_AssertCheck(src != NULL && dst != NULL && palette != NULL, "Create the surfaces and a palette with %d colors", ncolors);
        if (!src || !dst || !palette) {
            return TEST_ABORTED;
        }
        for (x = 0; x < ncolors; ++x) {
            const SDL_Color color = GetBitmapColor(x);
            CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, x, 1));
        }
        CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            const int alpha = modes[j].alpha;
            int num_wrong = 0;

            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, modes[j].colorkey, key));
            CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, (Uint8)alpha));
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, (alpha == 0xFF) ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND));
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0xFFFFFF));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));

            for (y = 0; y < h; ++y) {
                for (x = 0; x < w; ++x) {
                    const int index = GetBitmapIndex(format, x, y);
                    SDL_Color expected = { 0x00, 0x00, 0x00, 0xFF };
                    Uint8 r = 0, g = 0, b = 0;

                    if (modes[j].colorkey && index == key) {
                        expected.r = expected.g = expected.b = 0xFF;
                    } else {
                        if (index < ncolors) {
                            expected = GetBitmapColor(index);
                        }
                        /* The background is white */
                        expected.r = (Uint8)((expected.r * alpha + 0xFF * (0xFF - alpha)) / 0xFF);
                        expected.g = (Uint8)((expected.g * alpha + 0xFF * (0xFF - alpha)) / 0xFF);
                        expected.b = (Uint8)((expected.b * alpha + 0xFF * (0xFF - alpha)) / 0xFF);
                    }
                    if (!SDL_ReadSurfacePixel(dst, x, y, &r, &g, &b, NULL) ||
                        SDL_abs(r - expected.r) > 1 || SDL_abs(g - expected.g) > 1 || SDL_abs(b - expected.b) > 1) {
                        if (num_wrong++ == 0) {
                            SDLTest_LogError("Pixel %d,%d with index %d, expected: 0x%.2x,0x%.2x,0x%.2x, got: 0x%.2x,0x%.2x,0x%.2x",
                                             x, y, index, expected.r, expected.g, expected.b, r, g, b);
                        }
                    }
                }
            }
            SDLTest_AssertCheck(num_wrong == 0, "Blit %s with %d colors, %s, number of wrong pixels, expected: 0, got: %d", SDL_GetPixelFormatName(format), ncolors, modes[j].name, num_wrong);
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
        SDL_DestroyPalette(palette);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the alpha values of the palette are used if bitmaps are blended
 */
static int SDLCALL surface_testBlitBitmapPaletteAlpha(void *arg)
{
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB565
    };
    const Uint8 palette_alphas[] = { 255, 128, 0 };
    const Uint8 alpha_mods[] = { 254, 128, 1 };
    const int w = 13, h = 3;
    const int key = 1;
    int i, j, k, shift, colorkey, x, y;

    for (i = 0; i < SDL_arraysize(sub_byte_formats); ++i) {
        SDL_Surface *src = CreateBitmapSurface(sub_byte_formats[i], w, h);
        SDL_Palette *palette = src ? SDL_GetSurfacePalette(src) : NULL;

        SDLTest_AssertCheck(palette != NULL, "Create the source");
        if (!palette) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));

        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            /* RGB565 has 32 levels of red and blue */
            const int tolerance = (dst_formats[j] == SDL_PIXELFORMAT_RGB565) ? 9 : 2;
            SDL_Surface *dst = SDL_CreateSurface(w, h, dst_formats[j]);

            SDLTest_AssertCheck(dst != NULL, "Create a %s surface", SDL_GetPixelFormatName(dst_formats[j]));
            if (!dst) {
                return TEST_ABORTED;
            }

            for (shift = 0; shift <= SDL_arraysize(palette_alphas); ++shift) {
                /* A palette that only has the alpha value 0 is used like one without alpha values */
                const bool no_alpha = (shift == SDL_arraysize(palette_alphas));

                for (x = 0; x < palette->ncolors; ++x) {
                    SDL_Color color = GetBitmapColor(x);
                    color.a = no_alpha ? 0 : palette_alphas[(x + shift) % SDL_arraysize(palette_alphas)];
                    CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, x, 1));
                }

                for (k = 0; k < SDL_arraysize(alpha_mods); ++k) {
                    CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[k]));

                    for (colorkey = 0; colorkey < 2; ++colorkey) {
                        int num_wrong = 0;

                        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, (colorkey != 0), key));
                        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, 0xFF, 0xFF, 0xFF)));
                        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));

                        for (y = 0; y < h; ++y) {
                            for (x = 0; x < w; ++x) {
                                const int index = GetBitmapIndex(sub_byte_formats[i], x, y);
                                const SDL_Color color = palette->colors[index];
                                const int palette_alpha = no_alpha ? 0xFF : color.a;
                                const int alpha = (colorkey && index == key) ? 0 : (palette_alpha * alpha_mods[k] / 0xFF);
                                /* The background is white */
                                const int expected_r = (color.r * alpha + 0xFF * (0xFF - alpha)) / 0xFF;
                                const int expected_g = (color.g * alpha + 0xFF * (0xFF - alpha)) / 0xFF;
                                const int expected_b = (color.b * alpha + 0xFF * (0xFF - alpha)) / 0xFF;
                                Uint8 r = 0, g = 0, b = 0, a = 0;

                                if (!SDL_ReadSurfacePixel(dst, x, y, &r, &g, &b, &a) || a != 0xFF ||
                                    SDL_abs(r - expected_r) > tolerance || SDL_abs(g - expected_g) > tolerance || SDL_abs(b - expected_b) > tolerance) {
                                    if (num_wrong++ == 0) {
                                        SDLTest_LogError("Pixel %d,%d with palette alpha %d, expected: 0x%.2x,0x%.2x,0x%.2x,0xff, got: 0x%.2x,0x%.2x,0x%.2x,0x%.2x",
                                                         x, y, palette_alpha, (unsigned int)expected_r, (unsigned int)expected_g, (unsigned int)expected_b, r, g, b, a);
                                    }
                                }
                            }
                        }
                        SDLTest_AssertCheck(num_wrong == 0, "Blend %s to %s, alpha mod %d, %s, number of wrong pixels, expected: 0, got: %d",
                                            SDL_GetPixelFormatName(sub_byte_formats[i]), SDL_GetPixelFormatName(dst_formats[j]), alpha_mods[k],
                                            colorkey ? "colorkey" : "no colorkey", num_wrong);
                    }
                }
            }
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(src);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blitting a surface with a palette to formats with 10 bits per channel
 */
static int SDLCALL surface_testBlitIndex8To10Bit(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_XBGR2101010, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010
    };
    const SDL_Color colors[4] = {
        { 0x00, 0x00, 0x00, 0xff }, { 0xff, 0x00, 0x80, 0xff }, { 0x12, 0x34, 0x56, 0x00 }, { 0xff, 0xff, 0xff, 0xff }
    };
    SDL_Surface *src, *dst;
    SDL_Palette *palette;
    Uint8 r, g, b, a;
    int i, x;

    src = SDL_CreateSurface(SDL_arraysize(colors), 1, SDL_PIXELFORMAT_INDEX8);
    palette = SDL_CreateSurfacePalette(src);
    SDLTest_AssertCheck(src != NULL && palette != NULL, "Create a surface with a palette");
    if (!src || !palette) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
    for (x = 0; x < src->w; ++x) {
        ((Uint8 *)src->pixels)[x] = (Uint8)x;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        dst = SDL_CreateSurface(src->w, 1, formats[i]);
        SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
        if (!dst) {
            continue;
        }
        CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, SDL_COLORSPACE_SRGB));
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
        for (x = 0; x < dst->w; ++x) {
            const Uint8 expected_alpha = SDL_ISPIXELFORMAT_ALPHA(formats[i]) ? colors[x].a : 0xff;
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &r, &g, &b, &a));
            SDLTest_AssertCheck(r == colors[x].r && g == colors[x].g && b == colors[x].b && a == expected_alpha,
                                "Pixel %d, expected: 0x%.2x,0x%.2x,0x%.2x,0x%.2x, got: 0x%.2x,0x%.2x,0x%.2x,0x%.2x",
                                x, colors[x].r, colors[x].g, colors[x].b, expected_alpha, r, g, b, a);
        }
        SDL_DestroySurface(dst);
    }
    SDL_DestroySurface(src);

    return TEST_COMPLETED;
}

/**
 * Tests blitting invalid surfaces.
 */
static int SDLCALL surface_testBlitInvalid(void *arg)
{
    SDL_Surface *valid, *invalid;
    bool result;

    valid = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    SDLTest_AssertCheck(valid != NULL, "Check surface creation");
    invalid = SDL_CreateSurface(0, 0, SDL_PIXELFORMAT_RGBA8888);
    SDLTest_AssertCheck(invalid != NULL, "Check surface creation");
    SDLTest_AssertCheck(invalid->pixels == NULL, "Check surface pixels are NULL");

    result = SDL_BlitSurface(invalid, NULL, valid, NULL);
    SDLTest_AssertCheck(result == false, "SDL_BlitSurface(invalid, NULL, valid, NULL), result = %s", result ? "true" : "false");
    result = SDL_BlitSurface(valid, NULL, invalid, NULL);
    SDLTest_AssertCheck(result == false, "SDL_BlitSurface(valid, NULL, invalid, NULL), result = %s", result ? "true" : "false");

    result = SDL_BlitSurfaceScaled(invalid, NULL, valid, NULL, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(result == false, "SDL_BlitSurfaceScaled(invalid, NULL, valid, NULL, SDL_SCALEMODE_NEAREST), result = %s", result ? "true" : "false");
    result = SDL_BlitSurfaceScaled(valid, NULL, invalid, NULL, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(result == false, "SDL_BlitSurfaceScaled(valid, NULL, invalid, NULL, SDL_SCALEMODE_NEAREST), result = %s", result ? "true" : "false");

    SDL_DestroySurface(valid);
    SDL_DestroySurface(invalid);

    return TEST_COMPLETED;
}

/**
 * Tests blitting YUV surfaces, which has to work or to fail, but not to crash
 */
static int SDLCALL surface_testBlitYUV(void *arg)
{
    const SDL_PixelFormat src_formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12,
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU
    };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    const struct
    {
        const char *name;
        SDL_Rect dstrect;
        bool scaled;
        bool tiled;
        bool same_colorspace;
    } tests[] = {
        { "blit", { 0, 0, 16, 16 }, false, false, false },
        { "blit with the same colorspace", { 0, 0, 16, 16 }, false, false, true },
        { "clipped blit", { -5, -5, 16, 16 }, false, false, false },
        { "tiled blit", { 0, 0, 32, 32 }, false, true, false },
        { "clipped scaled blit", { -5, -5, 32, 32 }, true, false, false },
        /* This is known to work */
        { "scaled blit", { 0, 0, 32, 32 }, true, false, false }
    };
    SDL_Surface *rgb, *src, *dst;
    int i, j, k;

    rgb = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(rgb != NULL, "SDL_CreateSurface()");
    if (!rgb) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_FillSurfaceRect, (rgb, NULL, SDL_MapSurfaceRGB(rgb, 0xFF, 0x00, 0x00)));

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        src = SDL_ConvertSurface(rgb, src_formats[i]);
        if (!src) {
            SDLTest_Log("SDL was built without YUV support: %s", SDL_GetError());
            SDL_DestroySurface(rgb);
            return TEST_SKIPPED;
        }

        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            dst = SDL_CreateSurface(32, 32, dst_formats[j]);
            SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(dst_formats[j]));
            if (!dst) {
                continue;
            }

            for (k = 0; k < SDL_arraysize(tests); ++k) {
                bool drawn;
                float r, g, b, a;

                CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, tests[k].same_colorspace ? SDL_GetSurfaceColorspace(src) : SDL_COLORSPACE_SRGB));
                CHECK_FUNC(SDL_ClearSurface, (dst, 0.0f, 0.0f, 0.0f, 1.0f));
                SDL_ClearError();
                if (tests[k].scaled) {
                    drawn = SDL_BlitSurfaceScaled(src, NULL, dst, &tests[k].dstrect, SDL_SCALEMODE_LINEAR);
                } else if (tests[k].tiled) {
                    drawn = SDL_BlitSurfaceTiled(src, NULL, dst, &tests[k].dstrect);
                } else {
                    drawn = SDL_BlitSurface(src, NULL, dst, &tests[k].dstrect);
                }

                if (!drawn) {
                    SDLTest_AssertCheck(*SDL_GetError() != '\0', "%s to %s, %s failed: %s",
                                        SDL_GetPixelFormatName(src_formats[i]), SDL_GetPixelFormatName(dst_formats[j]), tests[k].name, SDL_GetError());
                    SDLTest_AssertCheck(k != SDL_arraysize(tests) - 1, "The unclipped scaled blit should not fail");
                }
                CHECK_FUNC(SDL_ReadSurfacePixelFloat, (dst, 3, 3, &r, &g, &b, &a));
                SDLTest_AssertCheck(drawn ? (r > 0.9f && g < 0.1f && b < 0.1f) : (r < 0.1f && g < 0.1f && b < 0.1f),
                                    "%s to %s, %s returned %s, the pixel should be %s, got: %g,%g,%g",
                                    SDL_GetPixelFormatName(src_formats[i]), SDL_GetPixelFormatName(dst_formats[j]), tests[k].name, drawn ? "true" : "false",
                                    drawn ? "red" : "black", r, g, b);
            }
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(src);
    }
    SDL_DestroySurface(rgb);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testBlitsWithBadCoordinates(void *arg)
{
    const SDL_Rect rect[8] = {
        { SDL_MAX_SINT32, 0, 2, 2 },
        { 0, SDL_MAX_SINT32, 2, 2 },
        { 0, 0, SDL_MAX_SINT32, 2 },
        { 0, 0, 2, SDL_MAX_SINT32 },
        { SDL_MIN_SINT32, 0, 2, 2 },
        { 0, SDL_MIN_SINT32, 2, 2 },
        { 0, 0, SDL_MIN_SINT32, 2 },
        { 0, 0, 2, SDL_MIN_SINT32 }
    };

    SDL_Surface *s;
    bool result;
    int i;

    s = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    SDLTest_AssertCheck(s != NULL, "Check surface creation");

    for (i = 0; i < 8; i++) {
        result = SDL_BlitSurface(s, NULL, s, &rect[i]);
        SDLTest_AssertCheck(result == true, "SDL_BlitSurface(valid, NULL, valid, &rect), result = %s", result ? "true" : "false");

        result = SDL_BlitSurface(s, &rect[i], s, NULL);
        SDLTest_AssertCheck(result == true, "SDL_BlitSurface(valid, &rect, valid, NULL), result = %s", result ? "true" : "false");

        result = SDL_BlitSurfaceScaled(s, NULL, s, &rect[i], SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(result == true, "SDL_BlitSurfaceScaled(valid, NULL, valid, &rect, SDL_SCALEMODE_NEAREST), result = %s", result ? "true" : "false");

        result = SDL_BlitSurfaceScaled(s, &rect[i], s, NULL, SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(result == true, "SDL_BlitSurfaceScaled(valid, &rect, valid, NULL, SDL_SCALEMODE_NEAREST), result = %s", result ? "true" : "false");
    }

    SDL_DestroySurface(s);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testOverflow(void *arg)
{
    char buf[1024];
    const char *expectedError;
    SDL_Surface *surface;

    SDL_memset(buf, '\0', sizeof(buf));

    expectedError = "Parameter 'width' is invalid";
    surface = SDL_CreateSurface(-3, 100, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative width");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(-1, 1, SDL_PIXELFORMAT_INDEX8, buf, 4);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative width");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(-1, 1, SDL_PIXELFORMAT_RGBA8888, buf, 4);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative width");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    expectedError = "Parameter 'height' is invalid";
    surface = SDL_CreateSurface(100, -3, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative height");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(1, -1, SDL_PIXELFORMAT_INDEX8, buf, 4);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative height");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(1, -1, SDL_PIXELFORMAT_RGBA8888, buf, 4);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative height");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    expectedError = "Parameter 'pitch' is invalid";
    surface = SDL_CreateSurfaceFrom(4, 1, SDL_PIXELFORMAT_INDEX8, buf, -1);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative pitch");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(1, 1, SDL_PIXELFORMAT_RGBA8888, buf, -1);
    SDLTest_AssertCheck(surface == NULL, "Should detect negative pitch");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(1, 1, SDL_PIXELFORMAT_RGBA8888, buf, 0);
    SDLTest_AssertCheck(surface == NULL, "Should detect zero pitch");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(1, 1, SDL_PIXELFORMAT_RGBA8888, NULL, 0);
    SDLTest_AssertCheck(surface != NULL, "Allow zero pitch for partially set up surfaces: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    /* Less than 1 byte per pixel: the pitch can legitimately be less than
     * the width, but it must be enough to hold the appropriate number of
     * bits per pixel. SDL_PIXELFORMAT_INDEX4* needs 1 byte per 2 pixels. */
    surface = SDL_CreateSurfaceFrom(6, 1, SDL_PIXELFORMAT_INDEX4LSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "6px * 4 bits per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(6, 1, SDL_PIXELFORMAT_INDEX4MSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "6px * 4 bits per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(7, 1, SDL_PIXELFORMAT_INDEX4LSB, buf, 3);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(7, 1, SDL_PIXELFORMAT_INDEX4MSB, buf, 3);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    surface = SDL_CreateSurfaceFrom(7, 1, SDL_PIXELFORMAT_INDEX4LSB, buf, 4);
    SDLTest_AssertCheck(surface != NULL, "7px * 4 bits per px fits in 4 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(7, 1, SDL_PIXELFORMAT_INDEX4MSB, buf, 4);
    SDLTest_AssertCheck(surface != NULL, "7px * 4 bits per px fits in 4 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    /* SDL_PIXELFORMAT_INDEX2* needs 1 byte per 4 pixels. */
    surface = SDL_CreateSurfaceFrom(12, 1, SDL_PIXELFORMAT_INDEX2LSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "12px * 2 bits per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(12, 1, SDL_PIXELFORMAT_INDEX2MSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "12px * 2 bits per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(13, 1, SDL_PIXELFORMAT_INDEX2LSB, buf, 3);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp (%d)", surface ? surface->pitch : 0);
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(13, 1, SDL_PIXELFORMAT_INDEX2MSB, buf, 3);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    surface = SDL_CreateSurfaceFrom(13, 1, SDL_PIXELFORMAT_INDEX2LSB, buf, 4);
    SDLTest_AssertCheck(surface != NULL, "13px * 2 bits per px fits in 4 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(13, 1, SDL_PIXELFORMAT_INDEX2MSB, buf, 4);
    SDLTest_AssertCheck(surface != NULL, "13px * 2 bits per px fits in 4 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    /* SDL_PIXELFORMAT_INDEX1* needs 1 byte per 8 pixels. */
    surface = SDL_CreateSurfaceFrom(16, 1, SDL_PIXELFORMAT_INDEX1LSB, buf, 2);
    SDLTest_AssertCheck(surface != NULL, "16px * 1 bit per px fits in 2 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(16, 1, SDL_PIXELFORMAT_INDEX1MSB, buf, 2);
    SDLTest_AssertCheck(surface != NULL, "16px * 1 bit per px fits in 2 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(17, 1, SDL_PIXELFORMAT_INDEX1LSB, buf, 2);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(17, 1, SDL_PIXELFORMAT_INDEX1MSB, buf, 2);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    surface = SDL_CreateSurfaceFrom(17, 1, SDL_PIXELFORMAT_INDEX1LSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "17px * 1 bit per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(17, 1, SDL_PIXELFORMAT_INDEX1MSB, buf, 3);
    SDLTest_AssertCheck(surface != NULL, "17px * 1 bit per px fits in 3 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    /* SDL_PIXELFORMAT_INDEX8 and SDL_PIXELFORMAT_RGB332 require 1 byte per pixel. */
    surface = SDL_CreateSurfaceFrom(5, 1, SDL_PIXELFORMAT_RGB332, buf, 5);
    SDLTest_AssertCheck(surface != NULL, "5px * 8 bits per px fits in 5 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(5, 1, SDL_PIXELFORMAT_INDEX8, buf, 5);
    SDLTest_AssertCheck(surface != NULL, "5px * 8 bits per px fits in 5 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(6, 1, SDL_PIXELFORMAT_RGB332, buf, 5);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(6, 1, SDL_PIXELFORMAT_INDEX8, buf, 5);
    SDLTest_AssertCheck(surface == NULL, "Should detect pitch < width * bpp");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    /* Everything else requires more than 1 byte per pixel, and rounds up
     * each pixel to an integer number of bytes (e.g. RGB555 is really
     * XRGB1555, with 1 bit per pixel wasted). */
    surface = SDL_CreateSurfaceFrom(3, 1, SDL_PIXELFORMAT_XRGB1555, buf, 6);
    SDLTest_AssertCheck(surface != NULL, "3px * 15 (really 16) bits per px fits in 6 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);
    surface = SDL_CreateSurfaceFrom(3, 1, SDL_PIXELFORMAT_XRGB1555, buf, 6);
    SDLTest_AssertCheck(surface != NULL, "5px * 15 (really 16) bits per px fits in 6 bytes: %s",
                        surface != NULL ? "(success)" : SDL_GetError());
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(4, 1, SDL_PIXELFORMAT_XRGB1555, buf, 6);
    SDLTest_AssertCheck(surface == NULL, "4px * 15 (really 16) bits per px doesn't fit in 6 bytes");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    surface = SDL_CreateSurfaceFrom(4, 1, SDL_PIXELFORMAT_XRGB1555, buf, 6);
    SDLTest_AssertCheck(surface == NULL, "4px * 15 (really 16) bits per px doesn't fit in 6 bytes");
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    const bool is_32bit_system_with_int_larger_32bit = sizeof(size_t) == 4 && sizeof(int) >= 4;
    if (is_32bit_system_with_int_larger_32bit) {
        SDL_ClearError();
        expectedError = "aligning pitch would overflow";
        /* 0x5555'5555 * 3bpp = 0xffff'ffff which fits in size_t, but adding
         * alignment padding makes it overflow */
        surface = SDL_CreateSurface(0x55555555, 1, SDL_PIXELFORMAT_RGB24);
        SDLTest_AssertCheck(surface == NULL, "Should detect overflow in pitch + alignment");
        SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                            "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
        SDL_ClearError();
        expectedError = "width * bpp would overflow";
        /* 0x4000'0000 * 4bpp = 0x1'0000'0000 which (just) overflows */
        surface = SDL_CreateSurface(0x40000000, 1, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(surface == NULL, "Should detect overflow in width * bytes per pixel");
        SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                            "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
        SDL_ClearError();
        expectedError = "height * pitch would overflow";
        surface = SDL_CreateSurface((1 << 29) - 1, (1 << 29) - 1, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(surface == NULL, "Should detect overflow in width * height");
        SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                            "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
        SDL_ClearError();
        expectedError = "height * pitch would overflow";
        surface = SDL_CreateSurface((1 << 15) + 1, (1 << 15) + 1, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(surface == NULL, "Should detect overflow in width * height * bytes per pixel");
        SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                            "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());
    } else {
        SDLTest_Log("Can't easily overflow size_t on this platform");
    }

    return TEST_COMPLETED;
}

/**
 * Tests creating surfaces with rows that are too long for the pitch, which is an int
 */
static int SDLCALL surface_testCreatePitchOverflow(void *arg)
{
    /* These surfaces don't have any rows, so they don't need memory */
    const struct {
        int width;
        SDL_PixelFormat format;
        int pitch;
    } sizes[] = {
        { 0x1FFFFFFF, SDL_PIXELFORMAT_ARGB8888, 0x7FFFFFFC },
        { 0x20000000, SDL_PIXELFORMAT_ARGB8888, 0 },
        { 0x40000001, SDL_PIXELFORMAT_ARGB8888, 0 },
        { 0x7FFFFFFC, SDL_PIXELFORMAT_INDEX8, 0x7FFFFFFC },
        { 0x7FFFFFFD, SDL_PIXELFORMAT_INDEX8, 0 },
        { 0x7FFFFFFF, SDL_PIXELFORMAT_INDEX1MSB, 0x10000000 },
        { 0x07FFFFFF, SDL_PIXELFORMAT_RGBA128_FLOAT, 0x7FFFFFF0 },
        { 0x10000001, SDL_PIXELFORMAT_RGBA128_FLOAT, 0 },
        { 0x40000000, SDL_PIXELFORMAT_YUY2, 0 },
    };
    int i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        const char *name = SDL_GetPixelFormatName(sizes[i].format);
        SDL_Surface *surface;

        SDL_ClearError();
        surface = SDL_CreateSurface(sizes[i].width, 0, sizes[i].format);
        if (sizes[i].pitch > 0) {
            SDLTest_AssertCheck(surface != NULL, "Create a surface with the width 0x%x and the format %s: %s", (unsigned int)sizes[i].width, name, SDL_GetError());
            if (surface) {
                SDLTest_AssertCheck(surface->pitch == sizes[i].pitch, "Verify the pitch, expected: 0x%x, got: 0x%x", (unsigned int)sizes[i].pitch, (unsigned int)surface->pitch);
            }
        } else {
            SDLTest_AssertCheck(surface == NULL, "A surface with the width 0x%x and the format %s should not be created, got the pitch %d", (unsigned int)sizes[i].width, name, surface ? surface->pitch : 0);
            SDLTest_AssertCheck(*SDL_GetError() != '\0', "There should be an error message, got: '%s'", SDL_GetError());
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that huge surface allocations exceeding physical RAM fail gracefully with OOM
 * instead of triggering overcommit/LMKD kills on 64-bit platforms (e.g., Android).
 */
static int SDLCALL surface_testExceedsSystemRAM(void *arg)
{
    const int ram_mb = SDL_GetSystemRAM();
    if (sizeof(size_t) > 4 && ram_mb > 0 && ram_mb < (SDL_MAX_SINT32 - 256)) {
        /* 65536 * 16 Bpp = 1 MiB pitch, so height = ram_mb + 256 requests (ram_mb + 256) MiB */
        const int width = 65536;
        const int height = ram_mb + 256;
        SDL_Surface *surface;

        SDL_ClearError();
        surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA128_FLOAT);
        SDLTest_AssertCheck(surface == NULL, "SDL_CreateSurface exceeding system RAM (%d MiB) should fail gracefully", ram_mb);
        SDLTest_AssertCheck(*SDL_GetError() != '\0', "SDL_CreateSurface OOM should set an error message, got: '%s'", SDL_GetError());
        SDL_DestroySurface(surface);

        /* Also test 4-byte format: 262144 * 4 Bpp = 1 MiB pitch */
        SDL_ClearError();
        surface = SDL_CreateSurface(262144, height, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(surface == NULL, "SDL_CreateSurface(ARGB8888) exceeding system RAM should fail gracefully");
        SDLTest_AssertCheck(*SDL_GetError() != '\0', "SDL_CreateSurface(ARGB8888) OOM should set an error message, got: '%s'", SDL_GetError());
        SDL_DestroySurface(surface);
    } else {
        SDLTest_Log("Skipping >RAM allocation guard check on 32-bit or unknown RAM size (%d MiB)", ram_mb);
    }

    return TEST_COMPLETED;
}

static int surface_testSetGetSurfaceClipRect(void *args)
{
    const struct {
        SDL_Rect r;
        bool clipsetval;
        bool cmpval;
    } rect_list[] = {
        { {   0,   0,   0,   0}, false, true},
        { {   2,   2,   0,   0}, false, true},
        { {   2,   2,   5,   1}, true,  true},
        { {   6,   5,  10,   3}, true,  false},
        { {   0,   0,  10,  10}, true,  true},
        { {   0,   0, -10,  10}, false, true},
        { {   0,   0, -10, -10}, false, true},
        { { -10, -10,  10,  10}, false, false},
        { {  10, -10,  10,  10}, false, false},
        { {  10,  10,  10,  10}, true,  false}
    };
    SDL_Surface *s;
    SDL_Rect r;
    int i;
    bool b;

    SDLTest_AssertPass("About to call SDL_CreateSurface(15, 15, SDL_PIXELFORMAT_RGBA32)");
    s = SDL_CreateSurface(15, 15, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(s != NULL, "SDL_CreateSurface returned non-null surface");
    SDL_zero(r);
    b = SDL_GetSurfaceClipRect(s, &r);
    SDLTest_AssertCheck(b, "SDL_GetSurfaceClipRect succeeded (%s)", SDL_GetError());
    SDLTest_AssertCheck(r.x == 0 && r.y == 0 && r.w == 15 && r.h == 15,
        "SDL_GetSurfaceClipRect of just-created surface. Got {%d, %d, %d, %d}. (Expected {%d, %d, %d, %d})",
        r.x, r.y, r.w, r.h, 0, 0, 15, 15);

    for (i = 0; i < SDL_arraysize(rect_list); i++) {
        const SDL_Rect *r_in = &rect_list[i].r;
        SDL_Rect r_out;

        SDLTest_AssertPass("About to do SDL_SetClipRect({%d, %d, %d, %d})", r_in->x, r_in->y, r_in->w, r_in->h);
        b = SDL_SetSurfaceClipRect(s, r_in);
        SDLTest_AssertCheck(b == rect_list[i].clipsetval, "SDL_SetSurfaceClipRect returned %d (expected %d)", b, rect_list[i].clipsetval);
        SDL_zero(r_out);
        SDL_GetSurfaceClipRect(s, &r_out);
        SDLTest_AssertPass("SDL_GetSurfaceClipRect returned {%d, %d, %d, %d}", r_out.x, r_out.y, r_out.w, r_out.h);
        b = r_out.x == r_in->x && r_out.y == r_in->y && r_out.w == r_in->w && r_out.h == r_in->h;
        SDLTest_AssertCheck(b == rect_list[i].cmpval, "Current clipping rect is identical to input clipping rect: %d (expected %d)",
            b, rect_list[i].cmpval);
    }
    SDL_DestroySurface(s);
    return TEST_COMPLETED;
}

/**
 * Tests clip rectangles with edges near or beyond the limits of an int
 */
static int SDLCALL surface_testLargeClipRect(void *arg)
{
    const int max = SDL_MAX_SINT32;
    const int min = SDL_MIN_SINT32;
    const int large = 1 << 30;
    const struct {
        SDL_Rect rect;
        SDL_Rect visible;
    } clips[] = {
        { { 0, 0, max, max }, { 0, 0, 10, 8 } },
        { { 0, 0, large, large }, { 0, 0, 10, 8 } },
        { { 3, 2, max, max }, { 3, 2, 7, 6 } },
        { { -large, -large, max, max }, { 0, 0, 10, 8 } },
        { { -large, 2, large + 4, 3 }, { 0, 2, 4, 3 } },
        { { min, min, max, max }, { 0, 0, 0, 0 } },
        { { max, 0, max, 8 }, { 0, 0, 0, 0 } },
        { { 0, max, 10, max }, { 0, 0, 0, 0 } },
        { { -5, -5, min, min }, { 0, 0, 0, 0 } },
        { { 4, 4, 2, 3 }, { 4, 4, 2, 3 } },
    };
    const SDL_Rect small_rect = { 2, 2, 4, 4 };
    SDL_Surface *surface;
    int i, x, y;

    surface = SDL_CreateSurface(10, 8, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    if (!surface) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(clips); ++i) {
        const SDL_Rect *rect = &clips[i].rect;
        const SDL_Rect *visible = &clips[i].visible;
        const bool intersects = (visible->w > 0);
        int wrong = 0;
        bool ret;

        SDL_SetSurfaceClipRect(surface, NULL);
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 0));
        CHECK_FUNC(SDL_SetSurfaceClipRect, (surface, &small_rect));

        ret = SDL_SetSurfaceClipRect(surface, rect);
        SDLTest_AssertCheck(ret == intersects, "SDL_SetSurfaceClipRect({%d,%d,%d,%d}), expected: %d, got: %d", rect->x, rect->y, rect->w, rect->h, intersects, ret);
        if (intersects) {
            SDL_Rect actual;
            CHECK_FUNC(SDL_GetSurfaceClipRect, (surface, &actual));
            SDLTest_AssertCheck(SDL_RectsEqual(&actual, visible), "Verify the clip rectangle, expected: {%d,%d,%d,%d}, got: {%d,%d,%d,%d}",
                                visible->x, visible->y, visible->w, visible->h, actual.x, actual.y, actual.w, actual.h);
        }

        SDL_FillSurfaceRect(surface, NULL, 1);
        for (y = 0; y < surface->h; ++y) {
            for (x = 0; x < surface->w; ++x) {
                const SDL_Point point = { x, y };
                if (((Uint8 *)surface->pixels)[y * surface->pitch + x] != (SDL_PointInRect(&point, visible) ? 1 : 0)) {
                    ++wrong;
                }
            }
        }
        SDLTest_AssertCheck(wrong == 0, "Only the pixels in the clip rectangle should be filled, wrong pixels: %d", wrong);
    }
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper: Count the pixels of a surface with 8 bits per pixel that are not the ones of a tiled part of the source inside of an area,
 * or not 0 outside of it. The source is 8 pixels wide and its pixels are numbered from 1.
 */
static int CountWrongTiledPixels(SDL_Surface *surface, const SDL_Rect *area, const SDL_Rect *tile, int scale)
{
    int x, y, wrong = 0;

    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            const SDL_Point point = { x, y };
            int expected = 0;

            if (SDL_PointInRect(&point, area)) {
                const int src_x = tile->x + ((x - area->x) / scale) % tile->w;
                const int src_y = tile->y + ((y - area->y) / scale) % tile->h;
                expected = 1 + src_y * 8 + src_x;
            }
            if (((const Uint8 *)surface->pixels)[y * surface->pitch + x] != expected) {
                ++wrong;
            }
        }
    }
    return wrong;
}

/**
 * Tests that rectangles can be a lot larger than the surfaces, the parts outside of them are clipped
 */
static int SDLCALL surface_testLargeRects(void *arg)
{
    const int max = SDL_MAX_SINT32;
    const int min = SDL_MIN_SINT32;
    const int large = 1 << 30;
    const SDL_Rect first_pixel = { 0, 0, 1, 1 };
    const SDL_Rect whole_src = { 0, 0, 8, 8 };
    const SDL_Rect whole_dst = { 0, 0, 16, 12 };
    const SDL_Rect nothing = { 0, 0, 0, 0 };
    const SDL_Rect large_rect = { 0, 0, large, large };
    const SDL_Rect max_rect = { 0, 0, max, max };
    /* Rectangles in the destination, and the visible part of them */
    const struct {
        SDL_Rect rect;
        SDL_Rect visible;
    } areas[] = {
        { { 3, 2, 5, 4 }, { 3, 2, 5, 4 } },
        { { 0, 0, 1000, 1000 }, { 0, 0, 16, 12 } },
        { { 0, 0, large, large }, { 0, 0, 16, 12 } },
        { { 0, 0, max, max }, { 0, 0, 16, 12 } },
        { { 3, 2, max, max }, { 3, 2, 13, 10 } },
        { { -large, -large, max, max }, { 0, 0, 16, 12 } },
        { { -large, 2, large + 4, 3 }, { 0, 2, 4, 3 } },
        { { min, min, max, max }, { 0, 0, 0, 0 } },
        { { max, 0, max, 12 }, { 0, 0, 0, 0 } },
        { { 0, large, 16, large }, { 0, 0, 0, 0 } },
        { { 5, 5, min, min }, { 0, 0, 0, 0 } }
    };
    /* Rectangles in the source and the part of them that has pixels, the position in the destination and the part that is drawn there */
    const struct {
        SDL_Rect src;
        SDL_Rect pixels;
        SDL_Rect dst;
        SDL_Rect visible;
    } blits[] = {
        { { 2, 1, 4, 5 }, { 2, 1, 4, 5 }, { 3, 2, 0, 0 }, { 3, 2, 4, 5 } },
        { { 0, 0, 1000, 1000 }, { 0, 0, 8, 8 }, { 3, 2, 0, 0 }, { 3, 2, 8, 8 } },
        { { 0, 0, large, large }, { 0, 0, 8, 8 }, { 3, 2, 0, 0 }, { 3, 2, 8, 8 } },
        { { 2, 1, max, max }, { 2, 1, 6, 7 }, { 3, 2, 0, 0 }, { 3, 2, 6, 7 } },
        { { -large, -large, max, max }, { 0, 0, 8, 8 }, { 3 - large, 2 - large, 0, 0 }, { 3, 2, 8, 8 } },
        { { -large, -large, max, max }, { 0, 0, 8, 8 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
        { { -large, -large, max, max }, { 0, 0, 8, 8 }, { max, max, 0, 0 }, { 0, 0, 0, 0 } },
        { { max, max, max, max }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
        { { 0, 0, 8, 8 }, { 0, 0, 8, 8 }, { large, large, 0, 0 }, { 0, 0, 0, 0 } }
    };
    SDL_Surface *src = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_INDEX8);
    SDL_Surface *dst = SDL_CreateSurface(16, 12, SDL_PIXELFORMAT_INDEX8);
    SDL_Surface *index4 = SDL_CreateSurface(16, 12, SDL_PIXELFORMAT_INDEX4MSB);
    int i, x, y, wrong;

    SDLTest_AssertCheck(src && dst && index4, "SDL_CreateSurface()");
    if (!src || !dst || !index4) {
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
        SDL_DestroySurface(index4);
        return TEST_ABORTED;
    }
    for (y = 0; y < src->h; ++y) {
        for (x = 0; x < src->w; ++x) {
            ((Uint8 *)src->pixels)[y * src->pitch + x] = (Uint8)(1 + y * 8 + x);
        }
    }

    for (i = 0; i < SDL_arraysize(areas); ++i) {
        const SDL_Rect *rect = &areas[i].rect;
        const SDL_Rect *visible = &areas[i].visible;

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_FillSurfaceRect, (dst, rect, 1));
        wrong = CountWrongTiledPixels(dst, visible, &first_pixel, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_FillSurfaceRect() with {%d,%d,%d,%d}, wrong pixels: %d", rect->x, rect->y, rect->w, rect->h, wrong);

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_BlitSurfaceTiled, (src, NULL, dst, rect));
        wrong = CountWrongTiledPixels(dst, visible, &whole_src, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurfaceTiled() to {%d,%d,%d,%d}, wrong pixels: %d", rect->x, rect->y, rect->w, rect->h, wrong);

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_BlitSurfaceTiledWithScale, (src, NULL, 1.0f, SDL_SCALEMODE_NEAREST, dst, rect));
        wrong = CountWrongTiledPixels(dst, visible, &whole_src, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurfaceTiledWithScale() to {%d,%d,%d,%d}, wrong pixels: %d", rect->x, rect->y, rect->w, rect->h, wrong);
    }

    for (i = 0; i < SDL_arraysize(blits); ++i) {
        const SDL_Rect *rect = &blits[i].src;
        const SDL_Rect *pixels = &blits[i].pixels;
        const SDL_Rect *tiled = SDL_RectEmpty(pixels) ? &nothing : &whole_dst;

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_BlitSurface, (src, rect, dst, &blits[i].dst));
        wrong = CountWrongTiledPixels(dst, &blits[i].visible, pixels, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurface() from {%d,%d,%d,%d} to %d,%d, wrong pixels: %d",
                            rect->x, rect->y, rect->w, rect->h, blits[i].dst.x, blits[i].dst.y, wrong);

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_BlitSurfaceTiled, (src, rect, dst, NULL));
        wrong = CountWrongTiledPixels(dst, tiled, pixels, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurfaceTiled() from {%d,%d,%d,%d}, wrong pixels: %d", rect->x, rect->y, rect->w, rect->h, wrong);

        CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
        CHECK_FUNC(SDL_BlitSurfaceTiledWithScale, (src, rect, 1.0f, SDL_SCALEMODE_NEAREST, dst, NULL));
        wrong = CountWrongTiledPixels(dst, tiled, pixels, 1);
        SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurfaceTiledWithScale() from {%d,%d,%d,%d}, wrong pixels: %d", rect->x, rect->y, rect->w, rect->h, wrong);
    }

    /* The destination is twice as large as the source here, also for the part of it that has pixels */
    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
    CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &large_rect, dst, &max_rect, SDL_SCALEMODE_NEAREST));
    wrong = CountWrongTiledPixels(dst, &whole_dst, &whole_src, 2);
    SDLTest_AssertCheck(wrong == 0, "SDL_BlitSurfaceScaled() with twice the size, wrong pixels: %d", wrong);

    /* Only filling the whole surface is supported with this format */
    CHECK_FUNC(SDL_FillSurfaceRect, (index4, &max_rect, 5));
    wrong = 0;
    for (y = 0; y < index4->h; ++y) {
        for (x = 0; x < index4->w / 2; ++x) {
            if (((const Uint8 *)index4->pixels)[y * index4->pitch + x] != 0x55) {
                ++wrong;
            }
        }
    }
    SDLTest_AssertCheck(wrong == 0, "SDL_FillSurfaceRect() with SDL_PIXELFORMAT_INDEX4MSB, wrong bytes: %d", wrong);

    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
    SDL_DestroySurface(index4);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testFlip(void *arg)
{
    SDL_Surface *surface;
    Uint8 *pixels;
    int offset;
    const char *expectedError;

    surface = SDL_CreateSurface(3, 3, SDL_PIXELFORMAT_RGB24);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");

    SDL_ClearError();
    expectedError = "Parameter 'surface' is invalid";
    SDL_FlipSurface(NULL, SDL_FLIP_HORIZONTAL);
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    SDL_ClearError();
    expectedError = "Parameter 'flip' is invalid";
    SDL_FlipSurface(surface, SDL_FLIP_NONE);
    SDLTest_AssertCheck(SDL_strcmp(SDL_GetError(), expectedError) == 0,
                        "Expected \"%s\", got \"%s\"", expectedError, SDL_GetError());

    pixels = (Uint8 *)surface->pixels;
    *pixels = 0xFF;
    offset = 0;

    SDLTest_AssertPass("Call to SDL_FlipSurface(surface, SDL_FLIP_VERTICAL)");
    CHECK_FUNC(SDL_FlipSurface, (surface, SDL_FLIP_VERTICAL));
    SDLTest_AssertCheck(pixels[offset] == 0x00,
                        "Expected pixels[%d] == 0x00 got 0x%.2X", offset, pixels[offset]);
    offset = 2 * surface->pitch;
    SDLTest_AssertCheck(pixels[offset] == 0xFF,
                        "Expected pixels[%d] == 0xFF got 0x%.2X", offset, pixels[offset]);

    SDLTest_AssertPass("Call to SDL_FlipSurface(surface, SDL_FLIP_HORIZONTAL)");
    CHECK_FUNC(SDL_FlipSurface, (surface, SDL_FLIP_HORIZONTAL));
    SDLTest_AssertCheck(pixels[offset] == 0x00,
                        "Expected pixels[%d] == 0x00 got 0x%.2X", offset, pixels[offset]);
    offset += (surface->w - 1) * SDL_BYTESPERPIXEL(surface->format);
    SDLTest_AssertCheck(pixels[offset] == 0xFF,
                        "Expected pixels[%d] == 0xFF got 0x%.2X", offset, pixels[offset]);

    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests flipping surfaces that are a part of a larger image
 */
static int SDLCALL surface_testFlipView(void *arg)
{
    /* Two rows with 4 or 8 pixels each, the surface has the first 3 pixels of each row */
    const struct {
        SDL_PixelFormat format;
        Uint8 image[4];
        Uint8 expected[4];
    } bitmaps[] = {
        { SDL_PIXELFORMAT_INDEX4MSB, { 0x12, 0x34, 0x56, 0x78 }, { 0x56, 0x74, 0x12, 0x38 } },
        { SDL_PIXELFORMAT_INDEX4LSB, { 0x21, 0x43, 0x65, 0x87 }, { 0x65, 0x47, 0x21, 0x83 } },
        { SDL_PIXELFORMAT_INDEX1MSB, { 0xB5, 0x11, 0x4A, 0x22 }, { 0x55, 0x11, 0xAA, 0x22 } },
        { SDL_PIXELFORMAT_INDEX1LSB, { 0xB5, 0x11, 0x4A, 0x22 }, { 0xB2, 0x11, 0x4D, 0x22 } },
    };
    const SDL_FlipMode modes[] = {
        SDL_FLIP_VERTICAL, SDL_FLIP_HORIZONTAL, SDL_FLIP_HORIZONTAL_AND_VERTICAL
    };
    const int image_size = 8;
    const int offset = 4; /* The surface is the lower right quarter of the image */
    Uint32 image[8 * 8 + 8]; /* The last row is not a part of the image */
    Uint32 expected[SDL_arraysize(image)];
    Uint8 bitmap[4];
    SDL_Surface *surface;
    int i, x, y;

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (x = 0; x < SDL_arraysize(image); ++x) {
            image[x] = 0xFF000000 | (Uint32)x;
            expected[x] = image[x];
        }
        for (y = 0; y < offset; ++y) {
            for (x = 0; x < offset; ++x) {
                const int src_x = (modes[i] & SDL_FLIP_HORIZONTAL) ? (offset - 1 - x) : x;
                const int src_y = (modes[i] & SDL_FLIP_VERTICAL) ? (offset - 1 - y) : y;
                expected[(offset + y) * image_size + offset + x] = image[(offset + src_y) * image_size + offset + src_x];
            }
        }

        surface = SDL_CreateSurfaceFrom(offset, offset, SDL_PIXELFORMAT_ARGB8888, &image[offset * image_size + offset], image_size * (int)sizeof(image[0]));
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
        CHECK_FUNC(SDL_FlipSurface, (surface, modes[i]));
        SDL_DestroySurface(surface);

        for (x = 0; x < SDL_arraysize(image); ++x) {
            if (image[x] != expected[x]) {
                break;
            }
        }
        SDLTest_AssertCheck(x == SDL_arraysize(image), "Flip mode %d should only flip the surface, first wrong pixel at %d,%d", (int)modes[i], x % image_size, x / image_size);
    }

    for (i = 0; i < SDL_arraysize(bitmaps); ++i) {
        SDL_memcpy(bitmap, bitmaps[i].image, sizeof(bitmap));
        surface = SDL_CreateSurfaceFrom(3, 2, bitmaps[i].format, bitmap, 2);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
        CHECK_FUNC(SDL_FlipSurface, (surface, SDL_FLIP_VERTICAL));
        SDL_DestroySurface(surface);
        SDLTest_AssertCheck(SDL_memcmp(bitmap, bitmaps[i].expected, sizeof(bitmap)) == 0,
                            "%s: expected 0x%.2x,0x%.2x,0x%.2x,0x%.2x, got 0x%.2x,0x%.2x,0x%.2x,0x%.2x",
                            SDL_GetPixelFormatName(bitmaps[i].format),
                            bitmaps[i].expected[0], bitmaps[i].expected[1], bitmaps[i].expected[2], bitmaps[i].expected[3],
                            bitmap[0], bitmap[1], bitmap[2], bitmap[3]);
    }

    return TEST_COMPLETED;
}

/**
 * Tests flipping YUV surfaces, this has to work or fail, but not to give a wrong image
 */
static int SDLCALL surface_testFlipYUV(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        bool packed;
    } formats[] = {
        { SDL_PIXELFORMAT_YUY2, true },
        { SDL_PIXELFORMAT_UYVY, true },
        { SDL_PIXELFORMAT_YVYU, true },
        { SDL_PIXELFORMAT_YV12, false },
        { SDL_PIXELFORMAT_IYUV, false },
        { SDL_PIXELFORMAT_NV12, false },
        { SDL_PIXELFORMAT_NV21, false },
    };
    const int size = 8;
    const SDL_Rect top = { 0, 0, 8, 4 };
    const SDL_Rect bottom = { 0, 4, 8, 4 };
    Uint8 jpeg[8 * 16];
    SDL_Surface *image, *yuv, *surface;
    Uint8 top_r, top_b, bottom_r, bottom_b;
    bool ok;
    int i;

    /* Red above blue */
    image = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");
    if (!image) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_FillSurfaceRect, (image, &top, SDL_MapSurfaceRGB(image, 0xff, 0x00, 0x00)));
    CHECK_FUNC(SDL_FillSurfaceRect, (image, &bottom, SDL_MapSurfaceRGB(image, 0x00, 0x00, 0xff)));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i].format);

        yuv = SDL_ConvertSurface(image, formats[i].format);
        if (!yuv) {
            SDLTest_Log("Can't convert to %s: %s", name, SDL_GetError());
            continue;
        }

        ok = SDL_FlipSurface(yuv, SDL_FLIP_VERTICAL);
        if (formats[i].packed) {
            SDLTest_AssertCheck(ok, "SDL_FlipSurface(%s, SDL_FLIP_VERTICAL)", name);
        } else {
            SDLTest_AssertPass("SDL_FlipSurface(%s, SDL_FLIP_VERTICAL) returned %s", name, ok ? "true" : "false");
        }

        surface = SDL_ConvertSurface(yuv, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(surface != NULL, "Convert %s to SDL_PIXELFORMAT_XRGB8888", name);
        if (surface) {
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 2, 1, &top_r, NULL, &top_b, NULL));
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 2, size - 2, &bottom_r, NULL, &bottom_b, NULL));
            if (ok) {
                SDLTest_AssertCheck(top_r < 0x20 && top_b > 0xE0, "The top should be blue, got red %d, blue %d", top_r, top_b);
                SDLTest_AssertCheck(bottom_r > 0xE0 && bottom_b < 0x20, "The bottom should be red, got red %d, blue %d", bottom_r, bottom_b);
            } else {
                SDLTest_AssertCheck(top_r > 0xE0 && top_b < 0x20, "The top should still be red, got red %d, blue %d", top_r, top_b);
                SDLTest_AssertCheck(bottom_r < 0x20 && bottom_b > 0xE0, "The bottom should still be blue, got red %d, blue %d", bottom_r, bottom_b);
            }
            SDL_DestroySurface(surface);
        }
        SDL_DestroySurface(yuv);
    }
    SDL_DestroySurface(image);

    /* The pitch of a JPEG surface is the size of the data */
    for (i = 0; i < SDL_arraysize(jpeg); ++i) {
        jpeg[i] = (Uint8)i;
    }
    surface = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_MJPG, jpeg, 16);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(SDL_PIXELFORMAT_MJPG)");
    if (surface) {
        ok = SDL_FlipSurface(surface, SDL_FLIP_VERTICAL);
        SDLTest_AssertCheck(!ok, "SDL_FlipSurface(SDL_PIXELFORMAT_MJPG) should fail");
        SDL_DestroySurface(surface);
    }
    for (i = 0; i < SDL_arraysize(jpeg); ++i) {
        if (jpeg[i] != (Uint8)i) {
            break;
        }
    }
    SDLTest_AssertCheck(i == SDL_arraysize(jpeg), "The JPEG data should not change");

    return TEST_COMPLETED;
}

/**
 * Tests flipping a surface after it was RLE encoded by a blit
 */
static int SDLCALL surface_testFlipRLE(void *arg)
{
    const struct {
        SDL_FlipMode flip;
        Uint32 expected[4];
    } modes[] = {
        { SDL_FLIP_HORIZONTAL, { 0x222222, 0x111111, 0xABCDEF, 0x333333 } },
        { SDL_FLIP_VERTICAL, { 0x333333, 0xABCDEF, 0x111111, 0x222222 } },
        { SDL_FLIP_HORIZONTAL_AND_VERTICAL, { 0xABCDEF, 0x333333, 0x222222, 0x111111 } }
    };
    const Uint32 image[4] = { 0x111111, 0x222222, 0x333333, 0xFF00FF };
    const Uint32 key = 0xFF00FF;
    const Uint32 background = 0xABCDEF;
    Uint32 pixels[4];
    SDL_Surface *surface, *dst;
    int i, j, k;

    dst = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        /* Without RLE, with RLE, and with RLE and pixels that belong to the application */
        for (j = 0; j < 3; ++j) {
            if (j == 2) {
                surface = SDL_CreateSurfaceFrom(2, 2, SDL_PIXELFORMAT_XRGB8888, pixels, 2 * (int)sizeof(pixels[0]));
            } else {
                surface = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_XRGB8888);
            }
            SDLTest_AssertCheck(surface != NULL, "Create a surface with RLE %s and %s pixels", (j > 0) ? "enabled" : "disabled", (j == 2) ? "preallocated" : "own");
            if (!surface) {
                continue;
            }
            SDL_memcpy(surface->pixels, image, sizeof(image));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));
            CHECK_FUNC(SDL_SetSurfaceRLE, (surface, (j > 0)));

            /* This is when the surface is encoded */
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));

            CHECK_FUNC(SDL_FlipSurface, (surface, modes[i].flip));
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
            for (k = 0; k < 4; ++k) {
                const Uint32 actual = ((Uint32 *)((Uint8 *)dst->pixels + (k / 2) * dst->pitch))[k % 2] & 0xFFFFFF;
                SDLTest_AssertCheck(actual == modes[i].expected[k], "Flip mode %d, pixel %d,%d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32,
                                    (int)modes[i].flip, k % 2, k / 2, modes[i].expected[k], actual);
            }
            SDL_DestroySurface(surface);
        }
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests filling a part of a surface after it was RLE encoded by a blit
 */
static int SDLCALL surface_testFillRLE(void *arg)
{
    const Uint32 image[4] = { 0x111111, 0x222222, 0x333333, 0xFF00FF };
    const Uint32 key = 0xFF00FF;
    const Uint32 background = 0xABCDEF;
    const Uint32 color = 0x445566;
    const SDL_Rect left = { 0, 0, 1, 2 };
    Uint32 pixels[4];
    SDL_Surface *surface, *dst;
    int i, j, k;

    dst = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    /* A surface with its own pixels, and one with pixels that belong to the application */
    for (i = 0; i < 2; ++i) {
        const char *name = (i == 1) ? "preallocated" : "own";

        for (j = 0; j < 2; ++j) {
            const bool lock = (j == 1);
            bool filled;

            if (i == 1) {
                surface = SDL_CreateSurfaceFrom(2, 2, SDL_PIXELFORMAT_XRGB8888, pixels, 2 * (int)sizeof(pixels[0]));
            } else {
                surface = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_XRGB8888);
            }
            SDLTest_AssertCheck(surface != NULL, "Create a surface with %s pixels", name);
            if (!surface) {
                continue;
            }
            SDL_memcpy(surface->pixels, image, sizeof(image));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));
            CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));

            /* This is when the surface is encoded */
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));

            if (lock) {
                CHECK_FUNC(SDL_LockSurface, (surface));
            }
            filled = SDL_FillSurfaceRect(surface, &left, color);
            if (lock) {
                SDL_UnlockSurface(surface);
            }
            if (lock || i == 1) {
                SDLTest_AssertCheck(filled, "Fill a surface with %s pixels, locked: %d", name, lock);
            } else {
                /* The pixels are not available without a lock, so this may fail */
                SDLTest_AssertPass("Fill a surface with %s pixels, locked: %d, returned: %d", name, lock, filled);
            }

            /* The next blit shows the change if the fill was successful */
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
            for (k = 0; k < 4; ++k) {
                const Uint32 actual = ((Uint32 *)((Uint8 *)dst->pixels + (k / 2) * dst->pitch))[k % 2] & 0xFFFFFF;
                Uint32 expected = (image[k] == key) ? background : image[k];
                if (filled && (k % 2) == 0) {
                    expected = color;
                }
                SDLTest_AssertCheck(actual == expected, "Pixel %d,%d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32, k % 2, k / 2, expected, actual);
            }
            SDL_DestroySurface(surface);
        }
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests blitting surfaces with 10 bits per channel, a colorkey and an alpha mod with and without RLE
 */
static int SDLCALL surface_testRLEAlphaMod10Bit(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_XBGR2101010
    };
    const Uint8 alphas[] = { 255, 128, 100, 0 };
    const Uint32 key = 0x3FF003FF;
    const Uint32 image[4] = { 0x3FFFFFFF, 0x3FF003FF, 0x00000000, 0x20080200 };
    const Uint32 background = 0x10040100;
    const SDL_Rect full = { 0, 0, 4, 1 };
    const SDL_Rect clipped = { 1, 0, 3, 1 };
    /* The blitters may use only 8 bits of each channel */
    const int tolerance = 8;
    int i, j, k, x, shift;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *dst = SDL_CreateSurface(4, 1, formats[i]);
        SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
        if (!dst) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(alphas); ++j) {
            /* Without RLE, with RLE, and with RLE for only a part of the surface */
            for (k = 0; k < 3; ++k) {
                const SDL_Rect *rect = (k == 2) ? &clipped : &full;
                SDL_Surface *src = SDL_CreateSurface(4, 1, formats[i]);
                SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
                if (!src) {
                    SDL_DestroySurface(dst);
                    return TEST_ABORTED;
                }
                SDL_memcpy(src->pixels, image, sizeof(image));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alphas[j]));
                CHECK_FUNC(SDL_SetSurfaceRLE, (src, (k > 0)));

                for (x = 0; x < 4; ++x) {
                    ((Uint32 *)dst->pixels)[x] = background;
                }
                CHECK_FUNC(SDL_BlitSurface, (src, rect, dst, rect));

                for (x = 0; x < 4; ++x) {
                    const Uint32 actual = ((Uint32 *)dst->pixels)[x];
                    const int alpha = (x < rect->x || image[x] == key) ? 0 : alphas[j];
                    for (shift = 0; shift < 30; shift += 10) {
                        const int expected = (int)(((image[x] >> shift) & 0x3FF) * alpha + ((background >> shift) & 0x3FF) * (255 - alpha)) / 255;
                        const int channel = (int)((actual >> shift) & 0x3FF);
                        SDLTest_AssertCheck(SDL_abs(channel - expected) <= tolerance, "%s pixel %d, bits %d to %d, alpha mod %d, RLE %s%s, expected: %d, got: %d",
                                            SDL_GetPixelFormatName(formats[i]), x, shift, shift + 9, alphas[j], (k > 0) ? "enabled" : "disabled", (k == 2) ? ", clipped" : "", expected, channel);
                    }
                }
                SDL_DestroySurface(src);
            }
        }
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/* Memory functions that refuse to allocate memory on this thread, and remember the smallest size that was requested */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int num_requests;
    size_t smallest;
} refused_memory;

static void *SDLCALL RefusedMemoryMalloc(size_t size)
{
    if (SDL_GetCurrentThreadID() != refused_memory.thread) {
        return refused_memory.malloc_func(size);
    }
    if (refused_memory.num_requests++ == 0 || size < refused_memory.smallest) {
        refused_memory.smallest = size;
    }
    return NULL;
}

/**
 * Tests that the memory for RLE data is large enough if its size doesn't fit into 32 bits
 */
static int SDLCALL surface_testRLEHugeSurface(void *arg)
{
    /* The worst case sizes of these surfaces are a few bytes more than 4 GB */
    const struct
    {
        SDL_PixelFormat src_format;
        SDL_PixelFormat dst_format;
        bool colorkey;
        int width;
        int height;
    } tests[] = {
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, false, 1, 268435456 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565, false, 1, 306783379 },
        { SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_RGB332, true, 2, 715827883 },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB24, true, 1, 858993460 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XRGB8888, true, 1, 536870912 }
    };
    const SDL_Rect srcrect = { 0, 2, 1, 1 };
    size_t size = 0;
    Uint8 *pixels;
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        size = SDL_max(size, (size_t)tests[i].height * tests[i].width * SDL_BYTESPERPIXEL(tests[i].src_format));
    }
    if (sizeof(void *) < 8) {
        SDLTest_Log("The address space is too small");
        return TEST_SKIPPED;
    }
    /* Only a few bytes of this are used */
    pixels = (Uint8 *)SDL_malloc(size);
    if (!pixels) {
        SDLTest_Log("Can't allocate the pixels: %s", SDL_GetError());
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const char *src_name = SDL_GetPixelFormatName(tests[i].src_format);
        const char *dst_name = SDL_GetPixelFormatName(tests[i].dst_format);
        const int pitch = tests[i].width * SDL_BYTESPERPIXEL(tests[i].src_format);
        /* An opaque surface has all its pixels in the RLE data, in the format of the destination */
        const size_t needed = (size_t)tests[i].height * tests[i].width * SDL_BYTESPERPIXEL(tests[i].dst_format);
        SDL_Surface *src = SDL_CreateSurfaceFrom(tests[i].width, tests[i].height, tests[i].src_format, pixels, pitch);
        SDL_Surface *dst = SDL_CreateSurface(1, 1, tests[i].dst_format);
        bool blitted;
        Uint8 r, g, b;

        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create a %dx%d %s surface and a %s surface", tests[i].width, tests[i].height, src_name, dst_name);
        if (!src || !dst) {
            SDL_free(pixels);
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_WriteSurfacePixel, (src, srcrect.x, srcrect.y, 0xFF, 0x00, 0xFF, 0xFF));
        CHECK_FUNC(SDL_SetSurfaceRLE, (src, true));
        if (tests[i].colorkey) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
        } else {
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
        }

        refused_memory.thread = SDL_GetCurrentThreadID();
        refused_memory.num_requests = 0;
        refused_memory.smallest = 0;
        SDL_GetMemoryFunctions(&refused_memory.malloc_func, &refused_memory.calloc_func, &refused_memory.realloc_func, &refused_memory.free_func);
        SDL_SetMemoryFunctions(RefusedMemoryMalloc, refused_memory.calloc_func, refused_memory.realloc_func, refused_memory.free_func);
        blitted = SDL_BlitSurface(src, &srcrect, dst, NULL);
        SDL_SetMemoryFunctions(refused_memory.malloc_func, refused_memory.calloc_func, refused_memory.realloc_func, refused_memory.free_func);

        SDLTest_AssertCheck(refused_memory.num_requests == 0 || refused_memory.smallest >= needed,
                            "Memory for the RLE data, expected: none or at least %" SDL_PRIu64 " bytes, got: %d request(s) of %" SDL_PRIu64 " bytes",
                            (Uint64)needed, refused_memory.num_requests, (Uint64)refused_memory.smallest);

        /* It works without the RLE data as well */
        SDLTest_AssertCheck(blitted, "SDL_BlitSurface() from %s to %s", src_name, dst_name);
        CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 0, 0, &r, &g, &b, NULL));
        SDLTest_AssertCheck(r == 0xFF && g == 0x00 && b == 0xFF, "Blitted pixel, expected: 0xff,0x00,0xff, got: 0x%.2x,0x%.2x,0x%.2x", r, g, b);

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/* Blits a surface with one row without RLE, with RLE, and with RLE and without its first pixel. The results have to be the same. */
static void CheckBlitWithRLE(SDL_Surface *src, SDL_Surface *dst, SDL_Color background, const SDL_Color *expected, int tolerance, const char *description)
{
    const char *variants[] = { "without RLE", "with RLE", "with RLE and clipping" };
    int i, x;

    for (i = 0; i < SDL_arraysize(variants); ++i) {
        SDL_Rect rect = { 0, 0, src->w, 1 };
        if (i == 2) {
            ++rect.x;
            --rect.w;
        }

        for (x = 0; x < dst->w; ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (dst, x, 0, background.r, background.g, background.b, background.a));
        }
        CHECK_FUNC(SDL_SetSurfaceRLE, (src, (i > 0)));
        CHECK_FUNC(SDL_BlitSurface, (src, &rect, dst, &rect));

        for (x = 0; x < dst->w; ++x) {
            const SDL_Color color = (x < rect.x) ? background : expected[x];
            const int alpha = SDL_ISPIXELFORMAT_ALPHA(dst->format) ? color.a : 0xFF;
            Uint8 r, g, b, a;
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, 0, &r, &g, &b, &a));
            SDLTest_AssertCheck(SDL_abs(r - color.r) <= tolerance && SDL_abs(g - color.g) <= tolerance && SDL_abs(b - color.b) <= tolerance && SDL_abs(a - alpha) <= tolerance,
                                "%s to %s, %s, %s, pixel %d, expected: 0x%.2x,0x%.2x,0x%.2x,0x%.2x, got: 0x%.2x,0x%.2x,0x%.2x,0x%.2x",
                                SDL_GetPixelFormatName(src->format), SDL_GetPixelFormatName(dst->format), description, variants[i], x,
                                color.r, color.g, color.b, (unsigned int)alpha, r, g, b, a);
        }
    }
}

/**
 * Tests blitting surfaces with a palette and a colorkey with and without RLE
 */
static int SDLCALL surface_testRLEColorkeyIndexed(void *arg)
{
    const SDL_Color colors[4] = {
        { 0x11, 0x22, 0x33, 0xff }, { 0x44, 0x55, 0x66, 0xff }, { 0x77, 0x88, 0x99, 0xff }, { 0xaa, 0xbb, 0xcc, 0xff }
    };
    const Uint8 image[6] = { 0, 1, 1, 2, 0, 1 };
    const int background = 3;
    SDL_Surface *src, *dst;
    SDL_Palette *palette;
    int key, x;

    src = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_INDEX8);
    dst = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_INDEX8);
    palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDLTest_AssertCheck(src != NULL && dst != NULL && palette != NULL, "Create two surfaces and a palette");
    if (!src || !dst || !palette) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
    CHECK_FUNC(SDL_SetSurfacePalette, (dst, palette));
    SDL_memcpy(src->pixels, image, sizeof(image));

    for (key = 0; key < 3; ++key) {
        char description[32];
        SDL_Color expected[6];

        for (x = 0; x < SDL_arraysize(image); ++x) {
            expected[x] = colors[(image[x] == key) ? background : image[x]];
        }
        (void)SDL_snprintf(description, sizeof(description), "colorkey %d", key);
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, key));
        CheckBlitWithRLE(src, dst, colors[background], expected, 0, description);
    }

    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 * Tests changing the colorkey of a surface after it was RLE encoded by a blit
 */
static int SDLCALL surface_testRLEColorkeyChange(void *arg)
{
    const Uint32 image[3] = { 0xFF0000, 0x00FF00, 0x0000FF };
    const Uint32 background = 0x808080;
    /* The index of the key in the image, or -1 for no key */
    const int keys[] = { 0, 1, 1, 2, -1, 2, 0 };
    SDL_Surface *src, *dst;
    int i, j, x;

    dst = SDL_CreateSurface(3, 1, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    for (i = 0; i < 2; ++i) {
        src = SDL_CreateSurface(3, 1, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(src != NULL, "SDL_CreateSurface()");
        if (!src) {
            SDL_DestroySurface(dst);
            return TEST_ABORTED;
        }
        SDL_memcpy(src->pixels, image, sizeof(image));
        CHECK_FUNC(SDL_SetSurfaceRLE, (src, (i > 0)));

        for (j = 0; j < SDL_arraysize(keys); ++j) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, (keys[j] >= 0), (keys[j] >= 0) ? image[keys[j]] : 0));
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
            for (x = 0; x < 3; ++x) {
                const Uint32 expected = (x == keys[j]) ? background : image[x];
                const Uint32 actual = ((Uint32 *)dst->pixels)[x] & 0xFFFFFF;
                SDLTest_AssertCheck(actual == expected, "RLE %s, blit %d, the colorkey is pixel %d, pixel %d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32,
                                    (i > 0) ? "enabled" : "disabled", j, keys[j], x, expected, actual);
            }
        }
        SDL_DestroySurface(src);
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests that surfaces with a colorkey and an alpha mod are copied with SDL_BLENDMODE_NONE, with and without RLE
 */
static int SDLCALL surface_testRLEAlphaModNone(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_BGRX8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_RGB332
    };
    const Uint8 alpha_mods[] = { 0, 100, 128, 255 };
    const SDL_Color background = { 0xFF, 0x00, 0x00, 0xFF };
    const SDL_Color key = { 0xFF, 0x00, 0xFF, 0xFF };
    const SDL_Color image[5] = {
        { 0x00, 0xFF, 0x00, 0xFF }, { 0xFF, 0x00, 0xFF, 0xFF }, { 0x00, 0x00, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF, 0xFF }, { 0xFF, 0x00, 0xFF, 0xFF }
    };
    SDL_Color expected[5];
    int i, j, x;

    for (x = 0; x < SDL_arraysize(image); ++x) {
        expected[x] = (SDL_memcmp(&image[x], &key, sizeof(key)) == 0) ? background : image[x];
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, formats[i]);
        SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(image), 1, formats[i]);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create two %s surfaces", SDL_GetPixelFormatName(formats[i]));
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        for (x = 0; x < SDL_arraysize(image); ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, image[x].r, image[x].g, image[x].b, image[x].a));
        }
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, key.r, key.g, key.b)));
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_NONE));

        for (j = 0; j < SDL_arraysize(alpha_mods); ++j) {
            char description[32];
            (void)SDL_snprintf(description, sizeof(description), "alpha mod %d", alpha_mods[j]);
            CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[j]));
            CheckBlitWithRLE(src, dst, background, expected, 0, description);
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blending RGB332 surfaces with a colorkey and an alpha mod, with and without RLE
 */
static int SDLCALL surface_testRLEAlphaMod8Bit(void *arg)
{
    const Uint8 alpha_mods[] = { 100, 128, 200, 255 };
    const SDL_Color background = { 0x00, 0x00, 0x00, 0xFF };
    /* The second pixel is the colorkey */
    const SDL_Color image[4] = {
        { 0xFF, 0xFF, 0xFF, 0xFF }, { 0xFF, 0x00, 0xFF, 0xFF }, { 0x00, 0xFF, 0x00, 0xFF }, { 0xFF, 0xFF, 0x00, 0xFF }
    };
    SDL_Surface *src, *dst;
    int i, x;

    src = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_RGB332);
    dst = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_RGB332);
    SDLTest_AssertCheck(src != NULL && dst != NULL, "Create two surfaces");
    if (!src || !dst) {
        return TEST_ABORTED;
    }
    for (x = 0; x < SDL_arraysize(image); ++x) {
        CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, image[x].r, image[x].g, image[x].b, image[x].a));
    }
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, image[1].r, image[1].g, image[1].b)));
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));

    for (i = 0; i < SDL_arraysize(alpha_mods); ++i) {
        const int alpha = alpha_mods[i];
        char description[32];
        SDL_Color expected[4];

        for (x = 0; x < SDL_arraysize(image); ++x) {
            expected[x] = background;
            if (x != 1) {
                /* The background is black */
                expected[x].r = (Uint8)(image[x].r * alpha / 255);
                expected[x].g = (Uint8)(image[x].g * alpha / 255);
                expected[x].b = (Uint8)(image[x].b * alpha / 255);
            }
        }
        (void)SDL_snprintf(description, sizeof(description), "alpha mod %d", alpha);
        CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[i]));
        /* The format has 4 levels of blue, so they are 85 apart */
        CheckBlitWithRLE(src, dst, background, expected, 85, description);
    }
    SDL_DestroySurface(src);
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests the alpha channel of the destination after blending translucent surfaces, with and without RLE
 */
static int SDLCALL surface_testRLEDestinationAlpha(void *arg)
{
    const SDL_PixelFormat src_formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_BGRA8888
    };
    const struct
    {
        SDL_PixelFormat format;
        int tolerance;
    } destinations[] = {
        { SDL_PIXELFORMAT_ARGB8888, 1 },
        { SDL_PIXELFORMAT_ABGR8888, 1 },
        { SDL_PIXELFORMAT_RGBA8888, 1 },
        { SDL_PIXELFORMAT_XRGB8888, 1 },
        /* 32 levels of a color are 8 or 9 apart */
        { SDL_PIXELFORMAT_ARGB1555, 17 },
        { SDL_PIXELFORMAT_XRGB1555, 17 }
    };
    const SDL_Color backgrounds[] = {
        { 0x00, 0x00, 0x00, 0x00 }, { 0x20, 0x40, 0x80, 0x80 }, { 0x20, 0x40, 0x80, 0xFF }
    };
    const SDL_Color image[7] = {
        { 0xFF, 0x00, 0x00, 0xFF }, { 0xFF, 0x00, 0x00, 0x40 }, { 0x00, 0xFF, 0x00, 0x80 }, { 0x10, 0x20, 0x30, 0x01 },
        { 0x00, 0x00, 0xFF, 0x00 }, { 0x60, 0x70, 0x80, 0xFE }, { 0x00, 0x00, 0xFF, 0xFF }
    };
    int i, j, k, x;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        for (j = 0; j < SDL_arraysize(destinations); ++j) {
            SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, src_formats[i]);
            SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(image), 1, destinations[j].format);
            SDLTest_AssertCheck(src != NULL && dst != NULL, "Create a %s surface and a %s surface", SDL_GetPixelFormatName(src_formats[i]), SDL_GetPixelFormatName(destinations[j].format));
            if (!src || !dst) {
                return TEST_ABORTED;
            }
            for (x = 0; x < SDL_arraysize(image); ++x) {
                CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, image[x].r, image[x].g, image[x].b, image[x].a));
            }
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));

            for (k = 0; k < SDL_arraysize(backgrounds); ++k) {
                const SDL_Color background = backgrounds[k];
                char description[32];
                SDL_Color expected[7];

                if (SDL_BYTESPERPIXEL(destinations[j].format) == 2 && background.a != 0xFF) {
                    /* One bit of alpha is only good for opaque pixels */
                    continue;
                }

                /* dstRGB = (srcRGB * srcA) + (dstRGB * (1-srcA)), dstA = srcA + (dstA * (1-srcA)) */
                for (x = 0; x < SDL_arraysize(image); ++x) {
                    const int a = image[x].a;
                    expected[x].r = (Uint8)((image[x].r * a + background.r * (255 - a)) / 255);
                    expected[x].g = (Uint8)((image[x].g * a + background.g * (255 - a)) / 255);
                    expected[x].b = (Uint8)((image[x].b * a + background.b * (255 - a)) / 255);
                    expected[x].a = (Uint8)((255 * a + background.a * (255 - a)) / 255);
                }
                (void)SDL_snprintf(description, sizeof(description), "background alpha %d", background.a);
                CheckBlitWithRLE(src, dst, background, expected, destinations[j].tolerance, description);
            }
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests blits to another colorspace, with and without RLE
 */
static int SDLCALL surface_testRLEColorspace(void *arg)
{
    const struct
    {
        SDL_PixelFormat src_format;
        SDL_PixelFormat dst_format;
        bool colorkey;
    } tests[] = {
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, false },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, false },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XRGB8888, true },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB24, true }
    };
    const SDL_Color background = { 0x00, 0x00, 0x00, 0xFF };
    const SDL_Color image[3] = {
        { 128, 128, 128, 0xFF }, { 188, 0, 255, 0xFF }, { 64, 188, 128, 0xFF }
    };
    /* The same colors in the linear colorspace: ((value / 255 + 0.055) / 1.055) ^ 2.4 * 255 */
    const SDL_Color linear[3] = {
        { 55, 55, 55, 0xFF }, { 128, 0, 255, 0xFF }, { 13, 128, 55, 0xFF }
    };
    int i, x;

    for (i = 0; i < SDL_arraysize(tests) * 2; ++i) {
        const int test = i / 2;
        const bool convert = (i % 2) != 0;
        SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, tests[test].src_format);
        SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(image), 1, tests[test].dst_format);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create a %s surface and a %s surface", SDL_GetPixelFormatName(tests[test].src_format), SDL_GetPixelFormatName(tests[test].dst_format));
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        for (x = 0; x < SDL_arraysize(image); ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, image[x].r, image[x].g, image[x].b, image[x].a));
        }
        if (tests[test].colorkey) {
            /* This color isn't used in the image */
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, 0xFF, 0x00, 0x00)));
        } else {
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
        }
        CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, convert ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB));
        CheckBlitWithRLE(src, dst, background, convert ? linear : image, 1, convert ? "sRGB to linear" : "sRGB to sRGB");
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests the colorkey of surfaces with an alpha channel, with and without RLE
 */
static int SDLCALL surface_testRLEColorkeyBlend(void *arg)
{
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565
    };
    const SDL_Color background = { 0x00, 0x00, 0x00, 0xFF };
    /* The alpha of a pixel doesn't matter for the colorkey */
    const SDL_Color image[5] = {
        { 0xFF, 0x00, 0x00, 0xFF }, { 0xFF, 0x00, 0xFF, 0xFF }, { 0x00, 0xFF, 0x00, 0x80 }, { 0xFF, 0x00, 0xFF, 0x80 }, { 0x00, 0x00, 0xFF, 0xFF }
    };
    const SDL_Color expected[5] = {
        { 0xFF, 0x00, 0x00, 0xFF }, { 0x00, 0x00, 0x00, 0xFF }, { 0x00, 0x80, 0x00, 0xFF }, { 0x00, 0x00, 0x00, 0xFF }, { 0x00, 0x00, 0xFF, 0xFF }
    };
    int i, x;

    for (i = 0; i < SDL_arraysize(dst_formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(image), 1, dst_formats[i]);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create an ARGB8888 surface and a %s surface", SDL_GetPixelFormatName(dst_formats[i]));
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        for (x = 0; x < SDL_arraysize(image); ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, 0, image[x].r, image[x].g, image[x].b, image[x].a));
        }
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, 0xFF, 0x00, 0xFF)));
        /* RGB565 has 64 levels of green and 32 levels of the other colors */
        CheckBlitWithRLE(src, dst, background, expected, (dst_formats[i] == SDL_PIXELFORMAT_RGB565) ? 9 : 1, "blend with colorkey");
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the alpha values of a palette are used for blending if the surface has a colorkey, with and without RLE
 */
static int SDLCALL surface_testRLEColorkeyPaletteAlpha(void *arg)
{
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_INDEX8
    };
    const Uint8 alpha_mods[] = { 255, 128 };
    /* The first color is the key, the last four are only used by INDEX8 destinations */
    SDL_Color colors[8] = {
        { 255, 0, 255, 255 }, { 200, 0, 0, 255 }, { 200, 0, 0, 255 }, { 0, 0, 200, 255 },
        { 0, 0, 0, 255 }, { 100, 0, 0, 255 }, { 50, 0, 0, 255 }, { 0, 0, 100, 255 }
    };
    const SDL_Color background = colors[4];
    const Uint8 image[4] = { 1, 0, 2, 3 };
    SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_INDEX8);
    SDL_Palette *palette = SDL_CreatePalette(SDL_arraysize(colors));
    SDL_Surface *dst;
    int i, j, x, translucent;

    SDLTest_AssertCheck(src != NULL && palette != NULL, "Create an INDEX8 surface and a palette");
    if (!src || !palette) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetSurfacePalette, (src, palette));
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));
    CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
    SDL_memcpy(src->pixels, image, sizeof(image));

    for (i = 0; i < SDL_arraysize(dst_formats); ++i) {
        dst = SDL_CreateSurface(SDL_arraysize(image), 1, dst_formats[i]);
        SDLTest_AssertCheck(dst != NULL, "Create a %s surface", SDL_GetPixelFormatName(dst_formats[i]));
        if (!dst) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, SDL_COLORSPACE_SRGB));
        if (dst_formats[i] == SDL_PIXELFORMAT_INDEX8) {
            CHECK_FUNC(SDL_SetSurfacePalette, (dst, palette));
        }

        for (j = 0; j < SDL_arraysize(alpha_mods); ++j) {
            CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[j]));

            /* The blits have to notice that the palette is changed */
            for (translucent = 0; translucent < 2; ++translucent) {
                char description[64];
                SDL_Color expected[4];

                colors[2].a = translucent ? 128 : 255;
                colors[3].a = translucent ? 0 : 255;
                CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));

                for (x = 0; x < SDL_arraysize(image); ++x) {
                    const SDL_Color *color = &colors[image[x]];
                    const int alpha = (image[x] == 0) ? 0 : (color->a * alpha_mods[j] / 255);

                    /* The background is black */
                    expected[x].r = (Uint8)(color->r * alpha / 255);
                    expected[x].g = (Uint8)(color->g * alpha / 255);
                    expected[x].b = (Uint8)(color->b * alpha / 255);
                    expected[x].a = 255;
                }
                (void)SDL_snprintf(description, sizeof(description), "%s palette, alpha mod %d", translucent ? "translucent" : "opaque", alpha_mods[j]);
                /* RGB565 has 32 levels of red and blue */
                CheckBlitWithRLE(src, dst, background, expected, (dst_formats[i] == SDL_PIXELFORMAT_RGB565) ? 8 : 1, description);
            }
        }
        SDL_DestroySurface(dst);
    }

    /* The pixels are copied if nothing has to be blended. The colors 1 and 2 are the same, but the index doesn't change. */
    dst = SDL_CreateSurface(SDL_arraysize(image), 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(dst != NULL, "Create an INDEX8 surface");
    if (dst) {
        const char *palettes[] = { "opaque palette", "opaque palette with a transparent colorkey", "palette without alpha values", "no palette" };

        CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, 255));
        for (j = 0; j < SDL_arraysize(palettes); ++j) {
            if (j < 3) {
                for (x = 0; x < SDL_arraysize(colors); ++x) {
                    colors[x].a = (j == 2 || (j == 1 && x == 0)) ? 0 : 255;
                }
                CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
            }
            CHECK_FUNC(SDL_SetSurfacePalette, (src, (j < 3) ? palette : NULL));
            CHECK_FUNC(SDL_SetSurfacePalette, (dst, (j < 3) ? palette : NULL));
            for (i = 0; i < 2; ++i) {
                CHECK_FUNC(SDL_SetSurfaceRLE, (src, (i > 0)));
                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 4));
                CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
                for (x = 0; x < SDL_arraysize(image); ++x) {
                    const Uint8 expected = (image[x] == 0) ? 4 : image[x];
                    const Uint8 actual = ((const Uint8 *)dst->pixels)[x];
                    SDLTest_AssertCheck(actual == expected, "INDEX8 to INDEX8, %s, RLE %d, pixel %d, expected: %d, got: %d", palettes[j], i, x, expected, actual);
                }
            }
        }
        SDL_DestroySurface(dst);
    }

    SDL_DestroySurface(src);
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 * Tests blits within the same surface, with and without RLE
 */
static int SDLCALL surface_testRLESameSurface(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888 };
    const Uint32 key = 0xFFFF00FF;
    const Uint32 image[4] = { 0xFF112233, 0xFFFF00FF, 0xFF445566, 0xFF778899 };
    const Uint32 background = 0xFF808080;
    /* A blit to another surface encodes the surface */
    const char *variants[] = { "without RLE", "with RLE", "with RLE after another blit" };
    int i, j, k, x;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool colorkey = !SDL_ISPIXELFORMAT_ALPHA(formats[i]);
        for (j = 0; j < SDL_arraysize(variants); ++j) {
            SDL_Surface *surface = SDL_CreateSurface(12, 1, formats[i]);
            SDL_Surface *other = SDL_CreateSurface(12, 1, formats[i]);
            Uint32 *pixels;

            SDLTest_AssertCheck(surface != NULL && other != NULL, "Create two %s surfaces", SDL_GetPixelFormatName(formats[i]));
            if (!surface || !other) {
                return TEST_ABORTED;
            }
            for (x = 0; x < surface->w; ++x) {
                ((Uint32 *)surface->pixels)[x] = (x < 4) ? image[x] : background;
            }
            if (colorkey) {
                CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));
            } else {
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, SDL_BLENDMODE_BLEND));
            }
            CHECK_FUNC(SDL_SetSurfaceRLE, (surface, (j > 0)));

            if (j == 2) {
                CHECK_FUNC(SDL_BlitSurface, (surface, NULL, other, NULL));
            }

            for (k = 1; k <= 2; ++k) {
                const SDL_Rect srcrect = { 0, 0, 4, 1 };
                const SDL_Rect dstrect = { 4 * k, 0, 4, 1 };
                CHECK_FUNC(SDL_BlitSurface, (surface, &srcrect, surface, &dstrect));
            }

            CHECK_FUNC(SDL_LockSurface, (surface));
            pixels = (Uint32 *)surface->pixels;
            for (x = 0; x < surface->w; ++x) {
                const Uint32 expected = (colorkey && x >= 4 && image[x % 4] == key) ? background : image[x % 4];
                SDLTest_AssertCheck((pixels[x] & 0xFFFFFF) == (expected & 0xFFFFFF), "%s, %s, pixel %d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32,
                                    SDL_GetPixelFormatName(formats[i]), variants[j], x, expected & 0xFFFFFF, pixels[x] & 0xFFFFFF);
            }
            SDL_UnlockSurface(surface);
            SDL_DestroySurface(surface);
            SDL_DestroySurface(other);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the unused bit of 15-bit formats doesn't change the colors when blending, with and without RLE
 */
static int SDLCALL surface_testRLEUnusedBit(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_XBGR1555 };
    const Uint8 alpha_mods[] = { 100, 128 };
    const SDL_Color background = { 0x00, 0x00, 0x00, 0xFF };
    /* The first pixel is the colorkey */
    const SDL_Color image[6] = {
        { 0xFF, 0x00, 0xFF, 0xFF }, { 0x52, 0x52, 0x52, 0xFF }, { 0x00, 0xFF, 0x00, 0xFF }, { 0x52, 0x00, 0x52, 0xFF }, { 0x00, 0x00, 0x00, 0xFF }, { 0xFF, 0xFF, 0xFF, 0xFF }
    };
    int i, j, unused_bit, x;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(SDL_arraysize(image), 1, formats[i]);
        SDL_Surface *dst = SDL_CreateSurface(SDL_arraysize(image), 1, formats[i]);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create two %s surfaces", SDL_GetPixelFormatName(formats[i]));
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, SDL_MapSurfaceRGB(src, image[0].r, image[0].g, image[0].b)));
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_BLEND));

        for (unused_bit = 0; unused_bit < 2; ++unused_bit) {
            CHECK_FUNC(SDL_LockSurface, (src));
            for (x = 0; x < SDL_arraysize(image); ++x) {
                ((Uint16 *)src->pixels)[x] = (Uint16)(SDL_MapSurfaceRGB(src, image[x].r, image[x].g, image[x].b) | (unused_bit << 15));
            }
            SDL_UnlockSurface(src);
            for (j = 0; j < SDL_arraysize(alpha_mods); ++j) {
                const int alpha = alpha_mods[j];
                char description[32];
                SDL_Color expected[6];

                expected[0] = background;
                for (x = 1; x < SDL_arraysize(image); ++x) {
                    /* The background is black */
                    expected[x].r = (Uint8)(image[x].r * alpha / 255);
                    expected[x].g = (Uint8)(image[x].g * alpha / 255);
                    expected[x].b = (Uint8)(image[x].b * alpha / 255);
                    expected[x].a = 0xFF;
                }
                (void)SDL_snprintf(description, sizeof(description), "alpha %d, unused bit %d", alpha, unused_bit);
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (src, alpha_mods[j]));
                /* 32 levels of a color are 8 or 9 apart */
                CheckBlitWithRLE(src, dst, background, expected, 17, description);
            }
        }
        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that filling surfaces with 4 bits per pixel doesn't change pixels outside of the clipping rectangle
 */
static int SDLCALL surface_testFillIndex4ClipRect(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8 };
    static const SDL_Rect clip_rects[] = {
        { 0, 0, 8, 4 },
        { 2, 1, 4, 2 },
        { 0, 0, 8, 3 },
        { 0, 0, 6, 4 },
        { 2, 0, 6, 4 },
        { 0, 1, 8, 3 }
    };
    const SDL_Rect full = { 0, 0, 8, 4 };
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool index8 = (formats[i] == SDL_PIXELFORMAT_INDEX8);

        for (j = 0; j < SDL_arraysize(clip_rects); ++j) {
            const SDL_Rect *clip = &clip_rects[j];
            SDL_Surface *surface = SDL_CreateSurface(full.w, full.h, formats[i]);
            int wrong = 0;
            bool filled;

            SDLTest_AssertCheck(surface != NULL, "Create a surface with format %s", SDL_GetPixelFormatName(formats[i]));
            if (surface == NULL) {
                return TEST_ABORTED;
            }
            SDL_memset(surface->pixels, 0x11, (size_t)surface->h * surface->pitch);
            CHECK_FUNC(SDL_SetSurfaceClipRect, (surface, clip));

            /* Fills of a part aren't supported for all formats */
            filled = SDL_FillSurfaceRect(surface, &full, index8 ? 0x55 : 0x5);
            if (index8 || SDL_RectsEqual(clip, &full)) {
                SDLTest_AssertCheck(filled, "Fill a surface with format %s and clipping rectangle %d,%d %dx%d", SDL_GetPixelFormatName(formats[i]), clip->x, clip->y, clip->w, clip->h);
            }
            for (y = 0; y < surface->h; ++y) {
                const Uint8 *row = (const Uint8 *)surface->pixels + y * surface->pitch;
                const int step = index8 ? 1 : 2; /* All clipping rectangles have whole bytes */
                for (x = 0; x < surface->w; x += step) {
                    const SDL_Point point = { x, y };
                    const Uint8 expected = (filled && SDL_PointInRect(&point, clip)) ? 0x55 : 0x11;
                    if (row[x / step] != expected) {
                        ++wrong;
                    }
                }
            }
            SDLTest_AssertCheck(wrong == 0, "%s with clipping rectangle %d,%d %dx%d, fill result: %d, expected: 0 bytes with wrong pixels, got: %d",
                                SDL_GetPixelFormatName(formats[i]), clip->x, clip->y, clip->w, clip->h, filled, wrong);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that filling a surface that is a part of a larger image with 4 bits per pixel only changes the pixels of the surface
 */
static int SDLCALL surface_testFillIndex4View(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB };
    enum { PITCH = 8, ROWS = 4, X_BYTES = 2, Y = 1, HEIGHT = 2 };
    Uint8 image[PITCH * ROWS];
    int i, w, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool msb = (formats[i] == SDL_PIXELFORMAT_INDEX4MSB);

        for (w = 1; w <= 9; ++w) {
            SDL_Surface *surface = SDL_CreateSurfaceFrom(w, HEIGHT, formats[i], &image[Y * PITCH + X_BYTES], PITCH);
            int wrong_inside = 0, wrong_outside = 0;

            SDLTest_AssertCheck(surface != NULL, "Create a surface with format %s and %dx%d pixels", SDL_GetPixelFormatName(formats[i]), w, HEIGHT);
            if (surface == NULL) {
                return TEST_ABORTED;
            }
            SDL_memset(image, 0x11, sizeof(image));
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 0x5));
            for (y = 0; y < ROWS; ++y) {
                for (x = 0; x < PITCH * 2; ++x) {
                    const Uint8 byte = image[y * PITCH + x / 2];
                    const bool high = ((x & 1) == 0) == msb;
                    const Uint8 pixel = high ? (byte >> 4) : (byte & 0x0F);

                    if (x >= X_BYTES * 2 && x < X_BYTES * 2 + w && y >= Y && y < Y + HEIGHT) {
                        wrong_inside += (pixel != 0x5);
                    } else {
                        wrong_outside += (pixel != 0x1);
                    }
                }
            }
            SDLTest_AssertCheck(wrong_inside == 0, "%s, width %d, expected: 0 pixels that were not filled, got: %d", SDL_GetPixelFormatName(formats[i]), w, wrong_inside);
            SDLTest_AssertCheck(wrong_outside == 0, "%s, width %d, expected: 0 changed pixels outside of the surface, got: %d", SDL_GetPixelFormatName(formats[i]), w, wrong_outside);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Helpers for surfaces with 3 rows, the last one starts 2 GB after the first one.
 * Only a few bytes of each row are used, so this normally doesn't need that much physical memory.
 */
#define LARGE_PITCH      0x40000000
#define LARGE_PITCH_ROWS 3

static Uint8 *AllocateLargePitchPixels(void)
{
    if (sizeof(void *) < 8) {
        SDLTest_Log("The address space is too small");
        return NULL;
    }

    Uint8 *pixels = (Uint8 *)SDL_malloc((size_t)(LARGE_PITCH_ROWS - 1) * LARGE_PITCH + 16);
    if (!pixels) {
        SDLTest_Log("Can't allocate the pixels: %s", SDL_GetError());
    }
    return pixels;
}

static Uint8 *GetLargePitchRow(Uint8 *pixels, int row)
{
    return pixels + (size_t)row * LARGE_PITCH;
}

/**
 * Tests flipping a surface with more than 2 GB between the first and the last row
 */
static int SDLCALL surface_testFlipLargePitch(void *arg)
{
    SDL_Surface *surface;
    Uint8 *pixels = AllocateLargePitchPixels();
    int i;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < LARGE_PITCH_ROWS; ++i) {
        *(Uint32 *)GetLargePitchRow(pixels, i) = 0xFF000000 + i;
    }

    surface = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_ARGB8888, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
    CHECK_FUNC(SDL_FlipSurface, (surface, SDL_FLIP_VERTICAL));
    SDL_DestroySurface(surface);

    for (i = 0; i < LARGE_PITCH_ROWS; ++i) {
        const Uint32 expected = 0xFF000000 + (LARGE_PITCH_ROWS - 1 - i);
        const Uint32 actual = *(Uint32 *)GetLargePitchRow(pixels, i);
        SDLTest_AssertCheck(actual == expected, "Row %d, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, i, expected, actual);
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Tests a clipped scaled blit from a row that is more than 2 GB after the start of the surface
 */
static int SDLCALL surface_testBlitScaledClippedLargePitch(void *arg)
{
    const SDL_Rect srcrect = { 0, LARGE_PITCH_ROWS - 1, 1, 1 };
    const SDL_Rect dstrect = { 1, 1, 2, 2 }; /* The destination ends in the middle of it */
    Uint32 dst_pixels[2 * 2] = { 0, 0, 0, 0 };
    SDL_Surface *src, *dst;
    Uint8 *pixels = AllocateLargePitchPixels();
    int i;

    if (!pixels) {
        return TEST_SKIPPED;
    }
    for (i = 0; i < LARGE_PITCH_ROWS; ++i) {
        *(Uint32 *)GetLargePitchRow(pixels, i) = 0x112233 * (i + 1);
    }

    src = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_XRGB8888, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(src != NULL, "SDL_CreateSurfaceFrom()");
    dst = SDL_CreateSurfaceFrom(2, 2, SDL_PIXELFORMAT_XRGB8888, dst_pixels, 2 * (int)sizeof(dst_pixels[0]));
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurfaceFrom()");
    CHECK_FUNC(SDL_BlitSurfaceScaled, (src, &srcrect, dst, &dstrect, SDL_SCALEMODE_NEAREST));
    SDL_DestroySurface(dst);
    SDL_DestroySurface(src);
    SDL_free(pixels);

    for (i = 0; i < 4; ++i) {
        const Uint32 expected = (i == 3) ? 0x112233 * LARGE_PITCH_ROWS : 0;
        const Uint32 actual = dst_pixels[i] & 0xFFFFFF;
        SDLTest_AssertCheck(actual == expected, "Pixel %d,%d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32, i % 2, i / 2, expected, actual);
    }

    return TEST_COMPLETED;
}

/**
 * Tests filling pixels that are more than 2 GB after the start of the surface
 */
static int SDLCALL surface_testFillLargePitch(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ARGB8888
    };
    Uint8 *pixels = AllocateLargePitchPixels();
    int i, row, last_only;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int bytes = SDL_max(SDL_BYTESPERPIXEL(formats[i]), 1);
        SDL_Surface *surface = SDL_CreateSurfaceFrom((bytes == 1 && SDL_BITSPERPIXEL(formats[i]) == 4) ? 2 : 1, LARGE_PITCH_ROWS, formats[i], pixels, LARGE_PITCH);

        SDLTest_AssertCheck(surface != NULL, "Create a surface with format %s", SDL_GetPixelFormatName(formats[i]));
        if (!surface) {
            break;
        }
        for (last_only = 0; last_only < 2; ++last_only) {
            const SDL_Rect last_row = { 0, LARGE_PITCH_ROWS - 1, 1, 1 };

            if (last_only && SDL_BITSPERPIXEL(formats[i]) < 8) {
                continue; /* Only the whole surface can be filled */
            }
            for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
                SDL_memset(GetLargePitchRow(pixels, row), 0x11, 16);
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, last_only ? &last_row : NULL, 0x55555555));
            for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
                const Uint8 *data = GetLargePitchRow(pixels, row);
                const Uint8 expected = (last_only && row != last_row.y) ? 0x11 : 0x55;
                SDLTest_AssertCheck(data[0] == expected && data[bytes - 1] == expected && data[bytes] == 0x11,
                                    "%s, %s, row %d, expected: 0x%02x,0x%02x,0x11, got: 0x%02x,0x%02x,0x%02x", SDL_GetPixelFormatName(formats[i]),
                                    last_only ? "fill the last row" : "fill all rows", row, expected, expected, data[0], data[bytes - 1], data[bytes]);
            }
        }
        SDL_DestroySurface(surface);
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Tests accessing pixels that are more than 2 GB after the start of the surface
 */
static int SDLCALL surface_testPixelAccessLargePitch(void *arg)
{
    const SDL_PixelFormat bitmap_formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB
    };
    const SDL_Color red = { 0xff, 0x00, 0x00, 0xff };
    const int last = LARGE_PITCH_ROWS - 1;
    SDL_Surface *surface;
    SDL_Palette *palette;
    Uint8 *pixels = AllocateLargePitchPixels();
    Uint8 r, g, b, a;
    float fr, fg, fb, fa;
    int i;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < LARGE_PITCH_ROWS; ++i) {
        SDL_memset(GetLargePitchRow(pixels, i), 0, 16);
    }

    surface = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_ARGB8888, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
    CHECK_FUNC(SDL_WriteSurfacePixel, (surface, 0, last, 0x11, 0x22, 0x33, 0x44));
    SDLTest_AssertCheck(*(Uint32 *)GetLargePitchRow(pixels, last) == 0x44112233, "Written pixel, expected: 0x44112233, got: 0x%.8" SDL_PRIx32, *(Uint32 *)GetLargePitchRow(pixels, last));
    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, last, &r, &g, &b, &a));
    SDLTest_AssertCheck(r == 0x11 && g == 0x22 && b == 0x33 && a == 0x44, "Read pixel, expected: 0x11,0x22,0x33,0x44, got: 0x%x,0x%x,0x%x,0x%x", r, g, b, a);
    SDL_DestroySurface(surface);

    surface = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_RGBA128_FLOAT, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
    CHECK_FUNC(SDL_WriteSurfacePixelFloat, (surface, 0, last, 0.25f, 0.5f, 0.75f, 1.0f));
    SDLTest_AssertCheck(((float *)GetLargePitchRow(pixels, last))[1] == 0.5f, "Written green, expected: 0.5, got: %g", ((float *)GetLargePitchRow(pixels, last))[1]);
    CHECK_FUNC(SDL_ReadSurfacePixelFloat, (surface, 0, last, &fr, &fg, &fb, &fa));
    SDLTest_AssertCheck(fr == 0.25f && fg == 0.5f && fb == 0.75f && fa == 1.0f, "Read pixel, expected: 0.25,0.5,0.75,1, got: %g,%g,%g,%g", fr, fg, fb, fa);
    SDL_DestroySurface(surface);

    /* The last row has the color 0, the others don't */
    for (i = 0; i < LARGE_PITCH_ROWS; ++i) {
        SDL_memset(GetLargePitchRow(pixels, i), (i == last) ? 0x00 : 0xFF, 16);
    }
    for (i = 0; i < SDL_arraysize(bitmap_formats); ++i) {
        surface = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, bitmap_formats[i], pixels, LARGE_PITCH);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
        palette = SDL_CreateSurfacePalette(surface);
        SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
        CHECK_FUNC(SDL_SetPaletteColors, (palette, &red, 0, 1));
        CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, last, &r, &g, &b, &a));
        SDLTest_AssertCheck(r == 0xff && g == 0x00 && b == 0x00 && a == 0xff, "Read %s pixel, expected: 0xff,0x00,0x00,0xff, got: 0x%x,0x%x,0x%x,0x%x", SDL_GetPixelFormatName(bitmap_formats[i]), r, g, b, a);
        SDL_DestroySurface(surface);
    }

    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Helpers for surface_testSharedAlternateImage
 */
typedef struct {
    SDL_Surface *surface;
    SDL_Semaphore *start;
    bool failed;
} SharedImageThread;

static int SDLCALL SharedImageThreadFunc(void *userdata)
{
    SharedImageThread *data = (SharedImageThread *)userdata;
    int i;

    SDL_WaitSemaphore(data->start);
    for (i = 0; i < 20000; ++i) {
        SDL_Surface *copy = SDL_DuplicateSurface(data->surface);
        if (!copy) {
            data->failed = true;
        }
        SDL_DestroySurface(copy);
    }
    return 0;
}

/**
 * Tests copying surfaces on different threads that share an alternate image
 */
static int SDLCALL surface_testSharedAlternateImage(void *arg)
{
    /* Additional references, so that the image isn't freed if the count is wrong */
    const int refcount = 100000000;
    SharedImageThread data[4];
    SDL_Thread *threads[SDL_arraysize(data)];
    SDL_Semaphore *start;
    SDL_Surface *image;
    int i, j, num_threads = 0;

    image = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");
    if (!image) {
        return TEST_ABORTED;
    }
    image->refcount = refcount;
    start = SDL_CreateSemaphore(0);

    for (i = 0; i < SDL_arraysize(data); ++i) {
        data[i].surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
        data[i].start = start;
        data[i].failed = false;
        /* More than one reference per surface makes it more likely that two threads change the count at the same time */
        for (j = 0; j < 16; ++j) {
            CHECK_FUNC(SDL_AddSurfaceAlternateImage, (data[i].surface, image));
        }
        threads[i] = start ? SDL_CreateThread(SharedImageThreadFunc, "SharedImage", &data[i]) : NULL;
        if (threads[i]) {
            ++num_threads;
        }
    }
    for (i = 0; i < num_threads; ++i) {
        SDL_SignalSemaphore(start);
    }
    for (i = 0; i < SDL_arraysize(data); ++i) {
        SDL_WaitThread(threads[i], NULL);
        SDLTest_AssertCheck(!data[i].failed, "SDL_DuplicateSurface() should not fail on thread %d", i);
        SDL_DestroySurface(data[i].surface);
    }
    SDLTest_AssertCheck(image->refcount == refcount, "Verify the reference count of the image, expected: %d, got: %d", refcount, image->refcount);

    image->refcount = 1;
    SDL_DestroySurface(image);
    SDL_DestroySemaphore(start);

    if (num_threads < 2) {
        SDLTest_Log("Can't create threads: %s", SDL_GetError());
        return TEST_SKIPPED;
    }
    return TEST_COMPLETED;
}

/**
 * Helpers for surface_testSharedPaletteReferences
 */
typedef struct {
    SDL_Surface *surfaces[25000];
    SDL_Palette *palette;
    SDL_Semaphore *start;
    bool failed;
} SharedPaletteThread;

static int SDLCALL SharedPaletteThreadFunc(void *userdata)
{
    SharedPaletteThread *data = (SharedPaletteThread *)userdata;
    int i;

    SDL_WaitSemaphore(data->start);
    for (i = 0; i < SDL_arraysize(data->surfaces); ++i) {
        if (!SDL_SetSurfacePalette(data->surfaces[i], data->palette)) {
            data->failed = true;
        }
    }
    return 0;
}

/**
 * Tests setting the same palette for different surfaces on different threads
 */
static int SDLCALL surface_testSharedPaletteReferences(void *arg)
{
    const int num_data = 4;
    SharedPaletteThread *data = (SharedPaletteThread *)SDL_calloc(num_data, sizeof(*data));
    SDL_Thread *threads[4];
    SDL_Semaphore *start = SDL_CreateSemaphore(0);
    SDL_Palette *palette = SDL_CreatePalette(256);
    int i, j, num_threads = 0, num_surfaces = 0;

    SDLTest_AssertCheck(data && palette, "Create the palette and the thread data");
    if (!data || !palette) {
        SDL_free(data);
        SDL_DestroySemaphore(start);
        SDL_DestroyPalette(palette);
        return TEST_ABORTED;
    }

    for (i = 0; i < num_data; ++i) {
        data[i].palette = palette;
        data[i].start = start;
        for (j = 0; j < SDL_arraysize(data[i].surfaces); ++j) {
            data[i].surfaces[j] = SDL_CreateSurfaceFrom(0, 0, SDL_PIXELFORMAT_INDEX8, NULL, 0);
            if (data[i].surfaces[j]) {
                ++num_surfaces;
            }
        }
        threads[i] = start ? SDL_CreateThread(SharedPaletteThreadFunc, "SharedPalette", &data[i]) : NULL;
        if (threads[i]) {
            ++num_threads;
        }
    }
    SDLTest_AssertCheck(num_surfaces == num_data * SDL_arraysize(data[0].surfaces), "Created surfaces: %d", num_surfaces);
    for (i = 0; i < num_threads; ++i) {
        SDL_SignalSemaphore(start);
    }
    for (i = 0; i < num_data; ++i) {
        SDL_WaitThread(threads[i], NULL);
        SDLTest_AssertCheck(!data[i].failed, "SDL_SetSurfacePalette() should not fail on thread %d", i);
    }

    if (num_surfaces == num_data * SDL_arraysize(data[0].surfaces) && num_threads == num_data) {
        /* Each surface has a reference in addition to the first one */
        SDLTest_AssertCheck(palette->refcount == num_surfaces + 1, "Verify the reference count of the palette, expected: %d, got: %d", num_surfaces + 1, palette->refcount);
        palette->refcount = num_surfaces + 1;
    }

    for (i = 0; i < num_data; ++i) {
        for (j = 0; j < SDL_arraysize(data[i].surfaces); ++j) {
            SDL_DestroySurface(data[i].surfaces[j]);
        }
    }
    SDLTest_AssertCheck(palette->refcount == 1, "Verify the reference count without the surfaces, expected: 1, got: %d", palette->refcount);
    SDL_DestroyPalette(palette);
    SDL_DestroySemaphore(start);
    SDL_free(data);

    if (num_threads < num_data) {
        SDLTest_Log("Can't create threads: %s", SDL_GetError());
        return TEST_SKIPPED;
    }
    return TEST_COMPLETED;
}

/**
 * Tests blits from and to pixels that are more than 2 GB after the start of the surface
 */
static int SDLCALL surface_testBlitLargePitch(void *arg)
{
    const Uint32 colors[LARGE_PITCH_ROWS] = { 0xFF112233, 0xFF445566, 0xFF778899 };
    const SDL_Color red = { 0xff, 0x00, 0x00, 0xff };
    const struct
    {
        const char *name;
        SDL_PixelFormat format;
        bool colorkey;
        bool rle;
    } sources[] = {
        { "copy", SDL_PIXELFORMAT_XRGB8888, false, false },
        { "colorkey", SDL_PIXELFORMAT_XRGB8888, true, false },
        { "colorkey with RLE", SDL_PIXELFORMAT_XRGB8888, true, true },
        { "blend", SDL_PIXELFORMAT_ARGB8888, false, false },
        { "blend with RLE", SDL_PIXELFORMAT_ARGB8888, false, true }
    };
    SDL_Surface *large, *small;
    SDL_Palette *palette;
    Uint8 *pixels = AllocateLargePitchPixels();
    int i, row;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    /* From the large surface */
    small = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_XRGB8888);
    large = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_XRGB8888, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(small != NULL && large != NULL, "Create the surfaces");
    if (!small || !large) {
        SDL_free(pixels);
        return TEST_ABORTED;
    }
    for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
        *(Uint32 *)GetLargePitchRow(pixels, row) = colors[row];
    }
    for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
        const SDL_Rect rect = { 0, row, 1, 1 };
        *(Uint32 *)small->pixels = 0;
        CHECK_FUNC(SDL_BlitSurface, (large, &rect, small, NULL));
        SDLTest_AssertCheck((*(Uint32 *)small->pixels & 0xFFFFFF) == (colors[row] & 0xFFFFFF), "Blit from row %d, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32,
                            row, colors[row] & 0xFFFFFF, *(Uint32 *)small->pixels & 0xFFFFFF);
    }

    /* From a large bitmap, only the last row has the color 0 */
    SDL_DestroySurface(large);
    large = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_INDEX1MSB, pixels, LARGE_PITCH);
    palette = SDL_CreateSurfacePalette(large);
    SDLTest_AssertCheck(large != NULL && palette != NULL, "Create a bitmap with a palette");
    for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
        const SDL_Rect rect = { 0, row, 1, 1 };
        *GetLargePitchRow(pixels, row) = (row == LARGE_PITCH_ROWS - 1) ? 0x00 : 0xFF;
        CHECK_FUNC(SDL_SetPaletteColors, (palette, &red, 0, 1));
        *(Uint32 *)small->pixels = 0;
        CHECK_FUNC(SDL_BlitSurface, (large, &rect, small, NULL));
        SDLTest_AssertCheck(((*(Uint32 *)small->pixels & 0xFFFFFF) == 0xFF0000) == (row == LARGE_PITCH_ROWS - 1), "Blit from row %d of a bitmap, got: 0x%.6" SDL_PRIx32,
                            row, *(Uint32 *)small->pixels & 0xFFFFFF);
    }
    SDL_DestroySurface(large);

    /* From the middle of a very wide bitmap */
    large = SDL_CreateSurfaceFrom(LARGE_PITCH / 2 + 8, 1, SDL_PIXELFORMAT_INDEX4MSB, pixels, LARGE_PITCH / 4 + 4);
    palette = SDL_CreateSurfacePalette(large);
    SDLTest_AssertCheck(large != NULL && palette != NULL, "Create a wide bitmap with a palette");
    CHECK_FUNC(SDL_SetPaletteColors, (palette, &red, 1, 1));
    pixels[LARGE_PITCH / 4 - 1] = 0x22;
    pixels[LARGE_PITCH / 4] = 0x21;
    for (i = 0; i < 4; ++i) {
        const SDL_Rect rect = { LARGE_PITCH / 2 - 2 + i, 0, 1, 1 };
        *(Uint32 *)small->pixels = 0;
        CHECK_FUNC(SDL_BlitSurface, (large, &rect, small, NULL));
        SDLTest_AssertCheck(((*(Uint32 *)small->pixels & 0xFFFFFF) == 0xFF0000) == (i == 3), "Blit from column %d of a bitmap, got: 0x%.6" SDL_PRIx32,
                            rect.x, *(Uint32 *)small->pixels & 0xFFFFFF);
    }
    SDL_DestroySurface(large);
    SDL_DestroySurface(small);

    /* To the large surface */
    large = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, SDL_PIXELFORMAT_XRGB8888, pixels, LARGE_PITCH);
    SDLTest_AssertCheck(large != NULL, "SDL_CreateSurfaceFrom()");
    for (i = 0; i < SDL_arraysize(sources); ++i) {
        small = SDL_CreateSurface(1, LARGE_PITCH_ROWS, sources[i].format);
        SDLTest_AssertCheck(small != NULL, "SDL_CreateSurface()");
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (small, SDL_ISPIXELFORMAT_ALPHA(sources[i].format) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (small, sources[i].colorkey, 0));
        CHECK_FUNC(SDL_SetSurfaceRLE, (small, sources[i].rle));
        for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
            ((Uint32 *)((Uint8 *)small->pixels + row * small->pitch))[0] = colors[row];
            *(Uint32 *)GetLargePitchRow(pixels, row) = 0;
        }
        for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
            const SDL_Rect rect = { 0, row, 1, 1 };
            CHECK_FUNC(SDL_BlitSurface, (small, &rect, large, &rect));
        }
        for (row = 0; row < LARGE_PITCH_ROWS; ++row) {
            const Uint32 actual = *(Uint32 *)GetLargePitchRow(pixels, row) & 0xFFFFFF;
            SDLTest_AssertCheck(actual == (colors[row] & 0xFFFFFF), "Blit to row %d, %s, expected: 0x%.6" SDL_PRIx32 ", got: 0x%.6" SDL_PRIx32,
                                row, sources[i].name, colors[row] & 0xFFFFFF, actual);
        }
        SDL_DestroySurface(small);
    }
    SDL_DestroySurface(large);
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/* Where the pixels of unaligned surfaces start and how many bytes follow after each row */
static const struct {
    int offset;
    int padding;
} unalignedLayouts[] = { { 0, 3 }, { 1, 2 }, { 2, 2 } };

static size_t GetRowLength(SDL_Surface *surface)
{
    if (SDL_BITSPERPIXEL(surface->format) < 8) {
        return ((size_t)surface->w * SDL_BITSPERPIXEL(surface->format) + 7) / 8;
    }
    return (size_t)surface->w * SDL_BYTESPERPIXEL(surface->format);
}

/* Create a surface with different pixels, also in the padding of the rows */
static SDL_Surface *CreatePatternSurface(int w, int h, SDL_PixelFormat format)
{
    SDL_Surface *surface = SDL_CreateSurface(w, h, format);
    int x, y;

    if (surface && SDL_ISPIXELFORMAT_INDEXED(format)) {
        SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
        if (palette) {
            DitherPalette(palette);
        }
        for (x = 0; x < h * surface->pitch; ++x) {
            ((Uint8 *)surface->pixels)[x] = (Uint8)(x * 59 + 7);
        }
    } else if (surface) {
        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                const int i = y * w + x;
                SDL_WriteSurfacePixel(surface, x, y, (Uint8)(i * 37), (Uint8)(i * 91 + 50), (Uint8)(i * 13 + 100), (Uint8)((i % 3) ? i * 67 : 255));
            }
        }
    }
    SDLTest_AssertCheck(surface != NULL, "Create a %s surface", SDL_GetPixelFormatName(format));
    return surface;
}

/* Create a surface with the same pixels, but unaligned ones. The other bytes are 0xA5. */
static SDL_Surface *CreateUnalignedSurface(SDL_Surface *surface, int layout)
{
    const int offset = unalignedLayouts[layout].offset;
    const size_t length = GetRowLength(surface);
    const int pitch = (int)length + unalignedLayouts[layout].padding;
    const size_t size = offset + (size_t)pitch * surface->h;
    Uint8 *memory = (Uint8 *)SDL_malloc(size);
    SDL_Surface *result = NULL;
    int y;

    if (memory) {
        SDL_memset(memory, 0xA5, size);
        SDL_LockSurface(surface);
        for (y = 0; y < surface->h; ++y) {
            SDL_memcpy(memory + offset + y * pitch, (Uint8 *)surface->pixels + y * surface->pitch, length);
        }
        SDL_UnlockSurface(surface);
        result = SDL_CreateSurfaceFrom(surface->w, surface->h, surface->format, memory + offset, pitch);
        if (result && SDL_GetSurfacePalette(surface)) {
            SDL_SetSurfacePalette(result, SDL_GetSurfacePalette(surface));
        }
    }
    SDLTest_AssertCheck(result != NULL, "Create an unaligned %s surface", SDL_GetPixelFormatName(surface->format));
    return result;
}

static void DestroyUnalignedSurface(SDL_Surface *surface, int layout)
{
    if (surface) {
        Uint8 *memory = (Uint8 *)surface->pixels - unalignedLayouts[layout].offset;
        SDL_DestroySurface(surface);
        SDL_free(memory);
    }
}

/* Check that an unaligned surface has the same pixels as another one, and that the bytes around them are unchanged */
static bool IsUnalignedSurfaceEqual(SDL_Surface *surface, int layout, SDL_Surface *expected)
{
    const size_t length = GetRowLength(surface);
    const Uint8 *row = (const Uint8 *)surface->pixels - unalignedLayouts[layout].offset;
    int i, y;

    for (i = 0; i < unalignedLayouts[layout].offset; ++i) {
        if (*row++ != 0xA5) {
            return false;
        }
    }
    for (y = 0; y < surface->h; ++y) {
        if (SDL_memcmp(row, (const Uint8 *)expected->pixels + y * expected->pitch, length) != 0) {
            return false;
        }
        for (i = 0; i < unalignedLayouts[layout].padding; ++i) {
            if (row[length + i] != 0xA5) {
                return false;
            }
        }
        row += surface->pitch;
    }
    return true;
}

typedef struct {
    const char *name;
    SDL_BlendMode blendmode;
    Uint8 alphamod;
    bool colorkey;
    bool scaled;
} UnalignedBlit;

static bool BlitForUnalignedTest(SDL_Surface *src, SDL_Surface *dst, const UnalignedBlit *blit, bool rle)
{
    const SDL_Rect srcrect = { 4, 0, src->w - 4, src->h };

    SDL_SetSurfaceBlendMode(src, blit->blendmode);
    SDL_SetSurfaceAlphaMod(src, blit->alphamod);
    if (blit->colorkey) {
        Uint32 key = 0;
        SDL_LockSurface(src);
        if (SDL_BITSPERPIXEL(src->format) < 8) {
            key = 1;
        } else {
            SDL_memcpy(&key, (Uint8 *)src->pixels + 5 * SDL_BYTESPERPIXEL(src->format), SDL_BYTESPERPIXEL(src->format));
        }
        SDL_UnlockSurface(src);
        SDL_SetSurfaceColorKey(src, true, key);
    }
    SDL_SetSurfaceRLE(src, rle);
    if (blit->scaled) {
        return SDL_BlitSurfaceScaled(src, &srcrect, dst, NULL, SDL_SCALEMODE_NEAREST);
    }
    return SDL_BlitSurface(src, &srcrect, dst, NULL);
}

/* Check that blits from and (without RLE) to unaligned pixels have the same result as with aligned ones */
static void CheckUnalignedBlits(SDL_PixelFormat src_format, SDL_PixelFormat dst_format, const UnalignedBlit *blit, bool rle)
{
    enum { WIDTH = 24, HEIGHT = 4 };
    SDL_Surface *src = CreatePatternSurface(WIDTH, HEIGHT, src_format);
    SDL_Surface *background = CreatePatternSurface(blit->scaled ? WIDTH * 2 : WIDTH, blit->scaled ? HEIGHT * 2 + 1 : HEIGHT, dst_format);
    SDL_Surface *expected = background ? SDL_DuplicateSurface(background) : NULL;
    int num_layouts = SDL_arraysize(unalignedLayouts);
    int layout;

    if (!src || !expected || !BlitForUnalignedTest(src, expected, blit, rle)) {
        /* Some combinations of formats and modes aren't supported at all */
        SDL_DestroySurface(src);
        SDL_DestroySurface(background);
        SDL_DestroySurface(expected);
        return;
    }
    SDLTest_AssertCheck(true, "%s blit from %s to %s", blit->name, SDL_GetPixelFormatName(src_format), SDL_GetPixelFormatName(dst_format));

    if (SDL_BYTESPERPIXEL(src_format) == 2 || SDL_BYTESPERPIXEL(dst_format) == 2) {
        /* 16-bit pixels are aligned in the last layout */
        --num_layouts;
    }
    for (layout = 0; layout < num_layouts; ++layout) {
        SDL_Surface *unaligned_src = CreateUnalignedSurface(src, layout);
        SDL_Surface *unaligned_dst = rle ? NULL : CreateUnalignedSurface(background, layout);
        SDL_Surface *dst = SDL_DuplicateSurface(background);
        const int row_length = (int)GetRowLength(dst);
        int y, wrong_rows = 0;
        bool equal;

        if (unaligned_src && dst) {
            CHECK_FUNC(BlitForUnalignedTest, (unaligned_src, dst, blit, rle));
            for (y = 0; y < dst->h; ++y) {
                wrong_rows += (SDL_memcmp((Uint8 *)dst->pixels + y * dst->pitch, (Uint8 *)expected->pixels + y * expected->pitch, row_length) != 0);
            }
            if (wrong_rows > 0) {
                SDLTest_AssertCheck(wrong_rows == 0, "%s blit from an unaligned %s surface to %s, layout %d, expected: 0 wrong rows, got: %d",
                                    blit->name, SDL_GetPixelFormatName(src_format), SDL_GetPixelFormatName(dst_format), layout, wrong_rows);
            }
        }
        if (unaligned_src && unaligned_dst) {
            CHECK_FUNC(BlitForUnalignedTest, (src, unaligned_dst, blit, rle));
            equal = IsUnalignedSurfaceEqual(unaligned_dst, layout, expected);
            if (!equal) {
                SDLTest_AssertCheck(equal, "%s blit from %s to an unaligned %s surface, layout %d, expected: the same pixels as in an aligned surface",
                                    blit->name, SDL_GetPixelFormatName(src_format), SDL_GetPixelFormatName(dst_format), layout);
            }

            DestroyUnalignedSurface(unaligned_dst, layout);
            unaligned_dst = CreateUnalignedSurface(background, layout);
            CHECK_FUNC(BlitForUnalignedTest, (unaligned_src, unaligned_dst, blit, rle));
            equal = IsUnalignedSurfaceEqual(unaligned_dst, layout, expected);
            if (!equal) {
                SDLTest_AssertCheck(equal, "%s blit from an unaligned %s surface to an unaligned %s surface, layout %d, expected: the same pixels as in an aligned surface",
                                    blit->name, SDL_GetPixelFormatName(src_format), SDL_GetPixelFormatName(dst_format), layout);
            }
        }
        DestroyUnalignedSurface(unaligned_src, layout);
        DestroyUnalignedSurface(unaligned_dst, layout);
        SDL_DestroySurface(dst);
    }
    SDL_DestroySurface(src);
    SDL_DestroySurface(background);
    SDL_DestroySurface(expected);
}

/**
 * Tests blits from and to surfaces with a pitch that isn't a multiple of the pixel size
 */
static int SDLCALL surface_testBlitUnalignedPitch(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_BGRA8888, SDL_PIXELFORMAT_ABGR2101010, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    const UnalignedBlit blits[] = {
        { "copy", SDL_BLENDMODE_NONE, 255, false, false },
        { "scaled", SDL_BLENDMODE_BLEND, 255, false, true },
        { "colorkey", SDL_BLENDMODE_NONE, 255, true, false },
        { "blend", SDL_BLENDMODE_BLEND, 255, false, false },
        { "alpha 128", SDL_BLENDMODE_BLEND, 128, false, false },
        { "alpha 100", SDL_BLENDMODE_BLEND, 100, false, false }
    };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            if (SDL_BITSPERPIXEL(formats[j]) < 8) {
                /* These can't be the destination of a blit */
                continue;
            }
            for (k = 0; k < SDL_arraysize(blits); ++k) {
                if (blits[k].colorkey && SDL_BYTESPERPIXEL(formats[i]) > 4) {
                    continue;
                }
                CheckUnalignedBlits(formats[i], formats[j], &blits[k], false);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests RLE blits from surfaces with a pitch that isn't a multiple of the pixel size
 */
static int SDLCALL surface_testRLEUnalignedPitch(void *arg)
{
    const SDL_PixelFormat src_formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_ABGR8888 };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888
    };
    const UnalignedBlit blend = { "RLE blend", SDL_BLENDMODE_BLEND, 255, false, false };
    int i, j;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            CheckUnalignedBlits(src_formats[i], dst_formats[j], &blend, true);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests filling surfaces with a pitch that isn't a multiple of the pixel size
 */
static int SDLCALL surface_testFillUnalignedPitch(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_XBGR2101010
    };
    const int widths[] = { 5, 90 };
    int i, j, layout, part;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(widths); ++j) {
            SDL_Surface *background = CreatePatternSurface(widths[j], 4, formats[i]);
            const SDL_Rect rect = { 1, 1, widths[j] - 2, 2 };

            if (!background) {
                continue;
            }
            for (layout = 0; layout < SDL_arraysize(unalignedLayouts); ++layout) {
                for (part = 0; part < 3; ++part) {
                    SDL_Surface *surfaces[2];
                    int k;

                    surfaces[0] = SDL_DuplicateSurface(background);
                    surfaces[1] = CreateUnalignedSurface(background, layout);
                    if (surfaces[0] && surfaces[1]) {
                        for (k = 0; k < 2; ++k) {
                            if (part == 2) {
                                CHECK_FUNC(SDL_ClearSurface, (surfaces[k], 0.2f, 0.4f, 0.6f, 0.8f));
                            } else {
                                CHECK_FUNC(SDL_FillSurfaceRect, (surfaces[k], part ? &rect : NULL, SDL_MapSurfaceRGBA(surfaces[k], 0x12, 0x57, 0x9C, 0xD1)));
                            }
                        }
                        SDLTest_AssertCheck(IsUnalignedSurfaceEqual(surfaces[1], layout, surfaces[0]),
                                            "%s %s of an unaligned %s surface with a width of %d, layout %d, expected: the same pixels as in an aligned surface",
                                            part == 2 ? "Clear" : "Fill", part == 1 ? "a part" : "all", SDL_GetPixelFormatName(formats[i]), widths[j], layout);
                    }
                    SDL_DestroySurface(surfaces[0]);
                    DestroyUnalignedSurface(surfaces[1], layout);
                }
            }
            SDL_DestroySurface(background);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests saving a surface with more than 2 GB between the first and the last row as PNG
 */
static int SDLCALL surface_testSavePNGLargePitch(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_INDEX4MSB
    };
    Uint8 *pixels = AllocateLargePitchPixels();
    int i, y;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (y = 0; y < LARGE_PITCH_ROWS; ++y) {
        SDL_memset(GetLargePitchRow(pixels, y), 0x11 * (y + 1), 16);
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool indexed = SDL_ISPIXELFORMAT_INDEXED(formats[i]);
        const int step = (formats[i] == SDL_PIXELFORMAT_INDEX4MSB) ? 0x01 : 0x11;
        SDL_Surface *surface = SDL_CreateSurfaceFrom(1, LARGE_PITCH_ROWS, formats[i], pixels, LARGE_PITCH);
        SDL_Surface *loaded;

        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom()");
        if (surface == NULL) {
            break;
        }
        if (indexed) {
            SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
            SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
            for (y = 0; y < LARGE_PITCH_ROWS; ++y) {
                SDL_Color color;
                color.r = color.g = color.b = color.a = (Uint8)(0x11 * (y + 1));
                CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, step * (y + 1), 1));
            }
        }

        loaded = SaveAndLoadPNG(surface);
        if (loaded != NULL) {
            for (y = 0; y < LARGE_PITCH_ROWS; ++y) {
                const Uint8 expected = (Uint8)(0x11 * (y + 1));
                Uint8 r = 0, g = 0, b = 0, a = 0;
                CHECK_FUNC(SDL_ReadSurfacePixel, (loaded, 0, y, &r, &g, &b, &a));
                SDLTest_AssertCheck(r == expected && g == expected && b == expected && a == expected, "Row %d of the saved %s surface, expected: 4 times 0x%x, got: 0x%x,0x%x,0x%x,0x%x",
                                    y, SDL_GetPixelFormatName(formats[i]), expected, r, g, b, a);
            }
            SDL_DestroySurface(loaded);
        }
        SDL_DestroySurface(surface);
    }

    SDL_free(pixels);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testPalette(void *arg)
{
    SDL_Surface *source, *surface, *output;
    SDL_Palette *palette;
    Uint8 *pixels;

    palette = SDL_CreatePalette(2);
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");

    source = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(source != NULL, "SDL_CreateSurface()");
    SDLTest_AssertCheck(SDL_GetSurfacePalette(source) == NULL, "SDL_GetSurfacePalette(source)");

    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    SDLTest_AssertCheck(SDL_GetSurfacePalette(surface) == NULL, "SDL_GetSurfacePalette(surface)");

    pixels = (Uint8 *)surface->pixels;
    SDLTest_AssertCheck(*pixels == 0, "Expected *pixels == 0 got %u", *pixels);

    /* Identity copy between indexed surfaces without a palette */
    *(Uint8 *)source->pixels = 1;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    /* Identity copy between indexed surfaces where the source has a palette */
    palette->colors[0].r = 0;
    palette->colors[0].g = 0;
    palette->colors[0].b = 0;
    palette->colors[1].r = 0xFF;
    palette->colors[1].g = 0;
    palette->colors[1].b = 0;
    SDL_SetSurfacePalette(source, palette);
    *pixels = 0;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    /* Identity copy between indexed surfaces where the destination has a palette */
    palette->colors[0].r = 0;
    palette->colors[0].g = 0;
    palette->colors[0].b = 0;
    palette->colors[1].r = 0xFF;
    palette->colors[1].g = 0;
    palette->colors[1].b = 0;
    SDL_SetSurfacePalette(source, NULL);
    SDL_SetSurfacePalette(surface, palette);
    *pixels = 0;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    /* Identity copy between indexed surfaces where the source and destination share a palette */
    palette->colors[0].r = 0;
    palette->colors[0].g = 0;
    palette->colors[0].b = 0;
    palette->colors[1].r = 0xFF;
    palette->colors[1].g = 0;
    palette->colors[1].b = 0;
    SDL_SetSurfacePalette(source, palette);
    SDL_SetSurfacePalette(surface, palette);
    *pixels = 0;
    SDL_BlitSurface(source, NULL, surface, NULL);
    SDLTest_AssertCheck(*pixels == 1, "Expected *pixels == 1 got %u", *pixels);

    output = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(output != NULL, "SDL_CreateSurface()");

    pixels = (Uint8 *)output->pixels;
    SDL_BlitSurface(surface, NULL, output, NULL);
    SDLTest_AssertCheck(*pixels == 0xFF, "Expected *pixels == 0xFF got 0x%.2X", *pixels);

    /* Set the palette color and blit again */
    palette->colors[1].r = 0xAA;
    SDL_SetSurfacePalette(surface, palette);
    SDL_BlitSurface(surface, NULL, output, NULL);
    SDLTest_AssertCheck(*pixels == 0xAA, "Expected *pixels == 0xAA got 0x%.2X", *pixels);

    SDL_DestroyPalette(palette);
    SDL_DestroySurface(source);
    SDL_DestroySurface(surface);
    SDL_DestroySurface(output);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testPalettization(void *arg)
{
    const SDL_Color palette_colors[] = {
        { 0x80, 0x00, 0x00, 0xff },
        { 0x00, 0x80, 0x00, 0xff },
        { 0x00, 0x00, 0x80, 0xff },
        { 0x40, 0x00, 0x00, 0xff },
        { 0x00, 0x40, 0x00, 0xff },
        { 0x00, 0x00, 0x40, 0xff },
        { 0x00, 0x00, 0x00, 0xff },
        { 0xff, 0x00, 0x00, 0xff },
        { 0x00, 0xff, 0x00, 0xff },
        { 0x00, 0x00, 0xff, 0xff },
        { 0xff, 0xff, 0x00, 0xff },
        { 0x00, 0xff, 0xff, 0xff },
        { 0xff, 0x00, 0xff, 0xff },
    };
    const struct {
        SDL_Color c;
        Uint8 e;
    } colors[] = {
        { { 0xff, 0x00, 0x00, 0xff }, 7 },
        { { 0xfe, 0x00, 0x00, 0xff }, 7 },
        { { 0xfd, 0x00, 0x00, 0xff }, 7 },
        { { 0xf0, 0x00, 0x00, 0xff }, 7 },
        { { 0xd0, 0x00, 0x00, 0xff }, 7 },
        { { 0xb0, 0x00, 0x00, 0xff }, 0 },
        { { 0xa0, 0x00, 0x00, 0xff }, 0 },
        { { 0xff, 0x00, 0x00, 0x00 }, 7 },
        { { 0x00, 0x10, 0x21, 0xff }, 5 },
        { { 0x00, 0x10, 0x19, 0xff }, 6 },
        { { 0x81, 0x00, 0x41, 0xff }, 0 },
        { { 0x80, 0xf0, 0xf0, 0x7f }, 11 },
        { { 0x00, 0x00, 0x00, 0xff }, 6 },
        { { 0x00, 0x00, 0x00, 0x01 }, 6 },
    };
    int i;
    int result;
    SDL_Surface *source, *output;
    SDL_Palette *palette;
    Uint8 *pixels;

    palette = SDL_CreatePalette(SDL_arraysize(palette_colors));
    SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette()");

    result = SDL_SetPaletteColors(palette, palette_colors, 0, SDL_arraysize(palette_colors));
    SDLTest_AssertCheck(result, "SDL_SetPaletteColors()");

    source = SDL_CreateSurface(SDL_arraysize(palette_colors) + SDL_arraysize(colors), 1, SDL_PIXELFORMAT_RGBA8888);
    SDLTest_AssertCheck(source != NULL, "SDL_CreateSurface()");
    SDLTest_AssertCheck(source->w == SDL_arraysize(palette_colors) + SDL_arraysize(colors), "Expected source->w == %d, got %d", (int)(SDL_arraysize(palette_colors) + SDL_arraysize(colors)), source->w);
    SDLTest_AssertCheck(source->h == 1, "Expected source->h == %d, got %d", 1, source->h);
    SDLTest_AssertCheck(source->format == SDL_PIXELFORMAT_RGBA8888, "Expected source->format == SDL_PIXELFORMAT_RGBA8888, got 0x%x (%s)", source->format, SDL_GetPixelFormatName(source->format));
    for (i = 0; i < SDL_arraysize(colors); i++) {
        result = SDL_WriteSurfacePixel(source, i, 0, colors[i].c.r, colors[i].c.g, colors[i].c.b, colors[i].c.a);
        SDLTest_AssertCheck(result == true, "SDL_WriteSurfacePixel");
    }
    for (i = 0; i < SDL_arraysize(palette_colors); i++) {
        result = SDL_WriteSurfacePixel(source, SDL_arraysize(colors) + i, 0, palette_colors[i].r, palette_colors[i].g, palette_colors[i].b, palette_colors[i].a);
        SDLTest_AssertCheck(result == true, "SDL_WriteSurfacePixel");
    }

    output = SDL_ConvertSurfaceAndColorspace(source, SDL_PIXELFORMAT_INDEX8, palette, SDL_COLORSPACE_UNKNOWN, 0);
    SDLTest_AssertCheck(output != NULL, "SDL_ConvertSurfaceAndColorspace()");
    SDLTest_AssertCheck(output->w == source->w, "Expected output->w == %d, got %d", source->w, output->w);
    SDLTest_AssertCheck(output->h == source->h, "Expected output->h == %d, got %d", source->h, output->h);
    SDLTest_AssertCheck(output->format == SDL_PIXELFORMAT_INDEX8, "Expected output->format == SDL_PIXELFORMAT_INDEX8, got 0x%x (%s)", output->format, SDL_GetPixelFormatName(output->format));

    pixels = output->pixels;
    for (i = 0; i < SDL_arraysize(colors); i++) {
        int idx = i;
        Uint8 actual = pixels[idx];
        Uint8 expected = colors[i].e;
        SDLTest_AssertCheck(actual < SDL_arraysize(palette_colors), "output->pixels[%d] < %d", idx, (int)SDL_arraysize(palette_colors));
        SDLTest_AssertCheck(actual == expected, "Expected output->pixels[%d] == %u, got %u", idx, expected, actual);
    }
    SDLTest_AssertPass("Check palette 1:1 mapping");
    for (i = 0; i < SDL_arraysize(palette_colors); i++) {
        int idx = SDL_arraysize(colors) + i;
        Uint8 actual = pixels[idx];
        Uint8 expected = i;
        SDLTest_AssertCheck(actual < SDL_arraysize(palette_colors), "output->pixels[%d] < %d", idx, (int)SDL_arraysize(palette_colors));
        SDLTest_AssertCheck(actual == expected, "Expected output->pixels[%d] == %u, got %u", idx, expected, actual);
    }
    SDL_DestroyPalette(palette);
    SDL_DestroySurface(source);
    SDL_DestroySurface(output);

    return TEST_COMPLETED;
}

static void CheckWideSurfaceClear(void)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_R16, SDL_PIXELFORMAT_RF32, SDL_PIXELFORMAT_RGB48,
        SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_PIXELFORMAT_BGR96_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    const SDL_Rect clip = { 1, 1, 2, 1 };
    enum
    {
        width = 97,
        height = 3,
        padding = 5
    };
    Uint8 pixels[1 + height * (width * 16 + padding)];
    Uint8 expected[sizeof(pixels)];

    for (int i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_PixelFormat format = formats[i];
        const char *name = SDL_GetPixelFormatName(format);
        const int bpp = SDL_BYTESPERPIXEL(format);
        const float blue = SDL_ISPIXELFORMAT_FLOAT(format) ? 1.75f : 0.75f;
        SDL_Surface *pixel = SDL_CreateSurface(1, 1, format);
        SDLTest_AssertCheck(pixel != NULL, "Create a reference pixel for %s", name);
        if (!pixel) {
            continue;
        }
        CHECK_FUNC(SDL_WriteSurfacePixelFloat, (pixel, 0, 0, 0.125f, 0.25f, blue, 0.5f));

        /* Check contiguous and padded rows at an unaligned address. */
        for (int extra = 0; extra <= padding; extra += padding) {
            const int pitch = width * bpp + extra;
            SDL_Surface *surface = SDL_CreateSurfaceFrom(width, height, format, pixels + 1, pitch);
            SDL_Rect actual;
            SDLTest_AssertCheck(surface != NULL, "Create %s with pitch %d", name, pitch);
            if (!surface) {
                continue;
            }
            SDL_memset(pixels, 0xa5, sizeof(pixels));
            SDL_memset(expected, 0xa5, sizeof(expected));
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    SDL_memcpy(expected + 1 + y * pitch + x * bpp, pixel->pixels, bpp);
                }
            }
            CHECK_FUNC(SDL_SetSurfaceClipRect, (surface, &clip));
            CHECK_FUNC(SDL_ClearSurface, (surface, 0.125f, 0.25f, blue, 0.5f));
            CHECK_FUNC(SDL_GetSurfaceClipRect, (surface, &actual));
            SDLTest_AssertCheck(SDL_RectsEqual(&actual, &clip), "Clear preserves the %s clip rectangle", name);
            SDLTest_AssertCheck(SDL_memcmp(pixels, expected, sizeof(pixels)) == 0,
                                "Clear all %s pixels and preserve padding with pitch %d", name, pitch);
            SDL_DestroySurface(surface);
        }
        SDL_DestroySurface(pixel);
    }
}

static int SDLCALL surface_testClearSurface(void *arg)
{
    SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010,
        SDL_PIXELFORMAT_ARGB64, SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_ARGB128_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT,
        SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_NV12
    };
    SDL_Surface *surface;
    SDL_PixelFormat format;
    const float MAXIMUM_ERROR_RGB = 0.0001f;
    const float MAXIMUM_ERROR_YUV = 0.01f;
    float srcR = 10 / 255.0f, srcG = 128 / 255.0f, srcB = 240 / 255.0f, srcA = 1.0f;
    float actualR, actualG, actualB, actualA;
    float deltaR, deltaG, deltaB, deltaA;
    int i, ret;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const float MAXIMUM_ERROR = SDL_ISPIXELFORMAT_FOURCC(formats[i]) ? MAXIMUM_ERROR_YUV : MAXIMUM_ERROR_RGB;

        format = formats[i];

        surface = SDL_CreateSurface(1, 1, format);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
        if (SDL_ISPIXELFORMAT_10BIT(format)) {
            // SDL_ReadSurfacePixelFloat() returns values in the sRGB colorspace
            SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
        }
        ret = SDL_ClearSurface(surface, srcR, srcG, srcB, srcA);
        SDLTest_AssertCheck(ret == true, "SDL_ClearSurface()");
        ret = SDL_ReadSurfacePixelFloat(surface, 0, 0, &actualR, &actualG, &actualB, &actualA);
        SDLTest_AssertCheck(ret == true, "SDL_ReadSurfacePixelFloat()");
        deltaR = SDL_fabsf(actualR - srcR);
        deltaG = SDL_fabsf(actualG - srcG);
        deltaB = SDL_fabsf(actualB - srcB);
        deltaA = SDL_fabsf(actualA - srcA);
        SDLTest_AssertCheck(
            deltaR <= MAXIMUM_ERROR &&
            deltaG <= MAXIMUM_ERROR &&
            deltaB <= MAXIMUM_ERROR &&
            deltaA <= MAXIMUM_ERROR,
            "Checking %s surface clear results, expected %.4f,%.4f,%.4f,%.4f, got %.4f,%.4f,%.4f,%.4f",
            SDL_GetPixelFormatName(format),
            srcR, srcG, srcB, srcA, actualR, actualG, actualB, actualA);

        SDL_DestroySurface(surface);
    }

    CheckWideSurfaceClear();
    return TEST_COMPLETED;
}

static int SDLCALL surface_testPremultiplyAlpha(void *arg)
{
    SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010,
        SDL_PIXELFORMAT_ARGB64, SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_ARGB128_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT,
    };
    SDL_Surface *surface;
    SDL_PixelFormat format;
    const float MAXIMUM_ERROR_LOW_PRECISION = 1 / 255.0f;
    const float MAXIMUM_ERROR_HIGH_PRECISION = 0.0001f;
    float srcR = 10 / 255.0f, srcG = 128 / 255.0f, srcB = 240 / 255.0f, srcA = 170 / 255.0f;
    float expectedR = srcR * srcA;
    float expectedG = srcG * srcA;
    float expectedB = srcB * srcA;
    float actualR, actualG, actualB;
    float deltaR, deltaG, deltaB;
    int i, ret;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const float MAXIMUM_ERROR = (SDL_BITSPERPIXEL(formats[i]) > 32) ? MAXIMUM_ERROR_HIGH_PRECISION : MAXIMUM_ERROR_LOW_PRECISION;

        format = formats[i];

        surface = SDL_CreateSurface(1, 1, format);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
        ret = SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
        SDLTest_AssertCheck(ret == true, "SDL_SetSurfaceColorspace()");
        ret = SDL_ClearSurface(surface, srcR, srcG, srcB, srcA);
        SDLTest_AssertCheck(ret == true, "SDL_ClearSurface()");
        ret = SDL_PremultiplySurfaceAlpha(surface, false);
        SDLTest_AssertCheck(ret == true, "SDL_PremultiplySurfaceAlpha()");
        ret = SDL_ReadSurfacePixelFloat(surface, 0, 0, &actualR, &actualG, &actualB, NULL);
        SDLTest_AssertCheck(ret == true, "SDL_ReadSurfacePixelFloat()");
        deltaR = SDL_fabsf(actualR - expectedR);
        deltaG = SDL_fabsf(actualG - expectedG);
        deltaB = SDL_fabsf(actualB - expectedB);
        SDLTest_AssertCheck(
            deltaR <= MAXIMUM_ERROR &&
            deltaG <= MAXIMUM_ERROR &&
            deltaB <= MAXIMUM_ERROR,
            "Checking %s alpha premultiply results, expected %.4f,%.4f,%.4f, got %.4f,%.4f,%.4f",
            SDL_GetPixelFormatName(format),
            expectedR, expectedG, expectedB, actualR, actualG, actualB);

        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Helpers for surfaces with other data in front of the pixels and after them, to see whether that was changed
 */
#define SURFACE_GUARD_SIZE 1024

typedef struct
{
    SDL_Surface *surface;
    Uint8 *buffer;
    size_t size; /* The size of the pixels */
    Uint8 guard; /* The value of the other data */
} GuardedSurface;

static bool CreateGuardedSurface(GuardedSurface *guarded, int w, int h, SDL_PixelFormat format)
{
    const int pitch = (w * SDL_BITSPERPIXEL(format) + 7) / 8;

    guarded->surface = NULL;
    guarded->size = (size_t)pitch * h;
    guarded->guard = (Uint8)(0xA0 + w); /* Not the same for surfaces that are copied to each other */
    guarded->buffer = (Uint8 *)SDL_malloc(guarded->size + 2 * SURFACE_GUARD_SIZE);
    if (guarded->buffer) {
        SDL_memset(guarded->buffer, guarded->guard, guarded->size + 2 * SURFACE_GUARD_SIZE);
        guarded->surface = SDL_CreateSurfaceFrom(w, h, format, guarded->buffer + SURFACE_GUARD_SIZE, pitch);
    }
    SDLTest_AssertCheck(guarded->surface != NULL, "Create a %dx%d %s surface", w, h, SDL_GetPixelFormatName(format));
    return guarded->surface != NULL;
}

static void DestroyGuardedSurface(GuardedSurface *guarded)
{
    size_t i;

    if (guarded->surface) {
        for (i = 0; i < SURFACE_GUARD_SIZE; ++i) {
            if (guarded->buffer[i] != guarded->guard || guarded->buffer[SURFACE_GUARD_SIZE + guarded->size + i] != guarded->guard) {
                break;
            }
        }
        SDLTest_AssertCheck(i == SURFACE_GUARD_SIZE, "The memory around the pixels of the %s surface should not change", SDL_GetPixelFormatName(guarded->surface->format));
    }
    SDL_DestroySurface(guarded->surface);
    SDL_free(guarded->buffer);
}

/**
 * Tests SDL_StretchSurface() with all sizes of pixels
 */
static int SDLCALL surface_testStretchNearestPixelSizes(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGB48, SDL_PIXELFORMAT_BGR48_FLOAT, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_ARGB64_FLOAT,
        SDL_PIXELFORMAT_RGB96_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    const struct {
        SDL_Rect src;
        SDL_Rect dst;
    } rects[] = {
        { { 0, 0, 4, 3 }, { 0, 0, 8, 6 } },
        { { 1, 1, 3, 2 }, { 1, 2, 6, 4 } },
        { { 0, 1, 4, 2 }, { 5, 3, 2, 1 } },
    };
    const Uint8 unused = 0xEE;
    GuardedSurface src, dst;
    Uint8 expected[8 * 6 * 16];
    size_t i;
    int j, k, x, y;

    for (j = 0; j < SDL_arraysize(formats); ++j) {
        const int bpp = SDL_BYTESPERPIXEL(formats[j]);

        for (k = 0; k < SDL_arraysize(rects); ++k) {
            const SDL_Rect *srcrect = &rects[k].src;
            const SDL_Rect *dstrect = &rects[k].dst;

            if (CreateGuardedSurface(&src, 4, 3, formats[j]) && CreateGuardedSurface(&dst, 8, 6, formats[j])) {
                Uint8 *src_pixels = (Uint8 *)src.surface->pixels;

                /* All bytes are different */
                for (i = 0; i < src.size; ++i) {
                    src_pixels[i] = (Uint8)i;
                }
                SDL_memset(dst.surface->pixels, unused, dst.size);

                SDL_memset(expected, unused, sizeof(expected));
                for (y = 0; y < dstrect->h; ++y) {
                    for (x = 0; x < dstrect->w; ++x) {
                        /* The pixel at the center of the destination pixel */
                        const int src_x = srcrect->x + (2 * x + 1) * srcrect->w / (2 * dstrect->w);
                        const int src_y = srcrect->y + (2 * y + 1) * srcrect->h / (2 * dstrect->h);
                        SDL_memcpy(&expected[((dstrect->y + y) * 8 + dstrect->x + x) * bpp], &src_pixels[(src_y * 4 + src_x) * bpp], bpp);
                    }
                }

                CHECK_FUNC(SDL_StretchSurface, (src.surface, srcrect, dst.surface, dstrect, SDL_SCALEMODE_NEAREST));
                for (i = 0; i < dst.size; ++i) {
                    if (((Uint8 *)dst.surface->pixels)[i] != expected[i]) {
                        break;
                    }
                }
                SDLTest_AssertCheck(i == dst.size, "Stretch %s from %dx%d to %dx%d, first wrong byte, expected: none, got: %d of %d", SDL_GetPixelFormatName(formats[j]),
                                    srcrect->w, srcrect->h, dstrect->w, dstrect->h, (int)i, (int)dst.size);
                DestroyGuardedSurface(&dst);
            }
            DestroyGuardedSurface(&src);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests SDL_StretchSurface() with less than 8 bits per pixel, this can work or fail
 */
static int SDLCALL surface_testStretchBitmap(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB
    };
    const SDL_ScaleMode modes[] = {
        SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_PIXELART
    };
    const int w = 32, h = 4;
    GuardedSurface src, dst;
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            if (CreateGuardedSurface(&src, w, h, formats[i]) && CreateGuardedSurface(&dst, 2 * w, 2 * h, formats[i])) {
                bool ok;

                SDL_memset(src.surface->pixels, 0x35, src.size);
                DitherPalette(SDL_CreateSurfacePalette(src.surface));
                CHECK_FUNC(SDL_SetSurfacePalette, (dst.surface, SDL_GetSurfacePalette(src.surface)));

                ok = SDL_StretchSurface(src.surface, NULL, dst.surface, NULL, modes[j]);
                SDLTest_AssertPass("Stretch %s with scale mode %d returned %s", SDL_GetPixelFormatName(formats[i]), modes[j], ok ? "true" : "false");
                if (ok && modes[j] == SDL_SCALEMODE_NEAREST) {
                    int wrong = 0;

                    for (y = 0; y < 2 * h; ++y) {
                        for (x = 0; x < 2 * w; ++x) {
                            SDL_Color expected, actual;

                            CHECK_FUNC(SDL_ReadSurfacePixel, (src.surface, x / 2, y / 2, &expected.r, &expected.g, &expected.b, &expected.a));
                            CHECK_FUNC(SDL_ReadSurfacePixel, (dst.surface, x, y, &actual.r, &actual.g, &actual.b, &actual.a));
                            if (actual.r != expected.r || actual.g != expected.g || actual.b != expected.b || actual.a != expected.a) {
                                ++wrong;
                            }
                        }
                    }
                    SDLTest_AssertCheck(wrong == 0, "Wrong pixels, expected: 0, got: %d", wrong);
                }
                DestroyGuardedSurface(&dst);
            }
            DestroyGuardedSurface(&src);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests SDL_StretchSurface() with rectangles that are empty, or not inside of the surfaces
 */
static int SDLCALL surface_testStretchRects(void *arg)
{
    const int max = SDL_MAX_SINT32;
    const struct {
        SDL_Rect src;
        SDL_Rect dst;
        bool ok;
        bool drawn;
    } tests[] = {
        /* These are valid */
        { { 0, 0, 8, 8 }, { 0, 0, 8, 8 }, true, true },
        { { 4, 4, 4, 4 }, { 4, 4, 4, 4 }, true, true },
        /* These are not inside of the surface */
        { { 0, 0, 8, 8 }, { 1, 0, 8, 8 }, false, false },
        { { 0, 0, 8, 8 }, { 0, 1, 8, 8 }, false, false },
        { { 1, 0, 8, 8 }, { 0, 0, 8, 8 }, false, false },
        { { 0, 1, 8, 8 }, { 0, 0, 8, 8 }, false, false },
        { { 0, 0, 8, 8 }, { -1, 0, 8, 8 }, false, false },
        /* The right or bottom edge is larger than the largest int */
        { { 0, 0, 8, 8 }, { max - 7, 0, 8, 8 }, false, false },
        { { 0, 0, 8, 8 }, { 0, max - 7, 8, 8 }, false, false },
        { { max - 7, 0, 8, 8 }, { 0, 0, 8, 8 }, false, false },
        { { 0, max - 7, 8, 8 }, { 0, 0, 8, 8 }, false, false },
        /* These are empty, so there is nothing to do */
        { { 0, 0, 8, 8 }, { 8, 8, 0, 0 }, true, false },
        { { 0, 0, 8, 8 }, { 4, 4, -4, 4 }, true, false },
        { { 8, 8, 0, 0 }, { 0, 0, 8, 8 }, true, false },
        { { 0, 4, 8, 0 }, { 0, 0, 8, 8 }, true, false },
        { { 4, 0, 0, 8 }, { 0, 0, 8, 8 }, true, false },
        { { 4, 4, -4, 4 }, { 0, 0, 8, 8 }, true, false },
        { { 4, 4, 4, -4 }, { 0, 0, 8, 8 }, true, false },
    };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const Uint32 color = 0xFF123456, background = 0xFF000000;
    SDL_Surface *empty;
    GuardedSurface src, dst;
    int i, j, x, y;
    bool ok;

    if (!CreateGuardedSurface(&src, 8, 8, SDL_PIXELFORMAT_ARGB8888) || !CreateGuardedSurface(&dst, 8, 8, SDL_PIXELFORMAT_ARGB8888)) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_FillSurfaceRect, (src.surface, NULL, color));

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (j = 0; j < SDL_arraysize(tests); ++j) {
            const SDL_Rect *srcrect = &tests[j].src;
            const SDL_Rect *dstrect = &tests[j].dst;
            int wrong = 0;

            CHECK_FUNC(SDL_FillSurfaceRect, (dst.surface, NULL, background));
            ok = SDL_StretchSurface(src.surface, srcrect, dst.surface, dstrect, modes[i]);
            SDLTest_AssertCheck(ok == tests[j].ok, "Stretch %d,%d,%dx%d to %d,%d,%dx%d, expected: %d, got: %d",
                                srcrect->x, srcrect->y, srcrect->w, srcrect->h, dstrect->x, dstrect->y, dstrect->w, dstrect->h, tests[j].ok, ok);
            for (y = 0; y < 8; ++y) {
                for (x = 0; x < 8; ++x) {
                    const SDL_Point point = { x, y };
                    const Uint32 expected = (tests[j].drawn && SDL_PointInRect(&point, dstrect)) ? color : background;
                    if (((Uint32 *)dst.surface->pixels)[y * 8 + x] != expected) {
                        ++wrong;
                    }
                }
            }
            SDLTest_AssertCheck(wrong == 0, "Wrong pixels, expected: 0, got: %d", wrong);
        }

        /* An empty surface */
        empty = SDL_CreateSurface(0, 0, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(empty != NULL, "SDL_CreateSurface(0, 0)");
        CHECK_FUNC(SDL_FillSurfaceRect, (dst.surface, NULL, background));
        CHECK_FUNC(SDL_StretchSurface, (empty, NULL, dst.surface, NULL, modes[i]));
        SDLTest_AssertCheck(*(Uint32 *)dst.surface->pixels == background, "First pixel, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, background, *(Uint32 *)dst.surface->pixels);
        CHECK_FUNC(SDL_StretchSurface, (src.surface, NULL, empty, NULL, modes[i]));
        SDL_DestroySurface(empty);
    }

    DestroyGuardedSurface(&src);
    DestroyGuardedSurface(&dst);

    return TEST_COMPLETED;
}

/**
 * Tests SDL_StretchSurface() with surfaces that have no pixels
 */
static int SDLCALL surface_testStretchNULLPixels(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_NV12 };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_Rect nothing = { 0, 0, 0, 0 };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(formats); ++j) {
            SDL_Surface *surface = SDL_CreateSurface(8, 8, formats[i]);
            SDL_Surface *no_pixels = SDL_CreateSurfaceFrom(8, 8, formats[j], NULL, 0);

            SDLTest_AssertCheck(surface != NULL && no_pixels != NULL, "Create %s surface and %s surface without pixels", SDL_GetPixelFormatName(formats[i]), SDL_GetPixelFormatName(formats[j]));
            if (surface && no_pixels) {
                for (k = 0; k < SDL_arraysize(modes); ++k) {
                    bool ok;

                    SDL_ClearError();
                    ok = SDL_StretchSurface(no_pixels, NULL, surface, NULL, modes[k]);
                    SDLTest_AssertCheck(!ok, "Stretch from a surface without pixels, expected: false, got: %s, '%s'", ok ? "true" : "false", SDL_GetError());

                    SDL_ClearError();
                    ok = SDL_StretchSurface(surface, NULL, no_pixels, NULL, modes[k]);
                    SDLTest_AssertCheck(!ok, "Stretch to a surface without pixels, expected: false, got: %s, '%s'", ok ? "true" : "false", SDL_GetError());

                    /* No pixels are needed for this */
                    CHECK_FUNC(SDL_StretchSurface, (no_pixels, &nothing, surface, NULL, modes[k]));
                    CHECK_FUNC(SDL_StretchSurface, (surface, NULL, no_pixels, &nothing, modes[k]));
                }
            }
            SDL_DestroySurface(surface);
            SDL_DestroySurface(no_pixels);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests SDL_StretchSurface() to a part of a YUV surface, this can fail, but it must not change other pixels
 */
static int SDLCALL surface_testStretchToPartOfYUV(void *arg)
{
    enum
    {
        PACKED = 1,
        SEMI_PLANAR = 2,
        PLANAR = 4,
        PLANAR_444 = 8,
        ALL = PACKED | SEMI_PLANAR | PLANAR | PLANAR_444
    };
    const struct {
        SDL_PixelFormat format;
        int type;
    } formats[] = {
        { SDL_PIXELFORMAT_YUY2, PACKED },
        { SDL_PIXELFORMAT_UYVY, PACKED },
        { SDL_PIXELFORMAT_YVYU, PACKED },
        { SDL_PIXELFORMAT_NV12, SEMI_PLANAR },
        { SDL_PIXELFORMAT_NV21, SEMI_PLANAR },
        { SDL_PIXELFORMAT_P010, SEMI_PLANAR },
        { SDL_PIXELFORMAT_YV12, PLANAR },
        { SDL_PIXELFORMAT_IYUV, PLANAR },
        { SDL_PIXELFORMAT_I444, PLANAR_444 },
    };
    const struct {
        int w;
        SDL_Rect rect;
        int must_work;
    } tests[] = {
        { 64, { 0, 0, 64, 64 }, ALL },
        { 63, { 0, 0, 63, 64 }, ALL },
        { 64, { 0, 0, 32, 64 }, ALL },
        { 64, { 32, 0, 32, 64 }, PACKED | SEMI_PLANAR | PLANAR_444 },
        { 63, { 32, 0, 31, 64 }, PACKED | SEMI_PLANAR | PLANAR_444 },
        { 64, { 0, 0, 32, 32 }, PACKED },
        { 64, { 0, 32, 64, 32 }, PACKED },
        { 64, { 16, 16, 32, 32 }, PACKED },
        { 64, { 16, 15, 32, 33 }, PACKED },
        /* The last column shares its color with a pixel outside of the rectangle */
        { 64, { 0, 0, 31, 64 }, ALL },
        { 64, { 16, 0, 31, 64 }, PACKED | SEMI_PLANAR | PLANAR_444 },
        { 64, { 16, 16, 31, 32 }, PACKED },
        { 64, { 33, 0, 31, 64 }, PLANAR_444 },
        { 64, { 17, 16, 32, 32 }, 0 },
        { 64, { 17, 16, 31, 32 }, 0 },
    };
    SDL_Surface *red, *blue;
    int i, j, x, y;

    red = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_XRGB8888);
    blue = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(red != NULL && blue != NULL, "SDL_CreateSurface()");
    CHECK_FUNC(SDL_FillSurfaceRect, (red, NULL, 0xFFFF0000));
    CHECK_FUNC(SDL_FillSurfaceRect, (blue, NULL, 0xFF0000FF));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i].format);

        for (j = 0; j < SDL_arraysize(tests); ++j) {
            const SDL_Rect *rect = &tests[j].rect;
            const int shared_column = ((rect->w & 1) && formats[i].type != PLANAR_444) ? rect->x + rect->w : -1;
            SDL_Surface *dst = SDL_CreateSurface(tests[j].w, 64, formats[i].format);
            SDL_Surface *before, *after;
            bool ok;

            SDLTest_AssertCheck(dst != NULL, "Create a %dx64 %s surface", tests[j].w, name);
            if (!dst) {
                continue;
            }
            if (formats[i].format == SDL_PIXELFORMAT_P010) {
                CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, SDL_COLORSPACE_BT2020_FULL));
            }
            CHECK_FUNC(SDL_StretchSurface, (blue, NULL, dst, NULL, SDL_SCALEMODE_NEAREST));
            before = SDL_ConvertSurface(dst, SDL_PIXELFORMAT_XRGB8888);

            ok = SDL_StretchSurface(red, NULL, dst, rect, SDL_SCALEMODE_NEAREST);
            if (tests[j].must_work & formats[i].type) {
                SDLTest_AssertCheck(ok, "Stretch to %d,%d,%dx%d of the %s surface, expected: true, got: %s", rect->x, rect->y, rect->w, rect->h, name, ok ? "true" : SDL_GetError());
            } else {
                SDLTest_AssertPass("Stretch to %d,%d,%dx%d of the %s surface, got: %s", rect->x, rect->y, rect->w, rect->h, name, ok ? "true" : SDL_GetError());
            }

            after = SDL_ConvertSurface(dst, SDL_PIXELFORMAT_XRGB8888);
            SDLTest_AssertCheck(before != NULL && after != NULL, "SDL_ConvertSurface()");
            if (before && after) {
                int wrong_inside = 0, wrong_outside = 0;

                for (y = 0; y < 64; ++y) {
                    for (x = 0; x < tests[j].w; ++x) {
                        const SDL_Point point = { x, y };
                        const Uint32 old_pixel = ((Uint32 *)((Uint8 *)before->pixels + y * before->pitch))[x] & 0xFFFFFF;
                        const Uint32 pixel = ((Uint32 *)((Uint8 *)after->pixels + y * after->pitch))[x] & 0xFFFFFF;
                        if (ok && SDL_PointInRect(&point, rect)) {
                            if ((pixel >> 16) < 0xE0 || ((pixel >> 8) & 0xFF) > 0x20 || (pixel & 0xFF) > 0x20) {
                                ++wrong_inside;
                            }
                        } else if (!ok || x != shared_column || y < rect->y || y >= rect->y + rect->h) {
                            if (pixel != old_pixel) {
                                ++wrong_outside;
                            }
                        }
                    }
                }
                SDLTest_AssertCheck((*(Uint32 *)before->pixels & 0xFF) >= 0xE0, "First pixel should be blue before the stretch, got: 0x%.8" SDL_PRIx32, *(Uint32 *)before->pixels);
                SDLTest_AssertCheck(wrong_inside == 0, "Pixels inside of the rectangle that are not red, expected: 0, got: %d", wrong_inside);
                SDLTest_AssertCheck(wrong_outside == 0, "Other pixels that changed, expected: 0, got: %d", wrong_outside);
            }
            SDL_DestroySurface(before);
            SDL_DestroySurface(after);
            SDL_DestroySurface(dst);
        }
    }

    SDL_DestroySurface(red);
    SDL_DestroySurface(blue);

    return TEST_COMPLETED;
}

/**
 * Tests SDL_StretchSurface() with pixels that are more than 2 GB after the start of the surface
 */
static int SDLCALL surface_testStretchLargePitch(void *arg)
{
    const struct {
        SDL_PixelFormat format;
        SDL_ScaleMode mode;
    } tests[] = {
        { SDL_PIXELFORMAT_ARGB8888, SDL_SCALEMODE_NEAREST },
        { SDL_PIXELFORMAT_ARGB8888, SDL_SCALEMODE_LINEAR },
        { SDL_PIXELFORMAT_RGB24, SDL_SCALEMODE_NEAREST },
        { SDL_PIXELFORMAT_RGB24, SDL_SCALEMODE_LINEAR },
        { SDL_PIXELFORMAT_YUY2, SDL_SCALEMODE_NEAREST },
    };
    const SDL_Rect last_row = { 0, LARGE_PITCH_ROWS - 1, 2, 1 };
    Uint8 *pixels = AllocateLargePitchPixels();
    int i, j;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const SDL_PixelFormat format = tests[i].format;
        const int row_size = 2 * SDL_BYTESPERPIXEL(format);
        SDL_Surface *large = SDL_CreateSurfaceFrom(2, LARGE_PITCH_ROWS, format, pixels, LARGE_PITCH);
        SDL_Surface *small = SDL_CreateSurface(2, 1, format);
        SDL_Surface *copy = SDL_CreateSurface(2, 1, format);
        SDL_Surface *expected = SDL_CreateSurface(2, 1, format);

        SDLTest_AssertCheck(large != NULL && small != NULL && copy != NULL && expected != NULL, "Create %s surfaces", SDL_GetPixelFormatName(format));
        if (large && small && copy && expected) {
            for (j = 0; j < row_size; ++j) {
                ((Uint8 *)small->pixels)[j] = (Uint8)(0x50 + j * 0x10);
            }
            CHECK_FUNC(SDL_StretchSurface, (small, NULL, expected, NULL, tests[i].mode));

            /* Write the last row */
            for (j = 0; j < LARGE_PITCH_ROWS; ++j) {
                SDL_memset(GetLargePitchRow(pixels, j), 0, 16);
            }
            CHECK_FUNC(SDL_StretchSurface, (small, NULL, large, &last_row, tests[i].mode));
            SDLTest_AssertCheck(SDL_memcmp(GetLargePitchRow(pixels, last_row.y), expected->pixels, row_size) == 0, "The last row should be written");

            /* Read the last row */
            SDL_memcpy(GetLargePitchRow(pixels, last_row.y), small->pixels, row_size);
            CHECK_FUNC(SDL_StretchSurface, (large, &last_row, copy, NULL, tests[i].mode));
            SDLTest_AssertCheck(SDL_memcmp(copy->pixels, expected->pixels, row_size) == 0, "The last row should be read");
        }
        SDL_DestroySurface(large);
        SDL_DestroySurface(small);
        SDL_DestroySurface(copy);
        SDL_DestroySurface(expected);
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Tests blitting a surface more than once, with other colorspaces than for the blit before
 */
static int SDLCALL surface_testBlitColorspaceChange(void *arg)
{
    enum
    {
        SRC,
        DST1,
        DST2,
        NUM_SURFACES
    };
    /* 0x80 in sRGB is 0x37 in linear sRGB, and 0x80 in linear sRGB is 0xBC in sRGB */
    const struct {
        int change; /* The surface that gets the other colorspace before the blit */
        int dst;
        int expected;
    } steps[] = {
        { -1, DST1, 0x80 },
        { -1, DST2, 0x80 },
        { DST2, DST2, 0x37 }, /* The colorspace of the same destination changes */
        { -1, DST1, 0x80 },   /* The destination changes */
        { -1, DST2, 0x37 },
        { SRC, DST2, 0x80 },  /* The colorspace of the source changes */
        { -1, DST1, 0xBC },
        { DST1, DST1, 0x80 },
        { SRC, DST1, 0x37 },
        { DST1, DST1, 0x80 },
    };
    const struct {
        SDL_PixelFormat format;
        bool rle;
    } tests[] = {
        { SDL_PIXELFORMAT_XRGB8888, false },
        { SDL_PIXELFORMAT_ARGB8888, false },
        { SDL_PIXELFORMAT_RGB24, false },
        { SDL_PIXELFORMAT_XRGB8888, true },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const SDL_PixelFormat format = tests[i].format;
        SDL_Surface *surfaces[NUM_SURFACES];
        bool linear[NUM_SURFACES];

        surfaces[SRC] = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
        surfaces[DST1] = SDL_CreateSurface(4, 4, format);
        surfaces[DST2] = SDL_CreateSurface(4, 4, format);
        for (j = 0; j < NUM_SURFACES; ++j) {
            linear[j] = false;
            SDLTest_AssertCheck(surfaces[j] != NULL, "SDL_CreateSurface()");
            CHECK_FUNC(SDL_SetSurfaceColorspace, (surfaces[j], SDL_COLORSPACE_SRGB));
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (surfaces[SRC], NULL, 0xFF808080));
        if (tests[i].rle) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surfaces[SRC], true, 0xFFFF00FF));
            CHECK_FUNC(SDL_SetSurfaceRLE, (surfaces[SRC], true));
        }

        for (j = 0; j < SDL_arraysize(steps); ++j) {
            const int change = steps[j].change;
            SDL_Surface *dst = surfaces[steps[j].dst];
            Uint8 r = 0, g = 0, b = 0;

            if (change >= 0) {
                linear[change] = !linear[change];
                CHECK_FUNC(SDL_SetSurfaceColorspace, (surfaces[change], linear[change] ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB));
            }
            CHECK_FUNC(SDL_ClearSurface, (dst, 0.0f, 0.0f, 0.0f, 1.0f));
            CHECK_FUNC(SDL_BlitSurface, (surfaces[SRC], NULL, dst, NULL));
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, NULL));
            SDLTest_AssertCheck(SDL_abs(r - steps[j].expected) <= 1 && g == r && b == r, "Step %d, blit from %s%s to %s %s, expected: 0x%x, got: 0x%x,0x%x,0x%x", j,
                                tests[i].rle ? "RLE " : "", linear[SRC] ? "linear" : "sRGB", linear[steps[j].dst] ? "linear" : "sRGB", SDL_GetPixelFormatName(format), (unsigned int)steps[j].expected, r, g, b);
        }

        for (j = 0; j < NUM_SURFACES; ++j) {
            SDL_DestroySurface(surfaces[j]);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Memory functions that give the memory of a certain palette to the next palette
 */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    void *palette;
    bool is_free;
} palette_memory;

static void *SDLCALL PaletteMemoryMalloc(size_t size)
{
    if (size == sizeof(SDL_Palette) && palette_memory.is_free && SDL_GetCurrentThreadID() == palette_memory.thread) {
        palette_memory.is_free = false;
        return palette_memory.palette;
    }
    return palette_memory.malloc_func(size);
}

static void SDLCALL PaletteMemoryFree(void *mem)
{
    if (mem && mem == palette_memory.palette && !palette_memory.is_free) {
        palette_memory.is_free = true;
        return;
    }
    palette_memory.free_func(mem);
}

/**
 * Tests blits to a new palette that has the same address as the destroyed palette of the blit before
 */
static int SDLCALL surface_testBlitNewPaletteSameAddress(void *arg)
{
    const SDL_Color red = { 0xFF, 0x00, 0x00, 0xFF };
    const SDL_Color blue = { 0x00, 0x00, 0xFF, 0xFF };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_INDEX8 };
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(2, 2, formats[i]);
        SDL_Surface *dst = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_INDEX8);

        SDLTest_AssertCheck(src != NULL && dst != NULL, "SDL_CreateSurface()");
        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            SDL_Palette *palette = SDL_CreateSurfacePalette(src);
            SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, &red, 0, 1));
            CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, 0));
        } else {
            CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, 0xFFFF0000));
        }

        SDL_zero(palette_memory);
        palette_memory.thread = SDL_GetCurrentThreadID();
        SDL_GetMemoryFunctions(&palette_memory.malloc_func, &palette_memory.calloc_func, &palette_memory.realloc_func, &palette_memory.free_func);
        SDL_SetMemoryFunctions(PaletteMemoryMalloc, palette_memory.calloc_func, palette_memory.realloc_func, PaletteMemoryFree);

        for (j = 0; j < 4; ++j) {
            const Uint8 expected = (Uint8)(j & 1);
            SDL_Color colors[2];
            SDL_Palette *palette;
            bool same_address;

            colors[expected] = red;
            colors[1 - expected] = blue;

            palette = SDL_CreatePalette(2);
            same_address = (j == 0 || palette == palette_memory.palette);
            palette_memory.palette = palette;
            SDLTest_AssertCheck(palette != NULL && same_address, "SDL_CreatePalette() should use the same memory again");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, 2));
            CHECK_FUNC(SDL_SetSurfacePalette, (dst, palette));
            SDL_DestroyPalette(palette);

            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
            SDLTest_AssertCheck(*(Uint8 *)dst->pixels == expected, "Blit %s to palette %d, expected index: %d, got: %d", SDL_GetPixelFormatName(formats[i]), j, expected, *(Uint8 *)dst->pixels);

            CHECK_FUNC(SDL_SetSurfacePalette, (dst, NULL));
            SDLTest_AssertCheck(palette_memory.is_free, "The palette should be destroyed");
        }

        SDL_SetMemoryFunctions(palette_memory.malloc_func, palette_memory.calloc_func, palette_memory.realloc_func, palette_memory.free_func);
        if (palette_memory.is_free) {
            SDL_free(palette_memory.palette);
        }

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Helpers for surface_testReleaseSharedPalette
 */
typedef struct
{
    SDL_Surface *surfaces[25000];
    SDL_Semaphore *start;
} ReleasePaletteThread;

static int SDLCALL ReleasePaletteThreadFunc(void *userdata)
{
    ReleasePaletteThread *data = (ReleasePaletteThread *)userdata;
    int i;

    if (data->start) {
        SDL_WaitSemaphore(data->start);
    }
    for (i = 0; i < SDL_arraysize(data->surfaces); ++i) {
        SDL_SetSurfacePalette(data->surfaces[i], NULL);
    }
    return 0;
}

/**
 * Tests removing the same palette from different surfaces on different threads
 */
static int SDLCALL surface_testReleaseSharedPalette(void *arg)
{
#if defined(SDL_PLATFORM_EMSCRIPTEN) && !defined(__EMSCRIPTEN_PTHREADS__)
    const bool threaded = false;
#else
    const bool threaded = true;
#endif
    const int num_threads = 4;
    ReleasePaletteThread *data = (ReleasePaletteThread *)SDL_calloc(num_threads, sizeof(*data));
    SDL_Semaphore *start = threaded ? SDL_CreateSemaphore(0) : NULL;
    SDL_Palette *palette = SDL_CreatePalette(256);
    SDL_Thread *threads[4];
    int num_references = 0;
    int i, j;

    SDLTest_AssertCheck(data && (!threaded || start) && palette, "Create the palette and the thread data");
    if (!data || (threaded && !start) || !palette) {
        SDL_free(data);
        SDL_DestroySemaphore(start);
        SDL_DestroyPalette(palette);
        return TEST_ABORTED;
    }

    for (i = 0; i < num_threads; ++i) {
        data[i].start = start;
        for (j = 0; j < SDL_arraysize(data[i].surfaces); ++j) {
            data[i].surfaces[j] = SDL_CreateSurfaceFrom(0, 0, SDL_PIXELFORMAT_INDEX8, NULL, 0);
            if (SDL_SetSurfacePalette(data[i].surfaces[j], palette)) {
                ++num_references;
            }
        }
    }
    SDLTest_AssertCheck(palette->refcount == num_references + 1, "Verify the reference count of the palette, expected: %d, got: %d", num_references + 1, palette->refcount);

    if (threaded) {
        for (i = 0; i < num_threads; ++i) {
            threads[i] = SDL_CreateThread(ReleasePaletteThreadFunc, "ReleasePalette", &data[i]);
            SDLTest_AssertCheck(threads[i] != NULL, "SDL_CreateThread()");
        }
        for (i = 0; i < num_threads; ++i) {
            SDL_SignalSemaphore(start);
        }
    }
    for (i = 0; i < num_threads; ++i) {
        if (threaded) {
            SDL_WaitThread(threads[i], NULL);
        } else {
            ReleasePaletteThreadFunc(&data[i]);
        }
        for (j = 0; j < SDL_arraysize(data[i].surfaces); ++j) {
            SDL_DestroySurface(data[i].surfaces[j]);
        }
    }

    SDLTest_AssertCheck(palette->refcount == 1, "Verify the reference count without the surfaces, expected: 1, got: %d", palette->refcount);
    palette->refcount = 1;
    SDL_DestroyPalette(palette);
    SDL_DestroySemaphore(start);
    SDL_free(data);

    return TEST_COMPLETED;
}

/**
 * Tests that rotated lines don't vanish
 */
static int SDLCALL surface_testRotateLine(void *arg)
{
    const SDL_Point sizes[] = { { 1, 40 }, { 40, 1 }, { 1, 1 }, { 2, 40 }, { 40, 2 } };
    const float angles[] = { 0.0f, 10.0f, 30.0f, 45.0f, 90.0f, 135.0f, 200.0f, 330.0f, -60.0f };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB4444 };
    int i, j, k, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(sizes); ++j) {
            const int area = sizes[j].x * sizes[j].y;
            SDL_Surface *surface = SDL_CreateSurface(sizes[j].x, sizes[j].y, formats[i]);
            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
            CHECK_FUNC(SDL_ClearSurface, (surface, 1.0f, 0.0f, 0.0f, 1.0f));

            for (k = 0; k < SDL_arraysize(angles); ++k) {
                SDL_Surface *rotated = SDL_RotateSurface(surface, angles[k]);
                int covered = 0;

                SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface()");
                if (rotated) {
                    for (y = 0; y < rotated->h; ++y) {
                        for (x = 0; x < rotated->w; ++x) {
                            Uint8 r = 0, a = 0;
                            SDL_ReadSurfacePixel(rotated, x, y, &r, NULL, NULL, &a);
                            covered += (r * a) / 255;
                        }
                    }
                    covered /= 255;
                    /* About half a pixel can be lost at each edge */
                    SDLTest_AssertCheck(covered * 100 >= area * 30 && covered * 100 <= area * 125, "Rotate %dx%d %s by %g degrees, expected: about %d red pixels, got: %d in %dx%d pixels",
                                        sizes[j].x, sizes[j].y, SDL_GetPixelFormatName(formats[i]), angles[k], area, covered, rotated->w, rotated->h);
                    SDL_DestroySurface(rotated);
                }
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a rotated surface has the colorspace of the source
 */
static int SDLCALL surface_testRotateColorspace(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XBGR8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_INDEX8 };
    const SDL_Colorspace colorspaces[] = { SDL_COLORSPACE_SRGB, SDL_COLORSPACE_SRGB_LINEAR };
    const float angles[] = { 45.0f, 90.0f, 180.0f };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(colorspaces); ++j) {
            SDL_Surface *surface = SDL_CreateSurface(20, 20, formats[i]);

            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
            CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, colorspaces[j]));
            if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
                DitherPalette(SDL_CreateSurfacePalette(surface));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 1));
            }

            for (k = 0; k < SDL_arraysize(angles); ++k) {
                SDL_Surface *rotated = SDL_RotateSurface(surface, angles[k]);
                SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface()");
                if (rotated) {
                    const SDL_Colorspace colorspace = SDL_GetSurfaceColorspace(rotated);
                    SDLTest_AssertCheck(colorspace == colorspaces[j], "Rotate %s by %g degrees, expected colorspace: 0x%x, got: 0x%x",
                                        SDL_GetPixelFormatName(formats[i]), angles[k], (unsigned int)colorspaces[j], (unsigned int)colorspace);
                    SDL_DestroySurface(rotated);
                }
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the clipping rectangle of a rotated surface isn't larger than the surface
 */
static int SDLCALL surface_testRotateClipRect(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_INDEX8 };
    const float angles[] = { 0.0f, 45.0f, 90.0f };
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *surface = SDL_CreateSurface(20, 10, formats[i]);

        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            DitherPalette(SDL_CreateSurfacePalette(surface));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 1));
        }

        for (j = 0; j < SDL_arraysize(angles); ++j) {
            SDL_Surface *rotated = SDL_RotateSurface(surface, angles[j]);

            SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface()");
            if (rotated) {
                SDL_Rect clip = { 0, 0, 0, 0 };

                CHECK_FUNC(SDL_GetSurfaceClipRect, (rotated, &clip));
                SDLTest_AssertCheck(clip.x == 0 && clip.y == 0 && clip.w == rotated->w && clip.h == rotated->h, "Rotate %s by %g degrees, expected clipping rectangle: 0,0,%dx%d, got: %d,%d,%dx%d",
                                    SDL_GetPixelFormatName(formats[i]), angles[j], rotated->w, rotated->h, clip.x, clip.y, clip.w, clip.h);
                SDL_DestroySurface(rotated);
            }
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests rotating a surface with more than 2 GB between the first and the last row
 */
static int SDLCALL surface_testRotateLargePitch(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_INDEX8 };
    const float angles[] = { 0.0f, 10.0f, 90.0f, 180.0f, 270.0f };
    Uint8 *pixels = AllocateLargePitchPixels();
    int i, j, x, y;

    if (!pixels) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int row_size = 4 * SDL_BYTESPERPIXEL(formats[i]);
        SDL_Surface *large = SDL_CreateSurfaceFrom(4, LARGE_PITCH_ROWS, formats[i], pixels, LARGE_PITCH);
        SDL_Surface *small = SDL_CreateSurface(4, LARGE_PITCH_ROWS, formats[i]);

        SDLTest_AssertCheck(large != NULL && small != NULL, "Create %s surfaces", SDL_GetPixelFormatName(formats[i]));
        if (!large || !small) {
            SDL_DestroySurface(large);
            SDL_DestroySurface(small);
            continue;
        }

        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            DitherPalette(SDL_CreateSurfacePalette(small));
            CHECK_FUNC(SDL_SetSurfacePalette, (large, SDL_GetSurfacePalette(small)));
            /* At arbitrary angles, INDEX8 needs a colorkey to avoid conversion. */
            CHECK_FUNC(SDL_SetSurfaceColorKey, (small, true, 0));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (large, true, 0));
        }
        for (y = 0; y < LARGE_PITCH_ROWS; ++y) {
            Uint8 *row = (Uint8 *)small->pixels + y * small->pitch;
            for (x = 0; x < row_size; ++x) {
                row[x] = (Uint8)(1 + y * row_size + x);
            }
            SDL_memcpy(GetLargePitchRow(pixels, y), row, row_size);
        }

        for (j = 0; j < SDL_arraysize(angles); ++j) {
            SDL_Surface *expected = SDL_RotateSurface(small, angles[j]);
            SDL_Surface *rotated = SDL_RotateSurface(large, angles[j]);

            SDLTest_AssertCheck(expected != NULL && rotated != NULL, "SDL_RotateSurface()");
            if (expected && rotated) {
                bool equal = (rotated->w == expected->w && rotated->h == expected->h);
                for (y = 0; equal && y < expected->h; ++y) {
                    equal = (SDL_memcmp((Uint8 *)rotated->pixels + y * rotated->pitch, (Uint8 *)expected->pixels + y * expected->pitch, expected->w * SDL_BYTESPERPIXEL(formats[i])) == 0);
                }
                SDLTest_AssertCheck(equal, "Rotate %s by %g degrees, the pitch should not change the result", SDL_GetPixelFormatName(formats[i]), angles[j]);
            }
            SDL_DestroySurface(expected);
            SDL_DestroySurface(rotated);
        }
        SDL_DestroySurface(large);
        SDL_DestroySurface(small);
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Tests rotating a surface with a pitch that isn't a multiple of the pixel size
 */
static int SDLCALL surface_testRotateUnalignedPitch(void *arg)
{
    const float angles[] = { 0.0f, 45.0f, 90.0f, 200.0f };
    SDL_Surface *surface = CreatePatternSurface(9, 7, SDL_PIXELFORMAT_ARGB8888);
    int i, layout, y;

    if (!surface) {
        return TEST_ABORTED;
    }
    for (layout = 0; layout < SDL_arraysize(unalignedLayouts); ++layout) {
        SDL_Surface *unaligned = CreateUnalignedSurface(surface, layout);
        if (!unaligned) {
            continue;
        }
        for (i = 0; i < SDL_arraysize(angles); ++i) {
            SDL_Surface *expected = SDL_RotateSurface(surface, angles[i]);
            SDL_Surface *rotated = SDL_RotateSurface(unaligned, angles[i]);

            SDLTest_AssertCheck(expected != NULL && rotated != NULL, "SDL_RotateSurface()");
            if (expected && rotated) {
                bool equal = (rotated->w == expected->w && rotated->h == expected->h);
                for (y = 0; equal && y < expected->h; ++y) {
                    equal = (SDL_memcmp((Uint8 *)rotated->pixels + y * rotated->pitch, (Uint8 *)expected->pixels + y * expected->pitch, GetRowLength(expected)) == 0);
                }
                SDLTest_AssertCheck(equal, "Rotate by %g degrees, layout %d, the pitch should not change the result", angles[i], layout);
            }
            SDL_DestroySurface(expected);
            SDL_DestroySurface(rotated);
        }
        DestroyUnalignedSurface(unaligned, layout);
    }
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

static int SDLCALL surface_testScale(void *arg)
{
    SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010,
        SDL_PIXELFORMAT_ARGB64, SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_ARGB128_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT,
    };
    SDL_ScaleMode modes[] = {
        SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_PIXELART
    };
    SDL_Surface *surface, *result;
    SDL_PixelFormat format;
    SDL_ScaleMode mode;
    const float MAXIMUM_ERROR = 0.0001f;
    float srcR = 10 / 255.0f, srcG = 128 / 255.0f, srcB = 240 / 255.0f, srcA = 170 / 255.0f;
    float actualR, actualG, actualB, actualA;
    float deltaR, deltaG, deltaB, deltaA;
    int i, j, ret;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            format = formats[i];
            mode = modes[j];

            surface = SDL_CreateSurface(1, 1, format);
            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
            ret = SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
            SDLTest_AssertCheck(ret == true, "SDL_SetSurfaceColorspace()");
            ret = SDL_ClearSurface(surface, srcR, srcG, srcB, srcA);
            SDLTest_AssertCheck(ret == true, "SDL_ClearSurface()");
            result = SDL_ScaleSurface(surface, 2, 2, mode);
            SDLTest_AssertCheck(ret == true, "SDL_PremultiplySurfaceAlpha()");
            ret = SDL_ReadSurfacePixelFloat(result, 1, 1, &actualR, &actualG, &actualB, &actualA);
            SDLTest_AssertCheck(ret == true, "SDL_ReadSurfacePixelFloat()");
            deltaR = SDL_fabsf(actualR - srcR);
            deltaG = SDL_fabsf(actualG - srcG);
            deltaB = SDL_fabsf(actualB - srcB);
            deltaA = SDL_fabsf(actualA - srcA);
            SDLTest_AssertCheck(
                deltaR <= MAXIMUM_ERROR &&
                deltaG <= MAXIMUM_ERROR &&
                deltaB <= MAXIMUM_ERROR &&
                deltaA <= MAXIMUM_ERROR,
                "Checking %s %s scaling results, expected %.4f,%.4f,%.4f,%.4f got %.4f,%.4f,%.4f,%.4f",
                SDL_GetPixelFormatName(format),
                mode == SDL_SCALEMODE_NEAREST ? "nearest" :
                mode == SDL_SCALEMODE_LINEAR ? "linear" :
                mode == SDL_SCALEMODE_PIXELART ? "pixelart" : "unknown",
                srcR, srcG, srcB, srcA, actualR, actualG, actualB, actualA);

            SDL_DestroySurface(surface);
            SDL_DestroySurface(result);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests scaling surfaces that have palette indices, but no palette
 */
static int SDLCALL surface_testScaleWithoutPalette(void *arg)
{
    const Uint8 image[4] = { 1, 2, 3, 200 };
    SDL_Surface *src, *dst, *scaled;
    int i, x;

    for (i = 0; i < 4; ++i) {
        const bool src_palette = (i & 1) != 0;
        const bool dst_palette = (i & 2) != 0;

        src = SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_INDEX8);
        dst = SDL_CreateSurface(8, 1, SDL_PIXELFORMAT_INDEX8);
        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create surfaces, source palette: %d, destination palette: %d", src_palette, dst_palette);
        if (!src || !dst) {
            return TEST_ABORTED;
        }
        SDL_memcpy(src->pixels, image, sizeof(image));
        if (src_palette) {
            DitherPalette(SDL_CreateSurfacePalette(src));
        }
        if (dst_palette) {
            DitherPalette(SDL_CreateSurfacePalette(dst));
        }

        /* This is how the blit works without scaling */
        CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
        SDLTest_AssertCheck(SDL_memcmp(dst->pixels, image, sizeof(image)) == 0, "SDL_BlitSurface() should copy the indices");

        CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, NULL, SDL_SCALEMODE_NEAREST));
        for (x = 0; x < dst->w; ++x) {
            const int actual = ((Uint8 *)dst->pixels)[x];
            SDLTest_AssertCheck(actual == image[x / 2], "SDL_BlitSurfaceScaled(), index at %d, expected: %d, got: %d", x, image[x / 2], actual);
        }

        scaled = SDL_ScaleSurface(src, 8, 1, SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface()");
        if (scaled) {
            SDLTest_AssertCheck((SDL_GetSurfacePalette(scaled) != NULL) == src_palette, "The scaled surface should have a palette if the original has one");
            for (x = 0; x < scaled->w; ++x) {
                const int actual = ((Uint8 *)scaled->pixels)[x];
                SDLTest_AssertCheck(actual == image[x / 2], "SDL_ScaleSurface(), index at %d, expected: %d, got: %d", x, image[x / 2], actual);
            }
            SDL_DestroySurface(scaled);
        }

        SDL_DestroySurface(src);
        SDL_DestroySurface(dst);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a colorkey still works after scaling
 */
static int SDLCALL surface_testScaleColorkey(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8
    };
    /* Black is the pixel value 0 in all formats, and it isn't transparent */
    const SDL_Color colors[] = {
        { 0x00, 0x00, 0x00, 0xff }, { 0xff, 0x00, 0xff, 0xff }, { 0x00, 0xff, 0x00, 0xff }, { 0xff, 0xff, 0xff, 0xff }
    };
    const int key_index = 1;
    const int image[2][2] = { { 1, 0 }, { 2, 1 } };
    const SDL_Color background = { 0xff, 0xff, 0x00, 0xff };
    const SDL_Point positions[] = {
        { 0, 0 }, /* This one isn't clipped */
        { 1, 0 }, { -1, 0 }, { 0, 2 }, { 0, -3 }, { 3, -2 }
    };
    SDL_Surface *surface, *scaled, *dst;
    SDL_Palette *palette;
    Uint32 key, scaled_key;
    Uint8 r, g, b;
    int i, j, x, y;

    dst = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        surface = SDL_CreateSurface(2, 2, formats[i]);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
        if (!surface) {
            continue;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            palette = SDL_CreateSurfacePalette(surface);
            SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
        }
        for (y = 0; y < 2; ++y) {
            for (x = 0; x < 2; ++x) {
                const SDL_Color *color = &colors[image[y][x]];
                CHECK_FUNC(SDL_WriteSurfacePixel, (surface, x, y, color->r, color->g, color->b, color->a));
            }
        }
        key = SDL_MapSurfaceRGB(surface, colors[key_index].r, colors[key_index].g, colors[key_index].b);
        CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));

        scaled = SDL_ScaleSurface(surface, 4, 4, SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface() with %s", name);
        if (scaled) {
            scaled_key = 0;
            CHECK_FUNC(SDL_GetSurfaceColorKey, (scaled, &scaled_key));
            SDLTest_AssertCheck(scaled_key == key, "Colorkey of the copy, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, key, scaled_key);
        }

        /* Blit the scaled copy, and then let SDL_BlitSurfaceScaled() do the scaling */
        for (j = -1; j < (int)SDL_arraysize(positions); ++j) {
            const SDL_Point pos = positions[SDL_max(j, 0)];
            const SDL_Rect dstrect = { pos.x, pos.y, 4, 4 };
            int wrong = 0;

            if (j < 0 && !scaled) {
                continue;
            }
            if (j == 0 && SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                /* The blitter for this case doesn't draw anything yet */
                continue;
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background.r, background.g, background.b)));
            if (j < 0) {
                CHECK_FUNC(SDL_BlitSurface, (scaled, NULL, dst, NULL));
            } else {
                CHECK_FUNC(SDL_BlitSurfaceScaled, (surface, NULL, dst, &dstrect, SDL_SCALEMODE_NEAREST));
            }
            for (y = 0; y < 4; ++y) {
                for (x = 0; x < 4; ++x) {
                    const SDL_Point point = { x, y };
                    const SDL_Color *expected = &background;
                    if (SDL_PointInRect(&point, &dstrect)) {
                        const int index = image[(y - pos.y) / 2][(x - pos.x) / 2];
                        if (index != key_index) {
                            expected = &colors[index];
                        }
                    }
                    CHECK_FUNC(SDL_ReadSurfacePixel, (dst, x, y, &r, &g, &b, NULL));
                    if (r != expected->r || g != expected->g || b != expected->b) {
                        ++wrong;
                    }
                }
            }
            if (j < 0) {
                SDLTest_AssertCheck(wrong == 0, "Blit the scaled %s copy, wrong pixels, expected: 0, got: %d", name, wrong);
            } else {
                SDLTest_AssertCheck(wrong == 0, "Scaled %s blit to %d,%d, wrong pixels, expected: 0, got: %d", name, pos.x, pos.y, wrong);
            }
        }

        SDL_DestroySurface(scaled);
        SDL_DestroySurface(surface);
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests scaling surfaces without pixels, they keep the format and get the new size
 */
static int SDLCALL surface_testScaleNULLPixels(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_Point sizes[] = { { 7, 5 }, { 40, 30 }, { 2, 1 }, { 16, 16 } };
    SDL_Surface *surface, *scaled;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        surface = SDL_CreateSurfaceFrom(16, 16, formats[i], NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%s)", SDL_GetPixelFormatName(formats[i]));
        if (!surface) {
            continue;
        }
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            for (k = 0; k < SDL_arraysize(sizes); ++k) {
                scaled = SDL_ScaleSurface(surface, sizes[k].x, sizes[k].y, modes[j]);
                SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface(%s, %d, %d, %d)", SDL_GetPixelFormatName(formats[i]), sizes[k].x, sizes[k].y, (int)modes[j]);
                if (scaled) {
                    SDLTest_AssertCheck(scaled->w == sizes[k].x && scaled->h == sizes[k].y && scaled->format == formats[i] && scaled->pixels == NULL,
                                        "Expected: %dx%d %s without pixels, got: %dx%d %s %s pixels",
                                        sizes[k].x, sizes[k].y, SDL_GetPixelFormatName(formats[i]),
                                        scaled->w, scaled->h, SDL_GetPixelFormatName(scaled->format), scaled->pixels ? "with" : "without");
                    SDL_DestroySurface(scaled);
                }
            }
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests linear scaling with sizes where twice the size isn't a valid int
 */
static int SDLCALL surface_testScaleHugeSize(void *arg)
{
    const struct
    {
        int src_w, src_h, w, h;
    } sizes[] = {
        { 4, 4, 0x40000000, 1 },
        { 4, 4, 1, 0x40000001 },
        { 4, 4, 0x20000000, 1 },
        { SDL_MAX_SINT32, 1, 1, 1 },
        { 1, SDL_MAX_SINT32, 1, 1 },
        { SDL_MAX_SINT32, 1, SDL_MAX_SINT32, 1 }
    };
    SDL_Surface *surface, *scaled;
    int i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        /* These surfaces have no pixels, so they don't need any memory */
        surface = SDL_CreateSurfaceFrom(sizes[i].src_w, sizes[i].src_h, SDL_PIXELFORMAT_RGB332, NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%d, %d)", sizes[i].src_w, sizes[i].src_h);
        if (!surface) {
            continue;
        }
        scaled = SDL_ScaleSurface(surface, sizes[i].w, sizes[i].h, SDL_SCALEMODE_LINEAR);
        SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface(%d, %d)", sizes[i].w, sizes[i].h);
        if (scaled) {
            SDLTest_AssertCheck(scaled->w == sizes[i].w && scaled->h == sizes[i].h, "Size, expected: %dx%d, got: %dx%d", sizes[i].w, sizes[i].h, scaled->w, scaled->h);
            SDL_DestroySurface(scaled);
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests rotating surfaces without pixels, they get the same size as surfaces with pixels
 */
static int SDLCALL surface_testRotateNULLPixels(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_INDEX8
    };
    const float angles[] = { 0.0f, 90.0f, 180.0f, -90.0f, 45.0f, -30.5f };
    const SDL_Point empty_sizes[] = { { 0, 0 }, { 0, 5 }, { 5, 0 } };
    SDL_Surface *surface, *reference, *rotated, *expected;
    SDL_Palette *palette;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        /* With and without a colorkey */
        for (k = 0; k < 2; ++k) {
            surface = SDL_CreateSurfaceFrom(12, 5, formats[i], NULL, 0);
            reference = SDL_CreateSurface(12, 5, formats[i]);
            SDLTest_AssertCheck(surface != NULL && reference != NULL, "Create %s surfaces", name);
            if (surface && reference) {
                if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
                    palette = SDL_CreateSurfacePalette(reference);
                    DitherPalette(palette);
                    CHECK_FUNC(SDL_SetSurfacePalette, (surface, palette));
                }
                if (k) {
                    CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 3));
                    CHECK_FUNC(SDL_SetSurfaceColorKey, (reference, true, 3));
                }
                for (j = 0; j < SDL_arraysize(angles); ++j) {
                    rotated = SDL_RotateSurface(surface, angles[j]);
                    expected = SDL_RotateSurface(reference, angles[j]);
                    SDLTest_AssertCheck(rotated != NULL && expected != NULL, "SDL_RotateSurface(%s, %g)%s", name, angles[j], k ? " with a colorkey" : "");
                    if (rotated && expected) {
                        SDLTest_AssertCheck(rotated->w == expected->w && rotated->h == expected->h && rotated->format == formats[i] && !rotated->pixels,
                                            "Expected: %dx%d %s without pixels, got: %dx%d %s %s pixels", expected->w, expected->h, name,
                                            rotated->w, rotated->h, SDL_GetPixelFormatName(rotated->format), rotated->pixels ? "with" : "without");
                        SDLTest_AssertCheck(SDL_GetSurfacePalette(rotated) == SDL_GetSurfacePalette(surface), "The palette has to stay the same");
                        SDLTest_AssertCheck(SDL_SurfaceHasColorKey(rotated) == (k != 0), "Colorkey, expected: %d, got: %d", k, SDL_SurfaceHasColorKey(rotated));
                    }
                    SDL_DestroySurface(rotated);
                    SDL_DestroySurface(expected);
                }
            }
            SDL_DestroySurface(surface);
            SDL_DestroySurface(reference);
        }
    }

    /* Empty surfaces have no pixels either, but they can get a size and then they need pixels */
    for (i = 0; i < SDL_arraysize(empty_sizes); ++i) {
        surface = SDL_CreateSurface(empty_sizes[i].x, empty_sizes[i].y, SDL_PIXELFORMAT_ARGB8888);
        reference = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
        SDLTest_AssertCheck(surface != NULL && reference != NULL, "Create a %dx%d surface", empty_sizes[i].x, empty_sizes[i].y);
        if (surface && reference) {
            rotated = SDL_RotateSurface(surface, 45.0f);
            SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(%dx%d, 45)", empty_sizes[i].x, empty_sizes[i].y);
            if (rotated) {
                SDLTest_AssertCheck(rotated->pixels || rotated->w == 0 || rotated->h == 0, "Expected pixels for a size of %dx%d", rotated->w, rotated->h);
                CHECK_FUNC(SDL_BlitSurface, (rotated, NULL, reference, NULL));
                SDL_DestroySurface(rotated);
            }
        }
        SDL_DestroySurface(surface);
        SDL_DestroySurface(reference);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that rotating a surface adjusts its rotation property
 */
static int SDLCALL surface_testRotateProperty(void *arg)
{
    /* All of these values have an exact representation */
    const struct
    {
        float rotation, angle, expected;
    } values[] = {
        { 90.0f, 30.0f, 60.0f },
        { 22.5f, 10.0f, 12.5f },
        { -0.75f, 90.0f, -90.75f },
        { 0.25f, 0.25f, 0.0f }
    };
    SDL_Surface *surface, *rotated;
    float rotation;
    int i;

    surface = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    if (!surface) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(values); ++i) {
        CHECK_FUNC(SDL_SetFloatProperty, (SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_ROTATION_FLOAT, values[i].rotation));
        rotated = SDL_RotateSurface(surface, values[i].angle);
        SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(%g)", values[i].angle);
        rotation = SDL_GetFloatProperty(SDL_GetSurfaceProperties(rotated), SDL_PROP_SURFACE_ROTATION_FLOAT, -1.0f);
        SDLTest_AssertCheck(rotation == values[i].expected, "Rotate %g by %g degrees, expected: %g, got: %g", values[i].rotation, values[i].angle, values[i].expected, rotation);
        SDL_DestroySurface(rotated);
    }

    /* The property is only set if the original surface has it */
    CHECK_FUNC(SDL_ClearProperty, (SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_ROTATION_FLOAT));
    rotated = SDL_RotateSurface(surface, 90.0f);
    SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(90)");
    SDLTest_AssertCheck(!SDL_HasProperty(SDL_GetSurfaceProperties(rotated), SDL_PROP_SURFACE_ROTATION_FLOAT), "A surface without the property has to stay without it");
    SDL_DestroySurface(rotated);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests rotating by many turns, only the direction counts
 */
static int SDLCALL surface_testRotateManyTurns(void *arg)
{
    /* All of these values have an exact representation */
    const struct
    {
        float angle, direction;
    } tests[] = {
        { 90.0f * 5, 90.0f },
        { -90.0f, 270.0f },
        { 360.0f * 100 + 45.0f, 45.0f },
        { 90.0f * 131073, 90.0f },
        { 90.0f * -131073, 270.0f },
        { 90.0f * 1073741824.0f, 0.0f },
        { 90.0f * 2147483648.0f, 0.0f },
        { 90.0f * -2147483648.0f, 0.0f },
        { 90.0f * 4294967296.0f, 0.0f },
        { 90.0f * -4294967296.0f, 0.0f },
        { 90.0f * 72057594037927936.0f, 0.0f }
    };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_INDEX8 };
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *surface = SDL_CreateSurface(7, 4, formats[i]);
        const int bpp = SDL_BYTESPERPIXEL(formats[i]);

        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[i]));
        if (!surface) {
            return TEST_ABORTED;
        }
        for (y = 0; y < surface->h; ++y) {
            for (x = 0; x < surface->w * bpp; ++x) {
                ((Uint8 *)surface->pixels)[y * surface->pitch + x] = (Uint8)(1 + y * 60 + x * 7);
            }
        }
        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 0));
        }

        for (j = 0; j < SDL_arraysize(tests); ++j) {
            SDL_Surface *rotated = SDL_RotateSurface(surface, tests[j].angle);
            SDL_Surface *expected = SDL_RotateSurface(surface, tests[j].direction);
            int wrong = 0;

            SDLTest_AssertCheck(rotated != NULL && expected != NULL, "SDL_RotateSurface(%g)", tests[j].angle);
            if (rotated && expected) {
                SDLTest_AssertCheck(rotated->w == expected->w && rotated->h == expected->h, "Rotated by %g degrees, expected size: %dx%d, got: %dx%d", tests[j].angle, expected->w, expected->h, rotated->w, rotated->h);
                for (y = 0; y < SDL_min(rotated->h, expected->h); ++y) {
                    for (x = 0; x < SDL_min(rotated->w, expected->w); ++x) {
                        const Uint8 *a = (const Uint8 *)rotated->pixels + y * rotated->pitch + x * bpp;
                        const Uint8 *b = (const Uint8 *)expected->pixels + y * expected->pitch + x * bpp;
                        if (SDL_memcmp(a, b, bpp) != 0) {
                            ++wrong;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Rotated by %g degrees like by %g, expected: 0 wrong pixels, got: %d", tests[j].angle, tests[j].direction, wrong);
            }
            SDL_DestroySurface(rotated);
            SDL_DestroySurface(expected);
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Helper: Blit a surface with 11x11 pixels or more to a gray surface, and return the red value of the pixel at its center or top left corner
 */
static int BlitToGray(SDL_Surface *surface, bool center)
{
    SDL_Surface *gray = SDL_CreateSurface(surface->w, surface->h, SDL_PIXELFORMAT_XRGB8888);
    Uint8 r = 0;

    CHECK_FUNC(SDL_FillSurfaceRect, (gray, NULL, 0x646464));
    CHECK_FUNC(SDL_BlitSurface, (surface, NULL, gray, NULL));
    CHECK_FUNC(SDL_ReadSurfacePixel, (gray, center ? gray->w / 2 : 0, center ? gray->h / 2 : 0, &r, NULL, NULL, NULL));
    SDL_DestroySurface(gray);
    return r;
}

/**
 * Tests that a rotated surface with a multiplying blend mode has the same effect as the surface itself, and none outside of it
 */
static int SDLCALL surface_testRotateMultiply(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888 };
    const SDL_BlendMode modes[] = { SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL };
    const float angles[] = { 0.0f, 45.0f, 90.0f };
    int i, j, k, color, alpha;

    for (i = 0; i < SDL_arraysize(formats) * SDL_arraysize(modes); ++i) {
        const SDL_BlendMode mode = modes[i % SDL_arraysize(modes)];

        for (j = 0; j < 9; ++j) {
            SDL_Surface *surface = SDL_CreateSurface(11, 11, formats[i / SDL_arraysize(modes)]);
            int expected;

            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
            if (!surface) {
                return TEST_ABORTED;
            }
            color = (j / 3) * 127 + (j / 6);
            alpha = (j % 3) * 127 + (j % 3) / 2;
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, SDL_MapSurfaceRGBA(surface, (Uint8)color, (Uint8)color, (Uint8)color, (Uint8)alpha)));
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, mode));
            expected = BlitToGray(surface, true);

            for (k = 0; k < SDL_arraysize(angles); ++k) {
                SDL_Surface *rotated = SDL_RotateSurface(surface, angles[k]);
                int actual;

                SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(%g)", angles[k]);
                if (rotated) {
                    actual = BlitToGray(rotated, true);
                    SDLTest_AssertCheck(SDL_abs(actual - expected) <= 1, "Color %d with alpha %d and blend mode 0x%x, rotated by %g degrees, on gray, expected: %d, got: %d",
                                        color, alpha, (unsigned int)mode, angles[k], expected, actual);
                    if (angles[k] == 45.0f) {
                        actual = BlitToGray(rotated, false);
                        SDLTest_AssertCheck(actual == 0x64, "The corner with blend mode 0x%x on gray, expected: 100, got: %d", (unsigned int)mode, actual);
                    }
                    SDL_DestroySurface(rotated);
                }
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a rotated surface keeps the blend mode and the color and alpha modulation
 */
static int SDLCALL surface_testRotateBlitSettings(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB4444
    };
    const SDL_BlendMode modes[] = {
        SDL_BLENDMODE_BLEND, SDL_BLENDMODE_BLEND_PREMULTIPLIED, SDL_BLENDMODE_ADD, SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL
    };
    const float angles[] = { 0.0f, 45.0f, 90.0f };
    int i, j, k, variant;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            /* Without and with modulation, and with modulation and a colorkey */
            for (variant = 0; variant < 3; ++variant) {
                const Uint8 color_mod = variant ? 0xCC : 0xFF;
                const Uint8 alpha_mod = variant ? 0x99 : 0xFF;
                SDL_Surface *surface = SDL_CreateSurface(11, 11, formats[i]);
                int expected;

                SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", name);
                if (!surface) {
                    return TEST_ABORTED;
                }
                CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, SDL_MapSurfaceRGB(surface, 0x88, 0x88, 0x88)));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, modes[j]));
                CHECK_FUNC(SDL_SetSurfaceColorMod, (surface, color_mod, color_mod, color_mod));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (surface, alpha_mod));
                if (variant == 2) {
                    CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, SDL_MapSurfaceRGB(surface, 0xFF, 0x00, 0xFF)));
                }
                expected = BlitToGray(surface, true);

                for (k = 0; k < SDL_arraysize(angles); ++k) {
                    SDL_Surface *rotated = SDL_RotateSurface(surface, angles[k]);
                    SDL_BlendMode mode = SDL_BLENDMODE_INVALID;
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    int actual;

                    SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(%s, %g), variant %d", name, angles[k], variant);
                    if (!rotated) {
                        continue;
                    }
                    CHECK_FUNC(SDL_GetSurfaceBlendMode, (rotated, &mode));
                    SDLTest_AssertCheck(mode == modes[j], "Blend mode, expected: 0x%x, got: 0x%x", (unsigned int)modes[j], (unsigned int)mode);
                    CHECK_FUNC(SDL_GetSurfaceColorMod, (rotated, &r, &g, &b));
                    CHECK_FUNC(SDL_GetSurfaceAlphaMod, (rotated, &a));
                    SDLTest_AssertCheck(r == color_mod && g == color_mod && b == color_mod && a == alpha_mod, "Modulation, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                                        color_mod, color_mod, color_mod, alpha_mod, r, g, b, a);
                    if (variant != 2 && (formats[i] != SDL_PIXELFORMAT_ARGB8888 || modes[j] != SDL_BLENDMODE_MOD)) {
                        /* White is the background and the colorkey of formats like ARGB8888 with SDL_BLENDMODE_MOD */
                        SDLTest_AssertCheck(!SDL_SurfaceHasColorKey(rotated), "Verify that the rotated surface has no colorkey");
                    }
                    actual = BlitToGray(rotated, true);
                    SDLTest_AssertCheck(SDL_abs(actual - expected) <= 1, "Color on gray, expected: %d, got: %d", expected, actual);
                    /* The background isn't transparent if the format has no alpha, but black or white doesn't change anything with these modes */
                    if (angles[k] == 45.0f && variant != 1 && (SDL_ISPIXELFORMAT_ALPHA(formats[i]) || modes[j] == SDL_BLENDMODE_ADD || modes[j] == SDL_BLENDMODE_MOD || modes[j] == SDL_BLENDMODE_MUL)) {
                        actual = BlitToGray(rotated, false);
                        SDLTest_AssertCheck(actual == 0x64, "Corner on gray, expected: 100, got: %d", actual);
                    }
                    SDL_DestroySurface(rotated);
                }
                SDL_DestroySurface(surface);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Returns the value of a pixel with 1 to 4 bytes
 */
static Uint32 GetPixelValue(SDL_Surface *surface, int x, int y)
{
    const int bpp = SDL_BYTESPERPIXEL(surface->format);
    const Uint8 *pixel = (const Uint8 *)surface->pixels + y * surface->pitch + x * bpp;
    Uint32 value = 0;

    SDL_memcpy((Uint8 *)&value + ((SDL_BYTEORDER == SDL_BIG_ENDIAN) ? 4 - bpp : 0), pixel, bpp);
    return value;
}

/**
 * Tests that a colorkey still works after a rotation, and that the background has its color
 */
static int SDLCALL surface_testRotateColorkey(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_BGRX8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_XRGB4444, SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_RGBA5551, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_RGB332,
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_INDEX8 /* These two have always worked */
    };
    const float angles[] = { 0.0f, 90.0f, 180.0f, 270.0f, 45.0f, -30.0f };
    const SDL_Color colors[] = { { 0xff, 0x00, 0xff, 0xff }, { 0x00, 0xff, 0x00, 0xff } };
    const SDL_Rect hole = { 4, 2, 8, 6 }; /* This is in the center */
    const Uint32 background = 0xffff00;
    SDL_Surface *surface, *rotated, *dst;
    SDL_Palette *palette;
    Uint32 key, color, rotated_key;
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        surface = SDL_CreateSurface(16, 10, formats[i]);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", name);
        if (!surface) {
            continue;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            palette = SDL_CreateSurfacePalette(surface);
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
        }
        key = SDL_MapSurfaceRGB(surface, colors[0].r, colors[0].g, colors[0].b);
        color = SDL_MapSurfaceRGB(surface, colors[1].r, colors[1].g, colors[1].b);
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, color));
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, &hole, key));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));
        CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, SDL_BLENDMODE_NONE));
        /* Blits between different colorspaces don't support a colorkey, and 10-bit formats have another one by default */
        CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, SDL_COLORSPACE_SRGB));

        for (j = 0; j < SDL_arraysize(angles); ++j) {
            const bool right_angle = (SDL_fmodf(angles[j], 90.0f) == 0.0f);
            /* 32-bit formats with alpha are smoothed, all others have just the two original colors */
            const bool smooth = (formats[i] == SDL_PIXELFORMAT_ARGB8888 && !right_angle);
            int num_key = 0, num_color = 0, wrong = 0;

            rotated = SDL_RotateSurface(surface, angles[j]);
            SDLTest_AssertCheck(rotated != NULL, "SDL_RotateSurface(%s, %g)", name, angles[j]);
            if (!rotated) {
                continue;
            }
            rotated_key = 0;
            CHECK_FUNC(SDL_GetSurfaceColorKey, (rotated, &rotated_key));
            SDLTest_AssertCheck(rotated->format == formats[i] && rotated_key == key, "Format and colorkey, expected: %s 0x%" SDL_PRIx32 ", got: %s 0x%" SDL_PRIx32,
                                name, key, SDL_GetPixelFormatName(rotated->format), rotated_key);
            SDLTest_AssertCheck(SDL_GetSurfacePalette(rotated) == SDL_GetSurfacePalette(surface), "The palette has to stay the same");

            for (y = 0; y < rotated->h; ++y) {
                for (x = 0; x < rotated->w; ++x) {
                    const Uint32 value = GetPixelValue(rotated, x, y);
                    if (value == key) {
                        ++num_key;
                    } else if (value == color) {
                        ++num_color;
                    }
                }
            }
            if (right_angle) {
                SDLTest_AssertCheck(num_key == hole.w * hole.h && num_color == 16 * 10 - hole.w * hole.h,
                                    "Pixels with the colorkey and the other color, expected: %d and %d, got: %d and %d",
                                    hole.w * hole.h, 16 * 10 - hole.w * hole.h, num_key, num_color);
            } else {
                SDLTest_AssertCheck(GetPixelValue(rotated, 0, 0) == key && GetPixelValue(rotated, rotated->w - 1, rotated->h - 1) == key,
                                    "Background, expected: 0x%" SDL_PRIx32 ", got: 0x%" SDL_PRIx32 " and 0x%" SDL_PRIx32, key,
                                    GetPixelValue(rotated, 0, 0), GetPixelValue(rotated, rotated->w - 1, rotated->h - 1));
                SDLTest_AssertCheck(GetPixelValue(rotated, rotated->w / 2, rotated->h / 2) == key, "Center, expected: 0x%" SDL_PRIx32 ", got: 0x%" SDL_PRIx32,
                                    key, GetPixelValue(rotated, rotated->w / 2, rotated->h / 2));
                SDLTest_AssertCheck(num_color > 0, "Pixels with the other color, expected: > 0, got: %d", num_color);
                if (!smooth) {
                    SDLTest_AssertCheck(num_key + num_color == rotated->w * rotated->h, "Pixels with one of the two colors, expected: %d, got: %d",
                                        rotated->w * rotated->h, num_key + num_color);
                }
            }

            /* Nothing is drawn where the colorkey is */
            dst = SDL_CreateSurface(rotated->w, rotated->h, SDL_PIXELFORMAT_XRGB8888);
            SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
            if (dst) {
                CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, background));
                CHECK_FUNC(SDL_BlitSurface, (rotated, NULL, dst, NULL));
                for (y = 0; y < dst->h; ++y) {
                    for (x = 0; x < dst->w; ++x) {
                        if ((GetPixelValue(rotated, x, y) == key) != ((GetPixelValue(dst, x, y) & 0xffffff) == background)) {
                            ++wrong;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Blit %s rotated by %g degrees, wrong pixels, expected: 0, got: %d", name, angles[j], wrong);
                SDL_DestroySurface(dst);
            }
            SDL_DestroySurface(rotated);
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that a duplicate has the same pixels and settings as the original surface
 */
static int SDLCALL surface_testDuplicateIdentical(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_RGB332,
        SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_RGBA64_FLOAT
    };
    const struct
    {
        SDL_BlendMode blend_mode;
        bool colorkey;
        bool rle;
        Uint8 r, g, b, a;
    } settings[] = {
        { SDL_BLENDMODE_NONE, false, false, 0xff, 0xff, 0xff, 0xff },
        { SDL_BLENDMODE_BLEND, false, false, 0x12, 0x34, 0x56, 0x78 },
        { SDL_BLENDMODE_MOD, true, false, 0xff, 0x80, 0xff, 0xff },
        { SDL_BLENDMODE_NONE, true, true, 0xff, 0xff, 0xff, 0x80 },
        { SDL_BLENDMODE_ADD_PREMULTIPLIED, false, true, 0xff, 0xff, 0xff, 0xff }
    };
    const SDL_Rect clip = { 2, 1, 5, 2 };
    /* Without a palette, with a normal one, and with a palette that has only white */
    enum { NO_PALETTE, DITHER_PALETTE, WHITE_PALETTE, NUM_PALETTES };
    SDL_Surface *surface, *copy, *image;
    SDL_Surface **images;
    SDL_Palette *palette;
    int i, j, k, pixels, x, y, count;

    image = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888);
    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        const int bits = SDL_BYTESPERPIXEL(formats[i]) ? (SDL_BYTESPERPIXEL(formats[i]) * 8) : SDL_BITSPERPIXEL(formats[i]);

        for (k = 0; k < (SDL_ISPIXELFORMAT_INDEXED(formats[i]) ? NUM_PALETTES : 1); ++k) {
            for (j = 0; j < SDL_arraysize(settings); ++j) {
                for (pixels = 0; pixels < 2; ++pixels) {
                    const Uint32 key = 1;
                    SDL_BlendMode blend_mode = SDL_BLENDMODE_INVALID;
                    SDL_Rect rect = { 0, 0, 0, 0 };
                    Uint32 copy_key = 0;
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    int wrong = 0;

                    surface = pixels ? SDL_CreateSurface(9, 4, formats[i]) : SDL_CreateSurfaceFrom(9, 4, formats[i], NULL, 0);
                    if (!surface) {
                        SDLTest_AssertCheck(surface != NULL, "Create a %s surface", name);
                        continue;
                    }
                    if (k != NO_PALETTE) {
                        palette = SDL_CreateSurfacePalette(surface);
                        if (k == DITHER_PALETTE) {
                            for (x = 0; x < palette->ncolors; ++x) {
                                palette->colors[x].r = palette->colors[x].b = (Uint8)(x * 5);
                                palette->colors[x].g = (Uint8)(0xff - x);
                            }
                        }
                    }
                    if (pixels) {
                        for (x = 0; x < surface->h * surface->pitch; ++x) {
                            ((Uint8 *)surface->pixels)[x] = (Uint8)(x * 37 + 11);
                        }
                    }
                    SDL_SetSurfaceBlendMode(surface, settings[j].blend_mode);
                    SDL_SetSurfaceColorMod(surface, settings[j].r, settings[j].g, settings[j].b);
                    SDL_SetSurfaceAlphaMod(surface, settings[j].a);
                    SDL_SetSurfaceClipRect(surface, &clip);
                    SDL_SetSurfaceRLE(surface, settings[j].rle);
                    SDL_SetSurfaceColorKey(surface, settings[j].colorkey, key);
                    SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB_LINEAR);
                    SDL_SetNumberProperty(SDL_GetSurfaceProperties(surface), "SDL.test.number", 42);
                    SDL_AddSurfaceAlternateImage(surface, image);

                    copy = SDL_DuplicateSurface(surface);
                    if (!copy) {
                        SDLTest_AssertCheck(copy != NULL, "SDL_DuplicateSurface(%s), palette %d, settings %d: %s", name, k, j, SDL_GetError());
                        SDL_DestroySurface(surface);
                        continue;
                    }

                    if (copy->w != surface->w || copy->h != surface->h || copy->format != surface->format || SDL_GetSurfaceColorspace(copy) != SDL_COLORSPACE_SRGB_LINEAR) {
                        SDLTest_AssertCheck(false, "%s: the duplicate has another size, format or colorspace", name);
                    }
                    if (SDL_GetSurfacePalette(copy) != SDL_GetSurfacePalette(surface)) {
                        SDLTest_AssertCheck(false, "%s, palette %d: the duplicate has another palette", name, k);
                    }
                    SDL_GetSurfaceBlendMode(copy, &blend_mode);
                    if (blend_mode != settings[j].blend_mode) {
                        SDLTest_AssertCheck(false, "%s: blend mode, expected: 0x%" SDL_PRIx32 ", got: 0x%" SDL_PRIx32, name, settings[j].blend_mode, blend_mode);
                    }
                    SDL_GetSurfaceColorMod(copy, &r, &g, &b);
                    SDL_GetSurfaceAlphaMod(copy, &a);
                    if (r != settings[j].r || g != settings[j].g || b != settings[j].b || a != settings[j].a) {
                        SDLTest_AssertCheck(false, "%s: color and alpha mod, expected: %d,%d,%d,%d, got: %d,%d,%d,%d", name,
                                            settings[j].r, settings[j].g, settings[j].b, settings[j].a, r, g, b, a);
                    }
                    if (SDL_SurfaceHasColorKey(copy) != settings[j].colorkey || (settings[j].colorkey && (!SDL_GetSurfaceColorKey(copy, &copy_key) || copy_key != key))) {
                        SDLTest_AssertCheck(false, "%s: colorkey, expected: %d 0x%" SDL_PRIx32 ", got: %d 0x%" SDL_PRIx32, name, settings[j].colorkey, key, SDL_SurfaceHasColorKey(copy), copy_key);
                    }
                    if (SDL_SurfaceHasRLE(copy) != settings[j].rle) {
                        SDLTest_AssertCheck(false, "%s: RLE, expected: %d, got: %d", name, settings[j].rle, SDL_SurfaceHasRLE(copy));
                    }
                    SDL_GetSurfaceClipRect(copy, &rect);
                    if (!SDL_RectsEqual(&rect, &clip)) {
                        SDLTest_AssertCheck(false, "%s: clip rectangle, expected: %d,%d %dx%d, got: %d,%d %dx%d", name, clip.x, clip.y, clip.w, clip.h, rect.x, rect.y, rect.w, rect.h);
                    }
                    if (SDL_GetNumberProperty(SDL_GetSurfaceProperties(copy), "SDL.test.number", 0) != 42) {
                        SDLTest_AssertCheck(false, "%s: the duplicate doesn't have the property", name);
                    }
                    images = SDL_GetSurfaceImages(copy, &count);
                    if (!images || count != 2 || images[1] != image) {
                        SDLTest_AssertCheck(false, "%s: images, expected: 2, got: %d", name, count);
                    }
                    SDL_free(images);

                    if (!pixels) {
                        if (copy->pixels) {
                            SDLTest_AssertCheck(false, "%s: the duplicate of a surface without pixels has pixels", name);
                        }
                    } else if (!copy->pixels || copy->pixels == surface->pixels) {
                        SDLTest_AssertCheck(false, "%s: the duplicate doesn't have its own pixels", name);
                    } else {
                        for (y = 0; y < surface->h; ++y) {
                            const Uint8 *expected = (const Uint8 *)surface->pixels + y * surface->pitch;
                            const Uint8 *got = (const Uint8 *)copy->pixels + y * copy->pitch;
                            if (bits < 8) {
                                for (x = 0; x < surface->w; ++x) {
                                    if (GetIndexedPixel(expected, formats[i], x) != GetIndexedPixel(got, formats[i], x)) {
                                        ++wrong;
                                    }
                                }
                            } else if (SDL_memcmp(expected, got, surface->w * bits / 8) != 0) {
                                ++wrong;
                            }
                        }
                        if (wrong) {
                            SDLTest_AssertCheck(false, "%s, palette %d, settings %d: %d rows or pixels are different", name, k, j, wrong);
                        }
                    }
                    SDL_DestroySurface(copy);
                    SDL_DestroySurface(surface);
                }
            }
        }
        SDLTest_AssertPass("Checked duplicates of %s surfaces", name);
    }
    SDL_DestroySurface(image);

    return TEST_COMPLETED;
}

/**
 * Tests that reading a pixel gives the color that was written, also if the surface has another colorspace
 */
static int SDLCALL surface_testPixelColorspace(void *arg)
{
    const struct
    {
        SDL_PixelFormat format;
        SDL_Colorspace colorspace;
    } surfaces[] = {
        { SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_UNKNOWN }, /* The default for this format is HDR10 */
        { SDL_PIXELFORMAT_ABGR2101010, SDL_COLORSPACE_UNKNOWN },
        { SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_XRGB8888, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_ABGR8888, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_RGBA64, SDL_COLORSPACE_SRGB },
        { SDL_PIXELFORMAT_RGBA64, SDL_COLORSPACE_HDR10 },
        { SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_HDR10 }
    };
    const SDL_Color colors[] = {
        { 0xff, 0xff, 0xff, 0xff }, { 0xff, 0x00, 0x00, 0xff }, { 0x80, 0x80, 0x80, 0xff }, { 0x20, 0xc0, 0x60, 0xff }, { 0x00, 0x00, 0x00, 0xff }
    };
    /* 10-bit HDR10 has a much larger range, and a step of one component changes the dark components of an sRGB color more */
    const int tolerance = 4;
    SDL_Surface *surface;
    int i, j, use_float;

    for (i = 0; i < SDL_arraysize(surfaces); ++i) {
        surface = SDL_CreateSurface(2, 1, surfaces[i].format);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(surfaces[i].format));
        if (!surface) {
            continue;
        }
        if (surfaces[i].colorspace != SDL_COLORSPACE_UNKNOWN) {
            CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, surfaces[i].colorspace));
        }

        for (j = 0; j < SDL_arraysize(colors); ++j) {
            const SDL_Color *color = &colors[j];

            for (use_float = 0; use_float < 2; ++use_float) {
                Uint8 r = 0, g = 0, b = 0, a = 0;
                float fr = 0.0f, fg = 0.0f, fb = 0.0f, fa = 0.0f;
                const float limit = tolerance / 255.0f;

                if (use_float && surfaces[i].format == SDL_PIXELFORMAT_RGBA128_FLOAT) {
                    /* The pixels of this format are read and written without any conversion */
                    continue;
                }
                if (use_float) {
                    CHECK_FUNC(SDL_WriteSurfacePixelFloat, (surface, 1, 0, color->r / 255.0f, color->g / 255.0f, color->b / 255.0f, color->a / 255.0f));
                } else {
                    CHECK_FUNC(SDL_WriteSurfacePixel, (surface, 1, 0, color->r, color->g, color->b, color->a));
                }
                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 1, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(SDL_abs(r - color->r) <= tolerance && SDL_abs(g - color->g) <= tolerance && SDL_abs(b - color->b) <= tolerance && a == color->a,
                                    "%s in colorspace 0x%x, written as %s, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                                    SDL_GetPixelFormatName(surfaces[i].format), (unsigned int)SDL_GetSurfaceColorspace(surface), use_float ? "float" : "Uint8",
                                    color->r, color->g, color->b, color->a, r, g, b, a);
                if (surfaces[i].format != SDL_PIXELFORMAT_RGBA128_FLOAT) {
                    CHECK_FUNC(SDL_ReadSurfacePixelFloat, (surface, 1, 0, &fr, &fg, &fb, &fa));
                    SDLTest_AssertCheck(SDL_fabsf(fr - color->r / 255.0f) <= limit && SDL_fabsf(fg - color->g / 255.0f) <= limit && SDL_fabsf(fb - color->b / 255.0f) <= limit && fa == 1.0f,
                                        "Read as float, expected: %g,%g,%g,1, got: %g,%g,%g,%g", color->r / 255.0f, color->g / 255.0f, color->b / 255.0f, fr, fg, fb, fa);
                }
            }
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that reading a pixel of an indexed surface gives the color of the palette, also if the surface has another colorspace
 */
static int SDLCALL surface_testPixelColorspaceIndexed(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX2MSB,
        SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_Colorspace colorspaces[] = { SDL_COLORSPACE_SRGB, SDL_COLORSPACE_SRGB_LINEAR, SDL_COLORSPACE_HDR10 };
    const SDL_Color colors[2] = { { 0x20, 0xc0, 0x60, 0xff }, { 0xc8, 0x10, 0x80, 0x80 } };
    const int w = 9;
    int i, j, x;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        SDL_Surface *surface = SDL_CreateSurface(w, 1, formats[i]);
        SDL_Palette *palette = surface ? SDL_CreateSurfacePalette(surface) : NULL;

        SDLTest_AssertCheck(palette != NULL, "Create a %s surface with a palette", name);
        if (!palette) {
            SDL_DestroySurface(surface);
            continue;
        }
        CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));

        for (j = 0; j < SDL_arraysize(colorspaces); ++j) {
            const unsigned int colorspace = (unsigned int)colorspaces[j];

            CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, colorspaces[j]));
            for (x = 0; x < w; ++x) {
                const SDL_Color *color = &colors[(x / 2 + j) % 2];
                CHECK_FUNC(SDL_WriteSurfacePixel, (surface, x, 0, color->r, color->g, color->b, color->a));
            }
            for (x = 0; x < w; ++x) {
                const SDL_Color *color = &colors[(x / 2 + j) % 2];
                Uint8 r = 0, g = 0, b = 0, a = 0;
                float fr = 0.0f, fg = 0.0f, fb = 0.0f, fa = 0.0f;

                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, 0, &r, &g, &b, &a));
                SDLTest_AssertCheck(r == color->r && g == color->g && b == color->b && a == color->a,
                                    "%s in colorspace 0x%x, pixel %d, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                                    name, colorspace, x, color->r, color->g, color->b, color->a, r, g, b, a);
                CHECK_FUNC(SDL_ReadSurfacePixelFloat, (surface, x, 0, &fr, &fg, &fb, &fa));
                SDLTest_AssertCheck(SDL_fabsf(fr - color->r / 255.0f) < 0.001f && SDL_fabsf(fg - color->g / 255.0f) < 0.001f &&
                                    SDL_fabsf(fb - color->b / 255.0f) < 0.001f && SDL_fabsf(fa - color->a / 255.0f) < 0.001f,
                                    "Read as float, expected: %g,%g,%g,%g, got: %g,%g,%g,%g",
                                    color->r / 255.0f, color->g / 255.0f, color->b / 255.0f, color->a / 255.0f, fr, fg, fb, fa);
            }
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that blits to a surface with a palette use the colorspace of the surface
 */
static int SDLCALL surface_testBlitToIndexedColorspace(void *arg)
{
    const struct
    {
        const char *name;
        SDL_Colorspace colorspace;
    } colorspaces[] = {
        { "sRGB", SDL_COLORSPACE_SRGB }, { "linear sRGB", SDL_COLORSPACE_SRGB_LINEAR }, { "HDR10", SDL_COLORSPACE_HDR10 }
    };
    SDL_Color colors[256];
    int i, x, blend;

    for (i = 0; i < SDL_arraysize(colorspaces); ++i) {
        const char *name = colorspaces[i].name;

        /* With all shades of gray in the palette, an index is the same value as a component of a 32-bit surface */
        for (blend = 0; blend < 2; ++blend) {
            SDL_Surface *src = SDL_CreateSurface(256, 1, SDL_PIXELFORMAT_ARGB8888);
            SDL_Surface *dst = SDL_CreateSurface(256, 1, SDL_PIXELFORMAT_INDEX8);
            SDL_Surface *reference = SDL_CreateSurface(256, 1, SDL_PIXELFORMAT_XRGB8888);
            int wrong = 0, first = -1;

            SDLTest_AssertCheck(src && dst && reference, "Create surfaces");
            for (x = 0; x < 256; ++x) {
                colors[x].r = colors[x].g = colors[x].b = (Uint8)x;
                colors[x].a = 255;
                ((Uint32 *)src->pixels)[x] = ((blend ? 0x60u : 0xffu) << 24) | (x * 0x010101u);
                ((Uint32 *)reference->pixels)[x] = (255 - x) * 0x010101u;
                ((Uint8 *)dst->pixels)[x] = (Uint8)(255 - x);
            }
            CHECK_FUNC(SDL_SetPaletteColors, (SDL_CreateSurfacePalette(dst), colors, 0, 256));
            CHECK_FUNC(SDL_SetSurfaceColorspace, (dst, colorspaces[i].colorspace));
            CHECK_FUNC(SDL_SetSurfaceColorspace, (reference, colorspaces[i].colorspace));
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, dst, NULL));
            CHECK_FUNC(SDL_BlitSurface, (src, NULL, reference, NULL));
            for (x = 0; x < 256; ++x) {
                const int expected = ((Uint32 *)reference->pixels)[x] & 0xff;
                if (SDL_abs(((Uint8 *)dst->pixels)[x] - expected) > 1) {
                    ++wrong;
                    first = (first < 0) ? x : first;
                }
            }
            x = SDL_max(first, 0);
            SDLTest_AssertCheck(wrong == 0, "%s gray values in %s, expected: 0 wrong pixels, got: %d, pixel %d is %d instead of %d", blend ? "Blended" : "Copied", name,
                                wrong, x, ((Uint8 *)dst->pixels)[x], (int)(((Uint32 *)reference->pixels)[x] & 0xff));
            if (colorspaces[i].colorspace == SDL_COLORSPACE_SRGB_LINEAR && !blend) {
                /* 255 * ((188 / 255 + 0.055) / 1.055) ^ 2.4 */
                const int gray = ((Uint8 *)dst->pixels)[188];
                SDLTest_AssertCheck(gray == 128, "Gray value 188 in %s, expected: 128, got: %d", name, gray);
            }
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
            SDL_DestroySurface(reference);
        }

        /* Colors of the palette don't change if they are converted to sRGB and back. In HDR10 many of them don't fit into sRGB. */
        if (colorspaces[i].colorspace != SDL_COLORSPACE_HDR10) {
            SDL_Surface *src = SDL_CreateSurface(125, 1, SDL_PIXELFORMAT_INDEX8);
            SDL_Surface *converted, *indexed;
            SDL_Palette *palette = SDL_CreateSurfacePalette(src);
            int wrong = 0;

            for (x = 0; x < 125; ++x) {
                colors[x].r = (Uint8)((x % 5) * 60);
                colors[x].g = (Uint8)((x / 5 % 5) * 60);
                colors[x].b = (Uint8)((x / 25) * 60);
                colors[x].a = 255;
                ((Uint8 *)src->pixels)[x] = (Uint8)x;
            }
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, 125));
            CHECK_FUNC(SDL_SetSurfaceColorspace, (src, colorspaces[i].colorspace));
            converted = SDL_ConvertSurfaceAndColorspace(src, SDL_PIXELFORMAT_XRGB8888, NULL, SDL_COLORSPACE_SRGB, 0);
            SDLTest_AssertCheck(converted != NULL, "SDL_ConvertSurfaceAndColorspace(SDL_PIXELFORMAT_XRGB8888)");
            indexed = SDL_ConvertSurfaceAndColorspace(converted, SDL_PIXELFORMAT_INDEX8, palette, colorspaces[i].colorspace, 0);
            SDLTest_AssertCheck(indexed != NULL, "SDL_ConvertSurfaceAndColorspace(SDL_PIXELFORMAT_INDEX8)");
            for (x = 0; indexed && x < 125; ++x) {
                wrong += (((Uint8 *)indexed->pixels)[x] != x);
            }
            SDLTest_AssertCheck(wrong == 0, "Colors converted from %s to sRGB and back, expected: 0 wrong pixels, got: %d", name, wrong);
            SDL_DestroySurface(src);
            SDL_DestroySurface(converted);
            SDL_DestroySurface(indexed);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests functions that access the pixels of a surface after it has been RLE encoded by a blit
 */
static int SDLCALL surface_testRLEPixelAccess(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_ARGB8888
    };
    const SDL_Color first = { 0xff, 0x00, 0x00, 0xff }, second = { 0x00, 0x00, 0xff, 0xff }, background = { 0x00, 0xff, 0x00, 0xff };
    enum { READ, READ_FLOAT, WRITE, WRITE_FLOAT, NUM_FUNCTIONS };
    const char *functions[] = { "SDL_ReadSurfacePixel", "SDL_ReadSurfacePixelFloat", "SDL_WriteSurfacePixel", "SDL_WriteSurfacePixelFloat" };
    Uint32 pixels[4 * 2];
    SDL_Surface *surface, *dst;
    int i, j, preallocated;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        for (preallocated = 0; preallocated < 2; ++preallocated) {
            for (j = 0; j < NUM_FUNCTIONS; ++j) {
                const SDL_Color *expected = (j == WRITE || j == WRITE_FLOAT) ? &second : &first;
                Uint8 r = 0, g = 0, b = 0;
                float fr = 0.0f, fg = 0.0f, fb = 0.0f;

                surface = preallocated ? SDL_CreateSurfaceFrom(4, 2, formats[i], pixels, 4 * SDL_BYTESPERPIXEL(formats[i])) : SDL_CreateSurface(4, 2, formats[i]);
                dst = SDL_CreateSurface(4, 2, formats[i]);
                SDLTest_AssertCheck(surface != NULL && dst != NULL, "Create %s surfaces", name);
                if (!surface || !dst) {
                    SDL_DestroySurface(surface);
                    SDL_DestroySurface(dst);
                    continue;
                }
                CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, SDL_MapSurfaceRGB(surface, first.r, first.g, first.b)));
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, SDL_BLENDMODE_NONE));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, SDL_MapSurfaceRGB(surface, 0xff, 0xff, 0x00)));
                CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
                CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
                if (!SDL_MUSTLOCK(surface)) {
                    SDLTest_Log("This %s surface isn't RLE encoded", name);
                }

                switch (j) {
                case READ:
                    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 1, 1, &r, &g, &b, NULL));
                    break;
                case READ_FLOAT:
                    CHECK_FUNC(SDL_ReadSurfacePixelFloat, (surface, 1, 1, &fr, &fg, &fb, NULL));
                    r = (Uint8)SDL_lroundf(SDL_clamp(fr, 0.0f, 1.0f) * 255.0f);
                    g = (Uint8)SDL_lroundf(SDL_clamp(fg, 0.0f, 1.0f) * 255.0f);
                    b = (Uint8)SDL_lroundf(SDL_clamp(fb, 0.0f, 1.0f) * 255.0f);
                    break;
                case WRITE:
                    CHECK_FUNC(SDL_WriteSurfacePixel, (surface, 1, 1, second.r, second.g, second.b, second.a));
                    break;
                case WRITE_FLOAT:
                default:
                    CHECK_FUNC(SDL_WriteSurfacePixelFloat, (surface, 1, 1, second.r / 255.0f, second.g / 255.0f, second.b / 255.0f, second.a / 255.0f));
                    break;
                }

                if (j == READ || j == READ_FLOAT) {
                    if (formats[i] == SDL_PIXELFORMAT_XRGB2101010) {
                        /* The value was set in HDR10, so just check that it isn't black */
                        SDLTest_AssertCheck(r > 0x80, "%s() with %s, expected a red pixel, got: %d,%d,%d", functions[j], name, r, g, b);
                    } else {
                        SDLTest_AssertCheck(r == expected->r && g == expected->g && b == expected->b, "%s() with %s and %s pixels, expected: %d,%d,%d, got: %d,%d,%d",
                                            functions[j], name, preallocated ? "preallocated" : "own", expected->r, expected->g, expected->b, r, g, b);
                    }
                } else {
                    /* The next blit has to use the changed pixel */
                    CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background.r, background.g, background.b)));
                    CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
                    CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, NULL));
                    SDLTest_AssertCheck(SDL_abs(r - expected->r) <= 4 && SDL_abs(g - expected->g) <= 4 && SDL_abs(b - expected->b) <= 4,
                                        "Blit after %s() with %s and %s pixels, expected: %d,%d,%d, got: %d,%d,%d",
                                        functions[j], name, preallocated ? "preallocated" : "own", expected->r, expected->g, expected->b, r, g, b);
                }
                SDL_DestroySurface(surface);
                SDL_DestroySurface(dst);
            }
        }
    }

    /* Premultiply the alpha of an RLE encoded surface */
    for (preallocated = 0; preallocated < 2; ++preallocated) {
        surface = preallocated ? SDL_CreateSurfaceFrom(4, 2, SDL_PIXELFORMAT_ARGB8888, pixels, 4 * 4) : SDL_CreateSurface(4, 2, SDL_PIXELFORMAT_ARGB8888);
        dst = SDL_CreateSurface(4, 2, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(surface != NULL && dst != NULL, "SDL_CreateSurface()");
        if (surface && dst) {
            Uint8 r = 0, g = 0, b = 0, a = 0;

            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 0x80C86432));
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, SDL_BLENDMODE_BLEND));
            CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
            if (!SDL_MUSTLOCK(surface)) {
                SDLTest_Log("This surface isn't RLE encoded");
            }
            CHECK_FUNC(SDL_PremultiplySurfaceAlpha, (surface, false));
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, 0));
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, dst, NULL));
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, NULL));
            /* The blit multiplies by the alpha again */
            SDLTest_AssertCheck(SDL_abs(r - 50) <= 2 && SDL_abs(g - 25) <= 2 && SDL_abs(b - 13) <= 2, "Blit after SDL_PremultiplySurfaceAlpha() with %s pixels, expected: 50,25,13, got: %d,%d,%d",
                                preallocated ? "preallocated" : "own", r, g, b);
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 1, 1, &r, &g, &b, &a));
            SDLTest_AssertCheck(SDL_abs(r - 100) <= 1 && SDL_abs(g - 50) <= 1 && SDL_abs(b - 25) <= 1 && a == 0x80, "Premultiplied pixel, expected: 100,50,25,128, got: %d,%d,%d,%d", r, g, b, a);
        }
        SDL_DestroySurface(surface);
        SDL_DestroySurface(dst);
    }

    /* A surface that is locked by the application but has no pixels isn't valid for these functions */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        surface = SDL_CreateSurfaceFrom(4, 2, formats[i], NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom() without pixels");
        if (surface) {
            CHECK_FUNC(SDL_LockSurface, (surface));
            SDLTest_AssertCheck(!SDL_ReadSurfacePixel(surface, 1, 1, NULL, NULL, NULL, NULL), "SDL_ReadSurfacePixel() has to fail without pixels");
            SDLTest_AssertCheck(!SDL_ReadSurfacePixelFloat(surface, 1, 1, NULL, NULL, NULL, NULL), "SDL_ReadSurfacePixelFloat() has to fail without pixels");
            SDLTest_AssertCheck(!SDL_WriteSurfacePixel(surface, 1, 1, 1, 2, 3, 4), "SDL_WriteSurfacePixel() has to fail without pixels");
            SDLTest_AssertCheck(!SDL_WriteSurfacePixelFloat(surface, 1, 1, 0.1f, 0.2f, 0.3f, 0.4f), "SDL_WriteSurfacePixelFloat() has to fail without pixels");
            SDLTest_AssertCheck(!SDL_PremultiplySurfaceAlpha(surface, false), "SDL_PremultiplySurfaceAlpha() has to fail without pixels");
            SDL_UnlockSurface(surface);
            SDLTest_AssertCheck(!SDL_MUSTLOCK(surface), "The surface has to be unlocked now");
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Helper that checks a surface which was made from a 6x4 surface without pixels
 */
static void CheckSurfaceWithoutPixels(SDL_Surface *surface, int w, int h, SDL_PixelFormat format, const char *description)
{
    SDLTest_AssertCheck(surface != NULL, "%s, expected: a surface, got: %s", description, surface ? "a surface" : SDL_GetError());
    if (surface) {
        SDLTest_AssertCheck(surface->w == w && surface->h == h && surface->format == format && !surface->pixels,
                            "%s, expected: %dx%d %s without pixels, got: %dx%d %s %s pixels", description, w, h, SDL_GetPixelFormatName(format),
                            surface->w, surface->h, SDL_GetPixelFormatName(surface->format), surface->pixels ? "with" : "without");
        SDL_DestroySurface(surface);
    }
}

/**
 * Tests that a surface without pixels can be used in the same way while it's locked
 */
static int SDLCALL surface_testLockedNULLPixels(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_PixelFormat dst_formats[] = { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ABGR8888 };
    SDL_Surface *surface, *other, *converted;
    int i, j, lock;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        surface = SDL_CreateSurfaceFrom(6, 4, formats[i], NULL, 0);
        other = SDL_CreateSurface(6, 4, formats[i]);
        SDLTest_AssertCheck(surface != NULL && other != NULL, "Create %s surfaces", SDL_GetPixelFormatName(formats[i]));
        if (!surface || !other) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
            DitherPalette(palette);
            CHECK_FUNC(SDL_SetSurfacePalette, (other, palette));
        }

        for (lock = 0; lock < 2; ++lock) {
            if (lock) {
                CHECK_FUNC(SDL_LockSurface, (surface));
            }
            for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
                CheckSurfaceWithoutPixels(SDL_ConvertSurface(surface, dst_formats[j]), 6, 4, dst_formats[j], lock ? "Convert, locked" : "Convert");
            }
            for (j = 0; j < SDL_arraysize(modes); ++j) {
                CheckSurfaceWithoutPixels(SDL_ScaleSurface(surface, 9, 3, modes[j]), 9, 3, formats[i], lock ? "Scale, locked" : "Scale");
                SDLTest_AssertCheck(!SDL_StretchSurface(surface, NULL, other, NULL, modes[j]), "SDL_StretchSurface() has to fail without source pixels");
                SDLTest_AssertCheck(!SDL_StretchSurface(other, NULL, surface, NULL, modes[j]), "SDL_StretchSurface() has to fail without destination pixels");
            }
            CheckSurfaceWithoutPixels(SDL_RotateSurface(surface, 90.0f), 4, 6, formats[i], lock ? "Rotate, locked" : "Rotate");
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 1));
            CHECK_FUNC(SDL_ClearSurface, (surface, 0.125f, 0.25f, 0.75f, 1.0f));
            SDLTest_AssertCheck(!surface->pixels && SDL_MUSTLOCK(surface) == (lock != 0), "Clear preserves the lock and absent pixels");
            SDLTest_AssertCheck(!SDL_SavePNG_IO(surface, SDL_IOFromDynamicMem(), true), "SDL_SavePNG_IO() has to fail without pixels");
            if (lock) {
                SDL_UnlockSurface(surface);
            }
        }
        SDL_DestroySurface(surface);
        SDL_DestroySurface(other);
    }

    /* The pixels of an RLE encoded surface aren't available, but they exist */
    for (i = 0; i < 5; ++i) {
        surface = SDL_CreateSurface(6, 6, SDL_PIXELFORMAT_XRGB8888);
        other = SDL_CreateSurface(6, 6, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(surface != NULL && other != NULL, "Create XRGB8888 surfaces");
        if (!surface || !other) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 0x204060));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 0xFF00FF));
        CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
        CHECK_FUNC(SDL_BlitSurface, (surface, NULL, other, NULL));
        if (surface->pixels) {
            SDLTest_Log("This surface isn't RLE encoded");
        }

        converted = NULL;
        switch (i) {
        case 0:
            converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24);
            break;
        case 1:
            converted = SDL_ScaleSurface(surface, 12, 12, SDL_SCALEMODE_LINEAR);
            break;
        case 2:
            converted = SDL_RotateSurface(surface, 90.0f);
            break;
        case 3:
            CHECK_FUNC(SDL_ClearSurface, (surface, 1.0f, 0.0f, 0.5f, 1.0f));
            CHECK_FUNC(SDL_BlitSurface, (surface, NULL, other, NULL));
            converted = other;
            other = NULL;
            break;
        default:
            converted = SDL_CreateSurface(12, 12, SDL_PIXELFORMAT_XRGB8888);
            CHECK_FUNC(SDL_StretchSurface, (surface, NULL, converted, NULL, SDL_SCALEMODE_NEAREST));
            break;
        }
        SDLTest_AssertCheck(converted != NULL, "Function %d with an RLE encoded surface, expected: a surface, got: %s", i, converted ? "a surface" : SDL_GetError());
        if (converted) {
            Uint8 r = 0, g = 0, b = 0;
            CHECK_FUNC(SDL_ReadSurfacePixel, (converted, 3, 2, &r, &g, &b, NULL));
            if (i == 3) {
                SDLTest_AssertCheck(r == 255 && g == 0 && b == 128, "Blit after clearing an RLE surface, got %u,%u,%u", r, g, b);
            } else {
                SDLTest_AssertCheck(r == 0x20 && g == 0x40 && b == 0x60, "Pixel, expected: 0x20,0x40,0x60, got: 0x%.2x,0x%.2x,0x%.2x", r, g, b);
            }
            SDL_DestroySurface(converted);
        }
        SDL_DestroySurface(surface);
        SDL_DestroySurface(other);
    }

    return TEST_COMPLETED;
}

/**
 * Tests converting surfaces that have a colorkey but no pixels
 */
static int SDLCALL surface_testConvertColorkeyNULLPixels(void *arg)
{
    const SDL_PixelFormat src_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR4444, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565
    };
    SDL_Surface *surface, *dst;
    SDL_Palette *palette;
    Uint32 key, expected_key;
    int i, j;

    for (i = 0; i < SDL_arraysize(src_formats); ++i) {
        surface = SDL_CreateSurfaceFrom(4, 3, src_formats[i], NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%s) without pixels", SDL_GetPixelFormatName(src_formats[i]));
        if (!surface) {
            continue;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(src_formats[i])) {
            const SDL_Color color = { 0xff, 0x00, 0xff, 0xff };
            palette = SDL_CreateSurfacePalette(surface);
            DitherPalette(palette);
            CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, 7, 1));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 7));
        } else {
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, SDL_MapSurfaceRGB(surface, 0xff, 0x00, 0xff)));
        }

        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(dst_formats[j]);

            dst = SDL_ConvertSurface(surface, dst_formats[j]);
            SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurface(%s, %s)", SDL_GetPixelFormatName(src_formats[i]), SDL_GetPixelFormatName(dst_formats[j]));
            if (!dst) {
                continue;
            }
            SDLTest_AssertCheck(dst->w == 4 && dst->h == 3 && dst->format == dst_formats[j] && !dst->pixels, "Expected: 4x3 %s without pixels, got: %dx%d %s %s pixels",
                                SDL_GetPixelFormatName(dst_formats[j]), dst->w, dst->h, SDL_GetPixelFormatName(dst->format), dst->pixels ? "with" : "without");

            /* The same as for a surface with pixels, the colorkey is only needed if there's no alpha */
            key = 0;
            SDLTest_AssertCheck(SDL_SurfaceHasColorKey(dst) == !has_alpha, "Colorkey, expected: %d, got: %d", !has_alpha, SDL_SurfaceHasColorKey(dst));
            if (!has_alpha) {
                /* The unused bits of the colorkey don't matter */
                const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(dst_formats[j]);
                expected_key = SDL_MapSurfaceRGB(dst, 0xff, 0x00, 0xff);
                CHECK_FUNC(SDL_GetSurfaceColorKey, (dst, &key));
                key &= (details->Rmask | details->Gmask | details->Bmask);
                SDLTest_AssertCheck(key == expected_key, "Colorkey, expected: 0x%.8" SDL_PRIx32 ", got: 0x%.8" SDL_PRIx32, expected_key, key);
            }
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the palette for a conversion doesn't change anything if the new format has no palette
 */
static int SDLCALL surface_testConvertUnusedPalette(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB4444
    };
    const SDL_Color colors[] = { { 0x00, 0x00, 0x00, 0xff }, { 0xff, 0x00, 0xff, 0xff }, { 0x00, 0xff, 0x00, 0xff } };
    SDL_Surface *surface, *expected, *dst;
    SDL_Palette *palette, *white_palette;
    Uint32 key, expected_key;
    int i, j;

    surface = SDL_CreateSurface(3, 1, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface()");
    palette = SDL_CreateSurfacePalette(surface);
    SDLTest_AssertCheck(palette != NULL, "SDL_CreateSurfacePalette()");
    /* All colors are white after this */
    white_palette = SDL_CreatePalette(256);
    SDLTest_AssertCheck(white_palette != NULL, "SDL_CreatePalette()");
    if (!palette || !white_palette) {
        SDL_DestroyPalette(white_palette);
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)));
    for (i = 0; i < 3; ++i) {
        ((Uint8 *)surface->pixels)[i] = (Uint8)i;
    }
    CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 1));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        expected = SDL_ConvertSurfaceAndColorspace(surface, formats[i], NULL, SDL_COLORSPACE_SRGB, 0);
        SDLTest_AssertCheck(expected != NULL, "SDL_ConvertSurfaceAndColorspace(%s)", name);
        if (!expected) {
            continue;
        }
        for (j = 0; j < 2; ++j) {
            dst = SDL_ConvertSurfaceAndColorspace(surface, formats[i], j ? white_palette : palette, SDL_COLORSPACE_SRGB, 0);
            SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurfaceAndColorspace(%s) with %s palette", name, j ? "a white" : "the same");
            if (!dst) {
                continue;
            }
            key = expected_key = 0;
            SDL_GetSurfaceColorKey(expected, &expected_key);
            SDL_GetSurfaceColorKey(dst, &key);
            SDLTest_AssertCheck(SDL_SurfaceHasColorKey(dst) == SDL_SurfaceHasColorKey(expected) && key == expected_key,
                                "Colorkey, expected: %d 0x%.8" SDL_PRIx32 ", got: %d 0x%.8" SDL_PRIx32, SDL_SurfaceHasColorKey(expected), expected_key, SDL_SurfaceHasColorKey(dst), key);
            SDLTest_AssertCheck(SDL_memcmp(dst->pixels, expected->pixels, 3 * SDL_BYTESPERPIXEL(formats[i])) == 0, "The pixels have to be the same as without a palette");
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(expected);
    }
    SDL_DestroyPalette(white_palette);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that a conversion fails if the palette has too many colors for the new format
 */
static int SDLCALL surface_testConvertLargePalette(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_INDEX1MSB, SDL_PIXELFORMAT_INDEX2MSB, SDL_PIXELFORMAT_INDEX4MSB, SDL_PIXELFORMAT_INDEX8 };
    SDL_Surface *surface, *dst;
    SDL_Palette *palette;
    int i, extra;

    /* There are no pixels, because most of these formats can't be the destination of a blit */
    surface = SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_XRGB8888, NULL, 0);
    SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom() without pixels");
    if (!surface) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (extra = 0; extra < 2; ++extra) {
            const int ncolors = (1 << SDL_BITSPERPIXEL(formats[i])) + extra;

            palette = SDL_CreatePalette(ncolors);
            SDLTest_AssertCheck(palette != NULL, "SDL_CreatePalette(%d)", ncolors);
            if (!palette) {
                continue;
            }
            SDL_memset(palette->colors, 0x40, ncolors * sizeof(*palette->colors));

            SDL_ClearError();
            dst = SDL_ConvertSurfaceAndColorspace(surface, formats[i], palette, SDL_COLORSPACE_SRGB, 0);
            if (extra) {
                SDLTest_AssertCheck(dst == NULL && *SDL_GetError(), "Convert to %s with %d colors, expected: failure with an error, got: %s, '%s'",
                                    SDL_GetPixelFormatName(formats[i]), ncolors, dst ? "success" : "failure", SDL_GetError());
            } else {
                SDLTest_AssertCheck(dst != NULL && SDL_GetSurfacePalette(dst) == palette, "Convert to %s with %d colors, expected: a surface with this palette, got: %s",
                                    SDL_GetPixelFormatName(formats[i]), ncolors, dst ? (SDL_GetSurfacePalette(dst) ? "a palette" : "no palette") : SDL_GetError());
            }
            SDL_DestroySurface(dst);
            SDL_DestroyPalette(palette);
        }
    }
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Returns the brightness of the first pixel of a gray surface in the sRGB colorspace, this uses the white point of the surface
 */
static float GetSRGBBrightness(SDL_Surface *surface)
{
    SDL_Surface *converted = SDL_ConvertSurfaceAndColorspace(surface, SDL_PIXELFORMAT_RGBA128_FLOAT, NULL, SDL_COLORSPACE_SRGB, 0);
    float result = -1.0f;

    SDLTest_AssertCheck(converted != NULL, "Convert %s to sRGB", SDL_GetPixelFormatName(surface->format));
    if (converted) {
        result = ((const float *)converted->pixels)[1];
        SDL_DestroySurface(converted);
    }
    return result;
}

/**
 * Tests that the SDR white point of a converted surface matches its pixels
 */
static int SDLCALL surface_testConvertWhitePoint(void *arg)
{
    const struct
    {
        SDL_Colorspace colorspace;
        float white_point;
        float new_white_point;
    } colorspaces[] = {
        { SDL_COLORSPACE_HDR10, 100.0f, 300.0f },
        { SDL_COLORSPACE_SRGB_LINEAR, 1.5f, 1.2f },
        { SDL_COLORSPACE_SRGB, 2.0f, 3.0f } /* The white point has no effect here */
    };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_RGBA128_FLOAT };
    /* Without properties, with the ones of the original surface, and with a new white point */
    enum { NO_PROPS, SURFACE_PROPS, NEW_PROPS, NUM_PROPS };
    const float gray[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
    SDL_Surface *surface, *dst;
    SDL_PropertiesID props, new_props;
    float expected, brightness;
    int src_format, src_space, dst_format, dst_space, mode;

    new_props = SDL_CreateProperties();
    SDLTest_AssertCheck(new_props != 0, "SDL_CreateProperties()");

    for (src_format = 0; src_format < SDL_arraysize(formats); ++src_format) {
        for (src_space = 0; src_space < SDL_arraysize(colorspaces); ++src_space) {
            surface = SDL_CreateSurface(1, 1, formats[src_format]);
            SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", SDL_GetPixelFormatName(formats[src_format]));
            if (!surface) {
                continue;
            }
            CHECK_FUNC(SDL_SetSurfaceColorspace, (surface, colorspaces[src_space].colorspace));
            props = SDL_GetSurfaceProperties(surface);
            CHECK_FUNC(SDL_SetFloatProperty, (props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, colorspaces[src_space].white_point));
            CHECK_FUNC(SDL_ConvertPixelsAndColorspace, (1, 1, SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_SRGB, 0, gray, sizeof(gray),
                                                        surface->format, colorspaces[src_space].colorspace, props, surface->pixels, surface->pitch));
            expected = GetSRGBBrightness(surface);

            for (dst_format = 0; dst_format < SDL_arraysize(formats); ++dst_format) {
                for (dst_space = 0; dst_space < SDL_arraysize(colorspaces); ++dst_space) {
                    for (mode = 0; mode < NUM_PROPS; ++mode) {
                        CHECK_FUNC(SDL_SetFloatProperty, (new_props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, colorspaces[dst_space].new_white_point));
                        dst = SDL_ConvertSurfaceAndColorspace(surface, formats[dst_format], NULL, colorspaces[dst_space].colorspace,
                                                              (mode == NO_PROPS) ? 0 : (mode == SURFACE_PROPS) ? props : new_props);
                        SDLTest_AssertCheck(dst != NULL, "SDL_ConvertSurfaceAndColorspace()");
                        if (dst) {
                            brightness = GetSRGBBrightness(dst);
                            SDLTest_AssertCheck(SDL_fabsf(brightness - expected) < 0.01f, "Brightness after converting %s 0x%x to %s 0x%x, properties %d, expected: %g, got: %g with white point %g",
                                                SDL_GetPixelFormatName(formats[src_format]), (unsigned int)colorspaces[src_space].colorspace,
                                                SDL_GetPixelFormatName(formats[dst_format]), (unsigned int)colorspaces[dst_space].colorspace, mode, expected, brightness,
                                                SDL_GetFloatProperty(SDL_GetSurfaceProperties(dst), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0.0f));
                            SDL_DestroySurface(dst);
                        }
                    }
                }
            }
            SDL_DestroySurface(surface);
        }
    }
    SDL_DestroyProperties(new_props);

    return TEST_COMPLETED;
}

/**
 * Tests that nothing is drawn for a colorkey after linear scaling, with all blend modes
 */
static int SDLCALL surface_testScaleLinearColorkey(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_XRGB8888
    };
    const struct
    {
        SDL_BlendMode mode;
        const char *name;
        SDL_Color expected; /* The result of red on the background */
    } modes[] = {
        { SDL_BLENDMODE_NONE, "NONE", { 0xff, 0x00, 0x00, 0xff } },
        { SDL_BLENDMODE_BLEND, "BLEND", { 0xff, 0x00, 0x00, 0xff } },
        { SDL_BLENDMODE_ADD, "ADD", { 0xff, 0xc0, 0x00, 0xff } },
        { SDL_BLENDMODE_MOD, "MOD", { 0x40, 0x00, 0x00, 0xff } },
        { SDL_BLENDMODE_MUL, "MUL", { 0x40, 0x00, 0x00, 0xff } }
    };
    const SDL_Color background = { 0x40, 0xc0, 0x00, 0xff };
    const SDL_Rect left = { 0, 0, 4, 2 }, right = { 4, 0, 4, 2 };
    SDL_Surface *surface, *scaled, *dst;
    Uint32 key;
    Uint8 r, g, b;
    int i, j;

    dst = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(dst != NULL, "SDL_CreateSurface()");
    if (!dst) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        surface = SDL_CreateSurface(8, 2, formats[i]);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurface(%s)", name);
        if (!surface) {
            continue;
        }
        key = SDL_MapSurfaceRGB(surface, 0xff, 0x00, 0xff);
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, &left, key));
        CHECK_FUNC(SDL_FillSurfaceRect, (surface, &right, SDL_MapSurfaceRGB(surface, 0xff, 0x00, 0x00)));
        CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, key));

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, modes[j].mode));
            scaled = SDL_ScaleSurface(surface, dst->w, dst->h, SDL_SCALEMODE_LINEAR);
            SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface(%s) with SDL_BLENDMODE_%s", name, modes[j].name);
            if (!scaled) {
                continue;
            }
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, background.r, background.g, background.b)));
            CHECK_FUNC(SDL_BlitSurface, (scaled, NULL, dst, NULL));

            /* The two colors are mixed in the center, so just look at pixels that aren't near to it */
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 2, 1, &r, &g, &b, NULL));
            SDLTest_AssertCheck(r == background.r && g == background.g && b == background.b, "%s with SDL_BLENDMODE_%s, pixel with the colorkey, expected: %d,%d,%d, got: %d,%d,%d",
                                name, modes[j].name, background.r, background.g, background.b, r, g, b);
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 13, 1, &r, &g, &b, NULL));
            SDLTest_AssertCheck(SDL_abs(r - modes[j].expected.r) <= 1 && SDL_abs(g - modes[j].expected.g) <= 1 && SDL_abs(b - modes[j].expected.b) <= 1,
                                "%s with SDL_BLENDMODE_%s, other pixel, expected: %d,%d,%d, got: %d,%d,%d",
                                name, modes[j].name, modes[j].expected.r, modes[j].expected.g, modes[j].expected.b, r, g, b);
            SDL_DestroySurface(scaled);
        }
        SDL_DestroySurface(surface);
    }
    SDL_DestroySurface(dst);

    return TEST_COMPLETED;
}

/**
 * Tests YUV conversions of surfaces that have no pixels, or none until they are locked
 */
static int SDLCALL surface_testConvertYUVNoPixels(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_XRGB8888
    };
    SDL_Surface *surface, *target, *before, *after, *dst;
    int i, j;

    /* The first blit encodes a surface with RLE, and this must not change the result of a conversion */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        surface = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
        target = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_XRGB8888);
        SDLTest_AssertCheck(surface != NULL && target != NULL, "SDL_CreateSurface()");
        if (surface && target) {
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, 0x00406080));
            CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 0x00ff00ff));
            CHECK_FUNC(SDL_SetSurfaceRLE, (surface, true));
            before = SDL_ConvertSurface(surface, formats[i]);
            if (before) {
                CHECK_FUNC(SDL_BlitSurface, (surface, NULL, target, NULL));
                if (!SDL_MUSTLOCK(surface)) {
                    SDLTest_Log("This surface isn't RLE encoded");
                }
                after = SDL_ConvertSurface(surface, formats[i]);
                SDLTest_AssertCheck(after != NULL, "Convert an RLE encoded surface to %s", SDL_GetPixelFormatName(formats[i]));
                if (after) {
                    SDLTest_AssertCheck(SDL_memcmp(before->pixels, after->pixels, 4 * SDL_BYTESPERPIXEL(formats[i])) == 0, "The first row has to be the same as before the blit");
                    SDL_DestroySurface(after);
                }
                SDL_DestroySurface(before);
            } else {
                SDLTest_Log("Can't convert to %s: %s", SDL_GetPixelFormatName(formats[i]), SDL_GetError());
            }
        }
        SDL_DestroySurface(surface);
        SDL_DestroySurface(target);
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        surface = SDL_CreateSurfaceFrom(4, 4, formats[i], NULL, 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%s) without pixels", SDL_GetPixelFormatName(formats[i]));
        if (!surface) {
            continue;
        }
        for (j = 0; j <= SDL_arraysize(formats); ++j) {
            const SDL_PixelFormat format = (j < SDL_arraysize(formats)) ? formats[j] : formats[i];

            /* Duplicate the surface at the end */
            dst = (j < SDL_arraysize(formats)) ? SDL_ConvertSurface(surface, format) : SDL_DuplicateSurface(surface);
            SDLTest_AssertCheck(dst != NULL, "%s %s to %s without pixels", (j < SDL_arraysize(formats)) ? "Convert" : "Duplicate",
                                SDL_GetPixelFormatName(formats[i]), SDL_GetPixelFormatName(format));
            if (dst) {
                SDLTest_AssertCheck(dst->w == 4 && dst->h == 4 && dst->format == format && !dst->pixels, "Expected: 4x4 %s without pixels, got: %dx%d %s %s pixels",
                                    SDL_GetPixelFormatName(format), dst->w, dst->h, SDL_GetPixelFormatName(dst->format), dst->pixels ? "with" : "without");
                SDL_DestroySurface(dst);
            }
        }
        SDL_DestroySurface(surface);
    }

    /* The pitch of a MJPG surface is the size of the compressed data */
    for (i = 0; i < 2; ++i) {
        surface = SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_MJPG, NULL, i ? 100 : 0);
        SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(SDL_PIXELFORMAT_MJPG) without pixels");
        if (surface) {
            dst = SDL_DuplicateSurface(surface);
            SDLTest_AssertCheck(dst != NULL, "Duplicate a MJPG surface without pixels");
            if (dst) {
                SDLTest_AssertCheck(dst->w == 4 && dst->h == 4 && dst->format == SDL_PIXELFORMAT_MJPG && !dst->pixels, "Expected: 4x4 MJPG without pixels, got: %dx%d %s %s pixels",
                                    dst->w, dst->h, SDL_GetPixelFormatName(dst->format), dst->pixels ? "with" : "without");
                SDL_DestroySurface(dst);
            }
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests that surfaces without pixels keep their settings when they are scaled
 */
static int SDLCALL surface_testScaleNULLPixelsSettings(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD };
    SDL_Surface *surface, *scaled;
    SDL_BlendMode blend_mode;
    Uint32 key;
    Uint8 r, g, b, a;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            for (k = 0; k < SDL_arraysize(blend_modes); ++k) {
                surface = SDL_CreateSurfaceFrom(16, 16, formats[i], NULL, 0);
                SDLTest_AssertCheck(surface != NULL, "SDL_CreateSurfaceFrom(%s)", name);
                if (!surface) {
                    continue;
                }
                CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, blend_modes[k]));
                CHECK_FUNC(SDL_SetSurfaceColorMod, (surface, 10, 20, 30));
                CHECK_FUNC(SDL_SetSurfaceAlphaMod, (surface, 40));
                CHECK_FUNC(SDL_SetSurfaceColorKey, (surface, true, 5));

                /* The smaller size needs more than one step with linear scaling */
                scaled = SDL_ScaleSurface(surface, k ? 24 : 3, k ? 20 : 2, modes[j]);
                SDLTest_AssertCheck(scaled != NULL, "SDL_ScaleSurface(%s, %d)", name, (int)modes[j]);
                if (scaled) {
                    blend_mode = SDL_BLENDMODE_INVALID;
                    CHECK_FUNC(SDL_GetSurfaceBlendMode, (scaled, &blend_mode));
                    SDLTest_AssertCheck(blend_mode == blend_modes[k], "Blend mode, expected: 0x%x, got: 0x%x", (unsigned int)blend_modes[k], (unsigned int)blend_mode);
                    r = g = b = a = 0;
                    CHECK_FUNC(SDL_GetSurfaceColorMod, (scaled, &r, &g, &b));
                    CHECK_FUNC(SDL_GetSurfaceAlphaMod, (scaled, &a));
                    SDLTest_AssertCheck(r == 10 && g == 20 && b == 30 && a == 40, "Color and alpha mod, expected: 10,20,30,40, got: %d,%d,%d,%d", r, g, b, a);
                    key = 0;
                    CHECK_FUNC(SDL_GetSurfaceColorKey, (scaled, &key));
                    SDLTest_AssertCheck(key == 5, "Colorkey, expected: 5, got: %" SDL_PRIu32, key);
                    SDL_DestroySurface(scaled);
                }
                SDL_DestroySurface(surface);
            }
        }
    }

    return TEST_COMPLETED;
}

#define GENERATE_SHIFTS

static Uint32 Calculate(int v, int bits, int vmax, int shift)
{
#if defined(GENERATE_FLOOR)
    return (Uint32)SDL_floor(v * 255.0f / vmax) << shift;
#elif defined(GENERATE_ROUND)
    return (Uint32)SDL_roundf(v * 255.0f / vmax) << shift;
#elif defined(GENERATE_SHIFTS)
    switch (bits) {
    case 1:
        v = (v << 7) | (v << 6) | (v << 5) | (v << 4) | (v << 3) | (v << 2) | (v << 1) | v;
        break;
    case 2:
        v = (v << 6) | (v << 4) | (v << 2) | v;
        break;
    case 3:
        v = (v << 5) | (v << 2) | (v >> 1);
        break;
    case 4:
        v = (v << 4) | v;
        break;
    case 5:
        v = (v << 3) | (v >> 2);
        break;
    case 6:
        v = (v << 2) | (v >> 4);
        break;
    case 7:
        v = (v << 1) | (v >> 6);
        break;
    case 8:
        break;
    }
    return (Uint32)v << shift;
#endif
}

static Uint32 Calculate565toARGB(int v, const SDL_PixelFormatDetails *fmt)
{
    Uint8 r = (v & 0xF800) >> 11;
    Uint8 g = (v & 0x07E0) >> 5;
    Uint8 b = (v & 0x001F);
    return fmt->Amask |
            Calculate(r, 5, 31, fmt->Rshift) |
            Calculate(g, 6, 63, fmt->Gshift) |
            Calculate(b, 5, 31, fmt->Bshift);
}

static int SDLCALL surface_test16BitTo32Bit(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_BGRA8888
    };
    static Uint16 pixels[1 << 16];
    static Uint32 expected[1 << 16];
    int i, p, ret;
    SDL_Surface *surface16;
    SDL_Surface *surface32;
    SDL_Surface *expected32;

    for (p = 0; p < SDL_arraysize(pixels); ++p) {
        pixels[p] = p;
    }
    surface16 = SDL_CreateSurfaceFrom(SDL_arraysize(pixels), 1, SDL_PIXELFORMAT_RGB565, pixels, sizeof(pixels));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_PixelFormat format = formats[i];
        const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(format);

        SDLTest_Log("Checking conversion from SDL_PIXELFORMAT_RGB565 to %s", SDL_GetPixelFormatName(format));
        surface32 = SDL_ConvertSurface(surface16, format);
        for (p = 0; p < SDL_arraysize(pixels); ++p) {
            expected[p] = Calculate565toARGB(p, fmt);
        }
        expected32 = SDL_CreateSurfaceFrom(SDL_arraysize(expected), 1, format, expected, sizeof(expected));
        ret = SDLTest_CompareSurfaces(surface32, expected32, 0);
        SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
        SDL_DestroySurface(surface32);
        SDL_DestroySurface(expected32);
    }
    SDL_DestroySurface(surface16);

    return TEST_COMPLETED;
}

/**
 * Tests 16-bit to 32-bit conversion of narrow surfaces, which have pixels that remain after the vectorized part
 */
static int SDLCALL surface_test16BitTo32BitNarrow(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_BGRA8888
    };
    static const Uint16 pixels[] = {
        0xFFFF, 0x8000, 0x07E0, 0x001F, 0xF81F, 0x0000, 0xF800, 0x1234,
        0xABCD, 0x0010, 0x8410, 0x7BEF, 0x0400, 0xFFFF, 0x4321
    };
    int i, w, x;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(formats[i]);

        for (w = 1; w <= SDL_arraysize(pixels); ++w) {
            Uint32 converted[SDL_arraysize(pixels) + 1];

            SDL_memset(converted, 0x55, sizeof(converted));
            CHECK_FUNC(SDL_ConvertPixels, (w, 1, SDL_PIXELFORMAT_RGB565, pixels, sizeof(pixels), formats[i], converted, sizeof(converted)));
            for (x = 0; x < SDL_arraysize(converted); ++x) {
                const Uint32 expected = (x < w) ? Calculate565toARGB(pixels[x], fmt) : 0x55555555;
                if (converted[x] != expected) {
                    SDLTest_AssertCheck(false, "Convert %d pixels from SDL_PIXELFORMAT_RGB565 to %s, pixel %d, expected: 0x%08" SDL_PRIx32 ", got: 0x%08" SDL_PRIx32,
                                        w, SDL_GetPixelFormatName(formats[i]), x, expected, converted[x]);
                }
            }
        }
        SDLTest_AssertPass("Converted up to %d pixels from SDL_PIXELFORMAT_RGB565 to %s", (int)SDL_arraysize(pixels), SDL_GetPixelFormatName(formats[i]));
    }

    return TEST_COMPLETED;
}


/**
 * Tests 8888<->8888 and 24<->8888 pixel swizzle conversion across unaligned pointers,
 * unaligned pitches, and widths exercising both SIMD vector loops and scalar tails.
 */
static int SDLCALL surface_testConvertUnalignedSwizzle(void *arg)
{
    static const struct {
        SDL_PixelFormat src_format;
        SDL_PixelFormat dst_format;
    } pairs[] = {
        { SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA32 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ABGR8888 },
        { SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_XRGB8888 },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ABGR8888 },
        { SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_RGB24 }
    };
    const int height = 3;
    const int max_width = 19;
    const int guard = 16;
    int p, w, src_off, dst_off, row_pad;

    for (p = 0; p < SDL_arraysize(pairs); ++p) {
        const SDL_PixelFormat src_fmt = pairs[p].src_format;
        const SDL_PixelFormat dst_fmt = pairs[p].dst_format;
        const SDL_PixelFormatDetails *dst_details = SDL_GetPixelFormatDetails(dst_fmt);
        const Uint32 dst_channel_mask = dst_details ? (dst_details->Rmask | dst_details->Gmask | dst_details->Bmask | dst_details->Amask) : 0xFFFFFFFFu;
        const int src_bpp = SDL_BYTESPERPIXEL(src_fmt);
        const int dst_bpp = SDL_BYTESPERPIXEL(dst_fmt);

        for (w = 1; w <= max_width; ++w) {
            const int aligned_src_pitch = w * src_bpp;
            const int aligned_dst_pitch = w * dst_bpp;
            Uint8 aligned_src[19 * 4 * 3];
            Uint8 aligned_dst[19 * 4 * 3];
            int k;

            for (k = 0; k < aligned_src_pitch * height; ++k) {
                aligned_src[k] = (Uint8)((k * 37 + w * 13 + p * 7 + 1) & 0xFF);
            }
            SDL_memset(aligned_dst, 0x33, sizeof(aligned_dst));
            CHECK_FUNC(SDL_ConvertPixels, (w, height, src_fmt, aligned_src, aligned_src_pitch, dst_fmt, aligned_dst, aligned_dst_pitch));

            for (src_off = 0; src_off < 4; ++src_off) {
                for (dst_off = 0; dst_off < 4; ++dst_off) {
                    for (row_pad = 0; row_pad <= 3; row_pad += 3) {
                        const int src_pitch = aligned_src_pitch + row_pad;
                        const int dst_pitch = aligned_dst_pitch + row_pad;
                        Uint8 src_buf[16 + 3 + (19 * 4 + 3) * 3 + 16];
                        Uint8 dst_buf[16 + 3 + (19 * 4 + 3) * 3 + 16];
                        Uint8 *src_ptr = src_buf + guard + src_off;
                        Uint8 *dst_ptr = dst_buf + guard + dst_off;
                        int y;
                        bool ok = true;

                        SDL_memset(src_buf, 0xA5, sizeof(src_buf));
                        SDL_memset(dst_buf, 0xA5, sizeof(dst_buf));
                        for (y = 0; y < height; ++y) {
                            SDL_memcpy(src_ptr + y * src_pitch, aligned_src + y * aligned_src_pitch, aligned_src_pitch);
                        }

                        CHECK_FUNC(SDL_ConvertPixels, (w, height, src_fmt, src_ptr, src_pitch, dst_fmt, dst_ptr, dst_pitch));

                        for (k = 0; k < guard + dst_off; ++k) {
                            if (dst_buf[k] != 0xA5) {
                                ok = false;
                            }
                        }
                        for (y = 0; y < height; ++y) {
                            const Uint8 *row = dst_ptr + y * dst_pitch;
                            const Uint8 *ref = aligned_dst + y * aligned_dst_pitch;
                            if (dst_bpp == 4 && dst_channel_mask != 0xFFFFFFFFu) {
                                int x;
                                for (x = 0; x < w; ++x) {
                                    Uint32 got_px = 0, ref_px = 0;
                                    SDL_memcpy(&got_px, row + x * 4, 4);
                                    SDL_memcpy(&ref_px, ref + x * 4, 4);
                                    if ((got_px & dst_channel_mask) != (ref_px & dst_channel_mask)) {
                                        ok = false;
                                        break;
                                    }
                                }
                            } else if (SDL_memcmp(row, ref, aligned_dst_pitch) != 0) {
                                ok = false;
                            }
                            for (k = 0; k < row_pad; ++k) {
                                if (row[aligned_dst_pitch + k] != 0xA5) {
                                    ok = false;
                                }
                            }
                        }
                        for (k = guard + dst_off + dst_pitch * height; k < (int)sizeof(dst_buf); ++k) {
                            if (dst_buf[k] != 0xA5) {
                                ok = false;
                            }
                        }
                        if (!ok) {
                            SDLTest_AssertCheck(false, "Unaligned swizzle %s -> %s (w=%d, src_off=%d, dst_off=%d, pad=%d) mismatched or corrupted guard bytes",
                                                SDL_GetPixelFormatName(src_fmt), SDL_GetPixelFormatName(dst_fmt), w, src_off, dst_off, row_pad);
                            return TEST_COMPLETED;
                        }
                    }
                }
            }
        }
        SDLTest_AssertPass("Verified unaligned swizzle %s -> %s for widths 1..%d across offsets 0..3",
                           SDL_GetPixelFormatName(src_fmt), SDL_GetPixelFormatName(dst_fmt), max_width);
    }

    return TEST_COMPLETED;
}


/**
 * Tests intermediate surface pixel format promotion across PremultiplyAlpha,
 * RotateSurface, sub-8bpp scaled blits with colorkey, and YUV-to-RGB conversion.
 */
static int SDLCALL surface_testIntermediateFormatPromotion(void *arg)
{
    static const SDL_PixelFormat premul_dsts[] = {
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_BGR565,
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_XBGR8888,
        SDL_PIXELFORMAT_RGBX8888,
        SDL_PIXELFORMAT_BGRX8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_BGRA8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_ARGB8888
    };
    static const SDL_PixelFormat rotate_formats[] = {
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_BGR565,
        SDL_PIXELFORMAT_ARGB1555,
        SDL_PIXELFORMAT_ABGR4444,
        SDL_PIXELFORMAT_BGRA4444,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24
    };
    static const SDL_PixelFormat scaled_dsts[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_XBGR8888,
        SDL_PIXELFORMAT_RGBX8888,
        SDL_PIXELFORMAT_BGRX8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_RGB565
    };
    static const SDL_PixelFormat yuv_dsts[] = {
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_BGR565,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_BGR24,
        SDL_PIXELFORMAT_ABGR4444
    };
    size_t i;

    /* 1. SDL_PremultiplyAlpha with non-8888 src and opaque/non-ARGB dst formats */
    for (i = 0; i < SDL_arraysize(premul_dsts); ++i) {
        SDL_Surface *src = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_ARGB4444);
        SDL_Surface *dst = SDL_CreateSurface(4, 4, premul_dsts[i]);
        Uint8 r = 0, g = 0, b = 0, a = 0;
        bool ok;

        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create premul surfaces for %s", SDL_GetPixelFormatName(premul_dsts[i]));
        if (!src || !dst) {
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, SDL_MapSurfaceRGBA(src, 0xFF, 0x00, 0xFF, 0x88)));
        ok = SDL_PremultiplyAlpha(4, 4, src->format, src->pixels, src->pitch, dst->format, dst->pixels, dst->pitch, false);
        SDLTest_AssertCheck(ok, "SDL_PremultiplyAlpha ARGB4444 -> %s: %s", SDL_GetPixelFormatName(premul_dsts[i]), SDL_GetError());
        if (ok) {
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, &a));
            SDLTest_AssertCheck(r > 100 && r < 160 && g < 16 && b > 100 && b < 160,
                                "Check premultiplied pixel for %s, got (%u,%u,%u,%u)",
                                SDL_GetPixelFormatName(premul_dsts[i]), r, g, b, a);
        }
        SDL_DestroySurface(dst);
        SDL_DestroySurface(src);
    }

    /* 2. SDL_RotateSurface on non-8888 packed/array formats */
    for (i = 0; i < SDL_arraysize(rotate_formats); ++i) {
        SDL_Surface *src = SDL_CreateSurface(8, 8, rotate_formats[i]);
        SDL_Surface *rot;
        Uint8 r = 0, g = 0, b = 0, a = 0;

        SDLTest_AssertCheck(src != NULL, "Create rotate surface %s", SDL_GetPixelFormatName(rotate_formats[i]));
        if (!src) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (src, NULL, SDL_MapSurfaceRGBA(src, 0x20, 0xE0, 0x40, 0xFF)));
        rot = SDL_RotateSurface(src, 90.0f);
        SDLTest_AssertCheck(rot != NULL, "SDL_RotateSurface(%s, 90): %s", SDL_GetPixelFormatName(rotate_formats[i]), SDL_GetError());
        if (rot) {
            SDLTest_AssertCheck(rot->format == rotate_formats[i], "Rotated surface preserves format %s", SDL_GetPixelFormatName(rotate_formats[i]));
            CHECK_FUNC(SDL_ReadSurfacePixel, (rot, 4, 4, &r, &g, &b, &a));
            SDLTest_AssertCheck(g > 180 && r < 80, "Check rotated center pixel for %s, got (%u,%u,%u,%u)",
                                SDL_GetPixelFormatName(rotate_formats[i]), r, g, b, a);
            SDL_DestroySurface(rot);
        }
        SDL_DestroySurface(src);
    }

    /* 3. Scaled blit from <8bpp indexed surface with colorkey into diverse destination formats */
    for (i = 0; i < SDL_arraysize(scaled_dsts); ++i) {
        static const SDL_Color colors[2] = { { 0, 0, 0, 255 }, { 0, 255, 0, 255 } };
        SDL_Surface *src = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX4LSB);
        SDL_Surface *dst = SDL_CreateSurface(8, 8, scaled_dsts[i]);
        SDL_Palette *pal;
        Uint8 r = 0, g = 0, b = 0, a = 0;

        SDLTest_AssertCheck(src != NULL && dst != NULL, "Create scaled bitmap surfaces for %s", SDL_GetPixelFormatName(scaled_dsts[i]));
        if (!src || !dst) {
            SDL_DestroySurface(src);
            SDL_DestroySurface(dst);
            return TEST_ABORTED;
        }
        pal = SDL_CreateSurfacePalette(src);
        SDLTest_AssertCheck(pal != NULL, "Create surface palette");
        if (pal) {
            int x, y;
            CHECK_FUNC(SDL_SetPaletteColors, (pal, colors, 0, 2));
            SDL_memset(src->pixels, 0, (size_t)src->pitch * src->h);
            for (y = 0; y < 4; ++y) {
                for (x = 2; x < 4; ++x) {
                    CHECK_FUNC(SDL_WriteSurfacePixel, (src, x, y, 0, 255, 0, 255));
                }
            }
            CHECK_FUNC(SDL_SetSurfaceColorKey, (src, true, 0));
            CHECK_FUNC(SDL_SetSurfaceBlendMode, (src, SDL_BLENDMODE_NONE));
            CHECK_FUNC(SDL_FillSurfaceRect, (dst, NULL, SDL_MapSurfaceRGB(dst, 255, 0, 0)));
            CHECK_FUNC(SDL_BlitSurfaceScaled, (src, NULL, dst, NULL, SDL_SCALEMODE_NEAREST));
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 1, 1, &r, &g, &b, &a));
            SDLTest_AssertCheck(r > 200 && g < 32, "Colorkey pixel preserved red bg for %s, got (%u,%u,%u,%u)",
                                SDL_GetPixelFormatName(scaled_dsts[i]), r, g, b, a);
            CHECK_FUNC(SDL_ReadSurfacePixel, (dst, 6, 4, &r, &g, &b, &a));
            SDLTest_AssertCheck(g > 200 && r < 32, "Opaque pixel drew green fg for %s, got (%u,%u,%u,%u)",
                                SDL_GetPixelFormatName(scaled_dsts[i]), r, g, b, a);
        }
        SDL_DestroySurface(dst);
        SDL_DestroySurface(src);
    }

    /* 4. YUV-to-RGB conversion through intermediate 8888 promotion */
    for (i = 0; i < SDL_arraysize(yuv_dsts); ++i) {
        SDL_Surface *yuv = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_IYUV);
        SDL_Surface *rgb = SDL_CreateSurface(4, 4, yuv_dsts[i]);
        bool ok;

        SDLTest_AssertCheck(yuv != NULL && rgb != NULL, "Create YUV/RGB surfaces for %s", SDL_GetPixelFormatName(yuv_dsts[i]));
        if (!yuv || !rgb) {
            SDL_DestroySurface(yuv);
            SDL_DestroySurface(rgb);
            return TEST_ABORTED;
        }
        SDL_memset(yuv->pixels, 128, (size_t)yuv->pitch * 6);
        ok = SDL_ConvertPixels(4, 4, yuv->format, yuv->pixels, yuv->pitch, rgb->format, rgb->pixels, rgb->pitch);
        SDLTest_AssertCheck(ok, "SDL_ConvertPixels IYUV -> %s: %s", SDL_GetPixelFormatName(yuv_dsts[i]), SDL_GetError());
        SDL_DestroySurface(rgb);
        SDL_DestroySurface(yuv);
    }

    return TEST_COMPLETED;
}


/* ================= Test References ================== */

/* Surface test cases */
static const SDLTest_TestCaseReference surfaceTestInvalidFormat = {
    surface_testInvalidFormat, "surface_testInvalidFormat", "Tests creating surface with invalid format", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveLoad = {
    surface_testSaveLoad, "surface_testSaveLoad", "Test saving and loading RGBA sprites as BMP and PNG.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestIndex8SaveLoad = {
    surface_testIndexed8SaveLoad, "surface_testIndexed8SaveLoad", "Test saving and loading 8-bit indexed sprites as BMP and PNG.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestIndex4SaveLoad = {
    surface_testIndexed4SaveLoad, "surface_testIndexed4SaveLoad", "Test saving and loading 4-bit indexed sprites as BMP.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestIndex1SaveLoad = {
    surface_testIndexed1SaveLoad, "surface_testIndexed1SaveLoad", "Test saving and loading 1-bit indexed sprites as BMP.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadBMPRLEUnsetPixels = {
    surface_testLoadBMPRLEUnsetPixels, "surface_testLoadBMPRLEUnsetPixels", "Tests that pixels left out by an RLE compressed BMP are cleared.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadBMPHuge = {
    surface_testLoadBMPHuge, "surface_testLoadBMPHuge", "Tests loading BMP files with 2 GB of pixels or more.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadBMPRLE = {
    surface_testLoadBMPRLE, "surface_testLoadBMPRLE", "Tests loading RLE compressed BMP files.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadBMPRLEBitDepth = {
    surface_testLoadBMPRLEBitDepth, "surface_testLoadBMPRLEBitDepth", "Tests loading RLE compressed BMP files with the wrong bit depth.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPWriteError = {
    surface_testSaveBMPWriteError, "surface_testSaveBMPWriteError", "Tests that a surface can still be used after saving it has failed.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPCloseIO = {
    surface_testSaveBMPCloseIO, "surface_testSaveBMPCloseIO", "Tests that SDL_SaveBMP_IO closes the stream in the case of an error.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPNULLPixels = {
    surface_testSaveBMPNULLPixels, "surface_testSaveBMPNULLPixels", "Tests that surfaces without pixels can't be saved as BMP.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPOpenError = {
    surface_testSaveBMPOpenError, "surface_testSaveBMPOpenError", "Tests that SDL_SaveBMP does not leak memory if the file can not be opened.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPImageSize = {
    surface_testSaveBMPImageSize, "surface_testSaveBMPImageSize", "Tests the size of the pixels in the header of a saved BMP file.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSaveBMPHuge = {
    surface_testSaveBMPHuge, "surface_testSaveBMPHuge", "Tests saving surfaces with 2 GB of pixels or more.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadBMPTruncated = {
    surface_testLoadBMPTruncated, "surface_testLoadBMPTruncated", "Tests that loading an incomplete BMP file sets an error message.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertMJPGToPacked = {
    surface_testConvertMJPGToPacked, "surface_testConvertMJPGToPacked", "Tests converting MJPG images to packed YUV formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertMJPGWidth = {
    surface_testConvertMJPGWidth, "surface_testConvertMJPGWidth", "Tests converting MJPG images with a width that isn't a multiple of the block size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertMJPGSubsampling = {
    surface_testConvertMJPGSubsampling, "surface_testConvertMJPGSubsampling", "Tests converting MJPG images with all kinds of chroma subsampling.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertMJPGColorTransform = {
    surface_testConvertMJPGColorTransform, "surface_testConvertMJPGColorTransform", "Tests converting MJPG images that don't have YCbCr colors.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertMJPGOddPitch = {
    surface_testConvertMJPGOddPitch, "surface_testConvertMJPGOddPitch", "Tests converting MJPG images to planar formats with an odd pitch.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadJPGReadError = {
    surface_testLoadJPGReadError, "surface_testLoadJPGReadError", "Tests that loading a JPEG file ends if its stream fails.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadJPGProgressive = {
    surface_testLoadJPGProgressive, "surface_testLoadJPGProgressive", "Tests loading progressive JPEG files.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGWriteError = {
    surface_testSavePNGWriteError, "surface_testSavePNGWriteError", "Tests that SDL_SavePNG_IO fails if the stream can't take the whole file.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadPNGSmallPalette = {
    surface_testLoadPNGSmallPalette, "surface_testLoadPNGSmallPalette", "Tests loading PNG files with a palette that has less than 256 colors.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadPNGStreamPosition = {
    surface_testLoadPNGStreamPosition, "surface_testLoadPNGStreamPosition", "Tests that the data after an image in a stream can be read after loading the image.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGIndexedColors = {
    surface_testSavePNGIndexedColors, "surface_testSavePNGIndexedColors", "Tests that saving indexed surfaces as PNG doesn't change the colors.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGColorkey = {
    surface_testSavePNGColorkey, "surface_testSavePNGColorkey", "Tests that surfaces with a colorkey are saved as PNG with transparent pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGRLE = {
    surface_testSavePNGRLE, "surface_testSavePNGRLE", "Tests saving surfaces as PNG that have been RLE encoded by a blit.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGLargeSize = {
    surface_testSavePNGLargeSize, "surface_testSavePNGLargeSize", "Tests saving surfaces as PNG that are larger than 65535 pixels in one direction.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitZeroSource = {
    surface_testBlitZeroSource, "surface_testBlitZeroSource", "Tests blitting from a zero sized source rectangle", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlit = {
    surface_testBlit, "surface_testBlit", "Tests basic blitting.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitTiled = {
    surface_testBlitTiled, "surface_testBlitTiled", "Tests tiled blitting.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledClippedRLE = {
    surface_testBlitScaledClippedRLE, "surface_testBlitScaledClippedRLE", "Tests clipped scaled blitting from an RLE encoded surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledClippedSelf = {
    surface_testBlitScaledClippedSelf, "surface_testBlitScaledClippedSelf", "Tests clipped scaled blitting within a surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledLinearColorkey = {
    surface_testBlitScaledLinearColorkey, "surface_testBlitScaledLinearColorkey", "Tests linear scaled blitting with a colorkey.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledBitmapBlendMode = {
    surface_testBlitScaledBitmapBlendMode, "surface_testBlitScaledBitmapBlendMode", "Tests blend modes of scaled blits from bitmap formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledClippedBitmap = {
    surface_testBlitScaledClippedBitmap, "surface_testBlitScaledClippedBitmap", "Tests clipped scaled blitting from bitmap formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledClippedYUV = {
    surface_testBlitScaledClippedYUV, "surface_testBlitScaledClippedYUV", "Tests clipped scaled blitting from YUV formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledBitmapAlphaMod = {
    surface_testBlitScaledBitmapAlphaMod, "surface_testBlitScaledBitmapAlphaMod", "Tests alpha mod of scaled blits from bitmap formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledLargeSourceRect = {
    surface_testBlitScaledLargeSourceRect, "surface_testBlitScaledLargeSourceRect", "Tests scaled blitting with a very large source rectangle.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertColorkeyOutsidePalette = {
    surface_testConvertColorkeyOutsidePalette, "surface_testConvertColorkeyOutsidePalette", "Tests converting a surface with a colorkey outside of its palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertColorkeyIndexed = {
    surface_testConvertColorkeyIndexed, "surface_testConvertColorkeyIndexed", "Tests converting the colorkey of surfaces with a palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertKeepsPalette = {
    surface_testConvertKeepsPalette, "surface_testConvertKeepsPalette", "Tests that converting a surface doesn't change its palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertEmpty = {
    surface_testConvertEmpty, "surface_testConvertEmpty", "Test converting empty surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertToPaletteOutOfMemory = {
    surface_testConvertToPaletteOutOfMemory, "surface_testConvertToPaletteOutOfMemory", "Tests converting to a format with a palette without enough memory.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertPaletteAllocationFailure = {
    surface_testConvertPaletteAllocationFailure, "surface_testConvertPaletteAllocationFailure", "Tests that converted surfaces have a palette if memory runs out.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertColorProperties = {
    surface_testConvertColorProperties, "surface_testConvertColorProperties", "Tests converting surfaces with additional color properties.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitTiledEmptySource = {
    surface_testBlitTiledEmptySource, "surface_testBlitTiledEmptySource", "Tests tiled blitting from an empty surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitTiledSmallRemainder = {
    surface_testBlitTiledSmallRemainder, "surface_testBlitTiledSmallRemainder", "Tests scaled tiled blitting with a very small partial tile.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlit9Grid = {
    surface_testBlit9Grid, "surface_testBlit9Grid", "Tests 9-grid blitting.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitMultiple = {
    surface_testBlitMultiple, "surface_testBlitMultiple", "Tests blitting between multiple surfaces of the same format.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLoadFailure = {
    surface_testLoadFailure, "surface_testLoadFailure", "Tests sprite loading. A failure case.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertPixelsBitmap = {
    surface_testConvertPixelsBitmap, "surface_testConvertPixelsBitmap", "Tests copying pixels with less than 8 bits.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestClearBitmap = {
    surface_testClearBitmap, "surface_testClearBitmap", "Tests clearing surfaces with less than 8 bits per pixel.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestWriteBitmapPixel = {
    surface_testWriteBitmapPixel, "surface_testWriteBitmapPixel", "Tests writing single pixels with less than 8 bits.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertPixelsBlock = {
    surface_testConvertPixelsBlock, "surface_testConvertPixelsBlock", "Tests copying a block of pixels between images.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestNULLPixels = {
    surface_testSurfaceNULLPixels, "surface_testSurfaceNULLPixels", "Tests surface operations with NULL pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitTiledNULLPixels = {
    surface_testBlitTiledNULLPixels, "surface_testBlitTiledNULLPixels", "Tests tiled blitting with NULL pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEPixels = {
    surface_testSurfaceRLEPixels, "surface_testSurfaceRLEPixels", "Tests surface operations with RLE surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSurfaceConversion = {
    surface_testSurfaceConversion, "surface_testSurfaceConversion", "Tests surface conversion.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestCompleteSurfaceConversion = {
    surface_testCompleteSurfaceConversion, "surface_testCompleteSurfaceConversion", "Tests surface conversion across all pixel formats", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertColorkeyWideFormat = {
    surface_testConvertColorkeyWideFormat, "surface_testConvertColorkeyWideFormat", "Tests converting surfaces with a colorkey to formats with more than 4 bytes per pixel.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitChangedColorspace = {
    surface_testBlitChangedColorspace, "surface_testBlitChangedColorspace", "Tests blitting after the colorspace of a surface was changed.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestCreateYUVHuge = {
    surface_testCreateYUVHuge, "surface_testCreateYUVHuge", "Tests creating YUV surfaces that are too large.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVClamp = {
    surface_testConvertYUVClamp, "surface_testConvertYUVClamp", "Tests converting YUV pixels with colors outside of the RGB range.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVClampWide = {
    surface_testConvertYUVClampWide, "surface_testConvertYUVClampWide", "Tests converting wide YUV images with colors outside of the RGB range.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVEmpty = {
    surface_testConvertYUVEmpty, "surface_testConvertYUVEmpty", "Tests converting blocks of YUV pixels without a width or height.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVOddPitch = {
    surface_testConvertYUVOddPitch, "surface_testConvertYUVOddPitch", "Tests converting parts of YUV images with an odd pitch.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVUnalignedPitch = {
    surface_testConvertYUVUnalignedPitch, "surface_testConvertYUVUnalignedPitch", "Tests converting YUV formats with 16-bit samples if the pitch isn't a multiple of the sample size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertPackedYUVOddWidth = {
    surface_testConvertPackedYUVOddWidth, "surface_testConvertPackedYUVOddWidth", "Tests converting packed YUV pixels with an odd width to planar formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVUnsupported = {
    surface_testConvertYUVUnsupported, "surface_testConvertYUVUnsupported", "Tests converting between YUV formats with 8 and 16 bits.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitColorMod = {
    surface_testBlitColorMod, "surface_testBlitColorMod", "Tests some blitting routines with color mod.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitAlphaMod = {
    surface_testBlitAlphaMod, "surface_testBlitAlphaMod", "Tests some blitting routines with alpha mod.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitAlphaModDestinationAlpha = {
    surface_testBlitAlphaModDestinationAlpha, "surface_testBlitAlphaModDestinationAlpha", "Tests the alpha channel of the destination after blending with alpha mod.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitAlphaModUnusedBit = {
    surface_testBlitAlphaModUnusedBit, "surface_testBlitAlphaModUnusedBit", "Tests blending 15-bit pixels with alpha mod if the unused bit is set.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitAlphaMod16Bit = {
    surface_testBlitAlphaMod16Bit, "surface_testBlitAlphaMod16Bit", "Tests blending 16-bit pixels with an alpha mod of 128.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendBlend = {
    surface_testBlitBlendBlend, "surface_testBlitBlendBlend", "Tests blitting routines with blend blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendPremultiplied = {
    surface_testBlitBlendPremultiplied, "surface_testBlitBlendPremultiplied", "Tests blitting routines with premultiplied blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendAdd = {
    surface_testBlitBlendAdd, "surface_testBlitBlendAdd", "Tests blitting routines with add blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendAddPremultiplied = {
    surface_testBlitBlendAddPremultiplied, "surface_testBlitBlendAddPremultiplied", "Tests blitting routines with premultiplied add blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendMod = {
    surface_testBlitBlendMod, "surface_testBlitBlendMod", "Tests blitting routines with mod blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendMul = {
    surface_testBlitBlendMul, "surface_testBlitBlendMul", "Tests blitting routines with mul blending mode.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendWideFormat = {
    surface_testBlitBlendWideFormat, "surface_testBlitBlendWideFormat", "Tests all blend modes with wide pixel formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitColorkeyToPalette = {
    surface_testBlitColorkeyToPalette, "surface_testBlitColorkeyToPalette", "Tests blitting with a color key to a surface with a palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitIndex8Colorkey = {
    surface_testBlitIndex8Colorkey, "surface_testBlitIndex8Colorkey", "Tests blitting INDEX8 surfaces with a color key.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitColorkeyWideFormat = {
    surface_testBlitColorkeyWideFormat, "surface_testBlitColorkeyWideFormat", "Tests blitting with a color key to wide formats and other colorspaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitIndexOutsidePalette = {
    surface_testBlitIndexOutsidePalette, "surface_testBlitIndexOutsidePalette", "Tests blitting pixels with an index outside of the palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendIndexOutsidePalette = {
    surface_testBlitBlendIndexOutsidePalette, "surface_testBlitBlendIndexOutsidePalette", "Tests blending pixels with an index outside of the palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitMissingPalette = {
    surface_testBlitMissingPalette, "surface_testBlitMissingPalette", "Tests blitting INDEX8 surfaces without a palette if the colorspace is converted.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendToPalette = {
    surface_testBlitBlendToPalette, "surface_testBlitBlendToPalette", "Tests blending to a surface with a palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBlendColorkeyToPalette = {
    surface_testBlitBlendColorkeyToPalette, "surface_testBlitBlendColorkeyToPalette", "Tests blending with a color key to a surface with a palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBitmap = {
    surface_testBlitBitmap, "surface_testBlitBitmap", "Tests blitting routines with bitmap surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBitmapRows = {
    surface_testBlitBitmapRows, "surface_testBlitBitmapRows", "Tests blitting parts of bitmap surfaces with several rows.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBitmapDeepColor = {
    surface_testBlitBitmapDeepColor, "surface_testBlitBitmapDeepColor", "Tests blitting bitmap surfaces to formats with more than 8 bits per channel and to other colorspaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBitmapSmallPalette = {
    surface_testBlitBitmapSmallPalette, "surface_testBlitBitmapSmallPalette", "Tests blitting bitmaps with an index outside of the palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitBitmapPaletteAlpha = {
    surface_testBlitBitmapPaletteAlpha, "surface_testBlitBitmapPaletteAlpha", "Tests blending bitmaps with a translucent palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitIndex8To10Bit = {
    surface_testBlitIndex8To10Bit, "surface_testBlitIndex8To10Bit", "Tests blitting surfaces with a palette to 10-bit formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitInvalid = {
    surface_testBlitInvalid, "surface_testBlitInvalid", "Tests blitting routines with invalid surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitYUV = {
    surface_testBlitYUV, "surface_testBlitYUV", "Tests blitting YUV surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitsWithBadCoordinates = {
    surface_testBlitsWithBadCoordinates, "surface_testBlitsWithBadCoordinates", "Test blitting routines with bad coordinates.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestOverflow = {
    surface_testOverflow, "surface_testOverflow", "Test overflow detection.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestCreatePitchOverflow = {
    surface_testCreatePitchOverflow, "surface_testCreatePitchOverflow", "Tests creating surfaces with rows that are too long.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSetGetClipRect = {
    surface_testSetGetSurfaceClipRect, "surface_testSetGetSurfaceClipRect", "Test SDL_(Set|Get)SurfaceClipRect.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLargeClipRect = {
    surface_testLargeClipRect, "surface_testLargeClipRect", "Tests clip rectangles with very large values.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLargeRects = {
    surface_testLargeRects, "surface_testLargeRects", "Tests rectangles that are a lot larger than the surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFlip = {
    surface_testFlip, "surface_testFlip", "Test surface flipping.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFlipView = {
    surface_testFlipView, "surface_testFlipView", "Test flipping surfaces that are a part of a larger image.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFlipYUV = {
    surface_testFlipYUV, "surface_testFlipYUV", "Test flipping YUV surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFlipRLE = {
    surface_testFlipRLE, "surface_testFlipRLE", "Test flipping RLE encoded surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFillRLE = {
    surface_testFillRLE, "surface_testFillRLE", "Test filling RLE encoded surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEAlphaMod10Bit = {
    surface_testRLEAlphaMod10Bit, "surface_testRLEAlphaMod10Bit", "Test blitting 10-bit surfaces with a colorkey, an alpha mod and RLE.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEHugeSurface = {
    surface_testRLEHugeSurface, "surface_testRLEHugeSurface", "Test the size of the RLE data for very large surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEColorkeyIndexed = {
    surface_testRLEColorkeyIndexed, "surface_testRLEColorkeyIndexed", "Test blitting surfaces with a palette, a colorkey and RLE.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEColorkeyChange = {
    surface_testRLEColorkeyChange, "surface_testRLEColorkeyChange", "Test changing the colorkey of RLE encoded surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEAlphaModNone = {
    surface_testRLEAlphaModNone, "surface_testRLEAlphaModNone", "Test copying RLE surfaces with an alpha mod.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEAlphaMod8Bit = {
    surface_testRLEAlphaMod8Bit, "surface_testRLEAlphaMod8Bit", "Test blending RGB332 RLE surfaces with an alpha mod.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEDestinationAlpha = {
    surface_testRLEDestinationAlpha, "surface_testRLEDestinationAlpha", "Test the destination alpha of blended RLE surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEColorspace = {
    surface_testRLEColorspace, "surface_testRLEColorspace", "Test blitting RLE surfaces to another colorspace.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEColorkeyBlend = {
    surface_testRLEColorkeyBlend, "surface_testRLEColorkeyBlend", "Test RLE surfaces with an alpha channel and a colorkey.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEColorkeyPaletteAlpha = {
    surface_testRLEColorkeyPaletteAlpha, "surface_testRLEColorkeyPaletteAlpha", "Test blending surfaces with a colorkey and a translucent palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLESameSurface = {
    surface_testRLESameSurface, "surface_testRLESameSurface", "Test blits within an RLE surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEUnusedBit = {
    surface_testRLEUnusedBit, "surface_testRLEUnusedBit", "Test blending RLE surfaces that have an unused bit set.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFillIndex4ClipRect = {
    surface_testFillIndex4ClipRect, "surface_testFillIndex4ClipRect", "Test filling surfaces with 4 bits per pixel and a clipping rectangle.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFillIndex4View = {
    surface_testFillIndex4View, "surface_testFillIndex4View", "Test filling a part of a larger image with 4 bits per pixel.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFlipLargePitch = {
    surface_testFlipLargePitch, "surface_testFlipLargePitch", "Test flipping a surface with more than 2 GB between the rows.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitScaledClippedLargePitch = {
    surface_testBlitScaledClippedLargePitch, "surface_testBlitScaledClippedLargePitch", "Tests clipped scaled blitting from surfaces with more than 2 GB.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSavePNGLargePitch = {
    surface_testSavePNGLargePitch, "surface_testSavePNGLargePitch", "Test saving a surface with more than 2 GB between the rows as PNG.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFillLargePitch = {
    surface_testFillLargePitch, "surface_testFillLargePitch", "Test filling pixels more than 2 GB after the start of a surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPixelAccessLargePitch = {
    surface_testPixelAccessLargePitch, "surface_testPixelAccessLargePitch", "Test accessing pixels more than 2 GB after the start of a surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSharedAlternateImage = {
    surface_testSharedAlternateImage, "surface_testSharedAlternateImage", "Tests copying surfaces with a shared alternate image on different threads.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestSharedPaletteReferences = {
    surface_testSharedPaletteReferences, "surface_testSharedPaletteReferences", "Tests using a palette for surfaces on different threads.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitLargePitch = {
    surface_testBlitLargePitch, "surface_testBlitLargePitch", "Test blitting pixels more than 2 GB after the start of a surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitUnalignedPitch = {
    surface_testBlitUnalignedPitch, "surface_testBlitUnalignedPitch", "Test blitting surfaces with a pitch that isn't a multiple of the pixel size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEUnalignedPitch = {
    surface_testRLEUnalignedPitch, "surface_testRLEUnalignedPitch", "Test RLE blits of surfaces with a pitch that isn't a multiple of the pixel size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestFillUnalignedPitch = {
    surface_testFillUnalignedPitch, "surface_testFillUnalignedPitch", "Test filling surfaces with a pitch that isn't a multiple of the pixel size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPalette = {
    surface_testPalette, "surface_testPalette", "Test surface palette operations.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPalettization = {
    surface_testPalettization, "surface_testPalettization", "Test surface palettization.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestClearSurface = {
    surface_testClearSurface, "surface_testClearSurface", "Test clear surface operations.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPremultiplyAlpha = {
    surface_testPremultiplyAlpha, "surface_testPremultiplyAlpha", "Test alpha premultiply operations.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchNearestPixelSizes = {
    surface_testStretchNearestPixelSizes, "surface_testStretchNearestPixelSizes", "Test stretching surfaces with 1 to 16 bytes per pixel.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchBitmap = {
    surface_testStretchBitmap, "surface_testStretchBitmap", "Test stretching surfaces with less than 8 bits per pixel.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchRects = {
    surface_testStretchRects, "surface_testStretchRects", "Test stretching with empty and invalid rectangles.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchNULLPixels = {
    surface_testStretchNULLPixels, "surface_testStretchNULLPixels", "Test stretching surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchToPartOfYUV = {
    surface_testStretchToPartOfYUV, "surface_testStretchToPartOfYUV", "Test stretching to a part of a YUV surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestStretchLargePitch = {
    surface_testStretchLargePitch, "surface_testStretchLargePitch", "Test stretching with more than 2 GB between the rows.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitColorspaceChange = {
    surface_testBlitColorspaceChange, "surface_testBlitColorspaceChange", "Test blitting after the colorspace of a surface changed.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitNewPaletteSameAddress = {
    surface_testBlitNewPaletteSameAddress, "surface_testBlitNewPaletteSameAddress", "Test blitting to a new palette with the address of a destroyed palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestReleaseSharedPalette = {
    surface_testReleaseSharedPalette, "surface_testReleaseSharedPalette", "Test removing a palette from surfaces on different threads.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateLine = {
    surface_testRotateLine, "surface_testRotateLine", "Test rotating surfaces that are one pixel wide or high.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateColorspace = {
    surface_testRotateColorspace, "surface_testRotateColorspace", "Test the colorspace of rotated surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateClipRect = {
    surface_testRotateClipRect, "surface_testRotateClipRect", "Test the clipping rectangle of rotated surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateLargePitch = {
    surface_testRotateLargePitch, "surface_testRotateLargePitch", "Test rotating with more than 2 GB between the rows.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateUnalignedPitch = {
    surface_testRotateUnalignedPitch, "surface_testRotateUnalignedPitch", "Test rotating surfaces with a pitch that isn't a multiple of the pixel size.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScale = {
    surface_testScale, "surface_testScale", "Test scaling operations.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleWithoutPalette = {
    surface_testScaleWithoutPalette, "surface_testScaleWithoutPalette", "Tests scaling surfaces with palette indices, but without a palette.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleColorkey = {
    surface_testScaleColorkey, "surface_testScaleColorkey", "Test scaling surfaces with a colorkey.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleNULLPixels = {
    surface_testScaleNULLPixels, "surface_testScaleNULLPixels", "Test scaling surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleHugeSize = {
    surface_testScaleHugeSize, "surface_testScaleHugeSize", "Test linear scaling with huge sizes.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateNULLPixels = {
    surface_testRotateNULLPixels, "surface_testRotateNULLPixels", "Test rotating surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateProperty = {
    surface_testRotateProperty, "surface_testRotateProperty", "Test the rotation property of rotated surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateManyTurns = {
    surface_testRotateManyTurns, "surface_testRotateManyTurns", "Tests rotating a surface by many turns.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateMultiply = {
    surface_testRotateMultiply, "surface_testRotateMultiply", "Tests rotating surfaces with multiplying blend modes.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateBlitSettings = {
    surface_testRotateBlitSettings, "surface_testRotateBlitSettings", "Tests that rotated surfaces keep their blend mode and modulation.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRotateColorkey = {
    surface_testRotateColorkey, "surface_testRotateColorkey", "Test rotating surfaces with a colorkey.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestDuplicateIdentical = {
    surface_testDuplicateIdentical, "surface_testDuplicateIdentical", "Test that a duplicate is identical to the original surface.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPixelColorspace = {
    surface_testPixelColorspace, "surface_testPixelColorspace", "Test reading and writing pixels with different colorspaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestPixelColorspaceIndexed = {
    surface_testPixelColorspaceIndexed, "surface_testPixelColorspaceIndexed", "Test reading and writing pixels of indexed surfaces with different colorspaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestBlitToIndexedColorspace = {
    surface_testBlitToIndexedColorspace, "surface_testBlitToIndexedColorspace", "Test blitting to indexed surfaces with different colorspaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestRLEPixelAccess = {
    surface_testRLEPixelAccess, "surface_testRLEPixelAccess", "Test pixel access functions with RLE encoded surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestLockedNULLPixels = {
    surface_testLockedNULLPixels, "surface_testLockedNULLPixels", "Test converting, scaling and rotating locked surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertColorkeyNULLPixels = {
    surface_testConvertColorkeyNULLPixels, "surface_testConvertColorkeyNULLPixels", "Test converting surfaces with a colorkey but without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertUnusedPalette = {
    surface_testConvertUnusedPalette, "surface_testConvertUnusedPalette", "Test conversions with a palette for a format that has none.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertLargePalette = {
    surface_testConvertLargePalette, "surface_testConvertLargePalette", "Test conversions with a palette that is too large.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertWhitePoint = {
    surface_testConvertWhitePoint, "surface_testConvertWhitePoint", "Test the SDR white point of converted surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleLinearColorkey = {
    surface_testScaleLinearColorkey, "surface_testScaleLinearColorkey", "Test linear scaling of surfaces with a colorkey.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertYUVNoPixels = {
    surface_testConvertYUVNoPixels, "surface_testConvertYUVNoPixels", "Test YUV conversions of surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestScaleNULLPixelsSettings = {
    surface_testScaleNULLPixelsSettings, "surface_testScaleNULLPixelsSettings", "Test that scaling keeps the settings of surfaces without pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTest16BitTo32Bit = {
    surface_test16BitTo32Bit, "surface_test16BitTo32Bit", "Test conversion from 16-bit to 32-bit pixels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTest16BitTo32BitNarrow = {
    surface_test16BitTo32BitNarrow, "surface_test16BitTo32BitNarrow", "Test conversion from 16-bit to 32-bit pixels for narrow surfaces.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestConvertUnalignedSwizzle = {
    surface_testConvertUnalignedSwizzle, "surface_testConvertUnalignedSwizzle", "Test unaligned 8888 and 24-bit pixel swizzle conversions across vector and tail lengths.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestExceedsSystemRAM = {
    surface_testExceedsSystemRAM, "surface_testExceedsSystemRAM", "Test huge surface allocations exceeding physical RAM fail gracefully with OOM.", TEST_ENABLED
};

static int SDLCALL surface_testYUVColorspaceConversion(void *arg)
{
    SDL_Colorspace colorspaces[] = {
        SDL_COLORSPACE_BT601_LIMITED, SDL_COLORSPACE_BT709_LIMITED, SDL_COLORSPACE_JPEG
    };
    SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12
    };
    SDL_Surface *rgb, *yuy2, *yuv, *expected, *actual;
    SDL_Colorspace colorspace;
    SDL_PixelFormat format;
    size_t i, j;
    int ret;

    // Use a solid color so chroma subsampling doesn't affect the result
    rgb = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_RGB24);
    SDLTest_AssertCheck(rgb != NULL, "SDL_CreateSurface()");
    ret = SDL_FillSurfaceRect(rgb, NULL, SDL_MapSurfaceRGB(rgb, 200, 50, 100));
    SDLTest_AssertCheck(ret == true, "SDL_FillSurfaceRect()");

    for (i = 0; i < SDL_arraysize(colorspaces); ++i) {
        colorspace = colorspaces[i];

        yuy2 = SDL_ConvertSurfaceAndColorspace(rgb, SDL_PIXELFORMAT_YUY2, NULL, colorspace, 0);
        SDLTest_AssertCheck(yuy2 != NULL, "SDL_ConvertSurfaceAndColorspace()");
        expected = SDL_ConvertSurface(yuy2, SDL_PIXELFORMAT_RGB24);
        SDLTest_AssertCheck(expected != NULL, "SDL_ConvertSurface()");

        for (j = 0; j < SDL_arraysize(formats); ++j) {
            format = formats[j];

            SDLTest_Log("Checking conversion from SDL_PIXELFORMAT_YUY2 to %s with colorspace 0x%.8x", SDL_GetPixelFormatName(format), colorspace);
            yuv = SDL_ConvertSurface(yuy2, format);
            SDLTest_AssertCheck(yuv != NULL, "SDL_ConvertSurface(), expected: non-NULL, got: %s", yuv ? "non-NULL" : SDL_GetError());
            SDLTest_AssertCheck(SDL_GetSurfaceColorspace(yuv) == colorspace, "Validate colorspace, expected: 0x%.8x, got: 0x%.8x", colorspace, SDL_GetSurfaceColorspace(yuv));
            actual = SDL_ConvertSurface(yuv, SDL_PIXELFORMAT_RGB24);
            ret = SDLTest_CompareSurfaces(actual, expected, 0);
            SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);
            SDL_DestroySurface(actual);
            SDL_DestroySurface(yuv);
        }
        SDL_DestroySurface(expected);
        SDL_DestroySurface(yuy2);
    }
    SDL_DestroySurface(rgb);

    return TEST_COMPLETED;
}

static const SDLTest_TestCaseReference surfaceTestIntermediateFormatPromotion = {
    surface_testIntermediateFormatPromotion, "surface_testIntermediateFormatPromotion", "Test intermediate surface format promotion across premultiply, rotate, scaled bitmap blit, and YUV conversion.", TEST_ENABLED
};

static const SDLTest_TestCaseReference surfaceTestYUVColorspaceConversion = {
    surface_testYUVColorspaceConversion, "surface_testYUVColorspaceConversion", "Test that converting between YUV formats preserves the colorspace.", TEST_ENABLED
};

/* Sequence of Surface test cases */
static const SDLTest_TestCaseReference *surfaceTests[] = {
    &surfaceTestInvalidFormat,
    &surfaceTestSaveLoad,
    &surfaceTestIndex8SaveLoad,
    &surfaceTestIndex4SaveLoad,
    &surfaceTestIndex1SaveLoad,
    &surfaceTestLoadBMPRLEUnsetPixels,
    &surfaceTestLoadBMPHuge,
    &surfaceTestLoadBMPRLE,
    &surfaceTestLoadBMPRLEBitDepth,
    &surfaceTestSaveBMPWriteError,
    &surfaceTestSaveBMPCloseIO,
    &surfaceTestSaveBMPNULLPixels,
    &surfaceTestSaveBMPOpenError,
    &surfaceTestSaveBMPImageSize,
    &surfaceTestSaveBMPHuge,
    &surfaceTestLoadBMPTruncated,
    &surfaceTestConvertMJPGToPacked,
    &surfaceTestConvertMJPGWidth,
    &surfaceTestConvertMJPGSubsampling,
    &surfaceTestConvertMJPGColorTransform,
    &surfaceTestConvertMJPGOddPitch,
    &surfaceTestLoadJPGReadError,
    &surfaceTestLoadJPGProgressive,
    &surfaceTestSavePNGWriteError,
    &surfaceTestLoadPNGSmallPalette,
    &surfaceTestLoadPNGStreamPosition,
    &surfaceTestSavePNGIndexedColors,
    &surfaceTestSavePNGColorkey,
    &surfaceTestSavePNGRLE,
    &surfaceTestSavePNGLargeSize,
    &surfaceTestBlitZeroSource,
    &surfaceTestBlit,
    &surfaceTestBlitTiled,
    &surfaceTestBlitScaledClippedRLE,
    &surfaceTestBlitScaledClippedSelf,
    &surfaceTestBlitScaledLinearColorkey,
    &surfaceTestBlitScaledBitmapBlendMode,
    &surfaceTestBlitScaledClippedBitmap,
    &surfaceTestBlitScaledClippedYUV,
    &surfaceTestBlitScaledBitmapAlphaMod,
    &surfaceTestBlitScaledLargeSourceRect,
    &surfaceTestBlitTiledEmptySource,
    &surfaceTestBlitTiledSmallRemainder,
    &surfaceTestBlit9Grid,
    &surfaceTestBlitMultiple,
    &surfaceTestLoadFailure,
    &surfaceTestConvertPixelsBitmap,
    &surfaceTestClearBitmap,
    &surfaceTestWriteBitmapPixel,
    &surfaceTestConvertPixelsBlock,
    &surfaceTestNULLPixels,
    &surfaceTestBlitTiledNULLPixels,
    &surfaceTestRLEPixels,
    &surfaceTestSurfaceConversion,
    &surfaceTestCompleteSurfaceConversion,
    &surfaceTestConvertColorkeyWideFormat,
    &surfaceTestBlitChangedColorspace,
    &surfaceTestConvertColorkeyOutsidePalette,
    &surfaceTestConvertColorkeyIndexed,
    &surfaceTestConvertKeepsPalette,
    &surfaceTestConvertEmpty,
    &surfaceTestConvertToPaletteOutOfMemory,
    &surfaceTestConvertPaletteAllocationFailure,
    &surfaceTestConvertColorProperties,
    &surfaceTestCreateYUVHuge,
    &surfaceTestConvertYUVClamp,
    &surfaceTestConvertYUVClampWide,
    &surfaceTestConvertYUVEmpty,
    &surfaceTestConvertYUVOddPitch,
    &surfaceTestConvertYUVUnalignedPitch,
    &surfaceTestConvertPackedYUVOddWidth,
    &surfaceTestConvertYUVUnsupported,
    &surfaceTestBlitColorMod,
    &surfaceTestBlitAlphaMod,
    &surfaceTestBlitAlphaModDestinationAlpha,
    &surfaceTestBlitAlphaModUnusedBit,
    &surfaceTestBlitAlphaMod16Bit,
    &surfaceTestBlitBlendBlend,
    &surfaceTestBlitBlendPremultiplied,
    &surfaceTestBlitBlendAdd,
    &surfaceTestBlitBlendAddPremultiplied,
    &surfaceTestBlitBlendMod,
    &surfaceTestBlitBlendMul,
    &surfaceTestBlitBlendWideFormat,
    &surfaceTestBlitColorkeyToPalette,
    &surfaceTestBlitIndex8Colorkey,
    &surfaceTestBlitColorkeyWideFormat,
    &surfaceTestBlitIndexOutsidePalette,
    &surfaceTestBlitBlendIndexOutsidePalette,
    &surfaceTestBlitMissingPalette,
    &surfaceTestBlitBlendToPalette,
    &surfaceTestBlitBlendColorkeyToPalette,
    &surfaceTestBlitBitmap,
    &surfaceTestBlitBitmapRows,
    &surfaceTestBlitBitmapDeepColor,
    &surfaceTestBlitBitmapSmallPalette,
    &surfaceTestBlitBitmapPaletteAlpha,
    &surfaceTestBlitIndex8To10Bit,
    &surfaceTestBlitInvalid,
    &surfaceTestBlitYUV,
    &surfaceTestBlitsWithBadCoordinates,
    &surfaceTestOverflow,
    &surfaceTestCreatePitchOverflow,
    &surfaceTestSetGetClipRect,
    &surfaceTestLargeClipRect,
    &surfaceTestLargeRects,
    &surfaceTestFlip,
    &surfaceTestFlipView,
    &surfaceTestFlipYUV,
    &surfaceTestFlipRLE,
    &surfaceTestFillRLE,
    &surfaceTestRLEAlphaMod10Bit,
    &surfaceTestRLEHugeSurface,
    &surfaceTestRLEColorkeyIndexed,
    &surfaceTestRLEColorkeyChange,
    &surfaceTestRLEAlphaModNone,
    &surfaceTestRLEAlphaMod8Bit,
    &surfaceTestRLEDestinationAlpha,
    &surfaceTestRLEColorspace,
    &surfaceTestRLEColorkeyBlend,
    &surfaceTestRLEColorkeyPaletteAlpha,
    &surfaceTestRLESameSurface,
    &surfaceTestRLEUnusedBit,
    &surfaceTestFillIndex4ClipRect,
    &surfaceTestFillIndex4View,
    &surfaceTestFlipLargePitch,
    &surfaceTestBlitScaledClippedLargePitch,
    &surfaceTestFillLargePitch,
    &surfaceTestPixelAccessLargePitch,
    &surfaceTestSharedAlternateImage,
    &surfaceTestSharedPaletteReferences,
    &surfaceTestBlitLargePitch,
    &surfaceTestBlitUnalignedPitch,
    &surfaceTestRLEUnalignedPitch,
    &surfaceTestFillUnalignedPitch,
    &surfaceTestSavePNGLargePitch,
    &surfaceTestPalette,
    &surfaceTestPalettization,
    &surfaceTestClearSurface,
    &surfaceTestPremultiplyAlpha,
    &surfaceTestStretchNearestPixelSizes,
    &surfaceTestStretchBitmap,
    &surfaceTestStretchRects,
    &surfaceTestStretchNULLPixels,
    &surfaceTestStretchToPartOfYUV,
    &surfaceTestStretchLargePitch,
    &surfaceTestBlitColorspaceChange,
    &surfaceTestBlitNewPaletteSameAddress,
    &surfaceTestReleaseSharedPalette,
    &surfaceTestRotateLine,
    &surfaceTestRotateColorspace,
    &surfaceTestRotateClipRect,
    &surfaceTestRotateLargePitch,
    &surfaceTestRotateUnalignedPitch,
    &surfaceTestScale,
    &surfaceTestScaleWithoutPalette,
    &surfaceTestScaleColorkey,
    &surfaceTestScaleNULLPixels,
    &surfaceTestScaleHugeSize,
    &surfaceTestRotateNULLPixels,
    &surfaceTestRotateProperty,
    &surfaceTestRotateManyTurns,
    &surfaceTestRotateMultiply,
    &surfaceTestRotateBlitSettings,
    &surfaceTestRotateColorkey,
    &surfaceTestDuplicateIdentical,
    &surfaceTestPixelColorspace,
    &surfaceTestPixelColorspaceIndexed,
    &surfaceTestBlitToIndexedColorspace,
    &surfaceTestRLEPixelAccess,
    &surfaceTestLockedNULLPixels,
    &surfaceTestConvertColorkeyNULLPixels,
    &surfaceTestConvertUnusedPalette,
    &surfaceTestConvertLargePalette,
    &surfaceTestConvertWhitePoint,
    &surfaceTestScaleLinearColorkey,
    &surfaceTestConvertYUVNoPixels,
    &surfaceTestScaleNULLPixelsSettings,
    &surfaceTest16BitTo32Bit,
    &surfaceTest16BitTo32BitNarrow,
    &surfaceTestConvertUnalignedSwizzle,
    &surfaceTestExceedsSystemRAM,
    &surfaceTestIntermediateFormatPromotion,
    &surfaceTestYUVColorspaceConversion,
    NULL
};

/* Surface test suite (global) */
SDLTest_TestSuiteReference surfaceTestSuite = {
    "Surface",
    surfaceSetUp,
    surfaceTests,
    surfaceTearDown

};
