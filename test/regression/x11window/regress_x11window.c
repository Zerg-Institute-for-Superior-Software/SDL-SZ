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

#include "regression.h"

static Display *peer;
static Window root;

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

#ifndef NO_SHARED_MEMORY
/* The memory functions of an application, which know how much memory SDL hasn't freed yet */
static SDL_AtomicInt sdl_allocations;
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static void *SDLCALL CountingMalloc(size_t size)
{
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
#endif

/* What SDL allocates with the memory functions of the application must be freed with them too, not by Xlib */
static void framebuffer_memory_functions(void)
{
#ifdef NO_SHARED_MEMORY
    SKIP("SDL was built without shared memory");
#else
    int before, i;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);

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

static const RegressionCase cases[] = {
    { "framebuffer_rects", framebuffer_rects },
    { "framebuffer_rects_shm", framebuffer_rects_shm },
    { "framebuffer_memory_functions", framebuffer_memory_functions },
    { "workarea_format", workarea_format },
    { "net_wm_state_format", net_wm_state_format },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
