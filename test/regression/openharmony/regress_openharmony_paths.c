/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The paths of an OpenHarmony application, with fake functions of the system. */

#include "SDL_internal.h"

#include <sys/stat.h>

/* The library already has these functions for the host */
#define SDL_SYS_GetBasePath   openharmony_GetBasePath
#define SDL_SYS_GetExeName    openharmony_GetExeName
#define SDL_SYS_GetPrefPath   openharmony_GetPrefPath
#define SDL_SYS_GetCachePath  openharmony_GetCachePath
#define SDL_SYS_GetUserFolder openharmony_GetUserFolder
#undef SDL_GetOpenHarmonyInternalStoragePath
#define SDL_GetOpenHarmonyInternalStoragePath openharmony_GetInternalStoragePath

const char *SDL_GetOpenHarmonyInternalStoragePath(void); /* SDL_system.h has this on OpenHarmony only */

/* Don't create the directories on the host */
#define mkdir(path, mode) make_directory(path)
static int make_directory(const char *path);

#define SDL_FILESYSTEM_OPENHARMONY 1
#include "../../../src/filesystem/openharmony/SDL_sysfilesystem.c"

/* The part of SDL_openharmony.c with the paths, which has a type of the same name */
#define GetOHPathFn GetOHPathFn_core
#include "SDL_openharmony_paths.inc"

#include "../regression.h"

static const char *files_dir = "/data/storage/el2/base/haps/entry/files";
static const char *cache_dir = "/data/storage/el2/base/haps/entry/cache";
static char last_directory[1024];
static int make_directory_result;

static int make_directory(const char *path)
{
    SDL_strlcpy(last_directory, path, sizeof(last_directory));
    return make_directory_result;
}

static AbilityRuntime_ErrorCode copy_text(const char *text, char *buffer, int32_t size, int32_t *length)
{
    if ((int32_t)SDL_strlen(text) >= size) {
        return ABILITY_RUNTIME_ERROR_CODE_PARAM_INVALID;
    }
    *length = (int32_t)SDL_strlcpy(buffer, text, size);
    return ABILITY_RUNTIME_ERROR_CODE_NO_ERROR;
}

AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetFilesDir(char *buffer, int32_t bufferSize, int32_t *writeLength)
{
    return copy_text(files_dir, buffer, bufferSize, writeLength);
}

AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetCacheDir(char *buffer, int32_t bufferSize, int32_t *writeLength)
{
    return copy_text(cache_dir, buffer, bufferSize, writeLength);
}

AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetBundleName(char *buffer, int32_t bufferSize, int32_t *writeLength)
{
    return copy_text("org.libsdl.test", buffer, bufferSize, writeLength);
}

static void check_path(char *path, const char *dir)
{
    char expected[1024];

    REQUIRE(path != NULL);
    SDL_snprintf(expected, sizeof(expected), "%s/app/", dir);
    if (SDL_strcmp(path, expected) != 0) {
        printf("got %s, expected %s\n", path, expected);
    }
    CHECK(SDL_strcmp(path, expected) == 0);
    CHECK(SDL_strcmp(last_directory, expected) == 0);
    SDL_free(path);
}

/* The system may delete the files in the cache at any time, so nothing else belongs there. */
static void test_pref_path_after_cache_path(void)
{
    int i;

    for (i = 0; i < 2; ++i) {
        check_path(SDL_SYS_GetCachePath("org", "app"), cache_dir);
        check_path(SDL_SYS_GetPrefPath("org", "app"), files_dir);
    }
    CHECK(SDL_strcmp(SDL_GetOpenHarmonyInternalStoragePath(), files_dir) == 0);
}

static void test_cache_path_after_pref_path(void)
{
    int i;

    for (i = 0; i < 2; ++i) {
        check_path(SDL_SYS_GetPrefPath("org", "app"), files_dir);
        check_path(SDL_SYS_GetCachePath("org", "app"), cache_dir);
    }
    CHECK(SDL_strcmp(SDL_GetOpenHarmonyInternalCachePath(), cache_dir) == 0);
}

/* SDL has to try again with a bigger buffer for these. */
static void test_long_paths(void)
{
    static char long_files_dir[600];
    static char long_cache_dir[300];

    SDL_memset(long_files_dir, 'f', sizeof(long_files_dir) - 1);
    SDL_memset(long_cache_dir, 'c', sizeof(long_cache_dir) - 1);
    files_dir = long_files_dir;
    cache_dir = long_cache_dir;
    check_path(SDL_SYS_GetPrefPath("org", "app"), files_dir);
    check_path(SDL_SYS_GetCachePath("org", "app"), cache_dir);
}

static void check_no_path(char *path)
{
    if (path) {
        printf("got %s\n", path);
    }
    CHECK(path == NULL);
    CHECK(*SDL_GetError() != '\0');
    SDL_free(path);
    SDL_ClearError();
}

/* A folder can only be used if it exists. */
static void test_failed_directory(void)
{
    char *path;

    files_dir = cache_dir = "/usr";
    make_directory_result = -1;
    path = SDL_SYS_GetPrefPath("org", "bin");
    REQUIRE(path != NULL);
    CHECK(SDL_strcmp(path, "/usr/bin/") == 0);
    SDL_free(path);

    SDL_ClearError();
    check_no_path(SDL_SYS_GetPrefPath("org", "app"));
    check_no_path(SDL_SYS_GetPrefPath("org", "bin/env")); /* This is a file */
    check_no_path(SDL_SYS_GetCachePath("org", "app"));
}

/* SDL keeps the paths, so every case needs its own process */
static const RegressionCase cases[] = {
    { "pref_path_after_cache_path", test_pref_path_after_cache_path },
    { "cache_path_after_pref_path", test_cache_path_after_pref_path },
    { "long_paths", test_long_paths },
    { "failed_directory", test_failed_directory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
