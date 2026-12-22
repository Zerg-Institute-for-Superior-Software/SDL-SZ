/**
 * Thread test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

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

/* Sequence of Thread test cases */
static const SDLTest_TestCaseReference *threadTests[] = {
    &threadTestTLSDestroyedValue,
    &threadTestTLSDestructorSetsValue,
    &threadTestTLSDestructorSetsManyValues,
    &threadTestTLSDestructorUsesSDL,
    NULL
};

/* Thread test suite (global) */
SDLTest_TestSuiteReference threadTestSuite = {
    "Thread",
    NULL,
    threadTests,
    NULL
};
