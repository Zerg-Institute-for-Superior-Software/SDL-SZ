/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The folders of the user on Unix. SDL remembers some of them and the environment, so these tests need their own process. */

#include "SDL_internal.h"

#include "regression.h"

#define TEST_ROOT "regress_unix_filesystem.tmp"

static SDL_EnumerationResult SDLCALL RemoveEntry(void *userdata, const char *dirname, const char *fname)
{
    char *path = NULL;
    SDL_PathInfo info;

    (void)userdata;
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

static void SetVariable(const char *name, const char *value)
{
    REQUIRE(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true));
}

static void CheckPath(const char *actual, const char *root, const char *expected)
{
    char *path = NULL;
    REQUIRE(SDL_asprintf(&path, "%s%s", root, expected) >= 0);
    CHECK(actual != NULL);
    if (actual) {
        CHECK(SDL_strcmp(actual, path) == 0);
        if (SDL_strcmp(actual, path) != 0) {
            printf("got \"%s\", expected \"%s\"\n", actual, path);
        }
    }
    SDL_free(path);
}

/* The XDG Base Directory Specification says that relative paths in these variables are invalid and should be ignored */
static void relative_xdg_paths(void)
{
    static const char home_dirs[] = "XDG_MUSIC_DIR=\"$HOME/Songs\"\n";
    static const char other_dirs[] = "XDG_MUSIC_DIR=\"$HOME/Wrong\"\nXDG_VIDEOS_DIR=\"$HOME/Movies\"\n";
    char *cwd = SDL_GetCurrentDirectory();
    char *root = NULL;
    char *home = NULL;
    char *absolute = NULL;
    char *path;

    REQUIRE(cwd != NULL);
    REQUIRE(SDL_asprintf(&root, "%s%s/", cwd, TEST_ROOT) >= 0);
    REQUIRE(SDL_asprintf(&home, "%shome", root) >= 0);
    REQUIRE(SDL_asprintf(&absolute, "%sabsolute", root) >= 0);

    RemoveTree(TEST_ROOT);
    REQUIRE(SDL_CreateDirectory(TEST_ROOT "/home/.config"));
    REQUIRE(SDL_CreateDirectory(TEST_ROOT "/config"));
    REQUIRE(SDL_SaveFile(TEST_ROOT "/home/.config/user-dirs.dirs", home_dirs, sizeof(home_dirs) - 1));
    REQUIRE(SDL_SaveFile(TEST_ROOT "/config/user-dirs.dirs", other_dirs, sizeof(other_dirs) - 1));
    SetVariable("HOME", home);

    SetVariable("XDG_DATA_HOME", TEST_ROOT "/data");
    path = SDL_GetPrefPath("Org", "App");
    CheckPath(path, home, "/.local/share/Org/App/");
    SDL_free(path);

    SetVariable("XDG_CACHE_HOME", "./" TEST_ROOT "/cache");
    path = SDL_GetCachePath("Org", "App");
    CheckPath(path, home, "/.cache/Org/App/");
    SDL_free(path);

    SetVariable("XDG_CONFIG_HOME", TEST_ROOT "/config");
    CheckPath(SDL_GetUserFolder(SDL_FOLDER_MUSIC), home, "/Songs/");

    /* The same variables with absolute paths */
    SetVariable("XDG_DATA_HOME", absolute);
    path = SDL_GetPrefPath("Org", "App");
    CheckPath(path, absolute, "/Org/App/");
    SDL_free(path);

    SetVariable("XDG_CACHE_HOME", absolute);
    path = SDL_GetCachePath("Org", "Cache");
    CheckPath(path, absolute, "/Org/Cache/");
    SDL_free(path);

    SDL_free(absolute);
    REQUIRE(SDL_asprintf(&absolute, "%sconfig", root) >= 0);
    SetVariable("XDG_CONFIG_HOME", absolute);
    CheckPath(SDL_GetUserFolder(SDL_FOLDER_VIDEOS), home, "/Movies/");

    RemoveTree(TEST_ROOT);
    SDL_free(absolute);
    SDL_free(home);
    SDL_free(root);
    SDL_free(cwd);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "relative_xdg_paths", relative_xdg_paths },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
