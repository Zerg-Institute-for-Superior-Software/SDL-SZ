/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The time functions of the Vita and the PSP. SDL_systime.c takes the place of the one for the host. */

#include "SDL_internal.h"

#ifdef SDL_TIME_PSP
#include "fakepsp.h"
#else
#include "fakevita.h"
#endif

#include "../regression.h"

#define TICKS_PER_SECOND  1000000
#define SECONDS_PER_DAY   86400
#define LOCAL_TIME_OFFSET 19800 /* India, in seconds */

/* February 29, 2000, 12:34:56.789012. January 1, 1970 is 719162 days after January 1 of the year 1. */
#define CLOCK_SDL_TIME SDL_SINT64_C(951827696789012000)
#define CLOCK_TICK     ((SDL_UINT64_C(719162) * SECONDS_PER_DAY + SDL_UINT64_C(951827696)) * TICKS_PER_SECOND + 789012)

typedef struct
{
    int year, month, day;
    int hour, minute, second;
    int microsecond;
} Date;

/* Counts the days from January 1 of the year 1 */
static Date tick_to_date(Uint64 tick)
{
    static const int month_lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const Uint64 seconds = tick / TICKS_PER_SECOND;
    int days = (int)(seconds / SECONDS_PER_DAY);
    int length;
    Date date;

    date.microsecond = (int)(tick % TICKS_PER_SECOND);
    date.second = (int)(seconds % 60);
    date.minute = (int)(seconds / 60 % 60);
    date.hour = (int)(seconds / 3600 % 24);

    date.year = 1 + days / 146097 * 400;
    days %= 146097;
    for (;;) {
        length = (date.year % 4 == 0 && (date.year % 100 != 0 || date.year % 400 == 0)) ? 366 : 365;
        if (days < length) {
            break;
        }
        days -= length;
        ++date.year;
    }
    for (date.month = 1;; ++date.month) {
        const int month_length = month_lengths[date.month - 1] + ((date.month == 2 && length == 366) ? 1 : 0);
        if (days < month_length) {
            break;
        }
        days -= month_length;
    }
    date.day = 1 + days;
    return date;
}

#define COPY_DATE(time, date)                                \
    do {                                                     \
        (time)->year = (unsigned short)(date).year;          \
        (time)->month = (unsigned short)(date).month;        \
        (time)->day = (unsigned short)(date).day;            \
        (time)->hour = (unsigned short)(date).hour;          \
        (time)->minute = (unsigned short)(date).minute;      \
        (time)->second = (unsigned short)(date).second;      \
        (time)->microsecond = (unsigned int)(date).microsecond; \
    } while (0)

#ifdef SDL_TIME_PSP

u32 sceRtcGetTickResolution(void)
{
    return TICKS_PER_SECOND;
}

int sceRtcGetCurrentTick(u64 *tick)
{
    *tick = CLOCK_TICK;
    return 0;
}

int sceRtcSetTick(ScePspDateTime *time, const u64 *tick)
{
    const Date date = tick_to_date(*tick);
    COPY_DATE(time, date);
    return 0;
}

int sceRtcConvertUtcToLocalTime(const u64 *utc, u64 *local_time)
{
    *local_time = *utc + (u64)LOCAL_TIME_OFFSET * TICKS_PER_SECOND;
    return 0;
}

int sceUtilityGetSystemParamInt(int id, int *value)
{
    return -1;
}

#else

unsigned int sceRtcGetTickResolution(void)
{
    return TICKS_PER_SECOND;
}

int sceRtcGetCurrentTick(SceRtcTick *tick)
{
    tick->tick = CLOCK_TICK;
    return 0;
}

int sceRtcSetTick(SceDateTime *time, const SceRtcTick *tick)
{
    const Date date = tick_to_date(tick->tick);
    COPY_DATE(time, date);
    return 0;
}

int sceRtcConvertUtcToLocalTime(const SceRtcTick *utc, SceRtcTick *local_time)
{
    local_time->tick = utc->tick + (uint64_t)LOCAL_TIME_OFFSET * TICKS_PER_SECOND;
    return 0;
}

static bool app_util_ready;
static int date_setting;
static int time_setting;

int sceAppUtilInit(SceAppUtilInitParam *init_param, SceAppUtilBootParam *boot_param)
{
    app_util_ready = true;
    return 0;
}

int sceAppUtilShutdown(void)
{
    app_util_ready = false;
    return 0;
}

int sceAppUtilSystemParamGetInt(SceSystemParamId id, int *value)
{
    if (app_util_ready && id == SCE_SYSTEM_PARAM_ID_DATE_FORMAT) {
        *value = date_setting;
        return 0;
    }
    if (app_util_ready && id == SCE_SYSTEM_PARAM_ID_TIME_FORMAT) {
        *value = time_setting;
        return 0;
    }
    return -1;
}

#endif

static void check_date_time(const SDL_DateTime *dt, const SDL_DateTime *expected)
{
    CHECK_INT(dt->year, expected->year);
    CHECK_INT(dt->month, expected->month);
    CHECK_INT(dt->day, expected->day);
    CHECK_INT(dt->hour, expected->hour);
    CHECK_INT(dt->minute, expected->minute);
    CHECK_INT(dt->second, expected->second);
    CHECK_INT(dt->nanosecond, expected->nanosecond);
    CHECK_INT(dt->day_of_week, expected->day_of_week);
    CHECK_INT(dt->utc_offset, expected->utc_offset);
}

static void to_date_time(void)
{
    static const struct
    {
        SDL_Time ticks;
        SDL_DateTime dt;
    } tests[] = {
        { SDL_MIN_TIME, { 1677, 9, 21, 0, 12, 43, 145224192, 2, 0 } },
        { SDL_SINT64_C(-446769480999999997), { 1955, 11, 5, 1, 21, 59, 3, 6, 0 } },
        { SDL_SINT64_C(-86400000000000), { 1969, 12, 31, 0, 0, 0, 0, 3, 0 } },
        { SDL_SINT64_C(-1), { 1969, 12, 31, 23, 59, 59, 999999999, 3, 0 } },
        { SDL_SINT64_C(0), { 1970, 1, 1, 0, 0, 0, 0, 4, 0 } },
        { SDL_SINT64_C(1767225600000000000), { 2026, 1, 1, 0, 0, 0, 0, 4, 0 } },
        { SDL_MAX_TIME, { 2262, 4, 11, 23, 47, 16, 854775807, 5, 0 } },
    };
    static const SDL_DateTime now = { 2000, 2, 29, 12, 34, 56, 789012000, 2, 0 };
    static const SDL_DateTime local_now = { 2000, 2, 29, 18, 4, 56, 789012000, 2, LOCAL_TIME_OFFSET };
    SDL_DateTime dt;
    SDL_Time ticks = 0;
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        printf("%" SDL_PRIs64 " ns\n", tests[i].ticks);
        SDL_memset(&dt, 0xFF, sizeof(dt));
        CHECK(SDL_TimeToDateTime(tests[i].ticks, &dt, false));
        check_date_time(&dt, &tests[i].dt);
    }

    printf("current time\n");
    CHECK(SDL_GetCurrentTime(&ticks));
    CHECK_INT(ticks, CLOCK_SDL_TIME);
    CHECK(SDL_TimeToDateTime(ticks, &dt, false));
    check_date_time(&dt, &now);
    CHECK(SDL_TimeToDateTime(ticks, &dt, true));
    check_date_time(&dt, &local_now);
}

#ifdef SDL_TIME_VITA
static void locale_preferences(void)
{
    static const struct
    {
        int setting;
        SDL_DateFormat expected;
    } date_formats[] = {
        { SCE_SYSTEM_PARAM_DATE_FORMAT_YYYYMMDD, SDL_DATE_FORMAT_YYYYMMDD },
        { SCE_SYSTEM_PARAM_DATE_FORMAT_DDMMYYYY, SDL_DATE_FORMAT_DDMMYYYY },
        { SCE_SYSTEM_PARAM_DATE_FORMAT_MMDDYYYY, SDL_DATE_FORMAT_MMDDYYYY },
    };
    static const struct
    {
        int setting;
        SDL_TimeFormat expected;
    } time_formats[] = {
        { SCE_SYSTEM_PARAM_TIME_FORMAT_12HR, SDL_TIME_FORMAT_12HR },
        { SCE_SYSTEM_PARAM_TIME_FORMAT_24HR, SDL_TIME_FORMAT_24HR },
    };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(date_formats); ++i) {
        for (j = 0; j < (int)SDL_arraysize(time_formats); ++j) {
            SDL_DateFormat date_format = (SDL_DateFormat)-1;
            SDL_TimeFormat time_format = (SDL_TimeFormat)-1;

            printf("date format %d, time format %d\n", date_formats[i].setting, time_formats[j].setting);
            date_setting = date_formats[i].setting;
            time_setting = time_formats[j].setting;
            CHECK(SDL_GetDateTimeLocalePreferences(&date_format, &time_format));
            CHECK_INT(date_format, date_formats[i].expected);
            CHECK_INT(time_format, time_formats[j].expected);

            time_format = (SDL_TimeFormat)-1;
            CHECK(SDL_GetDateTimeLocalePreferences(NULL, &time_format));
            CHECK_INT(time_format, time_formats[j].expected);
        }
    }
}
#endif

static const RegressionCase cases[] = {
    { "to_date_time", to_date_time },
#ifdef SDL_TIME_VITA
    { "locale_preferences", locale_preferences },
#endif
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
