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

static const RegressionCase cases[] = {
    { "switch_effect_size", switch_effect_size },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
