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
#include "video/SDL_sysvideo.h"
#include "video/windows/SDL_windowsvideo.h"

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

static POINTER_INPUT_TYPE mock_pointer_type = PT_PEN;
static BOOL mock_get_pointer_type_ok = TRUE;
static RECT mock_tablet_bounds = { 0, 0, 0, 0 };
static RECT mock_tablet_mapping = { 0, 0, 1920, 1080 };

static BOOL WINAPI MockGetPointerType(UINT32 pointerId, POINTER_INPUT_TYPE *pointerType)
{
    (void)pointerId;
    if (!mock_get_pointer_type_ok) {
        return FALSE;
    }
    *pointerType = mock_pointer_type;
    return TRUE;
}

static BOOL WINAPI MockGetPointerPenInfo(UINT32 pointerId, POINTER_PEN_INFO *penInfo)
{
    SDL_zero(*penInfo);
    penInfo->pointerInfo.pointerId = pointerId;
    penInfo->pointerInfo.pointerType = PT_PEN;
    penInfo->pointerInfo.ptHimetricLocationRaw.x = 500;
    penInfo->pointerInfo.ptHimetricLocationRaw.y = 250;
    penInfo->penMask = PEN_MASK_PRESSURE;
    penInfo->pressure = 512;
    return TRUE;
}

static BOOL WINAPI MockGetPointerDeviceRects(HANDLE device, RECT *pointerDeviceRect, RECT *displayRect)
{
    (void)device;
    *pointerDeviceRect = mock_tablet_bounds;
    *displayRect = mock_tablet_mapping;
    return TRUE;
}

static void pointer_pen_and_mouse_handling(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(0, &window);
    SDL_VideoDevice *videodev = SDL_GetVideoDevice();
    SDL_VideoData *videodata = videodev->internal;
    SDL_WindowData *windata = window->internal;
    BOOL (WINAPI *orig_GetPointerType)(UINT32, POINTER_INPUT_TYPE *) = videodata->GetPointerType;
    BOOL (WINAPI *orig_GetPointerPenInfo)(UINT32, POINTER_PEN_INFO *) = videodata->GetPointerPenInfo;
    BOOL (WINAPI *orig_GetPointerDeviceRects)(HANDLE, RECT *, RECT *) = videodata->GetPointerDeviceRects;
    SDL_Event event;
    bool got_prox_in = false;
    bool got_motion = false;
    bool got_prox_out = false;
    float motion_x = 0.0f, motion_y = 0.0f;

    videodata->GetPointerType = MockGetPointerType;
    videodata->GetPointerPenInfo = MockGetPointerPenInfo;
    videodata->GetPointerDeviceRects = MockGetPointerDeviceRects;

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* 1. PT_MOUSE WM_POINTERUPDATE must record last_pointer_update without swallowing DefWindowProc */
    mock_get_pointer_type_ok = TRUE;
    mock_pointer_type = PT_MOUSE;
    windata->last_pointer_update = (LPARAM)-1;
    SendMessage(hwnd, WM_POINTERUPDATE, MAKEWPARAM(7, 0), MAKELPARAM(42, 84));
    CHECK(windata->last_pointer_update == MAKELPARAM(42, 84));

    /* 2. PT_PEN WM_POINTERDOWN without prior WM_POINTERENTER registers the pen,
          and zero-sized tablet_bounds must fall back cleanly instead of dividing by zero (NaN/Inf). */
    mock_pointer_type = PT_PEN;
    SDL_zero(mock_tablet_bounds);
    CHECK_INT((int)SendMessage(hwnd, WM_POINTERDOWN, MAKEWPARAM(11, POINTER_MESSAGE_FLAG_INCONTACT | POINTER_MESSAGE_FLAG_FIRSTBUTTON), MAKELPARAM(100, 120)), 0);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_PROXIMITY_IN) {
            got_prox_in = true;
        } else if (event.type == SDL_EVENT_PEN_MOTION) {
            got_motion = true;
            motion_x = event.pmotion.x;
            motion_y = event.pmotion.y;
        }
    }
    CHECK(got_prox_in);
    CHECK(got_motion);
    CHECK(!SDL_isnan(motion_x) && !SDL_isinf(motion_x));
    CHECK(!SDL_isnan(motion_y) && !SDL_isinf(motion_y));

    /* 3. Non-zero tablet_bounds with non-zero origin must map accurately */
    mock_tablet_bounds.left = 100;
    mock_tablet_bounds.top = 50;
    mock_tablet_bounds.right = 1100;
    mock_tablet_bounds.bottom = 550;
    got_motion = false;
    CHECK_INT((int)SendMessage(hwnd, WM_POINTERUPDATE, MAKEWPARAM(11, POINTER_MESSAGE_FLAG_INCONTACT | POINTER_MESSAGE_FLAG_FIRSTBUTTON), MAKELPARAM(100, 120)), 0);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_MOTION) {
            got_motion = true;
            motion_x = event.pmotion.x;
            motion_y = event.pmotion.y;
        }
    }
    CHECK(got_motion);
    CHECK(!SDL_isnan(motion_x) && !SDL_isinf(motion_x));
    CHECK(!SDL_isnan(motion_y) && !SDL_isinf(motion_y));

    /* 4. WM_POINTERCAPTURECHANGED when GetPointerType fails for invalidated pointer ID must still send proximity-out */
    mock_get_pointer_type_ok = FALSE;
    CHECK_INT((int)SendMessage(hwnd, WM_POINTERCAPTURECHANGED, MAKEWPARAM(11, 0), 0), 0);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_PEN_PROXIMITY_OUT) {
            got_prox_out = true;
        }
    }
    CHECK(got_prox_out);
    CHECK_INT((int)windata->pointer_pen_id, 0);

    videodata->GetPointerType = orig_GetPointerType;
    videodata->GetPointerPenInfo = orig_GetPointerPenInfo;
    videodata->GetPointerDeviceRects = orig_GetPointerDeviceRects;

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void keyboard_focus_resync_nonzero_windowid(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(0, &window);
    SDL_WindowID win_id = SDL_GetWindowID(window);
    SDL_Event event;
    bool got_keydown = false;
    bool got_keyup = false;
    LPARAM lparam_a = (LPARAM)(MapVirtualKey('A', MAPVK_VK_TO_VSC) << 16) | 1;

    REQUIRE(win_id != 0);

    /* A hidden window without OS focus must not steal focus on synthetic WM_KEYDOWN (e.g., raw input embedded windows). */
    SDL_SetKeyboardFocus(NULL);
    SendMessage(hwnd, WM_KEYDOWN, 'A', lparam_a);
    CHECK(SDL_GetKeyboardFocus() == NULL);
    SendMessage(hwnd, WM_KEYUP, 'A', lparam_a | (LPARAM)0xC0000000);

    /* Simulate a visible window whose SDL keyboard focus was lost while Windows still dispatches WM_KEYDOWN to its HWND. */
    window->flags &= ~SDL_WINDOW_HIDDEN;
    SDL_SetKeyboardFocus(NULL);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SendMessage(hwnd, WM_KEYDOWN, 'A', lparam_a);
    CHECK(SDL_GetKeyboardFocus() == window);
    SendMessage(hwnd, WM_KEYUP, 'A', lparam_a | (LPARAM)0xC0000000);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_A) {
            got_keydown = true;
            CHECK_INT((int)event.key.windowID, (int)win_id);
        } else if (event.type == SDL_EVENT_KEY_UP && event.key.scancode == SDL_SCANCODE_A) {
            got_keyup = true;
            CHECK_INT((int)event.key.windowID, (int)win_id);
        }
    }
    CHECK(got_keydown);
    CHECK(got_keyup);

    /* A non-focusable window must not steal keyboard focus on synthetic WM_KEYDOWN. */
    SDL_SetKeyboardFocus(NULL);
    window->flags |= SDL_WINDOW_NOT_FOCUSABLE;
    SendMessage(hwnd, WM_KEYDOWN, 'A', lparam_a);
    CHECK(SDL_GetKeyboardFocus() == NULL);
    SendMessage(hwnd, WM_KEYUP, 'A', lparam_a | (LPARAM)0xC0000000);
    window->flags &= ~SDL_WINDOW_NOT_FOCUSABLE;
    window->flags |= SDL_WINDOW_HIDDEN;

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static SDL_HitTestResult SDLCALL BorderlessResizeHitTest(SDL_Window *win, const SDL_Point *pt, void *data)
{
    (void)win;
    (void)pt;
    (void)data;
    return SDL_HITTEST_RESIZE_RIGHT;
}

static SDL_HitTestResult SDLCALL ReturnHitRegion(SDL_Window *window, const SDL_Point *point, void *userdata)
{
    return *(const SDL_HitTestResult *)userdata;
}

static void transparent_hit_region(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE, &window);
    SDL_HitTestResult result = SDL_HITTEST_NORMAL;
    POINT pt = { 10, 10 };
    LPARAM location;

    REQUIRE(ClientToScreen(hwnd, &pt));
    location = MAKELPARAM(pt.x, pt.y);
    REQUIRE(SDL_SetWindowHitTest(window, ReturnHitRegion, &result));
    CHECK_INT(SendMessage(hwnd, WM_NCHITTEST, 0, location), HTCLIENT);
    result = SDL_HITTEST_TRANSPARENT;
    CHECK_INT(SendMessage(hwnd, WM_NCHITTEST, 0, location), HTTRANSPARENT);
    result = SDL_HITTEST_RESIZE_LEFT;
    CHECK_INT(SendMessage(hwnd, WM_NCHITTEST, 0, location), HTLEFT);
    result = SDL_HITTEST_DRAGGABLE;
    if (!SDL_GetGlobalMouseState(NULL, NULL)) {
        CHECK_INT(SendMessage(hwnd, WM_NCHITTEST, 0, location), HTCAPTION);
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void borderless_resize_modal_with_text_input(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE, &window);
    SDL_WindowData *data = window->internal;
    SDL_Event event;
    int exposed = 0;

    REQUIRE(data != NULL);
    CHECK(SDL_SetWindowHitTest(window, BorderlessResizeHitTest, NULL));
    CHECK(SDL_StartTextInput(window));
    CHECK(SDL_TextInputActive(window));
    CHECK(!data->ime_suspended_for_modal);

    /* Entering modal move/resize must suspend IME association without losing text_input_active */
    SendMessage(hwnd, WM_ENTERSIZEMOVE, 0, 0);
    CHECK_INT(data->in_modal_loop, 1);
    CHECK(SDL_TextInputActive(window));
    CHECK(SDL_IsWindowLiveResizing(window));
    if (data->videodata->ime_initialized) {
        CHECK(data->ime_suspended_for_modal);
    }

    /* Live resize timer updates must still fire while modal resize is active */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SendMessage(hwnd, WM_TIMER, (WPARAM)SDL_IterateMainCallbacks, 0);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_WINDOW_EXPOSED) {
            ++exposed;
        }
    }
    CHECK(exposed >= 1);

    /* Exiting modal move/resize must restore IME state cleanly */
    SendMessage(hwnd, WM_EXITSIZEMOVE, 0, 0);
    CHECK_INT(data->in_modal_loop, 0);
    CHECK(!data->ime_suspended_for_modal);
    CHECK(SDL_TextInputActive(window));
    CHECK(!SDL_IsWindowLiveResizing(window));

    /* Extra unmatched WM_EXITSIZEMOVE must not underflow in_modal_loop */
    SendMessage(hwnd, WM_EXITSIZEMOVE, 0, 0);
    CHECK_INT(data->in_modal_loop, 0);

    CHECK(SDL_StopTextInput(window));
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static WNDPROC g_prev_contextmenu_wndproc = NULL;
static int g_wm_contextmenu_count = 0;

static LRESULT CALLBACK ContextMenuCaptureWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_CONTEXTMENU) {
        ++g_wm_contextmenu_count;
        return 0;
    }
    return CallWindowProc(g_prev_contextmenu_wndproc, hwnd, msg, wParam, lParam);
}

static void captured_rbuttonup_outside_client_no_context_menu(void)
{
    SDL_Window *window;
    HWND hwnd = CreateHiddenWindow(0, &window);

    g_wm_contextmenu_count = 0;
    g_prev_contextmenu_wndproc = (WNDPROC)SetWindowLongPtr(hwnd, GWLP_WNDPROC, (LONG_PTR)ContextMenuCaptureWndProc);
    REQUIRE(g_prev_contextmenu_wndproc != NULL);

    /* Right-button release outside the client area while captured must not fall through
     * to DefWindowProc() and synthesize WM_CONTEXTMENU (system menu). */
    SetCapture(hwnd);
    if (GetCapture() == hwnd) {
        SendMessage(hwnd, WM_RBUTTONUP, 0, MAKELPARAM(10, -10));
        CHECK_INT(g_wm_contextmenu_count, 0);

        /* Inside the client area still allows normal DefWindowProc() handling. */
        SendMessage(hwnd, WM_RBUTTONUP, 0, MAKELPARAM(10, 10));
        CHECK_INT(g_wm_contextmenu_count, 1);
        ReleaseCapture();
    } else {
        /* Headless session without capture: still verify message path does not crash. */
        SendMessage(hwnd, WM_RBUTTONUP, 0, MAKELPARAM(10, -10));
    }

    SetWindowLongPtr(hwnd, GWLP_WNDPROC, (LONG_PTR)g_prev_contextmenu_wndproc);
    g_prev_contextmenu_wndproc = NULL;
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "maximum_size", maximum_size },
    { "erase_background_gdi_objects", erase_background_gdi_objects },
    { "popup_menu_loses_focus", popup_menu_loses_focus },
    { "borderless_maximize_minmaxinfo", borderless_maximize_minmaxinfo },
    { "borderless_nccalcsize_maximize", borderless_nccalcsize_maximize },
    { "pointer_pen_and_mouse_handling", pointer_pen_and_mouse_handling },
    { "keyboard_focus_resync_nonzero_windowid", keyboard_focus_resync_nonzero_windowid },
    { "transparent_hit_region", transparent_hit_region },
    { "borderless_resize_modal_with_text_input", borderless_resize_modal_with_text_input },
    { "captured_rbuttonup_outside_client_no_context_menu", captured_rbuttonup_outside_client_no_context_menu },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
