/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The local time on Solaris, where struct tm doesn't have the offset to UTC */

#include "SDL_internal.h"

#include <errno.h>
#include <langinfo.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "../../../src/time/SDL_time_c.h"

/* The rest of the test needs the functions with the normal names */
#undef SDL_GetCurrentTime
#undef SDL_TimeToDateTime
#define SDL_GetCurrentTime                 SolarisGetCurrentTime
#define SDL_TimeToDateTime                 SolarisTimeToDateTime
#define SDL_GetSystemTimeLocalePreferences SolarisGetSystemTimeLocalePreferences

extern bool SolarisGetCurrentTime(SDL_Time *ticks);
extern bool SolarisTimeToDateTime(SDL_Time ticks, SDL_DateTime *dt, bool localTime);
extern void SolarisGetSystemTimeLocalePreferences(SDL_DateFormat *df, SDL_TimeFormat *tf);

#undef _POSIX_VERSION
#define _POSIX_VERSION 200809L
#undef __sun
#define __sun 1

#include "../../../src/time/unix/SDL_systime.c"

#undef __sun

#include "../regression.h"

#define WINTER 1767268800 /* 2026-01-01 12:00 UTC */
#define SUMMER 1782907200 /* 2026-07-01 12:00 UTC */

/* The offset is in seconds east of UTC, and includes daylight saving time */
static void utc_offset(void)
{
    static const struct
    {
        const char *timezone;
        Sint64 seconds;
        int hour;
        int minute;
        int utc_offset;
    } tests[] = {
        { "UTC0", WINTER, 12, 0, 0 },
        { "EST5EDT,M3.2.0,M11.1.0", WINTER, 7, 0, -5 * 3600 },
        { "EST5EDT,M3.2.0,M11.1.0", SUMMER, 8, 0, -4 * 3600 },
        { "CET-1CEST,M3.5.0,M10.5.0/3", WINTER, 13, 0, 1 * 3600 },
        { "CET-1CEST,M3.5.0,M10.5.0/3", SUMMER, 14, 0, 2 * 3600 },
        { "IST-5:30", SUMMER, 17, 30, 5 * 3600 + 30 * 60 },
        { "NZST-12NZDT,M9.5.0,M4.1.0/3", WINTER, 1, 0, 13 * 3600 },          /* It's already the next day */
        { "HST10", WINTER - 6 * 3600, 20, 0, -10 * 3600 },                   /* Still the last day of 2025 */
        { "CET-1CEST,M3.5.0,M10.5.0/3", -12 * 3600, 13, 0, 1 * 3600 },       /* 1969 */
        { "EST5EDT,M3.2.0,M11.1.0", 951825600 /* 2000-02-29 */, 7, 0, -5 * 3600 },
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        const SDL_Time ticks = SDL_SECONDS_TO_NS(tests[i].seconds) + 5;
        SDL_DateTime date;
        SDL_Time result = 0;

        printf("%s, %lld\n", tests[i].timezone, (long long)tests[i].seconds);
        REQUIRE(setenv("TZ", tests[i].timezone, 1) == 0);
        tzset();

        REQUIRE(SolarisTimeToDateTime(ticks, &date, true));
        CHECK_INT(date.hour, tests[i].hour);
        CHECK_INT(date.minute, tests[i].minute);
        CHECK_INT(date.utc_offset, tests[i].utc_offset);
        REQUIRE(SDL_DateTimeToTime(&date, &result));
        CHECK_INT(result - ticks, 0);

        REQUIRE(SolarisTimeToDateTime(ticks, &date, false));
        CHECK_INT(date.utc_offset, 0);
        REQUIRE(SDL_DateTimeToTime(&date, &result));
        CHECK_INT(result - ticks, 0);
    }
}

static const RegressionCase cases[] = {
    { "utc_offset", utc_offset },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
