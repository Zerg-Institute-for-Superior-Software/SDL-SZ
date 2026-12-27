/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The position of windows on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoavideo.h"
#include "../../../src/video/cocoa/SDL_cocoaopengles.h"

#include <math.h>

#include "../regression.h"

@implementation SDL_CocoaVideoData

@end

@interface SDL3Window : NSWindow
- (void)keyDown:(NSEvent *)event;
@end

@implementation SDL3Window
#include "cocoawindow_keydown.h"
@end

static int fallback_count;

@implementation NSWindow (KeyFallback)
- (void)keyDown:(NSEvent *)event
{
    ++fallback_count;
}
@end

static void test_window_key_down(void)
{
    SDL3Window *window = [SDL3Window new];
    [window keyDown:nil];
    CHECK_INT(fallback_count, 0);
}

@interface SDL3View : NSView
- (void)setSDLWindow:(SDL_Window *)window;
@end

@implementation SDL3View

- (void)setSDLWindow:(SDL_Window *)window
{
}

@end

static SDL_VideoDevice device;
static NSWindow *created_window;

static bool SetupWindowData(SDL_VideoDevice *_this, SDL_Window *window, NSWindow *nswindow, NSView *nsview)
{
    created_window = nswindow;
    return true;
}

bool Cocoa_GLES_SetupWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    return false;
}

void Cocoa_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
}

#define SDL_GetVideoDevice() (&device)

/* The functions of SDL_cocoawindow.m that are tested here, see CMakeLists.txt */
#include "cocoawindow_functions.h"

/* The main screen is at 0,0, and at its right is one that is larger, with the same y for the top. */
#define MAIN_WIDTH   1440
#define MAIN_HEIGHT  900
#define RIGHT_WIDTH  1920
#define RIGHT_HEIGHT 1080

static void init_video(void)
{
    static SDL_CocoaVideoData *data;

    data = [[SDL_CocoaVideoData alloc] init];
    data.mainDisplayHeight = MAIN_HEIGHT;
    device.internal = (__bridge SDL_VideoData *)data;

    [NSScreen setFakeScreens:@[
        [[NSScreen alloc] initWithFakeFrame:NSMakeRect(0, 0, MAIN_WIDTH, MAIN_HEIGHT)],
        [[NSScreen alloc] initWithFakeFrame:NSMakeRect(MAIN_WIDTH, MAIN_HEIGHT - RIGHT_HEIGHT, RIGHT_WIDTH, RIGHT_HEIGHT)]
    ]];
}

/* Creates a window, and checks where it is on the desktop */
static void check_window_position(SDL_Window *parent, int x, int y, SDL_WindowFlags flags, bool constrain, int expected_x, int expected_y)
{
    SDL_Window window;
    NSRect frame;

    SDL_zero(window);
    window.parent = parent;
    window.flags = flags;
    window.constrain_popup = constrain;
    window.x = x;
    window.y = y;
    window.w = 200;
    window.h = 100;
    created_window = nil;
    CHECK(Cocoa_CreateWindow(&device, &window, 0));
    REQUIRE(created_window != nil);

    frame = [created_window frame];
    CHECK_INT(frame.size.width, 200);
    CHECK_INT(frame.size.height, 100);
    CHECK_INT(frame.origin.x, expected_x);
    CHECK_INT(MAIN_HEIGHT - frame.origin.y - frame.size.height, expected_y);
}

/* Popups are at an offset from their parent, and can be moved to stay on the screen. */
static void test_popup_position(void)
{
    SDL_Window parent;

    init_video();
    check_window_position(NULL, 300, 200, 0, false, 300, 200);
    check_window_position(NULL, 1600, 200, 0, false, 1600, 200);

    SDL_zero(parent);
    parent.w = 800;
    parent.h = 600;
    parent.x = 100;
    parent.y = 100;
    check_window_position(&parent, 100, 100, SDL_WINDOW_TOOLTIP, false, 200, 200);
    check_window_position(&parent, 100, 100, SDL_WINDOW_TOOLTIP, true, 200, 200);
    check_window_position(&parent, 1200, 750, SDL_WINDOW_TOOLTIP, true, MAIN_WIDTH - 200, MAIN_HEIGHT - 100);
    check_window_position(&parent, -150, -140, SDL_WINDOW_TOOLTIP, true, 0, 0);

    parent.x = 1540;
    check_window_position(&parent, 100, 100, SDL_WINDOW_TOOLTIP, false, 1640, 200);
    check_window_position(&parent, 100, 100, SDL_WINDOW_TOOLTIP, true, 1640, 200);
    check_window_position(&parent, 100, 100, SDL_WINDOW_POPUP_MENU, true, 1640, 200);
    check_window_position(&parent, 1700, 100, SDL_WINDOW_TOOLTIP, true, MAIN_WIDTH + RIGHT_WIDTH - 200, 200);
    check_window_position(&parent, 100, 900, SDL_WINDOW_TOOLTIP, true, 1640, RIGHT_HEIGHT - 100);
    check_window_position(&parent, -150, -140, SDL_WINDOW_TOOLTIP, true, MAIN_WIDTH, 0);
}

/* If a point isn't on a screen, the nearest one is used. */
static void test_nearest_screen(void)
{
    static const struct
    {
        NSPoint point; /* y goes up from the bottom of the main screen */
        int screen;
    } points[] = {
        { { 1400, 450 }, 0 },
        { { 1500, 450 }, 1 },
        { { -100, 450 }, 0 },
        { { 3400, 450 }, 1 },
        { { 100, 1000 }, 0 },
        { { 1500, 1000 }, 1 },
        { { 100, -50 }, 0 },
        { { 1500, -230 }, 1 }, /* 50 below the right screen */
        { { 1400, -100 }, 1 },
    };
    SDL_Window parent;
    int i;

    init_video();
    for (i = 0; i < SDL_arraysize(points); ++i) {
        const NSScreen *screen = ScreenForPoint(&points[i].point);
        if (screen != [[NSScreen screens] objectAtIndex:points[i].screen]) {
            printf("the wrong screen for %g,%g\n", points[i].point.x, points[i].point.y);
        }
        CHECK(screen == [[NSScreen screens] objectAtIndex:points[i].screen]);
    }

    /* The tooltip of a window that is partly below the right screen */
    SDL_zero(parent);
    parent.x = 1500;
    parent.y = 1000;
    parent.w = 200;
    parent.h = 200;
    check_window_position(&parent, 50, 100, SDL_WINDOW_TOOLTIP, true, 1550, RIGHT_HEIGHT - 100);
}

static const RegressionCase cases[] = {
    { "window_key_down", test_window_key_down },
    { "popup_position", test_popup_position },
    { "nearest_screen", test_nearest_screen },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
