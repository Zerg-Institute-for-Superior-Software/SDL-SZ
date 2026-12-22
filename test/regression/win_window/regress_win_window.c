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

#include "video/windows/SDL_windowsvideo.h"

#include "regression.h"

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

static const RegressionCase cases[] = {
    { "nolegacy_hint_after_quit", nolegacy_hint_after_quit },
    { "utility_window_with_parent", utility_window_with_parent },
    { "failed_child_window", failed_child_window },
    { "failed_utility_window", failed_utility_window },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    UseHiddenDesktop();
    return RunRegressionCases(argc, argv, cases);
}
