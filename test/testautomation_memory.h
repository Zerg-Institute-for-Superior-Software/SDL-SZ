/**
 * Simulates running out of memory in a test
 *
 * Only the thread that calls FailAllocation() is affected. All other calls go to the memory functions
 * that were set before, so this can be used while SDL is running.
 */
#ifndef testautomation_memory_h_
#define testautomation_memory_h_

#include <SDL3/SDL.h>

static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int countdown;
    bool failed;
} failing_memory;

static bool IsAllocationFailing(void)
{
    if (SDL_GetCurrentThreadID() != failing_memory.thread || failing_memory.failed) {
        return false;
    }
    failing_memory.failed = (failing_memory.countdown-- == 0);
    return failing_memory.failed;
}

static void *SDLCALL FailingMalloc(size_t size)
{
    return IsAllocationFailing() ? NULL : failing_memory.malloc_func(size);
}

static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    return IsAllocationFailing() ? NULL : failing_memory.calloc_func(nmemb, size);
}

static void *SDLCALL FailingRealloc(void *mem, size_t size)
{
    return IsAllocationFailing() ? NULL : failing_memory.realloc_func(mem, size);
}

static void SDLCALL FailingFree(void *mem)
{
    failing_memory.free_func(mem);
}

/* Lets one allocation fail: the next one if index is 0, the one after that if it is 1, and so on. */
static void FailAllocation(int index)
{
    SDL_GetMemoryFunctions(&failing_memory.malloc_func, &failing_memory.calloc_func, &failing_memory.realloc_func, &failing_memory.free_func);
    failing_memory.thread = SDL_GetCurrentThreadID();
    failing_memory.countdown = index;
    failing_memory.failed = false;
    SDL_SetMemoryFunctions(FailingMalloc, FailingCalloc, FailingRealloc, FailingFree);
}

/* Ends the effect of FailAllocation(). Returns false if there were not enough allocations to reach the index. */
static bool RestoreAllocations(void)
{
    SDL_SetMemoryFunctions(failing_memory.malloc_func, failing_memory.calloc_func, failing_memory.realloc_func, failing_memory.free_func);
    return failing_memory.failed;
}

#endif /* testautomation_memory_h_ */
