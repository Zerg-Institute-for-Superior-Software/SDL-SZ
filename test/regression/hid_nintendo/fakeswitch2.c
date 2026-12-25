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

#include "misc/SDL_libusb.h"

#include "fakeswitch2.h"

#ifdef HAVE_LIBUSB

#define ENDPOINT_OUT 0x02
#define ENDPOINT_IN  0x82

/* The driver for the GameCube adapter can do without its own list of the devices */
static int LIBUSB_CALL FakeLibUSB_init(libusb_context **ctx)
{
    return LIBUSB_ERROR_OTHER;
}

/* The device and the handle of libusb are both the controller */
static libusb_device *LIBUSB_CALL FakeLibUSB_get_device(libusb_device_handle *handle)
{
    return (libusb_device *)handle;
}

static int LIBUSB_CALL FakeLibUSB_get_config_descriptor(libusb_device *device, uint8_t index, struct libusb_config_descriptor **config)
{
    static struct libusb_endpoint_descriptor endpoints[2];
    static struct libusb_interface_descriptor altsettings[2];
    static struct libusb_interface interfaces[2];
    static struct libusb_config_descriptor descriptor;

    endpoints[0].bEndpointAddress = ENDPOINT_OUT;
    endpoints[0].bmAttributes = LIBUSB_TRANSFER_TYPE_BULK;
    endpoints[1].bEndpointAddress = ENDPOINT_IN;
    endpoints[1].bmAttributes = LIBUSB_TRANSFER_TYPE_BULK;
    altsettings[1].bInterfaceNumber = 1;
    altsettings[1].bNumEndpoints = 2;
    altsettings[1].endpoint = endpoints;
    interfaces[0].altsetting = &altsettings[0];
    interfaces[0].num_altsetting = 1;
    interfaces[1].altsetting = &altsettings[1];
    interfaces[1].num_altsetting = 1;
    descriptor.bNumInterfaces = 2;
    descriptor.interface = interfaces;
    *config = &descriptor;
    return 0;
}

static void LIBUSB_CALL FakeLibUSB_free_config_descriptor(struct libusb_config_descriptor *config)
{
}

static int LIBUSB_CALL FakeLibUSB_set_auto_detach_kernel_driver(libusb_device_handle *handle, int enable)
{
    return 0;
}

static int LIBUSB_CALL FakeLibUSB_claim_interface(libusb_device_handle *handle, int interface_number)
{
    return 0;
}

static int LIBUSB_CALL FakeLibUSB_release_interface(libusb_device_handle *handle, int interface_number)
{
    return 0;
}

static int LIBUSB_CALL FakeLibUSB_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data, int length, int *transferred, unsigned int timeout)
{
    FakeSwitch2 *controller = (FakeSwitch2 *)handle;

    if (!controller->hid.plugged) {
        return LIBUSB_ERROR_NO_DEVICE;
    }

    if (endpoint == ENDPOINT_OUT) {
        SDL_zeroa(controller->command);
        SDL_memcpy(controller->command, data, SDL_min(length, (int)sizeof(controller->command)));
        if (controller->command[0] == 0x09 && controller->command[3] == 0x07) {
            controller->player_lights = controller->command[8];
        } else if (controller->command[0] == 0x03 && controller->command[3] == 0x0A) {
            controller->report_format = controller->command[8];
        }
    } else {
        /* Without calibration data the driver uses the whole range of the sticks and no bias for the sensors */
        SDL_memset(data, 0, length);
        if (length >= 4) {
            data[0] = controller->command[0];
            data[1] = 0x01;
            data[3] = controller->command[3];
        }
    }
    *transferred = length;
    return 0;
}

bool SDL_InitLibUSB(SDL_LibUSBContext **ctx)
{
    static SDL_LibUSBContext libusb;

    libusb.init = FakeLibUSB_init;
    libusb.get_device = FakeLibUSB_get_device;
    libusb.get_config_descriptor = FakeLibUSB_get_config_descriptor;
    libusb.free_config_descriptor = FakeLibUSB_free_config_descriptor;
    libusb.set_auto_detach_kernel_driver = FakeLibUSB_set_auto_detach_kernel_driver;
    libusb.claim_interface = FakeLibUSB_claim_interface;
    libusb.release_interface = FakeLibUSB_release_interface;
    libusb.bulk_transfer = FakeLibUSB_bulk_transfer;
    *ctx = &libusb;
    return true;
}

void SDL_QuitLibUSB(void)
{
}

void FakeSwitch2_Plug(FakeSwitch2 *controller, Uint16 product_id)
{
    controller->hid.vendor_id = 0x057e;
    controller->hid.product_id = product_id;
    controller->hid.libusb_handle = controller;
    controller->stick_x = 2048;
    controller->stick_y = 2048;
    switch (product_id) {
    case FAKESWITCH2_JOYCON_LEFT:
        controller->hid.path = "fake-switch2-joycon-left";
        controller->hid.name = L"Joy-Con 2 (L)";
        break;
    case FAKESWITCH2_JOYCON_RIGHT:
        controller->hid.path = "fake-switch2-joycon-right";
        controller->hid.name = L"Joy-Con 2 (R)";
        break;
    case FAKESWITCH2_PRO:
        controller->hid.path = "fake-switch2-pro";
        controller->hid.name = L"Switch 2 Pro Controller";
        break;
    case FAKESWITCH2_GAMECUBE:
        controller->hid.path = "fake-switch2-gamecube";
        controller->hid.name = L"Nintendo GameCube Controller";
        break;
    default:
        SDL_Log("Unknown controller");
        SDL_abort();
    }
    FakeHid_Plug(&controller->hid);
}

/* The rotation is a quaternion that is scaled so that its largest part is 1. This is the
 * first one here, because the angles are small. The others have 25 bits for -1 to 1. */
static void SetMotion(const FakeSwitch2 *controller, Uint8 *motion)
{
    const Uint32 y = 0xFFFFFF;
    const Uint32 z = 0xFFFFFF;
    const Uint32 x = (Uint32)((SDL_tan(controller->angle / 2.0) + 1.0) / 2.0 * 0x1FFFFFF);

    motion[0] = 30; /* The size of the rest */
    motion[2] = (Uint8)(controller->samples << 4);
    motion[3] = (Uint8)(controller->samples >> 4);
    motion[5] = 3; /* Which part is the largest */
    motion[6] = (Uint8)(y << 1);
    motion[7] = (Uint8)(y >> 7);
    motion[8] = (Uint8)(y >> 15);
    motion[9] = (Uint8)(y >> 23);
    motion[10] = (Uint8)z;
    motion[11] = (Uint8)(z >> 8);
    motion[12] = (Uint8)(z >> 16);
    motion[13] = (Uint8)((z >> 24) | (x << 7));
    motion[14] = (Uint8)(x >> 1);
    motion[15] = (Uint8)(x >> 9);
    motion[16] = (Uint8)(x >> 17);
}

static void SetStick(int x, int y, Uint8 *stick)
{
    stick[0] = (Uint8)x;
    stick[1] = (Uint8)((x >> 8) | (y << 4));
    stick[2] = (Uint8)(y >> 4);
}

void FakeSwitch2_SendReport(FakeSwitch2 *controller)
{
    const Uint32 clock = SDL_Swap32LE(controller->clock);
    Uint8 report[64] = { 0 };

    report[0] = controller->report_format;
    switch (controller->report_format) {
    case FAKESWITCH2_REPORT_UNIFIED:
        SDL_memcpy(&report[0x2B], &clock, sizeof(clock));
        if (controller->hid.product_id == FAKESWITCH2_JOYCON_RIGHT) {
            SetStick(2048, 2048, &report[11]);
            SetStick(controller->stick_x, controller->stick_y, &report[14]);
        } else {
            SetStick(controller->stick_x, controller->stick_y, &report[11]);
            SetStick(2048, 2048, &report[14]);
        }
        break;
    case FAKESWITCH2_REPORT_JOYCON_LEFT:
        SDL_memcpy(&report[3], controller->buttons, sizeof(controller->buttons));
        SetStick(controller->stick_x, controller->stick_y, &report[6]);
        SetMotion(controller, &report[15]);
        break;
    case FAKESWITCH2_REPORT_JOYCON_RIGHT:
        SDL_memcpy(&report[3], controller->buttons, sizeof(controller->buttons));
        SetStick(controller->stick_x, controller->stick_y, &report[6]);
        SetMotion(controller, &report[16]);
        break;
    case FAKESWITCH2_REPORT_PRO:
        SDL_memcpy(&report[3], controller->buttons, sizeof(controller->buttons));
        SetStick(controller->stick_x, controller->stick_y, &report[6]);
        SetStick(2048, 2048, &report[9]);
        SetMotion(controller, &report[15]);
        break;
    case FAKESWITCH2_REPORT_GAMECUBE:
        SDL_memcpy(&report[3], controller->buttons, sizeof(controller->buttons));
        SetStick(controller->stick_x, controller->stick_y, &report[6]);
        SetStick(2048, 2048, &report[9]);
        break;
    default:
        SDL_Log("Unknown report format");
        SDL_abort();
    }
    FakeHid_QueuePacket(&controller->hid, report, sizeof(report));
}

#endif /* HAVE_LIBUSB */
