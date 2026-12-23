/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A replacement for src/hidapi/SDL_hidapi.c with devices that the test plays.
 *
 * It defines every function of that file, so the linker doesn't take the real one
 * from the static library.
 */
#ifndef fakehid_h_
#define fakehid_h_

#define FAKEHID_MAX_PACKETS 64

typedef struct FakeHidDevice FakeHidDevice;

struct FakeHidDevice
{
    /* Set these before the device is plugged in for the first time */
    const char *path;
    const wchar_t *name;
    Uint16 vendor_id;
    Uint16 product_id;
    bool bluetooth;
    void *libusb_handle; /* Optional, for drivers that also use libusb */

    /* Called for every packet that SDL writes. This happens in the rumble thread too. */
    void (*HandleWrite)(FakeHidDevice *device, const Uint8 *data, int size);

    int num_opens; /* How often SDL has opened the device */

    /* The rest belongs to fakehid.c */
    bool plugged;
    int connection; /* A handle only works until the device is unplugged */
    Uint8 packets[FAKEHID_MAX_PACKETS][64];
    int packet_sizes[FAKEHID_MAX_PACKETS];
    int first_packet;
    int num_packets;
    FakeHidDevice *next;
};

/* Plugs the device in. SDL finds it in the next device update, see UpdateDevices(). */
extern void FakeHid_Plug(FakeHidDevice *device);

/* Unplugs the device. Reads and writes with the handles that SDL still has fail from now on. */
extern void FakeHid_Unplug(FakeHidDevice *device);

/* Adds a packet that one of the next reads returns */
extern void FakeHid_QueuePacket(FakeHidDevice *device, const void *data, int size);

/* Returns the number of packets that SDL hasn't read yet */
extern int FakeHid_CountPackets(FakeHidDevice *device);

#endif /* fakehid_h_ */
