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

static const RegressionCase cases[] = {
    { "end_of_text", end_of_text },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
