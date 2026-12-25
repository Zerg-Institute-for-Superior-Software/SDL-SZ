/*
  Simple DirectMedia Layer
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
#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI

#include "../../SDL_hints_c.h"
#include "../SDL_sysjoystick.h"
#include "SDL_hidapijoystick_c.h"
#include "SDL_hidapi_rumble.h"

#ifdef SDL_JOYSTICK_HIDAPI_PSMOVE

#define PSMOVE_REQ_GET_INPUT        0x01
#define PSMOVE_REQ_SET_LEDS         0x06
#define PSMOVE_BUFFER_SIZE          9
#define PSMOVE_EXT_DATA_BUF_SIZE    5
#define PSMOVE_EFFECTS_KEEPALIVE_NS SDL_MS_TO_NS(2000)

/* Nominal physical sensor conversion factors:
 * - Accelerometer (ZCM1 & ZCM2): 4096 LSB per 1g -> m/s^2
 * - Gyroscope ZCM1: nominal ~14.375 LSB/(deg/s) -> rad/s
 * - Gyroscope ZCM2: +/-2000 deg/s 16-bit signed -> rad/s
 */
#define PSMOVE_ACCEL_SCALE      (SDL_STANDARD_GRAVITY / 4096.0f)
#define PSMOVE_ZCM1_GYRO_SCALE  ((SDL_PI_F / 180.0f) / 14.375f)
#define PSMOVE_ZCM2_GYRO_SCALE  ((2000.0f / 32768.0f) * (SDL_PI_F / 180.0f))

enum
{
    PSMOVE_BUTTON_CROSS = 0,
    PSMOVE_BUTTON_CIRCLE = 1,
    PSMOVE_BUTTON_SQUARE = 2,
    PSMOVE_BUTTON_TRIANGLE = 3,
    PSMOVE_BUTTON_SELECT = 4,
    PSMOVE_BUTTON_PS = 5,
    PSMOVE_BUTTON_START = 6,
    PSMOVE_BUTTON_MOVE = 7,
    PSMOVE_BUTTON_COUNT = 8
};

typedef struct
{
    Uint8 type;                             /* message type, must be PSMOVE_REQ_SET_LEDS */
    Uint8 _zero;                            /* must be zero */
    Uint8 r;                                /* red value, 0x00..0xff */
    Uint8 g;                                /* green value, 0x00..0xff */
    Uint8 b;                                /* blue value, 0x00..0xff */
    Uint8 _zero2;                           /* must be zero */
    Uint8 rumble;                           /* rumble value, 0x00..0xff */
    Uint8 _padding[PSMOVE_BUFFER_SIZE - 7]; /* must be zero */
} PSMove_Data_Effects;

SDL_COMPILE_TIME_ASSERT(psmove_effects_size, sizeof(PSMove_Data_Effects) == PSMOVE_BUFFER_SIZE);

/* All fields are Uint8 arrays/bytes so wire layout has zero struct padding */
typedef struct
{
    Uint8 type;     /* 0x00: message type, must be PSMOVE_REQ_GET_INPUT */
    Uint8 buttons1; /* 0x01 */
    Uint8 buttons2; /* 0x02 */
    Uint8 buttons3; /* 0x03 */
    Uint8 buttons4; /* 0x04 */
    Uint8 trigger;  /* 0x05: trigger value; 0..255 */
    Uint8 trigger2; /* 0x06: trigger value, 2nd frame */
    Uint8 _unk[4];  /* 0x07..0x0A */
    Uint8 timehigh; /* 0x0B: high byte of timestamp */
    Uint8 battery;  /* 0x0C: battery level; 0x00..0x05, 0xEE = charging, 0xEF = charged */
    Uint8 aX[2];    /* 0x0D..0x0E: 1st half-frame accel */
    Uint8 aY[2];    /* 0x0F..0x10 */
    Uint8 aZ[2];    /* 0x11..0x12 */
    Uint8 aX2[2];   /* 0x13..0x14: 2nd half-frame accel */
    Uint8 aY2[2];   /* 0x15..0x16 */
    Uint8 aZ2[2];   /* 0x17..0x18 */
    Uint8 gX[2];    /* 0x19..0x1A: 1st half-frame gyro */
    Uint8 gY[2];    /* 0x1B..0x1C */
    Uint8 gZ[2];    /* 0x1D..0x1E */
    Uint8 gX2[2];   /* 0x1F..0x20: 2nd half-frame gyro */
    Uint8 gY2[2];   /* 0x21..0x22 */
    Uint8 gZ2[2];   /* 0x23..0x24 */
    Uint8 temphigh;       /* 0x25: temperature (bits 12-5) */
    Uint8 templow_mXhigh; /* 0x26: temp (bits 4-1); magneto X (bits 12-9, ZCM1 only) */
} PSMove_Data_Input_Common;

SDL_COMPILE_TIME_ASSERT(psmove_common_size, sizeof(PSMove_Data_Input_Common) == 39);

typedef struct
{
    PSMove_Data_Input_Common common;

    Uint8 mXlow;                             /* 0x27: magnetometer X (bits 8-1) */
    Uint8 mYhigh;                            /* 0x28: magnetometer Y (bits 12-5) */
    Uint8 mYlow_mZhigh;                      /* 0x29: magnetometer: Y (bits 4-1), Z (bits 12-9) */
    Uint8 mZlow;                             /* 0x2A: magnetometer Z (bits 8-1) */
    Uint8 timelow;                           /* 0x2B: low byte of timestamp */
    Uint8 extdata[PSMOVE_EXT_DATA_BUF_SIZE]; /* 0x2C..0x30: external device data (EXT port) */
} PSMove_ZCM1_Data_Input;

SDL_COMPILE_TIME_ASSERT(psmove_zcm1_size, sizeof(PSMove_ZCM1_Data_Input) == 49);

typedef struct
{
    PSMove_Data_Input_Common common;

    Uint8 timehigh2; /* 0x27: matches timestamp at offset 0x0B */
    Uint8 timelow;   /* 0x28: low byte of timestamp */
    Uint8 _unk41;    /* 0x29 */
    Uint8 _unk42;    /* 0x2A */
    Uint8 timelow2;  /* 0x2B */
} PSMove_ZCM2_Data_Input;

SDL_COMPILE_TIME_ASSERT(psmove_zcm2_size, sizeof(PSMove_ZCM2_Data_Input) == 44);

typedef union
{
    PSMove_Data_Input_Common common;
    PSMove_ZCM1_Data_Input zcm1;
    PSMove_ZCM2_Data_Input zcm2;
} PSMove_Data_Input;

typedef enum
{
    Model_Unknown = 0,
    Model_ZCM1,
    Model_ZCM2,
    Model_Count
} PSMove_Model_Type;

typedef struct
{
    SDL_HIDAPI_Device *device;
    SDL_Joystick *joystick;

    PSMove_Model_Type model;
    PSMove_Data_Effects effects;
    PSMove_Data_Input input;
    PSMove_Data_Input last_state;

    bool has_last_state;
    bool report_sensors;
    bool effects_dirty;
    Uint64 last_effects_sent_ns;
} SDL_DriverPSMove_Context;

static void HIDAPI_DriverPSMove_RegisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_AddHintCallback(SDL_HINT_JOYSTICK_HIDAPI_PSMOVE, callback, userdata);
}

static void HIDAPI_DriverPSMove_UnregisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_RemoveHintCallback(SDL_HINT_JOYSTICK_HIDAPI_PSMOVE, callback, userdata);
}

static bool HIDAPI_DriverPSMove_IsEnabled(void)
{
    return SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_PSMOVE, SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI, SDL_HIDAPI_DEFAULT));
}

static bool HIDAPI_DriverPSMove_IsSupportedDevice(SDL_HIDAPI_Device *device, const char *name, SDL_GamepadType type, Uint16 vendor_id, Uint16 product_id, Uint16 version, int interface_number, int interface_class, int interface_subclass, int interface_protocol)
{
    return SDL_IsJoystickPSMove(vendor_id, product_id);
}

static bool HIDAPI_DriverPSMove_InitDevice(SDL_HIDAPI_Device *device)
{
    SDL_DriverPSMove_Context *ctx;

    ctx = (SDL_DriverPSMove_Context *)SDL_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return false;
    }
    ctx->device = device;
    device->context = ctx;

    ctx->effects.type = PSMOVE_REQ_SET_LEDS;
    ctx->model = (device->product_id == USB_PRODUCT_SONY_PSMOVE) ? Model_ZCM1 : Model_ZCM2;

    return HIDAPI_JoystickConnected(device, NULL);
}

static int HIDAPI_DriverPSMove_GetDevicePlayerIndex(SDL_HIDAPI_Device *device, SDL_JoystickID instance_id)
{
    return -1;
}

static void HIDAPI_DriverPSMove_SetDevicePlayerIndex(SDL_HIDAPI_Device *device, SDL_JoystickID instance_id, int player_index)
{
}

static bool HIDAPI_DriverPSMove_SendJoystickEffect(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, const void *data, int size)
{
    if (!data || size <= 0) {
        return SDL_InvalidParamError("data");
    }
    if (SDL_HIDAPI_SendRumble(device, (const Uint8 *)data, size) != size) {
        return SDL_SetError("Couldn't send rumble packet");
    }
    return true;
}

static bool HIDAPI_DriverPSMove_UpdateEffects(SDL_HIDAPI_Device *device)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;

    ctx->effects_dirty = false;
    ctx->last_effects_sent_ns = SDL_GetTicksNS();
    return HIDAPI_DriverPSMove_SendJoystickEffect(device, ctx->joystick, &ctx->effects, (int)sizeof(ctx->effects));
}

static void HIDAPI_DriverPSMove_MaybeUpdateEffects(SDL_HIDAPI_Device *device, Uint64 now_ns)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;
    const bool has_active_effect = (ctx->effects.r != 0 || ctx->effects.g != 0 || ctx->effects.b != 0 || ctx->effects.rumble != 0);

    if (ctx->effects_dirty || (has_active_effect && (now_ns - ctx->last_effects_sent_ns) >= PSMOVE_EFFECTS_KEEPALIVE_NS)) {
        HIDAPI_DriverPSMove_UpdateEffects(device);
    }
}

/* ZCM1 encodes sensor values as 16-bit little-endian unsigned offset-binary centered at 0x8000 */
static SDL_INLINE int psmove_decode_16bit_offset_binary(Uint8 lo, Uint8 hi)
{
    const Uint16 raw = (Uint16)((Uint16)lo | ((Uint16)hi << 8));
    return (int)raw - 0x8000;
}

/* ZCM2 encodes sensor values as standard 16-bit little-endian two's complement */
static SDL_INLINE int psmove_decode_16bit_twos_complement(Uint8 lo, Uint8 hi)
{
    const Sint16 raw = (Sint16)((Uint16)lo | ((Uint16)hi << 8));
    return (int)raw;
}

static void HIDAPI_DriverPSMove_UpdateBattery(SDL_Joystick *joystick, Uint8 battery)
{
    SDL_PowerState state;
    int percent;

    if (battery == 0xEE) {
        state = SDL_POWERSTATE_CHARGING;
        percent = -1;
    } else if (battery == 0xEF) {
        state = SDL_POWERSTATE_CHARGED;
        percent = 100;
    } else if (battery <= 0x05) {
        state = SDL_POWERSTATE_ON_BATTERY;
        percent = (int)battery * 20;
    } else {
        state = SDL_POWERSTATE_UNKNOWN;
        percent = -1;
    }

    SDL_SendJoystickPowerInfo(joystick, state, percent);
}

static void HIDAPI_DriverPSMove_HandleStatePacket(SDL_Joystick *joystick, SDL_DriverPSMove_Context *ctx)
{
    Sint16 axis;
    Uint64 timestamp = SDL_GetTicksNS();

    if (!ctx->has_last_state || ctx->last_state.common.buttons1 != ctx->input.common.buttons1) {
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_SELECT, ((ctx->input.common.buttons1 & 0x01) != 0));
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_START, ((ctx->input.common.buttons1 & 0x08) != 0));
    }

    if (!ctx->has_last_state || ctx->last_state.common.buttons2 != ctx->input.common.buttons2) {
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_TRIANGLE, ((ctx->input.common.buttons2 & 0x10) != 0));
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_CIRCLE, ((ctx->input.common.buttons2 & 0x20) != 0));
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_CROSS, ((ctx->input.common.buttons2 & 0x40) != 0));
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_SQUARE, ((ctx->input.common.buttons2 & 0x80) != 0));
    }

    if (!ctx->has_last_state || ctx->last_state.common.buttons3 != ctx->input.common.buttons3) {
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_PS, ((ctx->input.common.buttons3 & 0x01) != 0));
        SDL_SendJoystickButton(timestamp, joystick, PSMOVE_BUTTON_MOVE, ((ctx->input.common.buttons3 & 0x08) != 0));
    }

    if (!ctx->has_last_state || ctx->last_state.common.battery != ctx->input.common.battery) {
        HIDAPI_DriverPSMove_UpdateBattery(joystick, ctx->input.common.battery);
    }

    if (ctx->model == Model_ZCM1) {
        axis = (Sint16)((((int)ctx->input.common.trigger + (int)ctx->input.common.trigger2) / 2) * 257 - 32768);
    } else {
        axis = (Sint16)((int)ctx->input.common.trigger * 257 - 32768);
    }
    SDL_SendJoystickAxis(timestamp, joystick, 0, axis);

    if (ctx->report_sensors) {
        float sensor_data[3];
        if (ctx->model == Model_ZCM1) {
            sensor_data[0] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.aX2[0], ctx->input.common.aX2[1]) * PSMOVE_ACCEL_SCALE;
            sensor_data[1] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.aY2[0], ctx->input.common.aY2[1]) * PSMOVE_ACCEL_SCALE;
            sensor_data[2] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.aZ2[0], ctx->input.common.aZ2[1]) * PSMOVE_ACCEL_SCALE;
        } else {
            sensor_data[0] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.aX[0], ctx->input.common.aX[1]) * PSMOVE_ACCEL_SCALE;
            sensor_data[1] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.aY[0], ctx->input.common.aY[1]) * PSMOVE_ACCEL_SCALE;
            sensor_data[2] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.aZ[0], ctx->input.common.aZ[1]) * PSMOVE_ACCEL_SCALE;
        }
        SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_ACCEL, timestamp, sensor_data, SDL_arraysize(sensor_data));

        if (ctx->model == Model_ZCM1) {
            sensor_data[0] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.gX2[0], ctx->input.common.gX2[1]) * PSMOVE_ZCM1_GYRO_SCALE;
            sensor_data[1] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.gY2[0], ctx->input.common.gY2[1]) * PSMOVE_ZCM1_GYRO_SCALE;
            sensor_data[2] = (float)psmove_decode_16bit_offset_binary(ctx->input.common.gZ2[0], ctx->input.common.gZ2[1]) * PSMOVE_ZCM1_GYRO_SCALE;
        } else {
            sensor_data[0] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.gX[0], ctx->input.common.gX[1]) * PSMOVE_ZCM2_GYRO_SCALE;
            sensor_data[1] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.gY[0], ctx->input.common.gY[1]) * PSMOVE_ZCM2_GYRO_SCALE;
            sensor_data[2] = (float)psmove_decode_16bit_twos_complement(ctx->input.common.gZ[0], ctx->input.common.gZ[1]) * PSMOVE_ZCM2_GYRO_SCALE;
        }
        SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_GYRO, timestamp, sensor_data, SDL_arraysize(sensor_data));
    }

    SDL_memcpy(&ctx->last_state, &ctx->input, sizeof(ctx->last_state));
    ctx->has_last_state = true;
}

static bool HIDAPI_DriverPSMove_ProcessPacket(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, const Uint8 *data, int size)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;

    if (!data || size < 1) {
        return false;
    }

    switch (data[0]) {
    case PSMOVE_REQ_GET_INPUT: {
        const int expected_size = (ctx->model == Model_ZCM1) ? (int)sizeof(ctx->input.zcm1) : (int)sizeof(ctx->input.zcm2);
        if (size < 2 || data[1] == 0xFF || size < expected_size) {
            return false;
        }
        SDL_zero(ctx->input);
        if (ctx->model == Model_ZCM1) {
            SDL_memcpy(&ctx->input.zcm1, data, sizeof(ctx->input.zcm1));
        } else {
            SDL_memcpy(&ctx->input.zcm2, data, sizeof(ctx->input.zcm2));
        }
        HIDAPI_DriverPSMove_HandleStatePacket(joystick, ctx);
        HIDAPI_DriverPSMove_MaybeUpdateEffects(device, SDL_GetTicksNS());
        return true;
    }
    default:
#ifdef DEBUG_JOYSTICK
        SDL_Log("Unknown PSMove packet: 0x%.2x", data[0]);
#endif
        return false;
    }
}

static bool HIDAPI_DriverPSMove_UpdateDevice(SDL_HIDAPI_Device *device)
{
    SDL_Joystick *joystick = NULL;
    Uint8 data[USB_PACKET_LENGTH];
    int size;

    if (device->num_joysticks > 0) {
        joystick = SDL_GetJoystickFromID(device->joysticks[0]);
    } else {
        return false;
    }

    SDL_zeroa(data);
    while ((size = SDL_hid_read_timeout(device->dev, data, sizeof(data), 0)) > 0) {
#ifdef DEBUG_PSMOVE_PROTOCOL
        HIDAPI_DumpPacket("PSMove packet: size = %d", data, size);
#endif
        if (!joystick) {
            continue;
        }
        HIDAPI_DriverPSMove_ProcessPacket(device, joystick, data, size);
    }

    if (size < 0) {
        // Read error, device is disconnected
        HIDAPI_JoystickDisconnected(device, device->joysticks[0]);
    }
    return (size >= 0);
}

static bool HIDAPI_DriverPSMove_OpenJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;

    SDL_AssertJoysticksLocked();

    ctx->joystick = joystick;
    ctx->effects.rumble = 0;
    ctx->has_last_state = false;
    ctx->report_sensors = false;
    ctx->effects_dirty = false;
    ctx->last_effects_sent_ns = 0;

    // Initialize the joystick capabilities
    joystick->nbuttons = PSMOVE_BUTTON_COUNT;
    joystick->naxes = 1;
    joystick->nhats = 0;

    SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_GYRO, 75.0f);
    SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_ACCEL, 75.0f);

    return true;
}

static bool HIDAPI_DriverPSMove_RumbleJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;
    const Uint8 rumble = (Uint8)(SDL_max(low_frequency_rumble, high_frequency_rumble) >> 8);

    ctx->effects.rumble = rumble;
    ctx->effects_dirty = true;

    return HIDAPI_DriverPSMove_UpdateEffects(device);
}

static bool HIDAPI_DriverPSMove_RumbleJoystickTriggers(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, Uint16 left_rumble, Uint16 right_rumble)
{
    return SDL_Unsupported();
}

static Uint32 HIDAPI_DriverPSMove_GetJoystickCapabilities(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    return (SDL_JOYSTICK_CAP_RGB_LED | SDL_JOYSTICK_CAP_RUMBLE);
}

static bool HIDAPI_DriverPSMove_SetJoystickLED(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, Uint8 red, Uint8 green, Uint8 blue)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;

    ctx->effects.r = red;
    ctx->effects.g = green;
    ctx->effects.b = blue;
    ctx->effects_dirty = true;

    return HIDAPI_DriverPSMove_UpdateEffects(device);
}

static bool HIDAPI_DriverPSMove_SetJoystickSensorsEnabled(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, bool enabled)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;
    ctx->report_sensors = enabled;
    return true;
}

static void HIDAPI_DriverPSMove_CloseJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverPSMove_Context *ctx = (SDL_DriverPSMove_Context *)device->context;

    ctx->joystick = NULL;
    ctx->report_sensors = false;
    ctx->has_last_state = false;
}

static void HIDAPI_DriverPSMove_FreeDevice(SDL_HIDAPI_Device *device)
{
}

SDL_HIDAPI_DeviceDriver SDL_HIDAPI_DriverPSMove = {
    SDL_HINT_JOYSTICK_HIDAPI_PSMOVE,
    true,
    HIDAPI_DriverPSMove_RegisterHints,
    HIDAPI_DriverPSMove_UnregisterHints,
    HIDAPI_DriverPSMove_IsEnabled,
    HIDAPI_DriverPSMove_IsSupportedDevice,
    HIDAPI_DriverPSMove_InitDevice,
    HIDAPI_DriverPSMove_GetDevicePlayerIndex,
    HIDAPI_DriverPSMove_SetDevicePlayerIndex,
    HIDAPI_DriverPSMove_UpdateDevice,
    HIDAPI_DriverPSMove_OpenJoystick,
    HIDAPI_DriverPSMove_RumbleJoystick,
    HIDAPI_DriverPSMove_RumbleJoystickTriggers,
    HIDAPI_DriverPSMove_GetJoystickCapabilities,
    HIDAPI_DriverPSMove_SetJoystickLED,
    HIDAPI_DriverPSMove_SendJoystickEffect,
    HIDAPI_DriverPSMove_SetJoystickSensorsEnabled,
    HIDAPI_DriverPSMove_CloseJoystick,
    HIDAPI_DriverPSMove_FreeDevice,
};

#endif // SDL_JOYSTICK_HIDAPI_PSMOVE

#endif // SDL_JOYSTICK_HIDAPI
