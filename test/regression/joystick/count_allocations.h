/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Counts the blocks of memory that SDL has allocated in the main thread, and can let it run out of memory */

#ifndef count_allocations_h_
#define count_allocations_h_

#include "regression.h"

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_ThreadID counting_thread;
static int num_allocations;
static bool array_allocations_fail;
static int num_failed_allocations;

static void AddAllocations(int count)
{
    if (SDL_GetCurrentThreadID() == counting_thread) {
        num_allocations += count;
    }
}

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = real_malloc(size);
    if (mem) {
        AddAllocations(1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem;

    if (array_allocations_fail && nmemb > 1 && SDL_GetCurrentThreadID() == counting_thread) {
        ++num_failed_allocations;
        return NULL;
    }
    mem = real_calloc(nmemb, size);
    if (mem) {
        AddAllocations(1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *new_mem = real_realloc(mem, size);
    if (new_mem && !mem) {
        AddAllocations(1);
    }
    return new_mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        AddAllocations(-1);
    }
    real_free(mem);
}

static void CountAllocations(void)
{
    counting_thread = SDL_GetCurrentThreadID();
    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
}

#endif /* count_allocations_h_ */
