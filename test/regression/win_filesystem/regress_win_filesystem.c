/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"
#include "filesystem/SDL_sysfilesystem.h"

#include <objbase.h>
#include <objidl.h>

/* A server isn't always at hand, so this can stand in for the file system. It only knows the names of folders. */
static bool fake_folders = false;
static char fake_names[8][64];
static int num_fake_names;

static bool CreateFakeFolder(const char *path)
{
    const char *separator = SDL_strrchr(path, '\\');
    bool has_parent = false;
    int i;

    for (i = 0; i < num_fake_names; ++i) {
        if (SDL_strcmp(path, fake_names[i]) == 0) {
            return true;
        }
        if (separator && SDL_strlen(fake_names[i]) == (size_t)(separator - path) &&
            SDL_strncmp(path, fake_names[i], separator - path) == 0) {
            has_parent = true;
        }
    }
    if (!has_parent || !separator[1] || num_fake_names == SDL_arraysize(fake_names)) {
        return SDL_SetError("The system cannot find the path specified.");
    }
    SDL_strlcpy(fake_names[num_fake_names++], path, sizeof(fake_names[0]));
    return true;
}

static bool CreateDirectoryOrFake(const char *path)
{
    return fake_folders ? CreateFakeFolder(path) : SDL_SYS_CreateDirectory(path);
}

#define SDL_SYS_CreateDirectory CreateDirectoryOrFake
#include "filesystem/SDL_filesystem.c"
#undef SDL_SYS_CreateDirectory

#include "regression.h"

/* The current directory without the separator at the end, for example C:\build */
static const char *GetWorkingDirectory(void)
{
    static char result[1024];
    char *path = SDL_GetCurrentDirectory();

    REQUIRE(path && SDL_strlen(path) > 3 && SDL_strlen(path) < 512);
    REQUIRE(path[1] == ':'); /* the tests need a build folder on a drive */
    SDL_strlcpy(result, path, sizeof(result));
    result[SDL_strlen(result) - 1] = '\0';
    SDL_free(path);
    return result;
}

static void create_missing_parents(void)
{
    static const char * const prefixes[] = {
        "",         /* with a drive letter */
        NULL,       /* from the root of the current drive */
        "\\\\?\\",
        "\\\\.\\",
    };
    static const char * const shares[] = {
        "\\\\server\\share",
        "//server/share",
        "\\\\?\\UNC\\server\\share",
        "\\\\.\\unc\\server\\share",
        "//?/UNC/server/share",
    };
    const char *cwd = GetWorkingDirectory();
    char parent[1024], path[1024];
    int i;

    for (i = 0; i < SDL_arraysize(prefixes); ++i) {
        if (prefixes[i]) {
            SDL_snprintf(parent, sizeof(parent), "%s%s\\regress_parent", prefixes[i], cwd);
        } else {
            SDL_snprintf(parent, sizeof(parent), "%s\\regress_parent", cwd + 2);
        }
        SDL_snprintf(path, sizeof(path), "%s\\middle\\child", parent);
        printf("creating %s\n", path);
        CHECK(!SDL_GetPathInfo(parent, NULL));
        CHECK(SDL_CreateDirectory(path));
        CHECK(SDL_GetPathInfo(path, NULL));

        SDL_RemovePath(path);
        SDL_snprintf(path, sizeof(path), "%s\\middle", parent);
        SDL_RemovePath(path);
        SDL_RemovePath(parent);
    }

    fake_folders = true;
    for (i = 0; i < SDL_arraysize(shares); ++i) {
        SDL_strlcpy(fake_names[0], shares[i], sizeof(fake_names[0]));
        num_fake_names = 1;
        SDL_snprintf(path, sizeof(path), "%s\\parent\\middle\\child", shares[i]);
        printf("creating %s\n", path);
        CHECK(SDL_CreateDirectory(path));
        CHECK_INT(num_fake_names, 4);
        CHECK(SDL_strcmp(fake_names[num_fake_names - 1], path) == 0);
    }
    fake_folders = false;
}

typedef struct FindName
{
    const char *name;
    int count;
    bool found;
    bool good_folder;
} FindName;

static SDL_EnumerationResult SDLCALL FindNameCallback(void *userdata, const char *dirname, const char *fname)
{
    FindName *data = (FindName *)userdata;

    ++data->count;
    if (SDL_strcasecmp(fname, data->name) == 0) {
        char path[1024];

        SDL_snprintf(path, sizeof(path), "%s%s", dirname, fname);
        data->found = true;
        data->good_folder = SDL_GetPathInfo(path, NULL);
    }
    return SDL_ENUM_CONTINUE;
}

static void enumerate_root(void)
{
    static const char * const paths[] = { NULL, "/", "\\" };
    const char *cwd = GetWorkingDirectory();
    char drive[] = "C:/";
    char name[1024];
    FindName any = { "", 0, false, false };
    int i;

    /* A single character that isn't a separator */
    CHECK(SDL_EnumerateDirectory(".", FindNameCallback, &any));
    CHECK(any.count > 0);

    /* The first folder in the path of the current directory has to be in the root of the current drive */
    drive[0] = cwd[0];
    SDL_strlcpy(name, cwd + 3, sizeof(name));
    if (SDL_strchr(name, '\\')) {
        *SDL_strchr(name, '\\') = '\0';
    }

    for (i = 0; i < SDL_arraysize(paths); ++i) {
        const char *path = paths[i] ? paths[i] : drive;
        FindName data = { name, 0, false, false };
        char **files;
        int count = 0;
        int j;

        printf("enumerating %s\n", path);
        CHECK(SDL_EnumerateDirectory(path, FindNameCallback, &data));
        CHECK(data.count > 0);
        CHECK(data.found);
        CHECK(data.good_folder);

        files = SDL_GlobDirectory(path, "*", SDL_GLOB_CASEINSENSITIVE, &count);
        CHECK(files != NULL);
        for (j = 0; j < count; ++j) {
            if (SDL_strcasecmp(files[j], name) == 0) {
                break;
            }
        }
        CHECK(j < count);
        SDL_free(files);
    }
}

#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif

static void path_info_symlink(void)
{
    SDL_PathInfo file, link;

    REQUIRE(SDL_SaveFile("regress_link_target", "0123456789", 10));
    SDL_RemovePath("regress_link");
    SDL_RemovePath("regress_loop");
    if (!CreateSymbolicLinkW(L"regress_link", L"regress_link_target", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        SDL_RemovePath("regress_link_target");
        SKIP("not allowed to create symbolic links");
    }

    CHECK(SDL_GetPathInfo("regress_link_target", &file));
    CHECK(SDL_GetPathInfo("regress_link", &link));
    CHECK_INT(link.type, SDL_PATHTYPE_FILE);
    CHECK_INT(link.size, 10);
    CHECK_INT(link.create_time, file.create_time);
    CHECK_INT(link.modify_time, file.modify_time);

    /* A link to nothing, and one that never gets anywhere */
    CHECK(SDL_RemovePath("regress_link_target"));
    CHECK(!SDL_GetPathInfo("regress_link", &link));
    CHECK(CreateSymbolicLinkW(L"regress_loop", L"regress_loop", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
    CHECK(!SDL_GetPathInfo("regress_loop", &link));

    CHECK(SDL_RemovePath("regress_link"));
    CHECK(SDL_RemovePath("regress_loop"));
}

/* Creates a junction that leads to the new folder 'target'. Unlike symbolic links, everyone can do that. */
static bool CreateJunction(const char *name, const char *target)
{
    char command[1024];
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *process;
    int exit_code = -1;

    SDL_RemovePath(name);
    REQUIRE(SDL_CreateDirectory(target));
    SDL_snprintf(command, sizeof(command), "cmd.exe /d /c mklink /j \"%s\" \"%s\"", name, target);
    SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_CMDLINE_STRING, command);
    process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(process != NULL);
    REQUIRE(SDL_WaitProcess(process, true, &exit_code));
    SDL_DestroyProcess(process);
    if (exit_code != 0) {
        SDL_RemovePath(target);
        return false;
    }
    return true;
}

static void path_info_junction(void)
{
    SDL_PathInfo info;

    if (!CreateJunction("regress_junction", "regress_junction_target")) {
        SKIP("can't create a junction here");
    }

    CHECK(SDL_GetPathInfo("regress_junction", &info));
    CHECK_INT(info.type, SDL_PATHTYPE_DIRECTORY);

    CHECK(SDL_RemovePath("regress_junction_target"));
    CHECK(!SDL_GetPathInfo("regress_junction", &info));

    CHECK(SDL_RemovePath("regress_junction"));
}

static void realpath_junction(void)
{
    char *real_target = NULL;
    char *real_junction = NULL;
    char *real_file_target = NULL;
    char *real_file_junction = NULL;
    char *real_dangling = NULL;

    if (!CreateJunction("regress_rp_junction", "regress_rp_target")) {
        SKIP("can't create a junction here");
    }

    REQUIRE(SDL_SaveFile("regress_rp_target/probe.txt", "0123456789", 10));

    real_target = SDL_realpath("regress_rp_target");
    real_junction = SDL_realpath("regress_rp_junction");
    CHECK(real_target != NULL);
    CHECK(real_junction != NULL);
    if (real_target && real_junction) {
        CHECK(SDL_strncmp(real_target, "\\\\?\\", 4) != 0);
        CHECK(SDL_strcmp(real_target, real_junction) == 0);
    }

    real_file_target = SDL_realpath("regress_rp_target/probe.txt");
    real_file_junction = SDL_realpath("regress_rp_junction/probe.txt");
    CHECK(real_file_target != NULL);
    CHECK(real_file_junction != NULL);
    if (real_file_target && real_file_junction) {
        CHECK(SDL_strcmp(real_file_target, real_file_junction) == 0);
    }

    CHECK(SDL_RemovePath("regress_rp_target/probe.txt"));
    CHECK(SDL_RemovePath("regress_rp_target"));

    real_dangling = SDL_realpath("regress_rp_junction");
    CHECK(real_dangling == NULL);

    SDL_free(real_dangling);
    SDL_free(real_file_junction);
    SDL_free(real_file_target);
    SDL_free(real_junction);
    SDL_free(real_target);
    CHECK(SDL_RemovePath("regress_rp_junction"));
}

static void realpath_long_path(void)
{
    const char *cwd = GetWorkingDirectory();
    char root[1024];
    char cur[2048];
    char mid_dir[1024];
    char long_file[2048];
    char via_junction[1024];
    char j_name[512];
    char *real_long = NULL;
    char *real_again = NULL;
    char *real_via_j = NULL;
    SDL_PathInfo info;
    WCHAR *wpath;
    HANDLE hFile;
    int i;
    bool junction_created = false;

    SDL_snprintf(root, sizeof(root), "\\\\?\\%s\\regress_rp_long", cwd);
    SDL_strlcpy(cur, root, sizeof(cur));
    wpath = WIN_UTF8ToStringW(cur);
    REQUIRE(wpath != NULL);
    CreateDirectoryW(wpath, NULL);
    SDL_free(wpath);

    /* Create 6 nested 40-char segments (> 260 chars total); record segment 3 (< MAX_PATH) as junction target. */
    mid_dir[0] = '\0';
    for (i = 0; i < 6; ++i) {
        SDL_strlcat(cur, "\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", sizeof(cur));
        wpath = WIN_UTF8ToStringW(cur);
        REQUIRE(wpath != NULL);
        if (!CreateDirectoryW(wpath, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
            SDL_free(wpath);
            SKIP("cannot create long directory hierarchy here");
        }
        SDL_free(wpath);
        if (i == 2) {
            /* Strip \\?\ prefix for mid_dir (guaranteed < MAX_PATH if cwd is reasonably short) */
            SDL_strlcpy(mid_dir, cur + 4, sizeof(mid_dir));
        }
    }

    SDL_snprintf(long_file, sizeof(long_file), "%s\\target.txt", cur);
    REQUIRE(SDL_strlen(long_file) > MAX_PATH + 4);

    wpath = WIN_UTF8ToStringW(long_file);
    REQUIRE(wpath != NULL);
    hFile = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    SDL_free(wpath);
    REQUIRE(hFile != INVALID_HANDLE_VALUE);
    CloseHandle(hFile);

    real_long = SDL_realpath(long_file);
    CHECK(real_long != NULL);
    if (real_long) {
        CHECK(SDL_strncmp(real_long, "\\\\?\\", 4) == 0);
        SDL_zero(info);
        CHECK(SDL_GetPathInfo(real_long, &info));
        CHECK_INT(info.type, SDL_PATHTYPE_FILE);

        real_again = SDL_realpath(real_long);
        CHECK(real_again != NULL);
        if (real_again) {
            CHECK(SDL_strcmp(real_long, real_again) == 0);
        }
    }

    /* Short input path via NTFS junction whose resolved canonical path exceeds MAX_PATH */
    if (mid_dir[0] != '\0' && SDL_strlen(mid_dir) < MAX_PATH - 16) {
        SDL_snprintf(j_name, sizeof(j_name), "%s\\regress_rp_long_j", cwd);
        if (CreateJunction(j_name, mid_dir)) {
            junction_created = true;
            SDL_snprintf(via_junction, sizeof(via_junction),
                         "%s\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\\target.txt",
                         j_name);
            if (SDL_strlen(via_junction) < MAX_PATH) {
                real_via_j = SDL_realpath(via_junction);
                CHECK(real_via_j != NULL);
                if (real_via_j && real_long) {
                    CHECK(SDL_strcmp(real_via_j, real_long) == 0);
                    CHECK(SDL_GetPathInfo(real_via_j, NULL));
                }
            }
        }
    }

    SDL_free(real_via_j);
    SDL_free(real_again);
    SDL_free(real_long);

    if (junction_created) {
        SDL_RemovePath(j_name);
    }

    wpath = WIN_UTF8ToStringW(long_file);
    if (wpath) {
        DeleteFileW(wpath);
        SDL_free(wpath);
    }
    for (i = 0; i < 6; ++i) {
        wpath = WIN_UTF8ToStringW(cur);
        if (wpath) {
            RemoveDirectoryW(wpath);
            SDL_free(wpath);
        }
        char *slash = SDL_strrchr(cur, '\\');
        if (slash) {
            *slash = '\0';
        }
    }
    wpath = WIN_UTF8ToStringW(root);
    if (wpath) {
        RemoveDirectoryW(wpath);
        SDL_free(wpath);
    }
}

static void path_info_junction_nofollow(void)
{
    SDL_PathInfo info;
    SDL_PropertiesID follow_props = SDL_CreateProperties();
    SDL_PropertiesID nofollow_props = SDL_CreateProperties();

    REQUIRE(follow_props != 0);
    REQUIRE(nofollow_props != 0);
    REQUIRE(SDL_SetBooleanProperty(follow_props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, true));
    REQUIRE(SDL_SetBooleanProperty(nofollow_props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, false));

    if (!CreateJunction("regress_nf_junction", "regress_nf_target")) {
        SDL_DestroyProperties(follow_props);
        SDL_DestroyProperties(nofollow_props);
        SKIP("can't create a junction here");
    }

    CHECK(SDL_GetPathInfoWithProperties("regress_nf_junction", &info, 0));
    CHECK_INT(info.type, SDL_PATHTYPE_DIRECTORY);

    CHECK(SDL_GetPathInfoWithProperties("regress_nf_junction", &info, follow_props));
    CHECK_INT(info.type, SDL_PATHTYPE_DIRECTORY);

    CHECK(SDL_GetPathInfoWithProperties("regress_nf_junction", &info, nofollow_props));
    CHECK_INT(info.type, SDL_PATHTYPE_OTHER);

    CHECK(SDL_GetPathInfoWithProperties("regress_nf_target", &info, nofollow_props));
    CHECK_INT(info.type, SDL_PATHTYPE_DIRECTORY);

    /* Remove target so the junction becomes dangling */
    CHECK(SDL_RemovePath("regress_nf_target"));
    CHECK(!SDL_GetPathInfoWithProperties("regress_nf_junction", &info, follow_props));
    CHECK_INT(info.type, SDL_PATHTYPE_NONE);

    CHECK(SDL_GetPathInfoWithProperties("regress_nf_junction", &info, nofollow_props));
    CHECK_INT(info.type, SDL_PATHTYPE_OTHER);
    CHECK(SDL_GetPathInfoWithProperties("regress_nf_junction", NULL, nofollow_props));

    SDL_DestroyProperties(follow_props);
    SDL_DestroyProperties(nofollow_props);
    CHECK(SDL_RemovePath("regress_nf_junction"));
}

static void create_directory_junction(void)
{
    /* A file isn't a directory */
    REQUIRE(SDL_SaveFile("regress_file", "0123456789", 10));
    CHECK(!SDL_CreateDirectory("regress_file"));
    CHECK(SDL_RemovePath("regress_file"));

    if (!CreateJunction("regress_dir_junction", "regress_dir_junction_target")) {
        SKIP("can't create a junction here");
    }

    CHECK(SDL_CreateDirectory("regress_dir_junction_target"));
    CHECK(SDL_CreateDirectory("regress_dir_junction"));
    CHECK(SDL_CreateDirectory("regress_dir_junction/child"));
    CHECK(SDL_GetPathInfo("regress_dir_junction_target/child", NULL));
    CHECK(SDL_RemovePath("regress_dir_junction_target/child"));

    /* There is no directory anymore, and it can't be created */
    CHECK(SDL_RemovePath("regress_dir_junction_target"));
    SDL_ClearError();
    CHECK(!SDL_CreateDirectory("regress_dir_junction"));
    printf("error: %s\n", SDL_GetError());
    CHECK(*SDL_GetError() != '\0');

    CHECK(SDL_RemovePath("regress_dir_junction"));
}

static int CountGlob(const char *path)
{
    int count = -1;
    char **files = SDL_GlobDirectory(path, NULL, 0, &count);

    CHECK(files != NULL);
    SDL_free(files);
    return count;
}

static void glob_junction_cycle(void)
{
    int count;

    if (!CreateJunction("regress_link", "regress_tree")) {
        SKIP("can't create a junction here");
    }
    CHECK(SDL_RemovePath("regress_link"));
    REQUIRE(SDL_SaveFile("regress_tree/file.txt", "1", 1));
    REQUIRE(CreateJunction("regress_tree\\sub", "regress_other"));
    REQUIRE(SDL_SaveFile("regress_other/other.txt", "1", 1));

    /* A junction to another directory is followed */
    CHECK_INT(CountGlob("regress_tree"), 3);

    /* One to a parent isn't. If it was, two of them would take forever. */
    REQUIRE(CreateJunction("regress_tree\\loop", "regress_tree"));
    count = CountGlob("regress_tree");
    CHECK_INT(count, 4);
    if (count == 4) {
        REQUIRE(CreateJunction("regress_other\\up", "regress_tree"));
        REQUIRE(CreateJunction("regress_tree\\again", "regress_other"));
        /* file.txt, loop, sub, sub/other.txt, sub/up, again, again/other.txt, again/up */
        CHECK_INT(CountGlob("regress_tree"), 8);
        CHECK(SDL_RemovePath("regress_tree/again"));
        CHECK(SDL_RemovePath("regress_other/up"));
    }

    CHECK(SDL_RemovePath("regress_tree/loop"));
    CHECK(SDL_RemovePath("regress_tree/sub"));
    CHECK(SDL_RemovePath("regress_tree/file.txt"));
    CHECK(SDL_RemovePath("regress_other/other.txt"));
    CHECK(SDL_RemovePath("regress_tree"));
    CHECK(SDL_RemovePath("regress_other"));

#ifdef HAVE_DIRECTORY_ID
    /* A glob uses "C:" for the root directory, so it isn't the current directory of that drive */
    {
        const char *cwd = GetWorkingDirectory();
        const char name[] = { cwd[0], ':', '\0' };
        const char root[] = { cwd[0], ':', '\\', '\0' };
        Uint64 device[3], inode[3];

        CHECK(SDL_SYS_GetDirectoryID(name, &device[0], &inode[0]));
        CHECK(SDL_SYS_GetDirectoryID(root, &device[1], &inode[1]));
        CHECK(SDL_SYS_GetDirectoryID(cwd, &device[2], &inode[2]));
        CHECK(device[0] == device[1] && inode[0] == inode[1]);
        CHECK(device[0] != device[2] || inode[0] != inode[2]);
    }
#endif
}

/* Counts the blocks of COM task memory that are in use */
static LONG num_task_blocks;

static HRESULT STDMETHODCALLTYPE Spy_QueryInterface(IMallocSpy *This, REFIID riid, void **object)
{
    *object = This;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE Spy_AddRefOrRelease(IMallocSpy *This)
{
    return 1;
}

static SIZE_T STDMETHODCALLTYPE Spy_PreAlloc(IMallocSpy *This, SIZE_T size)
{
    return size;
}

static void * STDMETHODCALLTYPE Spy_PostAlloc(IMallocSpy *This, void *block)
{
    if (block) {
        InterlockedIncrement(&num_task_blocks);
    }
    return block;
}

static void * STDMETHODCALLTYPE Spy_PreFree(IMallocSpy *This, void *block, BOOL spied)
{
    if (block && spied) {
        InterlockedDecrement(&num_task_blocks);
    }
    return block;
}

static void STDMETHODCALLTYPE Spy_PostFree(IMallocSpy *This, BOOL spied)
{
}

static SIZE_T STDMETHODCALLTYPE Spy_PreRealloc(IMallocSpy *This, void *block, SIZE_T size, void **new_block, BOOL spied)
{
    *new_block = block;
    return size;
}

static void * STDMETHODCALLTYPE Spy_PassBlock(IMallocSpy *This, void *block, BOOL spied)
{
    return block;
}

static SIZE_T STDMETHODCALLTYPE Spy_PostGetSize(IMallocSpy *This, SIZE_T size, BOOL spied)
{
    return size;
}

static int STDMETHODCALLTYPE Spy_PostDidAlloc(IMallocSpy *This, void *block, BOOL spied, int actual)
{
    return actual;
}

static void STDMETHODCALLTYPE Spy_HeapMinimize(IMallocSpy *This)
{
}

static IMallocSpyVtbl spy_vtbl = {
    Spy_QueryInterface,
    Spy_AddRefOrRelease,
    Spy_AddRefOrRelease,
    Spy_PreAlloc,
    Spy_PostAlloc,
    Spy_PreFree,
    Spy_PostFree,
    Spy_PreRealloc,
    Spy_PassBlock, /* PostRealloc */
    Spy_PassBlock, /* PreGetSize */
    Spy_PostGetSize,
    Spy_PassBlock, /* PreDidAlloc */
    Spy_PostDidAlloc,
    Spy_HeapMinimize,
    Spy_HeapMinimize
};
static IMallocSpy spy = { &spy_vtbl };

static void user_folder_leak(void)
{
    LONG before;
    void *block;
    char *folder;
    int i;

    if (FAILED(CoRegisterMallocSpy(&spy))) {
        SKIP("can't watch the COM task memory");
    }

    before = num_task_blocks;
    block = CoTaskMemAlloc(16);
    CHECK_INT(num_task_blocks - before, 1);
    CoTaskMemFree(block);
    CHECK_INT(num_task_blocks - before, 0);

    /* The first call may set up things that stay */
    folder = SDL_SYS_GetUserFolder(SDL_FOLDER_HOME);
    CHECK(folder != NULL);
    SDL_free(folder);

    before = num_task_blocks;
    for (i = 0; i < 10; ++i) {
        SDL_free(SDL_SYS_GetUserFolder(SDL_FOLDER_HOME));
    }
    printf("%ld more blocks after 10 calls\n", num_task_blocks - before);
    CHECK(num_task_blocks - before < 10);

    CoRevokeMallocSpy();
}

static void memory_map_file(void)
{
    const size_t total_size = 140000; /* Spans >2x 64KB Win32 allocation granularity */
    char *dir = SDL_CreateTempDirectory();
    char *file_path = NULL;
    char *utf8_path = NULL;
    char *empty_path = NULL;
    Uint8 *payload = NULL;
    SDL_MemoryMappedFile *mm = NULL;
    const Uint8 *data = NULL;
    size_t sz = 999;
    size_t i;

    REQUIRE(dir != NULL);
    REQUIRE(SDL_asprintf(&file_path, "%smmap_data.bin", dir) >= 0);
    REQUIRE(SDL_asprintf(&utf8_path, "%smmap_caf\xC3\xA9.bin", dir) >= 0);
    REQUIRE(SDL_asprintf(&empty_path, "%smmap_empty.bin", dir) >= 0);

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

    /* Arbitrary unaligned offset within first granularity window */
    mm = SDL_MemoryMapFile(file_path, 13);
    REQUIRE(mm != NULL);
    data = (const Uint8 *)SDL_GetMemoryMappedData(mm, &sz);
    REQUIRE(data != NULL);
    CHECK(sz == total_size - 13);
    CHECK(SDL_memcmp(data, payload + 13, total_size - 13) == 0);
    CHECK(SDL_UnmapMemoryFile(mm));

    /* Arbitrary unaligned offset crossing >64KB allocation granularity */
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

    /* Error cases */
    CHECK(SDL_MemoryMapFile(NULL, 0) == NULL);
    CHECK(SDL_MemoryMapFile("", 0) == NULL);
    CHECK(SDL_MemoryMapFile(file_path, total_size) == NULL);
    CHECK(SDL_MemoryMapFile(file_path, total_size + 100) == NULL);
    CHECK(SDL_MemoryMapFile(empty_path, 0) == NULL);
    CHECK(SDL_MemoryMapFile(dir, 0) == NULL);

    sz = 12345;
    CHECK(SDL_GetMemoryMappedData(NULL, &sz) == NULL);
    CHECK(sz == 0);
    CHECK(!SDL_UnmapMemoryFile(NULL));

    /* Verify no open handles remain by removing all created files and directory */
    CHECK(SDL_RemovePath(file_path));
    CHECK(SDL_RemovePath(utf8_path));
    CHECK(SDL_RemovePath(empty_path));
    CHECK(SDL_RemovePath(dir));

    SDL_free(payload);
    SDL_free(empty_path);
    SDL_free(utf8_path);
    SDL_free(file_path);
    SDL_free(dir);
}

static const RegressionCase cases[] = {
    { "create_missing_parents", create_missing_parents },
    { "enumerate_root", enumerate_root },
    { "path_info_symlink", path_info_symlink },
    { "path_info_junction", path_info_junction },
    { "realpath_junction", realpath_junction },
    { "realpath_long_path", realpath_long_path },
    { "path_info_junction_nofollow", path_info_junction_nofollow },
    { "create_directory_junction", create_directory_junction },
    { "glob_junction_cycle", glob_junction_cycle },
    { "user_folder_leak", user_folder_leak },
    { "memory_map_file", memory_map_file },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
