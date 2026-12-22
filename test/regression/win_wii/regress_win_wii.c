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
    case 0x16: /* write memory */
        reply[0] = 0x22;
        reply[3] = data[0];
        QueuePacket(reply);
        if (address == 0xA400F0) {
            SetMotionPlusActive(false);
        } else if (address == 0xA600FE) {
            SetMotionPlusActive(true);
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

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "sensors_after_reopening", sensors_after_reopening },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
