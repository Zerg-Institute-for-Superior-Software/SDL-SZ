/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The haptic driver for macOS, on a fake IOKit. Its functions replace the ones of the host in the library. */
#include "SDL_internal.h"

#define SDL_HAPTIC_IOKIT 1
#include "haptic/darwin/SDL_syshaptic.c"

#include "regression.h"

#include "fake_iokit.h"

static const FakeHIDDevice wheel = { "Wheel", "USB Wheel", kHIDPage_GenericDesktop, kHIDUsage_GD_Joystick };

static void InitHaptics(const FakeHIDDevice *devices, int num_devices)
{
    fake_iokit.devices = devices;
    fake_iokit.num_devices = num_devices;
    REQUIRE(SDL_Init(SDL_INIT_HAPTIC));
}

static void QuitHaptics(void)
{
    SDL_Quit();
    CHECK_INT(fake_iokit.num_dictionaries, 0);
    CHECK_INT(fake_iokit.num_references, 0);
    CHECK_INT(fake_iokit.num_ff_devices, 0);
    CHECK_INT(fake_iokit.num_errors, 0);
}

/* The first device gets this name, and QuitHaptics() checks that nothing leaks */
static void CheckName(const char *product, const char *usb_product, FakeIOKitFailure failure, const char *expected)
{
    FakeHIDDevice device = wheel;
    SDL_HapticID *haptics;
    const char *name;
    int count = 0;

    device.product = product;
    device.usb_product = usb_product;
    fake_iokit.failure = failure;
    InitHaptics(&device, 1);
    haptics = SDL_GetHaptics(&count);
    REQUIRE(haptics != NULL && count == 1);
    name = SDL_GetHapticNameForID(haptics[0]);
    printf("failure %d, name '%s'\n", (int)failure, name ? name : "(null)");
    CHECK(SDL_strcmp(name ? name : "", expected) == 0);
    SDL_free(haptics);
    QuitHaptics();
}

/* SDL looks for the name in the properties of the HID and the USB device */
static void product_name(void)
{
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_OK, "Wheel");
    CheckName(NULL, "USB Wheel", FAKE_IOKIT_OK, "USB Wheel");
    CheckName(NULL, NULL, FAKE_IOKIT_OK, "");
}

static void missing_product_name(void)
{
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_NO_PARENT, "");
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_NO_GRANDPARENT, "");
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_NO_USB_PROPERTIES, "");
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_NULL_USB_PROPERTIES, "");
    CheckName("Wheel", "USB Wheel", FAKE_IOKIT_BAD_STRING, "");
}

/* Whether SDL finds a haptic mouse among the devices, and opens the right device */
static void CheckMouse(const FakeHIDDevice *devices, int num_devices, const char *expected)
{
    SDL_Haptic *haptic;
    const char *name;

    InitHaptics(devices, num_devices);
    CHECK_INT(SDL_IsMouseHaptic(), (expected != NULL));
    haptic = SDL_OpenHapticFromMouse();
    name = SDL_GetHapticName(haptic);
    printf("%d devices, mouse '%s'\n", num_devices, name ? name : "(null)");
    CHECK_INT((haptic != NULL), (expected != NULL));
    if (haptic && expected) {
        CHECK(name && SDL_strcmp(name, expected) == 0);
    }
    if (haptic) {
        SDL_CloseHaptic(haptic);
    }
    QuitHaptics();
}

static void mouse(void)
{
    const FakeHIDDevice haptic_mouse = { "Mouse", "USB Mouse", kHIDPage_GenericDesktop, kHIDUsage_GD_Mouse };
    const FakeHIDDevice devices[] = { wheel, wheel, haptic_mouse };

    CheckMouse(devices, 0, NULL);
    CheckMouse(devices, 1, NULL);
    CheckMouse(devices, 2, NULL);
    CheckMouse(devices, 3, "Mouse");
    CheckMouse(&haptic_mouse, 1, "Mouse");
}

static const RegressionCase cases[] = {
    { "product_name", product_name },
    { "missing_product_name", missing_product_name },
    { "mouse", mouse },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
