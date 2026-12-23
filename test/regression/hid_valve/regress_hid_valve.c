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

/* A USB report of the HORIPAD with the sticks in the middle, everything released and the battery at 50 percent */
static const Uint8 hori_report[64] = {
    [0] = 0x07, [1] = 0x80, [2] = 0x80, [3] = 0x80, [4] = 0x80, [5] = 0x0f, [24] = 5,
    [38] = 0x01, [39] = 0x23, [40] = 0x45, [41] = 0x67, [42] = 0x89, [43] = 0xab
};
#define HORI_SERIAL "01-23-45-67-89-ab"

static void hori_short_reports(void)
{
    SDL_Joystick *joystick;
    Uint8 pressed[64];
    const char *serial;
    int size, percent;

    FakeHid_Plug(USB_VENDOR_HORI, USB_PRODUCT_HORI_STEAM_CONTROLLER, 0, 0, 0);
    FakeHid_SetFiller(0xff);
    InitJoysticks();
    joystick = OpenJoystick();

    /* A report without the serial number isn't the place to get it from */
    SendReport(hori_report, 25);
    SendReport(hori_report, 43);
    CHECK(SDL_GetJoystickSerial(joystick) == NULL);
    SendReport(hori_report, 44);
    serial = SDL_GetJoystickSerial(joystick);
    CHECK(serial && SDL_strcmp(serial, HORI_SERIAL) == 0);

    for (size = 1; size < 25; ++size) {
        int i;

        SendReport(hori_report, size);
        for (i = 0; i < SDL_GetNumJoystickAxes(joystick); ++i) {
            const bool trigger = (i == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || i == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
            CHECK_INT(SDL_GetJoystickAxis(joystick, i), trigger ? SDL_JOYSTICK_AXIS_MIN : 0);
        }
        for (i = 0; i < SDL_GetNumJoystickButtons(joystick); ++i) {
            CHECK(!SDL_GetJoystickButton(joystick, i));
        }
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
        SDL_GetJoystickPowerInfo(joystick, &percent);
        CHECK_INT(percent, 50);
    }

    SDL_memcpy(pressed, hori_report, sizeof(pressed));
    pressed[5] = 0x1f;
    pressed[24] = 6;
    SendReport(pressed, 24);
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendReport(pressed, 25);
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SDL_GetJoystickPowerInfo(joystick, &percent);
    CHECK_INT(percent, 60);

    SDL_CloseJoystick(joystick);
}

/* Sends a report with these buttons and with this value for the Y axes of both sticks, where up is positive */
typedef void (*StateSender)(Uint32 buttons, Sint16 y);

static void SendTritonState(Uint32 buttons, Sint16 y)
{
    Uint8 report[1 + sizeof(TritonMTUNoQuat_t)] = { ID_TRITON_CONTROLLER_STATE };
    TritonMTUNoQuat_t *state = (TritonMTUNoQuat_t *)&report[1];

    state->buttons = buttons;
    state->sLeftStickY = y;
    state->sRightStickY = y;
    SendReport(report, sizeof(report));
}

static void SendDeckState(Uint32 buttons, Sint16 y)
{
    Uint8 report[64] = { 0 };
    ValveInReport_t *in_report = (ValveInReport_t *)report;

    in_report->header.unReportVersion = k_ValveInReportMsgVersion;
    in_report->header.ucType = ID_CONTROLLER_DECK_STATE;
    in_report->header.ucLength = 64;
    in_report->payload.deckState.ulButtonsL = buttons;
    in_report->payload.deckState.sLeftStickY = y;
    in_report->payload.deckState.sRightStickY = y;
    SendReport(report, sizeof(report));
}

static void PlugTriton(void)
{
    FakeHid_Plug(USB_VENDOR_VALVE, USB_PRODUCT_VALVE_STEAM_TRITON, 0, 0, 0);
    FakeHid_SetFeatureWriter(AcceptFeatureReport);
}

static void PlugDeck(void)
{
    static const Uint8 first_report[64] = { 0 };

    FakeHid_Plug(USB_VENDOR_VALVE, 0x1205, 0, 0, 0);
    FakeHid_SetFeatureWriter(AcceptFeatureReport);

    /* The driver only takes the interface that has reports */
    FakeHid_QueuePacket(first_report, sizeof(first_report));
}

static void CheckStickRange(StateSender send_state)
{
    static const struct
    {
        Sint16 value;
        Sint16 expected;
    } tests[] = {
        { 0, 0 },
        { 1000, -1000 },
        { -1000, 1000 },
        { 32767, -32767 },
        { -32767, 32767 },
        { -32768, 32767 }
    };
    SDL_Joystick *joystick;
    int i;

    InitJoysticks();
    joystick = OpenJoystick();
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        send_state(0, tests[i].value);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY), tests[i].expected);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), tests[i].expected);
    }
    SDL_CloseJoystick(joystick);
}

static void triton_stick_range(void)
{
    PlugTriton();
    CheckStickRange(SendTritonState);
}

static void deck_stick_range(void)
{
    PlugDeck();
    CheckStickRange(SendDeckState);
}

/* Sends a report with this time of the sensors, in units of 32 us, and returns the time in SDL's event in ns */
static Uint64 GetTritonSensorTime(Uint16 timestamp)
{
    Uint8 report[1 + sizeof(TritonMTUNoQuat32TS_t)] = { ID_TRITON_CONTROLLER_STATE_TIMESTAMP };
    TritonMTUNoQuat32TS_t *state = (TritonMTUNoQuat32TS_t *)&report[1];
    SDL_Event event;

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    state->imu.timestamp = timestamp;
    SendReport(report, sizeof(report));
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_SENSOR_UPDATE, SDL_EVENT_GAMEPAD_SENSOR_UPDATE) == 1);
    return event.gsensor.sensor_timestamp;
}

static void triton_sensor_timestamps(void)
{
    /* It takes about two seconds until these start again at 0 */
    static const Uint16 timestamps[] = { 1000, 1125, 34000, 65535, 0, 1, 65000, 100 };
    SDL_Gamepad *gamepad;
    Uint64 time;
    int i;

    PlugTriton();
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    REQUIRE(gamepad != NULL);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    time = GetTritonSensorTime(timestamps[0]);
    for (i = 1; i < (int)SDL_arraysize(timestamps); ++i) {
        const int ticks = (timestamps[i] - timestamps[i - 1] + 65536) % 65536;
        const Uint64 next_time = GetTritonSensorTime(timestamps[i]);

        CHECK_INT(next_time - time, ticks * SDL_US_TO_NS(32));
        time = next_time;
    }
    SDL_CloseGamepad(gamepad);
}

static void PlugTritonDongle(void)
{
    FakeHid_Plug(USB_VENDOR_VALVE, USB_PRODUCT_VALVE_STEAM_PROTEUS_DONGLE, 0, 0, 0);
    FakeHid_GetInfo()->interface_number = 2;
    FakeHid_SetFeatureWriter(AcceptFeatureReport);
}

static void SendTritonWirelessStatus(Uint8 state)
{
    const Uint8 report[2] = { ID_TRITON_WIRELESS_STATUS, state };

    SendReport(report, sizeof(report));
}

/* Updates the joysticks once and counts the reports that have turned the motors on and off */
static void CountTritonRumble(int *num_on, int *num_off)
{
    FakeHidWrite write;

    SDL_UpdateJoysticks();
    SDL_Delay(1);
    while (FakeHid_NextWrite(&write)) {
        const OutputReportMsg *msg = (const OutputReportMsg *)write.data;

        if (msg->report_id == ID_OUT_REPORT_HAPTIC_RUMBLE) {
            if (msg->payload.hapticRumble.left.speed || msg->payload.hapticRumble.right.speed) {
                ++*num_on;
            } else {
                ++*num_off;
            }
        }
    }
}

/* The driver repeats a rumble every 40 ms, because otherwise the controller stops */
static void CheckTritonRumble(bool expected)
{
    const Uint64 start = SDL_GetTicks();
    int num_on = 0, num_off = 0;

    if (expected) {
        while (num_on < 2 && SDL_GetTicks() < start + 5000) {
            CountTritonRumble(&num_on, &num_off);
        }
        CHECK(num_on >= 2);
    } else {
        while (SDL_GetTicks() < start + 200) {
            CountTritonRumble(&num_on, &num_off);
        }
        CHECK_INT(num_on, 0);
    }
}

static void triton_rumble_after_reconnect(void)
{
    SDL_Joystick *joystick;
    int i, num_on = 0, num_off = 0;

    PlugTritonDongle();
    InitJoysticks();
    SendTritonWirelessStatus(k_ETritonWirelessStateConnect);
    joystick = OpenJoystick();
    CHECK(SDL_RumbleJoystick(joystick, 0xffff, 0x8000, 60000));
    CheckTritonRumble(true);

    SendTritonWirelessStatus(k_ETritonWirelessStateDisconnect);
    CHECK(!SDL_JoystickConnected(joystick));
    SDL_CloseJoystick(joystick);
    SendTritonWirelessStatus(k_ETritonWirelessStateConnect);
    for (i = 0; i < 100; ++i) {
        CountTritonRumble(&num_on, &num_off);
    }

    /* Nobody has asked this one to rumble */
    joystick = OpenJoystick();
    CheckTritonRumble(false);

    CHECK(SDL_RumbleJoystick(joystick, 0, 0x8000, 60000));
    CheckTritonRumble(true);
    num_off = 0;
    CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
    for (i = 0; i < 5000 && num_off == 0; ++i) {
        CountTritonRumble(&num_on, &num_off);
    }
    CHECK(num_off > 0);
    CheckTritonRumble(false);
    SDL_CloseJoystick(joystick);
}

/* The A button and up on the D-pad are held while the joystick is closed and opened again */
static void CheckHeldWhileOpening(StateSender send_state, Uint32 buttons)
{
    int i;

    InitJoysticks();
    for (i = 0; i < 2; ++i) {
        SDL_Joystick *joystick = OpenJoystick();

        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        send_state(buttons, 0);
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_UP);
        send_state(0, 0);
        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
        send_state(buttons, 0);
        SDL_CloseJoystick(joystick);
    }
}

static void triton_held_while_opening(void)
{
    PlugTriton();
    CheckHeldWhileOpening(SendTritonState, 0x00002001);
}

static void deck_held_while_opening(void)
{
    PlugDeck();
    CheckHeldWhileOpening(SendDeckState, 0x00000180);
}

/* What SDL has told the dongle about pairing: -1 for nothing, or whether it's enabled */
static int dongle_pairing;

static int WriteDongleFeature(const Uint8 *data, int size)
{
    if (data[1] == ID_ENABLE_PAIRING) {
        /* The report number, the type, the length, whether to enable it and for how many seconds */
        CHECK_INT(data[2], 2);
        CHECK_INT(data[4] != 0, data[3]);
        dongle_pairing = data[3];
    }
    return size;
}

static void CheckDonglePairing(int expected)
{
    CHECK_INT(dongle_pairing, expected);
    dongle_pairing = -1;
}

static void steam_dongle_pairing(void)
{
    static const char *hint = "SDL_JOYSTICK_HIDAPI_STEAM_PAIRING_ENABLED";
    static const Uint8 paired[64] = { 1, 0, ID_CONTROLLER_WIRELESS, 1, 3 };
    int i;

    FakeHid_Plug(USB_VENDOR_VALVE, USB_PRODUCT_VALVE_STEAM_CONTROLLER_DONGLE, 0, 0, 0);
    FakeHid_GetInfo()->interface_number = 1;
    FakeHid_SetFeatureWriter(WriteDongleFeature);
    dongle_pairing = -1;

    /* First without a controller, then a controller connects while pairing is enabled */
    for (i = 0; i < 2; ++i) {
        InitJoysticks();
        CheckDonglePairing(-1);

        SDL_SetHint(hint, "1");
        CheckDonglePairing(1);
        if (i > 0) {
            SendReport(paired, sizeof(paired));
            CHECK(FindJoystick() != 0);
        }
        SDL_SetHint(hint, "0");
        CheckDonglePairing(0);
        if (i > 0) {
            /* There is no need for pairing while a controller is connected */
            SDL_SetHint(hint, "1");
            CheckDonglePairing(-1);
            SDL_SetHint(hint, "0");
        }
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        CheckDonglePairing(-1);
    }

    /* The same, but the application quits without disabling it */
    for (i = 0; i < 2; ++i) {
        InitJoysticks();
        SDL_SetHint(hint, "1");
        CheckDonglePairing(1);
        SendReport(paired, sizeof(paired));
        CHECK(FindJoystick() != 0);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        CheckDonglePairing(0);
        SDL_ResetHint(hint);
    }
}

/* Whether the HIDAPI drivers have a device, perhaps one that isn't ready yet. Then it's hidden from the other drivers. */
static bool IsHandledByHIDAPI(void)
{
    SDL_JoystickDevice *device;
    bool result = false;

    SDL_LockJoysticks();
    device = SDL_HIDAPI_JoystickDriver.QueryDevices();
    while (device) {
        SDL_JoystickDevice *next = device->next;

        if (device->path && SDL_strcmp(device->path, FAKEHID_PATH) == 0) {
            result = true;
        }
        SDL_DestroyJoystickDevice(device);
        device = next;
    }
    SDL_UnlockJoysticks();
    return result;
}

static void triton_other_vendor(void)
{
    static const Uint16 vendors[] = { USB_VENDOR_VALVE, 0x1234 };
    static const Uint16 products[] = { USB_PRODUCT_VALVE_STEAM_PROTEUS_DONGLE, USB_PRODUCT_VALVE_STEAM_NEREID_DONGLE };
    int vendor, product;

    for (vendor = 0; vendor < 2; ++vendor) {
        for (product = 0; product < 2; ++product) {
            const bool valve = (vendors[vendor] == USB_VENDOR_VALVE);

            FakeHid_Plug(vendors[vendor], products[product], 0, 0, 0);
            FakeHid_GetInfo()->interface_number = 2;
            FakeHid_GetInfo()->usage_page = USB_USAGEPAGE_GENERIC_DESKTOP;
            FakeHid_GetInfo()->usage = USB_USAGE_GENERIC_GAMEPAD;
            FakeHid_SetFeatureWriter(AcceptFeatureReport);
            InitJoysticks();
            CHECK_INT(IsHandledByHIDAPI(), valve);

            if (valve) {
                CHECK(!FindJoystick());
                SendTritonWirelessStatus(k_ETritonWirelessStateConnect);
                CHECK(FindJoystick() != 0);
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
    }

    /* There are no controllers at the other interfaces of a dongle */
    FakeHid_Plug(USB_VENDOR_VALVE, USB_PRODUCT_VALVE_STEAM_PROTEUS_DONGLE, 0, 0, 0);
    FakeHid_GetInfo()->interface_number = 1;
    InitJoysticks();
    CHECK(!IsHandledByHIDAPI());
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_blocks;

static void *SDLCALL CountedMalloc(size_t size)
{
    void *mem = real_malloc(size);

    SDL_AddAtomicInt(&num_blocks, mem ? 1 : 0);
    return mem;
}

static void *SDLCALL CountedCalloc(size_t nmemb, size_t size)
{
    void *mem = real_calloc(nmemb, size);

    SDL_AddAtomicInt(&num_blocks, mem ? 1 : 0);
    return mem;
}

static void *SDLCALL CountedRealloc(void *mem, size_t size)
{
    void *result = real_realloc(mem, size);

    SDL_AddAtomicInt(&num_blocks, (!mem && result) ? 1 : 0);
    return result;
}

static void SDLCALL CountedFree(void *mem)
{
    SDL_AddAtomicInt(&num_blocks, mem ? -1 : 0);
    real_free(mem);
}

static void hori_serial_leak(void)
{
    static const Uint16 products[] = { USB_PRODUCT_HORI_STEAM_CONTROLLER, USB_PRODUCT_HORI_STEAM_CONTROLLER_BT };
    int product;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(CountedMalloc, CountedCalloc, CountedRealloc, CountedFree));

    for (product = 0; product < 2; ++product) {
        const bool bluetooth = (products[product] == USB_PRODUCT_HORI_STEAM_CONTROLLER_BT);
        Uint8 report[64];
        int round, before = 0;

        FakeHid_Plug(USB_VENDOR_HORI, products[product], 0, 0, 0);
        FakeHid_GetInfo()->bus_type = bluetooth ? SDL_HID_API_BUS_BLUETOOTH : SDL_HID_API_BUS_USB;
        FakeHid_GetInfo()->serial_number = L"device serial";
        SDL_memcpy(report, hori_report, sizeof(report));
        report[0] = bluetooth ? 0x00 : 0x07;

        for (round = 0; round < 8; ++round) {
            SDL_Joystick *joystick;
            const char *serial;

            InitJoysticks();
            joystick = OpenJoystick();
            SendReport(report, sizeof(report));
            serial = SDL_GetJoystickSerial(joystick);
            CHECK(serial && SDL_strcmp(serial, bluetooth ? "device serial" : HORI_SERIAL) == 0);
            SDL_CloseJoystick(joystick);
            SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);

            /* What stays allocated after the first rounds isn't a leak */
            if (round == 3) {
                before = SDL_GetAtomicInt(&num_blocks);
            }
        }
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), before);
    }
}

static void hori_serial_after_reopening(void)
{
    /* The controller may also have another serial number in its USB descriptor */
    static wchar_t *usb_serials[] = { NULL, L"device serial" };
    int i, round;

    for (i = 0; i < (int)SDL_arraysize(usb_serials); ++i) {
        FakeHid_Plug(USB_VENDOR_HORI, USB_PRODUCT_HORI_STEAM_CONTROLLER, 0, 0, 0);
        FakeHid_GetInfo()->serial_number = usb_serials[i];
        InitJoysticks();

        for (round = 0; round < 3; ++round) {
            SDL_Joystick *joystick = OpenJoystick();
            const char *serial;

            SendReport(hori_report, sizeof(hori_report));
            serial = SDL_GetJoystickSerial(joystick);
            CHECK(serial && SDL_strcmp(serial, HORI_SERIAL) == 0);
            SDL_CloseJoystick(joystick);
        }
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

static void CheckBattery(SDL_Joystick *joystick, SDL_PowerState expected_state, int expected_percent)
{
    int percent = -2;

    CHECK_INT(SDL_GetJoystickPowerInfo(joystick, &percent), expected_state);
    CHECK_INT(percent, expected_percent);
}

static void hori_battery_range(void)
{
    Uint8 report[64];
    SDL_Joystick *joystick;
    int level;

    FakeHid_Plug(USB_VENDOR_HORI, USB_PRODUCT_HORI_STEAM_CONTROLLER, 0, 0, 0);
    InitJoysticks();
    joystick = OpenJoystick();

    SDL_memcpy(report, hori_report, sizeof(report));
    for (level = 1; level < 16; ++level) {
        report[24] = 0x10 | level;
        SendReport(report, sizeof(report));
        CheckBattery(joystick, SDL_POWERSTATE_CHARGING, SDL_min(level * 10, 100));
    }
    SDL_CloseJoystick(joystick);
}

static void triton_battery_range(void)
{
    static const Uint8 levels[] = { 0, 1, 57, 99, 100, 101, 255 };
    SDL_Joystick *joystick;
    int i;

    PlugTriton();
    InitJoysticks();
    joystick = OpenJoystick();

    for (i = 0; i < (int)SDL_arraysize(levels); ++i) {
        Uint8 report[1 + sizeof(TritonBatteryStatus_t)] = { ID_TRITON_BATTERY_STATUS, k_EChargeStateDischarging, levels[i] };

        SendReport(report, sizeof(report));
        CheckBattery(joystick, SDL_POWERSTATE_ON_BATTERY, SDL_min(levels[i], 100));
    }
    SDL_CloseJoystick(joystick);
}

static void hori_first_report(void)
{
    /* Up on the D-pad is 0, and so is an empty battery */
    static const Uint8 dpad[] = { 0x00, 0x10, 0x04, 0x0f, 0xff };
    static const Uint8 hats[] = { SDL_HAT_UP, SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_CENTERED, SDL_HAT_CENTERED };
    Uint8 report[64];
    int i;

    FakeHid_Plug(USB_VENDOR_HORI, USB_PRODUCT_HORI_STEAM_CONTROLLER_BT, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    InitJoysticks();

    SDL_memcpy(report, hori_report, sizeof(report));
    report[0] = 0x00;
    for (i = 0; i < (int)SDL_arraysize(dpad); ++i) {
        SDL_Joystick *joystick = OpenJoystick();

        report[5] = dpad[i];
        report[24] = (Uint8)i;
        SendReport(report, sizeof(report));
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), hats[i]);
        CHECK_INT(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH), (dpad[i] & 0x10) != 0);
        CHECK_INT(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_WEST), (dpad[i] & 0x80) != 0);
        CheckBattery(joystick, SDL_POWERSTATE_ON_BATTERY, i * 10);
        SDL_CloseJoystick(joystick);
    }
}

/* The SDL_calloc() that fails, 1 is the next one and 0 is none */
static int failing_calloc;

static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    return (failing_calloc > 0 && --failing_calloc == 0) ? NULL : real_calloc(nmemb, size);
}

/* Each SDL_calloc() fails once while the driver sets up a dongle */
static void steam_dongle_no_memory(void)
{
    static const Uint8 connected[64] = { 1, 0, ID_CONTROLLER_WIRELESS, 1, 2 };
    int i;
    bool failed;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(real_malloc, FailingCalloc, real_realloc, real_free));

    FakeHid_Plug(USB_VENDOR_VALVE, USB_PRODUCT_VALVE_STEAM_CONTROLLER_DONGLE, 0, 0, 0);
    FakeHid_GetInfo()->interface_number = 1;
    FakeHid_SetFeatureWriter(AcceptFeatureReport);
    InitJoysticks();

    for (i = 1; ; ++i) {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_UpdateJoysticks();
        CHECK(!IsHandledByHIDAPI());

        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
        failing_calloc = i;
        SDL_UpdateJoysticks();
        failed = (failing_calloc == 0);
        failing_calloc = 0;
        if (!failed) {
            break;
        }
    }

    /* At least the one for the driver has failed */
    CHECK(i > 1);

    /* The dongle works when there is memory again */
    SendReport(connected, sizeof(connected));
    CHECK(FindJoystick() != 0);
}

static const RegressionCase cases[] = {
    { "steam_ble_endless_answer", steam_ble_endless_answer },
    { "steam_attributes_length", steam_attributes_length },
    { "hori_short_reports", hori_short_reports },
    { "triton_stick_range", triton_stick_range },
    { "deck_stick_range", deck_stick_range },
    { "triton_sensor_timestamps", triton_sensor_timestamps },
    { "triton_rumble_after_reconnect", triton_rumble_after_reconnect },
    { "triton_held_while_opening", triton_held_while_opening },
    { "deck_held_while_opening", deck_held_while_opening },
    { "steam_dongle_pairing", steam_dongle_pairing },
    { "triton_other_vendor", triton_other_vendor },
    { "hori_serial_leak", hori_serial_leak },
    { "hori_serial_after_reopening", hori_serial_after_reopening },
    { "hori_battery_range", hori_battery_range },
    { "triton_battery_range", triton_battery_range },
    { "hori_first_report", hori_first_report },
    { "steam_dongle_no_memory", steam_dongle_no_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
