/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the event queue that need the internal functions with which the drivers send events,
   or a video driver that does what the test wants. */

#include "SDL_internal.h"
#include "events/SDL_events_c.h"
#include "events/SDL_notificationevents_c.h"

#include "regression.h"

/* Tells whether a block of memory was freed. */
static SDL_free_func original_free;
static const void *watched_memory;
static bool watched_memory_freed;

static void SDLCALL WatchingFree(void *mem)
{
    if (mem && mem == watched_memory) {
        watched_memory_freed = true;
    }
    original_free(mem);
}

static void WatchFrees(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchingFree));
}

static void notification_action_id(void)
{
    SDL_Event event;

    WatchFrees();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    REQUIRE(SDL_SendNotificationAction(7, "snooze"));
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SDL_EVENT_NOTIFICATION_ACTION_INVOKED) == 1);
    watched_memory = event.notification.action_id;

    /* The app doesn't get to its event queue for a while */
    SDL_PumpEvents();
    SDL_PumpEvents();
    REQUIRE(!watched_memory_freed);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SDL_EVENT_NOTIFICATION_ACTION_INVOKED) == 1);
    CHECK_INT(event.notification.which, 7);
    CHECK(event.notification.action_id == watched_memory);
    CHECK(SDL_strcmp(event.notification.action_id, "snooze") == 0);
    CHECK(!watched_memory_freed);

    /* The event was handled when the app pumps the next ones */
    SDL_PumpEvents();
    CHECK(watched_memory_freed);

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "notification_action_id", notification_action_id },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
