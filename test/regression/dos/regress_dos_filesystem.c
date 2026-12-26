/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The folders on DOS. They are all next to the program. */

#include "SDL_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#undef SDL_FILESYSTEM_UNIX
#undef HAVE_INOTIFY
#define SDL_FILESYSTEM_DOS 1

/* The drives are folders in the real current directory here */
#define PROGRAM_PATH "C:/GAMES/TEST"

static bool read_only;

/* DOS doesn't accept a slash at the end */
static bool HasFinalSlash(const char *path)
{
    size_t len = strlen(path);

    if (len > 0 && path[len - 1] == '/') {
        errno = ENOENT;
        return true;
    }
    return false;
}

static int GetInfo(const char *path, struct stat *info)
{
    return HasFinalSlash(path) ? -1 : stat(path, info);
}

static int CreateFolder(const char *path, mode_t mode)
{
    struct stat info;

    if (HasFinalSlash(path)) {
        return -1;
    }
    if (read_only || stat(path, &info) == 0) {
        /* DOS has the same error for both */
        errno = EACCES;
        return -1;
    }
    return mkdir(path, mode);
}

#define mkdir(path, mode) CreateFolder(path, mode)
#define stat(path, info) GetInfo(path, info)

#include "fakedos.h"

#include "../../../src/filesystem/SDL_filesystem.c"
#include "../../../src/filesystem/posix/SDL_sysfsops.c"
#include "../../../src/filesystem/dos/SDL_sysfilesystem.c"

#undef mkdir
#undef stat

#include "../regression.h"

#define TEST_ROOT "regress_dos_filesystem.tmp"

#define PSP_SEGMENT 0x100

unsigned char inportb(unsigned short port)
{
    return 0xFF;
}

void outportb(unsigned short port, unsigned char data)
{
}

int __dpmi_int(int vector, __dpmi_regs *regs)
{
    CHECK_INT(vector, 0x21);
    CHECK_INT(regs->x.ax, 0x6200);
    regs->x.bx = PSP_SEGMENT;
    return 0;
}

/* The path of the program comes after the environment. The fake selector of the environment is 0. */
static void StartProgram(void)
{
    static const char environment[] = "PATH=C:\\DOS\0\0\1\0C:\\GAMES\\TEST\\TEST.EXE";

    SDL_memcpy(fake_memory, environment, sizeof(environment));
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
    StartProgram();
    RemoveTree(TEST_ROOT);
    REQUIRE(mkdir(TEST_ROOT, 0755) == 0);
    REQUIRE(chdir(TEST_ROOT) == 0);
    REQUIRE(mkdir("C:", 0755) == 0);
    REQUIRE(mkdir("C:/GAMES", 0755) == 0);
    REQUIRE(mkdir(PROGRAM_PATH, 0755) == 0);

    CheckPrefPath(NULL, "GAME", PROGRAM_PATH "/GAME/");
    CheckPrefPath("COMPANY", "FIRST", PROGRAM_PATH "/COMPANY/FIRST/");
    CheckPrefPath("COMPANY", "FIRST", PROGRAM_PATH "/COMPANY/FIRST/");
    CheckPrefPath("COMPANY", "SECOND", PROGRAM_PATH "/COMPANY/SECOND/");

    /* There are files with these names */
    REQUIRE(SDL_SaveFile(PROGRAM_PATH "/ORG", "x", 1));
    REQUIRE(SDL_SaveFile(PROGRAM_PATH "/COMPANY/APP", "x", 1));
    CheckNoPrefPath("ORG", "APP");
    CheckNoPrefPath("COMPANY", "APP");
    CheckNoPrefPath(NULL, "ORG");

    /* The program is on a CD, or on a disk with write protection */
    read_only = true;
    CheckNoPrefPath("COMPANY", "THIRD");
    {
        /* This folder is there already */
        char *path = SDL_GetPrefPath("COMPANY", "SECOND");
        CHECK(path && SDL_strcmp(path, PROGRAM_PATH "/COMPANY/SECOND/") == 0);
        SDL_free(path);
    }
    CheckNoPrefPath("OTHER", "GAME");
    CheckNoPrefPath(NULL, "OTHER");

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
