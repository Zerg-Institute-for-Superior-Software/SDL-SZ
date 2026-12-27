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

#include "fakeswitch.h"

static void HandleUSBCommand(FakeSwitch *controller, Uint8 command)
{
    Uint8 reply[64] = { 0x81, command };

    switch (command) {
    case 0x01: /* Status */
        reply[3] = controller->type;
        reply[4] = controller->type; /* The MAC address, backwards */
        reply[5] = 0x05;
        reply[6] = 0x04;
        reply[7] = 0x03;
        reply[8] = 0x02;
        reply[9] = 0x01;
        break;
    case 0x04: /* Only use USB, this isn't acknowledged */
        return;
    default:
        break;
    }
    FakeHid_QueuePacket(&controller->hid, reply, sizeof(reply));
}

static void HandleSubcommand(FakeSwitch *controller, Uint8 subcommand, const Uint8 *data)
{
    Uint8 reply[64] = { 0 };

    SDL_memcpy(controller->subcommand_data, data, sizeof(controller->subcommand_data));
    SDL_AddAtomicInt(&controller->num_subcommands[subcommand], 1);
    if (subcommand && subcommand == controller->unplug_at_subcommand) {
        FakeHid_Unplug(&controller->hid);
        return;
    }

    reply[0] = 0x21;
    reply[13] = 0x90; /* Acknowledged, with data */
    reply[14] = subcommand;
    switch (subcommand) {
    case 0x02: /* Device info */
        reply[15] = 0x03; /* The firmware version */
        reply[16] = 0x48;
        reply[17] = controller->type;
        reply[18] = 0x02;
        reply[19] = 0x01; /* The MAC address */
        reply[20] = 0x02;
        reply[21] = 0x03;
        reply[22] = 0x04;
        reply[23] = 0x05;
        reply[24] = controller->type;
        reply[26] = controller->has_colors ? 1 : 0;
        break;
    case FAKESWITCH_READ_SPI_FLASH:
        /* The address and size, and then the contents of erased memory. SDL uses its default calibration for that. */
        SDL_memcpy(&reply[15], data, 5);
        SDL_memset(&reply[20], 0xFF, 29);
        if (data[0] == 0x50 && data[1] == 0x60) {
            ++controller->color_reads;
            SDL_memcpy(&reply[20], controller->colors, sizeof(controller->colors));
            if (controller->wrong_address) {
                ++reply[15];
            }
            if (controller->short_colors) {
                FakeHid_QueuePacket(&controller->hid, reply, 31);
                return;
            }
        } else if (controller->emulate_clone && data[0] == 0x10 && data[1] == 0x80) {
            SDL_memcpy(controller->user_request, data, sizeof(controller->user_request));
            if (data[4] != sizeof(controller->user_calibration)) {
                return;
            }
            SDL_memcpy(&reply[20], controller->user_calibration, sizeof(controller->user_calibration));
        } else if (controller->emulate_clone && data[0] == 0x3D && data[1] == 0x60) {
            ++controller->factory_reads;
        }
        break;
    case FAKESWITCH_SET_PLAYER_LIGHTS:
        SDL_SetAtomicInt(&controller->player_lights, data[0]);
        break;
    case FAKESWITCH_SET_HOME_LIGHT:
        SDL_SetAtomicInt(&controller->home_light, data[1] >> 4);
        break;
    default:
        break;
    }
    FakeHid_QueuePacket(&controller->hid, reply, sizeof(reply));
}

static void HandleWrite(FakeHidDevice *device, const Uint8 *data, int size)
{
    FakeSwitch *controller = (FakeSwitch *)device;

    if (data[0] == 0x80) {
        HandleUSBCommand(controller, data[1]);
    } else if (data[0] == 0x01) {
        HandleSubcommand(controller, data[10], &data[11]);
    }
}

void FakeSwitch_Plug(FakeSwitch *controller, Uint16 product_id, bool bluetooth)
{
    controller->hid.vendor_id = 0x057e;
    controller->hid.product_id = product_id;
    controller->hid.bluetooth = bluetooth;
    controller->hid.HandleWrite = HandleWrite;
    switch (product_id) {
    case FAKESWITCH_JOYCON_LEFT:
        controller->hid.path = "fake-joycon-left";
        controller->hid.name = L"Joy-Con (L)";
        controller->type = 1;
        break;
    case FAKESWITCH_JOYCON_RIGHT:
        controller->hid.path = "fake-joycon-right";
        controller->hid.name = L"Joy-Con (R)";
        controller->type = 2;
        break;
    case FAKESWITCH_PRO:
        controller->hid.path = "fake-switch-pro";
        controller->hid.name = L"Pro Controller";
        controller->type = 3;
        break;
    case FAKESWITCH_INPUT_ONLY:
        controller->hid.path = "fake-switch-input-only";
        controller->hid.name = L"HORIPAD S";
        controller->hid.vendor_id = 0x0f0d;
        controller->hid.HandleWrite = NULL;
        break;
    default:
        SDL_Log("Unknown controller");
        SDL_abort();
    }
    FakeHid_Plug(&controller->hid);
}

void FakeSwitch_SendFullReport(FakeSwitch *controller, Uint8 right, Uint8 middle, Uint8 left)
{
    Uint8 report[64] = { 0x30 };

    report[2] = 0x80; /* The battery is full */
    report[3] = right;
    report[4] = middle;
    report[5] = left;
    report[7] = 0x08; /* Both sticks are centered at 0x800 */
    report[8] = 0x80;
    report[10] = 0x08;
    report[11] = 0x80;
    FakeHid_QueuePacket(&controller->hid, report, sizeof(report));
}
