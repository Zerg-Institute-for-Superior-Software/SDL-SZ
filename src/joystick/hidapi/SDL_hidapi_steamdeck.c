/*
  Simple DirectMedia Layer
  Copyright (C) 2023 Max Maisel <max.maisel@posteo.de>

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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI

#include "../SDL_sysjoystick.h"
#include "SDL_hidapijoystick_c.h"

#ifdef SDL_JOYSTICK_HIDAPI_STEAMDECK

/*****************************************************************************************************/

#include "steam/controller_constants.h"
#include "steam/controller_structs.h"

enum
{
    SDL_GAMEPAD_BUTTON_STEAM_DECK_QAM = 11,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_PADDLE1,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_PADDLE1,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_PADDLE2,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_PADDLE2,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_TOUCHPAD,
    SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_TOUCHPAD,
    SDL_GAMEPAD_NUM_STEAM_DECK_BUTTONS,
};

typedef enum
{
    STEAMDECK_LBUTTON_R2            = 0x00000001,
    STEAMDECK_LBUTTON_L2            = 0x00000002,
    STEAMDECK_LBUTTON_R             = 0x00000004,
    STEAMDECK_LBUTTON_L             = 0x00000008,
    STEAMDECK_LBUTTON_Y             = 0x00000010,
    STEAMDECK_LBUTTON_B             = 0x00000020,
    STEAMDECK_LBUTTON_X             = 0x00000040,
    STEAMDECK_LBUTTON_A             = 0x00000080,
    STEAMDECK_LBUTTON_DPAD_UP       = 0x00000100,
    STEAMDECK_LBUTTON_DPAD_RIGHT    = 0x00000200,
    STEAMDECK_LBUTTON_DPAD_LEFT     = 0x00000400,
    STEAMDECK_LBUTTON_DPAD_DOWN     = 0x00000800,
    STEAMDECK_LBUTTON_VIEW          = 0x00001000,
    STEAMDECK_LBUTTON_STEAM         = 0x00002000,
    STEAMDECK_LBUTTON_MENU          = 0x00004000,
    STEAMDECK_LBUTTON_L5            = 0x00008000,
    STEAMDECK_LBUTTON_R5            = 0x00010000,
    STEAMDECK_LBUTTON_LEFT_PAD      = 0x00020000,
    STEAMDECK_LBUTTON_RIGHT_PAD     = 0x00040000,
    STEAMDECK_LBUTTON_LEFT_TOUCHPAD_TOUCH      = 0x00080000,
    STEAMDECK_LBUTTON_RIGHT_TOUCHPAD_TOUCH     = 0x00100000,
    STEAMDECK_LBUTTON_L3            = 0x00400000,
    STEAMDECK_LBUTTON_R3            = 0x04000000,

    STEAMDECK_HBUTTON_L4            = 0x00000200,
    STEAMDECK_HBUTTON_R4            = 0x00000400,
    STEAMDECK_HBUTTON_LSTICK_TOUCH  = 0x00004000,
    STEAMDECK_HBUTTON_RSTICK_TOUCH  = 0x00008000,
    STEAMDECK_HBUTTON_QAM           = 0x00040000,
} SteamDeckButtons;

typedef struct
{
    Uint32 update_rate_us;
    Uint64 sensor_timestamp_ns;
    Uint64 last_button_state;
    Uint8 watchdog_counter;

    bool left_touch_down;
    float left_touch_x;
    float left_touch_y;
    bool right_touch_down;
    float right_touch_x;
    float right_touch_y;
} SDL_DriverSteamDeck_Context;

typedef struct
{
    Uint32 unPacketNum;
    Uint64 ulButtons;
    Uint32 ulButtonsL;
    Uint32 ulButtonsH;
    Sint16 sLeftPadX;
    Sint16 sLeftPadY;
    Sint16 sRightPadX;
    Sint16 sRightPadY;
    Sint16 sAccelX;
    Sint16 sAccelY;
    Sint16 sAccelZ;
    Sint16 sGyroX;
    Sint16 sGyroY;
    Sint16 sGyroZ;
    Uint16 sTriggerRawL;
    Uint16 sTriggerRawR;
    Sint16 sLeftStickX;
    Sint16 sLeftStickY;
    Sint16 sRightStickX;
    Sint16 sRightStickY;
    Uint16 sPressurePadLeft;
    Uint16 sPressurePadRight;
} SteamDeckStateParsed;

static inline Uint16 SteamDeckLoadU16LE(const Uint8 *p)
{
    return (Uint16)p[0] | ((Uint16)p[1] << 8);
}

static inline Sint16 SteamDeckLoadS16LE(const Uint8 *p)
{
    return (Sint16)SteamDeckLoadU16LE(p);
}

static inline Uint32 SteamDeckLoadU32LE(const Uint8 *p)
{
    return (Uint32)p[0] | ((Uint32)p[1] << 8) | ((Uint32)p[2] << 16) | ((Uint32)p[3] << 24);
}

static inline void SteamDeckStoreU16LE(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFF);
    p[1] = (Uint8)((v >> 8) & 0xFF);
}

static inline void SteamDeckWriteSetting(Uint8 *buffer, int index, Uint8 setting_num, Uint16 setting_value)
{
    Uint8 *dst = buffer + 3 + index * 3;
    dst[0] = setting_num;
    SteamDeckStoreU16LE(dst + 1, setting_value);
}

#define STEAMDECK_IN_REPORT_HEADER_SIZE 4
#define STEAMDECK_STATE_PACKET_SIZE     56
#define STEAMDECK_SETTING_SIZE          3

SDL_COMPILE_TIME_ASSERT(steamdeck_header_size, sizeof(ValveInReportHeader_t) == STEAMDECK_IN_REPORT_HEADER_SIZE);
SDL_COMPILE_TIME_ASSERT(steamdeck_state_size, sizeof(SteamDeckStatePacket_t) == STEAMDECK_STATE_PACKET_SIZE);
SDL_COMPILE_TIME_ASSERT(steamdeck_setting_size, sizeof(ControllerSetting) == STEAMDECK_SETTING_SIZE);
SDL_COMPILE_TIME_ASSERT(steamdeck_rumble_left_off, offsetof(FeatureReportMsg, payload.simpleRumble.unLeftMotorSpeed) == 5);
SDL_COMPILE_TIME_ASSERT(steamdeck_rumble_right_off, offsetof(FeatureReportMsg, payload.simpleRumble.unRightMotorSpeed) == 7);
SDL_COMPILE_TIME_ASSERT(steamdeck_pressure_right_off, offsetof(SteamDeckStatePacket_t, sPressurePadRight) == 54);

static bool SteamDeckParseStateReport(const Uint8 *data, int size, SteamDeckStateParsed *out)
{
    const Uint8 *p;

    if (size != 64) {
        return false;
    }
    if (SteamDeckLoadU16LE(data + 0) != k_ValveInReportMsgVersion ||
        data[2] != ID_CONTROLLER_DECK_STATE ||
        data[3] != 64) {
        return false;
    }

    p = data + STEAMDECK_IN_REPORT_HEADER_SIZE;
    out->unPacketNum = SteamDeckLoadU32LE(p + 0);
    out->ulButtonsL = SteamDeckLoadU32LE(p + 4);
    out->ulButtonsH = SteamDeckLoadU32LE(p + 8);
    out->ulButtons = (Uint64)out->ulButtonsL | ((Uint64)out->ulButtonsH << 32);
    out->sLeftPadX = SteamDeckLoadS16LE(p + 12);
    out->sLeftPadY = SteamDeckLoadS16LE(p + 14);
    out->sRightPadX = SteamDeckLoadS16LE(p + 16);
    out->sRightPadY = SteamDeckLoadS16LE(p + 18);
    out->sAccelX = SteamDeckLoadS16LE(p + 20);
    out->sAccelY = SteamDeckLoadS16LE(p + 22);
    out->sAccelZ = SteamDeckLoadS16LE(p + 24);
    out->sGyroX = SteamDeckLoadS16LE(p + 26);
    out->sGyroY = SteamDeckLoadS16LE(p + 28);
    out->sGyroZ = SteamDeckLoadS16LE(p + 30);
    out->sTriggerRawL = SteamDeckLoadU16LE(p + 40);
    out->sTriggerRawR = SteamDeckLoadU16LE(p + 42);
    out->sLeftStickX = SteamDeckLoadS16LE(p + 44);
    out->sLeftStickY = SteamDeckLoadS16LE(p + 46);
    out->sRightStickX = SteamDeckLoadS16LE(p + 48);
    out->sRightStickY = SteamDeckLoadS16LE(p + 50);
    out->sPressurePadLeft = SteamDeckLoadU16LE(p + 52);
    out->sPressurePadRight = SteamDeckLoadU16LE(p + 54);
    return true;
}

static bool DisableDeckLizardMode(SDL_hid_device *dev)
{
    int rc;
    Uint8 buffer[HID_FEATURE_REPORT_BYTES + 1] = { 0 };

    buffer[1] = ID_CLEAR_DIGITAL_MAPPINGS;

    rc = SDL_hid_send_feature_report(dev, buffer, sizeof(buffer));
    if (rc != sizeof(buffer))
        return false;

    buffer[1] = ID_SET_SETTINGS_VALUES;
    buffer[2] = 5 * STEAMDECK_SETTING_SIZE;
    SteamDeckWriteSetting(buffer, 0, SETTING_SMOOTH_ABSOLUTE_MOUSE, 0);
    SteamDeckWriteSetting(buffer, 1, SETTING_LEFT_TRACKPAD_MODE, TRACKPAD_NONE);
    SteamDeckWriteSetting(buffer, 2, SETTING_RIGHT_TRACKPAD_MODE, TRACKPAD_NONE); // disable mouse
    SteamDeckWriteSetting(buffer, 3, SETTING_LEFT_TRACKPAD_CLICK_PRESSURE, 0xFFFF); // disable clicky pad
    SteamDeckWriteSetting(buffer, 4, SETTING_RIGHT_TRACKPAD_CLICK_PRESSURE, 0xFFFF); // disable clicky pad

    rc = SDL_hid_send_feature_report(dev, buffer, sizeof(buffer));
    if (rc != sizeof(buffer))
        return false;

    // There may be a lingering report read back after changing settings.
    // Discard it.
    SDL_hid_get_feature_report(dev, buffer, sizeof(buffer));

    return true;
}

static bool FeedDeckLizardWatchdog(SDL_hid_device *dev)
{
    int rc;
    Uint8 buffer[HID_FEATURE_REPORT_BYTES + 1] = { 0 };

    buffer[1] = ID_CLEAR_DIGITAL_MAPPINGS;

    rc = SDL_hid_send_feature_report(dev, buffer, sizeof(buffer));
    if (rc != sizeof(buffer))
        return false;

    buffer[1] = ID_SET_SETTINGS_VALUES;
    buffer[2] = 1 * STEAMDECK_SETTING_SIZE;
    SteamDeckWriteSetting(buffer, 0, SETTING_RIGHT_TRACKPAD_MODE, TRACKPAD_NONE);

    rc = SDL_hid_send_feature_report(dev, buffer, sizeof(buffer));
    if (rc != sizeof(buffer))
        return false;

    // There may be a lingering report read back after changing settings.
    // Discard it.
    SDL_hid_get_feature_report(dev, buffer, sizeof(buffer));

    return true;
}

static void HIDAPI_DriverSteamDeck_HandleState(SDL_HIDAPI_Device *device,
                                               SDL_Joystick *joystick,
                                               const SteamDeckStateParsed *deckState)
{
    float values[3];
    SDL_DriverSteamDeck_Context *ctx = (SDL_DriverSteamDeck_Context *)device->context;
    Uint64 timestamp = SDL_GetTicksNS();

    if (deckState->ulButtons != ctx->last_button_state) {
        Uint8 hat = 0;

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_SOUTH,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_A) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_EAST,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_B) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_WEST,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_X) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_NORTH,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_Y) != 0));

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_L) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_R) != 0));

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_BACK,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_VIEW) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_START,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_MENU) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_GUIDE,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_STEAM) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_QAM,
                               ((deckState->ulButtonsH & STEAMDECK_HBUTTON_QAM) != 0));

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_LEFT_STICK,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_L3) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_R3) != 0));

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_PADDLE1,
                               ((deckState->ulButtonsH & STEAMDECK_HBUTTON_R4) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_PADDLE1,
                               ((deckState->ulButtonsH & STEAMDECK_HBUTTON_L4) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_PADDLE2,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_R5) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_PADDLE2,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_L5) != 0));

        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_RIGHT_TOUCHPAD,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_RIGHT_PAD) != 0));
        SDL_SendJoystickButton(timestamp, joystick, SDL_GAMEPAD_BUTTON_STEAM_DECK_LEFT_TOUCHPAD,
                               ((deckState->ulButtonsL & STEAMDECK_LBUTTON_LEFT_PAD) != 0));

        SDL_SendJoystickCapSense(timestamp, joystick, SDL_GAMEPAD_CAPSENSE_RIGHT_STICK,
                                 ((deckState->ulButtonsH & STEAMDECK_HBUTTON_RSTICK_TOUCH) != 0));
        SDL_SendJoystickCapSense(timestamp, joystick, SDL_GAMEPAD_CAPSENSE_LEFT_STICK,
                                 ((deckState->ulButtonsH & STEAMDECK_HBUTTON_LSTICK_TOUCH) != 0));

        if (deckState->ulButtonsL & STEAMDECK_LBUTTON_DPAD_UP) {
            hat |= SDL_HAT_UP;
        }
        if (deckState->ulButtonsL & STEAMDECK_LBUTTON_DPAD_DOWN) {
            hat |= SDL_HAT_DOWN;
        }
        if (deckState->ulButtonsL & STEAMDECK_LBUTTON_DPAD_LEFT) {
            hat |= SDL_HAT_LEFT;
        }
        if (deckState->ulButtonsL & STEAMDECK_LBUTTON_DPAD_RIGHT) {
            hat |= SDL_HAT_RIGHT;
        }
        SDL_SendJoystickHat(timestamp, joystick, 0, hat);

        ctx->last_button_state = deckState->ulButtons;
    }

    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
                         (int)deckState->sTriggerRawL * 2 - 32768);
    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                         (int)deckState->sTriggerRawR * 2 - 32768);

    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_LEFTX,
                         deckState->sLeftStickX);
    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_LEFTY,
                         SDL_min(-deckState->sLeftStickY, SDL_MAX_SINT16));
    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_RIGHTX,
                         deckState->sRightStickX);
    SDL_SendJoystickAxis(timestamp, joystick, SDL_GAMEPAD_AXIS_RIGHTY,
                         SDL_min(-deckState->sRightStickY, SDL_MAX_SINT16));

    ctx->sensor_timestamp_ns += SDL_US_TO_NS(ctx->update_rate_us);

    values[0] = (deckState->sGyroX / 32768.0f) * (2000.0f * (SDL_PI_F / 180.0f));
    values[1] = (deckState->sGyroZ / 32768.0f) * (2000.0f * (SDL_PI_F / 180.0f));
    values[2] = (-deckState->sGyroY / 32768.0f) * (2000.0f * (SDL_PI_F / 180.0f));
    SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_GYRO, ctx->sensor_timestamp_ns, values, 3);

    values[0] = (deckState->sAccelX / 32768.0f) * 2.0f * SDL_STANDARD_GRAVITY;
    values[1] = (deckState->sAccelZ / 32768.0f) * 2.0f * SDL_STANDARD_GRAVITY;
    values[2] = (-deckState->sAccelY / 32768.0f) * 2.0f * SDL_STANDARD_GRAVITY;
    SDL_SendJoystickSensor(timestamp, joystick, SDL_SENSOR_ACCEL, ctx->sensor_timestamp_ns, values, 3);

    bool left_touch_down = (deckState->ulButtonsL & STEAMDECK_LBUTTON_LEFT_TOUCHPAD_TOUCH) ? true : false;
    bool right_touch_down = (deckState->ulButtonsL & STEAMDECK_LBUTTON_RIGHT_TOUCHPAD_TOUCH) ? true : false;
    if (left_touch_down || ctx->left_touch_down) {
        if (left_touch_down) {
            ctx->left_touch_x = deckState->sLeftPadX / 65536.0f + 0.5f;
            ctx->left_touch_y = -(float)deckState->sLeftPadY / 65536.0f + 0.5f;

        }
        SDL_SendJoystickTouchpad(timestamp, joystick, 0, 0,
                left_touch_down,
                ctx->left_touch_x,
                ctx->left_touch_y,
                deckState->sPressurePadLeft / 32768.0f);
        ctx->left_touch_down = left_touch_down;
    }
    if (right_touch_down || ctx->right_touch_down) {
        if (right_touch_down) {
            ctx->right_touch_x = deckState->sRightPadX / 65536.0f + 0.5f;
            ctx->right_touch_y = -(float)deckState->sRightPadY / 65536.0f + 0.5f;
        }
        SDL_SendJoystickTouchpad(timestamp, joystick, 1, 0,
                right_touch_down,
                ctx->right_touch_x,
                ctx->right_touch_y,
                deckState->sPressurePadRight / 32768.0f);
        ctx->right_touch_down = right_touch_down;
    }
}

/*****************************************************************************************************/

static void HIDAPI_DriverSteamDeck_RegisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_AddHintCallback(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, callback, userdata);
}

static void HIDAPI_DriverSteamDeck_UnregisterHints(SDL_HintCallback callback, void *userdata)
{
    SDL_RemoveHintCallback(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, callback, userdata);
}

static bool HIDAPI_DriverSteamDeck_IsEnabled(void)
{
    return SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK,
                              SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI, SDL_HIDAPI_DEFAULT));
}

static bool HIDAPI_DriverSteamDeck_IsSupportedDevice(
    SDL_HIDAPI_Device *device,
    const char *name,
    SDL_GamepadType type,
    Uint16 vendor_id,
    Uint16 product_id,
    Uint16 version,
    int interface_number,
    int interface_class,
    int interface_subclass,
    int interface_protocol)
{
    return SDL_IsJoystickSteamDeck(vendor_id, product_id);
}

static bool HIDAPI_DriverSteamDeck_InitDevice(SDL_HIDAPI_Device *device)
{
    int size;
    Uint8 data[64];
    SDL_DriverSteamDeck_Context *ctx;

    ctx = (SDL_DriverSteamDeck_Context *)SDL_calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return false;
    }

    // Always 1kHz according to USB descriptor, but actually about 4 ms.
    ctx->update_rate_us = 4000;

    device->context = ctx;

    // Read a report to see if this is the correct endpoint.
    // Mouse, Keyboard and Controller have the same VID/PID but
    // only the controller hidraw device receives hid reports.
    size = SDL_hid_read_timeout(device->dev, data, sizeof(data), 16);
    if (size == 0)
        return false;

    if (!DisableDeckLizardMode(device->dev))
        return false;

    HIDAPI_SetDeviceName(device, "Steam Deck");

    return HIDAPI_JoystickConnected(device, NULL);
}

static bool HIDAPI_DriverSteamDeck_UpdateDevice(SDL_HIDAPI_Device *device)
{
    SDL_DriverSteamDeck_Context *ctx = (SDL_DriverSteamDeck_Context *)device->context;
    SDL_Joystick *joystick = NULL;
    int r;
    Uint8 data[64];
    SteamDeckStateParsed deckState;

    if (device->num_joysticks > 0) {
        joystick = SDL_GetJoystickFromID(device->joysticks[0]);
        if (joystick == NULL) {
            return false;
        }
    } else {
        return false;
    }

    if (ctx->watchdog_counter++ > 200) {
        ctx->watchdog_counter = 0;
        if (!FeedDeckLizardWatchdog(device->dev))
            return false;
    }

    SDL_zeroa(data);

    do {
        r = SDL_hid_read(device->dev, data, sizeof(data));

        if (r < 0) {
            // Failed to read from controller
            HIDAPI_JoystickDisconnected(device, device->joysticks[0]);
            return false;
        } else if (SteamDeckParseStateReport(data, r, &deckState)) {
            HIDAPI_DriverSteamDeck_HandleState(device, joystick, &deckState);
        }
    } while (r > 0);

    return true;
}

static bool HIDAPI_DriverSteamDeck_OpenJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    SDL_DriverSteamDeck_Context *ctx = (SDL_DriverSteamDeck_Context *)device->context;
    float update_rate_in_hz = 1.0f / (float)(ctx->update_rate_us) * 1.0e6f;

    SDL_AssertJoysticksLocked();

    ctx->last_button_state = 0;

    // Initialize the joystick capabilities
    joystick->nbuttons = SDL_GAMEPAD_NUM_STEAM_DECK_BUTTONS;
    joystick->naxes = SDL_GAMEPAD_AXIS_COUNT;
    joystick->nhats = 1;

    SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_GYRO, update_rate_in_hz);
    SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_ACCEL, update_rate_in_hz);

    SDL_PrivateJoystickAddTouchpad(joystick, 1);
    SDL_PrivateJoystickAddTouchpad(joystick, 1);

    SDL_PrivateJoystickAddCapSense(joystick, SDL_GAMEPAD_CAPSENSE_LEFT_STICK);
    SDL_PrivateJoystickAddCapSense(joystick, SDL_GAMEPAD_CAPSENSE_RIGHT_STICK);

    return true;
}

static bool HIDAPI_DriverSteamDeck_RumbleJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    int rc;
    Uint8 buffer[HID_FEATURE_REPORT_BYTES + 1] = { 0 };

    buffer[1] = ID_TRIGGER_RUMBLE_CMD;
    buffer[3] = 0; // unRumbleType
    SteamDeckStoreU16LE(buffer + 4, HAPTIC_INTENSITY_SYSTEM);
    SteamDeckStoreU16LE(buffer + 6, low_frequency_rumble);
    SteamDeckStoreU16LE(buffer + 8, high_frequency_rumble);
    buffer[10] = (Uint8)(Sint8)2; // nLeftGain
    buffer[11] = (Uint8)(Sint8)0; // nRightGain

    rc = SDL_hid_send_feature_report(device->dev, buffer, sizeof(buffer));
    if (rc != sizeof(buffer))
        return false;
    return true;
}

static Uint32 HIDAPI_DriverSteamDeck_GetJoystickCapabilities(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    return SDL_JOYSTICK_CAP_RUMBLE;
}

static bool HIDAPI_DriverSteamDeck_SendJoystickEffect(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, const void *data, int size)
{
    if (size == HID_FEATURE_REPORT_BYTES + 1) {
        int rc = SDL_hid_send_feature_report(device->dev, data, size);
        if (rc != size) {
            return false;
        }
        return true;
    }
    return SDL_Unsupported();
}

static bool HIDAPI_DriverSteamDeck_SetSensorsEnabled(SDL_HIDAPI_Device *device, SDL_Joystick *joystick, bool enabled)
{
    // On steam deck, sensors are enabled by default. Nothing to do here.
    return true;
}

static void HIDAPI_DriverSteamDeck_CloseJoystick(SDL_HIDAPI_Device *device, SDL_Joystick *joystick)
{
    // Lizard mode id automatically re-enabled by watchdog. Nothing to do here.
}

SDL_HIDAPI_DeviceDriver SDL_HIDAPI_DriverSteamDeck = {
    .name = SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK,
    .enabled = true,
    .RegisterHints = HIDAPI_DriverSteamDeck_RegisterHints,
    .UnregisterHints = HIDAPI_DriverSteamDeck_UnregisterHints,
    .IsEnabled = HIDAPI_DriverSteamDeck_IsEnabled,
    .IsSupportedDevice = HIDAPI_DriverSteamDeck_IsSupportedDevice,
    .InitDevice = HIDAPI_DriverSteamDeck_InitDevice,
    .UpdateDevice = HIDAPI_DriverSteamDeck_UpdateDevice,
    .OpenJoystick = HIDAPI_DriverSteamDeck_OpenJoystick,
    .RumbleJoystick = HIDAPI_DriverSteamDeck_RumbleJoystick,
    .GetJoystickCapabilities = HIDAPI_DriverSteamDeck_GetJoystickCapabilities,
    .SendJoystickEffect = HIDAPI_DriverSteamDeck_SendJoystickEffect,
    .SetJoystickSensorsEnabled = HIDAPI_DriverSteamDeck_SetSensorsEnabled,
    .CloseJoystick = HIDAPI_DriverSteamDeck_CloseJoystick,
};

#endif // SDL_JOYSTICK_HIDAPI_STEAMDECK

#endif // SDL_JOYSTICK_HIDAPI
