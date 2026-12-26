/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL's own SDL_vsscanf(), SDL_strtol(), SDL_strtod() and similar functions, which
 * are used on platforms where the C library doesn't have them.
 *
 * This file defines everything that is in SDL_string.c, so the linker doesn't
 * take that file from the library and all of SDL uses these functions here.
 */
#include "SDL_internal.h"

#undef HAVE_VSSCANF
#undef HAVE_STRTOL
#undef HAVE_STRTOUL
#undef HAVE_STRTOLL
#undef HAVE_STRTOULL
#undef HAVE_STRTOD
#undef HAVE_ATOI
#undef HAVE_ATOF
#undef HAVE_WCSTOL
#undef HAVE_WCSTOUL
#undef HAVE_WCSTOLL
#undef HAVE_WCSTOULL
#include "../../../src/stdlib/SDL_string.c"

#include "regression.h"

#include <math.h>

/* SDL_sscanf() without compiler warnings about the format */
static int scan(const char *text, const char *fmt, ...)
{
    va_list ap;
    int result;

    va_start(ap, fmt);
    result = SDL_vsscanf(text, fmt, ap);
    va_end(ap);
    return result;
}

/* Checks the text in an array that was filled with '~' before. Nothing else may have changed. */
static void check_text(int line, char *array, size_t size, const char *expected, size_t length)
{
    size_t i;

    REQUIRE(length < size);
    for (i = length; i < size && array[i] == '~'; ++i) {
    }
    if (memcmp(array, expected, length) != 0 || i < size) {
        ++regression_failures;
        array[size - 1] = '\0';
        printf("%s:%d: check failed: the text is \"%s\", expected \"%s\"%s\n",
               __FILE__, line, array, expected, (i < size) ? " and nothing after it" : "");
        fflush(stdout);
    }
    memset(array, '~', size);
}

/* The array has a string, or characters without a null terminator */
#define CHECK_STRING(array, expected) check_text(__LINE__, array, sizeof(array), expected, strlen(expected) + 1)
#define CHECK_CHARS(array, expected) check_text(__LINE__, array, sizeof(array), expected, strlen(expected))

/* The documentation doesn't promise a precision */
static void check_float(int line, const char *text, double actual, double expected)
{
    if (!(fabs(actual - expected) <= fabs(expected) * 1e-12)) {
        ++regression_failures;
        printf("%s:%d: check failed: \"%s\" is %.17g, expected %.17g\n", __FILE__, line, text, actual, expected);
        fflush(stdout);
    }
}

#define CHECK_FLOAT(text, actual, expected) check_float(__LINE__, text, actual, expected)

static void end_of_text(void)
{
    /* What follows the null terminator belongs to someone else */
    const char text[] = "name\0SECRET, SECRET";
    char word[32];
    int length;
    int number;

    memset(word, '~', sizeof(word));

    CHECK_INT(scan(text, "%s", word), 1);
    CHECK_STRING(word, "name");
    CHECK_INT(scan(text, "%31s", word), 1);
    CHECK_STRING(word, "name");
    CHECK_INT(scan(text, "%[^,]", word), 1);
    CHECK_STRING(word, "name");
    CHECK_INT(scan(text, "%31[^,]", word), 1);
    CHECK_STRING(word, "name");
    CHECK_INT(scan(text, "%[a-z]", word), 1);
    CHECK_STRING(word, "name");

    length = -1;
    CHECK_INT(scan(text, "%*s%n", &length), 0);
    CHECK_INT(length, 4);
    length = -1;
    CHECK_INT(scan(text, "%*[^,]%n", &length), 0);
    CHECK_INT(length, 4);

    /* The width is still a limit */
    CHECK_INT(scan(text, "%3s", word), 1);
    CHECK_STRING(word, "nam");
    CHECK_INT(scan(text, "%3[^,]", word), 1);
    CHECK_STRING(word, "nam");
    CHECK_INT(scan(text, "%4c", word), 1);
    CHECK_CHARS(word, "name");

    /* "%8c" matches exactly eight characters */
    CHECK_INT(scan(text, "%8c", word), 0);
    CHECK(memchr(word, 'S', sizeof(word)) == NULL);
    memset(word, '~', sizeof(word));

    /* There is nothing left for the second conversion */
    number = -1;
    CHECK_INT(scan("7\0. ", "%d%s", &number, word), 1);
    CHECK_INT(number, 7);
    CHECK_INT(scan("8 \0.,", "%d %[^,]", &number, word), 1);
    CHECK_INT(number, 8);
    CHECK_INT(scan("9", "%d%c", &number, word), 1);
    CHECK_INT(number, 9);
    CHECK_CHARS(word, "");

    /* It is an error if the text ends before the first conversion */
    CHECK_INT(scan("", "%s", word), -1);
    CHECK_INT(scan("  \0. ", "%s", word), -1);
    CHECK_INT(scan("  \0. ", "%*s"), -1);
    CHECK_INT(scan("id=\0.,", "id=%[^,]", word), -1);
    CHECK_INT(scan("id=", "id=%c", word), -1);
    CHECK_INT(scan("id", "id=%s", word), -1);
    CHECK_INT(scan("id", "id%%%s", word), -1);
    CHECK_INT(scan("ie=", "id=%s", word), 0);
    CHECK_INT(scan("id=", "id="), 0);
    CHECK_CHARS(word, "");
}

static void mismatch_ends_scan(void)
{
    /* None of the first conversions accepts a 'w' */
    static const char *formats[] = {
        "%d%31s", "%i%31s", "%u%31s", "%x%31s", "%X%31s", "%o%31s",
        "%hd%31s", "%hx%31s", "%ld%31s", "%lu%31s", "%lld%31s", "%llu%31s", "%I64d%31s", "%zd%31s", "%zu%31s",
        "%p%31s", "%f%31s", "%[0-9]%31s", "%[^a-z]%31s"
    };
    union
    {
        int number;
        void *pointer;
        char bytes[32];
    } first;
    char second[32];
    int a = -1, b = -1;
    size_t i;

    memset(&first, '~', sizeof(first));
    memset(second, '~', sizeof(second));

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int failures = regression_failures;

        CHECK_INT(scan("word", formats[i], &first, second), 0);
        CHECK_CHARS(first.bytes, "");
        CHECK_CHARS(second, "");
        if (regression_failures != failures) {
            printf("... with \"%s\"\n", formats[i]);
        }
    }

    CHECK_INT(scan("word", "%*d%31s", second), 0);
    CHECK_CHARS(second, "");
    CHECK_INT(scan("word", "%*[0-9]%31s", second), 0);
    CHECK_CHARS(second, "");

    CHECK_INT(scan("x640", "%dx%d", &a, &b), 0);
    CHECK_INT(a, -1);
    CHECK_INT(b, -1);
    CHECK_INT(scan("640x480", "%dx%d", &a, &b), 2);
    CHECK_INT(a, 640);
    CHECK_INT(b, 480);
    CHECK_INT(scan("1,x,3", "%d,%d,%d", &a, &b, &b), 1);
    CHECK_INT(a, 1);
    CHECK_INT(b, 480);

    /* The text can also end where a number is expected */
    CHECK_INT(scan("2,", "%d,%d", &a, &b), 1);
    CHECK_INT(a, 2);
    CHECK_INT(b, 480);
    CHECK_INT(scan("  ", "%d", &b), -1);
    CHECK_INT(b, 480);
}

static void char_size(void)
{
    static const char *formats[] = { "%hhd", "%hhi", "%hhu", "%hhx", "%hhX", "%hho", "%*d%hhn" };
    Uint8 color[4] = { 0, 0, 0, 0xEE };
    signed char number[2] = { 0, 0x55 };
    short short_number[2] = { 0, 0x5555 };
    size_t i;

    CHECK_INT(scan("10ff7f", "%2hhx%2hhx%2hhx", &color[0], &color[1], &color[2]), 3);
    CHECK_INT(color[0], 0x10);
    CHECK_INT(color[1], 0xff);
    CHECK_INT(color[2], 0x7f);
    CHECK_INT(color[3], 0xEE);

    CHECK_INT(scan("-5", "%hhd", &number[0]), 1);
    CHECK_INT(number[0], -5);
    CHECK_INT(number[1], 0x55);

    /* The number is 1 in all of these, and so is its length */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        number[0] = 0;
        CHECK_INT(scan("1", formats[i], &number[0]), (formats[i][1] == '*') ? 0 : 1);
        CHECK_INT(number[0], 1);
        CHECK_INT(number[1], 0x55);
    }

    CHECK_INT(scan("-300", "%hd", &short_number[0]), 1);
    CHECK_INT(short_number[0], -300);
    CHECK_INT(short_number[1], 0x5555);
}

static void format_after_char(void)
{
    char chars[8];
    char key = '~', value = '~';
    int number = -1;

    memset(chars, '~', sizeof(chars));

    CHECK_INT(scan("ab", "%c%c", &key, &value), 2);
    CHECK_INT(key, 'a');
    CHECK_INT(value, 'b');
    CHECK_INT(scan("xcz", "%c%c", &key, &value), 2);
    CHECK_INT(key, 'x');
    CHECK_INT(value, 'c');

    CHECK_INT(scan("n=12", "%c=%d", &key, &number), 2);
    CHECK_INT(key, 'n');
    CHECK_INT(number, 12);
    CHECK_INT(scan("ab:13", "%2c:%d", chars, &number), 2);
    CHECK_CHARS(chars, "ab");
    CHECK_INT(number, 13);
    CHECK_INT(scan("#14", "%*c%d", &number), 1);
    CHECK_INT(number, 14);

    /* Unlike other conversions, this one doesn't skip white space */
    CHECK_INT(scan(" b", "%c%c", &key, &value), 2);
    CHECK_INT(key, ' ');
    CHECK_INT(value, 'b');
}

static void digits_beyond_base(void)
{
    /* The number ends at the first character that is not a digit in this base */
    static const struct
    {
        const char *text;
        int base;
        int value;
        int length;
    } numbers[] = {
        { "129", 8, 10, 2 },
        { "102", 2, 2, 2 },
        { "45", 4, 0, 0 },
        { "19", 9, 1, 1 },
        { "-778", 8, -63, 3 },
        { "08", 0, 0, 1 },
        { " -0189", 0, -1, 4 },
        { "1a", 10, 1, 1 },

        { "777", 8, 511, 3 },
        { "0777", 0, 511, 4 },
        { "00", 0, 0, 2 },
        { "0", 0, 0, 1 },
        { "10", 2, 2, 2 },
        { "89", 10, 89, 2 },
        { "89", 0, 89, 2 },
        { "9aB", 11, 109, 2 },
        { "z9", 36, 1269, 2 },
        { "0x1fg", 0, 31, 4 }
    };
    int first = -1, second = -1;
    size_t i;

    for (i = 0; i < SDL_arraysize(numbers); ++i) {
        const char *text = numbers[i].text;
        const int base = numbers[i].base;
        const int value = numbers[i].value;
        const int length = numbers[i].length;
        const int failures = regression_failures;
        wchar_t wide[16];
        wchar_t *wide_end;
        char *end;
        size_t j;

        for (j = 0; j <= strlen(text); ++j) {
            wide[j] = (wchar_t)text[j];
        }

        CHECK_INT(SDL_strtol(text, &end, base), value);
        CHECK_INT(end - text, length);
        CHECK(SDL_strtoul(text, &end, base) == (unsigned long)(long)value);
        CHECK_INT(end - text, length);
        CHECK_INT(SDL_strtoll(text, &end, base), value);
        CHECK_INT(end - text, length);
        CHECK(SDL_strtoull(text, &end, base) == (unsigned long long)(long long)value);
        CHECK_INT(end - text, length);

        CHECK_INT(SDL_wcstol(wide, &wide_end, base), value);
        CHECK_INT(wide_end - wide, length);
        CHECK(SDL_wcstoul(wide, &wide_end, base) == (unsigned long)(long)value);
        CHECK_INT(wide_end - wide, length);
        CHECK_INT(SDL_wcstoll(wide, &wide_end, base), value);
        CHECK_INT(wide_end - wide, length);
        CHECK(SDL_wcstoull(wide, &wide_end, base) == (unsigned long long)(long long)value);
        CHECK_INT(wide_end - wide, length);

        if (regression_failures != failures) {
            printf("... with \"%s\" in base %d\n", text, base);
        }
    }

    CHECK_INT(scan("129", "%o%d", &first, &second), 2);
    CHECK_INT(first, 10);
    CHECK_INT(second, 9);
    CHECK_INT(scan("08", "%i%d", &first, &second), 2);
    CHECK_INT(first, 0);
    CHECK_INT(second, 8);
}

static void leading_decimal_point(void)
{
    static const struct
    {
        const char *text;
        double value;
        int length;
    } numbers[] = {
        { ".75", 0.75, 3 },
        { "-.5x", -0.5, 3 },
        { "+.25", 0.25, 4 },
        { " .5", 0.5, 3 },
        { ".5.5", 0.5, 2 },
        { "0.75", 0.75, 4 },
        { "-12.5", -12.5, 5 },
        { "3.", 3.0, 2 },
        { "3", 3.0, 1 },

        /* These are not numbers */
        { ".", 0.0, 0 },
        { "-.", 0.0, 0 },
        { ".x5", 0.0, 0 },
        { "..5", 0.0, 0 }
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(numbers); ++i) {
        const char *text = numbers[i].text;
        const double value = numbers[i].value;
        const int length = numbers[i].length;
        float number = 99.0f;
        char *end;

        CHECK_FLOAT(text, SDL_strtod(text, &end), value);
        CHECK_INT(end - text, length);
        CHECK_FLOAT(text, SDL_atof(text), value);
        CHECK_INT(scan(text, "%f", &number), length ? 1 : 0);
        CHECK_FLOAT(text, number, length ? value : 99.0);
    }
}

static void large_float(void)
{
    static const struct
    {
        const char *text;
        double value;
    } numbers[] = {
        { "18446744073709551615", 18446744073709551615.0 },
        { "18446744073709551616", 18446744073709551616.0 },
        { "100000000000000000000", 1e20 },
        { "-36893488147419103232.75", -36893488147419103232.75 },
        { "123456789012345678901234567890", 123456789012345678901234567890.0 },
        { "1000000000000000000000000000000000000000000000000000000000000", 1e60 },
        { "1234567890123456789", 1234567890123456789.0 },
        { "0000000000000000000000000000000000012.5", 12.5 },
        { "0", 0.0 }
    };
    float number = 0.0f;
    size_t i;

    for (i = 0; i < SDL_arraysize(numbers); ++i) {
        const char *text = numbers[i].text;
        char *end;

        CHECK_FLOAT(text, SDL_strtod(text, &end), numbers[i].value);
        CHECK_INT(end - text, strlen(text));
        CHECK_FLOAT(text, SDL_atof(text), numbers[i].value);
    }

    /* 2^100 is a large number that a float can store */
    CHECK_INT(scan("1267650600228229401496703205376", "%f", &number), 1);
    CHECK_FLOAT("2^100", number, 1267650600228229401496703205376.0);
}

static void double_size(void)
{
    double number = -7.0;
    float small_numbers[2] = { -7.0f, 99.0f };
    int integer = -1;

    CHECK_INT(scan("2.75", "%lf", &number), 1);
    CHECK_FLOAT("2.75", number, 2.75);
    CHECK_INT(scan("-0.125,4", "%lf,%d", &number, &integer), 2);
    CHECK_FLOAT("-0.125", number, -0.125);
    CHECK_INT(integer, 4);

    CHECK_INT(scan("2.75", "%f", &small_numbers[0]), 1);
    CHECK_FLOAT("2.75", small_numbers[0], 2.75);
    CHECK_FLOAT("the next float", small_numbers[1], 99.0);
}

static void width_includes_prefix(void)
{
    static const char *formats[] = {
        "%1d", "%1i", "%1u", "%1x", "%1X", "%1o", "%1hhd", "%1hd", "%1ld", "%1lu", "%1lld", "%1llu", "%1zd", "%1zu"
    };
    long long number;
    int a = -1, b = -1;
    char c = '~';
    size_t i;

    /* A sign alone is not a number */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        number = 99;
        CHECK_INT(scan("-4", formats[i], &number), 0);
        CHECK_INT(scan("+4", formats[i], &number), 0);
        CHECK_INT(number, 99);
    }

    CHECK_INT(scan("-42", "%1d%d", &a, &b), 0);
    CHECK_INT(a, -1);
    CHECK_INT(b, -1);
    CHECK_INT(scan("-42", "%2d%d", &a, &b), 2);
    CHECK_INT(a, -4);
    CHECK_INT(b, 2);
    CHECK_INT(scan("-42", "%3d", &a), 1);
    CHECK_INT(a, -42);

    /* Neither is a prefix */
    a = b = -1;
    CHECK_INT(scan("0x7f", "%2x%x", &a, &b), 0);
    CHECK_INT(scan("-0x7f", "%3x%x", &a, &b), 0);
    CHECK_INT(a, -1);
    CHECK_INT(b, -1);
    CHECK_INT(scan("0x7f", "%3x%x", &a, &b), 2);
    CHECK_INT(a, 7);
    CHECK_INT(b, 15);
    CHECK_INT(scan("-0x7f", "%4i%x", &a, &b), 2);
    CHECK_INT(a, -7);
    CHECK_INT(b, 15);
    CHECK_INT(scan("0x7f", "%x", &a), 1);
    CHECK_INT(a, 127);

    /* The prefix doesn't fit, so this is only the zero */
    CHECK_INT(scan("0x7f", "%1x%c", &a, &c), 2);
    CHECK_INT(a, 0);
    CHECK_INT(c, 'x');
    CHECK_INT(scan("-0x7f", "%2i%c", &a, &c), 2);
    CHECK_INT(a, 0);
    CHECK_INT(c, 'x');

    /* The prefix needs a digit, with and without a width. For SDL_strtol() the zero is a number. */
    a = -1;
    CHECK_INT(scan("0xg", "%x", &a), 0);
    CHECK_INT(scan("0xg", "%3x", &a), 0);
    CHECK_INT(a, -1);
    {
        const char *text = "0xg";
        char *end;
        CHECK_INT(SDL_strtol(text, &end, 16), 0);
        CHECK_INT(end - text, 1);
    }
}

static void float_and_pointer_width(void)
{
    static const struct
    {
        const char *text;
        const char *format;
        double first;
        double second;
    } numbers[] = {
        { "12345", "%3f%f", 123.0, 45.0 },
        { "1.25", "%1f%f", 1.0, 0.25 },
        { "1.25", "%2f%f", 1.0, 25.0 },
        { "1.25", "%3f%f", 1.2, 5.0 },
        { "-1.25", "%2f%f", -1.0, 0.25 },
        { ".125", "%2f%f", 0.1, 25.0 },
        { "1.25 3", "%9f%9f", 1.25, 3.0 },
        { "123456789012345678901234567890", "%21f%f", 123456789012345678901.0, 234567890.0 },
        { "123456789012345678901", "%19f%f", 1234567890123456789.0, 1.0 }
    };
    void *pointer = NULL;
    int number = -1;
    float value = 99.0f;
    size_t i;

    for (i = 0; i < SDL_arraysize(numbers); ++i) {
        float first = 99.0f, second = 99.0f;

        CHECK_INT(scan(numbers[i].text, numbers[i].format, &first, &second), 2);
        CHECK_FLOAT(numbers[i].text, first, (float)numbers[i].first);
        CHECK_FLOAT(numbers[i].text, second, (float)numbers[i].second);
    }

    /* A sign or a decimal point alone is not a number */
    CHECK_INT(scan("-1", "%1f", &value), 0);
    CHECK_INT(scan(".5", "%1f", &value), 0);
    CHECK_INT(scan("-.5", "%2f", &value), 0);
    CHECK_FLOAT("no number", value, 99.0);

    CHECK_INT(scan("1234", "%2p%x", &pointer, &number), 2);
    CHECK(pointer == (void *)(uintptr_t)0x12);
    CHECK_INT(number, 0x34);
    CHECK_INT(scan("0x1234", "%4p%x", &pointer, &number), 2);
    CHECK(pointer == (void *)(uintptr_t)0x12);
    CHECK_INT(number, 0x34);
    CHECK_INT(scan("0x1234", "%p", &pointer), 1);
    CHECK(pointer == (void *)(uintptr_t)0x1234);
}

static void white_space_in_format(void)
{
    static const char spaces[] = " \t\n\v\f\r";
    char word[8];
    size_t i;

    memset(word, '~', sizeof(word));

    /* Each of them matches any amount of any white space, and also none */
    for (i = 0; i < sizeof(spaces) - 1; ++i) {
        char format[] = "a?%1[a-z]%n";
        int length = -1;

        format[1] = spaces[i];
        CHECK_INT(scan("a \t\r\n b", format, word, &length), 1);
        CHECK_STRING(word, "b");
        CHECK_INT(length, 7);
        CHECK_INT(scan("ab", format, word, &length), 1);
        CHECK_STRING(word, "b");
        CHECK_INT(length, 2);
        CHECK_INT(scan("a,b", format, word, &length), 0);
        CHECK_CHARS(word, "");
    }
    {
        int a = -1, b = -1;

        CHECK_INT(scan("3   4", "%d\t%d", &a, &b), 2);
        CHECK_INT(a, 3);
        CHECK_INT(b, 4);
        CHECK_INT(scan("5\n6", "%d\r\n%d", &a, &b), 2);
        CHECK_INT(a, 5);
        CHECK_INT(b, 6);
    }
}

static void unknown_conversion(void)
{
    static const char *float_formats[] = { "%a,%d", "%A,%d", "%e,%d", "%E,%d", "%f,%d", "%F,%d", "%g,%d", "%G,%d" };
    static const char *unsupported_formats[] = { "%Lf,%d", "%lc,%d", "%y,%d", "%,%d" };
    static const char incomplete_formats[][8] = { "%\0%d", "%5\0%d", "%l\0%d", "%*\0%d", "%[1\0%d" };
    double number = -7.0;
    long long large = -7;
    ptrdiff_t difference = -7;
    int second = -1;
    size_t i;

    /* All of them accept the same numbers */
    for (i = 0; i < SDL_arraysize(float_formats); ++i) {
        float value = -7.0f;

        second = -1;
        CHECK_INT(scan("1.5,2", float_formats[i], &value, &second), 2);
        CHECK_FLOAT(float_formats[i], value, 1.5);
        CHECK_INT(second, 2);
    }
    CHECK_INT(scan("2.5,3", "%lg,%d", &number, &second), 2);
    CHECK_FLOAT("%lg", number, 2.5);
    CHECK_INT(second, 3);

    CHECK_INT(scan("-5000000000,4", "%jd,%d", &large, &second), 2);
    CHECK_INT(large, -5000000000LL);
    CHECK_INT(second, 4);
    CHECK_INT(scan("-5,5", "%td,%d", &difference, &second), 2);
    CHECK_INT(difference, -5);
    CHECK_INT(second, 5);

    /* The scan ends at a conversion that isn't supported. Its argument doesn't go to the next one. */
    for (i = 0; i < SDL_arraysize(unsupported_formats); ++i) {
        char first[32];

        memset(first, '~', sizeof(first));
        second = -1;
        CHECK_INT(scan("1,2", unsupported_formats[i], first, &second), 0);
        CHECK_CHARS(first, "");
        CHECK_INT(second, -1);
    }

    /* Nothing is read after the end of the format */
    for (i = 0; i < SDL_arraysize(incomplete_formats); ++i) {
        second = -1;
        CHECK_INT(scan("12", incomplete_formats[i], &second), 0);
        CHECK_INT(second, -1);
    }
}

static void wide_string(void)
{
    static const char *formats[] = { "%ls", "%7ls", "%l[a-z]", "%7l[^,]" };
    wchar_t word[8];
    char narrow[8];
    size_t i;

    /* These aren't implemented. That's fine, but then they must not report a success. */
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int failures = regression_failures;
        int result;

        SDL_memset(word, 0, sizeof(word));
        result = scan("name", formats[i], word);
        if (result == 1) {
            CHECK(word[0] == L'n' && word[1] == L'a' && word[2] == L'm' && word[3] == L'e' && word[4] == L'\0');
        } else {
            CHECK_INT(result, 0);
            CHECK(word[0] == L'\0');
        }
        if (regression_failures != failures) {
            printf("... with \"%s\"\n", formats[i]);
        }
    }

    /* The size doesn't matter if nothing is stored */
    CHECK_INT(scan("name,x", "%*l[a-z],%s", narrow), 1);
    CHECK_INT(strcmp(narrow, "x"), 0);
    CHECK_INT(scan("name y", "%*ls%s", narrow), 1);
    CHECK_INT(strcmp(narrow, "y"), 0);
    CHECK_INT(scan("name", "%hs", narrow), 1);
    CHECK_INT(strcmp(narrow, "name"), 0);
}

static void bracket_in_set(void)
{
    char first[16], second[16];

    memset(first, '~', sizeof(first));
    memset(second, '~', sizeof(second));

    /* A ']' at the start is a member of the set */
    CHECK_INT(scan("]]x", "%15[]]", first), 1);
    CHECK_STRING(first, "]]");
    CHECK_INT(scan("a]b", "%[]a]%[b]", first, second), 2);
    CHECK_STRING(first, "a]");
    CHECK_STRING(second, "b");
    CHECK_INT(scan("ab]c", "%[^]]%[]c]", first, second), 2);
    CHECK_STRING(first, "ab");
    CHECK_STRING(second, "]c");
    CHECK_INT(scan("[name]=5", "[%[^]=]%*[]=]%[0-9]", first, second), 2);
    CHECK_STRING(first, "name");
    CHECK_STRING(second, "5");

    /* It ends the set everywhere else */
    CHECK_INT(scan("ab]c", "%[ab]]%[c]", first, second), 2);
    CHECK_STRING(first, "ab");
    CHECK_STRING(second, "c");
    CHECK_INT(scan("xy]c", "%[^a]", first), 1);
    CHECK_STRING(first, "xy]c");
    CHECK_INT(scan("a^b", "%[a^]", first), 1);
    CHECK_STRING(first, "a^");
}

static void white_space_is_text(void)
{
    char word[16];
    signed char char_length = -1;
    short short_length = -1;
    int length = -1;
    long long_length = -1;
    long long longlong_length = -1;
    size_t size_length = 99;
    int a = -1, b = -1;

    memset(word, '~', sizeof(word));

    /* "%[" gets all characters of the set */
    CHECK_INT(scan("  ab", "%[ a-z]", word), 1);
    CHECK_STRING(word, "  ab");
    CHECK_INT(scan("  ab", "%[a-z]", word), 0);
    CHECK_CHARS(word, "");
    CHECK_INT(scan("name = value", "name =%[^,]", word), 1);
    CHECK_STRING(word, " value");
    CHECK_INT(scan(" \t ", "%[^,]", word), 1);
    CHECK_STRING(word, " \t ");
    CHECK_INT(scan("  ab", "%*[ ]%n", &length), 0);
    CHECK_INT(length, 2);
    CHECK_INT(scan("  ab", " %[a-z]", word), 1);
    CHECK_STRING(word, "ab");

    /* "%n" is the number of characters that are used so far, and changes nothing for the next conversion */
    CHECK_INT(scan("12  34", "%d%n%[ ]", &a, &length, word), 2);
    CHECK_INT(a, 12);
    CHECK_INT(length, 2);
    CHECK_STRING(word, "  ");
    CHECK_INT(scan("12  34", "%d %n%d", &a, &length, &b), 2);
    CHECK_INT(length, 4);
    CHECK_INT(b, 34);
    CHECK_INT(scan("12  34", "%*d%hhn", &char_length), 0);
    CHECK_INT(char_length, 2);
    CHECK_INT(scan("12  34", "%*d%hn", &short_length), 0);
    CHECK_INT(short_length, 2);
    CHECK_INT(scan("12  34", "%*d%ln", &long_length), 0);
    CHECK_INT(long_length, 2);
    CHECK_INT(scan("12  34", "%*d%lln", &longlong_length), 0);
    CHECK_INT(longlong_length, 2);
    CHECK_INT(scan("12  34", "%*d%zn", &size_length), 0);
    CHECK_INT(size_length, 2);
}

static void white_space_before_percent(void)
{
    int number = -1, length = -1;
    char c = '~';

    CHECK_INT(scan("50 %", "%d%%%n", &number, &length), 1);
    CHECK_INT(number, 50);
    CHECK_INT(length, 4);
    CHECK_INT(scan("\t\n%x", "%%%c", &c), 1);
    CHECK_INT(c, 'x');
    CHECK_INT(scan("7%", "%d%%%n", &number, &length), 1);
    CHECK_INT(number, 7);
    CHECK_INT(length, 2);

    length = -1;
    CHECK_INT(scan("8 x", "%d%%%n", &number, &length), 1);
    CHECK_INT(number, 8);
    CHECK_INT(length, -1);
    CHECK_INT(scan("  x", "%%%d", &number), 0);
    CHECK_INT(scan("  ", "%%%d", &number), -1);
    CHECK_INT(number, 8);
}

static void base_after_plus_sign(void)
{
    static const struct
    {
        const char *text;
        int value;
    } numbers[] = {
        { "+0x10", 16 }, { "-0x10", -16 }, { "0x10", 16 }, { "+0X1f", 31 },
        { "+010", 8 }, { "-010", -8 }, { "010", 8 },
        { "+10", 10 }, { "-10", -10 }, { "10", 10 }, { "+0", 0 }
    };
    size_t i;

    /* "%i" finds the base like SDL_strtol() does with base 0 */
    for (i = 0; i < SDL_arraysize(numbers); ++i) {
        const char *text = numbers[i].text;
        int value = -1, length = -1;

        CHECK_INT(scan(text, "%i%n", &value, &length), 1);
        CHECK_INT(value, numbers[i].value);
        CHECK_INT(length, strlen(text));
        CHECK_INT(SDL_strtol(text, NULL, 0), numbers[i].value);
    }
}

static void unsigned_width_and_suppressed_n(void)
{
    int value = -1;
    int after = -1;
    char buf[32];

    /* %*n must suppress assignment without consuming an argument from va_list */
    CHECK_INT(scan("123 456", "%d%*n %d", &value, &after), 2);
    CHECK_INT(value, 123);
    CHECK_INT(after, 456);

    /* Huge field width must saturate cleanly instead of wrapping negative */
    memset(buf, '~', sizeof(buf));
    CHECK_INT(scan("hello", "%99999999999999999999s", buf), 1);
    CHECK_STRING(buf, "hello");

    /* Negative width literal is not a valid width specifier */
    value = -1;
    CHECK_INT(scan("123", "%-5d", &value), 0);
    CHECK_INT(value, -1);
}

static const RegressionCase cases[] = {
    { "end_of_text", end_of_text },
    { "mismatch_ends_scan", mismatch_ends_scan },
    { "char_size", char_size },
    { "format_after_char", format_after_char },
    { "digits_beyond_base", digits_beyond_base },
    { "leading_decimal_point", leading_decimal_point },
    { "large_float", large_float },
    { "double_size", double_size },
    { "width_includes_prefix", width_includes_prefix },
    { "float_and_pointer_width", float_and_pointer_width },
    { "white_space_in_format", white_space_in_format },
    { "unknown_conversion", unknown_conversion },
    { "wide_string", wide_string },
    { "bracket_in_set", bracket_in_set },
    { "white_space_is_text", white_space_is_text },
    { "white_space_before_percent", white_space_before_percent },
    { "base_after_plus_sign", base_after_plus_sign },
    { "unsigned_width_and_suppressed_n", unsigned_width_and_suppressed_n },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
