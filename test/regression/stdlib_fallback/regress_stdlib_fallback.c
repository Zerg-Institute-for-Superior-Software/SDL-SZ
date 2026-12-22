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
 * This file defines everything that is in SDL_string.c, so the linker doesn't take
 * that file from the library and all of SDL uses these functions here.
 */
#include "SDL_internal.h"

#undef HAVE_MEMCMP
#undef HAVE_STRCHR
#undef HAVE_INDEX
#undef HAVE_STRRCHR
#undef HAVE_RINDEX
#include "stdlib/SDL_string.c"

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

static const RegressionCase cases[] = {
    { "memcmp_unsigned_bytes", memcmp_unsigned_bytes },
    { "strchr_high_bytes", strchr_high_bytes },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
