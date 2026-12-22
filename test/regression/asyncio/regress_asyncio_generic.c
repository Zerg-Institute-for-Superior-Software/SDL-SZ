/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The thread pool that is used for async I/O if the system has nothing better.
 * It's built in here as the only backend, and the file is a stream in memory
 * that can stop a thread in the middle of an operation.
 */
#include "SDL_internal.h"
#include "io/SDL_sysasyncio.h"

#undef SDL_ASYNCIO_ONLY_HAVE_GENERIC
#define SDL_ASYNCIO_ONLY_HAVE_GENERIC 1

static SDL_IOStream *OpenMemoryFile(void);
#undef SDL_IOFromFile
#define SDL_IOFromFile(file, mode) OpenMemoryFile()

#include "io/SDL_asyncio.c"
#include "io/generic/SDL_asyncio_generic.c"

#include "regression.h"

static struct
{
    Uint8 data[64];
    Sint64 size;
    Sint64 position;
    void (*after_seek)(SDL_IOWhence whence);
} memory_file;

static Sint64 SDLCALL MemoryFileSeek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    (void)userdata;
    if (whence == SDL_IO_SEEK_SET) {
        memory_file.position = offset;
    } else if (whence == SDL_IO_SEEK_CUR) {
        memory_file.position += offset;
    } else {
        memory_file.position = memory_file.size + offset;
    }
    offset = memory_file.position;
    if (memory_file.after_seek) {
        memory_file.after_seek(whence);
    }
    return offset;
}

static size_t SDLCALL MemoryFileRead(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    const size_t available = (size_t)(memory_file.size - memory_file.position);
    (void)userdata;
    if (available == 0) {
        *status = SDL_IO_STATUS_EOF;
        return 0;
    }
    size = SDL_min(size, available);
    SDL_memcpy(ptr, &memory_file.data[memory_file.position], size);
    memory_file.position += size;
    return size;
}

static size_t SDLCALL MemoryFileWrite(void *userdata, const void *ptr, size_t size, SDL_IOStatus *status)
{
    (void)userdata;
    (void)status;
    REQUIRE(memory_file.position + size <= sizeof(memory_file.data));
    SDL_memcpy(&memory_file.data[memory_file.position], ptr, size);
    memory_file.position += size;
    memory_file.size = SDL_max(memory_file.size, memory_file.position);
    return size;
}

static SDL_IOStream *OpenMemoryFile(void)
{
    SDL_IOStreamInterface iface;
    SDL_INIT_INTERFACE(&iface);
    iface.seek = MemoryFileSeek;
    iface.read = MemoryFileRead;
    iface.write = MemoryFileWrite;
    return SDL_OpenIO(&iface, NULL);
}

static void CloseAndDestroy(SDL_AsyncIO *file, SDL_AsyncIOQueue *queue)
{
    SDL_AsyncIOOutcome outcome;
    CHECK(SDL_CloseAsyncIO(file, false, queue, NULL));
    CHECK(SDL_WaitAsyncIOResult(queue, &outcome, -1));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    SDL_DestroyAsyncIOQueue(queue);
}

static SDL_ThreadID main_thread;
static SDL_Semaphore *write_is_next;
static SDL_Semaphore *size_is_at_end;
static SDL_Semaphore *write_is_done;

/* Lets the size function move to the end of the file between the seek and the write of the other thread, if it can */
static void InterruptWrite(SDL_IOWhence whence)
{
    if (SDL_GetCurrentThreadID() != main_thread) {
        SDL_SignalSemaphore(write_is_next);
        SDL_WaitSemaphoreTimeout(size_is_at_end, 500);
    } else if (whence == SDL_IO_SEEK_END) {
        SDL_SignalSemaphore(size_is_at_end);
        SDL_WaitSemaphoreTimeout(write_is_done, 500);
    }
}

static int SDLCALL WaitForWrite(void *userdata)
{
    SDL_AsyncIOOutcome *outcome = (SDL_AsyncIOOutcome *)userdata;
    const bool result = SDL_WaitAsyncIOResult((SDL_AsyncIOQueue *)outcome->userdata, outcome, 10000);
    SDL_SignalSemaphore(write_is_done);
    return result;
}

/* SDL_GetAsyncIOSize() may be called while the file is used */
static void size_during_write(void)
{
    char text[] = "1234";
    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    SDL_AsyncIO *file = SDL_AsyncIOFromFile("file", "r+");
    SDL_AsyncIOOutcome outcome;
    SDL_Thread *thread;
    int result = 0;

    REQUIRE(queue && file);
    main_thread = SDL_GetCurrentThreadID();
    write_is_next = SDL_CreateSemaphore(0);
    size_is_at_end = SDL_CreateSemaphore(0);
    write_is_done = SDL_CreateSemaphore(0);
    REQUIRE(write_is_next && size_is_at_end && write_is_done);

    SDL_memset(memory_file.data, '.', sizeof(memory_file.data));
    memory_file.size = 32;
    CHECK_INT(SDL_GetAsyncIOSize(file), 32);

    memory_file.after_seek = InterruptWrite;
    SDL_zero(outcome);
    outcome.userdata = queue;
    REQUIRE(SDL_WriteAsyncIO(file, text, 8, 4, queue, NULL));
    thread = SDL_CreateThread(WaitForWrite, "wait", &outcome);
    REQUIRE(thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(write_is_next, 10000));
    CHECK_INT(SDL_GetAsyncIOSize(file), 32);
    SDL_WaitThread(thread, &result);
    memory_file.after_seek = NULL;

    CHECK_INT(result, 1);
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_WRITE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT(outcome.bytes_transferred, 4);
    CHECK(SDL_memcmp(memory_file.data, "........1234....................", 32) == 0);
    CHECK_INT(memory_file.size, 32);

    CloseAndDestroy(file, queue);
    SDL_DestroySemaphore(write_is_next);
    SDL_DestroySemaphore(size_is_at_end);
    SDL_DestroySemaphore(write_is_done);
    SDL_Quit();
}

static int GetNumFinishedTasks(SDL_AsyncIOQueue *queue)
{
    GenericAsyncIOQueueData *data = (GenericAsyncIOQueueData *)queue->userdata;
    SDL_AsyncIOTask *task;
    int count = 0;
    SDL_LockMutex(data->lock);
    for (task = LINKED_LIST_START(data->completed_tasks, queue); task; task = LINKED_LIST_NEXT(task, queue)) {
        ++count;
    }
    SDL_UnlockMutex(data->lock);
    return count;
}

/* Reads from the file and waits until this is finished, but doesn't collect the result */
static void FinishRead(SDL_AsyncIO *file, SDL_AsyncIOQueue *queue, int id)
{
    static char buffer[4];
    const int count = GetNumFinishedTasks(queue);
    REQUIRE(SDL_ReadAsyncIO(file, buffer, 0, sizeof(buffer), queue, (void *)(intptr_t)id));
    while (GetNumFinishedTasks(queue) == count) {
        SDL_DelayNS(1000);
    }
}

static void CheckNextResult(SDL_AsyncIOQueue *queue, int id)
{
    SDL_AsyncIOOutcome outcome;
    SDL_zero(outcome);
    /* Both functions get the same results */
    if (id % 2) {
        CHECK(SDL_GetAsyncIOResult(queue, &outcome));
    } else {
        CHECK(SDL_WaitAsyncIOResult(queue, &outcome, 10000));
    }
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT((intptr_t)outcome.userdata, id);
}

/* Finished tasks "will be reported in order of completion" */
static void results_in_order(void)
{
    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    SDL_AsyncIO *file = SDL_AsyncIOFromFile("file", "r");
    SDL_AsyncIOOutcome outcome;
    int i;

    REQUIRE(queue && file);
    memory_file.size = 32;

    for (i = 1; i <= 6; ++i) {
        FinishRead(file, queue, i);
    }
    for (i = 1; i <= 4; ++i) {
        CheckNextResult(queue, i);
    }

    /* More tasks finish while there are some left, and when there are none */
    FinishRead(file, queue, 7);
    FinishRead(file, queue, 8);
    for (i = 5; i <= 8; ++i) {
        CheckNextResult(queue, i);
    }
    CHECK(!SDL_GetAsyncIOResult(queue, &outcome));
    FinishRead(file, queue, 9);
    FinishRead(file, queue, 10);
    CheckNextResult(queue, 9);
    CheckNextResult(queue, 10);
    CHECK(!SDL_GetAsyncIOResult(queue, &outcome));

    CloseAndDestroy(file, queue);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "results_in_order", results_in_order },
    { "size_during_write", size_during_write },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
