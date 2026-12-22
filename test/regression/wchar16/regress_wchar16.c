/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Wide strings where wchar_t has 16 bits, for example on Windows and DOS.
 *
 * On other platforms CMakeLists.txt gives this file such a wchar_t, so it must not
 * use the wide string functions of the C library. This file defines everything that
 * is in SDL_string.c and SDL_iconv.c, so the linker doesn't take those files from the
 * library.
 */
#include "SDL_internal.h"

#ifndef SDL_PLATFORM_WINDOWS
#undef HAVE_VSNPRINTF
#undef HAVE_WCSLEN
#undef HAVE_WCSNLEN
#undef HAVE_WCSLCPY
#undef HAVE_WCSLCAT
#undef HAVE_WCSSTR
#undef HAVE_WCSCMP
#undef HAVE_WCSNCMP
#undef HAVE_WCSTOL
#undef HAVE_WCSTOUL
#undef HAVE_WCSTOLL
#undef HAVE_WCSTOULL
#endif
#undef HAVE_ICONV
#undef HAVE_ICONV_H
#include "stdlib/SDL_string.c"
#include "stdlib/SDL_iconv.c"

#include "regression.h"

SDL_COMPILE_TIME_ASSERT(wchar_t_has_16_bits, sizeof(wchar_t) == 2);

static void wcsncasecmp_limit(void)
{
    /* U+10400 and U+10428 are the upper and lower case of a letter that needs a surrogate pair */
    const wchar_t upper[] = { 0xD801, 0xDC00, 'a', 0 };
    const wchar_t lower[] = { 0xD801, 0xDC28, 'b', 0 };
    const wchar_t other[] = { 0xD801, 0xDC01, 'a', 0 };
    const wchar_t replacement[] = { 0xFFFD, 0 };
    wchar_t *text1;
    wchar_t *text2;

    CHECK_INT(SDL_wcsncasecmp(L"IG_01", L"ig_", 3), 0);
    CHECK_INT(SDL_wcsncasecmp(L"foobar", L"FOOxyz", 3), 0);
    CHECK_INT(SDL_wcsncasecmp(L"a", L"b", 0), 0);
    CHECK_INT(SDL_wcsncasecmp(L"foobar", L"FOOBAR", 100), 0);
    CHECK(SDL_wcsncasecmp(L"foobar", L"FOOxyz", 4) < 0);
    CHECK(SDL_wcsncasecmp(L"foobar", L"FOOabc", 4) > 0);
    CHECK(SDL_wcsncasecmp(L"foobar", L"foo", 4) > 0);

    CHECK_INT(SDL_wcsncasecmp(upper, lower, 2), 0);
    CHECK(SDL_wcsncasecmp(upper, lower, 3) < 0);
    CHECK(SDL_wcsncasecmp(upper, other, 2) != 0);
    CHECK_INT(SDL_wcscasecmp(upper, upper), 0);
    CHECK(SDL_wcscasecmp(upper, lower) < 0);

    /* Half of a pair is an invalid character */
    CHECK_INT(SDL_wcsncasecmp(upper, other, 1), 0);
    CHECK_INT(SDL_wcsncasecmp(upper, replacement, 1), 0);

    /* The strings don't need a null terminator if the limit ends them */
    text1 = (wchar_t *)SDL_malloc(3 * sizeof(wchar_t));
    text2 = (wchar_t *)SDL_malloc(3 * sizeof(wchar_t));
    REQUIRE(text1 != NULL && text2 != NULL);
    SDL_memcpy(text1, L"foo", 3 * sizeof(wchar_t));
    SDL_memcpy(text2, L"FOO", 3 * sizeof(wchar_t));
    CHECK_INT(SDL_wcsncasecmp(text1, text2, 3), 0);
    text1[2] = 0xD801;
    text2[2] = 0xD801;
    CHECK_INT(SDL_wcsncasecmp(text1, text2, 3), 0);
    SDL_free(text1);
    SDL_free(text2);
}

static void convert_wide_strings(void)
{
    /* U+1F4BB needs a surrogate pair */
    static const char computer[] = "PC \xF0\x9F\x92\xBB";
    static const wchar_t wide_computer[] = { 'P', 'C', ' ', 0xD83D, 0xDCBB, 0 };
    wchar_t text[32];
    char *utf8;
    wchar_t *wide;

    utf8 = SDL_iconv_wchar_utf8(L"Blaster");
    REQUIRE(utf8 != NULL);
    CHECK(strcmp(utf8, "Blaster") == 0);
    SDL_free(utf8);

    utf8 = SDL_iconv_wchar_utf8(wide_computer);
    REQUIRE(utf8 != NULL);
    CHECK(strcmp(utf8, computer) == 0);
    SDL_free(utf8);

    wide = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", computer, sizeof(computer));
    REQUIRE(wide != NULL);
    CHECK(memcmp(wide, wide_computer, sizeof(wide_computer)) == 0);
    SDL_free(wide);

    CHECK_INT(SDL_swprintf(text, SDL_arraysize(text), L"Port %d", 21), 7);
    CHECK(memcmp(text, L"Port 21", 8 * sizeof(wchar_t)) == 0);
    CHECK_INT(SDL_swprintf(text, SDL_arraysize(text), L"%ls|%s", L"PC", computer), 8);
    CHECK(memcmp(text, L"PC|PC ", 6 * sizeof(wchar_t)) == 0);
    CHECK(memcmp(text + 6, wide_computer + 3, 3 * sizeof(wchar_t)) == 0);
}

static const RegressionCase cases[] = {
    { "wcsncasecmp_limit", wcsncasecmp_limit },
    { "convert_wide_strings", convert_wide_strings },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
