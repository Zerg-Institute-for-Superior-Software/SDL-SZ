/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The time functions of the N-Gage. SDL_systime.cpp takes the place of the one for the host. */

#include <SDL3/SDL.h>

#include <e32std.h>

#include "../regression.h"

static TLanguage language;

TLanguage User::Language()
{
    return language;
}

/* Both parameters may be NULL */
static void locale_preferences(void)
{
    static const struct
    {
        TLanguage language;
        SDL_DateFormat df;
        SDL_TimeFormat tf;
    } tests[] = {
        { ELangFrench, SDL_DATE_FORMAT_DDMMYYYY, SDL_TIME_FORMAT_24HR },
        { ELangAmerican, SDL_DATE_FORMAT_MMDDYYYY, SDL_TIME_FORMAT_12HR },
        { ELangEnglish, SDL_DATE_FORMAT_DDMMYYYY, SDL_TIME_FORMAT_24HR },
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        SDL_DateFormat df = SDL_DATE_FORMAT_YYYYMMDD;
        SDL_TimeFormat tf = (tests[i].tf == SDL_TIME_FORMAT_24HR) ? SDL_TIME_FORMAT_12HR : SDL_TIME_FORMAT_24HR;

        language = tests[i].language;
        printf("language %d, date and time\n", (int)language);
        fflush(stdout);
        CHECK(SDL_GetDateTimeLocalePreferences(&df, &tf));
        CHECK_INT(df, tests[i].df);
        CHECK_INT(tf, tests[i].tf);

        printf("language %d, date only\n", (int)language);
        fflush(stdout);
        df = SDL_DATE_FORMAT_YYYYMMDD;
        CHECK(SDL_GetDateTimeLocalePreferences(&df, NULL));
        CHECK_INT(df, tests[i].df);

        printf("language %d, time only\n", (int)language);
        fflush(stdout);
        CHECK(SDL_GetDateTimeLocalePreferences(NULL, &tf));
        CHECK_INT(tf, tests[i].tf);
    }
}

static const RegressionCase cases[] = {
    { "locale_preferences", locale_preferences },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
