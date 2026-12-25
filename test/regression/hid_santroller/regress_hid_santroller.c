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

/* White-box bounds, alignment, and overflow regression tests for Santroller HIDAPI packet handlers */

#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI
#include "joystick/hidapi/SDL_hidapijoystick_c.h"
#endif

#ifdef SDL_JOYSTICK_HIDAPI_SANTROLLER

/* Capture emitted joystick events without needing a real HID device */
static int recorded_axes_calls;
static Sint16 recorded_axes[8];
static int recorded_buttons_calls;
static bool recorded_buttons[32];
static int recorded_hat_calls;
static Uint8 recorded_hat;

static void ResetRecordedState(void)
{
    recorded_axes_calls = 0;
    SDL_zeroa(recorded_axes);
    recorded_buttons_calls = 0;
    SDL_zeroa(recorded_buttons);
    recorded_hat_calls = 0;
    recorded_hat = SDL_HAT_CENTERED;
}

static void TestSendJoystickAxis(Uint64 timestamp, SDL_Joystick *joystick, Uint8 axis, Sint16 value)
{
    (void)timestamp;
    (void)joystick;
    ++recorded_axes_calls;
    if (axis < SDL_arraysize(recorded_axes)) {
        recorded_axes[axis] = value;
    }
}

static void TestSendJoystickButton(Uint64 timestamp, SDL_Joystick *joystick, Uint8 button, bool down)
{
    (void)timestamp;
    (void)joystick;
    ++recorded_buttons_calls;
    if (button < SDL_arraysize(recorded_buttons)) {
        recorded_buttons[button] = down;
    }
}

static void TestSendJoystickHat(Uint64 timestamp, SDL_Joystick *joystick, Uint8 hat, Uint8 value)
{
    (void)timestamp;
    (void)joystick;
    (void)hat;
    ++recorded_hat_calls;
    recorded_hat = value;
}

#define SDL_SendJoystickAxis   TestSendJoystickAxis
#define SDL_SendJoystickButton TestSendJoystickButton
#define SDL_SendJoystickHat    TestSendJoystickHat
#define SDL_HIDAPI_DriverSantroller SDL_HIDAPI_DriverSantroller_test_copy
#include "joystick/hidapi/SDL_hidapi_santroller.c"
#undef SDL_HIDAPI_DriverSantroller
#undef SDL_SendJoystickAxis
#undef SDL_SendJoystickButton
#undef SDL_SendJoystickHat

#endif /* SDL_JOYSTICK_HIDAPI_SANTROLLER */

#include "regression.h"

#ifdef SDL_JOYSTICK_HIDAPI_SANTROLLER

typedef void (*SantrollerHandlerFn)(SDL_Joystick *, SDL_DriverSantroller_Context *, const Uint8 *, int);

static void truncated_packets_all_handlers(void)
{
    static const struct
    {
        SantrollerHandlerFn fn;
        int min_size;
    } handlers[] = {
        { HIDAPI_DriverSantroller_HandleStatePacketNew, SANTROLLER_NEW_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldGamepad, SANTROLLER_OLD_GAMEPAD_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldStageKit, SANTROLLER_OLD_STAGE_KIT_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldGuitarHeroGuitar, SANTROLLER_OLD_GH_GUITAR_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldRockBandGuitar, SANTROLLER_OLD_RB_GUITAR_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldGuitarHeroDrums, SANTROLLER_OLD_GH_DRUMS_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldRockBandDrums, SANTROLLER_OLD_RB_DRUMS_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldLiveGuitar, SANTROLLER_OLD_LIVE_GUITAR_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldTurntable, SANTROLLER_OLD_TURNTABLE_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldProGuitar, SANTROLLER_OLD_PRO_GUITAR_PACKET_SIZE },
        { HIDAPI_DriverSantroller_HandleStatePacketOldProKeys, SANTROLLER_OLD_PRO_KEYS_PACKET_SIZE },
    };

    for (size_t h = 0; h < SDL_arraysize(handlers); ++h) {
        SDL_DriverSantroller_Context ctx;
        SDL_zero(ctx);

        /* Every truncated length [0 .. min_size - 1] in an exact-sized heap buffer must be a clean no-op */
        for (int len = 0; len < handlers[h].min_size; ++len) {
            Uint8 *buf = (Uint8 *)SDL_malloc((size_t)(len > 0 ? len : 1));
            REQUIRE(buf != NULL);
            SDL_memset(buf, 0xFF, (size_t)(len > 0 ? len : 1));
            if (len > 0) {
                buf[0] = SANTROLLER_DEVICE_REPORT_ID_JOYSTICK_INPUT;
            }
            ResetRecordedState();
            handlers[h].fn(NULL, &ctx, buf, len);
            CHECK_INT(recorded_axes_calls, 0);
            CHECK_INT(recorded_buttons_calls, 0);
            CHECK_INT(recorded_hat_calls, 0);
            SDL_free(buf);
        }

        /* Exact min_size packet must be accepted and produce axis updates */
        Uint8 *exact = (Uint8 *)SDL_calloc(1, (size_t)handlers[h].min_size);
        REQUIRE(exact != NULL);
        exact[0] = SANTROLLER_DEVICE_REPORT_ID_JOYSTICK_INPUT;
        ResetRecordedState();
        handlers[h].fn(NULL, &ctx, exact, handlers[h].min_size);
        CHECK(recorded_axes_calls > 0);
        SDL_free(exact);
    }
}

static void new_format_unaligned_le(void)
{
    Uint8 backing[32];

    for (int offset = 0; offset < 4; ++offset) {
        Uint8 *pkt = backing + offset;
        SDL_DriverSantroller_Context ctx;

        SDL_memset(backing, 0xAA, sizeof(backing));
        SDL_memset(pkt, 0, SANTROLLER_NEW_PACKET_SIZE);
        pkt[0] = SANTROLLER_DEVICE_REPORT_ID_JOYSTICK_INPUT;
        pkt[2] = 0x15; /* dpad bits UP+LEFT (0x05) or hat 5 (LEFTDOWN), START (0x10) */
        pkt[3] = 0x19; /* LEFT_SHOULDER (0x01) + MISC1 (0x08) + SOUTH (0x10) */
        pkt[4] = 0xFF; /* LT = +32767 */
        pkt[5] = 0x00; /* RT = -32768 */
        /* LEFTX = 1234 (0x04D2) LE */
        pkt[6] = 0xD2;
        pkt[7] = 0x04;
        /* LEFTY = -5678 (0xE9D2) LE */
        pkt[8] = 0xD2;
        pkt[9] = 0xE9;
        /* RIGHTX = -32768 (0x8000) LE */
        pkt[10] = 0x00;
        pkt[11] = 0x80;
        /* RIGHTY = 32767 (0x7FFF) LE */
        pkt[12] = 0xFF;
        pkt[13] = 0x7F;

        SDL_zero(ctx);
        ctx.dpad_as_buttons = true;
        ctx.y_axis_inverted = false;
        ResetRecordedState();
        HIDAPI_DriverSantroller_HandleStatePacketNew(NULL, &ctx, pkt, SANTROLLER_NEW_PACKET_SIZE);
        CHECK_INT(recorded_hat, SDL_HAT_LEFTUP);
        CHECK(recorded_buttons[SDL_GAMEPAD_BUTTON_START]);
        CHECK(recorded_buttons[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER]);
        CHECK(recorded_buttons[11]); /* MISC1 must map to button 11 (< buttons_count == 12) */
        CHECK(recorded_buttons[SDL_GAMEPAD_BUTTON_SOUTH]);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER], 32767);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER], -32768);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_LEFTX], 1234);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_LEFTY], -5678);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_RIGHTX], -32768);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_RIGHTY], 32767);

        /* With y_axis_inverted = true, LEFTY and RIGHTY are bitwise inverted cleanly */
        SDL_zero(ctx);
        ctx.y_axis_inverted = true;
        ResetRecordedState();
        HIDAPI_DriverSantroller_HandleStatePacketNew(NULL, &ctx, pkt, SANTROLLER_NEW_PACKET_SIZE);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_LEFTY], 5677);
        CHECK_INT(recorded_axes[SDL_GAMEPAD_AXIS_RIGHTY], -32768);
    }
}

static void gh_guitar_whammy_bounds(void)
{
    SDL_DriverSantroller_Context ctx;
    Uint8 pkt[SANTROLLER_OLD_GH_GUITAR_PACKET_SIZE];

    SDL_zero(ctx);
    SDL_zeroa(pkt);
    pkt[0] = SANTROLLER_DEVICE_REPORT_ID_JOYSTICK_INPUT;

    /* Verify monotonic, non-wrapping Sint16 output across all 256 byte values */
    Sint16 prev = SDL_JOYSTICK_AXIS_MIN;
    for (int v = 0; v <= 255; ++v) {
        pkt[5] = (Uint8)v;
        ResetRecordedState();
        HIDAPI_DriverSantroller_HandleStatePacketOldGuitarHeroGuitar(NULL, &ctx, pkt, sizeof(pkt));
        Sint16 cur = recorded_axes[SDL_GAMEPAD_AXIS_LEFTX];
        CHECK(cur >= prev);
        if (v == 0x00) {
            CHECK_INT(cur, SDL_JOYSTICK_AXIS_MIN);
        } else if (v == 0x80) {
            CHECK_INT(cur, 0);
        } else if (v == 0xFF) {
            CHECK_INT(cur, 32639);
        }
        prev = cur;
    }
}

static void old_handlers_ubsan_clean(void)
{
    static const SantrollerHandlerFn old_handlers[] = {
        HIDAPI_DriverSantroller_HandleStatePacketOldGamepad,
        HIDAPI_DriverSantroller_HandleStatePacketOldStageKit,
        HIDAPI_DriverSantroller_HandleStatePacketOldGuitarHeroGuitar,
        HIDAPI_DriverSantroller_HandleStatePacketOldRockBandGuitar,
        HIDAPI_DriverSantroller_HandleStatePacketOldGuitarHeroDrums,
        HIDAPI_DriverSantroller_HandleStatePacketOldRockBandDrums,
        HIDAPI_DriverSantroller_HandleStatePacketOldLiveGuitar,
        HIDAPI_DriverSantroller_HandleStatePacketOldTurntable,
        HIDAPI_DriverSantroller_HandleStatePacketOldProGuitar,
        HIDAPI_DriverSantroller_HandleStatePacketOldProKeys,
    };
    static const Uint8 patterns[3] = { 0x00, 0xFF, 0xA5 };

    for (size_t h = 0; h < SDL_arraysize(old_handlers); ++h) {
        SDL_DriverSantroller_Context ctx;
        Uint8 pkt[32];
        SDL_zero(ctx);
        for (size_t p = 0; p < SDL_arraysize(patterns); ++p) {
            SDL_memset(pkt, patterns[p], sizeof(pkt));
            pkt[0] = SANTROLLER_DEVICE_REPORT_ID_JOYSTICK_INPUT;
            ResetRecordedState();
            old_handlers[h](NULL, &ctx, pkt, sizeof(pkt));
            CHECK(recorded_axes_calls > 0);
        }
    }
}

static void guid_signature_subtype_decoding(void)
{
    SDL_GUID guid;

    /* Santroller signature 's' must be recognized and decoded via SDL_GetJoystickGUIDDriverSignature */
    guid = SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1209, 0x2883, 0x0100, NULL, "Santroller", 's', SDL_SANTROLLER_SUBTYPE_GUITAR_HERO_GUITAR);
    CHECK(SDL_IsJoystickSantroller(guid));
    CHECK(!SDL_IsJoystickXpad360(guid));
    CHECK(!SDL_IsJoystickXInput(guid));
    CHECK_INT(SDL_GetJoystickTypeForSantrollerSubType(guid.data[15]), SDL_JOYSTICK_TYPE_GUITAR);

    /* Wired Xbox 360 xpad signature 'k' must be recognized and decoded cleanly */
    guid = SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x045e, 0x028e, 0x0114, NULL, "Xbox 360", 'k', SDL_XINPUT_SUBTYPE_DRUMS);
    CHECK(SDL_IsJoystickXpad360(guid));
    CHECK(!SDL_IsJoystickSantroller(guid));
    CHECK(!SDL_IsJoystickXInput(guid));
    CHECK_INT(SDL_GetJoystickTypeForXInputSubType(guid.data[15]), SDL_JOYSTICK_TYPE_DRUM_KIT);

    /* Name-only GUID whose 11-byte name places 's' or 'k' at byte 14 must NOT false-positive */
    guid = SDL_CreateJoystickGUIDForName("1234567890s");
    CHECK(!SDL_IsJoystickSantroller(guid));
    CHECK(!SDL_IsJoystickXpad360(guid));

    guid = SDL_CreateJoystickGUIDForName("1234567890k");
    CHECK(!SDL_IsJoystickSantroller(guid));
    CHECK(!SDL_IsJoystickXpad360(guid));
}

#else

static void truncated_packets_all_handlers(void) { SKIP("HIDAPI Santroller driver not enabled"); }
static void new_format_unaligned_le(void) { SKIP("HIDAPI Santroller driver not enabled"); }
static void gh_guitar_whammy_bounds(void) { SKIP("HIDAPI Santroller driver not enabled"); }
static void old_handlers_ubsan_clean(void) { SKIP("HIDAPI Santroller driver not enabled"); }
static void guid_signature_subtype_decoding(void) { SKIP("HIDAPI Santroller driver not enabled"); }

#endif /* SDL_JOYSTICK_HIDAPI_SANTROLLER */

static const RegressionCase cases[] = {
    { "truncated_packets_all_handlers", truncated_packets_all_handlers },
    { "new_format_unaligned_le", new_format_unaligned_le },
    { "gh_guitar_whammy_bounds", gh_guitar_whammy_bounds },
    { "old_handlers_ubsan_clean", old_handlers_ubsan_clean },
    { "guid_signature_subtype_decoding", guid_signature_subtype_decoding },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
