/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Counts the blocks that SDL didn't free yet. SDL_GetNumAllocations() is disabled in normal builds. */
#ifndef allocations_h_
#define allocations_h_

static SDL_AtomicInt num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = malloc(size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = calloc(nmemb, size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *result = realloc(mem, size);
    if (result && !mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    free(mem);
}

/* This has to be called before any other SDL function */
static void CountAllocations(void)
{
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
}

#endif /* allocations_h_ */
