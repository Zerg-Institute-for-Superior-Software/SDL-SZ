/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for property cleanup callbacks that run during SDL_Quit() */

#include <SDL3/SDL.h>

#include "regression.h"

static int num_cleanups;
static int num_messages;

static void SDLCALL CountMessages(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    if (SDL_strcmp(message, "releasing resource") == 0) {
        ++num_messages;
    }
}

static void SDLCALL LogFromCleanup(void *userdata, void *value)
{
    ++num_cleanups;
    SDL_Log("releasing %s", (const char *)value);
}

static void SDLCALL CreatePropertiesFromCleanup(void *userdata, void *value)
{
    ++num_cleanups;

    /* This may fail, but it has to return */
    SDL_PropertiesID props = SDL_CreateProperties();
    if (props) {
        CHECK(SDL_SetPointerProperty(props, "value", value));
        SDL_DestroyProperties(props);
    }
    SDL_SetPointerProperty(SDL_GetGlobalProperties(), "value", value);
}

/* Runs SDL_Quit() with one global property and one property in a group that was not destroyed */
static void QuitWithCleanup(SDL_CleanupPropertyCallback callback)
{
    static char resource[] = "resource";
    SDL_PropertiesID props;

    REQUIRE(SDL_Init(0));
    props = SDL_CreateProperties();
    REQUIRE(SDL_SetPointerPropertyWithCleanup(props, "resource", resource, callback, NULL));
    REQUIRE(SDL_SetPointerPropertyWithCleanup(SDL_GetGlobalProperties(), "resource", resource, callback, NULL));
    num_cleanups = 0;
    SDL_Quit();
    CHECK_INT(num_cleanups, 2);
}

/* Checks that properties, hints and logging work after another SDL_Init() */
static void CheckNextSession(void)
{
    SDL_PropertiesID props;

    REQUIRE(SDL_Init(0));
    props = SDL_CreateProperties();
    CHECK(props != 0);
    CHECK(SDL_SetNumberProperty(props, "number", 1));
    CHECK_INT(SDL_GetNumberProperty(props, "number", 0), 1);
    SDL_DestroyProperties(props);

    CHECK(SDL_SetHint(SDL_HINT_LOGGING, "critical"));
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_CRITICAL);
    CHECK(SDL_SetHint(SDL_HINT_LOGGING, "verbose"));
    CHECK_INT(SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION), SDL_LOG_PRIORITY_VERBOSE);
    SDL_Quit();
}

static void quit_cleanup_logs(void)
{
    SDL_SetLogOutputFunction(CountMessages, NULL);
    QuitWithCleanup(LogFromCleanup);
    CHECK_INT(num_messages, 2);
    CheckNextSession();
}

static void quit_cleanup_creates_properties(void)
{
    QuitWithCleanup(CreatePropertiesFromCleanup);
    CheckNextSession();
}

static const RegressionCase cases[] = {
    { "quit_cleanup_logs", quit_cleanup_logs },
    { "quit_cleanup_creates_properties", quit_cleanup_creates_properties },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
