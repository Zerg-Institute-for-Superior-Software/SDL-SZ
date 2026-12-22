/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A replacement for src/hidapi/SDL_hidapi.c with one device, which the test plays.
 *
 * It defines every function of that file, so the linker doesn't take the real one
 * from the static library.
 */
#ifndef fakehid_h_
#define fakehid_h_

#define FAKEHID_PATH "fake-hid-device"

typedef struct FakeHidWrite
{
    Uint8 data[64];
    int size;
} FakeHidWrite;

/* Adds the device. Call this before initializing the joystick subsystem. */
extern void FakeHid_Plug(Uint16 vendor_id, Uint16 product_id, int interface_class, int interface_subclass, int interface_protocol);

/* Changes the bus of the device, which is USB at the start */
extern void FakeHid_SetBusType(SDL_hid_bus_type bus_type);

/* Adds a packet that the next read returns */
extern void FakeHid_QueuePacket(const void *data, int size);

/* What a read puts after the packet, the documentation leaves that open */
extern void FakeHid_SetFiller(Uint8 filler);

/* Takes the oldest packet that SDL has written */
extern bool FakeHid_NextWrite(FakeHidWrite *write);

#ifdef HAVE_LIBUSB
/* The device also has a libusb handle. Its interface 0 describes the guitar of an Xbox 360. */

/* Changes the number of interfaces in the configuration descriptor, which is 1 at the start */
extern void FakeLibUSB_SetNumInterfaces(Uint8 num_interfaces);

/* The number of configuration descriptors that haven't been freed */
extern int FakeLibUSB_CountConfigDescriptors(void);
#endif

#endif /* fakehid_h_ */
