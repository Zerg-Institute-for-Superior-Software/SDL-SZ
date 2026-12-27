/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The attributes of new threads, on a system where they are in allocated memory, like FreeBSD and OpenBSD. */

#include "SDL_internal.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

typedef struct
{
    pthread_attr_t *owner;
    pthread_attr_t attributes;
} Attributes;

static Attributes *allocated[8]; /* Only the thread that creates the others uses this */
static bool fail_init;
static bool fail_create;

static Attributes **find_attributes(pthread_attr_t *owner)
{
    int i;

    for (i = 0; i < SDL_arraysize(allocated); ++i) {
        if (owner ? (allocated[i] && allocated[i]->owner == owner) : !allocated[i]) {
            return &allocated[i];
        }
    }
    return NULL;
}

static int count_attributes(void)
{
    int i, count = 0;

    for (i = 0; i < SDL_arraysize(allocated); ++i) {
        count += allocated[i] ? 1 : 0;
    }
    return count;
}

static int fake_pthread_attr_init(pthread_attr_t *attr)
{
    Attributes **attributes = find_attributes(NULL);

    if (fail_init || !attributes) {
        return ENOMEM;
    }
    *attributes = (Attributes *)calloc(1, sizeof(**attributes));
    if (!*attributes) {
        return ENOMEM;
    }
    (*attributes)->owner = attr;
    return pthread_attr_init(&(*attributes)->attributes);
}

static int fake_pthread_attr_destroy(pthread_attr_t *attr)
{
    Attributes **attributes = find_attributes(attr);

    if (!attributes) {
        return EINVAL;
    }
    pthread_attr_destroy(&(*attributes)->attributes);
    free(*attributes);
    *attributes = NULL;
    return 0;
}

static int fake_pthread_attr_setdetachstate(pthread_attr_t *attr, int state)
{
    Attributes **attributes = find_attributes(attr);
    return attributes ? pthread_attr_setdetachstate(&(*attributes)->attributes, state) : EINVAL;
}

static int fake_pthread_attr_setstacksize(pthread_attr_t *attr, size_t size)
{
    Attributes **attributes = find_attributes(attr);
    return attributes ? pthread_attr_setstacksize(&(*attributes)->attributes, size) : EINVAL;
}

static int fake_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *data)
{
    Attributes **attributes = find_attributes((pthread_attr_t *)attr);

    if (!attributes) {
        return EINVAL;
    }
    if (fail_create) {
        return EAGAIN;
    }
    return pthread_create(thread, &(*attributes)->attributes, function, data);
}

/* NetBSD implements some pthread calls as macros. Keep them in the wrappers above. */
#undef pthread_attr_init
#undef pthread_attr_destroy
#undef pthread_attr_setdetachstate
#undef pthread_attr_setstacksize
#undef pthread_create
#define pthread_attr_init           fake_pthread_attr_init
#define pthread_attr_destroy        fake_pthread_attr_destroy
#define pthread_attr_setdetachstate fake_pthread_attr_setdetachstate
#define pthread_attr_setstacksize   fake_pthread_attr_setstacksize
#define pthread_create              fake_pthread_create

#include "../../../src/thread/pthread/SDL_systhread.c"

#include "../regression.h"

static int SDLCALL return_seven(void *data)
{
    return 7;
}

/* A thread doesn't need them any more when it was created, and neither does one that can't be created. */
static void freed_after_use(void)
{
    SDL_Thread *thread;
    int i, status;

    for (i = 0; i < 3; ++i) {
        thread = SDL_CreateThreadWithStackSize(return_seven, "thread", (i > 0) ? 1024 * 1024 : 0, NULL);
        REQUIRE(thread != NULL);
        status = 0;
        SDL_WaitThread(thread, &status);
        CHECK_INT(status, 7);
        CHECK_INT(count_attributes(), 0);
    }

    fail_create = true;
    for (i = 0; i < 2; ++i) {
        CHECK(SDL_CreateThread(return_seven, "thread", NULL) == NULL);
        CHECK_INT(count_attributes(), 0);
    }
    fail_create = false;

    fail_init = true;
    CHECK(SDL_CreateThread(return_seven, "thread", NULL) == NULL);
    CHECK_INT(count_attributes(), 0);
    fail_init = false;
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "freed_after_use", freed_after_use },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
