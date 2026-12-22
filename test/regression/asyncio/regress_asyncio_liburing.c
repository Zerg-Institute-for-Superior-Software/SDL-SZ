/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Async I/O with io_uring. This uses the io_uring of the kernel, so it's skipped if there is none. */

#include "SDL_internal.h"
#include "io/io_uring/SDL_asyncio_liburing.c"

#include "regression.h"

#include <unistd.h>

static SDL_AsyncIOQueue *CreateQueue(void)
{
    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    if (CreateAsyncIOQueue != SDL_SYS_CreateAsyncIOQueue_liburing) {
        SKIP("io_uring isn't available");
    }
    if (!queue) {
        SKIP(SDL_GetError());
    }
    return queue;
}

#define NUM_LOADS 6
#define LOAD_SIZE (3 * 1024 * 1024)

static Uint8 LoadByte(int file, int position)
{
    return (Uint8)(position * 31 + (position >> 12) + file);
}

static int SDLCALL StartLoads(void *userdata)
{
    int i;
    for (i = 0; i < NUM_LOADS; ++i) {
        char name[64];
        SDL_snprintf(name, sizeof(name), "regress_asyncio_load%d.tmp", i);
        if (!SDL_LoadFileAsync(name, (SDL_AsyncIOQueue *)userdata, (void *)(intptr_t)i)) {
            return i;
        }
    }
    return i;
}

/* Tasks continue in the background, also if the thread that has started them doesn't exist anymore */
static void read_from_ended_thread(void)
{
    SDL_AsyncIOQueue *queue = CreateQueue();
    Uint8 *data = (Uint8 *)SDL_malloc(LOAD_SIZE);
    SDL_AsyncIOOutcome outcome;
    char name[64];
    int num_started = 0;
    int num_loaded = 0;
    int i, j;

    REQUIRE(data != NULL);
    for (i = 0; i < NUM_LOADS; ++i) {
        int fd;
        for (j = 0; j < LOAD_SIZE; ++j) {
            data[j] = LoadByte(i, j);
        }
        SDL_snprintf(name, sizeof(name), "regress_asyncio_load%d.tmp", i);
        REQUIRE(SDL_SaveFile(name, data, LOAD_SIZE));

        /* The kernel must read it from the disk, or it's done before the thread ends */
        fd = open(name, O_RDONLY);
        REQUIRE(fd >= 0);
        fdatasync(fd);
        posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        close(fd);
    }
    SDL_free(data);

    SDL_WaitThread(SDL_CreateThread(StartLoads, "loader", queue), &num_started);
    CHECK_INT(num_started, NUM_LOADS);

    while (num_loaded < num_started) {
        if (!SDL_WaitAsyncIOResult(queue, &outcome, -1)) {
            continue;
        }
        ++num_loaded;
        CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_requested, LOAD_SIZE);
        CHECK_INT(outcome.bytes_transferred, LOAD_SIZE);
        data = (Uint8 *)outcome.buffer;
        for (j = 0; j < LOAD_SIZE && data[j] == LoadByte((int)(intptr_t)outcome.userdata, j); ++j) {
        }
        CHECK_INT(j, LOAD_SIZE);
        SDL_free(data);
    }

    SDL_DestroyAsyncIOQueue(queue);
    for (i = 0; i < NUM_LOADS; ++i) {
        SDL_snprintf(name, sizeof(name), "regress_asyncio_load%d.tmp", i);
        SDL_RemovePath(name);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "read_from_ended_thread", read_from_ended_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
