/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The file in which Steam describes its virtual gamepads */

#include "SDL_internal.h"

/* The file is only checked every few seconds, so this has a clock that the test sets */
static Uint64 fake_ticks = 1000;

static Uint64 GetFakeTicks(void)
{
    return fake_ticks;
}

#undef SDL_GetTicks
#define SDL_GetTicks GetFakeTicks
#include "joystick/SDL_steam_virtual_gamepad.c"

#include <fcntl.h>
#include <time.h>

#include "regression.h"

#define INFO_FILE "regress_joystick_steam_info.txt"

static void WriteInfo(const char *name, time_t seconds, long nanoseconds)
{
    struct timespec times[2];
    SDL_PathInfo info;
    char *text = NULL;

    REQUIRE(SDL_asprintf(&text, "[slot 0]\nname=%s\nVID=0x1234\nPID=0x5678\n", name) > 0);
    REQUIRE(SDL_SaveFile(INFO_FILE, text, SDL_strlen(text)));
    SDL_free(text);

    times[0].tv_sec = times[1].tv_sec = seconds;
    times[0].tv_nsec = times[1].tv_nsec = nanoseconds;
    REQUIRE(utimensat(AT_FDCWD, INFO_FILE, times, 0) == 0);
    REQUIRE(SDL_GetPathInfo(INFO_FILE, &info));
    if (info.modify_time != SDL_SECONDS_TO_NS((SDL_Time)seconds) + nanoseconds) {
        SDL_RemovePath(INFO_FILE);
        SKIP("The file system only stores the time in seconds");
    }
}

static bool UpdateInfo(void)
{
    fake_ticks += 10000;
    return SDL_UpdateSteamVirtualGamepadInfo();
}

static void CheckName(const char *expected)
{
    const SDL_SteamVirtualGamepadInfo *info = SDL_GetSteamVirtualGamepadInfo(0);

    REQUIRE(info != NULL && info->name != NULL);
    if (SDL_strcmp(info->name, expected) != 0) {
        SDL_Log("The name is %s", info->name);
    }
    CHECK(SDL_strcmp(info->name, expected) == 0);
}

static void two_changes_in_a_second(void)
{
    WriteInfo("First", 1700000000, 100000000);
    REQUIRE(SDL_setenv_unsafe("SteamVirtualGamepadInfo", INFO_FILE, 1) == 0);

    SDL_LockJoysticks();
    SDL_InitSteamVirtualGamepadInfo();
    CheckName("First");

    WriteInfo("Second", 1700000000, 100000001);
    CHECK(UpdateInfo());
    CheckName("Second");
    CHECK(!UpdateInfo());

    WriteInfo("Third", 1700000001, 100000001);
    CHECK(UpdateInfo());
    CheckName("Third");
    CHECK(!UpdateInfo());

    SDL_QuitSteamVirtualGamepadInfo();
    SDL_UnlockJoysticks();
    SDL_RemovePath(INFO_FILE);
}

static const RegressionCase cases[] = {
    { "two_changes_in_a_second", two_changes_in_a_second },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
