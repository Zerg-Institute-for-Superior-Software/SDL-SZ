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

#include "../../testautomation_memory.h"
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

/* Every allocation can fail. The path isn't remembered until one call works, so this looks it up again each time. */
static void user_folder_out_of_memory(void)
{
    static const SDL_Folder folders[] = { SDL_FOLDER_HOME, SDL_FOLDER_DESKTOP };
    static const char *expected[] = { "/", "/Desktop/" };
    const char *home = "/" TEST_ROOT;  /* doesn't exist */
    int i;

    SetVariable("HOME", home);
    SetVariable("XDG_CONFIG_HOME", home);

    /* These allocate memory the first time */
    SDL_OutOfMemory();
    SDL_getenv("HOME");
    SDL_getenv("XDG_CONFIG_HOME");

    for (i = 0; i < (int)SDL_arraysize(folders); ++i) {
        const char *path = NULL;
        int index;

        for (index = 0; !path && index < 20; ++index) {
            bool failed;
            FailAllocation(index);
            path = SDL_GetUserFolder(folders[i]);
            failed = RestoreAllocations();
            CHECK(path || failed);
        }
        CheckPath(path, home, expected[i]);
    }
    SDL_Quit();
}

static void memory_map_file(void)
{
    const size_t total_size = 140000; /* Spans >32x 4KB pages */
    char *dir = SDL_CreateTempDirectory();
    char *file_path = NULL;
    char *utf8_path = NULL;
    char *empty_path = NULL;
    char *missing_path = NULL;
    Uint8 *payload = NULL;
    SDL_MemoryMappedFile *mm = NULL;
    const Uint8 *data = NULL;
    size_t sz = 999;
    size_t i;

    REQUIRE(dir != NULL);
    REQUIRE(SDL_asprintf(&file_path, "%smmap_data.bin", dir) >= 0);
    REQUIRE(SDL_asprintf(&utf8_path, "%smmap_caf\xC3\xA9.bin", dir) >= 0);
    REQUIRE(SDL_asprintf(&empty_path, "%smmap_empty.bin", dir) >= 0);
    REQUIRE(SDL_asprintf(&missing_path, "%sdoes_not_exist.bin", dir) >= 0);

    payload = (Uint8 *)SDL_malloc(total_size);
    REQUIRE(payload != NULL);
    for (i = 0; i < total_size; ++i) {
        payload[i] = (Uint8)((i * 37 + 11) & 0xFF);
    }

    REQUIRE(SDL_SaveFile(file_path, payload, total_size));
    REQUIRE(SDL_SaveFile(utf8_path, payload, 256));
    REQUIRE(SDL_SaveFile(empty_path, "", 0));

    /* Full file mapping at offset 0 */
    mm = SDL_MemoryMapFile(file_path, 0);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == total_size);
    CHECK(SDL_memcmp(data, payload, total_size) == 0);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* Arbitrary unaligned offset within first page */
    mm = SDL_MemoryMapFile(file_path, 13);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == total_size - 13);
    CHECK(SDL_memcmp(data, payload + 13, total_size - 13) == 0);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* Arbitrary unaligned offset crossing multiple pages */
    mm = SDL_MemoryMapFile(file_path, 70001);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == total_size - 70001);
    CHECK(SDL_memcmp(data, payload + 70001, total_size - 70001) == 0);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* Exact final byte */
    mm = SDL_MemoryMapFile(file_path, total_size - 1);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == 1);
    CHECK_INT(data[0], payload[total_size - 1]);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* UTF-8 non-ASCII path */
    mm = SDL_MemoryMapFile(utf8_path, 5);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == 251);
    CHECK(SDL_memcmp(data, payload + 5, 251) == 0);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* Error cases (must not return MAP_FAILED cast as valid pointer!) */
    CHECK(SDL_MemoryMapFile(NULL, 0) == NULL);
    CHECK(SDL_MemoryMapFile("", 0) == NULL);
    CHECK(SDL_MemoryMapFile(missing_path, 0) == NULL);
    CHECK(SDL_MemoryMapFile(file_path, total_size) == NULL);
    CHECK(SDL_MemoryMapFile(file_path, total_size + 100) == NULL);
    CHECK(SDL_MemoryMapFile(empty_path, 0) == NULL);
    CHECK(SDL_MemoryMapFile(dir, 0) == NULL);

    sz = 12345;
    CHECK(SDL_GetMemoryMappedData(NULL, &sz) == NULL);
    CHECK(sz == 0);
    CHECK(!SDL_UnmapMemoryFile(NULL));

    CHECK(SDL_RemovePath(file_path));
    CHECK(SDL_RemovePath(utf8_path));
    CHECK(SDL_RemovePath(empty_path));
    CHECK(SDL_RemovePath(dir));

    SDL_free(payload);
    SDL_free(missing_path);
    SDL_free(empty_path);
    SDL_free(utf8_path);
    SDL_free(file_path);
    SDL_free(dir);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "relative_xdg_paths", relative_xdg_paths },
    { "user_folder_out_of_memory", user_folder_out_of_memory },
    { "memory_map_file", memory_map_file },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
