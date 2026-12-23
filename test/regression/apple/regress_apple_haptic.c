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

#define SDL_HAPTIC_IOKIT   1
#define SDL_JOYSTICK_IOKIT 1
#include "haptic/darwin/SDL_syshaptic.c"

#include "regression.h"

#include "fake_iokit.h"

/* Only its address is used, to tell the joysticks of the driver from others */
SDL_JoystickDriver SDL_DARWIN_JoystickDriver;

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

static SDL_Haptic *OpenWheel(void)
{
    SDL_HapticID *haptics;
    SDL_Haptic *haptic;

    InitHaptics(&wheel, 1);
    haptics = SDL_GetHaptics(NULL);
    REQUIRE(haptics != NULL && haptics[0] != 0);
    haptic = SDL_OpenHaptic(haptics[0]);
    REQUIRE(haptic != NULL);
    SDL_free(haptics);
    return haptic;
}

/* Creates an effect of each type with these times in milliseconds, the framework gets the expected ones in microseconds */
static void CheckTimes(SDL_Haptic *haptic, Uint32 length, Uint16 delay, Uint16 interval, Uint32 expected_duration, Uint32 expected_delay, Uint32 expected_interval)
{
    static Uint16 custom_data[2] = { 0x1000, 0x2000 };
    static const Uint16 types[] = { SDL_HAPTIC_CONSTANT, SDL_HAPTIC_SINE, SDL_HAPTIC_SPRING, SDL_HAPTIC_RAMP, SDL_HAPTIC_CUSTOM };
    size_t i;

    printf("length %u, delay %u, interval %u\n", (unsigned int)length, delay, interval);
    for (i = 0; i < SDL_arraysize(types); ++i) {
        SDL_HapticEffect effect;
        SDL_HapticEffectID id;

        SDL_zero(effect);
        effect.type = types[i];
        effect.constant.direction.type = SDL_HAPTIC_CARTESIAN;
        effect.constant.direction.dir[0] = 1;
#define SET_TIMES(member)           \
    effect.member.length = length;  \
    effect.member.delay = delay;    \
    effect.member.button = 1;       \
    effect.member.interval = interval
        switch (types[i]) {
        case SDL_HAPTIC_CONSTANT:
            SET_TIMES(constant);
            break;
        case SDL_HAPTIC_SINE:
            SET_TIMES(periodic);
            break;
        case SDL_HAPTIC_SPRING:
            SET_TIMES(condition);
            break;
        case SDL_HAPTIC_RAMP:
            SET_TIMES(ramp);
            break;
        default:
            SET_TIMES(custom);
            effect.custom.channels = 1;
            effect.custom.samples = SDL_arraysize(custom_data);
            effect.custom.data = custom_data;
            break;
        }
#undef SET_TIMES
        id = SDL_CreateHapticEffect(haptic, &effect);
        REQUIRE(id >= 0);
        CHECK_INT(fake_iokit.last_effect.dwDuration, expected_duration);
        CHECK_INT(fake_iokit.last_effect.dwStartDelay, expected_delay);
        CHECK_INT(fake_iokit.last_effect.dwTriggerRepeatInterval, expected_interval);
        SDL_DestroyHapticEffect(haptic, id);
    }
}

static void effect_duration(void)
{
    SDL_Haptic *haptic = OpenWheel();

    CheckTimes(haptic, 0, 0, 0, 0, 0, 0);
    CheckTimes(haptic, 1000, 50, 0, 1000000, 50000, 0);
    CheckTimes(haptic, 4294967, 0xFFFF, 0, 4294967000u, 65535000, 0);
    CheckTimes(haptic, SDL_HAPTIC_INFINITY, 0, 0, FF_INFINITE, 0, 0);

    /* These don't fit, and get the longest duration there is */
    CheckTimes(haptic, 4294968, 0, 0, 4294967000u, 0, 0);
    CheckTimes(haptic, SDL_HAPTIC_INFINITY - 1, 0, 0, 4294967000u, 0, 0);

    SDL_CloseHaptic(haptic);
    QuitHaptics();
}

static void effect_repeat_interval(void)
{
    SDL_Haptic *haptic = OpenWheel();

    CheckTimes(haptic, 1000, 50, 1, 1000000, 50000, 1000);
    CheckTimes(haptic, 1000, 50, 250, 1000000, 50000, 250000);
    CheckTimes(haptic, 1000, 50, 0xFFFF, 1000000, 50000, 65535000);

    SDL_CloseHaptic(haptic);
    QuitHaptics();
}

/* The joystick and the haptic device of a wheel are the same device, which is opened only once */
static void open_from_joystick_twice(void)
{
    const FakeHIDDevice devices[] = { wheel, wheel };
    SDL_VirtualJoystickDesc desc;
    SDL_Joystick *joystick;
    SDL_JoystickDriver *driver;
    struct joystick_hwdata *hwdata, darwin_hwdata;
    SDL_HapticID *haptics;
    SDL_Haptic *haptic, *other_haptic;

    InitHaptics(devices, SDL_arraysize(devices));
    haptics = SDL_GetHaptics(NULL);
    REQUIRE(haptics != NULL && haptics[0] != 0 && haptics[1] != 0);

    /* Make the driver believe that a virtual joystick is the second wheel */
    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_WHEEL;
    desc.naxes = 2;
    joystick = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&desc));
    REQUIRE(joystick != NULL);
    driver = joystick->driver;
    hwdata = joystick->hwdata;
    SDL_zero(darwin_hwdata);
    darwin_hwdata.ffservice = FakeIOKit_GetService(1);
    joystick->driver = &SDL_DARWIN_JoystickDriver;
    joystick->hwdata = &darwin_hwdata;
    CHECK(SDL_IsJoystickHaptic(joystick));

    other_haptic = SDL_OpenHaptic(haptics[0]);
    haptic = SDL_OpenHapticFromJoystick(joystick);
    REQUIRE(haptic != NULL && other_haptic != NULL);
    CHECK(haptic != other_haptic);
    CHECK_INT(SDL_GetHapticID(haptic), haptics[1]);
    CHECK_INT(fake_iokit.num_ff_devices, 2);

    CHECK(SDL_OpenHapticFromJoystick(joystick) == haptic);
    CHECK(SDL_OpenHaptic(haptics[1]) == haptic);
    CHECK_INT(fake_iokit.num_ff_devices, 2);
    SDL_CloseHaptic(haptic);
    SDL_CloseHaptic(haptic);
    SDL_CloseHaptic(haptic);
    CHECK_INT(fake_iokit.num_ff_devices, 1);

    /* It's also the same if it was opened as a haptic device first */
    haptic = SDL_OpenHaptic(haptics[1]);
    CHECK(SDL_OpenHapticFromJoystick(joystick) == haptic);
    CHECK_INT(fake_iokit.num_ff_devices, 2);
    SDL_CloseHaptic(haptic);
    SDL_CloseHaptic(haptic);
    SDL_CloseHaptic(other_haptic);
    CHECK_INT(fake_iokit.num_ff_devices, 0);

    joystick->driver = driver;
    joystick->hwdata = hwdata;
    SDL_CloseJoystick(joystick);
    SDL_free(haptics);
    QuitHaptics();
}

static const RegressionCase cases[] = {
    { "product_name", product_name },
    { "missing_product_name", missing_product_name },
    { "mouse", mouse },
    { "effect_duration", effect_duration },
    { "effect_repeat_interval", effect_repeat_interval },
    { "open_from_joystick_twice", open_from_joystick_twice },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
