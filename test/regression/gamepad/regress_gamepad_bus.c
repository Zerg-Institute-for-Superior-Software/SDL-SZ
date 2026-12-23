/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for mappings from the time when SDL reported another bus for the gamepad. This only happened on macOS, Windows
 * and Android, but the code for it doesn't need these platforms. */

#include "SDL_internal.h"

#if !defined(SDL_JOYSTICK_IOKIT) && !defined(SDL_JOYSTICK_DINPUT) && !defined(SDL_JOYSTICK_ANDROID)
#define SDL_JOYSTICK_IOKIT 1
#define SDL_JOYSTICK_ANDROID 1
#include "../../../src/joystick/SDL_gamepad.c"
#else
#include "joystick/SDL_sysjoystick.h"
#endif

#include "../regression.h"

/* Adds a mapping for a GUID, and checks whether the same GUID with another bus uses it */
static void CheckOtherBus(SDL_GUID mapped, Uint16 bus, bool expected)
{
    SDL_GUID guid = mapped;
    char mapping[128], string[33];
    char *found;

    SDL_SetJoystickGUIDBus(&guid, bus);
    found = SDL_GetGamepadMappingForGUID(guid);
    CHECK(found == NULL);
    SDL_free(found);

    SDL_GUIDToString(mapped, string, sizeof(string));
    SDL_snprintf(mapping, sizeof(mapping), "%s,Old Mapping,a:b5,", string);
    CHECK_INT(SDL_AddGamepadMapping(mapping), 1);

    found = SDL_GetGamepadMappingForGUID(guid);
    if ((found != NULL) != expected) {
        printf("mapping: %s\n", mapping);
    }
    CHECK((found != NULL) == expected);
    CHECK(!found || SDL_strstr(found, ",Old Mapping,a:b5,") != NULL);
    SDL_free(found);
}

static SDL_GUID CreateNameGUID(Uint16 bus, const char *name)
{
    return SDL_CreateJoystickGUID(bus, 0, 0, 0, NULL, name, 0, 0);
}

static void bluetooth_with_usb_mapping(void)
{
#if defined(SDL_JOYSTICK_IOKIT) || defined(SDL_JOYSTICK_DINPUT)
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    CheckOtherBus(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1234, 0x5678, 1, NULL, "Pad", 0, 0), SDL_HARDWARE_BUS_BLUETOOTH, true);

    /* These gamepads have no vendor ID, so the GUID contains the start of the name */
    CheckOtherBus(CreateNameGUID(SDL_HARDWARE_BUS_USB, "XY"), SDL_HARDWARE_BUS_BLUETOOTH, true);
    CheckOtherBus(CreateNameGUID(SDL_HARDWARE_BUS_USB, "Test Pad"), SDL_HARDWARE_BUS_BLUETOOTH, true);
    CheckOtherBus(CreateNameGUID(SDL_HARDWARE_BUS_USB, "Regression Test Pad"), SDL_HARDWARE_BUS_BLUETOOTH, true);

    /* The bus never changed for other drivers and buses */
    CheckOtherBus(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1234, 0x5679, 1, NULL, "Pad", 'm', 0), SDL_HARDWARE_BUS_BLUETOOTH, false);
    CheckOtherBus(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0, 0, 0, NULL, "MFI Test Pad", 'm', 0), SDL_HARDWARE_BUS_BLUETOOTH, false);
    CheckOtherBus(CreateNameGUID(SDL_HARDWARE_BUS_USB, "Unknown Bus"), SDL_HARDWARE_BUS_UNKNOWN, false);

    SDL_Quit();
#else
    SKIP("the bus never changed on this platform");
#endif
}

static void usb_with_bluetooth_mapping(void)
{
#ifdef SDL_JOYSTICK_ANDROID
    SDL_GUID guid;

    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    CheckOtherBus(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0x1234, 0x5678, 1, NULL, "Pad", 0, 0), SDL_HARDWARE_BUS_USB, true);

    /* A gamepad that is built into the device often has no vendor ID. The capabilities replace the end of the name. */
    guid = CreateNameGUID(SDL_HARDWARE_BUS_BLUETOOTH, "Regression Test Pad");
    guid.data[12] = 0xff;
    guid.data[13] = 0x7f;
    guid.data[14] = 0x3f;
    guid.data[15] = 0x00;
    CheckOtherBus(guid, SDL_HARDWARE_BUS_USB, true);

    CheckOtherBus(CreateNameGUID(SDL_HARDWARE_BUS_BLUETOOTH, "Unknown Bus"), SDL_HARDWARE_BUS_UNKNOWN, false);

    SDL_Quit();
#else
    SKIP("the bus never changed on this platform");
#endif
}

static const RegressionCase cases[] = {
    { "bluetooth_with_usb_mapping", bluetooth_with_usb_mapping },
    { "usb_with_bluetooth_mapping", usb_with_bluetooth_mapping },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
