/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the quit events that are sent because of a signal. */

#include "SDL_internal.h"
#include "events/SDL_quit.c"

#include "regression.h"

#ifdef HAVE_SIGNAL_SUPPORT

static SDL_AssertState SDLCALL CountAssertion(const SDL_AssertData *data, void *userdata)
{
    printf("assertion failed: %s\n", data->condition);
    ++*(int *)userdata;
    return SDL_ASSERTION_IGNORE;
}

/* Gets a second signal while the event for the first one is on its way. */
static bool SDLCALL RaiseSignalInQuitEvent(void *userdata, SDL_Event *event)
{
    int *signals_left = (int *)userdata;

    if (event->type == SDL_EVENT_QUIT && *signals_left > 0) {
        --*signals_left;
        raise(SIGTERM);
    }
    return true;
}

static int PumpQuitEvents(void)
{
    SDL_Event event;
    int count = 0;

    SDL_PumpEvents();
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT) == 1) {
        ++count;
    }
    return count;
}

static void signal_while_quit_event_is_sent(void)
{
    int num_assertions = 0;
    int signals_left = 1;

    signal(SIGTERM, SIG_DFL); /* SDL leaves it alone if the parent process ignored it */
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetAssertionHandler(CountAssertion, &num_assertions);
    REQUIRE(SDL_AddEventWatch(RaiseSignalInQuitEvent, &signals_left));
    CHECK_INT(PumpQuitEvents(), 0);

    raise(SIGTERM);
    CHECK_INT(PumpQuitEvents(), 1);
    CHECK_INT(signals_left, 0);
    CHECK_INT(PumpQuitEvents(), 1);
    CHECK_INT(PumpQuitEvents(), 0);
    CHECK_INT(num_assertions, 0);

    SDL_Quit();
}

#else

static void signal_while_quit_event_is_sent(void)
{
    SKIP("no support for signals");
}

#endif /* HAVE_SIGNAL_SUPPORT */

static const RegressionCase cases[] = {
    { "signal_while_quit_event_is_sent", signal_while_quit_event_is_sent },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
