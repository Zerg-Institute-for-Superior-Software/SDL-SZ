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
#include "joystick/SDL_joystick_c.h"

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

static Uint8 flydigi_device_id = 128;
static Uint8 flydigi_battery;

/* Answers like an Apex 5 or 6 controller that lets other applications use it */
static void AnswerFlydigi(const Uint8 *data, int size)
{
    Uint8 answer[32] = { 0x5a, 0xa5 };

    if (size < 4 || data[1] != 0x5a || data[2] != 0xa5) {
        return;
    }
    answer[2] = data[3];
    switch (data[3]) {
    case 0x01: /* Which controller it is, wired, the battery, and its firmware */
        answer[5] = flydigi_device_id;
        answer[6] = 1;
        answer[11] = flydigi_battery;
        answer[15] = 0x71;
        break;
    case 0x07: /* Which protocol it uses */
        break;
    case 0x10: /* Whether it's available */
        answer[9] = 1;
        break;
    default:
        return;
    }
    FakeHid_QueuePacket(answer, sizeof(answer));
}

/* Gets the values of the last rumble that SDL has written, if there was a new one */
static void ReadFlydigiRumble(int *low_frequency, int *high_frequency)
{
    FakeHidWrite write;

    while (FakeHid_NextWrite(&write)) {
        if (write.data[1] == 0x5a && write.data[2] == 0xa5 && write.data[3] == 0x12) {
            *low_frequency = write.data[5];
            *high_frequency = write.data[6];
        }
    }
}

static void WaitForFlydigiRumble(int low_frequency, int high_frequency)
{
    int i, low = -1, high = -1;

    for (i = 0; i < 2000 && (low != low_frequency || high != high_frequency); ++i) {
        ReadFlydigiRumble(&low, &high);
        SDL_UpdateJoysticks();
        SDL_Delay(1);
    }
    CHECK_INT(low, low_frequency);
    CHECK_INT(high, high_frequency);
}

static void flydigi_stop_rumble_on_close(void)
{
    SDL_Joystick *joystick;
    Uint64 start;
    int i, low = -1, high = -1;

    FakeHid_Plug(0x37d7, 0x2501, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerFlydigi);
    InitJoysticks();
    joystick = OpenJoystick();

    for (i = 0; i < 3; ++i) {
        CHECK(SDL_RumbleJoystick(joystick, 0xffff, 0x8000, 0xffff));
        WaitForFlydigiRumble(0xff, 0x80);

        if (i == 0) {
            /* The driver doesn't send these now, because it has just sent something */
            CHECK(SDL_RumbleJoystick(joystick, 0x4000, 0x4000, 0xffff));
            CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
        } else if (i == 1) {
            /* That time is over */
            SDL_Delay(60);
            CHECK(SDL_RumbleJoystick(joystick, 0, 0, 0));
        }

        /* Opening it again must not start with the old rumble */
        SDL_CloseJoystick(joystick);
        joystick = OpenJoystick();
        WaitForFlydigiRumble(0, 0);
    }

    /* Nothing is written after quitting, and the controller only gets a rumble every 50 ms */
    start = SDL_GetTicks();
    CHECK(SDL_RumbleJoystick(joystick, 0xffff, 0x8000, 0xffff));
    WaitForFlydigiRumble(0xff, 0x80);
    SDL_CloseJoystick(joystick);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    CHECK(SDL_GetTicks() - start >= 50);
    ReadFlydigiRumble(&low, &high);
    CHECK_INT(low, 0);
    CHECK_INT(high, 0);
}

static void lg4ff_first_report_after_open(void)
{
    /* The D-pad up, the first button pressed, the wheel at the right end and the first pedal all the way down */
    static const Uint8 held[12] = { 0x10, 0, 0, 0, 0xff, 0xff, 0x00, 0xff, 0xff };
    static const Uint8 idle[12] = { 0x08, 0, 0, 0, 0x00, 0x80, 0xff, 0xff, 0xff };
    int i;

    FakeHid_Plug(0x046d, 0xc24f, 0, 0, 0);
    FakeHid_GetInfo()->release_number = 0x1350;
    InitJoysticks();

    for (i = 0; i < 2; ++i) {
        SDL_Joystick *joystick = OpenJoystick();

        SendReport(held, sizeof(held));
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_UP);
        CHECK(SDL_GetJoystickButton(joystick, 0));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 32767);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), -32768);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 32767);

        SendReport(idle, sizeof(idle));
        CHECK_INT(SDL_GetJoystickHat(joystick, 0), SDL_HAT_CENTERED);
        CHECK(!SDL_GetJoystickButton(joystick, 0));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), 32767);

        SendReport(held, sizeof(held));
        SDL_CloseJoystick(joystick);
    }
}

static void lg4ff_driving_force_ex_axis(void)
{
    /* The D-pad released, then the four axes in the middle */
    Uint8 report[27] = { 0, 0, 0x08, 0x80, 0x80, 0x80, 0x80 };
    SDL_Joystick *joystick;

    FakeHid_Plug(0x046d, 0xc294, 0, 0, 0);
    FakeHid_GetInfo()->release_number = 0x0001;
    InitJoysticks();
    joystick = OpenJoystick();

    SendReport(report, sizeof(report));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), 128);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 128);

    report[6] = 0xff;
    SendReport(report, sizeof(report));
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), 128);
    CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 32767);
}

static void gamesir_first_report(void)
{
    /* The A button, both sticks and the right trigger are held */
    static const Uint8 held[64] = { 0xa1, 0xc8, 0x01, 0, 0, 0, 0x7f, 0xff, 0x80, 0x00, 0x80, 0x00, 0x40, 0x00, 0x00, 0xff };
    static const Uint8 idle[64] = { 0xa1, 0xc8 };
    int i;

    FakeHid_Plug(0x3537, 0x10b8, 0, 0, 0);
    InitJoysticks();

    for (i = 0; i < 2; ++i) {
        SDL_Joystick *joystick = OpenJoystick();

        SendReport(held, sizeof(held));
        SendReport(held, sizeof(held));
        CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 32767);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY), 32767);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), -32768);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), -16384);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER), -32768);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 32767);

        SendReport(idle, sizeof(idle));
        CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), 0);
        CHECK_INT(SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), -32768);
        SDL_CloseJoystick(joystick);
    }
}

/* The feature report of a Sony controller with the calibration of its sensors */
static Uint8 calibration[41];
static int num_empty_calibrations;

static int ReadCalibration(Uint8 *data, int size)
{
    if (data[0] != calibration[0] || size < (int)sizeof(calibration)) {
        return -1;
    }
    SDL_memset(&data[1], 0, size - 1);
    if (num_empty_calibrations > 0) {
        --num_empty_calibrations;
    } else {
        SDL_memcpy(data, calibration, sizeof(calibration));
    }
    return sizeof(calibration);
}

/* Sets the values that the gyroscope reports when it turns with 540 degrees per second in both directions,
 * and says that 1 g is 8192 for the accelerometer. */
static void SetCalibration(Uint8 report_id, Sint16 speed, Sint16 pitch, Sint16 yaw, Sint16 roll)
{
    Sint16 values[17] = { 0 };
    int i;

    values[3] = pitch;
    values[4] = -pitch;
    values[5] = yaw;
    values[6] = -yaw;
    values[7] = roll;
    values[8] = -roll;
    values[9] = speed;
    values[10] = speed;
    for (i = 11; i < 17; i += 2) {
        values[i] = 8192;
        values[i + 1] = -8192;
    }

    calibration[0] = report_id;
    for (i = 0; i < (int)SDL_arraysize(values); ++i) {
        calibration[1 + i * 2] = (Uint8)(values[i] & 0xff);
        calibration[2 + i * 2] = (Uint8)((values[i] >> 8) & 0xff);
    }
}

/* Turns the sensors on, which loads the calibration, and returns the pitch in degrees per second */
static float ReadGyro(SDL_Gamepad *gamepad, const Uint8 *report, int size)
{
    float data[3] = { 0.0f, 0.0f, 0.0f };

    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    SendReport(report, size);
    CHECK(SDL_GetGamepadSensorData(gamepad, SDL_SENSOR_GYRO, data, 3));
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, false));
    return data[0] * 180.0f / SDL_PI_F;
}

static bool IsAbout(float value, float expected)
{
    const bool result = (SDL_fabsf(value - expected) < 0.1f);

    if (!result) {
        printf("%f instead of %f\n", value, expected);
    }
    return result;
}

static void ps4_empty_calibration(void)
{
    /* The sticks in the middle, the D-pad released, and 7000 for the pitch */
    static const Uint8 report[64] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0x08, 0, 0, 0, 0, 0, 0, 0, 0x58, 0x1b };
    SDL_Gamepad *gamepad;

    SetCalibration(0x02, 540, 7000, 7000, 7000);
    FakeHid_Plug(0x054c, 0x09cc, 0, 0, 0);
    FakeHid_SetFeatureReader(ReadCalibration);
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    REQUIRE(gamepad != NULL);

    /* After it has connected, the controller may need a moment until it has the calibration */
    num_empty_calibrations = 2;
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 540.0f));

    /* Without it, 16 is one degree per second */
    num_empty_calibrations = 1000;
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 437.5f));

    num_empty_calibrations = 0;
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 540.0f));

    SDL_CloseGamepad(gamepad);
}

static void ps5_empty_gyro_calibration(void)
{
    /* The sticks in the middle, the D-pad released, and 7000 for the pitch */
    static const Uint8 report[64] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0x08, 0, 0, 0, 0, 0, 0, 0, 0x58, 0x1b };
    SDL_Gamepad *gamepad;

    FakeHid_Plug(0x054c, 0x0ce6, 0, 0, 0);
    FakeHid_SetFeatureReader(ReadCalibration);
    FakeHid_QueuePacket(report, sizeof(report));
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    REQUIRE(gamepad != NULL);

    SetCalibration(0x05, 540, 7000, 7000, 7000);
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 540.0f));

    /* Without a calibration that makes sense, 16 is one degree per second */
    SetCalibration(0x05, 0, 0, 0, 0);
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 437.5f));
    SetCalibration(0x05, 540, 7000, 0, 7000);
    CHECK(IsAbout(ReadGyro(gamepad, report, sizeof(report)), 437.5f));

    SDL_CloseGamepad(gamepad);
}

static Uint8 sinput_features;

static void AnswerSInput(const Uint8 *data, int size)
{
    /* Reports every 1000 us, 8 g, 2000 degrees per second, which buttons there are, and a touchpad for two fingers */
    Uint8 answer[64] = { 0x02, 0x02, 1, 0, 0, 0x01, SDL_GAMEPAD_TYPE_STANDARD, 0, 0xe8, 0x03, 8, 0, 0xd0, 0x07, 0xff, 0x0f, 0x07, 0, 1, 2 };

    if (size >= 2 && data[0] == 0x03 && data[1] == 0x02) {
        answer[4] = sinput_features;
        FakeHid_QueuePacket(answer, sizeof(answer));
    }
}

static void sinput_extra_devices(void)
{
    const char *hint = SDL_HINT_JOYSTICK_HIDAPI_SINPUT_DEVICES;
    SDL_Joystick *joystick;

    FakeHid_Plug(0x1209, 0x7102, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerSInput);
    sinput_features = 0xf0;
    REQUIRE(SDL_SetHint(hint, "0x1209/0x7101,0x1209/0x7102"));
    InitJoysticks();
    CHECK(SDL_IsJoystickSInputController(0x2e8a, 0x10c6));
    CHECK(!SDL_IsJoystickSInputController(0x1209, 0x7103));
    joystick = OpenJoystick();
    CHECK_INT(SDL_GetNumJoystickAxes(joystick), 6);
    SDL_CloseJoystick(joystick);
    SDL_ResetHint(hint);
    CHECK(!SDL_IsJoystickSInputController(0x1209, 0x7102));
    CHECK(SDL_IsJoystickSInputController(0x2e8a, 0x10c6));
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

static void sinput_single_analog_trigger(void)
{
    /* Two sticks or only the left one, with the right, the left or both analog triggers */
    static const Uint8 features[] = { 0xb0, 0x70, 0xf0, 0x90, 0x50, 0xd0 };
    int i, pressed;

    FakeHid_Plug(0x2e8a, 0x10c6, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerSInput);

    for (i = 0; i < (int)SDL_arraysize(features); ++i) {
        SDL_Joystick *joystick;
        int num_axes;

        sinput_features = features[i];
        InitJoysticks();
        joystick = OpenJoystick();
        num_axes = SDL_GetNumJoystickAxes(joystick);
        CHECK_INT(num_axes, (features[i] & 0x20) ? 6 : 4);

        /* The axes of the triggers come after the ones of the sticks */
        for (pressed = 0; pressed < 4; ++pressed) {
            const bool left = (pressed & 1) != 0;
            const bool right = (pressed & 2) != 0;
            Uint8 report[64] = { 0x01 };

            report[15] = left ? 0xff : 0x00;
            report[16] = left ? 0x7f : 0x80;
            report[17] = right ? 0xff : 0x00;
            report[18] = right ? 0x7f : 0x80;
            SendReport(report, sizeof(report));
            CHECK_INT(SDL_GetJoystickAxis(joystick, num_axes - 3), 0);
            CHECK_INT(SDL_GetJoystickAxis(joystick, num_axes - 2), (left && (features[i] & 0x40)) ? 32767 : -32768);
            CHECK_INT(SDL_GetJoystickAxis(joystick, num_axes - 1), (right && (features[i] & 0x80)) ? 32767 : -32768);
        }
        SDL_CloseJoystick(joystick);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

static Uint8 ultimate3_motors;

static int ReadUltimate3Features(Uint8 *data, int size)
{
    if (data[0] != 0x30 || size < 5) {
        return -1;
    }
    SDL_memset(&data[1], 0, size - 1);
    data[3] = ultimate3_motors;
    data[4] = 1; /* It has sensors */
    return size;
}

static void ultimate3_trigger_rumble_property(void)
{
    int i;

    FakeHid_Plug(0x2dc8, 0x202f, 0, 0, 0);
    FakeHid_SetFeatureReader(ReadUltimate3Features);

    for (i = 0; i < 2; ++i) {
        SDL_Joystick *joystick;
        SDL_PropertiesID props;

        ultimate3_motors = i ? 0x03 : 0x01;
        InitJoysticks();
        joystick = OpenJoystick();
        props = SDL_GetJoystickProperties(joystick);
        CHECK(SDL_GetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false));
        CHECK_INT(SDL_GetBooleanProperty(props, SDL_PROP_JOYSTICK_CAP_TRIGGER_RUMBLE_BOOLEAN, false), i);
        CHECK_INT(SDL_RumbleJoystickTriggers(joystick, 0xffff, 0xffff, 100), i);
        SDL_CloseJoystick(joystick);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

/* Whether one button is pressed, the battery has 55 percent, and everything else is released */
static bool OnlyOneButtonIsPressed(SDL_Gamepad *gamepad)
{
    SDL_Joystick *joystick = SDL_GetGamepadJoystick(gamepad);
    float gyro[3] = { 1.0f, 1.0f, 1.0f };
    int i, percent = -1, num_buttons = 0;
    bool result = true;

    for (i = 0; i < SDL_GetNumJoystickButtons(joystick); ++i) {
        if (SDL_GetJoystickButton(joystick, i)) {
            ++num_buttons;
        }
    }
    if (num_buttons != 1) {
        printf("%d buttons\n", num_buttons);
        result = false;
    }
    if (SDL_GetJoystickHat(joystick, 0) != SDL_HAT_CENTERED) {
        printf("hat %d\n", SDL_GetJoystickHat(joystick, 0));
        result = false;
    }
    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
        if (SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)i) != 0) {
            printf("axis %d is %d\n", i, SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)i));
            result = false;
        }
    }
    if (SDL_GetGamepadPowerInfo(gamepad, &percent) != SDL_POWERSTATE_ON_BATTERY || percent != 55) {
        printf("battery %d, %d percent\n", (int)SDL_GetGamepadPowerInfo(gamepad, NULL), percent);
        result = false;
    }
    for (i = 0; i < SDL_GetNumGamepadTouchpads(gamepad); ++i) {
        int finger;

        for (finger = 0; finger < SDL_GetNumGamepadTouchpadFingers(gamepad, i); ++finger) {
            bool down = true;

            if (!SDL_GetGamepadTouchpadFinger(gamepad, i, finger, &down, NULL, NULL, NULL) || down) {
                printf("finger %d\n", finger);
                result = false;
            }
        }
    }
    if (!SDL_GetGamepadSensorData(gamepad, SDL_SENSOR_GYRO, gyro, 3) || gyro[0] != 0.0f || gyro[1] != 0.0f || gyro[2] != 0.0f) {
        printf("gyroscope %f %f %f\n", gyro[0], gyro[1], gyro[2]);
        result = false;
    }
    return result;
}

/* Sends a report for which OnlyOneButtonIsPressed() is true, and then the start of it with every size except for
 * the one that a different kind of report has. What a read leaves after the end of a report must not be used. */
static void CheckShortReports(const Uint8 *report, int report_size, int other_size)
{
    SDL_Gamepad *gamepad;
    int size;

    FakeHid_SetFiller(0xff);
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    REQUIRE(gamepad != NULL);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    SendReport(report, report_size);
    CHECK(OnlyOneButtonIsPressed(gamepad));
    for (size = 1; size < report_size; ++size) {
        if (size != other_size) {
            SendReport(report, size);
            if (!OnlyOneButtonIsPressed(gamepad)) {
                printf("after a report with %d bytes\n", size);
                CHECK(!"the rest of a short report was used");
                break;
            }
        }
    }
    CHECK(SDL_GamepadConnected(gamepad));

    SDL_CloseGamepad(gamepad);
}

/* Answers like a controller that has sensors with timestamps */
static int Read8BitDoFeatures(Uint8 *data, int size)
{
    SDL_memset(&data[1], 0, size - 1);
    data[13] = 0xaa;
    return size;
}

static void short_reports_8bitdo(void)
{
    /* The D-pad released, the sticks in the middle, the triggers released, and the A button pressed */
    Uint8 report[34] = { 0x04, 0x0f, 0x7f, 0x7f, 0x7f, 0x7f, 0, 0, 0x01 };

    report[14] = 55;
    FakeHid_Plug(0x2dc8, 0x6003, 0, 0, 0);
    FakeHid_SetFeatureReader(Read8BitDoFeatures);

    /* Old firmware has reports with 9 bytes */
    CheckShortReports(report, sizeof(report), 9);
}

static void short_reports_sinput(void)
{
    /* On battery, with the south button pressed and the triggers released */
    Uint8 report[64] = { 0x01, 4, 55, 0x02 };

    report[16] = 0x80;
    report[18] = 0x80;
    sinput_features = 0xfc;
    FakeHid_Plug(0x2e8a, 0x10c6, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerSInput);
    CheckShortReports(report, sizeof(report), 0);
}

static void short_reports_ps5(void)
{
    /* The sticks in the middle, the triggers released, the cross button pressed and the D-pad released */
    Uint8 report[64] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0x28 };
    /* The same as a Bluetooth controller reports it at first */
    static const Uint8 simple_report[10] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0x28 };
    SDL_Joystick *joystick;

    report[33] = 0x80; /* No fingers on the touchpad */
    report[37] = 0x80;
    report[53] = 0x05; /* The battery */
    FakeHid_Plug(0x054c, 0x0ce6, 0, 0, 0);
    CheckShortReports(report, sizeof(report), sizeof(simple_report));

    joystick = OpenJoystick();
    CHECK(!SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SendReport(simple_report, sizeof(simple_report));
    CHECK(SDL_GetJoystickButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH));
    SDL_CloseJoystick(joystick);
}

static void CheckBatteryLevel(SDL_Joystick *joystick, SDL_PowerState expected_state, int expected_percent)
{
    int percent = -2;

    CHECK_INT(SDL_GetJoystickPowerInfo(joystick, &percent), expected_state);
    CHECK_INT(percent, expected_percent);
}

static void battery_level_8bitdo(void)
{
    Uint8 report[34] = { 0x04, 0x0f, 0x7f, 0x7f, 0x7f, 0x7f };
    SDL_Joystick *joystick;

    FakeHid_Plug(0x2dc8, 0x6003, 0, 0, 0);
    FakeHid_SetFeatureReader(Read8BitDoFeatures);
    InitJoysticks();
    joystick = OpenJoystick();

    report[14] = 99;
    SendReport(report, sizeof(report));
    CheckBatteryLevel(joystick, SDL_POWERSTATE_ON_BATTERY, 99);
    report[14] = 101;
    SendReport(report, sizeof(report));
    CheckBatteryLevel(joystick, SDL_POWERSTATE_ON_BATTERY, 100);
    report[14] = 0x80 | 127;
    SendReport(report, sizeof(report));
    CheckBatteryLevel(joystick, SDL_POWERSTATE_CHARGING, 100);

    SDL_CloseJoystick(joystick);
}

static void flydigi_battery_level(void)
{
    /* An Apex 5 has 5 steps, and an Apex 6 has 10 */
    static const struct
    {
        Uint8 device_id, level;
        int percent;
    } levels[] = { { 128, 3, 60 }, { 128, 5, 100 }, { 128, 6, 100 }, { 128, 15, 100 }, { 149, 9, 90 }, { 149, 11, 100 } };
    int i;

    FakeHid_Plug(0x37d7, 0x2501, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerFlydigi);

    for (i = 0; i < (int)SDL_arraysize(levels); ++i) {
        SDL_Joystick *joystick;

        flydigi_device_id = levels[i].device_id;
        InitJoysticks();
        joystick = OpenJoystick();

        /* SDL asks for the level after it has opened the controller */
        flydigi_battery = levels[i].level;
        SDL_UpdateJoysticks();
        SDL_UpdateJoysticks();
        CheckBatteryLevel(joystick, SDL_POWERSTATE_ON_BATTERY, levels[i].percent);

        SDL_CloseJoystick(joystick);
        joystick = OpenJoystick();
        flydigi_battery = 0x10 | levels[i].level;
        SDL_UpdateJoysticks();
        SDL_UpdateJoysticks();
        CheckBatteryLevel(joystick, SDL_POWERSTATE_CHARGING, levels[i].percent);

        SDL_CloseJoystick(joystick);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

typedef struct HintChange
{
    const char *name;
    const char *value;
    SDL_Semaphore *done;
} HintChange;

static int SDLCALL ChangeHint(void *userdata)
{
    HintChange *change = (HintChange *)userdata;

    SDL_SetHint(change->name, change->value);
    SDL_SignalSemaphore(change->done);
    return 0;
}

/* Sets a hint on another thread while this one has locked the joysticks, like SDL_OpenJoystick() does.
 * That would wait for the hints then, so changing a hint must not wait for the joysticks. */
static void SetHintWhileJoysticksAreLocked(const char *name, const char *value)
{
    HintChange change;
    SDL_Thread *thread;

    change.name = name;
    change.value = value;
    change.done = SDL_CreateSemaphore(0);

    SDL_LockJoysticks();
    thread = SDL_CreateThread(ChangeHint, "ChangeHint", &change);
    REQUIRE(thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(change.done, 2000));
    SDL_UnlockJoysticks();

    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(change.done);
}

/* The sticks in the middle and the D-pad released, like Sony's Bluetooth controllers report it at first */
static const Uint8 sony_simple_report[10] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0x08 };

static SDL_Gamepad *OpenSonyBluetoothGamepad(Uint16 product_id)
{
    SDL_Gamepad *gamepad;

    FakeHid_Plug(0x054c, product_id, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    InitJoysticks();
    gamepad = SDL_OpenGamepad(FindJoystick());
    REQUIRE(gamepad != NULL);
    return gamepad;
}

static void ps4_report_interval_hint(void)
{
    static const char *hints[3] = { "1", "2", NULL };
    static const int intervals[3] = { 1, 2, 4 };
    SDL_Gamepad *gamepad = OpenSonyBluetoothGamepad(0x09cc);
    int i;

    CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_GYRO), 250);

    for (i = 0; i < (int)SDL_arraysize(hints); ++i) {
        FakeHidWrite write;
        int written = 0, tries;

        SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_PS4_REPORT_INTERVAL, hints[i]);
        SendReport(sony_simple_report, sizeof(sony_simple_report));
        CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_GYRO), 1000 / intervals[i]);
        CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_ACCEL), 1000 / intervals[i]);

        /* The controller gets it too */
        for (tries = 0; tries < 2000 && written != intervals[i]; ++tries) {
            while (FakeHid_NextWrite(&write)) {
                CHECK_INT(write.data[0], 0x11);
                written = write.data[1] & 0x3f;
            }
            SDL_Delay(1);
        }
        CHECK_INT(written, intervals[i]);
    }

    SDL_CloseGamepad(gamepad);
}

static void CheckEnhancedReportsHint(Uint16 product_id)
{
    SDL_Gamepad *gamepad;
    FakeHidWrite write;
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    gamepad = OpenSonyBluetoothGamepad(product_id);
    CHECK(!SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    CHECK(!SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false));

    /* No other thread may change the joystick while this one has locked it */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "auto");
    CHECK(!SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    SDL_UnlockJoysticks();

    SendReport(sony_simple_report, sizeof(sony_simple_report));
    CHECK(SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    CHECK(SDL_GamepadHasSensor(gamepad, SDL_SENSOR_ACCEL));
    CHECK_INT(SDL_GetNumGamepadTouchpads(gamepad), 1);
    CHECK(SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false));
    CHECK(!FakeHid_NextWrite(&write));

    /* This changes the mode of the controller */
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    SendReport(sony_simple_report, sizeof(sony_simple_report));
    for (i = 0; i < 2000 && !FakeHid_NextWrite(&write); ++i) {
        SDL_Delay(1);
    }
    CHECK(i < 2000);

    SDL_CloseGamepad(gamepad);
}

static void ps4_enhanced_reports_hint(void)
{
    CheckEnhancedReportsHint(0x09cc);
}

static void ps5_enhanced_reports_hint(void)
{
    CheckEnhancedReportsHint(0x0ce6);
}

static SDL_AtomicInt ps5_player_leds;
static SDL_AtomicInt ps5_red;

/* Remembers the LEDs that a PS5 controller gets over USB */
static void ReadPS5LEDs(const Uint8 *data, int size)
{
    if (size == 48 && data[0] == 0x02) {
        if (data[2] & 0x10) {
            SDL_SetAtomicInt(&ps5_player_leds, data[44]);
        }
        if (data[2] & 0x04) {
            SDL_SetAtomicInt(&ps5_red, data[45]);
        }
    }
}

/* Waits until the rumble thread has written the value */
static bool WaitForValue(SDL_AtomicInt *value, int expected)
{
    int i;

    for (i = 0; i < 2000 && SDL_GetAtomicInt(value) != expected; ++i) {
        SDL_Delay(1);
    }
    return SDL_GetAtomicInt(value) == expected;
}

static void ps5_player_led_hint(void)
{
    SDL_Joystick *joystick;

    FakeHid_Plug(0x054c, 0x0ce6, 0, 0, 0);
    FakeHid_SetWriteHook(ReadPS5LEDs);
    InitJoysticks();
    joystick = OpenJoystick();
    CHECK(SDL_SetJoystickPlayerIndex(joystick, 0));
    CHECK(WaitForValue(&ps5_player_leds, 0x24));

    /* Only the thread that has locked the joysticks may use the controller */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_PS5_PLAYER_LED, "0");
    CHECK(SDL_SetJoystickLED(joystick, 0x11, 0x12, 0x13));
    CHECK(WaitForValue(&ps5_red, 0x11));
    CHECK_INT(SDL_GetAtomicInt(&ps5_player_leds), 0x24);
    SDL_UnlockJoysticks();

    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&ps5_player_leds, 0));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_PS5_PLAYER_LED, "1");
    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&ps5_player_leds, 0x24));

    SDL_CloseJoystick(joystick);
}

/* Without another thread in the way, a new hint doesn't need an update */
static void CheckEnhancedReportsWithoutUpdate(Uint16 product_id)
{
    SDL_Gamepad *gamepad;

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    gamepad = OpenSonyBluetoothGamepad(product_id);
    CHECK(!SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    if (product_id == 0x09cc) {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_REPORT_INTERVAL, "1");
        CHECK_INT(SDL_GetGamepadSensorDataRate(gamepad, SDL_SENSOR_GYRO), 1000);
    }

    SDL_CloseGamepad(gamepad);
}

static void ps4_hints_without_update(void)
{
    CheckEnhancedReportsWithoutUpdate(0x09cc);
}

static void ps5_hints_without_update(void)
{
    CheckEnhancedReportsWithoutUpdate(0x0ce6);
}

static void ps5_player_led_hint_before_closing(void)
{
    SDL_Joystick *joystick;

    FakeHid_Plug(0x054c, 0x0ce6, 0, 0, 0);
    FakeHid_SetWriteHook(ReadPS5LEDs);
    InitJoysticks();
    joystick = OpenJoystick();
    CHECK(SDL_SetJoystickPlayerIndex(joystick, 0));
    CHECK(WaitForValue(&ps5_player_leds, 0x24));

    /* For example a game that leaves the controller dark when it quits */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_PLAYER_LED, "0");
    SDL_CloseJoystick(joystick);
    CHECK(WaitForValue(&ps5_player_leds, 0));
}

static SDL_AtomicInt xbox360_led;

/* Remembers the state of the ring of light, which is 0 if it's off and 6 to 9 for a player */
static void ReadXbox360LED(const Uint8 *data, int size)
{
    if (size == 3 && data[0] == 0x01 && data[1] == 0x03) {
        SDL_SetAtomicInt(&xbox360_led, data[2]);
    } else if (size == 12 && data[0] == 0x00 && data[2] == 0x08) { /* The wireless receiver */
        SDL_SetAtomicInt(&xbox360_led, data[3] - 0x40);
    }
}

static bool HasPlayerLED(SDL_Joystick *joystick)
{
    return SDL_GetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_PLAYER_LED_BOOLEAN, false);
}

static void CheckXbox360PlayerLEDHint(void)
{
    SDL_Joystick *joystick = OpenJoystick();

    CHECK(SDL_SetJoystickPlayerIndex(joystick, 1));
    CHECK_INT(SDL_GetAtomicInt(&xbox360_led), 7);
    CHECK(HasPlayerLED(joystick));

    /* Only the thread that has locked the joysticks may use the controller */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_XBOX_360_PLAYER_LED, "0");
    CHECK_INT(SDL_GetAtomicInt(&xbox360_led), 7);
    CHECK(HasPlayerLED(joystick));
    SDL_UnlockJoysticks();

    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetAtomicInt(&xbox360_led), 0);
    CHECK(!HasPlayerLED(joystick));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_XBOX_360_PLAYER_LED, "1");
    SDL_UpdateJoysticks();
    CHECK_INT(SDL_GetAtomicInt(&xbox360_led), 7);
    CHECK(HasPlayerLED(joystick));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX_360_PLAYER_LED, "0");
    CHECK_INT(SDL_GetAtomicInt(&xbox360_led), 0);
    CHECK(!HasPlayerLED(joystick));

    SDL_CloseJoystick(joystick);
}

static void xbox360_player_led_hint(void)
{
    FakeHid_Plug(0x045e, 0x028e, 0xff, 93, 1);
    FakeHid_SetWriteHook(ReadXbox360LED);
    InitJoysticks();
    CheckXbox360PlayerLEDHint();
}

static void xbox360w_player_led_hint(void)
{
    static const Uint8 connected[2] = { 0x08, 0x80 };

    FakeHid_Plug(0x045e, 0x0719, 0xff, 93, 129);
    FakeHid_SetWriteHook(ReadXbox360LED);
    InitJoysticks();
    SendReport(connected, sizeof(connected));
    CheckXbox360PlayerLEDHint();
}

static void xbox360_rejects_bluetooth(void)
{
    /* Linux xpadneo exposes Bluetooth Xbox Series/Elite pads as 045e:028e on BUS_BLUETOOTH.
       The Xbox 360 HIDAPI driver must reject Bluetooth devices so evdev handles them instead. */
    FakeHid_Plug(0x045e, 0x028e, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_BLUETOOTH;
    InitJoysticks();
    CHECK_INT((int)FindJoystick(), 0);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);

    /* Wired USB Xbox 360 (045e:028e) must still be claimed normally. */
    FakeHid_Plug(0x045e, 0x028e, 0, 0, 0);
    FakeHid_GetInfo()->bus_type = SDL_HID_API_BUS_USB;
    InitJoysticks();
    CHECK(FindJoystick() != 0);
}

static SDL_AtomicInt flydigi_allow_replies;

static void AnswerFlydigiDeferred(const Uint8 *data, int size)
{
    if (!SDL_GetAtomicInt(&flydigi_allow_replies)) {
        return;
    }
    AnswerFlydigi(data, size);
}

/* Flydigi V2 dongles can enumerate before the controller wakes up and replies;
 * SDL must keep the device alive and complete deferred identification once replies arrive (PR #17053). */
static void flydigi_v2_deferred_identity(void)
{
    SDL_JoystickID id = 0;
    int i;

    SDL_SetAtomicInt(&flydigi_allow_replies, 0);
    FakeHid_Plug(0x37d7, 0x2501, 0, 0, 0);
    FakeHid_SetWriteHook(AnswerFlydigiDeferred);
    InitJoysticks();

    /* Dongle is present, but controller hasn't answered yet -> no joystick yet */
    CHECK_INT((int)FindJoystick(), 0);

    /* Now the controller wakes up and answers subsequent architecture/info/status probes */
    SDL_SetAtomicInt(&flydigi_allow_replies, 1);
    for (i = 0; i < 40 && !id; ++i) {
        SDL_UpdateJoysticks();
        id = FindJoystick();
        if (!id) {
            SDL_Delay(50);
        }
    }
    CHECK(id != 0);
}

static const RegressionCase cases[] = {
    { "ps5_short_bluetooth_report", ps5_short_bluetooth_report },
    { "ps4_rumble_and_led_usb", ps4_rumble_and_led_usb },
    { "ps4_rumble_and_led_bluetooth", ps4_rumble_and_led_bluetooth },
    { "flydigi_stop_rumble_on_close", flydigi_stop_rumble_on_close },
    { "flydigi_v2_deferred_identity", flydigi_v2_deferred_identity },
    { "lg4ff_first_report_after_open", lg4ff_first_report_after_open },
    { "lg4ff_driving_force_ex_axis", lg4ff_driving_force_ex_axis },
    { "gamesir_first_report", gamesir_first_report },
    { "ps4_empty_calibration", ps4_empty_calibration },
    { "ps5_empty_gyro_calibration", ps5_empty_gyro_calibration },
    { "sinput_extra_devices", sinput_extra_devices },
    { "sinput_single_analog_trigger", sinput_single_analog_trigger },
    { "ultimate3_trigger_rumble_property", ultimate3_trigger_rumble_property },
    { "8bitdo_short_reports", short_reports_8bitdo },
    { "sinput_short_reports", short_reports_sinput },
    { "ps5_short_reports", short_reports_ps5 },
    { "8bitdo_battery_level", battery_level_8bitdo },
    { "flydigi_battery_level", flydigi_battery_level },
    { "ps4_report_interval_hint", ps4_report_interval_hint },
    { "ps4_enhanced_reports_hint", ps4_enhanced_reports_hint },
    { "ps5_enhanced_reports_hint", ps5_enhanced_reports_hint },
    { "ps5_player_led_hint", ps5_player_led_hint },
    { "xbox360_player_led_hint", xbox360_player_led_hint },
    { "xbox360w_player_led_hint", xbox360w_player_led_hint },
    { "ps4_hints_without_update", ps4_hints_without_update },
    { "ps5_hints_without_update", ps5_hints_without_update },
    { "ps5_player_led_hint_before_closing", ps5_player_led_hint_before_closing },
    { "xbox360_rejects_bluetooth", xbox360_rejects_bluetooth },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);

    SDL_Quit();
    return result;
}
