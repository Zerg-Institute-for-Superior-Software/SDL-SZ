/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
/* Tests of the HIDAPI drivers for controllers of Sony, Logitech and others, with a fake device */

#include "SDL_internal.h"

#include "regression.h"

#include "fakehid.h"

static SDL_JoystickID FindJoystick(void)
{
    SDL_JoystickID result = 0;
    int i, count = 0;
    SDL_JoystickID *joysticks = SDL_GetJoysticks(&count);

    for (i = 0; i < count; ++i) {
        const char *path = SDL_GetJoystickPathForID(joysticks[i]);
        if (path && SDL_strcmp(path, FAKEHID_PATH) == 0) {
            result = joysticks[i];
            break;
        }
    }
    SDL_free(joysticks);
    return result;
}

static void InitJoysticks(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
}

static SDL_Joystick *OpenJoystick(void)
{
    SDL_Joystick *joystick = SDL_OpenJoystick(FindJoystick());

    REQUIRE(joystick != NULL);
    return joystick;
}

static void SendReport(const Uint8 *report, int size)
{
    FakeHid_QueuePacket(report, size);
    SDL_UpdateJoysticks();
}

/* Sony's Bluetooth reports end with a checksum, which includes a byte that isn't part of the report */
static void SetChecksum(Uint8 header, Uint8 *report, int size)
{
    Uint32 crc = SDL_crc32(0, &header, 1);

    crc = SDL_Swap32LE(SDL_crc32(crc, report, size - sizeof(crc)));
    SDL_memcpy(&report[size - sizeof(crc)], &crc, sizeof(crc));
}

static void ps5_short_bluetooth_report(void)
{
    /* The sticks in the middle, the cross button pressed and the D-pad released */
    Uint8 report[78] = { 0x31, 0, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0x28 };
    SDL_Joystick *joystick;
    int size;

    FakeHid_Plug(0x054c, 0x0ce6, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    InitJoysticks();
    joystick = OpenJoystick();

    SetChecksum(0xa1, report, sizeof(report));
    SendReport(report, sizeof(report));
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));

    /* These don't even have room for the checksum */
    for (size = 1; size < 4; ++size) {
        SendReport(report, size);
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    }

    report[9] = 0x08;
    SetChecksum(0xa1, report, sizeof(report));
    SendReport(report, sizeof(report));
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(SDL_JoystickConnected(joystick));
}

static const RegressionCase cases[] = {
    { "ps5_short_bluetooth_report", ps5_short_bluetooth_report },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
