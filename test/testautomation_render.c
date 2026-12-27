/**
 * Original code: automated SDL platform test written by Edgar Simo "bobbens"
 * Extended and extensively updated by aschiffler at ferzkopp dot net
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_images.h"
#include "testautomation_memory.h"
#include "testautomation_suites.h"

/* ================= Test Case Implementation ================== */

#define TESTRENDER_WINDOW_W 320
#define TESTRENDER_WINDOW_H 240
#define TESTRENDER_SCREEN_W 80
#define TESTRENDER_SCREEN_H 60


#define RENDER_COMPARE_FORMAT SDL_PIXELFORMAT_ARGB8888
#define RENDER_COLOR_CLEAR  0xFF000000
#define RENDER_COLOR_GREEN  0xFF00FF00

#define ALLOWABLE_ERROR_OPAQUE  0
#define ALLOWABLE_ERROR_BLENDED 0

#define CHECK_FUNC(FUNC, PARAMS)    \
{                                   \
    bool result = FUNC PARAMS;  \
    if (!result) {                  \
        SDLTest_AssertCheck(result, "Validate result from %s, expected: true, got: false, %s", #FUNC, SDL_GetError()); \
    }                               \
}

/* Test window and renderer */
static SDL_Window *window = NULL;
static SDL_Renderer *renderer = NULL;

/* Prototypes for helper functions */

static int clearScreen(void);
static void compare(SDL_Surface *reference, int allowable_error);
static void compare2x(SDL_Surface *reference, int allowable_error);
static SDL_Texture *loadTestFace(void);
static bool isSupported(int code);
static bool hasDrawColor(void);

/**
 * Create software renderer for tests
 */
static void SDLCALL InitCreateRenderer(void **arg)
{
    const char *renderer_name = NULL;
    renderer = NULL;
    window = SDL_CreateWindow("render_testCreateRenderer", TESTRENDER_WINDOW_W, TESTRENDER_WINDOW_H, 0);
    SDLTest_AssertPass("SDL_CreateWindow()");
    SDLTest_AssertCheck(window != NULL, "Check SDL_CreateWindow result");
    if (window == NULL) {
        return;
    }

    renderer = SDL_CreateRenderer(window, renderer_name);
    SDLTest_AssertPass("SDL_CreateRenderer()");
    SDLTest_AssertCheck(renderer != NULL, "Check SDL_CreateRenderer result: %s", renderer != NULL ? "success" : SDL_GetError());
    if (renderer == NULL) {
        SDL_DestroyWindow(window);
        return;
    }
}

/**
 * Destroy renderer for tests
 */
static void SDLCALL CleanupDestroyRenderer(void *arg)
{
    if (renderer) {
        SDL_DestroyRenderer(renderer);
        renderer = NULL;
        SDLTest_AssertPass("SDL_DestroyRenderer()");
    }

    if (window) {
        SDL_DestroyWindow(window);
        window = NULL;
        SDLTest_AssertPass("SDL_DestroyWindow");
    }
}

/**
 * Tests call to SDL_GetNumRenderDrivers
 *
 * \sa SDL_GetNumRenderDrivers
 */
static int SDLCALL render_testGetNumRenderDrivers(void *arg)
{
    int n;
    n = SDL_GetNumRenderDrivers();
    SDLTest_AssertCheck(n >= 1, "Number of renderers >= 1, reported as %i", n);
    return TEST_COMPLETED;
}

/**
 * Tests the SDL primitives for rendering.
 *
 * \sa SDL_SetRenderDrawColor
 * \sa SDL_RenderFillRect
 * \sa SDL_RenderLine
 *
 */
static int SDLCALL render_testPrimitives(void *arg)
{
    int ret;
    int x, y;
    SDL_FRect rect;
    SDL_Surface *referenceSurface = NULL;
    int checkFailCount1;
    int checkFailCount2;

    /* Clear surface. */
    clearScreen();

    /* Need drawcolor or just skip test. */
    SDLTest_AssertCheck(hasDrawColor(), "hasDrawColor");

    /* Draw a rectangle. */
    rect.x = 40.0f;
    rect.y = 0.0f;
    rect.w = 40.0f;
    rect.h = 80.0f;
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 13, 73, 200, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, &rect))

    /* Draw a rectangle with negative width and height. */
    rect.x = 10.0f + 60.0f;
    rect.y = 10.0f + 40.0f;
    rect.w = -60.0f;
    rect.h = -40.0f;
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 200, 0, 100, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, &rect))

    /* Draw a rectangle with zero width and height. */
    rect.x = 10.0f;
    rect.y = 10.0f;
    rect.w = 0.0f;
    rect.h = 0.0f;
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 255, 0, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, &rect))

    /* Draw some points like so:
     * X.X.X.X..
     * .X.X.X.X.
     * X.X.X.X.. */
    checkFailCount1 = 0;
    checkFailCount2 = 0;
    for (y = 0; y < 3; y++) {
        for (x = y % 2; x < TESTRENDER_SCREEN_W; x += 2) {
            ret = SDL_SetRenderDrawColor(renderer, (Uint8)(x * y), (Uint8)(x * y / 2), (Uint8)(x * y / 3), SDL_ALPHA_OPAQUE);
            if (!ret) {
                checkFailCount1++;
            }

            ret = SDL_RenderPoint(renderer, (float)x, (float)y);
            if (!ret) {
                checkFailCount2++;
            }
        }
    }
    SDLTest_AssertCheck(checkFailCount1 == 0, "Validate results from calls to SDL_SetRenderDrawColor, expected: 0, got: %i", checkFailCount1);
    SDLTest_AssertCheck(checkFailCount2 == 0, "Validate results from calls to SDL_RenderPoint, expected: 0, got: %i", checkFailCount2);

    /* Draw some lines. */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderLine, (renderer, 0.0f, 30.0f, TESTRENDER_SCREEN_W, 30.0f))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 55, 55, 5, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderLine, (renderer, 40.0f, 30.0f, 40.0f, 60.0f))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 5, 105, 105, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderLine, (renderer, 0.0f, 0.0f, 29.0f, 29.0f))
    CHECK_FUNC(SDL_RenderLine, (renderer, 29.0f, 30.0f, 0.0f, 59.0f))
    CHECK_FUNC(SDL_RenderLine, (renderer, 79.0f, 0.0f, 50.0f, 29.0f))
    CHECK_FUNC(SDL_RenderLine, (renderer, 79.0f, 59.0f, 50.0f, 30.0f))

    /* See if it's the same. */
    referenceSurface = SDLTest_ImagePrimitives();
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Clean up. */
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;

    return TEST_COMPLETED;
}

/**
 * Tests the SDL primitives for rendering within a viewport.
 *
 * \sa SDL_SetRenderDrawColor
 * \sa SDL_RenderFillRect
 * \sa SDL_RenderLine
 *
 */
static int SDLCALL render_testPrimitivesWithViewport(void *arg)
{
    SDL_Rect viewport;
    SDL_Surface *surface;

    /* Clear surface. */
    clearScreen();

    viewport.x = 2;
    viewport.y = 2;
    viewport.w = 2;
    viewport.h = 2;
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, &viewport));

    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 255, 255, 255, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderLine, (renderer, 0.0f, 0.0f, 1.0f, 1.0f));

    viewport.x = 3;
    viewport.y = 3;
    viewport.w = 1;
    viewport.h = 1;
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, &viewport));

    surface = SDL_RenderReadPixels(renderer, NULL);
    if (surface) {
        Uint8 r, g, b, a;
        CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, 0, &r, &g, &b, &a));
        SDLTest_AssertCheck(r == 0xFF && g == 0xFF && b == 0xFF && a == 0xFF, "Validate diagonal line drawing with viewport, expected 0xFFFFFFFF, got 0x%.2x%.2x%.2x%.2x", r, g, b, a);
        SDL_DestroySurface(surface);
    } else {
        SDLTest_AssertCheck(surface != NULL, "Validate result from SDL_RenderReadPixels, got NULL, %s", SDL_GetError());
    }

    return TEST_COMPLETED;
}

/**
 * Tests some blitting routines.
 *
 * \sa SDL_RenderTexture
 * \sa SDL_DestroyTexture
 */
static int SDLCALL render_testBlit(void *arg)
{
    int ret;
    SDL_FRect rect;
    SDL_Texture *tface;
    SDL_Surface *referenceSurface = NULL;
    int i, j, ni, nj;
    int checkFailCount1;

    /* Clear surface. */
    clearScreen();

    /* Need drawcolor or just skip test. */
    SDLTest_AssertCheck(hasDrawColor(), "hasDrawColor)");

    /* Create face surface. */
    tface = loadTestFace();
    SDLTest_AssertCheck(tface != NULL, "Verify loadTestFace() result");
    if (tface == NULL) {
        return TEST_ABORTED;
    }

    /* Constant values. */
    rect.w = (float)tface->w;
    rect.h = (float)tface->h;
    ni = TESTRENDER_SCREEN_W - tface->w;
    nj = TESTRENDER_SCREEN_H - tface->h;

    /* Loop blit. */
    checkFailCount1 = 0;
    for (j = 0; j <= nj; j += 4) {
        for (i = 0; i <= ni; i += 4) {
            /* Blitting. */
            rect.x = (float)i;
            rect.y = (float)j;
            ret = SDL_RenderTexture(renderer, tface, NULL, &rect);
            if (!ret) {
                checkFailCount1++;
            }
        }
    }
    SDLTest_AssertCheck(checkFailCount1 == 0, "Validate results from calls to SDL_RenderTexture, expected: 0, got: %i", checkFailCount1);

    /* See if it's the same */
    referenceSurface = SDLTest_ImageBlit();
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Clean up. */
    SDL_DestroyTexture(tface);
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;

    return TEST_COMPLETED;
}

/**
 * Tests tiled blitting routines.
 */
static int SDLCALL render_testBlitTiled(void *arg)
{
    int ret;
    SDL_FRect rect;
    SDL_Texture *tface;
    SDL_Surface *referenceSurface = NULL;
    SDL_Surface *referenceSurface2x = NULL;

    /* Create face surface. */
    tface = loadTestFace();
    SDLTest_AssertCheck(tface != NULL, "Verify loadTestFace() result");
    if (tface == NULL) {
        return TEST_ABORTED;
    }
    SDL_SetTextureScaleMode(tface, SDL_SCALEMODE_NEAREST);  /* So 2x scaling is pixel perfect */

    /* Tiled blit - 1.0 scale */
    {
        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTextureTiled(renderer, tface, NULL, 1.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTextureTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        referenceSurface = SDLTest_ImageBlitTiled();
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Tiled blit - 2.0 scale */
    {
        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W * 2;
        rect.h = (float)TESTRENDER_SCREEN_H * 2;
        ret = SDL_RenderTextureTiled(renderer, tface, NULL, 2.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTextureTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        referenceSurface2x = SDL_CreateSurface(referenceSurface->w * 2, referenceSurface->h * 2, referenceSurface->format);
        SDL_BlitSurfaceScaled(referenceSurface, NULL, referenceSurface2x, NULL, SDL_SCALEMODE_NEAREST);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_BlitSurfaceScaled, expected: 0, got: %i", ret);
        compare2x(referenceSurface2x, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Clean up. */
    SDL_DestroyTexture(tface);
    SDL_DestroySurface(referenceSurface);
    SDL_DestroySurface(referenceSurface2x);
    referenceSurface = NULL;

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
static int SDLCALL render_testBlit9Grid(void *arg)
{
    SDL_Surface *referenceSurface = NULL;
    SDL_Surface *source = NULL;
    SDL_Texture *texture;
    int x, y;
    SDL_FRect rect;
    int ret = 0;

    /* Create source surface */
    source = SDL_CreateSurface(3, 3, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(source != NULL, "Verify source surface is not NULL");
    for (y = 0; y < 3; ++y) {
        for (x = 0; x < 3; ++x) {
            SDL_WriteSurfacePixel(source, x, y, (Uint8)((1 + x) * COLOR_SEPARATION), (Uint8)((1 + y) * COLOR_SEPARATION), 0, 255);
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, source);
    SDLTest_AssertCheck(texture != NULL, "Verify source texture is not NULL");
    ret = SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_SetTextureScaleMode, expected: true, got: %i", ret);

    /* 9-grid blit - 1.0 scale */
    {
        SDLTest_Log("9-grid blit - 1.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 1, 1, 1);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9Grid(renderer, texture, NULL, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9Grid, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* 9-grid blit - 2.0 scale */
    {
        SDLTest_Log("9-grid blit - 2.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 2, 2, 2);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9Grid(renderer, texture, NULL, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9Grid, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Clean up. */
    SDL_DestroySurface(source);
    SDL_DestroyTexture(texture);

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

    texture = SDL_CreateTextureFromSurface(renderer, source);
    SDLTest_AssertCheck(texture != NULL, "Verify source texture is not NULL");
    ret = SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_SetTextureScaleMode, expected: true, got: %i", ret);

    /* complex 9-grid blit - 1.0 scale */
    {
        SDLTest_Log("complex 9-grid blit - 1.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 2, 1, 2);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9Grid(renderer, texture, NULL, 1.0f, 2.0f, 1.0f, 2.0f, 1.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9Grid, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* complex 9-grid blit - 2.0 scale */
    {
        SDLTest_Log("complex 9-grid blit - 2.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 4, 2, 4);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9Grid(renderer, texture, NULL, 1.0f, 2.0f, 1.0f, 2.0f, 2.0f, &rect);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9Grid, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Clean up. */
    SDL_DestroySurface(referenceSurface);
    SDL_DestroySurface(source);
    SDL_DestroyTexture(texture);

    return TEST_COMPLETED;
}

/**
 *  Tests tiled 9-grid blitting.
 */
static int SDLCALL render_testBlit9GridTiled(void *arg)
{
    SDL_Surface *referenceSurface = NULL;
    SDL_Surface *source = NULL;
    SDL_Texture *texture;
    int x, y;
    SDL_FRect rect;
    int ret = 0;

    /* Create source surface */
    source = SDL_CreateSurface(3, 3, SDL_PIXELFORMAT_RGBA32);
    SDLTest_AssertCheck(source != NULL, "Verify source surface is not NULL");
    for (y = 0; y < 3; ++y) {
        for (x = 0; x < 3; ++x) {
            SDL_WriteSurfacePixel(source, x, y, (Uint8)((1 + x) * COLOR_SEPARATION), (Uint8)((1 + y) * COLOR_SEPARATION), 0, 255);
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, source);
    SDLTest_AssertCheck(texture != NULL, "Verify source texture is not NULL");
    ret = SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_SetTextureScaleMode, expected: true, got: %i", ret);

    /* Tiled 9-grid blit - 1.0 scale */
    {
        SDLTest_Log("tiled 9-grid blit - 1.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 1, 1, 1);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9GridTiled(renderer, texture, NULL, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, &rect, 1.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9GridTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Tiled 9-grid blit - 2.0 scale */
    {
        SDLTest_Log("tiled 9-grid blit - 2.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 2, 2, 2);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9GridTiled(renderer, texture, NULL, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f, &rect, 2.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9GridTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Clean up. */
    SDL_DestroySurface(source);
    SDL_DestroyTexture(texture);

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

    texture = SDL_CreateTextureFromSurface(renderer, source);
    SDLTest_AssertCheck(texture != NULL, "Verify source texture is not NULL");
    ret = SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_SetTextureScaleMode, expected: true, got: %i", ret);

    /* complex tiled 9-grid blit - 1.0 scale */
    {
        SDLTest_Log("complex tiled 9-grid blit - 1.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 1, 2, 1, 2);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9GridTiled(renderer, texture, NULL, 1.0f, 2.0f, 1.0f, 2.0f, 1.0f, &rect, 1.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9GridTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* complex tiled 9-grid blit - 2.0 scale */
    {
        SDLTest_Log("complex tiled 9-grid blit - 2.0 scale");
        /* Create reference surface */
        SDL_DestroySurface(referenceSurface);
        referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, SDL_PIXELFORMAT_RGBA32);
        SDLTest_AssertCheck(referenceSurface != NULL, "Verify reference surface is not NULL");
        Fill9GridReferenceSurface(referenceSurface, 2, 4, 2, 4);

        /* Clear surface. */
        clearScreen();

        /* Tiled blit. */
        rect.x = 0.0f;
        rect.y = 0.0f;
        rect.w = (float)TESTRENDER_SCREEN_W;
        rect.h = (float)TESTRENDER_SCREEN_H;
        ret = SDL_RenderTexture9GridTiled(renderer, texture, NULL, 1.0f, 2.0f, 1.0f, 2.0f, 2.0f, &rect, 2.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from call to SDL_RenderTexture9GridTiled, expected: true, got: %i", ret);

        /* See if it's the same */
        compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

        /* Make current */
        SDL_RenderPresent(renderer);
    }

    /* Clean up. */
    SDL_DestroySurface(referenceSurface);
    SDL_DestroySurface(source);
    SDL_DestroyTexture(texture);

    return TEST_COMPLETED;
}

/**
 * Blits doing color tests.
 *
 * \sa SDL_SetTextureColorMod
 * \sa SDL_RenderTexture
 * \sa SDL_DestroyTexture
 */
static int SDLCALL render_testBlitColor(void *arg)
{
    int ret;
    SDL_FRect rect;
    SDL_Texture *tface;
    SDL_Surface *referenceSurface = NULL;
    int i, j, ni, nj;
    int checkFailCount1;
    int checkFailCount2;

    /* Clear surface. */
    clearScreen();

    /* Create face surface. */
    tface = loadTestFace();
    SDLTest_AssertCheck(tface != NULL, "Verify loadTestFace() result");
    if (tface == NULL) {
        return TEST_ABORTED;
    }

    /* Constant values. */
    rect.w = (float)tface->w;
    rect.h = (float)tface->h;
    ni = TESTRENDER_SCREEN_W - tface->w;
    nj = TESTRENDER_SCREEN_H - tface->h;

    /* Test blitting with color mod. */
    checkFailCount1 = 0;
    checkFailCount2 = 0;
    for (j = 0; j <= nj; j += 4) {
        for (i = 0; i <= ni; i += 4) {
            /* Set color mod. */
            ret = SDL_SetTextureColorMod(tface, (Uint8)((255 / nj) * j), (Uint8)((255 / ni) * i), (Uint8)((255 / nj) * j));
            if (!ret) {
                checkFailCount1++;
            }

            /* Blitting. */
            rect.x = (float)i;
            rect.y = (float)j;
            ret = SDL_RenderTexture(renderer, tface, NULL, &rect);
            if (!ret) {
                checkFailCount2++;
            }
        }
    }
    SDLTest_AssertCheck(checkFailCount1 == 0, "Validate results from calls to SDL_SetTextureColorMod, expected: 0, got: %i", checkFailCount1);
    SDLTest_AssertCheck(checkFailCount2 == 0, "Validate results from calls to SDL_RenderTexture, expected: 0, got: %i", checkFailCount2);

    /* See if it's the same. */
    referenceSurface = SDLTest_ImageBlitColor();
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Clean up. */
    SDL_DestroyTexture(tface);
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;

    return TEST_COMPLETED;
}

typedef enum TestRenderOperation
{
    TEST_RENDER_POINT,
    TEST_RENDER_LINE,
    TEST_RENDER_RECT,
    TEST_RENDER_COPY_XRGB,
    TEST_RENDER_COPY_ARGB,
} TestRenderOperation;

/**
 * Helper that tests a specific operation and blend mode, -1 for color mod, -2 for alpha mod
 */
static void testBlendModeOperation(TestRenderOperation op, int mode, SDL_PixelFormat dst_format)
{
    /* Allow up to 2 delta from theoretical value to account for rounding error.
     * We allow 2 rounding errors because the software renderer breaks drawing operations into alpha multiplication and a separate blend operation.
     */
    const int MAXIMUM_ERROR = 2;
    int ret;
    SDL_Texture *src = NULL;
    SDL_Texture *dst;
    SDL_Surface *result;
    Uint8 srcR = 10, srcG = 128, srcB = 240, srcA = 100;
    Uint8 dstR = 128, dstG = 128, dstB = 128, dstA = 128;
    Uint8 expectedR, expectedG, expectedB, expectedA;
    Uint8 actualR, actualG, actualB, actualA;
    int deltaR, deltaG, deltaB, deltaA;
    const char *operation = "UNKNOWN";
    const char *mode_name = "UNKNOWN";

    /* Create dst surface */
    dst = SDL_CreateTexture(renderer, dst_format, SDL_TEXTUREACCESS_TARGET, 3, 3);
    SDLTest_AssertCheck(dst != NULL, "Verify dst surface is not NULL");
    if (dst == NULL) {
        return;
    }
    if (SDL_ISPIXELFORMAT_ALPHA(dst_format)) {
        SDL_BlendMode blendMode = SDL_BLENDMODE_NONE;
        ret = SDL_GetTextureBlendMode(dst, &blendMode);
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_GetTextureBlendMode(), expected: true, got: %i", ret);
        SDLTest_AssertCheck(blendMode == SDL_BLENDMODE_BLEND, "Verify alpha texture blend mode, expected %u, got %" SDL_PRIu32, SDL_BLENDMODE_BLEND, blendMode);
    }

    /* Set as render target */
    SDL_SetRenderTarget(renderer, dst);

    /* Clear surface. */
    if (!SDL_ISPIXELFORMAT_ALPHA(dst_format)) {
        dstA = 255;
    }
    ret = SDL_SetRenderDrawColor(renderer, dstR, dstG, dstB, dstA);
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetRenderDrawColor(), expected: true, got: %i", ret);
    ret = SDL_RenderClear(renderer);
    SDLTest_AssertPass("Call to SDL_RenderClear()");
    SDLTest_AssertCheck(ret == true, "Verify result from SDL_RenderClear, expected: true, got: %i", ret);

    if (op == TEST_RENDER_COPY_XRGB || op == TEST_RENDER_COPY_ARGB) {
        Uint8 pixels[4];

        /* Create src surface */
        src = SDL_CreateTexture(renderer, op == TEST_RENDER_COPY_XRGB ? SDL_PIXELFORMAT_RGBX32 : SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 1, 1);
        SDLTest_AssertCheck(src != NULL, "Verify src surface is not NULL");
        if (src == NULL) {
            return;
        }

        /* Clear surface. */
        if (op == TEST_RENDER_COPY_XRGB) {
            srcA = 255;
        }
        pixels[0] = srcR;
        pixels[1] = srcG;
        pixels[2] = srcB;
        pixels[3] = srcA;
        SDL_UpdateTexture(src, NULL, pixels, sizeof(pixels));

        /* Set blend mode. */
        if (mode >= 0) {
            ret = SDL_SetTextureBlendMode(src, (SDL_BlendMode)mode);
            SDLTest_AssertPass("Call to SDL_SetTextureBlendMode()");
            SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetTextureBlendMode(..., %i), expected: true, got: %i", mode, ret);
        } else {
            ret = SDL_SetTextureBlendMode(src, SDL_BLENDMODE_BLEND);
            SDLTest_AssertPass("Call to SDL_SetTextureBlendMode()");
            SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetTextureBlendMode(..., %i), expected: true, got: %i", mode, ret);
        }
    } else {
        /* Set draw color */
        ret = SDL_SetRenderDrawColor(renderer, srcR, srcG, srcB, srcA);
        SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetRenderDrawColor(), expected: true, got: %i", ret);

        /* Set blend mode. */
        if (mode >= 0) {
            ret = SDL_SetRenderDrawBlendMode(renderer, (SDL_BlendMode)mode);
            SDLTest_AssertPass("Call to SDL_SetRenderDrawBlendMode()");
            SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetRenderDrawBlendMode(..., %i), expected: true, got: %i", mode, ret);
        } else {
            ret = SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDLTest_AssertPass("Call to SDL_SetRenderDrawBlendMode()");
            SDLTest_AssertCheck(ret == true, "Verify result from SDL_SetRenderDrawBlendMode(..., %i), expected: true, got: %i", mode, ret);
        }
    }

    /* Test blend mode. */
#define FLOAT(X)    ((float)X / 255.0f)
    switch (mode) {
    case -1:
        mode_name = "color modulation";
        ret = SDL_SetTextureColorMod(src, srcR, srcG, srcB);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_SetTextureColorMod, expected: true, got: %i", ret);
        expectedR = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcR) * FLOAT(srcR)) * FLOAT(srcA) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcG) * FLOAT(srcG)) * FLOAT(srcA) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcB) * FLOAT(srcB)) * FLOAT(srcA) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case -2:
        mode_name = "alpha modulation";
        ret = SDL_SetTextureAlphaMod(src, srcA);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_SetTextureAlphaMod, expected: true, got: %i", ret);
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstR) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstG) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * (FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstB) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp((FLOAT(srcA) * FLOAT(srcA)) + FLOAT(dstA) * (1.0f - (FLOAT(srcA) * FLOAT(srcA))), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_NONE:
        mode_name = "SDL_BLENDMODE_NONE";
        expectedR = srcR;
        expectedG = srcG;
        expectedB = srcB;
        expectedA = SDL_ISPIXELFORMAT_ALPHA(dst_format) ? srcA : 255;
        break;
    case SDL_BLENDMODE_BLEND:
        mode_name = "SDL_BLENDMODE_BLEND";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(srcA) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(srcA) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(srcA) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
        mode_name = "SDL_BLENDMODE_BLEND_PREMULTIPLIED";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcA) + FLOAT(dstA) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        break;
    case SDL_BLENDMODE_ADD:
        mode_name = "SDL_BLENDMODE_ADD";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(srcA) + FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(srcA) + FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(srcA) + FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_ADD_PREMULTIPLIED:
        mode_name = "SDL_BLENDMODE_ADD_PREMULTIPLIED";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) + FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) + FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) + FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_MOD:
        mode_name = "SDL_BLENDMODE_MOD";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(dstR), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(dstG), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(dstB), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    case SDL_BLENDMODE_MUL:
        mode_name = "SDL_BLENDMODE_MUL";
        expectedR = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcR) * FLOAT(dstR) + FLOAT(dstR) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedG = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcG) * FLOAT(dstG) + FLOAT(dstG) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedB = (Uint8)SDL_roundf(SDL_clamp(FLOAT(srcB) * FLOAT(dstB) + FLOAT(dstB) * (1.0f - FLOAT(srcA)), 0.0f, 1.0f) * 255.0f);
        expectedA = dstA;
        break;
    default:
        SDLTest_LogError("Invalid blending mode: %d", mode);
        return;
    }

    switch (op) {
    case TEST_RENDER_POINT:
        operation = "render point";
        ret = SDL_RenderPoint(renderer, 0.0f, 0.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_RenderPoint, expected: 0, got: %i", ret);
        break;
    case TEST_RENDER_LINE:
        operation = "render line";
        ret = SDL_RenderLine(renderer, 0.0f, 0.0f, 2.0f, 2.0f);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_RenderLine, expected: true, got: %i", ret);
        break;
    case TEST_RENDER_RECT:
        operation = "render rect";
        ret = SDL_RenderFillRect(renderer, NULL);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_RenderFillRect, expected: 0, got: %i", ret);
        break;
    case TEST_RENDER_COPY_XRGB:
    case TEST_RENDER_COPY_ARGB:
        operation = (op == TEST_RENDER_COPY_XRGB) ? "render XRGB" : "render ARGB";
        ret = SDL_RenderTexture(renderer, src, NULL, NULL);
        SDLTest_AssertCheck(ret == true, "Validate results from calls to SDL_RenderTexture, expected: true, got: %i", ret);
        break;
    default:
        SDLTest_LogError("Invalid blending operation: %d", (int)op);
        return;
    }

    result = SDL_RenderReadPixels(renderer, NULL);
    SDL_ReadSurfacePixel(result, 0, 0, &actualR, &actualG, &actualB, &actualA);
    deltaR = SDL_abs((int)actualR - expectedR);
    deltaG = SDL_abs((int)actualG - expectedG);
    deltaB = SDL_abs((int)actualB - expectedB);
    deltaA = SDL_abs((int)actualA - expectedA);
    SDLTest_AssertCheck(
        deltaR <= MAXIMUM_ERROR &&
        deltaG <= MAXIMUM_ERROR &&
        deltaB <= MAXIMUM_ERROR &&
        deltaA <= MAXIMUM_ERROR,
        "Checking %s %s operation results, expected %d,%d,%d,%d, got %d,%d,%d,%d",
            operation, mode_name,
            expectedR, expectedG, expectedB, expectedA, actualR, actualG, actualB, actualA);

    /* Clean up */
    SDL_DestroySurface(result);
    SDL_DestroyTexture(src);
    SDL_DestroyTexture(dst);
}

static void testBlendMode(int mode)
{
    const TestRenderOperation operations[] = {
        TEST_RENDER_POINT,
        TEST_RENDER_LINE,
        TEST_RENDER_RECT,
        TEST_RENDER_COPY_XRGB,
        TEST_RENDER_COPY_ARGB
    };
    const SDL_PixelFormat dst_formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(operations); ++i) {
        for (j = 0; j < SDL_arraysize(dst_formats); ++j) {
            TestRenderOperation op = operations[i];

            if (mode < 0) {
                if (op != TEST_RENDER_COPY_XRGB && op != TEST_RENDER_COPY_ARGB) {
                    /* Unsupported mode for this operation */
                    continue;
                }
            }
            testBlendModeOperation(op, mode, dst_formats[j]);
        }
    }
}

/**
 * Tests render operations with blend modes
 */
static int SDLCALL render_testBlendModes(void *arg)
{
    testBlendMode(-1);
    testBlendMode(-2);
    testBlendMode(SDL_BLENDMODE_NONE);
    testBlendMode(SDL_BLENDMODE_BLEND);
    testBlendMode(SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    testBlendMode(SDL_BLENDMODE_ADD);
    testBlendMode(SDL_BLENDMODE_ADD_PREMULTIPLIED);
    testBlendMode(SDL_BLENDMODE_MOD);
    testBlendMode(SDL_BLENDMODE_MUL);

    return TEST_COMPLETED;
}

/**
 * Test viewport
 */
static int SDLCALL render_testViewport(void *arg)
{
    SDL_Surface *referenceSurface;
    SDL_Rect viewport;

    viewport.x = TESTRENDER_SCREEN_W / 3;
    viewport.y = TESTRENDER_SCREEN_H / 3;
    viewport.w = TESTRENDER_SCREEN_W / 2;
    viewport.h = TESTRENDER_SCREEN_H / 2;

    /* Create expected result */
    referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, RENDER_COMPARE_FORMAT);
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_CLEAR))
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, &viewport, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the viewport and do a fill operation */
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, &viewport))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, NULL))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /*
     * Verify that clear ignores the viewport
     */

    /* Create expected result */
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the viewport and do a clear operation */
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, &viewport))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderClear, (renderer))
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, NULL))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    SDL_DestroySurface(referenceSurface);

    return TEST_COMPLETED;
}

static int SDLCALL render_testRGBSurfaceNoAlpha(void* arg)
{
    SDL_Surface *surface;
    SDL_Renderer *software_renderer;
    SDL_Surface *surface2;
    SDL_Texture *texture2;
    bool result;
    SDL_FRect dest_rect;
    SDL_FPoint point;
    const SDL_PixelFormatDetails *format_details;
    Uint8 r, g, b, a;

    SDLTest_AssertPass("About to call SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_RGBX32)");
    surface = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_RGBX32);
    SDLTest_AssertCheck(surface != NULL, "Returned surface must be not NULL");
    if (surface == NULL) {
        return TEST_ABORTED;
    }

    SDLTest_AssertPass("About to call SDL_GetPixelFormatDetails(surface->format)");
    format_details = SDL_GetPixelFormatDetails(surface->format);
    SDLTest_AssertCheck(format_details != NULL, "Result must be non-NULL, is %p", format_details);
    if (format_details == NULL) {
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }

    SDLTest_AssertCheck(format_details->bits_per_pixel == 32, "format_details->bits_per_pixel is %d, should be %d", format_details->bits_per_pixel, 32);
    SDLTest_AssertCheck(format_details->bytes_per_pixel == 4, "format_details->bytes_per_pixel is %d, should be %d", format_details->bytes_per_pixel, 4);

    SDLTest_AssertPass("About to call SDL_CreateSoftwareRenderer(surface)");
    software_renderer = SDL_CreateSoftwareRenderer(surface);
    SDLTest_AssertCheck(software_renderer != NULL, "Returned renderer must be not NULL");
    if (software_renderer == NULL) {
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }

    SDLTest_AssertPass("About to call SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBX32)");
    surface2 = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBX32);
    SDLTest_AssertCheck(surface2 != NULL, "Returned surface must be not NULL");
    if (surface2 == NULL) {
        SDL_DestroySurface(surface);
        SDL_DestroyRenderer(software_renderer);
        return TEST_ABORTED;
    }

    SDLTest_AssertPass("About to call SDL_FillRect(surface2, NULL, 0)");
    result = SDL_FillSurfaceRect(surface2, NULL, SDL_MapRGB(SDL_GetPixelFormatDetails(surface2->format), NULL, 0, 0, 0));
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);

    SDLTest_AssertPass("About to call SDL_CreateTextureFromSurface(software_renderer, surface2)");
    texture2 = SDL_CreateTextureFromSurface(software_renderer, surface2);
    SDLTest_AssertCheck(texture2 != NULL, "Returned texture is not NULL");

    SDLTest_AssertPass("About to call SDL_SetRenderDrawColor(renderer, 0xaa, 0xbb, 0xcc, 0x0)");
    result = SDL_SetRenderDrawColor(software_renderer, 0xaa, 0xbb, 0xcc, 0x0);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);

    SDLTest_AssertPass("About to call SDL_RenderClear(renderer)");
    result = SDL_RenderClear(software_renderer);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);

    SDLTest_AssertPass("About to call SDL_SetRenderDrawColor(renderer, 0x0, 0x0, 0x0, 0x0)");
    result = SDL_SetRenderDrawColor(software_renderer, 0x0, 0x0, 0x0, 0x0);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);

    dest_rect.x = 32;
    dest_rect.y = 32;
    dest_rect.w = (float)surface2->w;
    dest_rect.h = (float)surface2->h;
    point.x = 0;
    point.y = 0;
    SDLTest_AssertPass("About to call SDL_RenderCopy(software_renderer, texture, NULL, &{%g, %g, %g, %g})",
        dest_rect.x, dest_rect.h, dest_rect.w, dest_rect.h);
    result = SDL_RenderTextureRotated(software_renderer, texture2, NULL, &dest_rect, 180, &point, SDL_FLIP_NONE);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);

    SDLTest_AssertPass("About to call SDL_RenderPresent(software_renderer)");
    SDL_RenderPresent(software_renderer);

    SDLTest_AssertPass("About to call SDL_ReadSurfacePixel(0, 0)");
    result = SDL_ReadSurfacePixel(surface, 0, 0, &r, &g, &b, &a);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);
    SDLTest_AssertCheck(r == 0xaa && g == 0xbb && b == 0xcc && a == SDL_ALPHA_OPAQUE,
        "Pixel at (0, 0) is {0x%02x,0x%02x,0x%02x,0x%02x}, should be {0x%02x,0x%02x,0x%02x,0x%02x}",
        r, g, b, a, 0xaau, 0xbbu, 0xccu, (unsigned int)SDL_ALPHA_OPAQUE);

    SDLTest_AssertPass("About to call SDL_ReadSurfacePixel(15, 15)");
    result = SDL_ReadSurfacePixel(surface, 15, 15, &r, &g, &b, &a);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);
    SDLTest_AssertCheck(r == 0xaa && g == 0xbb && b == 0xcc && a == SDL_ALPHA_OPAQUE,
        "Pixel at (0, 0) is {0x%02x,0x%02x,0x%02x,0x%02x}, should be {0x%02x,0x%02x,0x%02x,0x%02x}",
        r, g, b, a, 0xaau, 0xbbu, 0xccu, (unsigned int)SDL_ALPHA_OPAQUE);

    SDLTest_AssertPass("About to call SDL_ReadSurfacePixel(16, 16)");
    result = SDL_ReadSurfacePixel(surface, 16, 16, &r, &g, &b, &a);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);
    SDLTest_AssertCheck(r == 0x00 && g == 0x00 && b == 0x00 && a == SDL_ALPHA_OPAQUE,
        "Pixel at (0, 0) is {0x%02x,0x%02x,0x%02x,0x%02x}, should be {0x%02x,0x%02x,0x%02x,0x%02x}",
        r, g, b, a, 0x00u, 0x00u, 0x00u, (unsigned int)SDL_ALPHA_OPAQUE);

    SDLTest_AssertPass("About to call SDL_ReadSurfacePixel(31, 31)");
    result = SDL_ReadSurfacePixel(surface, 31, 31, &r, &g, &b, &a);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);
    SDLTest_AssertCheck(r == 0x00 && g == 0x00 && b == 0x00 && a == SDL_ALPHA_OPAQUE,
        "Pixel at (0, 0) is {0x%02x,0x%02x,0x%02x,0x%02x}, should be {0x%02x,0x%02x,0x%02x,0x%02x}",
        r, g, b, a, 0x00u, 0x00u, 0x00u, (unsigned int)SDL_ALPHA_OPAQUE);

    SDLTest_AssertPass("About to call SDL_ReadSurfacePixel(32, 32)");
    result = SDL_ReadSurfacePixel(surface, 32, 32, &r, &g, &b, &a);
    SDLTest_AssertCheck(result == true, "Result is %d, should be %d", result, true);
    SDLTest_AssertCheck(r == 0xaa && g == 0xbb && b == 0xcc && a == SDL_ALPHA_OPAQUE,
        "Pixel at (0, 0) is {0x%02x,0x%02x,0x%02x,0x%02x}, should be {0x%02x,0x%02x,0x%02x,0x%02x}",
        r, g, b, a, 0xaau, 0xbbu, 0xccu, (unsigned int)SDL_ALPHA_OPAQUE);

    SDL_DestroyTexture(texture2);
    SDL_DestroySurface(surface2);
    SDL_DestroyRenderer(software_renderer);
    SDL_DestroySurface(surface);
    return TEST_COMPLETED;
}

/**
 * Test clip rect
 */
static int SDLCALL render_testClipRect(void *arg)
{
    SDL_Surface *referenceSurface;
    SDL_Rect cliprect;

    cliprect.x = TESTRENDER_SCREEN_W / 3;
    cliprect.y = TESTRENDER_SCREEN_H / 3;
    cliprect.w = TESTRENDER_SCREEN_W / 2;
    cliprect.h = TESTRENDER_SCREEN_H / 2;

    /* Create expected result */
    referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, RENDER_COMPARE_FORMAT);
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_CLEAR))
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, &cliprect, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the cliprect and do a fill operation */
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, &cliprect))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, NULL))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /*
     * Verify that empty cliprect clips all drawing
     */

    /* Set the cliprect and do a fill operation */
    cliprect.h = 0;
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, &cliprect))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 255, 0, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, NULL))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /*
     * Verify that a cliprect outside the render target clips all drawing
     */

    cliprect.x = -TESTRENDER_SCREEN_W;
    cliprect.y = -TESTRENDER_SCREEN_H;
    cliprect.w = TESTRENDER_SCREEN_W / 2;
    cliprect.h = TESTRENDER_SCREEN_H / 2;
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, &cliprect))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 255, 0, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, NULL))

    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /*
     * Verify that clear ignores the cliprect
     */

    /* Create expected result */
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the cliprect and do a clear operation */
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, &cliprect))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderClear, (renderer))
    CHECK_FUNC(SDL_SetRenderClipRect, (renderer, NULL))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    SDL_DestroySurface(referenceSurface);

    return TEST_COMPLETED;
}

/**
 * Test logical size
 */
static int SDLCALL render_testLogicalSize(void *arg)
{
    SDL_Surface *referenceSurface;
    SDL_Rect viewport;
    SDL_FRect rect;
    int w = 0, h = 0;
    int set_w, set_h;
    SDL_RendererLogicalPresentation set_presentation_mode;
    SDL_FRect set_rect;
    const int factor = 2;

    SDL_GetWindowSize(window, &w, &h);
    if (w != TESTRENDER_WINDOW_W || h != TESTRENDER_WINDOW_H) {
        SDLTest_Log("Skipping test render_testLogicalSize: expected window %dx%d, got %dx%d", TESTRENDER_WINDOW_W, TESTRENDER_WINDOW_H, w, h);
        return TEST_SKIPPED;
    }

    viewport.x = ((TESTRENDER_SCREEN_W / 4) / factor) * factor;
    viewport.y = ((TESTRENDER_SCREEN_H / 4) / factor) * factor;
    viewport.w = ((TESTRENDER_SCREEN_W / 2) / factor) * factor;
    viewport.h = ((TESTRENDER_SCREEN_H / 2) / factor) * factor;

    /* Create expected result */
    referenceSurface = SDL_CreateSurface(TESTRENDER_SCREEN_W, TESTRENDER_SCREEN_H, RENDER_COMPARE_FORMAT);
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_CLEAR))
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, &viewport, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the logical size and do a fill operation */
    CHECK_FUNC(SDL_GetCurrentRenderOutputSize, (renderer, &w, &h))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer, w / factor, h / factor, SDL_LOGICAL_PRESENTATION_LETTERBOX))
    CHECK_FUNC(SDL_GetRenderLogicalPresentation, (renderer, &set_w, &set_h, &set_presentation_mode))
    SDLTest_AssertCheck(
        set_w == (w / factor) &&
        set_h == (h / factor) &&
        set_presentation_mode == SDL_LOGICAL_PRESENTATION_LETTERBOX,
        "Validate result from SDL_GetRenderLogicalPresentation, got %d, %d, %d", set_w, set_h, (int)set_presentation_mode);
    CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (renderer, &set_rect))
    SDLTest_AssertCheck(
        set_rect.x == 0.0f &&
        set_rect.y == 0.0f &&
        set_rect.w == (float)w &&
        set_rect.h == (float)h,
        "Validate result from SDL_GetRenderLogicalPresentationRect, got {%g, %g, %gx%g}", set_rect.x, set_rect.y, set_rect.w, set_rect.h);
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    rect.x = (float)viewport.x / factor;
    rect.y = (float)viewport.y / factor;
    rect.w = (float)viewport.w / factor;
    rect.h = (float)viewport.h / factor;
    CHECK_FUNC(SDL_RenderFillRect, (renderer, &rect))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED))
    CHECK_FUNC(SDL_GetRenderLogicalPresentation, (renderer, &set_w, &set_h, &set_presentation_mode))
    SDLTest_AssertCheck(
        set_w == 0 &&
        set_h == 0 &&
        set_presentation_mode == SDL_LOGICAL_PRESENTATION_DISABLED,
        "Validate result from SDL_GetRenderLogicalPresentation, got %d, %d, %d", set_w, set_h, (int)set_presentation_mode);
    CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (renderer, &set_rect))
    SDLTest_AssertCheck(
        set_rect.x == 0.0f &&
        set_rect.y == 0.0f &&
        set_rect.w == (float)w &&
        set_rect.h == (float)h,
        "Validate result from SDL_GetRenderLogicalPresentationRect, got {%g, %g, %gx%g}", set_rect.x, set_rect.y, set_rect.w, set_rect.h);

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Clear surface. */
    clearScreen();

    /* Set the logical size and viewport and do a fill operation */
    CHECK_FUNC(SDL_GetCurrentRenderOutputSize, (renderer, &w, &h))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer, w / factor, h / factor, SDL_LOGICAL_PRESENTATION_LETTERBOX))
    viewport.x = (TESTRENDER_SCREEN_W / 4) / factor;
    viewport.y = (TESTRENDER_SCREEN_H / 4) / factor;
    viewport.w = (TESTRENDER_SCREEN_W / 2) / factor;
    viewport.h = (TESTRENDER_SCREEN_H / 2) / factor;
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, &viewport))
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderViewport, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED))

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /*
     * Test a logical size that isn't the same aspect ratio as the window
     */

    viewport.x = (TESTRENDER_SCREEN_W / 4);
    viewport.y = 0;
    viewport.w = TESTRENDER_SCREEN_W;
    viewport.h = TESTRENDER_SCREEN_H;

    /* Create expected result */
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, NULL, RENDER_COLOR_CLEAR))
    CHECK_FUNC(SDL_FillSurfaceRect, (referenceSurface, &viewport, RENDER_COLOR_GREEN))

    /* Clear surface. */
    clearScreen();

    /* Set the logical size and do a fill operation */
    CHECK_FUNC(SDL_GetCurrentRenderOutputSize, (renderer, &w, &h))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer,
                                           w - 2 * (TESTRENDER_SCREEN_W / 4),
                                           h,
                                           SDL_LOGICAL_PRESENTATION_LETTERBOX))
    CHECK_FUNC(SDL_GetRenderLogicalPresentation, (renderer, &set_w, &set_h, &set_presentation_mode))
    SDLTest_AssertCheck(
        set_w == w - 2 * (TESTRENDER_SCREEN_W / 4) &&
        set_h == h &&
        set_presentation_mode == SDL_LOGICAL_PRESENTATION_LETTERBOX,
        "Validate result from SDL_GetRenderLogicalPresentation, got %d, %d, %d", set_w, set_h, (int)set_presentation_mode);
    CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (renderer, &set_rect))
    SDLTest_AssertCheck(
        set_rect.x == 20.0f &&
        set_rect.y == 0.0f &&
        set_rect.w == 280.0f &&
        set_rect.h == 240.0f,
        "Validate result from SDL_GetRenderLogicalPresentationRect, got {%g, %g, %gx%g}", set_rect.x, set_rect.y, set_rect.w, set_rect.h);
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 255, 0, SDL_ALPHA_OPAQUE))
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL))
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED))
    CHECK_FUNC(SDL_GetRenderLogicalPresentation, (renderer, &set_w, &set_h, &set_presentation_mode))
    SDLTest_AssertCheck(
        set_w == 0 &&
        set_h == 0 &&
        set_presentation_mode == SDL_LOGICAL_PRESENTATION_DISABLED,
        "Validate result from SDL_GetRenderLogicalPresentation, got %d, %d, %d", set_w, set_h, (int)set_presentation_mode);
    CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (renderer, &set_rect))
    SDLTest_AssertCheck(
        set_rect.x == 0.0f &&
        set_rect.y == 0.0f &&
        set_rect.w == 320.0f &&
        set_rect.h == 240.0f,
        "Validate result from SDL_GetRenderLogicalPresentationRect, got {%g, %g, %gx%g}", set_rect.x, set_rect.y, set_rect.w, set_rect.h);

    /* Check to see if final image matches. */
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Clear surface. */
    clearScreen();

    /* Make current */
    SDL_RenderPresent(renderer);

    SDL_DestroySurface(referenceSurface);

    return TEST_COMPLETED;
}

/**
 * @brief Tests setting and getting texture scale mode.
 *
 * \sa
 * http://wiki.libsdl.org/SDL2/SDL_SetTextureScaleMode
 * http://wiki.libsdl.org/SDL2/SDL_GetTextureScaleMode
 */
static int SDLCALL render_testGetSetTextureScaleMode(void *arg)
{
    const struct {
        const char *name;
        SDL_ScaleMode mode;
    } modes[] = {
        { "SDL_SCALEMODE_NEAREST", SDL_SCALEMODE_NEAREST },
        { "SDL_SCALEMODE_LINEAR",  SDL_SCALEMODE_LINEAR },
        { "SDL_SCALEMODE_PIXELART",  SDL_SCALEMODE_PIXELART },
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(modes); i++) {
        SDL_Texture *texture;
        bool result;
        SDL_ScaleMode actual_mode = SDL_SCALEMODE_NEAREST;

        SDL_ClearError();
        SDLTest_AssertPass("About to call SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 16, 16)");
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 16, 16);
        SDLTest_AssertCheck(texture != NULL, "SDL_CreateTexture must return a non-NULL texture");
        SDLTest_AssertPass("About to call SDL_SetTextureScaleMode(texture, %s)", modes[i].name);
        result = SDL_SetTextureScaleMode(texture, modes[i].mode);
        SDLTest_AssertCheck(result == true, "SDL_SetTextureScaleMode returns %d, expected %d", result, true);
        SDLTest_AssertPass("About to call SDL_GetTextureScaleMode(texture)");
        result = SDL_GetTextureScaleMode(texture, &actual_mode);
        SDLTest_AssertCheck(result == true, "SDL_SetTextureScaleMode returns %d, expected %d", result, true);
        SDLTest_AssertCheck(actual_mode == modes[i].mode, "SDL_GetTextureScaleMode must return %s (%d), actual=%d",
                            modes[i].name, modes[i].mode, actual_mode);
    }
    return TEST_COMPLETED;
}

/* Helper functions */

/**
 * Checks to see if functionality is supported. Helper function.
 */
static bool isSupported(int code)
{
    return (code != false);
}

/**
 * Test to see if we can vary the draw color. Helper function.
 *
 * \sa SDL_SetRenderDrawColor
 * \sa SDL_GetRenderDrawColor
 */
static bool hasDrawColor(void)
{
    int ret, fail;
    Uint8 r, g, b, a;

    fail = 0;

    /* Set color. */
    ret = SDL_SetRenderDrawColor(renderer, 100, 100, 100, 100);
    if (!isSupported(ret)) {
        fail = 1;
    }
    ret = SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
    if (!isSupported(ret)) {
        fail = 1;
    }

    /* Restore natural. */
    ret = SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    if (!isSupported(ret)) {
        fail = 1;
    }

    /* Something failed, consider not available. */
    if (fail) {
        return false;
    }
    /* Not set properly, consider failed. */
    else if ((r != 100) || (g != 100) || (b != 100) || (a != 100)) {
        return false;
    }
    return true;
}

/**
 * Loads the test image 'Face' as texture. Helper function.
 *
 * \sa SDL_CreateTextureFromSurface
 */
static SDL_Texture *
loadTestFace(void)
{
    SDL_Surface *face;
    SDL_Texture *tface;

    face = SDLTest_ImageFace();
    if (!face) {
        return NULL;
    }

    tface = SDL_CreateTextureFromSurface(renderer, face);
    if (!tface) {
        SDLTest_LogError("SDL_CreateTextureFromSurface() failed with error: %s", SDL_GetError());
    }

    SDL_DestroySurface(face);

    return tface;
}

/**
 * Compares screen pixels with image pixels. Helper function.
 *
 * \param referenceSurface Image to compare against.
 * \param allowable_error allowed difference from the reference image
 *
 * \sa SDL_RenderReadPixels
 * \sa SDL_CreateSurfaceFrom
 * \sa SDL_DestroySurface
 */
static void compare(SDL_Surface *referenceSurface, int allowable_error)
{
    int ret;
    SDL_Rect rect;
    SDL_Surface *surface, *testSurface;

    /* Explicitly specify the rect in case the window isn't the expected size... */
    rect.x = 0;
    rect.y = 0;
    rect.w = TESTRENDER_SCREEN_W;
    rect.h = TESTRENDER_SCREEN_H;

    surface = SDL_RenderReadPixels(renderer, &rect);
    if (!surface) {
        SDLTest_AssertCheck(surface != NULL, "Validate result from SDL_RenderReadPixels, got NULL, %s", SDL_GetError());
        return;
    }

    testSurface = SDL_ConvertSurface(surface, RENDER_COMPARE_FORMAT);
    SDL_DestroySurface(surface);
    if (!testSurface) {
        SDLTest_AssertCheck(testSurface != NULL, "Validate result from SDL_ConvertSurface, got NULL, %s", SDL_GetError());
        return;
    }

    /* Compare surface. */
    ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, allowable_error);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);

    /* Clean up. */
    SDL_DestroySurface(testSurface);
}
static void compare2x(SDL_Surface *referenceSurface, int allowable_error)
{
    int ret;
    SDL_Rect rect;
    SDL_Surface *surface, *testSurface;

    /* Explicitly specify the rect in case the window isn't the expected size... */
    rect.x = 0;
    rect.y = 0;
    rect.w = TESTRENDER_SCREEN_W * 2;
    rect.h = TESTRENDER_SCREEN_H * 2;

    surface = SDL_RenderReadPixels(renderer, &rect);
    if (!surface) {
        SDLTest_AssertCheck(surface != NULL, "Validate result from SDL_RenderReadPixels, got NULL, %s", SDL_GetError());
        return;
    }

    testSurface = SDL_ConvertSurface(surface, RENDER_COMPARE_FORMAT);
    SDL_DestroySurface(surface);
    if (!testSurface) {
        SDLTest_AssertCheck(testSurface != NULL, "Validate result from SDL_ConvertSurface, got NULL, %s", SDL_GetError());
        return;
    }

    /* Compare surface. */
    ret = SDLTest_CompareSurfaces(testSurface, referenceSurface, allowable_error);
    SDLTest_AssertCheck(ret == 0, "Validate result from SDLTest_CompareSurfaces, expected: 0, got: %i", ret);

    /* Clean up. */
    SDL_DestroySurface(testSurface);
}

/**
 * Clears the screen. Helper function.
 *
 * \sa SDL_SetRenderDrawColor
 * \sa SDL_RenderClear
 * \sa SDL_RenderPresent
 * \sa SDL_SetRenderDrawBlendMode
 */
static int
clearScreen(void)
{
    int ret;

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Set color. */
    ret = SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDLTest_AssertCheck(ret == true, "Validate result from SDL_SetRenderDrawColor, expected: true, got: %i", ret);

    /* Clear screen. */
    ret = SDL_RenderClear(renderer);
    SDLTest_AssertCheck(ret == true, "Validate result from SDL_RenderClear, expected: true, got: %i", ret);

    /* Set defaults. */
    ret = SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDLTest_AssertCheck(ret == true, "Validate result from SDL_SetRenderDrawBlendMode, expected: true, got: %i", ret);

    ret = SDL_SetRenderDrawColor(renderer, 255, 255, 255, SDL_ALPHA_OPAQUE);
    SDLTest_AssertCheck(ret == true, "Validate result from SDL_SetRenderDrawColor, expected: true, got: %i", ret);

    return 0;
}

/**
 * Tests geometry UV clamping
 */
static int SDLCALL render_testUVClamping(void *arg)
{
    SDL_Vertex vertices[6];
    SDL_Vertex *verts = vertices;
    SDL_FColor color = { 1.0f, 1.0f, 1.0f, 1.0f };
    SDL_FRect rect;
    float min_U = -0.5f;
    float max_U = 1.5f;
    float min_V = -0.5f;
    float max_V = 1.5f;
    SDL_Texture *tface;
    SDL_Surface *referenceSurface = NULL;

    /* Clear surface. */
    clearScreen();

    /* Create face surface. */
    tface = loadTestFace();
    SDLTest_AssertCheck(tface != NULL, "Verify loadTestFace() result");
    if (tface == NULL) {
        return TEST_ABORTED;
    }

    rect.w = (float)tface->w * 2;
    rect.h = (float)tface->h * 2;
    rect.x = (TESTRENDER_SCREEN_W - rect.w) / 2;
    rect.y = (TESTRENDER_SCREEN_H - rect.h) / 2;

    /*
     *   0--1
     *   | /|
     *   |/ |
     *   3--2
     *
     *  Draw sprite2 as triangles that can be recombined as rect by software renderer
     */

    /* 0 */
    verts->position.x = rect.x;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 1 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 2 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = max_V;
    verts++;
    /* 0 */
    verts->position.x = rect.x;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 2 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = max_V;
    verts++;
    /* 3 */
    verts->position.x = rect.x;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = max_V;
    verts++;

    /* Set texture address mode to clamp */
    SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);

    /* Blit sprites as triangles onto the screen */
    SDL_RenderGeometry(renderer, tface, vertices, 6, NULL, 0);

    /* See if it's the same */
    referenceSurface = SDLTest_ImageClampedSprite();
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Clean up. */
    SDL_DestroyTexture(tface);
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;

    return TEST_COMPLETED;
}

/**
 * Tests geometry UV wrapping
 */
static int SDLCALL render_testUVWrapping(void *arg)
{
    SDL_Vertex vertices[6];
    SDL_Vertex *verts = vertices;
    SDL_FColor color = { 1.0f, 1.0f, 1.0f, 1.0f };
    SDL_FRect rect;
    float min_U = -0.5f;
    float max_U = 1.5f;
    float min_V = -0.5f;
    float max_V = 1.5f;
    SDL_Texture *tface;
    SDL_Surface *referenceSurface = NULL;

    /* Clear surface. */
    clearScreen();

    /* Create face surface. */
    tface = loadTestFace();
    SDLTest_AssertCheck(tface != NULL, "Verify loadTestFace() result");
    if (tface == NULL) {
        return TEST_ABORTED;
    }

    rect.w = (float)tface->w * 2;
    rect.h = (float)tface->h * 2;
    rect.x = (TESTRENDER_SCREEN_W - rect.w) / 2;
    rect.y = (TESTRENDER_SCREEN_H - rect.h) / 2;

    /*
     *   0--1
     *   | /|
     *   |/ |
     *   3--2
     *
     *  Draw sprite2 as triangles that can be recombined as rect by software renderer
     */

    /* 0 */
    verts->position.x = rect.x;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 1 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 2 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = max_V;
    verts++;
    /* 0 */
    verts->position.x = rect.x;
    verts->position.y = rect.y;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = min_V;
    verts++;
    /* 2 */
    verts->position.x = rect.x + rect.w;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = max_U;
    verts->tex_coord.y = max_V;
    verts++;
    /* 3 */
    verts->position.x = rect.x;
    verts->position.y = rect.y + rect.h;
    verts->color = color;
    verts->tex_coord.x = min_U;
    verts->tex_coord.y = max_V;
    verts++;

    /* Blit sprites as triangles onto the screen */
    SDL_RenderGeometry(renderer, tface, vertices, 6, NULL, 0);

    /* See if it's the same */
    referenceSurface = SDLTest_ImageWrappingSprite();
    compare(referenceSurface, ALLOWABLE_ERROR_OPAQUE);

    /* Make current */
    SDL_RenderPresent(renderer);

    /* Clean up. */
    SDL_DestroyTexture(tface);
    SDL_DestroySurface(referenceSurface);
    referenceSurface = NULL;

    return TEST_COMPLETED;
}

/**
 * Create a software renderer that draws to its own surface, for tests of code that the other renderers don't use
 */
static SDL_Renderer *createSurfaceRenderer(int w, int h, SDL_Surface **surface)
{
    SDL_Renderer *software = NULL;

    *surface = SDL_CreateSurface(w, h, RENDER_COMPARE_FORMAT);
    SDLTest_AssertCheck(*surface != NULL, "Check SDL_CreateSurface result: %s", *surface != NULL ? "success" : SDL_GetError());
    if (*surface) {
        software = SDL_CreateSoftwareRenderer(*surface);
        SDLTest_AssertCheck(software != NULL, "Check SDL_CreateSoftwareRenderer result: %s", software != NULL ? "success" : SDL_GetError());
        if (!software) {
            SDL_DestroySurface(*surface);
            *surface = NULL;
        }
    }
    return software;
}

/**
 * Count the pixels of a color, given as 0xRRGGBB, in a part of a surface
 */
static int countPixels(SDL_Surface *surface, int x, int y, int w, int h, Uint32 color)
{
    int count = 0;
    int i, j;

    for (j = y; j < y + h; ++j) {
        for (i = x; i < x + w; ++i) {
            Uint8 r = 0, g = 0, b = 0, a = 0;
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, i, j, &r, &g, &b, &a))
            if ((((Uint32)r << 16) | ((Uint32)g << 8) | b) == color) {
                ++count;
            }
        }
    }
    return count;
}

/**
 * Create a black 16x16 texture with a red last column or a red last row
 */
static SDL_Texture *createEdgeTexture(SDL_Renderer *target, bool red_row)
{
    const SDL_Rect column = { 15, 0, 1, 16 };
    const SDL_Rect row = { 0, 15, 16, 1 };
    SDL_Texture *texture = NULL;
    SDL_Surface *surface = SDL_CreateSurface(16, 16, RENDER_COMPARE_FORMAT);

    if (surface) {
        SDL_FillSurfaceRect(surface, NULL, 0xFF000000);
        SDL_FillSurfaceRect(surface, red_row ? &row : &column, 0xFFFF0000);
        texture = SDL_CreateTextureFromSurface(target, surface);
        SDL_DestroySurface(surface);
    }
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result");
    return texture;
}

/**
 * Tests SDL_RenderGeometryRaw() with separate arrays that have different strides
 */
static int SDLCALL render_testGeometryRawStrides(void *arg)
{
    /* The corners are top left, top right, bottom left and bottom right */
    const SDL_FPoint xy[4] = { { 0.0f, 0.0f }, { 64.0f, 0.0f }, { 0.0f, 4.0f }, { 64.0f, 4.0f } };
    const SDL_FColor color[4] = { { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f } };
    /* There are 4 extra elements at the end, which are not used by any vertex */
    const SDL_FPoint uv[8] = { { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 0.0f, 1.0f }, { 2.0f, 1.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f } };
    const int indices[6] = { 0, 1, 3, 0, 3, 2 };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Texture *texture;
    int i, count;

    software = createSurfaceRenderer(64, 4, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    texture = createEdgeTexture(software, false);
    CHECK_FUNC(SDL_SetRenderTextureAddressMode, (software, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP))

    /* Each texel is 2 pixels wide, and from texel 15 on everything is clamped to the red column: 64 - 15 * 2 = 34 */
    CHECK_FUNC(SDL_RenderGeometryRaw, (software, texture, &xy[0].x, sizeof(xy[0]), color, sizeof(color[0]), &uv[0].x, sizeof(uv[0]), 4, indices, 6, sizeof(indices[0])))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    count = countPixels(surface, 0, 0, 64, 4, 0xFF0000);
    SDLTest_AssertCheck(count == 34 * 4, "Validate red pixels with separate arrays, expected: %d, got: %d", 34 * 4, count);

    /* The same with interleaved data */
    for (i = 0; i < 4; ++i) {
        vertices[i].position = xy[i];
        vertices[i].color = color[i];
        vertices[i].tex_coord = uv[i];
    }
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, indices, 6))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    count = countPixels(surface, 0, 0, 64, 4, 0xFF0000);
    SDLTest_AssertCheck(count == 34 * 4, "Validate red pixels with interleaved data, expected: %d, got: %d", 34 * 4, count);

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Set the corners of a white rectangle in the order top left, top right, bottom right, bottom left
 */
static void setRectangle(SDL_Vertex vertices[4], float x, float y, float w, float h, float min_u, float min_v, float max_u, float max_v)
{
    int i;

    for (i = 0; i < 4; ++i) {
        const bool right = (i == 1 || i == 2);
        const bool bottom = (i == 2 || i == 3);
        vertices[i].position.x = right ? x + w : x;
        vertices[i].position.y = bottom ? y + h : y;
        vertices[i].color.r = 1.0f;
        vertices[i].color.g = 1.0f;
        vertices[i].color.b = 1.0f;
        vertices[i].color.a = 1.0f;
        vertices[i].tex_coord.x = right ? max_u : min_u;
        vertices[i].tex_coord.y = bottom ? max_v : min_v;
    }
}

/* The two triangles of such a rectangle */
static const int rectangleIndices[6] = { 0, 1, 2, 0, 2, 3 };

/**
 * Tests UV clamping of a rectangle that goes past the texture in only one direction
 */
static int SDLCALL render_testUVClampingSingleAxis(void *arg)
{
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Texture *texture;
    int vertical, count;

    software = createSurfaceRenderer(64, 64, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetRenderTextureAddressMode, (software, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP))

    for (vertical = 0; vertical < 2; ++vertical) {
        const char *axis = vertical ? "V" : "U";

        /* The red edge of the texture starts at texel 15, and each texel is 2 pixels wide: pixels 30 to 63 are red */
        texture = createEdgeTexture(software, vertical ? true : false);
        setRectangle(vertices, 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 0.0f, vertical ? 1.0f : 2.0f, vertical ? 2.0f : 1.0f);
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        count = countPixels(surface, 0, 0, vertical ? 64 : 30, vertical ? 30 : 64, 0x000000);
        SDLTest_AssertCheck(count == 30 * 64, "Validate black pixels with %s from 0 to 2, expected: %d, got: %d", axis, 30 * 64, count);
        count = countPixels(surface, vertical ? 0 : 30, vertical ? 30 : 0, vertical ? 64 : 34, vertical ? 34 : 64, 0xFF0000);
        SDLTest_AssertCheck(count == 34 * 64, "Validate red pixels with %s from 0 to 2, expected: %d, got: %d", axis, 34 * 64, count);

        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Compare the pixels of two surfaces of the same size and format
 */
static bool samePixels(const SDL_Surface *a, const SDL_Surface *b)
{
    const size_t length = (size_t)a->w * SDL_BYTESPERPIXEL(a->format);
    int y;

    for (y = 0; y < a->h; ++y) {
        if (SDL_memcmp((const Uint8 *)a->pixels + y * a->pitch, (const Uint8 *)b->pixels + y * b->pitch, length) != 0) {
            return false;
        }
    }
    return true;
}

/**
 * Tests that two triangles in one call are drawn like the same triangles in two calls, in every order of their vertices
 */
static int SDLCALL render_testGeometryAdjacentTriangles(void *arg)
{
    static const int orders[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    static const struct
    {
        const char *name;
        SDL_FPoint xy[4];
        int triangles[2][3];
        SDL_Point inside;  /* a pixel in one of the triangles */
        SDL_Point outside; /* a pixel in none of them, but in the rectangle around one */
    } shapes[] = {
        { "arrow", { { 8.0f, 0.0f }, { 8.0f, 8.0f }, { 0.0f, 8.0f }, { 16.0f, 8.0f } }, { { 0, 1, 2 }, { 0, 1, 3 } }, { 6, 6 }, { 14, 1 } },
        { "parallelogram", { { 8.0f, 8.0f }, { 0.0f, 0.0f }, { 8.0f, 0.0f }, { 16.0f, 8.0f } }, { { 0, 1, 2 }, { 0, 2, 3 } }, { 6, 2 }, { 14, 2 } },
        { "overlapping triangles", { { 0.0f, 0.0f }, { 8.0f, 8.0f }, { 8.0f, 0.0f }, { 0.0f, 8.0f } }, { { 0, 1, 2 }, { 3, 1, 2 } }, { 6, 2 }, { 1, 4 } },
        { "coincident triangles", { { 0.0f, 0.0f }, { 8.0f, 8.0f }, { 8.0f, 0.0f }, { 8.0f, 0.0f } }, { { 0, 1, 2 }, { 0, 1, 3 } }, { 6, 2 }, { 2, 6 } },
        { "rectangle", { { 0.0f, 0.0f }, { 8.0f, 8.0f }, { 8.0f, 0.0f }, { 0.0f, 8.0f } }, { { 0, 1, 2 }, { 0, 1, 3 } }, { 2, 6 }, { 9, 2 } }
    };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    int i, j;

    software = createSurfaceRenderer(18, 10, &surface);
    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(shapes); ++i) {
        int different = 0;
        int wrong = 0;

        SDL_zeroa(vertices);
        for (j = 0; j < 4; ++j) {
            vertices[j].position = shapes[i].xy[j];
            vertices[j].color.r = 1.0f;
            vertices[j].color.a = 1.0f;
        }

        for (j = 0; j < 72; ++j) {
            const int *first = shapes[i].triangles[j / 36];
            const int *second = shapes[i].triangles[1 - j / 36];
            const int *order1 = orders[(j / 6) % 6];
            const int *order2 = orders[j % 6];
            SDL_Surface *together;
            int indices[6];
            int k;

            for (k = 0; k < 3; ++k) {
                indices[k] = first[order1[k]];
                indices[3 + k] = second[order2[k]];
            }

            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, 4, indices, 6))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            together = SDL_DuplicateSurface(surface);
            if (!together) {
                SDLTest_AssertCheck(together != NULL, "Verify SDL_DuplicateSurface() result");
                break;
            }

            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, 4, &indices[0], 3))
            CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, 4, &indices[3], 3))
            CHECK_FUNC(SDL_FlushRenderer, (software))

            if (!samePixels(together, surface)) {
                ++different;
            }
            if (countPixels(together, shapes[i].inside.x, shapes[i].inside.y, 1, 1, 0xFF0000) != 1 ||
                countPixels(together, shapes[i].outside.x, shapes[i].outside.y, 1, 1, 0x000000) != 1) {
                ++wrong;
            }
            SDL_DestroySurface(together);
        }
        SDLTest_AssertCheck(different == 0, "Validate %s in one call against two calls, expected: 0 of 72 orders are different, got: %d", shapes[i].name, different);
        SDLTest_AssertCheck(wrong == 0, "Validate a pixel inside and one outside of %s, expected: 0 of 72 orders are wrong, got: %d", shapes[i].name, wrong);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Create a 2x2 texture that is red, green in the first row and blue, white in the second row
 */
static SDL_Texture *createFourColorTexture(SDL_Renderer *target)
{
    const Uint32 pixels[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF };
    SDL_Texture *texture = SDL_CreateTexture(target, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 2, 2);

    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    if (texture) {
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 2 * sizeof(pixels[0])))
        CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))
    }
    return texture;
}

/**
 * Tests rectangles with rotated and flipped texture coordinates
 */
static int SDLCALL render_testGeometryRotatedUV(void *arg)
{
    /* The corners of the rectangle and of the texture, and the color of the texture there */
    static const SDL_FPoint corners[4] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
    static const Uint32 colors[4] = { 0xFF0000, 0x00FF00, 0xFFFFFF, 0x0000FF };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Surface *together;
    SDL_Renderer *software;
    SDL_Texture *texture;
    int rotation, flip, i;

    software = createSurfaceRenderer(16, 16, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    texture = createFourColorTexture(software);
    setRectangle(vertices, 0.0f, 0.0f, 16.0f, 16.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    for (flip = 0; flip < 2; ++flip) {
        for (rotation = 0; rotation < 4; ++rotation) {
            for (i = 0; i < 4; ++i) {
                vertices[i].tex_coord = corners[(flip ? rotation + 4 - i : rotation + i) % 4];
            }
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
            CHECK_FUNC(SDL_FlushRenderer, (software))

            /* Each quarter of the rectangle has the color of the texture at its corner */
            for (i = 0; i < 4; ++i) {
                const Uint32 color = colors[(flip ? rotation + 4 - i : rotation + i) % 4];
                const int count = countPixels(surface, (int)corners[i].x * 8, (int)corners[i].y * 8, 8, 8, color);
                SDLTest_AssertCheck(count == 64, "Validate corner %d with rotation %d%s, expected: 64 pixels of color %.6" SDL_PRIx32 ", got: %d",
                                    i, rotation * 90, flip ? " and flip" : "", color, count);
            }
        }
    }

    /* One corner is moved, so the coordinates are not a rectangle at all */
    for (i = 0; i < 8; ++i) {
        int j;

        for (j = 0; j < 4; ++j) {
            vertices[j].tex_coord = corners[j];
        }
        if (i < 4) {
            vertices[i].tex_coord.x = 0.5f;
        } else {
            vertices[i - 4].tex_coord.y = 0.5f;
        }
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        together = SDL_DuplicateSurface(surface);
        SDLTest_AssertCheck(together != NULL, "Verify SDL_DuplicateSurface() result");
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, &rectangleIndices[0], 3))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, &rectangleIndices[3], 3))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        if (together) {
            SDLTest_AssertCheck(samePixels(together, surface), "Validate that moving %s of corner %d gives the same picture in one and in two calls", i < 4 ? "U" : "V", i % 4);
            SDL_DestroySurface(together);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that every texel can be selected with texture coordinates that are divided by the size of the texture
 */
static int SDLCALL render_testGeometryTexelEdges(void *arg)
{
    const int max_size = 128;
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    Uint32 *pixels;
    int vertical, size, i;

    software = createSurfaceRenderer(max_size, max_size, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    pixels = (Uint32 *)SDL_malloc(max_size * sizeof(*pixels));
    SDLTest_AssertCheck(pixels != NULL, "Verify SDL_malloc() result");
    if (pixels) {
        for (i = 0; i < max_size; ++i) {
            pixels[i] = 0xFF000000 | (Uint32)((i + 1) * 0x010100) | (Uint32)(255 - i);
        }
    }

    for (vertical = 0; vertical < 2 && pixels; ++vertical) {
        int total = 0;
        int wrong = 0;

        for (size = 2; size <= max_size; ++size) {
            const int w = vertical ? 1 : size;
            const int h = vertical ? size : 1;
            SDL_Texture *texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (!texture) {
                SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
                break;
            }
            CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, w * sizeof(*pixels)))
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))

            /* Draw the texture one texel at a time, which has to give a copy of it */
            CHECK_FUNC(SDL_RenderClear, (software))
            for (i = 0; i < size; ++i) {
                const float start = (float)i / (float)size;
                const float end = (float)(i + 1) / (float)size;
                if (vertical) {
                    setRectangle(vertices, 0.0f, (float)i, 1.0f, 1.0f, 0.0f, start, 1.0f, end);
                } else {
                    setRectangle(vertices, (float)i, 0.0f, 1.0f, 1.0f, start, 0.0f, end, 1.0f);
                }
                CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
            }
            CHECK_FUNC(SDL_FlushRenderer, (software))

            for (i = 0; i < size; ++i) {
                const int x = vertical ? 0 : i;
                const int y = vertical ? i : 0;
                ++total;
                if (countPixels(surface, x, y, 1, 1, pixels[i] & 0xFFFFFF) != 1) {
                    ++wrong;
                }
            }
            SDL_DestroyTexture(texture);
        }
        SDLTest_AssertCheck(wrong == 0, "Validate texels selected with %s, expected: 0 of %d are wrong, got: %d", vertical ? "V" : "U", total, wrong);
    }

    SDL_free(pixels);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests rectangles with texture coordinates that select a single texel, or a single row or column
 */
static int SDLCALL render_testGeometrySingleTexel(void *arg)
{
    static const struct
    {
        const char *name;
        float min_u, min_v, max_u, max_v;
        Uint32 top_left, bottom_right;
    } tests[] = {
        { "the center of a texel", 0.25f, 0.75f, 0.25f, 0.75f, 0x0000FF, 0x0000FF },
        { "the corner of the texture", 1.0f, 1.0f, 1.0f, 1.0f, 0xFFFFFF, 0xFFFFFF },
        { "a part of a texel", 0.95f, 0.05f, 0.55f, 0.45f, 0x00FF00, 0x00FF00 },
        { "a column", 0.25f, 0.0f, 0.25f, 1.0f, 0xFF0000, 0x0000FF },
        { "a flipped column", 0.75f, 1.0f, 0.75f, 0.0f, 0xFFFFFF, 0x00FF00 },
        { "a row", 0.0f, 0.75f, 1.0f, 0.75f, 0x0000FF, 0xFFFFFF }
    };
    const SDL_FRect whole = { 0.0f, 0.0f, 2.0f, 2.0f };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Texture *texture;
    SDL_BlendMode mode = SDL_BLENDMODE_INVALID;
    Uint8 r = 0, g = 0, b = 0, a = 0;
    int i, count;

    software = createSurfaceRenderer(16, 16, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    texture = createFourColorTexture(software);

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        /* Drawing the texture as a whole lets the renderer keep it RLE encoded */
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &whole))
        CHECK_FUNC(SDL_FlushRenderer, (software))

        setRectangle(vertices, 0.0f, 0.0f, 16.0f, 16.0f, tests[i].min_u, tests[i].min_v, tests[i].max_u, tests[i].max_v);
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        count = countPixels(surface, 0, 0, 8, 8, tests[i].top_left);
        SDLTest_AssertCheck(count == 64, "Validate top left quarter with %s, expected: 64 pixels of color %.6" SDL_PRIx32 ", got: %d", tests[i].name, tests[i].top_left, count);
        count = countPixels(surface, 8, 8, 8, 8, tests[i].bottom_right);
        SDLTest_AssertCheck(count == 64, "Validate bottom right quarter with %s, expected: 64 pixels of color %.6" SDL_PRIx32 ", got: %d", tests[i].name, tests[i].bottom_right, count);
    }

    /* The color of the vertices and the blend mode of the texture are used as well: white * magenta + green */
    setRectangle(vertices, 0.0f, 0.0f, 16.0f, 16.0f, 0.75f, 0.75f, 0.75f, 0.75f);
    for (i = 0; i < 4; ++i) {
        vertices[i].color.g = 0.0f;
    }
    CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_ADD))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 128, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    count = countPixels(surface, 0, 0, 16, 16, 0xFF80FF);
    SDLTest_AssertCheck(count == 256, "Validate added color, expected: 256 pixels of color ff80ff, got: %d", count);

    /* The box can be a lot larger than the output, and the state for other draws doesn't change */
    setRectangle(vertices, -50000.0f, -50000.0f, 100000.0f, 100000.0f, 0.25f, 0.75f, 0.25f, 0.75f);
    CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_BLEND))
    CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_MOD))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    count = countPixels(surface, 0, 0, 16, 16, 0x0000FF);
    SDLTest_AssertCheck(count == 256, "Validate a large box, expected: 256 pixels of color 0000ff, got: %d", count);
    CHECK_FUNC(SDL_GetRenderDrawBlendMode, (software, &mode))
    CHECK_FUNC(SDL_GetRenderDrawColor, (software, &r, &g, &b, &a))
    SDLTest_AssertCheck(mode == SDL_BLENDMODE_MOD && r == 0 && g == 128 && b == 0 && a == 255,
                        "Validate draw blend mode and color, expected: %" SDL_PRIu32 " and 0,128,0,255, got: %" SDL_PRIu32 " and %d,%d,%d,%d", (SDL_BlendMode)SDL_BLENDMODE_MOD, mode, r, g, b, a);

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Check the color of a pixel, which can be off by 2 because of rounding
 */
static void checkBlendedPixel(SDL_Surface *surface, int x, int y, int r, int g, int b, const char *what)
{
    Uint8 actual_r = 0, actual_g = 0, actual_b = 0, actual_a = 0;

    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &actual_r, &actual_g, &actual_b, &actual_a))
    SDLTest_AssertCheck(SDL_abs(actual_r - r) <= 2 && SDL_abs(actual_g - g) <= 2 && SDL_abs(actual_b - b) <= 2,
                        "Validate %s, expected: %d,%d,%d, got: %d,%d,%d", what, r, g, b, actual_r, actual_g, actual_b);
}

/**
 * Tests that geometry without a texture uses the draw blend mode
 */
static int SDLCALL render_testGeometryBlendMode(void *arg)
{
    /* The color is 255,128,0 with an alpha of 128, the background is 100,60,200 */
    static const struct
    {
        const char *name;
        SDL_BlendMode mode;
        int r, g, b;
    } tests[] = {
        { "SDL_BLENDMODE_NONE", SDL_BLENDMODE_NONE, 255, 128, 0 },
        { "SDL_BLENDMODE_BLEND", SDL_BLENDMODE_BLEND, 178, 94, 100 },
        { "SDL_BLENDMODE_ADD", SDL_BLENDMODE_ADD, 228, 124, 200 },
        { "SDL_BLENDMODE_MOD", SDL_BLENDMODE_MOD, 100, 30, 0 }
    };
    /* A rectangle on the left, and a triangle on the right with its right angle at the bottom left */
    static const int indices[9] = { 0, 1, 2, 0, 2, 3, 4, 5, 6 };
    SDL_Vertex vertices[8];
    SDL_Surface *surface;
    SDL_Renderer *software;
    int i;

    software = createSurfaceRenderer(16, 8, &surface);
    if (!software) {
        return TEST_ABORTED;
    }

    setRectangle(&vertices[0], 0.0f, 0.0f, 8.0f, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    setRectangle(&vertices[4], 8.0f, 0.0f, 8.0f, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    vertices[5] = vertices[7];
    for (i = 0; i < 8; ++i) {
        vertices[i].color.g = 128 / 255.0f;
        vertices[i].color.b = 0.0f;
        vertices[i].color.a = 128 / 255.0f;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_BlendMode mode = SDL_BLENDMODE_INVALID;

        SDLTest_AssertPass("Drawing with %s", tests[i].name);
        CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, tests[i].mode))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 100, 60, 200, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, 8, indices, 9))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkBlendedPixel(surface, 4, 4, tests[i].r, tests[i].g, tests[i].b, "a rectangle");
        checkBlendedPixel(surface, 10, 6, tests[i].r, tests[i].g, tests[i].b, "a triangle after a rectangle");
        checkBlendedPixel(surface, 14, 1, 100, 60, 200, "the background");

        CHECK_FUNC(SDL_GetRenderDrawBlendMode, (software, &mode))
        SDLTest_AssertCheck(mode == tests[i].mode, "Validate the draw blend mode afterwards, expected: %" SDL_PRIu32 ", got: %" SDL_PRIu32, tests[i].mode, mode);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that geometry ignores the color and alpha mod of a texture, and doesn't change them
 */
static int SDLCALL render_testGeometryTextureMod(void *arg)
{
    /* The renderer supports only the first one directly, the other one is converted behind the scenes */
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565 };
    const Uint32 white = 0xFFFFFFFF;
    const SDL_FRect rect = { 0.0f, 0.0f, 8.0f, 8.0f };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    int i, count;

    software = createSurfaceRenderer(8, 8, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    setRectangle(vertices, 0.0f, 0.0f, 8.0f, 8.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    for (i = 0; i < 4; ++i) {
        vertices[i].color.r = 0.0f;
        vertices[i].color.b = 0.0f;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        SDL_Texture *texture = SDL_CreateTexture(software, formats[i], SDL_TEXTUREACCESS_STATIC, 1, 1);
        Uint8 r = 0, g = 0, b = 0, a = 0;

        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result for %s", name);
        if (!texture) {
            continue;
        }
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, &white, sizeof(white)))
        CHECK_FUNC(SDL_SetTextureColorMod, (texture, 255, 0, 51))
        CHECK_FUNC(SDL_SetTextureAlphaMod, (texture, 250))

        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        count = countPixels(surface, 0, 0, 8, 8, 0x00FF00);
        SDLTest_AssertCheck(count == 64, "Validate geometry with a %s texture, expected: 64 green pixels, got: %d", name, count);

        CHECK_FUNC(SDL_GetTextureColorMod, (texture, &r, &g, &b))
        CHECK_FUNC(SDL_GetTextureAlphaMod, (texture, &a))
        SDLTest_AssertCheck(r == 255 && g == 0 && b == 51 && a == 250, "Validate color and alpha mod of a %s texture, expected: 255,0,51,250, got: %d,%d,%d,%d", name, r, g, b, a);

        CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &rect))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        count = countPixels(surface, 0, 0, 8, 8, 0xFF0033);
        SDLTest_AssertCheck(count == 64, "Validate the %s texture drawn afterwards, expected: 64 pixels of color ff0033, got: %d", name, count);

        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that tiles fill the whole destination if its size is not a multiple of the tile size
 */
static int SDLCALL render_testBlitTiledPartial(void *arg)
{
    const int max_size = 60;
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Texture *texture;
    Uint32 pixels[8 * 8];
    int tile, scale, size, i, x, y;

    software = createSurfaceRenderer(max_size + 1, max_size + 1, &surface);
    if (!software) {
        return TEST_ABORTED;
    }

    /* Every texel has a different color */
    for (i = 0; i < SDL_arraysize(pixels); ++i) {
        pixels[i] = 0xFF000000 | (Uint32)((i + 1) * 0x010203);
    }
    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 8, 8);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 8 * sizeof(pixels[0])))
    CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))

    for (tile = 3; tile <= 7; ++tile) {
        for (scale = 1; scale <= 2; ++scale) {
            const SDL_FRect src = { 1.0f, 0.0f, (float)tile, (float)tile };
            int total = 0;
            int wrong = 0;

            for (size = scale; size <= max_size; size += scale) {
                const SDL_FRect dst = { 0.0f, 0.0f, (float)size, (float)size };
                bool filled = true;

                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_RenderTextureTiled, (software, texture, &src, (float)scale, &dst))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                for (y = 0; y <= size; ++y) {
                    for (x = 0; x <= size; ++x) {
                        const int texel = ((y / scale) % tile) * 8 + 1 + ((x / scale) % tile);
                        const Uint32 expected = (x < size && y < size) ? (pixels[texel] & 0xFFFFFF) : 0;
                        if (countPixels(surface, x, y, 1, 1, expected) != 1) {
                            filled = false;
                        }
                    }
                }
                ++total;
                if (!filled) {
                    ++wrong;
                }
            }
            SDLTest_AssertCheck(wrong == 0, "Validate %dx%d tiles with scale %d, expected: 0 of %d sizes are wrong, got: %d", tile, tile, scale, total, wrong);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that repeated points in lines are blended only once with the line method that uses geometry
 */
static int SDLCALL render_testLinesRepeatedPoints(void *arg)
{
    static const struct
    {
        const char *name;
        int count;
        SDL_FPoint points[7];
        int pixels;
    } tests[] = {
        { "a line", 2, { { 2, 2 }, { 8, 2 } }, 7 },
        { "a line without a length", 2, { { 2, 2 }, { 2, 2 } }, 1 },
        { "three times the same point", 3, { { 2, 2 }, { 2, 2 }, { 2, 2 } }, 1 },
        { "a repeated first point", 3, { { 2, 2 }, { 2, 2 }, { 8, 2 } }, 7 },
        { "a repeated point in the middle", 5, { { 2, 2 }, { 8, 2 }, { 8, 2 }, { 8, 2 }, { 8, 6 } }, 11 },
        { "a repeated last point", 3, { { 2, 2 }, { 2, 6 }, { 2, 6 } }, 5 },
        { "a closed line", 5, { { 2, 2 }, { 8, 2 }, { 8, 6 }, { 2, 6 }, { 2, 2 } }, 20 },
        { "a closed line with repeated ends", 7, { { 2, 2 }, { 2, 2 }, { 8, 2 }, { 8, 6 }, { 2, 6 }, { 2, 2 }, { 2, 2 } }, 20 }
    };
    SDL_Surface *surface;
    SDL_Renderer *software;
    int i, x, y;

    software = createSurfaceRenderer(16, 16, &surface);
    if (!software) {
        return TEST_ABORTED;
    }

    /* Lines are always drawn as geometry with a logical presentation */
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 16, 16, SDL_LOGICAL_PRESENTATION_STRETCH))
    CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_BLEND))

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        int once = 0;
        int wrong = 0;

        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 255, 255, 128))
        CHECK_FUNC(SDL_RenderLines, (software, tests[i].points, tests[i].count))
        CHECK_FUNC(SDL_FlushRenderer, (software))

        for (y = 0; y < 16; ++y) {
            for (x = 0; x < 16; ++x) {
                Uint8 r = 0, g = 0, b = 0, a = 0;
                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, &a))
                if (SDL_abs(r - 128) <= 2) {
                    ++once;
                } else if (r != 0) {
                    ++wrong;
                }
            }
        }
        SDLTest_AssertCheck(once == tests[i].pixels && wrong == 0, "Validate %s, expected: %d pixels blended once and 0 more often, got: %d and %d",
                            tests[i].name, tests[i].pixels, once, wrong);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests texture state changes
 */
static int SDLCALL render_testTextureState(void *arg)
{
    const Uint8 pixels[8] = {
        0x00, 0x00, 0x00, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF
    };
    const SDL_Color expected[] = {
        /* Step 0: plain copy */
        { 0x00, 0x00, 0x00, 0xFF },
        { 0xFF, 0xFF, 0xFF, 0xFF },
        /* Step 1: color mod to red */
        { 0x00, 0x00, 0x00, 0xFF },
        { 0xFF, 0x00, 0x00, 0xFF },
        /* Step 2: alpha mod to 128 (cleared to green) */
        { 0x00, 0x7F, 0x00, 0xFF },
        { 0x80, 0xFF, 0x80, 0xFF },
        /* Step 3: nearest stretch */
        { 0xFF, 0xFF, 0xFF, 0xFF },
        { 0x00, 0xFF, 0x00, 0xFF },
        /* Step 4: linear stretch */
        { 0x80, 0x80, 0x80, 0xFF },
        { 0x00, 0xFF, 0x00, 0xFF },
    };
    SDL_Texture *texture;
    SDL_Rect rect;
    SDL_FRect dst;
    int i;

    /* Clear surface to green */
    SDL_SetRenderDrawColor(renderer, 0, 255, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(renderer);

    /* Create 2-pixel surface. */
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 2, 1);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    if (texture == NULL) {
        return TEST_ABORTED;
    }
    SDL_UpdateTexture(texture, NULL, pixels, sizeof(pixels));

    dst.x = 0.0f;
    dst.y = 0.0f;
    dst.w = 2.0f;
    dst.h = 1.0f;

    /* Step 0: plain copy */
    SDL_RenderTexture(renderer, texture, NULL, &dst);
    dst.y += 1;

    /* Step 1: color mod to red */
    SDL_SetTextureColorMod(texture, 0xFF, 0x00, 0x00);
    SDL_RenderTexture(renderer, texture, NULL, &dst);
    SDL_SetTextureColorMod(texture, 0xFF, 0xFF, 0xFF);
    dst.y += 1;

    /* Step 2: alpha mod to 128 */
    SDL_SetTextureAlphaMod(texture, 0x80);
    SDL_RenderTexture(renderer, texture, NULL, &dst);
    SDL_SetTextureAlphaMod(texture, 0xFF);
    dst.y += 1;

    /* Step 3: nearest stretch */
    // Offset by a quarter pixel so the pixel center doesn't sample exactly on the texel boundary,
    // where the nearest texel chosen varies between implementations.
    dst.x = -0.25f;
    dst.w = 1;
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    SDL_RenderTexture(renderer, texture, NULL, &dst);
    dst.x = 0.0f;
    dst.y += 1;

    /* Step 4: linear stretch */
    dst.w = 1;
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    SDL_RenderTexture(renderer, texture, NULL, &dst);
    dst.y += 1;

    /* Verify results */
    rect.x = 0;
    rect.y = 0;
    rect.w = 2;
    rect.h = 1;
    for (i = 0; i < SDL_arraysize(expected); ) {
        const int MAX_DELTA = 1;
        SDL_Color actual;
        int deltaR, deltaG, deltaB, deltaA;
        SDL_Surface *surface = SDL_RenderReadPixels(renderer, &rect);

        SDL_ReadSurfacePixel(surface, 0, 0, &actual.r, &actual.g, &actual.b, &actual.a);
        deltaR = (actual.r - expected[i].r);
        deltaG = (actual.g - expected[i].g);
        deltaB = (actual.b - expected[i].b);
        deltaA = (actual.a - expected[i].a);
        SDLTest_AssertCheck(SDL_abs(deltaR) <= MAX_DELTA &&
                            SDL_abs(deltaG) <= MAX_DELTA &&
                            SDL_abs(deltaB) <= MAX_DELTA &&
                            SDL_abs(deltaA) <= MAX_DELTA,
                            "Validate left pixel at step %d, expected %d,%d,%d,%d, got %d,%d,%d,%d", i/2,
                            expected[i].r, expected[i].g, expected[i].b, expected[i].a,
                            actual.r, actual.g, actual.b, actual.a);
        ++i;

        SDL_ReadSurfacePixel(surface, 1, 0, &actual.r, &actual.g, &actual.b, &actual.a);
        deltaR = (actual.r - expected[i].r);
        deltaG = (actual.g - expected[i].g);
        deltaB = (actual.b - expected[i].b);
        deltaA = (actual.a - expected[i].a);
        SDLTest_AssertCheck(SDL_abs(deltaR) <= MAX_DELTA &&
                            SDL_abs(deltaG) <= MAX_DELTA &&
                            SDL_abs(deltaB) <= MAX_DELTA &&
                            SDL_abs(deltaA) <= MAX_DELTA,
                            "Validate right pixel at step %d, expected %d,%d,%d,%d, got %d,%d,%d,%d", i/2,
                            expected[i].r, expected[i].g, expected[i].b, expected[i].a,
                            actual.r, actual.g, actual.b, actual.a);
        ++i;

        SDL_DestroySurface(surface);

        rect.y += 1;
    }

    /* Clean up. */
    SDL_DestroyTexture(texture);

    return TEST_COMPLETED;
}

static void CheckUniformColor(float expected)
{
    SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
    if (surface) {
        const float epsilon = 0.001f;
        float r, g, b, a;
        CHECK_FUNC(SDL_ReadSurfacePixelFloat, (surface, 0, 0, &r, &g, &b, &a));
        SDLTest_AssertCheck(
            SDL_fabs(r - expected) <= epsilon &&
            SDL_fabs(g - expected) <= epsilon &&
            SDL_fabs(b - expected) <= epsilon &&
            a == 1.0f,
            "Check color, expected %g,%g,%g,%g, got %g,%g,%g,%g",
            expected, expected, expected, 1.0f, r, g, b, a);
        SDL_DestroySurface(surface);
    } else {
        SDLTest_AssertCheck(surface != NULL, "Validate result from SDL_RenderReadPixels, got NULL, %s", SDL_GetError());
    }
}

/**
 * Tests colorspace support (sRGB -> linear)
 */
static int SDLCALL render_testColorspaceLinear(void *arg)
{
    SDL_PropertiesID props;
    SDL_Texture *texture;
    Uint32 pixel = 0xFF404040;

    SDL_DestroyRenderer(renderer);

    props = SDL_CreateProperties();
#ifdef SDL_PLATFORM_EMSCRIPTEN
    // Something about falling back to the software renderer and failing causes  window surface updates to fail in video_getWindowSurface()
    // Adding this as a workaround to prevent software fallback until we figure this out.
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "opengles2");
#endif
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
    renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    if (!renderer) {
        SDLTest_Log("Skipping test render_testColorspaceLinear, couldn't create a linear colorspace renderer");
        return TEST_SKIPPED;
    }

    /* Verify conversion between sRGB and linear colorspaces */
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    SDLTest_AssertPass("Create texture");
    SDLTest_AssertCheck(texture != NULL, "Check SDL_CreateTexture result");
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, &pixel, sizeof(pixel)));

    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.0f);

    SDLTest_AssertPass("Checking sRGB clear 0x40");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.0512695f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB draw 0x40");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderPoint, (renderer, 0.0f, 0.0f));
    CheckUniformColor(0.0512695f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB texture 0x40");
    CHECK_FUNC(SDL_RenderTexture, (renderer, texture, NULL, NULL));
    CheckUniformColor(0.0512695f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDL_SetRenderColorScale(renderer, 2.0f);

    SDLTest_AssertPass("Checking sRGB clear 0x40 with color scale 2.0");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.102478f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB draw 0x40 with color scale 2.0f");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderPoint, (renderer, 0.0f, 0.0f));
    CheckUniformColor(0.102478f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB texture 0x40 with color scale 2.0f");
    CHECK_FUNC(SDL_RenderTexture, (renderer, texture, NULL, NULL));
    CheckUniformColor(0.102478f);

    SDL_DestroyTexture(texture);

    return TEST_COMPLETED;
}

/**
 * Tests colorspace support (linear -> sRGB)
 */
static int SDLCALL render_testColorspaceSRGB(void *arg)
{
    bool supports_float_textures;
    const SDL_PixelFormat *texture_formats;
    int i;
    SDL_Texture *texture;
    float pixel[4] = { 0.25f, 0.25f, 0.25f, 1.0f };

    supports_float_textures = false;
    texture_formats = (const SDL_PixelFormat *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, NULL);
    if (texture_formats) {
        for (i = 0; texture_formats[i] != SDL_PIXELFORMAT_UNKNOWN; ++i) {
            if (SDL_ISPIXELFORMAT_FLOAT(texture_formats[i])) {
                supports_float_textures = true;
                break;
            }
        }
    }
    if (!supports_float_textures) {
        SDLTest_Log("Skipping test render_testColorspaceSRGB, renderer doesn't support float textures");
        return TEST_SKIPPED;
    }

    /* Verify conversion between sRGB and linear colorspaces */
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_TEXTUREACCESS_STATIC, 1, 1);
    SDLTest_AssertPass("Create texture");
    SDLTest_AssertCheck(texture != NULL, "Check SDL_CreateTexture result");
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, &pixel, sizeof(pixel)));

    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.0f);

    SDLTest_AssertPass("Checking sRGB clear 0x40");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.25098f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB draw 0x40");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderPoint, (renderer, 0.0f, 0.0f));
    CheckUniformColor(0.25098f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking linear texture 0.25");
    CHECK_FUNC(SDL_RenderTexture, (renderer, texture, NULL, NULL));
    CheckUniformColor(0.537255f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDL_SetRenderColorScale(renderer, 2.0f);

    SDLTest_AssertPass("Checking sRGB clear 0x40 with color scale 2.0");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    CheckUniformColor(0.501961f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking sRGB draw 0x40 with color scale 2.0f");
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x40, 0x40, 0x40, 255));
    CHECK_FUNC(SDL_RenderPoint, (renderer, 0.0f, 0.0f));
    CheckUniformColor(0.501961f);

    /* Clear target to 0 */
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0, 0, 0, 255));
    CHECK_FUNC(SDL_RenderClear, (renderer));

    SDLTest_AssertPass("Checking linear texture 0.25 with color scale 2.0f");
    CHECK_FUNC(SDL_RenderTexture, (renderer, texture, NULL, NULL));
    CheckUniformColor(0.737255f);

    SDL_DestroyTexture(texture);

    return TEST_COMPLETED;
}

/* A small YUV picture, the chroma samples have the resolution of the format */
#define YUV_PICTURE_SIZE 8

typedef struct
{
    SDL_PixelFormat format;
    int w, h;
    Uint8 y[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE];
    Uint8 u[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE];
    Uint8 v[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE];
} YUVPicture;

/**
 * Get the number of luma samples that share a chroma sample
 */
static void getChromaSubsampling(SDL_PixelFormat format, int *x, int *y)
{
    switch (format) {
    case SDL_PIXELFORMAT_I444:
    case SDL_PIXELFORMAT_I4FL:
        *x = 1;
        *y = 1;
        break;
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
        *x = 2;
        *y = 1;
        break;
    default:
        *x = 2;
        *y = 2;
        break;
    }
}

/**
 * Fill a picture with a pattern of moderate colors, which are not clamped when they are converted to RGB
 */
static void initYUVPicture(YUVPicture *picture, SDL_PixelFormat format, int w, int h, int seed)
{
    int i, j;

    picture->format = format;
    picture->w = w;
    picture->h = h;
    for (j = 0; j < YUV_PICTURE_SIZE; ++j) {
        for (i = 0; i < YUV_PICTURE_SIZE; ++i) {
            const int n = seed + j * YUV_PICTURE_SIZE + i;
            picture->y[j][i] = (Uint8)(100 + (n * 7) % 61);
            picture->u[j][i] = (Uint8)(106 + (n * 5) % 43);
            picture->v[j][i] = (Uint8)(106 + (n * 11) % 41);
        }
    }
}

/**
 * Replace a part of a picture, this is what an update of a texture should do.
 *
 * The chroma samples of an odd position are shared with the previous pixel.
 */
static void updateYUVPicture(YUVPicture *picture, const SDL_Rect *rect, const YUVPicture *update)
{
    int sub_x, sub_y, i, j;

    getChromaSubsampling(picture->format, &sub_x, &sub_y);
    for (j = 0; j < rect->h; ++j) {
        for (i = 0; i < rect->w; ++i) {
            picture->y[rect->y + j][rect->x + i] = update->y[j][i];
        }
    }
    for (j = 0; j < (rect->h + sub_y - 1) / sub_y; ++j) {
        for (i = 0; i < (rect->w + sub_x - 1) / sub_x; ++i) {
            picture->u[rect->y / sub_y + j][rect->x / sub_x + i] = update->u[j][i];
            picture->v[rect->y / sub_y + j][rect->x / sub_x + i] = update->v[j][i];
        }
    }
}

/**
 * Write a sample into a plane of 8-bit or 16-bit samples
 */
static void writeYUVSample(Uint8 *plane, int index, Uint8 value, bool wide)
{
    if (wide) {
        const Uint16 value16 = (Uint16)(value << 8);
        SDL_memcpy(plane + index * sizeof(value16), &value16, sizeof(value16));
    } else {
        plane[index] = value;
    }
}

/**
 * Create the pixels of a picture with all planes in one block, the parts of the rows that are not used are white
 */
static Uint8 *createYUVPixels(const YUVPicture *picture, int padding, Uint8 *planes[3], int pitches[3])
{
    const SDL_PixelFormat format = picture->format;
    const bool wide = (format == SDL_PIXELFORMAT_I0FL || format == SDL_PIXELFORMAT_I4FL);
    const int bpp = wide ? 2 : 1;
    int sub_x, sub_y, chroma_w, chroma_h, luma_step, chroma_step;
    size_t size;
    Uint8 *pixels;
    int i, j;

    getChromaSubsampling(format, &sub_x, &sub_y);
    chroma_w = (picture->w + sub_x - 1) / sub_x;
    chroma_h = (picture->h + sub_y - 1) / sub_y;

    /* The offsets of the planes, in the order Y, U, V */
    size_t offsets[3] = { 0, 0, 0 };
    switch (format) {
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
        pitches[0] = pitches[1] = pitches[2] = 4 * chroma_w + 4 * padding;
        offsets[0] = (format == SDL_PIXELFORMAT_UYVY) ? 1 : 0;
        offsets[1] = (format == SDL_PIXELFORMAT_UYVY) ? 0 : (format == SDL_PIXELFORMAT_YUY2) ? 1 : 3;
        offsets[2] = (format == SDL_PIXELFORMAT_UYVY) ? 2 : (format == SDL_PIXELFORMAT_YUY2) ? 3 : 1;
        size = (size_t)pitches[0] * picture->h;
        luma_step = 2;
        chroma_step = 4;
        break;
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
        pitches[0] = picture->w + padding;
        pitches[1] = pitches[2] = 2 * ((pitches[0] + 1) / 2);
        offsets[1] = (size_t)pitches[0] * picture->h + (format == SDL_PIXELFORMAT_NV21 ? 1 : 0);
        offsets[2] = (size_t)pitches[0] * picture->h + (format == SDL_PIXELFORMAT_NV21 ? 0 : 1);
        size = (size_t)pitches[0] * picture->h + (size_t)pitches[1] * chroma_h;
        luma_step = 1;
        chroma_step = 2;
        break;
    default:
        pitches[0] = (picture->w + padding) * bpp;
        pitches[1] = pitches[2] = ((picture->w + padding + sub_x - 1) / sub_x) * bpp;
        offsets[1] = (size_t)pitches[0] * picture->h;
        offsets[2] = offsets[1] + (size_t)pitches[1] * chroma_h;
        size = offsets[2] + (size_t)pitches[2] * chroma_h;
        if (format == SDL_PIXELFORMAT_YV12) {
            const size_t offset = offsets[1];
            offsets[1] = offsets[2];
            offsets[2] = offset;
        }
        luma_step = 1;
        chroma_step = 1;
        break;
    }

    pixels = (Uint8 *)SDL_malloc(size);
    if (!pixels) {
        return NULL;
    }
    SDL_memset(pixels, 0xFF, size);
    for (i = 0; i < 3; ++i) {
        planes[i] = pixels + offsets[i];
    }

    for (j = 0; j < picture->h; ++j) {
        for (i = 0; i < picture->w; ++i) {
            writeYUVSample(planes[0] + j * pitches[0], i * luma_step, picture->y[j][i], wide);
        }
    }
    for (j = 0; j < chroma_h; ++j) {
        for (i = 0; i < chroma_w; ++i) {
            writeYUVSample(planes[1] + j * pitches[1], i * chroma_step, picture->u[j][i], wide);
            writeYUVSample(planes[2] + j * pitches[2], i * chroma_step, picture->v[j][i], wide);
        }
    }
    return pixels;
}

/**
 * Update a texture with a picture, either with SDL_UpdateTexture() or with the function that takes separate planes
 */
static bool updateYUVTexture(SDL_Texture *texture, const SDL_Rect *rect, const YUVPicture *picture, int padding, bool separate_planes)
{
    Uint8 *planes[3] = { NULL, NULL, NULL };
    int pitches[3] = { 0, 0, 0 };
    bool result = false;
    Uint8 *pixels = createYUVPixels(picture, padding, planes, pitches);

    if (pixels) {
        if (!separate_planes) {
            result = SDL_UpdateTexture(texture, rect, pixels, pitches[0]);
        } else if (picture->format == SDL_PIXELFORMAT_NV12 || picture->format == SDL_PIXELFORMAT_NV21) {
            result = SDL_UpdateNVTexture(texture, rect, planes[0], pitches[0], SDL_min(planes[1], planes[2]), pitches[1]);
        } else {
            result = SDL_UpdateYUVTexture(texture, rect, planes[0], pitches[0], planes[1], pitches[1], planes[2], pitches[2]);
        }
        SDL_free(pixels);
    }
    return result;
}

/**
 * Create a texture with a picture
 */
static SDL_Texture *createYUVTexture(SDL_Renderer *target, SDL_TextureAccess access, const YUVPicture *picture)
{
    SDL_Texture *texture;
    SDL_PropertiesID props = SDL_CreateProperties();

    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, picture->format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, access);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, picture->w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, picture->h);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_BT601_LIMITED);
    texture = SDL_CreateTextureWithProperties(target, props);
    SDL_DestroyProperties(props);
    if (!texture) {
        SDLTest_AssertCheck(texture != NULL, "Create %s texture: %s", SDL_GetPixelFormatName(picture->format), SDL_GetError());
        return NULL;
    }
    CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))
    CHECK_FUNC(updateYUVTexture, (texture, NULL, picture, 0, false))
    return texture;
}

/**
 * Draw a texture without scaling and get the pixels of the target surface
 */
static void renderYUVTexture(SDL_Renderer *target, SDL_Surface *surface, SDL_Texture *texture, Uint32 pixels[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE])
{
    SDL_FRect rect = { 0.0f, 0.0f, 0.0f, 0.0f };
    int j;

    CHECK_FUNC(SDL_GetTextureSize, (texture, &rect.w, &rect.h))
    CHECK_FUNC(SDL_RenderClear, (target))
    CHECK_FUNC(SDL_RenderTexture, (target, texture, NULL, &rect))
    CHECK_FUNC(SDL_FlushRenderer, (target))
    for (j = 0; j < YUV_PICTURE_SIZE; ++j) {
        SDL_memcpy(pixels[j], (const Uint8 *)surface->pixels + j * surface->pitch, YUV_PICTURE_SIZE * sizeof(pixels[j][0]));
    }
}

/**
 * Count the pixels in which a texture is different from a picture
 */
static int compareYUVTexture(SDL_Renderer *target, SDL_Surface *surface, SDL_Texture *texture, const YUVPicture *picture)
{
    Uint32 pixels[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE];
    Uint32 expected[YUV_PICTURE_SIZE][YUV_PICTURE_SIZE];
    int i, j, count = 0;
    SDL_Texture *reference = createYUVTexture(target, SDL_TEXTUREACCESS_STATIC, picture);

    if (!reference) {
        return -1;
    }
    renderYUVTexture(target, surface, texture, pixels);
    renderYUVTexture(target, surface, reference, expected);
    SDL_DestroyTexture(reference);
    for (j = 0; j < YUV_PICTURE_SIZE; ++j) {
        for (i = 0; i < YUV_PICTURE_SIZE; ++i) {
            if (pixels[j][i] != expected[j][i]) {
                ++count;
            }
        }
    }
    return count;
}

/**
 * Update every possible rectangle of a small texture and compare the result with a complete picture
 */
static void checkYUVUpdates(SDL_PixelFormat format, int w, int h, bool separate_planes)
{
    const char *function = !separate_planes ? "SDL_UpdateTexture" :
                           (format == SDL_PIXELFORMAT_NV12 || format == SDL_PIXELFORMAT_NV21) ? "SDL_UpdateNVTexture" : "SDL_UpdateYUVTexture";
    SDL_Renderer *software;
    SDL_Surface *surface;
    SDL_Texture *texture;
    YUVPicture picture, update;
    SDL_Rect rect, first = { 0, 0, 0, 0 };
    int failures = 0;

    software = createSurfaceRenderer(YUV_PICTURE_SIZE, YUV_PICTURE_SIZE, &surface);
    if (!software) {
        return;
    }
    for (rect.y = 0; rect.y < h; ++rect.y) {
        for (rect.x = 0; rect.x < w; ++rect.x) {
            for (rect.h = 1; rect.y + rect.h <= h; ++rect.h) {
                for (rect.w = 1; rect.x + rect.w <= w; ++rect.w) {
                    initYUVPicture(&picture, format, w, h, 0);
                    initYUVPicture(&update, format, rect.w, rect.h, 20);
                    texture = createYUVTexture(software, SDL_TEXTUREACCESS_STATIC, &picture);
                    if (texture) {
                        CHECK_FUNC(updateYUVTexture, (texture, &rect, &update, 0, separate_planes))
                        updateYUVPicture(&picture, &rect, &update);
                        if (compareYUVTexture(software, surface, texture, &picture) != 0) {
                            if (!failures) {
                                first = rect;
                            }
                            ++failures;
                        }
                        SDL_DestroyTexture(texture);
                    }
                }
            }
        }
    }
    SDLTest_AssertCheck(failures == 0, "%s() with parts of a %dx%d %s texture, expected: 0 wrong pictures, got: %d, the first one for %d,%d %dx%d",
                        function, w, h, SDL_GetPixelFormatName(format), failures, first.x, first.y, first.w, first.h);

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);
}

/**
 * Tests updating parts of NV12 and NV21 textures that are converted by SDL
 */
static int SDLCALL render_testUpdateNVTextureParts(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21 };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        checkYUVUpdates(formats[i], 6, 4, false);
        checkYUVUpdates(formats[i], 5, 5, false);
        checkYUVUpdates(formats[i], 6, 4, true);
        checkYUVUpdates(formats[i], 5, 5, true);
    }
    return TEST_COMPLETED;
}

/**
 * Tests updating YUV textures with rectangles outside of the texture
 */
static int SDLCALL render_testUpdateYUVTextureOutside(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12 };
    const SDL_Rect rects[] = {
        { SDL_MAX_SINT32 - 4, 0, 8, 8 },
        { 8, 0, 8, 8 },
        { 0, 20, 8, 8 },
        { 0, -20, 8, 8 },
        { 20, 0, 8, 8 },
        { -20, 0, 8, 8 },
        { 20, 20, 8, 8 },
    };
    SDL_Renderer *software;
    SDL_Surface *surface;
    int i, j, k;

    software = createSurfaceRenderer(YUV_PICTURE_SIZE, YUV_PICTURE_SIZE, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        YUVPicture picture, update;
        SDL_Texture *texture;

        initYUVPicture(&picture, formats[i], 8, 8, 0);
        initYUVPicture(&update, formats[i], 8, 8, 20);
        texture = createYUVTexture(software, SDL_TEXTUREACCESS_STATIC, &picture);
        if (!texture) {
            continue;
        }
        for (j = 0; j < SDL_arraysize(rects); ++j) {
            for (k = 0; k < 2; ++k) {
                const bool separate_planes = (k == 1);
                const bool result = updateYUVTexture(texture, &rects[j], &update, 0, separate_planes);
                const int count = compareYUVTexture(software, surface, texture, &picture);
                SDLTest_AssertCheck(result, "Update %d,%d %dx%d of an 8x8 %s texture with %s, expected: true, got: %s",
                                    rects[j].x, rects[j].y, rects[j].w, rects[j].h, name, separate_planes ? "separate planes" : "SDL_UpdateTexture()", result ? "true" : SDL_GetError());
                SDLTest_AssertCheck(count == 0, "Changed pixels, expected: 0, got: %d", count);
            }
        }
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests SDL_LockTextureToSurface() with rectangles outside of the texture
 */
static int SDLCALL render_testLockTextureToSurfaceOutside(void *arg)
{
    /* The second format is not supported by the software renderer, the pixels are converted when the texture is unlocked */
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565 };
    const SDL_Rect rects[] = {
        { 100, 0, 16, 16 },
        { 100, 8, 16, 16 },
        { -60, 0, 16, 16 },
        { 0, 100, 16, 16 },
        { 100, 100, 16, 16 },
    };
    const SDL_Rect partial = { 60, 40, 16, 16 };
    const SDL_Rect empty = { 8, 8, 0, 0 };
    const SDL_Rect huge = { 0, 0, SDL_MAX_SINT32, SDL_MAX_SINT32 };
    const int w = 64, h = 48;
    SDL_Renderer *software;
    SDL_Surface *surface, *locked;
    int i, j, count;

    software = createSurfaceRenderer(w, h, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        SDL_Texture *texture = SDL_CreateTexture(software, formats[i], SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_Surface *image = SDL_CreateSurface(w, h, formats[i]);
        SDLTest_AssertCheck(texture != NULL, "Create %s texture", name);
        SDLTest_AssertCheck(image != NULL, "Create %s surface", name);
        if (!texture || !image) {
            SDL_DestroySurface(image);
            continue;
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (image, NULL, SDL_MapSurfaceRGB(image, 0xFF, 0xFF, 0xFF)))
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, image->pixels, image->pitch))
        SDL_DestroySurface(image);

        for (j = 0; j < SDL_arraysize(rects); ++j) {
            bool ok;

            locked = NULL;
            ok = SDL_LockTextureToSurface(texture, &rects[j], &locked);
            SDLTest_AssertCheck(!ok, "Lock %d,%d %dx%d of a %dx%d %s texture, expected: false, got: %s",
                                rects[j].x, rects[j].y, rects[j].w, rects[j].h, w, h, name, ok ? "true" : "false");
            if (ok) {
                SDL_UnlockTexture(texture);
            }
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            count = countPixels(surface, 0, 0, w, h, 0xFFFFFF);
            SDLTest_AssertCheck(count == w * h, "Unchanged pixels, expected: %d, got: %d", w * h, count);
        }

        /* The part of a rectangle that is inside of the texture can be locked */
        locked = NULL;
        CHECK_FUNC(SDL_LockTextureToSurface, (texture, &partial, &locked))
        if (locked) {
            SDLTest_AssertCheck(locked->w == 4 && locked->h == 8, "Size of the locked surface, expected: 4x8, got: %dx%d", locked->w, locked->h);
            CHECK_FUNC(SDL_FillSurfaceRect, (locked, NULL, SDL_MapSurfaceRGB(locked, 0xFF, 0x00, 0x00)))
            SDL_UnlockTexture(texture);
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            count = countPixels(surface, 60, 40, 4, 8, 0xFF0000);
            SDLTest_AssertCheck(count == 32, "Red pixels in the locked part, expected: 32, got: %d", count);
        }

        /* An empty rectangle isn't an error, and a huge one contains the texture */
        locked = NULL;
        CHECK_FUNC(SDL_LockTextureToSurface, (texture, &huge, &locked))
        if (locked) {
            SDLTest_AssertCheck(locked->w == w && locked->h == h, "Size of the locked surface, expected: %dx%d, got: %dx%d", w, h, locked->w, locked->h);
            SDL_UnlockTexture(texture);
        }
        locked = NULL;
        CHECK_FUNC(SDL_LockTextureToSurface, (texture, &empty, &locked))
        if (locked) {
            SDLTest_AssertCheck(locked->w == 0 && locked->h == 0, "Size of the locked surface, expected: 0x0, got: %dx%d", locked->w, locked->h);
            SDL_UnlockTexture(texture);
        }
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests updating parts of textures with three planes that are converted by SDL
 */
static int SDLCALL render_testUpdateYUVTextureParts(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_I4FL
    };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        checkYUVUpdates(formats[i], 6, 4, false);
        checkYUVUpdates(formats[i], 5, 5, false);
        checkYUVUpdates(formats[i], 6, 4, true);
        checkYUVUpdates(formats[i], 5, 5, true);
    }
    return TEST_COMPLETED;
}

/**
 * Tests complete updates of YUV textures from pixels with padding at the end of the rows
 */
static int SDLCALL render_testUpdateYUVTexturePadding(void *arg)
{
    const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
        SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_I4FL,
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU
    };
    const struct {
        int w, h;
    } sizes[] = { { 8, 6 }, { 7, 5 } };
    SDL_Renderer *software;
    SDL_Surface *surface;
    int i, j, padding;

    software = createSurfaceRenderer(YUV_PICTURE_SIZE, YUV_PICTURE_SIZE, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(sizes); ++j) {
            for (padding = 0; padding <= 8; ++padding) {
                YUVPicture picture, update;
                SDL_Texture *texture;

                initYUVPicture(&picture, formats[i], sizes[j].w, sizes[j].h, 0);
                initYUVPicture(&update, formats[i], sizes[j].w, sizes[j].h, 20);
                texture = createYUVTexture(software, SDL_TEXTUREACCESS_STATIC, &picture);
                if (texture) {
                    int count;

                    CHECK_FUNC(updateYUVTexture, (texture, NULL, &update, padding, false))
                    count = compareYUVTexture(software, surface, texture, &update);
                    SDLTest_AssertCheck(count == 0, "Wrong pixels after an update of a %dx%d %s texture with padding %d, expected: 0, got: %d",
                                        sizes[j].w, sizes[j].h, SDL_GetPixelFormatName(formats[i]), padding, count);
                    SDL_DestroyTexture(texture);
                }
            }
        }
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests updating parts of packed YUV textures, in which two pixels share their chroma samples
 */
static int SDLCALL render_testUpdatePackedYUVTextureParts(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        checkYUVUpdates(formats[i], 6, 4, false);
        checkYUVUpdates(formats[i], 5, 5, false);
    }
    return TEST_COMPLETED;
}

/**
 * Tests locking YUV textures that are converted by SDL
 */
static int SDLCALL render_testLockYUVTexture(void *arg)
{
    /* Only one pointer is returned, so parts of a texture can't be locked if it has more than one plane */
    const struct {
        SDL_PixelFormat format;
        bool packed;
    } formats[] = {
        { SDL_PIXELFORMAT_YV12, false },
        { SDL_PIXELFORMAT_IYUV, false },
        { SDL_PIXELFORMAT_NV12, false },
        { SDL_PIXELFORMAT_NV21, false },
        { SDL_PIXELFORMAT_I444, false },
        { SDL_PIXELFORMAT_I0FL, false },
        { SDL_PIXELFORMAT_I4FL, false },
        { SDL_PIXELFORMAT_YUY2, true },
        { SDL_PIXELFORMAT_UYVY, true },
        { SDL_PIXELFORMAT_YVYU, true },
    };
    const SDL_Rect rects[] = { { 0, 0, 8, 4 }, { 0, 4, 8, 4 }, { 0, 0, 4, 8 }, { 4, 0, 4, 8 } };
    const SDL_Rect full = { 0, 0, 8, 8 };
    SDL_Renderer *software;
    SDL_Surface *surface;
    int i, j;

    software = createSurfaceRenderer(YUV_PICTURE_SIZE, YUV_PICTURE_SIZE, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i].format);
        YUVPicture picture;
        SDL_Texture *texture;
        SDL_Surface *locked;
        void *pixels;
        int pitch;
        bool ok;

        initYUVPicture(&picture, formats[i].format, 8, 8, 0);
        texture = createYUVTexture(software, SDL_TEXTUREACCESS_STREAMING, &picture);
        if (!texture) {
            continue;
        }
        for (j = 0; j < SDL_arraysize(rects); ++j) {
            pixels = NULL;
            pitch = 0;
            ok = SDL_LockTexture(texture, &rects[j], &pixels, &pitch);
            SDLTest_AssertCheck(ok == formats[i].packed, "SDL_LockTexture() of %d,%d %dx%d of an 8x8 %s texture, expected: %s, got: %s",
                                rects[j].x, rects[j].y, rects[j].w, rects[j].h, name, formats[i].packed ? "true" : "false", ok ? "true" : "false");
            if (ok) {
                SDL_UnlockTexture(texture);
            }

            locked = NULL;
            ok = SDL_LockTextureToSurface(texture, &rects[j], &locked);
            SDLTest_AssertCheck(ok == formats[i].packed, "SDL_LockTextureToSurface() of %d,%d %dx%d of an 8x8 %s texture, expected: %s, got: %s",
                                rects[j].x, rects[j].y, rects[j].w, rects[j].h, name, formats[i].packed ? "true" : "false", ok ? "true" : "false");
            if (ok) {
                SDL_UnlockTexture(texture);
            }
        }

        for (j = 0; j < 2; ++j) {
            pixels = NULL;
            pitch = 0;
            CHECK_FUNC(SDL_LockTexture, (texture, j == 0 ? NULL : &full, &pixels, &pitch))
            SDLTest_AssertCheck(pixels != NULL && pitch >= 8, "Pixels and pitch of a completely locked %s texture, got: %p, %d", name, pixels, pitch);
            SDL_UnlockTexture(texture);
        }
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests locking MJPG textures, which don't have a fixed number of bytes for a row of pixels
 */
static int SDLCALL render_testLockMJPGTexture(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_MJPG, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB8888 };
    const SDL_Rect rects[] = { { 0, 0, 16, 16 }, { 4, 4, 8, 8 } };
    SDL_Renderer *software;
    SDL_Surface *surface;
    int i, j;

    software = createSurfaceRenderer(16, 16, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        const bool expected = (formats[i] != SDL_PIXELFORMAT_MJPG);
        SDL_Texture *texture = SDL_CreateTexture(software, formats[i], SDL_TEXTUREACCESS_STREAMING, 16, 16);
        SDLTest_AssertCheck(texture != NULL, "Create %s texture", name);
        if (!texture) {
            continue;
        }
        for (j = 0; j <= SDL_arraysize(rects); ++j) {
            const SDL_Rect *rect = (j < SDL_arraysize(rects)) ? &rects[j] : NULL;
            SDL_Surface *locked = NULL;
            void *pixels = NULL;
            int pitch = 0;
            bool ok;

            SDL_ClearError();
            ok = SDL_LockTexture(texture, rect, &pixels, &pitch);
            SDLTest_AssertCheck(ok == expected, "SDL_LockTexture(%s), expected: %s, got: %s, %s", name, expected ? "true" : "false", ok ? "true" : "false", SDL_GetError());
            if (ok) {
                SDLTest_AssertCheck(pixels != NULL && pitch >= 16 * SDL_BYTESPERPIXEL(formats[i]), "Locked pixels and pitch, got: %p, %d", pixels, pitch);
                SDL_UnlockTexture(texture);
            } else {
                SDLTest_AssertCheck(*SDL_GetError() != '\0', "There should be an error message");
            }

            ok = SDL_LockTextureToSurface(texture, rect, &locked);
            SDLTest_AssertCheck(ok == expected, "SDL_LockTextureToSurface(%s), expected: %s, got: %s", name, expected ? "true" : "false", ok ? "true" : "false");
            if (ok) {
                SDL_UnlockTexture(texture);
            }
        }
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that pixels in the colorspace of a texture give the same color, no matter how they are written
 */
static int SDLCALL render_testLockTextureColorspace(void *arg)
{
    /* The software renderer doesn't support these formats, so the pixels are converted */
    const struct {
        SDL_PixelFormat format;
        SDL_Colorspace colorspace;
        float value;
    } tests[] = {
        /* The same gray in each colorspace, 0x80 in sRGB */
        { SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_SRGB, 0.501961f },
        { SDL_PIXELFORMAT_RGBA128_FLOAT, SDL_COLORSPACE_SRGB_LINEAR, 0.215861f },
        { SDL_PIXELFORMAT_XRGB2101010, SDL_COLORSPACE_SRGB, 0.501961f },
    };
    const char *methods[] = { "SDL_UpdateTexture()", "SDL_LockTexture()", "SDL_LockTextureToSurface()", "a blit to the locked surface" };
    SDL_Renderer *software;
    SDL_Surface *surface, *gray;
    int i, j;

    software = createSurfaceRenderer(1, 1, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    gray = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(gray != NULL, "Create gray surface");
    if (!gray) {
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_WriteSurfacePixel, (gray, 0, 0, 0x80, 0x80, 0x80, 0xFF))

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const float value = tests[i].value;
        const float pixel_float[4] = { value, value, value, 1.0f };
        const Uint32 value10 = (Uint32)SDL_lroundf(value * 1023.0f);
        const Uint32 pixel10 = (value10 << 20) | (value10 << 10) | value10;
        const void *pixel = (tests[i].format == SDL_PIXELFORMAT_XRGB2101010) ? (const void *)&pixel10 : (const void *)pixel_float;
        const size_t size = SDL_BYTESPERPIXEL(tests[i].format);
        SDL_PropertiesID props;

        for (j = 0; j < SDL_arraysize(methods); ++j) {
            SDL_Texture *texture;
            SDL_Surface *locked = NULL;
            void *pixels = NULL;
            int pitch = 0;
            Uint8 r = 0, g = 0, b = 0, a = 0;

            props = SDL_CreateProperties();
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, tests[i].format);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 1);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 1);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, tests[i].colorspace);
            texture = SDL_CreateTextureWithProperties(software, props);
            SDL_DestroyProperties(props);
            SDLTest_AssertCheck(texture != NULL, "Create %s texture", SDL_GetPixelFormatName(tests[i].format));
            if (!texture) {
                continue;
            }

            switch (j) {
            case 0:
                CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixel, (int)size))
                break;
            case 1:
                CHECK_FUNC(SDL_LockTexture, (texture, NULL, &pixels, &pitch))
                if (pixels) {
                    SDL_memcpy(pixels, pixel, size);
                }
                SDL_UnlockTexture(texture);
                break;
            default:
                CHECK_FUNC(SDL_LockTextureToSurface, (texture, NULL, &locked))
                if (locked) {
                    const SDL_Colorspace colorspace = SDL_GetSurfaceColorspace(locked);
                    SDLTest_AssertCheck(colorspace == tests[i].colorspace, "Colorspace of the locked surface, expected: 0x%x, got: 0x%x", (unsigned int)tests[i].colorspace, (unsigned int)colorspace);
                    if (j == 2) {
                        SDL_memcpy(locked->pixels, pixel, size);
                    } else {
                        CHECK_FUNC(SDL_BlitSurface, (gray, NULL, locked, NULL))
                    }
                }
                SDL_UnlockTexture(texture);
                break;
            }

            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, 0, &r, &g, &b, &a))
            SDLTest_AssertCheck(SDL_abs(r - 0x80) <= 1 && r == g && r == b,
                                "Color of a %s texture with colorspace 0x%x written with %s, expected: 80 80 80, got: %.2x %.2x %.2x",
                                SDL_GetPixelFormatName(tests[i].format), (unsigned int)tests[i].colorspace, methods[j], r, g, b);
            SDL_DestroyTexture(texture);
        }
    }
    SDL_DestroySurface(gray);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Create a software renderer that draws to a surface of a specific format
 */
static SDL_Renderer *createFormatRenderer(SDL_PixelFormat format, int w, int h, SDL_Surface **surface)
{
    SDL_Renderer *software = NULL;

    *surface = SDL_CreateSurface(w, h, format);
    SDLTest_AssertCheck(*surface != NULL, "Check SDL_CreateSurface(%s) result: %s", SDL_GetPixelFormatName(format), *surface != NULL ? "success" : SDL_GetError());
    if (*surface) {
        /* 10-bit formats are HDR10 by default */
        CHECK_FUNC(SDL_SetSurfaceColorspace, (*surface, SDL_COLORSPACE_SRGB))
        software = SDL_CreateSoftwareRenderer(*surface);
        SDLTest_AssertCheck(software != NULL, "Check SDL_CreateSoftwareRenderer result: %s", software != NULL ? "success" : SDL_GetError());
        if (!software) {
            SDL_DestroySurface(*surface);
            *surface = NULL;
        }
    }
    return software;
}

/**
 * Check the color and alpha of a pixel
 */
static void checkPixel(SDL_Surface *surface, int x, int y, int r, int g, int b, int a, int allowable_error, const char *what)
{
    Uint8 actual_r = 0, actual_g = 0, actual_b = 0, actual_a = 0;

    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &actual_r, &actual_g, &actual_b, &actual_a))
    SDLTest_AssertCheck(SDL_abs(actual_r - r) <= allowable_error && SDL_abs(actual_g - g) <= allowable_error &&
                        SDL_abs(actual_b - b) <= allowable_error && SDL_abs(actual_a - a) <= allowable_error,
                        "Validate %s, expected: %d,%d,%d,%d, got: %d,%d,%d,%d", what, r, g, b, a, actual_r, actual_g, actual_b, actual_a);
}

/**
 * Create a 1x1 texture with the sRGB colorspace
 */
static SDL_Texture *createPixelTexture(SDL_Renderer *target, SDL_PixelFormat format, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    const Uint32 pixel = SDL_MapRGBA(SDL_GetPixelFormatDetails(format), NULL, r, g, b, a);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Texture *texture;

    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 1);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 1);
    texture = SDL_CreateTextureWithProperties(target, props);
    SDL_DestroyProperties(props);

    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureWithProperties(%s) result", SDL_GetPixelFormatName(format));
    if (texture) {
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, &pixel, sizeof(pixel)))
    }
    return texture;
}

/**
 * Tests blending on surfaces with 10 bits per channel
 */
static int SDLCALL render_testBlend10BitFormats(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_XBGR2101010, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010
    };
    /* The background is 100,60,200, the color is 255,128,0 with an alpha of 128 */
    static const struct
    {
        const char *name;
        SDL_BlendMode mode;
        bool premultiplied;
        int r, g, b;
    } tests[] = {
        { "SDL_BLENDMODE_BLEND", SDL_BLENDMODE_BLEND, false, 178, 94, 100 },
        { "SDL_BLENDMODE_BLEND_PREMULTIPLIED", SDL_BLENDMODE_BLEND_PREMULTIPLIED, true, 178, 94, 100 },
        { "SDL_BLENDMODE_ADD", SDL_BLENDMODE_ADD, false, 228, 124, 200 },
        { "SDL_BLENDMODE_ADD_PREMULTIPLIED", SDL_BLENDMODE_ADD_PREMULTIPLIED, true, 228, 124, 200 },
        { "SDL_BLENDMODE_MOD", SDL_BLENDMODE_MOD, false, 100, 30, 0 },
        { "SDL_BLENDMODE_MUL", SDL_BLENDMODE_MUL, false, 150, 60, 100 }
    };
    const SDL_FRect rect = { 0.0f, 0.0f, 4.0f, 4.0f };
    SDL_Vertex vertices[4];
    int i, j;

    /* The first three corners of the rectangle are drawn, so its bottom left half stays empty */
    setRectangle(vertices, 0.0f, 8.0f, 8.0f, 8.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *surface;
        SDL_Renderer *software = createFormatRenderer(formats[i], 16, 16, &surface);
        if (!software) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(tests); ++j) {
            const int r = tests[j].r, g = tests[j].g, b = tests[j].b;
            const Uint8 color_r = tests[j].premultiplied ? 128 : 255;
            const Uint8 color_g = tests[j].premultiplied ? 64 : 128;
            SDL_Texture *texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, color_r, color_g, 0, 128);

            SDLTest_AssertPass("Drawing with %s on %s", tests[j].name, SDL_GetPixelFormatName(formats[i]));
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 100, 60, 200, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, color_r, color_g, 0, 128))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, tests[j].mode))
            CHECK_FUNC(SDL_RenderFillRect, (software, &rect))
            CHECK_FUNC(SDL_RenderPoint, (software, 5.0f, 0.0f))
            CHECK_FUNC(SDL_RenderLine, (software, 0.0f, 6.0f, 4.0f, 6.0f))
            CHECK_FUNC(SDL_RenderLine, (software, 7.0f, 0.0f, 7.0f, 4.0f))
            CHECK_FUNC(SDL_RenderLine, (software, 9.0f, 0.0f, 13.0f, 4.0f))
            CHECK_FUNC(SDL_RenderLine, (software, 9.0f, 5.0f, 15.0f, 7.0f))
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, tests[j].mode))
            CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 3, NULL, 0))
            CHECK_FUNC(SDL_FlushRenderer, (software))

            checkPixel(surface, 2, 2, r, g, b, 255, 2, "a rectangle");
            checkPixel(surface, 5, 0, r, g, b, 255, 2, "a point");
            checkPixel(surface, 2, 6, r, g, b, 255, 2, "a horizontal line");
            checkPixel(surface, 7, 2, r, g, b, 255, 2, "a vertical line");
            checkPixel(surface, 11, 2, r, g, b, 255, 2, "a diagonal line");
            checkPixel(surface, 12, 6, r, g, b, 255, 2, "another line");
            checkPixel(surface, 6, 10, r, g, b, 255, 2, "a triangle with a texture");
            checkPixel(surface, 1, 14, 100, 60, 200, 255, 2, "the background");
            SDL_DestroyTexture(texture);
        }

        {
            /* The same with a texture that has the format of the surface: 100 + 100, 60 + 80, 200 + 40 */
            SDL_Texture *texture = createPixelTexture(software, formats[i], 100, 80, 40, 255);
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_ADD))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 100, 60, 200, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 3, NULL, 0))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            checkPixel(surface, 6, 10, 200, 140, 240, 255, 2, "a triangle with a texture of the same format");
            SDL_DestroyTexture(texture);
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * A software renderer for a format that has less than 32 bits, and one that draws the same picture with 32 bits per pixel
 */
typedef struct
{
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    SDL_Surface *reference;
    SDL_Renderer *reference_renderer;
} SmallFormatTargets;

static void destroySmallFormatTargets(SmallFormatTargets *targets)
{
    SDL_DestroyRenderer(targets->renderer);
    SDL_DestroySurface(targets->surface);
    SDL_DestroyRenderer(targets->reference_renderer);
    SDL_DestroySurface(targets->reference);
    SDL_zerop(targets);
}

static bool createSmallFormatTargets(SDL_PixelFormat format, SmallFormatTargets *targets)
{
    /* With 24 bits per pixel, the pitch of this width isn't a multiple of the pixel size */
    const int w = 37, h = 29;

    SDL_zerop(targets);
    targets->renderer = createFormatRenderer(format, w, h, &targets->surface);
    /* The colors of a palette have an alpha channel */
    targets->reference_renderer = createFormatRenderer(SDL_ISPIXELFORMAT_INDEXED(format) ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_XRGB8888, w, h, &targets->reference);
    if (targets->renderer && targets->reference_renderer && SDL_ISPIXELFORMAT_INDEXED(format)) {
        SDL_Palette *palette = SDL_CreateSurfacePalette(targets->surface);
        SDL_Color colors[64];
        int i;

        for (i = 0; i < SDL_arraysize(colors); ++i) {
            colors[i].r = (Uint8)(i * 37 + 11);
            colors[i].g = (Uint8)(i * 91 + 5);
            colors[i].b = (Uint8)(i * 53 + 200);
            colors[i].a = ((i % 4) == 3) ? 128 : 255;
        }
        /* The other colors are white */
        CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)))
    }
    if (!targets->renderer || !targets->reference_renderer) {
        destroySmallFormatTargets(targets);
        return false;
    }
    return true;
}

typedef void (*DrawSmallFormat)(SDL_Renderer *software, const void *userdata);

/**
 * Draw to both surfaces, and check that the result with 32 bits per pixel is the same after it is converted
 */
static void checkSmallFormatDrawing(SmallFormatTargets *targets, DrawSmallFormat draw, const void *userdata, const char *what)
{
    SDL_Surface *surface = targets->surface;
    SDL_Surface *reference = targets->reference;
    const int bpp = SDL_BYTESPERPIXEL(surface->format);
    SDL_Surface *before, *expected;
    Uint32 random = 1;
    int x, y, wrong = 0, drawn = 0;

    /* Start with random pixels */
    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w * bpp; ++x) {
            random = random * 1103515245 + 12345;
            ((Uint8 *)surface->pixels)[y * surface->pitch + x] = (Uint8)((random >> 16) % (SDL_ISPIXELFORMAT_INDEXED(surface->format) ? 64 : 256));
        }
    }
    CHECK_FUNC(SDL_SetSurfaceBlendMode, (surface, SDL_BLENDMODE_NONE))
    CHECK_FUNC(SDL_SetSurfaceClipRect, (reference, NULL))
    CHECK_FUNC(SDL_BlitSurface, (surface, NULL, reference, NULL))
    before = SDL_DuplicateSurface(reference);

    draw(targets->renderer, userdata);
    CHECK_FUNC(SDL_FlushRenderer, (targets->renderer))
    draw(targets->reference_renderer, userdata);
    CHECK_FUNC(SDL_FlushRenderer, (targets->reference_renderer))

    expected = SDL_ConvertSurfaceAndColorspace(reference, surface->format, SDL_GetSurfacePalette(surface), SDL_COLORSPACE_SRGB, 0);
    SDLTest_AssertCheck(before && expected, "Verify copies of the reference surface");
    for (y = 0; y < surface->h && before && expected; ++y) {
        for (x = 0; x < surface->w; ++x) {
            if (SDL_memcmp((Uint8 *)surface->pixels + y * surface->pitch + x * bpp, (Uint8 *)expected->pixels + y * expected->pitch + x * bpp, bpp) != 0) {
                ++wrong;
            }
            if (SDL_memcmp((Uint8 *)reference->pixels + y * reference->pitch + x * 4, (Uint8 *)before->pixels + y * before->pitch + x * 4, 4) != 0) {
                ++drawn;
            }
        }
    }
    SDLTest_AssertCheck(drawn > 0, "Verify that %s changes the reference surface, got: %d pixels", what, drawn);
    SDLTest_AssertCheck(wrong == 0, "Validate %s on %s, expected: 0 wrong pixels, got: %d, %d pixels were drawn",
                        what, SDL_GetPixelFormatName(surface->format), wrong, drawn);
    SDL_DestroySurface(before);
    SDL_DestroySurface(expected);
}

static const char *smallFormatShapes[] = {
    "rectangles", "a clipped rectangle", "points", "a closed line", "an open line", "a reversed line", "a clipped line", "a line with a single point"
};

typedef struct
{
    int shape;
    SDL_BlendMode mode;
} SmallFormatShape;

static void drawSmallFormatShape(SDL_Renderer *software, const void *userdata)
{
    /* None of the shapes touches a pixel twice, except for the shared ends of the lines */
    static const SDL_FRect rects[] = { { -3.0f, -2.0f, 10.0f, 8.0f }, { 12.0f, 3.0f, 9.0f, 11.0f }, { 30.0f, 20.0f, 20.0f, 20.0f }, { 25.0f, 1.0f, 1.0f, 1.0f } };
    static const SDL_FPoint points[] = { { 0.0f, 0.0f }, { 36.0f, 28.0f }, { -1.0f, 3.0f }, { 37.0f, 5.0f }, { 7.0f, 29.0f }, { 7.0f, 9.0f }, { 8.0f, 9.0f } };
    static const SDL_FPoint closed_line[] = { { 18.0f, 2.0f }, { 34.0f, 12.0f }, { 20.0f, 26.0f }, { 2.0f, 15.0f }, { 18.0f, 2.0f } };
    static const SDL_FPoint line[] = { { -4.0f, 5.0f }, { 10.0f, 5.0f }, { 10.0f, 12.0f }, { 17.0f, 19.0f }, { 30.0f, 23.0f }, { 33.0f, 40.0f } };
    static const SDL_FPoint reversed_line[] = { { 33.0f, 40.0f }, { 30.0f, 23.0f }, { 17.0f, 19.0f }, { 10.0f, 12.0f }, { 10.0f, 5.0f }, { -4.0f, 5.0f } };
    static const SDL_FPoint single_point[] = { { 5.0f, 6.0f }, { 5.0f, 6.0f } };
    const SmallFormatShape *shape = (const SmallFormatShape *)userdata;
    const SDL_Rect viewport = { 5, 4, 20, 18 }, clip = { 2, 3, 15, 9 };
    const SDL_FRect large = { -10.0f, -10.0f, 60.0f, 60.0f };

    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 210, 100, 30, 100))
    CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, shape->mode))
    switch (shape->shape) {
    case 0:
        CHECK_FUNC(SDL_RenderFillRects, (software, rects, SDL_arraysize(rects)))
        break;
    case 1:
        CHECK_FUNC(SDL_SetRenderViewport, (software, &viewport))
        CHECK_FUNC(SDL_SetRenderClipRect, (software, &clip))
        CHECK_FUNC(SDL_RenderFillRect, (software, &large))
        break;
    case 2:
        CHECK_FUNC(SDL_RenderPoints, (software, points, SDL_arraysize(points)))
        break;
    case 3:
        CHECK_FUNC(SDL_RenderLines, (software, closed_line, SDL_arraysize(closed_line)))
        break;
    case 4:
        CHECK_FUNC(SDL_RenderLines, (software, line, SDL_arraysize(line)))
        break;
    case 5:
        CHECK_FUNC(SDL_RenderLines, (software, reversed_line, SDL_arraysize(reversed_line)))
        break;
    case 6:
        CHECK_FUNC(SDL_SetRenderViewport, (software, &viewport))
        CHECK_FUNC(SDL_SetRenderClipRect, (software, &clip))
        CHECK_FUNC(SDL_RenderLine, (software, -20.0f, -7.0f, 40.0f, 30.0f))
        break;
    default:
        CHECK_FUNC(SDL_RenderLines, (software, single_point, SDL_arraysize(single_point)))
        break;
    }
    CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
    CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))
}

/**
 * Tests opaque rectangles, points and lines on surfaces with less than 32 bits per pixel
 */
static int SDLCALL render_testDrawSmallFormats(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_INDEX8 };
    SmallFormatTargets targets;
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        if (!createSmallFormatTargets(formats[i], &targets)) {
            return TEST_ABORTED;
        }
        for (j = 0; j < SDL_arraysize(smallFormatShapes); ++j) {
            const SmallFormatShape shape = { j, SDL_BLENDMODE_NONE };
            checkSmallFormatDrawing(&targets, drawSmallFormatShape, &shape, smallFormatShapes[j]);
        }
        destroySmallFormatTargets(&targets);
    }

    return TEST_COMPLETED;
}

/**
 * Tests blended rectangles, points and lines on surfaces with less than 32 bits per pixel
 */
static int SDLCALL render_testBlendSmallFormats(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_INDEX8 };
    static const SDL_BlendMode modes[] = {
        SDL_BLENDMODE_BLEND, SDL_BLENDMODE_BLEND_PREMULTIPLIED, SDL_BLENDMODE_ADD, SDL_BLENDMODE_ADD_PREMULTIPLIED, SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL
    };
    SmallFormatTargets targets;
    int i, j, k;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        if (!createSmallFormatTargets(formats[i], &targets)) {
            return TEST_ABORTED;
        }
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            SDLTest_AssertPass("Drawing with blend mode 0x%" SDL_PRIx32, modes[j]);
            for (k = 0; k < SDL_arraysize(smallFormatShapes); ++k) {
                const SmallFormatShape shape = { k, modes[j] };
                checkSmallFormatDrawing(&targets, drawSmallFormatShape, &shape, smallFormatShapes[k]);
            }
        }
        destroySmallFormatTargets(&targets);
    }

    return TEST_COMPLETED;
}

typedef struct
{
    const char *name;
    SDL_PixelFormat format;
    SDL_Palette *palette;
    SDL_BlendMode mode;
    bool modulated;
    bool transparent;
} SmallFormatGeometry;

static void drawSmallFormatGeometry(SDL_Renderer *software, const void *userdata)
{
    const SmallFormatGeometry *geometry = (const SmallFormatGeometry *)userdata;
    const SDL_Rect viewport = { 3, 2, 30, 25 }, clip = { 1, 4, 24, 17 };
    SDL_Texture *texture;
    SDL_Vertex vertices[4];
    Uint32 random = 7;
    Uint8 pixels[8 * 8 * 4];
    int i;

    for (i = 0; i < SDL_arraysize(pixels); ++i) {
        random = random * 1103515245 + 12345;
        pixels[i] = geometry->transparent ? 0 : (Uint8)((random >> 16) % (geometry->palette ? 64 : 256));
    }
    texture = SDL_CreateTexture(software, geometry->format, SDL_TEXTUREACCESS_STATIC, 8, 8);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture(%s) result", SDL_GetPixelFormatName(geometry->format));
    if (geometry->palette) {
        CHECK_FUNC(SDL_SetTexturePalette, (texture, geometry->palette))
    }
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 8 * SDL_BYTESPERPIXEL(geometry->format)))
    CHECK_FUNC(SDL_SetTextureBlendMode, (texture, geometry->mode))

    /* The two triangles share an edge, and a part of them is outside of the clip rectangle. The texture is repeated. */
    setRectangle(vertices, 2.0f, 1.0f, 26.0f, 18.0f, -0.25f, -0.5f, 1.25f, 1.5f);
    vertices[1].position.y += 5.0f;
    vertices[2].position.x += 3.0f;
    if (geometry->modulated) {
        vertices[0].color.r = 0.25f;
        vertices[1].color.g = 0.5f;
        vertices[2].color.b = 0.75f;
        vertices[3].color.a = 0.125f;
    }
    CHECK_FUNC(SDL_SetRenderTextureAddressMode, (software, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP))
    CHECK_FUNC(SDL_SetRenderViewport, (software, &viewport))
    CHECK_FUNC(SDL_SetRenderClipRect, (software, &clip))
    CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
    CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
    CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))
    SDL_DestroyTexture(texture);
}

/**
 * Tests triangles with textures on surfaces with less than 32 bits per pixel
 */
static int SDLCALL render_testGeometrySmallFormats(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_INDEX8 };
    static const SDL_BlendMode modes[] = {
        SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_BLEND_PREMULTIPLIED, SDL_BLENDMODE_ADD, SDL_BLENDMODE_ADD_PREMULTIPLIED, SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL
    };
    SDL_Palette *palette = SDL_CreatePalette(64);
    SmallFormatTargets targets;
    SDL_Color color;
    int i, j, k;

    SDLTest_AssertCheck(palette != NULL, "Verify SDL_CreatePalette() result");
    for (i = 0; i < 64; ++i) {
        color.r = (Uint8)(255 - i * 3);
        color.g = (Uint8)(i * 61);
        color.b = (Uint8)(i * 4);
        color.a = (i % 8) ? 255 : 0;
        CHECK_FUNC(SDL_SetPaletteColors, (palette, &color, i, 1))
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SmallFormatGeometry geometries[4];
        int count = 0;

        if (!createSmallFormatTargets(formats[i], &targets)) {
            SDL_DestroyPalette(palette);
            return TEST_ABORTED;
        }
        SDL_zeroa(geometries);
        geometries[count].name = "a texture with an alpha channel";
        geometries[count++].format = SDL_PIXELFORMAT_ARGB8888;
        geometries[count].name = "a texture without an alpha channel";
        geometries[count++].format = SDL_PIXELFORMAT_XRGB8888;
        geometries[count].name = "a texture with a palette";
        geometries[count].palette = palette;
        geometries[count++].format = SDL_PIXELFORMAT_INDEX8;
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            geometries[count].name = "a texture with the palette of the target";
            geometries[count].palette = SDL_GetSurfacePalette(targets.surface);
            geometries[count++].format = SDL_PIXELFORMAT_INDEX8;
        }
        for (j = 0; j < SDL_arraysize(modes); ++j) {
            SDLTest_AssertPass("Drawing with blend mode 0x%" SDL_PRIx32, modes[j]);
            for (k = 0; k < count; ++k) {
                geometries[k].mode = modes[j];
                geometries[k].modulated = false;
                checkSmallFormatDrawing(&targets, drawSmallFormatGeometry, &geometries[k], geometries[k].name);
                geometries[k].modulated = true;
                checkSmallFormatDrawing(&targets, drawSmallFormatGeometry, &geometries[k], geometries[k].name);
            }
        }
        geometries[0].mode = SDL_BLENDMODE_NONE;
        geometries[0].modulated = false;
        geometries[0].transparent = true;
        checkSmallFormatDrawing(&targets, drawSmallFormatGeometry, &geometries[0], "a transparent black texture");
        destroySmallFormatTargets(&targets);
    }
    SDL_DestroyPalette(palette);

    return TEST_COMPLETED;
}

/**
 * Tests that scaled textures look the same if they are partly outside of the target, with palettes and transparent texels
 */
static int SDLCALL render_testScaledPaletteTextureAtEdge(void *arg)
{
    static const SDL_PixelFormat targets[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8 };
    static const struct
    {
        const char *name;
        SDL_PixelFormat format;
        bool transparent;
    } textures[] = {
        { "a palette", SDL_PIXELFORMAT_INDEX8, false },
        { "a palette and a colorkey", SDL_PIXELFORMAT_INDEX8, true },
        { "SDL_PIXELFORMAT_XRGB8888", SDL_PIXELFORMAT_XRGB8888, false }
    };
    static const struct
    {
        const char *name;
        int x, y;
    } positions[] = {
        { "inside", 8, 8 }, { "at the left", -4, 8 }, { "at the top", 8, -4 }, { "at the right", 25, 8 }, { "at the bottom", 8, 25 }
    };
    SDL_Color colors[4] = { { 0, 0, 255, 255 }, { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 255, 255, 255, 255 } };
    int i, j, k, x, y;

    for (i = 0; i < SDL_arraysize(targets); ++i) {
        SDL_Surface *surface;
        SDL_Renderer *software = createFormatRenderer(targets[i], 32, 32, &surface);
        if (!software) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(targets[i])) {
            SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
            SDLTest_AssertCheck(palette != NULL, "Verify SDL_CreateSurfacePalette() result");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)))
        }

        for (j = 0; j < SDL_arraysize(textures); ++j) {
            SDL_Texture *texture = NULL;
            SDL_Surface *image;
            SDL_Palette *palette;

            /* The texture has red, green and white texels, and the white ones can be transparent */
            image = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_INDEX8);
            palette = SDL_CreateSurfacePalette(image);
            SDLTest_AssertCheck(palette != NULL, "Verify SDL_CreateSurfacePalette() result");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)))
            for (y = 0; y < 4 && palette; ++y) {
                for (x = 0; x < 4; ++x) {
                    ((Uint8 *)image->pixels)[y * image->pitch + x] = (Uint8)(1 + (x + 2 * y) % 3);
                }
            }
            if (textures[j].transparent) {
                CHECK_FUNC(SDL_SetSurfaceColorKey, (image, true, 3))
            }
            if (textures[j].format == SDL_PIXELFORMAT_INDEX8) {
                texture = SDL_CreateTextureFromSurface(software, image);
            } else {
                SDL_Surface *converted = SDL_ConvertSurface(image, textures[j].format);
                texture = SDL_CreateTextureFromSurface(software, converted);
                SDL_DestroySurface(converted);
            }
            SDLTest_AssertCheck(texture && texture->format == textures[j].format, "Validate the format of the texture, expected: %s, got: %s",
                                SDL_GetPixelFormatName(textures[j].format), SDL_GetPixelFormatName(texture ? texture->format : SDL_PIXELFORMAT_UNKNOWN));
            SDL_DestroySurface(image);
            CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))

            for (k = 0; k < SDL_arraysize(positions); ++k) {
                const SDL_FRect dst = { (float)positions[k].x, (float)positions[k].y, 12.0f, 12.0f };
                int wrong = 0;

                CHECK_FUNC(SDL_SetRenderDrawColor, (software, colors[0].r, colors[0].g, colors[0].b, 255))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &dst))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                for (y = 0; y < surface->h; ++y) {
                    for (x = 0; x < surface->w; ++x) {
                        const int tx = x - positions[k].x;
                        const int ty = y - positions[k].y;
                        int index = 0;
                        if (tx >= 0 && ty >= 0 && tx < 12 && ty < 12) {
                            index = 1 + (tx / 3 + 2 * (ty / 3)) % 3;
                            if (textures[j].transparent && index == 3) {
                                index = 0;
                            }
                        }
                        if (countPixels(surface, x, y, 1, 1, ((Uint32)colors[index].r << 16) | ((Uint32)colors[index].g << 8) | colors[index].b) != 1) {
                            ++wrong;
                        }
                    }
                }
                SDLTest_AssertCheck(wrong == 0, "Validate a texture with %s on %s, %s, expected: 0 wrong pixels, got: %d",
                                    textures[j].name, SDL_GetPixelFormatName(targets[i]), positions[k].name, wrong);
            }
            SDL_DestroyTexture(texture);
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests textured triangles that are large or have a large texture
 */
static int SDLCALL render_testGeometryLargeTriangles(void *arg)
{
    static const SDL_BlendMode modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const Uint32 colors[4] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF };
    static const int sizes[] = { 2, 256, 1024, 4096 };
    static const int extents[] = { 640, 20000, 1000000 };
    SDL_Vertex vertices[4];
    SDL_Surface *surface;
    SDL_Renderer *software;
    int i, j, k;

    software = createSurfaceRenderer(1280, 720, &surface);
    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        /* The quarters of the texture have different colors */
        const int half = sizes[i] / 2;
        SDL_Texture *texture;
        SDL_Surface *image = SDL_CreateSurface(sizes[i], sizes[i], RENDER_COMPARE_FORMAT);
        SDLTest_AssertCheck(image != NULL, "Verify SDL_CreateSurface() result");
        for (j = 0; j < 4; ++j) {
            const SDL_Rect quarter = { (j % 2) * half, (j / 2) * half, half, half };
            CHECK_FUNC(SDL_FillSurfaceRect, (image, &quarter, 0xFF000000 | colors[j]))
        }
        texture = SDL_CreateTextureFromSurface(software, image);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result");
        SDL_DestroySurface(image);

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, modes[j]))

            for (k = 0; k < SDL_arraysize(extents); ++k) {
                /* A rectangle with its center in the center of the surface, which is not aligned with the axes */
                const float extent = (float)extents[k];
                int count = 0;
                int q;

                setRectangle(vertices, 640.0f - extent, 360.0f - extent, 2.0f * extent, 2.0f * extent, 0.0f, 0.0f, 1.0f, 1.0f);
                vertices[0].position.x += 16.0f;
                vertices[1].position.y += 16.0f;
                vertices[2].position.x -= 16.0f;
                vertices[3].position.y -= 16.0f;
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
                CHECK_FUNC(SDL_FlushRenderer, (software))

                /* Check 8x8 pixels in each quarter */
                for (q = 0; q < 4; ++q) {
                    count += countPixels(surface, (q % 2) ? 900 : 400, (q / 2) ? 500 : 200, 8, 8, colors[q]);
                }
                SDLTest_AssertCheck(count == 4 * 64, "Validate pixels of a %dx%d texture with blend mode %" SDL_PRIu32 " in triangles of %d pixels, expected: %d, got: %d",
                                    sizes[i], sizes[i], modes[j], 2 * extents[k], 4 * 64, count);
            }
        }
        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests triangles with vertices that are very far away from the target
 */
static int SDLCALL render_testGeometryHugeTriangles(void *arg)
{
    /* The positions, and how many of the pixels in the top left 32x32 pixels of the target have to be drawn at least and at most */
    static const struct
    {
        float x[3], y[3];
        int min_pixels, max_pixels;
    } triangles[] = {
        /* Half of the 32x32 pixels, as a check for triangles that aren't huge */
        { { 0.0f, 32.0f, 0.0f }, { 0.0f, 0.0f, 32.0f }, 480, 544 },
        /* These end in the target or cover it */
        { { -63.0f, 1073741760.0f, -63.0f }, { 0.0f, 0.0f, 32.0f }, 32 * 31, 32 * 32 },
        { { 0.0f, 32.0f, 0.0f }, { -63.0f, -63.0f, 1073741760.0f }, 31 * 32, 32 * 32 },
        { { 0.0f, 1500000000.0f, 0.0f }, { 0.0f, 0.0f, 32.0f }, 32 * 31, 32 * 32 },
        { { 0.0f, 0.0f, -1500000000.0f }, { 0.0f, 32.0f, 0.0f }, 0, 0 },
        { { -1.0e9f, 1.0e9f, 0.0f }, { -1.0e9f, -1.0e9f, 1.0e9f }, 32 * 32, 32 * 32 },
        { { -1.0e20f, 1.0e20f, 0.0f }, { -1.0e20f, -1.0e20f, 1.0e20f }, 32 * 32, 32 * 32 },
        /* These are outside of the target */
        { { -1073741824.0f, -1.0f, -1.0f }, { 5.0f, 5.0f, 45.0f }, 0, 0 },
        { { 1073741824.0f, -1.0f, -1.0f }, { -5.0f, -5.0f, -45.0f }, 0, 0 },
        { { 5.0f, 5.0f, 45.0f }, { -1073741824.0f, -1.0f, -1.0f }, 0, 0 },
        { { 1073741824.0f, 100.0f, 100.0f }, { 5.0f, 5.0f, 45.0f }, 0, 0 }
    };
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Texture *texture;
    int i, j, k;

    software = createSurfaceRenderer(64, 64, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    texture = createPixelTexture(software, RENDER_COMPARE_FORMAT, 255, 0, 0, 255);

    for (i = 0; i < SDL_arraysize(triangles); ++i) {
        for (j = 0; j < 4; ++j) {
            const bool textured = (j & 1) != 0;
            const SDL_BlendMode mode = (j & 2) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE;
            SDL_Vertex vertices[3];
            int pixels, all;

            /* The colors of the vertices are different, but all of them are red */
            SDL_zeroa(vertices);
            for (k = 0; k < 3; ++k) {
                vertices[k].position.x = triangles[i].x[k];
                vertices[k].position.y = triangles[i].y[k];
                vertices[k].color.r = 1.0f;
                vertices[k].color.a = 1.0f;
            }
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, mode))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, mode))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, textured ? texture : NULL, vertices, 3, NULL, 0))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            pixels = countPixels(surface, 0, 0, 32, 32, 0xFF0000);
            SDLTest_AssertCheck(pixels >= triangles[i].min_pixels && pixels <= triangles[i].max_pixels,
                                "Validate pixels of triangle %d with %s and blend mode %" SDL_PRIu32 ", expected: %d to %d, got: %d",
                                i, textured ? "a texture" : "a color", mode, triangles[i].min_pixels, triangles[i].max_pixels, pixels);
            all = countPixels(surface, 0, 0, 64, 64, 0xFF0000) + countPixels(surface, 0, 0, 64, 64, 0x000000);
            SDLTest_AssertCheck(all == 64 * 64, "Validate the number of red and black pixels, expected: %d, got: %d", 64 * 64, all);
        }
    }

    /* The first and last column and row have to be drawn, and nothing outside of the clip rectangle */
    for (i = 0; i < 4; ++i) {
        const SDL_Rect clip = { 7, 9, 21, 30 };
        const bool clipped = (i & 2) != 0;
        const int expected = clipped ? clip.w * clip.h : 64 * 64;
        SDL_Vertex vertices[3];
        int pixels;

        SDL_zeroa(vertices);
        vertices[0].position.x = -1.0e9f;
        vertices[0].position.y = -1.0e9f;
        vertices[1].position.x = 1.0e9f;
        vertices[1].position.y = -1.0e9f;
        vertices[2].position.y = 1.0e9f;
        for (k = 0; k < 3; ++k) {
            vertices[k].color.r = 1.0f;
            vertices[k].color.a = 1.0f;
        }
        CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderClipRect, (software, clipped ? &clip : NULL))
        CHECK_FUNC(SDL_RenderGeometry, (software, (i & 1) ? texture : NULL, vertices, 3, NULL, 0))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        pixels = clipped ? countPixels(surface, clip.x, clip.y, clip.w, clip.h, 0xFF0000) : expected;
        SDLTest_AssertCheck(pixels == expected, "Validate red pixels in the clip rectangle, expected: %d, got: %d", expected, pixels);
        pixels = countPixels(surface, 0, 0, 64, 64, 0xFF0000);
        SDLTest_AssertCheck(pixels == expected, "Validate red pixels of a huge triangle with %s and %s, expected: %d, got: %d",
                            (i & 1) ? "a texture" : "a color", clipped ? "a clip rectangle" : "no clip rectangle", expected, pixels);
    }
    CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))

    /* Colors have to be interpolated in huge triangles as well */
    for (i = 0; i < 2; ++i) {
        SDL_Vertex vertices[3];
        SDL_zeroa(vertices);
        vertices[0].position.x = -4.0e8f;
        vertices[0].position.y = -4.0e8f;
        vertices[1].position.x = 4.0e8f;
        vertices[1].position.y = -4.0e8f;
        vertices[2].position.y = 4.0e8f;
        /* The target is halfway between the first two vertices and the third one */
        vertices[0].color.r = vertices[1].color.r = vertices[2].color.g = 1.0f;
        vertices[0].color.a = vertices[1].color.a = vertices[2].color.a = 1.0f;
        if (i == 1) {
            SDL_DestroyTexture(texture);
            texture = createPixelTexture(software, RENDER_COMPARE_FORMAT, 255, 255, 255, 255);
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))
        }
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderGeometry, (software, (i == 1) ? texture : NULL, vertices, 3, NULL, 0))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkPixel(surface, 32, 32, 127, 127, 0, 255, 1, (i == 1) ? "a huge triangle with a texture" : "a huge triangle with colors");
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper: Create a hidden window that can be resized, with a software renderer
 */
static SDL_Renderer *createWindowRenderer(int w, int h, SDL_Window **target_window)
{
    SDL_Renderer *result = NULL;

    *target_window = SDL_CreateWindow("software renderer", w, h, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    SDLTest_AssertCheck(*target_window != NULL, "Verify SDL_CreateWindow() result: %s", *target_window ? "success" : SDL_GetError());
    if (*target_window) {
        result = SDL_CreateRenderer(*target_window, SDL_SOFTWARE_RENDERER);
        SDLTest_AssertCheck(result != NULL, "Verify SDL_CreateRenderer() result: %s", result ? "success" : SDL_GetError());
        if (!result) {
            SDL_DestroyWindow(*target_window);
            *target_window = NULL;
        }
    }
    return result;
}

/**
 * Helper: Check the output size of a renderer
 */
static void checkOutputSize(SDL_Renderer *target, int expected_w, int expected_h, const char *what)
{
    int w = -1, h = -1;

    CHECK_FUNC(SDL_GetRenderOutputSize, (target, &w, &h))
    SDLTest_AssertCheck(w == expected_w && h == expected_h, "Validate the output size of %s, expected: %dx%d, got: %dx%d",
                        what, expected_w, expected_h, w, h);
}

/**
 * Tests that the output size of the software renderer is the size of the window or surface, and not of the render target
 */
static int SDLCALL render_testSoftwareOutputSize(void *arg)
{
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_Window *software_window = NULL;
        SDL_Surface *surface = NULL;
        SDL_Renderer *software;
        SDL_Texture *texture;
        int w = 64, h = 48, current_w = -1, current_h = -1;

        if (i == 0) {
            software = createSurfaceRenderer(w, h, &surface);
        } else {
            software = createWindowRenderer(w, h, &software_window);
        }
        if (!software) {
            return TEST_ABORTED;
        }
        if (software_window) {
            CHECK_FUNC(SDL_GetWindowSizeInPixels, (software_window, &w, &h))
        }
        checkOutputSize(software, w, h, "a renderer without a target");

        texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 16, 8);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
        CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
        checkOutputSize(software, w, h, "a renderer with a target");
        CHECK_FUNC(SDL_GetCurrentRenderOutputSize, (software, &current_w, &current_h))
        SDLTest_AssertCheck(current_w == 16 && current_h == 8, "Validate the current output size, expected: 16x8, got: %dx%d", current_w, current_h);

        if (software_window) {
            /* The size has to be right even if there is no window surface at the moment */
            CHECK_FUNC(SDL_SetWindowSize, (software_window, 100, 80))
            CHECK_FUNC(SDL_SyncWindow, (software_window))
            SDL_PumpEvents();
            CHECK_FUNC(SDL_GetWindowSizeInPixels, (software_window, &w, &h))
            checkOutputSize(software, w, h, "a renderer with a target after its window was resized");
            CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
            checkOutputSize(software, w, h, "a renderer after its window was resized");
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            checkOutputSize(software, w, h, "a renderer that has drawn to its window");
            CHECK_FUNC(SDL_DestroyWindowSurface, (software_window))
            checkOutputSize(software, w, h, "a renderer without a window surface");
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        SDL_DestroyWindow(software_window);
    }

    return TEST_COMPLETED;
}

/**
 * Helper: Check the color of one pixel of the current render target
 */
static void checkTargetPixel(SDL_Renderer *target, int x, int y, int r, int g, int b, const char *what)
{
    const SDL_Rect rect = { x, y, 1, 1 };
    SDL_Surface *pixel = SDL_RenderReadPixels(target, &rect);
    SDLTest_AssertCheck(pixel != NULL, "Verify SDL_RenderReadPixels() result: %s", pixel ? "success" : SDL_GetError());
    if (pixel) {
        checkBlendedPixel(pixel, 0, 0, r, g, b, what);
        SDL_DestroySurface(pixel);
    }
}

/**
 * Tests that a texture stays the render target if the window is resized
 */
static int SDLCALL render_testSoftwareResizeWithTarget(void *arg)
{
    const SDL_FRect rect = { 8.0f, 8.0f, 16.0f, 16.0f };
    const SDL_FRect dst = { 32.0f, 0.0f, 32.0f, 32.0f };
    SDL_Window *software_window;
    SDL_Renderer *software = createWindowRenderer(64, 48, &software_window);
    int i;

    if (!software) {
        return TEST_ABORTED;
    }

    /* The first texture is drawn without resizing the window */
    for (i = 0; i < 2; ++i) {
        SDL_Texture *texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 32, 32);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");

        CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        if (i == 1) {
            CHECK_FUNC(SDL_SetWindowSize, (software_window, 100, 80))
            CHECK_FUNC(SDL_SyncWindow, (software_window))
            SDL_PumpEvents();
        }
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, &rect))
        checkTargetPixel(software, 10, 10, 255, 0, 0, "the rectangle in the target");
        checkTargetPixel(software, 2, 2, 0, 0, 255, "the background of the target");

        /* Draw the texture to the right half of the window */
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &dst))
        checkTargetPixel(software, 10, 10, 0, 255, 0, "the background of the window");
        checkTargetPixel(software, 42, 10, 255, 0, 0, "the rectangle in the window");
        checkTargetPixel(software, 34, 2, 0, 0, 255, "the background of the texture in the window");
        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(software_window);

    return TEST_COMPLETED;
}

/**
 * Tests that the software renderer doesn't draw to an old window surface if a new one can't be created
 */
static int SDLCALL render_testSoftwareLostWindowSurface(void *arg)
{
    SDL_Window *software_window;
    SDL_Renderer *software = createWindowRenderer(64, 48, &software_window);
    int i, j;

    if (!software) {
        return TEST_ABORTED;
    }

    /* The window surface is created again without a problem in the first pass, and there is no memory for it in the second one */
    for (i = 0; i < 2; ++i) {
        SDL_Surface *others[4];

        /* Make sure that the renderer uses the window surface */
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        checkTargetPixel(software, 32, 24, 0, 0, 255, "the window");

        /* The other surfaces can get the memory of the window surface */
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_DestroyWindowSurface, (software_window))
        for (j = 0; j < SDL_arraysize(others); ++j) {
            others[j] = SDL_CreateSurface(64, 48, SDL_PIXELFORMAT_XRGB8888);
            SDLTest_AssertCheck(others[j] != NULL, "Verify SDL_CreateSurface() result");
        }
        if (i == 0) {
            CHECK_FUNC(SDL_FlushRenderer, (software))
            checkTargetPixel(software, 32, 24, 255, 0, 0, "the window");
        } else {
            bool result, failed;
            FailAllocation(0);
            result = SDL_FlushRenderer(software);
            failed = RestoreAllocations();
            SDLTest_AssertCheck(failed, "Verify that an allocation failed");
            SDLTest_AssertCheck(result == SDL_WindowHasSurface(software_window), "Validate SDL_FlushRenderer() result, expected: %d, got: %d",
                                SDL_WindowHasSurface(software_window), result);
        }
        for (j = 0; j < SDL_arraysize(others); ++j) {
            const int count = countPixels(others[j], 0, 0, 64, 48, 0x000000);
            SDLTest_AssertCheck(count == 64 * 48, "Validate the number of black pixels in surface %d, expected: %d, got: %d", j, 64 * 48, count);
            SDL_DestroySurface(others[j]);
        }
    }

    /* The window can be used again */
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    checkTargetPixel(software, 32, 24, 0, 255, 0, "the window");

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(software_window);

    return TEST_COMPLETED;
}

/**
 * Tests that a software renderer for a window surface doesn't draw to it anymore after the window has replaced or destroyed it
 */
static int SDLCALL render_testSoftwareReplacedWindowSurface(void *arg)
{
    static const struct
    {
        const char *name;
        bool resize;       /* The window is resized and gets a new surface, otherwise it is destroyed */
        bool keep_renderer; /* The renderer gets another surface, otherwise it is destroyed */
    } tests[] = {
        { "a new surface for the renderer after the window was resized", true, true },
        { "destroying the renderer after the window was resized", true, false },
        { "a new surface for the renderer after the window was destroyed", false, true },
        { "destroying the renderer after the window was destroyed", false, false }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_Window *software_window = SDL_CreateWindow("software renderer", 64, 48, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
        SDL_Surface *surface = SDL_GetWindowSurface(software_window);
        SDL_Surface *others[4];
        SDL_Renderer *software;
        int refcount, count, w, h;

        SDLTest_AssertCheck(surface != NULL, "Verify SDL_GetWindowSurface() result: %s", surface ? "success" : SDL_GetError());
        if (!surface) {
            SDL_DestroyWindow(software_window);
            return TEST_ABORTED;
        }

        /* The window surface can still be used after a renderer for it was destroyed */
        refcount = surface->refcount;
        software = SDL_CreateSoftwareRenderer(surface);
        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result: %s", software ? "success" : SDL_GetError());
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        SDL_DestroyRenderer(software);
        SDLTest_AssertCheck(SDL_GetWindowSurface(software_window) == surface && surface->refcount == refcount,
                            "Validate the reference count of the window surface, expected: %d, got: %d", refcount, surface->refcount);
        checkPixel(surface, 32, 24, 0, 0, 255, 255, 0, "the window surface");

        /* This is not drawn before the surface goes away */
        software = SDL_CreateSoftwareRenderer(surface);
        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result: %s", software ? "success" : SDL_GetError());
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))

        if (tests[i].resize) {
            CHECK_FUNC(SDL_SetWindowSize, (software_window, 100, 80))
            CHECK_FUNC(SDL_SyncWindow, (software_window))
            SDL_PumpEvents();
            surface = SDL_GetWindowSurface(software_window);
            SDLTest_AssertCheck(surface != NULL, "Verify SDL_GetWindowSurface() result: %s", surface ? "success" : SDL_GetError());
            CHECK_FUNC(SDL_FillSurfaceRect, (surface, NULL, SDL_MapSurfaceRGB(surface, 0, 0, 0)))
        } else {
            SDL_DestroyWindow(software_window);
            software_window = NULL;
            surface = NULL;
        }

        /* The other surfaces can get the memory of the old window surface */
        for (j = 0; j < SDL_arraysize(others); ++j) {
            others[j] = SDL_CreateSurface(64, 48, SDL_PIXELFORMAT_XRGB8888);
            SDLTest_AssertCheck(others[j] != NULL, "Verify SDL_CreateSurface() result");
        }
        if (!surface) {
            surface = others[0];
        }
        w = surface->w;
        h = surface->h;

        if (tests[i].keep_renderer) {
            CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, surface))
        } else {
            SDL_DestroyRenderer(software);
            software = NULL;
        }
        count = countPixels(surface, 0, 0, w, h, 0x000000);
        SDLTest_AssertCheck(count == w * h, "Validate the number of black pixels in the new surface with %s, expected: %d, got: %d", tests[i].name, w * h, count);

        if (software) {
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            SDL_DestroyRenderer(software);
            count = countPixels(surface, 0, 0, w, h, 0x00FF00);
            SDLTest_AssertCheck(count == w * h, "Validate the number of green pixels in the new surface with %s, expected: %d, got: %d", tests[i].name, w * h, count);
        }

        for (j = 0; j < SDL_arraysize(others); ++j) {
            if (others[j] != surface) {
                count = countPixels(others[j], 0, 0, 64, 48, 0x000000);
                SDLTest_AssertCheck(count == 64 * 48, "Validate the number of black pixels in surface %d with %s, expected: %d, got: %d", j, tests[i].name, 64 * 48, count);
            }
            SDL_DestroySurface(others[j]);
        }
        SDL_DestroyWindow(software_window);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that images in any format can be drawn on a target with a palette
 */
static int SDLCALL render_testSoftwareIndexedTarget(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_BGR24, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_INDEX8
    };
    const SDL_Color colors[] = { { 0, 0, 0, 255 }, { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 } };
    const SDL_FRect dst = { 0.0f, 0.0f, 8.0f, 8.0f };
    int i;
    SDL_Surface *surface = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_INDEX8);
    SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
    SDL_Renderer *software;
    SDL_Texture *texture;

    CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)))
    software = SDL_CreateSoftwareRenderer(surface);
    SDLTest_AssertCheck(software != NULL, "Validate result from SDL_CreateSoftwareRenderer, got: %s", software ? "a renderer" : SDL_GetError());
    if (!software) {
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *image = SDL_CreateSurface(4, 4, formats[i]);

        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            CHECK_FUNC(SDL_SetSurfacePalette, (image, palette))
        }
        CHECK_FUNC(SDL_FillSurfaceRect, (image, NULL, SDL_MapSurfaceRGB(image, 0, 255, 0)))
        texture = SDL_CreateTextureFromSurface(software, image);
        SDLTest_AssertCheck(texture != NULL, "Validate result from SDL_CreateTextureFromSurface with %s", SDL_GetPixelFormatName(formats[i]));

        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &dst))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkPixel(surface, 4, 4, 0, 255, 0, 255, 0, SDL_GetPixelFormatName(formats[i]));

        SDL_DestroyTexture(texture);
        SDL_DestroySurface(image);
    }

    /* The default is documented as the best RGBA format for the renderer */
    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_UNKNOWN, SDL_TEXTUREACCESS_STATIC, 4, 4);
    SDLTest_AssertCheck(texture && !SDL_ISPIXELFORMAT_INDEXED(texture->format), "Validate the default texture format, expected: not indexed, got: %s",
                        texture ? SDL_GetPixelFormatName(texture->format) : SDL_GetError());

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that a texture stays the render target if the software renderer gets another surface or window
 */
static int SDLCALL render_testSoftwareSetOutputWithTarget(void *arg)
{
    SDL_Surface *first, *second;
    SDL_Window *other_window;
    SDL_Renderer *software = createSurfaceRenderer(64, 48, &first);
    SDL_Texture *texture;
    int count;

    if (!software) {
        return TEST_ABORTED;
    }
    second = SDL_CreateSurface(64, 48, SDL_PIXELFORMAT_XRGB8888);
    SDLTest_AssertCheck(second != NULL, "Verify SDL_CreateSurface() result");
    other_window = SDL_CreateWindow("software renderer", 64, 48, SDL_WINDOW_HIDDEN);
    SDLTest_AssertCheck(other_window != NULL, "Verify SDL_CreateWindow() result");
    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 32, 32);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");

    /* Use the second surface */
    CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, second))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    checkTargetPixel(software, 10, 10, 255, 0, 0, "the target");
    count = countPixels(second, 0, 0, 64, 48, 0x000000);
    SDLTest_AssertCheck(count == 64 * 48, "Validate the number of black pixels in the new surface, expected: %d, got: %d", 64 * 48, count);
    checkOutputSize(software, 64, 48, "a renderer with a new surface");
    CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
    CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    count = countPixels(second, 0, 0, 64, 48, 0xFF0000);
    SDLTest_AssertCheck(count == 64 * 48, "Validate the number of red pixels in the new surface, expected: %d, got: %d", 64 * 48, count);
    count = countPixels(first, 0, 0, 64, 48, 0x000000);
    SDLTest_AssertCheck(count == 64 * 48, "Validate the number of black pixels in the old surface, expected: %d, got: %d", 64 * 48, count);

    /* Use the window */
    CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
    CHECK_FUNC(SDL_SetSoftwareRendererWindow, (software, other_window))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    checkTargetPixel(software, 10, 10, 0, 255, 0, "the target");
    CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
    checkTargetPixel(software, 10, 10, 0, 255, 0, "the window");

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(other_window);
    SDL_DestroySurface(first);
    SDL_DestroySurface(second);

    return TEST_COMPLETED;
}

/**
 * Tests that rotated and flipped textures with SDL_BLENDMODE_NONE keep their color and alpha
 */
static int SDLCALL render_testRotatedBlendModeNone(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_BGRA8888, SDL_PIXELFORMAT_XRGB8888
    };
    static const struct
    {
        const char *name;
        double angle;
        SDL_FlipMode flip;
    } copies[] = {
        { "not rotated", 0.0, SDL_FLIP_NONE },
        { "rotated by 90 degrees", 90.0, SDL_FLIP_NONE },
        { "rotated by 180 degrees", 180.0, SDL_FLIP_NONE },
        { "rotated by 45 degrees", 45.0, SDL_FLIP_NONE },
        { "flipped horizontally", 0.0, SDL_FLIP_HORIZONTAL },
        { "flipped vertically", 0.0, SDL_FLIP_VERTICAL }
    };
    const SDL_FRect dst = { 8.0f, 8.0f, 16.0f, 16.0f };
    int i, j;

    /* The textures have the size of the destination in the first half of the passes, and are scaled in the second half */
    for (i = 0; i < 2 * SDL_arraysize(formats); ++i) {
        const SDL_PixelFormat format = formats[i % SDL_arraysize(formats)];
        const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(format);
        const int size = (i < SDL_arraysize(formats)) ? 16 : 4;
        SDL_Surface *surface, *image;
        SDL_Renderer *software = createFormatRenderer(format, 32, 32, &surface);
        SDL_Texture *texture;

        if (!software) {
            return TEST_ABORTED;
        }
        image = SDL_CreateSurface(size, size, format);
        SDLTest_AssertCheck(image != NULL, "Verify SDL_CreateSurface() result");
        CHECK_FUNC(SDL_FillSurfaceRect, (image, NULL, SDL_MapSurfaceRGBA(image, 0xC0, 0x80, 0x20, 0x40)))
        texture = SDL_CreateTextureFromSurface(software, image);
        SDLTest_AssertCheck(texture && texture->format == format, "Validate the format of the texture, expected: %s, got: %s",
                            SDL_GetPixelFormatName(format), SDL_GetPixelFormatName(texture ? texture->format : SDL_PIXELFORMAT_UNKNOWN));
        SDL_DestroySurface(image);
        CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))
        CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))

        for (j = 0; j < SDL_arraysize(copies); ++j) {
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0x10, 0x60, 0xF0, 0xFF))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, copies[j].angle, NULL, copies[j].flip))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            checkPixel(surface, 16, 16, 0xC0, 0x80, 0x20, has_alpha ? 0x40 : 0xFF, 1, copies[j].name);
            /* These are outside of the texture */
            checkPixel(surface, 2, 2, 0x10, 0x60, 0xF0, 0xFF, 0, "the background");
            if (copies[j].angle == 45.0) {
                checkPixel(surface, 9, 9, 0x10, 0x60, 0xF0, 0xFF, 0, "the background at the top left corner of a texture that is rotated by 45 degrees");
                checkPixel(surface, 22, 22, 0x10, 0x60, 0xF0, 0xFF, 0, "the background at the bottom right corner of a texture that is rotated by 45 degrees");
            }
        }

        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that rotating a texture with SDL_BLENDMODE_NONE only draws colors of the texture, and leaves the pixels next to it alone
 */
static int SDLCALL render_testRotatedBlendModeNoneEdges(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888 };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_NEAREST };
    static const double angles[] = { 45.0, 30.0, 100.0, -20.0 };
    static const Uint8 alphas[] = { 0xFF, 0x40 };
    const SDL_FRect dst = { 8.0f, 8.0f, 16.0f, 16.0f };
    int i, j, k, m, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(formats[i]);
        SDL_Surface *surface;
        SDL_Renderer *software = createFormatRenderer(formats[i], 32, 32, &surface);

        if (!software) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(alphas); ++j) {
            const Uint8 alpha = has_alpha ? alphas[j] : 0xFF;
            SDL_Texture *texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, 0xC0, 0x80, 0x20, alphas[j]);

            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))
            for (k = 0; k < SDL_arraysize(scale_modes); ++k) {
                CHECK_FUNC(SDL_SetTextureScaleMode, (texture, scale_modes[k]))
                for (m = 0; m < SDL_arraysize(angles); ++m) {
                    int num_texture = 0, num_other = 0;
                    Uint8 other_r = 0, other_g = 0, other_b = 0, other_a = 0;

                    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0x10, 0x60, 0xF0, 0xFF))
                    CHECK_FUNC(SDL_RenderClear, (software))
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, angles[m], NULL, (m % 2) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE))
                    CHECK_FUNC(SDL_FlushRenderer, (software))

                    for (y = 0; y < surface->h; ++y) {
                        for (x = 0; x < surface->w; ++x) {
                            Uint8 r = 0, g = 0, b = 0, a = 0;
                            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, &a))
                            if (r == 0xC0 && g == 0x80 && b == 0x20 && a == alpha) {
                                ++num_texture;
                            } else if (r != 0x10 || g != 0x60 || b != 0xF0 || a != 0xFF) {
                                ++num_other;
                                other_r = r;
                                other_g = g;
                                other_b = b;
                                other_a = a;
                            }
                        }
                    }
                    SDLTest_AssertCheck(num_other == 0, "Validate a texture with alpha %d on %s, scale mode %d, rotated by %g degrees, expected: 0 pixels with other colors, got: %d, the last one is %d,%d,%d,%d",
                                        alphas[j], SDL_GetPixelFormatName(formats[i]), scale_modes[k], angles[m], num_other, other_r, other_g, other_b, other_a);
                    /* The outermost pixels are not drawn if they are filtered */
                    SDLTest_AssertCheck(num_texture >= 14 * 14 && num_texture <= 17 * 17, "Validate the number of pixels with the color of the texture, expected: %d to %d, got: %d",
                                        14 * 14, 17 * 17, num_texture);
                }
            }
            SDL_DestroyTexture(texture);
        }
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the edges of a texture that is rotated with SDL_BLENDMODE_NONE and a render scale have colors between texture and target
 */
static int SDLCALL render_testRotatedBlendModeNoneScaled(void *arg)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565 };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_NEAREST };
    static const SDL_FPoint scales[] = { { 1.0f, 1.0f }, { 2.0f, 2.0f }, { 1.5f, 1.5f }, { 3.0f, 2.0f } };
    /* Different shades of gray */
    static const struct
    {
        Uint8 texture, alpha, target;
    } colors[] = {
        { 32, 255, 64 }, { 200, 255, 255 }, { 200, 64, 0 }
    };
    const SDL_FRect dst = { 8.0f, 8.0f, 16.0f, 16.0f };
    int i, j, k, m, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Surface *surface;
        SDL_Renderer *software = createFormatRenderer(formats[i], 96, 96, &surface);

        if (!software) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(colors); ++j) {
            const Uint8 color = colors[j].texture;
            const Uint8 target = colors[j].target;
            const Uint8 alpha = SDL_ISPIXELFORMAT_ALPHA(formats[i]) ? colors[j].alpha : 255;
            SDL_Texture *texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, color, color, color, colors[j].alpha);

            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_NONE))
            for (k = 0; k < SDL_arraysize(scale_modes); ++k) {
                CHECK_FUNC(SDL_SetTextureScaleMode, (texture, scale_modes[k]))
                for (m = 0; m < SDL_arraysize(scales); ++m) {
                    const int center_x = (int)(16.0f * scales[m].x);
                    const int center_y = (int)(16.0f * scales[m].y);
                    int num_light = 0, num_dark = 0, min_value = 255, max_value = 0;

                    CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))
                    CHECK_FUNC(SDL_SetRenderDrawColor, (software, target, target, target, 255))
                    CHECK_FUNC(SDL_RenderClear, (software))
                    CHECK_FUNC(SDL_SetRenderScale, (software, scales[m].x, scales[m].y))
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, 45.0, NULL, SDL_FLIP_NONE))
                    CHECK_FUNC(SDL_FlushRenderer, (software))

                    checkPixel(surface, center_x, center_y, color, color, color, alpha, 8, "the middle of the texture");
                    for (y = 0; y < surface->h; ++y) {
                        for (x = 0; x < surface->w; ++x) {
                            Uint8 g = 0;
                            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, NULL, &g, NULL, NULL))
                            min_value = SDL_min(min_value, g);
                            max_value = SDL_max(max_value, g);
                            if (g > SDL_max(color, target) + 8) {
                                ++num_light;
                            } else if (g < SDL_min(color, target) - 8) {
                                ++num_dark;
                            }
                        }
                    }
                    if (SDL_ISPIXELFORMAT_ALPHA(formats[i])) {
                        /* The edges can be darker here, because the alpha of the target has to be cleared too */
                        num_dark = 0;
                    }
                    SDLTest_AssertCheck(num_light == 0 && num_dark == 0, "Validate a texture with the color %d and alpha %d on a %s target with the color %d, scale mode %d, render scale %gx%g, expected: 0 lighter and 0 darker pixels, got: %d and %d with values from %d to %d",
                                        color, colors[j].alpha, SDL_GetPixelFormatName(formats[i]), target, scale_modes[k], scales[m].x, scales[m].y, num_light, num_dark, min_value, max_value);
                }
            }
            SDL_DestroyTexture(texture);
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that flipped and rotated textures with SDL_BLENDMODE_MUL have the same colors as normal ones, and don't light up their edges
 */
static int SDLCALL render_testRotatedBlendModeMul(void *arg)
{
    /* dstRGB = (srcRGB * dstRGB) + (dstRGB * (1-srcA)) on a target with the color 100, 80, 60 */
    static const struct
    {
        SDL_PixelFormat format;
        SDL_Color color;
        Uint8 alpha_mod;
        SDL_Color expected;
    } textures[] = {
        { SDL_PIXELFORMAT_ARGB8888, { 255, 255, 255, 255 }, 255, { 100, 80, 60, 255 } },
        { SDL_PIXELFORMAT_ARGB8888, { 255, 255, 255, 128 }, 255, { 150, 120, 90, 255 } },
        { SDL_PIXELFORMAT_ABGR8888, { 255, 255, 255, 0 }, 255, { 200, 160, 120, 255 } },
        { SDL_PIXELFORMAT_ARGB8888, { 51, 102, 153, 255 }, 255, { 20, 32, 36, 255 } },
        { SDL_PIXELFORMAT_XRGB8888, { 51, 102, 153, 255 }, 255, { 20, 32, 36, 255 } },
        { SDL_PIXELFORMAT_XRGB8888, { 255, 255, 255, 255 }, 128, { 150, 120, 90, 255 } }
    };
    static const struct
    {
        double angle;
        SDL_FlipMode flip;
    } copies[] = {
        { 0.0, SDL_FLIP_NONE }, { 0.0, SDL_FLIP_HORIZONTAL }, { 90.0, SDL_FLIP_NONE }, { 45.0, SDL_FLIP_NONE }, { 30.0, SDL_FLIP_VERTICAL }
    };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_NEAREST };
    const SDL_FRect dst = { 8.0f, 8.0f, 16.0f, 16.0f };
    int i, j, k, scale, x, y;
    SDL_Surface *surface;
    SDL_Renderer *software = createFormatRenderer(SDL_PIXELFORMAT_ARGB8888, 64, 64, &surface);

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(textures); ++i) {
        const SDL_Color *color = &textures[i].color;
        const SDL_Color *expected = &textures[i].expected;
        const int max_r = SDL_max(expected->r, 100);
        SDL_Texture *texture = createPixelTexture(software, textures[i].format, color->r, color->g, color->b, color->a);

        CHECK_FUNC(SDL_SetTextureBlendMode, (texture, SDL_BLENDMODE_MUL))
        CHECK_FUNC(SDL_SetTextureAlphaMod, (texture, textures[i].alpha_mod))
        for (j = 0; j < SDL_arraysize(scale_modes); ++j) {
            CHECK_FUNC(SDL_SetTextureScaleMode, (texture, scale_modes[j]))
            for (k = 0; k < SDL_arraysize(copies); ++k) {
                for (scale = 1; scale <= 2; ++scale) {
                    char what[128];
                    int num_light = 0;

                    CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))
                    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 100, 80, 60, 255))
                    CHECK_FUNC(SDL_RenderClear, (software))
                    CHECK_FUNC(SDL_SetRenderScale, (software, (float)scale, (float)scale))
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, copies[k].angle, NULL, copies[k].flip))
                    CHECK_FUNC(SDL_FlushRenderer, (software))

                    SDL_snprintf(what, sizeof(what), "texture %d, scale mode %d, rotated by %g degrees, flip %d, scale %d",
                                 i, (int)scale_modes[j], copies[k].angle, (int)copies[k].flip, scale);
                    checkPixel(surface, 16 * scale, 16 * scale, expected->r, expected->g, expected->b, expected->a, 3, what);
                    for (y = 0; y < surface->h; ++y) {
                        for (x = 0; x < surface->w; ++x) {
                            Uint8 r = 0;
                            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, NULL, NULL, NULL))
                            if (r > max_r + 3) {
                                ++num_light;
                            }
                        }
                    }
                    SDLTest_AssertCheck(num_light == 0, "Validate that no pixel is lighter than target and texture, %s, expected: 0, got: %d", what, num_light);
                }
            }
        }
        SDL_DestroyTexture(texture);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that the render scale is applied to the whole position of flipped and rotated textures, not only to the integer part
 */
static int SDLCALL render_testRotatedScaledPosition(void *arg)
{
    static const struct
    {
        float scale_x, scale_y;
        float x, y;             /* added to the position */
        int shift_x, shift_y;   /* the resulting pixels */
    } positions[] = {
        { 2.0f, 2.0f, 0.5f, 0.5f, 1, 1 },
        { 4.0f, 4.0f, 0.75f, 0.25f, 3, 1 },
        { 4.0f, 2.0f, 0.25f, 1.5f, 1, 3 },
        { 1.0f, 1.0f, 0.5f, 0.5f, 0, 0 }
    };
    static const struct
    {
        double angle;
        SDL_FlipMode flip;
    } copies[] = {
        { 0.0, SDL_FLIP_HORIZONTAL }, { 90.0, SDL_FLIP_NONE }, { 180.0, SDL_FLIP_NONE }, { 45.0, SDL_FLIP_NONE }, { -30.0, SDL_FLIP_VERTICAL }
    };
    static const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    int i, j, k, m, x, y;
    SDL_Surface *surface;
    SDL_Surface *expected = NULL;
    SDL_Texture *texture;
    SDL_Renderer *software = createFormatRenderer(SDL_PIXELFORMAT_XRGB8888, 96, 96, &surface);

    if (!software) {
        return TEST_ABORTED;
    }
    texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, 200, 100, 50, 255);

    for (i = 0; i < SDL_arraysize(positions); ++i) {
        for (j = 0; j < SDL_arraysize(copies); ++j) {
            for (k = 0; k < SDL_arraysize(blend_modes); ++k) {
                int num_drawn = 0, num_wrong = 0;

                CHECK_FUNC(SDL_SetTextureBlendMode, (texture, blend_modes[k]))
                for (m = 0; m < 2; ++m) {
                    const SDL_FRect dst = { 6.0f + m * positions[i].x, 8.0f + m * positions[i].y, 8.0f, 6.0f };

                    CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))
                    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
                    CHECK_FUNC(SDL_RenderClear, (software))
                    CHECK_FUNC(SDL_SetRenderScale, (software, positions[i].scale_x, positions[i].scale_y))
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, copies[j].angle, NULL, copies[j].flip))
                    CHECK_FUNC(SDL_FlushRenderer, (software))
                    if (m == 0) {
                        expected = SDL_DuplicateSurface(surface);
                        SDLTest_AssertCheck(expected != NULL, "Validate result from SDL_DuplicateSurface()");
                        if (!expected) {
                            return TEST_ABORTED;
                        }
                    }
                }

                for (y = positions[i].shift_y; y < surface->h; ++y) {
                    for (x = positions[i].shift_x; x < surface->w; ++x) {
                        Uint8 r = 0, g = 0, b = 0, expected_r = 0, expected_g = 0, expected_b = 0;
                        CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, NULL))
                        CHECK_FUNC(SDL_ReadSurfacePixel, (expected, x - positions[i].shift_x, y - positions[i].shift_y, &expected_r, &expected_g, &expected_b, NULL))
                        if (expected_r) {
                            ++num_drawn;
                        }
                        if (r != expected_r || g != expected_g || b != expected_b) {
                            ++num_wrong;
                        }
                    }
                }
                SDL_DestroySurface(expected);
                expected = NULL;
                SDLTest_AssertCheck(num_drawn > 0 && num_wrong == 0, "Validate that a position of +%g,+%g with a render scale of %gx%g moves the texture by %d,%d pixels, rotated by %g degrees, flip %d, blend mode %d, expected: 0 different pixels, got: %d of %d",
                                    positions[i].x, positions[i].y, positions[i].scale_x, positions[i].scale_y, positions[i].shift_x, positions[i].shift_y,
                                    copies[j].angle, (int)copies[j].flip, (int)blend_modes[k], num_wrong, num_drawn);
            }
        }
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that a texture that is flipped or rotated by a right angle looks like a normal copy of the turned image, with a render scale
 */
static int SDLCALL render_testRightAngleScaled(void *arg)
{
    static const struct
    {
        int texture_w, texture_h;
        SDL_FRect dst;
        SDL_FPoint center;
        float scale_x, scale_y;
    } copies[] = {
        { 16, 8, { 6.0f, 8.0f, 16.0f, 8.0f }, { 8.0f, 4.0f }, 2.0f, 2.0f },
        { 16, 8, { 12.0f, 14.0f, 16.0f, 8.0f }, { 10.5f, 2.0f }, 2.0f, 2.0f },
        { 32, 16, { 6.0f, 8.0f, 8.0f, 4.0f }, { 4.0f, 2.0f }, 4.0f, 4.0f },     /* all texels are visible with the scale */
        { 32, 16, { 6.0f, 8.0f, 8.0f, 4.0f }, { 4.0f, 2.0f }, 2.0f, 4.0f },     /* some of them */
        { 16, 8, { 6.5f, 8.5f, 8.5f, 4.5f }, { 4.25f, 2.25f }, 2.0f, 2.0f },      /* fractions that are whole pixels with the scale */
        { 16, 8, { 6.0f, 8.0f, 0.5f, 0.5f }, { 0.25f, 0.25f }, 4.0f, 4.0f }       /* less than a pixel without the scale */
    };
    static const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const int border = 2; /* around the image in the texture */
    int i, j, k, m, n, x, y;
    SDL_Surface *surface;
    SDL_Renderer *software = createFormatRenderer(SDL_PIXELFORMAT_XRGB8888, 96, 96, &surface);

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(copies); ++i) {
        const int w = copies[i].texture_w;
        const int h = copies[i].texture_h;
        const int pitch = w + 2 * border;
        const SDL_FRect src = { (float)border, (float)border, (float)w, (float)h };
        const bool minified = w > copies[i].dst.w * copies[i].scale_x || h > copies[i].dst.h * copies[i].scale_y;

        for (j = 1; j < 8; ++j) {
            const int turns = j / 2;
            const SDL_FlipMode flip = (j & 1) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
            const int turned_w = (turns & 1) ? h : w;
            const int turned_h = (turns & 1) ? w : h;
            /* From the rotation center to the middle of the image */
            SDL_FPoint middle = { copies[i].dst.w / 2.0f - copies[i].center.x, copies[i].dst.h / 2.0f - copies[i].center.y };
            SDL_FRect turned_dst;
            SDL_Texture *textures[2];
            Uint32 pixels[2][(32 + 4) * (16 + 4)];

            SDL_memset(pixels, 0xFF, sizeof(pixels));
            /* The second image is flipped and turned clockwise by hand */
            for (y = 0; y < h; ++y) {
                for (x = 0; x < w; ++x) {
                    const Uint32 pixel = 0xFF000000 | ((Uint32)(60 + x * 6) << 16) | ((Uint32)(60 + y * 12) << 8) | (((x + y) & 1) ? 200 : 20);
                    const int flipped_x = (flip == SDL_FLIP_HORIZONTAL) ? w - 1 - x : x;
                    int turned_x = flipped_x;
                    int turned_y = y;

                    if (turns == 1) {
                        turned_x = h - 1 - y;
                        turned_y = flipped_x;
                    } else if (turns == 2) {
                        turned_x = w - 1 - flipped_x;
                        turned_y = h - 1 - y;
                    } else if (turns == 3) {
                        turned_x = y;
                        turned_y = w - 1 - flipped_x;
                    }
                    pixels[0][(border + y) * pitch + border + x] = pixel;
                    pixels[1][turned_y * turned_w + turned_x] = pixel;
                }
            }
            for (k = 0; k < turns; ++k) {
                const float middle_x = middle.x;
                middle.x = -middle.y;
                middle.y = middle_x;
            }
            turned_dst.w = (turns & 1) ? copies[i].dst.h : copies[i].dst.w;
            turned_dst.h = (turns & 1) ? copies[i].dst.w : copies[i].dst.h;
            turned_dst.x = copies[i].dst.x + copies[i].center.x + middle.x - turned_dst.w / 2.0f;
            turned_dst.y = copies[i].dst.y + copies[i].center.y + middle.y - turned_dst.h / 2.0f;

            textures[0] = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, pitch, h + 2 * border);
            textures[1] = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, turned_w, turned_h);
            CHECK_FUNC(SDL_UpdateTexture, (textures[0], NULL, pixels[0], pitch * 4))
            CHECK_FUNC(SDL_UpdateTexture, (textures[1], NULL, pixels[1], turned_w * 4))

            for (k = 0; k < SDL_arraysize(blend_modes); ++k) {
                for (m = 0; m < SDL_arraysize(scale_modes); ++m) {
                    /* Only the area can be compared if one of two texels is left out, it doesn't have to be the same one */
                    const int tolerance = (minified && scale_modes[m] == SDL_SCALEMODE_NEAREST) ? 255 : 3;
                    SDL_Surface *results[2] = { NULL, NULL };
                    int num_drawn = 0, num_wrong = 0;

                    for (n = 0; n < 2; ++n) {
                        CHECK_FUNC(SDL_SetTextureBlendMode, (textures[n], blend_modes[k]))
                        CHECK_FUNC(SDL_SetTextureScaleMode, (textures[n], scale_modes[m]))
                        CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))
                        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
                        CHECK_FUNC(SDL_RenderClear, (software))
                        CHECK_FUNC(SDL_SetRenderScale, (software, copies[i].scale_x, copies[i].scale_y))
                        if (n == 0) {
                            CHECK_FUNC(SDL_RenderTextureRotated, (software, textures[n], &src, &copies[i].dst, turns * 90.0, &copies[i].center, flip))
                        } else {
                            CHECK_FUNC(SDL_RenderTexture, (software, textures[n], NULL, &turned_dst))
                        }
                        CHECK_FUNC(SDL_FlushRenderer, (software))
                        results[n] = SDL_DuplicateSurface(surface);
                        SDLTest_AssertCheck(results[n] != NULL, "Validate result from SDL_DuplicateSurface()");
                    }
                    if (results[0] && results[1]) {
                        for (y = 0; y < surface->h; ++y) {
                            for (x = 0; x < surface->w; ++x) {
                                Uint8 r = 0, g = 0, b = 0, expected_r = 0, expected_g = 0, expected_b = 0;
                                CHECK_FUNC(SDL_ReadSurfacePixel, (results[0], x, y, &r, &g, &b, NULL))
                                CHECK_FUNC(SDL_ReadSurfacePixel, (results[1], x, y, &expected_r, &expected_g, &expected_b, NULL))
                                if (expected_r) {
                                    ++num_drawn;
                                }
                                if ((r != 0) != (expected_r != 0) ||
                                    SDL_abs(r - expected_r) > tolerance || SDL_abs(g - expected_g) > tolerance || SDL_abs(b - expected_b) > tolerance) {
                                    ++num_wrong;
                                }
                            }
                        }
                        SDLTest_AssertCheck(num_drawn > 0 && num_wrong == 0, "Validate copy %d, rotated by %d degrees, flip %d, blend mode %d, scale mode %d, expected: 0 pixels that differ from the turned image, got: %d of %d",
                                            i, turns * 90, (int)flip, (int)blend_modes[k], (int)scale_modes[m], num_wrong, num_drawn);
                    }
                    SDL_DestroySurface(results[0]);
                    SDL_DestroySurface(results[1]);
                }
            }
            SDL_DestroyTexture(textures[0]);
            SDL_DestroyTexture(textures[1]);
        }
    }

    /* Less than a texel is drawn as one texel, like in a normal copy */
    {
        const SDL_FRect src = { 0.0f, 0.0f, 0.5f, 0.5f };
        const SDL_FRect dst = { 6.0f, 8.0f, 4.0f, 4.0f };
        SDL_Texture *texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, 200, 100, 50, 255);

        CHECK_FUNC(SDL_SetRenderScale, (software, 2.0f, 2.0f))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, &src, &dst, 0.0, NULL, SDL_FLIP_HORIZONTAL))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkPixel(surface, 12, 16, 200, 100, 50, 255, 0, "the first pixel of a copy of half a texel");
        checkPixel(surface, 19, 23, 200, 100, 50, 255, 0, "the last pixel of a copy of half a texel");
        checkPixel(surface, 20, 23, 0, 0, 0, 255, 0, "the pixel next to a copy of half a texel");
        SDL_DestroyTexture(texture);
    }

    /* Turning a square around its middle doesn't move it, also if its position isn't a sum of powers of two */
    {
        const SDL_FRect dst = { 13.0f, 14.8f, 2.3f, 2.3f };
        SDL_Texture *texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, 200, 100, 50, 255);

        for (i = 1; i < 4; ++i) {
            char what[64];
            SDL_snprintf(what, sizeof(what), "a small square rotated by %d degrees", i * 90);
            CHECK_FUNC(SDL_SetRenderScale, (software, 3.0f, 3.0f))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, i * 90.0, NULL, SDL_FLIP_NONE))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            checkPixel(surface, 38, 44, 0, 0, 0, 255, 0, what);
            checkPixel(surface, 39, 44, 200, 100, 50, 255, 0, what);
            checkPixel(surface, 44, 49, 200, 100, 50, 255, 0, what);
            checkPixel(surface, 45, 49, 0, 0, 0, 255, 0, what);
        }
        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that a rotated texture has the same pixels with a render scale and with coordinates that are multiplied by it
 */
static int SDLCALL render_testRotatedScaledCoordinates(void *arg)
{
    static const struct
    {
        float scale_x, scale_y;
        SDL_FRect dst;
        SDL_FPoint center;
    } copies[] = {
        { 4.0f, 4.0f, { 5.0f, 6.0f, 12.0f, 8.0f }, { 6.0f, 4.0f } },        /* all texels are visible with the scale */
        { 2.0f, 2.0f, { 16.0f, 18.0f, 16.5f, 8.5f }, { 3.0f, 2.5f } },
        { 1.5f, 1.5f, { 20.5f, 20.0f, 24.0f, 16.0f }, { 12.0f, 8.0f } },
        { 2.99f, 3.0f, { 8.0f, 8.0f, 16.0f, 12.0f }, { 8.0f, 6.0f } },      /* rounded, like the scale of a logical presentation */
        { 0.5f, 0.5f, { 40.0f, 60.0f, 96.0f, 64.0f }, { 48.0f, 32.0f } }
    };
    static const double angles[] = { 30.0, 45.0, -100.0, 181.0 };
    static const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const SDL_ScaleMode scale_modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    int i, j, k, m, n, x, y;
    Uint32 pixels[48 * 32];
    SDL_Surface *surface;
    SDL_Texture *texture;
    SDL_Renderer *software = createFormatRenderer(SDL_PIXELFORMAT_ARGB8888, 96, 96, &surface);

    if (!software) {
        return TEST_ABORTED;
    }

    for (y = 0; y < 32; ++y) {
        for (x = 0; x < 48; ++x) {
            pixels[y * 48 + x] = 0xFF000000 | ((Uint32)(60 + x * 4) << 16) | ((Uint32)(60 + y * 6) << 8) | (((x + y) & 1) ? 200 : 20);
        }
    }
    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 48, 32);
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 48 * 4))

    for (i = 0; i < SDL_arraysize(copies); ++i) {
        const float scale_x = copies[i].scale_x;
        const float scale_y = copies[i].scale_y;
        const SDL_FRect *dst = &copies[i].dst;
        const SDL_FRect scaled_dst = { dst->x * scale_x, dst->y * scale_y, dst->w * scale_x, dst->h * scale_y };
        const SDL_FPoint scaled_center = { copies[i].center.x * scale_x, copies[i].center.y * scale_y };

        for (j = 0; j < SDL_arraysize(angles); ++j) {
            const SDL_FlipMode flip = (j & 1) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;

            for (k = 0; k < SDL_arraysize(blend_modes); ++k) {
                for (m = 0; m < SDL_arraysize(scale_modes); ++m) {
                    SDL_Surface *results[2] = { NULL, NULL };
                    int num_drawn = 0, num_wrong = 0;

                    CHECK_FUNC(SDL_SetTextureBlendMode, (texture, blend_modes[k]))
                    CHECK_FUNC(SDL_SetTextureScaleMode, (texture, scale_modes[m]))
                    for (n = 0; n < 2; ++n) {
                        CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))
                        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 255, 255, 255))
                        CHECK_FUNC(SDL_RenderClear, (software))
                        if (n == 0) {
                            CHECK_FUNC(SDL_SetRenderScale, (software, scale_x, scale_y))
                            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, dst, angles[j], &copies[i].center, flip))
                        } else {
                            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &scaled_dst, angles[j], &scaled_center, flip))
                        }
                        CHECK_FUNC(SDL_FlushRenderer, (software))
                        results[n] = SDL_DuplicateSurface(surface);
                        SDLTest_AssertCheck(results[n] != NULL, "Validate result from SDL_DuplicateSurface()");
                    }
                    if (results[0] && results[1]) {
                        for (y = 0; y < surface->h; ++y) {
                            for (x = 0; x < surface->w; ++x) {
                                Uint8 r = 0, g = 0, b = 0, a = 0, expected_r = 0, expected_g = 0, expected_b = 0, expected_a = 0;
                                CHECK_FUNC(SDL_ReadSurfacePixel, (results[0], x, y, &r, &g, &b, &a))
                                CHECK_FUNC(SDL_ReadSurfacePixel, (results[1], x, y, &expected_r, &expected_g, &expected_b, &expected_a))
                                if (expected_b != 255) {
                                    ++num_drawn;
                                }
                                if (r != expected_r || g != expected_g || b != expected_b || a != expected_a) {
                                    ++num_wrong;
                                }
                            }
                        }
                        SDLTest_AssertCheck(num_drawn > 0 && num_wrong == 0, "Validate copy %d with a render scale of %gx%g, rotated by %g degrees, flip %d, blend mode %d, scale mode %d, expected: 0 different pixels, got: %d of %d",
                                            i, scale_x, scale_y, angles[j], (int)flip, (int)blend_modes[k], (int)scale_modes[m], num_wrong, num_drawn);
                    }
                    SDL_DestroySurface(results[0]);
                    SDL_DestroySurface(results[1]);
                }
            }
        }
    }
    SDL_DestroyTexture(texture);

    /* A scale that isn't uniform changes the shape: this square becomes a rhombus with a width of 90 and a height of 22 pixels */
    {
        const SDL_FRect square = { 4.0f, 40.0f, 16.0f, 16.0f };

        texture = createPixelTexture(software, SDL_PIXELFORMAT_ARGB8888, 200, 100, 50, 255);
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderScale, (software, 4.0f, 1.0f))
        CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &square, 45.0, NULL, SDL_FLIP_NONE))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkPixel(surface, 48, 48, 200, 100, 50, 255, 0, "the middle of the rhombus");
        checkPixel(surface, 48 - 34, 48, 200, 100, 50, 255, 0, "the left side of the rhombus");
        checkPixel(surface, 48 + 34, 48, 200, 100, 50, 255, 0, "the right side of the rhombus");
        checkPixel(surface, 48, 48 + 8, 200, 100, 50, 255, 0, "the bottom of the rhombus");
        checkPixel(surface, 48, 48 + 16, 0, 0, 0, 255, 0, "the target below the rhombus");
        checkPixel(surface, 48 + 34, 48 + 8, 0, 0, 0, 255, 0, "the target next to the lower right side of the rhombus");
        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that nothing is drawn if a flipped or rotated part of a texture starts right behind the texture
 */
static int SDLCALL render_testRotatedSourceOutside(void *arg)
{
    static const SDL_FRect sources[] = { { 8.0f, 0.0f, 8.0f, 8.0f }, { 0.0f, 8.0f, 8.0f, 8.0f }, { 8.0f, 8.0f, 8.0f, 8.0f } };
    static const struct
    {
        double angle;
        SDL_FlipMode flip;
    } copies[] = {
        { 0.0, SDL_FLIP_NONE }, { 0.0, SDL_FLIP_HORIZONTAL }, { 90.0, SDL_FLIP_NONE }, { 45.0, SDL_FLIP_NONE }
    };
    static const SDL_BlendMode blend_modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888 };
    const SDL_FRect dst = { 8.0f, 8.0f, 8.0f, 8.0f };
    int i, j, k, m, scale, x, y;
    Uint32 pixels[8 * 8];
    SDL_Surface *surface, *surface_before;
    SDL_Renderer *software = createFormatRenderer(SDL_PIXELFORMAT_XRGB8888, 48, 48, &surface);

    if (!software) {
        return TEST_ABORTED;
    }
    SDL_memset(pixels, 0xFF, sizeof(pixels));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = SDL_CreateTexture(software, formats[i], SDL_TEXTUREACCESS_STATIC, 8, 8);

        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 8 * 4))
        for (j = 0; j < SDL_arraysize(blend_modes); ++j) {
            CHECK_FUNC(SDL_SetTextureBlendMode, (texture, blend_modes[j]))
            for (k = 0; k < SDL_arraysize(sources); ++k) {
                for (m = 0; m < SDL_arraysize(copies); ++m) {
                    for (scale = 1; scale <= 2; ++scale) {
                        int num_drawn = 0;

                        CHECK_FUNC(SDL_SetRenderScale, (software, (float)scale, (float)scale))
                        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 200, 0, 255))
                        CHECK_FUNC(SDL_RenderClear, (software))
                        CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, &sources[k], &dst, copies[m].angle, NULL, copies[m].flip))
                        /* Leave memory behind that isn't zero and has the size of the scaled image */
                        surface_before = SDL_CreateSurface((int)dst.w, (int)dst.h, SDL_PIXELFORMAT_ARGB8888);
                        CHECK_FUNC(SDL_ClearSurface, (surface_before, 1.0f, 0.0f, 0.0f, 1.0f))
                        SDL_DestroySurface(surface_before);
                        CHECK_FUNC(SDL_FlushRenderer, (software))
                        for (y = 0; y < surface->h; ++y) {
                            for (x = 0; x < surface->w; ++x) {
                                Uint8 r = 0, g = 0, b = 0;
                                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, NULL))
                                if (r != 0 || g != 200 || b != 0) {
                                    ++num_drawn;
                                }
                            }
                        }
                        SDLTest_AssertCheck(num_drawn == 0, "Validate a copy from %g,%g of an 8x8 %s texture, rotated by %g degrees, flip %d, blend mode %d, scale %d, expected: 0 changed pixels, got: %d",
                                            sources[k].x, sources[k].y, SDL_GetPixelFormatName(formats[i]), copies[m].angle, (int)copies[m].flip, (int)blend_modes[j], scale, num_drawn);
                    }
                }
            }
        }
        SDL_DestroyTexture(texture);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper: Draw something with all blend modes on 16-bit formats, and check the color and alpha of the pixel at 16,16
 */
static int checkBlendingOn16BitFormats(bool (SDLCALL *draw)(SDL_Renderer *target), const char *what)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_XRGB1555, SDL_PIXELFORMAT_XRGB4444,
        SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ABGR1555, SDL_PIXELFORMAT_RGBA5551, SDL_PIXELFORMAT_BGRA5551,
        SDL_PIXELFORMAT_ARGB4444, SDL_PIXELFORMAT_ABGR4444, SDL_PIXELFORMAT_RGBA4444, SDL_PIXELFORMAT_BGRA4444
    };
    static const SDL_BlendMode modes[] = {
        SDL_BLENDMODE_BLEND, SDL_BLENDMODE_BLEND_PREMULTIPLIED, SDL_BLENDMODE_ADD, SDL_BLENDMODE_ADD_PREMULTIPLIED, SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL
    };
    static const int src[4] = { 160, 80, 240, 192 };
    int i, j, k, c;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(formats[i]);
        SDL_Surface *surface;
        SDL_Renderer *software = createFormatRenderer(formats[i], 32, 32, &surface);
        /* The channels can be rounded down to the next value that the format has */
        const int step = 255 / ((1 << details->Rbits) - 1) + 1;

        if (!software) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(modes); ++j) {
            for (k = 0; k < 2; ++k) {
                const int background_alpha = (k == 0) ? 255 : 0;
                Uint8 dst[4], actual[4];
                int expected[4];
                bool ok = true;

                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 64, 128, 192, (Uint8)background_alpha))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 16, 16, &dst[0], &dst[1], &dst[2], &dst[3]))
                for (c = 0; c < 3; ++c) {
                    const int s = src[c];
                    const int d = dst[c];
                    switch (modes[j]) {
                    case SDL_BLENDMODE_BLEND:
                        expected[c] = (s * src[3] + d * (255 - src[3])) / 255;
                        break;
                    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
                        expected[c] = s + d * (255 - src[3]) / 255;
                        break;
                    case SDL_BLENDMODE_ADD:
                        expected[c] = s * src[3] / 255 + d;
                        break;
                    case SDL_BLENDMODE_ADD_PREMULTIPLIED:
                        expected[c] = s + d;
                        break;
                    case SDL_BLENDMODE_MOD:
                        expected[c] = s * d / 255;
                        break;
                    default:
                        expected[c] = (s * d + d * (255 - src[3])) / 255;
                        break;
                    }
                    expected[c] = SDL_min(expected[c], 255);
                }
                expected[3] = dst[3];
                if (modes[j] == SDL_BLENDMODE_BLEND || modes[j] == SDL_BLENDMODE_BLEND_PREMULTIPLIED) {
                    expected[3] = src[3] + dst[3] * (255 - src[3]) / 255;
                    if (details->Abits == 1) {
                        expected[3] = (expected[3] >= 128) ? 255 : 0;
                    }
                }

                CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, modes[j]))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, (Uint8)src[0], (Uint8)src[1], (Uint8)src[2], (Uint8)src[3]))
                CHECK_FUNC(draw, (software))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 16, 16, &actual[0], &actual[1], &actual[2], &actual[3]))
                for (c = 0; c < 4; ++c) {
                    if (SDL_abs(actual[c] - expected[c]) > step) {
                        ok = false;
                    }
                }
                SDLTest_AssertCheck(ok, "Validate %s on %s with blend mode %" SDL_PRIu32 " and a background alpha of %d, expected: %d,%d,%d,%d, got: %d,%d,%d,%d",
                                    what, SDL_GetPixelFormatName(formats[i]), modes[j], background_alpha,
                                    expected[0], expected[1], expected[2], expected[3], actual[0], actual[1], actual[2], actual[3]);
            }
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }
    return TEST_COMPLETED;
}

static bool SDLCALL drawBlendedRect(SDL_Renderer *target)
{
    const SDL_FRect rect = { 8.0f, 8.0f, 16.0f, 16.0f };
    return SDL_RenderFillRect(target, &rect);
}

static bool SDLCALL drawBlendedPoint(SDL_Renderer *target)
{
    return SDL_RenderPoint(target, 16.0f, 16.0f);
}

/**
 * Tests rectangles and points with blend modes on 16-bit formats
 */
static int SDLCALL render_testBlend16BitFormats(void *arg)
{
    int result = checkBlendingOn16BitFormats(drawBlendedRect, "a rectangle");
    if (result == TEST_COMPLETED) {
        result = checkBlendingOn16BitFormats(drawBlendedPoint, "a point");
    }
    return result;
}

static bool SDLCALL drawBlendedHorizontalLine(SDL_Renderer *target)
{
    return SDL_RenderLine(target, 8.0f, 16.0f, 24.0f, 16.0f);
}

static bool SDLCALL drawBlendedVerticalLine(SDL_Renderer *target)
{
    return SDL_RenderLine(target, 16.0f, 8.0f, 16.0f, 24.0f);
}

static bool SDLCALL drawBlendedDiagonalLine(SDL_Renderer *target)
{
    return SDL_RenderLine(target, 8.0f, 8.0f, 24.0f, 24.0f);
}

static bool SDLCALL drawBlendedSlopedLine(SDL_Renderer *target)
{
    return SDL_RenderLine(target, 16.0f, 16.0f, 28.0f, 21.0f);
}

/**
 * Tests lines with blend modes on 16-bit formats
 */
static int SDLCALL render_testBlendLines16BitFormats(void *arg)
{
    int result = checkBlendingOn16BitFormats(drawBlendedHorizontalLine, "a horizontal line");
    if (result == TEST_COMPLETED) {
        result = checkBlendingOn16BitFormats(drawBlendedVerticalLine, "a vertical line");
    }
    if (result == TEST_COMPLETED) {
        result = checkBlendingOn16BitFormats(drawBlendedDiagonalLine, "a diagonal line");
    }
    if (result == TEST_COMPLETED) {
        result = checkBlendingOn16BitFormats(drawBlendedSlopedLine, "a sloped line");
    }
    return result;
}

/* This is one triangle, because the renderer draws two triangles that are a rectangle as a rectangle */
static bool drawBlendedGeometry(SDL_Renderer *target, SDL_Texture *texture)
{
    SDL_Vertex vertices[3];
    SDL_FColor color;
    int i;

    if (!SDL_GetRenderDrawColorFloat(target, &color.r, &color.g, &color.b, &color.a)) {
        return false;
    }
    SDL_zeroa(vertices);
    vertices[0].position.x = 4.0f;
    vertices[0].position.y = 4.0f;
    vertices[1].position.x = 30.0f;
    vertices[1].position.y = 16.0f;
    vertices[2].position.x = 4.0f;
    vertices[2].position.y = 28.0f;
    for (i = 0; i < SDL_arraysize(vertices); ++i) {
        vertices[i].color = color;
    }
    return SDL_RenderGeometry(target, texture, vertices, 3, NULL, 0);
}

static bool SDLCALL drawBlendedTriangle(SDL_Renderer *target)
{
    return drawBlendedGeometry(target, NULL);
}

static bool SDLCALL drawBlendedTexturedTriangle(SDL_Renderer *target)
{
    SDL_Texture *texture = createPixelTexture(target, SDL_PIXELFORMAT_ARGB8888, 255, 255, 255, 255);
    SDL_BlendMode mode = SDL_BLENDMODE_INVALID;
    const bool drawn = SDL_GetRenderDrawBlendMode(target, &mode) &&
                       SDL_SetTextureBlendMode(texture, mode) &&
                       drawBlendedGeometry(target, texture);
    SDL_DestroyTexture(texture);
    return drawn;
}

/**
 * Tests triangles with blend modes on formats with few bits of alpha
 */
static int SDLCALL render_testBlendTrianglesLowAlphaFormats(void *arg)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_XBGR2101010, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010
    };
    int i, j;
    int status = checkBlendingOn16BitFormats(drawBlendedTriangle, "a triangle");
    if (status == TEST_COMPLETED) {
        status = checkBlendingOn16BitFormats(drawBlendedTexturedTriangle, "a triangle with a texture");
    }

    /* Triangles have to look like rectangles, also if the surface has the default colorspace of its format */
    for (i = 0; i < SDL_arraysize(formats) && status == TEST_COMPLETED; ++i) {
        SDL_Surface *surface = SDL_CreateSurface(32, 32, formats[i]);
        SDL_Renderer *software = SDL_CreateSoftwareRenderer(surface);
        const int step = SDL_ISPIXELFORMAT_10BIT(formats[i]) ? 1 : (255 / ((1 << SDL_GetPixelFormatDetails(formats[i])->Rbits) - 1));
        Uint8 colors[2][4];

        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
        if (!software) {
            SDL_DestroySurface(surface);
            return TEST_ABORTED;
        }
        for (j = 0; j < 2; ++j) {
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 64, 128, 192, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_BLEND))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 160, 80, 240, 100))
            if (j == 0) {
                CHECK_FUNC(drawBlendedRect, (software))
            } else {
                CHECK_FUNC(drawBlendedTriangle, (software))
            }
            CHECK_FUNC(SDL_FlushRenderer, (software))
            CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 16, 16, &colors[j][0], &colors[j][1], &colors[j][2], &colors[j][3]))
        }
        SDLTest_AssertCheck(SDL_abs(colors[0][0] - colors[1][0]) <= step && SDL_abs(colors[0][1] - colors[1][1]) <= step &&
                            SDL_abs(colors[0][2] - colors[1][2]) <= step && colors[0][3] == colors[1][3],
                            "Validate a triangle on %s, expected the color of a rectangle: %d,%d,%d,%d, got: %d,%d,%d,%d", SDL_GetPixelFormatName(formats[i]),
                            colors[0][0], colors[0][1], colors[0][2], colors[0][3], colors[1][0], colors[1][1], colors[1][2], colors[1][3]);
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }
    return status;
}

/**
 * Helper: Create a 4x4 texture with a different color for each texel, see getGridColor()
 */
static SDL_Texture *createGridTexture(SDL_Renderer *target)
{
    SDL_Texture *texture = NULL;
    SDL_Surface *image = SDL_CreateSurface(4, 4, RENDER_COMPARE_FORMAT);
    int x, y;

    SDLTest_AssertCheck(image != NULL, "Verify SDL_CreateSurface() result");
    for (y = 0; y < 4; ++y) {
        for (x = 0; x < 4; ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (image, x, y, (Uint8)(x * 80), (Uint8)(y * 80), 128, 255))
        }
    }
    texture = SDL_CreateTextureFromSurface(target, image);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result");
    SDL_DestroySurface(image);
    CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))
    return texture;
}

/**
 * Helper: Get the color of a texel of createGridTexture() for positions of any size, if the texture is repeated
 */
static Uint32 getGridColor(int x, int y)
{
    return ((Uint32)((x & 3) * 80) << 16) | ((Uint32)((y & 3) * 80) << 8) | 128;
}

/**
 * Tests that textures are repeated in the same way for positive and negative texture coordinates
 */
static int SDLCALL render_testUVWrappingNegative(void *arg)
{
    /* The coordinates of the top left texel, the texture is drawn once from there */
    static const int offsets[] = { 0, 4, 2, -1, -2, -3, -4, -5, -8, -10 };
    /* The centers of some pixels are exactly at the start of a texel with a size of 6 pixels */
    static const int sizes[] = { 32, 6 };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(32, 32, &surface);
    SDL_Texture *texture;
    int i, j, x, y;

    if (!software) {
        return TEST_ABORTED;
    }
    texture = createGridTexture(software);
    CHECK_FUNC(SDL_SetRenderTextureAddressMode, (software, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP))

    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        for (j = 0; j < 3 * SDL_arraysize(sizes); ++j) {
            const int size = sizes[j / 3];
            const int offset_x = (j % 3 != 1) ? offsets[i] : 0;
            const int offset_y = (j % 3 != 0) ? offsets[i] : 0;
            const float min_u = offset_x / 4.0f;
            const float min_v = offset_y / 4.0f;
            SDL_Vertex vertices[4];
            int wrong = 0;

            setRectangle(vertices, 0.0f, 0.0f, (float)size, (float)size, min_u, min_v, min_u + 1.0f, min_v + 1.0f);
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 4, rectangleIndices, 6))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            for (y = 0; y < size; ++y) {
                for (x = 0; x < size; ++x) {
                    /* The texel at the center of the pixel */
                    const int texel_x = offset_x + (2 * x + 1) * 2 / size;
                    const int texel_y = offset_y + (2 * y + 1) * 2 / size;
                    if (countPixels(surface, x, y, 1, 1, getGridColor(texel_x, texel_y)) != 1) {
                        ++wrong;
                    }
                }
            }
            SDLTest_AssertCheck(wrong == 0, "Validate a texture that starts at texel %d,%d with a size of %d pixels, expected: 0 wrong pixels, got: %d", offset_x, offset_y, size, wrong);
        }
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that lines and rectangles with a size of one pixel are drawn with blend modes, and that no pixel is blended twice
 */
static int SDLCALL render_testBlendSinglePixelLines(void *arg)
{
    static const struct
    {
        const char *name;
        int count;
        SDL_FPoint points[7];
        int pixels;
    } tests[] = {
        { "a line", 2, { { 2, 2 }, { 8, 2 } }, 7 },
        { "a line without a length", 2, { { 5, 5 }, { 5, 5 } }, 1 },
        { "three times the same point", 3, { { 5, 5 }, { 5, 5 }, { 5, 5 } }, 1 },
        { "a repeated first point", 3, { { 2, 2 }, { 2, 2 }, { 8, 2 } }, 7 },
        { "a repeated last point", 3, { { 2, 2 }, { 2, 6 }, { 2, 6 } }, 5 },
        { "a closed line with repeated ends", 7, { { 2, 2 }, { 2, 2 }, { 8, 2 }, { 8, 6 }, { 2, 6 }, { 2, 2 }, { 2, 2 } }, 20 },
        { "a point outside of the target", 2, { { -1, 5 }, { -1, 5 } }, 0 },
        { "a line that ends in the first column", 2, { { -4, 5 }, { 0, 5 } }, 1 },
        { "a line that starts in the last column", 2, { { 15, 5 }, { 20, 5 } }, 1 }
    };
    static const SDL_BlendMode modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(16, 16, &surface);
    int i, j, x, y;

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        /* The last pass draws a rectangle */
        for (j = 0; j <= SDL_arraysize(tests); ++j) {
            const bool is_rect = (j == SDL_arraysize(tests));
            const char *name = is_rect ? "a rectangle of 1x1 pixels" : tests[j].name;
            const int expected = is_rect ? 1 : tests[j].pixels;
            const int color = (modes[i] == SDL_BLENDMODE_NONE) ? 255 : 128;
            int once = 0;
            int wrong = 0;

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, modes[i]))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 255, 255, 128))
            if (is_rect) {
                const SDL_FRect rect = { 5.0f, 5.0f, 1.0f, 1.0f };
                CHECK_FUNC(SDL_RenderRect, (software, &rect))
            } else {
                CHECK_FUNC(SDL_RenderLines, (software, tests[j].points, tests[j].count))
            }
            CHECK_FUNC(SDL_FlushRenderer, (software))

            for (y = 0; y < 16; ++y) {
                for (x = 0; x < 16; ++x) {
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, x, y, &r, &g, &b, &a))
                    if (SDL_abs(r - color) <= 2) {
                        ++once;
                    } else if (r != 0) {
                        ++wrong;
                    }
                }
            }
            SDLTest_AssertCheck(once == expected && wrong == 0, "Validate %s with blend mode %" SDL_PRIu32 ", expected: %d pixels drawn once and 0 more often, got: %d and %d",
                                name, modes[i], expected, once, wrong);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that rotated and flipped textures are at the right position with a scale and a viewport that is not a multiple of it
 */
static int SDLCALL render_testRotatedViewportOffset(void *arg)
{
    static const struct
    {
        const char *name;
        double angle;
        SDL_FlipMode flip;
    } copies[] = {
        { "drawn normally", 0.0, SDL_FLIP_NONE },
        { "flipped horizontally", 0.0, SDL_FLIP_HORIZONTAL },
        { "flipped vertically", 0.0, SDL_FLIP_VERTICAL },
        { "rotated by 90 degrees", 90.0, SDL_FLIP_NONE }
    };
    static const SDL_BlendMode modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    static const SDL_Point sizes[] = { { 74, 64 }, { 64, 74 }, { 68, 64 }, { 106, 96 }, { 39, 32 }, { 32, 39 } };
    int i, j, k, m;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        /* The logical size is centered in the output with an integer scale */
        const int scale = SDL_min(sizes[i].x, sizes[i].y) / 32;
        const int offset_x = (sizes[i].x - 32 * scale) / 2;
        const int offset_y = (sizes[i].y - 32 * scale) / 2;
        SDL_Surface *surface;
        SDL_Renderer *software = createSurfaceRenderer(sizes[i].x, sizes[i].y, &surface);
        SDL_Texture *texture;

        if (!software) {
            return TEST_ABORTED;
        }
        texture = createPixelTexture(software, RENDER_COMPARE_FORMAT, 255, 0, 0, 255);
        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 32, 32, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE))

        for (j = 0; j < SDL_arraysize(copies); ++j) {
            for (m = 0; m < SDL_arraysize(modes); ++m) {
                CHECK_FUNC(SDL_SetTextureBlendMode, (texture, modes[m]))
                for (k = 0; k <= 28; k += 7) {
                    const SDL_FRect dst = { (float)k, (float)k, 4.0f, 4.0f };
                    int inside, all;

                    CHECK_FUNC(SDL_RenderClear, (software))
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, copies[j].angle, NULL, copies[j].flip))
                    CHECK_FUNC(SDL_FlushRenderer, (software))
                    inside = countPixels(surface, offset_x + k * scale, offset_y + k * scale, 4 * scale, 4 * scale, 0xFF0000);
                    all = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
                    SDLTest_AssertCheck(inside == 16 * scale * scale && all == inside,
                                        "Validate a texture at %d,%d, %s with blend mode %" SDL_PRIu32 ", on a target of %dx%d pixels with scale %d, expected: %d pixels at the right position and %d in total, got: %d and %d",
                                        k, k, copies[j].name, modes[m], sizes[i].x, sizes[i].y, scale, 16 * scale * scale, 16 * scale * scale, inside, all);
                }
            }
        }

        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that SDL_RenderReadPixels() returns the colors of an output with a palette
 */
static int SDLCALL render_testReadPixelsPalette(void *arg)
{
    static const SDL_Color colors[] = {
        { 0, 0, 0, 255 },
        { 255, 0, 0, 255 },
        { 0, 255, 0, 255 },
        { 0, 0, 255, 255 }
    };
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_XRGB8888 };
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const char *name = SDL_GetPixelFormatName(formats[i]);
        const SDL_FRect half = { 0.0f, 0.0f, 8.0f, 16.0f };
        const SDL_Rect part = { 6, 2, 8, 4 };
        SDL_Surface *surface = SDL_CreateSurface(16, 16, formats[i]);
        SDL_Renderer *software;
        SDL_Surface *copy;
        SDL_Surface *converted;

        SDLTest_AssertCheck(surface != NULL, "Verify SDL_CreateSurface() result");
        if (!surface) {
            return TEST_ABORTED;
        }
        if (SDL_ISPIXELFORMAT_INDEXED(formats[i])) {
            SDL_Palette *palette = SDL_CreateSurfacePalette(surface);
            SDLTest_AssertCheck(palette != NULL, "Verify SDL_CreateSurfacePalette() result");
            CHECK_FUNC(SDL_SetPaletteColors, (palette, colors, 0, SDL_arraysize(colors)))
        }
        software = SDL_CreateSoftwareRenderer(surface);
        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
        if (!software) {
            SDL_DestroySurface(surface);
            return TEST_ABORTED;
        }

        /* The left half is red, and the right half is blue */
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, &half))
        copy = SDL_RenderReadPixels(software, &part);
        SDLTest_AssertCheck(copy != NULL, "Verify SDL_RenderReadPixels() result");

        /* The copy doesn't need the output any more */
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        if (!copy) {
            return TEST_ABORTED;
        }

        SDLTest_AssertCheck(copy->w == 8 && copy->h == 4, "Validate the size of the copy, expected: 8x4, got: %dx%d", copy->w, copy->h);
        SDLTest_AssertCheck(copy->format == formats[i], "Validate the format of the copy, expected: %s, got: %s", name, SDL_GetPixelFormatName(copy->format));
        checkPixel(copy, 1, 1, 255, 0, 0, 255, 0, name);
        checkPixel(copy, 2, 1, 0, 0, 255, 255, 0, name);

        converted = SDL_ConvertSurface(copy, RENDER_COMPARE_FORMAT);
        SDLTest_AssertCheck(converted != NULL, "Verify SDL_ConvertSurface() result for %s", name);
        if (converted) {
            checkPixel(converted, 1, 1, 255, 0, 0, 255, 0, name);
            checkPixel(converted, 2, 1, 0, 0, 255, 255, 0, name);
        }
        SDL_DestroySurface(converted);
        SDL_DestroySurface(copy);
    }

    return TEST_COMPLETED;
}

/**
 * Helper: Draw one triangle with texture coordinates that are given in texels
 */
static void drawTexelTriangle(SDL_Renderer *target, SDL_Texture *texture, float x, float y, float size)
{
    SDL_Vertex vertices[3];
    int i;

    SDL_zeroa(vertices);
    for (i = 0; i < SDL_arraysize(vertices); ++i) {
        const float right = (i == 1) ? 1.0f : 0.0f;
        const float bottom = (i == 2) ? 1.0f : 0.0f;
        vertices[i].position.x = 16.0f * right;
        vertices[i].position.y = 16.0f * bottom;
        vertices[i].tex_coord.x = (x + size * right) / texture->w;
        vertices[i].tex_coord.y = (y + size * bottom) / texture->h;
        vertices[i].color.r = vertices[i].color.g = vertices[i].color.b = vertices[i].color.a = 1.0f;
    }
    CHECK_FUNC(SDL_RenderClear, (target))
    CHECK_FUNC(SDL_RenderGeometry, (target, texture, vertices, 3, NULL, 0))
    CHECK_FUNC(SDL_FlushRenderer, (target))
}

/**
 * Tests that triangles start with the texel that their texture coordinates select
 */
static int SDLCALL render_testTriangleTexelEdges(void *arg)
{
    const int max_size = 64;
    const float offsets[] = { 0.5f, 1.25f, 2.75f, 3.5f };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(16, 16, &surface);
    SDL_Texture *texture;
    int size, i, x, y;
    int wrong = 0;
    int total = 0;

    if (!software) {
        return TEST_ABORTED;
    }

    /* Tiles of a single texel, in textures where every column and row has its own color */
    for (size = 1; size <= max_size; ++size) {
        SDL_Surface *image = SDL_CreateSurface(size, size, RENDER_COMPARE_FORMAT);
        if (!image) {
            SDLTest_AssertCheck(false, "Verify SDL_CreateSurface() result");
            break;
        }
        for (y = 0; y < size; ++y) {
            for (x = 0; x < size; ++x) {
                SDL_WriteSurfacePixel(image, x, y, (Uint8)(x * 3), (Uint8)(y * 3), 255, 255);
            }
        }
        texture = SDL_CreateTextureFromSurface(software, image);
        SDL_DestroySurface(image);
        if (!texture) {
            SDLTest_AssertCheck(false, "Verify SDL_CreateTextureFromSurface() result");
            break;
        }
        for (i = 0; i < size; ++i) {
            const int row = size - 1 - i;
            const Uint32 color = ((Uint32)(i * 3) << 16) | ((Uint32)(row * 3) << 8) | 255;
            drawTexelTriangle(software, texture, (float)i, (float)row, 1.0f);
            /* Everything that isn't black has to be the selected texel */
            if (countPixels(surface, 0, 0, 1, 1, color) != 1 ||
                countPixels(surface, 0, 0, 16, 16, color) + countPixels(surface, 0, 0, 16, 16, 0x000000) != 16 * 16) {
                ++wrong;
            }
            ++total;
        }
        SDL_DestroyTexture(texture);
    }
    SDLTest_AssertCheck(wrong == 0, "Validate triangles with a single texel, expected: 0 of %d are wrong, got: %d", total, wrong);

    /* A repeated texture looks the same if it's moved by its own size, also with parts of texels */
    texture = createGridTexture(software);
    CHECK_FUNC(SDL_SetRenderTextureAddressMode, (software, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP))
    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        SDL_Surface *expected;

        drawTexelTriangle(software, texture, offsets[i], offsets[i], 4.0f);
        expected = SDL_DuplicateSurface(surface);
        SDLTest_AssertCheck(expected != NULL, "Verify SDL_DuplicateSurface() result");
        if (!expected) {
            break;
        }
        SDLTest_AssertCheck(countPixels(expected, 0, 0, 1, 1, getGridColor((int)offsets[i], (int)offsets[i])) == 1, "Validate the first texel at %.2f", offsets[i]);
        drawTexelTriangle(software, texture, offsets[i] - 4.0f, offsets[i] - 4.0f, 4.0f);
        SDLTest_AssertCheck(samePixels(expected, surface), "Validate that a repeated texture is the same at %.2f and %.2f", offsets[i], offsets[i] - 4.0f);
        SDL_DestroySurface(expected);
    }

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests software renderer functionality
 */
static int SDLCALL render_testSoftware(void *arg)
{
    SDL_Renderer *software = SDL_CreateSoftwareRenderer(NULL);
    SDLTest_AssertPass("SDL_CreateSoftwareRenderer()");
    SDLTest_AssertCheck(software != NULL, "Check SDL_CreateSoftwareRenderer result: %s", software != NULL ? "success" : SDL_GetError());

    // Verify that we can't attach a software renderer to a window with an existing renderer
    SDLTest_AssertPass("Trying to attach to a window with an existing renderer");
    CHECK_FUNC(!SDL_SetSoftwareRendererWindow, (software, window));

    // Verify that we can attach a software renderer to a window without an existing renderer
    SDLTest_AssertPass("Trying to attach to a window without an existing renderer");
    SDL_DestroyRenderer(renderer);
    renderer = software;
    CHECK_FUNC(SDL_SetSoftwareRendererWindow, (renderer, window));

    // Verify that we can attach to a surface
    SDLTest_AssertPass("Trying to attach to a surface");
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    SDLTest_AssertCheck(surface != NULL, "Check SDL_CreateSurface result: %s", surface != NULL ? "success" : SDL_GetError());
    CHECK_FUNC(SDL_SetSoftwareRendererSurface, (renderer, surface));

    // Verify that destroying a surface in use doesn't crash
    SDLTest_AssertPass("Destroying a surface in use");
    SDL_DestroySurface(surface);
    CHECK_FUNC(SDL_RenderFillRect, (renderer, NULL));
    CHECK_FUNC(SDL_RenderPresent, (renderer));

    // Verify that the renderer kept the surface alive and is still drawing to it
    CHECK_FUNC(SDL_SetRenderDrawColor, (renderer, 0x11, 0x22, 0x33, 0xFF));
    CHECK_FUNC(SDL_RenderClear, (renderer));
    surface = SDL_RenderReadPixels(renderer, NULL);
    SDLTest_AssertCheck(surface != NULL, "Check SDL_RenderReadPixels result: %s", surface != NULL ? "success" : SDL_GetError());
    if (surface) {
        Uint8 r = 0, g = 0, b = 0, a = 0;
        CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, 0, &r, &g, &b, &a));
        SDLTest_AssertCheck(r == 0x11 && g == 0x22 && b == 0x33 && a == 0xFF, "Check pixel, expected 11 22 33 ff, got %.2x %.2x %.2x %.2x", r, g, b, a);
        SDL_DestroySurface(surface);
    }

    // Verify that we can attach to a window again
    SDLTest_AssertPass("Trying to attach to a window");
    CHECK_FUNC(SDL_SetSoftwareRendererWindow, (renderer, window));

    // Verify that we can set a NULL window
    SDLTest_AssertPass("Setting a NULL window should succeed");
    CHECK_FUNC(SDL_SetSoftwareRendererWindow, (renderer, NULL));

    return TEST_COMPLETED;
}

/**
 * Tests that the software renderer draws a rotated and flipped texture like a rotated texture with a flipped image
 */
static int SDLCALL render_testSoftwareRotatedFlip(void *arg)
{
    const SDL_FlipMode flips[] = { SDL_FLIP_HORIZONTAL, SDL_FLIP_VERTICAL, SDL_FLIP_HORIZONTAL_AND_VERTICAL };
    const SDL_ScaleMode modes[] = { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR };
    const double angles[] = { 30.0, 90.0, 100.0, -20.0 };
    const SDL_FRect dstrect = { 20.0f, 20.0f, 13.0f, 9.0f };
    SDL_Surface *image = SDL_CreateSurface(13, 9, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *targets[2];
    SDL_Renderer *software[2];
    int i, j, k, n, x, y;

    SDLTest_AssertCheck(image != NULL, "SDL_CreateSurface()");
    for (n = 0; n < 2; ++n) {
        targets[n] = SDL_CreateSurface(50, 50, SDL_PIXELFORMAT_ARGB8888);
        software[n] = SDL_CreateSoftwareRenderer(targets[n]);
        SDLTest_AssertCheck(targets[n] != NULL && software[n] != NULL, "Create a software renderer for a surface");
    }

    for (y = 0; y < image->h; ++y) {
        for (x = 0; x < image->w; ++x) {
            CHECK_FUNC(SDL_WriteSurfacePixel, (image, x, y, (Uint8)(x * 19), (Uint8)(y * 28), (Uint8)((x * y) % 7 * 36), 255));
        }
    }

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (j = 0; j < SDL_arraysize(flips); ++j) {
            SDL_Surface *flipped = SDL_DuplicateSurface(image);
            SDL_Texture *textures[2];

            CHECK_FUNC(SDL_FlipSurface, (flipped, flips[j]));
            textures[0] = SDL_CreateTextureFromSurface(software[0], image);
            textures[1] = SDL_CreateTextureFromSurface(software[1], flipped);

            for (k = 0; k < SDL_arraysize(angles); ++k) {
                int num_different = 0, num_drawn = 0;

                for (n = 0; n < 2; ++n) {
                    CHECK_FUNC(SDL_SetTextureScaleMode, (textures[n], modes[i]));
                    CHECK_FUNC(SDL_SetRenderDrawColor, (software[n], 0, 0, 0, 0));
                    CHECK_FUNC(SDL_RenderClear, (software[n]));
                    CHECK_FUNC(SDL_RenderTextureRotated, (software[n], textures[n], NULL, &dstrect, angles[k], NULL, (n == 0) ? flips[j] : SDL_FLIP_NONE));
                    CHECK_FUNC(SDL_RenderPresent, (software[n]));
                }
                for (y = 0; y < targets[0]->h; ++y) {
                    const Uint32 *row0 = (const Uint32 *)((const Uint8 *)targets[0]->pixels + y * targets[0]->pitch);
                    const Uint32 *row1 = (const Uint32 *)((const Uint8 *)targets[1]->pixels + y * targets[1]->pitch);
                    for (x = 0; x < targets[0]->w; ++x) {
                        if (row0[x] != row1[x]) {
                            ++num_different;
                        }
                        if (row1[x]) {
                            ++num_drawn;
                        }
                    }
                }
                SDLTest_AssertCheck(num_different == 0 && num_drawn >= 80, "Scale mode %d, flip %d, rotated by %g degrees, expected: 0 different pixels, got: %d different pixels of %d",
                                    (int)modes[i], (int)flips[j], angles[k], num_different, num_drawn);
            }
            SDL_DestroyTexture(textures[0]);
            SDL_DestroyTexture(textures[1]);
            SDL_DestroySurface(flipped);
        }
    }

    for (n = 0; n < 2; ++n) {
        SDL_DestroyRenderer(software[n]);
        SDL_DestroySurface(targets[n]);
    }
    SDL_DestroySurface(image);

    return TEST_COMPLETED;
}

/**
 * Tests that a window always knows its renderer, even if an allocation failed while the renderer was created
 *
 * \sa SDL_CreateRendererWithProperties
 * \sa SDL_GetRenderer
 */
static int SDLCALL render_testGetRendererWithoutMemory(void *arg)
{
    SDL_Window *test_window;
    SDL_Renderer *test_renderer;
    SDL_PropertiesID props;
    bool failed;
    int i = 0;

    test_window = SDL_CreateWindow("render_testGetRendererWithoutMemory", 64, 48, SDL_WINDOW_HIDDEN);
    SDLTest_AssertCheck(test_window != NULL, "Verify SDL_CreateWindow() result");
    if (!test_window) {
        return TEST_ABORTED;
    }
    if (!SDL_GetWindowSurface(test_window) || SDL_GetRenderer(test_window)) {
        SDLTest_Log("Skipping test: the window surface needs an accelerated renderer");
        SDL_DestroyWindow(test_window);
        return TEST_SKIPPED;
    }
    SDL_DestroyWindowSurface(test_window);
    props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, test_window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_SOFTWARE_RENDERER);

    do {
        FailAllocation(i);
        test_renderer = SDL_CreateRendererWithProperties(props);
        failed = RestoreAllocations();
        SDLTest_AssertCheck(SDL_GetRenderer(test_window) == test_renderer, "Verify that SDL_GetRenderer() returns the %s if allocation %d %s",
                            test_renderer ? "new renderer" : "value NULL", i, failed ? "failed" : "didn't fail");
        SDL_DestroyRenderer(test_renderer);
        ++i;
    } while (failed && i < 1000);

    SDLTest_AssertCheck(!failed, "Verify that SDL_CreateRendererWithProperties() was called without a failing allocation");
    SDLTest_AssertCheck(test_renderer != NULL, "Verify that there is a renderer if no allocation fails");
    SDLTest_AssertCheck(SDL_GetRenderer(test_window) == NULL, "Verify that SDL_GetRenderer() returns NULL after the renderer was destroyed");

    SDL_DestroyProperties(props);
    SDL_DestroyWindow(test_window);

    return TEST_COMPLETED;
}

/* Checks a pixel of a surface against the color 0xCC, 0x88, 0x22 */
static void check10BitPixel(SDL_Surface *target, int x, int y, int max_error, const char *what)
{
    Uint8 r = 0, g = 0, b = 0;

    SDL_ReadSurfacePixel(target, x, y, &r, &g, &b, NULL);
    SDLTest_AssertCheck(SDL_abs(r - 0xCC) <= max_error && SDL_abs(g - 0x88) <= max_error && SDL_abs(b - 0x22) <= max_error,
                        "Validate color of %s, expected: 204,136,34, got: %d,%d,%d", what, r, g, b);
}

/**
 * Tests that the software renderer draws images with the right colors to surfaces with 10 bits per channel
 *
 * \sa SDL_CreateSoftwareRenderer
 * \sa SDL_CreateTextureFromSurface
 */
static int SDLCALL render_testSoftware10BitColors(void *arg)
{
    static const SDL_PixelFormat target_formats[] = {
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_XBGR2101010, SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_ABGR2101010, SDL_PIXELFORMAT_XRGB8888
    };
    static const SDL_PixelFormat image_formats[] = {
        SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_ARGB2101010
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(target_formats); ++i) {
        for (j = 0; j < SDL_arraysize(image_formats); ++j) {
            const SDL_FRect copy_rect = { 0.0f, 0.0f, 16.0f, 16.0f };
            const SDL_FRect scaled_rect = { 0.0f, 20.0f, 24.0f, 24.0f };
            const SDL_FRect clipped_rect = { 40.0f, 40.0f, 32.0f, 32.0f };
            const SDL_FRect rotated_rect = { 40.0f, 0.0f, 16.0f, 16.0f };
            const SDL_FRect fill_rect = { 24.0f, 0.0f, 8.0f, 8.0f };
            /* The colors of 10-bit images are converted from HDR10 */
            const int max_error = SDL_ISPIXELFORMAT_10BIT(image_formats[j]) ? 4 : 1;
            SDL_Surface *target, *color, *image;
            SDL_Renderer *software;
            SDL_Texture *texture;

            SDLTest_Log("%s to %s", SDL_GetPixelFormatName(image_formats[j]), SDL_GetPixelFormatName(target_formats[i]));

            target = SDL_CreateSurface(64, 64, target_formats[i]);
            SDL_SetSurfaceColorspace(target, SDL_COLORSPACE_SRGB);
            software = SDL_CreateSoftwareRenderer(target);
            SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
            color = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_XRGB8888);
            SDL_FillSurfaceRect(color, NULL, SDL_MapSurfaceRGB(color, 0xCC, 0x88, 0x22));
            image = SDL_ConvertSurface(color, image_formats[j]);
            texture = SDL_CreateTextureFromSurface(software, image);
            SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result");
            if (!texture) {
                SDL_DestroySurface(image);
                SDL_DestroySurface(color);
                SDL_DestroyRenderer(software);
                SDL_DestroySurface(target);
                return TEST_ABORTED;
            }

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0xCC, 0x88, 0x22, 0xFF))
            CHECK_FUNC(SDL_RenderFillRect, (software, &fill_rect))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &copy_rect))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &scaled_rect))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &clipped_rect))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &rotated_rect, 90.0, NULL, SDL_FLIP_NONE))
            CHECK_FUNC(SDL_FlushRenderer, (software))

            check10BitPixel(target, 28, 4, 1, "the filled rectangle");
            check10BitPixel(target, 8, 8, max_error, "the texture");
            check10BitPixel(target, 12, 32, max_error, "the scaled texture");
            check10BitPixel(target, 52, 52, max_error, "the scaled texture at the border");
            check10BitPixel(target, 48, 8, max_error, "the rotated texture");

            SDL_DestroyTexture(texture);
            SDL_DestroySurface(image);
            SDL_DestroySurface(color);
            SDL_DestroyRenderer(software);
            SDL_DestroySurface(target);
        }

        /* Drawing to a render target first doesn't change the colors */
        for (j = 0; j < 2; ++j) {
            const SDL_PixelFormat texture_format = (j == 0) ? target_formats[i] : SDL_PIXELFORMAT_ARGB8888;
            const SDL_Colorspace texture_colorspace = (j == 0) ? SDL_COLORSPACE_SRGB : SDL_COLORSPACE_SRGB_LINEAR;
            SDL_PropertiesID props = SDL_CreateProperties();
            SDL_Surface *target = SDL_CreateSurface(64, 64, target_formats[i]);
            SDL_Renderer *software;
            SDL_Texture *texture;

            SDL_SetSurfaceColorspace(target, SDL_COLORSPACE_SRGB);
            software = SDL_CreateSoftwareRenderer(target);
            SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, texture_format);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, texture_colorspace);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
            texture = SDL_CreateTextureWithProperties(software, props);
            SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureWithProperties() result for a render target");
            SDL_DestroyProperties(props);

            CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0xCC, 0x88, 0x22, 0xFF))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            check10BitPixel(target, 32, 32, 1, (j == 0) ? "the render target" : "the render target with a linear colorspace");

            SDL_DestroyTexture(texture);
            SDL_DestroyRenderer(software);
            SDL_DestroySurface(target);
        }
    }

    return TEST_COMPLETED;
}

/* Draw everything that the software renderer supports */
static void drawForUnalignedPitch(SDL_Renderer *software, SDL_BlendMode blendmode)
{
    const SDL_FPoint points[] = { { 0.0f, 0.0f }, { 5.0f, 3.0f }, { 14.0f, 11.0f } };
    const SDL_FRect fill = { 9.0f, 1.0f, 5.0f, 4.0f };
    const SDL_FRect rect = { 1.0f, 6.0f, 6.0f, 5.0f };
    const SDL_FRect dstrect = { 8.0f, 6.0f, 4.0f, 4.0f };
    const SDL_Vertex vertices[] = {
        { { 9.0f, 6.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f } },
        { { 14.0f, 7.0f }, { 0.0f, 1.0f, 0.0f, 0.5f }, { 0.0f, 0.0f } },
        { { 10.0f, 11.0f }, { 0.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f } }
    };
    const Uint32 pixels[] = { 0xFF102030, 0x80FF0000, 0x4000FF00, 0xFFFFFFFF };
    SDL_Texture *texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 2, 2);

    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 40, 80, 120, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    /* The next commands run separately, and most of these pixels have to stay */
    CHECK_FUNC(SDL_FlushRenderer, (software))
    CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, blendmode))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 128, 64, 128))
    CHECK_FUNC(SDL_RenderPoints, (software, points, SDL_arraysize(points)))
    CHECK_FUNC(SDL_RenderLine, (software, 1.0f, 1.0f, 7.0f, 1.0f))
    CHECK_FUNC(SDL_RenderLine, (software, 7.0f, 2.0f, 7.0f, 9.0f))
    CHECK_FUNC(SDL_RenderLine, (software, 1.0f, 2.0f, 5.0f, 6.0f))
    CHECK_FUNC(SDL_RenderLine, (software, 0.0f, 11.0f, 13.0f, 5.0f))
    CHECK_FUNC(SDL_RenderFillRect, (software, &fill))
    CHECK_FUNC(SDL_RenderRect, (software, &rect))
    SDLTest_AssertCheck(texture != NULL, "Check SDL_CreateTexture result: %s", texture != NULL ? "success" : SDL_GetError());
    if (texture) {
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 2 * sizeof(pixels[0])))
        CHECK_FUNC(SDL_SetTextureBlendMode, (texture, blendmode))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &dstrect))
        CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dstrect, 30.0, NULL, SDL_FLIP_NONE))
    }
    CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, SDL_arraysize(vertices), NULL, 0))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    SDL_DestroyTexture(texture);
}

/**
 * Tests drawing to surfaces with a pitch that isn't a multiple of the pixel size
 */
static int SDLCALL render_testSoftwareUnalignedPitch(void *arg)
{
    enum { WIDTH = 15, HEIGHT = 12, PADDING = 3 };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888 };
    const SDL_BlendMode blendmodes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    Uint32 memory[HEIGHT * (WIDTH + 1)];
    int i, j, x, y;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int length = WIDTH * SDL_BYTESPERPIXEL(formats[i]);
        const int pitch = length + PADDING;

        for (j = 0; j < SDL_arraysize(blendmodes); ++j) {
            SDL_Surface *surfaces[2];
            int n, wrong_rows = 0, wrong_bytes = 0;

            SDL_memset(memory, 0xA5, sizeof(memory));
            surfaces[0] = SDL_CreateSurface(WIDTH, HEIGHT, formats[i]);
            surfaces[1] = SDL_CreateSurfaceFrom(WIDTH, HEIGHT, formats[i], memory, pitch);
            for (n = 0; n < 2; ++n) {
                SDL_Renderer *software = surfaces[n] ? SDL_CreateSoftwareRenderer(surfaces[n]) : NULL;
                SDLTest_AssertCheck(software != NULL, "Check SDL_CreateSoftwareRenderer result: %s", software != NULL ? "success" : SDL_GetError());
                if (software) {
                    drawForUnalignedPitch(software, blendmodes[j]);
                    SDL_DestroyRenderer(software);
                }
            }
            if (surfaces[0] && surfaces[1]) {
                SDLTest_AssertCheck(surfaces[1]->pixels == memory && surfaces[1]->pitch == pitch, "The surface must still have its pixels and pitch");
                for (y = 0; y < HEIGHT; ++y) {
                    const Uint8 *row = (const Uint8 *)memory + y * pitch;
                    wrong_rows += (SDL_memcmp(row, (const Uint8 *)surfaces[0]->pixels + y * surfaces[0]->pitch, length) != 0);
                    for (x = length; x < pitch; ++x) {
                        wrong_bytes += (row[x] != 0xA5);
                    }
                }
                SDLTest_AssertCheck(wrong_rows == 0 && wrong_bytes == 0,
                                    "Draw to %s with blend mode %d, expected: 0 wrong rows and 0 changed bytes between them, got: %d and %d",
                                    SDL_GetPixelFormatName(formats[i]), (int)blendmodes[j], wrong_rows, wrong_bytes);
            }
            SDL_DestroySurface(surfaces[0]);
            SDL_DestroySurface(surfaces[1]);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Tests drawing points, lines and rects that are more than 4 GB after the start of the surface
 */
static int SDLCALL render_testSoftwareLargePitch(void *arg)
{
    /* The last 4 rows start after 4 GB, or 2 GB of 16-bit pixels. Only a few bytes of each row are used, so this normally doesn't need that much physical memory */
    enum { WIDTH = 8, HEIGHT = 36, PITCH = 0x8000000 };
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_RGB332, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ARGB8888 };
    const SDL_BlendMode blendmodes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    const SDL_FPoint points[] = { { 7.0f, 0.0f }, { 0.0f, 16.0f }, { 6.0f, 32.0f }, { 7.0f, 35.0f } };
    const SDL_FRect rect = { 0.0f, 32.0f, 5.0f, 4.0f };
    const SDL_FRect fill = { 3.0f, 32.0f, 4.0f, 4.0f };
    const struct {
        const char *name;
        SDL_FPoint points[2];
    } lines[] = {
        { "a horizontal line", { { 1.0f, 34.0f }, { 6.0f, 34.0f } } },
        { "a horizontal line to the left", { { 7.0f, 33.0f }, { 0.0f, 33.0f } } },
        { "a vertical line", { { 2.0f, 32.0f }, { 2.0f, 35.0f } } },
        { "a vertical line up", { { 5.0f, 35.0f }, { 5.0f, 32.0f } } },
        { "a long vertical line", { { 3.0f, 9.0f }, { 3.0f, 34.0f } } },
        { "a diagonal line down to the right", { { 0.0f, 32.0f }, { 3.0f, 35.0f } } },
        { "a diagonal line down to the left", { { 5.0f, 32.0f }, { 2.0f, 35.0f } } },
        { "a diagonal line up to the left", { { 7.0f, 35.0f }, { 4.0f, 32.0f } } },
        { "a diagonal line up to the right", { { 1.0f, 35.0f }, { 4.0f, 32.0f } } },
        { "a sloped line", { { 0.0f, 32.0f }, { 7.0f, 34.0f } } }
    };
    const int num_draws = SDL_arraysize(lines) + 3;
    Uint8 *pixels;
    int i, j, k, n, y;

    if (sizeof(void *) < 8) {
        SDLTest_Log("The address space is too small");
        return TEST_SKIPPED;
    }
    pixels = (Uint8 *)SDL_malloc((size_t)(HEIGHT - 1) * PITCH + WIDTH * 4);
    if (!pixels) {
        SDLTest_Log("Can't allocate the pixels: %s", SDL_GetError());
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int length = WIDTH * SDL_BYTESPERPIXEL(formats[i]);
        SDL_Surface *surfaces[2];
        SDL_Renderer *renderers[2];

        surfaces[0] = SDL_CreateSurface(WIDTH, HEIGHT, formats[i]);
        surfaces[1] = SDL_CreateSurfaceFrom(WIDTH, HEIGHT, formats[i], pixels, PITCH);
        for (n = 0; n < 2; ++n) {
            renderers[n] = surfaces[n] ? SDL_CreateSoftwareRenderer(surfaces[n]) : NULL;
            SDLTest_AssertCheck(renderers[n] != NULL, "Check SDL_CreateSoftwareRenderer result: %s", renderers[n] != NULL ? "success" : SDL_GetError());
        }

        for (j = 0; j < SDL_arraysize(blendmodes) && renderers[0] && renderers[1]; ++j) {
            for (k = 0; k < num_draws; ++k) {
                const char *name = NULL;
                int changed_rows = 0, wrong_rows = 0;

                for (n = 0; n < 2; ++n) {
                    for (y = 0; y < HEIGHT; ++y) {
                        SDL_memset((Uint8 *)surfaces[n]->pixels + (size_t)y * surfaces[n]->pitch, 0x40, length);
                    }
                    CHECK_FUNC(SDL_SetRenderDrawBlendMode, (renderers[n], blendmodes[j]))
                    CHECK_FUNC(SDL_SetRenderDrawColor, (renderers[n], 255, 200, 100, 192))
                    if (k < SDL_arraysize(lines)) {
                        name = lines[k].name;
                        CHECK_FUNC(SDL_RenderLines, (renderers[n], lines[k].points, SDL_arraysize(lines[k].points)))
                    } else if (k == SDL_arraysize(lines)) {
                        name = "points";
                        CHECK_FUNC(SDL_RenderPoints, (renderers[n], points, SDL_arraysize(points)))
                    } else if (k == SDL_arraysize(lines) + 1) {
                        name = "a rect";
                        CHECK_FUNC(SDL_RenderRect, (renderers[n], &rect))
                    } else {
                        name = "a filled rect";
                        CHECK_FUNC(SDL_RenderFillRect, (renderers[n], &fill))
                    }
                    CHECK_FUNC(SDL_FlushRenderer, (renderers[n]))
                }

                for (y = 0; y < HEIGHT; ++y) {
                    const Uint8 *expected = (const Uint8 *)surfaces[0]->pixels + y * surfaces[0]->pitch;
                    int x = 0;

                    while (x < length && expected[x] == 0x40) {
                        ++x;
                    }
                    changed_rows += (y >= HEIGHT - 4 && x < length);
                    wrong_rows += (SDL_memcmp(pixels + (size_t)y * PITCH, expected, length) != 0);
                }
                SDLTest_AssertCheck(changed_rows > 0 && wrong_rows == 0,
                                    "Draw %s on %s with blend mode %d, expected: changes after 4 GB and 0 wrong rows, got: %d changed rows and %d wrong rows",
                                    name, SDL_GetPixelFormatName(formats[i]), (int)blendmodes[j], changed_rows, wrong_rows);
            }
        }

        for (n = 0; n < 2; ++n) {
            SDL_DestroyRenderer(renderers[n]);
            SDL_DestroySurface(surfaces[n]);
        }
    }
    SDL_free(pixels);

    return TEST_COMPLETED;
}

/**
 * Tests that CopyEx vertex data stays properly aligned after geometry commands and buffer growth
 *
 * \sa SDL_RenderGeometry
 * \sa SDL_RenderTextureRotated
 */
static int SDLCALL render_testSoftwareCopyExAlignment(void *arg)
{
    SDL_Surface *surface = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Renderer *software;
    SDL_Texture *texture;
    Uint32 green_pixels[16];
    const SDL_Vertex tri[3] = {
        { { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f } },
        { { 12.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f } },
        { { 0.0f, 12.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f } }
    };
    const SDL_FRect dst = { 12.0f, 12.0f, 8.0f, 8.0f };
    Uint8 r = 0, g = 0, b = 0, a = 0;
    int i;

    SDLTest_AssertCheck(surface != NULL, "Verify SDL_CreateSurface() result");
    if (!surface) {
        return TEST_ABORTED;
    }

    software = SDL_CreateSoftwareRenderer(surface);
    SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
    if (!software) {
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }

    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, 4, 4);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    if (!texture) {
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        return TEST_ABORTED;
    }

    for (i = 0; i < 16; ++i) {
        green_pixels[i] = 0x0000FF00u;
    }
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, green_pixels, 4 * sizeof(Uint32)))

    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
    CHECK_FUNC(SDL_RenderClear, (software))

    /* Queue enough geometry + rotated copies in one batch to hit 4-byte offsets and grow the vertex buffer */
    for (i = 0; i < 64; ++i) {
        CHECK_FUNC(SDL_RenderGeometry, (software, (i & 1) ? texture : NULL, tri, 3, NULL, 0))
        CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &dst, 30.0, NULL, SDL_FLIP_NONE))
    }
    CHECK_FUNC(SDL_RenderGeometry, (software, NULL, tri, 3, NULL, 0))
    CHECK_FUNC(SDL_FlushRenderer, (software))

    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 2, 2, &r, &g, &b, &a))
    SDLTest_AssertCheck(r == 255 && g == 0 && b == 0, "Triangle pixel, expected: 255,0,0, got: %d,%d,%d", r, g, b);

    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 16, 16, &r, &g, &b, &a))
    SDLTest_AssertCheck(r == 0 && g == 255 && b == 0, "Rotated texture pixel, expected: 0,255,0, got: %d,%d,%d", r, g, b);

    CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 30, 30, &r, &g, &b, &a))
    SDLTest_AssertCheck(r == 0 && g == 0 && b == 255, "Background pixel, expected: 0,0,255, got: %d,%d,%d", r, g, b);

    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);
    return TEST_COMPLETED;
}

/**
 * Tests that 10-bit and floating-point textures with alpha keep their alpha channel on software renderers without alpha
 *
 * \sa SDL_CreateSoftwareRenderer
 * \sa SDL_CreateTextureWithProperties
 * \sa SDL_CreateTextureFromSurface
 */
static int SDLCALL render_testSoftwareWideAlphaTextures(void *arg)
{
    static const SDL_PixelFormat surface_formats[] = {
        SDL_PIXELFORMAT_XRGB8888,
        SDL_PIXELFORMAT_XRGB2101010,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_ARGB8888
    };
    static const SDL_PixelFormat alpha_formats[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_ABGR2101010,
        SDL_PIXELFORMAT_ARGB2101010,
        SDL_PIXELFORMAT_RGBA64,
        SDL_PIXELFORMAT_RGBA64_FLOAT,
        SDL_PIXELFORMAT_RGBA128_FLOAT
    };
    static const SDL_PixelFormat opaque_formats[] = {
        SDL_PIXELFORMAT_XRGB2101010,
        SDL_PIXELFORMAT_RGB48_FLOAT
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(surface_formats); ++i) {
        SDL_Surface *surface = SDL_CreateSurface(8, 8, surface_formats[i]);
        SDL_Renderer *software;

        SDLTest_AssertCheck(surface != NULL, "Verify SDL_CreateSurface(%s) result", SDL_GetPixelFormatName(surface_formats[i]));
        if (!surface) {
            return TEST_ABORTED;
        }
        SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
        software = SDL_CreateSoftwareRenderer(surface);
        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
        if (!software) {
            SDL_DestroySurface(surface);
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(alpha_formats); ++j) {
            SDL_Surface *image = SDL_CreateSurface(4, 4, alpha_formats[j]);
            SDL_PropertiesID props;
            SDL_Texture *textures[2];
            int k;

            SDLTest_AssertCheck(image != NULL, "Verify SDL_CreateSurface(%s) result", SDL_GetPixelFormatName(alpha_formats[j]));
            if (!image) {
                SDL_DestroyRenderer(software);
                SDL_DestroySurface(surface);
                return TEST_ABORTED;
            }
            SDL_SetSurfaceColorspace(image, SDL_COLORSPACE_SRGB);
            CHECK_FUNC(SDL_ClearSurface, (image, 1.0f, 0.0f, 0.0f, 0.0f))
            CHECK_FUNC(SDL_WriteSurfacePixelFloat, (image, 0, 0, 1.0f, 0.0f, 0.0f, 1.0f))

            props = SDL_CreateProperties();
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, alpha_formats[j]);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 4);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 4);
            textures[0] = SDL_CreateTextureWithProperties(software, props);
            SDL_DestroyProperties(props);
            SDLTest_AssertCheck(textures[0] != NULL, "Verify SDL_CreateTextureWithProperties(%s) result", SDL_GetPixelFormatName(alpha_formats[j]));
            if (textures[0]) {
                CHECK_FUNC(SDL_UpdateTexture, (textures[0], NULL, image->pixels, image->pitch))
            }

            textures[1] = SDL_CreateTextureFromSurface(software, image);
            SDLTest_AssertCheck(textures[1] != NULL, "Verify SDL_CreateTextureFromSurface(%s) result", SDL_GetPixelFormatName(alpha_formats[j]));

            for (k = 0; k < 2; ++k) {
                Uint8 r = 0, g = 0, b = 0, a = 0;
                if (!textures[k]) {
                    continue;
                }
                CHECK_FUNC(SDL_SetTextureBlendMode, (textures[k], SDL_BLENDMODE_BLEND))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_RenderTexture, (software, textures[k], NULL, NULL))
                CHECK_FUNC(SDL_FlushRenderer, (software))

                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 6, 6, &r, &g, &b, &a))
                SDLTest_AssertCheck(r == 0 && g == 255 && b == 0,
                                    "Transparent %s texture (%s) on %s, expected: 0,255,0, got: %d,%d,%d",
                                    SDL_GetPixelFormatName(alpha_formats[j]),
                                    k == 0 ? "properties" : "surface",
                                    SDL_GetPixelFormatName(surface_formats[i]), r, g, b);

                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 0, 0, &r, &g, &b, &a))
                SDLTest_AssertCheck(r == 255 && g == 0 && b == 0,
                                    "Opaque pixel of %s texture (%s) on %s, expected: 255,0,0, got: %d,%d,%d",
                                    SDL_GetPixelFormatName(alpha_formats[j]),
                                    k == 0 ? "properties" : "surface",
                                    SDL_GetPixelFormatName(surface_formats[i]), r, g, b);

                SDL_DestroyTexture(textures[k]);
            }
            SDL_DestroySurface(image);
        }

        for (j = 0; j < SDL_arraysize(opaque_formats); ++j) {
            SDL_Surface *image = SDL_CreateSurface(4, 4, opaque_formats[j]);
            SDL_PropertiesID props;
            SDL_Texture *texture;
            Uint8 r = 0, g = 0, b = 0, a = 0;

            SDLTest_AssertCheck(image != NULL, "Verify SDL_CreateSurface(%s) result", SDL_GetPixelFormatName(opaque_formats[j]));
            if (!image) {
                SDL_DestroyRenderer(software);
                SDL_DestroySurface(surface);
                return TEST_ABORTED;
            }
            SDL_SetSurfaceColorspace(image, SDL_COLORSPACE_SRGB);
            CHECK_FUNC(SDL_ClearSurface, (image, 1.0f, 0.0f, 0.0f, 1.0f))

            props = SDL_CreateProperties();
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, opaque_formats[j]);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 4);
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 4);
            texture = SDL_CreateTextureWithProperties(software, props);
            SDL_DestroyProperties(props);
            SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureWithProperties(%s) result", SDL_GetPixelFormatName(opaque_formats[j]));
            if (texture) {
                CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, image->pixels, image->pitch))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, NULL))
                CHECK_FUNC(SDL_FlushRenderer, (software))

                CHECK_FUNC(SDL_ReadSurfacePixel, (surface, 4, 4, &r, &g, &b, &a))
                SDLTest_AssertCheck(r >= 253 && g <= 2 && b <= 2,
                                    "Opaque %s texture on %s, expected: ~255,0,0, got: %d,%d,%d",
                                    SDL_GetPixelFormatName(opaque_formats[j]),
                                    SDL_GetPixelFormatName(surface_formats[i]), r, g, b);
                SDL_DestroyTexture(texture);
            }
            SDL_DestroySurface(image);
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the software renderer draws the right colors to render targets that are HDR10 or linear by default
 *
 * \sa SDL_CreateTexture
 * \sa SDL_SetRenderTarget
 */
static int SDLCALL render_testSoftware10BitTargets(void *arg)
{
    static const SDL_PixelFormat surface_formats[] = {
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_ABGR2101010, SDL_PIXELFORMAT_XRGB8888
    };
    static const SDL_PixelFormat target_formats[] = {
        SDL_PIXELFORMAT_XRGB2101010, SDL_PIXELFORMAT_ABGR2101010, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_PIXELFORMAT_ARGB8888
    };
    const SDL_FRect fill_rect = { 0.0f, 0.0f, 8.0f, 8.0f };
    const SDL_FRect copy_rect = { 8.0f, 0.0f, 8.0f, 8.0f };
    const SDL_FRect mod_rect = { 16.0f, 0.0f, 8.0f, 8.0f };
    const SDL_FRect rotated_rect = { 24.0f, 0.0f, 8.0f, 8.0f };
    const SDL_FRect blend_rect = { 0.0f, 8.0f, 8.0f, 8.0f };
    const struct
    {
        const char *name;
        int x, y;
        int max_error;
    } checks[] = {
        { "a filled rectangle", 4, 4, 1 },
        { "a texture", 12, 4, 1 },
        { "a texture with a color mod", 20, 4, 2 },
        { "a rotated texture", 28, 4, 1 },
        { "a blended rectangle", 4, 12, 2 },
        { "a triangle", 10, 10, 1 },
        { "a triangle with a texture", 18, 10, 1 },
        { "the cleared background", 28, 12, 1 }
    };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(surface_formats); ++i) {
        for (j = 0; j < SDL_arraysize(target_formats); ++j) {
            SDL_Surface *surface = SDL_CreateSurface(32, 16, surface_formats[i]);
            SDL_Surface *image = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_XRGB8888);
            SDL_Surface *target_image, *pixels;
            SDL_Renderer *software;
            SDL_Texture *texture, *target;
            SDL_Vertex vertices[3];

            SDLTest_Log("%s target on a surface with %s", SDL_GetPixelFormatName(target_formats[j]), SDL_GetPixelFormatName(surface_formats[i]));

            SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
            software = SDL_CreateSoftwareRenderer(surface);
            SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer() result");
            SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGB(image, 0xCC, 0x88, 0x22));
            texture = SDL_CreateTextureFromSurface(software, image);
            SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result");
            target = SDL_CreateTexture(software, target_formats[j], SDL_TEXTUREACCESS_TARGET, 32, 16);
            SDLTest_AssertCheck(target != NULL, "Verify SDL_CreateTexture() result");
            if (!texture || !target) {
                SDL_DestroyRenderer(software);
                SDL_DestroySurface(image);
                SDL_DestroySurface(surface);
                return TEST_ABORTED;
            }

            /* Everything gets the color 0xCC, 0x88, 0x22 */
            CHECK_FUNC(SDL_SetRenderTarget, (software, target))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0xCC, 0x88, 0x22, 0xFF))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 0xFF))
            for (k = 0; k < SDL_arraysize(checks) - 1; ++k) {
                const SDL_FRect rect = { (float)checks[k].x - 2.0f, (float)checks[k].y - 2.0f, 4.0f, 4.0f };
                CHECK_FUNC(SDL_RenderFillRect, (software, &rect))
            }
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0xCC, 0x88, 0x22, 0xFF))
            CHECK_FUNC(SDL_RenderFillRect, (software, &fill_rect))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &copy_rect))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &rotated_rect, 90.0, NULL, SDL_FLIP_NONE))

            /* The color mod makes 0x66, 0x44, 0x11 from the texture, and the same is added by a rectangle */
            CHECK_FUNC(SDL_SetTextureColorModFloat, (texture, 0.5f, 0.5f, 0.5f))
            CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &mod_rect))
            CHECK_FUNC(SDL_SetTextureColorModFloat, (texture, 1.0f, 1.0f, 1.0f))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_ADD))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0x66, 0x44, 0x11, 0xFF))
            CHECK_FUNC(SDL_RenderFillRect, (software, &mod_rect))

            /* The average of two colors */
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_NONE))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0x98, 0x10, 0x44, 0xFF))
            CHECK_FUNC(SDL_RenderFillRect, (software, &blend_rect))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_BLEND))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0xFF, 0xFF, 0x00, 0x80))
            CHECK_FUNC(SDL_RenderFillRect, (software, &blend_rect))
            CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, SDL_BLENDMODE_NONE))

            /* Triangles that aren't half of a rectangle */
            SDL_zeroa(vertices);
            for (k = 0; k < 3; ++k) {
                vertices[k].color.r = 0xCC / 255.0f;
                vertices[k].color.g = 0x88 / 255.0f;
                vertices[k].color.b = 0x22 / 255.0f;
                vertices[k].color.a = 1.0f;
            }
            vertices[0].position.x = 8.0f;
            vertices[0].position.y = 8.0f;
            vertices[1].position.x = 16.0f;
            vertices[1].position.y = 8.0f;
            vertices[2].position.x = 9.0f;
            vertices[2].position.y = 16.0f;
            CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, 3, NULL, 0))
            for (k = 0; k < 3; ++k) {
                vertices[k].position.x += 8.0f;
                vertices[k].color.r = 1.0f;
                vertices[k].color.g = 1.0f;
                vertices[k].color.b = 1.0f;
            }
            vertices[1].tex_coord.x = 1.0f;
            vertices[2].tex_coord.y = 1.0f;
            CHECK_FUNC(SDL_RenderGeometry, (software, texture, vertices, 3, NULL, 0))

            pixels = SDL_RenderReadPixels(software, NULL);
            SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result");
            CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
            CHECK_FUNC(SDL_RenderTexture, (software, target, NULL, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            for (k = 0; k < SDL_arraysize(checks); ++k) {
                char what[64];
                SDL_snprintf(what, sizeof(what), "%s in the target", checks[k].name);
                check10BitPixel(pixels, checks[k].x, checks[k].y, checks[k].max_error, what);
                SDL_snprintf(what, sizeof(what), "%s on the surface", checks[k].name);
                check10BitPixel(surface, checks[k].x, checks[k].y, checks[k].max_error, what);
            }
            SDL_DestroySurface(pixels);

            /* The pixels for the target have its format and colorspace */
            target_image = SDL_ConvertSurface(image, target_formats[j]);
            SDLTest_AssertCheck(target_image != NULL, "Verify SDL_ConvertSurface() result");
            if (target_image) {
                const SDL_Rect rect = { 16, 0, 8, 8 };
                CHECK_FUNC(SDL_SetRenderTarget, (software, target))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 0xFF))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
                CHECK_FUNC(SDL_UpdateTexture, (target, &rect, target_image->pixels, target_image->pitch))
                CHECK_FUNC(SDL_RenderTexture, (software, target, NULL, NULL))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                check10BitPixel(surface, 20, 4, 4, "the updated pixels");
                SDL_DestroySurface(target_image);
            }

            SDL_DestroyRenderer(software);
            SDL_DestroySurface(image);
            SDL_DestroySurface(surface);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Helper: Read all pixels of the viewport, and check the size of the surface and that it has one color, given as 0xRRGGBB
 */
static void checkReadPixels(SDL_Renderer *target, int expected_w, int expected_h, Uint32 color, const char *what)
{
    SDL_Surface *pixels = SDL_RenderReadPixels(target, NULL);

    SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result with %s: %s", what, pixels ? "success" : SDL_GetError());
    if (pixels) {
        const int count = countPixels(pixels, 0, 0, pixels->w, pixels->h, color);
        SDLTest_AssertCheck(pixels->w == expected_w && pixels->h == expected_h, "Validate the size of the pixels with %s, expected: %dx%d, got: %dx%d",
                            what, expected_w, expected_h, pixels->w, pixels->h);
        SDLTest_AssertCheck(count == pixels->w * pixels->h, "Validate the number of pixels with the color %.6x with %s, expected: %d, got: %d",
                            (unsigned int)color, what, pixels->w * pixels->h, count);
        SDL_DestroySurface(pixels);
    }
}

/**
 * Tests that SDL_RenderReadPixels() only reads the part of the viewport that is inside of the output
 *
 * \sa SDL_RenderReadPixels
 */
static int SDLCALL render_testReadPixelsOutsideOutput(void *arg)
{
    const SDL_Rect larger = { 0, 0, 64, 300 };
    const SDL_Rect negative = { -10, -20, 50, 50 };
    const SDL_Rect corner = { 60, 40, 50, 50 };
    const SDL_Rect outside = { 64, 0, 16, 16 };
    const SDL_Rect inside = { 8, 4, 16, 12 };
    const SDL_Rect everything = { -100, -100, 1000, 1000 };
    SDL_Surface *surface, *pixels;
    SDL_Renderer *software = createSurfaceRenderer(64, 48, &surface);
    SDL_Texture *texture;

    if (!software) {
        return TEST_ABORTED;
    }

    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))

    checkReadPixels(software, 64, 48, 0xFF0000, "the default viewport");
    CHECK_FUNC(SDL_SetRenderViewport, (software, &inside))
    checkReadPixels(software, 16, 12, 0xFF0000, "a viewport inside of the output");
    CHECK_FUNC(SDL_SetRenderViewport, (software, &larger))
    checkReadPixels(software, 64, 48, 0xFF0000, "a viewport that is larger than the output");
    CHECK_FUNC(SDL_SetRenderViewport, (software, &negative))
    checkReadPixels(software, 40, 30, 0xFF0000, "a viewport with a negative position");
    CHECK_FUNC(SDL_SetRenderViewport, (software, &corner))
    checkReadPixels(software, 4, 8, 0xFF0000, "a viewport at the end of the output");

    /* The area is clipped to the output and to the viewport */
    pixels = SDL_RenderReadPixels(software, &everything);
    SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result: %s", pixels ? "success" : SDL_GetError());
    if (pixels) {
        SDLTest_AssertCheck(pixels->w == 4 && pixels->h == 8, "Validate the size of the pixels, expected: 4x8, got: %dx%d", pixels->w, pixels->h);
        SDL_DestroySurface(pixels);
    }

    CHECK_FUNC(SDL_SetRenderViewport, (software, &outside))
    SDL_ClearError();
    pixels = SDL_RenderReadPixels(software, NULL);
    SDLTest_AssertCheck(pixels == NULL && *SDL_GetError(), "Verify that SDL_RenderReadPixels() fails with a viewport outside of the output");
    SDL_DestroySurface(pixels);
    CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))

    /* This makes the viewport larger than the output on purpose */
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 64, 16, SDL_LOGICAL_PRESENTATION_OVERSCAN))
    checkReadPixels(software, 64, 48, 0xFF0000, "overscan at the sides");
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 16, 64, SDL_LOGICAL_PRESENTATION_OVERSCAN))
    checkReadPixels(software, 64, 48, 0xFF0000, "overscan at the top and bottom");

    /* The viewport is smaller than the output and doesn't start at its corner */
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 64, 16, SDL_LOGICAL_PRESENTATION_LETTERBOX))
    checkReadPixels(software, 64, 16, 0xFF0000, "a letterbox");
    CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED))

    /* The output is the texture, which is larger than the surface in one direction and smaller in the other one */
    texture = SDL_CreateTexture(software, RENDER_COMPARE_FORMAT, SDL_TEXTUREACCESS_TARGET, 80, 20);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    checkReadPixels(software, 80, 20, 0x0000FF, "a render target");
    CHECK_FUNC(SDL_SetRenderViewport, (software, &everything))
    checkReadPixels(software, 80, 20, 0x0000FF, "a viewport that is larger than the render target");

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that SDL_FlushRenderer() fails for renderers that can't be used
 *
 * \sa SDL_FlushRenderer
 */
static int SDLCALL render_testFlushInvalidRenderer(void *arg)
{
    SDL_Window *software_window;
    SDL_Renderer *software = createWindowRenderer(64, 48, &software_window);

    if (!software) {
        return TEST_ABORTED;
    }

    CHECK_FUNC(SDL_FlushRenderer, (software))

    /* The renderer still has to be destroyed, but all other functions return an error */
    SDL_DestroyWindow(software_window);
    SDL_ClearError();
    SDLTest_AssertCheck(!SDL_RenderClear(software) && *SDL_GetError(), "Verify that SDL_RenderClear() fails after the window was destroyed: %s", SDL_GetError());
    SDL_ClearError();
    SDLTest_AssertCheck(!SDL_FlushRenderer(software) && *SDL_GetError(), "Verify that SDL_FlushRenderer() fails after the window was destroyed: %s", SDL_GetError());
    SDL_DestroyRenderer(software);

    SDL_ClearError();
    SDLTest_AssertCheck(!SDL_FlushRenderer(NULL) && *SDL_GetError(), "Verify that SDL_FlushRenderer() fails for NULL: %s", SDL_GetError());

    return TEST_COMPLETED;
}

/**
 * Tests that a new color scale is used for everything that is drawn after it was set
 *
 * \sa SDL_SetRenderColorScale
 */
static int SDLCALL render_testColorScaleChange(void *arg)
{
    static const char *names[] = { "the point", "the line", "the rectangle", "the texture" };
    static const struct
    {
        float scale;
        int expected;
    } rows[] = { { 1.0f, 50 }, { 3.0f, 150 }, { 0.5f, 25 }, { 0.5f, 25 }, { 1.0f, 50 } };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(16, 4 * SDL_arraysize(rows), &surface);
    SDL_Texture *texture;
    int i, j;

    if (!software) {
        return TEST_ABORTED;
    }
    texture = createPixelTexture(software, RENDER_COMPARE_FORMAT, 50, 50, 50, 255);

    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))

    /* Only the scale changes between the draw calls of a column, and everything is drawn at once at the end */
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 50, 50, 50, 255))
    for (j = 0; j < SDL_arraysize(names); ++j) {
        for (i = 0; i < SDL_arraysize(rows); ++i) {
            const SDL_FRect rect = { j * 4.0f, i * 4.0f, 4.0f, 4.0f };

            CHECK_FUNC(SDL_SetRenderColorScale, (software, rows[i].scale))
            if (j == 0) {
                CHECK_FUNC(SDL_RenderPoint, (software, rect.x, rect.y))
            } else if (j == 1) {
                CHECK_FUNC(SDL_RenderLine, (software, rect.x, rect.y, rect.x + 3.0f, rect.y))
            } else if (j == 2) {
                CHECK_FUNC(SDL_RenderFillRect, (software, &rect))
            } else {
                CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &rect))
            }
        }
    }
    CHECK_FUNC(SDL_FlushRenderer, (software))

    for (i = 0; i < SDL_arraysize(rows); ++i) {
        for (j = 0; j < SDL_arraysize(names); ++j) {
            char what[64];
            /* The color modulation of a texture has 8 bits, so a scale above 1 can't make it brighter */
            const int expected = (j == 3 && rows[i].scale > 1.0f) ? 50 : rows[i].expected;
            SDL_snprintf(what, sizeof(what), "%s with color scale %g", names[j], rows[i].scale);
            checkPixel(surface, j * 4, i * 4, expected, expected, expected, 255, 1, what);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper: Create a palette with the same color, given as 0xRRGGBB, in every entry
 */
static SDL_Palette *createSolidPalette(Uint32 color)
{
    const SDL_Color entry = { (Uint8)(color >> 16), (Uint8)(color >> 8), (Uint8)color, 255 };
    SDL_Palette *palette = SDL_CreatePalette(256);
    int i;

    SDLTest_AssertCheck(palette != NULL, "Verify SDL_CreatePalette() result");
    for (i = 0; palette && i < palette->ncolors; ++i) {
        if (!SDL_SetPaletteColors(palette, &entry, i, 1)) {
            SDLTest_AssertCheck(false, "Verify SDL_SetPaletteColors() result: %s", SDL_GetError());
        }
    }
    return palette;
}

/**
 * Helper: Create an 8x8 texture with a palette
 */
static SDL_Texture *createPaletteTexture(SDL_Renderer *target, SDL_Palette *palette)
{
    static const Uint8 pixels[8 * 8];
    SDL_Texture *texture = SDL_CreateTexture(target, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, 8, 8);

    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    if (texture) {
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, pixels, 8))
        CHECK_FUNC(SDL_SetTexturePalette, (texture, palette))
    }
    return texture;
}

/**
 * Tests that SDL_SetTexturePalette() doesn't change what was drawn before
 *
 * \sa SDL_SetTexturePalette
 */
static int SDLCALL render_testSetTexturePaletteAfterDraw(void *arg)
{
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(24, 8, &surface);
    int i;

    if (!software) {
        return TEST_ABORTED;
    }

    /* The old palette is only used by one texture in the first pass, and by two in the second one */
    for (i = 0; i < 2; ++i) {
        const SDL_FRect left = { 0.0f, 0.0f, 8.0f, 8.0f };
        const SDL_FRect middle = { 8.0f, 0.0f, 8.0f, 8.0f };
        const SDL_FRect right = { 16.0f, 0.0f, 8.0f, 8.0f };
        SDL_Palette *red = createSolidPalette(0xFF0000);
        SDL_Palette *green = createSolidPalette(0x00FF00);
        SDL_Texture *texture = createPaletteTexture(software, red);
        SDL_Texture *other = createPaletteTexture(software, (i == 0) ? green : red);

        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &left))
        CHECK_FUNC(SDL_SetTexturePalette, (texture, green))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &middle))
        CHECK_FUNC(SDL_RenderTexture, (software, other, NULL, &right))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        checkBlendedPixel(surface, 4, 4, 255, 0, 0, "the texture that was drawn with the old palette");
        checkBlendedPixel(surface, 12, 4, 0, 255, 0, "the texture that was drawn with the new palette");
        checkBlendedPixel(surface, 20, 4, (i == 0) ? 0 : 255, (i == 0) ? 255 : 0, 0, "the other texture");

        SDL_DestroyTexture(texture);
        SDL_DestroyTexture(other);
        SDL_DestroyPalette(red);
        SDL_DestroyPalette(green);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helpers for render_testSharedPaletteReferences
 */
typedef struct
{
    SDL_Palette *palette;
    SDL_Surface *surface;
    SDL_AtomicInt running;
    SDL_AtomicInt done;
} PaletteReferenceThread;

static int SDLCALL PaletteReferenceThreadFunc(void *userdata)
{
    PaletteReferenceThread *data = (PaletteReferenceThread *)userdata;

    SDL_SetAtomicInt(&data->running, 1);
    while (!SDL_GetAtomicInt(&data->done)) {
        SDL_SetSurfacePalette(data->surface, data->palette);
        SDL_SetSurfacePalette(data->surface, NULL);
    }
    return 0;
}

/**
 * Tests using a palette for a texture while a surface on another thread uses it as well
 *
 * \sa SDL_SetTexturePalette
 */
static int SDLCALL render_testSharedPaletteReferences(void *arg)
{
#if defined(SDL_PLATFORM_EMSCRIPTEN) && !defined(__EMSCRIPTEN_PTHREADS__)
    const bool threaded = false;
#else
    const bool threaded = true;
#endif
    const int many_references = 1000000;
    PaletteReferenceThread data;
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(8, 8, &surface);
    SDL_Texture *texture, *other;
    SDL_Thread *thread;
    int i;

    if (!software) {
        return TEST_ABORTED;
    }

    SDL_zero(data);
    data.palette = createSolidPalette(0xFF0000);
    data.surface = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_INDEX8);
    SDLTest_AssertCheck(data.surface != NULL, "Verify SDL_CreateSurface() result");
    texture = createPaletteTexture(software, data.palette);
    other = createPaletteTexture(software, data.palette);
    SDLTest_AssertCheck(data.palette->refcount == 3, "Validate the references of a palette with two textures, expected: 3, got: %d", data.palette->refcount);

    /* The palette isn't destroyed too early if the count is wrong */
    data.palette->refcount += many_references;

    if (threaded) {
        thread = SDL_CreateThread(PaletteReferenceThreadFunc, "PaletteReference", &data);
        SDLTest_AssertCheck(thread != NULL, "Verify SDL_CreateThread() result");
        if (thread) {
            while (!SDL_GetAtomicInt(&data.running)) {
                SDL_Delay(0);
            }
            for (i = 0; i < 200000; ++i) {
                SDL_SetTexturePalette(texture, NULL);
                SDL_SetTexturePalette(texture, data.palette);
            }
            SDL_SetAtomicInt(&data.done, 1);
            SDL_WaitThread(thread, NULL);
        }
    } else {
        // Exercise the same reference transitions in a single-threaded browser.
        for (i = 0; i < 200000; ++i) {
            SDL_SetSurfacePalette(data.surface, data.palette);
            SDL_SetTexturePalette(texture, NULL);
            SDL_SetTexturePalette(texture, data.palette);
            SDL_SetSurfacePalette(data.surface, NULL);
        }
    }

    SDLTest_AssertCheck(data.palette->refcount == many_references + 3, "Validate the references of the palette after sharing it, expected: %d, got: %d",
                        many_references + 3, data.palette->refcount);
    data.palette->refcount = 3;

    SDL_DestroyTexture(texture);
    SDL_DestroyTexture(other);
    SDLTest_AssertCheck(data.palette->refcount == 1, "Validate the references of the palette without textures, expected: 1, got: %d", data.palette->refcount);
    SDL_DestroyPalette(data.palette);
    SDL_DestroySurface(data.surface);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that the software renderer uses the whole window after it was resized
 *
 * \sa SDL_GetRenderViewport
 */
static int SDLCALL render_testSoftwareViewportAfterResize(void *arg)
{
    const SDL_Point sizes[] = { { 64, 48 }, { 200, 160 }, { 150, 120 }, { 180, 100 } };
    SDL_Window *software_window;
    SDL_Renderer *software = createWindowRenderer(64, 48, &software_window);
    int i;

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_Rect viewport = { 0, 0, 0, 0 };
        int w = 0, h = 0, current_w = 0, current_h = 0;

        /* The renderer has just drawn to the window surface when the window is resized */
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        CHECK_FUNC(SDL_SetWindowSize, (software_window, sizes[i].x, sizes[i].y))
        CHECK_FUNC(SDL_SyncWindow, (software_window))
        SDL_PumpEvents();
        CHECK_FUNC(SDL_GetWindowSizeInPixels, (software_window, &w, &h))

        CHECK_FUNC(SDL_GetCurrentRenderOutputSize, (software, &current_w, &current_h))
        SDLTest_AssertCheck(current_w == w && current_h == h, "Validate the current output size, expected: %dx%d, got: %dx%d", w, h, current_w, current_h);
        CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
        SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == w && viewport.h == h, "Validate the viewport, expected: 0,0 %dx%d, got: %d,%d %dx%d",
                            w, h, viewport.x, viewport.y, viewport.w, viewport.h);

        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
        checkReadPixels(software, w, h, 0xFF0000, "a window that was resized");
    }

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(software_window);

    return TEST_COMPLETED;
}

/**
 * Tests the viewport of a renderer with a logical size that has nothing to draw to
 *
 * \sa SDL_GetRenderViewport
 * \sa SDL_SetSoftwareRendererSurface
 */
static int SDLCALL render_testViewportWithoutOutput(void *arg)
{
    const SDL_RendererLogicalPresentation modes[] = { SDL_LOGICAL_PRESENTATION_DISABLED, SDL_LOGICAL_PRESENTATION_STRETCH, SDL_LOGICAL_PRESENTATION_LETTERBOX, SDL_LOGICAL_PRESENTATION_OVERSCAN };
    SDL_Surface *surface = SDL_CreateSurface(64, 48, RENDER_COMPARE_FORMAT);
    int i;

    SDLTest_AssertCheck(surface != NULL, "Verify SDL_CreateSurface() result");
    if (!surface) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        const int logical_w = (modes[i] == SDL_LOGICAL_PRESENTATION_DISABLED) ? 64 : 16;
        const int logical_h = (modes[i] == SDL_LOGICAL_PRESENTATION_DISABLED) ? 48 : 12;
        SDL_Renderer *software = SDL_CreateSoftwareRenderer(NULL);
        int j;

        SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer(NULL) result: %s", software ? "success" : SDL_GetError());
        if (!software) {
            break;
        }

        /* There is no surface before and after the second pass */
        for (j = 0; j < 3; ++j) {
            const int expected_w = (j == 1) ? logical_w : 0;
            const int expected_h = (j == 1) ? logical_h : 0;
            SDL_Rect viewport = { -1, -1, -1, -1 };
            SDL_FRect viewport_float = { -1.0f, -1.0f, -1.0f, -1.0f };

            if (j > 0) {
                CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, (j == 1) ? surface : NULL))
            }
            CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 16, 12, modes[i]))
            CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
            SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == expected_w && viewport.h == expected_h,
                                "Validate the viewport with mode %d in pass %d, expected: 0,0 %dx%d, got: %d,%d %dx%d", (int)modes[i], j,
                                expected_w, expected_h, viewport.x, viewport.y, viewport.w, viewport.h);
            CHECK_FUNC(SDL_GetRenderViewportFloat, (software, &viewport_float))
            SDLTest_AssertCheck(viewport_float.w == expected_w && viewport_float.h == expected_h,
                                "Validate the size of the viewport as floats, expected: %dx%d, got: %gx%g", expected_w, expected_h, viewport_float.w, viewport_float.h);

            /* Nothing is drawn without a surface, but it's not a problem */
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
            CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
            if (j == 1) {
                checkReadPixels(software, 64, 48, 0xFF0000, "the surface");
            } else {
                SDL_FlushRenderer(software);
            }
        }
        SDL_DestroyRenderer(software);
    }
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that the viewport and clip rectangle of a render target stay the same if the window is resized
 *
 * \sa SDL_SetRenderTarget
 */
static int SDLCALL render_testTargetViewportAfterResize(void *arg)
{
    const SDL_Rect sizes[] = { { 0, 0, 64, 48 }, { 0, 0, 40, 30 }, { 0, 0, 200, 160 } };
    const SDL_Rect window_clip = { 2, 3, 20, 10 };
    const SDL_Rect target_viewport = { 5, 6, 90, 80 };
    const SDL_Rect target_clip = { 1, 2, 70, 60 };
    SDL_Window *software_window;
    SDL_Renderer *software = createWindowRenderer(64, 48, &software_window);
    SDL_Texture *texture;
    int i, count;

    if (!software) {
        return TEST_ABORTED;
    }
    texture = SDL_CreateTexture(software, RENDER_COMPARE_FORMAT, SDL_TEXTUREACCESS_TARGET, 100, 100);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");

    /* The window isn't resized in the first pass */
    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_Surface *pixels;

        CHECK_FUNC(SDL_SetRenderClipRect, (software, &window_clip))
        CHECK_FUNC(SDL_SetRenderTarget, (software, texture))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetWindowSize, (software_window, sizes[i].w, sizes[i].h))
        CHECK_FUNC(SDL_SyncWindow, (software_window))
        SDL_PumpEvents();
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
        checkReadPixels(software, 100, 100, 0xFF0000, "a render target after the window was resized");

        /* The same with a viewport and a clip rectangle */
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderViewport, (software, &target_viewport))
        CHECK_FUNC(SDL_SetRenderClipRect, (software, &target_clip))
        CHECK_FUNC(SDL_SetWindowSize, (software_window, sizes[i].w + 10, sizes[i].h + 10))
        CHECK_FUNC(SDL_SyncWindow, (software_window))
        SDL_PumpEvents();
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
        CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))
        CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
        pixels = SDL_RenderReadPixels(software, NULL);
        SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result: %s", pixels ? "success" : SDL_GetError());
        if (pixels) {
            count = countPixels(pixels, 6, 8, 70, 60, 0xFF0000);
            SDLTest_AssertCheck(count == 70 * 60, "Validate the number of red pixels in the clip rectangle, expected: %d, got: %d", 70 * 60, count);
            count = countPixels(pixels, 0, 0, 100, 100, 0xFF0000);
            SDLTest_AssertCheck(count == 70 * 60, "Validate the number of red pixels in the target, expected: %d, got: %d", 70 * 60, count);
            SDL_DestroySurface(pixels);
        }

        /* The window still has its own clip rectangle and the whole window as the viewport */
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
        pixels = SDL_RenderReadPixels(software, NULL);
        SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result: %s", pixels ? "success" : SDL_GetError());
        if (pixels) {
            int w = 0, h = 0;
            CHECK_FUNC(SDL_GetWindowSizeInPixels, (software_window, &w, &h))
            SDLTest_AssertCheck(pixels->w == w && pixels->h == h, "Validate the size of the window, expected: %dx%d, got: %dx%d", w, h, pixels->w, pixels->h);
            count = countPixels(pixels, 0, 0, pixels->w, pixels->h, 0x00FF00);
            SDLTest_AssertCheck(count == 20 * 10, "Validate the number of green pixels in the window, expected: %d, got: %d", 20 * 10, count);
            count = countPixels(pixels, 2, 3, 20, 10, 0x00FF00);
            SDLTest_AssertCheck(count == 20 * 10, "Validate the number of green pixels in the clip rectangle, expected: %d, got: %d", 20 * 10, count);
            SDL_DestroySurface(pixels);
        }
        CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
    }

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(software_window);

    return TEST_COMPLETED;
}

/**
 * Helper: Check the presentation rectangle and viewport of a renderer with a logical size, and what is drawn to its output
 */
static void checkLogicalOutput(SDL_Renderer *target, int logical_w, int logical_h, const SDL_FRect *expected, const char *what)
{
    const SDL_FRect quarter = { 0.0f, 0.0f, logical_w / 2.0f, logical_h / 2.0f };
    const int expected_count = (int)(expected->w / 2.0f) * (int)(expected->h / 2.0f);
    SDL_FRect presentation = { 0.0f, 0.0f, 0.0f, 0.0f };
    SDL_Rect viewport = { 0, 0, 0, 0 };
    SDL_Surface *pixels;

    CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (target, &presentation))
    SDLTest_AssertCheck(presentation.x == expected->x && presentation.y == expected->y && presentation.w == expected->w && presentation.h == expected->h,
                        "Validate the presentation rectangle of %s, expected: %g,%g %gx%g, got: %g,%g %gx%g", what,
                        expected->x, expected->y, expected->w, expected->h, presentation.x, presentation.y, presentation.w, presentation.h);
    CHECK_FUNC(SDL_GetRenderViewport, (target, &viewport))
    SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == logical_w && viewport.h == logical_h,
                        "Validate the viewport of %s, expected: 0,0 %dx%d, got: %d,%d %dx%d", what,
                        logical_w, logical_h, viewport.x, viewport.y, viewport.w, viewport.h);

    CHECK_FUNC(SDL_SetRenderDrawColor, (target, 0, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (target))
    CHECK_FUNC(SDL_SetRenderDrawColor, (target, 255, 0, 0, 255))
    CHECK_FUNC(SDL_RenderFillRect, (target, &quarter))
    pixels = SDL_RenderReadPixels(target, NULL);
    SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result: %s", pixels ? "success" : SDL_GetError());
    if (pixels) {
        const int count = countPixels(pixels, 0, 0, pixels->w, pixels->h, 0xFF0000);
        SDLTest_AssertCheck(count == expected_count, "Validate the number of red pixels in %s, expected: %d, got: %d", what, expected_count, count);
        SDL_DestroySurface(pixels);
    }
}

/**
 * Tests that the logical presentation is updated if the software renderer gets another surface or window
 *
 * \sa SDL_SetSoftwareRendererSurface
 * \sa SDL_SetSoftwareRendererWindow
 */
static int SDLCALL render_testSoftwareSetOutputLogicalSize(void *arg)
{
    const SDL_FRect first_rect = { 0.0f, 0.0f, 64.0f, 48.0f };
    const SDL_FRect second_rect = { 4.0f, 0.0f, 32.0f, 24.0f };
    SDL_FRect window_rect = { 0.0f, 0.0f, 0.0f, 0.0f };
    SDL_Rect viewport = { -1, -1, -1, -1 };
    SDL_Surface *first, *second;
    SDL_Window *other_window;
    SDL_Renderer *software = createSurfaceRenderer(64, 48, &first);
    SDL_Texture *texture;
    int i, w = 0, h = 0;

    if (!software) {
        return TEST_ABORTED;
    }
    second = SDL_CreateSurface(40, 24, RENDER_COMPARE_FORMAT);
    SDLTest_AssertCheck(second != NULL, "Verify SDL_CreateSurface() result");
    other_window = SDL_CreateWindow("software renderer", 80, 60, SDL_WINDOW_HIDDEN);
    SDLTest_AssertCheck(other_window != NULL, "Verify SDL_CreateWindow() result");
    CHECK_FUNC(SDL_GetWindowSizeInPixels, (other_window, &w, &h))
    window_rect.w = (float)w;
    window_rect.h = (float)h;
    texture = SDL_CreateTexture(software, RENDER_COMPARE_FORMAT, SDL_TEXTUREACCESS_TARGET, 50, 50);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");

    /* The output is changed while a texture is the render target in the second pass */
    for (i = 0; i < 2; ++i) {
        SDL_Texture *target = (i == 1) ? texture : NULL;

        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 16, 12, SDL_LOGICAL_PRESENTATION_LETTERBOX))
        checkLogicalOutput(software, 16, 12, &first_rect, "the first surface");

        CHECK_FUNC(SDL_SetRenderTarget, (software, target))
        CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, second))
        if (target) {
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
            CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
            checkReadPixels(software, 50, 50, 0x0000FF, "a render target");
        }
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
        checkLogicalOutput(software, 16, 12, &second_rect, "the second surface");

        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 16, 12, SDL_LOGICAL_PRESENTATION_STRETCH))
        CHECK_FUNC(SDL_SetRenderTarget, (software, target))
        CHECK_FUNC(SDL_SetSoftwareRendererWindow, (software, other_window))
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
        checkLogicalOutput(software, 16, 12, &window_rect, "the window");

        CHECK_FUNC(SDL_SetRenderTarget, (software, target))
        CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, first))
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))
        checkLogicalOutput(software, 16, 12, &first_rect, "the first surface");
    }

    /* There is nothing to draw to without a surface */
    CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, NULL))
    CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
    SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == 0 && viewport.h == 0,
                        "Validate the viewport without a surface, expected: 0,0 0x0, got: %d,%d %dx%d", viewport.x, viewport.y, viewport.w, viewport.h);

    SDL_DestroyRenderer(software);
    SDL_DestroyWindow(other_window);
    SDL_DestroySurface(first);
    SDL_DestroySurface(second);

    return TEST_COMPLETED;
}

/**
 * Tests that the viewport is reset if the software renderer gets another surface, also while a texture is the render target
 *
 * \sa SDL_SetSoftwareRendererSurface
 */
static int SDLCALL render_testSoftwareSetOutputViewport(void *arg)
{
    const SDL_Rect custom = { 10, 20, 30, 15 };
    SDL_Surface *surfaces[2];
    SDL_Renderer *software = createSurfaceRenderer(64, 48, &surfaces[0]);
    SDL_Texture *texture;
    int i;

    if (!software) {
        return TEST_ABORTED;
    }
    surfaces[1] = SDL_CreateSurface(80, 40, RENDER_COMPARE_FORMAT);
    SDLTest_AssertCheck(surfaces[1] != NULL, "Verify SDL_CreateSurface() result");
    texture = SDL_CreateTexture(software, RENDER_COMPARE_FORMAT, SDL_TEXTUREACCESS_TARGET, 50, 50);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");

    /* The texture is the render target in the second pass */
    for (i = 0; i < 2; ++i) {
        SDL_Surface *surface = surfaces[1 - i];
        SDL_Rect viewport = { 0, 0, 0, 0 };

        CHECK_FUNC(SDL_SetRenderViewport, (software, &custom))
        CHECK_FUNC(SDL_SetRenderTarget, (software, (i == 1) ? texture : NULL))
        CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, surface))
        CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))

        SDLTest_AssertCheck(!SDL_RenderViewportSet(software), "Verify that no viewport is set in pass %d", i);
        CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
        SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == surface->w && viewport.h == surface->h,
                            "Validate the viewport in pass %d, expected: 0,0 %dx%d, got: %d,%d %dx%d", i,
                            surface->w, surface->h, viewport.x, viewport.y, viewport.w, viewport.h);
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
        CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
        checkReadPixels(software, surface->w, surface->h, 0xFF0000, "the new surface");
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surfaces[0]);
    SDL_DestroySurface(surfaces[1]);

    return TEST_COMPLETED;
}

/**
 * Tests that textures can be created with a software renderer that doesn't have a surface or window yet
 *
 * \sa SDL_CreateSoftwareRenderer
 */
static int SDLCALL render_testSoftwareWithoutOutput(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_UNKNOWN, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_IYUV };
    const SDL_FRect left = { 0.0f, 0.0f, 8.0f, 8.0f };
    const SDL_FRect right = { 8.0f, 0.0f, 8.0f, 8.0f };
    SDL_Renderer *software = SDL_CreateSoftwareRenderer(NULL);
    SDL_Surface *surface = SDL_CreateSurface(16, 8, RENDER_COMPARE_FORMAT);
    SDL_Surface *image = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_RGB24);
    SDL_Texture *texture, *target;
    const SDL_PixelFormat *supported;
    int i;

    SDLTest_AssertCheck(software != NULL, "Verify SDL_CreateSoftwareRenderer(NULL) result: %s", software ? "success" : SDL_GetError());
    SDLTest_AssertCheck(surface != NULL && image != NULL, "Verify SDL_CreateSurface() result");
    if (!software || !surface || !image) {
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        SDL_DestroySurface(image);
        return TEST_ABORTED;
    }

    supported = (const SDL_PixelFormat *)SDL_GetPointerProperty(SDL_GetRendererProperties(software), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, NULL);
    SDLTest_AssertCheck(supported && supported[0] != SDL_PIXELFORMAT_UNKNOWN, "Verify that the renderer has texture formats");

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        texture = SDL_CreateTexture(software, formats[i], SDL_TEXTUREACCESS_STREAMING, 8, 8);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture(%s) result: %s", SDL_GetPixelFormatName(formats[i]), texture ? "success" : SDL_GetError());
        SDL_DestroyTexture(texture);
    }

    /* Textures can be drawn to, and all of them can be used once there is a surface */
    CHECK_FUNC(SDL_FillSurfaceRect, (image, NULL, SDL_MapSurfaceRGB(image, 255, 0, 0)))
    texture = SDL_CreateTextureFromSurface(software, image);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTextureFromSurface() result: %s", texture ? "success" : SDL_GetError());
    target = SDL_CreateTexture(software, RENDER_COMPARE_FORMAT, SDL_TEXTUREACCESS_TARGET, 8, 8);
    SDLTest_AssertCheck(target != NULL, "Verify SDL_CreateTexture() result: %s", target ? "success" : SDL_GetError());
    CHECK_FUNC(SDL_SetRenderTarget, (software, target))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 255, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    checkReadPixels(software, 8, 8, 0x00FF00, "a render target");
    CHECK_FUNC(SDL_SetRenderTarget, (software, NULL))

    CHECK_FUNC(SDL_SetSoftwareRendererSurface, (software, surface))
    CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &left))
    CHECK_FUNC(SDL_RenderTexture, (software, target, NULL, &right))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    checkBlendedPixel(surface, 4, 4, 255, 0, 0, "the texture from a surface");
    checkBlendedPixel(surface, 12, 4, 0, 255, 0, "the texture that was a render target");

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);
    SDL_DestroySurface(image);

    return TEST_COMPLETED;
}

/**
 * Tests that clip rectangles and viewports can be a lot larger than the output
 *
 * \sa SDL_SetRenderClipRect
 * \sa SDL_SetRenderViewport
 */
static int SDLCALL render_testHugeClipRect(void *arg)
{
    const int half = 1 << 30;
    const SDL_Rect small = { 1, 1, 2, 2 };
    const SDL_Rect viewport = { 4, 2, 100, 100 };
    const SDL_FRect fill = { 0.0f, 0.0f, 1000.0f, 1000.0f };
    /* The size and position of a rectangle, and the first pixel that it covers. It covers everything after that pixel */
    const struct
    {
        SDL_Rect rect;
        int first_x, first_y;
    } rects[] = {
        { { 0, 0, 32, 24 }, 0, 0 },
        { { 0, 0, 1000000000, 1000000000 }, 0, 0 },
        { { 0, 0, 1 << 30, 1 << 30 }, 0, 0 },
        { { 0, 0, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 0, 0 },
        { { 3, 5, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 3, 5 },
        { { -100, -200, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 0, 0 },
        { { -half, -half, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 0, 0 },
        { { -half, -half, half, half }, 32, 24 },
        { { SDL_MIN_SINT32, SDL_MIN_SINT32, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 32, 24 },
        { { SDL_MAX_SINT32, SDL_MAX_SINT32, SDL_MAX_SINT32, SDL_MAX_SINT32 }, 32, 24 }
    };
    const char *names[] = { "clip rectangle", "clip rectangle with a viewport", "clip rectangle with a scale", "viewport" };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(32, 24, &surface);
    int i, j;

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(rects); ++i) {
        const SDL_Rect *rect = &rects[i].rect;

        for (j = 0; j < SDL_arraysize(names); ++j) {
            SDL_Rect actual = { 0, 0, 0, 0 };
            int first_x = rects[i].first_x, first_y = rects[i].first_y;
            int expected, count, count_inside = 0;

            if (j == 3 && rect->x < -1000) {
                continue; /* The rectangle that is drawn would be outside of the output */
            }

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))

            /* The renderer has to replace this one */
            CHECK_FUNC(SDL_SetRenderClipRect, (software, &small))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
            CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
            CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
            if (j == 3) {
                CHECK_FUNC(SDL_SetRenderViewport, (software, rect))
                CHECK_FUNC(SDL_GetRenderViewport, (software, &actual))
            } else {
                if (j == 1) {
                    CHECK_FUNC(SDL_SetRenderViewport, (software, &viewport))
                    first_x += viewport.x;
                    first_y += viewport.y;
                } else if (j == 2) {
                    CHECK_FUNC(SDL_SetRenderScale, (software, 2.0f, 2.0f))
                    first_x *= 2;
                    first_y *= 2;
                }
                CHECK_FUNC(SDL_SetRenderClipRect, (software, rect))
                CHECK_FUNC(SDL_GetRenderClipRect, (software, &actual))
            }
            SDLTest_AssertCheck(SDL_RectsEqual(rect, &actual), "Validate the %s, expected: %d,%d %dx%d, got: %d,%d %dx%d", names[j],
                                rect->x, rect->y, rect->w, rect->h, actual.x, actual.y, actual.w, actual.h);
            CHECK_FUNC(SDL_RenderFillRect, (software, &fill))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            CHECK_FUNC(SDL_SetRenderClipRect, (software, NULL))
            CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))
            CHECK_FUNC(SDL_SetRenderScale, (software, 1.0f, 1.0f))

            expected = SDL_max(surface->w - first_x, 0) * SDL_max(surface->h - first_y, 0);
            count = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
            if (expected > 0) {
                count_inside = countPixels(surface, first_x, first_y, surface->w - first_x, surface->h - first_y, 0xFF0000);
            }
            SDLTest_AssertCheck(count == expected && count_inside == expected, "Validate the number of red pixels with the %s %d,%d %dx%d, expected: %d, got: %d, at the right position: %d",
                                names[j], rect->x, rect->y, rect->w, rect->h, expected, count, count_inside);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests filling rectangles that are a lot larger than the output with the software renderer
 *
 * \sa SDL_RenderFillRect
 */
static int SDLCALL render_testSoftwareHugeRects(void *arg)
{
    const float half = 1073741824.0f;
    /* A rectangle, and the area that it covers near the output */
    const struct
    {
        SDL_FRect rect;
        SDL_Rect area;
    } rects[] = {
        { { 3.0f, 5.0f, 10.0f, 8.0f }, { 3, 5, 10, 8 } },
        { { 13.0f, 13.0f, -10.0f, -8.0f }, { 3, 5, 10, 8 } },
        { { 0.0f, 0.0f, 1000.0f, 1000.0f }, { 0, 0, 1000, 1000 } },
        { { 0.0f, 0.0f, half, half }, { 0, 0, 1000, 1000 } },
        { { 0.0f, 0.0f, 3e9f, 3e9f }, { 0, 0, 1000, 1000 } },
        { { 3.0f, 5.0f, 1e10f, 1e10f }, { 3, 5, 1000, 1000 } },
        { { -half, -half, 2.0f * half, 2.0f * half }, { -100, -100, 1000, 1000 } },
        { { -1e10f, -1e10f, 2e10f, 2e10f }, { -100, -100, 1000, 1000 } },
        { { 20.0f, 10.0f, -1e10f, -1e10f }, { -80, -90, 100, 100 } },
        { { 1e10f, 0.0f, 1e10f, 24.0f }, { 0, 0, 0, 0 } },
        { { -2e10f, 0.0f, 1e10f, 24.0f }, { 0, 0, 0, 0 } }
    };
    const SDL_Rect viewports[] = { { 0, 0, 32, 24 }, { 4, 2, 20, 30 }, { -4, -2, 30, 30 } };
    const SDL_Rect huge_viewports[] = { { 0, 0, 1 << 30, 1 << 30 }, { -(1 << 30), -(1 << 30), SDL_MAX_SINT32, SDL_MAX_SINT32 } };
    const SDL_BlendMode modes[] = { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(32, 24, &surface);
    int i, j, k, count;

    if (!software) {
        return TEST_ABORTED;
    }

    for (k = 0; k < SDL_arraysize(modes); ++k) {
        CHECK_FUNC(SDL_SetRenderDrawBlendMode, (software, modes[k]))
        for (j = 0; j < SDL_arraysize(viewports); ++j) {
            const SDL_Rect *viewport = &viewports[j];
            const SDL_Rect output = { 0, 0, surface->w, surface->h };

            for (i = 0; i < SDL_arraysize(rects); ++i) {
                const SDL_FRect *rect = &rects[i].rect;
                SDL_Rect visible = rects[i].area;
                int expected = 0, count_inside = 0;

                visible.x += viewport->x;
                visible.y += viewport->y;
                if (SDL_GetRectIntersection(&visible, viewport, &visible) && SDL_GetRectIntersection(&visible, &output, &visible)) {
                    expected = visible.w * visible.h;
                }

                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_SetRenderViewport, (software, viewport))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
                CHECK_FUNC(SDL_RenderFillRect, (software, rect))
                CHECK_FUNC(SDL_FlushRenderer, (software))
                CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))

                count = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
                if (expected > 0) {
                    count_inside = countPixels(surface, visible.x, visible.y, visible.w, visible.h, 0xFF0000);
                }
                SDLTest_AssertCheck(count == expected && count_inside == expected,
                                    "Validate the number of red pixels of %g,%g %gx%g with the viewport %d and blend mode %d, expected: %d, got: %d, at the right position: %d",
                                    rect->x, rect->y, rect->w, rect->h, j, k, expected, count, count_inside);
            }
        }

        /* This fills the whole viewport */
        for (j = 0; j < SDL_arraysize(huge_viewports); ++j) {
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetRenderViewport, (software, &huge_viewports[j]))
            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
            CHECK_FUNC(SDL_RenderFillRect, (software, NULL))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            CHECK_FUNC(SDL_SetRenderViewport, (software, NULL))
            count = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
            SDLTest_AssertCheck(count == surface->w * surface->h, "Validate the number of red pixels with the large viewport %d and blend mode %d, expected: %d, got: %d",
                                j, k, surface->w * surface->h, count);
        }
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests functions that clip a rectangle to the output or a texture with rectangles that are a lot larger
 *
 * \sa SDL_RenderReadPixels
 * \sa SDL_UpdateTexture
 * \sa SDL_LockTextureToSurface
 * \sa SDL_GetRenderSafeArea
 */
static int SDLCALL render_testHugeClippedRects(void *arg)
{
    const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12 };
    const SDL_Rect rects[] = { { 0, 0, 8, 8 }, { 0, 0, 1000, 1000 }, { 0, 0, 1 << 30, 1 << 30 }, { 0, 0, SDL_MAX_SINT32, SDL_MAX_SINT32 } };
    const SDL_Rect corner = { 5, 3, SDL_MAX_SINT32, SDL_MAX_SINT32 };
    const SDL_Rect centered = { -(1 << 30), -(1 << 30), SDL_MAX_SINT32, SDL_MAX_SINT32 };
    const SDL_Rect outside = { 1 << 30, 0, 1 << 30, 1 << 30 };
    const SDL_Point pixel = { 5, 3 };
    const SDL_FRect texture_rect = { 0.0f, 0.0f, 8.0f, 8.0f };
    Uint32 black[8 * 8], green[8 * 8];
    SDL_Surface *surface, *pixels;
    SDL_Renderer *software = createSurfaceRenderer(YUV_PICTURE_SIZE, YUV_PICTURE_SIZE, &surface);
    SDL_Renderer *window_renderer;
    SDL_Window *other_window;
    SDL_Texture *texture;
    int i, j, k;

    if (!software) {
        return TEST_ABORTED;
    }

    /* Read all pixels, and the ones that start at the only blue one */
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 255, 255))
    CHECK_FUNC(SDL_RenderPoint, (software, (float)pixel.x, (float)pixel.y))
    for (i = 0; i < 3; ++i) {
        const SDL_Rect *rect = (i == 0) ? &rects[3] : (i == 1) ? &centered : &corner;
        const int x = (i == 2) ? 0 : pixel.x;
        const int y = (i == 2) ? 0 : pixel.y;
        const int w = surface->w - ((i == 2) ? pixel.x : 0);
        const int h = surface->h - ((i == 2) ? pixel.y : 0);

        pixels = SDL_RenderReadPixels(software, rect);
        SDLTest_AssertCheck(pixels != NULL, "Verify SDL_RenderReadPixels() result with %d,%d %dx%d: %s", rect->x, rect->y, rect->w, rect->h, pixels ? "success" : SDL_GetError());
        if (pixels) {
            SDLTest_AssertCheck(pixels->w == w && pixels->h == h, "Validate the size of the pixels, expected: %dx%d, got: %dx%d", w, h, pixels->w, pixels->h);
            SDLTest_AssertCheck(countPixels(pixels, x, y, 1, 1, 0x0000FF) == 1, "Verify that the pixel at %d,%d is blue", x, y);
            SDL_DestroySurface(pixels);
        }
    }
    SDL_ClearError();
    pixels = SDL_RenderReadPixels(software, &outside);
    SDLTest_AssertCheck(pixels == NULL && *SDL_GetError(), "Verify that SDL_RenderReadPixels() fails with a rectangle outside of the output");
    SDL_DestroySurface(pixels);

    /* Update all pixels of a texture */
    for (i = 0; i < SDL_arraysize(green); ++i) {
        black[i] = 0xFF000000;
        green[i] = 0xFF00FF00;
    }
    for (i = 0; i < SDL_arraysize(rects); ++i) {
        int count;

        texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 8, 8);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, black, 8 * sizeof(black[0])))
        CHECK_FUNC(SDL_UpdateTexture, (texture, &rects[i], green, 8 * sizeof(green[0])))
        CHECK_FUNC(SDL_RenderClear, (software))
        CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &texture_rect))
        CHECK_FUNC(SDL_FlushRenderer, (software))
        count = countPixels(surface, 0, 0, 8, 8, 0x00FF00);
        SDLTest_AssertCheck(count == 64, "Validate the number of pixels of a texture updated with the size %dx%d, expected: 64, got: %d", rects[i].w, rects[i].h, count);
        SDL_DestroyTexture(texture);
    }
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(rects); ++j) {
            for (k = 0; k < 2; ++k) {
                YUVPicture picture, update;

                initYUVPicture(&picture, formats[i], 8, 8, 0);
                initYUVPicture(&update, formats[i], 8, 8, 20);
                texture = createYUVTexture(software, SDL_TEXTUREACCESS_STATIC, &picture);
                if (texture) {
                    int count;
                    CHECK_FUNC(updateYUVTexture, (texture, &rects[j], &update, 0, k == 1))
                    count = compareYUVTexture(software, surface, texture, &update);
                    SDLTest_AssertCheck(count == 0, "Validate the pixels of a %s texture updated with the size %dx%d and %s, expected: 0 wrong ones, got: %d",
                                        SDL_GetPixelFormatName(formats[i]), rects[j].w, rects[j].h, (k == 1) ? "separate planes" : "SDL_UpdateTexture()", count);
                    SDL_DestroyTexture(texture);
                }
            }
        }
    }

    /* Lock all pixels of a texture, the ones that start at a pixel, and none */
    texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 8, 8);
    SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
    CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, green, 8 * sizeof(green[0])))
    CHECK_FUNC(SDL_LockTextureToSurface, (texture, &rects[3], &pixels))
    if (pixels) {
        SDLTest_AssertCheck(pixels->w == 8 && pixels->h == 8, "Validate the size of the locked surface, expected: 8x8, got: %dx%d", pixels->w, pixels->h);
        CHECK_FUNC(SDL_FillSurfaceRect, (pixels, NULL, 0xFF00FF00))
        SDL_UnlockTexture(texture);
    }
    CHECK_FUNC(SDL_LockTextureToSurface, (texture, &corner, &pixels))
    if (pixels) {
        SDLTest_AssertCheck(pixels->w == 3 && pixels->h == 5, "Validate the size of the locked surface, expected: 3x5, got: %dx%d", pixels->w, pixels->h);
        CHECK_FUNC(SDL_FillSurfaceRect, (pixels, NULL, 0xFFFF0000))
        SDL_UnlockTexture(texture);
    }
    SDLTest_AssertCheck(!SDL_LockTextureToSurface(texture, &outside, &pixels), "Verify that SDL_LockTextureToSurface() fails with a rectangle outside of the texture");
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &texture_rect))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    i = countPixels(surface, 0, 0, 8, 8, 0x00FF00);
    j = countPixels(surface, corner.x, corner.y, 3, 5, 0xFF0000);
    SDLTest_AssertCheck(i == 49 && j == 15, "Validate the number of pixels outside and inside of the locked area, expected: 49 and 15, got: %d and %d", i, j);
    SDL_DestroyTexture(texture);

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    /* The safe area is inside of the window and the viewport */
    window_renderer = createWindowRenderer(64, 48, &other_window);
    if (window_renderer) {
        SDL_Rect expected = { 0, 0, 0, 0 };

        CHECK_FUNC(SDL_GetRenderSafeArea, (window_renderer, &expected))
        SDLTest_AssertCheck(expected.w > 0 && expected.h > 0, "Verify that there is a safe area, got: %dx%d", expected.w, expected.h);
        for (i = 1; i < SDL_arraysize(rects); ++i) {
            SDL_Rect safe = { 0, 0, 0, 0 };
            CHECK_FUNC(SDL_SetRenderViewport, (window_renderer, &rects[i]))
            CHECK_FUNC(SDL_GetRenderSafeArea, (window_renderer, &safe))
            SDLTest_AssertCheck(SDL_RectsEqual(&safe, &expected), "Validate the safe area with a viewport of %dx%d, expected: %d,%d %dx%d, got: %d,%d %dx%d", rects[i].w, rects[i].h,
                                expected.x, expected.y, expected.w, expected.h, safe.x, safe.y, safe.w, safe.h);
        }
        SDL_DestroyRenderer(window_renderer);
        SDL_DestroyWindow(other_window);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the safe area is the part of the viewport that is inside of the safe area of the window
 *
 * \sa SDL_GetRenderSafeArea
 */
static int SDLCALL render_testSafeAreaViewport(void *arg)
{
    const float scales[] = { 1.0f, 2.0f };
    SDL_Window *other_window;
    SDL_Renderer *window_renderer = createWindowRenderer(64, 48, &other_window);
    int i, j;

    if (!window_renderer) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(scales); ++i) {
        SDL_Rect whole = { 0, 0, 0, 0 };

        CHECK_FUNC(SDL_SetRenderScale, (window_renderer, scales[i], scales[i]))
        CHECK_FUNC(SDL_SetRenderViewport, (window_renderer, NULL))
        CHECK_FUNC(SDL_GetRenderSafeArea, (window_renderer, &whole))
        SDLTest_AssertCheck(whole.w >= 16 && whole.h >= 12, "Verify the size of the safe area without a viewport, got: %dx%d", whole.w, whole.h);

        /* The top left corner, the bottom right corner, the center, a part of the output, and more than the output */
        for (j = 0; j < 5; ++j) {
            const SDL_Rect viewports[] = {
                { whole.x, whole.y, 8, 6 },
                { whole.x + whole.w - 8, whole.y + whole.h - 6, 8, 6 },
                { whole.x + whole.w / 4, whole.y + whole.h / 4, whole.w / 2, whole.h / 2 },
                { whole.x + 10, whole.y + 7, whole.w, whole.h },
                { whole.x - 10, whole.y - 7, whole.w + 100, whole.h + 100 }
            };
            const SDL_Rect *viewport = &viewports[j];
            SDL_Rect expected = { 0, 0, 0, 0 };
            SDL_Rect safe = { 0, 0, 0, 0 };

            SDL_GetRectIntersection(viewport, &whole, &expected);
            CHECK_FUNC(SDL_SetRenderViewport, (window_renderer, viewport))
            CHECK_FUNC(SDL_GetRenderSafeArea, (window_renderer, &safe))
            SDLTest_AssertCheck(SDL_RectsEqual(&safe, &expected), "Validate the safe area with the viewport %d,%d %dx%d and scale %g, expected: %d,%d %dx%d, got: %d,%d %dx%d",
                                viewport->x, viewport->y, viewport->w, viewport->h, scales[i], expected.x, expected.y, expected.w, expected.h, safe.x, safe.y, safe.w, safe.h);
        }

        /* A viewport outside of the output has no safe area */
        {
            const SDL_Rect outside = { whole.x + whole.w, whole.y, 8, 6 };
            SDL_Rect safe;
            CHECK_FUNC(SDL_SetRenderViewport, (window_renderer, &outside))
            SDL_ClearError();
            SDLTest_AssertCheck(!SDL_GetRenderSafeArea(window_renderer, &safe) && *SDL_GetError(), "Verify that SDL_GetRenderSafeArea() fails with a viewport outside of the output");
        }
    }

    SDL_DestroyRenderer(window_renderer);
    SDL_DestroyWindow(other_window);

    return TEST_COMPLETED;
}

/**
 * Tests that the area of a letterbox or overscan has the exact size, without a missing pixel from rounding the scale
 *
 * \sa SDL_SetRenderLogicalPresentation
 * \sa SDL_GetRenderLogicalPresentationRect
 */
static int SDLCALL render_testLogicalPresentationSize(void *arg)
{
    const struct
    {
        int output_w, output_h, logical_w, logical_h;
        SDL_RendererLogicalPresentation mode;
        SDL_FRect rect;
    } sizes[] = {
        { 640, 480, 320, 180, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 0.0f, 60.0f, 640.0f, 360.0f } },
        { 800, 600, 384, 216, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 0.0f, 75.0f, 800.0f, 450.0f } },
        { 600, 800, 216, 384, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 75.0f, 0.0f, 450.0f, 800.0f } },
        { 1680, 1050, 400, 240, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 0.0f, 21.0f, 1680.0f, 1008.0f } },
        { 750, 1334, 240, 160, SDL_LOGICAL_PRESENTATION_OVERSCAN, { -625.5f, 0.0f, 2001.0f, 1334.0f } },
        { 1334, 750, 160, 240, SDL_LOGICAL_PRESENTATION_OVERSCAN, { 0.0f, -625.5f, 1334.0f, 2001.0f } },
        /* The exact size of these is 666.67 and 938.67, only complete pixels are used */
        { 1000, 700, 300, 200, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 0.0f, 17.0f, 1000.0f, 666.0f } },
        { 1000, 704, 400, 300, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 31.0f, 0.0f, 938.0f, 704.0f } }
    };
    int i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        const SDL_FRect *expected = &sizes[i].rect;
        SDL_FRect rect = { 0.0f, 0.0f, 0.0f, 0.0f };
        SDL_Surface *surface;
        SDL_Renderer *software = createSurfaceRenderer(sizes[i].output_w, sizes[i].output_h, &surface);

        if (!software) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, sizes[i].logical_w, sizes[i].logical_h, sizes[i].mode))
        CHECK_FUNC(SDL_GetRenderLogicalPresentationRect, (software, &rect))
        SDLTest_AssertCheck(rect.x == expected->x && rect.y == expected->y && rect.w == expected->w && rect.h == expected->h,
                            "Validate the area of %dx%d in an output of %dx%d with mode %d, expected: %g,%g %gx%g, got: %g,%g %gx%g",
                            sizes[i].logical_w, sizes[i].logical_h, sizes[i].output_w, sizes[i].output_h, (int)sizes[i].mode,
                            expected->x, expected->y, expected->w, expected->h, rect.x, rect.y, rect.w, rect.h);
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Tests that the last pixel of an area isn't lost by rounding errors of a logical size with the software renderer
 *
 * \sa SDL_SetRenderLogicalPresentation
 */
static int SDLCALL render_testSoftwareScaledEdges(void *arg)
{
    const struct
    {
        int output_w, output_h, logical_w, logical_h;
        SDL_RendererLogicalPresentation mode;
        SDL_Rect area; /* What the logical size covers */
    } sizes[] = {
        { 640, 480, 320, 240, SDL_LOGICAL_PRESENTATION_STRETCH, { 0, 0, 640, 480 } },
        { 1600, 900, 384, 216, SDL_LOGICAL_PRESENTATION_STRETCH, { 0, 0, 1600, 900 } },
        { 900, 1600, 216, 384, SDL_LOGICAL_PRESENTATION_STRETCH, { 0, 0, 900, 1600 } },
        { 1024, 768, 854, 480, SDL_LOGICAL_PRESENTATION_STRETCH, { 0, 0, 1024, 768 } },
        { 800, 600, 384, 216, SDL_LOGICAL_PRESENTATION_LETTERBOX, { 0, 75, 800, 450 } }
    };
    const char *names[] = { "SDL_RenderFillRect()", "SDL_RenderTexture()", "SDL_RenderTextureRotated() with a flip", "SDL_RenderTextureRotated() with an angle of 180", "SDL_RenderGeometry()" };
    const Uint32 red = 0xFFFF0000;
    const int indices[] = { 0, 1, 2, 0, 2, 3 };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_Surface *surface;
        SDL_Renderer *software = createSurfaceRenderer(sizes[i].output_w, sizes[i].output_h, &surface);
        SDL_Texture *texture;

        if (!software) {
            return TEST_ABORTED;
        }
        texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
        SDLTest_AssertCheck(texture != NULL, "Verify SDL_CreateTexture() result");
        CHECK_FUNC(SDL_UpdateTexture, (texture, NULL, &red, sizeof(red)))
        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, sizes[i].logical_w, sizes[i].logical_h, sizes[i].mode))

        /* Draw the whole area, and the part from the center to the bottom right corner */
        for (j = 0; j < 2; ++j) {
            const float w = (float)sizes[i].logical_w;
            const float h = (float)sizes[i].logical_h;
            const SDL_FRect rect = { j * w / 2, j * h / 2, w / (1 + j), h / (1 + j) };
            SDL_Rect area = sizes[i].area;

            area.w /= 1 + j;
            area.h /= 1 + j;
            area.x += j * area.w;
            area.y += j * area.h;
            for (k = 0; k < SDL_arraysize(names); ++k) {
                int count, count_inside;

                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
                CHECK_FUNC(SDL_RenderClear, (software))
                CHECK_FUNC(SDL_SetRenderDrawColor, (software, 255, 0, 0, 255))
                switch (k) {
                case 0:
                    CHECK_FUNC(SDL_RenderFillRect, (software, &rect))
                    break;
                case 1:
                    CHECK_FUNC(SDL_RenderTexture, (software, texture, NULL, &rect))
                    break;
                case 2:
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &rect, 0.0, NULL, SDL_FLIP_HORIZONTAL))
                    break;
                case 3:
                    CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &rect, 180.0, NULL, SDL_FLIP_NONE))
                    break;
                default:
                {
                    SDL_Vertex vertices[4];
                    int n;

                    setRectangle(vertices, rect.x, rect.y, rect.w, rect.h, 0.0f, 0.0f, 0.0f, 0.0f);
                    for (n = 0; n < SDL_arraysize(vertices); ++n) {
                        vertices[n].color.r = 1.0f;
                        vertices[n].color.g = 0.0f;
                        vertices[n].color.b = 0.0f;
                        /* This isn't visible without blending, but the triangles can't be replaced with a rectangle */
                        vertices[n].color.a = (n == 0) ? 0.5f : 1.0f;
                    }
                    CHECK_FUNC(SDL_RenderGeometry, (software, NULL, vertices, SDL_arraysize(vertices), indices, SDL_arraysize(indices)))
                    break;
                }
                }
                CHECK_FUNC(SDL_FlushRenderer, (software))

                count = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
                count_inside = countPixels(surface, area.x, area.y, area.w, area.h, 0xFF0000);
                SDLTest_AssertCheck(count == area.w * area.h && count_inside == area.w * area.h,
                                    "Validate the number of pixels of %s with %g,%g %gx%g of %dx%d in %dx%d, expected: %d, got: %d, at the right position: %d",
                                    names[k], rect.x, rect.y, rect.w, rect.h, sizes[i].logical_w, sizes[i].logical_h, sizes[i].output_w, sizes[i].output_h,
                                    area.w * area.h, count, count_inside);
            }
        }

        /* This angle moves no pixel, but the texture is drawn like with any other one */
        {
            const SDL_FRect rect = { 0.0f, 0.0f, (float)sizes[i].logical_w, (float)sizes[i].logical_h };
            const SDL_Rect *area = &sizes[i].area;
            int column, row;

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_NEAREST))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &rect, 0.01, NULL, SDL_FLIP_NONE))
            CHECK_FUNC(SDL_SetTextureScaleMode, (texture, SDL_SCALEMODE_LINEAR))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            column = countPixels(surface, area->x + area->w - 1, area->y, 1, area->h, 0xFF0000);
            row = countPixels(surface, area->x, area->y + area->h - 1, area->w, 1, 0xFF0000);
            SDLTest_AssertCheck(column >= area->h - 2 && row >= area->w - 2,
                                "Validate the number of pixels of a rotated texture in the last column and row with %dx%d in %dx%d, expected: about %d and %d, got: %d and %d",
                                sizes[i].logical_w, sizes[i].logical_h, sizes[i].output_w, sizes[i].output_h, area->h, area->w, column, row);
        }

        /* A rotated texture has the same size as one that is drawn without a logical size, if the logical size doesn't change its shape */
        if (sizes[i].logical_w * sizes[i].area.h == sizes[i].logical_h * sizes[i].area.w) {
            const SDL_FRect logical_rect = { 0.0f, 0.0f, (float)sizes[i].logical_w, (float)sizes[i].logical_h };
            const SDL_FRect output_rect = { 0.0f, 0.0f, (float)sizes[i].area.w, (float)sizes[i].area.h };
            int count, expected;

            CHECK_FUNC(SDL_SetRenderDrawColor, (software, 0, 0, 0, 255))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &logical_rect, 45.0, NULL, SDL_FLIP_NONE))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            count = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
            CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED))
            CHECK_FUNC(SDL_SetRenderViewport, (software, &sizes[i].area))
            CHECK_FUNC(SDL_RenderClear, (software))
            CHECK_FUNC(SDL_RenderTextureRotated, (software, texture, NULL, &output_rect, 45.0, NULL, SDL_FLIP_NONE))
            CHECK_FUNC(SDL_FlushRenderer, (software))
            expected = countPixels(surface, 0, 0, surface->w, surface->h, 0xFF0000);
            /* The position of the edges can be rounded differently */
            SDLTest_AssertCheck(SDL_abs(count - expected) <= 50, "Validate the number of pixels of a rotated texture with %dx%d in %dx%d, expected: about %d, got: %d",
                                sizes[i].logical_w, sizes[i].logical_h, sizes[i].output_w, sizes[i].output_h, expected, count);
        }

        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    return TEST_COMPLETED;
}

/**
 * Helper: Fill a clip rectangle or viewport of a square renderer and count the wrong pixels in the first row and column of it
 */
static int countWrongScaledPixels(SDL_Renderer *software, SDL_Surface *surface, int logical, int position, int size, bool use_viewport)
{
    const SDL_Rect rect = { position, position, size, size };
    const SDL_FRect fill = { 0.0f, 0.0f, 2.0f * logical, 2.0f * logical };
    /* Partial pixels are included at the end, and the size is not reduced if there is one at the start */
    const int first = (position * surface->w) / logical;
    const int last = SDL_min(first + ((size * surface->w) + logical - 1) / logical, surface->w);
    const Uint32 *row, *column;
    int i, wrong = 0;
    bool result = true;

    result &= SDL_SetRenderDrawColor(software, 0, 0, 0, 255);
    result &= SDL_RenderClear(software);
    result &= use_viewport ? SDL_SetRenderViewport(software, &rect) : SDL_SetRenderClipRect(software, &rect);
    result &= SDL_SetRenderDrawColor(software, 255, 255, 255, 255);
    result &= SDL_RenderFillRect(software, &fill);
    result &= SDL_FlushRenderer(software);
    result &= SDL_SetRenderViewport(software, NULL);
    result &= SDL_SetRenderClipRect(software, NULL);
    if (!result) {
        return surface->w;
    }

    row = (const Uint32 *)((const Uint8 *)surface->pixels + first * surface->pitch);
    column = (const Uint32 *)surface->pixels + first;
    for (i = 0; i < surface->w; ++i) {
        const Uint32 expected = (i >= first && i < last) ? 0x00FFFFFF : 0;
        if ((row[i] & 0x00FFFFFF) != expected || (column[i * (surface->pitch / 4)] & 0x00FFFFFF) != expected) {
            ++wrong;
        }
    }
    return wrong;
}

/**
 * Tests that viewports and clip rectangles don't get an additional pixel with a logical size
 *
 * \sa SDL_GetRenderViewport
 * \sa SDL_SetRenderLogicalPresentation
 */
static int SDLCALL render_testLogicalSizeRounding(void *arg)
{
    const struct
    {
        int output_w, output_h, logical_w, logical_h;
        SDL_RendererLogicalPresentation mode;
    } sizes[] = {
        { 100, 100, 97, 97, SDL_LOGICAL_PRESENTATION_STRETCH },
        { 100, 100, 50, 50, SDL_LOGICAL_PRESENTATION_STRETCH },
        { 1024, 768, 854, 480, SDL_LOGICAL_PRESENTATION_LETTERBOX },
        { 1680, 1050, 800, 600, SDL_LOGICAL_PRESENTATION_STRETCH },
        { 1920, 1080, 800, 600, SDL_LOGICAL_PRESENTATION_STRETCH }
    };
    const char *names[] = { "clip rectangles", "viewports" };
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Rect viewport = { 0, 0, 0, 0 };
    int i, logical, size;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        software = createSurfaceRenderer(sizes[i].output_w, sizes[i].output_h, &surface);
        if (!software) {
            return TEST_ABORTED;
        }
        CHECK_FUNC(SDL_SetRenderLogicalPresentation, (software, sizes[i].logical_w, sizes[i].logical_h, sizes[i].mode))
        CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
        SDLTest_AssertCheck(viewport.x == 0 && viewport.y == 0 && viewport.w == sizes[i].logical_w && viewport.h == sizes[i].logical_h,
                            "Validate the viewport with an output size of %dx%d, expected: 0,0 %dx%d, got: %d,%d %dx%d", sizes[i].output_w, sizes[i].output_h,
                            sizes[i].logical_w, sizes[i].logical_h, viewport.x, viewport.y, viewport.w, viewport.h);
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
    }

    /* A part of a pixel is still included */
    software = createSurfaceRenderer(25, 15, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    CHECK_FUNC(SDL_SetRenderScale, (software, 2.0f, 2.0f))
    CHECK_FUNC(SDL_GetRenderViewport, (software, &viewport))
    SDLTest_AssertCheck(viewport.w == 13 && viewport.h == 8, "Validate the size of the viewport with a scale, expected: 13x8, got: %dx%d", viewport.w, viewport.h);
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    software = createSurfaceRenderer(100, 100, &surface);
    if (!software) {
        return TEST_ABORTED;
    }
    for (i = 0; i < SDL_arraysize(names); ++i) {
        int wrong_sizes = 0, wrong_positions = 0;

        for (logical = 1; logical <= 200; ++logical) {
            if (!SDL_SetRenderLogicalPresentation(software, logical, logical, SDL_LOGICAL_PRESENTATION_STRETCH)) {
                ++wrong_sizes;
            }
            for (size = 1; size <= logical; size += 3) {
                if (countWrongScaledPixels(software, surface, logical, 0, size, i == 1) > 0) {
                    ++wrong_sizes;
                }
                if (countWrongScaledPixels(software, surface, logical, logical - size, size, i == 1) > 0) {
                    ++wrong_positions;
                }
            }
        }
        SDLTest_AssertCheck(wrong_sizes == 0, "Validate the size of scaled %s, expected: 0 wrong ones, got: %d", names[i], wrong_sizes);
        SDLTest_AssertCheck(wrong_positions == 0, "Validate the position of scaled %s, expected: 0 wrong ones, got: %d", names[i], wrong_positions);
    }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Tests that draw colors that don't fit in 8 bits are limited and rounded
 *
 * \sa SDL_GetRenderDrawColor
 * \sa SDL_SetRenderDrawColorFloat
 */
static int SDLCALL render_testDrawColorConversion(void *arg)
{
    const struct
    {
        float value;
        int expected;
    } values[] = {
        { 0.0f, 0 },
        { 0.5f, 128 },
        { 1.0f, 255 },
        { 1.004f, 255 },
        { 1.01f, 255 },
        { 2.0f, 255 },
        { 100.0f, 255 },
        { 1e20f, 255 },
        { 0.999f, 255 },
        { 0.001f, 0 },
        { -0.1f, 0 },
        { -100.0f, 0 }
    };
    SDL_Surface *surface;
    SDL_Renderer *software = createSurfaceRenderer(16, 16, &surface);
    int i, j, wrong = 0;

    if (!software) {
        return TEST_ABORTED;
    }

    for (i = 0; i < SDL_arraysize(values); ++i) {
        for (j = 0; j < 4; ++j) {
            /* The other components are something else */
            float color[4] = { 0.2f, 0.2f, 0.2f, 0.2f };
            Uint8 actual[4] = { 1, 1, 1, 1 };
            int expected[4] = { 51, 51, 51, 51 };

            color[j] = values[i].value;
            expected[j] = values[i].expected;
            CHECK_FUNC(SDL_SetRenderDrawColorFloat, (software, color[0], color[1], color[2], color[3]))
            CHECK_FUNC(SDL_GetRenderDrawColor, (software, &actual[0], &actual[1], &actual[2], &actual[3]))
            SDLTest_AssertCheck(actual[0] == expected[0] && actual[1] == expected[1] && actual[2] == expected[2] && actual[3] == expected[3],
                                "Validate the draw color with %g for component %d, expected: %d,%d,%d,%d, got: %d,%d,%d,%d", values[i].value, j,
                                expected[0], expected[1], expected[2], expected[3], actual[0], actual[1], actual[2], actual[3]);
        }
    }

    for (i = 0; i < 256; ++i) {
        Uint8 r = 0, g = 0, b = 0, a = 0;

        if (!SDL_SetRenderDrawColor(software, (Uint8)i, (Uint8)(255 - i), (Uint8)(i ^ 0x55), (Uint8)(i ^ 0xAA)) ||
            !SDL_GetRenderDrawColor(software, &r, &g, &b, &a) ||
            r != i || g != 255 - i || b != (i ^ 0x55) || a != (i ^ 0xAA)) {
            ++wrong;
        }
    }
    SDLTest_AssertCheck(wrong == 0, "Validate that 8 bit draw colors are returned as they were set, expected: 0 wrong ones, got: %d", wrong);

    /* The debug text gets the draw color as 8 bits */
    CHECK_FUNC(SDL_SetRenderDrawColorFloat, (software, 0.0f, 0.0f, 0.0f, 1.0f))
    CHECK_FUNC(SDL_RenderClear, (software))
    CHECK_FUNC(SDL_SetRenderDrawColorFloat, (software, 1.004f, 1.004f, 1.004f, 1.004f))
    CHECK_FUNC(SDL_RenderDebugText, (software, 0.0f, 0.0f, "X"))
    CHECK_FUNC(SDL_FlushRenderer, (software))
    SDLTest_AssertCheck(countPixels(surface, 0, 0, 8, 8, 0xFFFFFF) > 0, "Verify that the debug text is visible");

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);

    return TEST_COMPLETED;
}

/**
 * Helper: Check that a new texture has the expected format and size, and can be used in the way that was requested
 */
static bool isTextureAsRequested(SDL_Renderer *target, SDL_Texture *texture, SDL_PixelFormat format, SDL_TextureAccess access)
{
    static const Uint16 pixels[8 * 4];

    if (texture->format != format || texture->w != 8 || texture->h != 4) {
        return false;
    }
    if (access == SDL_TEXTUREACCESS_TARGET) {
        return SDL_SetRenderTarget(target, texture) && SDL_SetRenderTarget(target, NULL);
    } else if (access == SDL_TEXTUREACCESS_STREAMING) {
        return SDL_UpdateTexture(texture, NULL, pixels, 8 * sizeof(*pixels));
    }
    return true;
}

/**
 * Helper: Count the allocations that are needed for the properties of SDL_CreateRenderer()
 */
static int countPropertyAllocations(SDL_Window *target)
{
    bool failed = true;
    int count = -1;

    while (failed && count < 1000) {
        SDL_PropertiesID props;

        FailAllocation(++count);
        props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, target);
        SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_SOFTWARE_RENDERER);
        failed = RestoreAllocations();
        SDL_DestroyProperties(props);
    }
    return count;
}

/**
 * Tests that a renderer or texture is what was requested, or isn't created, if there is not enough memory
 *
 * \sa SDL_CreateRenderer
 * \sa SDL_CreateSoftwareRenderer
 * \sa SDL_CreateTexture
 * \sa SDL_CreateTextureFromSurface
 */
static int SDLCALL render_testCreateWithoutMemory(void *arg)
{
    const char *names[] = { "SDL_CreateRenderer", "SDL_CreateSoftwareRenderer", "SDL_CreateTexture for a target", "SDL_CreateTexture for streaming", "SDL_CreateTextureFromSurface" };
    SDL_Window *software_window = SDL_CreateWindow("software renderer", 32, 32, SDL_WINDOW_HIDDEN);
    SDL_Surface *image = SDL_CreateSurface(8, 4, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *surface, *other_surface;
    SDL_Renderer *software = createSurfaceRenderer(8, 8, &surface);
    SDL_Texture *textures[64];
    int i, num_property_allocations;

    other_surface = SDL_CreateSurface(8, 8, RENDER_COMPARE_FORMAT);
    SDLTest_AssertCheck(software_window != NULL && image != NULL && other_surface != NULL, "Verify the results of SDL_CreateWindow() and SDL_CreateSurface()");
    if (!software || !software_window || !image || !other_surface) {
        SDL_DestroyRenderer(software);
        SDL_DestroySurface(surface);
        SDL_DestroySurface(other_surface);
        SDL_DestroySurface(image);
        SDL_DestroyWindow(software_window);
        return TEST_ABORTED;
    }

    /* The internal table of objects is large enough after this, so it doesn't need memory when something is created below */
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        textures[i] = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    }
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_DestroyTexture(textures[i]);
    }
    num_property_allocations = countPropertyAllocations(software_window);
    SDLTest_AssertCheck(num_property_allocations > 0, "Validate the number of allocations for properties, expected: > 0, got: %d", num_property_allocations);

    for (i = 0; i < SDL_arraysize(names); ++i) {
        bool failed = true;
        int index, created = 0, wrong = 0;

        /* Every allocation fails once. There is enough memory in the last pass */
        for (index = 0; failed && index < 10000; ++index) {
            SDL_Renderer *other = NULL;
            SDL_Texture *texture = NULL;
            bool correct = true;

            /* The other allocations of SDL_CreateRenderer() depend on the video driver */
            FailAllocation((i == 0 && index >= num_property_allocations) ? 1000000 : index);
            if (i == 0) {
                other = SDL_CreateRenderer(software_window, SDL_SOFTWARE_RENDERER);
            } else if (i == 1) {
                other = SDL_CreateSoftwareRenderer(other_surface);
            } else if (i == 2) {
                texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 8, 4);
            } else if (i == 3) {
                /* The renderer doesn't support this format, so there is another texture for it */
                texture = SDL_CreateTexture(software, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, 8, 4);
            } else {
                texture = SDL_CreateTextureFromSurface(software, image);
            }
            failed = RestoreAllocations();

            if (!other && !texture) {
                continue;
            }
            ++created;
            if (i == 0) {
                correct = SDL_GetRenderWindow(other) == software_window && SDL_strcmp(SDL_GetRendererName(other), SDL_SOFTWARE_RENDERER) == 0;
            } else if (i == 1) {
                int w = 0, h = 0;
                correct = SDL_GetRenderOutputSize(other, &w, &h) && w == 8 && h == 8;
            } else if (i == 2) {
                correct = isTextureAsRequested(software, texture, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET);
            } else if (i == 3) {
                correct = isTextureAsRequested(software, texture, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING);
            } else {
                correct = isTextureAsRequested(software, texture, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC);
            }
            if (!correct) {
                SDLTest_Log("%s returned something else after allocation %d failed", names[i], index);
                ++wrong;
            }
            if (texture) {
                SDL_DestroyTexture(texture);
            }
            if (other) {
                SDL_DestroyRenderer(other);
            }
        }
        SDLTest_AssertCheck(!failed && created > 0, "Verify that %s succeeds with enough memory, after %d allocations", names[i], index);
        SDLTest_AssertCheck(wrong == 0, "Validate the results of %s without memory, expected: 0 wrong ones, got: %d", names[i], wrong);
    }

    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);
    SDL_DestroySurface(other_surface);
    SDL_DestroySurface(image);
    SDL_DestroyWindow(software_window);

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Render test cases */
static const SDLTest_TestCaseReference renderTestGetNumRenderDrivers = {
    render_testGetNumRenderDrivers, "render_testGetNumRenderDrivers", "Tests call to SDL_GetNumRenderDrivers", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestPrimitives = {
    render_testPrimitives, "render_testPrimitives", "Tests rendering primitives", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestPrimitivesWithViewport = {
    render_testPrimitivesWithViewport, "render_testPrimitivesWithViewport", "Tests rendering primitives within a viewport", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlit = {
    render_testBlit, "render_testBlit", "Tests blitting", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlitTiled = {
    render_testBlitTiled, "render_testBlitTiled", "Tests tiled blitting", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlit9Grid = {
    render_testBlit9Grid, "render_testBlit9Grid", "Tests 9-grid blitting", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlit9GridTiled = {
    render_testBlit9GridTiled, "render_testBlit9GridTiled", "Tests tiled 9-grid blitting", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlitColor = {
    render_testBlitColor, "render_testBlitColor", "Tests blitting with color", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlendModes = {
    render_testBlendModes, "render_testBlendModes", "Tests rendering blend modes", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestViewport = {
    render_testViewport, "render_testViewport", "Tests viewport", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestClipRect = {
    render_testClipRect, "render_testClipRect", "Tests clip rect", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLogicalSize = {
    render_testLogicalSize, "render_testLogicalSize", "Tests logical size", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUVClamping = {
    render_testUVClamping, "render_testUVClamping", "Tests geometry UV clamping", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUVWrapping = {
    render_testUVWrapping, "render_testUVWrapping", "Tests geometry UV wrapping", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryRawStrides = {
    render_testGeometryRawStrides, "render_testGeometryRawStrides", "Tests geometry with separate arrays", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUVClampingSingleAxis = {
    render_testUVClampingSingleAxis, "render_testUVClampingSingleAxis", "Tests geometry UV clamping in only one direction", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryAdjacentTriangles = {
    render_testGeometryAdjacentTriangles, "render_testGeometryAdjacentTriangles", "Tests geometry with two adjacent triangles", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryRotatedUV = {
    render_testGeometryRotatedUV, "render_testGeometryRotatedUV", "Tests geometry with rotated and flipped UVs", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryTexelEdges = {
    render_testGeometryTexelEdges, "render_testGeometryTexelEdges", "Tests geometry with UVs at the edges of texels", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometrySingleTexel = {
    render_testGeometrySingleTexel, "render_testGeometrySingleTexel", "Tests geometry with UVs that select a single texel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryBlendMode = {
    render_testGeometryBlendMode, "render_testGeometryBlendMode", "Tests blend modes of geometry without a texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryTextureMod = {
    render_testGeometryTextureMod, "render_testGeometryTextureMod", "Tests that geometry doesn't change the color mod of a texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlitTiledPartial = {
    render_testBlitTiledPartial, "render_testBlitTiledPartial", "Tests tiled blitting with partial tiles", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLinesRepeatedPoints = {
    render_testLinesRepeatedPoints, "render_testLinesRepeatedPoints", "Tests blended lines with repeated points", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestTextureState = {
    render_testTextureState, "render_testTextureState", "Tests texture state changes", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGetSetTextureScaleMode = {
    render_testGetSetTextureScaleMode, "render_testGetSetTextureScaleMode", "Tests setting/getting texture scale mode", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRGBSurfaceNoAlpha = {
    render_testRGBSurfaceNoAlpha, "render_testRGBSurfaceNoAlpha", "Tests RGB surface with no alpha using software renderer", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestColorspaceLinear = {
    render_testColorspaceLinear, "render_testColorspaceLinear", "Tests colorspace support (sRGB -> linear)", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestColorspaceSRGB = {
    render_testColorspaceSRGB, "render_testColorspaceSRGB", "Tests colorspace support (linear -> sRGB)", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUpdateNVTextureParts = {
    render_testUpdateNVTextureParts, "render_testUpdateNVTextureParts", "Tests updating parts of NV12 textures", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUpdateYUVTextureOutside = {
    render_testUpdateYUVTextureOutside, "render_testUpdateYUVTextureOutside", "Tests updating YUV textures with a rectangle outside of the texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLockTextureToSurfaceOutside = {
    render_testLockTextureToSurfaceOutside, "render_testLockTextureToSurfaceOutside", "Tests SDL_LockTextureToSurface() with a rectangle outside of the texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUpdateYUVTextureParts = {
    render_testUpdateYUVTextureParts, "render_testUpdateYUVTextureParts", "Tests updating parts of YUV textures with three planes", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUpdateYUVTexturePadding = {
    render_testUpdateYUVTexturePadding, "render_testUpdateYUVTexturePadding", "Tests updating YUV textures from rows with padding", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUpdatePackedYUVTextureParts = {
    render_testUpdatePackedYUVTextureParts, "render_testUpdatePackedYUVTextureParts", "Tests updating parts of packed YUV textures", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLockYUVTexture = {
    render_testLockYUVTexture, "render_testLockYUVTexture", "Tests locking YUV textures", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLockMJPGTexture = {
    render_testLockMJPGTexture, "render_testLockMJPGTexture", "Tests locking MJPG textures", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLockTextureColorspace = {
    render_testLockTextureColorspace, "render_testLockTextureColorspace", "Tests writing the pixels of locked textures that have a colorspace", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlend10BitFormats = {
    render_testBlend10BitFormats, "render_testBlend10BitFormats", "Tests blending on surfaces with 10 bits per channel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestDrawSmallFormats = {
    render_testDrawSmallFormats, "render_testDrawSmallFormats", "Tests drawing on surfaces with less than 32 bits per pixel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlendSmallFormats = {
    render_testBlendSmallFormats, "render_testBlendSmallFormats", "Tests blending on surfaces with less than 32 bits per pixel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometrySmallFormats = {
    render_testGeometrySmallFormats, "render_testGeometrySmallFormats", "Tests textured triangles on surfaces with less than 32 bits per pixel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestScaledPaletteTextureAtEdge = {
    render_testScaledPaletteTextureAtEdge, "render_testScaledPaletteTextureAtEdge", "Tests scaled textures with palettes at the edges of the target", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryLargeTriangles = {
    render_testGeometryLargeTriangles, "render_testGeometryLargeTriangles", "Tests large triangles with textures", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGeometryHugeTriangles = {
    render_testGeometryHugeTriangles, "render_testGeometryHugeTriangles", "Tests triangles with vertices far away from the target", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareOutputSize = {
    render_testSoftwareOutputSize, "render_testSoftwareOutputSize", "Tests the output size of the software renderer with a render target", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareResizeWithTarget = {
    render_testSoftwareResizeWithTarget, "render_testSoftwareResizeWithTarget", "Tests a render target of the software renderer when the window is resized", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareLostWindowSurface = {
    render_testSoftwareLostWindowSurface, "render_testSoftwareLostWindowSurface", "Tests the software renderer when there is no memory for the window surface", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareReplacedWindowSurface = {
    render_testSoftwareReplacedWindowSurface, "render_testSoftwareReplacedWindowSurface", "Tests software renderers after the window surface was replaced or destroyed", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareIndexedTarget = {
    render_testSoftwareIndexedTarget, "render_testSoftwareIndexedTarget", "Tests drawing images on a target with a palette", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareSetOutputWithTarget = {
    render_testSoftwareSetOutputWithTarget, "render_testSoftwareSetOutputWithTarget", "Tests setting the output of the software renderer with a render target", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedBlendModeNone = {
    render_testRotatedBlendModeNone, "render_testRotatedBlendModeNone", "Tests rotated and flipped textures without blending", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedBlendModeNoneEdges = {
    render_testRotatedBlendModeNoneEdges, "render_testRotatedBlendModeNoneEdges", "Tests the edges of rotated textures without blending", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedBlendModeNoneScaled = {
    render_testRotatedBlendModeNoneScaled, "render_testRotatedBlendModeNoneScaled", "Tests the edges of rotated textures without blending and with a render scale", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedBlendModeMul = {
    render_testRotatedBlendModeMul, "render_testRotatedBlendModeMul", "Tests rotated and flipped textures with SDL_BLENDMODE_MUL", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedScaledPosition = {
    render_testRotatedScaledPosition, "render_testRotatedScaledPosition", "Tests the position of flipped and rotated textures with a render scale", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRightAngleScaled = {
    render_testRightAngleScaled, "render_testRightAngleScaled", "Tests flipped textures and right angles with a render scale", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedScaledCoordinates = {
    render_testRotatedScaledCoordinates, "render_testRotatedScaledCoordinates", "Tests rotated textures with a render scale", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedSourceOutside = {
    render_testRotatedSourceOutside, "render_testRotatedSourceOutside", "Tests flipped and rotated copies from the edge of a texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlend16BitFormats = {
    render_testBlend16BitFormats, "render_testBlend16BitFormats", "Tests rectangles and points with blend modes on 16-bit formats", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlendLines16BitFormats = {
    render_testBlendLines16BitFormats, "render_testBlendLines16BitFormats", "Tests lines with blend modes on 16-bit formats", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlendTrianglesLowAlphaFormats = {
    render_testBlendTrianglesLowAlphaFormats, "render_testBlendTrianglesLowAlphaFormats", "Tests triangles with blend modes on formats with few bits of alpha", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestUVWrappingNegative = {
    render_testUVWrappingNegative, "render_testUVWrappingNegative", "Tests geometry UV wrapping with negative texture coordinates", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestBlendSinglePixelLines = {
    render_testBlendSinglePixelLines, "render_testBlendSinglePixelLines", "Tests blended lines and rectangles with a size of one pixel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestRotatedViewportOffset = {
    render_testRotatedViewportOffset, "render_testRotatedViewportOffset", "Tests the position of rotated and flipped textures with a scale and a viewport", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestReadPixelsPalette = {
    render_testReadPixelsPalette, "render_testReadPixelsPalette", "Tests SDL_RenderReadPixels with a palette", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestTriangleTexelEdges = {
    render_testTriangleTexelEdges, "render_testTriangleTexelEdges", "Tests that triangles start with the right texel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareRotatedFlip = {
    render_testSoftwareRotatedFlip, "render_testSoftwareRotatedFlip", "Tests rotated and flipped textures using software renderer", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestReadPixelsOutsideOutput = {
    render_testReadPixelsOutsideOutput, "render_testReadPixelsOutsideOutput", "Tests SDL_RenderReadPixels with a viewport that isn't inside of the output", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestFlushInvalidRenderer = {
    render_testFlushInvalidRenderer, "render_testFlushInvalidRenderer", "Tests SDL_FlushRenderer with renderers that can't be used", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestColorScaleChange = {
    render_testColorScaleChange, "render_testColorScaleChange", "Tests changing the color scale between draw calls", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSetTexturePaletteAfterDraw = {
    render_testSetTexturePaletteAfterDraw, "render_testSetTexturePaletteAfterDraw", "Tests changing the palette of a texture that was drawn before", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSharedPaletteReferences = {
    render_testSharedPaletteReferences, "render_testSharedPaletteReferences", "Tests using the palette of a texture on another thread", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareViewportAfterResize = {
    render_testSoftwareViewportAfterResize, "render_testSoftwareViewportAfterResize", "Tests the software renderer after its window was resized", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestViewportWithoutOutput = {
    render_testViewportWithoutOutput, "render_testViewportWithoutOutput", "Tests the viewport of a renderer with a logical size and no output", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestTargetViewportAfterResize = {
    render_testTargetViewportAfterResize, "render_testTargetViewportAfterResize", "Tests drawing to a render target after the window was resized", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareSetOutputLogicalSize = {
    render_testSoftwareSetOutputLogicalSize, "render_testSoftwareSetOutputLogicalSize", "Tests a logical size with a software renderer that gets another surface or window", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareSetOutputViewport = {
    render_testSoftwareSetOutputViewport, "render_testSoftwareSetOutputViewport", "Tests the viewport of a software renderer that gets another surface", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareWithoutOutput = {
    render_testSoftwareWithoutOutput, "render_testSoftwareWithoutOutput", "Tests creating textures with a software renderer that has no surface", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestHugeClipRect = {
    render_testHugeClipRect, "render_testHugeClipRect", "Tests clip rectangles and viewports that are a lot larger than the output", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareHugeRects = {
    render_testSoftwareHugeRects, "render_testSoftwareHugeRects", "Tests filling rectangles that are a lot larger than the output", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestHugeClippedRects = {
    render_testHugeClippedRects, "render_testHugeClippedRects", "Tests reading and updating areas that are a lot larger than the output or the texture", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLogicalSizeRounding = {
    render_testLogicalSizeRounding, "render_testLogicalSizeRounding", "Tests the rounding of viewports and clip rectangles with a logical size", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSafeAreaViewport = {
    render_testSafeAreaViewport, "render_testSafeAreaViewport", "Tests the safe area of a viewport that is a part of the output", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestLogicalPresentationSize = {
    render_testLogicalPresentationSize, "render_testLogicalPresentationSize", "Tests the size of the output area with a logical size", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareScaledEdges = {
    render_testSoftwareScaledEdges, "render_testSoftwareScaledEdges", "Tests drawing up to the edge of the output with a logical size", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestDrawColorConversion = {
    render_testDrawColorConversion, "render_testDrawColorConversion", "Tests getting a draw color that doesn't fit in 8 bits", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestCreateWithoutMemory = {
    render_testCreateWithoutMemory, "render_testCreateWithoutMemory", "Tests creating renderers and textures without enough memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftware = {
    render_testSoftware, "render_testSoftware", "Tests software renderer support", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestGetRendererWithoutMemory = {
    render_testGetRendererWithoutMemory, "render_testGetRendererWithoutMemory", "Tests that a window knows its renderer after a failed allocation", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftware10BitColors = {
    render_testSoftware10BitColors, "render_testSoftware10BitColors", "Tests the colors of images on surfaces with 10 bits per channel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareUnalignedPitch = {
    render_testSoftwareUnalignedPitch, "render_testSoftwareUnalignedPitch", "Tests drawing to surfaces with a pitch that isn't a multiple of the pixel size", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareLargePitch = {
    render_testSoftwareLargePitch, "render_testSoftwareLargePitch", "Tests drawing more than 4 GB after the start of a surface", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftware10BitTargets = {
    render_testSoftware10BitTargets, "render_testSoftware10BitTargets", "Tests the colors of render targets with 10 bits per channel", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareWideAlphaTextures = {
    render_testSoftwareWideAlphaTextures, "render_testSoftwareWideAlphaTextures", "Tests that 10-bit and float textures keep alpha on software renderers without alpha", TEST_ENABLED
};

static const SDLTest_TestCaseReference renderTestSoftwareCopyExAlignment = {
    render_testSoftwareCopyExAlignment, "render_testSoftwareCopyExAlignment", "Tests that CopyEx vertex data is properly aligned in the software renderer", TEST_ENABLED
};

/* Sequence of Render test cases */
static const SDLTest_TestCaseReference *renderTests[] = {
    &renderTestGetNumRenderDrivers,
    &renderTestPrimitives,
    &renderTestPrimitivesWithViewport,
    &renderTestLinesRepeatedPoints,
    &renderTestBlit,
    &renderTestBlitTiled,
    &renderTestBlitTiledPartial,
    &renderTestBlit9Grid,
    &renderTestBlit9GridTiled,
    &renderTestBlitColor,
    &renderTestBlendModes,
    &renderTestViewport,
    &renderTestClipRect,
    &renderTestLogicalSize,
    &renderTestUVClamping,
    &renderTestUVWrapping,
    &renderTestGeometryRawStrides,
    &renderTestUVClampingSingleAxis,
    &renderTestGeometryAdjacentTriangles,
    &renderTestGeometryRotatedUV,
    &renderTestGeometryTexelEdges,
    &renderTestGeometrySingleTexel,
    &renderTestGeometryBlendMode,
    &renderTestGeometryTextureMod,
    &renderTestTextureState,
    &renderTestGetSetTextureScaleMode,
    &renderTestRGBSurfaceNoAlpha,
    &renderTestColorspaceLinear,
    &renderTestColorspaceSRGB,
    &renderTestUpdateNVTextureParts,
    &renderTestUpdateYUVTextureOutside,
    &renderTestLockTextureToSurfaceOutside,
    &renderTestUpdateYUVTextureParts,
    &renderTestUpdateYUVTexturePadding,
    &renderTestUpdatePackedYUVTextureParts,
    &renderTestLockYUVTexture,
    &renderTestLockMJPGTexture,
    &renderTestLockTextureColorspace,
    &renderTestBlend10BitFormats,
    &renderTestDrawSmallFormats,
    &renderTestBlendSmallFormats,
    &renderTestGeometrySmallFormats,
    &renderTestScaledPaletteTextureAtEdge,
    &renderTestGeometryLargeTriangles,
    &renderTestGeometryHugeTriangles,
    &renderTestSoftwareOutputSize,
    &renderTestSoftwareResizeWithTarget,
    &renderTestSoftwareLostWindowSurface,
    &renderTestSoftwareReplacedWindowSurface,
    &renderTestSoftwareIndexedTarget,
    &renderTestSoftwareSetOutputWithTarget,
    &renderTestRotatedBlendModeNone,
    &renderTestRotatedBlendModeNoneEdges,
    &renderTestRotatedBlendModeNoneScaled,
    &renderTestRotatedBlendModeMul,
    &renderTestRotatedScaledPosition,
    &renderTestRightAngleScaled,
    &renderTestRotatedScaledCoordinates,
    &renderTestRotatedSourceOutside,
    &renderTestBlend16BitFormats,
    &renderTestBlendLines16BitFormats,
    &renderTestBlendTrianglesLowAlphaFormats,
    &renderTestUVWrappingNegative,
    &renderTestBlendSinglePixelLines,
    &renderTestRotatedViewportOffset,
    &renderTestReadPixelsPalette,
    &renderTestTriangleTexelEdges,
    &renderTestSoftwareRotatedFlip,
    &renderTestReadPixelsOutsideOutput,
    &renderTestFlushInvalidRenderer,
    &renderTestColorScaleChange,
    &renderTestSetTexturePaletteAfterDraw,
    &renderTestSharedPaletteReferences,
    &renderTestSoftwareViewportAfterResize,
    &renderTestViewportWithoutOutput,
    &renderTestTargetViewportAfterResize,
    &renderTestSoftwareSetOutputLogicalSize,
    &renderTestSoftwareSetOutputViewport,
    &renderTestSoftwareWithoutOutput,
    &renderTestHugeClipRect,
    &renderTestSoftwareHugeRects,
    &renderTestHugeClippedRects,
    &renderTestSafeAreaViewport,
    &renderTestLogicalSizeRounding,
    &renderTestLogicalPresentationSize,
    &renderTestSoftwareScaledEdges,
    &renderTestDrawColorConversion,
    &renderTestCreateWithoutMemory,
    &renderTestSoftware,
    &renderTestGetRendererWithoutMemory,
    &renderTestSoftware10BitColors,
    &renderTestSoftware10BitTargets,
    &renderTestSoftwareWideAlphaTextures,
    &renderTestSoftwareCopyExAlignment,
    &renderTestSoftwareUnalignedPitch,
    &renderTestSoftwareLargePitch,
    NULL
};

/* Render test suite (global) */
SDLTest_TestSuiteReference renderTestSuite = {
    "Render",
    InitCreateRenderer,
    renderTests,
    CleanupDestroyRenderer
};
