/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for assertion handlers. testautomation needs its own handler, so these are separate. */

#include "SDL_internal.h"

#include "regression.h"

static int first_userdata, second_userdata;
static int first_calls, second_calls;
static int wrong_userdata;

static SDL_AssertState SDLCALL FirstHandler(const SDL_AssertData *data, void *userdata)
{
    ++first_calls;
    if (userdata != &first_userdata) {
        ++wrong_userdata;
    }
    return SDL_ASSERTION_IGNORE;
}

static SDL_AssertState SDLCALL SecondHandler(const SDL_AssertData *data, void *userdata)
{
    ++second_calls;
    if (userdata != &second_userdata) {
        ++wrong_userdata;
    }
    return SDL_ASSERTION_IGNORE;
}

static int SDLCALL ChangeHandlerThread(void *userdata)
{
    SDL_AtomicInt *done = (SDL_AtomicInt *)userdata;

    while (!SDL_GetAtomicInt(done)) {
        SDL_SetAssertionHandler(FirstHandler, &first_userdata);
        SDL_SetAssertionHandler(SecondHandler, &second_userdata);
    }
    return 0;
}

/* There is no way to stop a thread between the two values, but without a lock this fails after a few microseconds */
static void handler_gets_its_userdata(void)
{
    SDL_AtomicInt done;
    SDL_Thread *thread;
    Uint64 end;
    int wrong_pairs = 0;

    SDL_SetAssertionHandler(FirstHandler, &first_userdata);
    SDL_SetAtomicInt(&done, 0);
    thread = SDL_CreateThread(ChangeHandlerThread, "handler", &done);
    REQUIRE(thread != NULL);

    end = SDL_GetTicks() + 500;
    do {
        void *userdata = NULL;
        SDL_AssertionHandler handler = SDL_GetAssertionHandler(&userdata);
        if (userdata != ((handler == FirstHandler) ? &first_userdata : &second_userdata)) {
            ++wrong_pairs;
        }
        SDL_assert_always(!"this is triggered by the test");
    } while ((!wrong_userdata || !wrong_pairs) && SDL_GetTicks() < end);

    SDL_SetAtomicInt(&done, 1);
    SDL_WaitThread(thread, NULL);
    SDL_SetAssertionHandler(NULL, NULL);
    SDL_ResetAssertionReport();

    CHECK(first_calls > 0);
    CHECK(second_calls > 0);
    CHECK_INT(wrong_userdata, 0);
    CHECK_INT(wrong_pairs, 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "handler_gets_its_userdata", handler_gets_its_userdata },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
