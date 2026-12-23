/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The call stacks that SDLTest_LogAllocations() prints on Windows, with a fake dbghelp.dll.
 * On other systems, the other functions of Windows are fakes as well.
 */

#include "SDL_internal.h"

#include <SDL3/SDL_test.h>

#ifndef SDL_PLATFORM_WIN32
#define SDL_PLATFORM_WIN32 1
#define FAKE_WINDOWS
#endif

#include <windows.h>
#include <dbghelp.h>

/* SymInitialize() can be called once in a process, so it fails if the program already uses the library */
static bool program_uses_dbghelp;

static BOOL WINAPI FakeSymInitialize(HANDLE process, PCSTR search_path, BOOL invade_process)
{
    return program_uses_dbghelp ? FALSE : TRUE;
}

static BOOL WINAPI FakeSymFromAddr(HANDLE process, DWORD64 address, PDWORD64 displacement, PSYMBOL_INFO symbol)
{
    SDL_strlcpy(symbol->Name, "function", symbol->MaxNameLen);
    *displacement = 0x10;
    return TRUE;
}

static BOOL WINAPI FakeSymGetLineFromAddr64(HANDLE process, DWORD64 address, PDWORD displacement, PIMAGEHLP_LINE64 line)
{
    static char filename[] = "file.c";
    line->FileName = filename;
    line->LineNumber = 123;
    *displacement = 0;
    return TRUE;
}

static SDL_SharedObject *FakeLoadObject(const char *filename)
{
    static int object;
    return (SDL_SharedObject *)&object;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *object, const char *name)
{
    if (SDL_strcmp(name, "SymInitialize") == 0) {
        return (SDL_FunctionPointer)FakeSymInitialize;
    } else if (SDL_strcmp(name, "SymFromAddr") == 0) {
        return (SDL_FunctionPointer)FakeSymFromAddr;
    } else if (SDL_strcmp(name, "SymGetLineFromAddr64") == 0) {
        return (SDL_FunctionPointer)FakeSymGetLineFromAddr64;
    }
    return NULL;
}

static void FakeUnloadObject(SDL_SharedObject *object)
{
}

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define SDL_LoadObject   FakeLoadObject
#define SDL_LoadFunction FakeLoadFunction
#define SDL_UnloadObject FakeUnloadObject

#include "test/SDL_test_memory.c"

#include "regression.h"

#ifdef FAKE_WINDOWS

HANDLE WINAPI GetCurrentProcess(void)
{
    return NULL;
}

USHORT WINAPI RtlCaptureStackBackTrace(ULONG skip, ULONG capture, PVOID *trace, PULONG hash)
{
    static char functions[8];
    USHORT i;

    for (i = 0; i + skip < SDL_arraysize(functions) && i < capture; ++i) {
        trace[i] = &functions[i + skip];
    }
    return i;
}

#endif /* FAKE_WINDOWS */

static const char *wanted_description;
static int frames, wanted_frames;

static void SDLCALL CheckReport(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    const char *line = message;
    const size_t length = strlen(wanted_description);

    while ((line = strstr(line, "\n\t0x")) != NULL) {
        const char *description = strstr(line, ": ");
        ++line;
        ++frames;
        if (description && strncmp(description + 2, wanted_description, length) == 0) {
            ++wanted_frames;
        }
    }
}

static void CheckFrames(const char *description)
{
    void *mem;

    SDLTest_TrackAllocations();
    mem = SDL_malloc(1);
    REQUIRE(mem != NULL);

    wanted_description = description;
    SDL_SetLogOutputFunction(CheckReport, NULL);
    SDLTest_LogAllocations();
    SDL_SetLogOutputFunction(SDL_GetDefaultLogOutputFunction(), NULL);
    SDL_free(mem);

    CHECK(frames > 0);
    CHECK_INT(wanted_frames, frames);
}

/* These only work in a process that hasn't called SDLTest_TrackAllocations() yet */

static void with_symbols(void)
{
    CheckFrames("function+0x10 file.c:123\n");
}

static void without_symbols(void)
{
    program_uses_dbghelp = true;
    CheckFrames("???+0x0 :0\n");
}

static const RegressionCase cases[] = {
    { "with_symbols", with_symbols },
    { "without_symbols", without_symbols },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
