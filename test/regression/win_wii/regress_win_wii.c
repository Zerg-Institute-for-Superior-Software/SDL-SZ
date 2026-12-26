/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The HIDAPI driver for Wii Remotes with a fake remote. On Linux the driver leaves Motion Plus
 * to the kernel, so this wouldn't work there. */
#include "SDL_internal.h"

#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"
#include "joystick/usb_ids.h"
#include "joystick/hidapi/SDL_hidapijoystick_c.h"

/* A Wii Remote with Motion Plus and no other extension, see https://wiibrew.org/wiki/Wiimote */
static struct
{
    bool motion_plus_active;
    bool ir_camera_1;
    bool ir_camera_2;
    Uint8 ir_sensitivity_block1[9];
    Uint8 ir_sensitivity_block2[2];
    Uint8 report_type;
    Uint8 packets[16][22];
    int num_packets;
} remote;

static void QueuePacket(const Uint8 packet[22])
{
    if (remote.num_packets == SDL_arraysize(remote.packets)) {
        SDL_Log("The driver doesn't read the packets of the remote");
        SDL_abort();
    }
    SDL_memcpy(remote.packets[remote.num_packets++], packet, 22);
}

static void SetMotionPlusActive(bool active)
{
    if (active != remote.motion_plus_active) {
        const Uint8 status[22] = { 0x20 };

        remote.motion_plus_active = active;
        QueuePacket(status);
    }
}

static int FakeWrite(SDL_hid_device *device, const unsigned char *data, size_t length)
{
    const Uint32 address = (length >= 5) ? ((data[2] << 16) | (data[3] << 8) | data[4]) : 0;
    Uint8 reply[22] = { 0 };

    switch (data[0]) {
    case 0x12: /* data reporting mode */
        remote.report_type = data[2];
        break;
    case 0x13: /* IR camera enable 1 */
        remote.ir_camera_1 = (data[1] & 0x04) != 0;
        break;
    case 0x1A: /* IR camera enable 2 */
        remote.ir_camera_2 = (data[1] & 0x04) != 0;
        break;
    case 0x16: /* write memory */
        reply[0] = 0x22;
        reply[3] = data[0];
        QueuePacket(reply);
        if (address == 0xA400F0) {
            SetMotionPlusActive(false);
        } else if (address == 0xA600FE) {
            SetMotionPlusActive(true);
        } else if (address == 0xB00000 && length >= 15) {
            SDL_memcpy(remote.ir_sensitivity_block1, data + 6, 9);
        } else if (address == 0xB0001A && length >= 8) {
            SDL_memcpy(remote.ir_sensitivity_block2, data + 6, 2);
        }
        break;
    case 0x17: /* read memory, which is the ID of the extension */
        reply[0] = 0x21;
        reply[4] = data[3];
        reply[5] = data[4];
        if (address == (remote.motion_plus_active ? 0xA400FE : 0xA600FE)) {
            reply[3] = 0x10;
            reply[6] = remote.motion_plus_active ? 0x04 : 0x00;
            reply[7] = 0x05;
        } else {
            reply[3] = 0x07; /* there is no such memory */
        }
        QueuePacket(reply);
        break;
    default:
        break;
    }
    return (int)length;
}

static int FakeReadTimeout(SDL_hid_device *device, unsigned char *data, size_t length, int milliseconds)
{
    if (remote.num_packets == 0) {
        return 0;
    }
    SDL_memcpy(data, remote.packets[0], SDL_min(length, sizeof(remote.packets[0])));
    --remote.num_packets;
    SDL_memmove(&remote.packets[0], &remote.packets[1], remote.num_packets * sizeof(remote.packets[0]));
    return (int)sizeof(remote.packets[0]);
}

static bool FakeLockRumble(void)
{
    return true;
}

static int FakeSendRumbleAndUnlock(SDL_HIDAPI_Device *device, const Uint8 *data, int size)
{
    return FakeWrite(device->dev, data, size);
}

static bool FakeJoystickConnected(SDL_HIDAPI_Device *device, SDL_JoystickID *id)
{
    return true;
}

#undef SDL_hid_write
#undef SDL_hid_read_timeout
#define SDL_hid_write                  FakeWrite
#define SDL_hid_read_timeout           FakeReadTimeout
#define SDL_HIDAPI_LockRumble          FakeLockRumble
#define SDL_HIDAPI_SendRumbleAndUnlock FakeSendRumbleAndUnlock
#define HIDAPI_JoystickConnected       FakeJoystickConnected

#include "joystick/hidapi/SDL_hidapi_wii.c"

#include "regression.h"

static void sensors_after_reopening(void)
{
    SDL_HIDAPI_DeviceDriver *driver = &SDL_HIDAPI_DriverWii;
    SDL_HIDAPI_Device device;
    int i;

    SDL_zero(device);
    device.name = SDL_strdup("fake");
    device.vendor_id = USB_VENDOR_NINTENDO;
    device.product_id = USB_PRODUCT_NINTENDO_WII_REMOTE;
    REQUIRE(driver->InitDevice(&device));

    SDL_LockJoysticks();
    for (i = 0; i < 3; ++i) {
        SDL_Joystick joystick;

        /* Opening the joystick turns the sensors off */
        SDL_zero(joystick);
        REQUIRE(driver->OpenJoystick(&device, &joystick));
        CHECK_INT(joystick.nsensors, 2);
        CHECK(!remote.motion_plus_active);
        CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData0);

        CHECK(driver->SetJoystickSensorsEnabled(&device, &joystick, true));
        CHECK(remote.motion_plus_active);
        CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData5);

        if (i == 1) {
            CHECK(driver->SetJoystickSensorsEnabled(&device, &joystick, false));
            CHECK(!remote.motion_plus_active);
            CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData0);
        }
        driver->CloseJoystick(&device, &joystick);
        SDL_free(joystick.sensors);
    }
    SDL_UnlockJoysticks();

    SDL_free(device.context);
    SDL_free(device.name);
}

static void PackBasicIRPoints(Uint8 ir[10], Uint16 x0, Uint16 y0, Uint16 x1, Uint16 y1)
{
    SDL_memset(ir, 0xFF, 10);
    ir[0] = (Uint8)(x0 & 0xFF);
    ir[1] = (Uint8)(y0 & 0xFF);
    ir[2] = (Uint8)((((y0 >> 8) & 0x03) << 6) |
                    (((x0 >> 8) & 0x03) << 4) |
                    (((y1 >> 8) & 0x03) << 2) |
                    ((x1 >> 8) & 0x03));
    ir[3] = (Uint8)(x1 & 0xFF);
    ir[4] = (Uint8)(y1 & 0xFF);
}

static void ir_pointer_mouse_and_hints(void)
{
    SDL_HIDAPI_DeviceDriver *driver = &SDL_HIDAPI_DriverWii;
    SDL_HIDAPI_Device device;
    SDL_DriverWii_Context *ctx;
    SDL_Joystick joystick;
    SDL_MouseID mouse_id;
    SDL_Event event;
    int motion_events = 0;
    float got_xrel = 0.0f;
    float got_yrel = 0.0f;
    SDL_MouseID got_which = 0;
    const char *mouse_name;

    SDL_zero(remote);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR_SENSITIVITY, "99"); /* must clamp to 5 */

    SDL_zero(device);
    device.name = SDL_strdup("fake");
    device.vendor_id = USB_VENDOR_NINTENDO;
    device.product_id = USB_PRODUCT_NINTENDO_WII_REMOTE;
    REQUIRE(driver->InitDevice(&device));
    ctx = (SDL_DriverWii_Context *)device.context;

    SDL_LockJoysticks();
    SDL_zero(joystick);
    REQUIRE(driver->OpenJoystick(&device, &joystick));
    joystick.buttons = (bool *)SDL_calloc(joystick.nbuttons, sizeof(*joystick.buttons));
    joystick.axes = (SDL_JoystickAxisInfo *)SDL_calloc(joystick.naxes, sizeof(*joystick.axes));
    joystick.hats = (Uint8 *)SDL_calloc(joystick.nhats, sizeof(*joystick.hats));
    REQUIRE(joystick.buttons != NULL);
    REQUIRE(joystick.axes != NULL);
    REQUIRE(joystick.hats != NULL);
    CHECK(!ctx->m_bIREnabled);
    CHECK_INT(ctx->m_irMouseID, 0);
    CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData0);

    /* Dynamically enable IR via hint (must NOT immediately remove the mouse!) */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "1");
    CHECK(ctx->m_bIREnabled);
    CHECK(ctx->m_irMouseID != 0);
    CHECK(remote.ir_camera_1);
    CHECK(remote.ir_camera_2);
    CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData6);
    CHECK_INT(ctx->m_iIRSensitivity, WII_IR_SENSITIVITY_MAX);
    CHECK(SDL_memcmp(remote.ir_sensitivity_block1, IR_SENSITIVITY_BLOCK_1_PRESETS[4], 9) == 0);
    CHECK(SDL_memcmp(remote.ir_sensitivity_block2, IR_SENSITIVITY_BLOCK_2_PRESETS[4], 2) == 0);

    mouse_id = ctx->m_irMouseID;
    mouse_name = SDL_GetMouseNameForID(mouse_id);
    REQUIRE(mouse_name != NULL);
    CHECK(SDL_strcmp(mouse_name, "Nintendo Wii Remote") == 0);

    /* Out-of-bounds low sensitivity must clamp safely to preset 1 (index 0) */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR_SENSITIVITY, "-5");
    CHECK_INT(ctx->m_iIRSensitivity, WII_IR_SENSITIVITY_MIN);
    CHECK(SDL_memcmp(remote.ir_sensitivity_block1, IR_SENSITIVITY_BLOCK_1_PRESETS[0], 9) == 0);
    CHECK(SDL_memcmp(remote.ir_sensitivity_block2, IR_SENSITIVITY_BLOCK_2_PRESETS[0], 2) == 0);

    /* Enabling sensors with IR active selects ButtonData7 */
    CHECK(driver->SetJoystickSensorsEnabled(&device, &joystick, true));
    CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData7);
    CHECK(driver->SetJoystickSensorsEnabled(&device, &joystick, false));
    CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData6);

    /* Drain any MOUSE_ADDED events before checking IR motion */
    while (SDL_PollEvent(&event)) {
    }

    /* Frame 1: establishes baseline midpoint ((400+600)/2 = 500, (300+300)/2 = 300) with zero bogus initial jump */
    {
        Uint8 pkt[k_unWiiPacketDataLength] = { 0 };
        pkt[0] = k_eWiiInputReportIDs_ButtonData6;
        PackBasicIRPoints(pkt + 3, 400, 300, 600, 300);
        SDL_memcpy(ctx->m_rgucReadBuffer, pkt, sizeof(pkt));
        HandleInput(ctx, &joystick, (int)sizeof(pkt));
    }
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_events;
        }
    }
    CHECK_INT(motion_events, 0);

    /* Frame 2: midpoint moves to (460, 340) -> position_x moves +40 (inverted), position_y moves +40.
     * Must emit exactly ONE motion event retaining independent mouse_id (not SDL_GLOBAL_MOUSE_ID). */
    {
        Uint8 pkt[k_unWiiPacketDataLength] = { 0 };
        pkt[0] = k_eWiiInputReportIDs_ButtonData6;
        PackBasicIRPoints(pkt + 3, 360, 340, 560, 340);
        SDL_memcpy(ctx->m_rgucReadBuffer, pkt, sizeof(pkt));
        HandleInput(ctx, &joystick, (int)sizeof(pkt));
    }
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_events;
            got_which = event.motion.which;
            got_xrel = event.motion.xrel;
            got_yrel = event.motion.yrel;
        }
    }
    CHECK_INT(motion_events, 1);
    CHECK_INT(got_which, mouse_id);
    CHECK(SDL_fabsf(got_xrel - 40.0f) < 0.01f);
    CHECK(SDL_fabsf(got_yrel - 40.0f) < 0.01f);

    /* Frame 3: Y >= WII_IR_Y_MAX (e.g. 900) must be rejected as out-of-range rather than corrupting Y */
    motion_events = 0;
    {
        Uint8 pkt[k_unWiiPacketDataLength] = { 0 };
        pkt[0] = k_eWiiInputReportIDs_ButtonData6;
        PackBasicIRPoints(pkt + 3, 360, 900, 560, 900);
        SDL_memcpy(ctx->m_rgucReadBuffer, pkt, sizeof(pkt));
        HandleInput(ctx, &joystick, (int)sizeof(pkt));
    }
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            ++motion_events;
        }
    }
    CHECK_INT(motion_events, 0);

    /* Toggle IR off dynamically -> disables camera, removes mouse, returns to ButtonData0 */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "0");
    CHECK(!ctx->m_bIREnabled);
    CHECK_INT(ctx->m_irMouseID, 0);
    CHECK(!remote.ir_camera_1);
    CHECK(!remote.ir_camera_2);
    CHECK_INT(remote.report_type, k_eWiiInputReportIDs_ButtonData0);

    /* Re-enable IR before closing so CloseJoystick cleans up both mouse and hint callbacks */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "1");
    CHECK(ctx->m_bIREnabled);
    CHECK(ctx->m_irMouseID != 0);

    driver->CloseJoystick(&device, &joystick);
    CHECK(!ctx->m_bIREnabled);
    CHECK_INT(ctx->m_irMouseID, 0);
    SDL_free(joystick.buttons);
    SDL_free(joystick.axes);
    SDL_free(joystick.hats);
    SDL_free(joystick.sensors);
    SDL_UnlockJoysticks();

    SDL_free(device.context);
    device.context = NULL;
    SDL_free(device.name);

    /* Mutating both IR hints AFTER CloseJoystick + freeing ctx must NOT UAF! */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR_SENSITIVITY, "4");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR, "1");
    SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR);
    SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_IR_SENSITIVITY);

    SDL_Quit();
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "sensors_after_reopening", sensors_after_reopening },
        { "ir_pointer_mouse_and_hints", ir_pointer_mouse_and_hints },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
