/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
#include "SDL_internal.h"

#include "fakewii.h"

#define ERROR_NOT_MAPPED 7 /* There is nothing at this address */

static void SendStatus(FakeWii *remote)
{
    Uint8 report[22] = { 0x20 };

    report[3] = 0x10; /* The first LED */
    if (remote->extension) {
        report[3] |= 0x02;
    }
    report[6] = 0xC0; /* The battery is full */
    FakeHid_QueuePacket(&remote->hid, report, sizeof(report));
}

static void HandleWrite(FakeHidDevice *device, const Uint8 *data, int size)
{
    FakeWii *remote = (FakeWii *)device;
    const Uint32 address = (size >= 5) ? (((Uint32)data[2] << 16) | ((Uint32)data[3] << 8) | data[4]) : 0;
    const bool extension_address = ((address >> 8) == 0xA400);
    Uint8 reply[22] = { 0 };

    switch (data[0]) {
    case 0x10: /* Rumble */
        SDL_SetAtomicInt(&remote->rumble, data[1]);
        break;
    case 0x11: /* LEDs */
        SDL_SetAtomicInt(&remote->leds, data[1]);
        break;
    case 0x12: /* Data reporting mode */
        SDL_SetAtomicInt(&remote->report, (data[1] & 0x04) ? data[2] : 0);
        break;
    case 0x15: /* Status request */
        SendStatus(remote);
        SDL_AddAtomicInt(&remote->num_status_requests, 1);
        break;
    case 0x16: /* Write memory */
        reply[0] = 0x22;
        reply[3] = data[0];
        reply[4] = (extension_address && remote->extension) ? 0 : ERROR_NOT_MAPPED;
        FakeHid_QueuePacket(&remote->hid, reply, sizeof(reply));
        break;
    case 0x17: /* Read memory */
        reply[0] = 0x21;
        if (address == 0xA400FE && remote->extension) { /* The end of the extension ID */
            const Uint8 id = (remote->extension == FAKEWII_CLASSIC_CONTROLLER) ? 0x01 : 0x00;
            reply[3] = 1 << 4; /* The size of the data minus one */
            reply[6] = id;
            reply[7] = id;
        } else {
            reply[3] = ERROR_NOT_MAPPED;
        }
        reply[4] = data[3];
        reply[5] = data[4];
        FakeHid_QueuePacket(&remote->hid, reply, sizeof(reply));
        break;
    default:
        break;
    }
}

void FakeWii_Plug(FakeWii *remote)
{
    remote->hid.path = "fake-wii-remote";
    remote->hid.name = L"Nintendo RVL-CNT-01";
    remote->hid.vendor_id = 0x057e;
    remote->hid.product_id = 0x0306;
    remote->hid.bluetooth = true;
    remote->hid.HandleWrite = HandleWrite;
    FakeHid_Plug(&remote->hid);
}

void FakeWii_SetExtension(FakeWii *remote, FakeWiiExtension extension)
{
    /* There are no data reports after this until SDL asks for them again */
    remote->extension = extension;
    SDL_SetAtomicInt(&remote->report, 0);
    SendStatus(remote);
}

void FakeWii_SendReport(FakeWii *remote)
{
    Uint8 report[22] = { 0 };

    report[0] = (Uint8)SDL_GetAtomicInt(&remote->report);
    if (report[0]) {
        SDL_memset(&report[3], 0x80, sizeof(report) - 3);
        FakeHid_QueuePacket(&remote->hid, report, sizeof(report));
    }
}
