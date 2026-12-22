/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for SDL_ResetHints(). They are not in testautomation, because they would reset
   the hints that it was started with. */

#include <SDL3/SDL.h>

#include "regression.h"

#define NUM_HINTS 6

typedef struct
{
    int calls;
    bool value_is_current;
} Watcher;

static const char *HintName(int i)
{
    static const char * const names[NUM_HINTS] = {
        "REGRESSION_HINT_0", "REGRESSION_HINT_1", "REGRESSION_HINT_2",
        "REGRESSION_HINT_3", "REGRESSION_HINT_4", "REGRESSION_HINT_5"
    };
    return names[i];
}

static bool SameValue(const char *a, const char *b)
{
    return (!a && !b) || (a && b && SDL_strcmp(a, b) == 0);
}

static void SDLCALL QueryHint(void *userdata, const char *name, const char *old_value, const char *new_value)
{
    Watcher *watcher = (Watcher *)userdata;
    ++watcher->calls;
    watcher->value_is_current = SameValue(SDL_GetHint(name), new_value);
}

static void reset_all_updates_value_first(void)
{
    Watcher watchers[NUM_HINTS];

    SDL_zeroa(watchers);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), HintName(0), "environment", true);
    for (int i = 0; i < NUM_HINTS; ++i) {
        REQUIRE(SDL_SetHintWithPriority(HintName(i), "1", SDL_HINT_OVERRIDE));
        REQUIRE(SDL_AddHintCallback(HintName(i), QueryHint, &watchers[i]));
    }
    SDL_zeroa(watchers);

    SDL_ResetHints();
    for (int i = 0; i < NUM_HINTS; ++i) {
        CHECK_INT(watchers[i].calls, 1);
        CHECK(watchers[i].value_is_current);
        CHECK(SameValue(SDL_GetHint(HintName(i)), (i == 0) ? "environment" : NULL));
    }
    SDL_Quit();
}

typedef struct Remover
{
    int calls;
    struct Remover *partner;
} Remover;

static void SDLCALL RemovePartner(void *userdata, const char *name, const char *old_value, const char *new_value)
{
    Remover *remover = (Remover *)userdata;
    ++remover->calls;
    if (!new_value && remover->partner) {
        SDL_RemoveHintCallback(name, RemovePartner, remover->partner);
        remover->partner = NULL;
    }
}

static void reset_all_callback_removes_next(void)
{
    Remover removers[3];

    SDL_zeroa(removers);
    REQUIRE(SDL_SetHint(HintName(0), "1"));
    /* The newest callback is called first */
    for (int i = 2; i >= 0; --i) {
        REQUIRE(SDL_AddHintCallback(HintName(0), RemovePartner, &removers[i]));
        removers[i].calls = 0;
    }
    removers[0].partner = &removers[1];

    SDL_ResetHints();
    CHECK_INT(removers[0].calls, 1);
    CHECK_INT(removers[1].calls, 0);
    CHECK_INT(removers[2].calls, 1);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "reset_all_updates_value_first", reset_all_updates_value_first },
    { "reset_all_callback_removes_next", reset_all_callback_removes_next },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
