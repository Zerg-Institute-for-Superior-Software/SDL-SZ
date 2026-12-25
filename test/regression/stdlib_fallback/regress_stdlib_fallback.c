/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL's own versions of simple functions, which are used where the C library doesn't
 * have them, and in builds without a C library (SDL_LIBC=OFF).
 *
 * This file defines everything that is in SDL_string.c and SDL_stdlib.c, so the linker
 * doesn't take those files from the library and all of SDL uses these functions here.
 */
#include "SDL_internal.h"

#undef HAVE_MEMCMP
#undef HAVE_STRCHR
#undef HAVE_INDEX
#undef HAVE_STRRCHR
#undef HAVE_RINDEX
#undef HAVE_STRLCAT
#undef HAVE_WCSLCAT
#undef HAVE__STRREV
#include "stdlib/SDL_string.c"

#undef HAVE_CEIL
#undef HAVE_FLOOR
#undef HAVE_ROUND
#undef HAVE_ROUNDF
#undef HAVE_LROUND
#undef HAVE_LROUNDF
#include "stdlib/SDL_stdlib.c"

#include "regression.h"

static void memcmp_unsigned_bytes(void)
{
    static const Uint8 low[] = { 0x10, 0x0F, 0xFF };
    static const Uint8 high[] = { 0x10, 0xF0, 0x00 };
    int i;

    CHECK(SDL_memcmp(high, low, 3) > 0);
    CHECK(SDL_memcmp(low, high, 3) < 0);
    CHECK_INT(SDL_memcmp(low, high, 1), 0);
    CHECK_INT(SDL_memcmp(low, high, 0), 0);
    CHECK_INT(SDL_memcmp(high, high, 3), 0);

    for (i = 0; i < 255; ++i) {
        const Uint8 smaller = (Uint8)i;
        const Uint8 larger = (Uint8)(i + 1);
        CHECK(SDL_memcmp(&smaller, &larger, 1) < 0);
        CHECK(SDL_memcmp(&larger, &smaller, 1) > 0);
    }
}

static void strchr_high_bytes(void)
{
    static const char text[] = "na\xEFve na\xEFve";

    /* A byte can be given as an unsigned number or as a char, which may be signed */
    CHECK(SDL_strchr(text, 0xEF) == text + 2);
    CHECK(SDL_strchr(text, text[2]) == text + 2);
    CHECK(SDL_strrchr(text, 0xEF) == text + 8);
    CHECK(SDL_strrchr(text, text[2]) == text + 8);
    CHECK(SDL_strchr(text, 0xFF) == NULL);
    CHECK(SDL_strrchr(text, 0xFF) == NULL);

    CHECK(SDL_strchr(text, 'v') == text + 3);
    CHECK(SDL_strrchr(text, 'v') == text + 9);
    CHECK(SDL_strchr(text, '\0') == text + 11);
    CHECK(SDL_strrchr(text, '\0') == text + 11);
    CHECK(SDL_strchr(text, 'x') == NULL);
    CHECK(SDL_strrchr(text, 'x') == NULL);
}

static void check_round(int line, double value, double expected)
{
    const double result = SDL_round(value);

    if (!(result == expected)) {
        ++regression_failures;
        printf("%s:%d: check failed: SDL_round(%.17g) is %.17g, expected %.17g\n", __FILE__, line, value, result, expected);
        fflush(stdout);
    }
}

/* Checks a number and the negative number */
#define CHECK_ROUND(value, expected)                   \
    do {                                               \
        check_round(__LINE__, value, expected);        \
        check_round(__LINE__, -(value), -(expected));  \
    } while (0)

static void round_to_nearest(void)
{
    volatile double infinity = 1e300;

    infinity *= 1e300;

    CHECK_ROUND(0.0, 0.0);
    CHECK_ROUND(0.25, 0.0);
    CHECK_ROUND(0.5, 1.0);
    CHECK_ROUND(0.75, 1.0);
    CHECK_ROUND(1.0, 1.0);
    CHECK_ROUND(1.5, 2.0);
    CHECK_ROUND(2.5, 3.0);
    CHECK_ROUND(1234567.25, 1234567.0);

    /* The numbers next to 0.5 and 1.5 */
    CHECK_ROUND(0.49999999999999994, 0.0);
    CHECK_ROUND(0.50000000000000011, 1.0);
    CHECK_ROUND(1.4999999999999998, 1.0);

    /* From 2^52 on there are only integers, and from 2^53 on only even ones */
    CHECK_ROUND(4503599627370495.5, 4503599627370496.0);
    CHECK_ROUND(4503599627370497.0, 4503599627370497.0);
    CHECK_ROUND(6755399441055747.0, 6755399441055747.0);
    CHECK_ROUND(9007199254740991.0, 9007199254740991.0);
    CHECK_ROUND(1e300, 1e300);
    CHECK_ROUND(infinity, infinity);
    CHECK(SDL_isnan(SDL_round(infinity - infinity)));

    CHECK(SDL_roundf(0.49999997f) == 0.0f);
    CHECK(SDL_roundf(-2.5f) == -3.0f);
    CHECK(SDL_roundf(8388609.0f) == 8388609.0f);

    CHECK_INT(SDL_lround(0.49999999999999994), 0);
    CHECK_INT(SDL_lround(-0.49999999999999994), 0);
    CHECK_INT(SDL_lround(-2.5), -3);
    CHECK_INT(SDL_lroundf(-2.5f), -3);
    CHECK_INT(SDL_lroundf(0.49999997f), 0);
    if (sizeof(long) == 8) {
        CHECK_INT(SDL_lround(9007199254740991.0), 9007199254740991LL);
        CHECK_INT(SDL_lround(-4503599627370497.0), -4503599627370497LL);
    }
}

static SDL_malloc_func orig_qsort_malloc;
static SDL_calloc_func orig_qsort_calloc;
static SDL_realloc_func orig_qsort_realloc;
static SDL_free_func orig_qsort_free;
static int qsort_alloc_count;

static void *SDLCALL count_qsort_malloc(size_t size)
{
    ++qsort_alloc_count;
    return orig_qsort_malloc(size);
}

static void *SDLCALL count_qsort_calloc(size_t nmemb, size_t size)
{
    ++qsort_alloc_count;
    return orig_qsort_calloc(nmemb, size);
}

static void *SDLCALL count_qsort_realloc(void *mem, size_t size)
{
    ++qsort_alloc_count;
    return orig_qsort_realloc(mem, size);
}

static void SDLCALL count_qsort_free(void *mem)
{
    orig_qsort_free(mem);
}

static int SDLCALL cmp_u64_asc(const void *a, const void *b)
{
    const Uint64 va = *(const Uint64 *)a;
    const Uint64 vb = *(const Uint64 *)b;
    return (va < vb) ? -1 : ((va > vb) ? 1 : 0);
}

static int SDLCALL cmp_dummy_r(void *ud, const void *a, const void *b)
{
    (void)ud;
    (void)a;
    (void)b;
    return 0;
}

static void strlcat_wcslcat_unterminated(void)
{
    char buf[4] = { 'a', 'b', 'c', 'd' };
    CHECK_INT((int)SDL_strlcat(buf, "xy", sizeof(buf)), 6);
    CHECK(buf[0] == 'a' && buf[1] == 'b' && buf[2] == 'c' && buf[3] == 'd');
    CHECK_INT((int)SDL_strlcat(buf, "xyz", 0), 3);

    wchar_t wbuf[4] = { L'a', L'b', L'c', L'd' };
    CHECK_INT((int)SDL_wcslcat(wbuf, L"xy", 4), 6);
    CHECK(wbuf[0] == L'a' && wbuf[1] == L'b' && wbuf[2] == L'c' && wbuf[3] == L'd');
    CHECK_INT((int)SDL_wcslcat(wbuf, L"xyz", 0), 3);
}

static void strrev_empty_and_single(void)
{
    char empty[1] = { '\0' };
    char single[2] = { 'Z', '\0' };
    char word[6] = "SDL3!";

    CHECK(SDL_strrev(empty) == empty);
    CHECK_INT(empty[0], '\0');

    CHECK(SDL_strrev(single) == single);
    CHECK_INT(single[0], 'Z');
    CHECK_INT(single[1], '\0');

    CHECK(SDL_strrev(word) == word);
    CHECK_INT(SDL_strcmp(word, "!3LDS"), 0);
}

static void strcasecmp_ascii_and_unicode(void)
{
    CHECK_INT(SDL_strcasecmp("", ""), 0);
    CHECK_INT(SDL_strcasecmp("SDL_Hint_Value_123", "sdl_hint_value_123"), 0);
    CHECK(SDL_strcasecmp("abc", "ABD") < 0);
    CHECK(SDL_strcasecmp("abd", "ABC") > 0);
    CHECK(SDL_strcasecmp("ab", "abc") < 0);
    CHECK(SDL_strcasecmp("abc", "ab") > 0);

    CHECK_INT(SDL_strncasecmp("HelloWorld", "hElLoXYZ", 5), 0);
    CHECK(SDL_strncasecmp("HelloWorld", "hElLoXYZ", 6) < 0);
    CHECK_INT(SDL_strncasecmp("abc", "xyz", 0), 0);

    /* Non-ASCII Unicode case folding (U+00DF 'ß' -> "ss", U+00E9 'é' / U+00C9 'É') */
    CHECK_INT(SDL_strcasecmp("stra\xC3\x9F" "e", "STRASSE"), 0);
    CHECK_INT(SDL_strcasecmp("caf\xC3\xA9", "CAF\xC3\x89"), 0);
    CHECK_INT(SDL_strncasecmp("caf\xC3\xA9" "x", "CAF\xC3\x89" "y", 5), 0);
}

static void qsort_zero_size_and_zero_alloc(void)
{
    Uint8 dummy[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    /* size == 0 must return safely without dividing by zero or corrupting memory */
    SDL_qsort(dummy, 8, 0, cmp_u64_asc);
    SDL_qsort_r(dummy, 8, 0, cmp_dummy_r, NULL);

    Uint64 vals[64];
    for (int i = 0; i < 64; ++i) {
        vals[i] = (Uint64)((i * 37 + 13) % 64);
    }

    SDL_GetMemoryFunctions(&orig_qsort_malloc, &orig_qsort_calloc, &orig_qsort_realloc, &orig_qsort_free);
    qsort_alloc_count = 0;
    SDL_SetMemoryFunctions(count_qsort_malloc, count_qsort_calloc, count_qsort_realloc, count_qsort_free);
    SDL_qsort(vals, 64, sizeof(vals[0]), cmp_u64_asc);
    SDL_SetMemoryFunctions(orig_qsort_malloc, orig_qsort_calloc, orig_qsort_realloc, orig_qsort_free);

    CHECK_INT(qsort_alloc_count, 0);
    for (int i = 0; i < 64; ++i) {
        CHECK_INT((int)vals[i], i);
    }
}

static const RegressionCase cases[] = {
    { "memcmp_unsigned_bytes", memcmp_unsigned_bytes },
    { "strchr_high_bytes", strchr_high_bytes },
    { "round_to_nearest", round_to_nearest },
    { "strlcat_wcslcat_unterminated", strlcat_wcslcat_unterminated },
    { "strrev_empty_and_single", strrev_empty_and_single },
    { "strcasecmp_ascii_and_unicode", strcasecmp_ascii_and_unicode },
    { "qsort_zero_size_and_zero_alloc", qsort_zero_size_and_zero_alloc },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
