/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Displays and windows on iOS */

#include "SDL_internal.h"

/* The library has a function with this name for the other systems */
#undef SDL_OnApplicationDidChangeStatusBarOrientation
#define SDL_OnApplicationDidChangeStatusBarOrientation UIKit_OnApplicationDidChangeStatusBarOrientation
extern void SDL_OnApplicationDidChangeStatusBarOrientation(void);

#define SDL_PLATFORM_IOS        1
#define SDL_VIDEO_DRIVER_UIKIT  1

#include "../../../src/video/uikit/SDL_uikitmodes.m"
#include "../../../src/video/uikit/SDL_uikitwindow.h"

#include "../regression.h"

@implementation SDL_UIKitWindowData

@end

/* The real one also makes the views and the view controller of the window */
static bool SetupWindowData(SDL_VideoDevice *_this, SDL_Window *window, UIWindow *uiwindow, SDL_PropertiesID create_props, bool created)
{
    SDL_UIKitWindowData *data = [[SDL_UIKitWindowData alloc] init];

    data.uiwindow = uiwindow;
    window->internal = (SDL_WindowData *)CFBridgingRetain(data);
    return true;
}

#include "uikitwindow_functions.h"

static UIInterfaceOrientation interface_orientation = UIInterfaceOrientationPortrait;

UIInterfaceOrientation UIKit_GetInterfaceOrientation(void)
{
    return interface_orientation;
}

UIWindowScene *UIKit_GetActiveWindowScene(void)
{
    return nil;
}

UIWindowScene *UIKit_GetWindowSceneForScreen(UIScreen *screen)
{
    UIWindowScene *scene = [[UIWindowScene alloc] init];

    scene.screen = screen;
    return scene;
}

bool UIKit_HasExternalDisplayAccessory(void)
{
    return false;
}

/* A video driver with the functions that are tested here. It has the place of the dummy driver. */

static void Test_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (window->internal) {
        CFRelease(window->internal);
        window->internal = NULL;
    }
}

static void Test_PumpEvents(SDL_VideoDevice *_this)
{
}

static void Test_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *Test_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));

    if (device) {
        device->VideoInit = UIKit_InitModes;
        device->VideoQuit = UIKit_QuitModes;
        device->GetDisplayModes = UIKit_GetDisplayModes;
        device->SetDisplayMode = UIKit_SetDisplayMode;
        device->GetDisplayUsableBounds = UIKit_GetDisplayUsableBounds;
        device->CreateSDLWindow = UIKit_CreateWindow;
        device->DestroyWindow = Test_DestroyWindow;
        device->GetDisplayForWindow = UIKit_GetDisplayForWindow;
        device->PumpEvents = Test_PumpEvents;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "uikit", "SDL UIKit video driver",
    Test_CreateDevice,
    NULL,
    false
};

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

static UIScreenMode *create_mode(CGFloat w, CGFloat h)
{
    UIScreenMode *mode = [[UIScreenMode alloc] init];

    mode.size = CGSizeMake(w, h);
    return mode;
}

static void init_video(void)
{
    [UIScreen setFakeScreens:@[ [[UIScreen alloc] initWithFakeModes:@[ create_mode(400, 800) ]] ]];
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "uikit", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

static void check_num_displays(int expected)
{
    int num_displays = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&num_displays);

    CHECK(displays != NULL);
    CHECK_INT(num_displays, expected);
    SDL_free(displays);
}

static void check_num_modes(SDL_DisplayID display, int expected)
{
    int num_modes = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &num_modes);

    CHECK(modes != NULL);
    CHECK_INT(num_modes, expected);
    SDL_free(modes);
}

/* The objects that belong to the modes of a display are released when it is removed. */
static void test_remove_display(void)
{
    int i;

    @autoreleasepool {
        init_video();
        check_num_displays(1);
        check_num_modes(SDL_GetPrimaryDisplay(), 2); /* Landscape as well */
    }
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 1);
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 3);
    CHECK_INT(FakeObjC_CountObjects("UIScreenMode"), 1);

    for (i = 0; i < 2; ++i) {
        @autoreleasepool {
            UIScreen *screen = [[UIScreen alloc] initWithFakeModes:@[ create_mode(1920, 1080), create_mode(1280, 720) ]];
            SDL_VideoDisplay *display;

            [[NSNotificationCenter defaultCenter] postNotificationName:UIScreenDidConnectNotification object:screen];
            check_num_displays(2);
            display = UIKit_GetVideoDisplayForScreen(screen);
            REQUIRE(display != NULL);
            check_num_modes(display->id, 2);
            CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 6);

            [[NSNotificationCenter defaultCenter] postNotificationName:UIScreenDidDisconnectNotification object:screen];
            check_num_displays(1);
        }
        CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 1);
        CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 3);
        CHECK_INT(FakeObjC_CountObjects("UIScreenMode"), 1);
    }

    SDL_Quit();
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayData"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 0);
}

/* Returns the index of the current mode of a display in its list of modes, or -1 */
static int get_current_mode_index(SDL_VideoDisplay *display)
{
    const SDL_DisplayMode *current = SDL_GetCurrentDisplayMode(display->id);
    int i;

    for (i = 0; i < display->num_fullscreen_modes; ++i) {
        if (&display->fullscreen_modes[i] == current) {
            return i;
        }
    }
    return -1;
}

/* A display in standby gets a mode for the window that is created on it. */
static void test_standby_display_mode(void)
{
    UIScreen *screen = [[UIScreen alloc] initWithFakeModes:@[ create_mode(1920, 1080), create_mode(1280, 720), create_mode(640, 480) ]];
    SDL_VideoDisplay *display;
    SDL_PropertiesID props;
    SDL_Window *window;
    const SDL_DisplayMode *mode;
    int index;

    init_video();
    screen.currentMode = create_mode(0, 0);
    [[NSNotificationCenter defaultCenter] postNotificationName:UIScreenDidConnectNotification object:screen];
    display = UIKit_GetVideoDisplayForScreen(screen);
    REQUIRE(display != NULL);

    /* A display that is in use keeps its mode */
    window = SDL_CreateWindow("main", 200, 200, 0);
    REQUIRE(window != NULL);
    CHECK(SDL_GetDisplayForWindow(window) == SDL_GetPrimaryDisplay());
    CHECK(SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay()) == SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()));
    CHECK_INT([UIScreen mainScreen].currentMode.size.width, 400);

    props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display->id));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display->id));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1000);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 600);
    window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(window != NULL);
    CHECK(SDL_GetDisplayForWindow(window) == display->id);
    CHECK_INT(screen.currentMode.size.width, 1280);
    CHECK_INT(screen.currentMode.size.height, 720);

    /* The current mode has to stay valid, so it's the one in the list of the display */
    index = get_current_mode_index(display);
    CHECK_INT(index, 1);
    if (index >= 0) {
        mode = SDL_GetCurrentDisplayMode(display->id);
        CHECK(mode->displayID == display->id);
        CHECK_INT(mode->w, 1280);
        CHECK_INT(mode->h, 720);
    }

    SDL_Quit();
}

static void rotate_device(UIInterfaceOrientation orientation)
{
    interface_orientation = orientation;
    SDL_OnApplicationDidChangeStatusBarOrientation();
}

/* Returns whether there was exactly one event of a type, with this size, and removes the events of this type */
static bool got_mode_event(Uint32 type, int w, int h)
{
    SDL_Event event;
    int count = 0;
    bool result = false;

    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) > 0) {
        result = (event.display.data1 == w && event.display.data2 == h);
        ++count;
    }
    return result && count == 1;
}

/* Creates a window that has set a fullscreen mode in portrait orientation */
static SDL_Window *create_fullscreen_window(SDL_DisplayID display)
{
    SDL_Window *window = SDL_CreateWindow("test", 400, 800, 0);
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, NULL);

    REQUIRE(window != NULL);
    REQUIRE(modes != NULL && modes[0] != NULL && modes[1] != NULL);
    CHECK(SDL_SetWindowFullscreenMode(window, (modes[0]->w == 400) ? modes[0] : modes[1]));
    CHECK(SDL_SetWindowFullscreen(window, true));
    SDL_free(modes);
    CHECK(SDL_GetCurrentDisplayMode(display) != SDL_GetDesktopDisplayMode(display));
    return window;
}

/* The desktop mode always has the orientation of the device. */
static void test_rotate_fullscreen(void)
{
    SDL_DisplayID display;
    const SDL_DisplayMode *desktop;
    SDL_Window *window;

    init_video();
    display = SDL_GetPrimaryDisplay();
    desktop = SDL_GetDesktopDisplayMode(display);
    REQUIRE(desktop != NULL);
    CHECK_INT(desktop->w, 400);
    CHECK_INT(desktop->h, 800);

    /* No window is fullscreen */
    rotate_device(UIInterfaceOrientationLandscapeLeft);
    CHECK_INT(desktop->w, 800);
    CHECK_INT(desktop->h, 400);
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED, 800, 400));
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, 800, 400));
    rotate_device(UIInterfaceOrientationPortrait);
    CHECK_INT(desktop->w, 400);
    CHECK_INT(desktop->h, 800);
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED, 400, 800));
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, 400, 800));

    /* A window has set a fullscreen mode */
    window = create_fullscreen_window(display);
    rotate_device(UIInterfaceOrientationLandscapeLeft);
    CHECK_INT(desktop->w, 800);
    CHECK_INT(desktop->h, 400);
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED, 800, 400));
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->w, 800);

    /* The desktop mode can only be restored if it has the orientation of the device */
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(SDL_GetCurrentDisplayMode(display) == desktop);

    SDL_Quit();
    CHECK_INT(FakeObjC_CountObjects("SDL_UIKitDisplayModeData"), 0);
}

/* The mode that a window has set is rotated with the device, and the app is told about its new size. */
static void test_rotate_current_mode(void)
{
    SDL_DisplayID display;

    init_video();
    display = SDL_GetPrimaryDisplay();
    create_fullscreen_window(display);
    SDL_FlushEvent(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED);

    rotate_device(UIInterfaceOrientationLandscapeLeft);
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->w, 800);
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->h, 400);
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, 800, 400));

    /* This has the same size */
    rotate_device(UIInterfaceOrientationLandscapeRight);
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->w, 800);
    CHECK(!SDL_HasEvent(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED));

    rotate_device(UIInterfaceOrientationPortrait);
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->w, 400);
    CHECK_INT(SDL_GetCurrentDisplayMode(display)->h, 800);
    CHECK(got_mode_event(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, 400, 800));

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "remove_display", test_remove_display },
    { "rotate_current_mode", test_rotate_current_mode },
    { "rotate_fullscreen", test_rotate_fullscreen },
    { "standby_display_mode", test_standby_display_mode },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
