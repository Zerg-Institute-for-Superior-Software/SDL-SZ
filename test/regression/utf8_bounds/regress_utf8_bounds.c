/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* UTF-8 functions must not read past the end of a string, even if it isn't valid UTF-8.
 *
 * This file defines everything that is in SDL_string.c, so the linker doesn't take that
 * file from the library and the functions here are the ones without optimization.
 */
#include "SDL_internal.h"

#ifdef _MSC_VER
#pragma optimize("", off) /* see CMakeLists.txt */
#endif
#include "stdlib/SDL_string.c"

#ifdef SDL_PLATFORM_WINDOWS
#include "core/windows/SDL_windows.h"
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "regression.h"

/* Returns the end of a block of at least 1024 bytes. Accessing anything after it crashes. */
static char *get_guarded_end(void)
{
    static char *end;

    if (!end) {
#ifdef SDL_PLATFORM_WINDOWS
        SYSTEM_INFO info;
        DWORD old_protection;
        char *pages;

        GetSystemInfo(&info);
        pages = (char *)VirtualAlloc(NULL, 2 * (SIZE_T)info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        REQUIRE(pages != NULL);
        end = pages + info.dwPageSize;
        REQUIRE(VirtualProtect(end, info.dwPageSize, PAGE_NOACCESS, &old_protection));
#else
        const size_t page_size = (size_t)sysconf(_SC_PAGESIZE);
        char *pages = (char *)mmap(NULL, 2 * page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

        REQUIRE(pages != (char *)MAP_FAILED);
        end = pages + page_size;
        REQUIRE(mprotect(end, page_size, PROT_NONE) == 0);
#endif
    }
    return end;
}

static void truncated_character_at_end(void)
{
    /* The last bytes are the start of a character. Each one of them is an invalid character. */
    static const struct
    {
        const char *text;
        int invalid;
    } inputs[] = {
        { "cafe", 0 },
        { "caf\xC3", 1 },
        { "caf\xE9", 1 },
        { "caf\xE2\x82", 2 },
        { "caf\xF1", 1 },
        { "caf\xF0\x9F", 2 },
        { "caf\xF0\x9F\x98", 3 }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(inputs); ++i) {
        const size_t size = strlen(inputs[i].text) + 1;
        const int length = inputs[i].invalid ? (3 + inputs[i].invalid) : 4;
        char *text = get_guarded_end() - size;
        const char *str = text;

        printf("input %d\n", i);
        fflush(stdout);
        memcpy(text, inputs[i].text, size);

        for (j = 0; j < 3; ++j) {
            CHECK_INT(SDL_StepUTF8(&str, NULL), "caf"[j]);
        }
        for (j = 0; j < inputs[i].invalid; ++j) {
            CHECK_INT(SDL_StepUTF8(&str, NULL), SDL_INVALID_UNICODE_CODEPOINT);
            CHECK_INT(str - text, 4 + j);
        }
        if (!inputs[i].invalid) {
            CHECK_INT(SDL_StepUTF8(&str, NULL), 'e');
        }
        CHECK_INT(SDL_StepUTF8(&str, NULL), 0);
        CHECK_INT(str - text, size - 1);

        CHECK_INT(SDL_utf8strlen(text), length);
        CHECK_INT(SDL_utf8strnlen(text, 100), length);
        CHECK_INT(SDL_strcasecmp(text, text), 0);
        CHECK_INT(SDL_strncasecmp(text, text, 100), 0);
        CHECK(SDL_strcasestr(text, "CAFES") == NULL);
        CHECK(SDL_strcasestr(text, text + 3) == text + 3);
    }
}

static void utf8strlcpy_continuation_truncation(void)
{
    static const char *const inputs[] = {
        "\x80",
        "\x80\x81\x82\x83",
        "A\x80\x81\x82",
        "caf\xC3\xA9",
        "\xF0\x9F\x98\x80" "ok",
        "\xE2\x82\xAC\xE2\x82\xAC"
    };

    for (size_t i = 0; i < SDL_arraysize(inputs); ++i) {
        const size_t slen = strlen(inputs[i]) + 1;
        char *src = get_guarded_end() - slen;
        memcpy(src, inputs[i], slen);

        for (size_t dst_cap = 0; dst_cap <= 12; ++dst_cap) {
            char dst[16];
            memset(dst, 0x5A, sizeof(dst));
            const size_t copied = SDL_utf8strlcpy(dst, src, dst_cap);
            if (dst_cap == 0) {
                CHECK_INT(copied, 0);
                CHECK_INT((unsigned char)dst[0], 0x5A);
            } else {
                CHECK(copied < dst_cap);
                CHECK_INT(dst[copied], '\0');
                CHECK_INT((unsigned char)dst[dst_cap], 0x5A);
            }
        }
    }
}

static const RegressionCase cases[] = {
    { "truncated_character_at_end", truncated_character_at_end },
    { "utf8strlcpy_continuation_truncation", utf8strlcpy_continuation_truncation },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
