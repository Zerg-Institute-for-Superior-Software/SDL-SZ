/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of async I/O that all platforms share, on a fake backend. Each task
 * is finished as soon as it's queued. The memory that SDL_asyncio.c frees is
 * kept until the end, so the tests can see if a destroyed queue is used.
 */
#include "SDL_internal.h"
#include "io/SDL_sysasyncio.h"
#include "io/SDL_asyncio_c.h"

static void *freed_memory[256];
static int num_freed_memory;

static void KeepFreedMemory(void *mem);
static void FreeMemory(void *mem)
{
    SDL_free(mem);
}

/* There is never enough memory for a large file */
static void *AllocateMemory(size_t size)
{
    if (size > 0x1000000) {
        SDL_OutOfMemory();
        return NULL;
    }
    return SDL_malloc(size);
}

#undef SDL_free
#define SDL_free KeepFreedMemory
#undef SDL_malloc
#define SDL_malloc AllocateMemory

/* The sizes in SDL_asyncio.c are those of a 32-bit system */
#undef SDL_SIZE_MAX
#define SDL_SIZE_MAX SDL_MAX_UINT32
#define size_t Uint32
#include "io/SDL_asyncio.c"
#undef size_t

#include "regression.h"

typedef struct FakeQueue
{
    SDL_AsyncIOTask *finished[32];
    int num_finished;
    int num_reported;
    bool destroyed;
} FakeQueue;

typedef struct FakeFile
{
    bool closed;     /* its close task was done */
    bool destroyed;  /* its SDL_AsyncIO was freed */
} FakeFile;

static FakeQueue queues[8];
static int num_queues;
static FakeFile files[16];
static int num_files;
static Sint64 file_size = 100;

static void KeepFreedMemory(void *mem)
{
    REQUIRE(num_freed_memory < (int)SDL_arraysize(freed_memory));
    if (mem) {
        freed_memory[num_freed_memory++] = mem;
    }
}

/* Forgets all files and queues */
static void ResetFakes(void)
{
    while (num_freed_memory > 0) {
        FreeMemory(freed_memory[--num_freed_memory]);
    }
    SDL_zeroa(queues);
    num_queues = 0;
    SDL_zeroa(files);
    num_files = 0;
}

static bool FakeQueueTask(void *userdata, SDL_AsyncIOTask *task)
{
    FakeQueue *queue = (FakeQueue *)userdata;
    CHECK(!queue->destroyed);
    REQUIRE(queue->num_finished < (int)SDL_arraysize(queue->finished));
    queue->finished[queue->num_finished++] = task;
    return true;
}

static SDL_AsyncIOTask *FakeGetResults(void *userdata)
{
    FakeQueue *queue = (FakeQueue *)userdata;
    CHECK(!queue->destroyed);
    return (queue->num_reported < queue->num_finished) ? queue->finished[queue->num_reported++] : NULL;
}

static SDL_AsyncIOTask *FakeWaitResults(void *userdata, Sint32 timeoutMS)
{
    SDL_AsyncIOTask *task = FakeGetResults(userdata);
    REQUIRE(task || timeoutMS >= 0);  /* nothing else could finish a task, so this would never return */
    return task;
}

static void FakeSignalQueue(void *userdata)
{
    FakeQueue *queue = (FakeQueue *)userdata;
    CHECK(!queue->destroyed);
}

static void FakeDestroyQueue(void *userdata)
{
    FakeQueue *queue = (FakeQueue *)userdata;
    CHECK(!queue->destroyed);
    CHECK_INT(queue->num_reported, queue->num_finished);
    queue->destroyed = true;
}

bool SDL_SYS_CreateAsyncIOQueue(SDL_AsyncIOQueue *queue)
{
    REQUIRE(num_queues < (int)SDL_arraysize(queues));
    queue->userdata = &queues[num_queues++];
    queue->iface.queue_task = FakeQueueTask;
    queue->iface.get_results = FakeGetResults;
    queue->iface.wait_results = FakeWaitResults;
    queue->iface.signal = FakeSignalQueue;
    queue->iface.destroy = FakeDestroyQueue;
    return true;
}

static Sint64 FakeFileSize(void *userdata)
{
    (void)userdata;
    return file_size;
}

static bool FakeFileTask(void *userdata, SDL_AsyncIOTask *task)
{
    FakeFile *file = (FakeFile *)userdata;
    CHECK(!file->closed);
    if (task->type == SDL_ASYNCIO_TASK_CLOSE) {
        file->closed = true;
    }
    task->result_size = task->requested_size;
    return task->queue->iface.queue_task(task->queue->userdata, task);
}

static void FakeDestroyFile(void *userdata)
{
    FakeFile *file = (FakeFile *)userdata;
    CHECK(file->closed);
    CHECK(!file->destroyed);
    file->destroyed = true;
}

bool SDL_SYS_AsyncIOOpenFile_TryNative(SDL_AsyncIOTask *task)
{
    (void)task;
    return false;
}

bool SDL_SYS_AsyncIOFromFile(const char *file, const char *mode, SDL_AsyncIO *asyncio)
{
    (void)file;
    (void)mode;
    REQUIRE(num_files < (int)SDL_arraysize(files));
    asyncio->userdata = &files[num_files++];
    asyncio->iface.size = FakeFileSize;
    asyncio->iface.read = FakeFileTask;
    asyncio->iface.write = FakeFileTask;
    asyncio->iface.close = FakeFileTask;
    asyncio->iface.destroy = FakeDestroyFile;
    return true;
}

void SDL_SYS_QuitAsyncIO(void)
{
}

static void CheckResult(SDL_AsyncIOQueue *queue, SDL_AsyncIOTaskType type, void *userdata)
{
    SDL_AsyncIOOutcome outcome;
    SDL_zero(outcome);
    CHECK(SDL_GetAsyncIOResult(queue, &outcome));
    CHECK_INT(outcome.type, type);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK(outcome.userdata == userdata);
}

static void CheckNoResult(SDL_AsyncIOQueue *queue)
{
    SDL_AsyncIOOutcome outcome;
    CHECK(!SDL_GetAsyncIOResult(queue, &outcome));
}

/* A file is closed when the results of its other tasks were collected. The queue of the close can be destroyed before that. */
static void destroy_queue_of_later_close(void)
{
    char buffer[8];
    SDL_AsyncIOQueue *reads;
    SDL_AsyncIOQueue *closes;
    SDL_AsyncIO *file[2];
    int i;

    /* i is the number of reads that are collected before their queue is destroyed */
    for (i = 0; i <= 2; ++i) {
        reads = SDL_CreateAsyncIOQueue();
        closes = SDL_CreateAsyncIOQueue();
        file[0] = SDL_AsyncIOFromFile("0", "r");
        file[1] = SDL_AsyncIOFromFile("1", "r");
        REQUIRE(reads && closes && file[0] && file[1]);
        CHECK(SDL_ReadAsyncIO(file[0], buffer, 0, 8, reads, &file[0]));
        CHECK(SDL_ReadAsyncIO(file[1], buffer, 0, 8, reads, &file[1]));
        CHECK(SDL_CloseAsyncIO(file[0], false, closes, NULL));
        CHECK(SDL_CloseAsyncIO(file[1], false, closes, NULL));

        SDL_DestroyAsyncIOQueue(closes);
        CHECK(!files[0].closed);
        CHECK(!files[1].closed);
        if (i >= 1) {
            CheckResult(reads, SDL_ASYNCIO_TASK_READ, &file[0]);
            CHECK(files[0].closed);
            CHECK(!files[1].closed);
        }
        if (i >= 2) {
            CheckResult(reads, SDL_ASYNCIO_TASK_READ, &file[1]);
            CHECK(files[1].closed);
            CheckNoResult(reads);
        }
        SDL_DestroyAsyncIOQueue(reads);
        CHECK(files[0].destroyed);
        CHECK(files[1].destroyed);
        CHECK(queues[0].destroyed);
        CHECK(queues[1].destroyed);
        ResetFakes();
    }

    /* The queue of the close still exists */
    reads = SDL_CreateAsyncIOQueue();
    closes = SDL_CreateAsyncIOQueue();
    file[0] = SDL_AsyncIOFromFile("0", "r");
    REQUIRE(reads && closes && file[0]);
    CHECK(SDL_ReadAsyncIO(file[0], buffer, 0, 8, reads, &file[0]));
    CHECK(SDL_CloseAsyncIO(file[0], false, closes, &closes));
    CheckNoResult(closes);
    CheckResult(reads, SDL_ASYNCIO_TASK_READ, &file[0]);
    CheckResult(closes, SDL_ASYNCIO_TASK_CLOSE, &closes);
    CHECK(files[0].destroyed);
    SDL_DestroyAsyncIOQueue(reads);
    CHECK(queues[0].destroyed);
    CHECK(!queues[1].destroyed);
    SDL_DestroyAsyncIOQueue(closes);
    CHECK(queues[1].destroyed);
    ResetFakes();
}

/* SDL_LoadFileAsync() also closes the file with a task in the queue. This isn't reported, but it must not hide other results. */
static void results_after_load(void)
{
    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    SDL_AsyncIOOutcome outcome;
    int batch, i;
    int ids[4];

    REQUIRE(queue != NULL);
    CheckNoResult(queue);
    for (batch = 0; batch < 3; ++batch) {
        for (i = 0; i < 4; ++i) {
            CHECK(SDL_LoadFileAsync("file", queue, &ids[i]));
        }
        for (i = 0; i < 4; ++i) {
            SDL_zero(outcome);
            CHECK(SDL_GetAsyncIOResult(queue, &outcome));
            CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
            CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
            CHECK_INT(outcome.bytes_transferred, 100);
            CHECK(outcome.asyncio == NULL);
            CHECK(outcome.userdata == &ids[i]);
            SDL_free(outcome.buffer);
        }
        if (batch == 1) {
            CheckNoResult(queue);
        }
    }
    CHECK_INT(num_files, 12);
    SDL_DestroyAsyncIOQueue(queue);
    for (i = 0; i < num_files; ++i) {
        CHECK(files[i].destroyed);
    }
    CHECK(queues[0].destroyed);
    ResetFakes();
}

/* The size of a file doesn't always fit into a size_t of 32 bits */
static void load_large_file(void)
{
    static const Sint64 sizes[] = {
        SDL_SINT64_C(0x100000000), SDL_SINT64_C(0x100000064), SDL_SINT64_C(0xFFFFFFFF), SDL_SINT64_C(0xFFFFFFFE)
    };
    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    int i;

    REQUIRE(queue != NULL);
    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        file_size = sizes[i];
        SDL_ClearError();
        REQUIRE(!SDL_LoadFileAsync("file", queue, NULL));
        CHECK(*SDL_GetError() != '\0');
        CheckNoResult(queue);
        CHECK(files[i].destroyed);
    }
    file_size = 100;
    SDL_DestroyAsyncIOQueue(queue);
    ResetFakes();
}

static const RegressionCase cases[] = {
    { "destroy_queue_of_later_close", destroy_queue_of_later_close },
    { "load_large_file", load_large_file },
    { "results_after_load", results_after_load },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
