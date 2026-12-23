/**
 * Original code: automated SDL platform test written by Edgar Simo "bobbens"
 * Extended and updated by aschiffler at ferzkopp dot net
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

/* ================= Test Case Implementation ================== */

/* Helper functions */

/**
 * Compare sizes of types.
 *
 * @note Watcom C flags these as Warning 201: "Unreachable code" if you just
 *  compare them directly, so we push it through a function to keep the
 *  compiler quiet.  --ryan.
 */
static int compareSizeOfType(size_t sizeoftype, size_t hardcodetype)
{
    return sizeoftype != hardcodetype;
}

/* Test case functions */

/**
 * Tests type sizes.
 */
static int SDLCALL platform_testTypes(void *arg)
{
    int ret;

    ret = compareSizeOfType(sizeof(Uint8), 1);
    SDLTest_AssertCheck(ret == 0, "sizeof(Uint8) = %u, expected  1", (unsigned int)sizeof(Uint8));

    ret = compareSizeOfType(sizeof(Uint16), 2);
    SDLTest_AssertCheck(ret == 0, "sizeof(Uint16) = %u, expected 2", (unsigned int)sizeof(Uint16));

    ret = compareSizeOfType(sizeof(Uint32), 4);
    SDLTest_AssertCheck(ret == 0, "sizeof(Uint32) = %u, expected 4", (unsigned int)sizeof(Uint32));

    ret = compareSizeOfType(sizeof(Uint64), 8);
    SDLTest_AssertCheck(ret == 0, "sizeof(Uint64) = %u, expected 8", (unsigned int)sizeof(Uint64));

    return TEST_COMPLETED;
}

/**
 * Tests platform endianness and SDL_SwapXY functions.
 */
static int SDLCALL platform_testEndianessAndSwap(void *arg)
{
    int real_byteorder;
    int real_floatwordorder = 0;
    Uint16 value = 0x1234;
    Uint16 value16 = 0xCDAB;
    Uint16 swapped16 = 0xABCD;
    Uint32 value32 = 0xEFBEADDE;
    Uint32 swapped32 = 0xDEADBEEF;

    union
    {
        double d;
        Uint32 ui32[2];
    } value_double;

    Uint64 value64, swapped64;
    value64 = 0xEFBEADDE;
    value64 <<= 32;
    value64 |= 0xCDAB3412;
    swapped64 = 0x1234ABCD;
    swapped64 <<= 32;
    swapped64 |= 0xDEADBEEF;
    value_double.d = 3.141593;

    if ((*((char *)&value) >> 4) == 0x1) {
        real_byteorder = SDL_BIG_ENDIAN;
    } else {
        real_byteorder = SDL_LIL_ENDIAN;
    }

    /* Test endianness. */
    SDLTest_AssertCheck(real_byteorder == SDL_BYTEORDER,
                        "Machine detected as %s endian, appears to be %s endian.",
                        (SDL_BYTEORDER == SDL_LIL_ENDIAN) ? "little" : "big",
                        (real_byteorder == SDL_LIL_ENDIAN) ? "little" : "big");

    if (value_double.ui32[0] == 0x82c2bd7f && value_double.ui32[1] == 0x400921fb) {
        real_floatwordorder = SDL_LIL_ENDIAN;
    } else if (value_double.ui32[0] == 0x400921fb && value_double.ui32[1] == 0x82c2bd7f) {
        real_floatwordorder = SDL_BIG_ENDIAN;
    }

    /* Test endianness. */
    SDLTest_AssertCheck(real_floatwordorder == SDL_FLOATWORDORDER,
                        "Machine detected as having %s endian float word order, appears to be %s endian.",
                        (SDL_FLOATWORDORDER == SDL_LIL_ENDIAN) ? "little" : "big",
                        (real_floatwordorder == SDL_LIL_ENDIAN) ? "little" : (real_floatwordorder == SDL_BIG_ENDIAN) ? "big"
                                                                                                                     : "unknown");

    /* Test 16 swap. */
    SDLTest_AssertCheck(SDL_Swap16(value16) == swapped16,
                        "SDL_Swap16(): 16 bit swapped: 0x%X => 0x%X",
                        value16, SDL_Swap16(value16));

    /* Test 32 swap. */
    SDLTest_AssertCheck(SDL_Swap32(value32) == swapped32,
                        "SDL_Swap32(): 32 bit swapped: 0x%" SDL_PRIX32 " => 0x%" SDL_PRIX32,
                        value32, SDL_Swap32(value32));

    /* Test 64 swap. */
    SDLTest_AssertCheck(SDL_Swap64(value64) == swapped64,
                        "SDL_Swap64(): 64 bit swapped: 0x%" SDL_PRIX64 " => 0x%" SDL_PRIX64,
                        value64, SDL_Swap64(value64));

    return TEST_COMPLETED;
}

/**
 * Tests SDL_GetXYZ() functions
 * \sa SDL_GetPlatform
 * \sa SDL_GetNumLogicalCPUCores
 * \sa SDL_GetRevision
 * \sa SDL_GetCPUCacheLineSize
 */
static int SDLCALL platform_testGetFunctions(void *arg)
{
    const char *platform;
    const char *revision;
    int ret;
    size_t len;

    platform = SDL_GetPlatform();
    SDLTest_AssertPass("SDL_GetPlatform()");
    SDLTest_AssertCheck(platform != NULL, "SDL_GetPlatform() != NULL");
    if (platform != NULL) {
        len = SDL_strlen(platform);
        SDLTest_AssertCheck(len > 0,
                            "SDL_GetPlatform(): expected non-empty platform, was platform: '%s', len: %i",
                            platform,
                            (int)len);
    }

    ret = SDL_GetNumLogicalCPUCores();
    SDLTest_AssertPass("SDL_GetNumLogicalCPUCores()");
    SDLTest_AssertCheck(ret > 0,
                        "SDL_GetNumLogicalCPUCores(): expected count > 0, was: %i",
                        ret);

    ret = SDL_GetCPUCacheLineSize();
    SDLTest_AssertPass("SDL_GetCPUCacheLineSize()");
    SDLTest_AssertCheck(ret >= 0,
                        "SDL_GetCPUCacheLineSize(): expected size >= 0, was: %i",
                        ret);

    revision = SDL_GetRevision();
    SDLTest_AssertPass("SDL_GetRevision()");
    SDLTest_AssertCheck(revision != NULL, "SDL_GetRevision() != NULL");

    return TEST_COMPLETED;
}

/**
 * Tests SDL_HasXYZ() functions
 * \sa SDL_HasAltiVec
 * \sa SDL_HasMMX
 * \sa SDL_HasSSE
 * \sa SDL_HasSSE2
 * \sa SDL_HasSSE3
 * \sa SDL_HasSSE41
 * \sa SDL_HasSSE42
 * \sa SDL_HasAVX
 */
static int SDLCALL platform_testHasFunctions(void *arg)
{
    /* TODO: independently determine and compare values as well */

    SDL_HasAltiVec();
    SDLTest_AssertPass("SDL_HasAltiVec()");

    SDL_HasMMX();
    SDLTest_AssertPass("SDL_HasMMX()");

    SDL_HasSSE();
    SDLTest_AssertPass("SDL_HasSSE()");

    SDL_HasSSE2();
    SDLTest_AssertPass("SDL_HasSSE2()");

    SDL_HasSSE3();
    SDLTest_AssertPass("SDL_HasSSE3()");

    SDL_HasSSE41();
    SDLTest_AssertPass("SDL_HasSSE41()");

    SDL_HasSSE42();
    SDLTest_AssertPass("SDL_HasSSE42()");

    SDL_HasAVX();
    SDLTest_AssertPass("SDL_HasAVX()");

    return TEST_COMPLETED;
}

/**
 * Tests SDL_GetVersion
 * \sa SDL_GetVersion
 */
static int SDLCALL platform_testGetVersion(void *arg)
{
    int linked = SDL_GetVersion();
    SDLTest_AssertCheck(linked >= SDL_VERSION,
                        "SDL_GetVersion(): returned version %d (>= %d)",
                        linked,
                        SDL_VERSION);

    return TEST_COMPLETED;
}

/**
 * Tests default SDL_Init
 */
static int SDLCALL platform_testDefaultInit(void *arg)
{
    bool ret;
    int subsystem;

    subsystem = SDL_WasInit(0);
    SDLTest_AssertCheck(subsystem != 0,
                        "SDL_WasInit(0): returned %i, expected != 0",
                        subsystem);

    ret = SDL_Init(0);
    SDLTest_AssertCheck(ret == true,
                        "SDL_Init(0): returned %i, expected true, error: %s",
                        ret,
                        SDL_GetError());

    return TEST_COMPLETED;
}

/**
 * Tests SDL_Get/Set/ClearError
 * \sa SDL_GetError
 * \sa SDL_SetError
 * \sa SDL_ClearError
 */
static int SDLCALL platform_testGetSetClearError(void *arg)
{
    int result;
    const char *testError = "Testing";
    const char *lastError;
    size_t len;

    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    lastError = SDL_GetError();
    SDLTest_AssertPass("SDL_GetError()");
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == 0,
                            "SDL_GetError(): no message expected, len: %i", (int)len);
    }

    result = SDL_SetError("%s", testError);
    SDLTest_AssertPass("SDL_SetError()");
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);
    lastError = SDL_GetError();
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == SDL_strlen(testError),
                            "SDL_GetError(): expected message len %i, was len: %i",
                            (int)SDL_strlen(testError),
                            (int)len);
        SDLTest_AssertCheck(SDL_strcmp(lastError, testError) == 0,
                            "SDL_GetError(): expected message %s, was message: %s",
                            testError,
                            lastError);
    }

    /* Clean up */
    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    return TEST_COMPLETED;
}

/**
 * Tests SDL_SetError with empty input
 * \sa SDL_SetError
 */
static int SDLCALL platform_testSetErrorEmptyInput(void *arg)
{
    int result;
    const char *testError = "";
    const char *lastError;
    size_t len;

    result = SDL_SetError("%s", testError);
    SDLTest_AssertPass("SDL_SetError()");
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);
    lastError = SDL_GetError();
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == SDL_strlen(testError),
                            "SDL_GetError(): expected message len %i, was len: %i",
                            (int)SDL_strlen(testError),
                            (int)len);
        SDLTest_AssertCheck(SDL_strcmp(lastError, testError) == 0,
                            "SDL_GetError(): expected message '%s', was message: '%s'",
                            testError,
                            lastError);
    }

    /* Clean up */
    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    return TEST_COMPLETED;
}

#ifdef HAVE_WFORMAT_OVERFLOW
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-overflow"
#endif

/**
 * Tests SDL_SetError with invalid input
 * \sa SDL_SetError
 */
static int SDLCALL platform_testSetErrorInvalidInput(void *arg)
{
    int result;
    const char *invalidError = "";
    const char *probeError = "Testing";
    const char *lastError;
    size_t len;

    /* Reset */
    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    /* Check for no-op */
    result = SDL_SetError("%s", invalidError);
    SDLTest_AssertPass("SDL_SetError()");
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);
    lastError = SDL_GetError();
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == 0 || SDL_strcmp(lastError, "(null)") == 0,
                            "SDL_GetError(): expected message len 0, was len: %i",
                            (int)len);
    }

    /* Set */
    result = SDL_SetError("%s", probeError);
    SDLTest_AssertPass("SDL_SetError('%s')", probeError);
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);

    /* Check for no-op */
    result = SDL_SetError("%s", invalidError);
    SDLTest_AssertPass("SDL_SetError(NULL)");
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);
    lastError = SDL_GetError();
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == 0 || SDL_strcmp(lastError, "(null)") == 0,
                            "SDL_GetError(): expected message len 0, was len: %i",
                            (int)len);
    }

    /* Reset */
    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    /* Set and check */
    result = SDL_SetError("%s", probeError);
    SDLTest_AssertPass("SDL_SetError()");
    SDLTest_AssertCheck(result == false, "SDL_SetError: expected false, got: %i", result);
    lastError = SDL_GetError();
    SDLTest_AssertCheck(lastError != NULL,
                        "SDL_GetError() != NULL");
    if (lastError != NULL) {
        len = SDL_strlen(lastError);
        SDLTest_AssertCheck(len == SDL_strlen(probeError),
                            "SDL_GetError(): expected message len %i, was len: %i",
                            (int)SDL_strlen(probeError),
                            (int)len);
        SDLTest_AssertCheck(SDL_strcmp(lastError, probeError) == 0,
                            "SDL_GetError(): expected message '%s', was message: '%s'",
                            probeError,
                            lastError);
    }

    /* Clean up */
    SDL_ClearError();
    SDLTest_AssertPass("SDL_ClearError()");

    return TEST_COMPLETED;
}

#ifdef HAVE_WFORMAT_OVERFLOW
#pragma GCC diagnostic pop
#endif

/**
 * Tests SDL_GetPowerInfo
 * \sa SDL_GetPowerInfo
 */
static int SDLCALL platform_testGetPowerInfo(void *arg)
{
    SDL_PowerState state;
    SDL_PowerState stateAgain;
    int secs;
    int secsAgain;
    int pct;
    int pctAgain;

    state = SDL_GetPowerInfo(&secs, &pct);
    SDLTest_AssertPass("SDL_GetPowerInfo()");
    SDLTest_AssertCheck(
        state == SDL_POWERSTATE_UNKNOWN ||
            state == SDL_POWERSTATE_ON_BATTERY ||
            state == SDL_POWERSTATE_NO_BATTERY ||
            state == SDL_POWERSTATE_CHARGING ||
            state == SDL_POWERSTATE_CHARGED,
        "SDL_GetPowerInfo(): state %i is one of the expected values",
        (int)state);

    if (state == SDL_POWERSTATE_ON_BATTERY) {
        SDLTest_AssertCheck(
            secs >= 0,
            "SDL_GetPowerInfo(): on battery, secs >= 0, was: %i",
            secs);
        SDLTest_AssertCheck(
            (pct >= 0) && (pct <= 100),
            "SDL_GetPowerInfo(): on battery, pct=[0,100], was: %i",
            pct);
    }

    if (state == SDL_POWERSTATE_UNKNOWN ||
        state == SDL_POWERSTATE_NO_BATTERY) {
        SDLTest_AssertCheck(
            secs == -1,
            "SDL_GetPowerInfo(): no battery, secs == -1, was: %i",
            secs);
        SDLTest_AssertCheck(
            pct == -1,
            "SDL_GetPowerInfo(): no battery, pct == -1, was: %i",
            pct);
    }

    /* Partial return value variations */
    stateAgain = SDL_GetPowerInfo(&secsAgain, NULL);
    SDLTest_AssertCheck(
        state == stateAgain,
        "State %i returned when only 'secs' requested",
        stateAgain);
    SDLTest_AssertCheck(
        secs == secsAgain,
        "Value %i matches when only 'secs' requested",
        secsAgain);
    stateAgain = SDL_GetPowerInfo(NULL, &pctAgain);
    SDLTest_AssertCheck(
        state == stateAgain,
        "State %i returned when only 'pct' requested",
        stateAgain);
    SDLTest_AssertCheck(
        pct == pctAgain,
        "Value %i matches when only 'pct' requested",
        pctAgain);
    stateAgain = SDL_GetPowerInfo(NULL, NULL);
    SDLTest_AssertCheck(
        state == stateAgain,
        "State %i returned when no value requested",
        stateAgain);

    return TEST_COMPLETED;
}

/**
 * Sets SDL_HINT_PREFERRED_LOCALES and compares the result of SDL_GetPreferredLocales() with
 * a list in which the entries are separated by '|'.
 */
static void checkPreferredLocales(const char *hint, const char *expected, int expected_count)
{
    char text[512] = "";
    int count = -1;
    int entries = 0;
    SDL_Locale **locales;

    SDL_SetHintWithPriority(SDL_HINT_PREFERRED_LOCALES, hint, SDL_HINT_OVERRIDE);
    locales = SDL_GetPreferredLocales(&count);
    SDLTest_AssertPass("Call to SDL_GetPreferredLocales() with the hint '%s'", hint);

    while (locales && locales[entries]) {
        const SDL_Locale *locale = locales[entries++];
        SDL_strlcat(text, (entries > 1) ? "|" : "", sizeof(text));
        SDL_strlcat(text, locale->language ? locale->language : "(NULL)", sizeof(text));
        if (locale->country) {
            SDL_strlcat(text, "_", sizeof(text));
            SDL_strlcat(text, locale->country, sizeof(text));
        }
    }
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check locales, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(entries == expected_count, "Check number of entries before NULL, expected: %d, got: %d", expected_count, entries);
    SDLTest_AssertCheck(count == expected_count, "Check count, expected: %d, got: %d", expected_count, count);
    SDLTest_AssertCheck((locales != NULL) == (expected_count > 0), "Check that there is only a list if it has entries, got: %p", (void *)locales);
    SDL_free(locales);
}

/**
 * Tests SDL_GetPreferredLocales with empty entries in the hint
 */
static int SDLCALL platform_testPreferredLocalesEmptyEntries(void *arg)
{
    checkPreferredLocales("en_GB,jp,es_PT", "en_GB|jp|es_PT", 3);
    checkPreferredLocales(" en_GB , jp ", "en_GB|jp", 2);
    checkPreferredLocales("en_GB,", "en_GB", 1);
    checkPreferredLocales("en_GB, ", "en_GB", 1);
    checkPreferredLocales("en_GB,,de_DE", "en_GB|de_DE", 2);
    checkPreferredLocales("en, ,fr", "en|fr", 2);
    checkPreferredLocales(",en_GB", "en_GB", 1);
    checkPreferredLocales(" ,, en_GB,jp ,,", "en_GB|jp", 2);
    checkPreferredLocales("", "", 0);
    checkPreferredLocales(",", "", 0);
    checkPreferredLocales(" , ,", "", 0);
    SDL_ResetHint(SDL_HINT_PREFERRED_LOCALES);

    return TEST_COMPLETED;
}

/**
 * Tests SDL_GetPreferredLocales with a long list in the hint
 */
static int SDLCALL platform_testPreferredLocalesLongList(void *arg)
{
    checkPreferredLocales("en_GB,de_DE,fr_FR,es_ES,it_IT,pt_BR,nl_NL,sv_SE,da_DK,nb_NO,fi_FI,pl_PL,cs_CZ,hu_HU,ro_RO,"
                          "el_GR,tr_TR,ru_RU,uk_UA,bg_BG,hr_HR,ast_ES,haw_US,ja_JP,ko_KR,zh_CN,eo",
                          "en_GB|de_DE|fr_FR|es_ES|it_IT|pt_BR|nl_NL|sv_SE|da_DK|nb_NO|fi_FI|pl_PL|cs_CZ|hu_HU|ro_RO|"
                          "el_GR|tr_TR|ru_RU|uk_UA|bg_BG|hr_HR|ast_ES|haw_US|ja_JP|ko_KR|zh_CN|eo",
                          27);
    SDL_ResetHint(SDL_HINT_PREFERRED_LOCALES);

    return TEST_COMPLETED;
}

/**
 * Tests SDL_EncodeURL with every byte and with UTF-8 text
 *
 * \sa SDL_EncodeURL
 */
static int SDLCALL platform_testEncodeURL(void *arg)
{
    static const char unreserved[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789=._~";
    static const char hex_digits[] = "0123456789ABCDEF";
    static const struct
    {
        const char *text;
        const char *no_encode_chars;
        const char *expected;
    } url_tests[] = {
        { "", NULL, "" },
        { "hello world", NULL, "hello%20world" },
        { "/a b/c", "/", "/a%20b/c" },
        { "M\xC3\xBCller", NULL, "M%C3%BCller" },                       /* U+00FC */
        { "\xE6\x97\xA5\xE6\x9C\xAC", NULL, "%E6%97%A5%E6%9C%AC" },     /* U+65E5 U+672C */
        { "\xF0\x9F\x98\x80", NULL, "%F0%9F%98%80" },                   /* U+1F600 */
        { "\xC3\xBC/\xC3\xA9", "/\xBC", "%C3\xBC/%C3%A9" }
    };
    char *encoded;
    int i;

    for (i = 1; i < 256; ++i) {
        const char text[2] = { (char)i, '\0' };
        char expected[4] = { (char)i, '\0', '\0', '\0' };

        if (!SDL_strchr(unreserved, i)) {
            expected[0] = '%';
            expected[1] = hex_digits[i / 16];
            expected[2] = hex_digits[i % 16];
        }
        encoded = SDL_EncodeURL(text, NULL);
        SDLTest_AssertCheck(encoded && SDL_strcmp(encoded, expected) == 0, "Encode byte 0x%02x, expected: '%s', got: '%s'", (unsigned int)i, expected, encoded);
        SDL_free(encoded);
    }

    for (i = 0; i < SDL_arraysize(url_tests); ++i) {
        encoded = SDL_EncodeURL(url_tests[i].text, url_tests[i].no_encode_chars);
        SDLTest_AssertCheck(encoded && SDL_strcmp(encoded, url_tests[i].expected) == 0, "Encode '%s', expected: '%s', got: '%s'", url_tests[i].text, url_tests[i].expected, encoded);
        SDL_free(encoded);
    }

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Platform test cases */
static const SDLTest_TestCaseReference platformTest1 = {
    platform_testTypes, "platform_testTypes", "Tests predefined types", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest2 = {
    platform_testEndianessAndSwap, "platform_testEndianessAndSwap", "Tests endianness and swap functions", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest3 = {
    platform_testGetFunctions, "platform_testGetFunctions", "Tests various SDL_GetXYZ functions", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest4 = {
    platform_testHasFunctions, "platform_testHasFunctions", "Tests various SDL_HasXYZ functions", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest5 = {
    platform_testGetVersion, "platform_testGetVersion", "Tests SDL_GetVersion function", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest6 = {
    platform_testDefaultInit, "platform_testDefaultInit", "Tests default SDL_Init", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest7 = {
    platform_testGetSetClearError, "platform_testGetSetClearError", "Tests SDL_Get/Set/ClearError", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest8 = {
    platform_testSetErrorEmptyInput, "platform_testSetErrorEmptyInput", "Tests SDL_SetError with empty input", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest9 = {
    platform_testSetErrorInvalidInput, "platform_testSetErrorInvalidInput", "Tests SDL_SetError with invalid input", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest10 = {
    platform_testGetPowerInfo, "platform_testGetPowerInfo", "Tests SDL_GetPowerInfo function", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest11 = {
    platform_testPreferredLocalesEmptyEntries, "platform_testPreferredLocalesEmptyEntries", "Tests SDL_GetPreferredLocales with empty entries in the hint", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest12 = {
    platform_testPreferredLocalesLongList, "platform_testPreferredLocalesLongList", "Tests SDL_GetPreferredLocales with a long list in the hint", TEST_ENABLED
};

static const SDLTest_TestCaseReference platformTest13 = {
    platform_testEncodeURL, "platform_testEncodeURL", "Tests SDL_EncodeURL with every byte and with UTF-8 text", TEST_ENABLED
};

/* Sequence of Platform test cases */
static const SDLTest_TestCaseReference *platformTests[] = {
    &platformTest1,
    &platformTest2,
    &platformTest3,
    &platformTest4,
    &platformTest5,
    &platformTest6,
    &platformTest7,
    &platformTest8,
    &platformTest9,
    &platformTest10,
    &platformTest11,
    &platformTest12,
    &platformTest13,
    NULL
};

/* Platform test suite (global) */
SDLTest_TestSuiteReference platformTestSuite = {
    "Platform",
    NULL,
    platformTests,
    NULL
};
