/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A Wii Remote without Motion Plus, with the protocol of https://wiibrew.org/wiki/Wiimote */
#ifndef fakewii_h_
#define fakewii_h_

#include "fakehid.h"

typedef enum FakeWiiExtension
{
    FAKEWII_NO_EXTENSION,
    FAKEWII_NUNCHUK,
    FAKEWII_CLASSIC_CONTROLLER
} FakeWiiExtension;

typedef struct FakeWii
{
    FakeHidDevice hid;
    FakeWiiExtension extension;
    SDL_AtomicInt num_status_requests;
    SDL_AtomicInt rumble; /* What the last rumble report has set */
    SDL_AtomicInt leds;   /* The last LED report: 0x10 - 0x80 for the LEDs, and 0x01 for rumble */
    SDL_AtomicInt report; /* The data report that the remote sends all the time, or 0 if SDL hasn't asked for one */
} FakeWii;

/* Plugs in a new remote */
extern void FakeWii_Plug(FakeWii *remote);

/* Changes what is plugged into the remote */
extern void FakeWii_SetExtension(FakeWii *remote, FakeWiiExtension extension);

/* Sends one data report without any input, if SDL has asked for data reports */
extern void FakeWii_SendReport(FakeWii *remote);

#endif /* fakewii_h_ */
