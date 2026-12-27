/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Nintendo drivers with fake controllers */
#include "SDL_internal.h"

#include "joystick/SDL_joystick_c.h"

#include "driverclock.h"
#include "fakeswitch.h"
#include "fakeswitch2.h"
#include "fakewii.h"
#include "regression.h"

/* Memory functions that keep freed blocks and fill them with a pattern, so that writing to them can be noticed */
#define FREED_PATTERN 0xDD

typedef union MemoryBlock
{
    struct
    {
        size_t size;
        union MemoryBlock *next;
    } info;
    char align[32];
} MemoryBlock;

static MemoryBlock *freed_blocks;
static SDL_SpinLock freed_blocks_lock;

static void *SDLCALL KeepingMalloc(size_t size)
{
    MemoryBlock *block = (MemoryBlock *)malloc(sizeof(*block) + size);
    if (!block) {
        return NULL;
    }
    block->info.size = size;
    return block + 1;
}

static void *SDLCALL KeepingCalloc(size_t nmemb, size_t size)
{
    void *mem = KeepingMalloc(nmemb * size);
    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL KeepingFree(void *mem)
{
    if (mem) {
        MemoryBlock *block = (MemoryBlock *)mem - 1;

        memset(mem, FREED_PATTERN, block->info.size);
        SDL_LockSpinlock(&freed_blocks_lock);
        block->info.next = freed_blocks;
        freed_blocks = block;
        SDL_UnlockSpinlock(&freed_blocks_lock);
    }
}

static void *SDLCALL KeepingRealloc(void *old, size_t size)
{
    void *mem = KeepingMalloc(size);
    if (mem && old) {
        memcpy(mem, old, SDL_min(size, ((MemoryBlock *)old - 1)->info.size));
        KeepingFree(old);
    }
    return mem;
}

/* This has to be the first call of a test, before SDL allocates anything */
static void KeepFreedMemory(void)
{
    REQUIRE(SDL_SetMemoryFunctions(KeepingMalloc, KeepingCalloc, KeepingRealloc, KeepingFree));
}

/* Returns the number of blocks that were written to after they were freed */
static int CountCorruptedBlocks(void)
{
    MemoryBlock *block;
    int count = 0;

    SDL_LockSpinlock(&freed_blocks_lock);
    for (block = freed_blocks; block; block = block->info.next) {
        const Uint8 *data = (const Uint8 *)(block + 1);
        size_t i;

        for (i = 0; i < block->info.size; ++i) {
            if (data[i] != FREED_PATTERN) {
                ++count;
                break;
            }
        }
    }
    SDL_UnlockSpinlock(&freed_blocks_lock);
    return count;
}

static Uint64 clock_offset;

Uint64 DriverClock_GetTicks(void)
{
    return SDL_GetTicks() + clock_offset;
}

static void InitJoysticks(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
}

/* Lets SDL look for new and removed devices now, instead of once in a while */
static void UpdateDevices(void)
{
    SDL_RequestJoystickDeviceUpdate(true);
    SDL_UpdateJoysticks();
}

/* Returns the joystick of a fake device, or 0 if there is none */
static SDL_JoystickID FindJoystick(const char *path)
{
    SDL_JoystickID result = 0;
    int i, count = 0;
    SDL_JoystickID *joysticks = SDL_GetJoysticks(&count);

    for (i = 0; i < count; ++i) {
        const char *joystick_path = SDL_GetJoystickPathForID(joysticks[i]);
        if (joystick_path && SDL_strcmp(joystick_path, path) == 0) {
            result = joysticks[i];
            break;
        }
    }
    SDL_free(joysticks);
    return result;
}

static SDL_Gamepad *OpenGamepad(const FakeHidDevice *device)
{
    SDL_Gamepad *gamepad = SDL_OpenGamepad(FindJoystick(device->path));

    REQUIRE(gamepad != NULL);
    return gamepad;
}

/* Unplugs a device and plugs it in again before SDL looks at it, for example because the computer
 * was asleep. The path is the same, like it is on Windows and with libusb. */
static void Replug(FakeHidDevice *device)
{
    FakeHid_Unplug(device);
    FakeHid_Plug(device);
}

/* These update the joysticks until something happens. One update may not be enough, because the
 * Switch driver doesn't read anything while the rumble thread still has something to write. */
static SDL_JoystickID WaitForJoystick(const char *path)
{
    const Uint64 deadline = SDL_GetTicks() + 2000;
    SDL_JoystickID instance_id;

    for (;;) {
        SDL_UpdateJoysticks();
        instance_id = FindJoystick(path);
        if (instance_id || SDL_GetTicks() >= deadline) {
            return instance_id;
        }
        SDL_Delay(1);
    }
}

static bool WaitForDisconnect(SDL_Gamepad *gamepad)
{
    const Uint64 deadline = SDL_GetTicks() + 2000;

    while (SDL_GamepadConnected(gamepad)) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(1);
        SDL_UpdateJoysticks();
    }
    return true;
}

static bool WaitForReads(FakeHidDevice *device)
{
    const Uint64 deadline = SDL_GetTicks() + 2000;

    while (FakeHid_CountPackets(device) > 0) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(1);
        SDL_UpdateJoysticks();
    }
    return true;
}

static bool WaitForButton(SDL_Gamepad *gamepad, SDL_GamepadButton button)
{
    const Uint64 deadline = SDL_GetTicks() + 2000;

    while (!SDL_GetGamepadButton(gamepad, button)) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(1);
        SDL_UpdateGamepads();
    }
    return true;
}

/* Waits for something that the rumble thread writes */
static bool WaitForValue(SDL_AtomicInt *value, int expected)
{
    const Uint64 deadline = SDL_GetTicks() + 2000;

    while (SDL_GetAtomicInt(value) != expected) {
        if (SDL_GetTicks() >= deadline) {
            return false;
        }
        SDL_Delay(1);
    }
    return true;
}

typedef struct HintChange
{
    const char *name;
    const char *value;
    SDL_Semaphore *done;
} HintChange;

static int SDLCALL ChangeHint(void *userdata)
{
    HintChange *change = (HintChange *)userdata;

    SDL_SetHint(change->name, change->value);
    SDL_SignalSemaphore(change->done);
    return 0;
}

/* Sets a hint on another thread while this one has locked the joysticks, like SDL_OpenGamepad() does.
 * It would wait for the hints then, so changing the hint must not wait for the joysticks. */
static void SetHintWhileJoysticksAreLocked(const char *name, const char *value)
{
    HintChange change;
    SDL_Thread *thread;

    change.name = name;
    change.value = value;
    change.done = SDL_CreateSemaphore(0);

    SDL_LockJoysticks();
    thread = SDL_CreateThread(ChangeHint, "ChangeHint", &change);
    REQUIRE(thread != NULL);
    CHECK(SDL_WaitSemaphoreTimeout(change.done, 2000));
    SDL_UnlockJoysticks();

    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(change.done);
}

static bool HasCapability(SDL_Gamepad *gamepad, const char *name)
{
    return SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad), name, false);
}

/* ---------------------------------------------------------------------------
 * Devices that come back, in SDL_hidapijoystick.c
 * ------------------------------------------------------------------------- */

static void reconnect_open_joystick(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;
    SDL_JoystickID old_id, new_id;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    old_id = SDL_GetGamepadID(gamepad);

    Replug(&pro.hid);
    CHECK(WaitForDisconnect(gamepad));
    new_id = WaitForJoystick(pro.hid.path);
    CHECK(new_id != 0 && new_id != old_id);
    SDL_CloseGamepad(gamepad);

    gamepad = OpenGamepad(&pro.hid);
    FakeSwitch_SendFullReport(&pro, 0x08, 0x00, 0x00);
    CHECK(WaitForButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
    SDL_CloseGamepad(gamepad);
}

static void reconnect_before_opening(void)
{
    static FakeSwitch pro;
    SDL_JoystickID old_id, new_id;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    old_id = FindJoystick(pro.hid.path);
    CHECK(old_id != 0);

    Replug(&pro.hid);
    CHECK(SDL_OpenGamepad(old_id) == NULL);
    new_id = WaitForJoystick(pro.hid.path);
    CHECK(new_id != 0 && new_id != old_id);
    SDL_CloseGamepad(OpenGamepad(&pro.hid));
}

static void reconnect_half_of_pair(void)
{
    static FakeSwitch left, right;
    SDL_Gamepad *gamepad;
    SDL_JoystickID new_id;

    FakeSwitch_Plug(&left, FAKESWITCH_JOYCON_LEFT, true);
    FakeSwitch_Plug(&right, FAKESWITCH_JOYCON_RIGHT, true);
    InitJoysticks();
    gamepad = SDL_OpenGamepad(WaitForJoystick(FAKESWITCH_PAIR_PATH));
    REQUIRE(gamepad != NULL);

    Replug(&left.hid);
    CHECK(WaitForDisconnect(gamepad));
    SDL_CloseGamepad(gamepad);

    new_id = WaitForJoystick(FAKESWITCH_PAIR_PATH);
    CHECK(new_id != 0);
    CHECK(FindJoystick(left.hid.path) == 0);
    CHECK(FindJoystick(right.hid.path) == 0);
    gamepad = SDL_OpenGamepad(new_id);
    REQUIRE(gamepad != NULL);
    FakeSwitch_SendFullReport(&left, 0x00, 0x00, 0x02);  /* Up on the left Joy-Con */
    FakeSwitch_SendFullReport(&right, 0x08, 0x00, 0x00); /* A on the right one */
    CHECK(WaitForButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP));
    CHECK(WaitForButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
    SDL_CloseGamepad(gamepad);
}

static void reconnect_not_after_timeout(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;
    int i;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, true);
    InitJoysticks();
    CHECK_INT(pro.hid.num_opens, 1);
    gamepad = OpenGamepad(&pro.hid);
    FakeSwitch_SendFullReport(&pro, 0x08, 0x00, 0x00);
    CHECK(WaitForButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));

    /* The controller is silent, but the device still works, so SDL waits for the next report */
    clock_offset += 10000;
    CHECK(WaitForDisconnect(gamepad));
    SDL_CloseGamepad(gamepad);
    for (i = 0; i < 10; ++i) {
        SDL_UpdateJoysticks();
        CHECK(FindJoystick(pro.hid.path) == 0);
        SDL_Delay(1);
    }

    FakeSwitch_SendFullReport(&pro, 0x00, 0x00, 0x00);
    CHECK(WaitForJoystick(pro.hid.path) != 0);
    CHECK_INT(pro.hid.num_opens, 1);
}

/* ---------------------------------------------------------------------------
 * Nintendo Switch
 * ------------------------------------------------------------------------- */

static void CheckCalibration(Uint8 padding, bool right_magic)
{
    static FakeSwitch pro;
    static const Uint8 request[] = { 0x10, 0x80, 0, 0, 24 };
    SDL_Gamepad *gamepad;

    pro.emulate_clone = true;
    pro.user_calibration[0] = 0xB2;
    pro.user_calibration[1] = 0xA1;
    pro.user_calibration[6] = 0x06; // Left X center 0x600
    pro.user_calibration[11] = right_magic ? 0xB2 : 0;
    pro.user_calibration[12] = 0xA1;
    pro.user_calibration[14] = 0x0A; // Right X center 0xA00
    pro.user_calibration[22] = pro.user_calibration[23] = padding;
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_memcmp(pro.user_request, request, sizeof(request)) == 0);
    CHECK_INT(pro.factory_reads, right_magic ? 0 : 1);
    // Wait for this specific report. A pending LED write can defer the first read.
    FakeSwitch_SendFullReport(&pro, 0x08, 0, 0);
    REQUIRE(WaitForButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
    CHECK(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) > 0);
    if (right_magic) {
        CHECK(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX) < 0);
    } else {
        CHECK_INT(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX), 0);
    }
    SDL_CloseGamepad(gamepad);
}

static void CheckSwitchColors(bool supported, bool short_reply, bool wrong_address)
{
    static FakeSwitch pro;
    const Uint8 colors[] = { 0, 0, 0, 255, 255, 255, 1, 2, 3, 0xFA, 0xCE, 0x10 };
    SDL_Gamepad *gamepad;
    SDL_PropertiesID props;

    pro.has_colors = supported;
    pro.short_colors = short_reply;
    pro.wrong_address = wrong_address;
    SDL_memcpy(pro.colors, colors, sizeof(colors));
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    props = SDL_GetGamepadProperties(gamepad);
    CHECK((pro.color_reads > 0) == supported);
    if (supported && !short_reply && !wrong_address) {
        CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_BODY_NUMBER, -1), 0);
        CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_BUTTONS_NUMBER, -1), 0xffffff);
        CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_LEFT_GRIP_NUMBER, -1), 0x010203);
        CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_RIGHT_GRIP_NUMBER, -1), 0xface10);
    } else {
        CHECK(!SDL_HasProperty(props, SDL_PROP_JOYSTICK_COLOR_BODY_NUMBER));
        CHECK(!SDL_HasProperty(props, SDL_PROP_JOYSTICK_COLOR_RIGHT_GRIP_NUMBER));
    }
    SDL_CloseGamepad(gamepad);
}

static void switch_colors(void) { CheckSwitchColors(true, false, false); }
static void switch_colors_absent(void) { CheckSwitchColors(false, false, false); }
static void switch_colors_short(void) { CheckSwitchColors(true, true, false); }
static void switch_colors_wrong_address(void) { CheckSwitchColors(true, false, true); }

static void switch_calibration(void)
{
    CheckCalibration(0, true);
}

static void switch_calibration_padding(void)
{
    CheckCalibration(0xFF, true);
}

static void switch_calibration_factory(void)
{
    CheckCalibration(0xFF, false);
}

static void switch_effect_size(void)
{
    static const int too_large[] = { 40, 47, 64, 256 };
    static FakeSwitch pro;
    SDL_AtomicInt *num_home_light = &pro.num_subcommands[FAKESWITCH_SET_HOME_LIGHT];
    SDL_AtomicInt *num_reads = &pro.num_subcommands[FAKESWITCH_READ_SPI_FLASH];
    SDL_Gamepad *gamepad;
    Uint8 effect[256];
    int i, count;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);

    /* The first byte is the subcommand and the packet has room for 38 bytes of parameters */
    for (i = 0; i < (int)sizeof(effect); ++i) {
        effect[i] = (Uint8)(i + 1);
    }
    effect[0] = FAKESWITCH_SET_HOME_LIGHT;
    count = SDL_GetAtomicInt(num_home_light);
    CHECK(SDL_SendGamepadEffect(gamepad, effect, 39));
    CHECK_INT(SDL_GetAtomicInt(num_home_light), count + 1);
    CHECK(SDL_memcmp(pro.subcommand_data, &effect[1], 38) == 0);

    count = SDL_GetAtomicInt(num_home_light);
    for (i = 0; i < SDL_arraysize(too_large); ++i) {
        CHECK(!SDL_SendGamepadEffect(gamepad, effect, too_large[i]));
        CHECK_INT(SDL_GetAtomicInt(num_home_light), count);
    }

    /* A read needs an address of 4 bytes and a size */
    effect[0] = FAKESWITCH_READ_SPI_FLASH;
    count = SDL_GetAtomicInt(num_reads);
    for (i = 2; i < 6; ++i) {
        CHECK(!SDL_SendGamepadEffect(gamepad, effect, i));
        CHECK_INT(SDL_GetAtomicInt(num_reads), count);
    }
    CHECK(SDL_SendGamepadEffect(gamepad, effect, 6));
    CHECK_INT(SDL_GetAtomicInt(num_reads), count + 1);
    CHECK(SDL_SendGamepadEffect(gamepad, effect, 39));
    CHECK_INT(SDL_GetAtomicInt(num_reads), count + 2);

    SDL_CloseGamepad(gamepad);
}

static void switch_player_led_hint(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(WaitForValue(&pro.player_lights, 0x1));
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "0");
    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&pro.player_lights, 0x0));
    CHECK(!HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "1");
    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&pro.player_lights, 0x1));
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "0");
    CHECK(!HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));
    SDL_CloseGamepad(gamepad);
    CHECK(WaitForValue(&pro.player_lights, 0x0));
}

static void switch_enable_sensors_while_idle(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "auto");
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, true);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);

    /* The simple mode only reports changes, so it's fine that there is no input for some time */
    clock_offset += 10000;
    SDL_UpdateGamepads();
    CHECK(SDL_GamepadConnected(gamepad));

    /* The sensors need the full mode, but the first report isn't there immediately */
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    SDL_UpdateGamepads();
    CHECK(SDL_GamepadConnected(gamepad));

    FakeSwitch_SendFullReport(&pro, 0x08, 0x00, 0x00);
    SDL_UpdateGamepads();
    CHECK(SDL_GamepadConnected(gamepad));
    CHECK(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));

    /* The full mode always sends reports, so now the controller is gone if there are none */
    clock_offset += 2000;
    SDL_UpdateGamepads();
    CHECK(SDL_GamepadConnected(gamepad));
    clock_offset += 2000;
    SDL_UpdateGamepads();
    CHECK(!SDL_GamepadConnected(gamepad));

    SDL_CloseGamepad(gamepad);
}

static void switch_enhanced_reports_hint(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(!SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));

    /* No other thread may change the joystick while this one has locked it */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    CHECK(!SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    SDL_UnlockJoysticks();

    SDL_UpdateJoysticks();
    CHECK(SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    CHECK(SDL_GamepadHasSensor(gamepad, SDL_SENSOR_ACCEL));
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, false));

    /* The sensors stay in the list, but they can't be used anymore */
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    SDL_UpdateJoysticks();
    CHECK(!SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    SDL_CloseGamepad(gamepad);
}

static void switch_home_led_hint(void)
{
    static const Uint8 read_calibration[] = { FAKESWITCH_READ_SPI_FLASH, 0x3D, 0x60, 0x00, 0x00, 18 };
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_HOME_LED, "1");
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(WaitForValue(&pro.home_light, 15));

    /* Only the thread that has locked the joystick may write to it */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_HOME_LED, "0");
    /* This waits for the reply, so all earlier packets are written too */
    CHECK(SDL_SendGamepadEffect(gamepad, read_calibration, sizeof(read_calibration)));
    CHECK_INT(SDL_GetAtomicInt(&pro.home_light), 15);
    SDL_UnlockJoysticks();

    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&pro.home_light, 0));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_HOME_LED, "1");
    SDL_CloseGamepad(gamepad);
    CHECK(WaitForValue(&pro.home_light, 15));
}

static void switch_unplug_while_opening(void)
{
    static FakeSwitch pro;
    SDL_Gamepad *gamepad;

    KeepFreedMemory();

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    pro.unplug_at_subcommand = FAKESWITCH_ENABLE_VIBRATION;
    InitJoysticks();
    CHECK(SDL_OpenGamepad(FindJoystick(pro.hid.path)) == NULL);
    UpdateDevices();
    CHECK(FindJoystick(pro.hid.path) == 0);

    /* The controller is gone, so nothing in SDL may still want to know about this */
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    CHECK_INT(CountCorruptedBlocks(), 0);
    SDL_ResetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS);
    CHECK_INT(CountCorruptedBlocks(), 0);

    /* The next try works */
    pro.unplug_at_subcommand = 0;
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    UpdateDevices();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO));
    SDL_CloseGamepad(gamepad);
    FakeHid_Unplug(&pro.hid);
    UpdateDevices();
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    CHECK_INT(CountCorruptedBlocks(), 0);
}

/* The player holds A, up on the dpad and left on the left stick all the time, while the game opens the
 * controller, closes it and opens it again */
static void CheckHeldInput(FakeHidDevice *device, const Uint8 *report, int size)
{
    int i;

    InitJoysticks();
    for (i = 0; i < 2; ++i) {
        SDL_Gamepad *gamepad = OpenGamepad(device);

        FakeHid_QueuePacket(device, report, size);
        CHECK(WaitForReads(device));
        CHECK(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
        CHECK(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP));
        CHECK(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) < -30000);
        CHECK(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH));
        CHECK(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN));
        CHECK(SDL_abs(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY)) < 1000);
        SDL_CloseGamepad(gamepad);
    }
}

static void switch_held_while_opening(void)
{
    static const Uint8 report[49] = { 0x30, 0, 0x80, 0x08, 0x00, 0x02, 0x00, 0x00, 0x80, 0x00, 0x08, 0x80 };
    static FakeSwitch pro;

    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, false);
    CheckHeldInput(&pro.hid, report, sizeof(report));
}

static void switch_simple_report_held_while_opening(void)
{
    /* Up is 0 here */
    static const Uint8 report[] = { 0x3F, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80 };
    static FakeSwitch pro;

    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "0");
    FakeSwitch_Plug(&pro, FAKESWITCH_PRO, true);
    CheckHeldInput(&pro.hid, report, sizeof(report));
}

static void switch_input_only_held_while_opening(void)
{
    /* Up and left are both 0 here */
    static const Uint8 report[8] = { 0x04, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x00 };
    static FakeSwitch pad;

    FakeSwitch_Plug(&pad, FAKESWITCH_INPUT_ONLY, false);
    CheckHeldInput(&pad.hid, report, sizeof(report));
}

/* ---------------------------------------------------------------------------
 * Two Joy-Cons as one controller, in SDL_hidapi_combined.c
 * ------------------------------------------------------------------------- */

static SDL_Gamepad *OpenPair(FakeSwitch *left, FakeSwitch *right)
{
    SDL_Gamepad *gamepad;

    FakeSwitch_Plug(left, FAKESWITCH_JOYCON_LEFT, true);
    FakeSwitch_Plug(right, FAKESWITCH_JOYCON_RIGHT, true);
    InitJoysticks();
    gamepad = SDL_OpenGamepad(WaitForJoystick(FAKESWITCH_PAIR_PATH));
    REQUIRE(gamepad != NULL);
    return gamepad;
}

static void pair_player_leds(void)
{
    static const int lights[] = { 0x1, 0x3, 0x7, 0xF };
    static FakeSwitch left, right;
    SDL_Gamepad *gamepad = OpenPair(&left, &right);
    int i;

    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));
    for (i = SDL_arraysize(lights) - 1; i >= 0; --i) {
        CHECK(SDL_SetGamepadPlayerIndex(gamepad, i));
        CHECK(WaitForValue(&left.player_lights, lights[i]));
        CHECK(WaitForValue(&right.player_lights, lights[i]));
    }
    SDL_CloseGamepad(gamepad);
}

static void pair_colors(void)
{
    static FakeSwitch left, right;
    SDL_Gamepad *gamepad;
    SDL_PropertiesID props;
    left.has_colors = right.has_colors = true;
    left.colors[0] = 1;
    left.colors[3] = 2;
    right.colors[1] = 3;
    right.colors[5] = 4;
    gamepad = OpenPair(&left, &right);
    props = SDL_GetGamepadProperties(gamepad);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_LEFT_BODY_NUMBER, -1), 0x010000);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_LEFT_BUTTONS_NUMBER, -1), 0x020000);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_RIGHT_BODY_NUMBER, -1), 0x0300);
    CHECK_INT(SDL_GetNumberProperty(props, SDL_PROP_JOYSTICK_COLOR_RIGHT_BUTTONS_NUMBER, -1), 4);
    SDL_CloseGamepad(gamepad);
}

static void pair_serial(void)
{
    static FakeSwitch left, right;
    SDL_Gamepad *gamepad = OpenPair(&left, &right);
    const char *serial = SDL_GetGamepadSerial(gamepad);

    REQUIRE(serial != NULL);
    CHECK(SDL_strcmp(serial, "01-02-03-04-05-01,01-02-03-04-05-02") == 0);
    SDL_CloseGamepad(gamepad);
}

/* ---------------------------------------------------------------------------
 * Nintendo Switch 2
 * ------------------------------------------------------------------------- */

#ifdef HAVE_LIBUSB
static void switch2_player_led_hint(void)
{
    static FakeSwitch2 pro;
    SDL_Gamepad *gamepad;

    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK_INT(pro.player_lights, 0x1);
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "0");
    SDL_UpdateJoysticks();
    CHECK_INT(pro.player_lights, 0x0);
    CHECK(!HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN));

    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "1");
    SDL_UpdateJoysticks();
    CHECK_INT(pro.player_lights, 0x1);
    CHECK(HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED, "0");
    CHECK_INT(pro.player_lights, 0x0);
    CHECK(!HasCapability(gamepad, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN));

    SDL_CloseGamepad(gamepad);
}

/* Turns the controller around the X axis with 1 radian per second and returns the speed that SDL has for that */
static float TurnController(FakeSwitch2 *controller, int samples, SDL_Gamepad *gamepad)
{
    float gyro[3] = { 0.0f, 0.0f, 0.0f };

    controller->samples = samples;
    controller->angle += samples / 800.0f;
    FakeSwitch2_SendReport(controller);
    SDL_UpdateGamepads();
    CHECK(SDL_GetGamepadSensorData(gamepad, SDL_SENSOR_GYRO, gyro, SDL_arraysize(gyro)));
    CHECK(SDL_fabsf(gyro[1]) < 0.001f);
    CHECK(SDL_fabsf(gyro[2]) < 0.001f);
    return gyro[0];
}

static void switch2_gyro_speed(void)
{
    /* A report can also come without a new sample */
    static const int samples[] = { 4, 3, 7, 0, 3, 0, 0, 1, 3 };
    static FakeSwitch2 pro;
    SDL_Gamepad *gamepad;
    int i;

    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    TurnController(&pro, 3, gamepad); /* There is no speed before the second report */
    for (i = 0; i < SDL_arraysize(samples); ++i) {
        const float speed = TurnController(&pro, samples[i], gamepad);
        const bool speed_is_1 = SDL_fabsf(speed - 1.0f) < 0.001f;
        if (!speed_is_1) {
            SDL_Log("The speed after %d samples is %f", samples[i], speed);
        }
        CHECK(speed_is_1);
    }

    SDL_CloseGamepad(gamepad);
}

static void switch2_gyro_enabled_again(void)
{
    static FakeSwitch2 pro;
    SDL_Gamepad *gamepad;

    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    CHECK(TurnController(&pro, 4, gamepad) < 1.001f);
    CHECK(SDL_fabsf(TurnController(&pro, 4, gamepad) - 1.0f) < 0.001f);

    /* The controller is turned further while the sensor is off */
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, false));
    TurnController(&pro, 400, gamepad);

    /* That must not count as the movement of a few milliseconds */
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    CHECK(TurnController(&pro, 4, gamepad) < 1.001f);
    CHECK(SDL_fabsf(TurnController(&pro, 4, gamepad) - 1.0f) < 0.001f);

    /* It's the same if the controller isn't open for some time */
    SDL_CloseGamepad(gamepad);
    pro.angle += 0.5f;
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));
    CHECK(TurnController(&pro, 4, gamepad) < 1.001f);
    CHECK(SDL_fabsf(TurnController(&pro, 4, gamepad) - 1.0f) < 0.001f);

    SDL_CloseGamepad(gamepad);
}

static void switch2_joycon_right_stick(void)
{
    /* Without the other Joy-Con the player holds this one sideways, with SL and SR on the top. Those are
     * on its left edge, so what is up for the player is left for the controller, and right is up. */
    static const struct {
        int x;
        int y;
        int gamepad_x;
        int gamepad_y;
    } positions[] = {
        { 2048, 2048, 0, 0 },
        { 0, 2048, 0, -1 },  /* The player moves the stick up, */
        { 4095, 2048, 0, 1 }, /* down, */
        { 2048, 0, -1, 0 },  /* left */
        { 2048, 4095, 1, 0 } /* and right */
    };
    static const Uint8 formats[] = { FAKESWITCH2_REPORT_JOYCON_RIGHT, FAKESWITCH2_REPORT_UNIFIED };
    static FakeSwitch2 joycon;
    SDL_Gamepad *gamepad;
    int i, j;

    FakeSwitch2_Plug(&joycon, FAKESWITCH2_JOYCON_RIGHT);
    InitJoysticks();
    CHECK_INT(joycon.report_format, FAKESWITCH2_REPORT_JOYCON_RIGHT);
    gamepad = OpenGamepad(&joycon.hid);

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        joycon.report_format = formats[i];
        for (j = 0; j < SDL_arraysize(positions); ++j) {
            joycon.stick_x = positions[j].x;
            joycon.stick_y = positions[j].y;
            FakeSwitch2_SendReport(&joycon);
            SDL_UpdateGamepads();
            /* The ends of the range are a bit less than 32767 */
            CHECK_INT(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) / 32000, positions[j].gamepad_x);
            CHECK_INT(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY) / 32000, positions[j].gamepad_y);
        }
    }

    SDL_CloseGamepad(gamepad);
}

/* The controller sends a report every 4 ms, and its clock usually counts microseconds */
static void CheckSensorTimestamps(Uint32 clock_ticks_per_report)
{
    static FakeSwitch2 pro;
    SDL_Gamepad *gamepad;
    SDL_Event event;
    Uint64 timestamp = 0;
    int i, num_events = 0, num_wrong = 0;

    SDL_zero(pro);
    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);
    CHECK(SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true));

    /* The clock has 32 bits, so it starts again after some time. Here this happens after 200 reports. */
    pro.report_format = FAKESWITCH2_REPORT_UNIFIED;
    pro.clock = 0u - 200 * clock_ticks_per_report + 1000;
    for (i = 0; i < 300; ++i) {
        FakeSwitch2_SendReport(&pro);
        SDL_UpdateGamepads();
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_SENSOR_UPDATE, SDL_EVENT_GAMEPAD_SENSOR_UPDATE) == 1) {
            if (num_events > 0 && event.gsensor.sensor_timestamp - timestamp != SDL_MS_TO_NS(4)) {
                if (num_wrong == 0) {
                    SDL_Log("The time goes from %" SDL_PRIu64 " to %" SDL_PRIu64, timestamp, event.gsensor.sensor_timestamp);
                }
                ++num_wrong;
            }
            timestamp = event.gsensor.sensor_timestamp;
            ++num_events;
        }
        pro.clock += clock_ticks_per_report;
    }
    CHECK_INT(num_wrong, 0);
    /* The driver needs about 100 reports to measure the speed of the clock */
    CHECK(num_events > 150);

    SDL_CloseGamepad(gamepad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    FakeHid_Unplug(&pro.hid);
}

static void switch2_sensor_timestamps(void)
{
    CheckSensorTimestamps(4000);
    /* The clock of some controllers has another unit */
    CheckSensorTimestamps(50000);
}

static void switch2_held_while_opening(void)
{
    static FakeSwitch2 pro;
    SDL_Gamepad *gamepad;
    int i;

    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    pro.buttons[0] = 0x02; /* A */
    pro.buttons[1] = 0x08; /* Up */
    for (i = 0; i < 2; ++i) {
        gamepad = OpenGamepad(&pro.hid);
        FakeSwitch2_SendReport(&pro);
        SDL_UpdateGamepads();
        CHECK(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
        CHECK(SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP));
        CHECK(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_SOUTH));
        SDL_CloseGamepad(gamepad);
    }

    /* Or the player releases them while the game isn't looking */
    SDL_zeroa(pro.buttons);
    gamepad = OpenGamepad(&pro.hid);
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    CHECK(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_EAST));
    CHECK(!SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP));
    SDL_CloseGamepad(gamepad);
}

typedef struct Switch2HDRumbleTestPacket
{
    Uint8 ucPacketType;
    Uint8 rgucLeft[5];
    Uint8 rgucRight[5];
} Switch2HDRumbleTestPacket;

static SDL_SpinLock switch2_rumble_lock;
static Uint8 switch2_last_rumble[64];
static int switch2_last_rumble_size;
static SDL_AtomicInt switch2_rumble_writes;

static void HandleSwitch2RumbleWrite(FakeHidDevice *device, const Uint8 *data, int size)
{
    (void)device;
    SDL_LockSpinlock(&switch2_rumble_lock);
    switch2_last_rumble_size = size;
    if (size > 0) {
        SDL_memcpy(switch2_last_rumble, data, SDL_min(size, (int)sizeof(switch2_last_rumble)));
    }
    SDL_UnlockSpinlock(&switch2_rumble_lock);
    SDL_AddAtomicInt(&switch2_rumble_writes, 1);
}

static void EncodeSwitch2TestHDRumble(Uint16 high_freq, Uint16 high_amp, Uint16 low_freq, Uint16 low_amp, Uint8 out[5])
{
    const Uint64 bits = (Uint64)(high_freq & 0x3ff) |
                        ((Uint64)(high_amp & 0x3ff) << 10) |
                        ((Uint64)(low_freq & 0x3ff) << 20) |
                        ((Uint64)(low_amp & 0x3ff) << 30);
    int i;

    for (i = 0; i < 5; ++i) {
        out[i] = (Uint8)(bits >> (i * 8));
    }
}

static Uint32 DecodeSwitch2HDRumbleAmpSum(const Uint8 data[5])
{
    Uint64 bits = 0;
    int i;

    for (i = 4; i >= 0; --i) {
        bits = (bits << 8) | data[i];
    }
    return (Uint32)(((bits >> 10) & 0x3ff) + ((bits >> 30) & 0x3ff));
}

static void switch2_hd_rumble_effect(void)
{
    static FakeSwitch2 pro;
    static FakeSwitch2 joycon_r;
    static FakeSwitch2 gamecube;
    SDL_Gamepad *gamepad;
    Switch2HDRumbleTestPacket packet;
    Uint8 expected_left[5];
    Uint8 expected_right[5];
    Uint8 snapshot[64];
    const Uint16 max_amp = 29000 >> 6;

    /* 1. Pro Controller: raw L+R HD rumble, clamping, validation, stop, and SDL_RumbleGamepad override */
    SDL_zero(pro);
    SDL_SetAtomicInt(&switch2_rumble_writes, 0);
    pro.hid.HandleWrite = HandleSwitch2RumbleWrite;
    FakeSwitch2_Plug(&pro, FAKESWITCH2_PRO);
    InitJoysticks();
    gamepad = OpenGamepad(&pro.hid);

    /* Validation error paths */
    CHECK(!SDL_SendGamepadEffect(gamepad, NULL, (int)sizeof(packet)));
    SDL_zero(packet);
    packet.ucPacketType = 0x02;
    CHECK(!SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet) - 1));
    packet.ucPacketType = 0x01;
    CHECK(!SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));

    /* Active HD rumble with over-limit amplitudes that must be clamped to RUMBLE_MAX >> 6 */
    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x3ff, 0x112, 0x100, packet.rgucLeft);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, 0x3ff, packet.rgucRight);
    EncodeSwitch2TestHDRumble(0x187, max_amp, 0x112, 0x100, expected_left);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, max_amp, expected_right);

    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_rumble_writes, 1));

    SDL_LockSpinlock(&switch2_rumble_lock);
    SDL_memcpy(snapshot, switch2_last_rumble, sizeof(snapshot));
    CHECK_INT(switch2_last_rumble_size, 64);
    SDL_UnlockSpinlock(&switch2_rumble_lock);

    CHECK_INT(snapshot[0x00], 0x02);
    CHECK_INT(snapshot[0x01] & 0xf0, 0x50);
    CHECK_INT(snapshot[0x11] & 0xf0, 0x50);
    CHECK(SDL_memcmp(&snapshot[0x02], expected_left, 5) == 0);
    CHECK(SDL_memcmp(&snapshot[0x12], expected_right, 5) == 0);

    /* Zero-amplitude packet stops HD rumble */
    SDL_Delay(20);
    SDL_zero(packet);
    packet.ucPacketType = 0x02;
    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_rumble_writes, 2));

    SDL_LockSpinlock(&switch2_rumble_lock);
    SDL_memcpy(snapshot, switch2_last_rumble, sizeof(snapshot));
    SDL_UnlockSpinlock(&switch2_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snapshot[0x02]), 0);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snapshot[0x12]), 0);

    /* SDL_RumbleGamepad(0, 0, 0) overrides an active HD rumble effect */
    SDL_Delay(20);
    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x100, 0x112, 0x100, packet.rgucLeft);
    EncodeSwitch2TestHDRumble(0x187, 0x100, 0x112, 0x100, packet.rgucRight);
    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_rumble_writes, 3));

    SDL_Delay(20);
    CHECK(SDL_RumbleGamepad(gamepad, 0, 0, 0));
    FakeSwitch2_SendReport(&pro);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_rumble_writes, 4));

    SDL_LockSpinlock(&switch2_rumble_lock);
    SDL_memcpy(snapshot, switch2_last_rumble, sizeof(snapshot));
    SDL_UnlockSpinlock(&switch2_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snapshot[0x02]), 0);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snapshot[0x12]), 0);

    SDL_CloseGamepad(gamepad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    FakeHid_Unplug(&pro.hid);

    /* 2. Joy-Con (R): uses the right half of the packet on report ID 0x01 */
    SDL_zero(joycon_r);
    SDL_SetAtomicInt(&switch2_rumble_writes, 0);
    joycon_r.hid.HandleWrite = HandleSwitch2RumbleWrite;
    FakeSwitch2_Plug(&joycon_r, FAKESWITCH2_JOYCON_RIGHT);
    InitJoysticks();
    gamepad = OpenGamepad(&joycon_r.hid);

    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x050, 0x112, 0x060, packet.rgucLeft);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, 0x3ff, packet.rgucRight);
    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    FakeSwitch2_SendReport(&joycon_r);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_rumble_writes, 1));

    SDL_LockSpinlock(&switch2_rumble_lock);
    SDL_memcpy(snapshot, switch2_last_rumble, sizeof(snapshot));
    SDL_UnlockSpinlock(&switch2_rumble_lock);
    CHECK_INT(snapshot[0x00], 0x01);
    CHECK(SDL_memcmp(&snapshot[0x02], expected_right, 5) == 0);

    SDL_CloseGamepad(gamepad);
    /* Closing while HD rumble is active must flush a zero-amplitude stop packet */
    CHECK(WaitForValue(&switch2_rumble_writes, 2));
    SDL_LockSpinlock(&switch2_rumble_lock);
    SDL_memcpy(snapshot, switch2_last_rumble, sizeof(snapshot));
    SDL_UnlockSpinlock(&switch2_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snapshot[0x02]), 0);

    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    FakeHid_Unplug(&joycon_r.hid);

    /* 3. Switch 2 GameCube controller: plain motor, HD rumble effect is unsupported */
    SDL_zero(gamecube);
    FakeSwitch2_Plug(&gamecube, FAKESWITCH2_GAMECUBE);
    InitJoysticks();
    gamepad = OpenGamepad(&gamecube.hid);
    CHECK(!SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    SDL_CloseGamepad(gamepad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    FakeHid_Unplug(&gamecube.hid);
}

static SDL_SpinLock switch2_pair_rumble_lock;
static Uint8 switch2_pair_last_rumble[2][64];
static SDL_AtomicInt switch2_pair_rumble_writes[2];

static void HandleSwitch2PairRumbleWrite(FakeHidDevice *device, const Uint8 *data, int size)
{
    const int idx = (device->product_id == FAKESWITCH2_JOYCON_RIGHT) ? 1 : 0;
    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    if (size > 0) {
        SDL_memcpy(switch2_pair_last_rumble[idx], data, SDL_min(size, (int)sizeof(switch2_pair_last_rumble[idx])));
    }
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    SDL_AddAtomicInt(&switch2_pair_rumble_writes[idx], 1);
}

/* Paired Switch 2 Joy-Con (L)+(R): asymmetric routing, single-sided silence without
   polling spam, invalid-packet preservation while active, and stop-on-close flush. */
static void switch2_hd_rumble_combined_and_close(void)
{
    static FakeSwitch2 left, right;
    SDL_Gamepad *gamepad;
    Switch2HDRumbleTestPacket packet;
    Switch2HDRumbleTestPacket bad_packet;
    Uint8 expected_left[5];
    Uint8 expected_right[5];
    Uint8 snap_l[64];
    Uint8 snap_r[64];
    const Uint16 max_amp = 29000 >> 6;

    SDL_zero(left);
    SDL_zero(right);
    SDL_zeroa(switch2_pair_last_rumble);
    SDL_SetAtomicInt(&switch2_pair_rumble_writes[0], 0);
    SDL_SetAtomicInt(&switch2_pair_rumble_writes[1], 0);
    left.hid.HandleWrite = HandleSwitch2PairRumbleWrite;
    right.hid.HandleWrite = HandleSwitch2PairRumbleWrite;

    FakeSwitch2_Plug(&left, FAKESWITCH2_JOYCON_LEFT);
    FakeSwitch2_Plug(&right, FAKESWITCH2_JOYCON_RIGHT);
    InitJoysticks();
    gamepad = SDL_OpenGamepad(WaitForJoystick(FAKESWITCH_PAIR_PATH));
    REQUIRE(gamepad != NULL);

    /* 1. Asymmetric L+R HD rumble routes rgucLeft -> L and rgucRight -> R */
    SDL_zero(packet);
    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x3ff, 0x112, 0x100, packet.rgucLeft);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, 0x3ff, packet.rgucRight);
    EncodeSwitch2TestHDRumble(0x187, max_amp, 0x112, 0x100, expected_left);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, max_amp, expected_right);

    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 1));
    CHECK(WaitForValue(&switch2_pair_rumble_writes[1], 1));

    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    SDL_memcpy(snap_l, switch2_pair_last_rumble[0], sizeof(snap_l));
    SDL_memcpy(snap_r, switch2_pair_last_rumble[1], sizeof(snap_r));
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    CHECK_INT(snap_l[0x00], 0x01);
    CHECK_INT(snap_r[0x00], 0x01);
    CHECK(SDL_memcmp(&snap_l[0x02], expected_left, 5) == 0);
    CHECK(SDL_memcmp(&snap_r[0x02], expected_right, 5) == 0);

    /* 2. Invalid packet while HD rumble is active must fail and leave active rumble intact */
    SDL_zero(bad_packet);
    bad_packet.ucPacketType = 0x01;
    CHECK(!SDL_SendGamepadEffect(gamepad, &bad_packet, (int)sizeof(bad_packet)));
    SDL_Delay(35);
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 2));
    CHECK(WaitForValue(&switch2_pair_rumble_writes[1], 2));

    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    SDL_memcpy(snap_l, switch2_pair_last_rumble[0], sizeof(snap_l));
    SDL_memcpy(snap_r, switch2_pair_last_rumble[1], sizeof(snap_r));
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    CHECK(SDL_memcmp(&snap_l[0x02], expected_left, 5) == 0);
    CHECK(SDL_memcmp(&snap_r[0x02], expected_right, 5) == 0);

    /* 3. Single-sided HD rumble (Left active, Right zero): Right sends one stop packet
       and stops polling while Left continues and SDL_RumbleGamepad(0,0,0) still stops Left */
    SDL_zero(packet);
    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x100, 0x112, 0x100, packet.rgucLeft);
    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    SDL_Delay(35);
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 3));
    CHECK(WaitForValue(&switch2_pair_rumble_writes[1], 3));

    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    SDL_memcpy(snap_r, switch2_pair_last_rumble[1], sizeof(snap_r));
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snap_r[0x02]), 0);

    /* Subsequent tick: Left continues rumbling, silent Right must NOT spam extra packets */
    SDL_Delay(35);
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 4));
    SDL_Delay(20);
    CHECK_INT(SDL_GetAtomicInt(&switch2_pair_rumble_writes[1]), 3);

    /* SDL_RumbleGamepad(0,0,0) must still stop Left (joystick->rumble_effect_active remained true) */
    SDL_Delay(35);
    CHECK(SDL_RumbleGamepad(gamepad, 0, 0, 0));
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 5));
    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    SDL_memcpy(snap_l, switch2_pair_last_rumble[0], sizeof(snap_l));
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snap_l[0x02]), 0);

    /* 4. Closing while both sides have active HD rumble flushes zero stop packets to both */
    SDL_zero(packet);
    packet.ucPacketType = 0x02;
    EncodeSwitch2TestHDRumble(0x187, 0x100, 0x112, 0x100, packet.rgucLeft);
    EncodeSwitch2TestHDRumble(0x210, 0x080, 0x099, 0x100, packet.rgucRight);
    CHECK(SDL_SendGamepadEffect(gamepad, &packet, (int)sizeof(packet)));
    SDL_Delay(35);
    FakeSwitch2_SendReport(&left);
    FakeSwitch2_SendReport(&right);
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 6));
    CHECK(WaitForValue(&switch2_pair_rumble_writes[1], 4));

    SDL_CloseGamepad(gamepad);
    CHECK(WaitForValue(&switch2_pair_rumble_writes[0], 7));
    CHECK(WaitForValue(&switch2_pair_rumble_writes[1], 5));

    SDL_LockSpinlock(&switch2_pair_rumble_lock);
    SDL_memcpy(snap_l, switch2_pair_last_rumble[0], sizeof(snap_l));
    SDL_memcpy(snap_r, switch2_pair_last_rumble[1], sizeof(snap_r));
    SDL_UnlockSpinlock(&switch2_pair_rumble_lock);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snap_l[0x02]), 0);
    CHECK_INT((int)DecodeSwitch2HDRumbleAmpSum(&snap_r[0x02]), 0);

    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    FakeHid_Unplug(&left.hid);
    FakeHid_Unplug(&right.hid);
}

#define SWITCH2_CASE(name) { #name, name }
#else
static void NoLibUSB(void)
{
    SKIP("SDL is built without libusb, which the Switch 2 driver needs");
}

#define SWITCH2_CASE(name) { #name, NoLibUSB }
#endif /* HAVE_LIBUSB */

/* ---------------------------------------------------------------------------
 * Wii Remote
 * ------------------------------------------------------------------------- */

static void InitWithWiiRemote(FakeWii *remote)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII, "1");
    FakeWii_Plug(remote);
    InitJoysticks();
}

static void wii_change_extension(void)
{
    static const char * const names[] = {
        "Nintendo Wii Remote",
        "Nintendo Wii Remote with Classic Controller"
    };
    static FakeWii remote;
    SDL_Gamepad *gamepad;
    SDL_JoystickID instance_id;
    int i;

    InitWithWiiRemote(&remote);

    /* Each time the joystick is replaced by one with the features of the new extension */
    for (i = 0; i < 4; ++i) {
        const bool classic_controller = (i % 2) != 0;

        instance_id = WaitForJoystick(remote.hid.path);
        REQUIRE(instance_id != 0);
        CHECK(SDL_strcmp(SDL_GetJoystickNameForID(instance_id), names[classic_controller]) == 0);
        gamepad = OpenGamepad(&remote.hid);

        FakeWii_SetExtension(&remote, classic_controller ? FAKEWII_NO_EXTENSION : FAKEWII_CLASSIC_CONTROLLER);
        CHECK(WaitForDisconnect(gamepad));
        SDL_CloseGamepad(gamepad);
    }
}

static void wii_nunchuk(void)
{
    static FakeWii remote;
    SDL_Gamepad *gamepad;
    SDL_JoystickID instance_id;

    remote.extension = FAKEWII_NUNCHUK;
    InitWithWiiRemote(&remote);

    instance_id = WaitForJoystick(remote.hid.path);
    CHECK(instance_id != 0);
    if (instance_id) {
        CHECK(SDL_strcmp(SDL_GetJoystickNameForID(instance_id), "Nintendo Wii Remote with Nunchuk") == 0);
        gamepad = OpenGamepad(&remote.hid);
        CHECK(SDL_GamepadHasAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX));
        SDL_CloseGamepad(gamepad);
    }

    /* The kernel has an own device for it, which only has the controls of the Nunchuk */
    CHECK(SDL_ShouldIgnoreJoystick(0x057e, 0x0306, 0, "Nintendo Wii Remote Nunchuk"));
}

static void wii_idle_before_opening(void)
{
    static FakeWii remote;
    SDL_Gamepad *gamepad;
    int i;

    /* The application has been running for some time when the remote is turned on */
    clock_offset += 10000;
    InitWithWiiRemote(&remote);
    for (i = 0; i < 3; ++i) {
        CHECK(FindJoystick(remote.hid.path) != 0);
        SDL_UpdateJoysticks();
    }

    /* The player also takes some time to choose a controller */
    clock_offset += 10000;
    SDL_UpdateJoysticks();
    CHECK(FindJoystick(remote.hid.path) != 0);
    gamepad = OpenGamepad(&remote.hid);
    clock_offset += 2000;
    SDL_UpdateJoysticks();
    CHECK(SDL_GamepadConnected(gamepad));

    /* An open remote sends reports all the time, so now it is gone if there are none */
    clock_offset += 4000;
    CHECK(WaitForDisconnect(gamepad));
    SDL_CloseGamepad(gamepad);
}

static void wii_interrupted_connection(void)
{
    static FakeWii remote;
    SDL_Gamepad *gamepad;
    int i;

    InitWithWiiRemote(&remote);
    gamepad = OpenGamepad(&remote.hid);

    /* SDL asks for the status once at the start, and then the remote only sends its reports */
    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&remote.num_status_requests, 1));
    CHECK(WaitForReads(&remote.hid));
    CHECK(SDL_GamepadConnected(gamepad));

    /* The remote is out of range for some time */
    clock_offset += 4000;
    CHECK(WaitForDisconnect(gamepad));
    SDL_CloseGamepad(gamepad);
    for (i = 0; i < 10; ++i) {
        SDL_UpdateJoysticks();
        CHECK(FindJoystick(remote.hid.path) == 0);
        SDL_Delay(1);
    }

    /* The Bluetooth connection still exists, so the remote continues with its reports */
    FakeWii_SendReport(&remote);
    CHECK(WaitForJoystick(remote.hid.path) != 0);
    CHECK_INT(remote.hid.num_opens, 1);
    SDL_CloseGamepad(OpenGamepad(&remote.hid));
}

static void wii_player_led_hint(void)
{
    static FakeWii remote;
    SDL_Gamepad *gamepad;

    InitWithWiiRemote(&remote);
    gamepad = OpenGamepad(&remote.hid);
    CHECK(WaitForValue(&remote.leds, 0x10));

    /* Only the thread that has locked the joystick may write to it */
    SDL_LockJoysticks();
    SetHintWhileJoysticksAreLocked(SDL_HINT_JOYSTICK_HIDAPI_WII_PLAYER_LED, "0");
    /* The reports are written in order, so this one comes after all earlier ones */
    CHECK(SDL_RumbleGamepad(gamepad, 0xFFFF, 0xFFFF, 10000));
    CHECK(WaitForValue(&remote.rumble, 0x01));
    CHECK_INT(SDL_GetAtomicInt(&remote.leds), 0x10);
    SDL_UnlockJoysticks();

    SDL_UpdateJoysticks();
    CHECK(WaitForValue(&remote.leds, 0x01));

    /* Without another thread in the way, this doesn't need an update */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII_PLAYER_LED, "1");
    SDL_CloseGamepad(gamepad);
    CHECK(WaitForValue(&remote.leds, 0x11));
}

/* ---------------------------------------------------------------------------
 * GameCube adapter
 * ------------------------------------------------------------------------- */

/* The first two bytes of each slot in the reports of the adapter: 0x10 for a controller, and its buttons */
static Uint8 gamecube_slots[4][2];

/* Which motors the last rumble report has turned on, one byte for each slot */
static SDL_AtomicInt gamecube_rumble;

static void SendGameCubeReport(FakeHidDevice *adapter)
{
    Uint8 report[37] = { 0x21 };
    int i;

    for (i = 0; i < 4; ++i) {
        Uint8 *slot = &report[1 + i * 9];
        slot[0] = gamecube_slots[i][0];
        slot[1] = gamecube_slots[i][1];
        SDL_memset(&slot[3], 0x80, 4);
    }
    FakeHid_QueuePacket(adapter, report, sizeof(report));
}

static void HandleGameCubeWrite(FakeHidDevice *adapter, const Uint8 *data, int size)
{
    if (data[0] == 0x13) { /* The adapter starts to send reports */
        SendGameCubeReport(adapter);
    } else if (data[0] == 0x11 && size == 5) {
        SDL_SetAtomicInt(&gamecube_rumble, (data[1] << 24) | (data[2] << 16) | (data[3] << 8) | data[4]);
    }
}

static void InitWithGameCubeAdapter(FakeHidDevice *adapter)
{
    adapter->path = "fake-gamecube-adapter";
    adapter->name = L"WUP-028";
    adapter->vendor_id = 0x057e;
    adapter->product_id = 0x0337;
    adapter->HandleWrite = HandleGameCubeWrite;
    FakeHid_Plug(adapter);
    InitJoysticks();
}

/* Opens the controllers in the first slots that have one, and returns their number */
static int OpenGameCubeControllers(const FakeHidDevice *adapter, SDL_Gamepad **gamepads, int max_gamepads)
{
    int i, count = 0, num_gamepads = 0;
    SDL_JoystickID *joysticks = SDL_GetJoysticks(&count);

    for (i = 0; i < count && num_gamepads < max_gamepads; ++i) {
        const char *path = SDL_GetJoystickPathForID(joysticks[i]);
        if (path && SDL_strcmp(path, adapter->path) == 0) {
            gamepads[num_gamepads] = SDL_OpenGamepad(joysticks[i]);
            REQUIRE(gamepads[num_gamepads] != NULL);
            ++num_gamepads;
        }
    }
    SDL_free(joysticks);
    return num_gamepads;
}

static void gamecube_reconnect_adapter(void)
{
    static FakeHidDevice adapter;
    SDL_Gamepad *gamepads[2];
    int i, num_opens;

    gamecube_slots[1][0] = 0x10;
    gamecube_slots[2][0] = 0x10;
    InitWithGameCubeAdapter(&adapter);
    REQUIRE(OpenGameCubeControllers(&adapter, gamepads, 2) == 2);

    Replug(&adapter);
    for (i = 0; i < 2; ++i) {
        CHECK(WaitForDisconnect(gamepads[i]));
        SDL_CloseGamepad(gamepads[i]);
    }
    CHECK(WaitForJoystick(adapter.path) != 0);
    REQUIRE(OpenGameCubeControllers(&adapter, gamepads, 2) == 2);
    gamecube_slots[1][1] = 0x01;
    gamecube_slots[2][1] = 0x02;
    SendGameCubeReport(&adapter);
    CHECK(WaitForButton(gamepads[0], SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(!SDL_GetGamepadButton(gamepads[1], SDL_GAMEPAD_BUTTON_SOUTH));

    /* The same without any controllers in the adapter */
    SDL_zeroa(gamecube_slots);
    SendGameCubeReport(&adapter);
    for (i = 0; i < 2; ++i) {
        CHECK(WaitForDisconnect(gamepads[i]));
        SDL_CloseGamepad(gamepads[i]);
    }
    CHECK(FindJoystick(adapter.path) == 0);
    num_opens = adapter.num_opens;
    Replug(&adapter);
    for (i = 0; i < 2000 && adapter.num_opens == num_opens; ++i) {
        SDL_Delay(1);
        SDL_UpdateJoysticks();
    }
    gamecube_slots[0][0] = 0x10;
    SendGameCubeReport(&adapter);
    CHECK(WaitForJoystick(adapter.path) != 0);
}

static void gamecube_stop_rumble_on_quit(void)
{
    static FakeHidDevice adapter;
    SDL_Gamepad *gamepads[2];
    int i;

    /* The adapter has power for the motors */
    gamecube_slots[0][0] = 0x14;
    gamecube_slots[1][0] = 0x14;
    InitWithGameCubeAdapter(&adapter);
    REQUIRE(OpenGameCubeControllers(&adapter, gamepads, 2) == 2);

    for (i = 0; i < 2; ++i) {
        CHECK(SDL_RumbleGamepad(gamepads[i], 0xFFFF, 0xFFFF, 10000));
    }
    SDL_UpdateGamepads();
    CHECK(WaitForValue(&gamecube_rumble, 0x01010000));

    /* The motors would stay on until the adapter is unplugged */
    for (i = 0; i < 2; ++i) {
        SDL_CloseGamepad(gamepads[i]);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    CHECK_INT(SDL_GetAtomicInt(&gamecube_rumble), 0);
}

static const RegressionCase cases[] = {
    { "reconnect_open_joystick", reconnect_open_joystick },
    { "reconnect_before_opening", reconnect_before_opening },
    { "reconnect_half_of_pair", reconnect_half_of_pair },
    { "reconnect_not_after_timeout", reconnect_not_after_timeout },
    { "switch_colors", switch_colors },
    { "switch_colors_absent", switch_colors_absent },
    { "switch_colors_short", switch_colors_short },
    { "switch_colors_wrong_address", switch_colors_wrong_address },
    { "pair_colors", pair_colors },
    { "switch_calibration", switch_calibration },
    { "switch_calibration_padding", switch_calibration_padding },
    { "switch_calibration_factory", switch_calibration_factory },
    { "switch_effect_size", switch_effect_size },
    { "switch_player_led_hint", switch_player_led_hint },
    { "switch_enable_sensors_while_idle", switch_enable_sensors_while_idle },
    { "switch_enhanced_reports_hint", switch_enhanced_reports_hint },
    { "switch_home_led_hint", switch_home_led_hint },
    { "switch_unplug_while_opening", switch_unplug_while_opening },
    { "switch_held_while_opening", switch_held_while_opening },
    { "switch_simple_report_held_while_opening", switch_simple_report_held_while_opening },
    { "switch_input_only_held_while_opening", switch_input_only_held_while_opening },
    { "pair_player_leds", pair_player_leds },
    { "pair_serial", pair_serial },
    SWITCH2_CASE(switch2_player_led_hint),
    SWITCH2_CASE(switch2_gyro_speed),
    SWITCH2_CASE(switch2_gyro_enabled_again),
    SWITCH2_CASE(switch2_joycon_right_stick),
    SWITCH2_CASE(switch2_sensor_timestamps),
    SWITCH2_CASE(switch2_held_while_opening),
    SWITCH2_CASE(switch2_hd_rumble_effect),
    SWITCH2_CASE(switch2_hd_rumble_combined_and_close),
    { "wii_change_extension", wii_change_extension },
    { "wii_idle_before_opening", wii_idle_before_opening },
    { "wii_interrupted_connection", wii_interrupted_connection },
    { "wii_player_led_hint", wii_player_led_hint },
    { "wii_nunchuk", wii_nunchuk },
    { "gamecube_reconnect_adapter", gamecube_reconnect_adapter },
    { "gamecube_stop_rumble_on_quit", gamecube_stop_rumble_on_quit },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
