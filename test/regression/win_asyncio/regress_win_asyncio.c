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

/* SDL_WaitAsyncIOResult() may return early without a result */
static bool WaitForResult(SDL_AsyncIOQueue *queue, SDL_AsyncIOOutcome *outcome)
{
    const Uint64 deadline = SDL_GetTicks() + 5000;

    do {
        if (SDL_WaitAsyncIOResult(queue, outcome, 1000)) {
            return true;
        }
    } while (SDL_GetTicks() < deadline);
    return false;
}

#define MANY_TASKS 1000

static void many_reads(void)
{
    static Uint8 buffers[MANY_TASKS + 1][16];
    static bool started[MANY_TASKS + 1];
    static int results[MANY_TASKS + 1];
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    int num_started = 0;
    int num_results = 0;
    int i;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(queue && file);

    /* Don't take any result before all of these have been started */
    SDL_memset(buffers, 0xEE, sizeof(buffers));
    for (i = 0; i < MANY_TASKS; ++i) {
        started[i] = SDL_ReadAsyncIO(file, buffers[i], 0, 10, queue, &results[i]);
        num_started += started[i];
    }
    CHECK_INT(num_started, MANY_TASKS);

    while (num_results < num_started && WaitForResult(queue, &outcome)) {
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_transferred, 10);
        ++*(int *)outcome.userdata;
        ++num_results;
    }
    CHECK_INT(num_results, num_started);

    /* The queue still works */
    started[i] = SDL_ReadAsyncIO(file, buffers[i], 0, 10, queue, &results[i]);
    CHECK(started[i]);
    while (started[i] && results[i] == 0 && WaitForResult(queue, &outcome)) {
        ++*(int *)outcome.userdata;
    }

    /* A buffer is only used if the function said so */
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        if (results[i] != (started[i] ? 1 : 0) || SDL_memcmp(buffers[i], started[i] ? "0123456789\xEE" : "\xEE\xEE", started[i] ? 11 : 2) != 0) {
            printf("read %d was %s, has %d results and the first byte is 0x%.2x\n", i, started[i] ? "started" : "refused", results[i], buffers[i][0]);
            CHECK(!"the read is as promised");
            break;
        }
    }

    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void many_files(void)
{
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIOOutcome outcome;
    DWORD handles_before = 0;
    DWORD handles_after = 0;
    int num_started = 0;
    int num_results = 0;
    int i;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    REQUIRE(queue != NULL);
    GetProcessHandleCount(GetCurrentProcess(), &handles_before);

    for (i = 0; i < MANY_TASKS + 1; ++i) {
        Uint64 end;

        if (SDL_LoadFileAsync(TEST_FILE, queue, NULL)) {
            ++num_started;
        }
        if (i < MANY_TASKS - 1) {
            continue; /* only the last one is started when the results of the others have been taken */
        }

        /* The task that closes a file doesn't have a result, so this can return false early */
        end = SDL_GetTicks() + 10000;
        while (num_results < num_started && SDL_GetTicks() < end) {
            if (SDL_WaitAsyncIOResult(queue, &outcome, 100)) {
                CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
                CHECK_INT(outcome.bytes_transferred, 10);
                CHECK(SDL_strcmp((const char *)outcome.buffer, "0123456789") == 0);
                SDL_free(outcome.buffer);
                ++num_results;
            }
        }
        CHECK_INT(num_started, i + 1);
        CHECK_INT(num_results, num_started);
    }

    if (regression_failures == 0) { /* or this may block */
        SDL_DestroyAsyncIOQueue(queue);
    }
    GetProcessHandleCount(GetCurrentProcess(), &handles_after);
    CHECK(handles_after < handles_before + 100); /* all files are closed */
    CHECK(SDL_RemovePath(TEST_FILE));
}

static SDL_fntype_SubmitIoRing real_submit;
static int submit_failures;

static HRESULT WINAPI SubmitWithFailures(HIORING ring, UINT32 wait_operations, UINT32 milliseconds, UINT32 *submitted)
{
    if (submit_failures > 0) {
        --submit_failures;
        return E_OUTOFMEMORY; /* documented to leave all entries in the submission queue */
    }
    return real_submit(ring, wait_operations, milliseconds, submitted);
}

static void wait_after_submit_failure(void)
{
    static Uint8 buffer[16];
    WinIoRingAsyncIOQueueData *queuedata;
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_Thread *thread;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    result_taken = SDL_CreateSemaphore(0);
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(result_taken && queue && file);
    queuedata = (WinIoRingAsyncIOQueueData *)queue->userdata;
    real_submit = ioring.SubmitIoRing;
    ioring.SubmitIoRing = SubmitWithFailures;

    thread = SDL_CreateThread(TakeOneResult, NULL, queue);
    REQUIRE(thread != NULL);
    while (SDL_GetAtomicInt(&queuedata->num_waiting) < 1) {
        SDL_Delay(1);
    }
    SDL_Delay(20);

    /* The thread has to get the result although it was asleep already */
    submit_failures = 1;
    CHECK(SDL_ReadAsyncIO(file, buffer, 0, 10, queue, NULL));
    CHECK(SDL_WaitSemaphoreTimeout(result_taken, 3000));
    CHECK_INT(submit_failures, 0);

    SDL_SetAtomicInt(&stop_waiting, 1);
    SDL_SignalAsyncIOQueue(queue);
    SDL_WaitThread(thread, NULL);
    ioring.SubmitIoRing = real_submit;
    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_DestroySemaphore(result_taken);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void submit_failure(void)
{
    static Uint8 buffers[2][16];
    int results[2] = { 0, 0 };
    bool started[2];
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    int only_one;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    real_submit = ioring.SubmitIoRing;
    ioring.SubmitIoRing = SubmitWithFailures;

    for (only_one = 0; only_one < 2; ++only_one) {
        int i;

        queue = SDL_CreateAsyncIOQueue();
        file = SDL_AsyncIOFromFile(TEST_FILE, "r");
        REQUIRE(queue && file);
        SDL_memset(buffers, 0xEE, sizeof(buffers));
        SDL_zeroa(results);

        /* If a read is refused, it must not happen. If it's started, there is a result. */
        submit_failures = 1;
        started[0] = SDL_ReadAsyncIO(file, buffers[0], 0, 10, queue, &results[0]);
        started[1] = !only_one && SDL_ReadAsyncIO(file, buffers[1], 0, 10, queue, &results[1]);
        CHECK(started[1] || only_one);
        while (results[0] + results[1] < started[0] + started[1] && WaitForResult(queue, &outcome)) {
            CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
            ++*(int *)outcome.userdata;
        }
        SDL_Delay(20);
        for (i = 0; i < 2; ++i) {
            CHECK_INT(results[i], started[i] ? 1 : 0);
            CHECK_INT(buffers[i][0], started[i] ? '0' : 0xEE);
        }

        REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
        SDL_DestroyAsyncIOQueue(queue);
    }

    ioring.SubmitIoRing = real_submit;
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void read_at_end(void)
{
    static const struct { Uint64 offset, size, expected; } reads[] = {
        { 0, 10, 10 },
        { 5, 100, 5 },
        { 10, 100, 0 },
        { 50, 100, 0 }
    };
    char buffer[100];
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    int i;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    file = SDL_AsyncIOFromFile(TEST_FILE, "r");
    REQUIRE(queue && file);
    for (i = 0; i < SDL_arraysize(reads); ++i) {
        printf("reading %d bytes at %d\n", (int)reads[i].size, (int)reads[i].offset);
        REQUIRE(SDL_ReadAsyncIO(file, buffer, reads[i].offset, reads[i].size, queue, NULL));
        REQUIRE(WaitForResult(queue, &outcome));
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_transferred, reads[i].expected);
    }
    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    REQUIRE(WaitForResult(queue, &outcome));

    /* Other errors are still errors */
    file = SDL_AsyncIOFromFile(TEST_FILE, "w");
    REQUIRE(file != NULL);
    CloseHandle((HANDLE)file->userdata);
    file->userdata = CreateFileA(TEST_FILE, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(file->userdata != INVALID_HANDLE_VALUE);
    REQUIRE(SDL_ReadAsyncIO(file, buffer, 0, 10, queue, NULL));
    REQUIRE(WaitForResult(queue, &outcome));
    CHECK_INT(outcome.result, SDL_ASYNCIO_FAILURE);
    REQUIRE(SDL_CloseAsyncIO(file, false, queue, NULL));
    REQUIRE(WaitForResult(queue, &outcome));

    SDL_DestroyAsyncIOQueue(queue);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static void missing_file(void)
{
    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    SDL_RemovePath(TEST_FILE);
    SDL_ClearError();
    CHECK(SDL_AsyncIOFromFile(TEST_FILE, "r") == NULL);
    CHECK(*SDL_GetError() != '\0');
}

static SDL_AtomicInt signal_waiter_woke;

static int SDLCALL WaitUntilSignaledThread(void *userdata)
{
    SDL_AsyncIOOutcome outcome;
    (void)SDL_WaitAsyncIOResult((SDL_AsyncIOQueue *)userdata, &outcome, 3000);
    SDL_AddAtomicInt(&signal_waiter_woke, 1);
    return 0;
}

static void signal_wakes_all_waiting_threads(void)
{
    SDL_Thread *threads[3];
    const int count = SDL_arraysize(threads);
    SDL_AsyncIOQueue *queue;
    WinIoRingAsyncIOQueueData *queuedata;
    int i;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    SDL_SetAtomicInt(&signal_waiter_woke, 0);
    queue = SDL_CreateAsyncIOQueue();
    REQUIRE(queue != NULL);
    queuedata = (WinIoRingAsyncIOQueueData *)queue->userdata;

    for (i = 0; i < count; ++i) {
        threads[i] = SDL_CreateThread(WaitUntilSignaledThread, "ioring_sig", queue);
        REQUIRE(threads[i] != NULL);
    }
    while (SDL_GetAtomicInt(&queuedata->num_waiting) < count) {
        SDL_Delay(1);
    }
    SDL_Delay(15);

    /* A single SDL_SignalAsyncIOQueue call must chain-wake ALL waiting threads */
    SDL_SignalAsyncIOQueue(queue);

    Uint64 deadline = SDL_GetTicksNS() + 1500000000ULL;
    while (SDL_GetAtomicInt(&signal_waiter_woke) < count && SDL_GetTicksNS() < deadline) {
        SDL_Delay(1);
    }
    CHECK_INT(SDL_GetAtomicInt(&signal_waiter_woke), count);

    for (i = 0; i < count; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }
    SDL_DestroyAsyncIOQueue(queue);
}

static void wait_result_skips_oneshot_close_task(void)
{
    SDL_AsyncIOQueue *queue;
    SDL_AsyncIOOutcome outcome;
    int got_file = 0;

    if (!UsesIoRing()) {
        SKIP("this version of Windows has no IoRing");
    }

    REQUIRE(SDL_SaveFile(TEST_FILE, "0123456789", 10));
    queue = SDL_CreateAsyncIOQueue();
    REQUIRE(queue != NULL);

    /* Enqueue two SDL_LoadFileAsync calls; internal oneshot close tasks must never cause spurious false returns */
    REQUIRE(SDL_LoadFileAsync(TEST_FILE, queue, (void *)1));
    REQUIRE(SDL_LoadFileAsync(TEST_FILE, queue, (void *)2));

    for (int i = 0; i < 2; ++i) {
        SDL_zero(outcome);
        REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
        CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_transferred, 10);
        REQUIRE(outcome.buffer != NULL);
        CHECK(SDL_memcmp(outcome.buffer, "0123456789", 10) == 0);
        SDL_free(outcome.buffer);
        got_file++;
    }
    CHECK_INT(got_file, 2);

    SDL_DestroyAsyncIOQueue(queue);
    CHECK(SDL_RemovePath(TEST_FILE));
}

static const RegressionCase cases[] = {
    { "restart", restart },
    { "restart_without_ioring", restart_without_ioring },
    { "many_reads", many_reads },
    { "many_files", many_files },
    { "submit_failure", submit_failure },
    { "missing_file", missing_file },
    { "read_at_end", read_at_end },
    { "wait_in_several_threads", wait_in_several_threads },
    { "wait_after_result_is_taken", wait_after_result_is_taken },
    { "wait_after_submit_failure", wait_after_submit_failure },
    { "signal_wakes_all_waiting_threads", signal_wakes_all_waiting_threads },
    { "wait_result_skips_oneshot_close_task", wait_result_skips_oneshot_close_task },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_snprintf(test_file, sizeof(test_file), "regress_win_asyncio_%s.tmp", (argc > 1) ? argv[1] : "all");
    return RunRegressionCases(argc, argv, cases);
}
