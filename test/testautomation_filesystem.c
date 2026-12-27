/**
 * Filesystem test suite
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"
#include "testautomation_memory.h"

// Cygwin defines both platform macros, but SDL uses its Win32 filesystem backend.
#if defined(SDL_PLATFORM_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE)
#define HAVE_POSIX_FILESYSTEM
#include <sys/stat.h>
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

#ifdef SDL_PLATFORM_WIN32
/* Windows only allows this to administrators and in developer mode, and it needs to know if the target is a directory */
static bool CreateWindowsSymbolicLink(const char *target, const char *path)
{
    typedef BOOLEAN (WINAPI *pfnCreateSymbolicLinkA)(LPCSTR, LPCSTR, DWORD);
    pfnCreateSymbolicLinkA pCreateSymbolicLinkA = (pfnCreateSymbolicLinkA)GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateSymbolicLinkA");
    const char *name = SDL_strrchr(path, '/') + 1;
    DWORD flags = 0x2; /* SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE */
    SDL_PathInfo info;
    char buffer[256];
    char *c;

    SDL_snprintf(buffer, sizeof(buffer), "%.*s%s", (int)(name - path), path, target);
    if (SDL_GetPathInfo(buffer, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        flags |= 0x1; /* SYMBOLIC_LINK_FLAG_DIRECTORY */
    }

    SDL_strlcpy(buffer, target, sizeof(buffer));
    for (c = buffer; *c; ++c) {
        if (*c == '/') {
            *c = '\\';
        }
    }
    return pCreateSymbolicLinkA && pCreateSymbolicLinkA(path, buffer, flags);
}
#endif

/* Creates another name for a file or directory, or returns false if that isn't possible here */
static bool CreateLink(const char *target, const char *path, bool symbolic)
{
#ifdef HAVE_POSIX_FILESYSTEM
    if ((symbolic ? symlink(target, path) : link(target, path)) == 0) {
        return true;
    }
#elif defined(SDL_PLATFORM_WIN32)
    if (symbolic ? CreateWindowsSymbolicLink(target, path) : CreateHardLinkA(path, target, NULL)) {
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

/**
 * '?' matches one character, no matter how many bytes it has in UTF-8
 */
static int SDLCALL filesystem_testGlobQuestionMark(void *arg)
{
    static const char *characters[] = {
        "a",
        "\xC3\xB8",          /* U+00F8 */
        "\xE6\x97\xA5",      /* U+65E5 */
        "\xF0\x9F\x98\x80",  /* U+1F600 */
    };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(characters); ++i) {
        char path[64];
        char name[32];

        SDL_snprintf(path, sizeof(path), "%s/%d", FILESYSTEM_TEST_ROOT, i + 1);
        SDL_CreateDirectory(path);
        for (j = 0; j < 2; ++j) {
            /* A name that is only this character, and one that has it in the middle */
            char file[128];
            SDL_snprintf(name, sizeof(name), j ? "x%sy.dat" : "%s.txt", characters[i]);
            SDL_snprintf(file, sizeof(file), "%s/%s", path, name);
            if (!SDL_SaveFile(file, "1", 1)) {
                SDLTest_Log("Can't create \"%s\", skipping it: %s", file, SDL_GetError());
                continue;
            }
            if (j == 0) {
                CheckGlob(path, "?.txt", 0, name);
                CheckGlob(path, "?.TXT", SDL_GLOB_CASEINSENSITIVE, name);
                CheckGlob(path, "??.txt", 0, NULL);
                CheckGlob(path, "??.TXT", SDL_GLOB_CASEINSENSITIVE, NULL);
                CheckGlob(path, "*?.txt", 0, name);
                CheckGlob(path, "?*.txt", 0, name);
                CheckGlob(path, "*??.txt", 0, NULL);
                CheckGlob(path, "??*.txt", 0, NULL);
                CheckGlob(path, "?????", 0, name);
                CheckGlob(path, "??????", 0, NULL);
            } else {
                CheckGlob(path, "x?y.dat", 0, name);
                CheckGlob(path, "???.dat", 0, name);
                CheckGlob(path, "????.dat", 0, NULL);
                CheckGlob(path, "x??.dat", 0, name);
                CheckGlob(path, "*??y.dat", 0, name);
                CheckGlob(path, "*???y.dat", 0, NULL);
            }
        }
    }

    return TEST_COMPLETED;
}

static void CheckFiles(const char *path, char **files, int count, const char **expected, int expected_count)
{
    int i, j;

    SDLTest_AssertCheck(count == expected_count, "Verify count for \"%s\", expected %d, got %d", path, expected_count, count);
    for (i = 0; i < expected_count; ++i) {
        int found = 0;
        for (j = 0; j < count; ++j) {
            if (IsSamePath(files[j], expected[i])) {
                ++found;
            }
        }
        SDLTest_AssertCheck(found == 1, "Verify \"%s\" was found once in \"%s\", got %d", expected[i], path, found);
    }
}

static void CheckGlobAll(const char *path, const char **expected, int expected_count)
{
    int count = -1;
    char **files = SDL_GlobDirectory(path, NULL, 0, &count);
    SDLTest_AssertCheck(files != NULL, "Verify SDL_GlobDirectory(\"%s\", NULL) succeeded: %s", path, files ? "" : SDL_GetError());
    if (files) {
        CheckFiles(path, files, count, expected, expected_count);
        SDL_free(files);
    }
}

/**
 * A link to a parent directory must not be followed forever
 */
static int SDLCALL filesystem_testGlobLinkCycle(void *arg)
{
    const char *tree = FILESYSTEM_TEST_ROOT "/tree";
    static const char *one_cycle[] = { "file.txt", "sub", "sub/file.txt", "loop" };
    static const char *two_cycles[] = { "file.txt", "sub", "sub/file.txt", "loop", "sub/up" };
    static const char *other_links[] = {
        "file.txt", "sub", "sub/file.txt", "loop", "sub/up", "link1", "link1/other.txt", "link2", "link2/other.txt"
    };
    char **files;
    int count = 0;

    SDL_CreateDirectory(FILESYSTEM_TEST_ROOT "/tree/sub");
    SDL_CreateDirectory(FILESYSTEM_TEST_ROOT "/other");
    SDL_SaveFile(FILESYSTEM_TEST_ROOT "/tree/file.txt", "1", 1);
    SDL_SaveFile(FILESYSTEM_TEST_ROOT "/tree/sub/file.txt", "1", 1);
    SDL_SaveFile(FILESYSTEM_TEST_ROOT "/other/other.txt", "1", 1);
    if (!CreateLink(".", FILESYSTEM_TEST_ROOT "/tree/loop", true)) {
        return TEST_SKIPPED;
    }

    CheckGlobAll(tree, one_cycle, SDL_arraysize(one_cycle));

    /* Two of these links would take forever if they were followed, so stop here if one is */
    files = SDL_GlobDirectory(tree, NULL, 0, &count);
    SDL_free(files);
    if (count > (int)SDL_arraysize(one_cycle)) {
        return TEST_ABORTED;
    }

    if (CreateLink("..", FILESYSTEM_TEST_ROOT "/tree/sub/up", true)) {
        CheckGlobAll(tree, two_cycles, SDL_arraysize(two_cycles));
    }

    /* Other links are followed, even if two of them lead to the same directory */
    if (CreateLink("../other", FILESYSTEM_TEST_ROOT "/tree/link1", true) &&
        CreateLink("../other", FILESYSTEM_TEST_ROOT "/tree/link2", true)) {
        CheckGlobAll(tree, other_links, SDL_arraysize(other_links));
    }

    /* A pattern has a limited depth, so it can go through any link */
    CheckGlob(tree, "loop/f*.txt", 0, "loop/file.txt");
    CheckGlob(tree, "sub/up/file.txt", 0, "sub/up/file.txt");

    return TEST_COMPLETED;
}

/* Checks everything below a directory in a storage. Returns false if the number of files is wrong. */
static bool CheckGlobStorage(SDL_Storage *storage, const char *path, const char **expected, int expected_count)
{
    int count = -1;
    char **files = SDL_GlobStorageDirectory(storage, path, NULL, 0, &count);
    SDLTest_AssertCheck(files != NULL, "Verify SDL_GlobStorageDirectory(\"%s\", NULL) succeeded: %s", path, files ? "" : SDL_GetError());
    if (files) {
        CheckFiles(path, files, count, expected, expected_count);
        SDL_free(files);
    }
    return count == expected_count;
}

/**
 * A storage must not follow a link to a parent directory forever, either
 */
static int SDLCALL filesystem_testGlobStorageLinkCycle(void *arg)
{
    static const char *no_cycle[] = { "tree", "tree/file.txt", "tree/sub", "tree/sub/file.txt" };
    static const char *one_cycle[] = { "tree", "tree/file.txt", "tree/sub", "tree/sub/file.txt", "tree/loop" };
    static const char *two_cycles[] = { "tree", "tree/file.txt", "tree/sub", "tree/sub/file.txt", "tree/loop", "tree/sub/top" };
    static const char *subdirectory[] = { "file.txt", "top", "top/tree", "top/tree/file.txt", "top/tree/loop", "top/tree/sub" };
    SDL_Storage *storage;
    char *file;

    SDL_CreateDirectory(FILESYSTEM_TEST_ROOT "/tree/sub");
    SDL_SaveFile(FILESYSTEM_TEST_ROOT "/tree/file.txt", "1", 1);
    SDL_SaveFile(FILESYSTEM_TEST_ROOT "/tree/sub/file.txt", "1", 1);

    storage = SDL_OpenFileStorage(FILESYSTEM_TEST_ROOT);
    SDLTest_AssertCheck(storage != NULL, "Verify SDL_OpenFileStorage(\"%s\") succeeded: %s", FILESYSTEM_TEST_ROOT, storage ? "" : SDL_GetError());
    if (!storage) {
        return TEST_ABORTED;
    }

    CheckGlobStorage(storage, "", no_cycle, SDL_arraysize(no_cycle));

    if (!CreateLink(".", FILESYSTEM_TEST_ROOT "/tree/loop", true)) {
        SDL_CloseStorage(storage);
        return TEST_SKIPPED;
    }

    /* Two of these links would take forever if they were followed, so stop here if one is */
    if (!CheckGlobStorage(storage, "", one_cycle, SDL_arraysize(one_cycle))) {
        SDL_CloseStorage(storage);
        return TEST_ABORTED;
    }

    /* This one leads to the root of the storage. A glob that starts below the root goes there once. */
    if (CreateLink("../..", FILESYSTEM_TEST_ROOT "/tree/sub/top", true)) {
        CheckGlobStorage(storage, "", two_cycles, SDL_arraysize(two_cycles));
        CheckGlobStorage(storage, "tree/sub", subdirectory, SDL_arraysize(subdirectory));
    }

    /* A pattern has a limited depth, so it can go through any link */
    {
        int count = -1;
        char **files = SDL_GlobStorageDirectory(storage, "tree", "loop/f*.txt", 0, &count);
        SDLTest_AssertCheck(files && count == 1, "Verify count for \"loop/f*.txt\", expected 1, got %d", count);
        file = (files && count == 1) ? files[0] : NULL;
        SDLTest_AssertCheck(file && SDL_strcmp(file, "loop/file.txt") == 0, "Verify result for \"loop/f*.txt\", expected \"loop/file.txt\", got \"%s\"", file ? file : "");
        SDL_free(files);
    }

    SDL_CloseStorage(storage);
    return TEST_COMPLETED;
}

/* Counts the allocations of the current thread that haven't been freed */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int count;
} counted_memory;

static void *CountAllocation(void *mem)
{
    if (mem && SDL_GetCurrentThreadID() == counted_memory.thread) {
        ++counted_memory.count;
    }
    return mem;
}

static void *SDLCALL CountingMalloc(size_t size)
{
    return CountAllocation(counted_memory.malloc_func(size));
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    return CountAllocation(counted_memory.calloc_func(nmemb, size));
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    void *result = counted_memory.realloc_func(mem, size);
    return mem ? result : CountAllocation(result);
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem && SDL_GetCurrentThreadID() == counted_memory.thread) {
        --counted_memory.count;
    }
    counted_memory.free_func(mem);
}

/**
 * Globbing fails without leaking anything if it runs out of memory
 */
static int SDLCALL filesystem_testGlobOutOfMemory(void *arg)
{
    const char *file = FILESYSTEM_TEST_ROOT "/File.txt";
    int index = 0;
    bool failed;

    SDLTest_AssertCheck(SDL_SaveFile(file, "1", 1), "Verify \"%s\" was created", file);
    CheckGlob(FILESYSTEM_TEST_ROOT, "file.txt", SDL_GLOB_CASEINSENSITIVE, "File.txt");

    SDL_OutOfMemory();  /* the first error of a thread allocates memory */
    SDL_GetMemoryFunctions(&counted_memory.malloc_func, &counted_memory.calloc_func, &counted_memory.realloc_func, &counted_memory.free_func);
    counted_memory.thread = SDL_GetCurrentThreadID();

    do {
        char **files;
        int count = -1;

        counted_memory.count = 0;
        SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
        FailAllocation(index);
        files = SDL_GlobDirectory(FILESYSTEM_TEST_ROOT, "file.txt", SDL_GLOB_CASEINSENSITIVE, &count);
        failed = RestoreAllocations();
        SDL_SetMemoryFunctions(counted_memory.malloc_func, counted_memory.calloc_func, counted_memory.realloc_func, counted_memory.free_func);

        if (files) {
            SDLTest_AssertCheck(count == 1, "Verify count if allocation %d fails, expected 1, got %d", index, count);
            SDLTest_AssertCheck(counted_memory.count == 1, "Verify allocations if allocation %d fails, expected 1, got %d", index, counted_memory.count);
            SDL_free(files);
        } else {
            SDLTest_AssertCheck(failed, "Verify SDL_GlobDirectory() failed because of allocation %d: %s", index, SDL_GetError());
            SDLTest_AssertCheck(counted_memory.count == 0, "Verify allocations if allocation %d fails, expected 0, got %d", index, counted_memory.count);
        }
        ++index;
    } while (failed && index < 100);
    SDLTest_AssertCheck(!failed, "Verify all allocations were tested");

    return TEST_COMPLETED;
}

/**
 * SDL_CreateTempFile() returns a read/write anonymous stream that deletes on close
 */
static int SDLCALL filesystem_testCreateTempFile(void *arg)
{
    static const char greeting[] = "SDL-SZ secure temporary file test payload";
    SDL_IOStream *io1;
    SDL_IOStream *io2;
    char readbuf[64];
    Uint8 *large_write;
    Uint8 *large_read;
    const size_t large_size = 128 * 1024;
    size_t i;
#ifdef SDL_PLATFORM_WIN32
    WCHAR win_path[MAX_PATH * 2];
    DWORD win_path_len = 0;
#endif

    io1 = SDL_CreateTempFile();
    SDLTest_AssertCheck(io1 != NULL, "Verify SDL_CreateTempFile() succeeded: %s", io1 ? "" : SDL_GetError());
    if (!io1) {
        return TEST_ABORTED;
    }

    io2 = SDL_CreateTempFile();
    SDLTest_AssertCheck(io2 != NULL, "Verify second concurrent SDL_CreateTempFile() succeeded: %s", io2 ? "" : SDL_GetError());
    SDLTest_AssertCheck(io1 != io2, "Verify concurrent temp files are distinct streams");

#ifdef SDL_PLATFORM_WIN32
    {
        SDL_PropertiesID props = SDL_GetIOProperties(io1);
        HANDLE handle = (HANDLE)SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
        SDLTest_AssertCheck(handle != NULL && handle != INVALID_HANDLE_VALUE, "Verify Windows handle property is valid");
        if (handle && handle != INVALID_HANDLE_VALUE) {
            win_path_len = GetFinalPathNameByHandleW(handle, win_path, (DWORD)SDL_arraysize(win_path), FILE_NAME_NORMALIZED);
            SDLTest_AssertCheck(win_path_len > 0 && win_path_len < SDL_arraysize(win_path), "Verify GetFinalPathNameByHandleW succeeded");
            if (win_path_len > 0 && win_path_len < SDL_arraysize(win_path)) {
                HANDLE probe = CreateFileW(win_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                SDLTest_AssertCheck(probe == INVALID_HANDLE_VALUE, "Verify exclusive access denies second open while temp file is open");
                if (probe != INVALID_HANDLE_VALUE) {
                    CloseHandle(probe);
                }
            }
        }
    }
#endif

    SDLTest_AssertCheck(SDL_WriteIO(io1, greeting, sizeof(greeting)) == sizeof(greeting), "Verify write to temp file");
    SDLTest_AssertCheck(SDL_FlushIO(io1), "Verify SDL_FlushIO() on temp file");
    SDLTest_AssertCheck(SDL_GetIOSize(io1) == (Sint64)sizeof(greeting), "Verify SDL_GetIOSize() matches written bytes");
    SDLTest_AssertCheck(SDL_SeekIO(io1, 0, SDL_IO_SEEK_SET) == 0, "Verify seek back to start");
    SDL_zeroa(readbuf);
    SDLTest_AssertCheck(SDL_ReadIO(io1, readbuf, sizeof(greeting)) == sizeof(greeting), "Verify read back from temp file");
    SDLTest_AssertCheck(SDL_memcmp(readbuf, greeting, sizeof(greeting)) == 0, "Verify read-back contents match");

    /* Verify isolation between concurrent temp files and large I/O beyond internal buffers */
    if (io2) {
        SDLTest_AssertCheck(SDL_GetIOSize(io2) == 0, "Verify second temp file starts empty");
        large_write = (Uint8 *)SDL_malloc(large_size);
        large_read = (Uint8 *)SDL_malloc(large_size);
        SDLTest_AssertCheck(large_write != NULL && large_read != NULL, "Allocate 128 KiB test buffers");
        if (large_write && large_read) {
            for (i = 0; i < large_size; ++i) {
                large_write[i] = (Uint8)((i * 37u + (i >> 8)) & 0xFFu);
            }
            SDLTest_AssertCheck(SDL_WriteIO(io2, large_write, large_size) == large_size, "Verify 128 KiB write to temp file");
            SDLTest_AssertCheck(SDL_SeekIO(io2, 0, SDL_IO_SEEK_SET) == 0, "Verify seek on 128 KiB temp file");
            SDLTest_AssertCheck(SDL_ReadIO(io2, large_read, large_size) == large_size, "Verify 128 KiB read from temp file");
            SDLTest_AssertCheck(SDL_memcmp(large_write, large_read, large_size) == 0, "Verify 128 KiB contents match");
        }
        SDL_free(large_write);
        SDL_free(large_read);
        SDLTest_AssertCheck(SDL_CloseIO(io2), "Verify closing second temp file");
    }

    SDLTest_AssertCheck(SDL_CloseIO(io1), "Verify closing first temp file");

#ifdef SDL_PLATFORM_WIN32
    if (win_path_len > 0 && win_path_len < SDL_arraysize(win_path)) {
        DWORD attrs = GetFileAttributesW(win_path);
        SDLTest_AssertCheck(attrs == INVALID_FILE_ATTRIBUTES, "Verify temp file was automatically deleted on close");
    }
#endif

    return TEST_COMPLETED;
}

/**
 * SDL_CreateTempDirectory() creates unique private directories with a trailing path separator
 */
static int SDLCALL filesystem_testCreateTempDirectory(void *arg)
{
    char *dir1 = SDL_CreateTempDirectory();
    char *dir2 = SDL_CreateTempDirectory();
    SDL_PathInfo info;
    char *file_path = NULL;
    size_t len1;
    static const char payload[] = "temp-dir-check";

    SDLTest_AssertCheck(dir1 != NULL, "Verify first SDL_CreateTempDirectory() succeeded: %s", dir1 ? "" : SDL_GetError());
    SDLTest_AssertCheck(dir2 != NULL, "Verify second SDL_CreateTempDirectory() succeeded: %s", dir2 ? "" : SDL_GetError());
    if (!dir1 || !dir2) {
        if (dir1) {
            SDL_RemovePath(dir1);
            SDL_free(dir1);
        }
        if (dir2) {
            SDL_RemovePath(dir2);
            SDL_free(dir2);
        }
        return TEST_ABORTED;
    }

    SDLTest_AssertCheck(SDL_strcmp(dir1, dir2) != 0, "Verify consecutive temp directories have distinct paths");

    len1 = SDL_strlen(dir1);
#ifdef SDL_PLATFORM_WINDOWS
    SDLTest_AssertCheck(len1 > 0 && dir1[len1 - 1] == '\\', "Verify temp directory path ends with '\\\\': \"%s\"", dir1);
#else
    SDLTest_AssertCheck(len1 > 0 && dir1[len1 - 1] == '/', "Verify temp directory path ends with '/': \"%s\"", dir1);
#endif

    SDL_zero(info);
    SDLTest_AssertCheck(SDL_GetPathInfo(dir1, &info), "Verify SDL_GetPathInfo() succeeds on temp directory");
    SDLTest_AssertCheck(info.type == SDL_PATHTYPE_DIRECTORY, "Verify created temp path is a directory");

#ifdef HAVE_POSIX_FILESYSTEM
    {
        struct stat st;
        SDLTest_AssertCheck(stat(dir1, &st) == 0, "Verify stat() succeeds on temp directory");
        SDLTest_AssertCheck((st.st_mode & 0777) == 0700, "Verify POSIX temp directory has 0700 permissions, got 0%o", (unsigned int)(st.st_mode & 0777));
    }
#endif

    if (SDL_asprintf(&file_path, "%sprobe.txt", dir1) >= 0) {
        SDLTest_AssertCheck(SDL_SaveFile(file_path, payload, sizeof(payload)), "Verify writing file inside temp directory");
        CheckFileContents(file_path, payload, sizeof(payload));
        SDLTest_AssertCheck(SDL_RemovePath(file_path), "Verify removing file inside temp directory");
        SDL_free(file_path);
    }

    SDLTest_AssertCheck(SDL_RemovePath(dir1), "Verify removing first temp directory");
    SDLTest_AssertCheck(SDL_RemovePath(dir2), "Verify removing second temp directory");
    SDLTest_AssertCheck(!SDL_GetPathInfo(dir1, NULL), "Verify first temp directory no longer exists");
    SDL_free(dir1);
    SDL_free(dir2);

    return TEST_COMPLETED;
}

/**
 * Test canonical path resolution via SDL_realpath()
 */
static int SDLCALL filesystem_testRealPath(void *arg)
{
    const char *dir = FILESYSTEM_TEST_ROOT "/real";
    const char *subdir = FILESYSTEM_TEST_ROOT "/real/sub";
    const char *target = FILESYSTEM_TEST_ROOT "/real/target.txt";
    const char *dotdot = FILESYSTEM_TEST_ROOT "/real/sub/../target.txt";
    const char *dot = FILESYSTEM_TEST_ROOT "/real/./target.txt";
    const char *unicode = FILESYSTEM_TEST_ROOT "/real/\xC3\xB8.txt";
    const char *missing = FILESYSTEM_TEST_ROOT "/real/does_not_exist.txt";
    char *real_target = NULL;
    char *real_dotdot = NULL;
    char *real_dot = NULL;
    char *real_again = NULL;
    char *real_dir = NULL;
    char *real_dir_dotdot = NULL;
    char *real_unicode = NULL;
    char *res = NULL;
    SDL_PathInfo info;

    /* Invalid and nonexistent paths must fail */
    SDL_ClearError();
    res = SDL_realpath(NULL);
    SDLTest_AssertCheck(res == NULL, "Verify SDL_realpath(NULL) returns NULL");
    SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify SDL_realpath(NULL) sets an error");
    SDL_free(res);

    SDL_ClearError();
    res = SDL_realpath("");
    SDLTest_AssertCheck(res == NULL, "Verify SDL_realpath(\"\") returns NULL");
    SDLTest_AssertCheck(*SDL_GetError() != '\0', "Verify SDL_realpath(\"\") sets an error");
    SDL_free(res);

    SDL_ClearError();
    res = SDL_realpath(missing);
    SDLTest_AssertCheck(res == NULL, "Verify SDL_realpath(missing) returns NULL");
    SDL_free(res);

    SDLTest_AssertCheck(SDL_CreateDirectory(subdir), "Verify SDL_CreateDirectory(\"%s\") succeeded", subdir);
    SDLTest_AssertCheck(SDL_SaveFile(target, "hello", 5), "Verify SDL_SaveFile(\"%s\") succeeded", target);
    SDLTest_AssertCheck(SDL_SaveFile(unicode, "u", 1), "Verify SDL_SaveFile(unicode) succeeded");

    real_target = SDL_realpath(target);
    SDLTest_AssertCheck(real_target != NULL, "Verify SDL_realpath(\"%s\") succeeded: %s", target, real_target ? "" : SDL_GetError());
    if (!real_target) {
        return TEST_ABORTED;
    }

#ifdef SDL_PLATFORM_WINDOWS
    SDLTest_AssertCheck(SDL_strncmp(real_target, "\\\\?\\", 4) != 0, "Verify Windows SDL_realpath strips '\\\\?\\' prefix: \"%s\"", real_target);
#else
    SDLTest_AssertCheck(real_target[0] == '/', "Verify POSIX SDL_realpath returns absolute path: \"%s\"", real_target);
#endif

    real_dotdot = SDL_realpath(dotdot);
    SDLTest_AssertCheck(real_dotdot != NULL, "Verify SDL_realpath(dotdot) succeeded: %s", real_dotdot ? "" : SDL_GetError());
    if (real_dotdot) {
        SDLTest_AssertCheck(SDL_strcmp(real_dotdot, real_target) == 0, "Verify dotdot path resolves identically: \"%s\" vs \"%s\"", real_dotdot, real_target);
    }

    real_dot = SDL_realpath(dot);
    SDLTest_AssertCheck(real_dot != NULL, "Verify SDL_realpath(dot) succeeded");
    if (real_dot) {
        SDLTest_AssertCheck(SDL_strcmp(real_dot, real_target) == 0, "Verify dot path resolves identically");
    }

    real_again = SDL_realpath(real_target);
    SDLTest_AssertCheck(real_again != NULL && SDL_strcmp(real_again, real_target) == 0, "Verify SDL_realpath is idempotent");

    real_dir = SDL_realpath(dir);
    real_dir_dotdot = SDL_realpath(FILESYSTEM_TEST_ROOT "/real/sub/..");
    SDLTest_AssertCheck(real_dir != NULL && real_dir_dotdot != NULL, "Verify SDL_realpath works on directories");
    if (real_dir && real_dir_dotdot) {
        SDLTest_AssertCheck(SDL_strcmp(real_dir, real_dir_dotdot) == 0, "Verify directory dotdot resolves identically");
    }

    real_unicode = SDL_realpath(unicode);
    SDLTest_AssertCheck(real_unicode != NULL, "Verify SDL_realpath works on Unicode filenames: %s", real_unicode ? "" : SDL_GetError());
    if (real_unicode) {
        SDL_zero(info);
        SDLTest_AssertCheck(SDL_GetPathInfo(real_unicode, &info) && info.type == SDL_PATHTYPE_FILE, "Verify resolved Unicode path is stat-able");
    }

    /* Symlink resolution tests (run whenever symlinks can be created) */
    if (CreateLink("target.txt", FILESYSTEM_TEST_ROOT "/real/link_file.txt", true)) {
        char *real_link = SDL_realpath(FILESYSTEM_TEST_ROOT "/real/link_file.txt");
        SDLTest_AssertCheck(real_link != NULL, "Verify SDL_realpath resolves file symlink: %s", real_link ? "" : SDL_GetError());
        if (real_link) {
            SDLTest_AssertCheck(SDL_strcmp(real_link, real_target) == 0, "Verify file symlink resolves to target: \"%s\" vs \"%s\"", real_link, real_target);
            SDL_free(real_link);
        }

        if (CreateLink("link_file.txt", FILESYSTEM_TEST_ROOT "/real/link_chain.txt", true)) {
            char *real_chain = SDL_realpath(FILESYSTEM_TEST_ROOT "/real/link_chain.txt");
            SDLTest_AssertCheck(real_chain != NULL && SDL_strcmp(real_chain, real_target) == 0, "Verify chained symlink resolves to target");
            SDL_free(real_chain);
        }

        if (CreateLink("real", FILESYSTEM_TEST_ROOT "/link_dir", true)) {
            char *real_via_dir = SDL_realpath(FILESYSTEM_TEST_ROOT "/link_dir/target.txt");
            SDLTest_AssertCheck(real_via_dir != NULL && SDL_strcmp(real_via_dir, real_target) == 0, "Verify file through directory symlink resolves to target");
            SDL_free(real_via_dir);
        }

        if (CreateLink("nonexistent_target.txt", FILESYSTEM_TEST_ROOT "/real/broken_link.txt", true)) {
            char *real_broken = SDL_realpath(FILESYSTEM_TEST_ROOT "/real/broken_link.txt");
            SDLTest_AssertCheck(real_broken == NULL, "Verify broken symlink returns NULL");
            SDL_free(real_broken);
        }

        if (CreateLink("loop_link.txt", FILESYSTEM_TEST_ROOT "/real/loop_link.txt", true)) {
            char *real_loop = SDL_realpath(FILESYSTEM_TEST_ROOT "/real/loop_link.txt");
            SDLTest_AssertCheck(real_loop == NULL, "Verify symlink loop returns NULL");
            SDL_free(real_loop);
        }
    }

    /* Verify SDL_realpath() respects custom SDL_SetMemoryFunctions() allocators with zero leaks */
    {
        char *real_custom = NULL;
        SDL_GetMemoryFunctions(&counted_memory.malloc_func, &counted_memory.calloc_func, &counted_memory.realloc_func, &counted_memory.free_func);
        counted_memory.thread = SDL_GetCurrentThreadID();
        counted_memory.count = 0;
        SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
        real_custom = SDL_realpath(target);
        SDL_SetMemoryFunctions(counted_memory.malloc_func, counted_memory.calloc_func, counted_memory.realloc_func, counted_memory.free_func);
        SDLTest_AssertCheck(real_custom != NULL, "Verify SDL_realpath succeeds with custom allocator");
        if (real_custom) {
            SDLTest_AssertCheck(SDL_strcmp(real_custom, real_target) == 0, "Verify custom-allocator SDL_realpath matches");
            SDLTest_AssertCheck(counted_memory.count == 1, "Verify exactly 1 live SDL allocation from SDL_realpath, got %d", counted_memory.count);
            CountingFree(real_custom);
            SDLTest_AssertCheck(counted_memory.count == 0, "Verify zero leaked allocations after SDL_free, got %d", counted_memory.count);
        }
    }

    /* Verify empty path still fails even when invalid parameter checks are disabled */
    {
        const char *old_hint = SDL_GetHint(SDL_HINT_INVALID_PARAM_CHECKS);
        char *saved_hint = old_hint ? SDL_strdup(old_hint) : NULL;
        SDL_SetHint(SDL_HINT_INVALID_PARAM_CHECKS, "0");
        res = SDL_realpath("");
        SDLTest_AssertCheck(res == NULL, "Verify SDL_realpath(\"\") fails even with SDL_HINT_INVALID_PARAM_CHECKS=0");
        SDL_free(res);
        SDL_SetHint(SDL_HINT_INVALID_PARAM_CHECKS, saved_hint);
        SDL_free(saved_hint);
    }

    SDL_free(real_target);
    SDL_free(real_dotdot);
    SDL_free(real_dot);
    SDL_free(real_again);
    SDL_free(real_dir);
    SDL_free(real_dir_dotdot);
    SDL_free(real_unicode);

    return TEST_COMPLETED;
}

/**
 * Test SDL_GetPathInfoWithProperties() with symlink follow/no-follow options
 */
static int SDLCALL filesystem_testGetPathInfoWithProperties(void *arg)
{
    const char *dir = FILESYSTEM_TEST_ROOT "/pinfo";
    const char *target = FILESYSTEM_TEST_ROOT "/pinfo/target.txt";
    const char *link_file = FILESYSTEM_TEST_ROOT "/pinfo/link_file.txt";
    const char *link_dir = FILESYSTEM_TEST_ROOT "/link_pinfo";
    const char *broken_link = FILESYSTEM_TEST_ROOT "/pinfo/broken_link.txt";
    const char *loop_link = FILESYSTEM_TEST_ROOT "/pinfo/loop_link.txt";
    SDL_PropertiesID follow_props = 0;
    SDL_PropertiesID nofollow_props = 0;
    SDL_PathInfo info;

    SDLTest_AssertCheck(SDL_CreateDirectory(dir), "Verify SDL_CreateDirectory(\"%s\") succeeded", dir);
    SDLTest_AssertCheck(SDL_SaveFile(target, "0123456789", 10), "Verify SDL_SaveFile(\"%s\") succeeded", target);

    follow_props = SDL_CreateProperties();
    nofollow_props = SDL_CreateProperties();
    SDLTest_AssertCheck(follow_props != 0 && nofollow_props != 0, "Verify properties created");
    if (!follow_props || !nofollow_props) {
        SDL_DestroyProperties(follow_props);
        SDL_DestroyProperties(nofollow_props);
        return TEST_ABORTED;
    }

    SDLTest_AssertCheck(SDL_SetBooleanProperty(follow_props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, true), "Verify setting follow_symlinks=true");
    SDLTest_AssertCheck(SDL_SetBooleanProperty(nofollow_props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, false), "Verify setting follow_symlinks=false");

    /* Invalid path zeroes info and returns false */
    info.type = SDL_PATHTYPE_FILE;
    SDLTest_AssertCheck(!SDL_GetPathInfoWithProperties(NULL, &info, nofollow_props), "Verify NULL path fails");
    SDLTest_AssertCheck(info.type == SDL_PATHTYPE_NONE, "Verify info is zeroed on failure");

    /* Regular file and directory behave identically regardless of follow_symlinks */
    SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(target, &info, 0), "Verify default props on regular file");
    SDLTest_AssertCheck(info.type == SDL_PATHTYPE_FILE && info.size == 10, "Verify regular file type and size (default)");

    SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(target, &info, nofollow_props), "Verify nofollow on regular file");
    SDLTest_AssertCheck(info.type == SDL_PATHTYPE_FILE && info.size == 10, "Verify regular file type and size (nofollow)");

    SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(dir, &info, nofollow_props), "Verify nofollow on regular directory");
    SDLTest_AssertCheck(info.type == SDL_PATHTYPE_DIRECTORY, "Verify regular directory type (nofollow)");

    SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(target, NULL, nofollow_props), "Verify NULL info existence check works");
    SDLTest_AssertCheck(!SDL_GetPathInfoWithProperties(FILESYSTEM_TEST_ROOT "/pinfo/nope", NULL, nofollow_props), "Verify nonexistent path fails");

    /* Symlink inspection tests */
    if (CreateLink("target.txt", link_file, true)) {
        SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(link_file, &info, 0), "Verify default props follow file symlink");
        SDLTest_AssertCheck(info.type == SDL_PATHTYPE_FILE && info.size == 10, "Verify followed file symlink reports target file and size");

        SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(link_file, &info, follow_props), "Verify follow_symlinks=true follows file symlink");
        SDLTest_AssertCheck(info.type == SDL_PATHTYPE_FILE && info.size == 10, "Verify follow_symlinks=true reports target file and size");

        SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(link_file, &info, nofollow_props), "Verify follow_symlinks=false inspects file symlink itself");
        SDLTest_AssertCheck(info.type == SDL_PATHTYPE_OTHER, "Verify unfollowed file symlink reports SDL_PATHTYPE_OTHER, got %d", (int)info.type);

        if (CreateLink("pinfo", link_dir, true)) {
            SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(link_dir, &info, follow_props), "Verify follow_symlinks=true follows directory symlink");
            SDLTest_AssertCheck(info.type == SDL_PATHTYPE_DIRECTORY, "Verify followed directory symlink reports SDL_PATHTYPE_DIRECTORY");

            SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(link_dir, &info, nofollow_props), "Verify follow_symlinks=false inspects directory symlink itself");
            SDLTest_AssertCheck(info.type == SDL_PATHTYPE_OTHER, "Verify unfollowed directory symlink reports SDL_PATHTYPE_OTHER, got %d", (int)info.type);
        }

        if (CreateLink("missing_target.txt", broken_link, true)) {
            SDLTest_AssertCheck(!SDL_GetPathInfoWithProperties(broken_link, &info, follow_props), "Verify follow_symlinks=true fails on broken symlink");
            SDLTest_AssertCheck(info.type == SDL_PATHTYPE_NONE, "Verify broken symlink with follow sets SDL_PATHTYPE_NONE");

            SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(broken_link, &info, nofollow_props), "Verify follow_symlinks=false succeeds on broken symlink");
            SDLTest_AssertCheck(info.type == SDL_PATHTYPE_OTHER, "Verify broken symlink with nofollow reports SDL_PATHTYPE_OTHER");
            SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(broken_link, NULL, nofollow_props), "Verify NULL info existence check succeeds on broken symlink with nofollow");
        }

        if (CreateLink("loop_link.txt", loop_link, true)) {
            SDLTest_AssertCheck(!SDL_GetPathInfoWithProperties(loop_link, &info, follow_props), "Verify follow_symlinks=true fails on symlink loop");
            SDLTest_AssertCheck(SDL_GetPathInfoWithProperties(loop_link, &info, nofollow_props), "Verify follow_symlinks=false succeeds on symlink loop");
            SDLTest_AssertCheck(info.type == SDL_PATHTYPE_OTHER, "Verify symlink loop with nofollow reports SDL_PATHTYPE_OTHER");
        }
    }

    SDL_DestroyProperties(follow_props);
    SDL_DestroyProperties(nofollow_props);
    return TEST_COMPLETED;
}

/* ================= Test References ================== */

static const SDLTest_TestCaseReference filesystemTestCopyFileToItself = {
    filesystem_testCopyFileToItself, "filesystem_testCopyFileToItself", "Test copying a file to itself", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobCaseInsensitivePath = {
    filesystem_testGlobCaseInsensitivePath, "filesystem_testGlobCaseInsensitivePath", "Test case-insensitive patterns in directories with special names", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobOutOfMemory = {
    filesystem_testGlobOutOfMemory, "filesystem_testGlobOutOfMemory", "Test running out of memory while globbing", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobQuestionMark = {
    filesystem_testGlobQuestionMark, "filesystem_testGlobQuestionMark", "Test the question mark in patterns", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobLinkCycle = {
    filesystem_testGlobLinkCycle, "filesystem_testGlobLinkCycle", "Test globbing directories with links to their parents", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGlobStorageLinkCycle = {
    filesystem_testGlobStorageLinkCycle, "filesystem_testGlobStorageLinkCycle", "Test globbing a storage with links to parent directories", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestCreateTempFile = {
    filesystem_testCreateTempFile, "filesystem_testCreateTempFile", "Test creating anonymous auto-deleting temporary files", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestCreateTempDirectory = {
    filesystem_testCreateTempDirectory, "filesystem_testCreateTempDirectory", "Test creating private temporary directories", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestRealPath = {
    filesystem_testRealPath, "filesystem_testRealPath", "Test resolving canonical paths and symlinks with SDL_realpath", TEST_ENABLED
};

static const SDLTest_TestCaseReference filesystemTestGetPathInfoWithProperties = {
    filesystem_testGetPathInfoWithProperties, "filesystem_testGetPathInfoWithProperties", "Test SDL_GetPathInfoWithProperties with follow/no-follow symlink options", TEST_ENABLED
};

static const SDLTest_TestCaseReference *filesystemTests[] = {
    &filesystemTestCopyFileToItself,
    &filesystemTestGlobCaseInsensitivePath,
    &filesystemTestGlobLinkCycle,
    &filesystemTestGlobStorageLinkCycle,
    &filesystemTestGlobQuestionMark,
    &filesystemTestGlobOutOfMemory,
    &filesystemTestCreateTempFile,
    &filesystemTestCreateTempDirectory,
    &filesystemTestRealPath,
    &filesystemTestGetPathInfoWithProperties,
    NULL
};

SDLTest_TestSuiteReference filesystemTestSuite = {
    "Filesystem",
    FilesystemSetUp,
    filesystemTests,
    FilesystemTearDown
};
