/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Windows of the X11 driver, on a real X server.
 *
 * The peer is another client of the same X server in the same process, with its own connection. It looks at what SDL
 * has done there, and plays the part of a window manager or of the desktop.
 *
 * An X error that SDL doesn't handle ends the process, like it does in an application.
 */
#include "SDL_internal.h"

#include "video/x11/SDL_x11video.h"
#include "video/x11/SDL_x11xfixes.h"

#include "../../testautomation_memory.h"
#include "regression.h"

static Display *peer;
static Window root;

/* OpenGL drivers don't free everything, and LeakSanitizer can't tell whose memory it is when they have been unloaded. */
static bool driver_leaks;

/* LeakSanitizer calls this, if the test is built with it. */
extern int __lsan_is_turned_off(void);

int __lsan_is_turned_off(void)
{
    return driver_leaks;
}

static Atom PeerAtom(const char *name)
{
    return X11_XInternAtom(peer, name, False);
}

static SDL_DYNX11FN_XGetWindowProperty real_XGetWindowProperty;

/* Xlib returns an array of long if the items of a property have 32 bits, but shorter items if they have 8 or 16 bits.
 * Zeros behind such a property make the result the same every time if SDL reads too far. */
static int PaddedGetWindowProperty(Display *display, Window w, Atom property, long offset, long length, Bool del, Atom req_type,
                                   Atom *type, int *format, unsigned long *count, unsigned long *bytes_left, unsigned char **data)
{
    const int result = real_XGetWindowProperty(display, w, property, offset, length, del, req_type, type, format, count, bytes_left, data);

    if (result == Success && *data && (*format == 8 || *format == 16)) {
        unsigned char *padded = (unsigned char *)calloc(*count + 1, sizeof(long));
        REQUIRE(padded != NULL);
        memcpy(padded, *data, *count * (*format / 8));
        X11_XFree(*data);
        *data = padded;
    }
    return result;
}

/* Must run first in every test */
static void StartPeer(void)
{
    Atom type;
    int format;
    unsigned long count, bytes_left;
    unsigned char *data;

    /* Nothing from the environment may change how SDL behaves */
    SDL_setenv_unsafe("SDL_IM_MODULE", "xim", 1);
    SDL_unsetenv_unsafe("XMODIFIERS");
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);

    if (!SDL_X11_LoadSymbols()) {
        SKIP("the X11 libraries are missing");
    }
    peer = X11_XOpenDisplay(NULL);
    if (!peer) {
        SKIP("there is no X server");
    }
    root = DefaultRootWindow(peer);

    /* A window manager would do its own things with the windows, and a user may be confused by them */
    if (X11_XGetWindowProperty(peer, root, PeerAtom("_NET_SUPPORTING_WM_CHECK"), 0, 1, False, XA_WINDOW,
                               &type, &format, &count, &bytes_left, &data) == Success) {
        X11_XFree(data);
        if (format == 32) {
            SKIP("the X server is in use by a desktop, run the test on one of its own");
        }
    }

    real_XGetWindowProperty = X11_XGetWindowProperty;
    X11_XGetWindowProperty = PaddedGetWindowProperty;
}

static void QuitPeer(void)
{
    SDL_Quit();
    X11_XCloseDisplay(peer);
    SDL_X11_UnloadSymbols();
}

static SDL_Window *window;
static Window xwindow;

/* Shows a window and handles the events that come with it */
static void CreateWindow(int w, int h, SDL_WindowFlags flags)
{
    window = SDL_CreateWindow("x11window", w, h, flags);
    REQUIRE(window != NULL);
    xwindow = window->internal->xwindow;
    SDL_SyncWindow(window);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

#ifndef NO_SHARED_MEMORY
static Bool NoShmQueryExtension(Display *display)
{
    return False;
}
#endif

/* How many pixels of the window have this color, and are inside or outside of the rectangle */
static void CountPixels(Uint32 pixel, const SDL_Rect *rect, int *inside, int *outside)
{
    const unsigned long mask = window->internal->visual->red_mask | window->internal->visual->green_mask | window->internal->visual->blue_mask;
    XImage *image = X11_XGetImage(peer, xwindow, 0, 0, window->w, window->h, AllPlanes, ZPixmap);
    int x, y;

    REQUIRE(image != NULL);
    *inside = *outside = 0;
    for (y = 0; y < window->h; ++y) {
        for (x = 0; x < window->w; ++x) {
            if ((XGetPixel(image, x, y) & mask) == (pixel & mask)) {
                if (x >= rect->x && x < rect->x + rect->w && y >= rect->y && y < rect->y + rect->h) {
                    ++*inside;
                } else {
                    ++*outside;
                }
            }
        }
    }
    XDestroyImage(image);
}

#define FB_W 32
#define FB_H 24

/* SDL_UpdateWindowSurfaceRects() must copy the part of each rectangle that is in the window */
static void CheckFramebufferRects(void)
{
    static const struct
    {
        SDL_Rect rect;
        SDL_Rect visible;
    } updates[] = {
        { { 0, 0, FB_W, FB_H }, { 0, 0, FB_W, FB_H } },
        { { 4, 3, 10, 12 }, { 4, 3, 10, 12 } },
        { { FB_W - 5, FB_H - 4, 20, 20 }, { FB_W - 5, FB_H - 4, 5, 4 } },
        { { -5, -4, 20, 20 }, { 0, 0, 15, 16 } },
        { { -5, 0, FB_W + 10, FB_H }, { 0, 0, FB_W, FB_H } },
        { { 0, -5, FB_W, FB_H + 10 }, { 0, 0, FB_W, FB_H } },
        { { -20, -20, 21, 21 }, { 0, 0, 1, 1 } },
        { { -20, 0, 20, FB_H }, { 0, 0, 0, 0 } },
        { { 0, -20, FB_W, 20 }, { 0, 0, 0, 0 } },
        { { FB_W, 0, 10, 10 }, { 0, 0, 0, 0 } },
        { { 0, FB_H, 10, 10 }, { 0, 0, 0, 0 } },
        { { FB_W + 5, FB_H + 5, 10, 10 }, { 0, 0, 0, 0 } },
        { { 0, 0, SDL_MAX_SINT32, SDL_MAX_SINT32 }, { 0, 0, FB_W, FB_H } },
        { { 10, 11, SDL_MAX_SINT32, SDL_MAX_SINT32 }, { 10, 11, FB_W - 10, FB_H - 11 } },
        { { SDL_MIN_SINT32, 0, SDL_MAX_SINT32, FB_H }, { 0, 0, 0, 0 } },
        { { 5, 5, 0, 10 }, { 0, 0, 0, 0 } },
        { { 5, 5, 10, -10 }, { 0, 0, 0, 0 } }
    };
    SDL_Surface *surface = SDL_GetWindowSurface(window);
    Uint32 before, after;
    int i;

    REQUIRE(surface != NULL);
    REQUIRE(window->internal->ximage != NULL);
    before = SDL_MapSurfaceRGB(surface, 255, 0, 0);
    after = SDL_MapSurfaceRGB(surface, 0, 0, 255);

    for (i = 0; i < SDL_arraysize(updates); ++i) {
        const SDL_Rect *visible = &updates[i].visible;
        const int failures = regression_failures;
        int inside, outside;

        SDL_FillSurfaceRect(surface, NULL, before);
        CHECK(SDL_UpdateWindowSurface(window));
        SDL_FillSurfaceRect(surface, NULL, after);
        CHECK(SDL_UpdateWindowSurfaceRects(window, &updates[i].rect, 1));

        CountPixels(after, visible, &inside, &outside);
        CHECK_INT(inside, visible->w * visible->h);
        CHECK_INT(outside, 0);
        CountPixels(before, visible, &inside, &outside);
        CHECK_INT(inside, 0);
        CHECK_INT(outside, FB_W * FB_H - visible->w * visible->h);
        if (regression_failures != failures) {
            printf("  with {%d, %d, %d, %d}\n", updates[i].rect.x, updates[i].rect.y, updates[i].rect.w, updates[i].rect.h);
        }
    }
}

static void framebuffer_rects(void)
{
    StartPeer();
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);
#ifndef NO_SHARED_MEMORY
    X11_XShmQueryExtension = NoShmQueryExtension;
#endif
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(FB_W, FB_H, 0);

    CheckFramebufferRects();

    QuitPeer();
}

static void framebuffer_rects_shm(void)
{
#ifdef NO_SHARED_MEMORY
    SKIP("SDL was built without shared memory");
#else
    StartPeer();
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(FB_W, FB_H, 0);

    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    if (!window->internal->use_mitshm) {
        SKIP("the X server has no shared memory");
    }
    CheckFramebufferRects();

    QuitPeer();
#endif
}

/* The memory functions of an application, which know how much memory SDL hasn't freed yet */
static SDL_AtomicInt sdl_allocations;
static bool no_memory_for_displays;
static int displays_without_memory_count;
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static void *SDLCALL CountingMalloc(size_t size)
{
    if (no_memory_for_displays && size == sizeof(SDL_VideoDisplay)) {
        ++displays_without_memory_count;
        return NULL;
    }
    SDL_AddAtomicInt(&sdl_allocations, 1);
    return original_malloc(size);
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    SDL_AddAtomicInt(&sdl_allocations, 1);
    return original_calloc(nmemb, size);
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    if (!mem) {
        SDL_AddAtomicInt(&sdl_allocations, 1);
    }
    return original_realloc(mem, size);
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&sdl_allocations, -1);
    }
    original_free(mem);
}

static void CountAllocations(void)
{
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
}

/* What SDL allocates with the memory functions of the application must be freed with them too, not by Xlib */
static void framebuffer_memory_functions(void)
{
#ifdef NO_SHARED_MEMORY
    SKIP("SDL was built without shared memory");
#else
    int before, i;

    CountAllocations();
    StartPeer();
    SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(FB_W, FB_H, 0);

    /* The first surface is with shared memory, if there is any, the others are without */
    REQUIRE(SDL_GetWindowSurface(window) != NULL);
    CHECK(SDL_DestroyWindowSurface(window));
    X11_XShmQueryExtension = NoShmQueryExtension;

    before = SDL_GetAtomicInt(&sdl_allocations);
    for (i = 0; i < 3; ++i) {
        REQUIRE(SDL_GetWindowSurface(window) != NULL);
        CHECK(SDL_GetAtomicInt(&sdl_allocations) > before);
        CHECK(SDL_UpdateWindowSurface(window));
        CHECK(SDL_DestroyWindowSurface(window));
        CHECK_INT(SDL_GetAtomicInt(&sdl_allocations), before);
    }

    QuitPeer();
#endif
}

/* Any client can set the property with the usable area of the desktop, and it can choose the size of the items */
static void workarea_format(void)
{
    static const unsigned char bytes[] = { 10, 20, 100, 50 };
    static const short shorts[] = { 10, 20, 100, 50 };
    static const long longs[] = { 10, 20, 100, 50 };
    SDL_Rect bounds, usable;
    SDL_DisplayID display;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    display = SDL_GetPrimaryDisplay();
    REQUIRE(SDL_GetDisplayBounds(display, &bounds));

    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)longs, 4);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK_INT(usable.x, 10);
    CHECK_INT(usable.y, 20);
    CHECK_INT(usable.w, 100);
    CHECK_INT(usable.h, 50);

    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 8, PropModeReplace, bytes, 4);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK(SDL_RectsEqual(&usable, &bounds));

    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 16, PropModeReplace, (const unsigned char *)shorts, 4);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK(SDL_RectsEqual(&usable, &bounds));

    X11_XDeleteProperty(peer, root, PeerAtom("_NET_WORKAREA"));
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK(SDL_RectsEqual(&usable, &bounds));

    QuitPeer();
}

/* _NET_WORKAREA is a single global bounding rectangle that can exclude an outer monitor when a dock
 * sits on an inner edge. SDL_GetDisplayUsableBounds() must preserve full display bounds instead of
 * zeroing them out, and must index _NET_WORKAREA using _NET_CURRENT_DESKTOP. */
static void workarea_non_intersecting_preserves_display_bounds(void)
{
    SDL_Rect bounds, usable;
    SDL_DisplayID display;
    long disjoint[4];
    long multi_desktop[8];
    long desktop_idx;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    display = SDL_GetPrimaryDisplay();
    REQUIRE(SDL_GetDisplayBounds(display, &bounds));

    X11_XDeleteProperty(peer, root, PeerAtom("_NET_CURRENT_DESKTOP"));
    disjoint[0] = (long)(bounds.x + bounds.w + 500);
    disjoint[1] = (long)(bounds.y + bounds.h + 500);
    disjoint[2] = 100L;
    disjoint[3] = 100L;
    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)disjoint, 4);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK(SDL_RectsEqual(&usable, &bounds));

    /* Two virtual desktops: _NET_CURRENT_DESKTOP = 1 selects the second 4-element tuple */
    multi_desktop[0] = (long)(bounds.x + 10);
    multi_desktop[1] = (long)(bounds.y + 20);
    multi_desktop[2] = 100L;
    multi_desktop[3] = 50L;
    multi_desktop[4] = (long)(bounds.x + 30);
    multi_desktop[5] = (long)(bounds.y + 40);
    multi_desktop[6] = 120L;
    multi_desktop[7] = 60L;
    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)multi_desktop, 8);
    desktop_idx = 1L;
    X11_XChangeProperty(peer, root, PeerAtom("_NET_CURRENT_DESKTOP"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)&desktop_idx, 1);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK_INT(usable.x, bounds.x + 30);
    CHECK_INT(usable.y, bounds.y + 40);
    CHECK_INT(usable.w, 120);
    CHECK_INT(usable.h, 60);

    /* Out-of-range desktop index falls back cleanly to desktop 0 */
    desktop_idx = 5L;
    X11_XChangeProperty(peer, root, PeerAtom("_NET_CURRENT_DESKTOP"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)&desktop_idx, 1);
    X11_XSync(peer, False);
    CHECK(SDL_GetDisplayUsableBounds(display, &usable));
    CHECK_INT(usable.x, bounds.x + 10);
    CHECK_INT(usable.y, bounds.y + 20);
    CHECK_INT(usable.w, 100);
    CHECK_INT(usable.h, 50);

    X11_XDeleteProperty(peer, root, PeerAtom("_NET_WORKAREA"));
    X11_XDeleteProperty(peer, root, PeerAtom("_NET_CURRENT_DESKTOP"));
    X11_XSync(peer, False);

    QuitPeer();
}

static void CheckIcon(const Uint32 *expected, unsigned long length)
{
    unsigned char *data = NULL;
    Atom type;
    int format;
    unsigned long count, left;

    X11_XSync(window->internal->videodata->display, False);
    REQUIRE(X11_XGetWindowProperty(peer, xwindow, PeerAtom("_NET_WM_ICON"), 0, 64, False, XA_CARDINAL,
                                  &type, &format, &count, &left, &data) == Success);
    CHECK_INT(type, length ? XA_CARDINAL : None);
    CHECK_INT(format, length ? 32 : 0);
    CHECK_INT(left, 0);
    REQUIRE(count == length);
    for (unsigned long i = 0; i < count; ++i) {
        CHECK((Uint32)((unsigned long *)data)[i] == expected[i]);
    }
    X11_XFree(data);
}

static void window_icon(void)
{
    Uint32 pixels[] = { 0xff000011, 0, 0xff223344, 0 };
    const Uint32 expected[] = { 1, 2, 0xff000011, 0xff223344, 2, 1, 0xff00ff00, 0xff00ff00 };
    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);
    SDL_Surface *icon = SDL_CreateSurfaceFrom(1, 2, SDL_PIXELFORMAT_ARGB8888, pixels, 8);
    SDL_Surface *alt = SDL_CreateSurface(2, 1, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(icon && alt);
    REQUIRE(SDL_FillSurfaceRect(alt, NULL, 0xff00ff00));
    SDL_VideoDevice *video = SDL_GetVideoDevice();
    REQUIRE(video->SetWindowIcon(video, window, icon)); // Preserve the padded pitch.
    CheckIcon(expected, 4);
    REQUIRE(SDL_AddSurfaceAlternateImage(icon, alt));
    REQUIRE(SDL_SetWindowIcon(window, icon));
    CheckIcon(expected, SDL_arraysize(expected));

    // Reject both an oversized image and an overflow of the combined property.
    alt->w = SDL_MAX_SINT32;
    alt->h = 2;
    CHECK(!video->SetWindowIcon(video, window, icon));
    alt->w = SDL_MAX_SINT32 - 2;
    alt->h = 1;
    CHECK(!video->SetWindowIcon(video, window, icon));
    alt->w = 2;
    CheckIcon(expected, SDL_arraysize(expected));
    REQUIRE(SDL_SetWindowIcon(window, NULL));
    CheckIcon(NULL, 0);
    SDL_DestroySurface(alt);
    SDL_DestroySurface(icon);
    QuitPeer();
}

/* Any client can set the state of a window, and it can choose the size of the items */
static void net_wm_state_format(void)
{
    Atom hidden;
    Uint32 packed;
    int format;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);
    hidden = PeerAtom("_NET_WM_STATE_HIDDEN");
    packed = (Uint32)hidden;

    for (format = 8; format <= 16; format += 8) {
        X11_XChangeProperty(peer, xwindow, PeerAtom("_NET_WM_STATE"), XA_ATOM, format, PropModeReplace, (const unsigned char *)&packed, sizeof(packed) * 8 / format);
        X11_XSync(peer, False);
        SDL_PumpEvents();
        CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED));
    }

    X11_XChangeProperty(peer, xwindow, PeerAtom("_NET_WM_STATE"), XA_ATOM, 32, PropModeReplace, (const unsigned char *)&hidden, 1);
    X11_XSync(peer, False);
    SDL_PumpEvents();
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);

    X11_XChangeProperty(peer, xwindow, PeerAtom("_NET_WM_STATE"), XA_ATOM, 32, PropModeReplace, (const unsigned char *)&hidden, 0);
    X11_XSync(peer, False);
    SDL_PumpEvents();
    CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED));

    QuitPeer();
}

/* The last colormap that was created for a window, and how many there were */
static Colormap last_colormap;
static int colormap_count;
static SDL_DYNX11FN_XCreateColormap real_XCreateColormap;

static Colormap RecordingCreateColormap(Display *display, Window w, Visual *visual, int alloc)
{
    last_colormap = real_XCreateColormap(display, w, visual, alloc);
    ++colormap_count;
    return last_colormap;
}

static int x_error;

static int RecordError(Display *display, XErrorEvent *error)
{
    x_error = error->error_code;
    return 0;
}

/* If the X server still has the colormap, after it has done everything that SDL wanted */
static bool ColormapExists(Colormap colormap)
{
    XErrorHandler handler;

    X11_XSync(SDL_GetVideoDevice()->internal->display, False);
    handler = X11_XSetErrorHandler(RecordError);
    x_error = Success;
    X11_XUninstallColormap(peer, colormap); /* does nothing if it isn't installed */
    X11_XSync(peer, False);
    X11_XSetErrorHandler(handler);
    return x_error == Success;
}

static Window settings_window;

/* Publishes the desktop settings of the user, with the resolution for text as the only one. See the XSETTINGS specification. */
static void PublishSettings(int dpi)
{
    static const char name[] = "Xft/DPI";
    static Uint32 serial;
    struct
    {
        Uint8 byte_order;
        Uint8 unused[3];
        Uint32 serial;
        Uint32 count;
        Uint8 type;
        Uint8 unused2;
        Uint16 name_length;
        char name[8];
        Uint32 setting_serial;
        Uint32 value;
    } settings;

    SDL_COMPILE_TIME_ASSERT(settings_size, sizeof(settings) == 32);

    SDL_zero(settings);
    settings.byte_order = (SDL_BYTEORDER == SDL_BIG_ENDIAN) ? MSBFirst : LSBFirst;
    settings.serial = settings.setting_serial = ++serial;
    settings.count = 1;
    settings.name_length = (Uint16)SDL_strlen(name);
    SDL_memcpy(settings.name, name, sizeof(name));
    settings.value = (Uint32)dpi * 1024;
    X11_XChangeProperty(peer, settings_window, PeerAtom("_XSETTINGS_SETTINGS"), PeerAtom("_XSETTINGS_SETTINGS"), 8, PropModeReplace,
                        (const unsigned char *)&settings, sizeof(settings));
    X11_XSync(peer, False);
}

/* Starts the program that manages the desktop settings */
static void StartSettingsManager(int dpi)
{
    const Atom selection = PeerAtom("_XSETTINGS_S0");
    XEvent event;

    settings_window = X11_XCreateWindow(peer, root, 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);
    PublishSettings(dpi);
    X11_XSetSelectionOwner(peer, selection, settings_window, CurrentTime);

    SDL_zero(event);
    event.xclient.type = ClientMessage;
    event.xclient.window = root;
    event.xclient.message_type = PeerAtom("MANAGER");
    event.xclient.format = 32;
    event.xclient.data.l[0] = CurrentTime;
    event.xclient.data.l[1] = (long)selection;
    event.xclient.data.l[2] = (long)settings_window;
    X11_XSendEvent(peer, root, False, StructureNotifyMask, &event);
    X11_XSync(peer, False);
}

static float GetContentScale(void)
{
    int i;

    /* SDL looks for the settings when it hears of a new manager, and for events of its window after that */
    for (i = 0; i < 3; ++i) {
        X11_XSync(SDL_GetVideoDevice()->internal->display, False);
        SDL_PumpEvents();
    }
    return SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
}

/* What the window manager does with the window when its border changes */
static enum
{
    WM_KEEPS_WINDOW,
    WM_REMAPS_WINDOW,       /* some do this to change the frame */
    WM_MINIMIZES_WINDOW     /* not because of the border, but at the same time */
} wm_action;
static int wm_syncs;
static Uint64 wm_start;
static SDL_DYNX11FN_XSync real_XSync;

static void UnmapWindow(Window w)
{
    X11_XWithdrawWindow(peer, w, DefaultScreen(peer));
    real_XSync(peer, False);
}

/* The window manager does its work while SDL waits for the X server */
static int WindowManagerSync(Display *display, Bool discard)
{
    const int result = real_XSync(display, discard);

    if (display != peer && wm_start) {
        ++wm_syncs;
        if (wm_syncs == 1 && wm_action != WM_KEEPS_WINDOW) {
            UnmapWindow(xwindow);
        } else if (wm_syncs == 3 && wm_action == WM_REMAPS_WINDOW) {
            X11_XMapRaised(peer, xwindow);
            real_XSync(peer, False);
        }
        REQUIRE(SDL_GetTicks() - wm_start < 3000); /* SDL waits for something that never happens */
    }
    return result;
}

static void SetBordered(bool bordered)
{
    wm_syncs = 0;
    wm_start = SDL_GetTicks();
    CHECK(SDL_SetWindowBordered(window, bordered));
    wm_start = 0;
}

/* Gives the window a frame, like most window managers do */
static Window AddFrame(void)
{
    const Window frame = X11_XCreateWindow(peer, root, 0, 0, 320, 240, 0, CopyFromParent, InputOutput, CopyFromParent, 0, NULL);

    X11_XMapRaised(peer, frame);
    X11_XReparentWindow(peer, xwindow, frame, 0, 0);
    X11_XSync(peer, False);
    X11_XSetInputFocus(peer, xwindow, RevertToNone, CurrentTime);
    X11_XSync(peer, False);
    return frame;
}

/* Handles events until the window has the focus */
static void WaitForFocus(void)
{
    const Uint64 end = SDL_GetTicks() + 5000;

    do {
        X11_XSync(window->internal->videodata->display, False);
        SDL_PumpEvents();
    } while (!(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) && SDL_GetTicks() < end);
    REQUIRE(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static int GetMapState(void)
{
    XWindowAttributes attr;

    REQUIRE(X11_XGetWindowAttributes(peer, xwindow, &attr));
    return attr.map_state;
}

static Window GetFocusWindow(void)
{
    Window result = None;
    int revert_to;

    X11_XGetInputFocus(peer, &result, &revert_to);
    return result;
}

/* If the application has asked the window manager for a border */
static bool HasBorderHint(void)
{
    Atom type;
    int format;
    unsigned long count, bytes_left;
    unsigned char *data = NULL;
    bool result;

    REQUIRE(X11_XGetWindowProperty(peer, xwindow, PeerAtom("_MOTIF_WM_HINTS"), 0, 5, False, AnyPropertyType,
                                   &type, &format, &count, &bytes_left, &data) == Success);
    REQUIRE(format == 32 && count == 5);
    result = ((long *)data)[2] != 0;
    X11_XFree(data);
    return result;
}

/* The size limits, as the window manager reads them */
static XSizeHints GetSizeHints(void)
{
    XSizeHints hints;
    long supplied;

    SDL_zero(hints);
    X11_XSync(window->internal->videodata->display, False);
    REQUIRE(X11_XGetWMNormalHints(peer, xwindow, &hints, &supplied));
    return hints;
}

/* The parent of a window, as the window manager knows it */
static Window GetTransientFor(SDL_Window *child)
{
    Atom type;
    int format;
    unsigned long count, bytes_left;
    unsigned char *data = NULL;
    Window result = None;

    X11_XSync(child->internal->videodata->display, False);
    REQUIRE(X11_XGetWindowProperty(peer, child->internal->xwindow, XA_WM_TRANSIENT_FOR, 0, 1, False, XA_WINDOW,
                                   &type, &format, &count, &bytes_left, &data) == Success);
    if (type == XA_WINDOW && format == 32 && count == 1) {
        result = *(Window *)data;
    }
    X11_XFree(data);
    return result;
}

/* A window that the application has created itself, without SDL */
static Window CreatePeerWindow(void)
{
    const Window result = X11_XCreateWindow(peer, root, 10, 10, 320, 240, 0, CopyFromParent, InputOutput, CopyFromParent, 0, NULL);

    X11_XMapRaised(peer, result);
    X11_XSync(peer, False);
    return result;
}

static SDL_Window *WrapPeerWindow(Window w)
{
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Window *result;

    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X11_WINDOW_NUMBER, (Sint64)w);
    result = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(result != NULL);
    return result;
}

#ifdef SDL_VIDEO_DRIVER_X11_XFIXES
/* The pointer barriers that exist */
static PointerBarrier barriers[8];
static int barrier_count;
static int unknown_barriers;    /* how many were destroyed that didn't exist */
static SDL_DYNX11FN_XFixesCreatePointerBarrier real_XFixesCreatePointerBarrier;
static SDL_DYNX11FN_XFixesDestroyPointerBarrier real_XFixesDestroyPointerBarrier;

static PointerBarrier CountingCreatePointerBarrier(Display *display, Window w, int x1, int y1, int x2, int y2, int directions, int num_devices, int *devices)
{
    const PointerBarrier barrier = real_XFixesCreatePointerBarrier(display, w, x1, y1, x2, y2, directions, num_devices, devices);

    REQUIRE(barrier_count < SDL_arraysize(barriers));
    barriers[barrier_count++] = barrier;
    return barrier;
}

static void CountingDestroyPointerBarrier(Display *display, PointerBarrier barrier)
{
    int i;

    for (i = 0; i < barrier_count; ++i) {
        if (barriers[i] == barrier) {
            barriers[i] = barriers[--barrier_count];
            real_XFixesDestroyPointerBarrier(display, barrier);
            return;
        }
    }
    ++unknown_barriers;
}

/* Must run after StartPeer() */
static void CountBarriers(void)
{
    real_XFixesCreatePointerBarrier = X11_XFixesCreatePointerBarrier;
    X11_XFixesCreatePointerBarrier = CountingCreatePointerBarrier;
    real_XFixesDestroyPointerBarrier = X11_XFixesDestroyPointerBarrier;
    X11_XFixesDestroyPointerBarrier = CountingDestroyPointerBarrier;
}

static Status QueryXFixes4(Display *display, int *major, int *minor)
{
    *major = 4;
    *minor = 0;
    return 1;
}

#endif

#if defined(SDL_VIDEO_DRIVER_X11_XFIXES) || defined(SDL_VIDEO_DRIVER_X11_XRANDR)
/* Overwrites some blocks of memory when they are freed, and keeps them, so using one later always has the same effect */
static struct
{
    void *mem;
    size_t size;
    bool freed;
} watched_blocks[16];
static int freed_blocks;
static SDL_free_func watched_free;

static void SDLCALL OverwritingFree(void *mem)
{
    int i;

    for (i = 0; mem && i < SDL_arraysize(watched_blocks); ++i) {
        if (mem == watched_blocks[i].mem) {
            CHECK(!watched_blocks[i].freed);
            SDL_memset(mem, 0xDD, watched_blocks[i].size);
            watched_blocks[i].freed = true;
            ++freed_blocks;
            return;
        }
    }
    watched_free(mem);
}

static void WatchMemory(void *mem, size_t size)
{
    int i;

    if (!watched_free) {
        SDL_malloc_func malloc_func;
        SDL_calloc_func calloc_func;
        SDL_realloc_func realloc_func;

        SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &watched_free);
        SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, OverwritingFree);
    }
    for (i = 0; watched_blocks[i].mem; ++i) {
        REQUIRE(i + 1 < SDL_arraysize(watched_blocks));
    }
    watched_blocks[i].mem = mem;
    watched_blocks[i].size = size;
}
#endif

/* A window is destroyed while the mouse is confined to a part of it */
static void destroy_confined_window(void)
{
#ifndef SDL_VIDEO_DRIVER_X11_XFIXES
    SKIP("SDL was built without XFixes");
#else
    const SDL_Rect rect = { 10, 10, 100, 100 };
    Window confined_xwindow, other_xwindow;
    SDL_Window *confined, *other;

    StartPeer();
    CountBarriers();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    if (!X11_XfixesIsInitialized()) {
        SKIP("the X server has no pointer barriers");
    }

    /* SDL hides its own windows before it destroys them, and that already removes the barriers */
    other_xwindow = CreatePeerWindow();
    confined_xwindow = CreatePeerWindow();
    X11_XSetInputFocus(peer, confined_xwindow, RevertToNone, CurrentTime);
    X11_XSync(peer, False);
    other = WrapPeerWindow(other_xwindow);
    confined = WrapPeerWindow(confined_xwindow);
    REQUIRE(SDL_GetWindowFlags(confined) & SDL_WINDOW_INPUT_FOCUS);

    CHECK(SDL_SetWindowMouseRect(confined, &rect));
    CHECK_INT(barrier_count, 4);

    SDL_DestroyWindow(other);
    CHECK_INT(barrier_count, 4);

    WatchMemory(confined->internal, sizeof(*confined->internal));
    SDL_DestroyWindow(confined);
    CHECK_INT(freed_blocks, 1);
    CHECK_INT(barrier_count, 0);
    CHECK_INT(unknown_barriers, 0);

    QuitPeer();
#endif
}

/* Pointer barriers need version 5 of an extension. Without it, SDL_SetWindowMouseRect() fails. */
static void mouse_rect_without_xfixes(void)
{
#ifndef SDL_VIDEO_DRIVER_X11_XFIXES
    SKIP("SDL was built without XFixes");
#else
    const SDL_Rect rect = { 10, 10, 100, 100 };
    int i;

    StartPeer();
    CountBarriers();

    for (i = 0; i < 3; ++i) {
        const bool supported = (i == 0);

        if (i == 1) {
            /* An X server with an old version */
            X11_XFixesQueryVersion = QueryXFixes4;
        } else if (i == 2) {
            /* The library is missing */
            SDL_X11_HAVE_XFIXES = 0;
        }
        /* SDL_Quit() has reset the hints */
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);
        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        if (i == 0 && !X11_XfixesIsInitialized()) {
            SKIP("the X server has no pointer barriers");
        }
        CreateWindow(320, 240, 0);
        REQUIRE(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS);

        SDL_ClearError();
        CHECK_INT(X11_XfixesIsInitialized(), supported);
        CHECK_INT(SDL_SetWindowMouseRect(window, &rect), supported);
        CHECK_INT(*SDL_GetError() == 0, supported);
        CHECK_INT(barrier_count, supported ? 4 : 0);

        SDL_Quit();
        CHECK_INT(barrier_count, 0);
        CHECK_INT(unknown_barriers, 0);
    }

    QuitPeer();
#endif
}

/* The application doesn't notice if the window manager unmaps the window for a moment to change the border */
static void CheckBorderOfVisibleWindow(void)
{
    SDL_Event event;
    int i;

    CreateWindow(320, 240, 0);
    WaitForFocus();
    for (i = 0; i < 4; ++i) {
        const bool bordered = (i % 2) != 0;

        wm_action = (i < 2) ? WM_KEEPS_WINDOW : WM_REMAPS_WINDOW;
        SetBordered(bordered);
        CHECK_INT(HasBorderHint(), bordered);
        CHECK_INT(GetMapState(), IsViewable);
        CHECK_INT(GetFocusWindow(), xwindow);

        while (SDL_PollEvent(&event)) {
            CHECK(event.type != SDL_EVENT_WINDOW_MINIMIZED);
            CHECK(event.type != SDL_EVENT_WINDOW_HIDDEN);
            CHECK(event.type != SDL_EVENT_WINDOW_SHOWN);
            CHECK(event.type != SDL_EVENT_WINDOW_RESTORED);
        }
        CHECK(!(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)));
        WaitForFocus();
    }
    SDL_DestroyWindow(window);
    wm_action = WM_KEEPS_WINDOW;
}

/* Changing the border of a window doesn't wait until the user restores it */
static void set_bordered_while_minimized(void)
{
    Window frame;

    StartPeer();
    PeerAtom("_MOTIF_WM_HINTS");
    real_XSync = X11_XSync;
    X11_XSync = WindowManagerSync;
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    CheckBorderOfVisibleWindow();

    /* The window manager has minimized the window, SDL doesn't know it yet */
    CreateWindow(320, 240, 0);
    WaitForFocus();
    UnmapWindow(xwindow);
    SetBordered(false);
    CHECK(wm_syncs < 10); /* SDL didn't wait at all */
    CHECK(!HasBorderHint());
    CHECK_INT(GetMapState(), IsUnmapped);
    SDL_PumpEvents();
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);

    /* Now it knows it */
    SetBordered(true);
    CHECK(wm_syncs < 10);
    CHECK(HasBorderHint());
    SDL_PumpEvents();
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    SDL_DestroyWindow(window);

    /* It is minimized at the same time */
    CreateWindow(320, 240, 0);
    WaitForFocus();
    wm_action = WM_MINIMIZES_WINDOW;
    SetBordered(false);
    CHECK(!HasBorderHint());
    CHECK_INT(GetMapState(), IsUnmapped);
    SDL_PumpEvents();
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    SDL_DestroyWindow(window);

    /* Only the frame is unmapped */
    wm_action = WM_KEEPS_WINDOW;
    CreateWindow(320, 240, 0);
    frame = AddFrame();
    WaitForFocus();
    UnmapWindow(frame);
    CHECK_INT(GetMapState(), IsUnviewable);
    SetBordered(false);
    CHECK(wm_syncs < 10);
    CHECK(!HasBorderHint());
    CHECK_INT(GetMapState(), IsUnviewable);

    QuitPeer();
}

/* 0 means no limit for SDL_SetWindowMaximumSize(), but not for the window manager */
static void maximum_size_in_one_direction(void)
{
    XSizeHints hints;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, SDL_WINDOW_RESIZABLE);

    CHECK(SDL_SetWindowMaximumSize(window, 800, 600));
    hints = GetSizeHints();
    CHECK(hints.flags & PMaxSize);
    CHECK_INT(hints.max_width, 800);
    CHECK_INT(hints.max_height, 600);

    CHECK(SDL_SetWindowMaximumSize(window, 800, 0));
    hints = GetSizeHints();
    CHECK(hints.flags & PMaxSize);
    CHECK_INT(hints.max_width, 800);
    CHECK(hints.max_height >= 16384);

    CHECK(SDL_SetWindowMaximumSize(window, 0, 600));
    hints = GetSizeHints();
    CHECK(hints.flags & PMaxSize);
    CHECK(hints.max_width >= 16384);
    CHECK_INT(hints.max_height, 600);

    CHECK(SDL_SetWindowMaximumSize(window, 0, 0));
    hints = GetSizeHints();
    CHECK(!(hints.flags & PMaxSize));

    QuitPeer();
}

/* 0.0f means no limit for SDL_SetWindowAspectRatio(), but not for the window manager */
static void aspect_ratio_without_maximum(void)
{
    XSizeHints hints;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, SDL_WINDOW_RESIZABLE);

    CHECK(SDL_SetWindowAspectRatio(window, 1.5f, 2.0f));
    hints = GetSizeHints();
    CHECK(hints.flags & PAspect);
    CHECK_INT(hints.min_aspect.x, 3);
    CHECK_INT(hints.min_aspect.y, 2);
    CHECK_INT(hints.max_aspect.x, 2);
    CHECK_INT(hints.max_aspect.y, 1);

    CHECK(SDL_SetWindowAspectRatio(window, 1.5f, 0.0f));
    hints = GetSizeHints();
    CHECK(hints.flags & PAspect);
    CHECK_INT(hints.min_aspect.x, 3);
    CHECK_INT(hints.min_aspect.y, 2);
    CHECK(hints.max_aspect.y > 0);
    CHECK(hints.max_aspect.x >= 16384 * hints.max_aspect.y);

    CHECK(SDL_SetWindowAspectRatio(window, 0.0f, 1.5f));
    hints = GetSizeHints();
    CHECK(hints.flags & PAspect);
    CHECK_INT(hints.min_aspect.x, 0);
    CHECK(hints.min_aspect.y > 0);
    CHECK_INT(hints.max_aspect.x, 3);
    CHECK_INT(hints.max_aspect.y, 2);

    CHECK(SDL_SetWindowAspectRatio(window, 0.0f, 0.0f));
    hints = GetSizeHints();
    CHECK(!(hints.flags & PAspect));

    QuitPeer();
}

/* A window that isn't modal anymore still belongs to its parent */
static void parent_of_former_modal_window(void)
{
    SDL_Window *child;

    StartPeer();
    PeerAtom("_MOTIF_WM_HINTS"); /* without it, SDL uses the hint for the parent as one for the border */
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);
    child = SDL_CreateWindow("child", 160, 120, 0);
    REQUIRE(child != NULL);
    CHECK_INT(GetTransientFor(child), None);

    CHECK(SDL_SetWindowParent(child, window));
    CHECK_INT(GetTransientFor(child), xwindow);
    CHECK(SDL_SetWindowModal(child, true));
    CHECK_INT(GetTransientFor(child), xwindow);
    CHECK(SDL_SetWindowModal(child, false));
    CHECK(SDL_GetWindowParent(child) == window);
    CHECK_INT(GetTransientFor(child), xwindow);

    CHECK(SDL_SetWindowParent(child, NULL));
    CHECK_INT(GetTransientFor(child), None);

    QuitPeer();
}

/* SDL_CreateRenderer() replaces the X window if it needs one with another visual. Its children belong to the new one. */
static void parent_of_recreated_window(void)
{
    SDL_Window *child, *other;
    Window old_xwindow;

    StartPeer();
    PeerAtom("_MOTIF_WM_HINTS");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);
    child = SDL_CreateWindow("child", 160, 120, 0);
    other = SDL_CreateWindow("other", 160, 120, 0);
    REQUIRE(child != NULL && other != NULL);
    CHECK(SDL_SetWindowParent(child, window));
    CHECK_INT(GetTransientFor(child), xwindow);

    old_xwindow = xwindow;
    REQUIRE(SDL_RecreateWindow(window, 0));
    xwindow = window->internal->xwindow;
    REQUIRE(xwindow != old_xwindow);
    CHECK_INT(GetTransientFor(child), xwindow);
    CHECK_INT(GetTransientFor(other), None);
    CHECK_INT(GetTransientFor(window), None);

    /* The child still knows its parent if it's the one that is replaced */
    REQUIRE(SDL_RecreateWindow(child, 0));
    CHECK_INT(GetTransientFor(child), xwindow);

    QuitPeer();
}

/* SDL_CreateRenderer() replaces the X window, but there is no visual with these attributes, neither for the new window nor for the old one. */
static void window_without_visual(void)
{
    driver_leaks = true;
    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    window = SDL_CreateWindow("x11window", 320, 240, SDL_WINDOW_OPENGL);
    if (!window) {
        SKIP("OpenGL is not available");
    }

    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 1000);
    CHECK(SDL_CreateRenderer(window, "opengl") == NULL);
    CHECK_INT(SDL_GetWindowFlags(window) & SDL_WINDOW_OPENGL, 0);

    /* The window still works */
    CHECK(SDL_SetWindowTitle(window, "without OpenGL"));
    CHECK(SDL_GetWindowSurface(window) != NULL);
    CHECK(SDL_UpdateWindowSurface(window));
    SDL_DestroyWindow(window);
    QuitPeer();
}

/* Creates and destroys a window, also if there is no memory for a part of it */
static void CheckColormapOfWindow(void)
{
    int i;

    colormap_count = 0;
    CreateWindow(320, 240, 0);
    CHECK_INT(colormap_count, 1);
    CHECK(ColormapExists(last_colormap));
    SDL_DestroyWindow(window);
    CHECK(!ColormapExists(last_colormap));

    for (i = 0; i < 1000; ++i) {
        bool failed;

        colormap_count = 0;
        FailAllocation(i);
        window = SDL_CreateWindow("x11window", 320, 240, 0);
        failed = RestoreAllocations();
        if (window) {
            CHECK_INT(colormap_count, 1);
            CHECK(ColormapExists(last_colormap));
            SDL_DestroyWindow(window);
        }
        if (colormap_count > 0) {
            CHECK(!ColormapExists(last_colormap));
        }
        if (!failed) {
            break;
        }
    }
    CHECK(i > 0 && i < 1000);
}

/* Each window has its own colormap. Unlike the window, an X server only destroys it if it's told to, or at the end. */
static void colormap_is_freed(void)
{
    XVisualInfo template, *visuals;
    XSetWindowAttributes attributes;
    Window external_xwindow;
    SDL_Window *external;
    char visual_id[32];
    int count = 0;

    StartPeer();
    real_XCreateColormap = X11_XCreateColormap;
    X11_XCreateColormap = RecordingCreateColormap;
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    CheckColormapOfWindow();

    /* This kind has a colormap that SDL must fill */
    SDL_zero(template);
    template.screen = DefaultScreen(peer);
    template.class = DirectColor;
    visuals = X11_XGetVisualInfo(peer, VisualScreenMask | VisualClassMask, &template, &count);
    if (visuals && count > 0) {
        SDL_snprintf(visual_id, sizeof(visual_id), "0x%lx", (unsigned long)visuals[0].visualid);
        SDL_SetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID, visual_id);
        CheckColormapOfWindow();
        SDL_ResetHint(SDL_HINT_VIDEO_X11_WINDOW_VISUALID);
    }
    if (visuals) {
        X11_XFree(visuals);
    }

    /* The colormap of a window that SDL hasn't created isn't SDL's either */
    SDL_zero(attributes);
    attributes.colormap = real_XCreateColormap(peer, root, DefaultVisual(peer, DefaultScreen(peer)), AllocNone);
    external_xwindow = X11_XCreateWindow(peer, root, 0, 0, 320, 240, 0, CopyFromParent, InputOutput, CopyFromParent, CWColormap, &attributes);
    X11_XMapRaised(peer, external_xwindow);
    X11_XSync(peer, False);
    external = WrapPeerWindow(external_xwindow);
    SDL_DestroyWindow(external);
    CHECK(ColormapExists(attributes.colormap));

    QuitPeer();
}

/* SDL needs a window to ask GLX what it supports */
static void colormap_for_glx_is_freed(void)
{
    driver_leaks = true;
    StartPeer();
    SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "0");
    real_XCreateColormap = X11_XCreateColormap;
    X11_XCreateColormap = RecordingCreateColormap;
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    colormap_count = 0;
    if (!SDL_GL_LoadLibrary(NULL) || colormap_count == 0) {
        SKIP("GLX doesn't work");
    }
    CHECK_INT(colormap_count, 1);
    CHECK(!ColormapExists(last_colormap));
    SDL_GL_UnloadLibrary();

    QuitPeer();
}

/* The program that manages the desktop settings can start, or start again, while there is a window */
static void settings_manager_starts_late(void)
{
    static const long workarea[] = { 10, 20, 100, 50 };

    StartPeer();
    SDL_unsetenv_unsafe("GDK_SCALE");
    if (DefaultScreen(peer) != 0) {
        SKIP("the settings are for screen 0");
    }
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);
    CHECK(GetContentScale() == 1.0f);

    StartSettingsManager(192);
    CHECK(GetContentScale() == 2.0f);
    PublishSettings(144);
    CHECK(GetContentScale() == 1.5f);

    X11_XDestroyWindow(peer, settings_window);
    X11_XSync(peer, False);
    GetContentScale();
    StartSettingsManager(288);
    CHECK(GetContentScale() == 3.0f);

    /* SDL also needs to hear of other changes on the desktop */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    X11_XChangeProperty(peer, root, PeerAtom("_NET_WORKAREA"), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)workarea, 4);
    X11_XSync(peer, False);
    SDL_PumpEvents();
    CHECK(SDL_HasEvent(SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED));
    X11_XDeleteProperty(peer, root, PeerAtom("_NET_WORKAREA"));

    QuitPeer();
}

static SDL_DYNX11FN_XQueryTree real_XQueryTree;
static SDL_DYNX11FN_XFree real_XFree;
static Window *child_list; /* what XQueryTree has returned last */
static int child_lists;
static int freed_child_lists;

static int CountingQueryTree(Display *display, Window w, Window *root_return, Window *parent, Window **children, unsigned int *count)
{
    const int result = real_XQueryTree(display, w, root_return, parent, children, count);

    if (result && *children) {
        ++child_lists;
        child_list = *children;
    }
    return result;
}

static int CountingFreeX(void *data)
{
    if (data && data == child_list) {
        ++freed_child_lists;
        child_list = NULL;
    }
    return real_XFree(data);
}

/* SDL asks for the parent of a window that it hasn't created, and gets a list of the child windows too */
static void sync_window_with_child_windows(void)
{
    Window external_xwindow;
    int i;

    StartPeer();
    external_xwindow = CreatePeerWindow();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = WrapPeerWindow(external_xwindow);
    SDL_PumpEvents();

    real_XQueryTree = X11_XQueryTree;
    X11_XQueryTree = CountingQueryTree;
    real_XFree = X11_XFree;
    X11_XFree = CountingFreeX;
    for (i = 0; i < 2; ++i) {
        int x = 0, y = 0, w = 0, h = 0;

        CHECK(SDL_SetWindowSize(window, 100 + i, 120 + i));
        CHECK(SDL_SyncWindow(window));
        CHECK(SDL_GetWindowSize(window, &w, &h));
        CHECK_INT(w, 100 + i);
        CHECK_INT(h, 120 + i);
        CHECK(SDL_SetWindowPosition(window, 30 + i, 40 + i));
        CHECK(SDL_SyncWindow(window));
        CHECK(SDL_GetWindowPosition(window, &x, &y));
        CHECK_INT(x, 30 + i);
        CHECK_INT(y, 40 + i);
        CHECK_INT(child_lists, i * 2); /* there is no list if there are no child windows */
        CHECK_INT(freed_child_lists, child_lists);

        X11_XCreateWindow(peer, external_xwindow, 0, 0, 10, 10, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);
        X11_XSync(peer, False);
    }

    QuitPeer();
}

/* The owner of a window that SDL hasn't created can destroy it at any time. An error that isn't caught ends the application. */
static void sync_destroyed_window(void)
{
    int i;

    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    for (i = 0; i < 2; ++i) {
        const bool sent = (i == 0); /* if the window still exists when the X server gets the last requests for it */
        const Window external_xwindow = CreatePeerWindow();
        XErrorHandler handler;
        Display *display;

        window = WrapPeerWindow(external_xwindow);
        SDL_PumpEvents();
        display = window->internal->videodata->display;

        handler = X11_XSetErrorHandler(RecordError);
        x_error = Success;
        CHECK(SDL_SetWindowPosition(window, 30, 40));
        CHECK(SDL_SetWindowSize(window, 100, 120));
        if (sent) {
            X11_XSync(display, False);
        }
        CHECK_INT(x_error, Success);

        X11_XDestroyWindow(peer, external_xwindow);
        X11_XSync(peer, False);
        SDL_SyncWindow(window);
        X11_XSync(display, False);
        CHECK_INT(x_error, Success);
        CHECK_INT(window->internal->pending_operation, X11_PENDING_OP_NONE);
        /* There is no other size or position that could be expected now */
        CHECK_INT(window->internal->expected.x, 30);
        CHECK_INT(window->internal->expected.y, 40);
        CHECK_INT(window->internal->expected.w, 100);
        CHECK_INT(window->internal->expected.h, 120);

        SDL_DestroyWindow(window);
        X11_XSync(display, False);
        X11_XSetErrorHandler(handler);
    }
    QuitPeer();
}

static Atom icc_atom;
static int icc_reads;
static unsigned char *icc_data; /* what Xlib has returned last and SDL hasn't freed */

static int IccGetWindowProperty(Display *display, Window w, Atom property, long offset, long length, Bool del, Atom req_type,
                                Atom *type, int *format, unsigned long *count, unsigned long *bytes_left, unsigned char **data)
{
    const int result = PaddedGetWindowProperty(display, w, property, offset, length, del, req_type, type, format, count, bytes_left, data);

    if (property == icc_atom && result == Success && *data) {
        CHECK(icc_data == NULL);
        icc_data = *data;
        ++icc_reads;
    }
    return result;
}

static int IccFree(void *data)
{
    if (data == icc_data) {
        icc_data = NULL;
    }
    return real_XFree(data);
}

/* The screen has a color profile, but SDL has no memory for its copy of it */
static void icc_profile_without_memory(void)
{
    static const Uint8 profile[] = { 1, 2, 3, 4, 5 };
    char name[32];
    void *data;
    size_t size = 0;

    StartPeer();
    X11_XGetWindowProperty = IccGetWindowProperty;
    real_XFree = X11_XFree;
    X11_XFree = IccFree;
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CreateWindow(320, 240, 0);

    if (DefaultScreen(peer) > 0) {
        SDL_snprintf(name, sizeof(name), "_ICC_PROFILE_%d", DefaultScreen(peer));
    } else {
        SDL_strlcpy(name, "_ICC_PROFILE", sizeof(name));
    }
    icc_atom = PeerAtom(name);
    X11_XChangeProperty(peer, root, icc_atom, XA_CARDINAL, 8, PropModeReplace, profile, sizeof(profile));
    X11_XSync(peer, False);

    data = SDL_GetWindowICCProfile(window, &size);
    REQUIRE(data != NULL);
    CHECK_INT(size, sizeof(profile));
    CHECK(SDL_memcmp(data, profile, sizeof(profile)) == 0);
    CHECK(icc_reads > 0);
    CHECK(icc_data == NULL);
    SDL_free(data);

    icc_reads = 0;
    FailAllocation(0);
    data = SDL_GetWindowICCProfile(window, &size);
    CHECK(RestoreAllocations());
    CHECK(data == NULL);
    CHECK(icc_reads > 0);
    CHECK(icc_data == NULL);
    SDL_free(data);

    X11_XDeleteProperty(peer, root, icc_atom);
    QuitPeer();
}

/* SDL has no memory for any display, neither for those of XRandR nor for the one that it uses without them */
static void displays_without_memory(void)
{
    int before = 0;
    int i, j;

    CountAllocations();
    StartPeer();
    for (i = 0; i < 2; ++i) {
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_X11_XRANDR, i ? "1" : "0", SDL_HINT_OVERRIDE);
        for (j = 0; j < 3; ++j) {
            no_memory_for_displays = true;
            displays_without_memory_count = 0;
            CHECK(!SDL_Init(SDL_INIT_VIDEO));
            CHECK(displays_without_memory_count > 0);
            no_memory_for_displays = false;
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            if (j == 0) {
                before = SDL_GetAtomicInt(&sdl_allocations);
            }
            CHECK_INT(SDL_GetAtomicInt(&sdl_allocations), before);
        }
    }

    /* This isn't QuitPeer(), because Xlib keeps some memory, and LeakSanitizer can't tell whose it is if it was unloaded */
    SDL_Quit();
    X11_XCloseDisplay(peer);
}

#ifdef SDL_VIDEO_DRIVER_X11_XRANDR

/* Two monitors side by side, because the X server of a test usually has only one, and nobody can unplug it */
#define MONITOR_W 640
#define MONITOR_H 480

static const SDL_Point monitor_modes[] = { { MONITOR_W, MONITOR_H }, { 320, 200 } };

static struct
{
    bool connected;
    int mode;       /* index in monitor_modes, 0 is the one of the desktop */
    bool changed;   /* the X server has sent an event about it */
} monitors[2];
static bool unplug_after_mode_change;

static void UnplugMonitor(int monitor);

/* These are only names, any number will do */
#define OUTPUT_ID(i) ((RROutput)(0x300 + (i)))
#define CRTC_ID(i)   ((RRCrtc)(0x400 + (i)))
#define MODE_ID(i)   ((RRMode)(0x500 + (i)))

static SDL_DYNX11FN_XCheckIfEvent real_XCheckIfEvent;
static int output_infos; /* that SDL hasn't freed */

static Status MonitorQueryVersion(Display *display, int *major, int *minor)
{
    *major = 1;
    *minor = 3;
    return 1;
}

static XRRScreenResources *MonitorGetScreenResources(Display *display, Window w)
{
    static RROutput outputs[SDL_arraysize(monitors)];
    static RRCrtc crtcs[SDL_arraysize(monitors)];
    static XRRModeInfo modes[SDL_arraysize(monitor_modes)];
    XRRScreenResources *resources = (XRRScreenResources *)calloc(1, sizeof(*resources));
    int i;

    REQUIRE(resources != NULL);
    for (i = 0; i < SDL_arraysize(monitors); ++i) {
        outputs[i] = OUTPUT_ID(i);
        crtcs[i] = CRTC_ID(i);
    }
    for (i = 0; i < SDL_arraysize(monitor_modes); ++i) {
        modes[i].id = MODE_ID(i);
        modes[i].width = monitor_modes[i].x;
        modes[i].height = monitor_modes[i].y;
        modes[i].hTotal = 1000;
        modes[i].vTotal = 1000;
        modes[i].dotClock = 60 * 1000 * 1000;
    }
    resources->outputs = outputs;
    resources->noutput = SDL_arraysize(outputs);
    resources->crtcs = crtcs;
    resources->ncrtc = SDL_arraysize(crtcs);
    resources->modes = modes;
    resources->nmode = SDL_arraysize(modes);
    return resources;
}

static void MonitorFreeScreenResources(XRRScreenResources *resources)
{
    free(resources);
}

static XRROutputInfo *MonitorGetOutputInfo(Display *display, XRRScreenResources *resources, RROutput output)
{
    static char name[] = "TEST";
    static RRMode modes[SDL_arraysize(monitor_modes)];
    const int monitor = (int)(output - OUTPUT_ID(0));
    XRROutputInfo *info = (XRROutputInfo *)calloc(1, sizeof(*info));
    int i;

    REQUIRE(info != NULL && monitor >= 0 && monitor < SDL_arraysize(monitors));
    for (i = 0; i < SDL_arraysize(modes); ++i) {
        modes[i] = MODE_ID(i);
    }
    info->name = name;
    info->nameLen = (int)strlen(name);
    info->connection = monitors[monitor].connected ? RR_Connected : RR_Disconnected;
    info->crtc = monitors[monitor].connected ? CRTC_ID(monitor) : None;
    info->modes = modes;
    info->nmode = SDL_arraysize(modes);
    ++output_infos;
    return info;
}

static void MonitorFreeOutputInfo(XRROutputInfo *info)
{
    if (info) {
        --output_infos;
    }
    free(info);
}

static XRRCrtcInfo *MonitorGetCrtcInfo(Display *display, XRRScreenResources *resources, RRCrtc crtc)
{
    const int monitor = (int)(crtc - CRTC_ID(0));
    XRRCrtcInfo *info;

    if (crtc == None) {
        return NULL;
    }
    info = (XRRCrtcInfo *)calloc(1, sizeof(*info));
    REQUIRE(info != NULL && monitor >= 0 && monitor < SDL_arraysize(monitors));
    info->x = monitor * MONITOR_W;
    info->width = monitor_modes[monitors[monitor].mode].x;
    info->height = monitor_modes[monitors[monitor].mode].y;
    info->mode = MODE_ID(monitors[monitor].mode);
    info->rotation = RR_Rotate_0;
    return info;
}

static void MonitorFreeCrtcInfo(XRRCrtcInfo *info)
{
    free(info);
}

static Status MonitorSetCrtcConfig(Display *display, XRRScreenResources *resources, RRCrtc crtc, Time timestamp, int x, int y,
                                   RRMode mode, Rotation rotation, RROutput *outputs, int noutputs)
{
    /* SDL turns the monitor off for a moment, and then uses the new mode */
    if (mode != None) {
        monitors[crtc - CRTC_ID(0)].mode = (int)(mode - MODE_ID(0));
        if (unplug_after_mode_change) {
            unplug_after_mode_change = false;
            UnplugMonitor((int)(crtc - CRTC_ID(0)));
        }
    }
    return RRSetConfigSuccess;
}

static void MonitorSetScreenSize(Display *display, Window w, int width, int height, int mm_width, int mm_height)
{
}

static Atom *MonitorListOutputProperties(Display *display, RROutput output, int *count)
{
    *count = 0;
    return NULL;
}

static RROutput MonitorGetOutputPrimary(Display *display, Window w)
{
    return OUTPUT_ID(0);
}

static void MonitorSelectInput(Display *display, Window w, int mask)
{
}

static Status MonitorGetCrtcTransform(Display *display, RRCrtc crtc, XRRCrtcTransformAttributes **attributes)
{
    *attributes = NULL;
    return 0;
}

/* Returns the events about the monitors before those of the X server */
static Bool MonitorCheckIfEvent(Display *display, XEvent *event, Bool (*predicate)(Display *, XEvent *, XPointer), XPointer arg)
{
    int i;

    for (i = 0; display != peer && i < SDL_arraysize(monitors); ++i) {
        if (monitors[i].changed) {
            XRROutputChangeNotifyEvent change;
            XEvent any;

            SDL_zero(change);
            change.type = SDL_GetVideoDevice()->internal->xrandr_event_base + RRNotify;
            change.display = display;
            change.window = root;
            change.subtype = RRNotify_OutputChange;
            change.output = OUTPUT_ID(i);
            change.connection = monitors[i].connected ? RR_Connected : RR_Disconnected;
            SDL_zero(any);
            SDL_memcpy(&any, &change, sizeof(change));
            if (predicate(display, &any, arg)) {
                *event = any;
                monitors[i].changed = false;
                return True;
            }
        }
    }
    return real_XCheckIfEvent(display, event, predicate, arg);
}

/* Must run after StartPeer(), and starts the video subsystem */
static void StartWithTwoMonitors(void)
{
    int i;

    if (!SDL_X11_HAVE_XRANDR) {
        SKIP("libXrandr is missing");
    }
    real_XCheckIfEvent = X11_XCheckIfEvent;
    X11_XCheckIfEvent = MonitorCheckIfEvent;
    X11_XRRQueryVersion = MonitorQueryVersion;
    X11_XRRGetScreenResources = MonitorGetScreenResources;
    X11_XRRGetScreenResourcesCurrent = MonitorGetScreenResources;
    X11_XRRFreeScreenResources = MonitorFreeScreenResources;
    X11_XRRGetOutputInfo = MonitorGetOutputInfo;
    X11_XRRFreeOutputInfo = MonitorFreeOutputInfo;
    X11_XRRGetCrtcInfo = MonitorGetCrtcInfo;
    X11_XRRFreeCrtcInfo = MonitorFreeCrtcInfo;
    X11_XRRSetCrtcConfig = MonitorSetCrtcConfig;
    X11_XRRSetScreenSize = MonitorSetScreenSize;
    X11_XRRListOutputProperties = MonitorListOutputProperties;
    X11_XRRGetOutputPrimary = MonitorGetOutputPrimary;
    X11_XRRSelectInput = MonitorSelectInput;
    X11_XRRGetCrtcTransform = MonitorGetCrtcTransform;

    for (i = 0; i < SDL_arraysize(monitors); ++i) {
        monitors[i].connected = true;
    }
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    if (!SDL_GetVideoDevice()->internal->xrandr_event_base) {
        SKIP("the X server doesn't support XRandR");
    }
}

/* The display of a monitor, or 0 if SDL has none for it */
static SDL_DisplayID GetMonitorDisplay(int monitor)
{
    const SDL_VideoDevice *device = SDL_GetVideoDevice();
    int i;

    for (i = 0; i < device->num_displays; ++i) {
        if (device->displays[i]->internal->xrandr_output == OUTPUT_ID(monitor)) {
            return device->displays[i]->id;
        }
    }
    return 0;
}

static void PlugInMonitor(int monitor)
{
    monitors[monitor].connected = true;
    monitors[monitor].changed = true;
    SDL_PumpEvents();
    REQUIRE(GetMonitorDisplay(monitor) != 0);
}

/* SDL doesn't know it before it handles the next events. What it knows about the display becomes useless then. */
static void UnplugMonitor(int monitor)
{
    SDL_VideoDisplay *display = SDL_GetVideoDisplay(GetMonitorDisplay(monitor));

    REQUIRE(display != NULL);
    WatchMemory(display, sizeof(*display));
    WatchMemory(display->internal, sizeof(*display->internal));
    freed_blocks = 0;
    monitors[monitor].connected = false;
    monitors[monitor].mode = 0;
    monitors[monitor].changed = true;
}

/* A mode that isn't the one of the desktop */
static SDL_DisplayMode GetSmallMode(int monitor)
{
    SDL_DisplayMode mode;

    REQUIRE(SDL_GetClosestFullscreenDisplayMode(GetMonitorDisplay(monitor), monitor_modes[1].x, monitor_modes[1].y, 0.0f, false, &mode));
    return mode;
}

static Bool AnyEvent(Display *display, XEvent *event, XPointer arg)
{
    return True;
}

static bool wm_fullscreen;
static bool wm_maximized;
static bool wm_minimized;
static XRectangle wm_windowed;

static void SetNetWMState(void)
{
    Atom atoms[4];
    int count = 0;

    if (wm_fullscreen) {
        atoms[count++] = PeerAtom("_NET_WM_STATE_FULLSCREEN");
    }
    if (wm_maximized) {
        atoms[count++] = PeerAtom("_NET_WM_STATE_MAXIMIZED_VERT");
        atoms[count++] = PeerAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
    }
    if (wm_minimized) {
        atoms[count++] = PeerAtom("_NET_WM_STATE_HIDDEN");
    }
    X11_XChangeProperty(peer, xwindow, PeerAtom("_NET_WM_STATE"), XA_ATOM, 32, PropModeReplace, (const unsigned char *)atoms, count);
}

/* A window manager that only knows what is needed here. It does its work whenever SDL waits for the X server. */
static void RunWindowManager(void)
{
    XEvent event;

    while (real_XCheckIfEvent(peer, &event, AnyEvent, NULL)) {
        if (event.type != ClientMessage || event.xclient.window != xwindow) {
            continue;
        }
        if (event.xclient.message_type == PeerAtom("WM_CHANGE_STATE")) {
            wm_minimized = true;
            SetNetWMState();
        } else if (event.xclient.message_type == PeerAtom("_NET_ACTIVE_WINDOW")) {
            wm_minimized = false;
            SetNetWMState();
        } else if (event.xclient.message_type == PeerAtom("_NET_WM_STATE") &&
                   (Atom)event.xclient.data.l[1] == PeerAtom("_NET_WM_STATE_MAXIMIZED_VERT")) {
            wm_maximized = (event.xclient.data.l[0] == 1); /* the size doesn't matter here */
            SetNetWMState();
        } else if (event.xclient.message_type == PeerAtom("_NET_WM_STATE") &&
                   (Atom)event.xclient.data.l[1] == PeerAtom("_NET_WM_STATE_FULLSCREEN") &&
                   wm_fullscreen != (event.xclient.data.l[0] == 1)) {
            wm_fullscreen = !wm_fullscreen;
            if (wm_fullscreen) {
                XWindowAttributes attr;
                int monitor;

                REQUIRE(X11_XGetWindowAttributes(peer, xwindow, &attr));
                wm_windowed.x = (short)attr.x;
                wm_windowed.y = (short)attr.y;
                wm_windowed.width = (unsigned short)attr.width;
                wm_windowed.height = (unsigned short)attr.height;
                monitor = (attr.x >= MONITOR_W && monitors[1].connected) ? 1 : 0;
                X11_XMoveWindow(peer, xwindow, monitor * MONITOR_W, 0);
                X11_XResizeWindow(peer, xwindow, monitor_modes[monitors[monitor].mode].x, monitor_modes[monitors[monitor].mode].y);
            } else {
                X11_XMoveWindow(peer, xwindow, wm_windowed.x, wm_windowed.y);
                X11_XResizeWindow(peer, xwindow, wm_windowed.width, wm_windowed.height);
            }
            SetNetWMState();
        }
    }
    real_XSync(peer, False);
}

static SDL_DYNX11FN_XGrabServer real_XGrabServer;
static SDL_DYNX11FN_XUngrabServer real_XUngrabServer;
static bool server_grabbed; /* the X server ignores all other clients */

static int RecordingGrabServer(Display *display)
{
    server_grabbed = true;
    return real_XGrabServer(display);
}

static int RecordingUngrabServer(Display *display)
{
    server_grabbed = false;
    return real_XUngrabServer(display);
}

static int FullscreenManagerSync(Display *display, Bool discard)
{
    const int result = real_XSync(display, discard);

    if (display != peer && !server_grabbed) {
        real_XSync(peer, False);
        RunWindowManager();
    }
    return result;
}

/* Must run after StartPeer() and before SDL_Init() */
static void StartWindowManager(void)
{
    const Window manager = X11_XCreateWindow(peer, root, 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);

    X11_XChangeProperty(peer, root, PeerAtom("_NET_SUPPORTING_WM_CHECK"), XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&manager, 1);
    X11_XChangeProperty(peer, manager, PeerAtom("_NET_SUPPORTING_WM_CHECK"), XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&manager, 1);
    X11_XSelectInput(peer, root, SubstructureNotifyMask);
    X11_XSync(peer, False);
    real_XSync = X11_XSync;
    X11_XSync = FullscreenManagerSync;
    real_XGrabServer = X11_XGrabServer;
    X11_XGrabServer = RecordingGrabServer;
    real_XUngrabServer = X11_XUngrabServer;
    X11_XUngrabServer = RecordingUngrabServer;
}

static bool IsFullscreen(void)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

/* The app moves its window to the second monitor to make it fullscreen there. SDL handles all events in between, and
 * hears that the monitor was unplugged. */
static void CheckFullscreenOnUnpluggedMonitor(void)
{
    SDL_DisplayMode mode;
    int x, y, w, h;

    CreateWindow(300, 220, SDL_WINDOW_RESIZABLE);

    /* This works without the monitor */
    UnplugMonitor(1);
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(freed_blocks, 2);
    SDL_SyncWindow(window);
    CHECK(IsFullscreen());
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(0));
    if (!SDL_GetVideoDevice()->internal->net_wm) {
        /* Otherwise the window manager decides it */
        CHECK(SDL_GetWindowPosition(window, &x, &y));
        CHECK_INT(x, 0);
        CHECK_INT(y, 0);
    }
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, MONITOR_W);
    CHECK_INT(h, MONITOR_H);
    CHECK(SDL_SetWindowFullscreen(window, false));
    SDL_SyncWindow(window);
    CHECK(!IsFullscreen());

    /* This doesn't, because the mode belongs to the monitor. The other one isn't changed. */
    PlugInMonitor(1);
    mode = GetSmallMode(1);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    unplug_after_mode_change = true;
    SDL_ClearError();
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(*SDL_GetError() != 0);
    CHECK(!unplug_after_mode_change);
    CHECK_INT(freed_blocks, 2);
    SDL_SyncWindow(window);
    CHECK(!IsFullscreen());
    CHECK_INT(monitors[0].mode, 0);

    /* The window leaves fullscreen before SDL has noticed that it was fullscreen */
    PlugInMonitor(1);
    CHECK(SDL_SetWindowFullscreenMode(window, NULL));
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK(SDL_SetWindowFullscreen(window, true));
    UnplugMonitor(1);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(freed_blocks, 2);
    SDL_SyncWindow(window);
    CHECK(!IsFullscreen());
    CHECK(!wm_fullscreen);
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 300);
    CHECK_INT(h, 220);

    /* It all works on a monitor that is there */
    PlugInMonitor(1);
    mode = GetSmallMode(1);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(monitors[1].mode, 1);
    SDL_SyncWindow(window);
    CHECK(IsFullscreen());
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(1));
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(monitors[1].mode, 0);
}

static void fullscreen_on_unplugged_monitor(void)
{
    StartPeer();
    StartWindowManager();
    StartWithTwoMonitors();
    REQUIRE(SDL_GetVideoDevice()->internal->net_wm);

    CheckFullscreenOnUnpluggedMonitor();

    QuitPeer();
}

static void fullscreen_on_unplugged_monitor_without_wm(void)
{
    StartPeer();
    StartWithTwoMonitors();
    REQUIRE(!SDL_GetVideoDevice()->internal->net_wm);

    CheckFullscreenOnUnpluggedMonitor();

    QuitPeer();
}

/* The same when the window is restored and minimized again */
static void minimize_on_unplugged_monitor(void)
{
    StartPeer();
    StartWindowManager();
    StartWithTwoMonitors();
    CreateWindow(300, 220, SDL_WINDOW_RESIZABLE);

    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK(SDL_MinimizeWindow(window));
    SDL_SyncWindow(window);
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(1));

    CHECK(SDL_RestoreWindow(window));
    UnplugMonitor(1);
    CHECK(SDL_MinimizeWindow(window));
    CHECK_INT(freed_blocks, 2);
    SDL_SyncWindow(window);
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);

    QuitPeer();
}

static bool IsMaximized(void)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0;
}

/* The app minimizes the window before the window manager has done what it asked for before */
static void minimize_with_pending_changes(void)
{
    int w, h;

    StartPeer();
    StartWindowManager();
    StartWithTwoMonitors();
    CreateWindow(300, 220, SDL_WINDOW_RESIZABLE);

    /* The window can leave fullscreen while it's minimized */
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK(SDL_MinimizeWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    CHECK(wm_fullscreen && wm_minimized);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(!wm_fullscreen && !wm_minimized);
    CHECK(!IsFullscreen());
    CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED));
    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, 300);
    CHECK_INT(h, 220);

    /* A maximized window is still maximized after it was minimized */
    CHECK(SDL_MaximizeWindow(window));
    CHECK(SDL_MinimizeWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(wm_maximized && !wm_minimized);
    CHECK(IsMaximized());

    /* Also if it's minimized again at once */
    CHECK(SDL_MinimizeWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_MinimizeWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(wm_maximized && !wm_minimized);
    CHECK(IsMaximized());

    /* It isn't if the app has just restored it */
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_MinimizeWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(SDL_RestoreWindow(window));
    CHECK(SDL_SyncWindow(window));
    CHECK(!wm_maximized && !wm_minimized);
    CHECK(!IsMaximized());

    QuitPeer();
}

/* The app makes a window fullscreen on a monitor that already has a fullscreen window, which is minimized then */
static void fullscreen_instead_of_other_window(void)
{
    SDL_Window *other;

    SDL_SetHint(SDL_HINT_VIDEO_SYNC_WINDOW_OPERATIONS, "1");
    StartPeer();
    StartWithTwoMonitors();
    CreateWindow(300, 220, 0);
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(1));
    other = window;

    CreateWindow(300, 220, 0);
    CHECK(SDL_SetWindowPosition(window, MONITOR_W + 20, 30));
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(1));
    UnplugMonitor(1);
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(freed_blocks, 2);
    CHECK(IsFullscreen());
    CHECK_INT(SDL_GetDisplayForWindow(window), GetMonitorDisplay(0));

    SDL_DestroyWindow(other);
    QuitPeer();
}

/* The mode of a monitor can't change after it was unplugged, but SDL tries it if it hasn't heard of that yet */
static void mode_of_unplugged_monitor(void)
{
    SDL_DisplayMode mode;

    StartPeer();
    StartWithTwoMonitors();
    CreateWindow(300, 220, 0);
    CHECK_INT(output_infos, 0);

    mode = GetSmallMode(1);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    monitors[1].connected = false;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK_INT(output_infos, 0);
    CHECK_INT(monitors[1].mode, 0);

    monitors[1].connected = true;
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(output_infos, 0);
    CHECK_INT(monitors[1].mode, 1);

    QuitPeer();
}

static int video_errors;

static void SDLCALL CountVideoErrors(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    if (category == SDL_LOG_CATEGORY_VIDEO && priority == SDL_LOG_PRIORITY_ERROR) {
        ++video_errors;
    }
}

/* Lets SDL handle events after the time for a window to become fullscreen on a monitor with a new mode is over */
static void PumpEventsAfterModeSwitch(int monitor)
{
    SDL_DisplayData *data = SDL_GetVideoDisplay(GetMonitorDisplay(monitor))->internal;

    if (data->mode_switch_deadline_ns) {
        data->mode_switch_deadline_ns = 1;
    }
    video_errors = 0;
    SDL_PumpEvents();
    CHECK(data->mode_switch_deadline_ns == 0);
}

/* A monitor gets its old mode back if no window becomes fullscreen there, but a monitor without a new mode needs nothing */
static void mode_switch_timeout(void)
{
    SDL_DisplayMode mode;

    StartPeer();
    StartWindowManager();
    StartWithTwoMonitors();
    SDL_SetLogOutputFunction(CountVideoErrors, NULL);
    CreateWindow(300, 220, SDL_WINDOW_RESIZABLE);

    mode = GetSmallMode(1);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowFullscreen(window, true));
    SDL_SyncWindow(window);
    CHECK(IsFullscreen());
    PumpEventsAfterModeSwitch(1);
    CHECK_INT(monitors[1].mode, 1);
    CHECK_INT(video_errors, 0);

    /* The window uses the other monitor now */
    mode = GetSmallMode(0);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK_INT(monitors[0].mode, 1);
    CHECK_INT(monitors[1].mode, 0);
    PumpEventsAfterModeSwitch(1);
    CHECK_INT(monitors[1].mode, 0);
    CHECK_INT(video_errors, 0);

    SDL_DestroyWindow(window);
    CHECK_INT(monitors[0].mode, 0);
    PumpEventsAfterModeSwitch(0);
    CHECK_INT(monitors[0].mode, 0);
    CHECK_INT(video_errors, 0);

    mode = GetSmallMode(1);
    CHECK(SDL_SetDisplayModeForDisplay(SDL_GetVideoDisplay(GetMonitorDisplay(1)), &mode));
    CHECK_INT(monitors[1].mode, 1);
    PumpEventsAfterModeSwitch(1);
    CHECK_INT(monitors[1].mode, 0);
    CHECK_INT(video_errors, 1);

    QuitPeer();
}

#else

static void fullscreen_on_unplugged_monitor(void)
{
    SKIP("SDL was built without XRandR");
}

static void fullscreen_on_unplugged_monitor_without_wm(void)
{
    SKIP("SDL was built without XRandR");
}

static void minimize_with_pending_changes(void)
{
    SKIP("SDL was built without XRandR");
}

static void fullscreen_instead_of_other_window(void)
{
    SKIP("SDL was built without XRandR");
}

static void minimize_on_unplugged_monitor(void)
{
    SKIP("SDL was built without XRandR");
}

static void mode_of_unplugged_monitor(void)
{
    SKIP("SDL was built without XRandR");
}

static void mode_switch_timeout(void)
{
    SKIP("SDL was built without XRandR");
}

#endif /* SDL_VIDEO_DRIVER_X11_XRANDR */

static const RegressionCase cases[] = {
    { "framebuffer_rects", framebuffer_rects },
    { "framebuffer_rects_shm", framebuffer_rects_shm },
    { "framebuffer_memory_functions", framebuffer_memory_functions },
    { "workarea_format", workarea_format },
    { "workarea_non_intersecting_preserves_display_bounds", workarea_non_intersecting_preserves_display_bounds },
    { "window_icon", window_icon },
    { "net_wm_state_format", net_wm_state_format },
    { "destroy_confined_window", destroy_confined_window },
    { "mouse_rect_without_xfixes", mouse_rect_without_xfixes },
    { "set_bordered_while_minimized", set_bordered_while_minimized },
    { "maximum_size_in_one_direction", maximum_size_in_one_direction },
    { "aspect_ratio_without_maximum", aspect_ratio_without_maximum },
    { "parent_of_former_modal_window", parent_of_former_modal_window },
    { "parent_of_recreated_window", parent_of_recreated_window },
    { "window_without_visual", window_without_visual },
    { "colormap_is_freed", colormap_is_freed },
    { "colormap_for_glx_is_freed", colormap_for_glx_is_freed },
    { "settings_manager_starts_late", settings_manager_starts_late },
    { "sync_window_with_child_windows", sync_window_with_child_windows },
    { "sync_destroyed_window", sync_destroyed_window },
    { "icc_profile_without_memory", icc_profile_without_memory },
    { "displays_without_memory", displays_without_memory },
    { "fullscreen_on_unplugged_monitor", fullscreen_on_unplugged_monitor },
    { "fullscreen_on_unplugged_monitor_without_wm", fullscreen_on_unplugged_monitor_without_wm },
    { "minimize_on_unplugged_monitor", minimize_on_unplugged_monitor },
    { "minimize_with_pending_changes", minimize_with_pending_changes },
    { "fullscreen_instead_of_other_window", fullscreen_instead_of_other_window },
    { "mode_of_unplugged_monitor", mode_of_unplugged_monitor },
    { "mode_switch_timeout", mode_switch_timeout },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
