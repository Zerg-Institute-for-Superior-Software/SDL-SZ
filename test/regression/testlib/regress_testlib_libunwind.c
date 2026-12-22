/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The call stacks that SDLTest_LogAllocations() prints with an older libunwind */

#include "SDL_internal.h"

#include "test/SDL_test_memory.c"

#include "regression.h"

static bool found_block, found_named, found_unnamed, found_garbage;

/* New blocks are full of old data */
static void *SDLCALL GarbageMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        memset(mem, 'P', size);
    }
    return mem;
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    return calloc(nmemb, size);
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    return realloc(mem, size);
}

static void SDLCALL TestFree(void *mem)
{
    free(mem);
}

static void SDLCALL CheckReport(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    const char *block = strstr(message, ": 12345 bytes\n");
    if (block) {
        found_block = true;
        found_named = (strstr(block, "\t0x4010: caller+0x10\n") != NULL);
        found_unnamed = (strstr(block, "\t0x3010: ???\n") != NULL);
    }
    if (strstr(message, "PPPP")) {
        found_garbage = true;
    }
}

static void function_without_symbol(void)
{
    void *mem;

    SDL_unsetenv_unsafe("SDL_TRACKMEM_SYMBOL_NAMES");
    SDLTest_TrackAllocations();

    mem = SDL_malloc(12345);
    REQUIRE(mem != NULL);
    SDL_SetLogOutputFunction(CheckReport, NULL);
    SDLTest_LogAllocations();
    SDL_SetLogOutputFunction(SDL_GetDefaultLogOutputFunction(), NULL);
    SDL_free(mem);

    CHECK(found_block);
    CHECK(found_named);
    CHECK(found_unnamed);
    CHECK(!found_garbage);
}

static const RegressionCase cases[] = {
    { "function_without_symbol", function_without_symbol },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    /* This must be done before SDL allocates anything */
    SDL_SetMemoryFunctions(GarbageMalloc, TestCalloc, TestRealloc, TestFree);

    return RunRegressionCases(argc, argv, cases);
}
