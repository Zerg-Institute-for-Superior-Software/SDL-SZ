/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
/* Tests of the HIDAPI drivers for Steam Controllers, the Steam Deck and the HORIPAD for Steam, with a fake device */

#include "SDL_internal.h"

#include "joystick/SDL_sysjoystick.h"
#include "joystick/hidapi/steam/controller_constants.h"
#include "joystick/hidapi/steam/controller_structs.h"
#include "joystick/usb_ids.h"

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

static int AcceptFeatureReport(const Uint8 *data, int size)
{
    return size;
}

/* The headers of the segments that a Bluetooth controller answers with again and again. 0 is an empty segment. */
static const Uint8 *ble_segments;
static int num_ble_segments;
static int num_ble_reads;

static int ReadBLESegment(Uint8 *data, int size)
{
    /* Ten attributes in three segments, the last one says that there is a report every 8 ms */
    Uint8 answer[8 * 18] = { ID_GET_ATTRIBUTES_VALUES, 50 };
    Uint8 header;

    answer[47] = ATTRIB_CONNECTION_INTERVAL_IN_US;
    answer[48] = (Uint8)(8000 & 0xff);
    answer[49] = (Uint8)(8000 >> 8);

    if (++num_ble_reads > 10000) {
        /* SDL would never stop */
        return -1;
    }
    if (data[0] != 0x03 || size < 20) {
        return -1;
    }
    header = ble_segments[(num_ble_reads - 1) % num_ble_segments];
    data[1] = header;
    SDL_memcpy(&data[2], &answer[(header & 0x07) * 18], 18);
    return 20;
}

static void CheckBLESegments(const Uint8 *segments, int num_segments, bool complete)
{
    SDL_Gamepad *gamepad;

    ble_segments = segments;
    num_ble_segments = num_segments;
    num_ble_reads = 0;

    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    CHECK_INT(gamepad != NULL, complete);
    if (complete) {
        CHECK_INT(num_ble_reads, num_segments);
        CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_GYRO), 125);
    } else {
        /* SDL asks up to ten times, and each time it may wait eight reads for each of eight segments */
        CHECK(num_ble_reads <= 10 * 8 * 9);
    }
    SDL_CloseGamepad(gamepad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

static void steam_ble_endless_answer(void)
{
    static const Uint8 complete[] = { 0x80, 0x81, 0xc2 };
    static const Uint8 slow[] = {
        0, 0, 0, 0, 0, 0, 0, 0x80,
        0, 0, 0, 0, 0, 0, 0, 0x81,
        0, 0, 0, 0, 0, 0, 0, 0xc2
    };
    static const Uint8 lost_segments[] = { 0x81, 0xc2, 0x80, 0xc2, 0x80, 0x81, 0xc2 };
    static const Uint8 no_first[] = { 0x81 };
    static const Uint8 only_first[] = { 0x80 };
    static const Uint8 no_last[] = { 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87 };
    static const Uint8 too_long[] = { 0x80, 0x81, 0x82, 0xc3 };
    static const Uint8 empty[] = { 0 };

    FakeHid_Plug(USB_VENDOR_VALVE, 0x1106, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    FakeHid_SetFeatureWriter(AcceptFeatureReport);
    FakeHid_SetFeatureReader(ReadBLESegment);

    CheckBLESegments(complete, sizeof(complete), true);
    CheckBLESegments(slow, sizeof(slow), true);
    CheckBLESegments(lost_segments, sizeof(lost_segments), true);
    CheckBLESegments(no_first, sizeof(no_first), false);
    CheckBLESegments(only_first, sizeof(only_first), false);
    CheckBLESegments(no_last, sizeof(no_last), false);
    CheckBLESegments(too_long, sizeof(too_long), false);
    CheckBLESegments(empty, sizeof(empty), false);
}

static Uint8 attributes_length;

static int ReadAttributes(Uint8 *data, int size)
{
    /* The last attribute says that there is a report every 8 ms */
    const Uint8 interval[5] = { ATTRIB_CONNECTION_INTERVAL_IN_US, (Uint8)(8000 & 0xff), (Uint8)(8000 >> 8), 0, 0 };
    const int offset = 3 + (attributes_length / 5 - 1) * 5;
    Uint8 report[80] = { 0, ID_GET_ATTRIBUTES_VALUES, attributes_length };

    if (offset + (int)sizeof(interval) <= (int)sizeof(report)) {
        SDL_memcpy(&report[offset], interval, sizeof(interval));
    }
    if (data[0] == 0x03) {
        /* Bluetooth, a single segment without the report number */
        REQUIRE(size >= 20);
        data[1] = 0xc0;
        SDL_memcpy(&data[2], &report[1], 18);
        return 20;
    }
    REQUIRE(size == 65);
    SDL_memcpy(data, report, size);
    return size;
}

static void CheckAttributesLength(int length, bool good)
{
    SDL_Gamepad *gamepad;

    attributes_length = (Uint8)length;
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    CHECK_INT(gamepad != NULL, good);
    if (good) {
        CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_GYRO), 125);
    }
    SDL_CloseGamepad(gamepad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

static void steam_attributes_length(void)
{
    FakeHid_SetFeatureWriter(AcceptFeatureReport);
    FakeHid_SetFeatureReader(ReadAttributes);

    /* The type and the length are followed by 62 more bytes with USB */
    FakeHid_Plug(USB_VENDOR_VALVE, 0x1102, 0, 0, 0);
    FakeHid_GetInfo()->interface_number = 2;
    CheckAttributesLength(5, true);
    CheckAttributesLength(60, true);
    CheckAttributesLength(62, true);
    CheckAttributesLength(63, false);
    CheckAttributesLength(64, false);
    CheckAttributesLength(65, false);
    CheckAttributesLength(66, false);
    CheckAttributesLength(255, false);

    /* And by 16 in a segment with Bluetooth */
    FakeHid_Plug(USB_VENDOR_VALVE, 0x1106, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    CheckAttributesLength(5, true);
    CheckAttributesLength(15, true);
    CheckAttributesLength(16, true);
    CheckAttributesLength(17, false);
    CheckAttributesLength(18, false);
    CheckAttributesLength(65, false);
}

static const RegressionCase cases[] = {
    { "steam_ble_endless_answer", steam_ble_endless_answer },
    { "steam_attributes_length", steam_attributes_length },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
