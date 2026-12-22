/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HIDAPI driver for PS3 controllers that use Sony's sixaxis.sys, without a real controller */
#include "SDL_internal.h"

#include "joystick/SDL_sysjoystick.h"
#include "joystick/usb_ids.h"
#include "joystick/hidapi/SDL_hidapijoystick_c.h"

static Uint8 fake_effect[64];
static int fake_effect_size;

static int FakeGetFeatureReport(SDL_hid_device *device, unsigned char *data, size_t length)
{
    return (int)length;
}

static int FakeSendRumble(SDL_HIDAPI_Device *device, const Uint8 *data, int size)
{
    SDL_memcpy(fake_effect, data, SDL_min((size_t)size, sizeof(fake_effect)));
    fake_effect_size = size;
    return size;
}

static bool FakeJoystickConnected(SDL_HIDAPI_Device *device, SDL_JoystickID *id)
{
    return true;
}

#undef SDL_hid_get_feature_report
#define SDL_hid_get_feature_report FakeGetFeatureReport
#define SDL_HIDAPI_SendRumble      FakeSendRumble
#define HIDAPI_JoystickConnected   FakeJoystickConnected

#include "joystick/hidapi/SDL_hidapi_ps3.c"

#include "regression.h"

/* Sets the player index and checks that this turns on one LED, or none if it is 0 */
static void CheckPlayerIndex(SDL_HIDAPI_Device *device, int player_index, int led)
{
    /* The driver has its packet on the stack, so this is where it would write with a wrong index */
    volatile Uint8 stack[64 * 1024];
    int num_changed = 0;
    int i;

    for (i = 0; i < (int)sizeof(stack); ++i) {
        stack[i] = 0;
    }

    fake_effect_size = 0;
    SDL_HIDAPI_DriverPS3SonySixaxis.SetDevicePlayerIndex(device, 1, player_index);
    CHECK_INT(fake_effect_size, 49);
    CHECK_INT(fake_effect[1], k_EPS3SixaxisCommandSetLEDs);
    for (i = 1; i <= 4; ++i) {
        CHECK_INT(fake_effect[9 - i], i == led);
    }

    for (i = 0; i < (int)sizeof(stack); ++i) {
        if (stack[i] != 0) {
            ++num_changed;
        }
    }
    CHECK_INT(num_changed, 0);
}

static void player_index_out_of_range(void)
{
    SDL_HIDAPI_Device device;

    SDL_zero(device);
    device.name = SDL_strdup("fake");
    device.vendor_id = USB_VENDOR_SONY;
    device.product_id = USB_PRODUCT_SONY_DS3;
    REQUIRE(SDL_HIDAPI_DriverPS3SonySixaxis.InitDevice(&device));

    CheckPlayerIndex(&device, 0, 1);
    CheckPlayerIndex(&device, 3, 4);
    CheckPlayerIndex(&device, 4, 0);
    CheckPlayerIndex(&device, -1, 0);
    CheckPlayerIndex(&device, -32 * 1024, 0);

    SDL_free(device.context);
    SDL_free(device.name);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "player_index_out_of_range", player_index_out_of_range },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
