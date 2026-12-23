/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The list of joysticks, with one device from HIDAPI and one from the system */

#include "SDL_internal.h"

#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"

#include "count_allocations.h"
#include "fakehid.h"
#include "objecttable.h"
#include "run_with_timeout.h"

/* This replaces the driver for the devices of the machine, see fakehid.h */
#define SYSTEM_PATH "fake-system-device"

static bool FakeSystem_Init(void)
{
    return true;
}

static SDL_JoystickDevice *FakeSystem_QueryDevices(void)
{
    SDL_JoystickDevice *device = SDL_CreateJoystickDevice(&SDL_LINUX_JoystickDriver, 0);

    REQUIRE(device != NULL);
    device->name = SDL_strdup("Fake System Joystick");
    device->path = SDL_strdup(SYSTEM_PATH);
    device->unique_id = device->path;
    device->unique_id_len = SDL_strlen(device->path);
    device->guid = SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1234, 0x5678, 0, NULL, device->name, 0, 0);
    return device;
}

static bool open_fails;

static bool FakeSystem_Open(SDL_Joystick *joystick, SDL_JoystickDevice *device)
{
    joystick->nbuttons = 1;
    joystick->serial = SDL_strdup("1234");
    SDL_PrivateJoystickAddTouchpad(joystick, 2);
    SDL_PrivateJoystickAddTouchpad(joystick, 1);
    SDL_PrivateJoystickAddSensor(joystick, SDL_SENSOR_GYRO, 100.0f);
    SDL_PrivateJoystickAddCapSense(joystick, SDL_GAMEPAD_CAPSENSE_LEFT_STICK);
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, true);
    if (open_fails) {
        return SDL_SetError("The device was unplugged");
    }
    return true;
}

static void FakeSystem_Update(SDL_Joystick *joystick)
{
}

static void FakeSystem_Close(SDL_Joystick *joystick)
{
}

static void FakeSystem_Quit(void)
{
}

SDL_JoystickDriver SDL_LINUX_JoystickDriver = {
    .Init = FakeSystem_Init,
    .QueryDevices = FakeSystem_QueryDevices,
    .Open = FakeSystem_Open,
    .Update = FakeSystem_Update,
    .Close = FakeSystem_Close,
    .Quit = FakeSystem_Quit
};

static SDL_JoystickID FindDevice(const char *path)
{
    SDL_JoystickID *joysticks;
    SDL_JoystickID result = 0;
    int i;

    joysticks = SDL_GetJoysticks(NULL);
    REQUIRE(joysticks != NULL);
    for (i = 0; joysticks[i]; ++i) {
        const char *joystick_path = SDL_GetJoystickPathForID(joysticks[i]);
        if (joystick_path && SDL_strcmp(joystick_path, path) == 0) {
            result = joysticks[i];
        }
    }
    SDL_free(joysticks);
    return result;
}

static bool HasDevice(const char *path)
{
    return FindDevice(path) != 0;
}

static int SDLCALL ResetIgnoreHint(void *userdata)
{
    CHECK(SDL_ResetHint((const char *)userdata));
    return 0;
}

static int SDLCALL SetIgnoreHint(void *userdata)
{
    CHECK(SDL_SetHint((const char *)userdata, "0x0171/0x0419,0x1234/0x5678"));
    return 0;
}

static void ChangeHintWhileLocked(SDL_ThreadFunction function, const char *hint)
{
    SDL_LockJoysticks();
    RunWithTimeout(function, (void *)hint);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();
}

static void change_ignored_devices(void)
{
    static const char *hints[] = {
        SDL_HINT_JOYSTICK_BLACKLIST_DEVICES,
        SDL_HINT_ROG_GAMEPAD_MICE,
        SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES
    };
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_LUNA, "1");
    FakeHid_Plug(0x0171, 0x0419, 3, 0, 0);

    /* HIDAPI doesn't open a device that is ignored from the start */
    SetIgnoreHint((void *)hints[0]);
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    for (i = 0; i < SDL_arraysize(hints); ++i) {
        CHECK(!HasDevice(FAKEHID_PATH));
        CHECK(!HasDevice(SYSTEM_PATH));

        ChangeHintWhileLocked(ResetIgnoreHint, hints[i]);
        CHECK(HasDevice(FAKEHID_PATH));
        CHECK(HasDevice(SYSTEM_PATH));

        ChangeHintWhileLocked(SetIgnoreHint, hints[(i + 1) % SDL_arraysize(hints)]);
    }
    SDL_Quit();
}

/* Returns how many blocks of memory are left after opening and closing the joystick */
static int OpenAndClose(SDL_JoystickID instance_id)
{
    const int start = num_allocations;
    SDL_Joystick *joystick = SDL_OpenJoystick(instance_id);

    CHECK((joystick == NULL) == open_fails);
    if (joystick) {
        SDL_CloseJoystick(joystick);
    }
    return num_allocations - start;
}

static void failed_open(void)
{
    SDL_JoystickID instance_id;

    CountAllocations();
    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    instance_id = FindDevice(SYSTEM_PATH);
    REQUIRE(instance_id != 0);

    /* The first calls may allocate something that SDL keeps, like the buffer for the error */
    OpenAndClose(instance_id);
    CHECK_INT(OpenAndClose(instance_id), 0);

    open_fails = true;
    OpenAndClose(instance_id);
    CHECK_INT(OpenAndClose(instance_id), 0);
    SDL_Quit();
}

/* See ../objects */
static void add_device_with_full_object_table(void)
{
    int allocations = 0;
    int i;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_LUNA, "1");
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    REQUIRE(!HasDevice(FAKEHID_PATH));

    FillObjectTable(0);
    FakeHid_Plug(0x0171, 0x0419, 3, 0, 0);
    for (i = 0; i < 4; ++i) {
        object_table.num_failures = 0;
        SDL_RequestJoystickDeviceUpdate(true);
        SDL_UpdateJoysticks();
        REQUIRE(!HasDevice(FAKEHID_PATH));
        CHECK_INT(object_table.num_failures, 1);
        if (i == 1) {
            allocations = object_table.num_allocations;
        }
    }
    CHECK_INT(object_table.num_allocations, allocations);
    EmptyObjectTable();

    /* It's found the next time that SDL looks for devices */
    SDL_RequestJoystickDeviceUpdate(true);
    SDL_UpdateJoysticks();
    CHECK(HasDevice(FAKEHID_PATH));
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "change_ignored_devices", change_ignored_devices },
    { "failed_open", failed_open },
    { "add_device_with_full_object_table", add_device_with_full_object_table },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
