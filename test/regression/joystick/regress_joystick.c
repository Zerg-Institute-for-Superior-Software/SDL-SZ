/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for joysticks that need internal functions, or that hang when the bug comes back */

#include "SDL_internal.h"

#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"
#include "video/SDL_sysvideo.h"

#include "count_allocations.h"
#include "run_with_timeout.h"

static SDL_Joystick *OpenVirtualJoystick(const SDL_VirtualJoystickDesc *desc)
{
    SDL_Joystick *joystick;
    SDL_JoystickID instance_id = SDL_AttachVirtualJoystick(desc);

    REQUIRE(instance_id != 0);
    joystick = SDL_OpenJoystick(instance_id);
    REQUIRE(joystick != NULL);
    return joystick;
}

static int SDLCALL UpdateJoysticks(void *userdata)
{
    SDL_UpdateJoysticks();
    return 0;
}

static void CheckLastControls(Uint16 count)
{
    /* The index of a joystick event has 8 bits */
    const int last = SDL_min(count, 256) - 1;
    SDL_VirtualJoystickDesc desc;
    SDL_Joystick *joystick;
    int dx = 0, dy = 0;

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_THROTTLE;
    desc.naxes = count;
    desc.nballs = count;
    desc.nbuttons = count;
    desc.nhats = count;
    joystick = OpenVirtualJoystick(&desc);

    CHECK(SDL_SetJoystickVirtualAxis(joystick, last, 1234));
    RunWithTimeout(UpdateJoysticks, NULL);
    CHECK_INT(SDL_GetJoystickAxis(joystick, last), 1234);

    CHECK(SDL_SetJoystickVirtualButton(joystick, last, true));
    RunWithTimeout(UpdateJoysticks, NULL);
    CHECK_INT(SDL_GetJoystickButton(joystick, last), true);

    CHECK(SDL_SetJoystickVirtualHat(joystick, last, SDL_HAT_LEFT));
    RunWithTimeout(UpdateJoysticks, NULL);
    CHECK_INT(SDL_GetJoystickHat(joystick, last), SDL_HAT_LEFT);

    CHECK(SDL_SetJoystickVirtualBall(joystick, last, 1, 2));
    RunWithTimeout(UpdateJoysticks, NULL);
    CHECK(SDL_GetJoystickBall(joystick, last, &dx, &dy));
    CHECK_INT(dx, 1);
    CHECK_INT(dy, 2);

    if (count > last + 1) {
        /* Nothing can be reported for these, and they must not be taken for other controls */
        const int other = (Uint8)(count - 1);

        CHECK(SDL_SetJoystickVirtualAxis(joystick, count - 1, -5678));
        CHECK(SDL_SetJoystickVirtualButton(joystick, count - 1, true));
        CHECK(SDL_SetJoystickVirtualHat(joystick, count - 1, SDL_HAT_UP));
        CHECK(SDL_SetJoystickVirtualBall(joystick, count - 1, 1, 1));
        RunWithTimeout(UpdateJoysticks, NULL);
        CHECK_INT(SDL_GetJoystickAxis(joystick, other), 0);
        CHECK_INT(SDL_GetJoystickButton(joystick, other), false);
        CHECK_INT(SDL_GetJoystickHat(joystick, other), SDL_HAT_CENTERED);
        CHECK(SDL_GetJoystickBall(joystick, other, &dx, &dy));
        CHECK_INT(dx, 0);
        CHECK_INT(dy, 0);
    }

    SDL_DetachVirtualJoystick(SDL_GetJoystickID(joystick));
    SDL_CloseJoystick(joystick);
}

static void virtual_256_controls(void)
{
    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    CheckLastControls(255);
    CheckLastControls(256);
    CheckLastControls(300);
    SDL_Quit();
}

static int SDLCALL ChangeIgnoreHints(void *userdata)
{
    static const char *hints[] = {
        SDL_HINT_JOYSTICK_BLACKLIST_DEVICES,
        SDL_HINT_JOYSTICK_BLACKLIST_DEVICES_EXCLUDED,
        SDL_HINT_ROG_GAMEPAD_MICE,
        SDL_HINT_ROG_GAMEPAD_MICE_EXCLUDED,
        SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES,
        SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT
    };
    int i;

    for (i = 0; i < SDL_arraysize(hints); ++i) {
        CHECK(SDL_SetHint(hints[i], "0x1234/0x5678"));
        CHECK(SDL_ResetHint(hints[i]));
    }
    return 0;
}

static void ignore_hints_while_locked(void)
{
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    /* A thread that has the joysticks locked may be about to read a hint, so the hints can't wait for it */
    SDL_LockJoysticks();
    RunWithTimeout(ChangeIgnoreHints, NULL);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();

    SDL_Quit();
}

static int SDLCALL CheckDeviceLists(void *userdata)
{
    /* All lists have the device 0x1234/0x5678, and nothing else that is valid */
    static const char *lists[] = {
        "0x1234/0x5678",
        "0x1234/0x5678,",
        "0xVVVV/0xPPPP,0x1234/0x5678",
        "# One device per line, as 0xVVVV/0xPPPP\n0x1234/0x5678\n",
        "# One device per line, as 0xVVVV/0xPPPP\r\n0x1234/0x5678\r\n",
        "0x1234/0x5678,0xVVVV/0xPPPP",
        "0x/0x,0x1234/0x5678",
        "0x,0x1234/0x5678,0x",
        "0xABCD/0x,0x1234/0x5678",
        "0xABCD/0xPPPP,0x1234/0x5678",
        "0xVVVV/0xABCD,0x1234/0x5678",
        "0x1234/0x5678,0xABCD/0x"
    };
    SDL_vidpid_list list;
    int i;

    for (i = 0; i < SDL_arraysize(lists); ++i) {
        SDL_zero(list);
        SDL_LoadVIDPIDListFromHints(&list, lists[i], lists[i]);
        if (list.num_included_entries != 1 || list.num_excluded_entries != 1) {
            SDL_Log("Wrong number of devices in \"%s\"", lists[i]);
        }
        CHECK_INT(list.num_included_entries, 1);
        CHECK_INT(list.num_excluded_entries, 1);
        SDL_free(list.excluded_entries);
        list.excluded_entries = NULL;
        list.num_excluded_entries = 0;
        CHECK(SDL_VIDPIDInList(0x1234, 0x5678, &list));
        SDL_free(list.included_entries);
    }
    return 0;
}

static void malformed_device_lists(void)
{
    /* This was an endless loop with a strtol() that doesn't take the 0 of "0xV" */
    RunWithTimeout(CheckDeviceLists, NULL);
}

static void CheckDriverSignature(SDL_GUID guid, char signature)
{
    CHECK_INT(SDL_IsJoystickXInput(guid), signature == 'x');
    CHECK_INT(SDL_IsJoystickGameInput(guid), signature == 'g');
    CHECK_INT(SDL_IsJoystickHIDAPI(guid), signature == 'h');
    CHECK_INT(SDL_IsJoystickMFI(guid), signature == 'm');
    CHECK_INT(SDL_IsJoystickVIRTUAL(guid), signature == 'v');
}

static void guid_driver_signature(void)
{
    static const char signatures[] = "xghmv";
    int i;

    for (i = 0; signatures[i]; ++i) {
        const char signature = signatures[i];
        char name[] = "1234567890? Joystick";

        /* Without a vendor and a driver signature, this character of the name is in the place of the signature */
        name[10] = signature;
        CheckDriverSignature(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0, 0, 0, NULL, name, 0, 0), '\0');

        CheckDriverSignature(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0, 0, 0, NULL, name, signature, 0xFF), signature);
        CheckDriverSignature(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0, 0, 0, NULL, "X", signature, 0xFF), signature);
        CheckDriverSignature(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1234, 0x5678, 0xFFFF, NULL, name, signature, 0xFF), signature);
        CheckDriverSignature(SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x1234, 0x5678, 0xFFFF, NULL, name, 0, 0), '\0');
    }
}

static SDL_AtomicInt num_async_updates;

static void SDLCALL CountAsyncUpdates(void *userdata)
{
    SDL_AddAtomicInt(&num_async_updates, 1);
}

/* Presses or releases a button and returns the state after an update in the joystick thread */
static bool ChangeButtonAsync(SDL_Joystick *joystick, bool down)
{
    const Uint64 timeout = SDL_GetTicks() + 5000;
    int start;

    REQUIRE(SDL_SetJoystickVirtualButton(joystick, 0, down));

    /* Reading the button waits for the end of the update that was counted, because it locks the joysticks */
    start = SDL_GetAtomicInt(&num_async_updates);
    while (SDL_GetAtomicInt(&num_async_updates) == start) {
        REQUIRE(SDL_GetTicks() < timeout);
        SDL_UpdateJoysticks();
        SDL_Delay(1);
    }
    return SDL_GetJoystickButton(joystick, 0);
}

static SDL_Joystick *async_joystick;
static bool async_button_while_freed;
static void (*original_free_device)(SDL_VideoDevice *device);
static SDL_VideoDevice *freed_device;

/* Freed memory can have any content, so this fills it and keeps it until the test is over */
static void FillDeviceHook(SDL_VideoDevice *device)
{
    SDL_memset(device, 0xFF, sizeof(*device));
    freed_device = device;
    async_button_while_freed = ChangeButtonAsync(async_joystick, true);
}

static void async_update_during_video_quit(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_Window *windows[2];

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_ASYNC, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK));

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_THROTTLE;
    desc.nbuttons = 1;
    desc.Update = CountAsyncUpdates;
    async_joystick = OpenVirtualJoystick(&desc);

    /* Buttons only work in the background if there are no windows */
    CHECK(ChangeButtonAsync(async_joystick, true));
    CHECK(!ChangeButtonAsync(async_joystick, false));
    windows[0] = SDL_CreateWindow("0", 32, 32, SDL_WINDOW_HIDDEN);
    REQUIRE(windows[0] != NULL);
    windows[1] = SDL_CreateWindow("1", 32, 32, SDL_WINDOW_HIDDEN);
    REQUIRE(windows[1] != NULL);
    REQUIRE(SDL_GetKeyboardFocus() == NULL);
    CHECK(!ChangeButtonAsync(async_joystick, true));
    CHECK(!ChangeButtonAsync(async_joystick, false));
    SDL_DestroyWindow(windows[0]);
    CHECK(!ChangeButtonAsync(async_joystick, true));
    CHECK(!ChangeButtonAsync(async_joystick, false));
    SDL_DestroyWindow(windows[1]);
    CHECK(ChangeButtonAsync(async_joystick, true));
    CHECK(!ChangeButtonAsync(async_joystick, false));

    /* The joystick thread goes on while the video subsystem quits */
    original_free_device = SDL_GetVideoDevice()->free;
    SDL_GetVideoDevice()->free = FillDeviceHook;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    REQUIRE(freed_device != NULL);
    CHECK(async_button_while_freed);

    SDL_CloseJoystick(async_joystick);
    SDL_Quit();
    original_free_device(freed_device);
}

static int CountCapSenseEvents(Uint32 type, SDL_GamepadCapSenseType capsense)
{
    SDL_Event event;
    int count = 0;

    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) > 0) {
        CHECK_INT(event.gcapsense.capsense, capsense);
        CHECK_INT(event.gcapsense.down, type == SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH);
        ++count;
    }
    return count;
}

static void release_capsense_on_removal(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID instance_id;
    SDL_Gamepad *gamepad;
    SDL_Joystick *joystick;

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    instance_id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(instance_id != 0);
    gamepad = SDL_OpenGamepad(instance_id);
    REQUIRE(gamepad != NULL);
    joystick = SDL_GetGamepadJoystick(gamepad);

    SDL_LockJoysticks();
    SDL_PrivateJoystickAddCapSense(joystick, SDL_GAMEPAD_CAPSENSE_LEFT_GRIP);
    SDL_PrivateJoystickAddCapSense(joystick, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP);
    SDL_SendJoystickCapSense(SDL_GetTicksNS(), joystick, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP, true);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_LEFT_GRIP));
    CHECK(SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP), 1);
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP), 0);

    REQUIRE(SDL_DetachVirtualJoystick(instance_id));
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_LEFT_GRIP));
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP), 0);
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE, SDL_GAMEPAD_CAPSENSE_RIGHT_GRIP), 1);

    SDL_CloseGamepad(gamepad);
    SDL_Quit();
}

static void extended_capsense_types(void)
{
    static const SDL_GamepadCapSenseType extended_types[] = {
        SDL_GAMEPAD_CAPSENSE_LEFT_BUMPER,
        SDL_GAMEPAD_CAPSENSE_RIGHT_BUMPER,
        SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER,
        SDL_GAMEPAD_CAPSENSE_RIGHT_TRIGGER,
        SDL_GAMEPAD_CAPSENSE_LEFT_THUMB,
        SDL_GAMEPAD_CAPSENSE_RIGHT_THUMB,
        SDL_GAMEPAD_CAPSENSE_SEWN,
        SDL_GAMEPAD_CAPSENSE_SOUTH,
        SDL_GAMEPAD_CAPSENSE_EAST,
        SDL_GAMEPAD_CAPSENSE_WEST,
        SDL_GAMEPAD_CAPSENSE_NORTH,
        SDL_GAMEPAD_CAPSENSE_DPAD,
        SDL_GAMEPAD_CAPSENSE_DOWN,
        SDL_GAMEPAD_CAPSENSE_RIGHT,
        SDL_GAMEPAD_CAPSENSE_LEFT,
        SDL_GAMEPAD_CAPSENSE_UP
    };
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID instance_id;
    SDL_Gamepad *gamepad;
    SDL_Joystick *joystick;
    size_t i;

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));

    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    instance_id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(instance_id != 0);
    gamepad = SDL_OpenGamepad(instance_id);
    REQUIRE(gamepad != NULL);
    joystick = SDL_GetGamepadJoystick(gamepad);
    REQUIRE(joystick != NULL);

    CHECK(!SDL_GamepadHasCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_INVALID));
    CHECK(!SDL_GamepadHasCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_COUNT));
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_INVALID));
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_COUNT));

    SDL_LockJoysticks();
    for (i = 0; i < SDL_arraysize(extended_types); ++i) {
        SDL_PrivateJoystickAddCapSense(joystick, extended_types[i]);
    }
    SDL_SendJoystickCapSense(SDL_GetTicksNS(), joystick, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER, true);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();

    for (i = 0; i < SDL_arraysize(extended_types); ++i) {
        CHECK(SDL_GamepadHasCapSense(gamepad, extended_types[i]));
    }
    CHECK(SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER));
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_RIGHT_BUMPER));
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_DPAD));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER), 1);

    SDL_LockJoysticks();
    SDL_SendJoystickCapSense(SDL_GetTicksNS(), joystick, SDL_GAMEPAD_CAPSENSE_UP, true);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();
    CHECK(SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_UP));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH, SDL_GAMEPAD_CAPSENSE_UP), 1);

    SDL_LockJoysticks();
    SDL_SendJoystickCapSense(SDL_GetTicksNS(), joystick, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER, false);
    SDL_UnlockJoysticks();
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER));
    CHECK(SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_UP));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE, SDL_GAMEPAD_CAPSENSE_LEFT_TRIGGER), 1);

    REQUIRE(SDL_DetachVirtualJoystick(instance_id));
    SDL_UpdateJoysticks();
    CHECK(!SDL_GetGamepadCapSense(gamepad, SDL_GAMEPAD_CAPSENSE_UP));
    CHECK_INT(CountCapSenseEvents(SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE, SDL_GAMEPAD_CAPSENSE_UP), 1);

    SDL_CloseGamepad(gamepad);
    SDL_Quit();
}

static void name_without_memory(void)
{
    static const char *expected = "Test Device";
    SDL_VirtualJoystickDesc desc;
    int i;

    CountAllocations();
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.name = expected;

    /* SDL returns this if it can't keep the name of a joystick. It needs a table of its own the first time. */
    REQUIRE(SDL_GetPersistentString(expected) != NULL);

    /* The lists of names keep the names of joysticks that are gone. From some point on they can't grow. */
    for (i = 0; i < 100; ++i) {
        SDL_JoystickID instance_id;
        const char *name;
        int start;

        array_allocations_fail = true;
        instance_id = SDL_AttachVirtualJoystick(&desc);
        REQUIRE(instance_id != 0);

        name = SDL_GetJoystickNameForID(instance_id);
        CHECK(name && SDL_strcmp(name, expected) == 0);
        start = num_allocations;
        name = SDL_GetJoystickNameForID(instance_id);
        CHECK(name && SDL_strcmp(name, expected) == 0);
        CHECK_INT(num_allocations, start);

        name = SDL_GetGamepadNameForID(instance_id);
        CHECK(name && SDL_strcmp(name, expected) == 0);
        start = num_allocations;
        name = SDL_GetGamepadNameForID(instance_id);
        CHECK(name && SDL_strcmp(name, expected) == 0);
        CHECK_INT(num_allocations, start);

        array_allocations_fail = false;
        REQUIRE(SDL_DetachVirtualJoystick(instance_id));
    }
    CHECK(num_failed_allocations > 0);
    SDL_Quit();
}

static void player_index_bounds_validation(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_Joystick *joystick;

    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = 2;
    desc.nbuttons = 2;
    joystick = OpenVirtualJoystick(&desc);

    /* Huge player index must be rejected without integer overflow or OOM */
    CHECK(!SDL_SetJoystickPlayerIndex(joystick, 100000000));
    CHECK(!SDL_SetJoystickPlayerIndex(joystick, 1024));

    /* Valid player index and negative unassign must work cleanly */
    CHECK(SDL_SetJoystickPlayerIndex(joystick, 3));
    CHECK_INT(SDL_GetJoystickPlayerIndex(joystick), 3);
    CHECK(SDL_SetJoystickPlayerIndex(joystick, -1));
    CHECK_INT(SDL_GetJoystickPlayerIndex(joystick), -1);

    SDL_DetachVirtualJoystick(SDL_GetJoystickID(joystick));
    SDL_CloseJoystick(joystick);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "virtual_256_controls", virtual_256_controls },
    { "ignore_hints_while_locked", ignore_hints_while_locked },
    { "malformed_device_lists", malformed_device_lists },
    { "guid_driver_signature", guid_driver_signature },
    { "async_update_during_video_quit", async_update_during_video_quit },
    { "release_capsense_on_removal", release_capsense_on_removal },
    { "extended_capsense_types", extended_capsense_types },
    { "name_without_memory", name_without_memory },
    { "player_index_bounds_validation", player_index_bounds_validation },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
