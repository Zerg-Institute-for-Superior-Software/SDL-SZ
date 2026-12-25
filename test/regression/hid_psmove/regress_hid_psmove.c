/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

/* White-box wire-layout, bounds, sensor-math, battery, and effects-throttling regression tests for PS Move HIDAPI driver */

#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI
#include "joystick/hidapi/SDL_hidapijoystick_c.h"
#include "joystick/hidapi/SDL_hidapi_rumble.h"
#endif

#ifdef SDL_JOYSTICK_HIDAPI_PSMOVE

static Uint64 fake_ticks_ns = 1000000000ULL;

static int recorded_button_calls;
static bool recorded_buttons[16];
static int recorded_axis_calls;
static Sint16 recorded_axis_value;
static int recorded_accel_calls;
static float recorded_accel[3];
static int recorded_gyro_calls;
static float recorded_gyro[3];
static int recorded_power_calls;
static SDL_PowerState recorded_power_state;
static int recorded_power_percent;
static int recorded_rumble_calls;
static Uint8 recorded_rumble_pkt[16];
static int recorded_rumble_size;

static void ResetRecorded(void)
{
    recorded_button_calls = 0;
    SDL_zeroa(recorded_buttons);
    recorded_axis_calls = 0;
    recorded_axis_value = 0;
    recorded_accel_calls = 0;
    SDL_zeroa(recorded_accel);
    recorded_gyro_calls = 0;
    SDL_zeroa(recorded_gyro);
    recorded_power_calls = 0;
    recorded_power_state = SDL_POWERSTATE_UNKNOWN;
    recorded_power_percent = -1;
    recorded_rumble_calls = 0;
    SDL_zeroa(recorded_rumble_pkt);
    recorded_rumble_size = 0;
}

static Uint64 TestGetTicksNS(void)
{
    return fake_ticks_ns;
}

static void TestSendJoystickButton(Uint64 timestamp, SDL_Joystick *joystick, Uint8 button, bool down)
{
    (void)timestamp;
    (void)joystick;
    ++recorded_button_calls;
    if (button < SDL_arraysize(recorded_buttons)) {
        recorded_buttons[button] = down;
    }
}

static void TestSendJoystickAxis(Uint64 timestamp, SDL_Joystick *joystick, Uint8 axis, Sint16 value)
{
    (void)timestamp;
    (void)joystick;
    (void)axis;
    ++recorded_axis_calls;
    recorded_axis_value = value;
}

static void TestSendJoystickSensor(Uint64 timestamp, SDL_Joystick *joystick, SDL_SensorType type, Uint64 sensor_timestamp, const float *data, int num_values)
{
    (void)timestamp;
    (void)joystick;
    (void)sensor_timestamp;
    if (type == SDL_SENSOR_ACCEL && num_values >= 3) {
        ++recorded_accel_calls;
        SDL_memcpy(recorded_accel, data, sizeof(recorded_accel));
    } else if (type == SDL_SENSOR_GYRO && num_values >= 3) {
        ++recorded_gyro_calls;
        SDL_memcpy(recorded_gyro, data, sizeof(recorded_gyro));
    }
}

static void TestSendJoystickPowerInfo(SDL_Joystick *joystick, SDL_PowerState state, int percent)
{
    (void)joystick;
    ++recorded_power_calls;
    recorded_power_state = state;
    recorded_power_percent = percent;
}

static int TestHIDAPISendRumble(SDL_HIDAPI_Device *device, const Uint8 *data, int size)
{
    (void)device;
    ++recorded_rumble_calls;
    recorded_rumble_size = size;
    if (data && size > 0 && size <= (int)sizeof(recorded_rumble_pkt)) {
        SDL_memcpy(recorded_rumble_pkt, data, (size_t)size);
    }
    return size;
}

#undef SDL_GetTicksNS
#define SDL_GetTicksNS            TestGetTicksNS
#define SDL_SendJoystickButton    TestSendJoystickButton
#define SDL_SendJoystickAxis      TestSendJoystickAxis
#define SDL_SendJoystickSensor    TestSendJoystickSensor
#define SDL_SendJoystickPowerInfo TestSendJoystickPowerInfo
#define SDL_HIDAPI_SendRumble     TestHIDAPISendRumble
#define SDL_HIDAPI_DriverPSMove   Test_SDL_HIDAPI_DriverPSMove

#include "joystick/hidapi/SDL_hidapi_psmove.c"

#undef SDL_GetTicksNS
#undef SDL_SendJoystickButton
#undef SDL_SendJoystickAxis
#undef SDL_SendJoystickSensor
#undef SDL_SendJoystickPowerInfo
#undef SDL_HIDAPI_SendRumble
#undef SDL_HIDAPI_DriverPSMove

#include "regression.h"

static void put_le16(Uint8 dst[2], Uint16 v)
{
    dst[0] = (Uint8)(v & 0xFFu);
    dst[1] = (Uint8)((v >> 8) & 0xFFu);
}

static bool approx_eq(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static void wire_layout_and_decoders(void)
{
    /* Verify zero struct padding and exact PS Move HID wire offsets */
    CHECK_INT(sizeof(PSMove_Data_Effects), 9);
    CHECK_INT(sizeof(PSMove_Data_Input_Common), 39);
    CHECK_INT(sizeof(PSMove_ZCM1_Data_Input), 49);
    CHECK_INT(sizeof(PSMove_ZCM2_Data_Input), 44);

    CHECK_INT(offsetof(PSMove_Data_Input_Common, timehigh), 0x0B);
    CHECK_INT(offsetof(PSMove_Data_Input_Common, battery), 0x0C);
    CHECK_INT(offsetof(PSMove_Data_Input_Common, aX), 0x0D);
    CHECK_INT(offsetof(PSMove_Data_Input_Common, gX), 0x19);
    CHECK_INT(offsetof(PSMove_ZCM1_Data_Input, timelow), 0x2B);

    /* ZCM1 unsigned offset-binary centered at 0x8000 */
    CHECK_INT(psmove_decode_16bit_offset_binary(0x00, 0x80), 0);
    CHECK_INT(psmove_decode_16bit_offset_binary(0x00, 0x00), -32768);
    CHECK_INT(psmove_decode_16bit_offset_binary(0xFF, 0xFF), 32767);
    CHECK_INT(psmove_decode_16bit_offset_binary(0x00, 0x90), 4096);
    CHECK_INT(psmove_decode_16bit_offset_binary(0x00, 0x70), -4096);

    /* ZCM2 signed two's complement */
    CHECK_INT(psmove_decode_16bit_twos_complement(0x00, 0x00), 0);
    CHECK_INT(psmove_decode_16bit_twos_complement(0xFF, 0xFF), -1);
    CHECK_INT(psmove_decode_16bit_twos_complement(0xFE, 0xFF), -2);
    CHECK_INT(psmove_decode_16bit_twos_complement(0x00, 0x80), -32768);
    CHECK_INT(psmove_decode_16bit_twos_complement(0xFF, 0x7F), 32767);
    CHECK_INT(psmove_decode_16bit_twos_complement(0x00, 0xF0), -4096);

    /* Device recognition helper */
    CHECK(SDL_IsJoystickPSMove(USB_VENDOR_SONY, USB_PRODUCT_SONY_PSMOVE));
    CHECK(SDL_IsJoystickPSMove(USB_VENDOR_SONY, USB_PRODUCT_SONY_PSMOVE_V2));
    CHECK(!SDL_IsJoystickPSMove(USB_VENDOR_SONY, USB_PRODUCT_SONY_DS5));
}

static void truncated_and_invalid_packets(void)
{
    SDL_HIDAPI_Device device;
    SDL_DriverPSMove_Context ctx;
    SDL_zero(device);
    SDL_zero(ctx);
    ctx.device = &device;
    device.context = &ctx;

    /* ZCM1: every truncated length 0..48 must be rejected cleanly with zero ASan over-reads */
    ctx.model = Model_ZCM1;
    ctx.report_sensors = true;
    for (int len = 0; len < (int)sizeof(PSMove_ZCM1_Data_Input); ++len) {
        Uint8 *buf = (len > 0) ? (Uint8 *)SDL_calloc(1, (size_t)len) : NULL;
        if (buf) {
            buf[0] = PSMOVE_REQ_GET_INPUT;
        }
        ResetRecorded();
        CHECK(!HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, buf, len));
        CHECK_INT(recorded_button_calls, 0);
        CHECK_INT(recorded_axis_calls, 0);
        CHECK_INT(recorded_accel_calls, 0);
        CHECK_INT(recorded_rumble_calls, 0);
        SDL_free(buf);
    }

    /* ZCM2: every truncated length 0..43 must be rejected cleanly */
    ctx.model = Model_ZCM2;
    for (int len = 0; len < (int)sizeof(PSMove_ZCM2_Data_Input); ++len) {
        Uint8 *buf = (len > 0) ? (Uint8 *)SDL_calloc(1, (size_t)len) : NULL;
        if (buf) {
            buf[0] = PSMOVE_REQ_GET_INPUT;
        }
        ResetRecorded();
        CHECK(!HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, buf, len));
        CHECK_INT(recorded_button_calls, 0);
        CHECK_INT(recorded_axis_calls, 0);
        SDL_free(buf);
    }

    /* Full-length packet with invalid marker data[1] == 0xFF or unknown report ID must be ignored */
    Uint8 bad_pkt[49];
    SDL_zeroa(bad_pkt);
    bad_pkt[0] = PSMOVE_REQ_GET_INPUT;
    bad_pkt[1] = 0xFF;
    ResetRecorded();
    CHECK(!HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, bad_pkt, sizeof(bad_pkt)));
    CHECK_INT(recorded_button_calls, 0);

    bad_pkt[0] = 0x02;
    bad_pkt[1] = 0x00;
    CHECK(!HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, bad_pkt, sizeof(bad_pkt)));
    CHECK_INT(recorded_button_calls, 0);
}

static void zcm1_and_zcm2_inputs_sensors_battery(void)
{
    SDL_HIDAPI_Device device;
    SDL_DriverPSMove_Context ctx;
    SDL_zero(device);
    SDL_zero(ctx);
    ctx.device = &device;
    device.context = &ctx;
    ctx.report_sensors = true;

    /* --- ZCM1 --- */
    ctx.model = Model_ZCM1;
    Uint8 zcm1[49];
    SDL_zeroa(zcm1);
    zcm1[0] = PSMOVE_REQ_GET_INPUT;
    zcm1[1] = 0x01 | 0x08;             /* SELECT | START */
    zcm1[2] = 0x10 | 0x20 | 0x40 | 0x80; /* TRIANGLE | CIRCLE | CROSS | SQUARE */
    zcm1[3] = 0x01 | 0x08;             /* PS | MOVE */
    zcm1[5] = 0x80;                    /* trigger frame 1 */
    zcm1[6] = 0x80;                    /* trigger frame 2 */
    zcm1[0x0C] = 0x03;                 /* battery = 3/5 -> 60% ON_BATTERY */
    /* ZCM1 uses 2nd half-frame (aX2/aY2/aZ2 at 0x13..0x18, gX2/gY2/gZ2 at 0x1F..0x24) */
    put_le16(&zcm1[0x13], 0x9000);     /* +4096 => +1g */
    put_le16(&zcm1[0x15], 0x8000);     /* 0 => 0g */
    put_le16(&zcm1[0x17], 0x7000);     /* -4096 => -1g */
    put_le16(&zcm1[0x1F], 0x8000);     /* 0 */
    put_le16(&zcm1[0x21], 0x8100);     /* +256 */
    put_le16(&zcm1[0x23], 0x7F00);     /* -256 */

    ResetRecorded();
    CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm1, sizeof(zcm1)));
    for (int b = 0; b < PSMOVE_BUTTON_COUNT; ++b) {
        CHECK(recorded_buttons[b]);
    }
    CHECK_INT(recorded_axis_calls, 1);
    CHECK_INT(recorded_axis_value, (Sint16)(128 * 257 - 32768));
    CHECK_INT(recorded_power_calls, 1);
    CHECK_INT(recorded_power_state, SDL_POWERSTATE_ON_BATTERY);
    CHECK_INT(recorded_power_percent, 60);
    CHECK_INT(recorded_accel_calls, 1);
    CHECK(approx_eq(recorded_accel[0], SDL_STANDARD_GRAVITY, 0.001f));
    CHECK(approx_eq(recorded_accel[1], 0.0f, 0.001f));
    CHECK(approx_eq(recorded_accel[2], -SDL_STANDARD_GRAVITY, 0.001f));
    CHECK_INT(recorded_gyro_calls, 1);
    CHECK(approx_eq(recorded_gyro[0], 0.0f, 0.001f));
    CHECK(approx_eq(recorded_gyro[1], 256.0f * PSMOVE_ZCM1_GYRO_SCALE, 0.001f));
    CHECK(approx_eq(recorded_gyro[2], -256.0f * PSMOVE_ZCM1_GYRO_SCALE, 0.001f));

    /* --- ZCM2 --- */
    ctx.model = Model_ZCM2;
    ctx.has_last_state = false;
    Uint8 zcm2[44];
    SDL_zeroa(zcm2);
    zcm2[0] = PSMOVE_REQ_GET_INPUT;
    zcm2[5] = 0xFF;        /* full trigger */
    zcm2[0x0C] = 0xEE;     /* USB charging */
    /* ZCM2 uses 1st half-frame (aX..aZ at 0x0D..0x12, gX..gZ at 0x19..0x1E) in signed 16-bit two's complement */
    put_le16(&zcm2[0x0D], 0x1000); /* +4096 => +1g */
    put_le16(&zcm2[0x0F], 0xF000); /* -4096 => -1g */
    put_le16(&zcm2[0x11], 0x0000); /* 0 */
    put_le16(&zcm2[0x19], 0xFFFF); /* -1 */
    put_le16(&zcm2[0x1B], 0xFC18); /* -1000 */
    put_le16(&zcm2[0x1D], 0x03E8); /* +1000 */

    ResetRecorded();
    CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm2, sizeof(zcm2)));
    CHECK_INT(recorded_axis_value, 32767);
    CHECK_INT(recorded_power_state, SDL_POWERSTATE_CHARGING);
    CHECK_INT(recorded_power_percent, -1);
    CHECK(approx_eq(recorded_accel[0], SDL_STANDARD_GRAVITY, 0.001f));
    CHECK(approx_eq(recorded_accel[1], -SDL_STANDARD_GRAVITY, 0.001f));
    CHECK(approx_eq(recorded_accel[2], 0.0f, 0.001f));
    CHECK(approx_eq(recorded_gyro[0], -1.0f * PSMOVE_ZCM2_GYRO_SCALE, 0.0001f));
    CHECK(approx_eq(recorded_gyro[1], -1000.0f * PSMOVE_ZCM2_GYRO_SCALE, 0.001f));
    CHECK(approx_eq(recorded_gyro[2], 1000.0f * PSMOVE_ZCM2_GYRO_SCALE, 0.001f));

    /* Battery charged (0xEF -> 100%) */
    zcm2[0x0C] = 0xEF;
    ResetRecorded();
    CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm2, sizeof(zcm2)));
    CHECK_INT(recorded_power_calls, 1);
    CHECK_INT(recorded_power_state, SDL_POWERSTATE_CHARGED);
    CHECK_INT(recorded_power_percent, 100);
}

static void effects_dirty_and_keepalive_throttle(void)
{
    SDL_HIDAPI_Device device;
    SDL_DriverPSMove_Context ctx;
    Uint8 zcm1[49];

    SDL_zero(device);
    SDL_zero(ctx);
    SDL_zeroa(zcm1);
    ctx.device = &device;
    device.context = &ctx;
    ctx.model = Model_ZCM1;
    ctx.effects.type = PSMOVE_REQ_SET_LEDS;
    zcm1[0] = PSMOVE_REQ_GET_INPUT;

    /* 100 idle packets with LED=0 & rumble=0 must produce ZERO output reports */
    fake_ticks_ns = SDL_MS_TO_NS(1000);
    ResetRecorded();
    for (int i = 0; i < 100; ++i) {
        fake_ticks_ns += SDL_MS_TO_NS(13);
        CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm1, sizeof(zcm1)));
    }
    CHECK_INT(recorded_rumble_calls, 0);

    /* Setting LED sends immediately */
    CHECK(HIDAPI_DriverPSMove_SetJoystickLED(&device, NULL, 0xFF, 0x20, 0x80));
    CHECK_INT(recorded_rumble_calls, 1);
    CHECK_INT(recorded_rumble_size, 9);
    CHECK_INT(recorded_rumble_pkt[0], PSMOVE_REQ_SET_LEDS);
    CHECK_INT(recorded_rumble_pkt[2], 0xFF);
    CHECK_INT(recorded_rumble_pkt[3], 0x20);
    CHECK_INT(recorded_rumble_pkt[4], 0x80);
    CHECK_INT(recorded_rumble_pkt[6], 0x00);

    /* 50 packets within <2s keepalive window must NOT flood output reports */
    for (int i = 0; i < 50; ++i) {
        fake_ticks_ns += SDL_MS_TO_NS(30); /* 1500ms total < 2000ms */
        CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm1, sizeof(zcm1)));
    }
    CHECK_INT(recorded_rumble_calls, 1);

    /* Crossing the 2s keepalive window sends exactly one keepalive refresh */
    fake_ticks_ns += SDL_MS_TO_NS(600);
    CHECK(HIDAPI_DriverPSMove_ProcessPacket(&device, NULL, zcm1, sizeof(zcm1)));
    CHECK_INT(recorded_rumble_calls, 2);

    /* Low-frequency-only rumble still drives single PS Move rumble motor */
    CHECK(HIDAPI_DriverPSMove_RumbleJoystick(&device, NULL, 0x8000, 0x0000));
    CHECK_INT(recorded_rumble_calls, 3);
    CHECK_INT(recorded_rumble_pkt[6], 0x80);
}

#else

static void wire_layout_and_decoders(void) { SKIP("HIDAPI PSMove driver not enabled"); }
static void truncated_and_invalid_packets(void) { SKIP("HIDAPI PSMove driver not enabled"); }
static void zcm1_and_zcm2_inputs_sensors_battery(void) { SKIP("HIDAPI PSMove driver not enabled"); }
static void effects_dirty_and_keepalive_throttle(void) { SKIP("HIDAPI PSMove driver not enabled"); }

#endif /* SDL_JOYSTICK_HIDAPI_PSMOVE */

static const RegressionCase cases[] = {
    { "wire_layout_and_decoders", wire_layout_and_decoders },
    { "truncated_and_invalid_packets", truncated_and_invalid_packets },
    { "zcm1_and_zcm2_inputs_sensors_battery", zcm1_and_zcm2_inputs_sensors_battery },
    { "effects_dirty_and_keepalive_throttle", effects_dirty_and_keepalive_throttle },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
