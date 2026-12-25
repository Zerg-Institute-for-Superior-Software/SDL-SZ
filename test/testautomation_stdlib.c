/**
 * Standard C library routine test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_memory.h"

/* Test case functions */

/**
 * Call to SDL_strnlen
 */
static int SDLCALL stdlib_strnlen(void *arg)
{
    size_t result;
    char *text_result;
    const char *text = "food";
    const char *expected;

    result = SDL_strnlen(text, 6);
    SDLTest_AssertPass("Call to SDL_strndup(\"food\", 6)");
    SDLTest_AssertCheck(result == 4, "Check result value, expected: 4, got: %d", (int)result);

    result = SDL_strnlen(text, 3);
    SDLTest_AssertPass("Call to SDL_strndup(\"food\", 3)");
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", (int)result);

    text_result = SDL_strndup(text, 3);
    expected = "foo";
    SDLTest_AssertPass("Call to SDL_strndup(\"food\", 3)");
    SDLTest_AssertCheck(SDL_strcmp(text_result, expected) == 0, "Check text, expected: %s, got: %s", expected, text_result);
    SDL_free(text_result);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_strlcpy
 */
static int SDLCALL stdlib_strlcpy(void *arg)
{
    size_t result;
    char text[1024];
    const char *expected;

    result = SDL_strlcpy(text, "foo", sizeof(text));
    expected = "foo";
    SDLTest_AssertPass("Call to SDL_strlcpy(\"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), (int)result);

    result = SDL_strlcpy(text, "foo", 2);
    expected = "f";
    SDLTest_AssertPass("Call to SDL_strlcpy(\"foo\") with buffer size 2");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", (int)result);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_strstr
 */
static int SDLCALL stdlib_strstr(void *arg)
{
    char *result;
    const char *text = "abcdef";
    const char *expected;

    result = SDL_strstr(text, "");
    expected = text;
    SDLTest_AssertPass("Call to SDL_strstr(text, \"\")");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strstr(text, "abc");
    expected = text;
    SDLTest_AssertPass("Call to SDL_strstr(text, \"abc\")");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strstr(text, "bcd");
    expected = text+1;
    SDLTest_AssertPass("Call to SDL_strstr(text, \"bcd\")");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strstr(text, "xyz");
    expected = NULL;
    SDLTest_AssertPass("Call to SDL_strstr(text, \"xyz\")");
    SDLTest_AssertCheck(result == expected, "Check result, expected: (null), got: %s", result);

    result = SDL_strnstr(text, "", SDL_strlen(text));
    expected = text;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"\", SDL_strlen(text))");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strnstr(text, "abc", SDL_strlen(text));
    expected = text;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"abc\", SDL_strlen(text))");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strnstr(text, "bcd", SDL_strlen(text));
    expected = text+1;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"bcd\", SDL_strlen(text))");
    SDLTest_AssertCheck(result == expected, "Check result, expected: %s, got: %s", expected, result);

    result = SDL_strnstr(text, "bcd", 3);
    expected = NULL;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"bcd\", 3)");
    SDLTest_AssertCheck(result == expected, "Check result, expected: (null), got: %s", result);

    result = SDL_strnstr(text, "xyz", 3);
    expected = NULL;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"xyz\", 3)");
    SDLTest_AssertCheck(result == expected, "Check result, expected: (null), got: %s", result);

    result = SDL_strnstr(text, "xyz", SDL_strlen(text)*100000);
    expected = NULL;
    SDLTest_AssertPass("Call to SDL_strnstr(text, \"xyz\", SDL_strlen(text)*100000)");
    SDLTest_AssertCheck(result == expected, "Check result, expected: (null), got: %s", result);

    return TEST_COMPLETED;
}

#if defined(HAVE_WFORMAT) || defined(HAVE_WFORMAT_EXTRA_ARGS)
#pragma GCC diagnostic push
#ifdef HAVE_WFORMAT
#pragma GCC diagnostic ignored "-Wformat"
#endif
#ifdef HAVE_WFORMAT_EXTRA_ARGS
#pragma GCC diagnostic ignored "-Wformat-extra-args"
#endif
#endif

/**
 * Call to SDL_snprintf
 */
static int SDLCALL stdlib_snprintf(void *arg)
{
    int result;
    int predicted;
    char text[1024];
    const char *expected, *expected2, *expected3, *expected4, *expected5;
    size_t size;

    result = SDL_snprintf(text, sizeof(text), "%s", "foo");
    expected = "foo";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%s\", \"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);

    result = SDL_snprintf(text, sizeof(text), "%10sA", "foo");
    expected = "       fooA";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%10sA\", \"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);

    result = SDL_snprintf(text, sizeof(text), "%-10sA", "foo");
    expected = "foo       A";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%-10sA\", \"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);

    result = SDL_snprintf(text, sizeof(text), "%S", L"foo");
    expected = "foo";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%S\", \"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);

    result = SDL_snprintf(text, sizeof(text), "%ls", L"foo");
    expected = "foo";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%ls\", \"foo\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);

    result = SDL_snprintf(text, 2, "%s", "foo");
    expected = "f";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%s\", \"foo\") with buffer size 2");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    result = SDL_snprintf(NULL, 0, "%s", "foo");
    SDLTest_AssertPass("Call to SDL_snprintf(NULL, 0, \"%%s\", \"foo\")");
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    result = SDL_snprintf(text, 2, "%s\n", "foo");
    expected = "f";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%s\\n\", \"foo\") with buffer size 2");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == 4, "Check result value, expected: 4, got: %d", result);

    result = SDL_snprintf(text, sizeof(text), "%f", 0.0);
    predicted = SDL_snprintf(NULL, 0, "%f", 0.0);
    expected = "0.000000";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%f\", 0.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%f", 1.0);
    predicted = SDL_snprintf(NULL, 0, "%f", 1.0);
    expected = "1.000000";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%f\", 1.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%.f", 1.0);
    predicted = SDL_snprintf(NULL, 0, "%.f", 1.0);
    expected = "1";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%.f\", 1.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%#.f", 1.0);
    predicted = SDL_snprintf(NULL, 0, "%#.f", 1.0);
    expected = "1.";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%#.f\", 1.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%f", 1.0 + 1.0 / 3.0);
    predicted = SDL_snprintf(NULL, 0, "%f", 1.0 + 1.0 / 3.0);
    expected = "1.333333";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%+f", 1.0 + 1.0 / 3.0);
    predicted = SDL_snprintf(NULL, 0, "%+f", 1.0 + 1.0 / 3.0);
    expected = "+1.333333";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%+f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_snprintf(NULL, 0, "%.2f", 1.0 + 1.0 / 3.0);
    expected = "1.33";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: %s, got: %s", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%6.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_snprintf(NULL, 0, "%6.2f", 1.0 + 1.0 / 3.0);
    expected = "  1.33";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%6.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, sizeof(text), "%06.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_snprintf(NULL, 0, "%06.2f", 1.0 + 1.0 / 3.0);
    expected = "001.33";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%06.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_snprintf(text, 5, "%06.2f", 1.0 + 1.0 / 3.0);
    expected = "001.";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%06.2f\", 1.0 + 1.0 / 3.0) with buffer size 5");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == 6, "Check result value, expected: 6, got: %d", result);

    result = SDL_snprintf(text, sizeof(text), "%06.0f", ((double)SDL_MAX_SINT64) * 1.5);
    predicted = SDL_snprintf(NULL, 0, "%06.0f", ((double)SDL_MAX_SINT64) * 1.5);
    expected = "13835058055282163712";
    SDLTest_AssertPass("Call to SDL_snprintf(\"%%06.2f\", SDL_MAX_SINT64 * 1.5)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(text), "Check result value, expected: %d, got: %d", (int)SDL_strlen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    {
        static struct
        {
            int precision;
            float value;
            const char *expected_f;
            const char *expected_g;
        } f_and_g_test_cases[] = {
            { 6, 100.0f, "100.000000", "100" },
            { 6, -100.0f, "-100.000000", "-100" },
            { 6, 100.75f, "100.750000", "100.75" },
            { 6, -100.75f, "-100.750000", "-100.75" },
            { 6, ((100 * 60 * 1000) / 1001) / 100.0f, "59.939999", "59.94" },
            { 6, -((100 * 60 * 1000) / 1001) / 100.0f, "-59.939999", "-59.94" },
            { 6, ((100 * 120 * 1000) / 1001) / 100.0f, "119.879997", "119.88" },
            { 6, -((100 * 120 * 1000) / 1001) / 100.0f, "-119.879997", "-119.88" },
            { 6, 0.9999999f, "1.000000", "1" },
            { 6, -0.9999999f, "-1.000000", "-1" },
            { 5, 9.999999f, "10.00000", "10" },
            { 5, -9.999999f, "-10.00000", "-10" },
        };
        int i;

        for (i = 0; i < SDL_arraysize(f_and_g_test_cases); ++i) {
            float value = f_and_g_test_cases[i].value;
            int prec = f_and_g_test_cases[i].precision;

            result = SDL_snprintf(text, sizeof(text), "%.*f", prec, value);
            predicted = SDL_snprintf(NULL, 0, "%.*f", prec, value);
            expected = f_and_g_test_cases[i].expected_f;
            SDLTest_AssertPass("Call to SDL_snprintf(\"%%.5f\", %g)", value);
            SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
            SDLTest_AssertCheck(result == SDL_strlen(expected), "Check result value, expected: %d, got: %d", (int)SDL_strlen(expected), result);
            SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

            result = SDL_snprintf(text, sizeof(text), "%g", value);
            predicted = SDL_snprintf(NULL, 0, "%g", value);
            expected = f_and_g_test_cases[i].expected_g;
            SDLTest_AssertPass("Call to SDL_snprintf(\"%%g\", %g)", value);
            SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
            SDLTest_AssertCheck(result == SDL_strlen(expected), "Check result value, expected: %d, got: %d", (int)SDL_strlen(expected), result);
            SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);
        }
    }

    size = 64;
    result = SDL_snprintf(text, sizeof(text), "%zu %s", size, "test");
    expected = "64 test";
    SDLTest_AssertPass("Call to SDL_snprintf(text, sizeof(text), \"%%zu %%s\", size, \"test\")");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0, "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == 7, "Check result value, expected: 7, got: %d", result);

    result = SDL_snprintf(text, sizeof(text), "%p", (void *)0x1234abcd);
    expected = "0x1234abcd";
    expected2 = "1234abcd";
    expected3 = "000000001234abcd";
    expected4 = "1234ABCD";
    expected5 = "000000001234ABCD";
    SDLTest_AssertPass("Call to SDL_snprintf(text, sizeof(text), \"%%p\", 0x1234abcd)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0 ||
                        SDL_strcmp(text, expected2) == 0 ||
                        SDL_strcmp(text, expected3) == 0 ||
                        SDL_strcmp(text, expected4) == 0 ||
                        SDL_strcmp(text, expected5) == 0,
        "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(expected) ||
                        result == SDL_strlen(expected2) ||
                        result == SDL_strlen(expected3) ||
                        result == SDL_strlen(expected4) ||
                        result == SDL_strlen(expected5),
        "Check result value, expected: %d, got: %d", (int)SDL_strlen(expected), result);

    result = SDL_snprintf(text, sizeof(text), "A %p B", (void *)0x1234abcd);
    expected = "A 0x1234abcd B";
    expected2 = "A 1234abcd B";
    expected3 = "A 000000001234abcd B";
    expected4 = "A 1234ABCD B";
    expected5 = "A 000000001234ABCD B";
    SDLTest_AssertPass("Call to SDL_snprintf(text, sizeof(text), \"A %%p B\", 0x1234abcd)");
    SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0 ||
                        SDL_strcmp(text, expected2) == 0 ||
                        SDL_strcmp(text, expected3) == 0 ||
                        SDL_strcmp(text, expected4) == 0 ||
                        SDL_strcmp(text, expected5) == 0,
        "Check text, expected: '%s', got: '%s'", expected, text);
    SDLTest_AssertCheck(result == SDL_strlen(expected) ||
                        result == SDL_strlen(expected2) ||
                        result == SDL_strlen(expected3) ||
                        result == SDL_strlen(expected4) ||
                        result == SDL_strlen(expected5),
        "Check result value, expected: %d, got: %d", (int)SDL_strlen(expected), result);

    const bool is_at_least_64bit_system = sizeof(void *) >= 8;
    if (is_at_least_64bit_system) {
        result = SDL_snprintf(text, sizeof(text), "%p", (void *)SDL_SINT64_C(0x1ba07bddf60));
        expected = "0x1ba07bddf60";
        expected2 = "1ba07bddf60";
        expected3 = "000001ba07bddf60";
        expected4 = "1BA07BDDF60";
        expected5 = "000001BA07BDDF60";
        SDLTest_AssertPass("Call to SDL_snprintf(text, sizeof(text), \"%%p\", 0x1ba07bddf60)");
        SDLTest_AssertCheck(SDL_strcmp(text, expected) == 0 ||
                            SDL_strcmp(text, expected2) == 0 ||
                            SDL_strcmp(text, expected3) == 0 ||
                            SDL_strcmp(text, expected4) == 0 ||
                            SDL_strcmp(text, expected5) == 0,
            "Check text, expected: '%s', got: '%s'", expected, text);
        SDLTest_AssertCheck(result == SDL_strlen(expected) ||
                            result == SDL_strlen(expected2) ||
                            result == SDL_strlen(expected3) ||
                            result == SDL_strlen(expected4) ||
                            result == SDL_strlen(expected5),
            "Check result value, expected: %d, got: %d", (int)SDL_strlen(expected), result);
    }
    return TEST_COMPLETED;
}

/**
 * Call to SDL_swprintf
 */
static int SDLCALL stdlib_swprintf(void *arg)
{
    int result;
    int predicted;
    wchar_t text[1024];
    const wchar_t *expected;
    size_t size;

    result = SDL_swprintf(text, SDL_arraysize(text), L"%s", "hello, world");
    expected = L"hello, world";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%s\", \"hello, world\")");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);

    result = SDL_swprintf(text, 2, L"%s", "hello, world");
    expected = L"h";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%s\", \"hello, world\") with buffer size 2");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == 12, "Check result value, expected: 12, got: %d", result);

    result = SDL_swprintf(NULL, 0, L"%s", "hello, world");
    SDLTest_AssertPass("Call to SDL_swprintf(NULL, 0, \"%%s\", \"hello, world\")");
    SDLTest_AssertCheck(result == 12, "Check result value, expected: 12, got: %d", result);

    result = SDL_swprintf(text, SDL_arraysize(text), L"%s", "foo");
    expected = L"foo";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%s\", \"foo\")");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);

    result = SDL_swprintf(text, 2, L"%s", "foo");
    expected = L"f";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%s\", \"foo\") with buffer size 2");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    result = SDL_swprintf(NULL, 0, L"%s", "foo");
    SDLTest_AssertPass("Call to SDL_swprintf(NULL, 0, \"%%s\", \"foo\")");
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    result = SDL_swprintf(text, 2, L"%s\n", "foo");
    expected = L"f";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%s\\n\", \"foo\") with buffer size 2");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == 4, "Check result value, expected: 4, got: %d", result);

    result = SDL_swprintf(text, sizeof(text), L"%f", 0.0);
    predicted = SDL_swprintf(NULL, 0, L"%f", 0.0);
    expected = L"0.000000";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%f\", 0.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%f", 1.0);
    predicted = SDL_swprintf(NULL, 0, L"%f", 1.0);
    expected = L"1.000000";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%f\", 1.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%.f", 1.0);
    predicted = SDL_swprintf(NULL, 0, L"%.f", 1.0);
    expected = L"1";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%.f\", 1.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%#.f", 1.0);
    predicted = SDL_swprintf(NULL, 0, L"%#.f", 1.0);
    expected = L"1.";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%#.f\", 1.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%f", 1.0 + 1.0 / 3.0);
    predicted = SDL_swprintf(NULL, 0, L"%f", 1.0 + 1.0 / 3.0);
    expected = L"1.333333";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%+f", 1.0 + 1.0 / 3.0);
    predicted = SDL_swprintf(NULL, 0, L"%+f", 1.0 + 1.0 / 3.0);
    expected = L"+1.333333";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%+f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_swprintf(NULL, 0, L"%.2f", 1.0 + 1.0 / 3.0);
    expected = L"1.33";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: %S, got: %S", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%6.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_swprintf(NULL, 0, L"%6.2f", 1.0 + 1.0 / 3.0);
    expected = L"  1.33";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%6.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, sizeof(text), L"%06.2f", 1.0 + 1.0 / 3.0);
    predicted = SDL_swprintf(NULL, 0, L"%06.2f", 1.0 + 1.0 / 3.0);
    expected = L"001.33";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%06.2f\", 1.0 + 1.0 / 3.0)");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
    SDLTest_AssertCheck(result == SDL_wcslen(text), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(text), result);
    SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

    result = SDL_swprintf(text, 5, L"%06.2f", 1.0 + 1.0 / 3.0);
    expected = L"001.";
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%06.2f\", 1.0 + 1.0 / 3.0) with buffer size 5");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
    SDLTest_AssertCheck(result == 6, "Check result value, expected: 6, got: %d", result);

    {
        static struct
        {
            float value;
            const wchar_t *expected_f;
            const wchar_t *expected_g;
        } f_and_g_test_cases[] = {
            { 100.0f, L"100.000000", L"100" },
            { -100.0f, L"-100.000000", L"-100" },
            { 100.75f, L"100.750000", L"100.75" },
            { -100.75f, L"-100.750000", L"-100.75" },
            { ((100 * 60 * 1000) / 1001) / 100.0f, L"59.939999", L"59.94" },
            { -((100 * 60 * 1000) / 1001) / 100.0f, L"-59.939999", L"-59.94" },
            { ((100 * 120 * 1000) / 1001) / 100.0f, L"119.879997", L"119.88" },
            { -((100 * 120 * 1000) / 1001) / 100.0f, L"-119.879997", L"-119.88" },
            { 9.9999999f, L"10.000000", L"10" },
            { -9.9999999f, L"-10.000000", L"-10" },
        };
        int i;

        for (i = 0; i < SDL_arraysize(f_and_g_test_cases); ++i) {
            float value = f_and_g_test_cases[i].value;

            result = SDL_swprintf(text, sizeof(text), L"%f", value);
            predicted = SDL_swprintf(NULL, 0, L"%f", value);
            expected = f_and_g_test_cases[i].expected_f;
            SDLTest_AssertPass("Call to SDL_swprintf(\"%%f\", %g)", value);
            SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
            SDLTest_AssertCheck(result == SDL_wcslen(expected), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(expected), result);
            SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);

            result = SDL_swprintf(text, sizeof(text), L"%g", value);
            predicted = SDL_swprintf(NULL, 0, L"%g", value);
            expected = f_and_g_test_cases[i].expected_g;
            SDLTest_AssertPass("Call to SDL_swprintf(\"%%g\", %g)", value);
            SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
            SDLTest_AssertCheck(result == SDL_wcslen(expected), "Check result value, expected: %d, got: %d", (int)SDL_wcslen(expected), result);
            SDLTest_AssertCheck(predicted == result, "Check predicted value, expected: %d, got: %d", result, predicted);
        }
    }

    size = 64;
    result = SDL_swprintf(text, sizeof(text), L"%zu %s", size, "test");
    expected = L"64 test";
    SDLTest_AssertPass("Call to SDL_swprintf(text, sizeof(text), \"%%zu %%s\", size, \"test\")");
    SDLTest_AssertCheck(SDL_wcscmp(text, expected) == 0, "Check text, expected: '%S', got: '%S'", expected, text);
    SDLTest_AssertCheck(result == 7, "Check result value, expected: 7, got: %d", result);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_swprintf with a buffer that has no room at all
 */
static int SDLCALL stdlib_swprintfZeroLength(void *arg)
{
    wchar_t text[4] = { L'A', L'B', L'C', L'\0' };
    int result;

    result = SDL_swprintf(text, 0, L"%d", 123);
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%d\", 123) with buffer size 0");
    SDLTest_AssertCheck(SDL_wcscmp(text, L"ABC") == 0, "Check that the text didn't change, expected: 'ABC', got: '%S'", text);
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    result = SDL_swprintf(text, 1, L"%d", 123);
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%d\", 123) with buffer size 1");
    SDLTest_AssertCheck(text[0] == L'\0', "Check that the text is empty, first character: %d", (int)text[0]);
    SDLTest_AssertCheck(SDL_wcscmp(text + 1, L"BC") == 0, "Check that nothing else changed, expected: 'BC', got: '%S'", text + 1);
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", result);

    return TEST_COMPLETED;
}

/* Prints into buffers of every size up to one that is large enough */
static void CheckWideFormat(const wchar_t *expected, const wchar_t *fmt, ...)
{
    const int length = (int)SDL_wcslen(expected);
    char *fmt_utf8 = SDL_iconv_wchar_utf8(fmt);
    char *expected_utf8 = SDL_iconv_wchar_utf8(expected);
    wchar_t text[256];
    int maxlen;

    SDLTest_AssertPass("Call to SDL_vswprintf(\"%s\")", fmt_utf8);

    for (maxlen = 0; maxlen <= length + 1; ++maxlen) {
        const int fits = SDL_min(length, maxlen - 1);
        bool correct = true;
        int result;
        va_list ap;

        text[0] = L'\0';
        va_start(ap, fmt);
        result = SDL_vswprintf(text, maxlen, fmt, ap);
        va_end(ap);

        if (maxlen > 0) {
            correct = (SDL_wcsncmp(text, expected, fits) == 0 && text[fits] == L'\0');
        }
        if (result != length || !correct || maxlen == length + 1) {
            char *text_utf8 = SDL_iconv_wchar_utf8(text);
            SDLTest_AssertCheck(correct, "Check text with buffer size %d, expected: '%s', got: '%s'", maxlen, expected_utf8, text_utf8);
            SDLTest_AssertCheck(result == length, "Check result value with buffer size %d, expected: %d, got: %d", maxlen, length, result);
            SDL_free(text_utf8);
            break;
        }
    }

    SDL_free(expected_utf8);
    SDL_free(fmt_utf8);
}

/**
 * Call to SDL_swprintf with wide arguments that are not ASCII
 */
static int SDLCALL stdlib_swprintfWideArguments(void *arg)
{
    const wchar_t name[] = { L'J', L'o', L's', 0xE9, L'\0' };
    const wchar_t katakana[] = { 0x30B2, 0x30FC, 0x30E0, L'\0' };
    wchar_t expected[200];
    int i;

    CheckWideFormat(name, L"%ls", name);
    CheckWideFormat(katakana, L"%ls", katakana);
    CheckWideFormat(katakana, L"%S", katakana);
    CheckWideFormat(katakana, L"%lc%lc%lc", katakana[0], katakana[1], katakana[2]);
    CheckWideFormat(L"ascii", L"%ls", L"ascii");

    /* The width and precision are numbers of wide characters */
    SDL_wcslcpy(expected, L"[  ", SDL_arraysize(expected));
    SDL_wcslcat(expected, name, SDL_arraysize(expected));
    SDL_wcslcat(expected, L"]", SDL_arraysize(expected));
    CheckWideFormat(expected, L"[%6ls]", name);
    CheckWideFormat(expected, L"[%*ls]", 6, name);

    SDL_wcslcpy(expected, L"[", SDL_arraysize(expected));
    SDL_wcslcat(expected, name, SDL_arraysize(expected));
    SDL_wcslcat(expected, L"  ]", SDL_arraysize(expected));
    CheckWideFormat(expected, L"[%-6ls]", name);
    CheckWideFormat(expected, L"[%*.*ls]", -6, -1, name);

    SDL_wcslcpy(expected, katakana, 2 + 1);
    CheckWideFormat(expected, L"%.2ls", katakana);
    CheckWideFormat(expected, L"%.*ls", 2, katakana);

    /* Every other argument must still find its conversion */
    SDL_wcslcpy(expected, L"-1 2 3 4 0.50 % ", SDL_arraysize(expected));
    SDL_wcslcat(expected, name, SDL_arraysize(expected));
    SDL_wcslcat(expected, L" char x     7 0x8 ", SDL_arraysize(expected));
    SDL_wcslcat(expected, katakana, SDL_arraysize(expected));
    SDL_wcslcat(expected, L" end 9 1.5", SDL_arraysize(expected));
    CheckWideFormat(expected, L"%d %ld %" SDL_PRIu64 L" %zu %.*f %% %ls %s %c %*d %#x %ls end %hhd %.1f",
                    -1, 2L, (Uint64)3, (size_t)4, 2, 0.5, name, "char", 'x', 5, 7, 8, katakana, 9, 1.5);

    /* More than what fits into a small buffer */
    for (i = 0; i < 150; ++i) {
        expected[i] = (i % 2) ? 0xE9 : 0x30B2;
    }
    expected[i] = L'\0';
    CheckWideFormat(expected, L"%ls", expected);

    /* A null character ends the text */
    SDL_swprintf(expected, SDL_arraysize(expected), L"a%lcb%ls", 0, name);
    SDLTest_AssertPass("Call to SDL_swprintf(\"a%%lcb%%ls\", 0, ...)");
    SDLTest_AssertCheck(SDL_wcscmp(expected, L"a") == 0, "Check text, expected: 'a', got: '%S'", expected);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_swprintf with a text that contains null characters
 */
static int SDLCALL stdlib_swprintfNullCharacter(void *arg)
{
    const wchar_t name[] = { L'J', L'o', L's', 0xE9, L'\0' };
    const wchar_t expected[] = { L'J', L'o', L's', 0xE9, L'\0', L'*', L'.', 0xE9, L'\0', L'\0' };
    const int length = (int)SDL_arraysize(expected) - 1; /* the last null character is the terminator */
    wchar_t text[160];
    int maxlen, result, i;

    /* This is how a list of strings is made */
    for (maxlen = 0; maxlen <= length + 1; ++maxlen) {
        const int fits = SDL_max(maxlen - 1, 0);
        bool unchanged = true;

        for (i = 0; i < (int)SDL_arraysize(text); ++i) {
            text[i] = L'~';
        }
        result = SDL_swprintf(text, maxlen, L"%ls%c%ls%lc", name, 0, &expected[5], 0);
        for (i = maxlen; i < (int)SDL_arraysize(text); ++i) {
            unchanged = unchanged && (text[i] == L'~');
        }
        SDLTest_AssertPass("Call to SDL_swprintf(\"%%ls%%c%%ls%%lc\") with buffer size %d", maxlen);
        SDLTest_AssertCheck(result == length, "Check result value, expected: %d, got: %d", length, result);
        SDLTest_AssertCheck(SDL_memcmp(text, expected, fits * sizeof(wchar_t)) == 0, "Check the first %d characters", fits);
        SDLTest_AssertCheck(maxlen == 0 || text[fits] == L'\0', "Check that the text is null-terminated");
        SDLTest_AssertCheck(unchanged, "Check that nothing after the buffer has changed");
    }

    /* The same with more than what fits into a small buffer */
    result = SDL_swprintf(text, SDL_arraysize(text), L"%100d%c%49d", 1, 0, 2);
    SDLTest_AssertPass("Call to SDL_swprintf(\"%%100d%%c%%49d\")");
    SDLTest_AssertCheck(result == 150, "Check result value, expected: 150, got: %d", result);
    SDLTest_AssertCheck(text[99] == L'1' && text[100] == L'\0' && text[149] == L'2' && text[150] == L'\0', "Check text");

    return TEST_COMPLETED;
}

#if defined(HAVE_WFORMAT) || defined(HAVE_WFORMAT_EXTRA_ARGS)
#pragma GCC diagnostic pop
#endif

/**
 * Call to SDL_GetEnvironmentVariable() and SDL_SetEnvironmentVariable()
 */
static int SDLCALL stdlib_getsetenv(void *arg)
{
    SDL_Environment *env = SDL_GetEnvironment();
    const int nameLen = 16;
    char name[17];
    int counter;
    int result;
    char *value1;
    char *value2;
    char *expected;
    int overwrite;
    const char *text;

    /* Create a random name. This tests SDL_GetEnvironmentVariable, since we need to */
    /* make sure the variable is not set yet (it shouldn't). */
    do {
        for (counter = 0; counter < nameLen; counter++) {
            name[counter] = (char)SDLTest_RandomIntegerInRange(65, 90);
        }
        name[nameLen] = '\0';

        text = SDL_GetEnvironmentVariable(env, name);
        SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, '%s')", name);
        if (text) {
            SDLTest_Log("Expected: NULL, Got: '%s' (%i)", text, (int)SDL_strlen(text));
        }
    } while (text);

    /* Create random values to set */
    value1 = SDLTest_RandomAsciiStringOfSize(10);
    value2 = SDLTest_RandomAsciiStringOfSize(10);

    /* Set value 1 without overwrite */
    overwrite = 0;
    expected = value1;
    result = SDL_SetEnvironmentVariable(env, name, value1, overwrite);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '%s','%s', %i)", name, value1, overwrite);
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);

    /* Check value */
    text = SDL_GetEnvironmentVariable(env, name);
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, '%s')", name);
    SDLTest_AssertCheck(text != NULL, "Verify returned text is not NULL");
    if (text != NULL) {
        SDLTest_AssertCheck(
            SDL_strcmp(text, expected) == 0,
            "Verify returned text, expected: %s, got: %s",
            expected,
            text);
    }

    /* Set value 2 with overwrite */
    overwrite = 1;
    expected = value2;
    result = SDL_SetEnvironmentVariable(env, name, value2, overwrite);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '%s','%s', %i)", name, value2, overwrite);
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);

    /* Check value */
    text = SDL_GetEnvironmentVariable(env, name);
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, '%s')", name);
    SDLTest_AssertCheck(text != NULL, "Verify returned text is not NULL");
    if (text != NULL) {
        SDLTest_AssertCheck(
            SDL_strcmp(text, expected) == 0,
            "Verify returned text, expected: %s, got: %s",
            expected,
            text);
    }

    /* Set value 1 without overwrite */
    overwrite = 0;
    expected = value2;
    result = SDL_SetEnvironmentVariable(env, name, value1, overwrite);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '%s','%s', %i)", name, value1, overwrite);
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);

    /* Check value */
    text = SDL_GetEnvironmentVariable(env, name);
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, '%s')", name);
    SDLTest_AssertCheck(text != NULL, "Verify returned text is not NULL");
    if (text != NULL) {
        SDLTest_AssertCheck(
            SDL_strcmp(text, expected) == 0,
            "Verify returned text, expected: %s, got: %s",
            expected,
            text);
    }

    /* Set value 1 with overwrite */
    overwrite = 1;
    expected = value1;
    result = SDL_SetEnvironmentVariable(env, name, value1, overwrite);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '%s','%s', %i)", name, value1, overwrite);
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);

    /* Check value */
    text = SDL_GetEnvironmentVariable(env, name);
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, '%s')", name);
    SDLTest_AssertCheck(text != NULL, "Verify returned text is not NULL");
    if (text != NULL) {
        SDLTest_AssertCheck(
            SDL_strcmp(text, expected) == 0,
            "Verify returned text, expected: %s, got: %s",
            expected,
            text);
    }

    /* Verify setenv() with empty string vs unsetenv() */
    result = SDL_SetEnvironmentVariable(env, "FOO", "1", 1);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, 'FOO','1', 1)");
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);
    expected = "1";
    text = SDL_GetEnvironmentVariable(env, "FOO");
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, 'FOO')");
    SDLTest_AssertCheck(text && SDL_strcmp(text, expected) == 0, "Verify returned text, expected: %s, got: %s", expected, text);
    result = SDL_SetEnvironmentVariable(env, "FOO", "", 1);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, 'FOO','', 1)");
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);
    expected = "";
    text = SDL_GetEnvironmentVariable(env, "FOO");
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, 'FOO')");
    SDLTest_AssertCheck(text && SDL_strcmp(text, expected) == 0, "Verify returned text, expected: '%s', got: '%s'", expected, text);
    result = SDL_UnsetEnvironmentVariable(env, "FOO");
    SDLTest_AssertPass("Call to SDL_UnsetEnvironmentVariable(env, 'FOO')");
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);
    text = SDL_GetEnvironmentVariable(env, "FOO");
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, 'FOO')");
    SDLTest_AssertCheck(text == NULL, "Verify returned text, expected: (null), got: %s", text);
    result = SDL_SetEnvironmentVariable(env, "FOO", "0", 0);
    SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, 'FOO','0', 0)");
    SDLTest_AssertCheck(result == true, "Check result, expected: 1, got: %i", result);
    expected = "0";
    text = SDL_GetEnvironmentVariable(env, "FOO");
    SDLTest_AssertPass("Call to SDL_GetEnvironmentVariable(env, 'FOO')");
    SDLTest_AssertCheck(text && SDL_strcmp(text, expected) == 0, "Verify returned text, expected: %s, got: %s", expected, text);

    /* Negative cases */
    for (overwrite = 0; overwrite <= 1; overwrite++) {
        result = SDL_SetEnvironmentVariable(env, NULL, value1, overwrite);
        SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, NULL,'%s', %i)", value1, overwrite);
        SDLTest_AssertCheck(result == false, "Check result, expected: 0, got: %i", result);
        result = SDL_SetEnvironmentVariable(env, "", value1, overwrite);
        SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '','%s', %i)", value1, overwrite);
        SDLTest_AssertCheck(result == false, "Check result, expected: 0, got: %i", result);
        result = SDL_SetEnvironmentVariable(env, "=", value1, overwrite);
        SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '=','%s', %i)", value1, overwrite);
        SDLTest_AssertCheck(result == false, "Check result, expected: 0, got: %i", result);
        result = SDL_SetEnvironmentVariable(env, name, NULL, overwrite);
        SDLTest_AssertPass("Call to SDL_SetEnvironmentVariable(env, '%s', NULL, %i)", name, overwrite);
        SDLTest_AssertCheck(result == false, "Check result, expected: 0, got: %i", result);
    }

    /* Clean up */
    SDL_free(value1);
    SDL_free(value2);

    return TEST_COMPLETED;
}

#if defined(HAVE_WFORMAT) || defined(HAVE_WFORMAT_EXTRA_ARGS)
#pragma GCC diagnostic push
#ifdef HAVE_WFORMAT
#pragma GCC diagnostic ignored "-Wformat"
#endif
#ifdef HAVE_WFORMAT_EXTRA_ARGS
#pragma GCC diagnostic ignored "-Wformat-extra-args"
#endif
#endif

#define FMT_PRILLd "%" SDL_PRILLd
#define FMT_PRILLdn "%" SDL_PRILLd "%" SDL_PRILL_PREFIX "n"
#define FMT_PRILLu "%" SDL_PRILLu

/**
 * Call to SDL_sscanf
 */
static int SDLCALL stdlib_sscanf(void *arg)
{
    int output;
    int result;
    int length;
    int expected_output;
    int expected_result;
    short short_output, expected_short_output, short_length;
    long long_output, expected_long_output, long_length;
    long long long_long_output, expected_long_long_output, long_long_length;
    size_t size_output, expected_size_output;
    void *ptr_output, *expected_ptr_output;
    char text[128], text2[128];
    unsigned int r = 0, g = 0, b = 0;

    expected_output = output = 123;
    expected_result = -1;
    result = SDL_sscanf("", "%i", &output);
    SDLTest_AssertPass("Call to SDL_sscanf(\"\", \"%%i\", &output)");
    SDLTest_AssertCheck(expected_output == output, "Check output, expected: %i, got: %i", expected_output, output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_output = output = 123;
    expected_result = 0;
    result = SDL_sscanf("a", "%i", &output);
    SDLTest_AssertPass("Call to SDL_sscanf(\"a\", \"%%i\", &output)");
    SDLTest_AssertCheck(expected_output == output, "Check output, expected: %i, got: %i", expected_output, output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    output = 123;
    length = 0;
    expected_output = 2;
    expected_result = 1;
    result = SDL_sscanf("2", "%i%n", &output, &length);
    SDLTest_AssertPass("Call to SDL_sscanf(\"2\", \"%%i%%n\", &output, &length)");
    SDLTest_AssertCheck(expected_output == output, "Check output, expected: %i, got: %i", expected_output, output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);
    SDLTest_AssertCheck(length == 1, "Check length, expected: 1, got: %i", length);

    output = 123;
    length = 0;
    expected_output = 0xa;
    expected_result = 1;
    result = SDL_sscanf("aa", "%1x%n", &output, &length);
    SDLTest_AssertPass("Call to SDL_sscanf(\"aa\", \"%%1x%%n\", &output, &length)");
    SDLTest_AssertCheck(expected_output == output, "Check output, expected: %i, got: %i", expected_output, output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);
    SDLTest_AssertCheck(length == 1, "Check length, expected: 1, got: %i", length);

    expected_result = 3;
    result = SDL_sscanf("#026", "#%1x%1x%1x", &r, &g, &b);
    SDLTest_AssertPass("Call to SDL_sscanf(\"#026\", \"#%%1x%%1x%%1x\", &r, &g, &b)");
    expected_output = 0;
    SDLTest_AssertCheck(r == expected_output, "Check output for r, expected: %i, got: %i", expected_output, r);
    expected_output = 2;
    SDLTest_AssertCheck(g == expected_output, "Check output for g, expected: %i, got: %i", expected_output, g);
    expected_output = 6;
    SDLTest_AssertCheck(b == expected_output, "Check output for b, expected: %i, got: %i", expected_output, b);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

#define SIZED_TEST_CASE(type, var, printf_specifier, scanf_specifier)                                                                                                            \
    var##_output = 123;                                                                                                                                                          \
    var##_length = 0;                                                                                                                                                            \
    expected_##var##_output = (type)(((unsigned type)(~0)) >> 1);                                                                                                                \
    expected_result = 1;                                                                                                                                                         \
    result = SDL_snprintf(text, sizeof(text), printf_specifier, expected_##var##_output);                                                                                        \
    result = SDL_sscanf(text, scanf_specifier, &var##_output, &var##_length);                                                                                                    \
    SDLTest_AssertPass("Call to SDL_sscanf(\"%s\", %s, &output, &length)", text, #scanf_specifier);                                                                              \
    SDLTest_AssertCheck(expected_##var##_output == var##_output, "Check output, expected: " printf_specifier ", got: " printf_specifier, expected_##var##_output, var##_output); \
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);                                                        \
    SDLTest_AssertCheck(var##_length == (type)SDL_strlen(text), "Check length, expected: %i, got: %i", (int)SDL_strlen(text), (int)var##_length);                                \
                                                                                                                                                                                 \
    var##_output = 123;                                                                                                                                                          \
    var##_length = 0;                                                                                                                                                            \
    expected_##var##_output = ~(type)(((unsigned type)(~0)) >> 1);                                                                                                               \
    expected_result = 1;                                                                                                                                                         \
    result = SDL_snprintf(text, sizeof(text), printf_specifier, expected_##var##_output);                                                                                        \
    result = SDL_sscanf(text, scanf_specifier, &var##_output, &var##_length);                                                                                                    \
    SDLTest_AssertPass("Call to SDL_sscanf(\"%s\", %s, &output, &length)", text, #scanf_specifier);                                                                              \
    SDLTest_AssertCheck(expected_##var##_output == var##_output, "Check output, expected: " printf_specifier ", got: " printf_specifier, expected_##var##_output, var##_output); \
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);                                                        \
    SDLTest_AssertCheck(var##_length == (type)SDL_strlen(text), "Check length, expected: %i, got: %i", (int)SDL_strlen(text), (int)var##_length);                                \

    SIZED_TEST_CASE(short, short, "%hd", "%hd%hn")
    SIZED_TEST_CASE(long, long, "%ld", "%ld%ln")
    SIZED_TEST_CASE(long long, long_long, FMT_PRILLd, FMT_PRILLdn)

    size_output = 123;
    expected_size_output = ~((size_t)0);
    expected_result = 1;
    result = SDL_snprintf(text, sizeof(text), "%zu", expected_size_output);
    result = SDL_sscanf(text, "%zu", &size_output);
    SDLTest_AssertPass("Call to SDL_sscanf(\"%s\", \"%%zu\", &output)", text);
    SDLTest_AssertCheck(expected_size_output == size_output, "Check output, expected: %zu, got: %zu", expected_size_output, size_output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    ptr_output = (void *)123;
    expected_ptr_output = (void *)0x1234567;
    expected_result = 1;
    result = SDL_snprintf(text, sizeof(text), "%p", expected_ptr_output);
    result = SDL_sscanf(text, "%p", &ptr_output);
    SDLTest_AssertPass("Call to SDL_sscanf(\"%s\", \"%%p\", &output)", text);
    SDLTest_AssertCheck(expected_ptr_output == ptr_output, "Check output, expected: %p, got: %p", expected_ptr_output, ptr_output);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc def", "%s", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc def\", \"%%s\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc,def", "%s", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%s\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc,def") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc,def", "%[cba]", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[cba]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc,def", "%[a-z]", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[z-a]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc,def", "%[^,]", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[^,]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 0;
    text[0] = '\0';
    result = SDL_sscanf("abc,def", "%[A-Z]", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[A-Z]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "") == 0, "Check output, expected: \"\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 2;
    text[0] = '\0';
    text2[0] = '\0';
    result = SDL_sscanf("abc,def", "%[abc],%[def]", text, text2);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[abc],%%[def]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(SDL_strcmp(text2, "def") == 0, "Check output, expected: \"def\", got: \"%s\"", text2);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 2;
    text[0] = '\0';
    text2[0] = '\0';
    result = SDL_sscanf("abc,def", "%[abc]%*[,]%[def]", text, text2);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc,def\", \"%%[abc]%%*[,]%%[def]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(SDL_strcmp(text2, "def") == 0, "Check output, expected: \"def\", got: \"%s\"", text2);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 2;
    text[0] = '\0';
    text2[0] = '\0';
    result = SDL_sscanf("abc   def", "%[abc] %[def]", text, text2);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc   def\", \"%%[abc] %%[def]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc") == 0, "Check output, expected: \"abc\", got: \"%s\"", text);
    SDLTest_AssertCheck(SDL_strcmp(text2, "def") == 0, "Check output, expected: \"def\", got: \"%s\"", text2);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    expected_result = 1;
    text[0] = '\0';
    result = SDL_sscanf("abc123XYZ", "%[a-zA-Z0-9]", text);
    SDLTest_AssertPass("Call to SDL_sscanf(\"abc123XYZ\", \"%%[a-zA-Z0-9]\", text)");
    SDLTest_AssertCheck(SDL_strcmp(text, "abc123XYZ") == 0, "Check output, expected: \"abc123XYZ\", got: \"%s\"", text);
    SDLTest_AssertCheck(expected_result == result, "Check return value, expected: %i, got: %i", expected_result, result);

    return TEST_COMPLETED;
}

#if defined(HAVE_WFORMAT) || defined(HAVE_WFORMAT_EXTRA_ARGS)
#pragma GCC diagnostic pop
#endif

/**
 * Call to SDL_aligned_alloc
 */
static int SDLCALL stdlib_aligned_alloc(void *arg)
{
    size_t i, alignment;
    void *ptr;

    for (i = 0; i < 2*sizeof(void *); ++i) {
        SDLTest_AssertPass("Call to SDL_aligned_alloc(%" SDL_PRISZu ")", i);
        ptr = SDL_aligned_alloc(i, 1);
        if (i < sizeof(void *)) {
            alignment = sizeof(void *);
        } else {
            alignment = i;
        }
        SDLTest_AssertCheck(ptr != NULL, "Check output, expected non-NULL, got: %p", ptr);
        SDLTest_AssertCheck((((size_t)ptr) % alignment) == 0, "Check output, expected aligned pointer, actual offset: %" SDL_PRISZu, (((size_t)ptr) % alignment));
        if (ptr != NULL) {
            SDLTest_AssertPass("Filling memory to alignment value");
            SDL_memset(ptr, 0xAA, alignment);
            SDL_aligned_free(ptr);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Use of SDL_copyp as the body of statements without braces
 */
static int SDLCALL stdlib_copypStatement(void *arg)
{
    const SDL_Point src[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
    SDL_Point dst[3];
    int copy, i;

    for (copy = 0; copy <= 1; ++copy) {
        const int expected = copy ? 1 : 0;

        SDL_zeroa(dst);
        if (copy)
            SDL_copyp(&dst[0], &src[0]);
        SDLTest_AssertCheck(dst[0].x == expected, "Check SDL_copyp() after if (%d), expected: %d, got: %d", copy, expected, dst[0].x);
    }

    /* There is a third element so that a copy after the loop stays in the arrays */
    SDL_zeroa(dst);
    for (i = 0; i < 2; ++i)
        SDL_copyp(&dst[i], &src[i]);
    SDLTest_AssertCheck(SDL_memcmp(dst, src, 2 * sizeof(*dst)) == 0, "Check the elements that SDL_copyp() copied in a loop, expected: 1,2 3,4, got: %d,%d %d,%d", dst[0].x, dst[0].y, dst[1].x, dst[1].y);
    SDLTest_AssertCheck(dst[2].x == 0 && dst[2].y == 0, "Check the element after the loop, expected: 0,0, got: %d,%d", dst[2].x, dst[2].y);

    return TEST_COMPLETED;
}

typedef struct
{
    size_t a;
    size_t b;
    size_t result;
    bool status;
} overflow_test;

static const overflow_test multiplications[] = {
    { 1, 1, 1, true },
    { 0, 0, 0, true },
    { SDL_SIZE_MAX, 0, 0, true },
    { SDL_SIZE_MAX, 1, SDL_SIZE_MAX, true },
    { SDL_SIZE_MAX / 2, 2, SDL_SIZE_MAX - (SDL_SIZE_MAX % 2), true },
    { SDL_SIZE_MAX / 23, 23, SDL_SIZE_MAX - (SDL_SIZE_MAX % 23), true },

    { (SDL_SIZE_MAX / 2) + 1, 2, 0, false },
    { (SDL_SIZE_MAX / 23) + 42, 23, 0, false },
    { SDL_SIZE_MAX, SDL_SIZE_MAX, 0, false },
};

static const overflow_test additions[] = {
    { 1, 1, 2, true },
    { 0, 0, 0, true },
    { SDL_SIZE_MAX, 0, SDL_SIZE_MAX, true },
    { SDL_SIZE_MAX - 1, 1, SDL_SIZE_MAX, true },
    { SDL_SIZE_MAX - 42, 23, SDL_SIZE_MAX - (42 - 23), true },

    { SDL_SIZE_MAX, 1, 0, false },
    { SDL_SIZE_MAX, 23, 0, false },
    { SDL_SIZE_MAX, SDL_SIZE_MAX, 0, false },
};

static int SDLCALL
stdlib_overflow(void *arg)
{
    size_t i;
    size_t useBuiltin;

    for (useBuiltin = 0; useBuiltin < 2; useBuiltin++) {
        if (useBuiltin) {
            SDLTest_Log("Using gcc/clang builtins if possible");
        } else {
            SDLTest_Log("Not using gcc/clang builtins");
        }

        for (i = 0; i < SDL_arraysize(multiplications); i++) {
            const overflow_test *t = &multiplications[i];
            int status;
            size_t result = ~t->result;

            if (useBuiltin) {
                status = SDL_size_mul_check_overflow(t->a, t->b, &result);
            } else {
                /* This disables the macro that tries to use a gcc/clang
                 * builtin, so we test the fallback implementation instead. */
                status = (SDL_size_mul_check_overflow)(t->a, t->b, &result);
            }

            if (t->status) {
                SDLTest_AssertCheck(status,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu ") should succeed",
                                    t->a, t->b);
                SDLTest_AssertCheck(result == t->result,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu "): expected %" SDL_PRISZu ", got %" SDL_PRISZu,
                                    t->a, t->b, t->result, result);
            } else {
                SDLTest_AssertCheck(!status,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu ") should fail",
                                    t->a, t->b);
            }

            if (t->a == t->b) {
                continue;
            }

            result = ~t->result;

            if (useBuiltin) {
                status = SDL_size_mul_check_overflow(t->b, t->a, &result);
            } else {
                status = (SDL_size_mul_check_overflow)(t->b, t->a, &result);
            }

            if (t->status) {
                SDLTest_AssertCheck(status,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu ") should succeed",
                                    t->b, t->a);
                SDLTest_AssertCheck(result == t->result,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu "): expected %" SDL_PRISZu ", got %" SDL_PRISZu,
                                    t->b, t->a, t->result, result);
            } else {
                SDLTest_AssertCheck(!status,
                                    "(%" SDL_PRISZu " * %" SDL_PRISZu ") should fail",
                                    t->b, t->a);
            }
        }

        for (i = 0; i < SDL_arraysize(additions); i++) {
            const overflow_test *t = &additions[i];
            bool status;
            size_t result = ~t->result;

            if (useBuiltin) {
                status = SDL_size_add_check_overflow(t->a, t->b, &result);
            } else {
                status = (SDL_size_add_check_overflow)(t->a, t->b, &result);
            }

            if (t->status) {
                SDLTest_AssertCheck(status,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu ") should succeed",
                                    t->a, t->b);
                SDLTest_AssertCheck(result == t->result,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu "): expected %" SDL_PRISZu ", got %" SDL_PRISZu,
                                    t->a, t->b, t->result, result);
            } else {
                SDLTest_AssertCheck(!status,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu ") should fail",
                                    t->a, t->b);
            }

            if (t->a == t->b) {
                continue;
            }

            result = ~t->result;

            if (useBuiltin) {
                status = SDL_size_add_check_overflow(t->b, t->a, &result);
            } else {
                status = (SDL_size_add_check_overflow)(t->b, t->a, &result);
            }

            if (t->status) {
                SDLTest_AssertCheck(status,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu ") should succeed",
                                    t->b, t->a);
                SDLTest_AssertCheck(result == t->result,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu "): expected %" SDL_PRISZu ", got %" SDL_PRISZu,
                                    t->b, t->a, t->result, result);
            } else {
                SDLTest_AssertCheck(!status,
                                    "(%" SDL_PRISZu " + %" SDL_PRISZu ") should fail",
                                    t->b, t->a);
            }
        }
    }

    return TEST_COMPLETED;
}

static void format_for_description(char *buffer, size_t buflen, const char *text) {
    if (text == NULL) {
        SDL_strlcpy(buffer, "NULL", buflen);
    } else {
        SDL_snprintf(buffer, buflen, "\"%s\"", text);
    }
}

static int SDLCALL
stdlib_iconv(void *arg)
{
    struct {
        bool expect_success;
        const char *from_encoding;
        const char *text;
        const char *to_encoding;
        const char *expected;
    } inputs[] = {
        { false, "bogus-from-encoding", NULL,                           "bogus-to-encoding",   NULL },
        { false, "bogus-from-encoding", "hello world",                  "bogus-to-encoding",   NULL },
        { false, "bogus-from-encoding", "hello world",                  "ascii",               NULL },
        { true,  "utf-8",               NULL,                           "ascii",               "" },
        { true,  "utf-8",               "hello world",                  "ascii",               "hello world" },
        { true,  "utf-8",               "\xe2\x8c\xa8\xf0\x9f\x92\xbb", "utf-16le",            "\x28\x23\x3d\xd8\xbb\xdc\x00" },
    };
    SDL_iconv_t cd;
    size_t i;

    for (i = 0; i < SDL_arraysize(inputs); i++) {
        char to_encoding_str[32];
        char from_encoding_str[32];
        char text_str[32];
        size_t len_text = 0;
        int r;
        char out_buffer[6];
        const char *in_ptr;
        size_t in_pos;
        char *out_ptr;
        char *output;
        size_t iconv_result;
        size_t out_len;
        bool is_error;
        size_t out_pos;

        SDLTest_AssertPass("case %d", (int)i);
        format_for_description(to_encoding_str, SDL_arraysize(to_encoding_str), inputs[i].to_encoding);
        format_for_description(from_encoding_str, SDL_arraysize(from_encoding_str), inputs[i].from_encoding);
        format_for_description(text_str, SDL_arraysize(text_str), inputs[i].text);

        if (inputs[i].text) {
            len_text = SDL_strlen(inputs[i].text) + 1;
        }

        SDLTest_AssertPass("About to call SDL_iconv_open(%s, %s)", to_encoding_str, from_encoding_str);
        cd = SDL_iconv_open(inputs[i].to_encoding, inputs[i].from_encoding);
        if (inputs[i].expect_success) {
            SDLTest_AssertCheck(cd != (SDL_iconv_t)SDL_ICONV_ERROR, "result must NOT be SDL_ICONV_ERROR");
        } else {
            SDLTest_AssertCheck(cd == (SDL_iconv_t)SDL_ICONV_ERROR, "result must be SDL_ICONV_ERROR");
        }

        in_ptr = inputs[i].text;
        in_pos = 0;
        out_pos = 0;
        do {
            size_t in_left;
            size_t count_written;
            size_t count_read;

            in_left = len_text - in_pos;
            out_ptr = out_buffer;
            out_len = SDL_arraysize(out_buffer);
            SDLTest_AssertPass("About to call SDL_iconv(cd, %s+%d, .., dest, ..)", text_str, (int)in_pos);
            iconv_result = SDL_iconv(cd, &in_ptr, &in_left, &out_ptr, &out_len);
            count_written = SDL_arraysize(out_buffer) - out_len;
            count_read = in_ptr - inputs[i].text - in_pos;
            in_pos += count_read;

            is_error = iconv_result == SDL_ICONV_ERROR
                       || iconv_result == SDL_ICONV_EILSEQ
                       || iconv_result == SDL_ICONV_EINVAL;
            if (inputs[i].expect_success) {
                SDLTest_AssertCheck(!is_error, "result must NOT be an error code");
                SDLTest_AssertCheck(count_written > 0 || inputs[i].expected[out_pos] == '\0', "%" SDL_PRIu64 " bytes have been written", (Uint64)count_written);
                SDLTest_AssertCheck(out_pos <= SDL_strlen(inputs[i].expected), "Data written by SDL_iconv cannot be longer then reference output");
                SDLTest_CompareMemory(out_buffer, count_written, inputs[i].expected + out_pos, count_written);
            } else {
                SDLTest_AssertCheck(is_error, "result must be an error code");
                break;
            }
            out_pos += count_written;
            if (count_written == 0) {
                break;
            }
            if (count_read == 0) {
                SDLTest_AssertCheck(false, "SDL_iconv wrote data, but read no data");
                break;
            }
        } while (!is_error && in_pos < len_text);

        SDLTest_AssertPass("About to call SDL_iconv_close(cd)");
        r = SDL_iconv_close(cd);
        if (inputs[i].expect_success) {
            SDLTest_AssertCheck(r == 0, "result must be 0");
        } else {
            SDLTest_AssertCheck(r == -1, "result must be -1");
        }

        SDLTest_AssertPass("About to call SDL_iconv_string(%s, %s, %s, %" SDL_PRIu64 ")",
                           to_encoding_str, from_encoding_str, text_str, (Uint64)len_text);
        output = SDL_iconv_string(inputs[i].to_encoding, inputs[i].from_encoding, inputs[i].text, len_text);
        if (inputs[i].expect_success) {
            SDLTest_AssertCheck(output != NULL, "result must NOT be NULL");
            SDLTest_AssertCheck(SDL_strncmp(inputs[i].expected, output, SDL_strlen(inputs[i].expected)) == 0,
                                "converted string should be correct");
        } else {
            SDLTest_AssertCheck(output == NULL, "result must be NULL");
        }
        SDL_free(output);
    }

    return TEST_COMPLETED;
}


static int SDLCALL
stdlib_strpbrk(void *arg)
{
    struct {
        const char *input;
        const char *accept;
        int expected[3]; /* negative if NULL */
    } test_cases[] = {
        { "",               "",             { -1, -1, -1  } },
        { "abc",            "",             { -1, -1, -1  } },
        { "Abc",            "a",            { -1, -1, -1  } },
        { "abc",            "a",            {  0, -1, -1  } },
        { "abcbd",          "bbbb",         {  1,  3, -1  } },
        { "a;b;c",          ";",            {  1,  3, -1  } },
        { "a;b;c",          ",",            { -1, -1, -1  } },
        { "a:bbbb;c",       ";:",           {  1,  6, -1  } },
        { "Hello\tS DL\n",   " \t\r\n",     {  5,  7,  10 } },
    };
    int i;

    for (i = 0; i < SDL_arraysize(test_cases); i++) {
        int j;
        const char *input = test_cases[i].input;

        for (j = 0; j < SDL_arraysize(test_cases[i].expected); j++) {
            char *result;

            SDLTest_AssertPass("About to call SDL_strpbrk(\"%s\", \"%s\")", input, test_cases[i].accept);
            result = SDL_strpbrk(input, test_cases[i].accept);
            if (test_cases[i].expected[j] < 0) {
                SDLTest_AssertCheck(result == NULL, "Expected NULL, got %p", result);
            } else {
                SDLTest_AssertCheck(result == test_cases[i].input + test_cases[i].expected[j], "Expected %p, got %p", test_cases[i].input + test_cases[i].expected[j], result);
                input = test_cases[i].input + test_cases[i].expected[j] + 1;
            }
        }
    }
    return TEST_COMPLETED;
}

static int SDLCALL stdlib_wcstox(void *arg)
{
    const unsigned long long ullong_max = ~0ULL;

#define WCSTOX_TEST_CASE(func_name, type, format_spec, str, base, expected_result, expected_endp_offset)                         \
    do {                                                                                                                         \
        const wchar_t *s = str;                                                                                                  \
        type r, expected_r = expected_result;                                                                                    \
        wchar_t *ep, *expected_ep = (wchar_t *)s + expected_endp_offset;                                                         \
        r = func_name(s, &ep, base);                                                                                             \
        SDLTest_AssertPass("Call to " #func_name "(" #str ", &endp, " #base ")");                                                \
        SDLTest_AssertCheck(r == expected_r, "Check result value, expected: " format_spec ", got: " format_spec, expected_r, r); \
        SDLTest_AssertCheck(ep == expected_ep, "Check endp value, expected: %p, got: %p", expected_ep, ep);                      \
    } while (0)

    // infer decimal
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"\t  123abcxyz", 0, 123, 6); // skip leading space
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"+123abcxyz", 0, 123, 4);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"+123abcxyz", 0, 123, 4);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"-123abcxyz", 0, -123, 4);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"9999999999999999999999999999999999999999abcxyz", 0, ullong_max, 40);

    // infer hexadecimal
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"0x123abcxyz", 0, 0x123abc, 8);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"0X123ABCXYZ", 0, 0x123abc, 8); // uppercase X

    // infer octal
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"0123abcxyz", 0, 0123, 4);

    // arbitrary bases
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"00110011", 2, 51, 8);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"-uvwxyz", 32, -991, 3);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"ZzZzZzZzZzZzZzZzZzZzZzZzZ", 36, ullong_max, 25);

    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"0", 0, 0, 1);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"0", 10, 0, 1);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"-0", 0, 0, 2);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"-0", 10, 0, 2);
    WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L" - 1", 0, 0, 0); // invalid input

    // We know that SDL_wcstol, SDL_wcstoul and SDL_wcstoll share the same code path as SDL_wcstoull under the hood,
    // so the most interesting test cases are those close to the bounds of the integer type.

    // For simplicity, we only run long/long long tests when they are 32-bit/64-bit, respectively.
    // Suppressing warnings would be difficult otherwise.
    // Since the CI runs the tests against a variety of targets, this should be fine in practice.

    const bool long_is_32bit = sizeof(long) == 4;
    if (long_is_32bit) {
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"0", 0, 0, 1);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"0", 10, 0, 1);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"-0", 0, 0, 2);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"-0", 10, 0, 2);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"2147483647", 10, 2147483647, 10);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"2147483648", 10, 2147483647, 10);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"-2147483648", 10, -2147483647L - 1, 11);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"-2147483649", 10, -2147483647L - 1, 11);
        WCSTOX_TEST_CASE(SDL_wcstol, long, "%ld", L"-9999999999999999999999999999999999999999", 10, -2147483647L - 1, 41);

        WCSTOX_TEST_CASE(SDL_wcstoul, unsigned long, "%lu", L"4294967295", 10, 4294967295UL, 10);
        WCSTOX_TEST_CASE(SDL_wcstoul, unsigned long, "%lu", L"4294967296", 10, 4294967295UL, 10);
        WCSTOX_TEST_CASE(SDL_wcstoul, unsigned long, "%lu", L"-4294967295", 10, 1, 11);
    }

    const bool long_long_is_64bit = sizeof(long long) == 8;
    if (long_long_is_64bit) {
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"0", 0, 0LL, 1);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"0", 10, 0LL, 1);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"-0", 0, 0LL, 2);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"-0", 10, 0LL, 2);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"9223372036854775807", 10, 9223372036854775807LL, 19);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"9223372036854775808", 10, 9223372036854775807LL, 19);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"-9223372036854775808", 10, -9223372036854775807LL - 1, 20);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"-9223372036854775809", 10, -9223372036854775807LL - 1, 20);
        WCSTOX_TEST_CASE(SDL_wcstoll, long long, FMT_PRILLd, L"-9999999999999999999999999999999999999999", 10, -9223372036854775807LL - 1, 41);

        WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"18446744073709551615", 10, 18446744073709551615ULL, 20);
        WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"18446744073709551616", 10, 18446744073709551615ULL, 20);
        WCSTOX_TEST_CASE(SDL_wcstoull, unsigned long long, FMT_PRILLu, L"-18446744073709551615", 10, 1, 21);
    }

#undef WCSTOX_TEST_CASE

    return TEST_COMPLETED;
}

static int SDLCALL stdlib_strtox(void *arg)
{
    const unsigned long long ullong_max = ~0ULL;

#define STRTOX_TEST_CASE(func_name, type, format_spec, str, base, expected_result, expected_endp_offset) do {                    \
        const char *s = str;                                                                                                     \
        type r, expected_r = expected_result;                                                                                    \
        char *ep, *expected_ep = (char *)s + expected_endp_offset;                                                               \
        r = func_name(s, &ep, base);                                                                                             \
        SDLTest_AssertPass("Call to " #func_name "(" #str ", &endp, " #base ")");                                                \
        SDLTest_AssertCheck(r == expected_r, "Check result value, expected: " format_spec ", got: " format_spec, expected_r, r); \
        SDLTest_AssertCheck(ep == expected_ep, "Check endp value, expected: %p, got: %p", expected_ep, ep);                      \
    } while (0)

    // infer decimal
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "\t  123abcxyz", 0, 123, 6); // skip leading space
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "+123abcxyz", 0, 123, 4);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "+123abcxyz", 0, 123, 4);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "-123abcxyz", 0, -123, 4);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "9999999999999999999999999999999999999999abcxyz", 0, ullong_max, 40);

    // infer hexadecimal
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "0x123abcxyz", 0, 0x123abc, 8);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "0X123ABCXYZ", 0, 0x123abc, 8); // uppercase X

    // infer octal
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "0123abcxyz", 0, 0123, 4);

    // arbitrary bases
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "00110011", 2, 51, 8);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "-uvwxyz", 32, -991, 3);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "ZzZzZzZzZzZzZzZzZzZzZzZzZ", 36, ullong_max, 25);

    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "0", 0, 0, 1);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "0", 10, 0, 1);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "-0", 0, 0, 2);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "-0", 10, 0, 2);
    STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, " - 1", 0, 0, 0); // invalid input

    // We know that SDL_strtol, SDL_strtoul and SDL_strtoll share the same code path as SDL_strtoull under the hood,
    // so the most interesting test cases are those close to the bounds of the integer type.

    // For simplicity, we only run long/long long tests when they are 32-bit/64-bit, respectively.
    // Suppressing warnings would be difficult otherwise.
    // Since the CI runs the tests against a variety of targets, this should be fine in practice.

    const bool long_is_32bit = sizeof(long) == 4;
    if (long_is_32bit) {
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "0", 0, 0, 1);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "0", 10, 0, 1);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "-0", 0, 0, 2);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "-0", 10, 0, 2);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "2147483647", 10, 2147483647, 10);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "2147483648", 10, 2147483647, 10);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "-2147483648", 10, -2147483647L - 1, 11);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "-2147483649", 10, -2147483647L - 1, 11);
        STRTOX_TEST_CASE(SDL_strtol, long, "%ld", "-9999999999999999999999999999999999999999", 10, -2147483647L - 1, 41);

        STRTOX_TEST_CASE(SDL_strtoul, unsigned long, "%lu", "4294967295", 10, 4294967295UL, 10);
        STRTOX_TEST_CASE(SDL_strtoul, unsigned long, "%lu", "4294967296", 10, 4294967295UL, 10);
        STRTOX_TEST_CASE(SDL_strtoul, unsigned long, "%lu", "-4294967295", 10, 1, 11);
    }

    const bool long_long_is_64bit = sizeof(long long) == 8;
    if (long_long_is_64bit) {
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "0", 0, 0LL, 1);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "0", 10, 0LL, 1);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "-0", 0, 0LL, 2);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "-0", 10, 0LL, 2);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "9223372036854775807", 10, 9223372036854775807LL, 19);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "9223372036854775808", 10, 9223372036854775807LL, 19);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "-9223372036854775808", 10, -9223372036854775807LL - 1, 20);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "-9223372036854775809", 10, -9223372036854775807LL - 1, 20);
        STRTOX_TEST_CASE(SDL_strtoll, long long, FMT_PRILLd, "-9999999999999999999999999999999999999999", 10, -9223372036854775807LL - 1, 41);

        STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "18446744073709551615", 10, 18446744073709551615ULL, 20);
        STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "18446744073709551616", 10, 18446744073709551615ULL, 20);
        STRTOX_TEST_CASE(SDL_strtoull, unsigned long long, FMT_PRILLu, "-18446744073709551615", 10, 1, 21);
    }

#undef STRTOX_TEST_CASE

    return TEST_COMPLETED;
}

static int SDLCALL stdlib_strtod(void *arg)
{
#define STRTOD_TEST_CASE(str, expected_result, expected_endp_offset) do {                                   \
        const char *s = str;                                                                                \
        double r, expected_r = expected_result;                                                             \
        char *ep, *expected_ep = (char *)s + expected_endp_offset;                                          \
        r = SDL_strtod(s, &ep);                                                                             \
        SDLTest_AssertPass("Call to SDL_strtod(" #str ", &endp)");                                          \
        SDLTest_AssertCheck(r == expected_r, "Check result value, expected: %f, got: %f", expected_r, r);   \
        SDLTest_AssertCheck(ep == expected_ep, "Check endp value, expected: %p, got: %p", expected_ep, ep); \
    } while (0)

    STRTOD_TEST_CASE("\t  123.75abcxyz", 123.75, 9); // skip leading space
    STRTOD_TEST_CASE("+999.555", 999.555, 8);
    STRTOD_TEST_CASE("-999.555", -999.555, 8);

#undef STRTOD_TEST_CASE

    return TEST_COMPLETED;
}

/**
 * Calls to SDL_itoa, SDL_ltoa and SDL_lltoa with the smallest numbers
 */
static int SDLCALL stdlib_itoaSmallestNumber(void *arg)
{
    const char *min_sint32 = "-2147483648";
    const char *min_sint64 = "-9223372036854775808";
    const bool is_64bit = (sizeof(long) == 8);
    const char *min_long = is_64bit ? min_sint64 : min_sint32;
    char text[32];

    SDL_itoa(SDL_MIN_SINT32, text, 10);
    SDLTest_AssertCheck(SDL_strcmp(text, min_sint32) == 0, "Check SDL_itoa(), expected: %s, got: %s", min_sint32, text);
    SDL_ltoa(is_64bit ? (long)SDL_MIN_SINT64 : (long)SDL_MIN_SINT32, text, 10);
    SDLTest_AssertCheck(SDL_strcmp(text, min_long) == 0, "Check SDL_ltoa(), expected: %s, got: %s", min_long, text);
    SDL_lltoa(SDL_MIN_SINT64, text, 10);
    SDLTest_AssertCheck(SDL_strcmp(text, min_sint64) == 0, "Check SDL_lltoa(), expected: %s, got: %s", min_sint64, text);

    SDL_ltoa(-1, text, 10);
    SDLTest_AssertCheck(SDL_strcmp(text, "-1") == 0, "Check SDL_ltoa(), expected: -1, got: %s", text);
    SDL_lltoa(SDL_MAX_SINT64, text, 10);
    SDLTest_AssertCheck(SDL_strcmp(text, "9223372036854775807") == 0, "Check SDL_lltoa(), expected: 9223372036854775807, got: %s", text);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_utf8strlcpy with every buffer size
 */
static int SDLCALL stdlib_utf8strlcpy(void *arg)
{
    /* U+0061, U+00E9, U+20AC and U+1F600 have one to four bytes */
    const char *inputs[] = {
        "\x61",
        "\xC3\xA9",
        "\xE2\x82\xAC",
        "\xF0\x9F\x98\x80",
        "\xF0\x9F\x98\x80\xE2\x82\xAC\xC3\xA9\x61",
        "\x61\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80"
    };
    char text[32];
    size_t result;
    size_t i;

    for (i = 0; i < SDL_arraysize(inputs); i++) {
        const char *input = inputs[i];
        const size_t length = SDL_strlen(input);
        size_t size;

        for (size = 1; size <= length + 2; size++) {
            /* The text can end before every byte that is the first one of a character */
            size_t expected = SDL_min(length, size - 1);
            while (((unsigned char)input[expected] & 0xC0) == 0x80) {
                --expected;
            }

            SDL_memset(text, '~', sizeof(text));
            result = SDL_utf8strlcpy(text, input, size);
            SDLTest_AssertPass("Call to SDL_utf8strlcpy(input %d) with buffer size %d", (int)i, (int)size);
            SDLTest_AssertCheck(result == expected, "Check result value, expected: %d, got: %d", (int)expected, (int)result);
            SDLTest_AssertCheck(SDL_memcmp(text, input, expected) == 0 && text[expected] == '\0', "Check text, expected the first %d bytes", (int)expected);
            SDLTest_AssertCheck(text[size] == '~', "Check that nothing was written after the buffer");
        }
    }

    /* A byte that doesn't belong to a character isn't a truncated character */
    result = SDL_utf8strlcpy(text, "\xC3\xA9\x80", sizeof(text));
    SDLTest_AssertCheck(result == 3, "Check result value, expected: 3, got: %d", (int)result);
    result = SDL_utf8strlcpy(text, "\x61\xC3\xA9\x80", sizeof(text));
    SDLTest_AssertCheck(result == 4, "Check result value, expected: 4, got: %d", (int)result);

    return TEST_COMPLETED;
}

/**
 * Call to SDL_StepUTF8 with codepoints around the largest one
 */
static int SDLCALL stdlib_StepUTF8Maximum(void *arg)
{
    const struct {
        const char *text;
        Uint32 codepoint; /* 0 if all of the bytes are invalid */
    } inputs[] = {
        { "\xF0\x90\x80\x80", 0x10000 },
        { "\xF3\xBF\xBF\xBF", 0xFFFFF },
        { "\xF4\x80\x80\x80", 0x100000 },
        { "\xF4\x8F\xBF\xBF", 0x10FFFF },
        { "\xF4\x90\x80\x80", 0 }, /* 0x110000 */
        { "\xF5\x80\x80\x80", 0 }, /* 0x140000 */
        { "\xF7\xBF\xBF\xBF", 0 }  /* 0x1FFFFF */
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(inputs); i++) {
        const char *text = inputs[i].text;
        const Uint32 expected = inputs[i].codepoint ? inputs[i].codepoint : SDL_INVALID_UNICODE_CODEPOINT;
        const size_t expected_advance = inputs[i].codepoint ? 4 : 1;
        const size_t expected_count = inputs[i].codepoint ? 1 : 4;
        const char *ptr = text;
        size_t length = 4;
        size_t count;
        Uint32 codepoint;

        codepoint = SDL_StepUTF8(&ptr, NULL);
        SDLTest_AssertPass("Call to SDL_StepUTF8(input %d, NULL)", (int)i);
        SDLTest_AssertCheck(codepoint == expected, "Check codepoint, expected: 0x%X, got: 0x%X", (unsigned int)expected, (unsigned int)codepoint);
        SDLTest_AssertCheck(ptr == text + expected_advance, "Check advance, expected: %d, got: %d", (int)expected_advance, (int)(ptr - text));

        ptr = text;
        codepoint = SDL_StepUTF8(&ptr, &length);
        SDLTest_AssertPass("Call to SDL_StepUTF8(input %d, 4)", (int)i);
        SDLTest_AssertCheck(codepoint == expected, "Check codepoint, expected: 0x%X, got: 0x%X", (unsigned int)expected, (unsigned int)codepoint);
        SDLTest_AssertCheck(ptr == text + expected_advance, "Check advance, expected: %d, got: %d", (int)expected_advance, (int)(ptr - text));
        SDLTest_AssertCheck(length == 4 - expected_advance, "Check length, expected: %d, got: %d", (int)(4 - expected_advance), (int)length);

        count = SDL_utf8strlen(text);
        SDLTest_AssertCheck(count == expected_count, "Check SDL_utf8strlen(), expected: %d, got: %d", (int)expected_count, (int)count);
    }

    return TEST_COMPLETED;
}

/**
 * Call to SDL_StepBackUTF8 with valid and invalid strings
 */
static int SDLCALL stdlib_StepBackUTF8(void *arg)
{
    const Uint32 invalid = SDL_INVALID_UNICODE_CODEPOINT;
    const struct {
        const char *text;
        Uint32 codepoints[7];
    } inputs[] = {
        { "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80", { 'a', 0xE9, 0x20AC, 0x1F600 } },
        { "a\x80", { 'a', invalid } },
        { "\xC3\xA9\x80", { 0xE9, invalid } },
        { "\xF0\x9F\x98\x80\x80\x80", { 0x1F600, invalid, invalid } },
        { "\x80\x80\x80\x80\x80\x80", { invalid, invalid, invalid, invalid, invalid, invalid } },
        { "ab\xF0\x9F\x98", { 'a', 'b', invalid, invalid, invalid } },
        { "\xE2\x82z", { invalid, invalid, 'z' } },
        { "\xC0\x80", { invalid, invalid } },
        { "\xED\xA0\x80", { invalid, invalid, invalid } }
    };
    const char with_null[] = { 'a', '\0', '\x80' };
    const char *ptr;
    Uint32 codepoint;
    size_t i;

    for (i = 0; i < SDL_arraysize(inputs); i++) {
        const char *text = inputs[i].text;
        size_t offsets[SDL_arraysize(inputs[i].codepoints)];
        int count = 0;
        int j;

        /* Going forward gives the same codepoints and says where they are */
        ptr = text;
        while (inputs[i].codepoints[count]) {
            offsets[count] = ptr - text;
            codepoint = SDL_StepUTF8(&ptr, NULL);
            SDLTest_AssertCheck(codepoint == inputs[i].codepoints[count], "Check SDL_StepUTF8() for input %d, expected: 0x%X, got: 0x%X",
                                (int)i, (unsigned int)inputs[i].codepoints[count], (unsigned int)codepoint);
            ++count;
        }
        SDLTest_AssertCheck(*ptr == '\0', "Check that this is the end of the text");

        ptr = text + SDL_strlen(text);
        for (j = count - 1; j >= 0; --j) {
            codepoint = SDL_StepBackUTF8(text, &ptr);
            SDLTest_AssertCheck(codepoint == inputs[i].codepoints[j], "Check SDL_StepBackUTF8() for input %d, expected: 0x%X, got: 0x%X",
                                (int)i, (unsigned int)inputs[i].codepoints[j], (unsigned int)codepoint);
            SDLTest_AssertCheck(ptr == text + offsets[j], "Check offset, expected: %d, got: %d", (int)offsets[j], (int)(ptr - text));
        }

        codepoint = SDL_StepBackUTF8(text, &ptr);
        SDLTest_AssertCheck(codepoint == 0, "Check SDL_StepBackUTF8() at the start of the text, expected: 0, got: 0x%X", (unsigned int)codepoint);
        SDLTest_AssertCheck(ptr == text, "Check that the pointer didn't change");
    }

    ptr = with_null + sizeof(with_null);
    codepoint = SDL_StepBackUTF8(with_null, &ptr);
    SDLTest_AssertCheck(codepoint == invalid, "Check invalid byte after a null character, expected: 0x%X, got: 0x%X", (unsigned int)invalid, (unsigned int)codepoint);
    SDLTest_AssertCheck(ptr == with_null + 2, "Check offset, expected: 2, got: %d", (int)(ptr - with_null));

    return TEST_COMPLETED;
}

/**
 * Call to SDL_strcasestr
 */
static int SDLCALL stdlib_strcasestr(void *arg)
{
    const struct {
        const char *haystack;
        const char *needle;
        int expected; /* -1 if it's not found */
    } inputs[] = {
        { "abcdef", "", 0 },
        { "", "", 0 },
        { "", "a", -1 },
        { "abcdef", "ABC", 0 },
        { "aABcdef", "abc", 1 },
        { "abcdef", "F", 5 },
        { "abcdef", "xyz", -1 },
        { "abcdef", "EFG", -1 },
        /* U+00C9 and U+00E9 */
        { "Caf\xC3\x89", "\xC3\xA9", 3 },
        /* U+00DF is the same as "ss" */
        { "Stra\xC3\x9F" "e", "SSE", 4 },
        { "Strasse", "a\xC3\x9F", 3 },
        { "Stra\xC3\x9F" "e", "sa", -1 },
        { "\xC3\x9F", "s", -1 },
        /* U+00DF has two bytes, but its upper case U+1E9E has three */
        { "Eine STRA\xE1\xBA\x9E" "E.", "stra\xC3\x9F" "e", 5 },
        { "Eine stra\xC3\x9F" "e.", "STRA\xE1\xBA\x9E" "E", 5 },
        /* U+212A is the sign for Kelvin, and U+212B the one for Angstrom */
        { "300 \xE2\x84\xAA", "300 k", 0 },
        { "300 \xE2\x84\xAA", "K", 4 },
        { "300 K", "300 \xE2\x84\xAA", 0 },
        { "\xE2\x84\xAB", "\xC3\xA5", 0 },
        /* U+0390 is the same as U+03B9 U+0308 U+0301 */
        { ".\xCE\xB9\xCC\x88\xCC\x81", "\xCE\x90", 1 },
        { ".\xCE\x90", "\xCE\xB9\xCC\x88\xCC\x81", 1 },
        { ".\xCE\xB9\xCC\x88", "\xCE\x90", -1 }
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(inputs); i++) {
        const char *haystack = inputs[i].haystack;
        const char *result = SDL_strcasestr(haystack, inputs[i].needle);
        const int offset = result ? (int)(result - haystack) : -1;

        SDLTest_AssertPass("Call to SDL_strcasestr(\"%s\", \"%s\")", haystack, inputs[i].needle);
        SDLTest_AssertCheck(offset == inputs[i].expected, "Check offset, expected: %d, got: %d", inputs[i].expected, offset);
    }

    return TEST_COMPLETED;
}

/* The key is at the start of an element, all other bytes are calculated from it. */
static int SDLCALL compareFirstInt(void *userdata, const void *a, const void *b)
{
    int key_a, key_b;

    ++*(int *)userdata;
    SDL_memcpy(&key_a, a, sizeof(key_a));
    SDL_memcpy(&key_b, b, sizeof(key_b));
    return (key_a > key_b) - (key_a < key_b);
}

static void fillElement(Uint8 *element, int key, size_t size)
{
    size_t i;

    SDL_memcpy(element, &key, sizeof(key));
    for (i = sizeof(key); i < size; i++) {
        element[i] = (Uint8)(key * 7 + (int)i);
    }
}

/**
 * Call to SDL_qsort_r while there is no memory
 */
static int SDLCALL stdlib_qsortOutOfMemory(void *arg)
{
    static const size_t sizes[] = { sizeof(int), sizeof(int) + 1, 3 * sizeof(int), 40, 1000 };
    static const int counts[] = { 1, 2, 3, 4, 12, 13, 100, 1000 };
    size_t i, j;

    for (i = 0; i < SDL_arraysize(sizes); i++) {
        for (j = 0; j < SDL_arraysize(counts); j++) {
            const size_t size = sizes[i];
            const int count = counts[j];
            /* One more element at each end, which must not change */
            Uint8 *memory = (Uint8 *)SDL_malloc((count + 2) * size);
            Uint8 *expected = (Uint8 *)SDL_malloc((count + 2) * size);
            Uint8 *array = memory + size;
            int num_compared = 0;
            int k;

            SDLTest_AssertCheck(memory && expected, "Check that there is memory for the test");
            if (!memory || !expected) {
                SDL_free(memory);
                SDL_free(expected);
                return TEST_ABORTED;
            }

            /* 7919 is a prime number, so this gives every key from 0 to count - 1 in a mixed up order */
            fillElement(memory, 1000000, size);
            for (k = 0; k < count; k++) {
                fillElement(array + k * size, (k * 7919 + 5) % count, size);
            }
            fillElement(array + count * size, -1000000, size);

            fillElement(expected, 1000000, size);
            for (k = 0; k < count; k++) {
                fillElement(expected + (k + 1) * size, k, size);
            }
            fillElement(expected + (count + 1) * size, -1000000, size);

            FailAllocation(0);
            SDL_qsort_r(array, count, size, compareFirstInt, &num_compared);
            RestoreAllocations();
            SDLTest_AssertCheck(SDL_memcmp(memory, expected, (count + 2) * size) == 0,
                                "Check that %d elements of %d bytes are sorted", count, (int)size);
            SDLTest_AssertCheck(num_compared <= count * 25, "Check number of comparisons, expected: at most %d, got: %d", count * 25, num_compared);

            SDL_free(memory);
            SDL_free(expected);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Call to SDL_memset2 and SDL_memset4 across lengths, alignments, and high-bit patterns
 */
static int SDLCALL stdlib_memset2And4(void *arg)
{
    static const Uint16 patterns2[] = { 0x0000, 0x1234, 0x8001, 0xBEEF, 0xFFFF };
    static const Uint32 patterns4[] = { 0x00000000u, 0x12345678u, 0x80000001u, 0xCAFEBABEu, 0xFFFFFFFFu };
    Uint8 buf[384];
    size_t align, count, p, i;

    for (p = 0; p < SDL_arraysize(patterns2); ++p) {
        const Uint16 val = patterns2[p];
        for (align = 0; align < 16; ++align) {
            for (count = 0; count <= 67; ++count) {
                Uint8 *dst = buf + 16 + align;
                void *ret;
                SDL_memset(buf, 0xA5, sizeof(buf));
                ret = SDL_memset2(dst, val, count);
                if (ret != dst) {
                    SDLTest_AssertCheck(ret == dst, "SDL_memset2 returned unexpected pointer");
                    return TEST_COMPLETED;
                }
                for (i = 0; i < 16 + align; ++i) {
                    if (buf[i] != 0xA5) {
                        SDLTest_AssertCheck(buf[i] == 0xA5, "SDL_memset2 overwrote leading guard byte at %u", (unsigned)i);
                        return TEST_COMPLETED;
                    }
                }
                for (i = 0; i < count; ++i) {
                    Uint16 got = 0;
                    SDL_memcpy(&got, dst + i * sizeof(Uint16), sizeof(Uint16));
                    if (got != val) {
                        SDLTest_AssertCheck(got == val, "SDL_memset2 mismatch at word %u (align=%u, count=%u): got 0x%04x expected 0x%04x", (unsigned)i, (unsigned)align, (unsigned)count, (unsigned)got, (unsigned)val);
                        return TEST_COMPLETED;
                    }
                }
                for (i = 16 + align + count * sizeof(Uint16); i < sizeof(buf); ++i) {
                    if (buf[i] != 0xA5) {
                        SDLTest_AssertCheck(buf[i] == 0xA5, "SDL_memset2 overwrote trailing guard byte at %u", (unsigned)i);
                        return TEST_COMPLETED;
                    }
                }
            }
        }
    }
    SDLTest_AssertPass("SDL_memset2 passed all alignment, length, and pattern checks");

    for (p = 0; p < SDL_arraysize(patterns4); ++p) {
        const Uint32 val = patterns4[p];
        for (align = 0; align < 16; ++align) {
            for (count = 0; count <= 67; ++count) {
                Uint8 *dst = buf + 16 + align;
                void *ret;
                SDL_memset(buf, 0x5A, sizeof(buf));
                ret = SDL_memset4(dst, val, count);
                if (ret != dst) {
                    SDLTest_AssertCheck(ret == dst, "SDL_memset4 returned unexpected pointer");
                    return TEST_COMPLETED;
                }
                for (i = 0; i < 16 + align; ++i) {
                    if (buf[i] != 0x5A) {
                        SDLTest_AssertCheck(buf[i] == 0x5A, "SDL_memset4 overwrote leading guard byte at %u", (unsigned)i);
                        return TEST_COMPLETED;
                    }
                }
                for (i = 0; i < count; ++i) {
                    Uint32 got = 0;
                    SDL_memcpy(&got, dst + i * sizeof(Uint32), sizeof(Uint32));
                    if (got != val) {
                        SDLTest_AssertCheck(got == val, "SDL_memset4 mismatch at dword %u (align=%u, count=%u): got 0x%08x expected 0x%08x", (unsigned)i, (unsigned)align, (unsigned)count, (unsigned)got, (unsigned)val);
                        return TEST_COMPLETED;
                    }
                }
                for (i = 16 + align + count * sizeof(Uint32); i < sizeof(buf); ++i) {
                    if (buf[i] != 0x5A) {
                        SDLTest_AssertCheck(buf[i] == 0x5A, "SDL_memset4 overwrote trailing guard byte at %u", (unsigned)i);
                        return TEST_COMPLETED;
                    }
                }
            }
        }
    }
    SDLTest_AssertPass("SDL_memset4 passed all alignment, length, and pattern checks");

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Standard C routine test cases */
static const SDLTest_TestCaseReference stdlibTest_strnlen = {
    stdlib_strnlen, "stdlib_strnlen", "Call to SDL_strnlen", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strlcpy = {
    stdlib_strlcpy, "stdlib_strlcpy", "Call to SDL_strlcpy", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strstr = {
    stdlib_strstr, "stdlib_strstr", "Call to SDL_strstr", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_snprintf = {
    stdlib_snprintf, "stdlib_snprintf", "Call to SDL_snprintf", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_swprintf = {
    stdlib_swprintf, "stdlib_swprintf", "Call to SDL_swprintf", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_swprintfZeroLength = {
    stdlib_swprintfZeroLength, "stdlib_swprintfZeroLength", "Call to SDL_swprintf with a buffer size of zero", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_swprintfWideArguments = {
    stdlib_swprintfWideArguments, "stdlib_swprintfWideArguments", "Call to SDL_swprintf with wide arguments that are not ASCII", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_swprintfNullCharacter = {
    stdlib_swprintfNullCharacter, "stdlib_swprintfNullCharacter", "Call to SDL_swprintf with a text that contains null characters", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_getsetenv = {
    stdlib_getsetenv, "stdlib_getsetenv", "Call to SDL_GetEnvironmentVariable and SDL_SetEnvironmentVariable", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_sscanf = {
    stdlib_sscanf, "stdlib_sscanf", "Call to SDL_sscanf", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_aligned_alloc = {
    stdlib_aligned_alloc, "stdlib_aligned_alloc", "Call to SDL_aligned_alloc", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_copypStatement = {
    stdlib_copypStatement, "stdlib_copypStatement", "Use of SDL_copyp as the body of statements without braces", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTestOverflow = {
    stdlib_overflow, "stdlib_overflow", "Overflow detection", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_iconv = {
    stdlib_iconv, "stdlib_iconv", "Calls to SDL_iconv", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strpbrk = {
    stdlib_strpbrk, "stdlib_strpbrk", "Calls to SDL_strpbrk", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_wcstox = {
    stdlib_wcstox, "stdlib_wcstox", "Calls to SDL_wcstol, SDL_wcstoul, SDL_wcstoll, and SDL_wcstoull", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strtox = {
    stdlib_strtox, "stdlib_strtox", "Calls to SDL_strtol, SDL_strtoul, SDL_strtoll and SDL_strtoull", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strtod = {
    stdlib_strtod, "stdlib_strtod", "Calls to SDL_strtod", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_itoaSmallestNumber = {
    stdlib_itoaSmallestNumber, "stdlib_itoaSmallestNumber", "Calls to SDL_itoa, SDL_ltoa and SDL_lltoa with the smallest numbers", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_utf8strlcpy = {
    stdlib_utf8strlcpy, "stdlib_utf8strlcpy", "Call to SDL_utf8strlcpy with every buffer size", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_StepUTF8Maximum = {
    stdlib_StepUTF8Maximum, "stdlib_StepUTF8Maximum", "Call to SDL_StepUTF8 with codepoints around the largest one", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_StepBackUTF8 = {
    stdlib_StepBackUTF8, "stdlib_StepBackUTF8", "Call to SDL_StepBackUTF8 with valid and invalid strings", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_strcasestr = {
    stdlib_strcasestr, "stdlib_strcasestr", "Call to SDL_strcasestr", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_qsortOutOfMemory = {
    stdlib_qsortOutOfMemory, "stdlib_qsortOutOfMemory", "Call to SDL_qsort_r while there is no memory", TEST_ENABLED
};

static const SDLTest_TestCaseReference stdlibTest_memset2And4 = {
    stdlib_memset2And4, "stdlib_memset2And4", "Call to SDL_memset2 and SDL_memset4 across lengths and alignments", TEST_ENABLED
};

/* Sequence of Standard C routine test cases */
static const SDLTest_TestCaseReference *stdlibTests[] = {
    &stdlibTest_strnlen,
    &stdlibTest_strlcpy,
    &stdlibTest_strstr,
    &stdlibTest_snprintf,
    &stdlibTest_swprintf,
    &stdlibTest_swprintfZeroLength,
    &stdlibTest_swprintfWideArguments,
    &stdlibTest_swprintfNullCharacter,
    &stdlibTest_getsetenv,
    &stdlibTest_sscanf,
    &stdlibTest_aligned_alloc,
    &stdlibTest_copypStatement,
    &stdlibTestOverflow,
    &stdlibTest_iconv,
    &stdlibTest_strpbrk,
    &stdlibTest_wcstox,
    &stdlibTest_strtox,
    &stdlibTest_strtod,
    &stdlibTest_itoaSmallestNumber,
    &stdlibTest_utf8strlcpy,
    &stdlibTest_StepUTF8Maximum,
    &stdlibTest_StepBackUTF8,
    &stdlibTest_strcasestr,
    &stdlibTest_qsortOutOfMemory,
    &stdlibTest_memset2And4,
    NULL
};

/* Standard C routine test suite (global) */
SDLTest_TestSuiteReference stdlibTestSuite = {
    "Stdlib",
    NULL,
    stdlibTests,
    NULL
};
