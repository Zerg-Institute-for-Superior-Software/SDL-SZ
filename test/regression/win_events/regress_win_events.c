/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Sends messages to hidden windows of the "windows" video driver */
#include <SDL3/SDL.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define SDL_MAIN_NOIMPL
#include <SDL3/SDL_main.h>
#undef main

#include "regression.h"

static HWND CreateHiddenWindow(SDL_WindowFlags flags, SDL_Window **window)
{
    HWND hwnd;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    *window = SDL_CreateWindow("win_events", 320, 240, SDL_WINDOW_HIDDEN | flags);
    REQUIRE(*window != NULL);
    hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(*window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    REQUIRE(hwnd != NULL);
    return hwnd;
}

/* Like when the user drags the border of the window: the size is only limited by WM_GETMINMAXINFO */
static void ResizeWindow(HWND hwnd, int w, int h)
{
    RECT outer, client;

    REQUIRE(GetWindowRect(hwnd, &outer));
    REQUIRE(GetClientRect(hwnd, &client));
    w += (outer.right - outer.left) - client.right;
    h += (outer.bottom - outer.top) - client.bottom;
    REQUIRE(SetWindowPos(hwnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    SDL_PumpEvents();
}

static void maximum_size(void)
{
    static const struct
    {
        int max_w, max_h;
        int expected_w, expected_h;
    } tests[] = {
        { 0, 0, 600, 450 },
        { 400, 300, 400, 300 },
        { 400, 0, 400, 450 },
        { 0, 300, 600, 300 },
        { 0, 0, 600, 450 }
    };
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(SDL_WINDOW_RESIZABLE, &window);
    int i, w, h;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        printf("Maximum size %dx%d\n", tests[i].max_w, tests[i].max_h);
        CHECK(SDL_SetWindowSize(window, 320, 240));
        CHECK(SDL_SetWindowMaximumSize(window, tests[i].max_w, tests[i].max_h));
        CHECK(SDL_SyncWindow(window));
        CHECK(SDL_GetWindowSize(window, &w, &h));
        CHECK_INT(w, 320);
        CHECK_INT(h, 240);

        ResizeWindow(hwnd, 600, 450);
        CHECK(SDL_GetWindowSize(window, &w, &h));
        CHECK_INT(w, tests[i].expected_w);
        CHECK_INT(h, tests[i].expected_h);
    }

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void erase_background_gdi_objects(void)
{
    SDL_Window *window;
    HWND hwnd;
    HDC hdc;
    DWORD before, after;
    int i;

    SDL_SetHintWithPriority(SDL_HINT_WINDOWS_ERASE_BACKGROUND_MODE, "always", SDL_HINT_OVERRIDE);

    /* The default class has CS_OWNDC, where the window always has the same DC */
    REQUIRE(SDL_RegisterApp("regress_win_events", CS_HREDRAW | CS_VREDRAW, NULL));
    hwnd = CreateHiddenWindow(0, &window);
    REQUIRE((GetClassLongPtr(hwnd, GCL_STYLE) & (CS_OWNDC | CS_CLASSDC)) == 0);

    hdc = GetDC(hwnd);
    REQUIRE(hdc != NULL);
    CHECK_INT(SendMessage(hwnd, WM_ERASEBKGND, (WPARAM)hdc, 0), 1);
    before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    REQUIRE(before > 0);
    for (i = 0; i < 200; ++i) {
        SendMessage(hwnd, WM_ERASEBKGND, (WPARAM)hdc, 0);
    }
    after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    printf("GDI objects: %lu, %lu after erasing the background 200 more times\n", before, after);
    CHECK(after < before + 10);

    ReleaseDC(hwnd, hdc);
    SDL_DestroyWindow(window);
    SDL_Quit();
    SDL_UnregisterApp();
}

static const RegressionCase cases[] = {
    { "maximum_size", maximum_size },
    { "erase_background_gdi_objects", erase_background_gdi_objects },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
