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

static SDL_AtomicInt hold_writes;
static SDL_AtomicInt holding_write;

static void HoldWrites(const Uint8 *data, int size)
{
    while (SDL_GetAtomicInt(&hold_writes)) {
        SDL_SetAtomicInt(&holding_write, 1);
        SDL_Delay(1);
    }
    SDL_SetAtomicInt(&holding_write, 0);
}

/* Keeps the rumble thread busy with a report, so that the next ones have to wait */
static void StartHoldingWrites(SDL_Joystick *joystick)
{
    int i;

    SDL_SetAtomicInt(&hold_writes, 1);
    CHECK(SDL_SetJoystickLED(joystick, 1, 2, 3));
    for (i = 0; i < 2000 && !SDL_GetAtomicInt(&holding_write); ++i) {
        SDL_Delay(1);
    }
    REQUIRE(SDL_GetAtomicInt(&holding_write));
}

/* The motors and the light bar of a PS4 controller */
typedef struct PS4Effects
{
    Uint8 right, left;
    Uint8 red, green, blue;
} PS4Effects;

/* Does what a PS4 controller does with the reports that SDL has written until it has these effects */
static void WaitForPS4Effects(PS4Effects *current, Uint8 left, Uint8 right, Uint8 red, Uint8 green, Uint8 blue)
{
    const bool bluetooth = (FakeHid_GetInfo()->bus_type == SDL_HID_API_BUS_BLUETOOTH);
    const PS4Effects expected = { right, left, red, green, blue };
    int i;

    for (i = 0; i < 2000 && SDL_memcmp(current, &expected, sizeof(expected)) != 0; ++i) {
        FakeHidWrite write;

        while (FakeHid_NextWrite(&write)) {
            const Uint8 mask = write.data[bluetooth ? 3 : 1];
            const Uint8 *values = &write.data[bluetooth ? 6 : 4];

            CHECK_INT(write.data[0], bluetooth ? 0x11 : 0x05);
            CHECK_INT(write.size, bluetooth ? 78 : 32);
            if (bluetooth) {
                const FakeHidWrite original = write;
                SetChecksum(0xa2, write.data, write.size);
                CHECK(SDL_memcmp(original.data, write.data, write.size) == 0);
            }
            if (mask & 0x01) {
                SDL_memcpy(&current->right, &values[0], 2);
            }
            if (mask & 0x02) {
                SDL_memcpy(&current->red, &values[2], 3);
            }
        }
        SDL_Delay(1);
    }
    CHECK_INT(current->left, left);
    CHECK_INT(current->right, right);
    CHECK_INT(current->red, red);
    CHECK_INT(current->green, green);
    CHECK_INT(current->blue, blue);
}

static void CheckPS4Effects(SDL_hid_bus_type bus_type)
{
    PS4Effects current = { 0, 0, 0, 0, 0 };
    PS4Effects raw = { 0x51, 0x52, 0x53, 0x54, 0x55 };
    SDL_Joystick *joystick;

    FakeHid_Plug(0x054c, 0x09cc, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = bus_type;
    FakeHid_SetWriteHook(HoldWrites);
    InitJoysticks();
    joystick = OpenJoystick();

    StartHoldingWrites(joystick);
    CHECK(SDL_RumbleJoystick(joystick, 0x1100, 0x1200, 0xffff));
    CHECK(SDL_SetJoystickLED(joystick, 0x13, 0x14, 0x15));
    SDL_SetAtomicInt(&hold_writes, 0);
    WaitForPS4Effects(&current, 0x11, 0x12, 0x13, 0x14, 0x15);

    /* The other way round, and with an outdated value */
    StartHoldingWrites(joystick);
    CHECK(SDL_RumbleJoystick(joystick, 0x7100, 0x7200, 0xffff));
    CHECK(SDL_SetJoystickLED(joystick, 0x33, 0x34, 0x35));
    CHECK(SDL_RumbleJoystick(joystick, 0x3100, 0x3200, 0xffff));
    SDL_SetAtomicInt(&hold_writes, 0);
    WaitForPS4Effects(&current, 0x31, 0x32, 0x33, 0x34, 0x35);

    /* SDL doesn't remember the motors and the color of an effect that comes from the application */
    StartHoldingWrites(joystick);
    CHECK(SDL_SendJoystickEffect(joystick, &raw, sizeof(raw)));
    CHECK(SDL_SetJoystickLED(joystick, 0x43, 0x44, 0x45));
    SDL_SetAtomicInt(&hold_writes, 0);
    WaitForPS4Effects(&current, 0x52, 0x51, 0x43, 0x44, 0x45);

    StartHoldingWrites(joystick);
    CHECK(SDL_SendJoystickEffect(joystick, &raw, sizeof(raw)));
    CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
    SDL_SetAtomicInt(&hold_writes, 0);
    WaitForPS4Effects(&current, 0, 0, 0x53, 0x54, 0x55);
}

static void ps4_rumble_and_led_usb(void)
{
    CheckPS4Effects(SDL_HID_API_BUS_USB);
}

static void ps4_rumble_and_led_bluetooth(void)
{
    CheckPS4Effects(SDL_HID_API_BUS_BLUETOOTH);
}

static const RegressionCase cases[] = {
    { "ps5_short_bluetooth_report", ps5_short_bluetooth_report },
    { "ps4_rumble_and_led_usb", ps4_rumble_and_led_usb },
    { "ps4_rumble_and_led_bluetooth", ps4_rumble_and_led_bluetooth },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
