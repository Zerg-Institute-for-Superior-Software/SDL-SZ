/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the mapping of XInput devices. It doesn't need XInput, so this works on other platforms, too. */

#include "SDL_internal.h"

#ifndef SDL_JOYSTICK_XINPUT
#define SDL_JOYSTICK_XINPUT 1
#include "../../../src/joystick/SDL_gamepad.c"
#endif

#include "../regression.h"

static void CheckXInputMapping(const char *name)
{
    SDL_GUID guid;
    char *mapping;
    char expected[64];

    SDL_zero(guid);
    guid.data[14] = 'x';
    mapping = SDL_GetGamepadMappingForGUID(guid);
    REQUIRE(mapping != NULL);
    SDL_snprintf(expected, sizeof(expected), ",%s,a:", name);
    if (!SDL_strstr(mapping, expected)) {
        printf("mapping: %s\nexpected: %s\n", mapping, name);
    }
    CHECK(SDL_strstr(mapping, expected) != NULL);
    SDL_free(mapping);
}

/* There is only one mapping for all XInput devices, and the one of the user is more important than the one of the program */
static void mapping_priority(void)
{
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    CheckXInputMapping("*");
    CHECK_INT(SDL_AddGamepadMapping("xinput,Program 1,a:b5,"), 0);
    CheckXInputMapping("Program 1");
    CHECK_INT(SDL_AddGamepadMapping("xinput,Program 2,a:b6,"), 0);
    CheckXInputMapping("Program 2");
    SDL_Quit();

    SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG, "xinput,User,a:b7,");
    REQUIRE(SDL_Init(SDL_INIT_GAMEPAD));
    CheckXInputMapping("User");
    CHECK_INT(SDL_AddGamepadMapping("xinput,Program,a:b8,"), 0);
    CheckXInputMapping("User");
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "mapping_priority", mapping_priority },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
