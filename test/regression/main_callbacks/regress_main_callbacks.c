/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the main callbacks that need a video driver with a modal loop. */

#include "SDL_internal.h"
#include "events/SDL_events_c.h"
#include "main/SDL_main_callbacks.h"

#include "regression.h"

#define MODAL_LOOP_TICKS 3

static SDL_Window *window;
static bool modal_loop_wanted;
static bool in_modal_loop;
static bool pump_in_iterate;
static bool pump_in_event;
static int iterations;
static int iterations_in_modal_loop;
static int events_in_modal_loop;
static int depth;
static int max_depth;
static int iterations_until_quit;

/* On Windows and macOS, the system runs its own event loop while the user moves or resizes a window,
   and while a dialog is open. The drivers call SDL from a timer in that loop. */
static void PumpEventsHook(SDL_VideoDevice *_this)
{
    if (modal_loop_wanted) {
        SDL_Event event;

        modal_loop_wanted = false;
        SDL_zero(event);
        event.type = SDL_EVENT_USER;
        CHECK(SDL_PushEvent(&event));

        in_modal_loop = true;
        for (int i = 0; i < MODAL_LOOP_TICKS; ++i) {
            SDL_OnWindowLiveResizeUpdate(window);
        }
        in_modal_loop = false;
    }
}

static void EnterCallback(void)
{
    ++depth;
    max_depth = SDL_max(max_depth, depth);
}

static SDL_AppResult SDLCALL AppInit(void **appstate, int argc, char *argv[])
{
    return SDL_APP_CONTINUE;
}

static SDL_AppResult SDLCALL AppEvent(void *appstate, SDL_Event *event)
{
    EnterCallback();
    if (event->type == SDL_EVENT_USER) {
        if (in_modal_loop) {
            ++events_in_modal_loop;
        }
        if (pump_in_event) {
            pump_in_event = false;
            modal_loop_wanted = true;
            SDL_PumpEvents();
        }
    }
    --depth;
    return SDL_APP_CONTINUE;
}

static SDL_AppResult SDLCALL AppIterate(void *appstate)
{
    SDL_AppResult result = SDL_APP_CONTINUE;

    EnterCallback();
    ++iterations;
    if (in_modal_loop) {
        ++iterations_in_modal_loop;
    }
    if (pump_in_iterate) {
        pump_in_iterate = false;
        modal_loop_wanted = true;
        SDL_PumpEvents();
    }
    if (iterations_until_quit > 0 && --iterations_until_quit == 0) {
        result = SDL_APP_SUCCESS;
    }
    --depth;
    return result;
}

static void SDLCALL AppQuit(void *appstate, SDL_AppResult result)
{
    CHECK_INT(result, SDL_APP_SUCCESS);
}

static void ResetCounters(void)
{
    iterations = 0;
    iterations_in_modal_loop = 0;
    events_in_modal_loop = 0;
    max_depth = 0;
}

static void iterate_in_modal_loop(void)
{
    static char name[] = "main_callbacks";
    char *argv[] = { name, NULL };

    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("no dummy video driver");
    }
    window = SDL_CreateWindow("main_callbacks", 64, 64, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    REQUIRE(SDL_InitMainCallbacks(1, argv, AppInit, AppIterate, AppEvent, AppQuit) == SDL_APP_CONTINUE);
    SDL_GetVideoDevice()->PumpEvents = PumpEventsHook;

    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK_INT(iterations, 1);
    CHECK_INT(max_depth, 1);

    /* The app goes on while the user resizes a window */
    ResetCounters();
    modal_loop_wanted = true;
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK_INT(iterations_in_modal_loop, MODAL_LOOP_TICKS);
    CHECK_INT(iterations, MODAL_LOOP_TICKS + 1);
    CHECK_INT(events_in_modal_loop, 1);
    CHECK_INT(max_depth, 1);

    /* The callbacks aren't called recursively if one of them runs into such a loop */
    ResetCounters();
    pump_in_iterate = true;
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK(!pump_in_iterate && !modal_loop_wanted);
    CHECK_INT(iterations, 1);
    CHECK_INT(max_depth, 1);

    /* The user event of the last loop is still in the queue */
    ResetCounters();
    pump_in_event = true;
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK(!pump_in_event && !modal_loop_wanted);
    CHECK_INT(iterations, 1);
    CHECK_INT(max_depth, 1);

    /* The app can quit in the loop, and isn't called again after that */
    ResetCounters();
    modal_loop_wanted = true;
    iterations_until_quit = 2;
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_SUCCESS);
    CHECK_INT(iterations, 2);
    CHECK_INT(iterations_in_modal_loop, 2);

    SDL_QuitMainCallbacks(SDL_APP_SUCCESS);
}

static int ext_sentinel;
static int ext_init_calls;
static int ext_iter_calls;
static int ext_event_calls;
static int ext_quit_calls;
static void *ext_quit_state;
static SDL_AppResult ext_quit_result;
static SDL_AppResult ext_init_return;
static int ext_quit_after_iters;

static SDL_AppResult SDLCALL ExtAppInit(void **appstate, int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    ++ext_init_calls;
    *appstate = &ext_sentinel;
    return ext_init_return;
}

static SDL_AppResult SDLCALL ExtAppEvent(void *appstate, SDL_Event *event)
{
    CHECK(appstate == &ext_sentinel);
    if (event->type == SDL_EVENT_USER) {
        ++ext_event_calls;
    }
    return SDL_APP_CONTINUE;
}

static SDL_AppResult SDLCALL ExtAppIterate(void *appstate)
{
    CHECK(appstate == &ext_sentinel);
    ++ext_iter_calls;
    if (ext_quit_after_iters > 0 && ext_iter_calls >= ext_quit_after_iters) {
        return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
}

static void SDLCALL ExtAppQuit(void *appstate, SDL_AppResult result)
{
    ++ext_quit_calls;
    ext_quit_state = appstate;
    ext_quit_result = result;
}

static void ResetExtCounters(void)
{
    ext_init_calls = 0;
    ext_iter_calls = 0;
    ext_event_calls = 0;
    ext_quit_calls = 0;
    ext_quit_state = NULL;
    ext_quit_result = SDL_APP_CONTINUE;
    ext_init_return = SDL_APP_CONTINUE;
    ext_quit_after_iters = 0;
}

static void external_runloop(void)
{
    static char name[] = "external_runloop";
    char *argv[] = { name, NULL };
    SDL_Event ev;

    /* 1. Opt-in external runloop: SDL_EnterAppMainCallbacks returns immediately after AppInit */
    ResetExtCounters();
    ext_quit_after_iters = 3;
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, "1", SDL_HINT_OVERRIDE));

    CHECK_INT(SDL_EnterAppMainCallbacks(1, argv, ExtAppInit, ExtAppIterate, ExtAppEvent, ExtAppQuit), 0);
    CHECK_INT(ext_init_calls, 1);
    CHECK_INT(ext_iter_calls, 0);
    CHECK_INT(ext_quit_calls, 0);
    CHECK(SDL_HasMainCallbacks());

    /* External runloop drives events and iterations manually */
    SDL_zero(ev);
    ev.type = SDL_EVENT_USER;
    CHECK(SDL_PushEvent(&ev));
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK_INT(ext_event_calls, 1);
    CHECK_INT(ext_iter_calls, 1);

    CHECK_INT(SDL_IterateMainCallbacks(false), SDL_APP_CONTINUE);
    CHECK_INT(ext_iter_calls, 2);

    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_SUCCESS);
    CHECK_INT(ext_iter_calls, 3);
    CHECK_INT(ext_quit_calls, 0);

    /* Host shuts down callbacks via SDL_QuitMainCallbacks; subsequent calls are safe no-ops */
    SDL_QuitMainCallbacks(SDL_APP_SUCCESS);
    CHECK_INT(ext_quit_calls, 1);
    CHECK(ext_quit_state == &ext_sentinel);
    CHECK_INT(ext_quit_result, SDL_APP_SUCCESS);
    CHECK(!SDL_HasMainCallbacks());
    CHECK_INT(SDL_IterateMainCallbacks(false), SDL_APP_SUCCESS);
    CHECK_INT(ext_iter_calls, 3);
    SDL_QuitMainCallbacks(SDL_APP_SUCCESS);
    CHECK_INT(ext_quit_calls, 1);

    /* 2. If AppInit fails even with external runloop enabled, SDL_EnterAppMainCallbacks still runs AppQuit and returns 1 */
    ResetExtCounters();
    ext_init_return = SDL_APP_FAILURE;
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, "1", SDL_HINT_OVERRIDE));
    CHECK_INT(SDL_EnterAppMainCallbacks(1, argv, ExtAppInit, ExtAppIterate, ExtAppEvent, ExtAppQuit), 1);
    CHECK_INT(ext_init_calls, 1);
    CHECK_INT(ext_iter_calls, 0);
    CHECK_INT(ext_quit_calls, 1);
    CHECK_INT(ext_quit_result, SDL_APP_FAILURE);
    CHECK(!SDL_HasMainCallbacks());

    /* 3. Default hint ("0") still executes SDL's internal runloop to completion */
    ResetExtCounters();
    ext_quit_after_iters = 2;
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, "0", SDL_HINT_OVERRIDE));
    CHECK_INT(SDL_EnterAppMainCallbacks(1, argv, ExtAppInit, ExtAppIterate, ExtAppEvent, ExtAppQuit), 0);
    CHECK_INT(ext_init_calls, 1);
    CHECK_INT(ext_iter_calls, 2);
    CHECK_INT(ext_quit_calls, 1);
    CHECK_INT(ext_quit_result, SDL_APP_SUCCESS);
    CHECK(!SDL_HasMainCallbacks());
}

static const RegressionCase cases[] = {
    { "iterate_in_modal_loop", iterate_in_modal_loop },
    { "external_runloop", external_runloop },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
