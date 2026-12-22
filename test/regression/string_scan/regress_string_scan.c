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

static const RegressionCase cases[] = {
    { "end_of_text", end_of_text },
    { "mismatch_ends_scan", mismatch_ends_scan },
    { "char_size", char_size },
    { "format_after_char", format_after_char },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
