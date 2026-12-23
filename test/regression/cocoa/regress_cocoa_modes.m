/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Displays and their modes on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoamodes.m"

#include "../regression.h"
#include "../checkedmemory.h"
#include "../../testautomation_memory.h"

#include <malloc.h>

@implementation SDL_CocoaVideoData

@end

bool b_inModeTransition;

/* Core Foundation, an array is an NSMutableArray and retains its values */

const CFCallBacks kCFTypeArrayCallBacks;
const CFCallBacks kCFCopyStringDictionaryKeyCallBacks;
const CFCallBacks kCFTypeDictionaryValueCallBacks;
const CFBooleanRef kCFBooleanTrue;
CFStringRef kCGDisplayShowDuplicateLowResolutionModes = CFSTR("kCGDisplayResolution");

BOOL CFEqual(CFTypeRef a, CFTypeRef b)
{
    return a == b;
}

CFMutableArrayRef CFArrayCreateMutable(void *allocator, CFIndex capacity, const CFCallBacks *callbacks)
{
    CHECK(callbacks == &kCFTypeArrayCallBacks);
    return (__bridge_retained CFMutableArrayRef)[NSMutableArray new];
}

void CFArrayAppendValue(CFMutableArrayRef array, const void *value)
{
    [(__bridge NSMutableArray *)array addObject:(__bridge id)value];
}

CFIndex CFArrayGetCount(CFArrayRef array)
{
    return (CFIndex)[(__bridge NSArray *)array count];
}

const void *CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index)
{
    @autoreleasepool {
        return (__bridge const void *)[(__bridge NSArray *)array objectAtIndex:index];
    }
}

void CFArrayExchangeValuesAtIndices(CFMutableArrayRef array, CFIndex a, CFIndex b)
{
    FakeFoundation_Raise("NotFaked", "all modes can be set");
}

static CFDictionaryRef create_empty_dictionary(void)
{
    return (__bridge_retained CFDictionaryRef)[NSDictionary dictionaryWithObjects:NULL forKeys:NULL count:0];
}

CFDictionaryRef CFDictionaryCreate(void *allocator, const void **keys, const void **values, CFIndex count, const CFCallBacks *key_callbacks, const CFCallBacks *value_callbacks)
{
    return create_empty_dictionary();
}

/* The displays */

@interface FakeDisplayMode : NSObject
@property int w;
@property int h;
@end

static const void *mode_in_use; /* The one that CGDisplaySetDisplayMode() is working with */

@implementation FakeDisplayMode

- (void)dealloc
{
    CHECK((__bridge const void *)self != mode_in_use);
}

@end

static FakeDisplayMode *create_mode(int w, int h)
{
    FakeDisplayMode *mode = [[FakeDisplayMode alloc] init];

    mode.w = w;
    mode.h = h;
    return mode;
}

typedef struct
{
    bool online;
    NSArray *modes;
    int current_mode;
} FakeDisplay;

static FakeDisplay displays[2]; /* The first one is the main display. The ID is the index + 1. */
static CGDisplayReconfigurationCallBack reconfiguration_callback;
static void *reconfiguration_data;
static int num_display_links;

static FakeDisplay *get_display(CGDirectDisplayID display)
{
    REQUIRE(display > 0 && display <= SDL_arraysize(displays) && displays[display - 1].online);
    return &displays[display - 1];
}

static FakeDisplayMode *get_current_mode(CGDirectDisplayID display)
{
    return [get_display(display)->modes objectAtIndex:get_display(display)->current_mode];
}

CGDirectDisplayID CGMainDisplayID(void)
{
    return 1;
}

CGError CGGetOnlineDisplayList(uint32_t max, CGDirectDisplayID *ids, uint32_t *count)
{
    uint32_t i, num = 0;

    for (i = 0; i < SDL_arraysize(displays); ++i) {
        if (displays[i].online) {
            if (ids && num < max) {
                ids[num] = i + 1;
            }
            ++num;
        }
    }
    *count = num;
    return kCGErrorSuccess;
}

BOOL CGDisplayIsMain(CGDirectDisplayID display)
{
    return display == CGMainDisplayID();
}

CGDirectDisplayID CGDisplayMirrorsDisplay(CGDirectDisplayID display)
{
    return kCGNullDirectDisplay;
}

size_t CGDisplayPixelsWide(CGDirectDisplayID display)
{
    return get_current_mode(display).w;
}

size_t CGDisplayPixelsHigh(CGDirectDisplayID display)
{
    return get_current_mode(display).h;
}

CGRect CGDisplayBounds(CGDirectDisplayID display)
{
    return CGRectMake((display - 1) * 4000, 0, CGDisplayPixelsWide(display), CGDisplayPixelsHigh(display));
}

CGError CGDisplayRegisterReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *data)
{
    reconfiguration_callback = callback;
    reconfiguration_data = data;
    return kCGErrorSuccess;
}

CGError CGDisplayRemoveReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *data)
{
    CHECK(reconfiguration_callback == callback);
    reconfiguration_callback = NULL;
    return kCGErrorSuccess;
}

/* The system tells SDL about a change. */
static void send_change(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags)
{
    REQUIRE(reconfiguration_callback != NULL);
    reconfiguration_callback(display, kCGDisplayBeginConfigurationFlag, reconfiguration_data);
    reconfiguration_callback(display, flags, reconfiguration_data);
}

/* Only the caller has the object that this returns */
CGDisplayModeRef CGDisplayCopyDisplayMode(CGDirectDisplayID display)
{
    @autoreleasepool {
        FakeDisplayMode *mode = get_current_mode(display);
        return (__bridge_retained CGDisplayModeRef)create_mode(mode.w, mode.h);
    }
}

CFArrayRef CGDisplayCopyAllDisplayModes(CGDirectDisplayID display, CFDictionaryRef options)
{
    return (__bridge_retained CFArrayRef)get_display(display)->modes;
}

static CGDirectDisplayID display_to_unplug; /* This one is gone when the next mode change is done */

/* The callback is also called for the changes that the application makes, before this returns. */
CGError CGDisplaySetDisplayMode(CGDirectDisplayID display, CGDisplayModeRef mode, CFDictionaryRef options)
{
    FakeDisplay *data = get_display(display);
    const int w = ((__bridge FakeDisplayMode *)mode).w;
    const int h = ((__bridge FakeDisplayMode *)mode).h;

    for (int i = 0; i < (int)[data->modes count]; ++i) {
        FakeDisplayMode *other = [data->modes objectAtIndex:i];

        if (other.w == w && other.h == h) {
            data->current_mode = i;
            if (reconfiguration_callback) {
                mode_in_use = mode;
                send_change(display, kCGDisplaySetModeFlag);
                if (display_to_unplug) {
                    const CGDirectDisplayID unplugged = display_to_unplug;

                    display_to_unplug = 0;
                    displays[unplugged - 1].online = false;
                    send_change(unplugged, kCGDisplayRemoveFlag);
                }
                mode_in_use = NULL;
            }
            return kCGErrorSuccess;
        }
    }
    return kCGErrorIllegalArgument;
}

void CGDisplayModeRelease(CGDisplayModeRef mode)
{
    if (mode) {
        CFRelease(mode);
    }
}

size_t CGDisplayModeGetWidth(CGDisplayModeRef mode)
{
    return ((__bridge FakeDisplayMode *)mode).w;
}

size_t CGDisplayModeGetHeight(CGDisplayModeRef mode)
{
    return ((__bridge FakeDisplayMode *)mode).h;
}

size_t CGDisplayModeGetPixelWidth(CGDisplayModeRef mode)
{
    return CGDisplayModeGetWidth(mode);
}

size_t CGDisplayModeGetPixelHeight(CGDisplayModeRef mode)
{
    return CGDisplayModeGetHeight(mode);
}

double CGDisplayModeGetRefreshRate(CGDisplayModeRef mode)
{
    return 0.0; /* Like for a built-in display */
}

uint32_t CGDisplayModeGetIOFlags(CGDisplayModeRef mode)
{
    return kDisplayModeValidFlag | kDisplayModeSafeFlag;
}

BOOL CGDisplayModeIsUsableForDesktopGUI(CGDisplayModeRef mode)
{
    return YES;
}

CFStringRef CGDisplayModeCopyPixelEncoding(CGDisplayModeRef mode)
{
    return CFStringCreateWithCString(NULL, IO32BitDirectPixels, kCFStringEncodingUTF8);
}

CGError CGAcquireDisplayFadeReservation(float seconds, CGDisplayFadeReservationToken *token)
{
    return kCGErrorNoneAvailable;
}

CGError CGReleaseDisplayFadeReservation(CGDisplayFadeReservationToken token)
{
    return kCGErrorIllegalArgument;
}

CGError CGDisplayFade(CGDisplayFadeReservationToken token, float duration, float start, float end, float red, float green, float blue, BOOL synchronous)
{
    return kCGErrorIllegalArgument;
}

int32_t CVDisplayLinkCreateWithCGDisplay(CGDirectDisplayID display, CVDisplayLinkRef *link)
{
    ++num_display_links;
    *link = (CVDisplayLinkRef)get_display(display);
    return 0;
}

void CVDisplayLinkRelease(CVDisplayLinkRef link)
{
    if (link) {
        --num_display_links;
    }
}

CVTime CVDisplayLinkGetNominalOutputVideoRefreshPeriod(CVDisplayLinkRef link)
{
    const CVTime time = { 1000, 60000, 0 };
    return time;
}

io_service_t CGDisplayIOServicePort(CGDirectDisplayID display)
{
    return 0;
}

CFDictionaryRef IODisplayCreateInfoDictionary(io_service_t service, uint32_t options)
{
    return create_empty_dictionary();
}

/* A video driver with the functions that are tested here. It has the place of the dummy driver. */

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    _this->internal = (SDL_VideoData *)CFBridgingRetain([[SDL_CocoaVideoData alloc] init]);
    Cocoa_InitModes(_this);
    return true;
}

static void Test_VideoQuit(SDL_VideoDevice *_this)
{
    Cocoa_QuitModes(_this);
    CFRelease(_this->internal);
    _this->internal = NULL;
}

static bool Test_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props)
{
    return true;
}

static SDL_FullscreenResult Test_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    SDL_SendWindowEvent(window, fullscreen ? SDL_EVENT_WINDOW_ENTER_FULLSCREEN : SDL_EVENT_WINDOW_LEAVE_FULLSCREEN, 0, 0);
    return SDL_FULLSCREEN_SUCCEEDED;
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
        device->VideoInit = Test_VideoInit;
        device->VideoQuit = Test_VideoQuit;
        device->GetDisplayBounds = Cocoa_GetDisplayBounds;
        device->GetDisplayModes = Cocoa_GetDisplayModes;
        device->SetDisplayMode = Cocoa_SetDisplayMode;
        device->CreateSDLWindow = Test_CreateWindow;
        device->SetWindowFullscreen = Test_SetWindowFullscreen;
        device->PumpEvents = Test_PumpEvents;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "cocoa", "SDL Cocoa video driver",
    Test_CreateDevice,
    NULL,
    false
};

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

static void init_video(void)
{
    for (int i = 0; i < SDL_arraysize(displays); ++i) {
        displays[i].online = true;
        displays[i].modes = @[ create_mode(1920, 1080), create_mode(1280, 720), create_mode(640, 480) ];
        displays[i].current_mode = 0;
    }
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "cocoa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

/* Every mode that SDL knows has one array, with the modes of the system that it stands for. */
static void check_num_arrays(int expected)
{
    CHECK_INT(FakeObjC_CountObjects("NSMutableArray"), expected);
    CHECK_INT(num_display_links, 0);
}

static void quit_video(void)
{
    SDL_Quit();
    check_num_arrays(0);
    CHECK(reconfiguration_callback == NULL);
}

static void check_desktop_mode(SDL_DisplayID display, int w, int h)
{
    const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(display);

    REQUIRE(mode != NULL);
    CHECK_INT(mode->w, w);
    CHECK_INT(mode->h, h);
}

/* The user picks other resolutions in the settings of the system. */
static void test_desktop_mode_change(void)
{
    static const SDL_Point sizes[] = { { 1920, 1080 }, { 1280, 720 }, { 640, 480 } };
    const int num_displays = SDL_arraysize(displays);

    init_video();
    check_num_arrays(num_displays);
    for (int i = 1; i < 10; ++i) {
        displays[0].current_mode = i % 3;
        send_change(1, kCGDisplaySetModeFlag);
        check_desktop_mode(SDL_GetPrimaryDisplay(), sizes[i % 3].x, sizes[i % 3].y);
        check_num_arrays(num_displays);
    }
    quit_video();
}

/* A display with an exclusive fullscreen window has another mode, but the desktop will get its own mode back. */
static void test_fullscreen_mode_change(void)
{
    SDL_Window *window;
    SDL_DisplayMode mode;
    int num_arrays;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 640, 480, 0.0f, false, &mode));
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    num_arrays = FakeObjC_CountObjects("NSMutableArray");

    for (int i = 0; i < 5; ++i) {
        CHECK(SDL_SetWindowFullscreen(window, true));
        CHECK_INT(displays[0].current_mode, 2);
        check_desktop_mode(SDL_GetPrimaryDisplay(), 1920, 1080);
        check_num_arrays(num_arrays);

        CHECK(SDL_SetWindowFullscreen(window, false));
        CHECK_INT(displays[0].current_mode, 0);
        check_desktop_mode(SDL_GetPrimaryDisplay(), 1920, 1080);
        check_num_arrays(num_arrays);
    }
    quit_video();
}

static int removed_displays;

/* The modes of a display can still be used when the application hears that it's gone. */
static bool SDLCALL leave_fullscreen(void *data, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DISPLAY_REMOVED) {
        ++removed_displays;
        displays[1].online = true;
        CHECK(SDL_SetWindowFullscreen((SDL_Window *)data, false));
        CHECK_INT(displays[1].current_mode, 0);
        displays[1].online = false;
    }
    return true;
}

static void test_removed_display(void)
{
    SDL_Window *window;
    SDL_DisplayMode mode;
    SDL_DisplayID *ids;
    int num_arrays, num_displays = 0;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_AddEventWatch(leave_fullscreen, window));
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 640, 480, 0.0f, false, &mode));
    num_arrays = FakeObjC_CountObjects("NSMutableArray") - 1; /* Those of the first display */

    for (int i = 0; i < 3; ++i) {
        ids = SDL_GetDisplays(&num_displays);
        REQUIRE(num_displays == 2);
        REQUIRE(SDL_GetClosestFullscreenDisplayMode(ids[1], 640, 480, 0.0f, false, &mode));
        SDL_free(ids);
        check_num_arrays(num_arrays * 2);
        CHECK(SDL_SetWindowFullscreenMode(window, &mode));
        CHECK(SDL_SetWindowFullscreen(window, true));
        CHECK_INT(displays[1].current_mode, 2);

        displays[1].online = false;
        send_change(2, kCGDisplayRemoveFlag);
        CHECK_INT(removed_displays, i + 1);
        check_num_arrays(num_arrays);

        displays[1].online = true;
        displays[1].current_mode = 0;
        send_change(2, kCGDisplayAddFlag);
        check_num_arrays(num_arrays + 1);
    }
    SDL_RemoveEventWatch(leave_fullscreen, window);
    quit_video();
}

static SDL_free_func original_free;

/* Whoever still uses the freed memory finds pointers there that crash. */
static void SDLCALL overwriting_free(void *mem)
{
    if (mem) {
        SDL_memset(mem, 0xDD, malloc_usable_size(mem));
        original_free(mem);
    }
}

/* Creates a window that uses a mode of the second display when it's fullscreen. */
static SDL_Window *create_window_for_second_display(void)
{
    SDL_Window *window;
    SDL_DisplayMode mode;
    SDL_DisplayID *ids;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    ids = SDL_GetDisplays(NULL);
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(ids[1], 640, 480, 0.0f, false, &mode));
    SDL_free(ids);
    REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));
    return window;
}

static bool is_fullscreen(SDL_Window *window)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

/* The display of a fullscreen window is unplugged while the system changes its mode. */
static void test_remove_display_while_changing_mode(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_Window *window;
    SDL_DisplayMode mode;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, overwriting_free));

    /* The window becomes fullscreen there */
    window = create_window_for_second_display();
    display_to_unplug = 2;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(display_to_unplug == 0);
    CHECK(!is_fullscreen(window));
    CHECK_INT(displays[0].current_mode, 0);
    quit_video();

    /* It leaves fullscreen */
    window = create_window_for_second_display();
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(displays[1].current_mode == 2);
    display_to_unplug = 2;
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(display_to_unplug == 0);
    CHECK(!is_fullscreen(window));
    CHECK_INT(displays[1].current_mode, 0);
    quit_video();

    /* It gets a mode of the other display */
    window = create_window_for_second_display();
    REQUIRE(SDL_SetWindowFullscreen(window, true));
    REQUIRE(displays[1].current_mode == 2);
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 1280, 720, 0.0f, false, &mode));
    display_to_unplug = 2;
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(display_to_unplug == 0);
    CHECK(is_fullscreen(window));
    CHECK_INT(displays[0].current_mode, 1);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(displays[0].current_mode, 0);
    quit_video();
}

static int count_displays(void)
{
    int count = 0;

    SDL_free(SDL_GetDisplays(&count));
    return count;
}

/* Nothing is left of a display that can't be added. */
static void test_add_display_without_memory(void)
{
    int num_failures = 0;
    bool failed;

    REQUIRE(InstallCheckedMemory());
    init_video();
    displays[1].online = false;
    send_change(2, kCGDisplayRemoveFlag);
    CHECK_INT(count_displays(), 1);

    /* Every allocation fails once, and there is enough memory in the last pass */
    for (int i = 0;; ++i) {
        const int num_used = checked_memory.num_used;

        displays[1].online = true;
        FailAllocation(i);
        send_change(2, kCGDisplayAddFlag);
        failed = RestoreAllocations();
        if (!failed) {
            break;
        }

        if (count_displays() == 1) {
            ++num_failures;
            CHECK_INT(checked_memory.num_used, num_used);
        } else {
            /* The display can do without the rest */
            check_num_arrays(2);
            displays[1].online = false;
            send_change(2, kCGDisplayRemoveFlag);
        }
        check_num_arrays(1);
        CHECK_INT(count_displays(), 1);
    }
    CHECK(num_failures > 2); /* The driver has two allocations, the others are in SDL_AddVideoDisplay() */
    CHECK_INT(count_displays(), 2);
    check_num_arrays(2);
    quit_video();
    CHECK_INT(checked_memory.num_double_frees, 0);
}

static const RegressionCase cases[] = {
    { "desktop_mode_change", test_desktop_mode_change },
    { "fullscreen_mode_change", test_fullscreen_mode_change },
    { "removed_display", test_removed_display },
    { "remove_display_while_changing_mode", test_remove_display_while_changing_mode },
    { "add_display_without_memory", test_add_display_without_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
