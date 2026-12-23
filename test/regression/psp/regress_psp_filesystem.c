/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The folders on the PSP. They are all next to the program, which is the current directory. */

#include "SDL_internal.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#undef SDL_FILESYSTEM_UNIX
#define SDL_FILESYSTEM_PSP 1

/* The memory stick is a folder in the real current directory here */
#define PROGRAM_PATH "ms0:/PSP/GAME/Test"

static char *GetCurrentDirectory(char *buffer, size_t size)
{
    SDL_strlcpy(buffer, PROGRAM_PATH, size);
    return buffer;
}

static int CreateFolder(const char *path, mode_t mode)
{
    if (SDL_strcmp(path, "ms0:") == 0) {
        /* This is a device */
        errno = EINVAL;
        return -1;
    }
    return mkdir(path, mode);
}

#define getcwd(buffer, size) GetCurrentDirectory(buffer, size)
#define mkdir(path, mode)    CreateFolder(path, mode)

#include "../../../src/filesystem/SDL_filesystem.c"
#include "../../../src/filesystem/posix/SDL_sysfsops.c"
#include "../../../src/filesystem/psp/SDL_sysfilesystem.c"

#undef mkdir

#include "regression.h"

#define TEST_ROOT "regress_psp_filesystem.tmp"

static SDL_EnumerationResult SDLCALL RemoveEntry(void *userdata, const char *dirname, const char *fname)
{
    char *path = NULL;
    SDL_PathInfo info;

    REQUIRE(SDL_asprintf(&path, "%s%s", dirname, fname) >= 0);
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        SDL_EnumerateDirectory(path, RemoveEntry, NULL);
    }
    SDL_RemovePath(path);
    SDL_free(path);
    return SDL_ENUM_CONTINUE;
}

static void RemoveTree(const char *path)
{
    SDL_EnumerateDirectory(path, RemoveEntry, NULL);
    SDL_RemovePath(path);
}

/* It must also be possible to save files there */
static void CheckPrefPath(const char *org, const char *app, const char *expected)
{
    char *path = SDL_GetPrefPath(org, app);
    char *file = NULL;

    CHECK(path != NULL);
    if (path) {
        CHECK(SDL_strcmp(path, expected) == 0);
        REQUIRE(SDL_asprintf(&file, "%ssave.dat", path) >= 0);
        CHECK(SDL_SaveFile(file, "x", 1));
    }
    SDL_free(file);
    SDL_free(path);
}

static void pref_path(void)
{
    RemoveTree(TEST_ROOT);
    REQUIRE(SDL_CreateDirectory(TEST_ROOT "/" PROGRAM_PATH));
    REQUIRE(chdir(TEST_ROOT) == 0);

    CheckPrefPath(NULL, "Game", PROGRAM_PATH "/Game/");
    CheckPrefPath("", "Game", PROGRAM_PATH "/Game/");
    CheckPrefPath("My Company", "First Game", PROGRAM_PATH "/My Company/First Game/");
    CheckPrefPath("My Company", "First Game", PROGRAM_PATH "/My Company/First Game/");
    CheckPrefPath("My Company", "Second Game", PROGRAM_PATH "/My Company/Second Game/");

    /* There are files with these names */
    REQUIRE(SDL_SaveFile(PROGRAM_PATH "/Org", "x", 1));
    REQUIRE(SDL_SaveFile(PROGRAM_PATH "/My Company/App", "x", 1));
    CHECK(SDL_GetPrefPath("Org", "App") == NULL);
    CHECK(SDL_GetPrefPath("My Company", "App") == NULL);
    CHECK(SDL_GetPrefPath(NULL, "Org") == NULL);

    REQUIRE(chdir("..") == 0);
    RemoveTree(TEST_ROOT);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "pref_path", pref_path },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
