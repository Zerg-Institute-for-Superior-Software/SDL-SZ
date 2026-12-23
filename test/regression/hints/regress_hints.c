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

#include "checkedmemory.h"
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

/* Overwrites recently freed blocks, so that using them shows up without a sanitizer. */
static void OverwriteFreedMemory(void)
{
    for (size_t size = 16; size <= 1024; size += 16) {
        void *mem = SDL_malloc(size);
        REQUIRE(mem != NULL);
        SDL_memset(mem, 0, size);
        SDL_free(mem);
    }
}

static void SDLCALL SetDependentHint(void *userdata, const char *name, const char *old_value, const char *new_value)
{
    int *calls = (int *)userdata;
    ++*calls;
    if (!new_value) {
        char other[64];
        SDL_snprintf(other, sizeof(other), "%s_DEPENDENT", name);
        CHECK(SDL_SetHint(other, "default"));
        OverwriteFreedMemory();
    }
}

static void reset_all_callback_sets_hint(void)
{
    int calls[NUM_HINTS];

    SDL_zeroa(calls);
    for (int i = 0; i < NUM_HINTS; ++i) {
        REQUIRE(SDL_SetHint(HintName(i), "1"));
        REQUIRE(SDL_AddHintCallback(HintName(i), SetDependentHint, &calls[i]));
    }
    SDL_zeroa(calls);

    SDL_ResetHints();
    for (int i = 0; i < NUM_HINTS; ++i) {
        char other[64];
        SDL_snprintf(other, sizeof(other), "%s_DEPENDENT", HintName(i));
        CHECK_INT(calls[i], 1);
        CHECK(SDL_GetHint(HintName(i)) == NULL);
        CHECK(SameValue(SDL_GetHint(other), "default"));
    }
    SDL_Quit();
}

static void SDLCALL QuitSDL(void *userdata, const char *name, const char *old_value, const char *new_value)
{
    int *calls = (int *)userdata;
    ++*calls;
    if (!SameValue(old_value, new_value)) {
        SDL_Quit();
        OverwriteFreedMemory();
    }
}

static void quit_in_callback(void)
{
    int calls[3];

    REQUIRE(SDL_SetHint(HintName(0), "1"));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(SDL_AddHintCallback(HintName(0), QuitSDL, &calls[i]));
    }
    SDL_zeroa(calls);

    /* The newest callback is called first, and SDL_Quit() removes the others */
    CHECK(SDL_SetHint(HintName(0), "2"));
    CHECK_INT(calls[2], 1);
    CHECK_INT(calls[1], 0);
    CHECK_INT(calls[0], 0);
    CHECK(SDL_GetHint(HintName(0)) == NULL);

    /* The hints can be used again */
    CHECK(SDL_SetHint(HintName(0), "3"));
    CHECK(SameValue(SDL_GetHint(HintName(0)), "3"));
    SDL_Quit();
}

static void reset_all_quit_in_callback(void)
{
    int calls[NUM_HINTS];
    int total = 0;

    for (int i = 0; i < NUM_HINTS; ++i) {
        REQUIRE(SDL_SetHint(HintName(i), "1"));
        REQUIRE(SDL_AddHintCallback(HintName(i), QuitSDL, &calls[i]));
    }
    SDL_zeroa(calls);

    SDL_ResetHints();
    for (int i = 0; i < NUM_HINTS; ++i) {
        total += calls[i];
        CHECK(SDL_GetHint(HintName(i)) == NULL);
    }
    CHECK_INT(total, 1);
    SDL_Quit();
}

/* Sets the hint to the next lower number, and at 0 it calls SDL_Quit() */
static void SDLCALL CountDownToQuit(void *userdata, const char *name, const char *old_value, const char *new_value)
{
    int *calls = (int *)userdata;
    ++*calls;
    if (!SameValue(old_value, new_value)) {
        const int count = SDL_atoi(new_value);
        if (count > 0) {
            char value[16];
            SDL_snprintf(value, sizeof(value), "%d", count - 1);
            CHECK(SDL_SetHint(name, value));
        } else {
            SDL_Quit();
        }
    }
}

static void quit_in_nested_callback(void)
{
    REQUIRE(InstallCheckedMemory());
    for (int depth = 0; depth < 4; ++depth) {
        int calls[3];
        char value[16];

        REQUIRE(SDL_SetHint(HintName(0), "start"));
        for (int i = 0; i < 3; ++i) {
            REQUIRE(SDL_AddHintCallback(HintName(0), CountDownToQuit, &calls[i]));
        }
        SDL_zeroa(calls);

        /* SDL_Quit() ends all of the loops that are running, so only the newest callback is ever called */
        SDL_snprintf(value, sizeof(value), "%d", depth);
        CHECK(SDL_SetHint(HintName(0), value));
        CHECK_INT(calls[2], depth + 1);
        CHECK_INT(calls[1], 0);
        CHECK_INT(calls[0], 0);
        CHECK(SDL_GetHint(HintName(0)) == NULL);
        SDL_Quit();

        /* The hint was freed, and only once */
        CHECK_INT(GetNumCheckedBlocks(), 0);
        CHECK_INT(checked_memory.num_double_frees, 0);
    }
}

static const RegressionCase cases[] = {
    { "reset_all_updates_value_first", reset_all_updates_value_first },
    { "reset_all_callback_removes_next", reset_all_callback_removes_next },
    { "reset_all_callback_sets_hint", reset_all_callback_sets_hint },
    { "quit_in_callback", quit_in_callback },
    { "reset_all_quit_in_callback", reset_all_quit_in_callback },
    { "quit_in_nested_callback", quit_in_nested_callback },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
