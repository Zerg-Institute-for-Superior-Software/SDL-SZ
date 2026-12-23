/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The folder for the files of a program on the PlayStation Vita, which is on the memory card */

#include "SDL_internal.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#undef SDL_FILESYSTEM_UNIX
#define SDL_FILESYSTEM_VITA 1

#include "../../../src/filesystem/SDL_filesystem.c"
#include "../../../src/filesystem/posix/SDL_sysfsops.c"
#include "../../../src/filesystem/vita/SDL_sysfilesystem.c"

#include "fakevita.h"
#include "../regression.h"

#define TEST_ROOT "regress_vita_filesystem.tmp"

static bool card_full;

/* The memory card is a folder in the real current directory here */
int sceIoMkdir(const char *path, SceMode mode)
{
    struct stat info;
    int error = 0;

    if (stat(path, &info) == 0) {
        error = EEXIST;
    } else if (card_full) {
        error = ENOSPC;
    } else if (mkdir(path, 0755) != 0) {
        error = errno;
    }
    return error ? (int)(0x80010000u | (unsigned int)error) : 0;
}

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

static void CheckNoPrefPath(const char *org, const char *app)
{
    char *path;

    SDL_ClearError();
    path = SDL_GetPrefPath(org, app);
    if (path) {
        printf("got %s\n", path);
    }
    CHECK(path == NULL);
    CHECK(*SDL_GetError() != '\0');
    SDL_free(path);
}

static void pref_path(void)
{
    RemoveTree(TEST_ROOT);
    REQUIRE(mkdir(TEST_ROOT, 0755) == 0);
    REQUIRE(chdir(TEST_ROOT) == 0);
    REQUIRE(mkdir("ux0:", 0755) == 0);
    REQUIRE(mkdir("ux0:/data", 0755) == 0);

    CheckPrefPath(NULL, "Game", "ux0:/data/Game/");
    CheckPrefPath("My Company", "First Game", "ux0:/data/My Company/First Game/");
    CheckPrefPath("My Company", "First Game", "ux0:/data/My Company/First Game/");
    CheckPrefPath("My Company", "Second Game", "ux0:/data/My Company/Second Game/");

    /* There are files with these names */
    REQUIRE(SDL_SaveFile("ux0:/data/Org", "x", 1));
    REQUIRE(SDL_SaveFile("ux0:/data/My Company/App", "x", 1));
    CheckNoPrefPath("Org", "App");
    CheckNoPrefPath("My Company", "App");
    CheckNoPrefPath(NULL, "Org");

    /* The folders that exist can still be used */
    card_full = true;
    CheckNoPrefPath("My Company", "Third Game");
    CheckNoPrefPath("Other Company", "Game");
    CheckNoPrefPath(NULL, "Other Game");
    CheckPrefPath("My Company", "First Game", "ux0:/data/My Company/First Game/");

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
