/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Lets SDL_SetObjectValid() run out of memory
 *
 * SDL keeps a table of all valid objects, for example windows and textures. It
 * needs new memory only when the table is full, so FillObjectTable() adds many
 * objects first. All other allocations still work.
 */
#ifndef objecttable_h_
#define objecttable_h_

#include "SDL_internal.h"

#include "regression.h"

/* The table can't get as large as this */
#define OBJECT_TABLE_LIMIT 4096

static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    char objects[OBJECT_TABLE_LIMIT]; /* only the addresses are used */
    int num_objects;
    SDL_ThreadID thread; /* only this one is counted, the drivers can have threads for the devices of the machine */
    int num_failures;
    int num_allocations; /* minus the number of blocks that were freed */
} object_table;

static void *CountAllocation(void *mem)
{
    if (mem && SDL_GetCurrentThreadID() == object_table.thread) {
        ++object_table.num_allocations;
    }
    return mem;
}

static void *SDLCALL ObjectTableMalloc(size_t size)
{
    return CountAllocation(object_table.malloc_func(size));
}

static void *SDLCALL ObjectTableCalloc(size_t nmemb, size_t size)
{
    if (nmemb >= OBJECT_TABLE_LIMIT) {
        if (SDL_GetCurrentThreadID() == object_table.thread) {
            ++object_table.num_failures;
        }
        return NULL;
    }
    return CountAllocation(object_table.calloc_func(nmemb, size));
}

static void *SDLCALL ObjectTableRealloc(void *mem, size_t size)
{
    return mem ? object_table.realloc_func(mem, size) : ObjectTableMalloc(size);
}

static void SDLCALL ObjectTableFree(void *mem)
{
    if (mem && SDL_GetCurrentThreadID() == object_table.thread) {
        --object_table.num_allocations;
    }
    object_table.free_func(mem);
}

/* After this, only the given number of objects can be created. */
static void FillObjectTable(int room)
{
    object_table.thread = SDL_GetCurrentThreadID();
    SDL_GetMemoryFunctions(&object_table.malloc_func, &object_table.calloc_func, &object_table.realloc_func, &object_table.free_func);
    SDL_SetMemoryFunctions(ObjectTableMalloc, ObjectTableCalloc, ObjectTableRealloc, ObjectTableFree);
    object_table.num_failures = 0;
    object_table.num_objects = 0;
    while (object_table.num_failures == 0) {
        REQUIRE(object_table.num_objects < OBJECT_TABLE_LIMIT);
        SDL_SetObjectValid(&object_table.objects[object_table.num_objects++], SDL_OBJECT_TYPE_UNKNOWN, true);
    }
    --object_table.num_objects; /* there was no memory for the last one */
    while (room-- > 0) {
        SDL_SetObjectValid(&object_table.objects[--object_table.num_objects], SDL_OBJECT_TYPE_UNKNOWN, false);
    }
}

/* Ends the effect of FillObjectTable(). */
static void EmptyObjectTable(void)
{
    while (object_table.num_objects > 0) {
        SDL_SetObjectValid(&object_table.objects[--object_table.num_objects], SDL_OBJECT_TYPE_UNKNOWN, false);
    }
    SDL_SetMemoryFunctions(object_table.malloc_func, object_table.calloc_func, object_table.realloc_func, object_table.free_func);
}

/* Creates an object that can't be registered. The function reports that, and nothing is left of the object. */
static SDL_INLINE void CheckCreateFails(void *(*create)(void))
{
    int allocations = 0;
    int i;

    for (i = 0; i < 4; ++i) {
        object_table.num_failures = 0;
        SDL_ClearError();
        /* SDL_Quit() might not return if there is an object that isn't valid */
        REQUIRE(create() == NULL);
        CHECK(SDL_strcmp(SDL_GetError(), "Out of memory") == 0);
        CHECK_INT(object_table.num_failures, 1);

        /* Something that is needed only once can stay in memory after the first time */
        if (i == 1) {
            allocations = object_table.num_allocations;
        }
    }
    CHECK_INT(object_table.num_allocations, allocations);
}

#endif /* objecttable_h_ */
