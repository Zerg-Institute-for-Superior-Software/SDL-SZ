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

/* Count the timers of the harness */

static int active_timers;

static SDL_TimerID AddCountedTimer(Uint32 interval, SDL_TimerCallback callback, void *userdata)
{
    const SDL_TimerID timerID = SDL_AddTimer(interval, callback, userdata);
    if (timerID) {
        ++active_timers;
    }
    return timerID;
}

static bool RemoveCountedTimer(SDL_TimerID timerID)
{
    const bool result = SDL_RemoveTimer(timerID);
    if (result) {
        --active_timers;
    }
    return result;
}

#undef SDL_AddTimer
#undef SDL_RemoveTimer
#define SDL_AddTimer    AddCountedTimer
#define SDL_RemoveTimer RemoveCountedTimer

#include "test/SDL_test_harness.c"

#include "../../testautomation_memory.h"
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
static SDL_AtomicInt num_blocks;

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
    SDL_AddAtomicInt(&num_blocks, 1);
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
        SDL_AddAtomicInt(&num_blocks, -1);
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

/* A test that has the listed results, one per iteration */

static const int *planned_result;
static int timers_during_test;
static char log_text[16 * 1024];

static void SDLCALL PlannedSetUp(void **arg)
{
    if (*planned_result == TEST_RESULT_SETUP_FAILURE) {
        SDLTest_AssertCheck(false, "Planned failure of the setup");
        ++planned_result;
    }
}

static int SDLCALL PlannedTest(void *arg)
{
    timers_during_test = active_timers;

    switch (*planned_result++) {
    case TEST_RESULT_PASSED:
        SDLTest_AssertPass("Planned success");
        break;
    case TEST_RESULT_FAILED:
        SDLTest_AssertCheck(false, "Planned failure");
        break;
    default:
        break;
    }
    return TEST_COMPLETED;
}

static const SDLTest_TestCaseReference planned_test = { PlannedTest, "planned", "", TEST_ENABLED };
static const SDLTest_TestCaseReference *planned_tests[] = { &planned_test, NULL };
static SDLTest_TestSuiteReference planned_suite = { "planned_suite", PlannedSetUp, planned_tests, NULL };

static void SDLCALL AppendToLogText(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    SDL_strlcat(log_text, message, sizeof(log_text));
    SDL_strlcat(log_text, "\n", sizeof(log_text));
}

/* Runs the planned test and returns the log */
static const char *RunIterations(const int *results, char *iterations, int expected_result)
{
    SDLTest_TestSuiteReference *suites[] = { &planned_suite, NULL };
    char *argv[] = { "harness", "--no-color", "--seed", "ABC", "--iterations", iterations, NULL };
    SDL_LogOutputFunction function;
    void *userdata;

    planned_result = results;
    log_text[0] = '\0';
    SDL_GetLogOutputFunction(&function, &userdata);
    SDL_SetLogOutputFunction(AppendToLogText, NULL);
    CHECK_INT(RunSuites(suites, argv), expected_result);
    SDL_SetLogOutputFunction(function, userdata);
    CHECK_INT(planned_result - results, SDL_atoi(iterations));
    return log_text;
}

static void final_result_of_iterations(void)
{
    static const int passed[] = { TEST_RESULT_PASSED, TEST_RESULT_PASSED };
    static const int failed[] = { TEST_RESULT_FAILED };
    static const int passed_failed[] = { TEST_RESULT_PASSED, TEST_RESULT_FAILED };
    static const int passed_failed_passed[] = { TEST_RESULT_PASSED, TEST_RESULT_FAILED, TEST_RESULT_PASSED };
    static const int failed_no_assert[] = { TEST_RESULT_FAILED, TEST_RESULT_NO_ASSERT };
    static const int no_assert_failed[] = { TEST_RESULT_NO_ASSERT, TEST_RESULT_FAILED };
    static const int no_assert_passed[] = { TEST_RESULT_NO_ASSERT, TEST_RESULT_PASSED };
    static const int passed_no_assert[] = { TEST_RESULT_PASSED, TEST_RESULT_NO_ASSERT };
    static const int setup_failure_passed[] = { TEST_RESULT_SETUP_FAILURE, TEST_RESULT_PASSED };
    static const int passed_setup_failure[] = { TEST_RESULT_PASSED, TEST_RESULT_SETUP_FAILURE };
    static const int setup_failure_failed[] = { TEST_RESULT_SETUP_FAILURE, TEST_RESULT_FAILED };
    static const struct
    {
        const int *results;
        char *iterations;
    } failures[] = {
        { failed, "1" },
        { passed_failed, "2" },
        { passed_failed_passed, "3" },
        { failed_no_assert, "2" },
        { no_assert_failed, "2" },
        { setup_failure_failed, "2" }
    };
    const char *test_passed = ">>> Test 'planned': Passed";
    const char *test_failed = ">>> Test 'planned': Failed";
    const char *test_no_assert = ">>> Test 'planned': No Asserts";
    const char *repro = "--seed ABC --filter planned";
    const char *log;
    size_t i;

    log = RunIterations(passed, "2", 0);
    CHECK(strstr(log, test_passed) != NULL);
    CHECK(strstr(log, test_failed) == NULL);
    CHECK(strstr(log, repro) == NULL);

    /* A test that failed once has failed, and there is one line about how to repeat it */
    for (i = 0; i < SDL_arraysize(failures); ++i) {
        printf("failure %d\n", (int)i);
        log = RunIterations(failures[i].results, failures[i].iterations, 1);
        CHECK(strstr(log, test_failed) != NULL);
        CHECK(strstr(log, test_passed) == NULL);
        log = strstr(log, repro);
        CHECK(log != NULL && strstr(log + 1, repro) == NULL);
    }

    log = RunIterations(no_assert_passed, "2", 1);
    CHECK(strstr(log, test_no_assert) != NULL);
    CHECK(strstr(log, test_passed) == NULL);
    log = RunIterations(passed_no_assert, "2", 1);
    CHECK(strstr(log, test_no_assert) != NULL);
    CHECK(strstr(log, test_passed) == NULL);

    log = RunIterations(setup_failure_passed, "2", 1);
    CHECK(strstr(log, test_passed) == NULL);
    log = RunIterations(passed_setup_failure, "2", 1);
    CHECK(strstr(log, test_passed) == NULL);
}

/* A run can't be successful if it was cut short, or if its only test failed */
static void out_of_memory(void)
{
    SDLTest_TestSuiteReference *suites[] = { &planned_suite, NULL };
    char *argv[] = { "harness", NULL };
    static const int failed[] = { TEST_RESULT_FAILED };
    bool reached = true;
    int i;

    for (i = 0; reached; ++i) {
        SDLTest_CommonState *state = SDLTest_CommonCreateState(argv, 0);
        SDLTest_TestSuiteRunner *runner;
        int result;

        REQUIRE(state != NULL);
        runner = SDLTest_CreateTestSuiteRunner(state, suites);
        REQUIRE(runner != NULL);

        planned_result = failed;
        FailAllocation(i);
        result = SDLTest_ExecuteTestSuiteRunner(runner);
        reached = RestoreAllocations();
        printf("allocation %d %s: result %d\n", i, reached ? "failed" : "was not made", result);
        CHECK(result != 0);

        SDLTest_DestroyTestSuiteRunner(runner);
        SDLTest_CommonDestroyState(state);
    }

    /* At least the lists of failed tests, suites and tests are allocated */
    CHECK(i > 3);
    CHECK_INT(planned_result - failed, 1);
}

/* Every test has its own timeout, which ends with the test */
static void timeout_after_failed_setup(void)
{
    static const int passed[] = { TEST_RESULT_PASSED, TEST_RESULT_PASSED };
    static const int setup_failure[] = { TEST_RESULT_SETUP_FAILURE };
    static const int setup_failure_passed[] = { TEST_RESULT_SETUP_FAILURE, TEST_RESULT_PASSED };

    RunIterations(passed, "2", 0);
    CHECK_INT(timers_during_test, 1);
    CHECK_INT(active_timers, 0);

    RunIterations(setup_failure, "1", 1);
    CHECK_INT(active_timers, 0);

    RunIterations(setup_failure_passed, "2", 1);
    CHECK_INT(timers_during_test, 1);
    CHECK_INT(active_timers, 0);
}

/* Returns the number of blocks that are left after these arguments were parsed */
static int CountBlocksLeftByArguments(SDLTest_TestSuiteReference **suites, char **argv, int argc)
{
    const int before = SDL_GetAtomicInt(&num_blocks);
    SDLTest_CommonState *state = SDLTest_CommonCreateState(argv, 0);
    SDLTest_TestSuiteRunner *runner;

    REQUIRE(state != NULL);
    runner = SDLTest_CreateTestSuiteRunner(state, suites);
    REQUIRE(runner != NULL);
    REQUIRE(SDLTest_CommonDefaultArgs(state, argc, argv));
    SDLTest_DestroyTestSuiteRunner(runner);
    SDLTest_CommonDestroyState(state);
    return SDL_GetAtomicInt(&num_blocks) - before;
}

/* If an argument is repeated, the last one counts */
static void repeated_arguments(void)
{
    SDLTest_TestSuiteReference *suites[] = { &good_suite, NULL };
    char *once[] = { "harness", "--seed", "1", "--filter", "first", NULL };
    char *two_seeds[] = { "harness", "--seed", "1", "--seed", "2", NULL };
    char *two_filters[] = { "harness", "--filter", "first", "--filter", "second", NULL };

    /* The first call may also initialize something that is kept */
    CountBlocksLeftByArguments(suites, once, 5);
    CHECK_INT(CountBlocksLeftByArguments(suites, once, 5), 0);
    CHECK_INT(CountBlocksLeftByArguments(suites, two_seeds, 5), 0);
    CHECK_INT(CountBlocksLeftByArguments(suites, two_filters, 5), 0);

    CHECK_INT(RunSuites(suites, two_filters), 0);
    CHECK_INT(first_runs, 0);
    CHECK_INT(second_runs, 1);
}

static const RegressionCase cases[] = {
    { "random_order_of_one_suite", random_order_of_one_suite },
    { "random_order_of_empty_suite", random_order_of_empty_suite },
    { "destroy_runner", destroy_runner },
    { "final_result_of_iterations", final_result_of_iterations },
    { "out_of_memory", out_of_memory },
    { "timeout_after_failed_setup", timeout_after_failed_setup },
    { "repeated_arguments", repeated_arguments },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* This must be done before SDL allocates anything */
    SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree);

    return RunRegressionCases(argc, argv, cases);
}
