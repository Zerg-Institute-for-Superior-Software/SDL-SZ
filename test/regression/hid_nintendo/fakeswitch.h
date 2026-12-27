/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The controllers of the first Nintendo Switch, with the protocol of
 * https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering
 */
#ifndef fakeswitch_h_
#define fakeswitch_h_

#include "fakehid.h"

#define FAKESWITCH_READ_SPI_FLASH       0x10
#define FAKESWITCH_SET_PLAYER_LIGHTS    0x30
#define FAKESWITCH_SET_HOME_LIGHT       0x38
#define FAKESWITCH_ENABLE_VIBRATION     0x48

#define FAKESWITCH_SUBCOMMAND_DATA      38

typedef struct FakeSwitch
{
    FakeHidDevice hid;
    Uint8 type;
    bool emulate_clone;
    Uint8 colors[12];
    bool has_colors;
    int color_reads;
    bool short_colors;
    bool wrong_address;
    Uint8 user_calibration[24];
    Uint8 user_request[5];
    int factory_reads;

    Uint8 unplug_at_subcommand; /* The controller is unplugged when it gets this. 0 for never */

    /* The parameters of the last subcommand that the controller has got, and how often it has got each of them */
    Uint8 subcommand_data[FAKESWITCH_SUBCOMMAND_DATA];
    SDL_AtomicInt num_subcommands[256];

    SDL_AtomicInt player_lights;
    SDL_AtomicInt home_light; /* 0 - 15 */
} FakeSwitch;

/* Product IDs */
#define FAKESWITCH_JOYCON_LEFT  0x2006
#define FAKESWITCH_JOYCON_RIGHT 0x2007
#define FAKESWITCH_PRO          0x2009
#define FAKESWITCH_INPUT_ONLY   0x00C1 /* The HORIPAD for Nintendo Switch, which doesn't know any commands */

/* The path of the device that SDL makes from a left and a right Joy-Con */
#define FAKESWITCH_PAIR_PATH "nintendo_joycons_combined"

/* Plugs in a new controller */
extern void FakeSwitch_Plug(FakeSwitch *controller, Uint16 product_id, bool bluetooth);

/* Sends a full input report, with the bytes for the buttons on the right, in the middle and on the left */
extern void FakeSwitch_SendFullReport(FakeSwitch *controller, Uint8 right, Uint8 middle, Uint8 left);

#endif /* fakeswitch_h_ */
