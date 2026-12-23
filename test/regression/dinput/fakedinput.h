/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A DirectInput 8 with the devices of the test instead of the ones of this machine */
#ifndef fakedinput_h_
#define fakedinput_h_

#include "SDL_internal.h"
#include "core/windows/SDL_directx.h"

#define FAKE_VENDOR 0x1209

/* A device that can be plugged in. All of them have force feedback, an X and a Y axis. */
typedef struct FakeDevice
{
    const WCHAR *name;
    WORD product;
    DWORD dev_class;
    DWORD dev_type;
    int num_sliders;
    int num_povs;
    int num_buttons;
    bool polled;            /* It has no buffered data */
    bool attached;

    DIJOYSTATE2 state;
    DIDEVICEOBJECTDATA events[16];
    DWORD num_events;
} FakeDevice;

extern FakeDevice fake_wheel;
extern FakeDevice fake_mouse;

/* Plugs a device in or out. The joystick subsystem sees that with the next update. */
extern void FakeDInput_Attach(FakeDevice *device, bool attached);

/* Changes one value of the state of the device, and buffers the event for it. The offset is one in DIJOYSTATE2. */
extern void FakeDInput_SetValue(FakeDevice *device, DWORD offset, DWORD value);

/* The objects that the driver has, and their count of references if there is one */
extern int fake_num_devices;
extern int fake_num_effects;

/* The parameters of the last effect that was created */
extern DIEFFECT fake_last_effect;

#endif /* fakedinput_h_ */
