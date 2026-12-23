/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Local times on Windows in several time zones, whatever the one of the machine is */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

static TIME_ZONE_INFORMATION time_zone;

static BOOL WINAPI HookedSystemTimeToTzSpecificLocalTime(const TIME_ZONE_INFORMATION *zone, const SYSTEMTIME *utc, LPSYSTEMTIME local)
{
    return SystemTimeToTzSpecificLocalTime(&time_zone, utc, local);
}

#undef SystemTimeToTzSpecificLocalTime
#define SystemTimeToTzSpecificLocalTime HookedSystemTimeToTzSpecificLocalTime

#include "../../../src/time/windows/SDL_systime.c"

#include "../regression.h"

/* Seconds since 1970 */
#define JANUARY_2026 1767225600
#define JULY_2026    1782864000

/* The offsets are seconds east of UTC, and `daylight` is the one in July. */
static void SetTimeZone(int standard, int daylight)
{
    SDL_zero(time_zone);
    time_zone.Bias = -standard / 60;
    if (daylight != standard) {
        /* The last Sunday of March and October, as in Europe */
        time_zone.DaylightBias = -(daylight - standard) / 60;
        time_zone.DaylightDate.wMonth = 3;
        time_zone.DaylightDate.wDay = 5;
        time_zone.DaylightDate.wHour = 2;
        time_zone.StandardDate.wMonth = 10;
        time_zone.StandardDate.wDay = 5;
        time_zone.StandardDate.wHour = 3;
    }
}

static void CheckLocalTime(SDL_Time ticks, int utc_offset)
{
    SDL_DateTime dt;
    SDL_Time converted = 0;

    SDL_zero(dt);
    CHECK(SDL_TimeToDateTime(ticks, &dt, true));
    CHECK(SDL_DateTimeToTime(&dt, &converted));
    if (dt.utc_offset != utc_offset || converted != ticks) {
        printf("%lld ns: offset %d, expected %d, converted back %lld ns\n",
               (long long)ticks, dt.utc_offset, utc_offset, (long long)converted);
        CHECK(!"wrong local time");
    }
}

static void utc_offset(void)
{
    static const struct
    {
        int standard;
        int daylight;
    } zones[] = {
        { 0, 0 },
        { 3600, 7200 },       /* Berlin */
        { 20700, 20700 },     /* Kathmandu, 5:45 */
        { 50400, 50400 },     /* Kiritimati, 14:00 */
        { -12600, -9000 },    /* Newfoundland, 3:30 west */
        { -36000, -36000 }    /* Hawaii */
    };
    static const int fractions[] = { 0, 1, 99, 100, 500000, 999999, 1000000, 1000001, 999999999 };
    int i, j;

    for (i = 0; i < SDL_arraysize(zones); ++i) {
        const int standard = zones[i].standard;
        const int daylight = zones[i].daylight;

        SetTimeZone(standard, daylight);
        for (j = 0; j < SDL_arraysize(fractions); ++j) {
            CheckLocalTime(SDL_SECONDS_TO_NS((SDL_Time)JANUARY_2026) + fractions[j], standard);
            CheckLocalTime(SDL_SECONDS_TO_NS((SDL_Time)JULY_2026) + fractions[j], daylight);

            /* Winter before 1970 */
            CheckLocalTime(-(SDL_Time)fractions[j], standard);
        }
    }
}

/* The local time is outside of the range of SDL_Time here, but not outside of the one of SDL_DateTime. */
static void utc_offset_at_limits(void)
{
    SDL_DateTime dt;

    SetTimeZone(50400, 50400);
    CHECK(SDL_TimeToDateTime(SDL_MAX_TIME, &dt, true));
    CHECK_INT(dt.utc_offset, 50400);

    SetTimeZone(-36000, -36000);
    CHECK(SDL_TimeToDateTime(SDL_MIN_TIME, &dt, true));
    CHECK_INT(dt.utc_offset, -36000);
}

static const RegressionCase cases[] = {
    { "utc_offset", utc_offset },
    { "utc_offset_at_limits", utc_offset_at_limits },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
