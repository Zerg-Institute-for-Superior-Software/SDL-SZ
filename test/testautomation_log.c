/**
 * Log test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

static SDL_LogOutputFunction original_function;
static void *original_userdata;

static void SDLCALL TestLogOutput(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    int *message_count = (int *)userdata;
    ++(*message_count);
}

static void EnableTestLog(int *message_count)
{
    *message_count = 0;
    SDL_GetLogOutputFunction(&original_function, &original_userdata);
    SDL_SetLogOutputFunction(TestLogOutput, message_count);
}

static void DisableTestLog(void)
{
    SDL_SetLogOutputFunction(original_function, original_userdata);
}

/* Fixture */

/* Test case functions */

/**
 * Check SDL_HINT_LOGGING functionality
 */
static int SDLCALL log_testHint(void *arg)
{
    int count;

    SDL_SetHint(SDL_HINT_LOGGING, NULL);
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, NULL)");
    {
        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);
    }

    SDL_SetHint(SDL_HINT_LOGGING, "debug");
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, \"debug\")");
    {
        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_VERBOSE, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_VERBOSE, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);
    }

    SDL_SetHint(SDL_HINT_LOGGING, "system=debug");
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, \"system=debug\")");
    {
        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);
    }

    SDL_SetHint(SDL_HINT_LOGGING, "app=warn,system=debug,assert=quiet,*=info");
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, \"app=warn,system=debug,assert=quiet,*=info\")");
    {
        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_WARN, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_WARN, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_ASSERT, SDL_LOG_PRIORITY_CRITICAL, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_ASSERT, SDL_LOG_PRIORITY_CRITICAL, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_INFO, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_INFO, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

    }

    SDL_SetHint(SDL_HINT_LOGGING, "0=5,3=3,2=0,*=4");
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, \"0=5,3=3,2=1,*=4\")");
    {
        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_WARN, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_WARN, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_VERBOSE, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_ASSERT, SDL_LOG_PRIORITY_CRITICAL, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_ASSERT, SDL_LOG_PRIORITY_CRITICAL, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_INFO, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_INFO, \"test\")");
        SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

        EnableTestLog(&count);
        SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_DEBUG, "test");
        DisableTestLog();
        SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_PRIORITY_DEBUG, \"test\")");
        SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

    }

    return TEST_COMPLETED;
}

/**
 * Check that resetting SDL_HINT_LOGGING restores the default priorities
 */
static int SDLCALL log_testResetHint(void *arg)
{
    int count;

    SDL_SetHint(SDL_HINT_LOGGING, "critical");
    SDLTest_AssertPass("SDL_SetHint(SDL_HINT_LOGGING, \"critical\")");
    EnableTestLog(&count);
    SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, "test");
    DisableTestLog();
    SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, \"test\")");
    SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

    SDL_ResetHint(SDL_HINT_LOGGING);
    SDLTest_AssertPass("SDL_ResetHint(SDL_HINT_LOGGING)");
    EnableTestLog(&count);
    SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, "test");
    DisableTestLog();
    SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, \"test\")");
    SDLTest_AssertCheck(count == 1, "Check result value, expected: 1, got: %d", count);

    EnableTestLog(&count);
    SDL_LogMessage(SDL_LOG_CATEGORY_VIDEO, SDL_LOG_PRIORITY_WARN, "test");
    DisableTestLog();
    SDLTest_AssertPass("SDL_LogMessage(SDL_LOG_CATEGORY_VIDEO, SDL_LOG_PRIORITY_WARN, \"test\")");
    SDLTest_AssertCheck(count == 0, "Check result value, expected: 0, got: %d", count);

    return TEST_COMPLETED;
}

static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int calls;
    SDL_LogPriority lowest[SDL_LOG_CATEGORY_GPU + 1];
} logging_memory;

/* Uses the log like another thread could do it at this moment */
static void *SDLCALL LoggingMalloc(size_t size)
{
    if (SDL_GetCurrentThreadID() == logging_memory.thread) {
        int i;

        ++logging_memory.calls;
        for (i = 0; i < SDL_arraysize(logging_memory.lowest); ++i) {
            const SDL_LogPriority priority = SDL_GetLogPriority(i);
            if (priority < logging_memory.lowest[i]) {
                logging_memory.lowest[i] = priority;
            }
        }
        SDL_LogTrace(SDL_LOG_CATEGORY_APPLICATION, "test");
    }
    return logging_memory.malloc_func(size);
}

/**
 * Check that messages are still filtered while the priorities are reset
 */
static int SDLCALL log_testFilterDuringReset(void *arg)
{
    SDL_LogPriority expected[SDL_arraysize(logging_memory.lowest)];
    int i, messages;

    /* The priority of a custom category is allocated, so LoggingMalloc() is called in the middle of the reset */
    SDL_SetHint(SDL_HINT_LOGGING, "1000=debug");
    for (i = 0; i < SDL_arraysize(expected); ++i) {
        expected[i] = SDL_GetLogPriority(i);
        logging_memory.lowest[i] = expected[i];
    }
    logging_memory.calls = 0;
    logging_memory.thread = SDL_GetCurrentThreadID();

    EnableTestLog(&messages);
    SDL_GetMemoryFunctions(&logging_memory.malloc_func, &logging_memory.calloc_func, &logging_memory.realloc_func, &logging_memory.free_func);
    SDL_SetMemoryFunctions(LoggingMalloc, logging_memory.calloc_func, logging_memory.realloc_func, logging_memory.free_func);
    SDL_ResetLogPriorities();
    SDL_SetMemoryFunctions(logging_memory.malloc_func, logging_memory.calloc_func, logging_memory.realloc_func, logging_memory.free_func);
    DisableTestLog();
    SDL_SetHint(SDL_HINT_LOGGING, NULL);

    SDLTest_AssertCheck(logging_memory.calls > 0, "Check that memory was allocated during the reset, got: %d calls", logging_memory.calls);
    for (i = 0; i < SDL_arraysize(expected); ++i) {
        SDLTest_AssertCheck(logging_memory.lowest[i] == expected[i], "Check priority of category %d during the reset, expected: %d, got: %d",
                            i, (int)expected[i], (int)logging_memory.lowest[i]);
    }
    SDLTest_AssertCheck(messages == 0, "Check number of trace messages during the reset, expected: 0, got: %d", messages);

    return TEST_COMPLETED;
}

/**
 * Check that the default priorities are the same as with the hint that is documented for them
 */
static int SDLCALL log_testDebugInvocation(void *arg)
{
    static const struct
    {
        const char *debug_invocation;
        const char *hint;
    } defaults[] = {
        { NULL, "app=info,assert=warn,test=verbose,*=error" },
        { "0", "app=info,assert=warn,test=verbose,*=error" },
        { "1", "assert=warn,test=verbose,*=debug" }
    };
    static const int categories[] = {
        SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_CATEGORY_ERROR, SDL_LOG_CATEGORY_ASSERT, SDL_LOG_CATEGORY_SYSTEM,
        SDL_LOG_CATEGORY_AUDIO, SDL_LOG_CATEGORY_VIDEO, SDL_LOG_CATEGORY_RENDER, SDL_LOG_CATEGORY_INPUT,
        SDL_LOG_CATEGORY_TEST, SDL_LOG_CATEGORY_GPU, SDL_LOG_CATEGORY_CUSTOM, SDL_LOG_CATEGORY_CUSTOM + 5
    };
    SDL_Environment *env = SDL_GetEnvironment();
    const char *original = SDL_GetEnvironmentVariable(env, "DEBUG_INVOCATION");
    int i, j;

    for (i = 0; i < SDL_arraysize(defaults); ++i) {
        SDL_LogPriority expected[SDL_arraysize(categories)];

        SDL_UnsetEnvironmentVariable(env, "DEBUG_INVOCATION");
        SDL_SetHint(SDL_HINT_LOGGING, defaults[i].hint);
        for (j = 0; j < SDL_arraysize(categories); ++j) {
            expected[j] = SDL_GetLogPriority(categories[j]);
        }

        if (defaults[i].debug_invocation) {
            SDL_SetEnvironmentVariable(env, "DEBUG_INVOCATION", defaults[i].debug_invocation, true);
        }
        SDL_SetHint(SDL_HINT_LOGGING, NULL);
        SDL_ResetLogPriorities();
        for (j = 0; j < SDL_arraysize(categories); ++j) {
            const SDL_LogPriority actual = SDL_GetLogPriority(categories[j]);
            SDLTest_AssertCheck(actual == expected[j], "DEBUG_INVOCATION=%s: check priority of category %d, expected: %d, got: %d",
                                defaults[i].debug_invocation ? defaults[i].debug_invocation : "(unset)", categories[j], (int)expected[j], (int)actual);
        }
    }

    if (original) {
        SDL_SetEnvironmentVariable(env, "DEBUG_INVOCATION", original, true);
    } else {
        SDL_UnsetEnvironmentVariable(env, "DEBUG_INVOCATION");
    }
    SDL_ResetLogPriorities();

    return TEST_COMPLETED;
}

/**
 * Check that empty names in SDL_HINT_LOGGING are ignored
 */
static int SDLCALL log_testHintEmptyNames(void *arg)
{
    static const struct
    {
        const char *hint;
        const char *equivalent; /* the same without the empty names */
    } hints[] = {
        { "", NULL },
        { "app=", NULL },
        { "=debug", NULL },
        { "=", NULL },
        { "app=,system=debug", "system=debug" },
        { "system=debug,app=", "system=debug" },
        { "=debug,*=warn", "*=warn" },
        { "*=,app=warn", "app=warn" }
    };
    static const int categories[] = {
        SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_CATEGORY_ASSERT, SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_CATEGORY_TEST, SDL_LOG_CATEGORY_CUSTOM
    };
    SDL_LogPriority priority;
    int i, j;

    for (i = 0; i < SDL_arraysize(hints); ++i) {
        SDL_LogPriority expected[SDL_arraysize(categories)];
        SDL_LogPriority actual[SDL_arraysize(categories)];

        SDL_SetHint(SDL_HINT_LOGGING, hints[i].equivalent);
        for (j = 0; j < SDL_arraysize(categories); ++j) {
            expected[j] = SDL_GetLogPriority(categories[j]);
        }

        SDL_SetHint(SDL_HINT_LOGGING, hints[i].hint);
        for (j = 0; j < SDL_arraysize(categories); ++j) {
            actual[j] = SDL_GetLogPriority(categories[j]);
        }

        /* The messages of the checks must not be filtered */
        SDL_SetHint(SDL_HINT_LOGGING, NULL);
        for (j = 0; j < SDL_arraysize(categories); ++j) {
            SDLTest_AssertCheck(actual[j] == expected[j], "Hint \"%s\": check priority of category %d, expected: %d, got: %d",
                                hints[i].hint, categories[j], (int)expected[j], (int)actual[j]);
        }
    }

    SDL_SetHint(SDL_HINT_LOGGING, "quiet");
    priority = SDL_GetLogPriority(SDL_LOG_CATEGORY_APPLICATION);
    SDL_SetHint(SDL_HINT_LOGGING, NULL);
    SDLTest_AssertCheck(priority > SDL_LOG_PRIORITY_CRITICAL, "Hint \"quiet\": check that nothing is logged, priority is %d", (int)priority);

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Log test cases */
static const SDLTest_TestCaseReference logTestHint = {
    log_testHint, "log_testHint", "Check SDL_HINT_LOGGING functionality", TEST_ENABLED
};

static const SDLTest_TestCaseReference logTestResetHint = {
    log_testResetHint, "log_testResetHint", "Check that resetting SDL_HINT_LOGGING restores the default priorities", TEST_ENABLED
};

static const SDLTest_TestCaseReference logTestFilterDuringReset = {
    log_testFilterDuringReset, "log_testFilterDuringReset", "Check that messages are still filtered while the priorities are reset", TEST_ENABLED
};

static const SDLTest_TestCaseReference logTestDebugInvocation = {
    log_testDebugInvocation, "log_testDebugInvocation", "Check that the default priorities are the same as with the hint that is documented for them", TEST_ENABLED
};

static const SDLTest_TestCaseReference logTestHintEmptyNames = {
    log_testHintEmptyNames, "log_testHintEmptyNames", "Check that empty names in SDL_HINT_LOGGING are ignored", TEST_ENABLED
};

/* Sequence of Log test cases */
static const SDLTest_TestCaseReference *logTests[] = {
    &logTestHint, &logTestResetHint, &logTestFilterDuringReset, &logTestDebugInvocation, &logTestHintEmptyNames, NULL
};

/* Timer test suite (global) */
SDLTest_TestSuiteReference logTestSuite = {
    "Log",
    NULL,
    logTests,
    NULL
};
