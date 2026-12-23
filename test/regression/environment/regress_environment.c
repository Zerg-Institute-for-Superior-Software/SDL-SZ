/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Two threads that are the first ones to use the environment of the process. One of them is
   interrupted while it creates the environment. Also an environment that is created while
   memory runs out. */

#include "SDL_internal.h"

static SDL_HashTable *CreateHashTableAndRunHook(int estimated_capacity, bool threadsafe, SDL_HashCallback hash,
                                                SDL_HashKeyMatchCallback keymatch, SDL_HashDestroyCallback destroy, void *userdata);
static void DestroyCountedHashTable(SDL_HashTable *table);

#define SDL_CreateHashTable  CreateHashTableAndRunHook
#define SDL_DestroyHashTable DestroyCountedHashTable
#include "../../../src/stdlib/SDL_getenv.c"
#undef SDL_CreateHashTable
#undef SDL_DestroyHashTable

#include "../regression.h"
#include "../checkedmemory.h"
#include "../../testautomation_memory.h"

#define TIMEOUT_MS 10000

static SDL_ThreadID interrupted_thread;
static SDL_Semaphore *interrupted;
static SDL_Semaphore *other_done;
static SDL_Environment *other_env;
static SDL_AtomicInt num_tables;  /* every environment has one */

static SDL_HashTable *CreateHashTableAndRunHook(int estimated_capacity, bool threadsafe, SDL_HashCallback hash,
                                                SDL_HashKeyMatchCallback keymatch, SDL_HashDestroyCallback destroy, void *userdata)
{
    if (SDL_GetCurrentThreadID() == interrupted_thread) {
        interrupted_thread = 0;
        SDL_SignalSemaphore(interrupted);
        /* It's fine if the other thread waits for this one */
        if (SDL_WaitSemaphoreTimeout(other_done, 100)) {
            SDL_SignalSemaphore(other_done);
        }
    }
    SDL_AddAtomicInt(&num_tables, 1);
    return SDL_CreateHashTable(estimated_capacity, threadsafe, hash, keymatch, destroy, userdata);
}

static void DestroyCountedHashTable(SDL_HashTable *table)
{
    SDL_AddAtomicInt(&num_tables, -1);
    SDL_DestroyHashTable(table);
}

static int SDLCALL UseEnvironment(void *data)
{
    if (SDL_WaitSemaphoreTimeout(interrupted, TIMEOUT_MS)) {
        other_env = SDL_GetEnvironment();
        CHECK(SDL_SetEnvironmentVariable(other_env, "REGRESSION_OTHER_THREAD", "1", true));
        SDL_SignalSemaphore(other_done);
    }
    return 0;
}

static void created_by_two_threads(void)
{
    SDL_Environment *env;
    SDL_Thread *thread;

    interrupted = SDL_CreateSemaphore(0);
    other_done = SDL_CreateSemaphore(0);
    other_env = NULL;
    thread = SDL_CreateThread(UseEnvironment, "environment", NULL);
    REQUIRE(interrupted && other_done && thread);

    /* This was already created for SDL_CreateThread(), unlike for the threads of other libraries */
    SDL_QuitEnvironment();
    CHECK_INT(SDL_GetAtomicInt(&num_tables), 0);

    interrupted_thread = SDL_GetCurrentThreadID();
    env = SDL_GetEnvironment();
    REQUIRE(env != NULL);
    REQUIRE(interrupted_thread == 0);
    CHECK(SDL_SetEnvironmentVariable(env, "REGRESSION_THIS_THREAD", "1", true));

    REQUIRE(SDL_WaitSemaphoreTimeout(other_done, TIMEOUT_MS));
    SDL_WaitThread(thread, NULL);
    SDL_DestroySemaphore(interrupted);
    SDL_DestroySemaphore(other_done);

    CHECK(other_env == env);
    CHECK(SDL_GetEnvironment() == env);
    CHECK(SDL_GetEnvironmentVariable(SDL_GetEnvironment(), "REGRESSION_THIS_THREAD") != NULL);
    CHECK(SDL_GetEnvironmentVariable(SDL_GetEnvironment(), "REGRESSION_OTHER_THREAD") != NULL);
    CHECK(SDL_GetEnvironmentVariable(SDL_GetEnvironment(), "REGRESSION_NO_THREAD") == NULL);

    /* Nothing is left of an environment that was not needed */
    CHECK_INT(SDL_GetAtomicInt(&num_tables), 1);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_tables), 0);
}

static void create_out_of_memory(void)
{
    bool failed = true;
    int num_blocks;
    int i;

    REQUIRE(InstallCheckedMemory());
    /* Enough variables for a table that has to grow, even if the test runs in an empty environment */
    for (i = 0; i < 20; ++i) {
        char name[32];

        SDL_snprintf(name, sizeof(name), "SDL_TEST_VARIABLE_%d", i);
        REQUIRE(SDL_setenv_unsafe(name, "1", 1) == 0);
    }
    SDL_OutOfMemory(); /* The memory for errors is kept */
    num_blocks = GetNumCheckedBlocks();

    for (i = 0; failed; ++i) {
        SDL_Environment *env;

        FailAllocation(i);
        env = SDL_CreateEnvironment(true);
        failed = RestoreAllocations();
        CHECK(env || failed);
        SDL_DestroyEnvironment(env);
        CHECK_INT(GetNumCheckedBlocks(), num_blocks);
        num_blocks = GetNumCheckedBlocks();
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "created_by_two_threads", created_by_two_threads },
    { "create_out_of_memory", create_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
