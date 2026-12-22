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
    switch (product_id) {
    case FAKESWITCH2_PRO:
        controller->hid.path = "fake-switch2-pro";
        controller->hid.name = L"Switch 2 Pro Controller";
        break;
    default:
        SDL_Log("Unknown controller");
        SDL_abort();
    }
    FakeHid_Plug(&controller->hid);
}

#endif /* HAVE_LIBUSB */
