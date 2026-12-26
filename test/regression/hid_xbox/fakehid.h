/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A replacement for src/hidapi/SDL_hidapi.c with one device, which the test plays, or more of the same kind.
 *
 * It defines every function of that file, so the linker doesn't take the real one
 * from the static library.
 */
#ifndef fakehid_h_
#define fakehid_h_

#define FAKEHID_PATH "fake-hid-device"

typedef struct FakeHidWrite
{
    Uint8 data[128];
    int size;
} FakeHidWrite;

/* Adds the device. Call this before initializing the joystick subsystem. */
extern void FakeHid_Plug(Uint16 vendor_id, Uint16 product_id, int interface_class, int interface_subclass, int interface_protocol);

/* Changes the number of devices, which is 1 at the start. The paths of the others are FAKEHID_PATH "-2", "-3" and so on.
 * They share the packets, the writes and the rest of what the test sets. */
extern void FakeHid_SetNumDevices(int num_devices);

/* Changes the bus of the device, which is USB at the start */
extern void FakeHid_SetBusType(SDL_hid_bus_type bus_type);

/* The rest of what SDL_hid_enumerate() tells about the device, for changes before the joystick subsystem is initialized */
extern SDL_hid_device_info *FakeHid_GetInfo(void);

/* Adds a packet that the next read returns */
extern void FakeHid_QueuePacket(const void *data, int size);

/* What a read puts after the packet, the documentation leaves that open */
extern void FakeHid_SetFiller(Uint8 filler);

/* Sets the function that gets the feature reports that SDL sends, which fails without it.
 * The report starts with the report ID. It returns the size of the report, or -1. */
typedef int (*FakeHidFeatureWriter)(const Uint8 *data, int size);
extern void FakeHid_SetFeatureWriter(FakeHidFeatureWriter writer);

/* Takes the oldest packet that SDL has written */
extern bool FakeHid_NextWrite(FakeHidWrite *write);

/* Sets a function that is called after each packet that SDL has written, perhaps on the rumble thread.
 * The write takes until it returns. */
typedef void (*FakeHidWriteHook)(const Uint8 *data, int size);
extern void FakeHid_SetWriteHook(FakeHidWriteHook hook);

/* Sets the function that answers when SDL reads a feature report, which fails without it.
 * It gets a buffer that starts with the report ID and returns the size of the report, or -1. */
typedef int (*FakeHidFeatureReader)(Uint8 *data, int size);
extern void FakeHid_SetFeatureReader(FakeHidFeatureReader reader);

/* Hooks called during SDL_hid_enumerate() and SDL_hid_open_path() */
typedef void (*FakeHidEnumerateHook)(void);
extern void FakeHid_SetEnumerateHook(FakeHidEnumerateHook hook);

typedef void (*FakeHidOpenHook)(const char *path);
extern void FakeHid_SetOpenHook(FakeHidOpenHook hook);

/* If fail is true, the next SDL_hid_open_path() returns NULL */
extern void FakeHid_FailNextOpen(bool fail);

/* Increments the value returned by SDL_hid_device_change_count() */
extern void FakeHid_BumpChangeCount(void);

#ifdef HAVE_LIBUSB
/* The device also has a libusb handle. Its interface 0 describes the guitar of an Xbox 360. */

/* Changes the number of interfaces in the configuration descriptor, which is 1 at the start */
extern void FakeLibUSB_SetNumInterfaces(Uint8 num_interfaces);

/* The number of configuration descriptors that haven't been freed */
extern int FakeLibUSB_CountConfigDescriptors(void);
#endif

#endif /* fakehid_h_ */
