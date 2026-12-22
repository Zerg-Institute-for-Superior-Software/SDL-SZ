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

/* Starts reads that all end before anybody can take a result. The caller has the lock of the completion queue. */
static void ReadAndHoldResults(SDL_AsyncIO *file, SDL_AsyncIOQueue *queue, int count)
{
    static char buffer[16];
    WinIoRingAsyncIOQueueData *queuedata = (WinIoRingAsyncIOQueueData *)queue->userdata;
    int i;

    for (i = 0; i < count; ++i) {
        REQUIRE(SDL_ReadAsyncIO(file, buffer, 0, 10, queue, NULL));
    }
    REQUIRE(ioring.SubmitIoRing(queuedata->ring, count, 10000, NULL) == S_OK);
}

static SDL_Semaphore *result_taken;
static SDL_AtomicInt stop_waiting;

static int SDLCALL TakeOneResult(void *userdata)
{
    SDL_AsyncIOOutcome outcome;

    while (!SDL_GetAtomicInt(&stop_waiting)) {
        if (SDL_WaitAsyncIOResult((SDL_AsyncIOQueue *)userdata, &outcome, -1)) {
            SDL_SignalSemaphore(result_taken);
            break;
        }
    }
    return 0;
}

static void wait_in_several_threads(void)
{
    SDL_Thread *threads[3];
    const int count = SDL_arraysize(threads);
    WinIoRingAsyncIOQueueData *queuedata;
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    int taken = 0;
    int i;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    result_taken = SDL_CreateSemaphore(0);
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(result_taken && queue && file);
    queuedata = (WinIoRingAsyncIOQueueData *)queue->userdata;

    for (i = 0; i < count; ++i) {
        threads[i] = SDL_CreateThread(TakeOneResult, NULL, queue);
        REQUIRE(threads[i] != NULL);
    }
    while (SDL_GetAtomicInt(&queuedata->num_waiting) < count) {
        SDL_Delay(1);
    }

    SDL_LockMutex(queuedata->cqe_lock);
    ReadAndHoldResults(file, queue, count);
    SDL_UnlockMutex(queuedata->cqe_lock);

    /* There is a result for everyone */
    while (taken < count && SDL_WaitSemaphoreTimeout(result_taken, 3000)) {
        ++taken;
    }
    CHECK_INT(taken, count);

    SDL_SetAtomicInt(&stop_waiting, 1);
    SDL_SignalAsyncIOQueue(queue);
    for (i = 0; i < count; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }
    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_DestroySemaphore(result_taken);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static SDL_fntype_PopIoRingCompletion real_pop;
static SDL_AsyncIOQueue *hook_queue;
static SDL_AsyncIO *hook_file;

/* Two results come in just after a thread has seen that there are none, and another thread takes one of them. */
static HRESULT WINAPI PopWithHook(HIORING ring, IORING_CQE *cqe)
{
    const HRESULT hr = real_pop(ring, cqe);

    if (hook_file) {
        SDL_AsyncIO *file = hook_file;
        SDL_AsyncIOOutcome outcome;

        hook_file = NULL;
        CHECK_INT(hr, S_FALSE);
        ReadAndHoldResults(file, hook_queue, 2);
        /* That thread was asleep until the event woke it up */
        CHECK_INT(WaitForSingleObject(((WinIoRingAsyncIOQueueData *)hook_queue->userdata)->event, 3000), WAIT_OBJECT_0);
        CHECK(SDL_GetAsyncIOResult(hook_queue, &outcome));
    }
    return hr;
}

static void wait_after_result_is_taken(void)
{
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    Uint64 start;
    bool result;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(queue && file);

    real_pop = ioring.PopIoRingCompletion;
    ioring.PopIoRingCompletion = PopWithHook;
    hook_queue = queue;
    hook_file = file;
    start = SDL_GetTicks();
    do {
        result = SDL_WaitAsyncIOResult(queue, &outcome, 5000);
    } while (!result && SDL_GetTicks() - start < 5000);
    CHECK(result);
    CHECK(SDL_GetTicks() - start < 4000);
    CHECK(hook_file == NULL);
    ioring.PopIoRingCompletion = real_pop;

    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static const RegressionCase cases[] = {
    { "restart", restart },
    { "restart_without_ioring", restart_without_ioring },
    { "wait_in_several_threads", wait_in_several_threads },
    { "wait_after_result_is_taken", wait_after_result_is_taken },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_snprintf(test_file, sizeof(test_file), "regress_win_asyncio_%s.tmp", (argc > 1) ? argv[1] : "all");
    return RunRegressionCases(argc, argv, cases);
}
