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

#include "fakeswitch.h"
#include "fakeswitch2.h"
#include "regression.h"

static void InitJoysticks(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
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
 * Nintendo Switch
 * ------------------------------------------------------------------------- */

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

#define SWITCH2_CASE(name) { #name, name }
#else
static void NoLibUSB(void)
{
    SKIP("SDL is built without libusb, which the Switch 2 driver needs");
}

#define SWITCH2_CASE(name) { #name, NoLibUSB }
#endif /* HAVE_LIBUSB */

static const RegressionCase cases[] = {
    { "switch_effect_size", switch_effect_size },
    { "switch_player_led_hint", switch_player_led_hint },
    SWITCH2_CASE(switch2_player_led_hint),
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
