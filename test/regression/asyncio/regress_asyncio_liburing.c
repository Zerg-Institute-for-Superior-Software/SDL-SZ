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

#include <sys/mman.h>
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

typedef struct Transfer
{
    const Uint8 *buffer;
    Uint64 size;
    Uint64 offset;
    bool okay;
} Transfer;

static Transfer transfer;  /* everything that the kernel was asked for, in one piece */
static SDL_fntype_io_uring_prep_write real_prep_write;

static void AddTransfer(const void *buffer, unsigned size, Uint64 offset)
{
    if (transfer.size == 0) {
        transfer.buffer = (const Uint8 *)buffer;
        transfer.offset = offset;
        transfer.okay = true;
    } else if ((const Uint8 *)buffer != transfer.buffer + transfer.size || offset != transfer.offset + transfer.size) {
        transfer.okay = false;
    }
    transfer.size += size;
}

static void PrepareWrite(struct io_uring_sqe *sqe, int fd, const void *buffer, unsigned size, __u64 offset)
{
    AddTransfer(buffer, size, offset);
    real_prep_write(sqe, fd, buffer, size, offset);
}

/* Writes the buffer to /dev/null instead of reading into it, so this doesn't need gigabytes of memory */
static void PrepareRead(struct io_uring_sqe *sqe, int fd, void *buffer, unsigned size, __u64 offset)
{
    AddTransfer(buffer, size, offset);
    real_prep_write(sqe, fd, buffer, size, offset);
}

static void WaitForResult(SDL_AsyncIOQueue *queue, SDL_AsyncIOOutcome *outcome)
{
    while (!SDL_WaitAsyncIOResult(queue, outcome, -1)) {
    }
}

/* The size is a Uint64, but the kernel doesn't transfer more than 2 GiB at once */
static void large_transfers(void)
{
    static const Uint64 sizes[] = { SDL_UINT64_C(0x7ffff000), SDL_UINT64_C(0x7ffff001), SDL_UINT64_C(0xc0000000), SDL_UINT64_C(0x140001234) };
    const Uint64 offset = 12345;
    const size_t mapping_size = (size_t)sizes[SDL_arraysize(sizes) - 1];
    SDL_AsyncIOQueue *queue = CreateQueue();
    SDL_fntype_io_uring_prep_read real_prep_read = liburing.io_uring_prep_read;
    const char *name = "regress_asyncio_small.tmp";
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    Uint8 *buffer;
    int i, j;

    if (sizeof(size_t) < 8) {
        SKIP("needs a 64-bit address space");
    }
#ifdef MAP_NORESERVE
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
    const int map_flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    buffer = (Uint8 *)mmap(NULL, mapping_size, PROT_READ | PROT_WRITE, map_flags, -1, 0);
    if (buffer == MAP_FAILED) {
        SKIP("can't reserve the address space");
    }

    real_prep_write = liburing.io_uring_prep_write;
    liburing.io_uring_prep_write = PrepareWrite;
    liburing.io_uring_prep_read = PrepareRead;
    file = SDL_AsyncIOFromFile("/dev/null", "r+");
    REQUIRE(file != NULL);
    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        for (j = 0; j < 2; ++j) {
            const bool started = j ? SDL_ReadAsyncIO(file, buffer, offset, sizes[i], queue, &transfer) :
                                     SDL_WriteAsyncIO(file, buffer, offset, sizes[i], queue, &transfer);
            CHECK(started);
            if (started) {
                SDL_zero(outcome);
                WaitForResult(queue, &outcome);
                CHECK_INT(outcome.type, j ? SDL_ASYNCIO_TASK_READ : SDL_ASYNCIO_TASK_WRITE);
                CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
                CHECK_INT(outcome.bytes_requested, sizes[i]);
                CHECK_INT(outcome.bytes_transferred, sizes[i]);
                CHECK(outcome.userdata == &transfer);
                CHECK(transfer.okay);
                CHECK(transfer.buffer == buffer);
                CHECK_INT(transfer.offset, offset);
                CHECK_INT(transfer.size, sizes[i]);
            }
            SDL_zero(transfer);
        }
    }
    liburing.io_uring_prep_write = real_prep_write;
    liburing.io_uring_prep_read = real_prep_read;
    CHECK(SDL_CloseAsyncIO(file, false, queue, NULL));
    WaitForResult(queue, &outcome);
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);

    /* The end of the file still ends a large read */
    REQUIRE(SDL_SaveFile(name, "0123456789", 10));
    file = SDL_AsyncIOFromFile(name, "r");
    REQUIRE(file != NULL);
    if (SDL_ReadAsyncIO(file, buffer, 4, mapping_size, queue, NULL)) {
        WaitForResult(queue, &outcome);
        CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
        CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
        CHECK_INT(outcome.bytes_transferred, 6);
        CHECK(SDL_memcmp(buffer, "456789\0", 7) == 0);
    } else {
        CHECK(!"SDL_ReadAsyncIO");
    }
    CHECK(SDL_CloseAsyncIO(file, false, queue, NULL));

    SDL_DestroyAsyncIOQueue(queue);
    SDL_RemovePath(name);
    munmap(buffer, mapping_size);
    SDL_Quit();
}

static struct
{
    SDL_AsyncIOQueue *queue;
    SDL_AtomicInt round;     /* the threads start when this changes */
    SDL_AtomicInt arrived;   /* how many threads are in ProcessCQE() */
    SDL_AtomicInt finished;
    SDL_AtomicInt results;
} race;

/* ProcessCQE() calls this first. Lets both threads continue at the same moment, if both can be here at once. */
static void WaitForOtherThread(void *task)
{
    const Uint64 timeout = SDL_GetTicksNS() + SDL_MS_TO_NS(1);
    (void)task;
    SDL_AddAtomicInt(&race.arrived, 1);
    while (SDL_GetAtomicInt(&race.arrived) < 2 && SDL_GetTicksNS() < timeout) {
    }
}

static int SDLCALL CollectResults(void *userdata)
{
    int round = 0;
    (void)userdata;
    for (;;) {
        SDL_AsyncIOOutcome outcome;
        while (SDL_GetAtomicInt(&race.round) == round) {
            SDL_CPUPauseInstruction();
        }
        round = SDL_GetAtomicInt(&race.round);
        if (round < 0) {
            return 0;
        }
        if (SDL_GetAsyncIOResult(race.queue, &outcome)) {
            SDL_AddAtomicInt(&race.results, 1);
        }
        SDL_AddAtomicInt(&race.finished, 1);
    }
}

/* Closing a file with a flush is two requests to the kernel, and two threads can get their results at the same time */
static void flush_close_from_two_threads(void)
{
    const char *name = "regress_asyncio_close.tmp";
    SDL_Thread *threads[2];
    LibUringAsyncIOQueueData *data;
    int i;
    int lost = 0;

    race.queue = CreateQueue();
    data = (LibUringAsyncIOQueueData *)race.queue->userdata;
    TsanAcquire = WaitForOtherThread;
    REQUIRE(SDL_SaveFile(name, "1", 1));
    for (i = 0; i < 2; ++i) {
        threads[i] = SDL_CreateThread(CollectResults, "collect", NULL);
        REQUIRE(threads[i] != NULL);
    }

    for (i = 1; i <= 200; ++i) {
        SDL_AsyncIO *file = SDL_AsyncIOFromFile(name, "r+");
        SDL_AsyncIOOutcome outcome;
        REQUIRE(file != NULL);
        SDL_SetAtomicInt(&race.arrived, 0);
        SDL_SetAtomicInt(&race.finished, 0);
        SDL_SetAtomicInt(&race.results, 0);
        REQUIRE(SDL_CloseAsyncIO(file, true, race.queue, NULL));
        while (io_uring_cq_ready(&data->ring) < 2) {
            SDL_DelayNS(1000);
        }
        SDL_SetAtomicInt(&race.round, i);
        while (SDL_GetAtomicInt(&race.finished) < 2) {
            SDL_DelayNS(1000);
        }
        /* Collect what the threads have left */
        while (io_uring_cq_ready(&data->ring) > 0) {
            if (SDL_GetAsyncIOResult(race.queue, &outcome)) {
                SDL_AddAtomicInt(&race.results, 1);
            }
        }
        if (SDL_GetAtomicInt(&race.results) != 1) {
            ++lost;
        }
    }
    SDL_SetAtomicInt(&race.round, -1);
    for (i = 0; i < 2; ++i) {
        SDL_WaitThread(threads[i], NULL);
    }
    CHECK_INT(lost, 0);
    SDL_RemovePath(name);
    if (lost == 0) {  /* or this would wait for the lost tasks */
        SDL_DestroyAsyncIOQueue(race.queue);
        SDL_Quit();
    }
}

/* The flush of a file isn't a result, but it must not hide the results that are ready */
static void results_after_flush(void)
{
    const char *name = "regress_asyncio_flush.tmp";
    SDL_AsyncIOQueue *queue = CreateQueue();
    LibUringAsyncIOQueueData *data = (LibUringAsyncIOQueueData *)queue->userdata;
    SDL_AsyncIO *flushed;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    char buffer[8];

    REQUIRE(SDL_SaveFile(name, "12345678", 8));
    flushed = SDL_AsyncIOFromFile(name, "r+");
    file = SDL_AsyncIOFromFile(name, "r");
    REQUIRE(flushed && file);

    CHECK(SDL_CloseAsyncIO(flushed, true, queue, &flushed));
    while (io_uring_cq_ready(&data->ring) < 2) {
        SDL_DelayNS(1000);
    }
    CHECK(SDL_ReadAsyncIO(file, buffer, 0, sizeof(buffer), queue, &file));
    while (io_uring_cq_ready(&data->ring) < 3) {
        SDL_DelayNS(1000);
    }

    SDL_zero(outcome);
    CHECK(SDL_GetAsyncIOResult(queue, &outcome));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK(outcome.userdata == &flushed);
    SDL_zero(outcome);
    CHECK(SDL_GetAsyncIOResult(queue, &outcome));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT(outcome.bytes_transferred, 8);
    CHECK(outcome.userdata == &file);
    CHECK(!SDL_GetAsyncIOResult(queue, &outcome));

    CHECK(SDL_CloseAsyncIO(file, false, queue, NULL));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_RemovePath(name);
    SDL_Quit();
}

static SDL_AtomicInt num_woken;

static int SDLCALL WaitForSignal(void *userdata)
{
    SDL_AsyncIOOutcome outcome;
    if (SDL_WaitAsyncIOResult((SDL_AsyncIOQueue *)userdata, &outcome, -1)) {
        return 1;
    }
    SDL_AddAtomicInt(&num_woken, 1);
    return 0;
}

/* SDL_SignalAsyncIOQueue() wakes up all threads that are waiting, not only the first one that gets the lock */
static void signal_all_threads(void)
{
    SDL_AsyncIOQueue *queue = CreateQueue();
    LibUringAsyncIOQueueData *data = (LibUringAsyncIOQueueData *)queue->userdata;
    SDL_Thread *threads[4];
    int i;

    for (i = 0; i < (int)SDL_arraysize(threads); ++i) {
        threads[i] = SDL_CreateThread(WaitForSignal, "wait", queue);
        REQUIRE(threads[i] != NULL);
    }
    while (SDL_GetAtomicInt(&data->num_waiting) < (int)SDL_arraysize(threads)) {
        SDL_DelayNS(1000);
    }
    SDL_Delay(20);  /* they count themselves before they wait */
    SDL_SignalAsyncIOQueue(queue);
    for (i = 0; i < (int)SDL_arraysize(threads); ++i) {
        int result = -1;
        SDL_WaitThread(threads[i], &result);
        CHECK_INT(result, 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&num_woken), SDL_arraysize(threads));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_Quit();
}

static SDL_fntype_io_uring_submit real_submit;
static bool fail_submit;

/* The requests stay in the ring if this fails */
static int SubmitOrFail(struct io_uring *ring)
{
    if (fail_submit) {
        fail_submit = false;
        return -EAGAIN;
    }
    return real_submit(ring);
}

/* If a function returns false, "the work couldn't start at all", also not later */
static void failed_submit(void)
{
    const char *name = "regress_asyncio_submit.tmp";
    SDL_AsyncIOQueue *queue = CreateQueue();
    LibUringAsyncIOQueueData *queuedata = (LibUringAsyncIOQueueData *)queue->userdata;
    SDL_AsyncIO *file;
    SDL_AsyncIOOutcome outcome;
    struct io_uring_cqe *cqe;
    unsigned head;
    int num_tasks = 0;
    char zeros[8];
    char buffer[8];
    char unused[8];
    char *data;
    size_t size = 0;
    int i;

    REQUIRE(SDL_SaveFile(name, "12345678", 8));
    file = SDL_AsyncIOFromFile(name, "r+");
    REQUIRE(file != NULL);
    SDL_zeroa(zeros);
    SDL_zeroa(buffer);
    SDL_zeroa(unused);
    real_submit = liburing.io_uring_submit;
    liburing.io_uring_submit = SubmitOrFail;

    fail_submit = true;
    CHECK(!SDL_ReadAsyncIO(file, unused, 0, sizeof(unused), queue, &unused));
    fail_submit = true;
    CHECK(!SDL_WriteAsyncIO(file, zeros, 4, 4, queue, &zeros));
    fail_submit = true;
    CHECK(!SDL_CloseAsyncIO(file, true, queue, &file));
    fail_submit = true;
    CHECK(!SDL_CloseAsyncIO(file, false, queue, &file));

    /* This also starts the five requests that are still in the ring. Only the new one may have a task, the others were freed. */
    CHECK(SDL_ReadAsyncIO(file, buffer, 0, sizeof(buffer), queue, &buffer));
    for (i = 0; i < 10000 && io_uring_cq_ready(&queuedata->ring) < 6; ++i) {
        SDL_Delay(1);
    }
    io_uring_for_each_cqe(&queuedata->ring, head, cqe) {
        if (io_uring_cqe_get_data(cqe)) {
            ++num_tasks;
        }
    }
    CHECK_INT(num_tasks, 1);
    CHECK(SDL_memcmp(buffer, "12345678", 8) == 0);
    CHECK(SDL_memcmp(unused, zeros, sizeof(unused)) == 0);
    data = (char *)SDL_LoadFile(name, &size);
    CHECK(data && size == 8 && SDL_memcmp(data, "12345678", 8) == 0);
    SDL_free(data);
    SDL_RemovePath(name);
    if (regression_failures) {
        return;  /* the rest would use the tasks that were freed */
    }

    WaitForResult(queue, &outcome);
    CHECK(outcome.userdata == &buffer);
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);

    /* The failed close can be repeated */
    CHECK(SDL_CloseAsyncIO(file, true, queue, &file));
    WaitForResult(queue, &outcome);
    CHECK(outcome.userdata == &file);
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK(!SDL_GetAsyncIOResult(queue, &outcome));
    SDL_DestroyAsyncIOQueue(queue);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "failed_submit", failed_submit },
    { "flush_close_from_two_threads", flush_close_from_two_threads },
    { "large_transfers", large_transfers },
    { "read_from_ended_thread", read_from_ended_thread },
    { "results_after_flush", results_after_flush },
    { "signal_all_threads", signal_all_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
