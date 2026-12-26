/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* macOS Cocoa mouse event / sync reentrancy (#2) and startup activation (#40) */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1
#define DLog(...)

#include "../../../src/video/cocoa/SDL_cocoavideo.h"
#include "../../../src/events/SDL_events_c.h"
#include "../../../src/events/SDL_mouse_c.h"

#include "../regression.h"

@implementation SDL_CocoaVideoData
@end

@implementation SDL_CocoaWindowData
@end

static BOOL g_listener_pending = NO;
static int g_focus_click_pending_calls = 0;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wincomplete-implementation"
@implementation SDL3Cocoa_WindowListener
- (BOOL)hasPendingWindowOperation { return g_listener_pending; }
- (void)pauseVisibleObservation {}
- (void)resumeVisibleObservation {}
- (void)setFocusClickPending:(NSInteger)button { (void)button; g_focus_click_pending_calls++; }
- (void)clearFocusClickPending:(NSInteger)button { (void)button; }
- (BOOL)isMovingOrFocusClickPending { return NO; }
@end
#pragma clang diagnostic pop

@interface NSView (MouseFocusTest)
- (NSRect)frame;
@end

@implementation NSView (MouseFocusTest)
- (NSRect)frame { return NSMakeRect(0.0, 0.0, 320.0, 240.0); }
@end

@interface NSWindow (MouseFocusTest)
- (BOOL)isMiniaturized;
- (BOOL)isVisible;
- (BOOL)isKeyWindow;
- (BOOL)canBecomeKeyWindow;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)setIsVisible:(BOOL)flag;
- (void)addChildWindow:(NSWindow *)childWin ordered:(NSWindowOrderingMode)place;
- (void)orderWindow:(NSWindowOrderingMode)place relativeTo:(NSInteger)otherWin;
- (void)orderFront:(id)sender;
- (NSInteger)windowNumber;
@end

@implementation NSWindow (MouseFocusTest)
- (BOOL)isMiniaturized { return NO; }
- (BOOL)isVisible { return NO; }
- (BOOL)isKeyWindow { return NO; }
- (BOOL)canBecomeKeyWindow { return YES; }
- (void)makeKeyAndOrderFront:(id)sender { (void)sender; }
- (void)setIsVisible:(BOOL)flag { (void)flag; }
- (void)addChildWindow:(NSWindow *)childWin ordered:(NSWindowOrderingMode)place { (void)childWin; (void)place; }
- (void)orderWindow:(NSWindowOrderingMode)place relativeTo:(NSInteger)otherWin { (void)place; (void)otherWin; }
- (void)orderFront:(id)sender { (void)sender; }
- (NSInteger)windowNumber { return 1; }
@end

@interface FakeNSWindow : NSWindow
@property BOOL fakeMiniaturized;
@property BOOL fakeVisible;
@property BOOL fakeKeyWindow;
@property BOOL fakeCanBecomeKey;
@property int makeKeyAndOrderFrontCalls;
@property NSInteger fakeWindowNumber;
@end

@implementation FakeNSWindow
- (BOOL)isMiniaturized { return self.fakeMiniaturized; }
- (BOOL)isVisible { return self.fakeVisible; }
- (BOOL)isKeyWindow { return self.fakeKeyWindow; }
- (BOOL)canBecomeKeyWindow { return self.fakeCanBecomeKey; }
- (void)makeKeyAndOrderFront:(id)sender { (void)sender; self.makeKeyAndOrderFrontCalls++; self.fakeKeyWindow = YES; }
- (void)setIsVisible:(BOOL)flag { self.fakeVisible = flag; }
- (NSInteger)windowNumber { return self.fakeWindowNumber; }
@end

@interface NSEvent (MouseFocusTest)
- (NSEventType)type;
- (NSInteger)buttonNumber;
- (NSPoint)locationInWindow;
- (NSWindow *)window;
- (NSTimeInterval)timestamp;
- (CGFloat)deltaX;
- (CGFloat)deltaY;
- (CGEventRef)CGEvent;
+ (NSUInteger)pressedMouseButtons;
+ (NSPoint)mouseLocation;
@end

@implementation NSEvent (MouseFocusTest)
- (NSEventType)type { return NSEventTypeMouseMoved; }
- (NSInteger)buttonNumber { return 0; }
- (NSPoint)locationInWindow { return NSMakePoint(0.0, 0.0); }
- (NSWindow *)window { return nil; }
- (NSTimeInterval)timestamp { return 0.0; }
- (CGFloat)deltaX { return 0.0; }
- (CGFloat)deltaY { return 0.0; }
- (CGEventRef)CGEvent { return NULL; }
+ (NSUInteger)pressedMouseButtons { return 0; }
+ (NSPoint)mouseLocation { return NSMakePoint(100.0, 100.0); }
@end

@interface FakeNSEvent : NSEvent
@property(nonatomic) NSEventType fakeType;
@property(nonatomic) NSInteger fakeButtonNumber;
@property(nonatomic) NSPoint fakeLocationInWindow;
@property(nonatomic, strong) NSWindow *fakeWindow;
@property(nonatomic) NSTimeInterval fakeTimestamp;
@property(nonatomic) CGFloat fakeDeltaX;
@property(nonatomic) CGFloat fakeDeltaY;
@end

@implementation FakeNSEvent
- (NSEventType)type { return self.fakeType; }
- (NSInteger)buttonNumber { return self.fakeButtonNumber; }
- (NSPoint)locationInWindow { return self.fakeLocationInWindow; }
- (NSWindow *)window { return self.fakeWindow; }
- (NSTimeInterval)timestamp { return self.fakeTimestamp; }
- (CGFloat)deltaX { return self.fakeDeltaX; }
- (CGFloat)deltaY { return self.fakeDeltaY; }
@end

@interface NSApplication (MouseFocusTest)
- (BOOL)isActive;
- (NSWindow *)keyWindow;
@end

@implementation NSApplication (MouseFocusTest)
- (BOOL)isActive { return NO; }
- (NSWindow *)keyWindow { return nil; }
@end

@interface FakeNSApp : NSApplication
@property BOOL fakeActive;
@property int activateCalls;
@property(strong) NSWindow *fakeKeyWin;
@end

@implementation FakeNSApp
- (BOOL)isActive { return self.fakeActive; }
- (NSWindow *)keyWindow { return self.fakeKeyWin; }
- (void)activateIgnoringOtherApps:(BOOL)flag
{
    (void)flag;
    self.activateCalls++;
    self.fakeActive = YES;
}
@end

CGPoint CGEventGetLocation(CGEventRef event)
{
    (void)event;
    CGPoint pt = { 0.0, 0.0 };
    return pt;
}

static int g_title_button_calls = 0;
static void Cocoa_HandleTitleButtonEvent(SDL_VideoDevice *_this, NSEvent *event)
{
    (void)_this;
    (void)event;
    ++g_title_button_calls;
}

static NSWindow *Cocoa_MouseFocus = nil;

Uint64 Cocoa_GetEventTimestamp(NSTimeInterval nsTimestamp)
{
    return (Uint64)(nsTimestamp * 1000000000.0);
}

bool Cocoa_HasGCMouse(void) { return false; }
bool Cocoa_GCMouseRelativeMode(void) { return false; }
void Cocoa_SetKeyboardFocus(SDL_Window *window, bool set_focus) { (void)window; (void)set_focus; }
void Cocoa_UpdateMouseFocus(void) {}
bool Cocoa_SetWindowModal(SDL_VideoDevice *_this, SDL_Window *window, bool modal) { (void)_this; (void)window; (void)modal; return true; }

static int g_pump_until_date_calls = 0;
int Cocoa_PumpEventsUntilDate(SDL_VideoDevice *_this, NSDate *expiration, bool accumulate)
{
    (void)_this;
    (void)expiration;
    (void)accumulate;
    ++g_pump_until_date_calls;
    return 0;
}

#include "cocoamouse_functions.h"
#include "cocoaevents_functions.h"
#include "cocoawindow_sync_functions.h"

/* Minimal dummy video driver so SDL_GetWindowFromID() and SDL_PumpEvents() run for real */
static SDL_Window *g_destroy_on_pump = NULL;

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;
    SDL_zero(mode);
    mode.w = 1280;
    mode.h = 720;
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void Test_VideoQuit(SDL_VideoDevice *_this) { (void)_this; }
static bool Test_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    (void)_this; (void)window; (void)props;
    return true;
}
static void Test_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    if (window->internal) {
        SDL_CocoaWindowData *data = (SDL_CocoaWindowData *)CFBridgingRelease(window->internal);
        Cocoa_ClearMouseFocusForWindow(data.nswindow);
        window->internal = NULL;
    }
}
static void Test_PumpEvents(SDL_VideoDevice *_this)
{
    (void)_this;
    if (g_destroy_on_pump) {
        SDL_Window *w = g_destroy_on_pump;
        g_destroy_on_pump = NULL;
        SDL_DestroyWindow(w);
    }
}
static void Test_DeleteDevice(SDL_VideoDevice *device) { SDL_free(device); }

static SDL_VideoDevice *Test_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));
    if (device) {
        device->VideoInit = Test_VideoInit;
        device->VideoQuit = Test_VideoQuit;
        device->PumpEvents = Test_PumpEvents;
        device->CreateSDLWindow = Test_CreateWindow;
        device->DestroyWindow = Test_DestroyWindow;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "cocoa", "SDL Cocoa test driver",
    Test_CreateDevice,
    NULL,
    false
};

#ifdef SDL_INPUT_LINUXEV
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

static void test_mouse_event_and_sync_guards(void)
{
    SDL_Mouse *mouse;
    SDL_MouseData mdata;
    SDL_Window *window;
    SDL_CocoaWindowData *wdata;
    FakeNSWindow *nswin;
    FakeNSEvent *ev;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    mouse = SDL_GetMouse();
    REQUIRE(mouse != NULL);
    SDL_zero(mdata);
    mouse->internal = &mdata;
    mouse->relative_mode = true;

    /* 1) Cocoa_HandleMouseEvent with seenWarp == true and _this == NULL must not dereference _this */
    Cocoa_HandleMouseWarp(10.0, 20.0);
    CHECK(mdata.seenWarp);
    ev = [[FakeNSEvent alloc] init];
    ev.fakeType = NSEventTypeMouseMoved;
    ev.fakeDeltaX = 4.0;
    ev.fakeDeltaY = -2.0;
    ev.fakeTimestamp = 2.0;
    Cocoa_HandleMouseEvent(NULL, ev);
    CHECK(!mdata.seenWarp);

    /* 2) NSEvent targeting a window whose contentView is nil must not crash or fire title-button click */
    nswin = [[FakeNSWindow alloc] init];
    nswin.contentView = nil;
    ev.fakeType = NSEventTypeLeftMouseDown;
    ev.fakeWindow = nswin;
    ev.fakeLocationInWindow = NSMakePoint(5.0, 5.0);
    g_title_button_calls = 0;
    Cocoa_HandleMouseEvent(SDL_GetVideoDevice(), ev);
    CHECK_INT(g_title_button_calls, 0);
    CHECK(Cocoa_GetMouseFocus() == nswin);

    /* 3) Cocoa_ClearMouseFocusForWindow releases stale mouse focus on destroy */
    Cocoa_ClearMouseFocusForWindow(nswin);
    CHECK(Cocoa_GetMouseFocus() == nil);

    /* 4) Cocoa_HandleMouseWarp with NULL mouse->internal is safe */
    mouse->internal = NULL;
    Cocoa_HandleMouseWarp(50.0, 60.0);

    /* 5) Cocoa_SyncWindow survives window destruction during SDL_PumpEvents() without UAF */
    window = SDL_CreateWindow("sync-test", 320, 240, 0);
    REQUIRE(window != NULL);
    wdata = [[SDL_CocoaWindowData alloc] init];
    wdata.nswindow = nswin;
    wdata.listener = [[SDL3Cocoa_WindowListener alloc] init];
    g_listener_pending = YES;
    window->internal = (SDL_WindowData *)CFBridgingRetain(wdata);

    g_destroy_on_pump = window;
    CHECK(!Cocoa_SyncWindow(SDL_GetVideoDevice(), window));

    SDL_Quit();
}

static void test_show_window_activates_startup_app(void)
{
    FakeNSApp *fakeApp = [[FakeNSApp alloc] init];
    SDL_Window *window;
    SDL_CocoaWindowData *wdata;
    FakeNSWindow *nswin;
    SDL_CocoaVideoData *vdata;

    NSApp = fakeApp;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    vdata = [[SDL_CocoaVideoData alloc] init];
    vdata.mainDisplayHeight = 720.0;

    window = SDL_CreateWindow("focus-test", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    nswin = [[FakeNSWindow alloc] init];
    nswin.fakeCanBecomeKey = YES;
    wdata = [[SDL_CocoaWindowData alloc] init];
    wdata.nswindow = nswin;
    wdata.listener = [[SDL3Cocoa_WindowListener alloc] init];
    wdata.videodata = vdata;
    window->internal = (SDL_WindowData *)CFBridgingRetain(wdata);

    /* Inactive foreground app: Cocoa_ShowWindow must activate NSApp, make key, and pump startup events */
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "0");
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "1");
    fakeApp.fakeActive = NO;
    fakeApp.activateCalls = 0;
    nswin.makeKeyAndOrderFrontCalls = 0;
    g_pump_until_date_calls = 0;

    Cocoa_ShowWindow(SDL_GetVideoDevice(), window);
    CHECK_INT(fakeApp.activateCalls, 1);
    CHECK(nswin.makeKeyAndOrderFrontCalls >= 1);
    CHECK_INT(g_pump_until_date_calls, 1);

    /* Background app hint set: Cocoa_ShowWindow must NOT force-activate NSApp */
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    fakeApp.fakeActive = NO;
    fakeApp.activateCalls = 0;
    g_pump_until_date_calls = 0;

    Cocoa_ShowWindow(SDL_GetVideoDevice(), window);
    CHECK_INT(fakeApp.activateCalls, 0);
    CHECK_INT(g_pump_until_date_calls, 0);

    SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
    SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    SDL_DestroyWindow(window);
    SDL_Quit();
    NSApp = nil;
}

static const RegressionCase cases[] = {
    { "mouse_event_and_sync_guards", test_mouse_event_and_sync_guards },
    { "show_window_activates_startup_app", test_show_window_activates_startup_app },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
