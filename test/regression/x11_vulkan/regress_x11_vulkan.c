/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Verifies that X11_Vulkan_GetPresentationSupport installs a scoped X11 error
 * handler and flushes XSync so NV-GLX BadMatch errors under prime-run do not
 * abort the process through Xlib's fatal default error handler. */
#include "SDL_internal.h"

#include "video/x11/SDL_x11vulkan.c"

#include "regression.h"

static XErrorHandler active_handler = NULL;
static int default_handler_calls = 0;
static int sync_calls = 0;
static int sync_calls_under_guard = 0;
static bool emit_badmatch = false;
static VkBool32 fake_presentation_result = VK_TRUE;

static int DefaultFatalHandler(Display *dpy, XErrorEvent *err)
{
    (void)dpy;
    (void)err;
    ++default_handler_calls;
    return 0;
}

static XErrorHandler FakeXSetErrorHandler(XErrorHandler handler)
{
    XErrorHandler prev = active_handler;
    active_handler = handler;
    return prev;
}

static int FakeXSync(Display *dpy, Bool discard)
{
    (void)dpy;
    (void)discard;
    ++sync_calls;
    if (active_handler && active_handler != DefaultFatalHandler) {
        ++sync_calls_under_guard;
    }
    return 1;
}

static VisualID FakeXVisualIDFromVisual(Visual *visual)
{
    (void)visual;
    return (VisualID)0x21;
}

static VkBool32 VKAPI_CALL FakeGetPhysicalDeviceXlibPresentationSupport(
    VkPhysicalDevice physicalDevice,
    uint32_t queueFamilyIndex,
    Display *dpy,
    VisualID visualID)
{
    (void)physicalDevice;
    (void)queueFamilyIndex;
    REQUIRE(visualID == (VisualID)0x21 || visualID == (VisualID)0x42);
    if (emit_badmatch) {
        XErrorEvent ev;
        SDL_zero(ev);
        ev.type = 0;
        ev.display = dpy;
        ev.error_code = BadMatch;
        ev.request_code = 156; /* NV-GLX */
        ev.minor_code = 43;
        REQUIRE(active_handler != NULL);
        active_handler(dpy, &ev);
    }
    return fake_presentation_result;
}

static PFN_vkVoidFunction VKAPI_CALL FakeGetInstanceProcAddr(VkInstance instance, const char *pName)
{
    (void)instance;
    if (pName && SDL_strcmp(pName, "vkGetPhysicalDeviceXlibPresentationSupportKHR") == 0) {
        return (PFN_vkVoidFunction)FakeGetPhysicalDeviceXlibPresentationSupport;
    }
    return NULL;
}

static void prime_run_badmatch_handled(void)
{
    SDL_VideoDevice device;
    SDL_VideoData videodata;
    Screen fake_screen;
    Visual fake_visual;
    struct _XDisplay fake_display_storage;
    Display *fake_display = &fake_display_storage;
    int sentinel_loader = 1;

    SDL_zero(device);
    SDL_zero(videodata);
    SDL_zero(fake_screen);
    SDL_zero(fake_visual);
    SDL_zero(fake_display_storage);

    /* Minimal Display layout for DefaultScreen / DefaultVisual macros */
    fake_screen.root_visual = &fake_visual;
    ((_XPrivDisplay)fake_display)->default_screen = 0;
    ((_XPrivDisplay)fake_display)->screens = &fake_screen;

    videodata.display = fake_display;
    device.internal = &videodata;
    device.vulkan_config.loader_handle = (SDL_SharedObject *)&sentinel_loader;
    device.vulkan_config.vkGetInstanceProcAddr = (void *)FakeGetInstanceProcAddr;

    X11_XSetErrorHandler = FakeXSetErrorHandler;
    X11_XSync = FakeXSync;
    X11_XVisualIDFromVisual = FakeXVisualIDFromVisual;

    active_handler = DefaultFatalHandler;
    default_handler_calls = 0;
    sync_calls = 0;
    sync_calls_under_guard = 0;

    /* 1. Simulate prime-run NV-GLX BadMatch while probing presentation support */
    emit_badmatch = true;
    fake_presentation_result = VK_FALSE;
    CHECK(!X11_Vulkan_GetPresentationSupport(&device, (VkInstance)1, (VkPhysicalDevice)1, 0));
    CHECK_INT(default_handler_calls, 0);
    CHECK(active_handler == DefaultFatalHandler);
    CHECK(sync_calls >= 2);
    CHECK(sync_calls_under_guard >= 1);

    /* 2. Successful probe with BadMatch still caught cleanly and returns true */
    fake_presentation_result = VK_TRUE;
    CHECK(X11_Vulkan_GetPresentationSupport(&device, (VkInstance)1, (VkPhysicalDevice)1, 0));
    CHECK_INT(default_handler_calls, 0);
    CHECK(active_handler == DefaultFatalHandler);

    /* 3. Visual ID hint override path */
    emit_badmatch = false;
    SDL_SetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID, "0x42");
    CHECK(X11_Vulkan_GetPresentationSupport(&device, (VkInstance)1, (VkPhysicalDevice)1, 0));
    SDL_ResetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID);
    CHECK(active_handler == DefaultFatalHandler);
}

static const RegressionCase cases[] = {
    { "prime_run_badmatch_handled", prime_run_badmatch_handled },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
