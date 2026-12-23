/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The folders for the files of an application on Haiku */

#include "SDL_internal.h"

#include <sys/param.h>

#include "fakebe.h"

/* The library already has these functions for the host */
#define SDL_SYS_GetBasePath   Haiku_GetBasePath
#define SDL_SYS_GetExeName    Haiku_GetExeName
#define SDL_SYS_GetPrefPath   Haiku_GetPrefPath
#define SDL_SYS_GetCachePath  Haiku_GetCachePath
#define SDL_SYS_GetUserFolder Haiku_GetUserFolder

#define SDL_FILESYSTEM_HAIKU 1
#include "../../../src/filesystem/haiku/SDL_sysfilesystem.cc"

#include "../regression.h"

static std::string last_directory;
static status_t create_result = B_OK;

status_t find_path(const void *, path_base_directory, const char *, char *path, size_t size)
{
    SDL_strlcpy(path, "/boot/home/Game/Game", size);
    return B_OK;
}

status_t find_directory(directory_which which, dev_t, bool, char *path, int32 size)
{
    SDL_strlcpy(path, (which == B_USER_CACHE_DIRECTORY) ? "/boot/home/config/cache" : "/boot/home/config/settings", (size_t)size);
    return B_OK;
}

/* Succeeds if the directory exists already */
status_t create_directory(const char *path, mode_t)
{
    last_directory = path;
    return create_result;
}

static void check_path(char *path, const char *expected)
{
    if (create_result == B_OK) {
        REQUIRE(path != NULL);
        if (SDL_strcmp(path, expected) != 0) {
            printf("the path is %s\n", path);
        }
        CHECK(SDL_strcmp(path, expected) == 0);
    } else {
        if (path) {
            printf("got %s\n", path);
        }
        CHECK(path == NULL);
        CHECK(*SDL_GetError() != '\0');
    }
    CHECK(last_directory == expected);
    SDL_free(path);
}

static void check_paths(void)
{
    SDL_ClearError();
    check_path(Haiku_GetPrefPath("Company", "Game"), "/boot/home/config/settings/Company/Game/");
    SDL_ClearError();
    check_path(Haiku_GetPrefPath("", "Game"), "/boot/home/config/settings/Game/");
    SDL_ClearError();
    check_path(Haiku_GetCachePath("Company", "Game"), "/boot/home/config/cache/Company/Game/");
}

static void test_pref_path(void)
{
    check_paths();

    /* The disk is full, for example */
    create_result = B_ERROR;
    check_paths();
}

static const RegressionCase cases[] = {
    { "pref_path", test_pref_path },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
