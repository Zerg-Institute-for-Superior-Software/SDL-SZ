/**
 * Thread test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_memory.h"

/* Helper functions */

/* Runs a function in a thread of its own and waits for it. Returns false if this platform has no threads. */
static bool RunInThread(SDL_ThreadFunction function, void *data)
{
    SDL_Thread *thread = SDL_CreateThread(function, "test thread", data);
    if (!thread) {
        SDLTest_Log("SDL_CreateThread() failed: %s", SDL_GetError());
        return false;
    }
    SDL_WaitThread(thread, NULL);
    return true;
}

/* Test case functions */

typedef struct TLSValue
{
    SDL_TLSID *other_id;
    struct TLSValue *other;
    int destroyed;
    bool found_destroyed_value;
} TLSValue;

static SDL_TLSID tls_first;
static SDL_TLSID tls_second;

static void SDLCALL LookUpOtherValue(void *value)
{
    TLSValue *self = (TLSValue *)value;
    ++self->destroyed;
    if (self->other->destroyed && SDL_GetTLS(self->other_id) != NULL) {
        self->found_destroyed_value = true;
    }
}

static int SDLCALL SetTwoValues(void *data)
{
    TLSValue *values = (TLSValue *)data;
    SDL_SetTLS(&tls_first, &values[0], LookUpOtherValue);
    SDL_SetTLS(&tls_second, &values[1], LookUpOtherValue);
    return 0;
}

/**
 * A TLS destructor must not find a value that was destroyed before
 */
static int SDLCALL thread_tlsDestroyedValue(void *arg)
{
    TLSValue values[2];
    int i;

    SDL_zeroa(values);
    values[0].other_id = &tls_second;
    values[0].other = &values[1];
    values[1].other_id = &tls_first;
    values[1].other = &values[0];

    if (!RunInThread(SetTwoValues, values)) {
        return TEST_SKIPPED;
    }
    for (i = 0; i < 2; ++i) {
        SDLTest_AssertCheck(values[i].destroyed == 1, "Check destructor calls of value %d, expected: 1, got: %d", i, values[i].destroyed);
        SDLTest_AssertCheck(!values[i].found_destroyed_value, "Check that the destructor of value %d didn't find a destroyed value", i);
    }
    return TEST_COMPLETED;
}

#define MAX_LATE_VALUES 40

typedef struct
{
    int num_late_ids;
    void *block;
    int stored;
    int destroyed;
    int renewed;
    int cleared;
} TLSCounters;

static SDL_TLSID tls_late[MAX_LATE_VALUES];
static SDL_TLSID tls_renewed;
static SDL_TLSID tls_cleared;

static void SDLCALL CountDestroyedValue(void *value)
{
    TLSCounters *counters = (TLSCounters *)value;
    ++counters->destroyed;
}

static void StoreCountedValue(SDL_TLSID *id, TLSCounters *counters)
{
    if (SDL_SetTLS(id, counters, CountDestroyedValue)) {
        ++counters->stored;
    }
}

static void SDLCALL StoreLateValues(void *value)
{
    TLSCounters *counters = (TLSCounters *)value;
    int i;

    StoreCountedValue(&tls_first, counters);
    StoreCountedValue(&tls_second, counters);
    for (i = 0; i < counters->num_late_ids; ++i) {
        StoreCountedValue(&tls_late[i], counters);
    }
}

static void SDLCALL RenewValue(void *value)
{
    TLSCounters *counters = (TLSCounters *)value;
    ++counters->renewed;
    SDL_SetTLS(&tls_renewed, counters, RenewValue);
}

static void SDLCALL ClearValue(void *value)
{
    TLSCounters *counters = (TLSCounters *)value;
    ++counters->cleared;
    SDL_SetTLS(&tls_cleared, NULL, ClearValue);
}

static int SDLCALL SetValuesInDestructors(void *data)
{
    TLSCounters *counters = (TLSCounters *)data;

    StoreCountedValue(&tls_first, counters);
    SDL_SetTLS(&tls_second, counters, StoreLateValues);
    if (!counters->num_late_ids) {
        SDL_SetTLS(&tls_renewed, counters, RenewValue);
        SDL_SetTLS(&tls_cleared, counters, ClearValue);
    }

    /* This is behind the thread-local storage in memory, so that can't grow in place */
    counters->block = SDL_malloc(64);
    return 0;
}

/**
 * Values that a TLS destructor stores under existing IDs must be destroyed too
 */
static int SDLCALL thread_tlsDestructorSetsValue(void *arg)
{
    TLSCounters counters;

    SDL_zero(counters);
    if (!RunInThread(SetValuesInDestructors, &counters)) {
        return TEST_SKIPPED;
    }
    SDL_free(counters.block);
    SDLTest_AssertCheck(counters.stored == 3, "Check number of stored values, expected: 3, got: %d", counters.stored);
    SDLTest_AssertCheck(counters.destroyed == counters.stored, "Check number of destroyed values, expected: %d, got: %d", counters.stored, counters.destroyed);

    /* These two never leave their ID without a destructor, and the thread has to end anyway */
    SDLTest_AssertCheck(counters.renewed >= 1, "Check calls of a destructor that sets its value again, expected: >=1, got: %d", counters.renewed);
    SDLTest_AssertCheck(counters.cleared == 1, "Check calls of a destructor that sets its value to NULL, expected: 1, got: %d", counters.cleared);
    return TEST_COMPLETED;
}

/**
 * Values that a TLS destructor stores under many new IDs must be destroyed too
 */
static int SDLCALL thread_tlsDestructorSetsManyValues(void *arg)
{
    TLSCounters counters;

    SDL_zero(counters);
    counters.num_late_ids = MAX_LATE_VALUES;
    if (!RunInThread(SetValuesInDestructors, &counters)) {
        return TEST_SKIPPED;
    }
    SDL_free(counters.block);
    SDLTest_AssertCheck(counters.stored == 3 + MAX_LATE_VALUES, "Check number of stored values, expected: %d, got: %d", 3 + MAX_LATE_VALUES, counters.stored);
    SDLTest_AssertCheck(counters.destroyed == counters.stored, "Check number of destroyed values, expected: %d, got: %d", counters.stored, counters.destroyed);
    return TEST_COMPLETED;
}

typedef struct
{
    bool called;
    char error[32];
    char name[32];
} DestructorResults;

static void SDLCALL UseSDL(void *value)
{
    DestructorResults *results = (DestructorResults *)value;
    const char *name;

    SDL_ClearError();
    SDL_SetError("error in %s", "destructor");
    SDL_strlcpy(results->error, SDL_GetError(), sizeof(results->error));
    name = SDL_GetCurrentThreadName();
    SDL_strlcpy(results->name, name ? name : "NULL", sizeof(results->name));
    results->called = true;
}

static int SDLCALL UseSDLInDestructor(void *data)
{
    SDL_SetError("error in thread");
    SDL_GetCurrentThreadName();
    SDL_SetTLS(&tls_second, data, UseSDL);
    return 0;
}

/**
 * A TLS destructor can use SDL functions that need TLS themselves
 */
static int SDLCALL thread_tlsDestructorUsesSDL(void *arg)
{
    DestructorResults results;

    /* Make sure that the values of SDL have lower IDs, so that they are destroyed first */
    SDL_SetError("error in main thread");
    SDL_GetThreadName(NULL);

    SDL_zero(results);
    if (!RunInThread(UseSDLInDestructor, &results)) {
        return TEST_SKIPPED;
    }
    SDLTest_AssertCheck(results.called, "Check that the destructor was called");
    SDLTest_AssertCheck(SDL_strcmp(results.error, "error in destructor") == 0, "Check error in the destructor, expected: 'error in destructor', got: '%s'", results.error);
    SDLTest_AssertCheck(SDL_strcmp(results.name, "test thread") == 0, "Check thread name in the destructor, expected: 'test thread', got: '%s'", results.name);
    return TEST_COMPLETED;
}

typedef struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int refused;
} RefusingMemory;

static RefusingMemory refusing_memory;

/* One thread gets no memory. This ends at some point, so that endless attempts to report the error
   don't overflow the stack. */
static bool RefuseMemory(void)
{
    return SDL_GetCurrentThreadID() == refusing_memory.thread && ++refusing_memory.refused < 100;
}

static void *SDLCALL RefusingMalloc(size_t size)
{
    return RefuseMemory() ? NULL : refusing_memory.malloc_func(size);
}

static void *SDLCALL RefusingCalloc(size_t nmemb, size_t size)
{
    return RefuseMemory() ? NULL : refusing_memory.calloc_func(nmemb, size);
}

static void *SDLCALL RefusingRealloc(void *mem, size_t size)
{
    return RefuseMemory() ? NULL : refusing_memory.realloc_func(mem, size);
}

typedef struct
{
    void *mem;
    char error[32];
} OutOfMemoryResults;

static int SDLCALL AllocateWithoutMemory(void *data)
{
    OutOfMemoryResults *results = (OutOfMemoryResults *)data;

    /* Like a thread that has not used SDL yet */
    SDL_CleanupTLS();

    SDL_zero(refusing_memory);
    refusing_memory.thread = SDL_GetCurrentThreadID();
    SDL_GetMemoryFunctions(&refusing_memory.malloc_func, &refusing_memory.calloc_func, &refusing_memory.realloc_func, &refusing_memory.free_func);
    SDL_SetMemoryFunctions(RefusingMalloc, RefusingCalloc, RefusingRealloc, refusing_memory.free_func);
    results->mem = SDL_malloc(16);
    SDL_strlcpy(results->error, SDL_GetError(), sizeof(results->error));
    SDL_SetMemoryFunctions(refusing_memory.malloc_func, refusing_memory.calloc_func, refusing_memory.realloc_func, refusing_memory.free_func);
    return 0;
}

/**
 * Running out of memory in a thread that has no thread-local storage yet
 */
static int SDLCALL thread_firstErrorOutOfMemory(void *arg)
{
    OutOfMemoryResults results;

    SDL_zero(results);
    if (!RunInThread(AllocateWithoutMemory, &results)) {
        return TEST_SKIPPED;
    }
    SDLTest_AssertCheck(results.mem == NULL, "Check result of SDL_malloc(), expected: NULL, got: %p", results.mem);
    SDLTest_AssertCheck(SDL_strcmp(results.error, "Out of memory") == 0, "Check error, expected: 'Out of memory', got: '%s'", results.error);
    SDLTest_AssertCheck(refusing_memory.refused < 10, "Check number of attempts to get memory, expected: <10, got: %d", refusing_memory.refused);
    SDL_free(results.mem);
    return TEST_COMPLETED;
}

typedef struct
{
    void *received;
    char name[32];
} CreateThreadResults;

static CreateThreadResults create_thread_results;

static int SDLCALL StoreArguments(void *data)
{
    const char *name = SDL_GetCurrentThreadName();
    create_thread_results.received = data;
    SDL_strlcpy(create_thread_results.name, name ? name : "NULL", sizeof(create_thread_results.name));
    return 42;
}

/**
 * SDL_CreateThread() must either fail or start the thread with its arguments
 */
static int SDLCALL thread_createThreadOutOfMemory(void *arg)
{
    SDL_Thread *thread;
    bool failed = true;
    int data = 0;
    int i, status;

    if (!RunInThread(StoreArguments, NULL)) {
        return TEST_SKIPPED;
    }

    for (i = 0; failed && i < 1000; ++i) {
        SDL_zero(create_thread_results);
        status = 0;

        FailAllocation(i);
        thread = SDL_CreateThread(StoreArguments, "test name", &data);
        failed = RestoreAllocations();
        SDL_WaitThread(thread, &status);

        if (!thread) {
            SDLTest_AssertCheck(failed, "Check that SDL_CreateThread() only fails if allocation %d fails", i);
        } else {
            SDLTest_AssertCheck(status == 42, "Check status of the thread if allocation %d fails, expected: 42, got: %d", i, status);
            SDLTest_AssertCheck(create_thread_results.received == &data, "Check data of the thread if allocation %d fails, expected: %p, got: %p", i, (void *)&data, create_thread_results.received);
            SDLTest_AssertCheck(SDL_strcmp(create_thread_results.name, "test name") == 0, "Check name of the thread if allocation %d fails, expected: 'test name', got: '%s'", i, create_thread_results.name);
        }
    }
    SDLTest_AssertCheck(!failed, "Check that SDL_CreateThread() was tested until no allocation failed");
    return TEST_COMPLETED;
}

typedef struct
{
    SDL_RWLock *rwlock;
    SDL_AtomicInt reader_ready;
    SDL_AtomicInt writer_ready;
    SDL_AtomicInt writer_has_lock;
    SDL_AtomicInt num_finished;
    bool try_lock_succeeded;
    bool shared_with_writer;
} RecursiveReadData;

static int SDLCALL ReadLockTwice(void *arg)
{
    RecursiveReadData *data = (RecursiveReadData *)arg;

    SDL_LockRWLockForReading(data->rwlock);
    SDL_SetAtomicInt(&data->reader_ready, 1);

    /* Give the other thread some time to wait for the lock after it said that it's about to do that */
    while (!SDL_GetAtomicInt(&data->writer_ready)) {
        SDL_Delay(1);
    }
    SDL_Delay(200);

    SDL_LockRWLockForReading(data->rwlock);
    if (SDL_TryLockRWLockForReading(data->rwlock)) {
        data->try_lock_succeeded = true;
        SDL_UnlockRWLock(data->rwlock);
    }
    SDL_UnlockRWLock(data->rwlock);

    /* It's still locked once */
    SDL_Delay(20);
    if (SDL_GetAtomicInt(&data->writer_has_lock)) {
        data->shared_with_writer = true;
    }
    SDL_UnlockRWLock(data->rwlock);

    SDL_AddAtomicInt(&data->num_finished, 1);
    return 0;
}

static int SDLCALL WriteLockOnce(void *arg)
{
    RecursiveReadData *data = (RecursiveReadData *)arg;

    while (!SDL_GetAtomicInt(&data->reader_ready)) {
        SDL_Delay(1);
    }
    SDL_SetAtomicInt(&data->writer_ready, 1);
    SDL_LockRWLockForWriting(data->rwlock);
    SDL_SetAtomicInt(&data->writer_has_lock, 1);
    SDL_UnlockRWLock(data->rwlock);

    SDL_AddAtomicInt(&data->num_finished, 1);
    return 0;
}

/**
 * A thread can lock a rwlock for reading again, even if another thread waits to lock it for writing
 */
static int SDLCALL thread_rwlockRecursiveRead(void *arg)
{
    RecursiveReadData *data = (RecursiveReadData *)SDL_calloc(1, sizeof(*data));
    SDL_Thread *reader, *writer;
    Uint64 end;
    int num_finished;

    if (!RunInThread(StoreArguments, NULL)) {
        SDL_free(data);
        return TEST_SKIPPED;
    }

    data->rwlock = SDL_CreateRWLock();
    SDLTest_AssertCheck(data->rwlock != NULL, "Check result of SDL_CreateRWLock(), expected: not NULL, got: %p", (void *)data->rwlock);

    reader = SDL_CreateThread(ReadLockTwice, "reader", data);
    writer = SDL_CreateThread(WriteLockOnce, "writer", data);
    SDLTest_AssertCheck(reader != NULL && writer != NULL, "Check that both threads were created");

    end = SDL_GetTicks() + 10000;
    while ((num_finished = SDL_GetAtomicInt(&data->num_finished)) < 2 && SDL_GetTicks() < end) {
        SDL_Delay(1);
    }
    SDLTest_AssertCheck(num_finished == 2, "Check number of finished threads, expected: 2, got: %d", num_finished);
    if (num_finished < 2) {
        /* They wait for each other, and still use the data */
        SDL_DetachThread(reader);
        SDL_DetachThread(writer);
        return TEST_ABORTED;
    }

    SDL_WaitThread(reader, NULL);
    SDL_WaitThread(writer, NULL);
    SDLTest_AssertCheck(data->try_lock_succeeded, "Check that SDL_TryLockRWLockForReading() succeeded in the thread that has the lock");
    SDLTest_AssertCheck(!data->shared_with_writer, "Check that the writer waited until the lock was unlocked as often as it was locked");

    SDL_DestroyRWLock(data->rwlock);
    SDL_free(data);
    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Thread test cases */
static const SDLTest_TestCaseReference threadTestTLSDestroyedValue = {
    thread_tlsDestroyedValue, "thread_tlsDestroyedValue", "Look up a destroyed TLS value in a TLS destructor", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestTLSDestructorSetsValue = {
    thread_tlsDestructorSetsValue, "thread_tlsDestructorSetsValue", "Set TLS values in a TLS destructor", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestTLSDestructorSetsManyValues = {
    thread_tlsDestructorSetsManyValues, "thread_tlsDestructorSetsManyValues", "Set TLS values with new IDs in a TLS destructor", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestTLSDestructorUsesSDL = {
    thread_tlsDestructorUsesSDL, "thread_tlsDestructorUsesSDL", "Use the error message and the thread name in a TLS destructor", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestFirstErrorOutOfMemory = {
    thread_firstErrorOutOfMemory, "thread_firstErrorOutOfMemory", "Run out of memory in a thread without thread-local storage", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestCreateThreadOutOfMemory = {
    thread_createThreadOutOfMemory, "thread_createThreadOutOfMemory", "Call to SDL_CreateThread without enough memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference threadTestRWLockRecursiveRead = {
    thread_rwlockRecursiveRead, "thread_rwlockRecursiveRead", "Lock a rwlock for reading twice while a writer waits", TEST_ENABLED
};

/* Sequence of Thread test cases */
static const SDLTest_TestCaseReference *threadTests[] = {
    &threadTestTLSDestroyedValue,
    &threadTestTLSDestructorSetsValue,
    &threadTestTLSDestructorSetsManyValues,
    &threadTestTLSDestructorUsesSDL,
    &threadTestFirstErrorOutOfMemory,
    &threadTestCreateThreadOutOfMemory,
    &threadTestRWLockRecursiveRead,
    NULL
};

/* Thread test suite (global) */
SDLTest_TestSuiteReference threadTestSuite = {
    "Thread",
    NULL,
    threadTests,
    NULL
};
