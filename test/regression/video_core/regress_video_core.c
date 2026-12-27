/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the part of the video subsystem that all drivers share. The dummy driver has one display and
   can't switch modes, so these tests give it two monitors and the functions of a driver that can. */

#include "SDL_internal.h"
#include "events/SDL_events_c.h"
#include "events/SDL_keyboard_c.h"
#include "events/SDL_mouse_c.h"
#include "video/SDL_sysvideo.h"

#include "regression.h"

#define DESKTOP_W 1024
#define DESKTOP_H 768

/* The monitors are side by side at first */
typedef struct Monitor
{
    SDL_DisplayID id;
    int x, y;
    int w, h; /* The size of the mode that the monitor is in */
} Monitor;

static Monitor monitors[2];

/* Whether the native window is fullscreen */
static bool native_fullscreen;

/* Lets the driver find out that a monitor is gone when it has to change the state of a window */
static SDL_DisplayID display_to_remove;
static SDL_FullscreenResult result_without_display;

/* Lets the driver find out that the window has just left fullscreen when its mode has to be changed */
static bool left_fullscreen;

/* Lets the driver find out that a monitor is gone when it changes a mode */
static SDL_DisplayID display_to_unplug;

/* Lets the driver fail to change the mode of a monitor */
static bool refuse_modes;

/* Lets the driver fail to make a window fullscreen */
static bool refuse_fullscreen;

static Monitor *FindMonitor(SDL_VideoDisplay *display)
{
    int i;

    for (i = 0; i < SDL_arraysize(monitors); ++i) {
        if (monitors[i].id == display->id) {
            return &monitors[i];
        }
    }
    return NULL;
}

static bool TEST_GetDisplayBounds(SDL_VideoDevice *_this, SDL_VideoDisplay *display, SDL_Rect *rect)
{
    const Monitor *monitor = FindMonitor(display);

    if (!monitor) {
        return false;
    }
    rect->x = monitor->x;
    rect->y = monitor->y;
    rect->w = monitor->w;
    rect->h = monitor->h;
    return true;
}

static bool TEST_GetDisplayModes(SDL_VideoDevice *_this, SDL_VideoDisplay *display)
{
    static const SDL_Point sizes[] = { { DESKTOP_W, DESKTOP_H }, { 800, 600 }, { 640, 480 } };
    int i;

    for (i = 0; i < SDL_arraysize(sizes); ++i) {
        SDL_DisplayMode mode;

        SDL_zero(mode);
        mode.format = SDL_PIXELFORMAT_XRGB8888;
        mode.w = sizes[i].x;
        mode.h = sizes[i].y;
        SDL_AddFullscreenDisplayMode(display, &mode);
    }
    return true;
}

static bool TEST_SetDisplayMode(SDL_VideoDevice *_this, SDL_VideoDisplay *display, SDL_DisplayMode *mode)
{
    Monitor *monitor = FindMonitor(display);

    REQUIRE(monitor != NULL);
    REQUIRE(mode == &display->desktop_mode || (mode >= display->fullscreen_modes && mode < display->fullscreen_modes + display->num_fullscreen_modes));
    if (refuse_modes) {
        return SDL_SetError("refused");
    }
    monitor->w = mode->w;
    monitor->h = mode->h;
    if (display_to_unplug) {
        SDL_DelVideoDisplay(display_to_unplug, true);
        display_to_unplug = 0;
    }
    return true;
}

/* Takes effect at once, like on Windows */
static SDL_FullscreenResult TEST_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    SDL_Rect rect = window->windowed;

    CHECK(SDL_GetVideoDisplay(display->id) == display); /* It exists */
    if (display_to_remove) {
        SDL_DelVideoDisplay(display_to_remove, true);
        display_to_remove = 0;
        if (fullscreen) {
            return result_without_display;
        }
    }
    if (left_fullscreen) {
        left_fullscreen = false;
        native_fullscreen = false;
        SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
        REQUIRE(fullscreen == SDL_FULLSCREEN_OP_UPDATE);
        return SDL_FULLSCREEN_FAILED;
    }
    if (fullscreen && refuse_fullscreen) {
        SDL_SetError("refused");
        return SDL_FULLSCREEN_FAILED;
    }
    if (fullscreen) {
        REQUIRE(TEST_GetDisplayBounds(_this, display, &rect));
    }
    native_fullscreen = (fullscreen != SDL_FULLSCREEN_OP_LEAVE);
    SDL_SendWindowEvent(window, fullscreen ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_MOVED, rect.x, rect.y);
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, rect.w, rect.h);
    return SDL_FULLSCREEN_SUCCEEDED;
}

static void StartVideo(void)
{
    SDL_VideoDevice *device;
    SDL_DisplayMode mode;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("the dummy video driver is not available");
    }

    device = SDL_GetVideoDevice();
    device->GetDisplayBounds = TEST_GetDisplayBounds;
    device->GetDisplayModes = TEST_GetDisplayModes;
    device->SetDisplayMode = TEST_SetDisplayMode;
    device->SetWindowFullscreen = TEST_SetWindowFullscreen;
    device->device_caps |= VIDEO_DEVICE_CAPS_SENDS_FULLSCREEN_DIMENSIONS;

    mode = *SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    REQUIRE(mode.w == DESKTOP_W && mode.h == DESKTOP_H);
    monitors[0].id = SDL_GetPrimaryDisplay();
    monitors[1].id = SDL_AddBasicVideoDisplay(&mode);
    REQUIRE(monitors[1].id != 0);
    monitors[1].x = DESKTOP_W;
    monitors[0].w = monitors[1].w = DESKTOP_W;
    monitors[0].h = monitors[1].h = DESKTOP_H;
}

/* Creates a window on the first monitor. */
static SDL_Window *CreateTestWindow(void)
{
    SDL_Window *window = SDL_CreateWindow("test", 200, 100, 0);

    REQUIRE(window != NULL);
    REQUIRE(SDL_SetWindowPosition(window, 50, 60));
    REQUIRE(SDL_GetDisplayForWindow(window) == monitors[0].id);
    return window;
}

static bool SetFullscreenMode(SDL_Window *window, int monitor, int w, int h)
{
    SDL_DisplayMode mode;

    REQUIRE(SDL_GetClosestFullscreenDisplayMode(monitors[monitor].id, w, h, 0.0f, false, &mode));
    REQUIRE(mode.w == w && mode.h == h);
    return SDL_SetWindowFullscreenMode(window, &mode);
}

static bool IsFullscreen(SDL_Window *window)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

/* The desktop gets another size, or a driver reports the current size after any change. */
static void ReportDesktopSize(int monitor, int w, int h)
{
    SDL_DisplayMode mode;

    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = w;
    mode.h = h;
    monitors[monitor].w = w;
    monitors[monitor].h = h;
    SDL_SetDesktopDisplayMode(SDL_GetVideoDisplay(monitors[monitor].id), &mode);
}

static int GetDesktopWidth(int monitor)
{
    return SDL_GetDesktopDisplayMode(monitors[monitor].id)->w;
}

/* The app selects a mode of the other monitor while the window is fullscreen, and then the user changes the first desktop. */
static void desktop_change_after_switching_display(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 0, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);

    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK_INT(monitors[1].w, 640);

    ReportDesktopSize(0, 800, 600);
    CHECK_INT(GetDesktopWidth(0), 800);

    /* The fullscreen mode of the second monitor is not its desktop mode */
    ReportDesktopSize(1, 640, 480);
    CHECK_INT(GetDesktopWidth(1), DESKTOP_W);

    SDL_Quit();
}

/* The user moves a window in exclusive fullscreen to the other monitor, most window managers have a shortcut for that. */
static void move_exclusive_fullscreen_window(void)
{
    int match;

    StartVideo();
    for (match = 1; match >= 0; --match) {
        SDL_Window *window = CreateTestWindow();

        SDL_SetHint(SDL_HINT_VIDEO_MATCH_EXCLUSIVE_MODE_ON_MOVE, match ? "1" : "0");
        REQUIRE(SetFullscreenMode(window, 0, 640, 480));
        REQUIRE(SDL_SetWindowFullscreen(window, true));
        REQUIRE(IsFullscreen(window));
        CHECK_INT(monitors[0].w, 640);
        CHECK_INT(monitors[1].w, DESKTOP_W);

        SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_MOVED, monitors[1].x, 0);
        CHECK(IsFullscreen(window));
        CHECK_INT(SDL_GetDisplayForWindow(window), monitors[1].id);
        CHECK_INT(monitors[0].w, DESKTOP_W);
        CHECK_INT(monitors[1].w, match ? 640 : DESKTOP_W);

        /* The first monitor shows the desktop, so a new mode is the user's choice */
        ReportDesktopSize(0, 800, 600);
        CHECK_INT(GetDesktopWidth(0), 800);
        ReportDesktopSize(0, DESKTOP_W, DESKTOP_H);

        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK(!IsFullscreen(window));
        SDL_DestroyWindow(window);
        CHECK_INT(monitors[0].w, DESKTOP_W);
        CHECK_INT(monitors[1].w, DESKTOP_W);
    }
    SDL_Quit();
}

/* The driver can't make the window fullscreen, but the mode of the monitor was changed before that. */
static void fullscreen_refused_by_driver(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 0, 640, 480));
    refuse_fullscreen = true;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_strcmp(SDL_GetError(), "refused") == 0);
    refuse_fullscreen = false;
    CHECK(!IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->w, DESKTOP_W);

    /* The same with a window that is fullscreen on the first monitor and shall go to the second one */
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);
    refuse_fullscreen = true;
    SetFullscreenMode(window, 1, 640, 480);
    refuse_fullscreen = false;
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK_INT(monitors[1].w, DESKTOP_W);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[1].id)->w, DESKTOP_W);

    /* New desktop modes aren't ignored */
    ReportDesktopSize(1, 800, 600);
    CHECK_INT(GetDesktopWidth(1), 800);

    SDL_Quit();
}

/* The driver can't change the mode of the monitor for a window. */
static void fullscreen_mode_refused_by_driver(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 0, 640, 480));
    refuse_modes = true;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_strcmp(SDL_GetError(), "refused") == 0);
    refuse_modes = false;
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);
    CHECK_INT(monitors[0].w, DESKTOP_W);

    /* The monitor still shows the desktop, so a new mode is the user's choice */
    ReportDesktopSize(0, 800, 600);
    CHECK_INT(GetDesktopWidth(0), 800);

    SDL_Quit();
}

static void RemoveMonitor(int monitor)
{
    SDL_DelVideoDisplay(monitors[monitor].id, true);
    REQUIRE(SDL_GetDisplayName(monitors[monitor].id) == NULL);
}

/* The app has selected a mode of a monitor that is gone when the window becomes fullscreen. */
static void fullscreen_with_mode_of_removed_display(void)
{
    SDL_Window *window;
    SDL_Window *hidden;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));

    /* A window that shall become fullscreen on that monitor when it's shown */
    hidden = SDL_CreateWindow("hidden", 200, 100, SDL_WINDOW_HIDDEN | SDL_WINDOW_FULLSCREEN);
    REQUIRE(hidden != NULL);
    REQUIRE(SDL_SetWindowPosition(hidden, monitors[1].x, 0));

    RemoveMonitor(1);

    /* No mode means borderless fullscreen */
    CHECK(SDL_GetWindowFullscreenMode(window) == NULL);
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(IsFullscreen(window));
    CHECK(native_fullscreen);
    CHECK(SDL_GetWindowFullscreenMode(window) == NULL);
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!native_fullscreen);

    CHECK(SDL_ShowWindow(hidden));
    CHECK(IsFullscreen(hidden));
    CHECK(native_fullscreen);
    CHECK_INT(SDL_GetDisplayForWindow(hidden), monitors[0].id);

    SDL_Quit();
}

/* The monitor of a fullscreen window is unplugged. If it was a mirror of the other one, the window doesn't move. */
static void remove_display_of_fullscreen_window(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_GetDisplayForWindow(window) == monitors[1].id);
    CHECK_INT(monitors[1].w, 640);

    RemoveMonitor(1);
    CHECK(IsFullscreen(window));
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    /* The desktop environment moves the window, which gets the same mode on the other monitor */
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_MOVED, 0, 0);
    CHECK(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!native_fullscreen);
    CHECK(!IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);

    SDL_Quit();
}

/* As before, but the app leaves fullscreen first. */
static void leave_fullscreen_on_removed_display(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(native_fullscreen);

    RemoveMonitor(1);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!native_fullscreen);
    CHECK(!IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    SDL_Quit();
}

/* Keeps the memory of a display after it was freed, to see whether something is written to it */
static Uint8 freed_byte = 0xDD;

static SDL_free_func original_free;
static void *watched_display;
static bool watched_display_freed;

/* The data of a mode, to see whether it's freed */
static void *watched_data;
static bool watched_data_freed;

static void SDLCALL WatchedFree(void *mem)
{
    if (mem && mem == watched_display) {
        SDL_memset(mem, freed_byte, sizeof(SDL_VideoDisplay));
        watched_display_freed = true;
        return;
    }
    if (mem && mem == watched_data) {
        watched_data_freed = true;
        watched_data = NULL;
    }
    original_free(mem);
}

static void HookFree(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    if (!original_free) {
        SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
        REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchedFree));
    }
}

static void *CreateModeData(void)
{
    HookFree();
    watched_data = SDL_calloc(1, 32);
    REQUIRE(watched_data != NULL);
    watched_data_freed = false;
    return watched_data;
}

static void WatchDisplay(int monitor)
{
    HookFree();
    watched_display = SDL_GetVideoDisplay(monitors[monitor].id);
    watched_display_freed = false;
}

static bool FreedDisplayWasChanged(void)
{
    const Uint8 *bytes = (const Uint8 *)watched_display;
    bool changed = false;
    size_t i;

    REQUIRE(watched_display_freed);
    for (i = 0; i < sizeof(SDL_VideoDisplay); ++i) {
        if (bytes[i] != freed_byte) {
            changed = true;
        }
    }
    watched_display = NULL;
    original_free((void *)bytes);
    return changed;
}

/* A monitor was unplugged, and the driver handles that event while the core waits for it to change the fullscreen state. */
static void remove_display_while_changing_fullscreen(void)
{
    static const SDL_FullscreenResult results[] = { SDL_FULLSCREEN_PENDING, SDL_FULLSCREEN_SUCCEEDED, SDL_FULLSCREEN_FAILED };
    SDL_DisplayMode mode;
    SDL_Window *window;
    int i;

    StartVideo();
    mode = *SDL_GetDesktopDisplayMode(monitors[0].id);
    window = CreateTestWindow();

    /* The app selects a mode of the second monitor */
    for (i = 0; i < SDL_arraysize(results); ++i) {
        REQUIRE(SetFullscreenMode(window, 0, 640, 480));
        REQUIRE(SDL_SetWindowFullscreen(window, true));
        WatchDisplay(1);
        display_to_remove = monitors[1].id;
        result_without_display = results[i];
        SetFullscreenMode(window, 1, 640, 480);
        CHECK(!FreedDisplayWasChanged());
        CHECK_INT(IsFullscreen(window), results[i] != SDL_FULLSCREEN_FAILED);
        CHECK_INT(window->last_fullscreen_exclusive_display, 0);
        CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);
        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK(!IsFullscreen(window));
        CHECK_INT(monitors[0].w, DESKTOP_W);

        monitors[1].id = SDL_AddBasicVideoDisplay(&mode);
        monitors[1].w = DESKTOP_W;
        monitors[1].h = DESKTOP_H;
    }

    /* The app leaves fullscreen on the second monitor */
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_GetDisplayForWindow(window) == monitors[1].id);
    WatchDisplay(1);
    display_to_remove = monitors[1].id;
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!FreedDisplayWasChanged());
    CHECK(!IsFullscreen(window));
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    SDL_Quit();
}

static void PlugInSecondMonitor(void)
{
    const SDL_DisplayMode mode = *SDL_GetDesktopDisplayMode(monitors[0].id);

    monitors[1].id = SDL_AddBasicVideoDisplay(&mode);
    REQUIRE(monitors[1].id != 0);
    monitors[1].w = DESKTOP_W;
    monitors[1].h = DESKTOP_H;
}

static void RemoveDisplayWhileChangingMode(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();

    /* The window goes to that monitor */
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    WatchDisplay(1);
    display_to_unplug = monitors[1].id;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(!FreedDisplayWasChanged());
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    /* It leaves fullscreen there */
    PlugInSecondMonitor();
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(SDL_GetDisplayForWindow(window) == monitors[1].id);
    WatchDisplay(1);
    display_to_unplug = monitors[1].id;
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!FreedDisplayWasChanged());
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);

    /* It goes from there to the other monitor */
    PlugInSecondMonitor();
    REQUIRE(SetFullscreenMode(window, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    WatchDisplay(1);
    display_to_unplug = monitors[1].id;
    CHECK(SetFullscreenMode(window, 0, 640, 480));
    CHECK(!FreedDisplayWasChanged());
    CHECK(IsFullscreen(window));
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);
    CHECK_INT(monitors[0].w, 640);

    /* It leaves the other monitor and goes there, and ends up with the desktop mode where it was */
    PlugInSecondMonitor();
    WatchDisplay(1);
    display_to_unplug = monitors[1].id;
    CHECK(SetFullscreenMode(window, 1, 640, 480));
    CHECK(!FreedDisplayWasChanged());
    CHECK(IsFullscreen(window));
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(!IsFullscreen(window));

    SDL_Quit();
}

/* The second monitor is unplugged while the mode of a monitor changes. macOS and Windows tell SDL about it before the
   function of the system returns. */
static void remove_display_while_changing_mode(void)
{
    RemoveDisplayWhileChangingMode();

    /* With zeros, the freed display looks like one without a fullscreen window */
    freed_byte = 0;
    RemoveDisplayWhileChangingMode();
    freed_byte = 0xDD;
}

/* Creating a renderer can replace the native window, but the app doesn't notice. */
static void recreate_window_keeps_relative_mouse_mode(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();

    /* The mode isn't enabled if the app didn't ask for it */
    REQUIRE(SDL_SetWindowMouseGrab(window, true));
    REQUIRE(SDL_RecreateWindow(window, SDL_GetWindowFlags(window)));
    CHECK(SDL_GetWindowMouseGrab(window));
    CHECK(!SDL_GetWindowRelativeMouseMode(window));
    CHECK(!SDL_GetMouse()->relative_mode);

    REQUIRE(SDL_SetWindowRelativeMouseMode(window, true));
    REQUIRE(SDL_GetMouse()->relative_mode);
    REQUIRE(SDL_RecreateWindow(window, SDL_GetWindowFlags(window)));
    CHECK(SDL_GetWindowMouseGrab(window));
    CHECK(SDL_GetWindowRelativeMouseMode(window));
    CHECK(SDL_GetMouse()->relative_mode);

    CHECK(SDL_SetWindowRelativeMouseMode(window, false));
    CHECK(!SDL_GetWindowRelativeMouseMode(window));
    CHECK(!SDL_GetMouse()->relative_mode);

    SDL_Quit();
}

/* The app selects a mode for a window that is already fullscreen. */
static void set_fullscreen_mode_reports_failure(void)
{
    SDL_Window *window;

    StartVideo();
    window = CreateTestWindow();
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));

    CHECK(SetFullscreenMode(window, 0, 640, 480));
    CHECK(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);

    /* The monitor doesn't support the mode */
    refuse_modes = true;
    SDL_ClearError();
    CHECK(!SetFullscreenMode(window, 0, 800, 600));
    CHECK(SDL_strcmp(SDL_GetError(), "refused") == 0);
    refuse_modes = false;
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);

    /* The window can't use the mode */
    REQUIRE(SDL_SetWindowFullscreenMode(window, NULL));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));
    refuse_fullscreen = true;
    SDL_ClearError();
    CHECK(!SetFullscreenMode(window, 0, 640, 480));
    CHECK(SDL_strcmp(SDL_GetError(), "refused") == 0);
    refuse_fullscreen = false;
    CHECK(!IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);

    /* If the window isn't fullscreen anymore, the mode is for the next time and nothing went wrong */
    REQUIRE(SDL_SetWindowFullscreenMode(window, NULL));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));
    left_fullscreen = true;
    CHECK(SetFullscreenMode(window, 0, 640, 480));
    CHECK(!left_fullscreen);
    CHECK(!IsFullscreen(window));
    CHECK(!native_fullscreen);
    CHECK_INT(monitors[0].w, DESKTOP_W);
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);

    SDL_Quit();
}

/* Drivers report the current mode, with the data that they need to set it, when anything about a monitor changes. */
static void desktop_mode_data_while_fullscreen(void)
{
    SDL_Window *window;
    SDL_VideoDisplay *display;
    SDL_DisplayMode mode;
    void *data;

    StartVideo();
    display = SDL_GetVideoDisplay(monitors[0].id);
    data = CreateModeData();
    display->desktop_mode.internal = data;

    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 0, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));

    /* This mode isn't the desktop, so its data isn't needed */
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = 640;
    mode.h = 480;
    mode.internal = CreateModeData();
    SDL_SetDesktopDisplayMode(display, &mode);
    CHECK(watched_data_freed);
    CHECK_INT(GetDesktopWidth(0), DESKTOP_W);
    CHECK(display->desktop_mode.internal == data);

    /* It's stored after leaving fullscreen */
    REQUIRE(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(monitors[0].w, DESKTOP_W);
    mode.w = 800;
    mode.h = 600;
    mode.internal = CreateModeData();
    SDL_SetDesktopDisplayMode(display, &mode);
    CHECK_INT(GetDesktopWidth(0), 800);
    CHECK(display->desktop_mode.internal == mode.internal);
    CHECK(!watched_data_freed);

    SDL_Quit();
}

/* On Wayland, SDL only scales the window for other modes, so any change of the monitor is a new desktop mode. */
static void desktop_change_with_emulated_mode(void)
{
    SDL_VideoDevice *device;
    SDL_Window *window;

    StartVideo();
    device = SDL_GetVideoDevice();
    device->device_caps |= VIDEO_DEVICE_CAPS_MODE_SWITCHING_EMULATED;
    window = CreateTestWindow();
    REQUIRE(SetFullscreenMode(window, 0, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));
    CHECK_INT(monitors[0].w, DESKTOP_W);

    /* A desktop resize must not replace the visible emulated mode. */
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->w, 640);
    SDL_FlushEvent(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED);
    SDL_FlushEvent(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED);
    ReportDesktopSize(0, 800, 600);
    CHECK_INT(GetDesktopWidth(0), 800);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->w, 640);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->h, 480);
    CHECK(SDL_HasEvent(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED));
    CHECK(!SDL_HasEvent(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED));

    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(GetDesktopWidth(0), 800);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->w, 800);
    CHECK_INT(SDL_GetCurrentDisplayMode(monitors[0].id)->h, 600);
    CHECK(SDL_HasEvent(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED));

    /* XWayland changes the mode that X11 clients see, so this one is temporary */
    device->name = "x11";
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(IsFullscreen(window));
    CHECK_INT(monitors[0].w, 640);
    ReportDesktopSize(0, 640, 480);
    CHECK_INT(GetDesktopWidth(0), 800);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(monitors[0].w, 800);

    SDL_Quit();
}

static SDL_DisplayID GetDisplayForPosition(int x, int y)
{
    SDL_Point point;

    point.x = x;
    point.y = y;
    return SDL_GetDisplayForPoint(&point);
}

/* Any position has a closest display. The monitors go from 0 to 1023 and from 1024 to 2047. */
static void closest_display_of_far_position(void)
{
    static const SDL_Rect right = { SDL_MAX_SINT32 - 10, 0, 100, 100 };
    static const SDL_Rect below = { 10, SDL_MAX_SINT32 - 10, 100, 100 };
    SDL_Window *window;

    StartVideo();
    CHECK_INT(GetDisplayForPosition(500, 500), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(1500, 500), monitors[1].id);
    CHECK_INT(GetDisplayForPosition(-30000, -30000), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(30000, 30000), monitors[1].id);

    CHECK_INT(GetDisplayForPosition(-32500, -32500), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(-46000, 10), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(48000, 10), monitors[1].id);
    CHECK_INT(GetDisplayForPosition(SDL_MIN_SINT32, SDL_MIN_SINT32), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(SDL_MAX_SINT32, SDL_MAX_SINT32), monitors[1].id);
    CHECK_INT(SDL_GetDisplayForRect(&right), monitors[1].id);

    window = CreateTestWindow();
    CHECK(SDL_SetWindowPosition(window, -46000, 10));
    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[0].id);

    /* The second monitor goes from 768 to 1535 if it's below the first one */
    monitors[1].x = 0;
    monitors[1].y = DESKTOP_H;
    CHECK_INT(GetDisplayForPosition(10, -30000), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(10, 30000), monitors[1].id);
    CHECK_INT(GetDisplayForPosition(10, -46000), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(10, 47500), monitors[1].id);
    CHECK_INT(GetDisplayForPosition(SDL_MIN_SINT32, SDL_MIN_SINT32), monitors[0].id);
    CHECK_INT(GetDisplayForPosition(SDL_MAX_SINT32, SDL_MAX_SINT32), monitors[1].id);
    CHECK_INT(SDL_GetDisplayForRect(&below), monitors[1].id);

    SDL_Quit();
}

static void *TEST_GetWindowICCProfile(SDL_VideoDevice *_this, SDL_Window *window, size_t *size)
{
    *size = 4;
    return SDL_strdup(window->title);
}

/* Fails like all other functions that need a window. */
static void icc_profile_of_invalid_window(void)
{
    SDL_Window *window;
    size_t size = 0;
    char *profile;

    REQUIRE(!SDL_WasInit(SDL_INIT_VIDEO));
    SDL_ClearError();
    CHECK(SDL_GetWindowICCProfile(NULL, &size) == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "Video subsystem has not been initialized") == 0);

    StartVideo();
    SDL_GetVideoDevice()->GetWindowICCProfile = TEST_GetWindowICCProfile;
    window = CreateTestWindow();
    profile = SDL_GetWindowICCProfile(window, &size);
    REQUIRE(profile != NULL);
    CHECK(SDL_strcmp(profile, "test") == 0);
    CHECK(size == 4);
    SDL_free(profile);

    CHECK(SDL_GetWindowICCProfile(NULL, &size) == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "Invalid window") == 0);
    SDL_DestroyWindow(window);
    SDL_ClearError();
    CHECK(SDL_GetWindowICCProfile(window, &size) == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "Invalid window") == 0);

    SDL_Quit();
}

/* A popup window needs a flag that tells its type. */
static void rejected_popup_window(void)
{
    SDL_PropertiesID first, second;
    SDL_Window *parent;
    SDL_Window *popup;

    StartVideo();
    SDL_GetVideoDevice()->device_caps |= VIDEO_DEVICE_CAPS_HAS_POPUP_WINDOW_SUPPORT;
    parent = CreateTestWindow();

    /* New properties get the next ID, so this shows whether the function has created some and kept them */
    first = SDL_CreateProperties();
    CHECK(SDL_CreatePopupWindow(parent, 0, 0, 10, 10, 0) == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "SDL_WINDOW_TOOLTIP") != NULL);
    CHECK(SDL_CreatePopupWindow(parent, 0, 0, 10, 10, SDL_WINDOW_RESIZABLE) == NULL);
    second = SDL_CreateProperties();
    CHECK_INT(second, first + 1);
    SDL_DestroyProperties(first);
    SDL_DestroyProperties(second);

    popup = SDL_CreatePopupWindow(parent, 5, 6, 10, 20, SDL_WINDOW_TOOLTIP);
    REQUIRE(popup != NULL);
    CHECK(SDL_GetWindowParent(popup) == parent);
    CHECK((SDL_GetWindowFlags(popup) & SDL_WINDOW_TOOLTIP) != 0);

    SDL_Quit();
}

/* The second monitor has another scale and brightness. */
static void StartVideoWithPopups(void)
{
    static const SDL_HDROutputProperties HDR = { 1.0f, 4.0f };
    SDL_VideoDisplay *display;

    StartVideo();
    SDL_GetVideoDevice()->device_caps |= VIDEO_DEVICE_CAPS_HAS_POPUP_WINDOW_SUPPORT;
    display = SDL_GetVideoDisplay(monitors[1].id);
    SDL_SetDisplayContentScale(display, 2.0f);
    SDL_SetDisplayHDRProperties(display, &HDR);
}

static void CheckWindowDisplay(SDL_Window *window, int monitor)
{
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);

    CHECK_INT(SDL_GetDisplayForWindow(window), monitors[monitor].id);
    CHECK(SDL_GetWindowDisplayScale(window) == (monitor ? 2.0f : 1.0f));
    CHECK(SDL_GetBooleanProperty(props, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false) == (monitor == 1));
    CHECK(SDL_GetFloatProperty(props, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0.0f) == (monitor ? 4.0f : 1.0f));
}

/* The position of a popup is relative to its parent. This driver sends no events for a new window, and neither does
   Cocoa, if the window is where it should be. */
static void popup_on_second_display(void)
{
    SDL_PropertiesID props;
    SDL_Window *parent;
    SDL_Window *menu;
    SDL_Window *submenu;
    SDL_Window *tooltip;
    SDL_Window *utility;

    StartVideoWithPopups();
    parent = CreateTestWindow();
    CheckWindowDisplay(parent, 0);
    tooltip = SDL_CreatePopupWindow(parent, 10, 10, 50, 50, SDL_WINDOW_TOOLTIP);
    REQUIRE(tooltip != NULL);
    CheckWindowDisplay(tooltip, 0);
    SDL_DestroyWindow(tooltip);

    REQUIRE(SDL_SetWindowPosition(parent, DESKTOP_W + 100, 100));
    CheckWindowDisplay(parent, 1);
    tooltip = SDL_CreatePopupWindow(parent, 10, 10, 50, 50, SDL_WINDOW_TOOLTIP);
    REQUIRE(tooltip != NULL);
    CheckWindowDisplay(tooltip, 1);
    menu = SDL_CreatePopupWindow(parent, 10, 10, 50, 50, SDL_WINDOW_POPUP_MENU);
    REQUIRE(menu != NULL);
    CheckWindowDisplay(menu, 1);
    submenu = SDL_CreatePopupWindow(menu, 10, 10, 50, 50, SDL_WINDOW_POPUP_MENU);
    REQUIRE(submenu != NULL);
    CheckWindowDisplay(submenu, 1);

    /* All other windows have a position on the desktop, even if they have a parent */
    props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_PARENT_POINTER, parent);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_UTILITY_BOOLEAN, true);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, 10);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, 10);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 50);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 50);
    utility = SDL_CreateWindowWithProperties(props);
    REQUIRE(utility != NULL);
    CheckWindowDisplay(utility, 0);
    CHECK(SDL_GetWindowParent(utility) == parent);
    SDL_DestroyProperties(props);

    SDL_Quit();
}

/* A window keeps its display until most of it is on another one. */
static void popup_moved_to_second_display(void)
{
    SDL_Window *parent;
    SDL_Window *popup;

    StartVideoWithPopups();
    parent = CreateTestWindow();
    REQUIRE(SDL_SetWindowPosition(parent, 500, 100));
    popup = SDL_CreatePopupWindow(parent, 0, 0, 100, 100, SDL_WINDOW_TOOLTIP);
    REQUIRE(popup != NULL);
    CheckWindowDisplay(popup, 0);

    /* At 994 on the desktop, 70 of 100 pixels are on the second monitor, which starts at 1024 */
    CHECK(SDL_SetWindowPosition(popup, 494, 0));
    CHECK(SDL_GetWindowDisplayScale(popup) == 1.0f);
    CHECK(SDL_SetWindowPosition(popup, 514, 0));
    CheckWindowDisplay(popup, 1);
    CHECK(SDL_SetWindowPosition(popup, 0, 0));
    CheckWindowDisplay(popup, 0);

    /* The offset can be about as large as the first monitor */
    CHECK(SDL_SetWindowPosition(popup, 980, 0));
    CheckWindowDisplay(popup, 1);

    SDL_Quit();
}

static void TEST_MinimizeWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_MINIMIZED, 0, 0);
}

static bool IsMinimized(SDL_Window *window)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
}

/* A window is fullscreen on the second monitor, and its place on the desktop is on the first one. */
static void leave_fullscreen_to_other_display(void)
{
    SDL_Window *game;
    SDL_Window *other;

    StartVideo();
    SDL_GetVideoDevice()->MinimizeWindow = TEST_MinimizeWindow;
    other = CreateTestWindow();
    game = CreateTestWindow();
    REQUIRE(SetFullscreenMode(game, 1, 640, 480));
    REQUIRE(SDL_SetWindowFullscreen(game, true));
    REQUIRE(SDL_GetDisplayForWindow(game) == monitors[1].id);
    REQUIRE(SDL_SetWindowFullscreen(other, true));
    REQUIRE(SDL_GetDisplayForWindow(other) == monitors[0].id);

    /* The windows can overlap, because only one of them is fullscreen now */
    CHECK(SDL_SetWindowFullscreen(game, false));
    CHECK(!IsFullscreen(game));
    CHECK_INT(SDL_GetDisplayForWindow(game), monitors[0].id);
    CHECK_INT(monitors[1].w, DESKTOP_W);
    CHECK(IsFullscreen(other));
    CHECK(!IsMinimized(other));

    CHECK(SDL_SetWindowFullscreen(other, false));
    CHECK(SDL_SetWindowFullscreen(other, true));
    CHECK(IsFullscreen(other));
    CHECK(!IsMinimized(other));
    CHECK(!IsMinimized(game));

    /* Two fullscreen windows can't be on the same monitor */
    CHECK(SDL_SetWindowFullscreen(game, true));
    CHECK(!IsMinimized(other));
    SDL_SendWindowEvent(game, SDL_EVENT_WINDOW_MOVED, 0, 0);
    CHECK_INT(SDL_GetDisplayForWindow(game), monitors[0].id);
    CHECK(IsFullscreen(game));
    CHECK(!IsMinimized(game));
    CHECK(IsMinimized(other));

    SDL_Quit();
}

static void MinimizeWindowAndRemoveDisplay(SDL_VideoDevice *_this, SDL_Window *window)
{
    TEST_MinimizeWindow(_this, window);
    if (display_to_remove) {
        SDL_DelVideoDisplay(display_to_remove, true);
        display_to_remove = 0;
    }
}

/* Two windows share a monitor that was unplugged, and the driver handles that event when it minimizes the first one. */
static void remove_display_while_minimizing(void)
{
    SDL_DisplayMode mode;
    SDL_Window *game;
    SDL_Window *other;
    int i;

    StartVideo();
    SDL_GetVideoDevice()->MinimizeWindow = MinimizeWindowAndRemoveDisplay;
    mode = *SDL_GetDesktopDisplayMode(monitors[0].id);

    for (i = 0; i < 2; ++i) {
        other = CreateTestWindow();
        REQUIRE(SDL_SetWindowPosition(other, monitors[1].x + 50, 60));
        REQUIRE(SDL_SetWindowFullscreen(other, true));
        REQUIRE(SDL_GetDisplayForWindow(other) == monitors[1].id);

        game = CreateTestWindow();
        if (i == 0) {
            REQUIRE(SDL_SetWindowPosition(game, monitors[1].x + 50, 60));
        } else {
            REQUIRE(SetFullscreenMode(game, 1, 640, 480));
        }
        WatchDisplay(1);
        display_to_remove = monitors[1].id;
        CHECK(SDL_SetWindowFullscreen(game, true));
        CHECK_INT(display_to_remove, 0);
        CHECK(!FreedDisplayWasChanged());

        /* The mode is gone with the monitor */
        CHECK(IsFullscreen(game));
        CHECK(IsMinimized(other));
        CHECK(SDL_GetWindowFullscreenMode(game) == NULL);
        CHECK_INT(SDL_GetDisplayForWindow(game), monitors[0].id);
        CHECK(SDL_GetVideoDisplay(monitors[0].id)->fullscreen_window == game);
        CHECK_INT(monitors[0].w, DESKTOP_W);
        CHECK(SDL_SetWindowFullscreen(game, false));
        CHECK(!IsFullscreen(game));
        SDL_DestroyWindow(game);
        SDL_DestroyWindow(other);

        monitors[1].id = SDL_AddBasicVideoDisplay(&mode);
    }

    /* The user moves a fullscreen window to that monitor, and one of the two monitors is unplugged */
    for (i = 1; i >= 0; --i) {
        other = CreateTestWindow();
        REQUIRE(SDL_SetWindowPosition(other, monitors[1].x + 50, 60));
        REQUIRE(SDL_SetWindowFullscreen(other, true));
        REQUIRE(SDL_GetDisplayForWindow(other) == monitors[1].id);
        game = CreateTestWindow();
        REQUIRE(SDL_SetWindowFullscreen(game, true));
        REQUIRE(SDL_GetDisplayForWindow(game) == monitors[0].id);
        WatchDisplay(i);
        display_to_remove = monitors[i].id;
        SDL_SendWindowEvent(game, SDL_EVENT_WINDOW_MOVED, monitors[1].x, 0);
        CHECK_INT(display_to_remove, 0);
        CHECK(!FreedDisplayWasChanged());
        CHECK(IsFullscreen(game));
        CHECK(IsMinimized(other));
        CHECK_INT(SDL_GetDisplayForWindow(game), monitors[1 - i].id);
        CHECK(SDL_GetVideoDisplay(monitors[1 - i].id)->fullscreen_window == game);
        SDL_DestroyWindow(game);
        SDL_DestroyWindow(other);

        monitors[i].id = SDL_AddBasicVideoDisplay(&mode);
    }

    SDL_Quit();
}

static void *new_block;

static void MinimizeWindowAndUpdateModes(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_VideoDisplay *display = SDL_GetVideoDisplay(monitors[1].id);
    const size_t size = display->max_fullscreen_modes * sizeof(*display->fullscreen_modes);

    TEST_MinimizeWindow(_this, window);
    if (!new_block) {
        SDL_ResetFullscreenDisplayModes(display);
        new_block = SDL_malloc(size); /* The new array is likely to be somewhere else */
    }
}

/* As before, but the monitor is still there and the driver gets a new list of its modes. */
static void update_modes_while_minimizing(void)
{
    SDL_Window *game;
    SDL_Window *other;

    StartVideo();
    SDL_GetVideoDevice()->MinimizeWindow = MinimizeWindowAndUpdateModes;
    other = CreateTestWindow();
    REQUIRE(SDL_SetWindowPosition(other, monitors[1].x + 50, 60));
    REQUIRE(SDL_SetWindowFullscreen(other, true));
    game = CreateTestWindow();
    REQUIRE(SetFullscreenMode(game, 1, 640, 480));

    CHECK(SDL_SetWindowFullscreen(game, true));
    REQUIRE(new_block != NULL);
    CHECK(IsFullscreen(game));
    CHECK_INT(monitors[1].w, 640);

    SDL_free(new_block);
    SDL_Quit();
}

/* The number of times that the driver has loaded a library, minus the number of times that it unloaded one */
static int loaded_libraries;

static bool TEST_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    ++loaded_libraries;
    return true;
}

static void TEST_UnloadLibrary(SDL_VideoDevice *_this)
{
    --loaded_libraries;
}

static SDL_GLContext TEST_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

static bool TEST_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance, const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    return false;
}

static SDL_calloc_func original_calloc;
static bool no_memory_for_windows;

static void *SDLCALL WindowCalloc(size_t count, size_t size)
{
    if (no_memory_for_windows && size == sizeof(SDL_Window)) {
        return NULL;
    }
    return original_calloc(count, size);
}

/* The library that was loaded for the window isn't needed. */
static void no_memory_for_window(void)
{
    static const SDL_WindowFlags flags[] = { SDL_WINDOW_OPENGL, SDL_WINDOW_VULKAN };
    SDL_malloc_func malloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_VideoDevice *device;
    SDL_Window *window;
    int i;

    SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, WindowCalloc, realloc_func, free_func));
    StartVideo();
    device = SDL_GetVideoDevice();
    device->GL_LoadLibrary = TEST_LoadLibrary;
    device->GL_UnloadLibrary = TEST_UnloadLibrary;
    device->GL_CreateContext = TEST_CreateContext;
    device->Vulkan_LoadLibrary = TEST_LoadLibrary;
    device->Vulkan_UnloadLibrary = TEST_UnloadLibrary;
    device->Vulkan_CreateSurface = TEST_CreateSurface;

    for (i = 0; i < SDL_arraysize(flags); ++i) {
        window = SDL_CreateWindow("test", 200, 100, flags[i]);
        REQUIRE(window != NULL);
        CHECK_INT(loaded_libraries, 1);

        /* The first window still needs the library */
        no_memory_for_windows = true;
        CHECK(SDL_CreateWindow("test", 200, 100, flags[i]) == NULL);
        CHECK_INT(loaded_libraries, 1);
        SDL_DestroyWindow(window);
        CHECK_INT(loaded_libraries, 0);

        CHECK(SDL_CreateWindow("test", 200, 100, flags[i]) == NULL);
        CHECK_INT(loaded_libraries, 0);
        no_memory_for_windows = false;
        loaded_libraries = 0;
        device->gl_config.driver_loaded = 0;
        device->vulkan_config.loader_loaded = 0;
    }

    SDL_Quit();
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func));
}

/* The native windows of a driver that doesn't support what the app needs for OpenGL, Vulkan or Metal */
static SDL_WindowFlags unsupported_flags;
static SDL_WindowFlags unsupported_library;
static int num_native_windows;

static bool TEST_CreateNativeWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    REQUIRE(window->internal == NULL);
    if (window->flags & unsupported_flags) {
        return SDL_SetError("unsupported");
    }
    window->internal = (SDL_WindowData *)&num_native_windows;
    ++num_native_windows;
    return true;
}

static void TEST_DestroyNativeWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (window->internal) {
        window->internal = NULL;
        --num_native_windows;
    }
}

static bool TEST_LoadOpenGL(SDL_VideoDevice *_this, const char *path)
{
    if (unsupported_library & SDL_WINDOW_OPENGL) {
        ++loaded_libraries; /* SDL_GL_LoadLibrary() also calls GL_UnloadLibrary() if this fails */
        return SDL_SetError("unsupported");
    }
    return TEST_LoadLibrary(_this, path);
}

static bool TEST_LoadVulkan(SDL_VideoDevice *_this, const char *path)
{
    if (unsupported_library & SDL_WINDOW_VULKAN) {
        return SDL_SetError("unsupported");
    }
    return TEST_LoadLibrary(_this, path);
}

static SDL_MetalView TEST_CreateMetalView(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

/* SDL_CreateRenderer() replaces the native window, but the new one can't be created. The app still needs a window. */
static void CheckFailedRecreation(SDL_WindowFlags old_flags, SDL_WindowFlags new_flags, bool library_fails)
{
    const SDL_WindowFlags all_graphics_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_VULKAN | SDL_WINDOW_METAL;
    SDL_Window *window, *other;
    int libraries;

    /* The other window keeps its library */
    other = SDL_CreateWindow("other", 200, 100, old_flags);
    REQUIRE(other != NULL);
    libraries = loaded_libraries;
    window = SDL_CreateWindow("test", 200, 100, old_flags | SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);

    if (library_fails) {
        unsupported_library = new_flags;
    } else {
        unsupported_flags = new_flags;
    }
    SDL_ClearError();
    CHECK(!SDL_RecreateWindow(window, (SDL_GetWindowFlags(window) & ~all_graphics_flags) | new_flags));
    CHECK(SDL_strcmp(SDL_GetError(), "unsupported") == 0);
    unsupported_library = 0;
    unsupported_flags = 0;

    CHECK(window->internal != NULL);
    CHECK_INT(num_native_windows, 2);
    CHECK_INT(SDL_GetWindowFlags(window) & (all_graphics_flags | SDL_WINDOW_HIDDEN), 0);
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_RESIZABLE);
    CHECK_INT(loaded_libraries, libraries);

    SDL_DestroyWindow(window);
    CHECK_INT(num_native_windows, 1);
    CHECK_INT(loaded_libraries, libraries);
    SDL_DestroyWindow(other);
    CHECK_INT(num_native_windows, 0);
    CHECK_INT(loaded_libraries, 0);
}

static void recreate_window_fails(void)
{
    SDL_VideoDevice *device;

    StartVideo();
    device = SDL_GetVideoDevice();
    device->CreateSDLWindow = TEST_CreateNativeWindow;
    device->DestroyWindow = TEST_DestroyNativeWindow;
    device->GL_LoadLibrary = TEST_LoadOpenGL;
    device->GL_UnloadLibrary = TEST_UnloadLibrary;
    device->GL_CreateContext = TEST_CreateContext;
    device->Vulkan_LoadLibrary = TEST_LoadVulkan;
    device->Vulkan_UnloadLibrary = TEST_UnloadLibrary;
    device->Vulkan_CreateSurface = TEST_CreateSurface;
    device->Metal_CreateView = TEST_CreateMetalView;

    CheckFailedRecreation(0, SDL_WINDOW_OPENGL, false);
    CheckFailedRecreation(0, SDL_WINDOW_OPENGL, true);
    CheckFailedRecreation(0, SDL_WINDOW_VULKAN, false);
    CheckFailedRecreation(0, SDL_WINDOW_VULKAN, true);
    CheckFailedRecreation(0, SDL_WINDOW_METAL, false);
    CheckFailedRecreation(SDL_WINDOW_OPENGL, SDL_WINDOW_OPENGL, false);
    CheckFailedRecreation(SDL_WINDOW_OPENGL, SDL_WINDOW_VULKAN, true);
    CheckFailedRecreation(SDL_WINDOW_VULKAN, SDL_WINDOW_OPENGL, true);

    SDL_Quit();
}

static SDL_malloc_func original_malloc;
static SDL_realloc_func original_realloc;
static int allocations_left = -1; /* The allocation after these fails, -1 if none should fail */
static bool allocation_failed;

static bool FailAllocation(void)
{
    if (allocations_left < 0 || allocations_left-- > 0) {
        return false;
    }
    allocation_failed = true;
    return true;
}

static void *SDLCALL OptionsMalloc(size_t size)
{
    return FailAllocation() ? NULL : original_malloc(size);
}

static void *SDLCALL OptionsCalloc(size_t count, size_t size)
{
    if (size == sizeof(SDL_Window)) {
        /* All options are stored now, and this is about nothing else */
        allocations_left = -1;
    }
    return FailAllocation() ? NULL : original_calloc(count, size);
}

static void *SDLCALL OptionsRealloc(void *mem, size_t size)
{
    return FailAllocation() ? NULL : original_realloc(mem, size);
}

/* A window has everything that was requested, or it isn't created. */
static void no_memory_for_window_options(void)
{
    SDL_free_func free_func;
    SDL_Window *parent;
    SDL_Window *window;
    int popup;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(OptionsMalloc, OptionsCalloc, OptionsRealloc, free_func));
    StartVideo();
    SDL_GetVideoDevice()->device_caps |= VIDEO_DEVICE_CAPS_HAS_POPUP_WINDOW_SUPPORT;
    parent = CreateTestWindow();

    for (popup = 0; popup < 2; ++popup) {
        int count = 0;

        /* Every allocation for the options fails once, and there is enough memory in the last pass */
        do {
            allocation_failed = false;
            allocations_left = count++;
            if (popup) {
                window = SDL_CreatePopupWindow(parent, 5, 6, 10, 20, SDL_WINDOW_TOOLTIP);
            } else {
                window = SDL_CreateWindow("options", 300, 150, SDL_WINDOW_RESIZABLE);
            }
            allocations_left = -1;

            if (window) {
                int x = -1, y = -1, w = -1, h = -1;
                const SDL_WindowFlags flags = SDL_GetWindowFlags(window);

                SDL_GetWindowPosition(window, &x, &y);
                SDL_GetWindowSize(window, &w, &h);
                if (popup) {
                    CHECK(SDL_GetWindowParent(window) == parent);
                    CHECK(x == 5 && y == 6 && w == 10 && h == 20);
                    CHECK((flags & SDL_WINDOW_TOOLTIP) != 0);
                } else {
                    CHECK(SDL_strcmp(SDL_GetWindowTitle(window), "options") == 0);
                    CHECK(w == 300 && h == 150);
                    CHECK((flags & SDL_WINDOW_RESIZABLE) != 0);
                }
                SDL_DestroyWindow(window);
            } else {
                REQUIRE(allocation_failed);
            }
        } while (allocation_failed);
        CHECK(count > 5);
    }

    SDL_Quit();
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, free_func));
}

static int screen_keyboard_show_count;
static SDL_TextInputType screen_keyboard_last_type;

static bool TEST_HasScreenKeyboardSupport(SDL_VideoDevice *_this)
{
    (void)_this;
    return true;
}

static void TEST_ShowScreenKeyboard(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    (void)_this;
    (void)window;
    screen_keyboard_show_count++;
    screen_keyboard_last_type = SDL_GetTextInputType(props);
    SDL_SendScreenKeyboardShown();
}

static void TEST_HideScreenKeyboard(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    (void)window;
    SDL_SendScreenKeyboardHidden();
}

static void screen_keyboard_updates_text_input_type(void)
{
    SDL_VideoDevice *device;
    SDL_Window *window;
    SDL_PropertiesID props_text;
    SDL_PropertiesID props_num;

    screen_keyboard_show_count = 0;
    screen_keyboard_last_type = SDL_TEXTINPUT_TYPE_TEXT;

    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");
    StartVideo();
    device = SDL_GetVideoDevice();
    device->HasScreenKeyboardSupport = TEST_HasScreenKeyboardSupport;
    device->ShowScreenKeyboard = TEST_ShowScreenKeyboard;
    device->HideScreenKeyboard = TEST_HideScreenKeyboard;

    window = CreateTestWindow();
    props_text = SDL_CreateProperties();
    props_num = SDL_CreateProperties();
    REQUIRE(props_text != 0 && props_num != 0);
    REQUIRE(SDL_SetNumberProperty(props_text, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT));
    REQUIRE(SDL_SetNumberProperty(props_num, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_NUMBER));

    CHECK(SDL_StartTextInputWithProperties(window, props_text));
    CHECK_INT(screen_keyboard_show_count, 1);
    CHECK_INT((int)screen_keyboard_last_type, (int)SDL_TEXTINPUT_TYPE_TEXT);
    CHECK(SDL_ScreenKeyboardShown(window));

    /* Updating text input properties while the screen keyboard is already shown must notify the driver */
    CHECK(SDL_StartTextInputWithProperties(window, props_num));
    CHECK_INT(screen_keyboard_show_count, 2);
    CHECK_INT((int)screen_keyboard_last_type, (int)SDL_TEXTINPUT_TYPE_NUMBER);
    CHECK(SDL_ScreenKeyboardShown(window));

    CHECK(SDL_StopTextInput(window));
    CHECK(!SDL_ScreenKeyboardShown(window));

    SDL_DestroyProperties(props_text);
    SDL_DestroyProperties(props_num);
    SDL_Quit();
}

static void (*original_video_quit)(SDL_VideoDevice *);
static bool keyboard_removed_by_driver;

static void QuitWithKeyboard(SDL_VideoDevice *device)
{
    int count;
    SDL_KeyboardID *ids = SDL_GetKeyboards(&count);
    for (int i = 0; ids && i < count; ++i) {
        if (ids[i] == 12345) {
            SDL_RemoveKeyboard(ids[i]);
            keyboard_removed_by_driver = true;
        }
    }
    SDL_free(ids);
    if (original_video_quit) {
        original_video_quit(device);
    }
}

static void keyboard_shutdown_order(void)
{
    SDL_VideoDevice *device;
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    device = SDL_GetVideoDevice();
    SDL_AddKeyboard(12345, "Test keyboard");
    original_video_quit = device->VideoQuit;
    device->VideoQuit = QuitWithKeyboard;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    CHECK(keyboard_removed_by_driver);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CHECK(SDL_GetKeyboardNameForID(12345) == NULL);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "keyboard_shutdown_order", keyboard_shutdown_order },
    { "desktop_change_after_switching_display", desktop_change_after_switching_display },
    { "move_exclusive_fullscreen_window", move_exclusive_fullscreen_window },
    { "fullscreen_refused_by_driver", fullscreen_refused_by_driver },
    { "fullscreen_mode_refused_by_driver", fullscreen_mode_refused_by_driver },
    { "fullscreen_with_mode_of_removed_display", fullscreen_with_mode_of_removed_display },
    { "remove_display_of_fullscreen_window", remove_display_of_fullscreen_window },
    { "leave_fullscreen_on_removed_display", leave_fullscreen_on_removed_display },
    { "remove_display_while_changing_fullscreen", remove_display_while_changing_fullscreen },
    { "remove_display_while_changing_mode", remove_display_while_changing_mode },
    { "recreate_window_keeps_relative_mouse_mode", recreate_window_keeps_relative_mouse_mode },
    { "recreate_window_fails", recreate_window_fails },
    { "set_fullscreen_mode_reports_failure", set_fullscreen_mode_reports_failure },
    { "desktop_mode_data_while_fullscreen", desktop_mode_data_while_fullscreen },
    { "desktop_change_with_emulated_mode", desktop_change_with_emulated_mode },
    { "closest_display_of_far_position", closest_display_of_far_position },
    { "icc_profile_of_invalid_window", icc_profile_of_invalid_window },
    { "rejected_popup_window", rejected_popup_window },
    { "popup_on_second_display", popup_on_second_display },
    { "popup_moved_to_second_display", popup_moved_to_second_display },
    { "leave_fullscreen_to_other_display", leave_fullscreen_to_other_display },
    { "remove_display_while_minimizing", remove_display_while_minimizing },
    { "update_modes_while_minimizing", update_modes_while_minimizing },
    { "no_memory_for_window", no_memory_for_window },
    { "no_memory_for_window_options", no_memory_for_window_options },
    { "screen_keyboard_updates_text_input_type", screen_keyboard_updates_text_input_type },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
