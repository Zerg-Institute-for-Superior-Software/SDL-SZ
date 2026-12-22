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
} FakeSwitch2;

/* Product IDs */
#define FAKESWITCH2_PRO 0x2069

/* Plugs in a new controller */
extern void FakeSwitch2_Plug(FakeSwitch2 *controller, Uint16 product_id);

#endif /* HAVE_LIBUSB */

#endif /* fakeswitch2_h_ */
