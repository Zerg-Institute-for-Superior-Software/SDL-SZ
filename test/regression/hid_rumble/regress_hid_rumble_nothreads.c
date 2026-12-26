/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Regression test for SDL_hidapi_rumble.c when SDL_THREADS_DISABLED is set (#84 / PR #207). */

#include "SDL_internal.h"

#ifndef SDL_THREADS_DISABLED
#define SDL_THREADS_DISABLED 1
#endif

static int g_write_calls = 0;
static Uint8 g_last_packet[64];
static size_t g_last_length = 0;
static SDL_hid_device *g_last_dev = NULL;

static int FakeHidWrite(SDL_hid_device *dev, const unsigned char *data, size_t length)
{
    g_write_calls++;
    g_last_dev = dev;
    g_last_length = length;
    if (length <= sizeof(g_last_packet)) {
        SDL_memcpy(g_last_packet, data, length);
    }
    return (int)length;
}

#pragma push_macro("SDL_hid_write")
#undef SDL_hid_write
#define SDL_hid_write FakeHidWrite
#define SDL_HIDAPI_LockRumble                      NoThreads_LockRumble
#define SDL_HIDAPI_GetPendingRumbleLocked          NoThreads_GetPendingRumbleLocked
#define SDL_HIDAPI_SendRumbleAndUnlock             NoThreads_SendRumbleAndUnlock
#define SDL_HIDAPI_SendRumbleWithCallbackAndUnlock NoThreads_SendRumbleWithCallbackAndUnlock
#define SDL_HIDAPI_UnlockRumble                    NoThreads_UnlockRumble
#define SDL_HIDAPI_SendRumble                      NoThreads_SendRumble
#define SDL_HIDAPI_QuitRumble                      NoThreads_QuitRumble
#include "joystick/hidapi/SDL_hidapi_rumble.c"
#pragma pop_macro("SDL_hid_write")

#include "regression.h"

static int g_callback_calls = 0;
static void *g_callback_userdata = NULL;

static void SDLCALL TestRumbleCallback(void *userdata)
{
    g_callback_calls++;
    g_callback_userdata = userdata;
}

static void synchronous_rumble_without_threads(void)
{
    SDL_HIDAPI_Device device;
    Uint8 packet[4] = { 0x05, 0x11, 0x22, 0x33 };
    Uint8 *pending_data = NULL;
    int *pending_size = NULL;
    int max_size = 0;
    int sentinel = 42;

    SDL_zero(device);
    device.dev = (SDL_hid_device *)(uintptr_t)0x1234;

    g_write_calls = 0;
    g_last_dev = NULL;
    g_last_length = 0;
    g_callback_calls = 0;
    g_callback_userdata = NULL;

    REQUIRE(NoThreads_LockRumble());
    CHECK(!NoThreads_GetPendingRumbleLocked(&device, &pending_data, &pending_size, &max_size));

    /* Must write synchronously, invoke callback, and NOT touch NULL semaphore */
    CHECK(NoThreads_SendRumbleWithCallbackAndUnlock(&device, packet, (int)sizeof(packet), TestRumbleCallback, &sentinel) == (int)sizeof(packet));
    CHECK(g_write_calls == 1);
    CHECK(g_last_dev == device.dev);
    CHECK(g_last_length == sizeof(packet));
    CHECK(SDL_memcmp(g_last_packet, packet, sizeof(packet)) == 0);
    CHECK(g_callback_calls == 1);
    CHECK(g_callback_userdata == &sentinel);

    /* Invalid sizes must be rejected cleanly */
    REQUIRE(NoThreads_LockRumble());
    CHECK(NoThreads_SendRumbleWithCallbackAndUnlock(&device, packet, 0, TestRumbleCallback, &sentinel) == -1);
    REQUIRE(NoThreads_LockRumble());
    CHECK(NoThreads_SendRumbleWithCallbackAndUnlock(&device, packet, 2 * USB_PACKET_LENGTH + 1, TestRumbleCallback, &sentinel) == -1);
    CHECK(g_write_calls == 1);
    CHECK(g_callback_calls == 1);

    /* Direct helper and quit must succeed cleanly */
    CHECK(NoThreads_SendRumble(&device, packet, (int)sizeof(packet)) == (int)sizeof(packet));
    CHECK(g_write_calls == 2);
    NoThreads_QuitRumble();
}

static const RegressionCase cases[] = {
    { "synchronous_rumble_without_threads", synchronous_rumble_without_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
