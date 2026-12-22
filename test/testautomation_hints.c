/**
 * Hints test suite
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_memory.h"

static const char *HintsEnum[] = {
    SDL_HINT_FRAMEBUFFER_ACCELERATION,
    SDL_HINT_GAMECONTROLLERCONFIG,
    SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,
    SDL_HINT_MAC_CTRL_CLICK_EMULATE_RIGHT_CLICK,
    SDL_HINT_ORIENTATIONS,
    SDL_HINT_RENDER_DIRECT3D_THREADSAFE,
    SDL_HINT_RENDER_VSYNC,
    SDL_HINT_TIMER_RESOLUTION,
    SDL_HINT_VIDEO_ALLOW_SCREENSAVER,
    SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES,
    SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS,
    SDL_HINT_VIDEO_WIN_D3DCOMPILER,
    SDL_HINT_VIDEO_X11_XRANDR,
    SDL_HINT_XINPUT_ENABLED,
};
static const char *HintsVerbose[] = {
    "SDL_FRAMEBUFFER_ACCELERATION",
    "SDL_GAMECONTROLLERCONFIG",
    "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS",
    "SDL_MAC_CTRL_CLICK_EMULATE_RIGHT_CLICK",
    "SDL_ORIENTATIONS",
    "SDL_RENDER_DIRECT3D_THREADSAFE",
    "SDL_RENDER_VSYNC",
    "SDL_TIMER_RESOLUTION",
    "SDL_VIDEO_ALLOW_SCREENSAVER",
    "SDL_VIDEO_MAC_FULLSCREEN_SPACES",
    "SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS",
    "SDL_VIDEO_WIN_D3DCOMPILER",
    "SDL_VIDEO_X11_XRANDR",
    "SDL_XINPUT_ENABLED"
};

SDL_COMPILE_TIME_ASSERT(HintsEnum, SDL_arraysize(HintsEnum) == SDL_arraysize(HintsVerbose));

static const int numHintsEnum = SDL_arraysize(HintsEnum);

/* Test case functions */

/**
 * Call to SDL_GetHint
 */
static int SDLCALL hints_getHint(void *arg)
{
    const char *result1;
    const char *result2;
    int i;

    for (i = 0; i < numHintsEnum; i++) {
        result1 = SDL_GetHint(HintsEnum[i]);
        SDLTest_AssertPass("Call to SDL_GetHint(%s) - using define definition", (char *)HintsEnum[i]);
        result2 = SDL_GetHint(HintsVerbose[i]);
        SDLTest_AssertPass("Call to SDL_GetHint(%s) - using string definition", (char *)HintsVerbose[i]);
        SDLTest_AssertCheck(
            (result1 == NULL && result2 == NULL) || (SDL_strcmp(result1, result2) == 0),
            "Verify returned values are equal; got: result1='%s' result2='%s",
            (result1 == NULL) ? "null" : result1,
            (result2 == NULL) ? "null" : result2);
    }

    return TEST_COMPLETED;
}

typedef struct {
    char *name;
    char *value;
    char *oldValue;
} HintCallbackContext;

static void SDLCALL hints_testHintChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    HintCallbackContext *context = userdata;

    context->name = name ? SDL_strdup(name) : NULL;
    context->value = hint ? SDL_strdup(hint) : NULL;
    context->oldValue = oldValue ? SDL_strdup(oldValue) : NULL;
}

/**
 * Call to SDL_SetHint
 */
static int SDLCALL hints_setHint(void *arg)
{
    const char *testHint = "SDL_AUTOMATED_TEST_HINT";
    const char *originalValue;
    char *value;
    const char *testValue;
    HintCallbackContext callback_data;
    bool result;
    int i, j;

    /* Create random values to set */
    value = SDLTest_RandomAsciiStringOfSize(10);

    for (i = 0; i < numHintsEnum; i++) {
        /* Capture current value */
        originalValue = SDL_GetHint(HintsEnum[i]);
        SDLTest_AssertPass("Call to SDL_GetHint(%s)", HintsEnum[i]);

        /* Copy the original value, since it will be freed when we set it again */
        originalValue = originalValue ? SDL_strdup(originalValue) : NULL;

        /* Set value (twice) */
        for (j = 1; j <= 2; j++) {
            result = SDL_SetHint(HintsEnum[i], value);
            SDLTest_AssertPass("Call to SDL_SetHint(%s, %s) (iteration %i)", HintsEnum[i], value, j);
            SDLTest_AssertCheck(
                result == true || result == false,
                "Verify valid result was returned, got: %i",
                (int)result);
            testValue = SDL_GetHint(HintsEnum[i]);
            SDLTest_AssertPass("Call to SDL_GetHint(%s) - using string definition", HintsVerbose[i]);
            SDLTest_AssertCheck(
                (SDL_strcmp(value, testValue) == 0),
                "Verify returned value equals set value; got: testValue='%s' value='%s",
                (testValue == NULL) ? "null" : testValue,
                value);
        }

        /* Reset original value */
        result = SDL_SetHint(HintsEnum[i], originalValue);
        SDLTest_AssertPass("Call to SDL_SetHint(%s, originalValue)", HintsEnum[i]);
        SDLTest_AssertCheck(
            result == true || result == false,
            "Verify valid result was returned, got: %i",
            (int)result);
        SDL_free((void *)originalValue);
    }

    SDL_free(value);

    /* Set default value in environment */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), testHint, "original", 1);

    SDLTest_AssertPass("Call to SDL_GetHint() after saving and restoring hint");
    originalValue = SDL_GetHint(testHint);
    value = (originalValue == NULL) ? NULL : SDL_strdup(originalValue);
    result = SDL_SetHint(testHint, "temp");
    SDLTest_AssertCheck(!result, "SDL_SetHint(\"%s\", \"temp\") should return false", testHint);
    result = SDL_SetHint(testHint, value);
    SDLTest_AssertCheck(!result, "SDL_SetHint(\"%s\", \"%s\" should return false", testHint, value);
    SDL_free(value);
    testValue = SDL_GetHint(testHint);
    SDLTest_AssertCheck(
        testValue && SDL_strcmp(testValue, "original") == 0,
        "testValue = %s, expected \"original\"",
        testValue);

    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(NULL, SDL_HINT_DEFAULT)");
    result = SDL_SetHintWithPriority(testHint, NULL, SDL_HINT_DEFAULT);
    SDLTest_AssertCheck(!result, "SDL_SetHintWithPriority(\"%s\", NULL, SDL_HINT_DEFAULT) should return false", testHint);
    testValue = SDL_GetHint(testHint);
    SDLTest_AssertCheck(
        testValue && SDL_strcmp(testValue, "original") == 0,
        "testValue = %s, expected \"original\"",
        testValue);

    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(\"temp\", SDL_HINT_OVERRIDE)");
    result = SDL_SetHintWithPriority(testHint, "temp", SDL_HINT_OVERRIDE);
    SDLTest_AssertCheck(result, "SDL_SetHintWithPriority(\"%s\", \"temp\", SDL_HINT_OVERRIDE) should return true", testHint);
    testValue = SDL_GetHint(testHint);
    SDLTest_AssertCheck(
        testValue && SDL_strcmp(testValue, "temp") == 0,
        "testValue = %s, expected \"temp\"",
        testValue);

    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(NULL, SDL_HINT_OVERRIDE)");
    result = SDL_SetHintWithPriority(testHint, NULL, SDL_HINT_OVERRIDE);
    SDLTest_AssertCheck(result, "SDL_SetHintWithPriority(\"%s\", NULL, SDL_HINT_OVERRIDE) should return true", testHint);
    testValue = SDL_GetHint(testHint);
    SDLTest_AssertCheck(
        testValue == NULL,
        "testValue = %s, expected NULL",
        testValue);

    SDLTest_AssertPass("Call to SDL_ResetHint()");
    SDL_ResetHint(testHint);
    testValue = SDL_GetHint(testHint);
    SDLTest_AssertCheck(
        testValue && SDL_strcmp(testValue, "original") == 0,
        "testValue = %s, expected \"original\"",
        testValue);

    /* Make sure callback functionality works past a reset */
    SDL_zero(callback_data);
    SDLTest_AssertPass("Call to SDL_AddHintCallback()");
    SDL_AddHintCallback(testHint, hints_testHintChanged, &callback_data);
    SDLTest_AssertCheck(
        callback_data.name && SDL_strcmp(callback_data.name, testHint) == 0,
        "callback_data.name = \"%s\", expected \"%s\"",
        callback_data.name, testHint);
    SDLTest_AssertCheck(
        callback_data.value && SDL_strcmp(callback_data.value, "original") == 0,
        "callback_data.value = \"%s\", expected \"%s\"",
        callback_data.value, "original");
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);

    SDLTest_AssertPass("Call to SDL_ResetHint(), using callback");
    SDL_ResetHint(testHint);
    SDLTest_AssertCheck(
        callback_data.value && SDL_strcmp(callback_data.value, "original") == 0,
        "callbackValue = %s, expected \"original\"",
        callback_data.value);
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);

    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(\"temp\", SDL_HINT_OVERRIDE), using callback after reset");
    result = SDL_SetHintWithPriority(testHint, "temp", SDL_HINT_OVERRIDE);
    SDLTest_AssertCheck(result, "SDL_SetHintWithPriority(\"%s\", \"temp\", SDL_HINT_OVERRIDE) should return true", testHint);
    SDLTest_AssertCheck(
        callback_data.value && SDL_strcmp(callback_data.value, "temp") == 0,
        "callbackValue = %s, expected \"temp\"",
        callback_data.value);
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);

    SDLTest_AssertPass("Call to SDL_ResetHint(), after clearing callback");
    SDL_RemoveHintCallback(testHint, hints_testHintChanged, &callback_data);
    SDL_ResetHint(testHint);
    SDLTest_AssertCheck(
        !callback_data.value,
        "callbackValue = %s, expected \"(null)\"",
        callback_data.value);
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);

    /* Make sure callback functionality work with hint renamed in sdl3 */
    SDLTest_AssertPass("Call to SDL_AddHintCallback()");
    SDL_AddHintCallback(SDL_HINT_WINDOW_ALLOW_TOPMOST, hints_testHintChanged, &callback_data);
    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(\"temp\", SDL_HINT_OVERRIDE), using callback");
    SDLTest_AssertCheck(callback_data.name && SDL_strcmp(callback_data.name, SDL_HINT_WINDOW_ALLOW_TOPMOST) == 0, "callback was called with name \"%s\" (expected \"%s\")", callback_data.name, SDL_HINT_WINDOW_ALLOW_TOPMOST);
    SDLTest_AssertCheck(!callback_data.value, "callback was called with null value, was %s", callback_data.value);
    SDLTest_AssertCheck(!callback_data.oldValue, "callback was called with null oldvalue, was %s", callback_data.oldValue);
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);
    result = SDL_SetHintWithPriority(SDL_HINT_WINDOW_ALLOW_TOPMOST, "temp", SDL_HINT_OVERRIDE);
    SDLTest_AssertCheck(result, "SDL_SetHintWithPriority(\"%s\", \"temp\", SDL_HINT_OVERRIDE) should return true", testHint);
    SDLTest_AssertCheck(
        callback_data.name && SDL_strcmp(callback_data.name, SDL_HINT_WINDOW_ALLOW_TOPMOST) == 0,
        "callback_data.name = \"%s\", expected \"%s\"",
        callback_data.name, SDL_HINT_WINDOW_ALLOW_TOPMOST);
    SDLTest_AssertCheck(
        callback_data.value && SDL_strcmp(callback_data.value, "temp") == 0,
        "callback_data.value = \"%s\", expected \"%s\"",
        callback_data.value, "temp");
    SDL_free(callback_data.name);
    SDL_free(callback_data.value);
    SDL_free(callback_data.oldValue);
    SDL_zero(callback_data);
    SDL_ResetHint(testHint);

    return TEST_COMPLETED;
}

/**
 * Check that SDL_GetHint() returns the new value in a callback
 */
typedef struct {
    int calls;
    char newValue[16];
    char currentValue[16];
} HintQueryContext;

static void SDLCALL hints_testHintQueried(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    HintQueryContext *context = (HintQueryContext *)userdata;
    const char *value = SDL_GetHint(name);

    ++context->calls;
    SDL_strlcpy(context->newValue, hint ? hint : "NULL", sizeof(context->newValue));
    SDL_strlcpy(context->currentValue, value ? value : "NULL", sizeof(context->currentValue));
}

static void hints_checkQuery(HintQueryContext *context, const char *expected)
{
    SDLTest_AssertCheck(context->calls == 1, "Callback was called %d times, expected 1", context->calls);
    SDLTest_AssertCheck(SDL_strcmp(context->newValue, expected) == 0,
        "Callback was called with \"%s\", expected \"%s\"", context->newValue, expected);
    SDLTest_AssertCheck(SDL_strcmp(context->currentValue, expected) == 0,
        "SDL_GetHint() returned \"%s\" in the callback, expected \"%s\"", context->currentValue, expected);
    SDL_zerop(context);
}

static int SDLCALL hints_testCallbackGetHint(void *arg)
{
    const char *testHint = "SDL_AUTOMATED_TEST_QUERY_HINT";
    HintQueryContext context;

    SDL_zero(context);
    SDL_AddHintCallback(testHint, hints_testHintQueried, &context);
    SDLTest_AssertPass("Call to SDL_AddHintCallback()");
    hints_checkQuery(&context, "NULL");

    SDL_SetHint(testHint, "value");
    SDLTest_AssertPass("Call to SDL_SetHint(\"value\")");
    hints_checkQuery(&context, "value");

    SDL_ResetHint(testHint);
    SDLTest_AssertPass("Call to SDL_ResetHint()");
    hints_checkQuery(&context, "NULL");

    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), testHint, "environment", true);
    SDL_SetHintWithPriority(testHint, "override", SDL_HINT_OVERRIDE);
    SDLTest_AssertPass("Call to SDL_SetHintWithPriority(\"override\", SDL_HINT_OVERRIDE) with an environment variable");
    hints_checkQuery(&context, "override");

    SDL_ResetHint(testHint);
    SDLTest_AssertPass("Call to SDL_ResetHint() with an environment variable");
    hints_checkQuery(&context, "environment");

    SDL_RemoveHintCallback(testHint, hints_testHintQueried, &context);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), testHint);

    return TEST_COMPLETED;
}

/**
 * Check that a callback can remove any callback of the hint
 */
typedef struct HintWatcher {
    int calls;
    const char *trigger; /* the value that this watcher reacts to */
    struct HintWatcher *remove;
    const char *set;
} HintWatcher;

static void SDLCALL hints_testHintWatched(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    HintWatcher *watcher = (HintWatcher *)userdata;

    ++watcher->calls;
    if (hint && watcher->trigger && SDL_strcmp(hint, watcher->trigger) == 0) {
        watcher->trigger = NULL;
        if (watcher->set) {
            SDL_SetHint(name, watcher->set);
        }
        if (watcher->remove) {
            SDL_RemoveHintCallback(name, hints_testHintWatched, watcher->remove);
        }
    }
}

static void hints_addWatchers(const char *name, HintWatcher *watchers, int count)
{
    int i;

    /* The newest one is called first */
    for (i = count - 1; i >= 0; --i) {
        SDL_AddHintCallback(name, hints_testHintWatched, &watchers[i]);
        watchers[i].calls = 0;
    }
}

static void hints_removeWatchers(const char *name, HintWatcher *watchers, int count)
{
    int i;

    for (i = 0; i < count; ++i) {
        SDL_RemoveHintCallback(name, hints_testHintWatched, &watchers[i]);
    }
}

static int SDLCALL hints_testRemoveCallbackFromCallback(void *arg)
{
    const char *testHint = "SDL_AUTOMATED_TEST_WATCHED_HINT";
    HintWatcher watchers[4];
    int i, removed;

    /* The first watcher removes each of the others and itself, all others have to be called */
    for (removed = 0; removed < SDL_arraysize(watchers); ++removed) {
        SDL_zeroa(watchers);
        SDL_SetHint(testHint, "initial");
        hints_addWatchers(testHint, watchers, SDL_arraysize(watchers));
        watchers[0].trigger = "changed";
        watchers[0].remove = &watchers[removed];

        SDL_SetHint(testHint, "changed");
        SDLTest_AssertPass("Call to SDL_SetHint(), the first callback removes callback %d", removed);
        for (i = 0; i < SDL_arraysize(watchers); ++i) {
            const int expected = (i == removed && i != 0) ? 0 : 1;
            SDLTest_AssertCheck(watchers[i].calls == expected,
                "Callback %d was called %d times, expected %d", i, watchers[i].calls, expected);
        }
        hints_removeWatchers(testHint, watchers, SDL_arraysize(watchers));
    }

    /* The same for the last change in a reset, which is to the value of the environment variable */
    SDL_zeroa(watchers);
    SDL_SetHint(testHint, "initial");
    hints_addWatchers(testHint, watchers, SDL_arraysize(watchers));
    watchers[0].trigger = "environment";
    watchers[0].remove = &watchers[1];
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), testHint, "environment", true);
    SDL_ResetHint(testHint);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), testHint);
    SDLTest_AssertPass("Call to SDL_ResetHint(), the first callback removes callback 1");
    for (i = 0; i < SDL_arraysize(watchers); ++i) {
        const int expected = (i == 1) ? 0 : 1;
        SDLTest_AssertCheck(watchers[i].calls == expected,
            "Callback %d was called %d times, expected %d", i, watchers[i].calls, expected);
    }
    hints_removeWatchers(testHint, watchers, SDL_arraysize(watchers));

    /* The first watcher sets the hint again, and the last one removes the second one during the inner change */
    SDL_zeroa(watchers);
    SDL_SetHint(testHint, "initial");
    hints_addWatchers(testHint, watchers, SDL_arraysize(watchers));
    watchers[0].trigger = "outer";
    watchers[0].set = "inner";
    watchers[3].trigger = "inner";
    watchers[3].remove = &watchers[1];
    SDL_SetHint(testHint, "outer");
    SDLTest_AssertPass("Call to SDL_SetHint(), callback 1 is removed during a nested call");
    for (i = 0; i < SDL_arraysize(watchers); ++i) {
        const int expected = (i == 1) ? 1 : 2;
        SDLTest_AssertCheck(watchers[i].calls == expected,
            "Callback %d was called %d times, expected %d", i, watchers[i].calls, expected);
    }
    hints_removeWatchers(testHint, watchers, SDL_arraysize(watchers));
    SDL_ResetHint(testHint);

    return TEST_COMPLETED;
}

/**
 * Check that a callback is not registered if SDL_AddHintCallback() runs out of memory
 */
static void SDLCALL hints_countCalls(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    int *calls = (int *)userdata;
    ++*calls;
}

static int SDLCALL hints_testAddCallbackOutOfMemory(void *arg)
{
    char testHint[64];
    const char *value;
    bool result, failed;
    int calls, expected;
    int i = 0;

    /* Make sure that the storage for hints exists */
    SDL_SetHint("SDL_AUTOMATED_TEST_HINT", NULL);

    do {
        SDL_snprintf(testHint, sizeof(testHint), "SDL_AUTOMATED_TEST_ADD_CALLBACK_HINT_%d", i);
        calls = 0;
        FailAllocation(i);
        result = SDL_AddHintCallback(testHint, hints_countCalls, &calls);
        failed = RestoreAllocations();
        SDLTest_AssertPass("Call to SDL_AddHintCallback(), allocation %d %s", i, failed ? "fails" : "is not reached");
        SDLTest_AssertCheck(result == !failed, "Verify result, got %d, expected %d", result, !failed);
        expected = result ? 1 : 0;
        SDLTest_AssertCheck(calls == expected, "Callback was called %d times, expected %d", calls, expected);

        result = SDL_SetHint(testHint, "value");
        SDLTest_AssertPass("Call to SDL_SetHint()");
        SDLTest_AssertCheck(result, "Verify result, got %d, expected 1", result);
        value = SDL_GetHint(testHint);
        SDLTest_AssertCheck(value && SDL_strcmp(value, "value") == 0, "Verify hint, got \"%s\", expected \"value\"", value);
        expected *= 2;
        SDLTest_AssertCheck(calls == expected, "Callback was called %d times, expected %d", calls, expected);

        SDL_RemoveHintCallback(testHint, hints_countCalls, &calls);
        SDL_ResetHint(testHint);
        ++i;
    } while (failed);
    SDLTest_AssertCheck(i > 1, "Verify that an allocation failed");

    return TEST_COMPLETED;
}

/**
 * Check that a hint keeps its value if SDL_SetHint() runs out of memory
 */
static int SDLCALL hints_testSetHintOutOfMemory(void *arg)
{
    const char *testHint = "SDL_AUTOMATED_TEST_CHANGED_HINT";
    const char *newHint = "SDL_AUTOMATED_TEST_NEW_HINT";
    const char *value, *expected;
    bool result, failed;
    int calls;
    int i = 0;

    /* Change an existing hint */
    SDL_AddHintCallback(testHint, hints_countCalls, &calls);
    do {
        SDL_SetHint(testHint, "old");
        calls = 0;
        FailAllocation(i);
        result = SDL_SetHint(testHint, "new");
        failed = RestoreAllocations();
        SDLTest_AssertPass("Call to SDL_SetHint() for an existing hint, allocation %d %s", i, failed ? "fails" : "is not reached");
        SDLTest_AssertCheck(result == !failed, "Verify result, got %d, expected %d", result, !failed);
        value = SDL_GetHint(testHint);
        expected = result ? "new" : "old";
        SDLTest_AssertCheck(value && SDL_strcmp(value, expected) == 0,
            "Verify hint, got \"%s\", expected \"%s\"", value, expected);
        SDLTest_AssertCheck(calls == (result ? 1 : 0),
            "Callback was called %d times, expected %d", calls, result ? 1 : 0);
        ++i;
    } while (failed);
    SDLTest_AssertCheck(i > 1, "Verify that an allocation failed");
    SDL_RemoveHintCallback(testHint, hints_countCalls, &calls);
    SDL_ResetHint(testHint);

    /* Add a new hint */
    i = 0;
    do {
        FailAllocation(i);
        result = SDL_SetHint(newHint, "new");
        failed = RestoreAllocations();
        SDLTest_AssertPass("Call to SDL_SetHint() for a new hint, allocation %d %s", i, failed ? "fails" : "is not reached");
        SDLTest_AssertCheck(result == !failed, "Verify result, got %d, expected %d", result, !failed);
        value = SDL_GetHint(newHint);
        if (result) {
            SDLTest_AssertCheck(value && SDL_strcmp(value, "new") == 0,
                "Verify hint, got \"%s\", expected \"new\"", value);
        } else {
            SDLTest_AssertCheck(!value, "Verify hint, got \"%s\", expected NULL", value);
        }
        ++i;
    } while (failed);
    SDLTest_AssertCheck(i > 1, "Verify that an allocation failed");
    SDL_ResetHint(newHint);

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Hints test cases */
static const SDLTest_TestCaseReference hintsGetHint = {
    hints_getHint, "hints_getHint", "Call to SDL_GetHint", TEST_ENABLED
};

static const SDLTest_TestCaseReference hintsSetHint = {
    hints_setHint, "hints_setHint", "Call to SDL_SetHint", TEST_ENABLED
};

static const SDLTest_TestCaseReference hintsTestCallbackGetHint = {
    hints_testCallbackGetHint, "hints_testCallbackGetHint", "Call to SDL_GetHint from a callback", TEST_ENABLED
};

static const SDLTest_TestCaseReference hintsTestRemoveCallbackFromCallback = {
    hints_testRemoveCallbackFromCallback, "hints_testRemoveCallbackFromCallback", "Call to SDL_RemoveHintCallback from a callback", TEST_ENABLED
};

static const SDLTest_TestCaseReference hintsTestAddCallbackOutOfMemory = {
    hints_testAddCallbackOutOfMemory, "hints_testAddCallbackOutOfMemory", "Call to SDL_AddHintCallback without enough memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference hintsTestSetHintOutOfMemory = {
    hints_testSetHintOutOfMemory, "hints_testSetHintOutOfMemory", "Call to SDL_SetHint without enough memory", TEST_ENABLED
};

/* Sequence of Hints test cases */
static const SDLTest_TestCaseReference *hintsTests[] = {
    &hintsGetHint,
    &hintsSetHint,
    &hintsTestCallbackGetHint,
    &hintsTestRemoveCallbackFromCallback,
    &hintsTestAddCallbackOutOfMemory,
    &hintsTestSetHintOutOfMemory,
    NULL
};

/* Hints test suite (global) */
SDLTest_TestSuiteReference hintsTestSuite = {
    "Hints",
    NULL,
    hintsTests,
    NULL
};
