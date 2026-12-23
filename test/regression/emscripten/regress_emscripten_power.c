/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_GetPowerInfo() on Emscripten, with a fake battery */

#include "SDL_internal.h"

#undef SDL_POWER_LINUX
#define SDL_POWER_EMSCRIPTEN 1

#include "power/SDL_power.c"
#include "power/emscripten/SDL_syspower.c"

#include "../regression.h"

/* This is volatile so that the compiler can't know the values and use undefined conversions to skip the checks */
static volatile EmscriptenBatteryEvent battery;

EMSCRIPTEN_RESULT emscripten_get_battery_status(EmscriptenBatteryEvent *batteryState)
{
    *batteryState = battery;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

static void set_battery(double level, bool charging, double charging_time, double discharging_time)
{
    battery.level = level;
    battery.charging = charging;
    battery.chargingTime = charging_time;
    battery.dischargingTime = discharging_time;
}

static void percentage(void)
{
    int i;

    for (i = 0; i <= 100; ++i) {
        int seconds = 0;
        int percent = -2;

        set_battery(i / 100.0, false, HUGE_VAL, 3600.0);
        CHECK_INT(SDL_GetPowerInfo(&seconds, &percent), SDL_POWERSTATE_ON_BATTERY);
        CHECK_INT(percent, i);
        CHECK_INT(seconds, 3600);
    }
}

static void unknown_time(void)
{
    int seconds = 0;
    int percent = -2;

    set_battery(0.5, true, 1800.0, HUGE_VAL);
    CHECK_INT(SDL_GetPowerInfo(&seconds, &percent), SDL_POWERSTATE_CHARGING);
    CHECK_INT(seconds, -1);
    CHECK_INT(percent, 50);

    seconds = 0;
    set_battery(0.5, false, HUGE_VAL, HUGE_VAL);
    CHECK_INT(SDL_GetPowerInfo(&seconds, &percent), SDL_POWERSTATE_ON_BATTERY);
    CHECK_INT(seconds, -1);
    CHECK_INT(percent, 50);

    set_battery(0.0, false, HUGE_VAL, 0.0);
    CHECK_INT(SDL_GetPowerInfo(&seconds, &percent), SDL_POWERSTATE_ON_BATTERY);
    CHECK_INT(seconds, 0);
    CHECK_INT(percent, 0);
}

static const RegressionCase cases[] = {
    { "percentage", percentage },
    { "unknown_time", unknown_time },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
