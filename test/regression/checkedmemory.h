/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Memory functions for SDL that find wrong uses of the heap without a sanitizer.
 *
 * They count the blocks that are in use, and notice when a block is freed twice
 * or when something was written behind its end. A new block always gets the
 * address of the block of the same size that was freed last, if there is one.
 *
 * Call InstallCheckedMemory() before anything else in SDL. This can be combined
 * with FailAllocation() of testautomation_memory.h.
 */
#ifndef checkedmemory_h_
#define checkedmemory_h_

#include <SDL3/SDL.h>

#include <stdlib.h>
#include <string.h>

#define CHECKED_BLOCK_GUARD_SIZE  16384
#define CHECKED_BLOCK_GUARD_VALUE 0xFD

typedef struct CheckedBlock
{
    struct CheckedBlock *next_free;
    size_t size;
    bool in_use;
} CheckedBlock;

#define CHECKED_BLOCK_HEADER_SIZE ((sizeof(CheckedBlock) + 15) & ~(size_t)15)

static struct
{
    SDL_SpinLock lock;
    CheckedBlock *free_blocks; /* the last one that was freed comes first */
    int num_used;
    int num_double_frees;
    int num_overflows; /* this is only known when the block is freed */
} checked_memory;

static void *SDLCALL CheckedMalloc(size_t size)
{
    CheckedBlock *block;
    CheckedBlock **link;
    Uint8 *mem;

    SDL_LockSpinlock(&checked_memory.lock);
    link = &checked_memory.free_blocks;
    while (*link && (*link)->size != size) {
        link = &(*link)->next_free;
    }
    block = *link;
    if (block) {
        *link = block->next_free;
    } else {
        block = (CheckedBlock *)malloc(CHECKED_BLOCK_HEADER_SIZE + size + CHECKED_BLOCK_GUARD_SIZE);
    }
    if (block) {
        block->next_free = NULL;
        block->size = size;
        block->in_use = true;
        checked_memory.num_used++;
    }
    SDL_UnlockSpinlock(&checked_memory.lock);

    if (!block) {
        return NULL;
    }
    mem = (Uint8 *)block + CHECKED_BLOCK_HEADER_SIZE;
    memset(mem + size, CHECKED_BLOCK_GUARD_VALUE, CHECKED_BLOCK_GUARD_SIZE);
    return mem;
}

static void *SDLCALL CheckedCalloc(size_t nmemb, size_t size)
{
    void *mem = CheckedMalloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL CheckedFree(void *mem)
{
    CheckedBlock *block;

    if (!mem) {
        return;
    }
    block = (CheckedBlock *)((Uint8 *)mem - CHECKED_BLOCK_HEADER_SIZE);

    SDL_LockSpinlock(&checked_memory.lock);
    if (!block->in_use) {
        checked_memory.num_double_frees++;
    } else {
        const Uint8 *guard = (const Uint8 *)mem + block->size;
        int i;

        for (i = 0; i < CHECKED_BLOCK_GUARD_SIZE; i++) {
            if (guard[i] != CHECKED_BLOCK_GUARD_VALUE) {
                checked_memory.num_overflows++;
                break;
            }
        }
        block->in_use = false;
        block->next_free = checked_memory.free_blocks;
        checked_memory.free_blocks = block;
        checked_memory.num_used--;
    }
    SDL_UnlockSpinlock(&checked_memory.lock);
}

static void *SDLCALL CheckedRealloc(void *mem, size_t size)
{
    void *newmem = CheckedMalloc(size);

    if (newmem && mem) {
        const CheckedBlock *block = (const CheckedBlock *)((const Uint8 *)mem - CHECKED_BLOCK_HEADER_SIZE);

        memcpy(newmem, mem, SDL_min(block->size, size));
        CheckedFree(mem);
    }
    return newmem;
}

static bool InstallCheckedMemory(void)
{
    return SDL_SetMemoryFunctions(CheckedMalloc, CheckedCalloc, CheckedRealloc, CheckedFree);
}

static SDL_INLINE int GetNumCheckedBlocks(void)
{
    int result;

    SDL_LockSpinlock(&checked_memory.lock);
    result = checked_memory.num_used;
    SDL_UnlockSpinlock(&checked_memory.lock);
    return result;
}

#endif /* checkedmemory_h_ */
