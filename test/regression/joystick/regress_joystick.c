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

#include "regression.h"

#define TIMEOUT_MS 5000

/* Runs a function in another thread, and ends the test if it doesn't return */
static void RunWithTimeout(SDL_ThreadFunction function, void *userdata)
{
    SDL_Thread *thread = SDL_CreateThread(function, "regress_joystick", userdata);
    const Uint64 timeout = SDL_GetTicks() + TIMEOUT_MS;

    REQUIRE(thread != NULL);
    while (SDL_GetThreadState(thread) != SDL_THREAD_COMPLETE) {
        REQUIRE(SDL_GetTicks() < timeout);
        SDL_Delay(1);
    }
    SDL_WaitThread(thread, NULL);
}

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

static const RegressionCase cases[] = {
    { "virtual_256_controls", virtual_256_controls },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
