/**
 * Filesystem test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

#if defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE)
#define HAVE_LINKS
#include <unistd.h>
#endif

#define FILESYSTEM_TEST_ROOT "testautomation_filesystem"

/* Removes everything in a directory. Links are removed, but not followed. */
static SDL_EnumerationResult SDLCALL RemoveFromDirectory(void *userdata, const char *dirname, const char *fname)
{
    char *path = NULL;

    if (SDL_asprintf(&path, "%s%s", dirname, fname) >= 0) {
        if (!SDL_RemovePath(path)) {
            SDL_EnumerateDirectory(path, RemoveFromDirectory, NULL);
            SDL_RemovePath(path);
        }
        SDL_free(path);
    }
    return SDL_ENUM_CONTINUE;
}

static void SDLCALL FilesystemTearDown(void *arg)
{
    SDL_EnumerateDirectory(FILESYSTEM_TEST_ROOT, RemoveFromDirectory, NULL);
    SDL_RemovePath(FILESYSTEM_TEST_ROOT);
}

static void SDLCALL FilesystemSetUp(void **arg)
{
    bool result;

    if (SDL_GetPathInfo(FILESYSTEM_TEST_ROOT, NULL)) {
        FilesystemTearDown(NULL);
    }
    result = SDL_CreateDirectory(FILESYSTEM_TEST_ROOT);
    SDLTest_AssertCheck(result, "Verify SDL_CreateDirectory(\"%s\") succeeded: %s", FILESYSTEM_TEST_ROOT, result ? "" : SDL_GetError());
}

/* Creates another name for a file or directory, or returns false if that isn't possible here */
static bool CreateLink(const char *target, const char *path, bool symbolic)
{
#ifdef HAVE_LINKS
    if ((symbolic ? symlink(target, path) : link(target, path)) == 0) {
        return true;
    }
#endif
    SDLTest_Log("Can't create a %s from \"%s\" to \"%s\", skipping it", symbolic ? "symbolic link" : "hard link", path, target);
    return false;
}

static void CheckFileContents(const char *path, const void *expected, size_t expected_size)
{
    size_t size = 0;
    void *contents = SDL_LoadFile(path, &size);
    SDLTest_AssertCheck(contents != NULL, "Verify SDL_LoadFile(\"%s\") succeeded: %s", path, contents ? "" : SDL_GetError());
    SDLTest_AssertCheck(size == expected_size, "Verify size of \"%s\", expected %d, got %d", path, (int)expected_size, (int)size);
    if (contents && size == expected_size) {
        SDLTest_AssertCheck(SDL_memcmp(contents, expected, size) == 0, "Verify contents of \"%s\"", path);
    }
    SDL_free(contents);
}

/**
 * Copying a file to another name of the same file must not lose its contents
 */
static int SDLCALL filesystem_testCopyFileToItself(void *arg)
{
    const char *path = FILESYSTEM_TEST_ROOT "/file.sav";
    const char *other = FILESYSTEM_TEST_ROOT "/other.sav";
    const char *names[4];
    int num_names = 0;
    Uint8 data[10000];
    int i;
    bool result;

    for (i = 0; i < (int)sizeof(data); ++i) {
        data[i] = (Uint8)(i * 7 + i / 256);
    }
    result = SDL_SaveFile(path, data, sizeof(data));
    SDLTest_AssertCheck(result, "Verify SDL_SaveFile(\"%s\") succeeded: %s", path, result ? "" : SDL_GetError());

    names[num_names++] = path;
    names[num_names++] = FILESYSTEM_TEST_ROOT "/./file.sav";
    if (CreateLink("file.sav", FILESYSTEM_TEST_ROOT "/symlink.sav", true)) {
        names[num_names++] = FILESYSTEM_TEST_ROOT "/symlink.sav";
    }
    if (CreateLink(path, FILESYSTEM_TEST_ROOT "/hardlink.sav", false)) {
        names[num_names++] = FILESYSTEM_TEST_ROOT "/hardlink.sav";
    }

    /* It isn't documented whether this succeeds, but either way the data has to survive */
    for (i = 0; i < num_names; ++i) {
        result = SDL_CopyFile(path, names[i]);
        SDLTest_AssertPass("SDL_CopyFile(\"%s\", \"%s\") returned %s", path, names[i], result ? "true" : "false");
        CheckFileContents(path, data, sizeof(data));
        SDL_SaveFile(path, data, sizeof(data));

        result = SDL_CopyFile(names[i], path);
        SDLTest_AssertPass("SDL_CopyFile(\"%s\", \"%s\") returned %s", names[i], path, result ? "true" : "false");
        CheckFileContents(path, data, sizeof(data));
        SDL_SaveFile(path, data, sizeof(data));
    }

    /* Copying to another file works, no matter if it exists */
    for (i = 0; i < 2; ++i) {
        result = SDL_CopyFile(path, other);
        SDLTest_AssertCheck(result, "Verify SDL_CopyFile(\"%s\", \"%s\") succeeded: %s", path, other, result ? "" : SDL_GetError());
        CheckFileContents(other, data, sizeof(data));
        CheckFileContents(path, data, sizeof(data));

        result = SDL_SaveFile(path, data, sizeof(data) / 2);
        SDLTest_AssertCheck(result, "Verify SDL_SaveFile(\"%s\") succeeded: %s", path, result ? "" : SDL_GetError());
        result = SDL_CopyFile(path, other);
        SDLTest_AssertCheck(result, "Verify SDL_CopyFile(\"%s\", \"%s\") succeeded: %s", path, other, result ? "" : SDL_GetError());
        CheckFileContents(other, data, sizeof(data) / 2);

        result = SDL_SaveFile(path, data, sizeof(data));
        SDLTest_AssertCheck(result, "Verify SDL_SaveFile(\"%s\") succeeded: %s", path, result ? "" : SDL_GetError());
    }

    return TEST_COMPLETED;
}

/* Compares a path that SDL has returned, which has backslashes on Windows */
static bool IsSamePath(const char *path, const char *expected)
{
    for (; *path && *expected; ++path, ++expected) {
#ifdef SDL_PLATFORM_WINDOWS
        if (*path == '\\' && *expected == '/') {
            continue;
        }
#endif
        if (*path != *expected) {
            break;
        }
    }
    return *path == '\0' && *expected == '\0';
}

/* Checks that a pattern matches exactly one path, or none if expected is NULL */
static void CheckGlob(const char *path, const char *pattern, SDL_GlobFlags flags, const char *expected)
{
    const int expected_count = expected ? 1 : 0;
    int count = -1;
    char **files = SDL_GlobDirectory(path, pattern, flags, &count);
    SDLTest_AssertCheck(files != NULL, "Verify SDL_GlobDirectory(\"%s\", \"%s\", 0x%x) succeeded: %s", path, pattern, (unsigned int)flags, files ? "" : SDL_GetError());
    if (!files) {
        return;
    }
    SDLTest_AssertCheck(count == expected_count, "Verify count for \"%s\" in \"%s\", expected %d, got %d", pattern, path, expected_count, count);
    if (expected && count == 1) {
        SDLTest_AssertCheck(IsSamePath(files[0], expected), "Verify result for \"%s\" in \"%s\", expected \"%s\", got \"%s\"", pattern, path, expected, files[0]);
    }
    SDL_free(files);
}

/**
 * Case-insensitive patterns don't depend on the name of the directory that is searched
 */
static int SDLCALL filesystem_testGlobCaseInsensitivePath(void *arg)
{
    /* Case folding changes the length of these names in UTF-8 */
    static const char *names[] = {
        "ascii",
        "\xC4\xB0stanbul",                       /* U+0130, 2 bytes become 3 */
        "GRO\xE1\xBA\x9E",                       /* U+1E9E, 3 bytes become 2 */
        "\xE2\x84\xAA\xE2\x84\xAA\xE2\x84\xAA",  /* U+212A, 3 bytes become 1 */
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(names); ++i) {
        char path[128];
        char file[256];

        SDL_snprintf(path, sizeof(path), "%s/%s", FILESYSTEM_TEST_ROOT, names[i]);
        SDL_snprintf(file, sizeof(file), "%s/Sub", path);
        if (!SDL_CreateDirectory(file)) {
            SDLTest_Log("Can't create \"%s\", skipping it: %s", file, SDL_GetError());
            continue;
        }
        SDL_snprintf(file, sizeof(file), "%s/File.txt", path);
        SDLTest_AssertCheck(SDL_SaveFile(file, "1", 1), "Verify \"%s\" was created", file);
        SDL_snprintf(file, sizeof(file), "%s/Sub/Other.dat", path);
        SDLTest_AssertCheck(SDL_SaveFile(file, "2", 1), "Verify \"%s\" was created", file);

        CheckGlob(path, "File.txt", 0, "File.txt");
        CheckGlob(path, "file.TXT", 0, NULL);
        CheckGlob(path, "file.TXT", SDL_GLOB_CASEINSENSITIVE, "File.txt");
        CheckGlob(path, "*.TXT", SDL_GLOB_CASEINSENSITIVE, "File.txt");
        CheckGlob(path, "ile.txt", SDL_GLOB_CASEINSENSITIVE, NULL);
        CheckGlob(path, "/file.txt", SDL_GLOB_CASEINSENSITIVE, NULL);
        CheckGlob(path, "SUB", SDL_GLOB_CASEINSENSITIVE, "Sub");
        CheckGlob(path, "SUB/O*.DAT", SDL_GLOB_CASEINSENSITIVE, "Sub/Other.dat");
    }

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

static const SDLTest_TestCaseReference filesystemTestCopyFileToItself = {
    filesystem_testCopyFileToItself, "filesystem_testCopyFileToItself", "Test copying a file to itself", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobCaseInsensitivePath = {
    filesystem_testGlobCaseInsensitivePath, "filesystem_testGlobCaseInsensitivePath", "Test case-insensitive patterns in directories with special names", TEST_ENABLED
};

static const SDLTest_TestCaseReference *filesystemTests[] = {
    &filesystemTestCopyFileToItself,
    &filesystemTestGlobCaseInsensitivePath,
    NULL
};

SDLTest_TestSuiteReference filesystemTestSuite = {
    "Filesystem",
    FilesystemSetUp,
    filesystemTests,
    FilesystemTearDown
};
