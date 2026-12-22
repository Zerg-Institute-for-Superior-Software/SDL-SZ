/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The start of an N-Gage app: E32Main() calls the main callbacks of the app below */

#include <SDL3/SDL.h>

#include <mdaaudiooutputstream.h>

#include "../regression.h"

TInt E32Main();

static int state;
static SDL_AppResult init_result;
static int events;
static int iterations;
static int quits;
static SDL_AppResult quit_result;

void FakePlayAudio(const TUint8 *data, TInt length)
{
}

extern "C" SDL_AppResult SDL_AppInit(void **appstate, int argc, char *argv[])
{
    CHECK(appstate != NULL);
    if (appstate) {
        CHECK(*appstate == NULL);
        *appstate = &state;
    }

    CHECK_INT(argc, 1);
    CHECK(argv != NULL);
    if (argv) {
        CHECK(argv[0] != NULL);
        CHECK(argv[1] == NULL);
    }
    return init_result;
}

extern "C" SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event)
{
    CHECK(appstate == &state);
    if (event->type == SDL_EVENT_USER) {
        ++events;
    }
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppIterate(void *appstate)
{
    CHECK(appstate == &state);
    if (++iterations == 1) {
        SDL_Event event;

        SDL_zero(event);
        event.type = SDL_EVENT_USER;
        CHECK(SDL_Init(SDL_INIT_EVENTS));
        CHECK(SDL_PushEvent(&event));
    }
    return (iterations < 3) ? SDL_APP_CONTINUE : SDL_APP_SUCCESS;
}

extern "C" void SDL_AppQuit(void *appstate, SDL_AppResult result)
{
    CHECK(appstate == &state);
    ++quits;
    quit_result = result;
}

static void app_state(void)
{
    init_result = SDL_APP_CONTINUE;
    CHECK_INT(E32Main(), KErrNone);
    CHECK_INT(events, 1);
    CHECK_INT(iterations, 3);
    CHECK_INT(quits, 1);
    CHECK_INT(quit_result, SDL_APP_SUCCESS);
}

static void failed_init(void)
{
    init_result = SDL_APP_FAILURE;
    CHECK_INT(E32Main(), KErrNone);
    CHECK_INT(iterations, 0);
    CHECK_INT(quits, 1);
    CHECK_INT(quit_result, SDL_APP_FAILURE);
}

static const RegressionCase cases[] = {
    { "app_state", app_state },
    { "failed_init", failed_init },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
