/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The time functions of the 3DS. SDL_systime.c takes the place of the one for the host. */

#include "SDL_internal.h"

#include "../regression.h"

/* All fields must be in their range, for times before 1970 as well */
static void to_date_time(void)
{
    static const struct
    {
        SDL_Time ticks;
        SDL_DateTime dt;
    } tests[] = {
        { SDL_MIN_TIME, { 1677, 9, 21, 0, 12, 43, 145224192, 2, 0 } },
        { SDL_SINT64_C(-446769480999999997), { 1955, 11, 5, 1, 21, 59, 3, 6, 0 } },
        { SDL_SINT64_C(-86401000000000), { 1969, 12, 30, 23, 59, 59, 0, 2, 0 } },
        { SDL_SINT64_C(-86400000000000), { 1969, 12, 31, 0, 0, 0, 0, 3, 0 } },
        { SDL_SINT64_C(-86399000000000), { 1969, 12, 31, 0, 0, 1, 0, 3, 0 } },
        { SDL_SINT64_C(-1000000000), { 1969, 12, 31, 23, 59, 59, 0, 3, 0 } },
        { SDL_SINT64_C(-1), { 1969, 12, 31, 23, 59, 59, 999999999, 3, 0 } },
        { SDL_SINT64_C(0), { 1970, 1, 1, 0, 0, 0, 0, 4, 0 } },
        { SDL_SINT64_C(951782400000000000), { 2000, 2, 29, 0, 0, 0, 0, 2, 0 } },
        { SDL_SINT64_C(1700000000000000005), { 2023, 11, 14, 22, 13, 20, 5, 2, 0 } },
        { SDL_MAX_TIME, { 2262, 4, 11, 23, 47, 16, 854775807, 5, 0 } },
    };
    SDL_DateTime dt;
    SDL_Time ticks, result;
    int wrong = 0;
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        printf("%" SDL_PRIs64 " ns\n", tests[i].ticks);
        SDL_memset(&dt, 0xFF, sizeof(dt));
        CHECK(SDL_TimeToDateTime(tests[i].ticks, &dt, false));
        CHECK_INT(dt.year, tests[i].dt.year);
        CHECK_INT(dt.month, tests[i].dt.month);
        CHECK_INT(dt.day, tests[i].dt.day);
        CHECK_INT(dt.hour, tests[i].dt.hour);
        CHECK_INT(dt.minute, tests[i].dt.minute);
        CHECK_INT(dt.second, tests[i].dt.second);
        CHECK_INT(dt.nanosecond, tests[i].dt.nanosecond);
        CHECK_INT(dt.day_of_week, tests[i].dt.day_of_week);
        CHECK_INT(dt.utc_offset, 0);
    }

    printf("there and back again\n");
    for (ticks = SDL_MIN_TIME / 10 * 9; ticks < SDL_MAX_TIME / 10 * 9; ticks += SDL_SINT64_C(12345678901234567)) {
        result = 0;
        if (!SDL_TimeToDateTime(ticks, &dt, false) || !SDL_DateTimeToTime(&dt, &result) || result != ticks) {
            if (wrong++ == 0) {
                printf("%" SDL_PRIs64 " ns became %" SDL_PRIs64 " ns\n", ticks, result);
            }
        }
    }
    CHECK_INT(wrong, 0);
}

static const RegressionCase cases[] = {
    { "to_date_time", to_date_time },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
