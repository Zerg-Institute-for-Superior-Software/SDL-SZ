/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the code in SDL_hints.c that is only used on Android */

#include "SDL_internal.h"

/* The only function that SDL_hints.c needs from SDL_android.h */
#define SDL_android_h
static bool allow_recreate_activity;

static void Android_SetAllowRecreateActivity(bool enabled)
{
    allow_recreate_activity = enabled;
}

#ifndef SDL_PLATFORM_ANDROID
#define SDL_PLATFORM_ANDROID 1
#endif
#include "SDL_hints.c"

#include "regression.h"

#define HINT SDL_HINT_ANDROID_ALLOW_RECREATE_ACTIVITY

/* The activity has to use the same value that SDL_GetHint() returns */
static void rejected_recreate_activity(void)
{
    CHECK(SDL_SetHint(HINT, "1"));
    CHECK(allow_recreate_activity);
    CHECK(SDL_SetHint(HINT, "0"));
    CHECK(!allow_recreate_activity);

    CHECK(!SDL_SetHintWithPriority(HINT, "1", SDL_HINT_DEFAULT));
    CHECK(!SDL_GetHintBoolean(HINT, true));
    CHECK(!allow_recreate_activity);

    CHECK(SDL_SetHintWithPriority(HINT, "1", SDL_HINT_OVERRIDE));
    CHECK(allow_recreate_activity);
    CHECK(!SDL_SetHint(HINT, "0"));
    CHECK(SDL_GetHintBoolean(HINT, false));
    CHECK(allow_recreate_activity);

    CHECK(SDL_ResetHint(HINT));
    CHECK(!allow_recreate_activity);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "rejected_recreate_activity", rejected_recreate_activity },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
