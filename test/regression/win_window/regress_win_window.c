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
#include <shlobj.h>

/* The tests must not change the video mode of a real display. */
static BOOL WINAPI FakeEnumDisplaySettingsW(LPCWSTR device, DWORD index, DEVMODEW *mode);
static LONG WINAPI FakeChangeDisplaySettingsExW(LPCWSTR device, DEVMODEW *mode, HWND hwnd, DWORD flags, LPVOID param);
#undef EnumDisplaySettingsW
#undef ChangeDisplaySettingsExW
#define EnumDisplaySettingsW FakeEnumDisplaySettingsW
#define ChangeDisplaySettingsExW FakeChangeDisplaySettingsExW
static BOOL WINAPI FakeEnumDisplayMonitors(HDC hdc, LPCRECT rect, MONITORENUMPROC proc, LPARAM param);
#define EnumDisplayMonitors FakeEnumDisplayMonitors

#include "../../../src/video/windows/SDL_windowsmodes.c"
#include "../../../src/events/SDL_keyboard_c.h"

#include "regression.h"

/* All displays have the same modes. The first one is the mode of the desktop, and only one display can be in another mode. */
static const SIZE fake_modes[] = { { 1024, 768 }, { 800, 600 }, { 640, 480 } };
static WCHAR changed_display[32];
static int changed_mode;

/* All displays are unplugged during the next change of a mode, and this window hears about it */
static HWND window_to_notify;
static bool unplugged;

#undef EnumDisplayMonitors
static BOOL WINAPI FakeEnumDisplayMonitors(HDC hdc, LPCRECT rect, MONITORENUMPROC proc, LPARAM param)
{
    return unplugged ? TRUE : EnumDisplayMonitors(hdc, rect, proc, param);
}

static int GetFakeMode(LPCWSTR device)
{
    return SDL_wcscmp(device, changed_display) == 0 ? changed_mode : 0;
}

static BOOL WINAPI FakeEnumDisplaySettingsW(LPCWSTR device, DWORD index, DEVMODEW *mode)
{
    if (index == ENUM_CURRENT_SETTINGS) {
        index = (DWORD)GetFakeMode(device);
    }
    if (unplugged || index >= SDL_arraysize(fake_modes)) {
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
    if (window_to_notify) {
        const HWND window = window_to_notify;

        window_to_notify = NULL;
        unplugged = true;
        SendMessageW(window, WM_DISPLAYCHANGE, 32, MAKELPARAM(fake_modes[0].cx, fake_modes[0].cy));
    }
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

/* Keeps the data of a mode after it was freed, to see whether something is written to it */
#define FREED_BYTE 0xDD

static SDL_free_func original_free;
static void *watched_mode;
static bool watched_mode_freed;

static void SDLCALL WatchedFree(void *mem)
{
    if (mem && mem == watched_mode) {
        SDL_memset(mem, FREED_BYTE, sizeof(SDL_DisplayModeData));
        watched_mode_freed = true;
        return;
    }
    original_free(mem);
}

static bool FreedModeWasChanged(void)
{
    const Uint8 *bytes = (const Uint8 *)watched_mode;
    bool changed = false;

    REQUIRE(watched_mode_freed);
    for (size_t i = 0; i < sizeof(SDL_DisplayModeData); ++i) {
        if (bytes[i] != FREED_BYTE) {
            changed = true;
        }
    }
    watched_mode_freed = false;
    original_free(watched_mode);
    watched_mode = NULL;
    return changed;
}

/* The display of a window is unplugged while the window enters or leaves fullscreen. */
static void remove_display_while_changing_mode(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchedFree));

    for (int i = 0; i < 2; ++i) {
        const bool enter = (i == 0);
        const SDL_DisplayMode *mode;
        SDL_DisplayID display;
        SDL_Window *window;

        InitVideo();
        window = CreateTestWindow(0, NULL);
        display = SDL_GetDisplayForWindow(window);
        EnterTestFullscreen(window, display);
        if (enter) {
            REQUIRE(SDL_SetWindowFullscreen(window, false));
        }
        CheckDisplayMode(display, enter ? 1024 : 640);

        /* The mode that is set now */
        mode = enter ? SDL_GetWindowFullscreenMode(window) : SDL_GetDesktopDisplayMode(display);
        REQUIRE(mode != NULL && mode->internal != NULL);
        watched_mode = mode->internal;

        window_to_notify = window->internal->hwnd;
        CHECK(SDL_SetWindowFullscreen(window, enter) == !enter);
        CHECK(window_to_notify == NULL);
        CHECK(!FreedModeWasChanged());
        CHECK(SDL_GetDisplayName(display) == NULL);
        CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));

        SDL_Quit();
        unplugged = false;
        changed_mode = 0;
    }
}

/* What another program drags onto a window: one block of global memory in one format. */
typedef struct FakeDataObject
{
    IDataObjectVtbl *lpVtbl;
    CLIPFORMAT format;
    HGLOBAL global;
    IEnumFORMATETC *formats;
} FakeDataObject;

static HRESULT STDMETHODCALLTYPE DataObject_QueryInterface(IDataObject *self, REFIID iid, void **object)
{
    *object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE DataObject_AddRef(IDataObject *self)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE DataObject_Release(IDataObject *self)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE DataObject_QueryGetData(IDataObject *self, FORMATETC *format)
{
    const FakeDataObject *data = (const FakeDataObject *)self;
    return (format->cfFormat == data->format && (format->tymed & TYMED_HGLOBAL)) ? S_OK : DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE DataObject_GetData(IDataObject *self, FORMATETC *format, STGMEDIUM *medium)
{
    FakeDataObject *data = (FakeDataObject *)self;

    SDL_zerop(medium);
    if (DataObject_QueryGetData(self, format) != S_OK) {
        return DV_E_FORMATETC;
    }
    /* The receiver frees it */
    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = data->global;
    data->global = NULL;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DataObject_GetDataHere(IDataObject *self, FORMATETC *format, STGMEDIUM *medium)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE DataObject_GetCanonicalFormatEtc(IDataObject *self, FORMATETC *format, FORMATETC *result)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE DataObject_SetData(IDataObject *self, FORMATETC *format, STGMEDIUM *medium, BOOL release)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE DataObject_EnumFormatEtc(IDataObject *self, DWORD direction, IEnumFORMATETC **result)
{
    FakeDataObject *data = (FakeDataObject *)self;

    /* The receiver releases it */
    *result = data->formats;
    data->formats = NULL;
    return *result ? S_OK : E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE DataObject_DAdvise(IDataObject *self, FORMATETC *format, DWORD flags, IAdviseSink *sink, DWORD *connection)
{
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE DataObject_DUnadvise(IDataObject *self, DWORD connection)
{
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE DataObject_EnumDAdvise(IDataObject *self, IEnumSTATDATA **result)
{
    return OLE_E_ADVISENOTSUPPORTED;
}

static IDataObjectVtbl data_object_vtbl = {
    DataObject_QueryInterface,
    DataObject_AddRef,
    DataObject_Release,
    DataObject_GetData,
    DataObject_GetDataHere,
    DataObject_QueryGetData,
    DataObject_GetCanonicalFormatEtc,
    DataObject_SetData,
    DataObject_EnumFormatEtc,
    DataObject_DAdvise,
    DataObject_DUnadvise,
    DataObject_EnumDAdvise
};

static SDL_Window *CreateDropWindow(void)
{
    SDL_Window *window = CreateTestWindow(SDL_WINDOW_HIDDEN, NULL);

    if (!window->internal->drop_target) {
        SKIP("OLE isn't available");
    }
    return window;
}

/* OLE does this when the user releases the mouse button. */
static void DropGlobalWithFormats(SDL_Window *window, UINT format, HGLOBAL global, IEnumFORMATETC *formats)
{
    IDropTarget *target = (IDropTarget *)window->internal->drop_target;
    const POINTL point = { 10, 10 };
    DWORD effect = DROPEFFECT_COPY;
    FakeDataObject data;

    data.lpVtbl = &data_object_vtbl;
    data.format = (CLIPFORMAT)format;
    data.global = global;
    data.formats = formats;
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(target->lpVtbl->Drop(target, (IDataObject *)&data, 0, point, &effect) == S_OK);
    CHECK_INT(effect, DROPEFFECT_COPY);
    CHECK(data.global == NULL);
}

static void DropGlobal(SDL_Window *window, UINT format, HGLOBAL global)
{
    DropGlobalWithFormats(window, format, global, NULL);
}

static void CheckDroppedText(const char *expected)
{
    SDL_Event event;

    if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_DROP_TEXT, SDL_EVENT_DROP_TEXT) == 1) {
        if (SDL_strcmp(event.drop.data, expected) != 0) {
            printf("dropped \"%s\" instead of \"%s\"\n", event.drop.data, expected);
        }
        CHECK(SDL_strcmp(event.drop.data, expected) == 0);
    } else {
        CHECK(!"no text was dropped");
    }
}

static void CheckDropEnd(void)
{
    CHECK_INT(SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_DROP_TEXT, SDL_EVENT_DROP_TEXT), 0);
    CHECK_INT(SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_DROP_COMPLETE, SDL_EVENT_DROP_COMPLETE), 1);
}

static HGLOBAL CreateGlobal(const void *data, size_t size)
{
    HGLOBAL global = GlobalAlloc(GMEM_FIXED, size);

    REQUIRE(global != NULL);
    SDL_memcpy(global, data, size);
    return global;
}

/* A long line and then "END". Without the last bytes the line isn't terminated, but "END" is still
   in the memory after the block. That needs a big block, because Windows moves a small one. */
#define LONG_LINE 20000

static HGLOBAL CreateLongText(size_t char_size, size_t missing_bytes)
{
    static const char end[] = "END";
    const size_t size = (LONG_LINE + sizeof(end)) * char_size;
    HGLOBAL global = GlobalAlloc(GMEM_FIXED, size);

    REQUIRE(global != NULL);
    for (int i = 0; i < LONG_LINE + (int)sizeof(end); ++i) {
        const char ch = (i < LONG_LINE) ? 'x' : end[i - LONG_LINE];
        if (char_size == sizeof(WCHAR)) {
            ((WCHAR *)global)[i] = (WCHAR)ch;
        } else {
            ((char *)global)[i] = ch;
        }
    }
    if (missing_bytes > 0) {
        HGLOBAL smaller = GlobalReAlloc(global, size - missing_bytes, 0);
        if (!smaller) {
            smaller = CreateGlobal(global, size - missing_bytes);
            GlobalFree(global);
        }
        global = smaller;
    }
    REQUIRE(GlobalSize(global) == size - missing_bytes);
    return global;
}

static void CheckLongText(const char *end)
{
    SDL_Event event;

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_DROP_TEXT, SDL_EVENT_DROP_TEXT) == 1);
    CHECK_INT(SDL_strlen(event.drop.data), LONG_LINE + SDL_strlen(end));
    REQUIRE(SDL_strlen(event.drop.data) >= LONG_LINE);
    CHECK_INT(strspn(event.drop.data, "x"), LONG_LINE);
    CHECK(SDL_strcmp(event.drop.data + LONG_LINE, end) == 0);
    CheckDropEnd();
}

static void drop_unterminated_text(void)
{
    static const WCHAR text[] = L"ab\u20ac\r\ncd\0ef";
    SDL_Window *window;

    InitVideo();
    window = CreateDropWindow();

    DropGlobal(window, CF_UNICODETEXT, CreateGlobal(text, sizeof(text)));
    CheckDroppedText("ab\xe2\x82\xac");
    CheckDroppedText("cd");
    CheckDropEnd();

    DropGlobal(window, CF_UNICODETEXT, CreateLongText(sizeof(WCHAR), 0));
    CheckLongText("END");
    DropGlobal(window, CF_UNICODETEXT, CreateLongText(sizeof(WCHAR), 4 * sizeof(WCHAR)));
    CheckLongText("");
    /* This ends in the middle of the D */
    DropGlobal(window, CF_UNICODETEXT, CreateLongText(sizeof(WCHAR), sizeof(WCHAR) + 1));
    CheckLongText("EN");

    DropGlobal(window, CF_TEXT, CreateLongText(1, 4));
    CheckLongText("");

    SDL_Quit();
}

/* The formats of a data object. The last one is for a certain printer. */
typedef struct FakeFormats
{
    IEnumFORMATETCVtbl *lpVtbl;
    int refcount;
    int position;
    DVTARGETDEVICE *device;
} FakeFormats;

static HRESULT STDMETHODCALLTYPE Formats_QueryInterface(IEnumFORMATETC *self, REFIID iid, void **object)
{
    *object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Formats_AddRef(IEnumFORMATETC *self)
{
    return (ULONG)++((FakeFormats *)self)->refcount;
}

static ULONG STDMETHODCALLTYPE Formats_Release(IEnumFORMATETC *self)
{
    return (ULONG)--((FakeFormats *)self)->refcount;
}

static HRESULT STDMETHODCALLTYPE Formats_Next(IEnumFORMATETC *self, ULONG count, FORMATETC *format, ULONG *fetched)
{
    FakeFormats *formats = (FakeFormats *)self;

    CHECK_INT(formats->refcount, 1);
    REQUIRE(count == 1);
    if (formats->position == 2) {
        return S_FALSE;
    }
    format->cfFormat = formats->position ? CF_ENHMETAFILE : CF_TEXT;
    format->ptd = formats->position ? formats->device : NULL;
    format->dwAspect = formats->position ? DVASPECT_DOCPRINT : DVASPECT_CONTENT;
    format->lindex = -1;
    format->tymed = formats->position ? TYMED_ENHMF : TYMED_HGLOBAL;
    ++formats->position;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Formats_Skip(IEnumFORMATETC *self, ULONG count)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Formats_Reset(IEnumFORMATETC *self)
{
    ((FakeFormats *)self)->position = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Formats_Clone(IEnumFORMATETC *self, IEnumFORMATETC **result)
{
    *result = NULL;
    return E_NOTIMPL;
}

static IEnumFORMATETCVtbl formats_vtbl = {
    Formats_QueryInterface,
    Formats_AddRef,
    Formats_Release,
    Formats_Next,
    Formats_Skip,
    Formats_Reset,
    Formats_Clone
};

/* COM calls this for all memory that is passed between components. */
static void *watched_memory;
static int watched_memory_freed;

static HRESULT STDMETHODCALLTYPE Spy_QueryInterface(IMallocSpy *self, REFIID iid, void **object)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IMallocSpy)) {
        *object = self;
        return S_OK;
    }
    *object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Spy_AddRef(IMallocSpy *self)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Spy_Release(IMallocSpy *self)
{
    return 1;
}

static SIZE_T STDMETHODCALLTYPE Spy_PreAlloc(IMallocSpy *self, SIZE_T size)
{
    return size;
}

static void *STDMETHODCALLTYPE Spy_PostAlloc(IMallocSpy *self, void *actual)
{
    return actual;
}

static void *STDMETHODCALLTYPE Spy_PreFree(IMallocSpy *self, void *request, BOOL spied)
{
    if (request && request == watched_memory) {
        ++watched_memory_freed;
    }
    return request;
}

static void STDMETHODCALLTYPE Spy_PostFree(IMallocSpy *self, BOOL spied)
{
}

static SIZE_T STDMETHODCALLTYPE Spy_PreRealloc(IMallocSpy *self, void *request, SIZE_T size, void **new_request, BOOL spied)
{
    *new_request = request;
    return size;
}

static void *STDMETHODCALLTYPE Spy_PostRealloc(IMallocSpy *self, void *actual, BOOL spied)
{
    return actual;
}

static void *STDMETHODCALLTYPE Spy_PreGetSize(IMallocSpy *self, void *request, BOOL spied)
{
    return request;
}

static SIZE_T STDMETHODCALLTYPE Spy_PostGetSize(IMallocSpy *self, SIZE_T actual, BOOL spied)
{
    return actual;
}

static void *STDMETHODCALLTYPE Spy_PreDidAlloc(IMallocSpy *self, void *request, BOOL spied)
{
    return request;
}

static int STDMETHODCALLTYPE Spy_PostDidAlloc(IMallocSpy *self, void *request, BOOL spied, int actual)
{
    return actual;
}

static void STDMETHODCALLTYPE Spy_PreHeapMinimize(IMallocSpy *self)
{
}

static void STDMETHODCALLTYPE Spy_PostHeapMinimize(IMallocSpy *self)
{
}

static IMallocSpyVtbl spy_vtbl = {
    Spy_QueryInterface,
    Spy_AddRef,
    Spy_Release,
    Spy_PreAlloc,
    Spy_PostAlloc,
    Spy_PreFree,
    Spy_PostFree,
    Spy_PreRealloc,
    Spy_PostRealloc,
    Spy_PreGetSize,
    Spy_PostGetSize,
    Spy_PreDidAlloc,
    Spy_PostDidAlloc,
    Spy_PreHeapMinimize,
    Spy_PostHeapMinimize
};

static void drop_releases_formats(void)
{
    static IMallocSpy spy = { &spy_vtbl };
    FakeFormats formats = { &formats_vtbl, 1, 0, NULL };
    SDL_Window *window;

    InitVideo();
    window = CreateDropWindow();

    formats.device = (DVTARGETDEVICE *)CoTaskMemAlloc(sizeof(*formats.device));
    REQUIRE(formats.device != NULL);
    SDL_zerop(formats.device);
    formats.device->tdSize = sizeof(*formats.device);
    watched_memory = formats.device;
    REQUIRE(CoRegisterMallocSpy(&spy) == S_OK);

    DropGlobalWithFormats(window, CF_TEXT, CreateGlobal("abc", 4), (IEnumFORMATETC *)&formats);
    CoRevokeMallocSpy();
    CheckDroppedText("abc");
    CheckDropEnd();
    CHECK_INT(formats.position, 2);
    CHECK_INT(formats.refcount, 0);
    CHECK_INT(watched_memory_freed, 1);

    SDL_Quit();
}

/* Lets one allocation of this thread fail. The driver has another one that looks for new keyboards and mice. */
static SDL_malloc_func original_malloc;
static DWORD failing_thread;
static int allocations_until_failure;

static void *SDLCALL FailingMalloc(size_t size)
{
    if (GetCurrentThreadId() == failing_thread && allocations_until_failure > 0 && --allocations_until_failure == 0) {
        return NULL;
    }
    return original_malloc(size);
}

static void drop_out_of_memory(void)
{
    static const struct
    {
        DROPFILES header;
        WCHAR names[10];
    } files = { { sizeof(DROPFILES), { 0, 0 }, FALSE, TRUE }, L"C:\\a.txt\0" };
    static const char uri[] = "file:///a.txt\r\n";
    static const struct
    {
        UINT format;
        const WCHAR *format_name;
        const void *data;
        size_t size;
        Uint32 event_type;
        const char *event_data;
    } drops[] = {
        { 0, L"text/uri-list", uri, sizeof(uri), SDL_EVENT_DROP_FILE, "/a.txt" },
        { 0, L"text/plain;charset=utf-8", "abc", 4, SDL_EVENT_DROP_TEXT, "abc" },
        { CF_UNICODETEXT, NULL, L"abc", 4 * sizeof(WCHAR), SDL_EVENT_DROP_TEXT, "abc" },
        { CF_TEXT, NULL, "abc", 4, SDL_EVENT_DROP_TEXT, "abc" },
        { CF_HDROP, NULL, &files, sizeof(files), SDL_EVENT_DROP_FILE, "C:\\a.txt" }
    };
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_Window *window;

    failing_thread = GetCurrentThreadId();
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(FailingMalloc, calloc_func, realloc_func, free_func));
    InitVideo();
    window = CreateDropWindow();

    for (int i = 0; i < (int)SDL_arraysize(drops); ++i) {
        const UINT format = drops[i].format_name ? RegisterClipboardFormatW(drops[i].format_name) : drops[i].format;
        int failures = 0;
        SDL_Event event;

        REQUIRE(format != 0);
        for (;;) {
            allocations_until_failure = failures + 1;
            DropGlobal(window, format, CreateGlobal(drops[i].data, drops[i].size));
            if (allocations_until_failure > 0) {
                break;
            }
            ++failures;
        }
        allocations_until_failure = 0;
        CHECK(failures > 0);

        /* Nothing failed in the last round */
        REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, drops[i].event_type, drops[i].event_type) == 1);
        CHECK(SDL_strcmp(event.drop.data, drops[i].event_data) == 0);
        CheckDropEnd();
    }

    SDL_Quit();
}

static void two_modal_windows(void)
{
    SDL_Window *parent, *first, *second;
    HWND parent_hwnd;

    InitVideo();
    parent = CreateTestWindow(0, NULL);
    parent_hwnd = parent->internal->hwnd;
    CreateTestWindow(0, parent);
    first = CreateTestWindow(SDL_WINDOW_MODAL, parent);
    CHECK(!IsWindowEnabled(parent_hwnd));
    second = CreateTestWindow(SDL_WINDOW_MODAL, parent);
    CHECK(!IsWindowEnabled(parent_hwnd));

    CHECK(SDL_HideWindow(second));
    CHECK(!IsWindowEnabled(parent_hwnd));
    CHECK(SDL_ShowWindow(second));
    CHECK(SDL_SetWindowModal(second, false));
    CHECK(!IsWindowEnabled(parent_hwnd));
    CHECK(SDL_SetWindowModal(second, true));
    SDL_DestroyWindow(first);
    CHECK(!IsWindowEnabled(parent_hwnd));

    /* The parent can be used again when the last one is closed, even if there is a hidden one */
    CreateTestWindow(SDL_WINDOW_MODAL | SDL_WINDOW_HIDDEN, parent);
    CHECK(SDL_HideWindow(second));
    CHECK(IsWindowEnabled(parent_hwnd));
    CHECK(SDL_ShowWindow(second));
    CHECK(!IsWindowEnabled(parent_hwnd));
    CHECK(SDL_SetWindowModal(second, false));
    CHECK(IsWindowEnabled(parent_hwnd));
    CHECK(SDL_SetWindowModal(second, true));
    CHECK(!IsWindowEnabled(parent_hwnd));
    SDL_DestroyWindow(second);
    CHECK(IsWindowEnabled(parent_hwnd));

    SDL_Quit();
}

static void focusable_external_window(void)
{
    WNDCLASSW wc;
    SDL_PropertiesID props;
    SDL_Window *window;
    HWND hwnd;

    SDL_zero(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"external window";
    REQUIRE(RegisterClassW(&wc));
    hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 200, 100, NULL, NULL, wc.hInstance, NULL);
    REQUIRE(hwnd != NULL);

    InitVideo();
    props = SDL_CreateProperties();
    CHECK(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, hwnd));
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);

    /* A window without any extended styles is fine */
    SetWindowLongW(hwnd, GWL_EXSTYLE, 0);
    REQUIRE(GetWindowLongW(hwnd, GWL_EXSTYLE) == 0);
    CHECK(SDL_SetWindowFocusable(window, true));
    CHECK_INT(GetWindowLongW(hwnd, GWL_EXSTYLE), 0);
    CHECK(SDL_SetWindowFocusable(window, false));
    CHECK_INT(GetWindowLongW(hwnd, GWL_EXSTYLE), WS_EX_NOACTIVATE);
    CHECK(SDL_SetWindowFocusable(window, true));
    CHECK_INT(GetWindowLongW(hwnd, GWL_EXSTYLE), 0);

    /* A window that doesn't exist anymore is not */
    DestroyWindow(hwnd);
    CHECK(!SDL_SetWindowFocusable(window, false));

    SDL_Quit();
}

static void unfocusable_popup_while_inactive(void)
{
    SDL_Window *parent, *other, *menu, *submenu;

    InitVideo();
    parent = CreateTestWindow(0, NULL);
    other = CreateTestWindow(0, NULL);
    menu = CreateTestWindow(SDL_WINDOW_POPUP_MENU, parent);
    submenu = CreateTestWindow(SDL_WINDOW_POPUP_MENU, menu);

    /* Hiding a popup menu gives the focus back */
    CHECK(SDL_HideWindow(submenu));
    CHECK(SDL_ShowWindow(submenu));
    CHECK(SDL_SetWindowFocusable(submenu, false));
    CHECK(SDL_SetWindowFocusable(submenu, true));
    CHECK(SDL_GetKeyboardFocus() == submenu);
    CHECK(parent->keyboard_focus == submenu);

    /* The user activates another window. When the parent is activated again, the driver gives the focus to keyboard_focus. */
    SDL_SetKeyboardFocus(other);
    CHECK(parent->keyboard_focus == submenu);
    CHECK(SDL_SetWindowFocusable(submenu, false));
    CHECK(SDL_GetKeyboardFocus() == other);
    CHECK(parent->keyboard_focus == menu);
    CHECK(SDL_SetWindowFocusable(menu, false));
    CHECK(SDL_GetKeyboardFocus() == other);
    CHECK(parent->keyboard_focus == parent);

    /* The same while the parent is active */
    SDL_SetKeyboardFocus(parent);
    CHECK(SDL_SetWindowFocusable(menu, true));
    CHECK(SDL_GetKeyboardFocus() == menu);
    CHECK(parent->keyboard_focus == menu);
    CHECK(SDL_SetWindowFocusable(menu, false));
    CHECK(SDL_GetKeyboardFocus() == parent);
    CHECK(parent->keyboard_focus == parent);

    SDL_Quit();
}

/* The native window gets a letter and an emoji, and SDL sends the text to a window, or to none if it is NULL. */
static void CheckTextInput(SDL_Window *native, SDL_Window *expected)
{
    static const WCHAR emoji[] = { 0xD83D, 0xDE00 };
    const HWND hwnd = native->internal->hwnd;
    SDL_Event event;

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SendMessageW(hwnd, WM_CHAR, 'a', 1);
    SendMessageW(hwnd, WM_CHAR, emoji[0], 1);
    SendMessageW(hwnd, WM_CHAR, emoji[1], 1);
    SendMessageW(hwnd, WM_UNICHAR, 0x1F600, 1);
    for (int i = 0; expected && i < 3; ++i) {
        const bool found = SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) == 1;
        CHECK(found);
        if (found) {
            CHECK(event.text.windowID == SDL_GetWindowID(expected));
            CHECK(SDL_strcmp(event.text.text, (i == 0) ? "a" : "\xF0\x9F\x98\x80") == 0);
        }
    }
    CHECK(!SDL_HasEvent(SDL_EVENT_TEXT_INPUT));
}

/* A popup menu with the keyboard focus isn't the active window of the system, so its parent gets the messages. */
static void text_input_in_popup_menu(void)
{
    SDL_Window *parent, *menu, *submenu;

    InitVideo();
    parent = CreateTestWindow(0, NULL);
    menu = CreateTestWindow(SDL_WINDOW_POPUP_MENU | SDL_WINDOW_NOT_FOCUSABLE, parent);
    submenu = CreateTestWindow(SDL_WINDOW_POPUP_MENU | SDL_WINDOW_NOT_FOCUSABLE, menu);
    SDL_SetKeyboardFocus(parent);
    CheckTextInput(parent, NULL);

    CHECK(SDL_SetWindowFocusable(menu, true));
    CHECK(SDL_GetKeyboardFocus() == menu);
    CheckTextInput(parent, NULL);
    CHECK(SDL_StartTextInput(menu));
    CheckTextInput(parent, menu);

    CHECK(SDL_SetWindowFocusable(submenu, true));
    CHECK(SDL_GetKeyboardFocus() == submenu);
    CheckTextInput(parent, NULL);
    CHECK(SDL_StartTextInput(submenu));
    CheckTextInput(parent, submenu);

    /* The parent gets the focus back, but it doesn't want any text yet */
    CHECK(SDL_HideWindow(menu));
    CHECK(SDL_GetKeyboardFocus() == parent);
    CheckTextInput(parent, NULL);
    CHECK(SDL_StartTextInput(parent));
    CheckTextInput(parent, parent);

    SDL_Quit();
}

static int recorded_corner_calls;
static DWM_WINDOW_CORNER_PREFERENCE recorded_corner_pref;
static HWND recorded_corner_hwnd;

static int recorded_dark_dwm_calls;
static BOOL recorded_dark_dwm_value;
static HWND recorded_dark_dwm_hwnd;
static int recorded_dark_wca_calls;
static BOOL recorded_dark_wca_value;
static HWND recorded_dark_wca_hwnd;

static HRESULT WINAPI FakeDwmSetWindowAttribute(HWND hwnd, DWORD dwAttribute, LPCVOID pvAttribute, DWORD cbAttribute)
{
    if (dwAttribute == DWMWA_WINDOW_CORNER_PREFERENCE && pvAttribute && cbAttribute == sizeof(DWM_WINDOW_CORNER_PREFERENCE)) {
        ++recorded_corner_calls;
        recorded_corner_hwnd = hwnd;
        recorded_corner_pref = *(const DWM_WINDOW_CORNER_PREFERENCE *)pvAttribute;
    } else if (dwAttribute == DWMWA_USE_IMMERSIVE_DARK_MODE && pvAttribute && cbAttribute == sizeof(BOOL)) {
        ++recorded_dark_dwm_calls;
        recorded_dark_dwm_hwnd = hwnd;
        recorded_dark_dwm_value = *(const BOOL *)pvAttribute;
    }
    return S_OK;
}

static BOOL WINAPI FakeSetWindowCompositionAttribute(HWND hwnd, const WINDOWCOMPOSITIONATTRIBDATA *data)
{
    if (data && data->Attrib == WCA_USEDARKMODECOLORS && data->pvData && data->cbData == sizeof(BOOL)) {
        ++recorded_dark_wca_calls;
        recorded_dark_wca_hwnd = hwnd;
        recorded_dark_wca_value = *(const BOOL *)data->pvData;
    }
    return TRUE;
}

static void win32_corner_preference(void)
{
    SDL_VideoDevice *video;
    SDL_PropertiesID props;
    SDL_Window *window;
    HWND external_hwnd;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    video = InitVideo();
    video->internal->DwmSetWindowAttribute = FakeDwmSetWindowAttribute;

    /* 1. Custom preference DWMWCP_ROUNDSMALL (3) applies on creation and survives SDL_RecreateWindow */
    recorded_corner_calls = 0;
    recorded_corner_pref = DWMWCP_DEFAULT;
    recorded_corner_hwnd = NULL;
    props = SDL_CreateProperties();
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, SDL_WINDOW_HIDDEN));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 200));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 100));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_CORNER_PREFERENCE_NUMBER, DWMWCP_ROUNDSMALL));
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);
    CHECK_INT(window->internal->corner_preference, DWMWCP_ROUNDSMALL);
    if (WIN_IsWindows11OrGreater()) {
        CHECK_INT(recorded_corner_calls, 1);
        CHECK(recorded_corner_hwnd == window->internal->hwnd);
        CHECK_INT(recorded_corner_pref, DWMWCP_ROUNDSMALL);
    }

    /* SDL_RecreateWindow must preserve corner_preference */
    recorded_corner_calls = 0;
    REQUIRE(SDL_RecreateWindow(window, SDL_WINDOW_HIDDEN));
    CHECK_INT(window->internal->corner_preference, DWMWCP_ROUNDSMALL);
    if (WIN_IsWindows11OrGreater()) {
        CHECK_INT(recorded_corner_calls, 1);
        CHECK_INT(recorded_corner_pref, DWMWCP_ROUNDSMALL);
    }

    /* Entering fullscreen disables rounding, exiting restores DWMWCP_ROUNDSMALL instead of DWMWCP_DEFAULT */
    REQUIRE(SDL_ShowWindow(window));
    recorded_corner_calls = 0;
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    SDL_SyncWindow(window);
    if (WIN_IsWindows11OrGreater()) {
        CHECK(recorded_corner_calls >= 1);
        CHECK_INT(recorded_corner_pref, DWMWCP_DONOTROUND);
    }
    recorded_corner_calls = 0;
    REQUIRE(SDL_SetWindowFullscreen(window, false));
    SDL_SyncWindow(window);
    if (WIN_IsWindows11OrGreater()) {
        CHECK(recorded_corner_calls >= 1);
        CHECK_INT(recorded_corner_pref, DWMWCP_ROUNDSMALL);
    }
    SDL_DestroyWindow(window);

    /* 2. Out-of-range value clamps to DWMWCP_DEFAULT (0) */
    recorded_corner_calls = 0;
    props = SDL_CreateProperties();
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, SDL_WINDOW_HIDDEN));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 200));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 100));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_CORNER_PREFERENCE_NUMBER, 99));
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);
    CHECK_INT(window->internal->corner_preference, DWMWCP_DEFAULT);
    CHECK_INT(recorded_corner_calls, 0);
    SDL_DestroyWindow(window);

    /* 3. External HWND ignores SDL_PROP_WINDOW_CREATE_WIN32_CORNER_PREFERENCE_NUMBER */
    external_hwnd = CreateWindowW(L"STATIC", L"ext", WS_POPUP, 0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    REQUIRE(external_hwnd != NULL);
    recorded_corner_calls = 0;
    props = SDL_CreateProperties();
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, external_hwnd));
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_CORNER_PREFERENCE_NUMBER, DWMWCP_DONOTROUND));
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);
    CHECK_INT(window->internal->corner_preference, DWMWCP_DEFAULT);
    CHECK_INT(recorded_corner_calls, 0);
    SDL_DestroyWindow(window);
    DestroyWindow(external_hwnd);

    SDL_Quit();
}

static void preferred_system_theme(void)
{
    SDL_VideoDevice *video;
    SDL_Window *window, *window2, *ext_window;
    HWND external_hwnd;
    SDL_PropertiesID props;
    SDL_SystemTheme os_theme;

    /* Calling before SDL_Init(SDL_INIT_VIDEO) must be a safe no-op */
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_DARK);
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_LIGHT);
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_UNKNOWN);

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    video = InitVideo();
    video->internal->DwmSetWindowAttribute = FakeDwmSetWindowAttribute;
    video->internal->SetWindowCompositionAttribute = FakeSetWindowCompositionAttribute;
    os_theme = WIN_GetSystemTheme();
    CHECK_INT(SDL_GetSystemTheme(), os_theme);
    CHECK_INT(video->preferred_theme, SDL_SYSTEM_THEME_UNKNOWN);

    window = SDL_CreateWindow("ThemeTest", 200, 100, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);

    /* External window must not have its dark mode modified by SDL_SetPreferredSystemTheme */
    external_hwnd = CreateWindowW(L"STATIC", L"ext", WS_POPUP, 0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    REQUIRE(external_hwnd != NULL);
    props = SDL_CreateProperties();
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, external_hwnd));
    ext_window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(ext_window != NULL);

    /* 1. Force DARK theme */
    recorded_dark_dwm_calls = 0;
    recorded_dark_wca_calls = 0;
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_DARK);
    CHECK_INT(SDL_GetSystemTheme(), SDL_SYSTEM_THEME_DARK);
    if (WIN_IsWindowsBuildVersionAtLeast(18362)) {
        CHECK_INT(recorded_dark_wca_calls, 1);
        CHECK(recorded_dark_wca_hwnd == window->internal->hwnd);
        CHECK_INT(recorded_dark_wca_value, TRUE);
    }
    if (WIN_IsWindowsBuildVersionAtLeast(18985)) {
        CHECK_INT(recorded_dark_dwm_calls, 1);
        CHECK(recorded_dark_dwm_hwnd == window->internal->hwnd);
        CHECK_INT(recorded_dark_dwm_value, TRUE);
    }

    /* New window created while DARK is preferred receives dark mode immediately */
    recorded_dark_wca_calls = 0;
    window2 = SDL_CreateWindow("ThemeTest2", 200, 100, SDL_WINDOW_HIDDEN);
    REQUIRE(window2 != NULL);
    if (WIN_IsWindowsBuildVersionAtLeast(18362)) {
        CHECK_INT(recorded_dark_wca_calls, 1);
        CHECK(recorded_dark_wca_hwnd == window2->internal->hwnd);
        CHECK_INT(recorded_dark_wca_value, TRUE);
    }

    /* WM_SETTINGCHANGE while forced DARK must NOT override the preferred theme */
    recorded_dark_wca_calls = 0;
    SendMessageW(window->internal->hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
    CHECK_INT(SDL_GetSystemTheme(), SDL_SYSTEM_THEME_DARK);
    CHECK_INT(recorded_dark_wca_calls, 0);

    /* 2. Force LIGHT theme */
    recorded_dark_dwm_calls = 0;
    recorded_dark_wca_calls = 0;
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_LIGHT);
    CHECK_INT(SDL_GetSystemTheme(), SDL_SYSTEM_THEME_LIGHT);
    if (WIN_IsWindowsBuildVersionAtLeast(18362)) {
        CHECK_INT(recorded_dark_wca_calls, 2);
        CHECK_INT(recorded_dark_wca_value, FALSE);
    }
    if (WIN_IsWindowsBuildVersionAtLeast(18985)) {
        CHECK_INT(recorded_dark_dwm_calls, 2);
        CHECK_INT(recorded_dark_dwm_value, FALSE);
    }

    /* 3. Return to UNKNOWN (auto) -> must resolve to os_theme (not hardcode FALSE!) */
    recorded_dark_dwm_calls = 0;
    recorded_dark_wca_calls = 0;
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_UNKNOWN);
    CHECK_INT(SDL_GetSystemTheme(), os_theme);
    if (WIN_IsWindowsBuildVersionAtLeast(18362)) {
        CHECK_INT(recorded_dark_wca_calls, 2);
        CHECK_INT(recorded_dark_wca_value, (os_theme == SDL_SYSTEM_THEME_DARK) ? TRUE : FALSE);
    }

    /* 4. Invalid enum value safely normalizes to UNKNOWN, and NULL hooks never crash */
    video->internal->DwmSetWindowAttribute = NULL;
    video->internal->SetWindowCompositionAttribute = NULL;
    SDL_SetPreferredSystemTheme(SDL_SYSTEM_THEME_DARK);
    CHECK_INT(SDL_GetSystemTheme(), SDL_SYSTEM_THEME_DARK);
    SDL_SetPreferredSystemTheme((SDL_SystemTheme)999);
    CHECK_INT(video->preferred_theme, SDL_SYSTEM_THEME_UNKNOWN);
    CHECK_INT(SDL_GetSystemTheme(), os_theme);

    SDL_DestroyWindow(ext_window);
    DestroyWindow(external_hwnd);
    SDL_DestroyWindow(window2);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void opengl_borderless_avoids_ws_popup(void)
{
    SDL_Window *gl_borderless, *gl_legacy, *non_gl_borderless;
    HWND hwnd;
    LONG style, exstyle;
    RECT win_rect, client_rect;

    InitVideo();

    /* Default: non-fullscreen borderless OpenGL window omits WS_POPUP and sets WS_EX_APPWINDOW */
    gl_borderless = CreateTestWindow(SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN, NULL);
    hwnd = gl_borderless->internal->hwnd;
    style = GetWindowLong(hwnd, GWL_STYLE);
    exstyle = GetWindowLong(hwnd, GWL_EXSTYLE);
    CHECK((SDL_GetWindowFlags(gl_borderless) & SDL_WINDOW_BORDERLESS) != 0);
    CHECK((SDL_GetWindowFlags(gl_borderless) & SDL_WINDOW_RESIZABLE) != 0);
    CHECK((style & WS_POPUP) == 0);
    CHECK((exstyle & WS_EX_APPWINDOW) != 0);
    REQUIRE(GetWindowRect(hwnd, &win_rect));
    REQUIRE(GetClientRect(hwnd, &client_rect));
    CHECK_INT(win_rect.right - win_rect.left, client_rect.right - client_rect.left);
    CHECK_INT(win_rect.bottom - win_rect.top, client_rect.bottom - client_rect.top);

    /* Opting out via hint restores legacy WS_POPUP style */
    SDL_SetHint(SDL_HINT_VIDEO_WIN_OPENGL_BORDERLESS_NON_EXCLUSIVE, "0");
    gl_legacy = CreateTestWindow(SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIDDEN, NULL);
    style = GetWindowLong(gl_legacy->internal->hwnd, GWL_STYLE);
    CHECK((style & WS_POPUP) != 0);
    SDL_ResetHint(SDL_HINT_VIDEO_WIN_OPENGL_BORDERLESS_NON_EXCLUSIVE);

    /* Non-OpenGL borderless windows keep their existing WS_POPUP style */
    non_gl_borderless = CreateTestWindow(SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIDDEN, NULL);
    style = GetWindowLong(non_gl_borderless->internal->hwnd, GWL_STYLE);
    CHECK((style & WS_POPUP) != 0);

    /* Dynamic SDL_SetWindowBordered(false) on an OpenGL window must also avoid WS_POPUP and set WS_EX_APPWINDOW (#10) */
    {
        SDL_Window *gl_toggled = CreateTestWindow(SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN, NULL);
        CHECK(SDL_SetWindowBordered(gl_toggled, false));
        style = GetWindowLong(gl_toggled->internal->hwnd, GWL_STYLE);
        exstyle = GetWindowLong(gl_toggled->internal->hwnd, GWL_EXSTYLE);
        CHECK((style & WS_POPUP) == 0);
        CHECK((exstyle & WS_EX_APPWINDOW) != 0);
        SDL_DestroyWindow(gl_toggled);
    }

    SDL_DestroyWindow(non_gl_borderless);
    SDL_DestroyWindow(gl_legacy);
    SDL_DestroyWindow(gl_borderless);
    SDL_Quit();
}

/* The hidden skip-taskbar owner window created for SDL_WINDOW_UTILITY must be
 * WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE and WS_DISABLED so Windows 11 never surfaces it (#25). */
static void utility_owner_exstyle_noactivate_toolwindow(void)
{
    SDL_Window *util;
    HWND owner;
    LONG exstyle, style;

    InitVideo();
    util = CreateTestWindow(SDL_WINDOW_UTILITY | SDL_WINDOW_HIDDEN, NULL);
    REQUIRE(util != NULL);
    owner = GetWindow(util->internal->hwnd, GW_OWNER);
    REQUIRE(owner != NULL);

    exstyle = GetWindowLong(owner, GWL_EXSTYLE);
    style = GetWindowLong(owner, GWL_STYLE);
    CHECK((exstyle & WS_EX_TOOLWINDOW) != 0);
    CHECK((exstyle & WS_EX_NOACTIVATE) != 0);
    CHECK((style & WS_DISABLED) != 0);
    CHECK((style & WS_VISIBLE) == 0);

    SDL_DestroyWindow(util);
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
    { "remove_display_while_changing_mode", remove_display_while_changing_mode },
    { "drop_unterminated_text", drop_unterminated_text },
    { "drop_releases_formats", drop_releases_formats },
    { "drop_out_of_memory", drop_out_of_memory },
    { "two_modal_windows", two_modal_windows },
    { "focusable_external_window", focusable_external_window },
    { "unfocusable_popup_while_inactive", unfocusable_popup_while_inactive },
    { "text_input_in_popup_menu", text_input_in_popup_menu },
    { "win32_corner_preference", win32_corner_preference },
    { "preferred_system_theme", preferred_system_theme },
    { "opengl_borderless_avoids_ws_popup", opengl_borderless_avoids_ws_popup },
    { "utility_owner_exstyle_noactivate_toolwindow", utility_owner_exstyle_noactivate_toolwindow },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    UseHiddenDesktop();
    return RunRegressionCases(argc, argv, cases);
}
