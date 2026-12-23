/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* OpenGL ES contexts on iOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_IOS        1
#define SDL_VIDEO_DRIVER_UIKIT  1
#undef SDL_VIDEO_OPENGL_ES2
#define SDL_VIDEO_OPENGL_ES2    1

#include "../../../src/video/uikit/SDL_uikitopengles.m"

#include "../regression.h"

@implementation SDL_UIKitWindowData

@end

CGRect UIKit_ComputeViewFrame(SDL_Window *window, UIScreen *screen)
{
    return screen.bounds;
}

/* The view of a context, which doesn't have a framebuffer here. The other methods aren't used. */

#pragma clang diagnostic ignored "-Wincomplete-implementation"

static int view_srgb;

@implementation SDL_uikitview

- (void)setSDLWindow:(SDL_Window *)window
{
}

@end

@implementation SDL_uikitopenglview

- (instancetype)initWithFrame:(CGRect)frame
                        scale:(CGFloat)scale
                retainBacking:(BOOL)retained
                        rBits:(int)rBits
                        gBits:(int)gBits
                        bBits:(int)bBits
                        aBits:(int)aBits
                    depthBits:(int)depthBits
                  stencilBits:(int)stencilBits
                         sRGB:(int)sRGB
                 multisamples:(int)multisamples
                      context:(EAGLContext *)glcontext
{
    view_srgb = sRGB;
    return [super init];
}

- (EAGLContext *)context
{
    return nil;
}

@end

/* A video driver with the functions that are tested here. It has the place of the dummy driver. */

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;

    SDL_zero(mode);
    mode.w = 400;
    mode.h = 800;
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void Test_VideoQuit(SDL_VideoDevice *_this)
{
}

static void Test_PumpEvents(SDL_VideoDevice *_this)
{
}

static bool Test_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props)
{
    SDL_UIKitWindowData *data = [[SDL_UIKitWindowData alloc] init];

    data.uiwindow = [[UIWindow alloc] init];
    window->internal = (SDL_WindowData *)CFBridgingRetain(data);
    return true;
}

static void Test_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (window->internal) {
        CFRelease(window->internal);
        window->internal = NULL;
    }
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
        device->PumpEvents = Test_PumpEvents;
        device->CreateSDLWindow = Test_CreateWindow;
        device->DestroyWindow = Test_DestroyWindow;
        device->GL_LoadLibrary = UIKit_GL_LoadLibrary;
        device->GL_GetProcAddress = UIKit_GL_GetProcAddress;
        device->GL_CreateContext = UIKit_GL_CreateContext;
        device->GL_MakeCurrent = UIKit_GL_MakeCurrent;
        device->GL_SwapWindow = UIKit_GL_SwapWindow;
        device->GL_DestroyContext = UIKit_GL_DestroyContext;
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

static void test_srgb_hint(void)
{
    static const struct
    {
        const char *hint;
        int expected[2]; /* without and with SDL_GL_FRAMEBUFFER_SRGB_CAPABLE */
    } tests[] = {
        { NULL, { 0, 1 } },
        { "", { 0, 1 } },
        { "0", { 0, 0 } },
        { "1", { 1, 1 } },
        { "skip", { 0, 0 } }
    };
    SDL_Window *window;
    int i, srgb;

    [UIScreen setFakeScreens:@[ [[UIScreen alloc] init] ]];
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "uikit", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    window = SDL_CreateWindow("", 400, 800, SDL_WINDOW_OPENGL);
    REQUIRE(window != NULL);

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        SDL_SetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER, tests[i].hint);
        for (srgb = 0; srgb < 2; ++srgb) {
            SDL_GLContext context;

            printf("hint %s, attribute %d\n", tests[i].hint ? tests[i].hint : "(unset)", srgb);
            SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, srgb);
            view_srgb = -100;
            context = SDL_GL_CreateContext(window);
            REQUIRE(context != NULL);
            CHECK_INT(view_srgb, tests[i].expected[srgb]);
            CHECK(SDL_GL_DestroyContext(context));
        }
    }

    SDL_DestroyWindow(window);
    SDL_Quit();
    CHECK_INT(FakeObjC_CountObjects("SDLEAGLContext"), 0);
}

static const RegressionCase cases[] = {
    { "srgb_hint", test_srgb_hint },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
