/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* White-box alignment, endianness, and bounds tests for Steam Controller HIDAPI report parsing */

#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_HIDAPI
#include "joystick/hidapi/SDL_hidapijoystick_c.h"
#endif

#ifdef SDL_JOYSTICK_HIDAPI_STEAM
/* Include SDL_hidapi_steam.c directly under a renamed driver symbol so we can invoke
   UpdateSteamControllerState() and UpdateBLESteamControllerState() on misaligned buffers. */
#define SDL_HIDAPI_DriverSteam SDL_HIDAPI_DriverSteam_test_copy
#include "joystick/hidapi/SDL_hidapi_steam.c"
#undef SDL_HIDAPI_DriverSteam
#endif

#ifdef SDL_JOYSTICK_HIDAPI_STEAMDECK
#define SDL_HIDAPI_DriverSteamDeck SDL_HIDAPI_DriverSteamDeck_test_copy
#include "joystick/hidapi/SDL_hidapi_steamdeck.c"
#undef SDL_HIDAPI_DriverSteamDeck
#endif

#ifdef SDL_JOYSTICK_HIDAPI_STEAM_TRITON
#define SDL_HIDAPI_DriverSteamTriton SDL_HIDAPI_DriverSteamTriton_test_copy
#include "joystick/hidapi/SDL_hidapi_steam_triton.c"
#undef SDL_HIDAPI_DriverSteamTriton
#endif

#include "regression.h"

static void WriteU16LE(Uint8 *p, Uint16 v)
{
    p[0] = (Uint8)(v & 0xFF);
    p[1] = (Uint8)((v >> 8) & 0xFF);
}

static void WriteU32LE(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)(v & 0xFF);
    p[1] = (Uint8)((v >> 8) & 0xFF);
    p[2] = (Uint8)((v >> 16) & 0xFF);
    p[3] = (Uint8)((v >> 24) & 0xFF);
}

static void WriteU64LE(Uint8 *p, Uint64 v)
{
    WriteU32LE(p, (Uint32)(v & 0xFFFFFFFFU));
    WriteU32LE(p + 4, (Uint32)(v >> 32));
}

#ifdef SDL_JOYSTICK_HIDAPI_STEAM

static void state_unaligned_and_bounds(void)
{
    Uint8 backing[64];
    int offset, len, gyro_mode;

    /* Test ID_CONTROLLER_STATE across all 4 byte alignments */
    for (offset = 0; offset < 4; ++offset) {
        Uint8 *pkt = backing + offset;
        SteamControllerStateInternal_t state;

        SDL_memset(backing, 0xCC, sizeof(backing));
        SDL_memset(pkt, 0, VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_STATE_SIZE);
        WriteU16LE(pkt + 0, k_ValveInReportMsgVersion);
        pkt[2] = ID_CONTROLLER_STATE;
        pkt[3] = VALVE_CONTROLLER_STATE_SIZE;

        WriteU32LE(pkt + 4 + 0, 0x12345678U);
        WriteU64LE(pkt + 4 + 4, (Uint64)STEAM_BUTTON_SOUTH_MASK | ((Uint64)0x80U << 24) | ((Uint64)0x40U << 32));
        WriteU16LE(pkt + 4 + 12, (Uint16)(Sint16)1234);  /* sLeftPadX -> stick X (fingerdown=0) */
        WriteU16LE(pkt + 4 + 14, (Uint16)(Sint16)-5678); /* sLeftPadY -> stick Y */
        WriteU16LE(pkt + 4 + 16, (Uint16)(Sint16)400);   /* sRightPadX */
        WriteU16LE(pkt + 4 + 18, (Uint16)(Sint16)-300);  /* sRightPadY */
        WriteU16LE(pkt + 4 + 24, (Uint16)(Sint16)111);   /* sAccelX */
        WriteU16LE(pkt + 4 + 26, (Uint16)(Sint16)-222);  /* sAccelY */
        WriteU16LE(pkt + 4 + 28, (Uint16)(Sint16)333);   /* sAccelZ */
        WriteU16LE(pkt + 4 + 30, (Uint16)(Sint16)-444);  /* sGyroX */
        WriteU16LE(pkt + 4 + 32, (Uint16)(Sint16)555);   /* sGyroY */
        WriteU16LE(pkt + 4 + 34, (Uint16)(Sint16)-666);  /* sGyroZ */
        WriteU16LE(pkt + 4 + 36, (Uint16)(Sint16)1000);  /* sGyroQuatW */
        WriteU16LE(pkt + 4 + 38, (Uint16)(Sint16)-2000); /* sGyroQuatX */
        WriteU16LE(pkt + 4 + 40, (Uint16)(Sint16)3000);  /* sGyroQuatY */
        WriteU16LE(pkt + 4 + 42, (Uint16)(Sint16)-4000); /* sGyroQuatZ */

        /* Every truncated length must cleanly fail */
        for (len = 0; len < VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_STATE_SIZE; ++len) {
            SDL_zero(state);
            CHECK(!UpdateSteamControllerState(pkt, len, &state));
        }

        SDL_zero(state);
        CHECK(UpdateSteamControllerState(pkt, VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_STATE_SIZE, &state));
        CHECK_INT(state.unPacketNum, 0x12345678);
        CHECK(state.ulButtons == STEAM_BUTTON_SOUTH_MASK);
        CHECK_INT(state.sLeftStickX, 1234);
        CHECK_INT(state.sLeftStickY, -5678);
        CHECK_INT(state.sAccelX, 111);
        CHECK_INT(state.sAccelY, -222);
        CHECK_INT(state.sAccelZ, 333);
        CHECK_INT(state.sGyroX, -444);
        CHECK_INT(state.sGyroY, 555);
        CHECK_INT(state.sGyroZ, -666);
        CHECK(state.sGyroQuatW == 1000.0f);
        CHECK(state.sGyroQuatX == -2000.0f);
        CHECK(state.sGyroQuatY == 3000.0f);
        CHECK(state.sGyroQuatZ == -4000.0f);
        CHECK(state.sTriggerL > 0);
        CHECK(state.sTriggerR > 0);
    }

    /* Test ID_CONTROLLER_BLE_STATE (sGyro starts at odd offset 25!) across alignments & gyro modes */
    for (offset = 0; offset < 4; ++offset) {
        for (gyro_mode = 1; gyro_mode <= 3; ++gyro_mode) {
            Uint8 *pkt = backing + offset;
            SteamControllerStateInternal_t state;

            SDL_memset(backing, 0xCC, sizeof(backing));
            SDL_memset(pkt, 0, VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_BLE_STATE_SIZE);
            WriteU16LE(pkt + 0, k_ValveInReportMsgVersion);
            pkt[2] = ID_CONTROLLER_BLE_STATE;
            pkt[3] = VALVE_CONTROLLER_BLE_STATE_SIZE;
            WriteU32LE(pkt + 4 + 0, (Uint32)(100 + offset * 10 + gyro_mode));
            pkt[4 + 20] = (Uint8)gyro_mode;
            WriteU16LE(pkt + 4 + 21, (Uint16)(Sint16)101);
            WriteU16LE(pkt + 4 + 23, (Uint16)(Sint16)-202);
            WriteU16LE(pkt + 4 + 25, (Uint16)(Sint16)303);
            WriteU16LE(pkt + 4 + 27, (Uint16)(Sint16)-404);

            for (len = 0; len < VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_BLE_STATE_SIZE; ++len) {
                SDL_zero(state);
                CHECK(!UpdateSteamControllerState(pkt, len, &state));
            }

            SDL_zero(state);
            CHECK(UpdateSteamControllerState(pkt, VALVE_IN_REPORT_HEADER_SIZE + VALVE_CONTROLLER_BLE_STATE_SIZE, &state));
            if (gyro_mode == 1) {
                CHECK(state.sGyroQuatW == 101.0f);
                CHECK(state.sGyroQuatX == -202.0f);
                CHECK(state.sGyroQuatY == 303.0f);
                CHECK(state.sGyroQuatZ == -404.0f);
            } else if (gyro_mode == 2) {
                CHECK_INT(state.sAccelX, 101);
                CHECK_INT(state.sAccelY, -202);
                CHECK_INT(state.sAccelZ, 303);
            } else {
                CHECK_INT(state.sGyroX, 101);
                CHECK_INT(state.sGyroY, -202);
                CHECK_INT(state.sGyroZ, 303);
            }
        }
    }
}

static void ble_chunks_unaligned_and_bounds(void)
{
    Uint8 backing[64];
    int offset, len;

    for (offset = 0; offset < 4; ++offset) {
        Uint8 *pkt = backing + offset;
        SteamControllerStateInternal_t state;
        Uint32 mask = k_EBLEButtonChunk1 | k_EBLEButtonChunk2 | k_EBLEButtonChunk3 |
                      k_EBLELeftJoystickChunk | k_EBLELeftTrackpadChunk | k_EBLERightTrackpadChunk |
                      k_EBLEIMUAccelChunk | k_EBLEIMUGyroChunk | k_EBLEIMUQuatChunk;
        int pos = 0;
        const float q[4] = { 1.5f, -2.5f, 3.5f, -4.5f };

        SDL_memset(backing, 0xCC, sizeof(backing));
        pkt[pos++] = (Uint8)(k_EBLEReportState | (mask & 0xF0));
        pkt[pos++] = (Uint8)((mask >> 8) & 0xFF);
        /* ButtonChunk1: 3 bytes */
        pkt[pos++] = 0x80; /* STEAM_BUTTON_SOUTH_MASK */
        pkt[pos++] = 0x01; /* STEAM_DPAD_UP_MASK */
        pkt[pos++] = 0x00;
        /* ButtonChunk2: 2 bytes triggers */
        pkt[pos++] = 0x7F;
        pkt[pos++] = 0x3F;
        /* ButtonChunk3: 3 bytes high buttons */
        pkt[pos++] = 0x11;
        pkt[pos++] = 0x22;
        pkt[pos++] = 0x33;
        /* LeftJoystick: 4 bytes */
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-1234);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)5678);
        pos += 2;
        /* LeftTrackpad: 4 bytes */
        WriteU16LE(pkt + pos, (Uint16)(Sint16)100);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-100);
        pos += 2;
        /* RightTrackpad: 4 bytes */
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-200);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)200);
        pos += 2;
        /* Accel: 6 bytes */
        WriteU16LE(pkt + pos, (Uint16)(Sint16)10);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-20);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)30);
        pos += 2;
        /* Gyro: 6 bytes */
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-40);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)50);
        pos += 2;
        WriteU16LE(pkt + pos, (Uint16)(Sint16)-60);
        pos += 2;
        /* Quat: 16 bytes (4 LE floats) */
        for (int qi = 0; qi < 4; ++qi) {
            Uint32 bits;
            SDL_memcpy(&bits, &q[qi], sizeof(bits));
            WriteU32LE(pkt + pos, bits);
            pos += 4;
        }

        /* Every truncated size must return false without over-reading */
        for (len = 0; len < pos; ++len) {
            SDL_zero(state);
            CHECK(!UpdateSteamControllerState(pkt, len, &state));
        }

        SDL_zero(state);
        CHECK(UpdateSteamControllerState(pkt, pos, &state));
        CHECK(state.ulButtons == (0x3322110000000180ULL));
        CHECK_INT(state.sLeftStickX, -1234);
        CHECK_INT(state.sLeftStickY, 5678);
        CHECK_INT(state.sAccelX, 10);
        CHECK_INT(state.sAccelY, -20);
        CHECK_INT(state.sAccelZ, 30);
        CHECK_INT(state.sGyroX, -40);
        CHECK_INT(state.sGyroY, 50);
        CHECK_INT(state.sGyroZ, -60);
        CHECK(state.sGyroQuatW == 1.5f);
        CHECK(state.sGyroQuatX == -2.5f);
        CHECK(state.sGyroQuatY == 3.5f);
        CHECK(state.sGyroQuatZ == -4.5f);
    }
}

#else

static void state_unaligned_and_bounds(void)
{
    SKIP("SDL was built without SDL_JOYSTICK_HIDAPI_STEAM");
}

static void ble_chunks_unaligned_and_bounds(void)
{
    SKIP("SDL was built without SDL_JOYSTICK_HIDAPI_STEAM");
}

#endif

#ifdef SDL_JOYSTICK_HIDAPI_STEAMDECK

static void steamdeck_unaligned_and_bounds(void)
{
    Uint8 backing[80];
    int offset, len;

    for (offset = 0; offset < 4; ++offset) {
        Uint8 *pkt = backing + offset;
        SteamDeckStateParsed parsed;

        SDL_memset(backing, 0xCC, sizeof(backing));
        SDL_memset(pkt, 0, 64);
        WriteU16LE(pkt + 0, k_ValveInReportMsgVersion);
        pkt[2] = ID_CONTROLLER_DECK_STATE;
        pkt[3] = 64;

        WriteU32LE(pkt + 4 + 0, 0xCAFEBABEU);
        WriteU32LE(pkt + 4 + 4, STEAMDECK_LBUTTON_A | STEAMDECK_LBUTTON_DPAD_UP);
        WriteU32LE(pkt + 4 + 8, STEAMDECK_HBUTTON_QAM | STEAMDECK_HBUTTON_L4);
        WriteU16LE(pkt + 4 + 12, (Uint16)(Sint16)-1000); /* sLeftPadX */
        WriteU16LE(pkt + 4 + 14, (Uint16)(Sint16)2000);  /* sLeftPadY */
        WriteU16LE(pkt + 4 + 16, (Uint16)(Sint16)3000);  /* sRightPadX */
        WriteU16LE(pkt + 4 + 18, (Uint16)(Sint16)-4000); /* sRightPadY */
        WriteU16LE(pkt + 4 + 20, (Uint16)(Sint16)11);    /* sAccelX */
        WriteU16LE(pkt + 4 + 22, (Uint16)(Sint16)-22);   /* sAccelY */
        WriteU16LE(pkt + 4 + 24, (Uint16)(Sint16)33);    /* sAccelZ */
        WriteU16LE(pkt + 4 + 26, (Uint16)(Sint16)-44);   /* sGyroX */
        WriteU16LE(pkt + 4 + 28, (Uint16)(Sint16)55);    /* sGyroY */
        WriteU16LE(pkt + 4 + 30, (Uint16)(Sint16)-66);   /* sGyroZ */
        WriteU16LE(pkt + 4 + 40, 12345U);                /* sTriggerRawL */
        WriteU16LE(pkt + 4 + 42, 54321U);                /* sTriggerRawR */
        WriteU16LE(pkt + 4 + 44, (Uint16)(Sint16)-1234); /* sLeftStickX */
        WriteU16LE(pkt + 4 + 46, (Uint16)(Sint16)2345);  /* sLeftStickY */
        WriteU16LE(pkt + 4 + 48, (Uint16)(Sint16)-3456); /* sRightStickX */
        WriteU16LE(pkt + 4 + 50, (Uint16)(Sint16)4567);  /* sRightStickY */
        WriteU16LE(pkt + 4 + 52, 7777U);                 /* sPressurePadLeft */
        WriteU16LE(pkt + 4 + 54, 8888U);                 /* sPressurePadRight */

        for (len = 0; len < 64; ++len) {
            SDL_zero(parsed);
            CHECK(!SteamDeckParseStateReport(pkt, len, &parsed));
        }

        SDL_zero(parsed);
        CHECK(SteamDeckParseStateReport(pkt, 64, &parsed));
        CHECK(parsed.unPacketNum == 0xCAFEBABEU);
        CHECK(parsed.ulButtonsL == (STEAMDECK_LBUTTON_A | STEAMDECK_LBUTTON_DPAD_UP));
        CHECK(parsed.ulButtonsH == (STEAMDECK_HBUTTON_QAM | STEAMDECK_HBUTTON_L4));
        CHECK(parsed.ulButtons == (((Uint64)parsed.ulButtonsH << 32) | parsed.ulButtonsL));
        CHECK_INT(parsed.sLeftPadX, -1000);
        CHECK_INT(parsed.sLeftPadY, 2000);
        CHECK_INT(parsed.sRightPadX, 3000);
        CHECK_INT(parsed.sRightPadY, -4000);
        CHECK_INT(parsed.sAccelX, 11);
        CHECK_INT(parsed.sAccelY, -22);
        CHECK_INT(parsed.sAccelZ, 33);
        CHECK_INT(parsed.sGyroX, -44);
        CHECK_INT(parsed.sGyroY, 55);
        CHECK_INT(parsed.sGyroZ, -66);
        CHECK_INT(parsed.sTriggerRawL, 12345);
        CHECK_INT(parsed.sTriggerRawR, 54321);
        CHECK_INT(parsed.sLeftStickX, -1234);
        CHECK_INT(parsed.sLeftStickY, 2345);
        CHECK_INT(parsed.sRightStickX, -3456);
        CHECK_INT(parsed.sRightStickY, 4567);
        CHECK_INT(parsed.sPressurePadLeft, 7777);
        CHECK_INT(parsed.sPressurePadRight, 8888);
    }
}

#else

static void steamdeck_unaligned_and_bounds(void)
{
    SKIP("SDL was built without SDL_JOYSTICK_HIDAPI_STEAMDECK");
}

#endif

#ifdef SDL_JOYSTICK_HIDAPI_STEAM_TRITON

static void triton_unaligned_and_bounds(void)
{
    Uint8 backing[80];
    int offset, len;

    for (offset = 0; offset < 4; ++offset) {
        Uint8 *pkt = backing + offset;
        TritonStateParsed parsed;

        /* Standard 32-bit IMU timestamp format (TritonMTUNoQuat_t) */
        SDL_memset(backing, 0xCC, sizeof(backing));
        SDL_memset(pkt, 0, TRITON_MTU_NO_QUAT_SIZE);
        pkt[0] = 0x42; /* seq_num */
        WriteU32LE(pkt + 1, TRITON_LBUTTON_A | TRITON_HBUTTON_QAM);
        WriteU16LE(pkt + 5, (Uint16)(Sint16)1000);
        WriteU16LE(pkt + 7, (Uint16)(Sint16)2000);
        WriteU16LE(pkt + 9, (Uint16)(Sint16)-3000);
        WriteU16LE(pkt + 11, (Uint16)(Sint16)4000);
        WriteU16LE(pkt + 13, (Uint16)(Sint16)-5000);
        WriteU16LE(pkt + 15, (Uint16)(Sint16)6000);
        WriteU16LE(pkt + 17, (Uint16)(Sint16)-700);
        WriteU16LE(pkt + 19, (Uint16)(Sint16)800);
        WriteU16LE(pkt + 21, 900U);
        WriteU16LE(pkt + 23, (Uint16)(Sint16)-1000);
        WriteU16LE(pkt + 25, (Uint16)(Sint16)1100);
        WriteU16LE(pkt + 27, 1200U);
        WriteU32LE(pkt + 29, 0x01020304U);
        WriteU16LE(pkt + 33, (Uint16)(Sint16)12);
        WriteU16LE(pkt + 35, (Uint16)(Sint16)-23);
        WriteU16LE(pkt + 37, (Uint16)(Sint16)34);
        WriteU16LE(pkt + 39, (Uint16)(Sint16)-45);
        WriteU16LE(pkt + 41, (Uint16)(Sint16)56);
        WriteU16LE(pkt + 43, (Uint16)(Sint16)-67);

        for (len = 0; len < TRITON_MTU_NO_QUAT_SIZE; ++len) {
            SDL_zero(parsed);
            CHECK(!TritonParseStatePayload(pkt, len, false, &parsed));
        }

        SDL_zero(parsed);
        CHECK(TritonParseStatePayload(pkt, TRITON_MTU_NO_QUAT_SIZE, false, &parsed));
        CHECK_INT(parsed.seq_num, 0x42);
        CHECK(parsed.buttons == (TRITON_LBUTTON_A | TRITON_HBUTTON_QAM));
        CHECK_INT(parsed.sTriggerLeft, 1000);
        CHECK_INT(parsed.sTriggerRight, 2000);
        CHECK_INT(parsed.sLeftStickX, -3000);
        CHECK_INT(parsed.sLeftStickY, 4000);
        CHECK_INT(parsed.sRightStickX, -5000);
        CHECK_INT(parsed.sRightStickY, 6000);
        CHECK_INT(parsed.sLeftPadX, -700);
        CHECK_INT(parsed.sLeftPadY, 800);
        CHECK_INT(parsed.unPressureLeft, 900);
        CHECK_INT(parsed.sRightPadX, -1000);
        CHECK_INT(parsed.sRightPadY, 1100);
        CHECK_INT(parsed.unPressureRight, 1200);
        CHECK(parsed.imu_timestamp == 0x01020304U);
        CHECK_INT(parsed.sAccelX, 12);
        CHECK_INT(parsed.sAccelY, -23);
        CHECK_INT(parsed.sAccelZ, 34);
        CHECK_INT(parsed.sGyroX, -45);
        CHECK_INT(parsed.sGyroY, 56);
        CHECK_INT(parsed.sGyroZ, -67);

        /* 16-bit 32us IMU timestamp format (TritonMTUNoQuat32TS_t) */
        SDL_memset(backing, 0xCC, sizeof(backing));
        SDL_memset(pkt, 0, TRITON_MTU_NO_QUAT_32TS_SIZE);
        pkt[0] = 0x77;
        WriteU32LE(pkt + 1, TRITON_LBUTTON_B | TRITON_HBUTTON_L4);
        WriteU16LE(pkt + 17, 0xABCDU); /* unTrackpadTimestamp */
        WriteU16LE(pkt + 19, (Uint16)(Sint16)-111);
        WriteU16LE(pkt + 21, (Uint16)(Sint16)222);
        WriteU16LE(pkt + 23, 333U);
        WriteU16LE(pkt + 25, (Uint16)(Sint16)-444);
        WriteU16LE(pkt + 27, (Uint16)(Sint16)555);
        WriteU16LE(pkt + 29, 666U);
        WriteU16LE(pkt + 31, 0xBEEFU); /* 16-bit imu.timestamp */
        WriteU16LE(pkt + 33, (Uint16)(Sint16)100);
        WriteU16LE(pkt + 35, (Uint16)(Sint16)-200);
        WriteU16LE(pkt + 37, (Uint16)(Sint16)300);
        WriteU16LE(pkt + 39, (Uint16)(Sint16)-400);
        WriteU16LE(pkt + 41, (Uint16)(Sint16)500);
        WriteU16LE(pkt + 43, (Uint16)(Sint16)-600);

        for (len = 0; len < TRITON_MTU_NO_QUAT_32TS_SIZE; ++len) {
            SDL_zero(parsed);
            CHECK(!TritonParseStatePayload(pkt, len, true, &parsed));
        }

        SDL_zero(parsed);
        CHECK(TritonParseStatePayload(pkt, TRITON_MTU_NO_QUAT_32TS_SIZE, true, &parsed));
        CHECK_INT(parsed.seq_num, 0x77);
        CHECK(parsed.buttons == (TRITON_LBUTTON_B | TRITON_HBUTTON_L4));
        CHECK_INT(parsed.sLeftPadX, -111);
        CHECK_INT(parsed.sLeftPadY, 222);
        CHECK_INT(parsed.unPressureLeft, 333);
        CHECK_INT(parsed.sRightPadX, -444);
        CHECK_INT(parsed.sRightPadY, 555);
        CHECK_INT(parsed.unPressureRight, 666);
        CHECK(parsed.imu_timestamp == 0xBEEFU);
        CHECK_INT(parsed.sAccelX, 100);
        CHECK_INT(parsed.sAccelY, -200);
        CHECK_INT(parsed.sAccelZ, 300);
        CHECK_INT(parsed.sGyroX, -400);
        CHECK_INT(parsed.sGyroY, 500);
        CHECK_INT(parsed.sGyroZ, -600);
    }
}

#else

static void triton_unaligned_and_bounds(void)
{
    SKIP("SDL was built without SDL_JOYSTICK_HIDAPI_STEAM_TRITON");
}

#endif

static const RegressionCase cases[] = {
    { "state_unaligned_and_bounds", state_unaligned_and_bounds },
    { "ble_chunks_unaligned_and_bounds", ble_chunks_unaligned_and_bounds },
    { "steamdeck_unaligned_and_bounds", steamdeck_unaligned_and_bounds },
    { "triton_unaligned_and_bounds", triton_unaligned_and_bounds },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
