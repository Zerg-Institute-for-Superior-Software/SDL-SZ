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

#include "video/x11/SDL_x11toolkit.c"

#include "regression.h"

typedef void (*UserStep)(SDL_ToolkitWindowX11 *window);

/* What the user does with the box, one step whenever it has handled all events. NULL ends the list. */
static const UserStep *user_steps;
static bool user_closed_box;
static SDL_ToolkitWindowX11 *box;

static SDL_DYNX11FN_XPeekEvent real_XPeekEvent;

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

static int UserPeekEvent(Display *display, XEvent *event)
{
    if (box) {
        X11_XSync(display, False);
        while (!X11_XPending(display)) {
            LetUserAct();
        }
    }
    return real_XPeekEvent(display, event);
}

static int UserIfEvent(Display *display, XEvent *event, Bool (*predicate)(Display *, XEvent *, XPointer), XPointer arg)
{
    box = (SDL_ToolkitWindowX11 *)arg;
    X11_XSync(display, False);
    while (!X11_XCheckIfEvent(display, event, predicate, arg)) {
        LetUserAct();
    }
    return 0;
}

/* Must run first in every test that shows a box. Later calls can replace more of the X11_* functions. */
static void NeedXServer(void)
{
    Display *display;

    /* The box is only used if zenity can't be found */
    SDL_setenv_unsafe("PATH", "/nonexistent", 1);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);

    if (!SDL_X11_LoadSymbols()) {
        SKIP("the X11 libraries are missing");
    }
    display = X11_XOpenDisplay(NULL);
    if (!display) {
        SKIP("there is no X server");
    }
    X11_XCloseDisplay(display);

    real_XPeekEvent = X11_XPeekEvent;
    X11_XPeekEvent = UserPeekEvent;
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

static const RegressionCase cases[] = {
    { "tab_without_default_button", tab_without_default_button },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
