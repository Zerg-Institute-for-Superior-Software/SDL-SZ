/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL's own SDL_vsnprintf(), which is used on platforms without HAVE_VSNPRINTF.
 *
 * This file defines everything that is in SDL_string.c, so the linker doesn't
 * take that file from the library and all of SDL uses these functions here.
 */
#define SDL_DISABLE_ANALYZE_MACROS
#include "SDL_internal.h"

#undef HAVE_VSNPRINTF
#include "../../../src/stdlib/SDL_string.c"

#include "regression.h"

#ifdef SDL_PLATFORM_WINDOWS
#include "../../../src/core/windows/SDL_windows.h"
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <float.h>
#include <math.h>

/* Prints with every buffer size up to one that is large enough. The result must always be the full
   length, the text must be cut to fit, and the bytes after the buffer must not change. */
static void check_format(int line, const char *expected, const char *fmt, ...)
{
    char text[1024];
    const size_t length = strlen(expected);
    size_t maxlen;

    REQUIRE(length + 1 < sizeof(text));

    for (maxlen = 0; maxlen <= length + 1; ++maxlen) {
        const char *problem = NULL;
        int result;
        size_t i;
        va_list ap;

        memset(text, '~', sizeof(text));
        va_start(ap, fmt);
        result = SDL_vsnprintf(text, maxlen, fmt, ap);
        va_end(ap);

        for (i = maxlen; i < sizeof(text); ++i) {
            if (text[i] != '~') {
                problem = "writes after the buffer";
            }
        }
        if (maxlen > 0) {
            const size_t fits = SDL_min(length, maxlen - 1);
            if (memcmp(text, expected, fits) != 0 || text[fits] != '\0') {
                problem = "wrong text";
            }
        }
        if (result != (int)length) {
            problem = "wrong result";
        }
        if (problem) {
            ++regression_failures;
            text[maxlen > 0 ? (maxlen - 1) : 0] = '\0';
            printf("%s:%d: check failed: \"%s\" with a buffer of %d bytes: %s: %d \"%s\", expected %d \"%s\"\n",
                   __FILE__, line, fmt, (int)maxlen, problem, result, text, (int)length, expected);
            fflush(stdout);
            return;
        }
    }
}

/* CHECK_FORMAT(expected text, format, arguments...) */
#define CHECK_FORMAT(...) check_format(__LINE__, __VA_ARGS__)

static void left_justify_truncated(void)
{
    char longtext[121];
    char *text = NULL;

    CHECK_FORMAT("name  ", "%-6s", "name");
    CHECK_FORMAT("name      |", "%-10s|", "name");
    CHECK_FORMAT("1.5     |", "%-8.1f|", 1.5);
    CHECK_FORMAT("name", "%-4s", "name");
    CHECK_FORMAT("name", "%-2s", "name");
    CHECK_FORMAT("      name|", "%10s|", "name");

    /* SDL_asprintf() trusts the length that it gets for a buffer that is too small */
    memset(longtext, 'x', sizeof(longtext) - 1);
    longtext[sizeof(longtext) - 1] = '\0';
    CHECK_INT(SDL_asprintf(&text, "%s%-20s|", longtext, "name"), 120 + 20 + 1);
    REQUIRE(text != NULL);
    CHECK_INT(strlen(text), 120 + 20 + 1);
    CHECK(strcmp(text + 120, "name                |") == 0);
    SDL_free(text);
}

static void *SDLCALL failing_malloc(size_t size)
{
    return NULL;
}

static void float_large_precision(void)
{
    char expected[1000];
    char text[1024];
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    int precision;
    int result;

    memset(expected, '0', sizeof(expected));
    memcpy(expected, "1.5", 3);
    expected[902] = '\0';
    CHECK_FORMAT(expected, "%.900f", 1.5);
    CHECK_FORMAT(expected, "%.*f", 900, 1.5);
    CHECK_FORMAT("1.5", "%.900g", 1.5);
    CHECK_FORMAT("1.500000", "%f", 1.5);

    for (precision = 1; precision < 400; ++precision) {
        CHECK_INT(SDL_snprintf(NULL, 0, "%.*f", precision, -1.5), 1 + 2 + precision);
    }

    /* Without memory the text may be shorter, but it must still be the number */
    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &free_func);
    SDL_SetMemoryFunctions(failing_malloc, calloc_func, realloc_func, free_func);
    result = SDL_snprintf(text, sizeof(text), "%.900f", 1.5);
    SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, free_func);
    CHECK_INT(result, strlen(text));
    CHECK(result >= 3 && strncmp(text, expected, (size_t)result) == 0);
}

static void char_truncated(void)
{
    CHECK_FORMAT("x=123456", "%c=%d", 'x', 123456);
    CHECK_FORMAT("abc-7", "%c%c%c%d", 'a', 'b', 'c', -7);
    CHECK_FORMAT("path/file", "%s%c%s", "path", '/', "file");
}

static void precision_leading_zero(void)
{
    CHECK_FORMAT("0000000042", "%.010d", 42);
    CHECK_FORMAT("000000ff", "%.08x", 0xffu);
    CHECK_FORMAT("2.50000000", "%.08f", 2.5);
    CHECK_FORMAT("  00042", "%7.05d", 42);
    CHECK_FORMAT("0000000042", "%.10d", 42);

    /* The conversion was lost, so its argument was used for the next one */
    CHECK_FORMAT("id=0000045e name=pad", "id=%.08x name=%s", 0x45eu, "pad");
}

static void zero_without_precision(void)
{
    /* A precision of zero means that the number zero has no digits */
    CHECK_FORMAT("[]", "[%.0d]", 0);
    CHECK_FORMAT("[]", "[%.d]", 0);
    CHECK_FORMAT("[]", "[%.*u]", 0, 0u);
    CHECK_FORMAT("[]", "[%.0x]", 0u);
    CHECK_FORMAT("[]", "[%.0lld]", 0LL);
    CHECK_FORMAT("[]", "[%.0llX]", 0ULL);
    CHECK_FORMAT("[+]", "[%+.0d]", 0);
    CHECK_FORMAT("[ ]", "[% .0d]", 0);
    CHECK_FORMAT("[    ]", "[%4.0d]", 0);
    CHECK_FORMAT("[    ]", "[%04.0d]", 0);
    CHECK_FORMAT("[    ]", "[%-4.0d]", 0);
    CHECK_FORMAT("[  -4]", "[%4.0d]", -4);

    /* All others have at least one */
    CHECK_FORMAT("[0]", "[%d]", 0);
    CHECK_FORMAT("[0]", "[%.1d]", 0);
    CHECK_FORMAT("[0]", "[%.*d]", -1, 0);
    CHECK_FORMAT("[000]", "[%.3x]", 0u);
    CHECK_FORMAT("[10]", "[%.0d]", 10);
    CHECK_FORMAT("[0]", "[%.0f]", 0.0);
}

static void left_justify_hex_case(void)
{
    /* Six characters and the null terminator fit exactly, the rest belongs to someone else */
    char text[] = "???????OtherText";

    CHECK_INT(SDL_snprintf(text, 7, "%-6X", 0xabcu), 6);
    CHECK(memcmp(text, "ABC   \0OtherText", sizeof(text)) == 0);

    memset(text, '?', 7);
    CHECK_INT(SDL_snprintf(text, 7, "%-6x", 0xabcu), 6);
    CHECK(memcmp(text, "abc   \0OtherText", sizeof(text)) == 0);

    memset(text, '?', 7);
    CHECK_INT(SDL_snprintf(text, 7, "%6X", 0xabcu), 6);
    CHECK(memcmp(text, "   ABC\0OtherText", sizeof(text)) == 0);
}

static void width_with_precision(void)
{
    CHECK_FORMAT("[ab      ]", "[%-8.2s]", "abcd");
    CHECK_FORMAT("[      ab]", "[%8.2s]", "abcd");
    CHECK_FORMAT("[ab  ]", "[%-4.2s]", "abcd");
    CHECK_FORMAT("[  ab]", "[%4.2s]", "abcd");
    CHECK_FORMAT("[ab]", "[%2.2s]", "abcd");
    CHECK_FORMAT("[    ]", "[%4.0s]", "abcd");
    CHECK_FORMAT("[  abcd]", "[%6.5s]", "abcd");
    CHECK_FORMAT("[abc       ]tail", "[%-10.3ls]tail", L"abcdef");
}

/* Returns a copy of the data that ends where the accessible memory ends. It is never freed. */
static void *copy_to_end_of_page(const void *data, size_t size)
{
    char *pages;
    size_t page_size;

#ifdef SDL_PLATFORM_WINDOWS
    SYSTEM_INFO info;
    DWORD old_protection;

    GetSystemInfo(&info);
    page_size = info.dwPageSize;
    pages = (char *)VirtualAlloc(NULL, 2 * page_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(pages != NULL);
    REQUIRE(VirtualProtect(pages + page_size, page_size, PAGE_NOACCESS, &old_protection));
#else
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    pages = (char *)mmap(NULL, 2 * page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    REQUIRE(pages != (char *)MAP_FAILED);
    REQUIRE(mprotect(pages + page_size, page_size, PROT_NONE) == 0);
#endif

    return memcpy(pages + page_size - size, data, size);
}

static void precision_without_terminator(void)
{
    const wchar_t wide_name[4] = { L'W', L'A', L'V', L'E' };
    const char *name = (const char *)copy_to_end_of_page("WAVE", 4);
    const wchar_t *wide = (const wchar_t *)copy_to_end_of_page(wide_name, sizeof(wide_name));

    CHECK_FORMAT("WAVE", "%.4s", name);
    CHECK_FORMAT("WAV", "%.3s", name);
    CHECK_FORMAT("[  WAVE]", "[%6.*s]", 4, name);
    CHECK_FORMAT("", "%.0s", name + 4);

    CHECK_FORMAT("WAVE", "%.4ls", wide);
    CHECK_FORMAT("WAV", "%.3S", wide);
    CHECK_FORMAT("", "%.0ls", wide + 4);

    /* A string that is shorter than the precision ends at the null terminator */
    CHECK_FORMAT("WAVE", "%.10s", (const char *)copy_to_end_of_page("WAVE", 5));
    CHECK_FORMAT("WAVE", "%.10ls", L"WAVE");
}

static void float_out_of_range(void)
{
    CHECK_FORMAT("9223372036854775808.0", "%.1f", 9223372036854775808.0);
    CHECK_FORMAT("18446744073709549568.0", "%.1f", 18446744073709549568.0);

    /* 2^64 and more */
    CHECK_FORMAT("18446744073709551616.0", "%.1f", 18446744073709551616.0);
    CHECK_FORMAT("-36893488147419103232.0", "%.1f", -36893488147419103232.0);
    CHECK_FORMAT("100000000000000000000.000000", "%f", 1e20);
    CHECK_FORMAT("179769313486231570814527423731704356798070567525844996598917476803157260780028538760589558632766878"
                 "171540458953514382464234321326889464182768467546703537516986049910576551282076245490090389328944075"
                 "868508455133942304583236903222948165808559332123348274797826204144723168738177180919299881250404026"
                 "184124858368.000000", "%f", DBL_MAX);

    CHECK_FORMAT("inf", "%f", INFINITY);
    CHECK_FORMAT("-inf", "%.2f", -INFINITY);
    CHECK_FORMAT("+inf", "%+g", INFINITY);
    CHECK_FORMAT("nan", "%f", NAN);
    CHECK_FORMAT("[   inf]", "[%6f]", INFINITY);
    CHECK_FORMAT("[   inf]", "[%06f]", INFINITY);
    CHECK_FORMAT("[nan   ]", "[%-6f]", NAN);
}

static void negative_star(void)
{
    char text[4];
    volatile int smallest = SDL_MIN_SINT32; /* or GCC warns about the length of the text */

    /* A negative width is a '-' flag and a positive width */
    CHECK_FORMAT("|7   |", "|%*d|", -4, 7);
    CHECK_FORMAT("|ab  |", "|%*s|", -4, "ab");
    CHECK_FORMAT("|   7|", "|%*d|", 4, 7);

    /* The '-' flag overrides the '0' flag */
    CHECK_FORMAT("|7   |", "|%0*d|", -4, 7);
    CHECK_FORMAT("|1.5   |", "|%-06.1f|", 1.5);
    CHECK_FORMAT("|0007|", "|%0*d|", 4, 7);

    /* The smallest integer has no positive counterpart */
    SDL_snprintf(text, sizeof(text), "%*d", smallest, 7);
    CHECK(strcmp(text, "7  ") == 0);

    /* A negative precision is the same as no precision */
    CHECK_FORMAT("|text|", "|%.*s|", -1, "text");
    CHECK_FORMAT("|0.500000|", "|%.*f|", -3, 0.5);
    CHECK_FORMAT("|te|", "|%.*s|", 2, "text");
    CHECK_FORMAT("||", "|%.*s|", 0, "text");
    CHECK_FORMAT("||", "|%.s|", "text");
}

static void float_zero_padding_sign(void)
{
    CHECK_FORMAT("-003.250", "%08.3f", -3.25);
    CHECK_FORMAT("+003.250", "%+08.3f", 3.25);
    CHECK_FORMAT("-0003.25", "%08g", -3.25);
    CHECK_FORMAT("0003.250", "%08.3f", 3.25);
    CHECK_FORMAT("  -3.250", "%8.3f", -3.25);
    CHECK_FORMAT("-3.250", "%06.3f", -3.25);
    CHECK_FORMAT("-3.250", "%01.3f", -3.25);
    CHECK_FORMAT("-0000003", "%08d", -3);
}

static void float_round_to_integer(void)
{
    CHECK_FORMAT("3", "%.0f", 2.75);
    CHECK_FORMAT("2", "%.0f", 2.25);
    CHECK_FORMAT("1", "%.0f", 0.75);
    CHECK_FORMAT("100", "%.0f", 99.75);
    CHECK_FORMAT("-100", "%.f", -99.75);
    CHECK_FORMAT("3.", "%#.0f", 2.75);
    CHECK_FORMAT("200000", "%g", 199999.75);

    /* A tie is rounded to the even number */
    CHECK_FORMAT("2", "%.0f", 2.5);
    CHECK_FORMAT("4", "%.0f", 3.5);
    CHECK_FORMAT("0", "%.0f", 0.5);

    CHECK_FORMAT("2.8", "%.1f", 2.75);
    CHECK_FORMAT("100.0", "%.1f", 99.96875);
}

static void short_and_char_integers(void)
{
    CHECK_FORMAT("fe", "%hhx", (signed char)-2);
    CHECK_FORMAT("44", "%hhu", 300);
    CHECK_FORMAT("-128", "%hhd", 128);
    CHECK_FORMAT("8000", "%hx", (short)-32768);
    CHECK_FORMAT("7", "%hu", 65543);
    CHECK_FORMAT("-1", "%hi", 65535);

    CHECK_FORMAT("200 -100 0xffff", "%hhu %hhd 0x%.4hx", (unsigned char)200, (signed char)-100, (unsigned short)0xffff);
    CHECK_FORMAT("70000 fffffffe", "%d %x", 70000, -2);
    CHECK_FORMAT("narrow", "%hs", "narrow");
}

static void pointer_width(void)
{
    CHECK_FORMAT("[    0xbeef]", "[%10p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[0xbeef    ]", "[%-10p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[0xbeef]", "[%6p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[0xbeef]", "[%1p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[0xbeef]", "[%p]", (void *)(uintptr_t)0xbeef);

    /* C doesn't define these, but they are common. The result is the same as with glibc. */
    CHECK_FORMAT("[0x0000beef]", "[%010p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[0x00beef]", "[%.6p]", (void *)(uintptr_t)0xbeef);
    CHECK_FORMAT("[  0x00beef]", "[%010.6p]", (void *)(uintptr_t)0xbeef);
}

static void arguments_in_order(void)
{
    static const char *float_formats[] = {
        "%a|%.1f", "%A|%.1f", "%e|%.1f", "%E|%.1f", "%f|%.1f", "%F|%.1f", "%g|%.1f", "%G|%.1f", "%.3e|%.1f", "%12e|%.1f"
    };
    size_t i;

    CHECK_FORMAT("-5 6 -7 name", "%jd %ju %td %s", (intmax_t)-5, (uintmax_t)6, (ptrdiff_t)-7, "name");
    CHECK_FORMAT("0x1f name", "0x%jx %s", (uintmax_t)0x1f, "name");
    CHECK_FORMAT("2.500000 name", "%Lf %s", 2.5L, "name");
    CHECK_FORMAT("-2.5 1.5", "%.1Lf %.1f", -2.5L, 1.5);

    /* A space takes the place of a sign */
    CHECK_FORMAT(" 5 name", "% d %s", 5, "name");
    CHECK_FORMAT("-5 name", "% d %s", -5, "name");
    CHECK_FORMAT("[ 5   ]", "[%- 5d]", 5);
    CHECK_FORMAT("[ 0005]", "[% 05d]", 5);
    CHECK_FORMAT("[ 005]", "[% .3d]", 5);
    CHECK_FORMAT("[ 5]", "[% lld]", 5LL);
    CHECK_FORMAT("+5 +5", "% +d %+ d", 5, 5);
    CHECK_FORMAT("5 a name", "% u % x % s", 5, 10, "name");
    CHECK_FORMAT(" 1.500000 -1.5", "% f % g", 1.5, -1.5);
    CHECK_FORMAT("[ 0001.50]", "[% 08.2f]", 1.5);
    CHECK_FORMAT(" 10.0", "% .1f", 9.96875);
    CHECK_FORMAT(" inf", "% f", INFINITY);

    /* Upper case letters */
    CHECK_FORMAT("1.5 2.5", "%.1F %G", 1.5, 2.5);
    CHECK_FORMAT("INF -INF NAN", "%F %G %E", INFINITY, -INFINITY, NAN);

    /* The number can have another notation than in C, but the next one must be right */
    for (i = 0; i < SDL_arraysize(float_formats); ++i) {
        const int failures = regression_failures;
        char text[64];
        const char *next;

        SDL_snprintf(text, sizeof(text), float_formats[i], 1.0, 2.5);
        next = strchr(text, '|');
        CHECK(next != NULL && strcmp(next, "|2.5") == 0);
        if (regression_failures != failures) {
            printf("... with \"%s\": \"%s\"\n", float_formats[i], text);
        }
    }
}

static void char_width(void)
{
    char text[8];

    CHECK_FORMAT("[    x]", "[%5c]", 'x');
    CHECK_FORMAT("[x    ]", "[%-5c]", 'x');
    CHECK_FORMAT("[x  ]", "[%*c]", -3, 'x');
    CHECK_FORMAT("[ x]", "[%2c]", 'x');
    CHECK_FORMAT("[x]", "[%1c]", 'x');
    CHECK_FORMAT("[x]", "[%c]", 'x');
    CHECK_FORMAT("    x", "%5c", 'x');
    CHECK_FORMAT("x    ", "%-5c", 'x');

    /* C doesn't define the '0' flag here. The result is the same as with glibc. */
    CHECK_FORMAT("[    x]", "[%05c]", 'x');

    /* A null character is a character like any other */
    memset(text, '~', sizeof(text));
    CHECK_INT(SDL_snprintf(text, sizeof(text), "%3c|", '\0'), 4);
    CHECK(memcmp(text, "  \0|\0~~~", 8) == 0);
    memset(text, '~', sizeof(text));
    CHECK_INT(SDL_snprintf(text, sizeof(text), "%-3c|", '\0'), 4);
    CHECK(memcmp(text, "\0  |\0~~~", 8) == 0);
}

static void wide_char(void)
{
    char text[8];

    /* Characters with 1, 2 and 3 bytes in UTF-8, like a wide string with only this character */
    CHECK_FORMAT("[x]", "[%lc]", L'x');
    CHECK_FORMAT("[\xC3\xA9]", "[%lc]", 0xE9);
    CHECK_FORMAT("[\xE3\x82\xB2]", "[%lc]", 0x30B2);
    CHECK_FORMAT("[\xC2\x80\x7F]", "[%lc%lc]", 0x80, 0x7F);

    /* The width is a number of bytes, and there is no precision */
    CHECK_FORMAT("[  \xC3\xA9]", "[%4lc]", 0xE9);
    CHECK_FORMAT("[\xC3\xA9  ]", "[%-4lc]", 0xE9);
    CHECK_FORMAT("[\xC3\xA9]", "[%.1lc]", 0xE9);
    CHECK_FORMAT("[   x]", "[%4lc]", L'x');

    /* The other name for this conversion, which was skipped without its argument */
    CHECK_FORMAT("x\xC3\xA9 name", "%C%C %s", L'x', 0xE9, "name");

    /* Without the 'l' it's only one byte */
    CHECK_FORMAT("[\xC3\xA9]", "[%c%c]", 0xC3, 0xA9);

    memset(text, '~', sizeof(text));
    CHECK_INT(SDL_snprintf(text, sizeof(text), "%lc|", (wint_t)0), 2);
    CHECK(memcmp(text, "\0|\0~", 4) == 0);
}

static void wide_precision_whole_characters(void)
{
    /* Three characters with 1, 2 and 3 bytes in UTF-8 */
    const wchar_t text[] = { L'a', 0xE9, 0x30B2, L'\0' };

    CHECK_FORMAT("", "%.0ls", text);
    CHECK_FORMAT("a", "%.1ls", text);
    CHECK_FORMAT("a", "%.2ls", text);
    CHECK_FORMAT("a\xC3\xA9", "%.3ls", text);
    CHECK_FORMAT("a\xC3\xA9", "%.4ls", text);
    CHECK_FORMAT("a\xC3\xA9", "%.5ls", text);
    CHECK_FORMAT("a\xC3\xA9\xE3\x82\xB2", "%.6ls", text);
    CHECK_FORMAT("a\xC3\xA9\xE3\x82\xB2", "%.7ls", text);
    CHECK_FORMAT("a\xC3\xA9\xE3\x82\xB2", "%.100ls", text);
    CHECK_FORMAT("a\xC3\xA9\xE3\x82\xB2", "%ls", text);
    CHECK_FORMAT("", "%.2S", &text[2]);

    /* The width is filled up to the same number of bytes */
    CHECK_FORMAT("[   a]", "[%4.2ls]", text);
    CHECK_FORMAT("[a   ]", "[%-4.2ls]", text);
}

static void incomplete_conversion(void)
{
    /* What follows the null terminator is not a part of the format */
    static const char formats[][16] = { "100%\0SECRET", "100%-\0SECRET", "100%5\0SECRET", "100%.2\0SECRET", "100%l\0SECRET" };
    size_t i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int failures = regression_failures;
        char text[32];

        memset(text, '~', sizeof(text));
        CHECK_INT(SDL_snprintf(text, sizeof(text), formats[i], 7), 3);
        CHECK(memcmp(text, "100\0~~~~~~~~", 12) == 0);
        if (regression_failures != failures) {
            printf("... with \"%s\"\n", formats[i]);
        }
    }
    CHECK_FORMAT("100% SECRET", "100%% %s", "SECRET");
}

static SDL_malloc_func original_malloc;
static SDL_free_func original_free;
static int mallocs_before_failure;
static int used_blocks;

static void *SDLCALL malloc_that_fails_once(size_t size)
{
    if (mallocs_before_failure-- == 0) {
        return NULL;
    }
    ++used_blocks;
    return original_malloc(size);
}

static void SDLCALL counting_free(void *mem)
{
    if (mem) {
        --used_blocks;
    }
    original_free(mem);
}

static void swprintf_out_of_memory(void)
{
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    wchar_t name[151];
    wchar_t text[200];
    bool failed = true;
    int i;

    for (i = 0; i < 150; ++i) {
        name[i] = 0xE9;
    }
    name[i] = L'\0';

    SDL_OutOfMemory(); /* allocates what is needed to store an error */
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &original_free);

    /* Let the first allocation fail, then the second one, and so on. A part of the text is not a success. */
    for (i = 0; failed; ++i) {
        int result;

        used_blocks = 0;
        mallocs_before_failure = i;
        SDL_SetMemoryFunctions(malloc_that_fails_once, calloc_func, realloc_func, counting_free);
        result = SDL_swprintf(text, SDL_arraysize(text), L"%d %ls %ls", 5, name, L"end");
        SDL_SetMemoryFunctions(original_malloc, calloc_func, realloc_func, original_free);

        failed = (mallocs_before_failure < 0);
        CHECK_INT(result, failed ? -1 : (2 + 150 + 4));
        CHECK_INT(SDL_wcslen(text), failed ? 0 : (2 + 150 + 4));
        CHECK_INT(used_blocks, 0);
    }
    CHECK(i > 1);

    /* What follows a null character is converted separately, but the first part isn't a success either */
    failed = true;
    for (i = 0; failed; ++i) {
        int result;

        used_blocks = 0;
        mallocs_before_failure = i;
        SDL_SetMemoryFunctions(malloc_that_fails_once, calloc_func, realloc_func, counting_free);
        result = SDL_swprintf(text, SDL_arraysize(text), L"a%cb", 0);
        SDL_SetMemoryFunctions(original_malloc, calloc_func, realloc_func, original_free);

        failed = (mallocs_before_failure < 0);
        CHECK_INT(result, failed ? -1 : 3);
        CHECK_INT(text[0], failed ? 0 : 'a');
        CHECK_INT(used_blocks, 0);
    }
    CHECK(i > 2);
}

static char changing_name[400];

/* The memory for the text is allocated between the two times that it is printed */
static void *SDLCALL malloc_that_changes_name(size_t size)
{
    const size_t length = strlen(changing_name);
    if (size == length + 1) {
        memset(changing_name + length, 'y', 50);
    }
    ++used_blocks;
    return original_malloc(size);
}

static void swprintf_changed_argument(void)
{
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    wchar_t text[500];
    int result;

    memset(changing_name, 'x', 300);
    CHECK_INT(SDL_swprintf(text, SDL_arraysize(text), L"%s", changing_name), 300);

    SDL_SetError("Allocates what is needed to store an error that is not longer than this one");
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &original_free);
    used_blocks = 0;
    SDL_SetMemoryFunctions(malloc_that_changes_name, calloc_func, realloc_func, counting_free);
    result = SDL_swprintf(text, SDL_arraysize(text), L"%s", changing_name);
    SDL_SetMemoryFunctions(original_malloc, calloc_func, realloc_func, original_free);

    REQUIRE(strlen(changing_name) == 350);
    CHECK_INT(result, -1);
    CHECK_INT(SDL_wcslen(text), 0);
    CHECK_INT(used_blocks, 0);
}

static const RegressionCase cases[] = {
    { "left_justify_truncated", left_justify_truncated },
    { "float_large_precision", float_large_precision },
    { "char_truncated", char_truncated },
    { "precision_leading_zero", precision_leading_zero },
    { "zero_without_precision", zero_without_precision },
    { "left_justify_hex_case", left_justify_hex_case },
    { "width_with_precision", width_with_precision },
    { "precision_without_terminator", precision_without_terminator },
    { "float_out_of_range", float_out_of_range },
    { "negative_star", negative_star },
    { "float_zero_padding_sign", float_zero_padding_sign },
    { "float_round_to_integer", float_round_to_integer },
    { "short_and_char_integers", short_and_char_integers },
    { "pointer_width", pointer_width },
    { "arguments_in_order", arguments_in_order },
    { "char_width", char_width },
    { "wide_char", wide_char },
    { "wide_precision_whole_characters", wide_precision_whole_characters },
    { "incomplete_conversion", incomplete_conversion },
    { "swprintf_out_of_memory", swprintf_out_of_memory },
    { "swprintf_changed_argument", swprintf_changed_argument },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
