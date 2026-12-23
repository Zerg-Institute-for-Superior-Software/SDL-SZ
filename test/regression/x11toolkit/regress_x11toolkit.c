/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The X11 message box and the toolkit that draws it.
 *
 * A message box runs its own event loop. The tests replace the Xlib calls that wait for events, so whenever the
 * box would go to sleep, the next step of a scripted user runs instead. Everything else goes to a real X server.
 */
#include "SDL_internal.h"

#include "video/x11/SDL_x11dyn.h"

#ifndef NO_SHARED_MEMORY
#include <errno.h>

/* The toolkit calls these instead of the real ones, so that they can fail and leaks can be seen */
static bool shmget_fails;
static bool shmat_fails;
static int shm_failures;
static int shm_segments;
static int shm_attachments;

static int TestShmget(key_t key, size_t size, int flags)
{
    int id;

    if (shmget_fails) {
        ++shm_failures;
        errno = ENOSPC;
        return -1;
    }
    id = shmget(key, size, flags);
    if (id >= 0) {
        ++shm_segments;
    }
    return id;
}

static void *TestShmat(int id, const void *addr, int flags)
{
    void *mem;

    if (shmat_fails) {
        ++shm_failures;
        errno = EMFILE;
        return (void *)-1;
    }
    mem = shmat(id, addr, flags);
    if (mem != (void *)-1) {
        ++shm_attachments;
    }
    return mem;
}

static int TestShmdt(const void *addr)
{
    --shm_attachments;
    return shmdt(addr);
}

static int TestShmctl(int id, int command, struct shmid_ds *buf)
{
    if (command == IPC_RMID) {
        --shm_segments;
    }
    return shmctl(id, command, buf);
}

#define shmget TestShmget
#define shmat  TestShmat
#define shmdt  TestShmdt
#define shmctl TestShmctl
#endif /* NO_SHARED_MEMORY */

#ifdef HAVE_LIBTHAI_H
static const char *missing_encoding;

/* SDL_iconv_string() without the converter for one encoding. glibc keeps most of them in modules of their own. */
static char *TestIconvString(const char *tocode, const char *fromcode, const char *inbuf, size_t inbytesleft)
{
    if (missing_encoding && (SDL_strcmp(tocode, missing_encoding) == 0 || SDL_strcmp(fromcode, missing_encoding) == 0)) {
        SDL_SetError("iconv_open() failed");
        return NULL;
    }
    return SDL_iconv_string(tocode, fromcode, inbuf, inbytesleft);
}

#undef SDL_iconv_string
#define SDL_iconv_string TestIconvString
#endif /* HAVE_LIBTHAI_H */

#include "video/x11/SDL_x11toolkit.c"

#include "../../testautomation_memory.h"
#include "regression.h"

/* "file" in Thai: three characters and a mark above the last one, 3 bytes each */
#define THAI_WORD "\xE0\xB9\x84\xE0\xB8\x9F\xE0\xB8\xA5\xE0\xB9\x8C"

/* 40 times U+1F3AE, 4 bytes each */
#define EMOJI_5  "\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE"
#define EMOJI_40 EMOJI_5 EMOJI_5 EMOJI_5 EMOJI_5 EMOJI_5 EMOJI_5 EMOJI_5 EMOJI_5

typedef void (*UserStep)(SDL_ToolkitWindowX11 *window);

/* What the user does with the box, one step whenever it has handled all events. NULL ends the list. */
static const UserStep *user_steps;
static bool user_closed_box;
static SDL_ToolkitWindowX11 *box;

static SDL_DYNX11FN_XPeekEvent real_XPeekEvent;
static SDL_DYNX11FN_XIfEvent real_XIfEvent;

static void SendToBox(XEvent *event)
{
    event->xany.display = box->display;
    event->xany.window = box->window;
    X11_XSendEvent(box->display, box->window, False, NoEventMask, event);
}

static void PressKey(KeySym sym)
{
    XEvent event;

    SDL_zero(event);
    event.xkey.root = RootWindow(box->display, box->screen);
    event.xkey.same_screen = True;
    event.xkey.keycode = X11_XKeysymToKeycode(box->display, sym);
    REQUIRE(event.xkey.keycode != 0);
    event.type = KeyPress;
    SendToBox(&event);
    event.type = KeyRelease;
    SendToBox(&event);
}

/* What a window manager does when the user clicks the close button in the title bar */
static void CloseBox(void)
{
    XEvent event;

    SDL_zero(event);
    event.type = ClientMessage;
    event.xclient.message_type = X11_XInternAtom(box->display, "WM_PROTOCOLS", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = (long)X11_XInternAtom(box->display, "WM_DELETE_WINDOW", False);
    SendToBox(&event);
}

static void LetUserAct(void)
{
    if (user_steps && *user_steps) {
        const UserStep step = *user_steps++;
        step(box);
    } else {
        REQUIRE(!user_closed_box);
        user_closed_box = true;
        CloseBox();
    }
    X11_XSync(box->display, False);
}

/* A window manager needs some time until the box is on the screen and has the size that it asked for. All events that
   were sent before that are in the queue when this returns true. */
static bool IsBoxReady(void)
{
    static int patience = 5000;
    XWindowAttributes attributes;

    if (X11_XGetWindowAttributes(box->display, box->window, &attributes) && attributes.map_state == IsViewable &&
        attributes.width == box->window_width && attributes.height == box->window_height) {
        return true;
    }
    if (patience > 0) {
        --patience;
        SDL_Delay(1);
        return false;
    }
    return true; /* it doesn't get ready, so let the test fail */
}

static int UserPeekEvent(Display *display, XEvent *event)
{
    if (box) {
        for (;;) {
            const bool ready = IsBoxReady();
            if (X11_XPending(display)) {
                break;
            }
            if (ready) {
                LetUserAct();
            }
        }
    }
    return real_XPeekEvent(display, event);
}

static int UserIfEvent(Display *display, XEvent *event, Bool (*predicate)(Display *, XEvent *, XPointer), XPointer arg)
{
    if (predicate != X11Toolkit_EventTest) {
        return real_XIfEvent(display, event, predicate, arg); /* the video driver waits for one of its windows */
    }

    box = (SDL_ToolkitWindowX11 *)arg;
    for (;;) {
        const bool ready = IsBoxReady();
        if (X11_XCheckIfEvent(display, event, predicate, arg)) {
            return 0;
        }
        if (ready) {
            LetUserAct();
        }
    }
}

static void UseX11MessageBox(void)
{
    /* The box is only used if zenity can't be found */
    SDL_setenv_unsafe("PATH", "/nonexistent", 1);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);
}

/* Must run first in every test that shows a box. Later calls can replace more of the X11_* functions. */
static void NeedXServer(void)
{
    /* Stays open, as some servers reset themselves when the last client leaves, and refuse new ones meanwhile */
    static Display *display;

    UseX11MessageBox();

    if (!SDL_X11_LoadSymbols()) {
        SKIP("the X11 libraries are missing");
    }
    display = X11_XOpenDisplay(NULL);
    if (!display) {
        SKIP("there is no X server");
    }

    real_XPeekEvent = X11_XPeekEvent;
    X11_XPeekEvent = UserPeekEvent;
    real_XIfEvent = X11_XIfEvent;
    X11_XIfEvent = UserIfEvent;
}

static bool ShowBox(const SDL_MessageBoxData *data, int *button_id, const UserStep *steps)
{
    bool result;

    user_steps = steps;
    user_closed_box = false;
    result = SDL_ShowMessageBox(data, button_id);
    CHECK(!steps || !*user_steps);
    box = NULL;
    return result;
}

static void *SDLCALL DirtyMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        memset(mem, 0xA5, size);
    }
    return mem;
}

/* The number of blocks that SDL has in use, after UseCountingAllocator() */
static SDL_AtomicInt live_blocks;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        SDL_AddAtomicInt(&live_blocks, 1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = calloc(nmemb, size);
    if (mem) {
        SDL_AddAtomicInt(&live_blocks, 1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *new_mem = realloc(mem, size);
    if (new_mem && !mem) {
        SDL_AddAtomicInt(&live_blocks, 1);
    }
    return new_mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&live_blocks, -1);
        free(mem);
    }
}

/* Must run before anything else that allocates memory */
static void UseCountingAllocator(void)
{
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
}

/* A step that notes where the box asked to be placed */
static SDL_Rect box_rect;

static void RememberPosition(SDL_ToolkitWindowX11 *window)
{
    box_rect.x = window->window_x;
    box_rect.y = window->window_y;
    box_rect.w = window->window_width;
    box_rect.h = window->window_height;
}

static void Repaint(SDL_ToolkitWindowX11 *window)
{
    XEvent event;

    SDL_zero(event);
    event.type = Expose;
    event.xexpose.width = window->window_width;
    event.xexpose.height = window->window_height;
    SendToBox(&event);
}

static void SetScale(const char *scale)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_X11_SCALING_FACTOR, scale, SDL_HINT_OVERRIDE);
}

/* A step that checks that something has been drawn in the four quarters of the box */
static void CheckContent(SDL_ToolkitWindowX11 *window)
{
    XWindowAttributes attributes;
    XImage *image;
    Window root;
    unsigned long background;
    int found[4] = { 0, 0, 0, 0 };
    int x, y;

    /* The content can only be read if all of the window is on the screen */
    X11_XGetWindowAttributes(window->display, window->window, &attributes);
    X11_XTranslateCoordinates(window->display, window->window, RootWindow(window->display, window->screen), 0, 0, &x, &y, &root);
    CHECK_INT(attributes.width, window->window_width);
    CHECK_INT(attributes.height, window->window_height);
    if (attributes.map_state != IsViewable || x < 0 || y < 0 ||
        x + attributes.width > DisplayWidth(window->display, window->screen) ||
        y + attributes.height > DisplayHeight(window->display, window->screen)) {
        return;
    }

    image = X11_XGetImage(window->display, window->window, 0, 0, attributes.width, attributes.height, AllPlanes, ZPixmap);
    REQUIRE(image != NULL);
    background = XGetPixel(image, 0, 0);
    for (y = 0; y < attributes.height; ++y) {
        for (x = 0; x < attributes.width; ++x) {
            if (XGetPixel(image, x, y) != background) {
                ++found[(y >= attributes.height / 2) * 2 + (x >= attributes.width / 2)];
            }
        }
    }
    XDestroyImage(image);
    for (x = 0; x < SDL_arraysize(found); ++x) {
        CHECK(found[x] > 0);
    }
}

static void PressTab(SDL_ToolkitWindowX11 *window)
{
    PressKey(XK_Tab);
}

static void PressReturn(SDL_ToolkitWindowX11 *window)
{
    PressKey(XK_Return);
}

static void tab_without_default_button(void)
{
    static const UserStep steps[] = { PressTab, PressReturn, NULL };
    static const UserStep only_tab[] = { PressTab, NULL };
    SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes" },
        { 0, 2, "No" }
    };
    SDL_MessageBoxData data;
    int button_id = 0;

    REQUIRE(SDL_SetMemoryFunctions(DirtyMalloc, calloc, realloc, free));
    NeedXServer();

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    data.numbuttons = SDL_arraysize(buttons);
    data.buttons = buttons;

    CHECK(ShowBox(&data, &button_id, steps));
    CHECK_INT(button_id, 2);

    buttons[0].flags = 0;
    CHECK(ShowBox(&data, &button_id, only_tab));
    CHECK(user_closed_box);
}

#ifdef HAVE_FRIBIDI_H

/* An allocator that notices writes behind the blocks from SDL_calloc() */
#define GUARD_SIZE 1024

static struct
{
    unsigned char *mem;
    size_t size;
} guarded[64];

static int damaged_blocks;

/* Looks behind one block, or behind all that are in use if mem is NULL. Returns the damage found so far. */
static int CheckGuards(const void *mem)
{
    int i, j;

    for (i = 0; i < SDL_arraysize(guarded); ++i) {
        if (guarded[i].mem && (!mem || guarded[i].mem == mem)) {
            for (j = 0; j < GUARD_SIZE && guarded[i].mem[guarded[i].size + j] == 0xC5; ++j) {
            }
            if (j < GUARD_SIZE) {
                ++damaged_blocks;
            }
            if (mem) {
                guarded[i].mem = NULL;
            }
        }
    }
    return damaged_blocks;
}

static void *SDLCALL GuardedCalloc(size_t nmemb, size_t size)
{
    int i;
    unsigned char *mem = (unsigned char *)calloc(1, nmemb * size + GUARD_SIZE);

    if (mem) {
        memset(mem + nmemb * size, 0xC5, GUARD_SIZE);
        for (i = 0; i < SDL_arraysize(guarded); ++i) {
            if (!guarded[i].mem) {
                guarded[i].mem = mem;
                guarded[i].size = nmemb * size;
                break;
            }
        }
    }
    return mem;
}

static void SDLCALL GuardedFree(void *mem)
{
    if (mem) {
        CheckGuards(mem);
        free(mem);
    }
}

/* Left to right text keeps its order, and every other part of SDL replaces invalid UTF-8 with U+FFFD. */
static void CheckLeftToRightText(SDL_FriBidi *fribidi, const char *text, size_t length)
{
    char expected[1024];
    char *copy = SDL_strdup(text);
    char *end = expected;
    char *result;
    const char *src = text;
    size_t remaining = length;
    Uint32 cp;

    while ((cp = SDL_StepUTF8(&src, &remaining)) != 0) {
        end = SDL_UCS4ToUTF8(cp, end);
    }
    *end = '\0';

    result = SDL_FriBidi_Process(fribidi, copy, (ssize_t)length, true, NULL);
    REQUIRE(result != NULL);
    CHECK_INT(strlen(result), strlen(expected));
    CHECK(strcmp(result, expected) == 0);
    SDL_free(result);
    SDL_free(copy);
}

static void fribidi_invalid_utf8(void)
{
    static const char emoji[] = EMOJI_40;
    static const char cut_line[] = "name \xF0\x9F\nnext line";
    char hebrew[] = "\xD7\x90\xD7\x91\xD7\x92";
    SDL_FriBidi *fribidi;
    char *result;

    REQUIRE(SDL_SetMemoryFunctions(malloc, GuardedCalloc, realloc, GuardedFree));

    fribidi = SDL_FriBidi_Create();
    if (!fribidi) {
        SKIP("libfribidi is missing");
    }

    /* Valid text */
    CheckLeftToRightText(fribidi, emoji, strlen(emoji));
    CheckLeftToRightText(fribidi, "", 0);
    result = SDL_FriBidi_Process(fribidi, hebrew, -1, true, NULL);
    CHECK(result && strcmp(result, "\xD7\x92\xD7\x91\xD7\x90") == 0);
    SDL_free(result);
    CHECK_INT(CheckGuards(NULL), 0);

    /* The end of a longer text, cut in the middle of its first character */
    CheckLeftToRightText(fribidi, emoji + 1, strlen(emoji + 1));
    CheckLeftToRightText(fribidi, emoji + 2, strlen(emoji + 2));
    CheckLeftToRightText(fribidi, emoji + 3, strlen(emoji + 3));

    /* A line that ends in the middle of a character */
    CheckLeftToRightText(fribidi, cut_line, 7);
    CHECK_INT(CheckGuards(NULL), 0);

    SDL_FriBidi_Destroy(fribidi);
}

static void fribidi_frees_buffers(void)
{
    char text[] = "Hello";
    SDL_FriBidi *fribidi;
    char *result;
    int before;

    UseCountingAllocator();

    fribidi = SDL_FriBidi_Create();
    if (!fribidi) {
        SKIP("libfribidi is missing");
    }

    before = SDL_GetAtomicInt(&live_blocks);
    result = SDL_FriBidi_Process(fribidi, text, -1, true, NULL);
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), before + 1);
    SDL_free(result);
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), before);

    SDL_FriBidi_Destroy(fribidi);
}

#else

static void fribidi_invalid_utf8(void)
{
    SKIP("SDL was built without FriBidi");
}

static void fribidi_frees_buffers(void)
{
    SKIP("SDL was built without FriBidi");
}

#endif /* HAVE_FRIBIDI_H */

static void no_xrandr_library(void)
{
#ifdef SDL_VIDEO_DRIVER_X11_XRANDR
    static const UserStep steps[] = { RememberPosition, NULL };
    SDL_MessageBoxData data;
    Display *display;

    NeedXServer();

    /* This is how SDL_X11_LoadSymbols() leaves them */
    SDL_X11_HAVE_XRANDR = 0;
    X11_XRRQueryExtension = NULL;
    X11_XRRGetScreenResourcesCurrent = NULL;
    X11_XRRGetOutputPrimary = NULL;
    X11_XRRGetOutputInfo = NULL;
    X11_XRRGetCrtcInfo = NULL;

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    CHECK(ShowBox(&data, NULL, steps));

    /* Centered on the whole screen */
    display = X11_XOpenDisplay(NULL);
    REQUIRE(display != NULL);
    CHECK_INT(box_rect.x, (DisplayWidth(display, DefaultScreen(display)) - box_rect.w) / 2);
    CHECK_INT(box_rect.y, (DisplayHeight(display, DefaultScreen(display)) - box_rect.h) / 3);
    X11_XCloseDisplay(display);
#else
    SKIP("SDL was built without XRandR");
#endif
}

static void other_video_driver(void)
{
    static const UserStep steps[] = { RememberPosition, NULL };
    SDL_MessageBoxData data;
    SDL_Rect expected;

    NeedXServer();

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    CHECK(ShowBox(&data, NULL, steps));
    expected = box_rect;

    /* The dummy driver has no message boxes, so SDL uses the next driver in the list for them */
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy,x11", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    if (strcmp(SDL_GetCurrentVideoDriver(), "dummy") != 0) {
        SKIP("SDL was built without the dummy video driver");
    }

    SDL_zero(box_rect);
    CHECK(ShowBox(&data, NULL, steps));
    CHECK_INT(box_rect.x, expected.x);
    CHECK_INT(box_rect.y, expected.y);
    CHECK_INT(box_rect.w, expected.w);
    CHECK_INT(box_rect.h, expected.h);

    SDL_Quit();
}

#ifndef NO_SHARED_MEMORY

static SDL_DYNX11FN_XShmAttach real_XShmAttach;

/* The server can't attach the segment, for example because the application runs in its own IPC namespace */
static Status FailingShmAttach(Display *display, XShmSegmentInfo *info)
{
    XShmSegmentInfo bad_info = *info;

    ++shm_failures;
    bad_info.shmid = -1;
    return real_XShmAttach(display, &bad_info);
}

static void ShowScaledBoxWithoutSharedMemory(void)
{
    static const UserStep steps[] = { Repaint, CheckContent, NULL };
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    SetScale("1.5");
    SDL_zero(data);
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;

    shm_failures = 0;
    CHECK(ShowBox(&data, NULL, steps));
    if (!shm_failures) {
        SKIP("the X server doesn't support shared memory");
    }
    CHECK_INT(shm_failures, 1);
    CHECK_INT(shm_attachments, 0);
    CHECK_INT(shm_segments, 0);
}

static void shared_memory_failure(void)
{
    NeedXServer();

    real_XShmAttach = X11_XShmAttach;
    X11_XShmAttach = FailingShmAttach;
    ShowScaledBoxWithoutSharedMemory();
    X11_XShmAttach = real_XShmAttach;

    shmat_fails = true;
    ShowScaledBoxWithoutSharedMemory();
    shmat_fails = false;

    shmget_fails = true;
    ShowScaledBoxWithoutSharedMemory();
    shmget_fails = false;
}

#else

static void shared_memory_failure(void)
{
    SKIP("SDL was built without shared memory");
}

#endif /* NO_SHARED_MEMORY */

/* What the XSETTINGS client calls when the user changes the scale of the desktop */
static void ChangeScale(SDL_ToolkitWindowX11 *window, const char *scale)
{
    SetScale(scale);
    X11Toolkit_SettingsNotify(SDL_XSETTINGS_XFT_DPI, XSETTINGS_ACTION_CHANGED, NULL, window);
}

static void ChangeScaleTo100(SDL_ToolkitWindowX11 *window)
{
    ChangeScale(window, "1");
}

static void ChangeScaleTo150(SDL_ToolkitWindowX11 *window)
{
    ChangeScale(window, "1.5");
}

static void ChangeScaleTo175(SDL_ToolkitWindowX11 *window)
{
    ChangeScale(window, "1.75");
}

static void ChangeScaleTo200(SDL_ToolkitWindowX11 *window)
{
    ChangeScale(window, "2");
}

static void ShowBoxAndChangeScale(const char *scale, const UserStep *steps)
{
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    NeedXServer();
    SetScale(scale);

    SDL_zero(data);
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;
    CHECK(ShowBox(&data, NULL, steps));

#ifndef NO_SHARED_MEMORY
    CHECK_INT(shm_attachments, 0);
    CHECK_INT(shm_segments, 0);
#endif
}

/* The box is drawn to the window or its back buffer at a whole scale, and to a pixmap otherwise */
static void scale_becomes_fractional(void)
{
    static const UserStep steps[] = {
        Repaint, CheckContent,
        ChangeScaleTo200, Repaint, CheckContent,
        ChangeScaleTo150, Repaint, CheckContent,
        ChangeScaleTo175, Repaint, CheckContent,
        NULL
    };
    ShowBoxAndChangeScale("1", steps);
}

static void scale_becomes_whole(void)
{
    static const UserStep steps[] = {
        Repaint, CheckContent,
        ChangeScaleTo175, Repaint, CheckContent,
        ChangeScaleTo200, Repaint, CheckContent,
        ChangeScaleTo150, Repaint, CheckContent,
        ChangeScaleTo100, Repaint, CheckContent,
        NULL
    };
    ShowBoxAndChangeScale("1.5", steps);
}

static SDL_DYNX11FN_XLoadQueryFont real_XLoadQueryFont;
static bool no_new_fonts;

/* A server that only has the fonts in some sizes. "fixed" is the font that all servers have. */
static XFontStruct *FailingLoadQueryFont(Display *display, _Xconst char *name)
{
    return no_new_fonts ? NULL : real_XLoadQueryFont(display, "fixed");
}

static void ChangeScaleWithoutFonts(SDL_ToolkitWindowX11 *window)
{
    CHECK_INT(window->controls_sz, 3); /* The icon, the text and the button */
    no_new_fonts = true;
    ChangeScaleTo200(window);
    no_new_fonts = false;
}

/* The icon is a character in a circle. It stays there if its font doesn't exist in the new size. */
static void scale_without_icon_font(void)
{
    static const UserStep steps[] = { Repaint, CheckContent, ChangeScaleWithoutFonts, Repaint, CheckContent, ChangeScaleTo100, Repaint, CheckContent, NULL };
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    NeedXServer();
    real_XLoadQueryFont = X11_XLoadQueryFont;
    X11_XLoadQueryFont = FailingLoadQueryFont;
    SetScale("1");

    SDL_zero(data);
    data.flags = SDL_MESSAGEBOX_WARNING;
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;
    CHECK(ShowBox(&data, NULL, steps));
}

static SDL_DYNX11FN_XResizeWindow real_XResizeWindow;

/* A window manager resizes the window for the client, but only to a size that is allowed by the hints of the window. */
static int ManagerResizeWindow(Display *display, Window window, unsigned int w, unsigned int h)
{
    XSizeHints *hints = X11_XAllocSizeHints();
    long supplied = 0;

    REQUIRE(hints != NULL);
    if (X11_XGetWMNormalHints(display, window, hints, &supplied)) {
        if (hints->flags & PMinSize) {
            w = SDL_max(w, (unsigned int)hints->min_width);
            h = SDL_max(h, (unsigned int)hints->min_height);
        }
        if (hints->flags & PMaxSize) {
            w = SDL_min(w, (unsigned int)hints->max_width);
            h = SDL_min(h, (unsigned int)hints->max_height);
        }
    }
    X11_XFree(hints);
    return real_XResizeWindow(display, window, w, h);
}

static void scale_with_window_manager(void)
{
    static const UserStep steps[] = {
        CheckContent,
        ChangeScaleTo200, Repaint, CheckContent,
        ChangeScaleTo175, Repaint, CheckContent,
        ChangeScaleTo100, Repaint, CheckContent,
        NULL
    };
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    NeedXServer();
    real_XResizeWindow = X11_XResizeWindow;
    X11_XResizeWindow = ManagerResizeWindow;
    SetScale("1");

    SDL_zero(data);
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;
    CHECK(ShowBox(&data, NULL, steps));
}

#ifdef X_HAVE_UTF8_STRING

static SDL_DYNX11FN_XCreateFontSet real_XCreateFontSet;
static const char *failing_fonts;
static int failed_font_sets;

/* XCreateFontSet() fails like this for every font if the locale isn't in Xlib's locale database */
static XFontSet FailingCreateFontSet(Display *display, _Xconst char *names, char ***missing, int *num_missing, char **def_string)
{
    if (strstr(names, failing_fonts)) {
        REQUIRE(++failed_font_sets < 1000);
        *missing = NULL;
        *num_missing = 0;
        return NULL;
    }
    return real_XCreateFontSet(display, names, missing, num_missing, def_string);
}

static void CheckScale150(SDL_ToolkitWindowX11 *window)
{
    CHECK_INT(window->iscale, 2);
    CHECK_INT(window->scale * 100, 150);
    CHECK(window->font_set != NULL);
}

static void CheckLatin1Font(SDL_ToolkitWindowX11 *window)
{
    CHECK(window->font_set == NULL);
    CHECK(window->font_struct != NULL);
    /* The padding and the borders are multiples of this */
    CHECK(window->iscale > 0);
}

static void no_font_set(void)
{
    static const UserStep other_font[] = { CheckScale150, Repaint, CheckContent, NULL };
    static const UserStep latin1_font[] = { CheckLatin1Font, Repaint, CheckContent, NULL };
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    NeedXServer();
    if (!SDL_X11_HAVE_UTF8) {
        SKIP("Xlib doesn't have the UTF-8 functions");
    }
    real_XCreateFontSet = X11_XCreateFontSet;
    X11_XCreateFontSet = FailingCreateFontSet;

    SDL_zero(data);
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;

    /* The first two fonts don't exist in any size, so the third one is used at the right scale.
       XCreateFontSet() itself leaks a string if it fails, so don't leave the second one to the server. */
    SetScale("1.5");
    failing_fonts = "-medium-r-";
    CHECK(ShowBox(&data, NULL, other_font));
    CHECK(failed_font_sets > 0);

    /* No font set at all */
    SetScale("2");
    failing_fonts = "";
    CHECK(ShowBox(&data, NULL, latin1_font));
}

static void ShowMixedBox(const char *scale, const UserStep *steps)
{
    /* The Thai word and the text around it are separate parts of a line */
    static const SDL_MessageBoxButtonData buttons[] = {
        { 0, 1, "Repair and " THAI_WORD " the file" },
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 2, "OK" }
    };
    SDL_MessageBoxData data;

    SDL_zero(data);
    data.flags = SDL_MESSAGEBOX_WARNING;
    data.title = "Test";
    data.message = "The " THAI_WORD " is damaged\n\nThis is the longest line of the whole message, it determines how wide the box is";
    data.numbuttons = SDL_arraysize(buttons);
    data.buttons = buttons;

    SetScale(scale);
    CHECK(ShowBox(&data, NULL, steps));
}

static int font_size;

/* A server with fonts in all sizes. The names have the height in tenths of a point. */
static XFontSet CreateScalableFontSet(Display *display, _Xconst char *names, char ***missing, int *num_missing, char **def_string)
{
    const char *size = strstr(names, "--*-");

    REQUIRE(size != NULL);
    font_size = atoi(size + 4) / 140;
    return real_XCreateFontSet(display, "fixed", missing, num_missing, def_string);
}

static int ScalableTextExtents(XFontSet font_set, _Xconst char *text, int length, XRectangle *ink, XRectangle *logical)
{
    logical->x = 0;
    logical->y = (short)(-11 * font_size);
    logical->width = (unsigned short)(6 * length * font_size);
    logical->height = (unsigned short)(13 * font_size);
    *ink = *logical;
    return logical->width;
}

static XFontSetExtents *ScalableFontSetExtents(XFontSet font_set)
{
    static XFontSetExtents extents;

    ScalableTextExtents(font_set, "M", 1, &extents.max_ink_extent, &extents.max_logical_extent);
    return &extents;
}

/* The size of the box and the place of the text in it */
typedef struct BoxLayout
{
    SDL_Rect rect;
    int first_line_w;
    int last_part_x; /* of the first line, which has three parts */
    int button_text_w;
} BoxLayout;

static BoxLayout box_layout;

static void RememberLayout(SDL_ToolkitWindowX11 *window)
{
    const SDL_ToolkitLabelControlX11 *label = (SDL_ToolkitLabelControlX11 *)window->controls[window->controls_sz - 3];
    const SDL_ToolkitButtonControlX11 *button = (SDL_ToolkitButtonControlX11 *)window->controls[window->controls_sz - 2];
    const SDL_ListNode *part;

    RememberPosition(window);
    box_layout.rect = box_rect;
    REQUIRE(label->sz == 3);
    box_layout.first_line_w = label->lines[0].rect.w;
    for (part = label->lines[0].text; part; part = part->next) {
        box_layout.last_part_x = ((const SDL_ToolkitTextElementX11 *)part->entry)->rect.x;
    }
    box_layout.button_text_w = button->text_rect.w;
}

static void CheckLayout(const BoxLayout *expected)
{
    CHECK_INT(box_layout.rect.w, expected->rect.w);
    CHECK_INT(box_layout.rect.h, expected->rect.h);
    CHECK_INT(box_layout.first_line_w, expected->first_line_w);
    CHECK_INT(box_layout.last_part_x, expected->last_part_x);
    CHECK_INT(box_layout.button_text_w, expected->button_text_w);
}

/* If the user changes the scale of the desktop, the box looks like one that was opened afterwards. */
static void layout_after_scale_change(void)
{
    static const UserStep remember[] = { RememberLayout, NULL };
    static const UserStep double_size[] = { ChangeScaleTo200, RememberLayout, NULL };
    static const UserStep two_steps[] = { ChangeScaleTo175, ChangeScaleTo200, RememberLayout, NULL };
    static const UserStep half_size[] = { ChangeScaleTo100, RememberLayout, NULL };
    BoxLayout small, large;

    NeedXServer();
    if (!SDL_X11_HAVE_UTF8) {
        SKIP("Xlib doesn't have the UTF-8 functions");
    }
    real_XCreateFontSet = X11_XCreateFontSet;
    X11_XCreateFontSet = CreateScalableFontSet;
    X11_Xutf8TextExtents = ScalableTextExtents;
    X11_XExtentsOfFontSet = ScalableFontSetExtents;

    ShowMixedBox("1", remember);
    small = box_layout;
    ShowMixedBox("2", remember);
    large = box_layout;
    CHECK(large.rect.w > small.rect.w);
    CHECK_INT(large.first_line_w, small.first_line_w * 2);

    ShowMixedBox("1", double_size);
    CheckLayout(&large);
    ShowMixedBox("1", two_steps);
    CheckLayout(&large);
    ShowMixedBox("2", half_size);
    CheckLayout(&small);
}

#else

static void layout_after_scale_change(void)
{
    SKIP("Xlib doesn't have the UTF-8 functions");
}

static void no_font_set(void)
{
    SKIP("Xlib doesn't have the UTF-8 functions");
}

#endif /* X_HAVE_UTF8_STRING */

/* A font that gives every byte the same size, so that text can be measured without an X server */
static int FixedTextExtents(XFontStruct *font, _Xconst char *text, int length, int *direction, int *ascent, int *descent, XCharStruct *overall)
{
    *direction = FontLeftToRight;
    *ascent = 10;
    *descent = 4;
    SDL_zerop(overall);
    overall->width = (short)(length * 6);
    overall->ascent = 9;
    overall->descent = 3;
    return 0;
}

static void InitOfflineWindow(SDL_ToolkitWindowX11 *window)
{
    SDL_zerop(window);
    window->thai_font = SDL_TOOLKIT_THAI_FONT_X11_CELL;
    X11_XTextExtents = FixedTextExtents;
}

static SDL_ListNode *MakeText(SDL_ToolkitWindowX11 *window, const char *text)
{
    char *copy = strdup(text);
    SDL_ListNode *list;

    REQUIRE(copy != NULL);
#ifdef HAVE_FRIBIDI_H
    list = X11Toolkit_MakeTextElements(window, copy, strlen(copy), NULL);
#else
    list = X11Toolkit_MakeTextElements(window, copy, strlen(copy));
#endif
    X11Toolkit_ShapeTextElements(window, list);
    free(copy);
    return list;
}

static const SDL_ToolkitTextElementX11 *FindText(const SDL_ListNode *list, const char *text)
{
    const SDL_ToolkitTextElementX11 *element = NULL;

    for (; list && !element; list = list->next) {
        element = (const SDL_ToolkitTextElementX11 *)list->entry;
        if (strcmp(element->str, text) != 0) {
            element = NULL;
        }
    }
    REQUIRE(element != NULL);
    return element;
}

static void CheckUnshapedThai(SDL_ToolkitWindowX11 *window)
{
    SDL_ListNode *list = MakeText(window, THAI_WORD);
    const SDL_ToolkitTextElementX11 *element = FindText(list, THAI_WORD);

    CHECK_INT(element->rect.w, 6 * strlen(THAI_WORD));
    CHECK_INT(element->rect.h, 12);
    CHECK_INT(element->rect.y, 9);
    CHECK_INT(element->font_h, 14);
    X11Toolkit_FreeTextElements(list);
}

static void thai_without_libthai(void)
{
    SDL_ToolkitWindowX11 window;

    REQUIRE(SDL_SetMemoryFunctions(DirtyMalloc, calloc, realloc, free));

    InitOfflineWindow(&window);
    CheckUnshapedThai(&window);

    /* Fonts that place the marks themselves don't need libthai */
    window.thai_font = SDL_TOOLKIT_THAI_FONT_X11_OFFSET;
    CheckUnshapedThai(&window);
}

static void thai_without_converter(void)
{
#ifdef HAVE_LIBTHAI_H
    SDL_ToolkitWindowX11 window;

    InitOfflineWindow(&window);
    window.th = SDL_LibThai_Create();
    if (!window.th) {
        SKIP("libthai is missing");
    }

    missing_encoding = "TIS-620";
    CheckUnshapedThai(&window);
    missing_encoding = NULL;

    SDL_LibThai_Destroy(window.th);
#else
    SKIP("SDL was built without libthai");
#endif
}

static void CheckMixedText(SDL_ToolkitWindowX11 *window)
{
    SDL_ListNode *list = MakeText(window, "Open " THAI_WORD " failed");

    CHECK_INT(FindText(list, "Open ")->rect.x, 0);
    CHECK_INT(FindText(list, THAI_WORD)->rect.x, 6 * strlen("Open "));
    CHECK_INT(FindText(list, " failed")->rect.x, 6 * strlen("Open " THAI_WORD));
    X11Toolkit_FreeTextElements(list);
}

static void thai_between_latin(void)
{
    SDL_ToolkitWindowX11 window;

    InitOfflineWindow(&window);
    CheckMixedText(&window);

#ifdef HAVE_FRIBIDI_H
    window.fribidi = SDL_FriBidi_Create();
    CheckMixedText(&window);
    SDL_FriBidi_Destroy(window.fribidi);
#endif
}

/* Lets every allocation fail once. There is either no text or all of it, and nothing leaks. */
static void CheckTextWithoutMemory(SDL_ToolkitWindowX11 *window)
{
    int blocks, i;
    bool failed;

    SDL_OutOfMemory(); /* SDL keeps the memory for errors */
    blocks = SDL_GetAtomicInt(&live_blocks);
    i = 0;
    do {
        SDL_ListNode *list;
        SDL_Rect rect;

        FailAllocation(i++);
        list = MakeText(window, "Open " THAI_WORD);
        failed = RestoreAllocations();

        CHECK(list || failed);
        if (list) {
            CHECK_INT(FindText(list, "Open ")->rect.w, 6 * strlen("Open "));
            X11Toolkit_GetTextElementsRect(list, &rect);
            if (rect.w == 6 * strlen("Open " THAI_WORD)) {
#ifdef HAVE_LIBTHAI_H
                CHECK(!FindText(list, THAI_WORD)->thai_overlays);
#endif
            } else {
                /* libthai takes the mark out of the word, and it is drawn separately */
                CHECK_INT(rect.w, 6 * (strlen("Open " THAI_WORD) - 3));
#ifdef HAVE_LIBTHAI_H
                CHECK(((const SDL_ToolkitTextElementX11 *)list->next->entry)->thai_overlays != NULL);
#endif
            }
        }
        X11Toolkit_FreeTextElements(list);
        CHECK_INT(SDL_GetAtomicInt(&live_blocks), blocks);
    } while (failed);
    CHECK(i > 10);
}

static void text_out_of_memory(void)
{
    SDL_ToolkitWindowX11 window;

    UseCountingAllocator();
    InitOfflineWindow(&window);
    CheckTextWithoutMemory(&window);

#ifdef HAVE_FRIBIDI_H
    window.fribidi = SDL_FriBidi_Create();
    window.do_shaping = true;
    CheckTextWithoutMemory(&window);
    SDL_FriBidi_Destroy(window.fribidi);
    window.fribidi = NULL;
#endif

#ifdef HAVE_LIBTHAI_H
    window.th = SDL_LibThai_Create();
    CheckTextWithoutMemory(&window);
    SDL_LibThai_Destroy(window.th);
#endif
}

static void closed_without_button(void)
{
    static const UserStep press_return[] = { PressReturn, NULL };
    static const SDL_MessageBoxButtonData button = { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "OK" };
    SDL_MessageBoxData data;
    int button_id;

    NeedXServer();

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    data.numbuttons = 1;
    data.buttons = &button;

    button_id = 777;
    CHECK(ShowBox(&data, &button_id, press_return));
    CHECK(!user_closed_box);
    CHECK_INT(button_id, 1);

    button_id = 777;
    CHECK(ShowBox(&data, &button_id, NULL));
    CHECK(user_closed_box);
    CHECK_INT(button_id, -1);
}

static void locale_after_failure(void)
{
    static const char *const locales[] = { "C.UTF-8", "C.utf8", "en_US.UTF-8", "en_US.utf8" };
    const char *user_locale = NULL;
    int i, blocks;

    UseCountingAllocator();
    UseX11MessageBox();
    if (!SDL_X11_LoadSymbols()) {
        SKIP("the X11 libraries are missing");
    }

    for (i = 0; i < SDL_arraysize(locales) && !user_locale; ++i) {
        if (setlocale(LC_ALL, locales[i])) {
            user_locale = locales[i];
        }
    }
    if (!user_locale) {
        SKIP("there is only the C locale");
    }
    SDL_setenv_unsafe("LC_ALL", user_locale, 1);
    REQUIRE(setlocale(LC_ALL, "C") != NULL);

    /* The box can't be shown without a display */
    SDL_unsetenv_unsafe("DISPLAY");
    CHECK(!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Test", "Message", NULL));
    CHECK(strcmp(setlocale(LC_ALL, NULL), "C") == 0);

    /* The first call also allocated things that stay, like the error message */
    REQUIRE(setlocale(LC_ALL, "C") != NULL);
    blocks = SDL_GetAtomicInt(&live_blocks);
    CHECK(!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Test", "Message", NULL));
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), blocks);
}

static size_t failing_size;
static size_t failing_count;
static int failed_allocations;

static void *SDLCALL PickyMalloc(size_t size)
{
    if (size == failing_size) {
        ++failed_allocations;
        return NULL;
    }
    return malloc(size);
}

static void *SDLCALL PickyCalloc(size_t nmemb, size_t size)
{
    if (nmemb == failing_count && size == sizeof(void *)) {
        ++failed_allocations;
        return NULL;
    }
    return calloc(nmemb, size);
}

static GC FailingCreateGC(Display *display, Drawable drawable, unsigned long mask, XGCValues *values)
{
    ++failed_allocations;
    return NULL;
}

/* A message box that can't be created is an error, and the ones after it work again. */
static void box_out_of_memory(void)
{
    static const UserStep press_return[] = { PressReturn, NULL };
    SDL_MessageBoxButtonData buttons[7];
    SDL_DYNX11FN_XCreateGC real_XCreateGC;
    SDL_MessageBoxData data;
    int button_id;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(PickyMalloc, PickyCalloc, realloc, free));
    NeedXServer();
    real_XCreateGC = X11_XCreateGC;

    for (i = 0; i < SDL_arraysize(buttons); ++i) {
        buttons[i].flags = 0;
        buttons[i].buttonID = i;
        buttons[i].text = "OK";
    }
    buttons[1].flags = SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    data.numbuttons = SDL_arraysize(buttons);
    data.buttons = buttons;

    for (i = 0; i < 4; ++i) {
        failing_count = (i == 0) ? SDL_arraysize(buttons) : 0;
        failing_size = (i == 1) ? sizeof(SDL_ToolkitButtonControlX11) : 0;
        X11_XCreateGC = (i == 2) ? FailingCreateGC : real_XCreateGC;
        failed_allocations = 0;
        button_id = 777;
        if (i < 3) {
            CHECK(!ShowBox(&data, &button_id, NULL));
            CHECK(failed_allocations > 0);
            CHECK_INT(button_id, -1);
        } else {
            CHECK(ShowBox(&data, &button_id, press_return));
            CHECK_INT(button_id, 1);
        }
    }
}

/* A step that checks that the box has its message and its button, with all of their text */
static void CheckTexts(SDL_ToolkitWindowX11 *window)
{
    int num_texts = 0;
    size_t i, j;
    SDL_Rect rect;

    for (i = 0; i < window->controls_sz; ++i) {
        const SDL_ToolkitControlX11 *control = window->controls[i];

        if (control->func_draw == X11Toolkit_DrawLabelControl) {
            const SDL_ToolkitLabelControlX11 *label = (const SDL_ToolkitLabelControlX11 *)control;
            for (j = 0; j < label->sz; ++j) {
                X11Toolkit_GetTextElementsRect(label->lines[j].text, &rect);
                CHECK(rect.w > 0);
                ++num_texts;
            }
        } else if (control->func_draw == X11Toolkit_DrawButtonControl) {
            X11Toolkit_GetTextElementsRect(((const SDL_ToolkitButtonControlX11 *)control)->text, &rect);
            CHECK(rect.w > 0);
            ++num_texts;
        }
    }
    CHECK_INT(num_texts, 3);
}

#ifdef X_HAVE_UTF8_STRING
/* A server that has all fonts. XCreateFontSet() itself leaks a string if there is no font. */
static XFontSet CreateFixedFontSet(Display *display, _Xconst char *names, char ***missing, int *num_missing, char **def_string)
{
    return real_XCreateFontSet(display, names ? "fixed" : NULL, missing, num_missing, def_string);
}
#endif

/* Lets every allocation fail once. The box either can't be shown, or it works and nothing important is missing. */
static void box_text_out_of_memory(void)
{
    static const UserStep steps[] = { CheckTexts, ChangeScaleTo200, CheckTexts, PressReturn, NULL };
    static const SDL_MessageBoxButtonData button = { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "OK" };
    SDL_MessageBoxData data;
    int num_boxes = 0;
    int i = 0;
    bool failed;

    NeedXServer();
#ifdef X_HAVE_UTF8_STRING
    real_XCreateFontSet = X11_XCreateFontSet;
    X11_XCreateFontSet = CreateFixedFontSet;
#endif

    SDL_zero(data);
    data.flags = SDL_MESSAGEBOX_ERROR;
    data.title = "Test";
    data.message = "The " THAI_WORD " is damaged\nTry again";
    data.numbuttons = 1;
    data.buttons = &button;

    /* SDL keeps some memory, like the strings of the hints */
    SetScale("1");
    CHECK(ShowBox(&data, NULL, steps));

    do {
        int button_id = 777;
        bool result;

        SetScale("1");
        user_steps = steps;
        user_closed_box = false;
        FailAllocation(i++);
        result = SDL_ShowMessageBox(&data, &button_id);
        failed = RestoreAllocations();
        box = NULL;

        CHECK(result || failed);
        CHECK(!user_closed_box);
        CHECK_INT(button_id, result ? 1 : -1);
        if (result) {
            CHECK(!*user_steps);
            ++num_boxes;
        }
    } while (failed);
    CHECK(num_boxes > 1);
    CHECK(num_boxes < i);
}

static bool IsRightToLeft(const char *locale)
{
    SDL_SetHintWithPriority(SDL_HINT_PREFERRED_LOCALES, locale, SDL_HINT_OVERRIDE);
    return X11Toolkit_ShouldFlipUI();
}

static void persian_is_right_to_left(void)
{
    CHECK(IsRightToLeft("ar_EG"));
    CHECK(IsRightToLeft("he"));
    CHECK(!IsRightToLeft("en_US"));
    CHECK(!IsRightToLeft("de"));

    /* Afghanistan and Iran are both in the list of the toolkit, Tajikistan uses the Cyrillic script */
    CHECK(IsRightToLeft("fa_AF"));
    CHECK(IsRightToLeft("fa_IR"));
    CHECK(!IsRightToLeft("fa_TJ"));
}

static void frees_preferred_locales(void)
{
    int blocks;

    UseCountingAllocator();
    CHECK(!IsRightToLeft("en_US"));
    blocks = SDL_GetAtomicInt(&live_blocks);

    CHECK(!X11Toolkit_ShouldFlipUI());
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), blocks);

    CHECK(IsRightToLeft("ar_EG"));
    blocks = SDL_GetAtomicInt(&live_blocks);
    CHECK(X11Toolkit_ShouldFlipUI());
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), blocks);
}

static SDL_Rect parent_rect;

static void RememberParent(SDL_ToolkitWindowX11 *window)
{
    const Window parent = window->parent->internal->xwindow;
    XWindowAttributes attributes;
    Window dummy;

    X11_XGetWindowAttributes(window->display, parent, &attributes);
    X11_XTranslateCoordinates(window->display, parent, attributes.root, 0, 0, &parent_rect.x, &parent_rect.y, &dummy);
    parent_rect.w = attributes.width;
    parent_rect.h = attributes.height;
}

static void centered_on_parent(void)
{
    static const UserStep steps[] = { RememberPosition, RememberParent, NULL };
    SDL_MessageBoxData data;
    SDL_Window *parent;

    NeedXServer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    REQUIRE(strcmp(SDL_GetCurrentVideoDriver(), "x11") == 0);
    parent = SDL_CreateWindow("Parent", 180, 140, 0);
    REQUIRE(parent != NULL);
    SDL_SetWindowPosition(parent, 200, 150);
    SDL_SyncWindow(parent);

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    data.window = parent;
    CHECK(ShowBox(&data, NULL, steps));

    if (!parent_rect.x && !parent_rect.y) {
        SKIP("the window manager doesn't let applications place their windows");
    }
    CHECK_INT(box_rect.x, parent_rect.x + (parent_rect.w - box_rect.w) / 2);
    CHECK_INT(box_rect.y, parent_rect.y + (parent_rect.h - box_rect.h) / 3);

    SDL_DestroyWindow(parent);
    SDL_Quit();
}

#ifdef SDL_VIDEO_DRIVER_X11_XRANDR

static SDL_DYNX11FN_XRRGetCrtcInfo real_XRRGetCrtcInfo;
static bool have_primary_output;
static bool tiny_monitor;
static SDL_Rect monitor;

/* Moves the monitor, as if there were another one to the left of it */
static XRRCrtcInfo *MovedCrtcInfo(Display *display, XRRScreenResources *resources, RRCrtc crtc)
{
    XRRCrtcInfo *info = real_XRRGetCrtcInfo(display, resources, crtc);

    if (info) {
        info->x += 640;
        info->y += 50;
        if (tiny_monitor) {
            info->width = 40;
            info->height = 30;
        }
        monitor.x = info->x;
        monitor.y = info->y;
        monitor.w = (int)info->width;
        monitor.h = (int)info->height;
    }
    return info;
}

static RROutput FirstOutputIsPrimary(Display *display, Window window)
{
    XRRScreenResources *resources = X11_XRRGetScreenResourcesCurrent(display, window);
    RROutput output = None;

    if (resources && resources->noutput > 0 && have_primary_output) {
        output = resources->outputs[0];
    }
    if (resources) {
        X11_XRRFreeScreenResources(resources);
    }
    return output;
}

static XRROutputInfo *NoOutputInfo(Display *display, XRRScreenResources *resources, RROutput output)
{
    return NULL;
}

static void CheckBoxOnMonitor(void)
{
    static const UserStep steps[] = { RememberPosition, NULL };
    SDL_MessageBoxData data;

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    SDL_zero(monitor);
    CHECK(ShowBox(&data, NULL, steps));
    if (!monitor.w) {
        SKIP("the X server doesn't support XRandR");
    }
    CHECK_INT(box_rect.x, monitor.x + (monitor.w - box_rect.w) / 2);
    CHECK_INT(box_rect.y, monitor.y + (monitor.h - box_rect.h) / 3);
}

static void NeedMonitor(void)
{
    NeedXServer();
    if (!SDL_X11_HAVE_XRANDR) {
        SKIP("libXrandr is missing");
    }
    real_XRRGetCrtcInfo = X11_XRRGetCrtcInfo;
    X11_XRRGetCrtcInfo = MovedCrtcInfo;
    X11_XRRGetOutputPrimary = FirstOutputIsPrimary;
}

static void centered_on_primary_monitor(void)
{
    NeedMonitor();

    have_primary_output = true;
    CheckBoxOnMonitor();

    /* The box sticks out on both sides */
    tiny_monitor = true;
    CheckBoxOnMonitor();
    tiny_monitor = false;

    /* There is no primary monitor, so the first output is used */
    have_primary_output = false;
    CheckBoxOnMonitor();

    /* The first CRTC is used if that doesn't work either */
    X11_XRRGetOutputInfo = NoOutputInfo;
    CheckBoxOnMonitor();
}

/* Xlib can fail to get the information about the primary output, like it can for any other output. */
static void no_primary_monitor_info(void)
{
    NeedMonitor();
    have_primary_output = true;
    X11_XRRGetOutputInfo = NoOutputInfo;
    CheckBoxOnMonitor();
}

static SDL_DYNX11FN_XRRGetScreenResourcesCurrent real_XRRGetScreenResourcesCurrent;
static SDL_DYNX11FN_XRRFreeScreenResources real_XRRFreeScreenResources;
static int resources_requested;
static int resources_freed;

static XRRScreenResources *CountedScreenResources(Display *display, Window window)
{
    XRRScreenResources *resources = real_XRRGetScreenResourcesCurrent(display, window);

    if (resources) {
        ++resources_requested;
    }
    return resources;
}

static void FreeCountedScreenResources(XRRScreenResources *resources)
{
    ++resources_freed;
    real_XRRFreeScreenResources(resources);
}

static XRRCrtcInfo *NoCrtcInfo(Display *display, XRRScreenResources *resources, RRCrtc crtc)
{
    return NULL;
}

/* A monitor can be turned off while SDL asks where it is. The box still works, and nothing leaks. */
static void no_monitor_position(void)
{
    static const UserStep steps[] = { RememberPosition, NULL };
    SDL_MessageBoxData data;
    int i;

    NeedMonitor();
    X11_XRRGetCrtcInfo = NoCrtcInfo;
    real_XRRGetScreenResourcesCurrent = X11_XRRGetScreenResourcesCurrent;
    X11_XRRGetScreenResourcesCurrent = CountedScreenResources;
    real_XRRFreeScreenResources = X11_XRRFreeScreenResources;
    X11_XRRFreeScreenResources = FreeCountedScreenResources;

    SDL_zero(data);
    data.title = "Test";
    data.message = "Message";
    for (i = 0; i < 2; ++i) {
        have_primary_output = (i == 0);
        resources_requested = 0;
        resources_freed = 0;
        CHECK(ShowBox(&data, NULL, steps));
        if (!resources_requested) {
            SKIP("the X server doesn't support XRandR");
        }
        CHECK_INT(resources_freed, resources_requested);
    }
}

#else

static void no_monitor_position(void)
{
    SKIP("SDL was built without XRandR");
}

static void no_primary_monitor_info(void)
{
    SKIP("SDL was built without XRandR");
}

static void centered_on_primary_monitor(void)
{
    SKIP("SDL was built without XRandR");
}

#endif /* SDL_VIDEO_DRIVER_X11_XRANDR */

#ifndef NO_SHARED_MEMORY

static SDL_DYNX11FN_XShmQueryVersion real_XShmQueryVersion;
static int blocks_before_repaints;

/* A server with shared images, but without shared pixmaps */
static Status QueryVersionWithoutPixmaps(Display *display, int *major, int *minor, Bool *shared_pixmaps)
{
    const Status status = real_XShmQueryVersion(display, major, minor, shared_pixmaps);

    *shared_pixmaps = False;
    return status;
}

static void CountBlocks(SDL_ToolkitWindowX11 *window)
{
    if (!window->shm) {
        SKIP("the X server doesn't support shared memory");
    }
    blocks_before_repaints = SDL_GetAtomicInt(&live_blocks);
}

static void CheckBlocks(SDL_ToolkitWindowX11 *window)
{
    CHECK_INT(SDL_GetAtomicInt(&live_blocks), blocks_before_repaints);
}

static void repaint_without_shared_pixmaps(void)
{
    static const UserStep steps[] = {
        Repaint, CheckContent, CountBlocks, Repaint, Repaint, Repaint, CheckContent, CheckBlocks, NULL
    };
    static const SDL_MessageBoxButtonData button = { 0, 1, "A button that is wider than the message" };
    SDL_MessageBoxData data;

    UseCountingAllocator();
    NeedXServer();
    real_XShmQueryVersion = X11_XShmQueryVersion;
    X11_XShmQueryVersion = QueryVersionWithoutPixmaps;
    SetScale("1.5");

    SDL_zero(data);
    data.title = "Test";
    data.message = "The message fills the upper half";
    data.numbuttons = 1;
    data.buttons = &button;
    CHECK(ShowBox(&data, NULL, steps));
    CHECK_INT(shm_attachments, 0);
    CHECK_INT(shm_segments, 0);
}

#else

static void repaint_without_shared_pixmaps(void)
{
    SKIP("SDL was built without shared memory");
}

#endif /* NO_SHARED_MEMORY */

static const RegressionCase cases[] = {
    { "tab_without_default_button", tab_without_default_button },
    { "fribidi_invalid_utf8", fribidi_invalid_utf8 },
    { "fribidi_frees_buffers", fribidi_frees_buffers },
    { "no_xrandr_library", no_xrandr_library },
    { "other_video_driver", other_video_driver },
    { "shared_memory_failure", shared_memory_failure },
    { "scale_becomes_fractional", scale_becomes_fractional },
    { "scale_becomes_whole", scale_becomes_whole },
    { "scale_without_icon_font", scale_without_icon_font },
    { "scale_with_window_manager", scale_with_window_manager },
    { "layout_after_scale_change", layout_after_scale_change },
    { "no_font_set", no_font_set },
    { "thai_without_libthai", thai_without_libthai },
    { "thai_without_converter", thai_without_converter },
    { "thai_between_latin", thai_between_latin },
    { "text_out_of_memory", text_out_of_memory },
    { "closed_without_button", closed_without_button },
    { "locale_after_failure", locale_after_failure },
    { "box_out_of_memory", box_out_of_memory },
    { "box_text_out_of_memory", box_text_out_of_memory },
    { "persian_is_right_to_left", persian_is_right_to_left },
    { "frees_preferred_locales", frees_preferred_locales },
    { "centered_on_parent", centered_on_parent },
    { "centered_on_primary_monitor", centered_on_primary_monitor },
    { "no_primary_monitor_info", no_primary_monitor_info },
    { "no_monitor_position", no_monitor_position },
    { "repaint_without_shared_pixmaps", repaint_without_shared_pixmaps },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
