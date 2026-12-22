/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the IoRing backend. The library may have been built without it, so this has its own copy of the async I/O code. */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

#include "io/SDL_asyncio.c"
#include "io/generic/SDL_asyncio_generic.c"
#include "io/windows/SDL_asyncio_windows_ioring.c"

#include "regression.h"

/* Every case has its own file, because ctest can run them at the same time */
static char test_file[64];
#define TEST_FILE test_file

static bool UsesIoRing(void)
{
    MaybeInitializeWinIoRing();
    return CreateAsyncIOQueue == SDL_SYS_CreateAsyncIOQueue_ioring;
}

/* Reads the 10 bytes of the test file */
static void CheckRead(SDL_AsyncIOQueue *queue)
{
    SDL_AsyncIO *file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    SDL_AsyncIOOutcome outcome;
    char buffer[16];

    REQUIRE(file != NULL);
    REQUIRE(SDL_ReadAsyncIO(file, buffer, 0, 10, queue, NULL));
    while (!SDL_WaitAsyncIOResult(queue, &outcome, -1)) {
    }
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT(outcome.bytes_transferred, 10);
    CHECK(SDL_memcmp(buffer, "0123456789", 10) == 0);
    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    while (!SDL_WaitAsyncIOResult(queue, &outcome, -1)) {
    }
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
}

static void CheckRestart(bool ioring_expected)
{
    int i;

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    for (i = 0; i < 3; ++i) {
        SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();

        REQUIRE(queue != NULL);
        CHECK(UsesIoRing() == ioring_expected);
        CheckRead(queue);
        SDL_DestroyAsyncIOQueue(queue);
        SDL_Quit();
    }
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void restart(void)
{
    CheckRestart(UsesIoRing());
}

static void restart_without_ioring(void)
{
    /* This library doesn't have the functions, like the real one on Windows 10 */
    ioring_library = "version.dll";
    CheckRestart(false);
}

static const RegressionCase cases[] = {
    { "restart", restart },
    { "restart_without_ioring", restart_without_ioring },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_snprintf(test_file, sizeof(test_file), "regress_win_asyncio_%s.tmp", (argc > 1) ? argv[1] : "all");
    return RunRegressionCases(argc, argv, cases);
}
