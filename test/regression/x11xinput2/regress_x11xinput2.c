/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* XInput2 events of the X11 driver.
 *
 * An X server for tests has no mouse that somebody clicks and no graphics tablet, so the devices and their events are
 * made up here, in the form that libXi delivers them. No X server is needed, the windows belong to the dummy driver.
 */
#include "SDL_internal.h"

#include "video/x11/SDL_x11xinput2.c"

#include "regression.h"

/* What the X server knows */
enum
{
    MASTER_POINTER = 2,
    MOUSE_DEVICE = 10
};

static SDL_VideoDevice x11_device;
static SDL_VideoData x11_data;

/* A window that SDL knows, and the ID of one that it doesn't know */
#define KNOWN_WINDOW   0x200001
#define UNKNOWN_WINDOW 0x300001

static SDL_Window *window;
static SDL_WindowData window_data;
static SDL_WindowData *window_list[] = { &window_data };

static void StartXInput2(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("x11xinput2", 640, 480, 0);
    REQUIRE(window != NULL);
    window_data.window = window;
    window_data.xwindow = KNOWN_WINDOW;
    window_data.videodata = &x11_data;
    window->internal = &window_data;

    x11_data.windowlist = window_list;
    x11_data.numwindows = SDL_arraysize(window_list);
    x11_data.xinput_master_pointer_device = MASTER_POINTER;
    x11_device.internal = &x11_data;

    xinput2_initialized = true;
    xinput2_opcode = 131;

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void QuitXInput2(void)
{
    window->internal = NULL;
    SDL_Quit();
}

static void SendXIEvent(int type, void *data)
{
    XGenericEventCookie cookie;

    SDL_zero(cookie);
    cookie.type = GenericEvent;
    cookie.extension = xinput2_opcode;
    cookie.evtype = type;
    cookie.data = data;
    X11_HandleXinput2Event(&x11_device, &cookie);
}

/* Presses and releases the left mouse button and returns how many button events there are for the window */
static int Click(int deviceid, Window xwindow)
{
    XIDeviceEvent xev;
    SDL_Event event;
    int count = 0;

    SDL_zero(xev);
    xev.type = GenericEvent;
    xev.serial = 1;
    xev.extension = xinput2_opcode;
    xev.deviceid = deviceid;
    xev.sourceid = MOUSE_DEVICE;
    xev.detail = Button1;
    xev.event = xwindow;
    xev.event_x = 20.0;
    xev.event_y = 10.0;

    xev.evtype = XI_ButtonPress;
    SendXIEvent(XI_ButtonPress, &xev);
    xev.evtype = XI_ButtonRelease;
    SendXIEvent(XI_ButtonRelease, &xev);

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            CHECK_INT(event.button.windowID, SDL_GetWindowID(window));
            CHECK_INT(event.button.button, SDL_BUTTON_LEFT);
            ++count;
        }
    }
    return count;
}

/* SDL_DestroyWindow() leaves a window alone that the application has created with Xlib. Its events still arrive. */
static void click_in_forgotten_window(void)
{
    StartXInput2();

    CHECK_INT(Click(MASTER_POINTER, KNOWN_WINDOW), 2);
    CHECK_INT(Click(MASTER_POINTER, UNKNOWN_WINDOW), 0);
    CHECK_INT(Click(MOUSE_DEVICE, UNKNOWN_WINDOW), 0);
    CHECK_INT(Click(MASTER_POINTER, KNOWN_WINDOW), 2);

    QuitXInput2();
}

static const RegressionCase cases[] = {
    { "click_in_forgotten_window", click_in_forgotten_window },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
