/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the windows of the Windows video driver. They are real, but nobody sees them. */

#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"

/* The tests must not change the video mode of a real display. */
static BOOL WINAPI FakeEnumDisplaySettingsW(LPCWSTR device, DWORD index, DEVMODEW *mode);
static LONG WINAPI FakeChangeDisplaySettingsExW(LPCWSTR device, DEVMODEW *mode, HWND hwnd, DWORD flags, LPVOID param);
#undef EnumDisplaySettingsW
#undef ChangeDisplaySettingsExW
#define EnumDisplaySettingsW FakeEnumDisplaySettingsW
#define ChangeDisplaySettingsExW FakeChangeDisplaySettingsExW

#include "../../../src/video/windows/SDL_windowsmodes.c"

#include "regression.h"

/* All displays have the same modes. The first one is the mode of the desktop, and only one display can be in another mode. */
static const SIZE fake_modes[] = { { 1024, 768 }, { 800, 600 }, { 640, 480 } };
static WCHAR changed_display[32];
static int changed_mode;

static int GetFakeMode(LPCWSTR device)
{
    return SDL_wcscmp(device, changed_display) == 0 ? changed_mode : 0;
}

static BOOL WINAPI FakeEnumDisplaySettingsW(LPCWSTR device, DWORD index, DEVMODEW *mode)
{
    if (index == ENUM_CURRENT_SETTINGS) {
        index = (DWORD)GetFakeMode(device);
    }
    if (index >= SDL_arraysize(fake_modes)) {
        return FALSE;
    }
    mode->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION;
    mode->dmPelsWidth = (DWORD)fake_modes[index].cx;
    mode->dmPelsHeight = (DWORD)fake_modes[index].cy;
    mode->dmBitsPerPel = 32;
    mode->dmDisplayFrequency = 60;
    mode->dmDisplayFlags = 0;
    mode->dmDisplayOrientation = DMDO_DEFAULT;
    return TRUE;
}

static LONG WINAPI FakeChangeDisplaySettingsExW(LPCWSTR device, DEVMODEW *mode, HWND hwnd, DWORD flags, LPVOID param)
{
    int i = 0;

    if (mode) {
        while (i < (int)SDL_arraysize(fake_modes) && (fake_modes[i].cx != (LONG)mode->dmPelsWidth || fake_modes[i].cy != (LONG)mode->dmPelsHeight)) {
            ++i;
        }
        if (i == (int)SDL_arraysize(fake_modes)) {
            return DISP_CHANGE_BADMODE;
        }
    }
    CHECK(!changed_mode || SDL_wcscmp(device, changed_display) == 0);
    SDL_wcslcpy(changed_display, device, SDL_arraysize(changed_display));
    changed_mode = i;
    return DISP_CHANGE_SUCCESSFUL;
}

/* A window station has its own desktops, input focus and clipboard. Only the one of the user is ever shown. */
static void UseHiddenDesktop(void)
{
    HWINSTA station = CreateWindowStationW(NULL, 0, WINSTA_ALL_ACCESS, NULL);
    HDESK desktop;

    if (!station || !SetProcessWindowStation(station)) {
        SKIP("can't create a window station");
    }
    desktop = CreateDesktopW(L"Default", NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!desktop || !SetThreadDesktop(desktop)) {
        SKIP("can't create a desktop");
    }
}

static SDL_VideoDevice *InitVideo(void)
{
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE));
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("the Windows video driver isn't available");
    }
    return SDL_GetVideoDevice();
}

/* Keeps the memory of the video device, to see if it's still used. */
static void (*original_free_device)(SDL_VideoDevice *device);
static bool device_freed;

static void FreeDeviceHook(SDL_VideoDevice *device)
{
    device_freed = true;
}

static void nolegacy_hint_after_quit(void)
{
    SDL_VideoDevice *video;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    video = InitVideo();
    original_free_device = video->free;
    video->free = FreeDeviceHook;

    CHECK(!video->internal->raw_mouse_flag_nolegacy);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "1"));
    CHECK(video->internal->raw_mouse_flag_nolegacy);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "0"));
    CHECK(!video->internal->raw_mouse_flag_nolegacy);

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    REQUIRE(device_freed);
    REQUIRE(SDL_SetHint(SDL_HINT_WINDOWS_RAW_MOUSE_NOLEGACY, "1"));
    CHECK(!video->internal->raw_mouse_flag_nolegacy);

    original_free_device(video);
    SDL_Quit();
}

static SDL_Window *TryCreateWindow(SDL_WindowFlags flags, SDL_Window *parent)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Window *window;

    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, (Sint64)flags));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 200));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 100));
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_PARENT_POINTER, parent));
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    return window;
}

static SDL_Window *CreateTestWindow(SDL_WindowFlags flags, SDL_Window *parent)
{
    SDL_Window *window = TryCreateWindow(flags, parent);
    REQUIRE(window != NULL);
    return window;
}

static BOOL CALLBACK CountSDLWindow(HWND hwnd, LPARAM lParam)
{
    WCHAR name[32];

    if (GetClassNameW(hwnd, name, SDL_arraysize(name)) && SDL_wcscmp(name, L"SDL_app") == 0) {
        ++*(int *)lParam;
    }
    return TRUE;
}

/* The number of windows that Windows knows of, including those that SDL only uses internally. */
static int CountNativeWindows(void)
{
    int count = 0;
    EnumThreadWindows(GetCurrentThreadId(), CountSDLWindow, (LPARAM)&count);
    return count;
}

/* IsWindowVisible() also looks at the desktop, and that isn't visible here. */
static bool IsWindowShown(HWND hwnd)
{
    return (GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
}

static void utility_window_with_parent(void)
{
    SDL_Window *parent, *utility;
    HWND owner;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    InitVideo();
    parent = CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);
    CHECK_INT(CountNativeWindows(), 1);

    /* Without a parent, it belongs to a window that nobody sees */
    utility = CreateTestWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, NULL);
    owner = GetWindow(utility->internal->hwnd, GW_OWNER);
    CHECK(owner != NULL && owner != parent->internal->hwnd && !IsWindowShown(owner));
    CHECK_INT(CountNativeWindows(), 3);
    SDL_DestroyWindow(utility);
    CHECK_INT(CountNativeWindows(), 1);

    utility = CreateTestWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, parent);
    CHECK(SDL_GetWindowParent(utility) == parent);
    CHECK(GetWindow(utility->internal->hwnd, GW_OWNER) == parent->internal->hwnd);
    SDL_DestroyWindow(utility);
    CHECK_INT(CountNativeWindows(), 1);
    CHECK(IsWindow(parent->internal->hwnd));

    /* A window that is left would keep the window class in use, and new windows couldn't be created */
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    CHECK_INT(CountNativeWindows(), 0);
    InitVideo();
    CHECK(TryCreateWindow(SDL_WINDOW_HIDDEN, NULL) != NULL);

    SDL_Quit();
}

/* Lets the allocation of the driver's data for a window fail. */
static SDL_calloc_func original_calloc;
static bool fail_window_data;

static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    if (fail_window_data && nmemb * size == sizeof(SDL_WindowData)) {
        fail_window_data = false;
        return NULL;
    }
    return original_calloc(nmemb, size);
}

static void InstallFailingCalloc(void)
{
    SDL_malloc_func malloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;

    SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, FailingCalloc, realloc_func, free_func));
}

static void failed_child_window(void)
{
    static const SDL_WindowFlags flags[] = { 0, SDL_WINDOW_MODAL, SDL_WINDOW_UTILITY, SDL_WINDOW_TOOLTIP, SDL_WINDOW_POPUP_MENU };
    SDL_Window *parent;
    HWND parent_hwnd;

    InitVideo();
    InstallFailingCalloc();
    parent = CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);
    parent_hwnd = parent->internal->hwnd;

    for (int i = 0; i < (int)SDL_arraysize(flags); ++i) {
        fail_window_data = true;
        CHECK(TryCreateWindow(flags[i] | SDL_WINDOW_HIDDEN, parent) == NULL);
        CHECK(!fail_window_data);
        CHECK(IsWindow(parent_hwnd));
        CHECK_INT(CountNativeWindows(), 1);
    }

    /* The hidden owner of such a window is only there for this window */
    fail_window_data = true;
    CHECK(TryCreateWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, NULL) == NULL);
    CHECK(!fail_window_data);
    CHECK_INT(CountNativeWindows(), 1);

    CHECK(TryCreateWindow(SDL_WINDOW_HIDDEN, parent) != NULL);
    SDL_Quit();
}

/* A hook that doesn't let Windows create a window. */
static int native_windows_until_failure;

static LRESULT CALLBACK FailCreateWindow(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HCBT_CREATEWND && --native_windows_until_failure == 0) {
        return 1;
    }
    return CallNextHookEx(NULL, code, wParam, lParam);
}

static void failed_utility_window(void)
{
    HHOOK hook;

    InitVideo();
    CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);
    hook = SetWindowsHookExW(WH_CBT, FailCreateWindow, NULL, GetCurrentThreadId());
    REQUIRE(hook != NULL);

    /* The first window is the hidden owner */
    native_windows_until_failure = 2;
    CHECK(TryCreateWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, NULL) == NULL);
    CHECK_INT(native_windows_until_failure, 0);
    CHECK_INT(CountNativeWindows(), 1);

    /* A real parent stays */
    native_windows_until_failure = 1;
    CHECK(TryCreateWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, SDL_GetVideoDevice()->windows) == NULL);
    CHECK_INT(native_windows_until_failure, 0);
    CHECK_INT(CountNativeWindows(), 1);

    UnhookWindowsHookEx(hook);
    SDL_Quit();
}

/* This is what happens if SDL_CreateRenderer() needs a window for another graphics API. */
static void RecreateTestWindow(SDL_Window *window)
{
    const HWND old_hwnd = window->internal->hwnd;

    REQUIRE(SDL_RecreateWindow(window, SDL_GetWindowFlags(window)));
    REQUIRE(window->internal && IsWindow(window->internal->hwnd));
    REQUIRE(!IsWindow(old_hwnd));
}

static void recreate_with_children(void)
{
    SDL_Window *parent, *child, *tooltip, *grandchild, *dialog;
    HWND child_hwnd, tooltip_hwnd, grandchild_hwnd;
    RECT rect;

    InitVideo();
    InstallFailingCalloc();
    parent = CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);
    child = CreateTestWindow(SDL_WINDOW_HIDDEN, parent);
    child_hwnd = child->internal->hwnd;
    tooltip = CreateTestWindow(SDL_WINDOW_TOOLTIP | SDL_WINDOW_HIDDEN, parent);
    tooltip_hwnd = tooltip->internal->hwnd;
    grandchild = CreateTestWindow(SDL_WINDOW_HIDDEN, child);
    grandchild_hwnd = grandchild->internal->hwnd;

    RecreateTestWindow(parent);
    REQUIRE(IsWindow(child_hwnd));
    REQUIRE(IsWindow(tooltip_hwnd));
    REQUIRE(IsWindow(grandchild_hwnd));
    CHECK(GetWindow(child_hwnd, GW_OWNER) == parent->internal->hwnd);
    CHECK(GetWindow(tooltip_hwnd, GW_OWNER) == parent->internal->hwnd);
    CHECK(GetWindow(grandchild_hwnd, GW_OWNER) == child_hwnd);

    /* The child is still the same window for SDL */
    CHECK(child->internal && child->internal->hwnd == child_hwnd);
    CHECK(SDL_GetWindowParent(child) == parent);
    CHECK(SDL_SetWindowSize(child, 150, 120));
    CHECK(GetClientRect(child_hwnd, &rect));
    CHECK_INT(rect.right, 150);
    CHECK_INT(rect.bottom, 120);

    /* The parent comes back later if it can't be created at first */
    fail_window_data = true;
    CHECK(!SDL_RecreateWindow(parent, SDL_GetWindowFlags(parent)));
    CHECK(!fail_window_data);
    REQUIRE(IsWindow(child_hwnd));
    REQUIRE(IsWindow(tooltip_hwnd));
    REQUIRE(SDL_RecreateWindow(parent, SDL_GetWindowFlags(parent)));
    CHECK(GetWindow(child_hwnd, GW_OWNER) == parent->internal->hwnd);
    CHECK(GetWindow(tooltip_hwnd, GW_OWNER) == parent->internal->hwnd);

    /* Everything that was visible is shown again */
    CHECK(SDL_ShowWindow(parent));
    CHECK(SDL_ShowWindow(child));
    dialog = CreateTestWindow(SDL_WINDOW_MODAL, parent);
    CHECK(!IsWindowEnabled(parent->internal->hwnd));
    RecreateTestWindow(parent);
    CHECK(IsWindowShown(parent->internal->hwnd));
    CHECK(IsWindowShown(child_hwnd));
    CHECK(!IsWindowShown(tooltip_hwnd));
    CHECK(IsWindowShown(dialog->internal->hwnd));
    CHECK(!IsWindowEnabled(parent->internal->hwnd));

    SDL_DestroyWindow(parent);
    CHECK_INT(CountNativeWindows(), 0);
    SDL_Quit();
}

/* The part of the window that isn't transparent to the mouse, or ERROR if that is all of it. */
static int GetWindowRegion(SDL_Window *window, RECT *rect)
{
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    int type;

    REQUIRE(region != NULL);
    type = GetWindowRgn(window->internal->hwnd, region);
    SetRect(rect, -1, -1, -1, -1);
    if (type != ERROR) {
        GetRgnBox(region, rect);
    }
    DeleteObject(region);
    return type;
}

/* A shape with the size of the test windows, where only this part is opaque. */
static void SetTestWindowShape(SDL_Window *window, int x, int y, int w, int h)
{
    SDL_Surface *shape = SDL_CreateSurface(200, 100, SDL_PIXELFORMAT_ARGB8888);
    const SDL_Rect rect = { x, y, w, h };

    REQUIRE(shape != NULL);
    REQUIRE(SDL_FillSurfaceRect(shape, NULL, 0));
    REQUIRE(SDL_FillSurfaceRect(shape, &rect, 0xffffffff));
    REQUIRE(SDL_SetWindowShape(window, shape));
    SDL_DestroySurface(shape);
}

static void CheckWindowRegion(SDL_Window *window, int x, int y, int w, int h)
{
    RECT rect;

    CHECK_INT(GetWindowRegion(window, &rect), SIMPLEREGION);
    CHECK_INT(rect.left, x);
    CHECK_INT(rect.top, y);
    CHECK_INT(rect.right, x + w);
    CHECK_INT(rect.bottom, y + h);
}

static void recreate_with_shape(void)
{
    SDL_Window *window;
    RECT rect;

    InitVideo();
    window = CreateTestWindow(SDL_WINDOW_TRANSPARENT | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIDDEN, NULL);
    CHECK_INT(GetWindowRegion(window, &rect), ERROR);
    RecreateTestWindow(window);
    CHECK_INT(GetWindowRegion(window, &rect), ERROR);

    SetTestWindowShape(window, 30, 20, 70, 50);
    CheckWindowRegion(window, 30, 20, 70, 50);
    RecreateTestWindow(window);
    CheckWindowRegion(window, 30, 20, 70, 50);

    /* The shape is stretched to the size of the window */
    CHECK(SDL_SetWindowSize(window, 400, 200));
    CHECK_INT(GetWindowRegion(window, &rect), SIMPLEREGION);
    CHECK(SDL_ShowWindow(window));
    RecreateTestWindow(window);
    CHECK_INT(GetWindowRegion(window, &rect), SIMPLEREGION);
    CHECK(SDL_abs((int)rect.left - 60) <= 2 && SDL_abs((int)rect.top - 40) <= 2);
    CHECK(SDL_abs((int)rect.right - 200) <= 2 && SDL_abs((int)rect.bottom - 140) <= 2);

    CHECK(SDL_SetWindowShape(window, NULL));
    RecreateTestWindow(window);
    CHECK_INT(GetWindowRegion(window, &rect), ERROR);

    SDL_Quit();
}

static void transparent_shape(void)
{
    SDL_Window *window;
    RECT rect;

    InitVideo();
    window = CreateTestWindow(SDL_WINDOW_TRANSPARENT | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIDDEN, NULL);

    SetTestWindowShape(window, 199, 99, 1, 1);
    CheckWindowRegion(window, 199, 99, 1, 1);

    SetTestWindowShape(window, 0, 0, 0, 0);
    CHECK_INT(GetWindowRegion(window, &rect), NULLREGION);

    /* This is how to remove the shape */
    CHECK(SDL_SetWindowShape(window, NULL));
    CHECK_INT(GetWindowRegion(window, &rect), ERROR);

    SDL_Quit();
}

static void EnterTestFullscreen(SDL_Window *window, SDL_DisplayID display)
{
    SDL_DisplayMode mode;

    REQUIRE(SDL_GetClosestFullscreenDisplayMode(display, 640, 480, 0.0f, false, &mode));
    REQUIRE(mode.w == 640 && mode.h == 480);
    REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
    REQUIRE(fake_modes[changed_mode].cx == 640);
}

static void CheckDisplayMode(SDL_DisplayID display, int width)
{
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);

    REQUIRE(mode != NULL);
    CHECK_INT(mode->w, width);
    CHECK_INT(fake_modes[changed_mode].cx, width);

    mode = SDL_GetDesktopDisplayMode(display);
    REQUIRE(mode != NULL);
    CHECK_INT(mode->w, 1024);
}

static void display_change_in_fullscreen(void)
{
    SDL_Window *window;
    SDL_DisplayID display;

    InitVideo();
    window = CreateTestWindow(0, NULL);
    display = SDL_GetDisplayForWindow(window);
    if (SDL_GetDesktopDisplayMode(display)->w != 1024) {
        SKIP("the display is too small");
    }
    CheckDisplayMode(display, 1024);

    EnterTestFullscreen(window, display);
    CheckDisplayMode(display, 640);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CheckDisplayMode(display, 1024);

    /* A new window makes SDL look for new displays */
    EnterTestFullscreen(window, display);
    CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);
    CheckDisplayMode(display, 640);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CheckDisplayMode(display, 1024);

    /* Windows tells all windows when a mode has changed or a display was unplugged */
    EnterTestFullscreen(window, display);
    SendMessageW(window->internal->hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(640, 480));
    CheckDisplayMode(display, 640);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CheckDisplayMode(display, 1024);

    /* A fullscreen window that uses the mode of the desktop also gets a new one */
    CHECK(SDL_SetWindowFullscreenMode(window, NULL));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CheckDisplayMode(display, 1024);
    changed_mode = 1;
    SendMessageW(window->internal->hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(800, 600));
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->w, 800);
    CHECK_INT(SDL_GetDesktopDisplayMode(display)->w, 800);

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "nolegacy_hint_after_quit", nolegacy_hint_after_quit },
    { "utility_window_with_parent", utility_window_with_parent },
    { "failed_child_window", failed_child_window },
    { "failed_utility_window", failed_utility_window },
    { "recreate_with_children", recreate_with_children },
    { "recreate_with_shape", recreate_with_shape },
    { "transparent_shape", transparent_shape },
    { "display_change_in_fullscreen", display_change_in_fullscreen },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    UseHiddenDesktop();
    return RunRegressionCases(argc, argv, cases);
}
