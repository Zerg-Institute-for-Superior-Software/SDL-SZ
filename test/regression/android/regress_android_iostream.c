/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_IOFromFile() as it is on Android, with a folder of the host as internal storage. The app has no assets. */

#include "SDL_internal.h"

#include <sys/stat.h>
#include <unistd.h>

#undef SDL_PLATFORM_LINUX
#define SDL_PLATFORM_ANDROID 1
#define SDL_VIDEO_DISABLED 1

/* This one is only available on Android */
#undef SDL_GetAndroidInternalStoragePath
#define SDL_GetAndroidInternalStoragePath GetFakeInternalStoragePath

static const char *GetFakeInternalStoragePath(void);

#include "../../../src/io/SDL_iostream.c"

#include "../regression.h"

#define STORAGE_PATH "regress_android_iostream.tmp"

/* An allocator that overwrites the memory when it is freed, and doesn't give it out again */
typedef union Block
{
    struct
    {
        size_t size;
        union Block *next;
    } info;
    char align[16];
} Block;

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static Block *freed_blocks;

static void *SDLCALL overwriting_malloc(size_t size)
{
    Block *block = (Block *)original_malloc(sizeof(*block) + size);

    if (!block) {
        return NULL;
    }
    block->info.size = size;
    return block + 1;
}

static void *SDLCALL overwriting_calloc(size_t nmemb, size_t size)
{
    void *mem = overwriting_malloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL overwriting_free(void *mem)
{
    Block *block = (Block *)mem - 1;

    if (!mem) {
        return;
    }
    memset(mem, '?', block->info.size);
    block->info.next = freed_blocks;
    freed_blocks = block;
}

static void *SDLCALL overwriting_realloc(void *mem, size_t size)
{
    void *new_mem = overwriting_malloc(size);

    if (mem && new_mem) {
        const size_t old_size = ((Block *)mem - 1)->info.size;
        memcpy(new_mem, mem, SDL_min(size, old_size));
        overwriting_free(mem);
    }
    return new_mem;
}

static const char *GetFakeInternalStoragePath(void)
{
    return STORAGE_PATH;
}

int Android_JNI_OpenFileDescriptor(const char *uri, const char *mode)
{
    SDL_SetError("There is no content provider");
    return -1;
}

bool Android_JNI_FileOpen(void **puserdata, const char *fileName, const char *mode)
{
    return SDL_SetError("There is no asset %s", fileName);
}

Sint64 Android_JNI_FileSize(void *userdata)
{
    return -1;
}

Sint64 Android_JNI_FileSeek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    return -1;
}

size_t Android_JNI_FileRead(void *userdata, void *buffer, size_t size, SDL_IOStatus *status)
{
    return 0;
}

size_t Android_JNI_FileWrite(void *userdata, const void *buffer, size_t size, SDL_IOStatus *status)
{
    return 0;
}

bool Android_JNI_FileClose(void *userdata)
{
    return true;
}

static void test_open_directory(void)
{
    SDL_IOStream *stream;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(overwriting_malloc, overwriting_calloc, overwriting_realloc, overwriting_free));

    mkdir(STORAGE_PATH, 0700);
    mkdir(STORAGE_PATH "/saves", 0700);

    CHECK(SDL_IOFromFile("saves", "rb") == NULL);
    printf("error: %s\n", SDL_GetError());
    CHECK(SDL_strcmp(SDL_GetError(), "saves is a directory") == 0);

    CHECK(SDL_IOFromFile("missing", "rb") == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "There is no asset missing") == 0);

    stream = SDL_IOFromFile("saves/file", "wb");
    CHECK(stream != NULL);
    CHECK(SDL_CloseIO(stream));
    CHECK(access(STORAGE_PATH "/saves/file", F_OK) == 0);

    remove(STORAGE_PATH "/saves/file");
    rmdir(STORAGE_PATH "/saves");
    rmdir(STORAGE_PATH);

    SDL_Quit();
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
    while (freed_blocks) {
        Block *next = freed_blocks->info.next;
        original_free(freed_blocks);
        freed_blocks = next;
    }
}

static const RegressionCase cases[] = {
    { "open_directory", test_open_directory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
