/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The mouse settings of the user are replaced by the ones of the test, and nothing is changed.
   The windows are hidden. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"

static BOOL WINAPI FakeSystemParametersInfo(UINT action, UINT param, PVOID data, UINT flags);
static LSTATUS WINAPI FakeRegQueryValueExW(HKEY key, LPCWSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD size);
#undef SystemParametersInfo
#define SystemParametersInfo FakeSystemParametersInfo
#define RegQueryValueExW FakeRegQueryValueExW
#include "video/windows/SDL_windowsmouse.c"
#undef RegQueryValueExW

#include "regression.h"

#define NUM_NODES 5

/* An acceleration curve as in the registry: the speed of the mouse and of the pointer, both in 16.16 fixed point */
typedef struct
{
    const char *name;
    DWORD x[NUM_NODES];
    DWORD y[NUM_NODES];
} Curve;

static const Curve curves[] = {
    { "default", { 0, 0x00006e15, 0x00014000, 0x0003dc29, 0x00280000 }, { 0, 0x000111fd, 0x00042400, 0x0012fc00, 0x01bbc000 } },
    { "straight", { 0, 0x000cccc0, 0x00199980, 0x00266640, 0x00333300 }, { 0, 0x00380000, 0x00700000, 0x00a80000, 0x00e00000 } },
    { "flattening", { 0, 0x000cccc0, 0x00199980, 0x00266640, 0x00333300 }, { 0, 0x00700000, 0x00a80000, 0x00c40000, 0x00d20000 } }
};
static const Curve *curve;

static BOOL WINAPI FakeSystemParametersInfo(UINT action, UINT param, PVOID data, UINT flags)
{
    int *values = (int *)data;

    switch (action) {
    case SPI_GETMOUSE:
        /* The last one is "Enhance pointer precision" */
        values[0] = 6;
        values[1] = 10;
        values[2] = 1;
        return TRUE;
    case SPI_GETMOUSESPEED:
        values[0] = 10;
        return TRUE;
    default:
        return SystemParametersInfoW(action, param, data, flags);
    }
}

static LSTATUS WINAPI FakeRegQueryValueExW(HKEY key, LPCWSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD size)
{
    const bool is_x = (SDL_wcscmp(name, L"SmoothMouseXCurve") == 0);
    int i;

    (void)key;
    (void)reserved;
    (void)type;
    REQUIRE(is_x || SDL_wcscmp(name, L"SmoothMouseYCurve") == 0);
    REQUIRE(*size == NUM_NODES * sizeof(Uint64));
    for (i = 0; i < NUM_NODES; ++i) {
        const Uint64 value = is_x ? curve->x[i] : curve->y[i];
        SDL_memcpy(data + i * sizeof(value), &value, sizeof(value));
    }
    return ERROR_SUCCESS;
}

/* The factor for a mouse motion, from the straight lines between the nodes of the curve */
static double GetGain(int dx, int dy, float display_scale)
{
    const double ax = SDL_abs(dx);
    const double ay = SDL_abs(dy);
    /* Windows uses this instead of the length of the vector */
    const double speed = (SDL_max(ax, ay) + SDL_min(ax, ay) / 2) / 3.5;
    const double refresh_rate = WIN_IsWindows8OrGreater() ? 120.0 : 150.0;
    double x0, y0, x1, y1;
    int i = 1;

    while (i < NUM_NODES - 1 && speed >= curve->x[i] / 65536.0) {
        ++i;
    }
    x0 = curve->x[i - 1] / 65536.0;
    y0 = curve->y[i - 1] / 65536.0;
    x1 = curve->x[i] / 65536.0;
    y1 = curve->y[i] / 65536.0;
    return (y0 + (speed - x0) * (y1 - y0) / (x1 - x0)) / speed / 3.5 * (int)(display_scale * 96) / refresh_rate;
}

static bool GetMotion(float *xrel, float *yrel)
{
    SDL_Event event;
    int count = 0;

    *xrel = *yrel = 0.0f;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_MOTION) == 1) {
        *xrel = event.motion.xrel;
        *yrel = event.motion.yrel;
        ++count;
    }
    return (count == 1);
}

static void system_scale_curves(void)
{
    static const int motions[][2] = { { 1, 0 }, { 4, 2 }, { 10, -5 }, { 40, 20 }, { 70, -50 }, { -40, -20 }, { 0, 70 }, { -100, 0 }, { 150, -20 }, { 300, 200 } };
    SDL_Window *window;
    SDL_Mouse *mouse;
    float display_scale;
    int i, j, k;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "1", SDL_HINT_OVERRIDE);
    curve = &curves[0];
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    window = SDL_CreateWindow("win_mouse", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    display_scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(window));
    REQUIRE(display_scale > 0.0f);

    /* Only for SDL, the real mouse isn't captured */
    mouse = SDL_GetMouse();
    mouse->relative_mode = true;

    for (i = 0; i < (int)SDL_arraysize(curves); ++i) {
        curve = &curves[i];
        WIN_UpdateMouseSystemScale();

        for (j = 0; j < (int)SDL_arraysize(motions); ++j) {
            const int dx = motions[j][0];
            const int dy = motions[j][1];
            const double gain = GetGain(dx, dy, display_scale);

            /* The first motion in a faster part of the curve also depends on the part before it, but these are the same if it is straight */
            for (k = 0; k < 2; ++k) {
                float xrel, yrel;

                SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
                SDL_SendMouseMotion(0, window, 1, true, (float)dx, (float)dy);
                CHECK(GetMotion(&xrel, &yrel));
                if (k == 1 || SDL_strcmp(curve->name, "straight") == 0) {
                    const double tolerance = 0.001 * SDL_max(SDL_abs(dx), SDL_abs(dy)) * gain;

                    printf("%s: (%d, %d) -> (%g, %g), expected (%g, %g)\n", curve->name, dx, dy, xrel, yrel, dx * gain, dy * gain);
                    CHECK(SDL_fabs(xrel - dx * gain) <= tolerance);
                    CHECK(SDL_fabs(yrel - dy * gain) <= tolerance);
                }
            }
        }
    }

    mouse->relative_mode = false;
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* All-zero-alpha colored surfaces must produce a pure transparent 1bpp cursor (AND=1, XOR=0),
 * while explicit monochrome cursors retain XOR inversion and non-zero alpha keeps 32bpp color (libsdl-org/SDL#15490). */
static void transparent_color_cursor(void)
{
    SDL_Surface *surface;
    SDL_Cursor *cursor;
    HCURSOR hcursor;
    ICONINFO ii;
    HDC hdc;
    struct
    {
        BITMAPINFOHEADER bmiHeader;
        RGBQUAD bmiColors[2];
    } bi;
    Uint8 bits[20 * 4];
    int y;

    curve = &curves[0];
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }

    hdc = GetDC(NULL);
    REQUIRE(hdc != NULL);

    /* Case 1: Transparent green (R=0, G=1, B=0, A=0) via SDL_CreateColorCursor */
    surface = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surface != NULL);
    REQUIRE(SDL_ClearSurface(surface, 0.0f, 1.0f, 0.0f, 0.0f));
    cursor = SDL_CreateColorCursor(surface, 0, 0);
    REQUIRE(cursor != NULL);
    hcursor = GetCachedCursor(cursor);
    REQUIRE(hcursor != NULL);

    SDL_zero(ii);
    REQUIRE(GetIconInfo(hcursor, &ii));
    CHECK(ii.hbmColor == NULL);
    REQUIRE(ii.hbmMask != NULL);

    SDL_zero(bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 10;
    bi.bmiHeader.biHeight = -20; /* top-down: rows 0..9 AND mask, rows 10..19 XOR mask */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 1;
    bi.bmiHeader.biCompression = BI_RGB;
    SDL_zeroa(bits);
    REQUIRE(GetDIBits(hdc, ii.hbmMask, 0, 20, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == 20);
    for (y = 0; y < 10; ++y) {
        /* Top 10 pixels of AND mask must all be 1 (0xFF, 0xC0) */
        CHECK_INT(bits[y * 4 + 0], 0xFF);
        CHECK_INT(bits[y * 4 + 1] & 0xC0, 0xC0);
        /* Top 10 pixels of XOR mask must all be 0 (not inverted!) */
        CHECK_INT(bits[(10 + y) * 4 + 0], 0x00);
        CHECK_INT(bits[(10 + y) * 4 + 1] & 0xC0, 0x00);
    }
    DeleteObject(ii.hbmMask);
    SDL_DestroyCursor(cursor);
    SDL_DestroySurface(surface);

    /* Case 2: Explicit monochrome cursor with alpha=0, RGB=white preserves XOR inversion */
    surface = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surface != NULL);
    REQUIRE(SDL_ClearSurface(surface, 1.0f, 1.0f, 1.0f, 0.0f));
    REQUIRE(SDL_SetBooleanProperty(SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_MONOCHROME_CURSOR_BOOLEAN, true));
    cursor = SDL_CreateColorCursor(surface, 0, 0);
    REQUIRE(cursor != NULL);
    hcursor = GetCachedCursor(cursor);
    REQUIRE(hcursor != NULL);

    SDL_zero(ii);
    REQUIRE(GetIconInfo(hcursor, &ii));
    CHECK(ii.hbmColor == NULL);
    REQUIRE(ii.hbmMask != NULL);
    SDL_zeroa(bits);
    REQUIRE(GetDIBits(hdc, ii.hbmMask, 0, 20, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == 20);
    CHECK_INT(bits[0], 0xFF);        /* AND=1 */
    CHECK_INT(bits[10 * 4 + 0], 0xFF); /* XOR=1 (inverted) */
    DeleteObject(ii.hbmMask);
    SDL_DestroyCursor(cursor);
    SDL_DestroySurface(surface);

    /* Case 3: Non-zero alpha pixel still produces a 32bpp color cursor */
    surface = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surface != NULL);
    REQUIRE(SDL_ClearSurface(surface, 0.0f, 1.0f, 0.0f, 0.5f));
    cursor = SDL_CreateColorCursor(surface, 0, 0);
    REQUIRE(cursor != NULL);
    hcursor = GetCachedCursor(cursor);
    REQUIRE(hcursor != NULL);

    SDL_zero(ii);
    REQUIRE(GetIconInfo(hcursor, &ii));
    CHECK(ii.hbmColor != NULL);
    if (ii.hbmColor) {
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) {
        DeleteObject(ii.hbmMask);
    }
    SDL_DestroyCursor(cursor);
    SDL_DestroySurface(surface);

    ReleaseDC(NULL, hdc);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "system_scale_curves", system_scale_curves },
    { "transparent_color_cursor", transparent_color_cursor },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
