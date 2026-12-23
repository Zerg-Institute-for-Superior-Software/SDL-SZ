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
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include "events/SDL_keyboard_c.h"

#define SDL_MAIN_NOIMPL
#include <SDL3/SDL_main.h>
#undef main

#include "regression.h"

static HWND GetHWND(SDL_Window *window)
{
    HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);

    REQUIRE(hwnd != NULL);
    return hwnd;
}

static HWND CreateHiddenWindow(SDL_WindowFlags flags, SDL_Window **window)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    *window = SDL_CreateWindow("win_events", 320, 240, SDL_WINDOW_HIDDEN | flags);
    REQUIRE(*window != NULL);
    return GetHWND(*window);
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

static void popup_menu_loses_focus(void)
{
    SDL_Window *windows[3]; /* a window, a popup menu of it, and a submenu */
    SDL_Window *other_window;
    HWND hwnd = CreateHiddenWindow(0, &windows[0]);
    HWND other_hwnd;
    int i;

    windows[1] = SDL_CreatePopupWindow(windows[0], 10, 10, 100, 100, SDL_WINDOW_HIDDEN | SDL_WINDOW_POPUP_MENU);
    REQUIRE(windows[1] != NULL);
    windows[2] = SDL_CreatePopupWindow(windows[1], 10, 10, 50, 50, SDL_WINDOW_HIDDEN | SDL_WINDOW_POPUP_MENU);
    REQUIRE(windows[2] != NULL);
    other_window = SDL_CreateWindow("win_events 2", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(other_window != NULL);
    other_hwnd = GetHWND(other_window);

    for (i = 0; i < (int)SDL_arraysize(windows); ++i) {
        SDL_Event event;

        printf("The focus is on window %d\n", i);
        /* Only for SDL, a hidden window never gets the real focus */
        SDL_SetKeyboardFocus(windows[i]);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        SendMessage(other_hwnd, WM_NCACTIVATE, FALSE, 0);
        CHECK(SDL_GetKeyboardFocus() == windows[i]);
        CHECK(!SDL_HasEvent(SDL_EVENT_WINDOW_FOCUS_LOST));

        /* If the user activates another program, only the toplevel window gets a message */
        SendMessage(hwnd, WM_NCACTIVATE, FALSE, 0);
        CHECK(SDL_GetKeyboardFocus() == NULL);
        CHECK((SDL_GetWindowFlags(windows[i]) & SDL_WINDOW_INPUT_FOCUS) == 0);
        CHECK_INT(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_WINDOW_FOCUS_LOST, SDL_EVENT_WINDOW_FOCUS_LOST), 1);
        CHECK(event.window.windowID == SDL_GetWindowID(windows[i]));
    }

    SDL_SetKeyboardFocus(NULL);
    SDL_DestroyWindow(other_window);
    SDL_DestroyWindow(windows[0]);
    SDL_Quit();
}

static void borderless_maximize_minmaxinfo(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE, &window);
    HMONITOR hMonitor;
    MONITORINFO minfo;
    MINMAXINFO mmi;

    hMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    REQUIRE(hMonitor != NULL);
    SDL_zero(minfo);
    minfo.cbSize = sizeof(minfo);
    REQUIRE(GetMonitorInfo(hMonitor, &minfo));

    SDL_zero(mmi);
    SendMessage(hwnd, WM_GETMINMAXINFO, 0, (LPARAM)&mmi);

    CHECK_INT(mmi.ptMaxPosition.x, minfo.rcWork.left - minfo.rcMonitor.left);
    CHECK_INT(mmi.ptMaxPosition.y, minfo.rcWork.top - minfo.rcMonitor.top);
    CHECK_INT(mmi.ptMaxSize.x, minfo.rcWork.right - minfo.rcWork.left);
    CHECK_INT(mmi.ptMaxSize.y, minfo.rcWork.bottom - minfo.rcWork.top);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void borderless_nccalcsize_maximize(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE, &window);
    HMONITOR hMonitor;
    MONITORINFO minfo;
    LONG_PTR orig_style;
    NCCALCSIZE_PARAMS params;

    hMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    REQUIRE(hMonitor != NULL);
    SDL_zero(minfo);
    minfo.cbSize = sizeof(minfo);
    REQUIRE(GetMonitorInfo(hMonitor, &minfo));

    /* Mark window zoomed while keeping it hidden so IsZoomed(hwnd) is true without flashing UI */
    orig_style = GetWindowLongPtr(hwnd, GWL_STYLE);
    SetWindowLongPtr(hwnd, GWL_STYLE, orig_style | WS_MAXIMIZE);
    REQUIRE(IsZoomed(hwnd));

    /* Proposed iconic coordinates must not be clamped to rcWork */
    SDL_zero(params);
    params.rgrc[0].left = -32000;
    params.rgrc[0].top = -32000;
    params.rgrc[0].right = -31840;
    params.rgrc[0].bottom = -31972;
    SendMessage(hwnd, WM_NCCALCSIZE, TRUE, (LPARAM)&params);
    CHECK_INT(params.rgrc[0].left, -32000);
    CHECK_INT(params.rgrc[0].top, -32000);

    /* Proposed maximized monitor rect must resolve to the monitor's work area */
    SDL_zero(params);
    params.rgrc[0] = minfo.rcMonitor;
    SendMessage(hwnd, WM_NCCALCSIZE, TRUE, (LPARAM)&params);
    CHECK_INT(params.rgrc[0].left, minfo.rcWork.left);
    CHECK_INT(params.rgrc[0].top, minfo.rcWork.top);
    CHECK_INT(params.rgrc[0].right, minfo.rcWork.right);
    CHECK_INT(params.rgrc[0].bottom, minfo.rcWork.bottom);

    SetWindowLongPtr(hwnd, GWL_STYLE, orig_style);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "maximum_size", maximum_size },
    { "erase_background_gdi_objects", erase_background_gdi_objects },
    { "popup_menu_loses_focus", popup_menu_loses_focus },
    { "borderless_maximize_minmaxinfo", borderless_maximize_minmaxinfo },
    { "borderless_nccalcsize_maximize", borderless_nccalcsize_maximize },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
