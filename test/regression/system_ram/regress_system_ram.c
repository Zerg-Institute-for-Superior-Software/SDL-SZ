/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_GetSystemRAM() of other systems. SDL_cpuinfo.c is built again as if this were one of them. */

#include "SDL_internal.h"

#undef SDL_PLATFORM_LINUX
#undef HAVE_SYSCONF
#undef HAVE_SYSCTLBYNAME

#if defined(TEST_VITA)
#define SDL_PLATFORM_VITA 1
#elif defined(TEST_PS2)
#define SDL_PLATFORM_PS2 1
#elif defined(TEST_HAIKU)
#define SDL_PLATFORM_HAIKU 1
#endif

#include "../../../src/cpuinfo/SDL_cpuinfo.c"

#include "../regression.h"

#if defined(TEST_VITA)

/* All of them have the same amount */
static void mebibytes(void)
{
    CHECK_INT(SDL_GetSystemRAM(), 512);
}

#elif defined(TEST_PS2)

static int memory_size;

int GetMemorySize(void)
{
    return memory_size;
}

static void mebibytes(void)
{
    static const int sizes[] = { 32, 64, 128 };
    int i;

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        SDL_SetAtomicInt(&SDL_SystemRAM, -1); /* it is only read once */
        memory_size = sizes[i] * 1024 * 1024;
        CHECK_INT(SDL_GetSystemRAM(), sizes[i]);
    }
}

#elif defined(TEST_HAIKU)

#define PAGES_PER_MIB (1024 * 1024 / B_PAGE_SIZE)

static system_info fake_info;

status_t get_system_info(system_info *info)
{
    *info = fake_info;
    return B_OK;
}

/* The memory that the system can't use counts as well */
static void mebibytes(void)
{
    SDL_SetAtomicInt(&SDL_SystemRAM, -1);
    fake_info.max_pages = 8192 * PAGES_PER_MIB;
    fake_info.ignored_pages = 0;
    CHECK_INT(SDL_GetSystemRAM(), 8192);

    SDL_SetAtomicInt(&SDL_SystemRAM, -1); /* it is only read once */
    fake_info.max_pages = 8000 * PAGES_PER_MIB;
    fake_info.ignored_pages = 192 * PAGES_PER_MIB;
    CHECK_INT(SDL_GetSystemRAM(), 8192);
}

#endif

static const RegressionCase cases[] = {
    { "mebibytes", mebibytes },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
