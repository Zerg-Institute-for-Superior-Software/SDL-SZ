/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The controllers of the Nintendo Switch 2 on USB. They get commands with bulk
 * transfers on their second interface, so this also replaces src/misc/SDL_libusb.c.
 */
#ifndef fakeswitch2_h_
#define fakeswitch2_h_

#include "fakehid.h"

#ifdef HAVE_LIBUSB

typedef struct FakeSwitch2
{
    FakeHidDevice hid;
    Uint8 command[16]; /* The start of the last command */
    Uint8 player_lights;
    Uint8 report_format; /* The format of the input reports that SDL has asked for */

    /* What the next input report says */
    Uint8 buttons[3]; /* Only in the format that SDL has asked for */
    int stick_x; /* 0 - 4095 from left to right if the controller is upright. A new controller has this in the center. */
    int stick_y; /* 0 - 4095 from the bottom to the top */
    Uint32 clock; /* The time of the motion data in the unified format, or 0 if there is none */
    int samples; /* The number of motion samples since the last report. There are 800 per second. */
    float angle; /* How far the controller is turned around the X axis of SDL_SENSOR_GYRO, in radians. At most a quarter turn. */
} FakeSwitch2;

/* Product IDs */
#define FAKESWITCH2_JOYCON_RIGHT 0x2066
#define FAKESWITCH2_JOYCON_LEFT  0x2067
#define FAKESWITCH2_PRO          0x2069
#define FAKESWITCH2_GAMECUBE     0x2073

/* The formats of input reports */
#define FAKESWITCH2_REPORT_UNIFIED      0x05
#define FAKESWITCH2_REPORT_JOYCON_LEFT  0x07
#define FAKESWITCH2_REPORT_JOYCON_RIGHT 0x08
#define FAKESWITCH2_REPORT_PRO          0x09
#define FAKESWITCH2_REPORT_GAMECUBE     0x0A

/* Plugs in a new controller */
extern void FakeSwitch2_Plug(FakeSwitch2 *controller, Uint16 product_id);

/* Sends an input report */
extern void FakeSwitch2_SendReport(FakeSwitch2 *controller);

#endif /* HAVE_LIBUSB */

#endif /* fakeswitch2_h_ */
