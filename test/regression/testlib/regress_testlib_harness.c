/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs of the SDL_test harness. testautomation runs in this harness itself, so these are separate. */

#include "SDL_internal.h"

#include <SDL3/SDL_test.h>

#include "test/SDL_test_harness.c"

#include "regression.h"

/* An allocator that puts guard values around each block */

#define GUARD_COUNT 8
#define GUARD_VALUE 2

typedef struct
{
    size_t size;
    size_t padding;
    int guard[GUARD_COUNT];
} BlockHeader;

static int damaged_blocks;

static void *SDLCALL GuardedMalloc(size_t size)
{
    BlockHeader *header = (BlockHeader *)malloc(sizeof(BlockHeader) + size + sizeof(header->guard));
    Uint8 *mem;
    int i;

    if (!header) {
        return NULL;
    }
    header->size = size;
    for (i = 0; i < GUARD_COUNT; ++i) {
        header->guard[i] = GUARD_VALUE;
    }
    mem = (Uint8 *)(header + 1);
    memset(mem, 0x55, size);
    memcpy(mem + size, header->guard, sizeof(header->guard));
    return mem;
}

static void SDLCALL GuardedFree(void *mem)
{
    if (mem) {
        BlockHeader *header = (BlockHeader *)mem - 1;
        int i;

        for (i = 0; i < GUARD_COUNT; ++i) {
            if (header->guard[i] != GUARD_VALUE) {
                ++damaged_blocks;
                break;
            }
        }
        if (memcmp((Uint8 *)mem + header->size, header->guard, sizeof(header->guard)) != 0) {
            ++damaged_blocks;
        }
        free(header);
    }
}

static void *SDLCALL GuardedCalloc(size_t nmemb, size_t size)
{
    void *mem = GuardedMalloc(nmemb * size);
    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void *SDLCALL GuardedRealloc(void *mem, size_t size)
{
    void *new_mem = GuardedMalloc(size);
    if (new_mem && mem) {
        const BlockHeader *header = (BlockHeader *)mem - 1;
        memcpy(new_mem, mem, SDL_min(size, header->size));
        GuardedFree(mem);
    }
    return new_mem;
}

/* The test suites */

static int first_runs, second_runs, wrong_runs;

static int SDLCALL FirstTest(void *arg)
{
    ++first_runs;
    SDLTest_AssertPass("First test");
    return TEST_COMPLETED;
}

static int SDLCALL SecondTest(void *arg)
{
    ++second_runs;
    SDLTest_AssertPass("Second test");
    return TEST_COMPLETED;
}

static int SDLCALL WrongTest(void *arg)
{
    ++wrong_runs;
    SDLTest_AssertPass("Test that isn't in the list");
    return TEST_COMPLETED;
}

static const SDLTest_TestCaseReference first_test = { FirstTest, "first", "", TEST_ENABLED };
static const SDLTest_TestCaseReference second_test = { SecondTest, "second", "", TEST_ENABLED };
static const SDLTest_TestCaseReference wrong_test = { WrongTest, "wrong", "", TEST_ENABLED };

static const SDLTest_TestCaseReference *good_tests[] = { &first_test, &second_test, NULL };
static const SDLTest_TestCaseReference *wrong_tests[] = { &wrong_test, NULL };
static const SDLTest_TestCaseReference *no_tests[] = { NULL };

static SDLTest_TestSuiteReference good_suite = { "good_suite", NULL, good_tests, NULL };
static SDLTest_TestSuiteReference wrong_suite = { "wrong_suite", NULL, wrong_tests, NULL };
static SDLTest_TestSuiteReference empty_suite = { "empty_suite", NULL, no_tests, NULL };

/* Runs the suites like a program with this command line */
static int RunSuites(SDLTest_TestSuiteReference **suites, char **argv)
{
    SDLTest_CommonState *state;
    SDLTest_TestSuiteRunner *runner;
    int argc = 0;
    int result;

    while (argv[argc]) {
        ++argc;
    }
    state = SDLTest_CommonCreateState(argv, 0);
    REQUIRE(state != NULL);
    runner = SDLTest_CreateTestSuiteRunner(state, suites);
    REQUIRE(runner != NULL);
    REQUIRE(SDLTest_CommonDefaultArgs(state, argc, argv));

    result = SDLTest_ExecuteTestSuiteRunner(runner);

    SDLTest_DestroyTestSuiteRunner(runner);
    SDLTest_CommonDestroyState(state);
    return result;
}

static void RunInRandomOrder(SDLTest_TestSuiteReference **suites)
{
    static char *seeds[] = { "1", "2", "3", "4", "5", "6", "7", "8" };
    size_t i;

    for (i = 0; i < SDL_arraysize(seeds); ++i) {
        char *argv[] = { "harness", "--random-order", "--seed", seeds[i], NULL };

        first_runs = second_runs = wrong_runs = damaged_blocks = 0;
        CHECK_INT(RunSuites(suites, argv), 0);
        CHECK_INT(first_runs, 1);
        CHECK_INT(second_runs, 1);
        CHECK_INT(wrong_runs, 0);
        CHECK_INT(damaged_blocks, 0);
    }
}

/* The suite behind the end of the list has the index that a read outside of the allocated array gives */
static SDLTest_TestSuiteReference *one_suite[] = { &good_suite, NULL, &wrong_suite };
SDL_COMPILE_TIME_ASSERT(guard, GUARD_VALUE == SDL_arraysize(one_suite) - 1);

static void random_order_of_one_suite(void)
{
    RunInRandomOrder(one_suite);
}

static void random_order_of_empty_suite(void)
{
    SDLTest_TestSuiteReference *suites[] = { &empty_suite, &good_suite, &empty_suite, NULL };
    RunInRandomOrder(suites);
}

static SDLTest_ArgumentParser *GetLastArgumentParser(SDLTest_CommonState *state)
{
    SDLTest_ArgumentParser *argparser = state->argparser;

    while (argparser->next) {
        argparser = argparser->next;
    }
    return argparser;
}

/* The arguments of a runner are available from its creation to its destruction */
static void destroy_runner(void)
{
    SDLTest_TestSuiteReference *suites[] = { &good_suite, NULL };
    char *argv[] = { "harness", "--random-order", NULL };
    SDLTest_CommonState *state;
    SDLTest_TestSuiteRunner *first, *second;
    SDLTest_ArgumentParser *own_last, *second_last;

    state = SDLTest_CommonCreateState(argv, 0);
    REQUIRE(state != NULL);
    own_last = GetLastArgumentParser(state);
    CHECK_INT(SDLTest_CommonArg(state, 1), 0);

    first = SDLTest_CreateTestSuiteRunner(state, suites);
    REQUIRE(first != NULL);
    CHECK_INT(SDLTest_CommonArg(state, 1), 1);
    second = SDLTest_CreateTestSuiteRunner(state, suites);
    REQUIRE(second != NULL);
    second_last = GetLastArgumentParser(state);

    /* The other runner is still there after the first one is gone */
    SDLTest_DestroyTestSuiteRunner(first);
    CHECK(own_last->next == second_last);
    if (own_last->next == second_last) {
        CHECK_INT(SDLTest_CommonArg(state, 1), 1);
    }

    SDLTest_DestroyTestSuiteRunner(second);
    CHECK(own_last->next == NULL);
    if (own_last->next == NULL) {
        CHECK_INT(SDLTest_CommonArg(state, 1), 0);
        SDLTest_CommonLogUsage(state, argv[0], NULL);
    }

    SDLTest_CommonDestroyState(state);
}

static const RegressionCase cases[] = {
    { "random_order_of_one_suite", random_order_of_one_suite },
    { "random_order_of_empty_suite", random_order_of_empty_suite },
    { "destroy_runner", destroy_runner },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* This must be done before SDL allocates anything */
    SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree);

    return RunRegressionCases(argc, argv, cases);
}
