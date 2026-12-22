/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The gameport driver, with a fake gameport. It takes the place of the Linux driver. */

#include "SDL_internal.h"

#define SDL_JOYSTICK_DOS       1
#define SDL_DOS_JoystickDriver SDL_LINUX_JoystickDriver

#include <pc.h>

/* From DJGPP's <time.h> */
typedef long long uclock_t;
#define UCLOCKS_PER_SEC 1193180
static uclock_t current_clock;

static uclock_t uclock(void)
{
    return current_clock += 5;
}

#include "../../../src/joystick/dos/SDL_sysjoystick.c"

#include "../regression.h"

static uclock_t axis_clock;
static int stick_x = 600;
static const int stick_y = 600;
static int axis_reads;

/* Writing starts a timer for each axis, which runs for as long as the stick is far */
void outportb(unsigned short port, unsigned char data)
{
    CHECK_INT(port, GAMEPORT);
    axis_clock = current_clock;
    ++axis_reads;
}

unsigned char inportb(unsigned short port)
{
    const uclock_t elapsed = current_clock - axis_clock;

    CHECK_INT(port, GAMEPORT);
    return (unsigned char)(0xF0 | (elapsed < stick_x ? GAMEPORT_AXIS_X : 0) | (elapsed < stick_y ? GAMEPORT_AXIS_Y : 0));
}

/* Moves the stick to the right and returns the position of the axis */
static Sint16 move_stick(void)
{
    SDL_JoystickID *joysticks;
    SDL_Joystick *joystick = NULL;
    Sint16 axis;
    int count = 0;

    REQUIRE(SDL_Init(SDL_INIT_JOYSTICK));
    joysticks = SDL_GetJoysticks(&count);
    if (joysticks && count == 1) {
        joystick = SDL_OpenJoystick(joysticks[0]);
    }
    SDL_free(joysticks);
    REQUIRE(joystick != NULL);

    axis_reads = 0;
    for (stick_x = 600; stick_x <= 1000; stick_x += 200) {
        SDL_Delay(20); /* the axes are read at most every 16 ms */
        SDL_UpdateJoysticks();
    }
    CHECK_INT(axis_reads, 3);
    axis = SDL_GetJoystickAxis(joystick, 0);
    SDL_CloseJoystick(joystick);
    return axis;
}

static void axes_after_restart(void)
{
    Sint16 axis;

#ifndef SDL_JOYSTICK_LINUX
    SKIP("needs the Linux joystick driver, which is replaced");
#endif

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

    /* The time that SDL returns starts at 0 again after SDL_Quit() */
    REQUIRE(SDL_Init(0));
    SDL_GetTicks();
    SDL_Delay(500);
    axis = move_stick();
    CHECK(axis > 0);
    SDL_Quit();

    CHECK_INT(move_stick(), axis);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "axes_after_restart", axes_after_restart },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
