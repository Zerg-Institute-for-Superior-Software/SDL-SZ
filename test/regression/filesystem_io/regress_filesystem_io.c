/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Cross-platform regression tests for Epic #161 (Filesystem, IOStream, Storage & AsyncIO) */

#include "SDL_internal.h"
#include "regression.h"

static bool MakeTempRoot(char *out, size_t out_size, const char *tag)
{
    const char *base = SDL_GetBasePath();
    if (!base) {
        return false;
    }
    SDL_snprintf(out, out_size, "%ssdl_fsio_test_%s_%d_%llu",
                 base, tag, SDL_GetCurrentProcessId(), (unsigned long long)SDL_GetTicksNS());
    return SDL_CreateDirectory(out);
}

static void WriteTextFile(const char *path, const char *content)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    REQUIRE(io != NULL);
    const size_t len = SDL_strlen(content);
    CHECK_INT((int)SDL_WriteIO(io, content, len), (int)len);
    CHECK(SDL_CloseIO(io));
}

/* --- 1. SDL_IOFromStdIn / StdOut / StdErr (#15893) --- */
static void test_stdio_iostreams(void)
{
    SDL_IOStream *out = SDL_IOFromStdOut();
    SDL_IOStream *err = SDL_IOFromStdErr();
    SDL_IOStream *in = SDL_IOFromStdIn();

    REQUIRE(out != NULL);
    REQUIRE(err != NULL);
    REQUIRE(in != NULL);

    /* Zero-byte write + flush + close must succeed without closing the underlying process handles */
    CHECK_INT((int)SDL_WriteIO(out, "", 0), 0);
    CHECK(SDL_FlushIO(out));
    CHECK(SDL_CloseIO(out));

    CHECK_INT((int)SDL_WriteIO(err, "", 0), 0);
    CHECK(SDL_FlushIO(err));
    CHECK(SDL_CloseIO(err));

    CHECK(SDL_CloseIO(in));

    /* Underlying process standard streams must remain open for a second constructor call */
    SDL_IOStream *out2 = SDL_IOFromStdOut();
    REQUIRE(out2 != NULL);
    CHECK(SDL_CloseIO(out2));
}

/* --- 2. Recursive ** globbing in SDL_GlobDirectory & SDL_GlobStorageDirectory (#11340) --- */
static bool StringListContains(char **list, int count, const char *needle)
{
    for (int i = 0; i < count; ++i) {
        char norm[256];
        SDL_strlcpy(norm, list[i], sizeof(norm));
        for (char *p = norm; *p; ++p) {
            if (*p == '\\') {
                *p = '/';
            }
        }
        if (SDL_strcmp(norm, needle) == 0) {
            return true;
        }
    }
    return false;
}

static void test_recursive_double_star_glob(void)
{
    char root[512];
    char p[768];
    REQUIRE(MakeTempRoot(root, sizeof(root), "glob"));

    SDL_snprintf(p, sizeof(p), "%s/a/b/c", root);
    REQUIRE(SDL_CreateDirectory(p));
    SDL_snprintf(p, sizeof(p), "%s/src/sub/test", root);
    REQUIRE(SDL_CreateDirectory(p));
    SDL_snprintf(p, sizeof(p), "%s/src/test", root);
    REQUIRE(SDL_CreateDirectory(p));

    SDL_snprintf(p, sizeof(p), "%s/top.png", root);
    WriteTextFile(p, "0");
    SDL_snprintf(p, sizeof(p), "%s/a/mid.PNG", root);
    WriteTextFile(p, "1");
    SDL_snprintf(p, sizeof(p), "%s/a/b/c/deep.png", root);
    WriteTextFile(p, "2");
    SDL_snprintf(p, sizeof(p), "%s/a/b/c/ignore.txt", root);
    WriteTextFile(p, "3");
    SDL_snprintf(p, sizeof(p), "%s/src/test/direct.c", root);
    WriteTextFile(p, "4");
    SDL_snprintf(p, sizeof(p), "%s/src/sub/test/nested.c", root);
    WriteTextFile(p, "5");

    int count = 0;
    char **pngs = SDL_GlobDirectory(root, "**/*.png", SDL_GLOB_CASEINSENSITIVE, &count);
    REQUIRE(pngs != NULL);
    CHECK_INT(count, 3);
    CHECK(StringListContains(pngs, count, "top.png"));
    CHECK(StringListContains(pngs, count, "a/mid.PNG"));
    CHECK(StringListContains(pngs, count, "a/b/c/deep.png"));
    SDL_free(pngs);

    char **cs = SDL_GlobDirectory(root, "src/**/test/*.c", 0, &count);
    REQUIRE(cs != NULL);
    CHECK_INT(count, 2);
    CHECK(StringListContains(cs, count, "src/test/direct.c"));
    CHECK(StringListContains(cs, count, "src/sub/test/nested.c"));
    SDL_free(cs);

    /* Also verify SDL_GlobStorageDirectory supports ** */
    SDL_Storage *st = SDL_OpenFileStorage(root);
    REQUIRE(st != NULL);
    char **st_pngs = SDL_GlobStorageDirectory(st, NULL, "**/*.png", SDL_GLOB_CASEINSENSITIVE, &count);
    REQUIRE(st_pngs != NULL);
    CHECK_INT(count, 3);
    SDL_free(st_pngs);
    CHECK(SDL_CloseStorage(st));

    SDL_RemovePath(root);
}

/* --- Custom in-memory SDL_Storage without copy/rename to test fallbacks, streaming IO & AsyncIO --- */
typedef struct MemStorageFile
{
    char name[128];
    Uint8 *data;
    size_t size;
    bool used;
} MemStorageFile;

typedef struct MemStorage
{
    MemStorageFile files[16];
} MemStorage;

static bool SDLCALL MemStorage_Close(void *userdata)
{
    MemStorage *ms = (MemStorage *)userdata;
    for (int i = 0; i < SDL_arraysize(ms->files); ++i) {
        SDL_free(ms->files[i].data);
    }
    SDL_free(ms);
    return true;
}

static MemStorageFile *MemStorage_Find(MemStorage *ms, const char *path)
{
    for (int i = 0; i < SDL_arraysize(ms->files); ++i) {
        if (ms->files[i].used && SDL_strcmp(ms->files[i].name, path) == 0) {
            return &ms->files[i];
        }
    }
    return NULL;
}

static bool SDLCALL MemStorage_Info(void *userdata, const char *path, SDL_PathInfo *info)
{
    MemStorage *ms = (MemStorage *)userdata;
    MemStorageFile *f = MemStorage_Find(ms, path);
    if (!f) {
        return SDL_SetError("Not found");
    }
    SDL_zerop(info);
    info->type = SDL_PATHTYPE_FILE;
    info->size = f->size;
    return true;
}

static bool SDLCALL MemStorage_Read(void *userdata, const char *path, void *dst, Uint64 length)
{
    MemStorage *ms = (MemStorage *)userdata;
    MemStorageFile *f = MemStorage_Find(ms, path);
    if (!f || length != f->size) {
        return SDL_SetError("Read failed");
    }
    if (length > 0) {
        SDL_memcpy(dst, f->data, (size_t)length);
    }
    return true;
}

static bool SDLCALL MemStorage_Write(void *userdata, const char *path, const void *src, Uint64 length)
{
    MemStorage *ms = (MemStorage *)userdata;
    MemStorageFile *f = MemStorage_Find(ms, path);
    if (!f) {
        for (int i = 0; i < SDL_arraysize(ms->files); ++i) {
            if (!ms->files[i].used) {
                f = &ms->files[i];
                f->used = true;
                SDL_strlcpy(f->name, path, sizeof(f->name));
                break;
            }
        }
    }
    if (!f) {
        return SDL_SetError("Full");
    }
    Uint8 *copy = (length > 0) ? (Uint8 *)SDL_malloc((size_t)length) : NULL;
    if (length > 0 && !copy) {
        return false;
    }
    if (length > 0) {
        SDL_memcpy(copy, src, (size_t)length);
    }
    SDL_free(f->data);
    f->data = copy;
    f->size = (size_t)length;
    return true;
}

static bool SDLCALL MemStorage_Remove(void *userdata, const char *path)
{
    MemStorage *ms = (MemStorage *)userdata;
    MemStorageFile *f = MemStorage_Find(ms, path);
    if (!f) {
        return SDL_SetError("Not found");
    }
    SDL_free(f->data);
    SDL_zerop(f);
    return true;
}

static SDL_Storage *CreateCustomMemStorage(void)
{
    MemStorage *ms = (MemStorage *)SDL_calloc(1, sizeof(*ms));
    if (!ms) {
        return NULL;
    }
    SDL_StorageInterface iface;
    SDL_INIT_INTERFACE(&iface);
    iface.close = MemStorage_Close;
    iface.info = MemStorage_Info;
    iface.read_file = MemStorage_Read;
    iface.write_file = MemStorage_Write;
    iface.remove = MemStorage_Remove;
    /* Intentionally leave iface.copy = NULL and iface.rename = NULL! */
    SDL_Storage *st = SDL_OpenStorage(&iface, ms);
    if (!st) {
        MemStorage_Close(ms);
    }
    return st;
}

/* --- 3. Generic copy & rename fallbacks (#14612) --- */
static void test_storage_copy_and_rename_fallbacks(void)
{
    SDL_Storage *st = CreateCustomMemStorage();
    REQUIRE(st != NULL);

    const char *payload = "Hello Steam-Cloud fallback!";
    const Uint64 plen = SDL_strlen(payload);
    REQUIRE(SDL_WriteStorageFile(st, "orig.dat", payload, plen));

    /* Generic copy fallback (iface.copy == NULL) */
    CHECK(SDL_CopyStorageFile(st, "orig.dat", "copied.dat"));
    char buf[64];
    SDL_zero(buf);
    CHECK(SDL_ReadStorageFile(st, "copied.dat", buf, plen));
    CHECK(SDL_strcmp(buf, payload) == 0);

    /* Generic rename fallback (iface.rename == NULL) */
    CHECK(SDL_RenameStoragePath(st, "copied.dat", "moved.dat"));
    CHECK(!SDL_GetStoragePathInfo(st, "copied.dat", NULL));
    SDL_zero(buf);
    CHECK(SDL_ReadStorageFile(st, "moved.dat", buf, plen));
    CHECK(SDL_strcmp(buf, payload) == 0);

    /* Same-path rename succeeds if file exists */
    CHECK(SDL_RenameStoragePath(st, "moved.dat", "moved.dat"));

    /* Zero-byte file copy fallback works cleanly */
    CHECK(SDL_WriteStorageFile(st, "empty.bin", "", 0));
    CHECK(SDL_CopyStorageFile(st, "empty.bin", "empty_copy.bin"));
    Uint64 esize = 99;
    CHECK(SDL_GetStorageFileSize(st, "empty_copy.bin", &esize));
    CHECK_INT((int)esize, 0);

    CHECK(SDL_CloseStorage(st));
}

/* --- 4. Relative subpaths in SDL_OpenTitleStorage & SDL_OpenUserStorage (#11368) --- */
static void test_storage_relative_subpaths(void)
{
    char rel_dir[128];
    char full_dir[512];
    char file_path[768];
    SDL_snprintf(rel_dir, sizeof(rel_dir), "sdl_rel_title_%d_%llu",
                 SDL_GetCurrentProcessId(), (unsigned long long)SDL_GetTicksNS());
    SDL_snprintf(full_dir, sizeof(full_dir), "%s%s/nested", SDL_GetBasePath(), rel_dir);
    REQUIRE(SDL_CreateDirectory(full_dir));
    SDL_snprintf(file_path, sizeof(file_path), "%s/hello.txt", full_dir);
    WriteTextFile(file_path, "title-ok");

    /* Relative override on SDL_OpenTitleStorage resolves under SDL_GetBasePath() */
    SDL_PropertiesID props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetStringProperty(props, SDL_PROP_STORAGE_SUBPATH_STRING, "nested");
    SDL_Storage *title = SDL_OpenTitleStorage(rel_dir, props);
    SDL_DestroyProperties(props);
    REQUIRE(title != NULL);
    char buf[32];
    SDL_zero(buf);
    CHECK(SDL_ReadStorageFile(title, "hello.txt", buf, 8));
    CHECK(SDL_strcmp(buf, "title-ok") == 0);
    CHECK(SDL_CloseStorage(title));

    /* Path traversal ".." in subpath must be rejected */
    props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_STORAGE_SUBPATH_STRING, "../escape");
    CHECK(SDL_OpenTitleStorage(rel_dir, props) == NULL);
    SDL_DestroyProperties(props);

    /* Cleanup temp title dir */
    SDL_snprintf(full_dir, sizeof(full_dir), "%s%s", SDL_GetBasePath(), rel_dir);
    SDL_RemovePath(full_dir);

    /* User storage scoped with SDL_PROP_STORAGE_SUBPATH_STRING */
    props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_STORAGE_SUBPATH_STRING, "slot_subpath_test");
    SDL_Storage *user = SDL_OpenUserStorage("SDL-SZ-Test", "SubpathRegression", props);
    SDL_DestroyProperties(props);
    REQUIRE(user != NULL);
    CHECK(SDL_WriteStorageFile(user, "save.bin", "1234", 4));
    SDL_zero(buf);
    CHECK(SDL_ReadStorageFile(user, "save.bin", buf, 4));
    CHECK(SDL_strcmp(buf, "1234") == 0);
    CHECK(SDL_RemoveStoragePath(user, "save.bin"));
    CHECK(SDL_CloseStorage(user));
}

/* --- 5. Streaming SDL_OpenStorageIO (#11547) --- */
static void test_storage_streaming_io(void)
{
    char root[512];
    REQUIRE(MakeTempRoot(root, sizeof(root), "stream"));

    /* Native filesystem storage streaming */
    SDL_Storage *fs = SDL_OpenFileStorage(root);
    REQUIRE(fs != NULL);
    SDL_IOStream *wio = SDL_OpenStorageIO(fs, "stream.bin", "wb");
    REQUIRE(wio != NULL);
    CHECK_INT((int)SDL_WriteIO(wio, "ABCDEFGH", 8), 8);
    CHECK_INT((int)SDL_WriteIO(wio, "12345678", 8), 8);
    CHECK(SDL_CloseIO(wio));

    SDL_IOStream *rio = SDL_OpenStorageIO(fs, "stream.bin", "rb");
    REQUIRE(rio != NULL);
    CHECK_INT((int)SDL_GetIOSize(rio), 16);
    CHECK_INT((int)SDL_SeekIO(rio, 6, SDL_IO_SEEK_SET), 6);
    char chunk[8];
    SDL_zero(chunk);
    CHECK_INT((int)SDL_ReadIO(rio, chunk, 4), 4);
    CHECK(SDL_strcmp(chunk, "GH12") == 0);
    CHECK(SDL_CloseIO(rio));
    CHECK(SDL_CloseStorage(fs));
    SDL_RemovePath(root);

    /* Custom in-memory storage streaming adapter */
    SDL_Storage *ms = CreateCustomMemStorage();
    REQUIRE(ms != NULL);
    wio = SDL_OpenStorageIO(ms, "custom.bin", "wb");
    REQUIRE(wio != NULL);
    CHECK_INT((int)SDL_WriteIO(wio, "STREAM_DATA", 11), 11);
    CHECK(SDL_CloseIO(wio));

    rio = SDL_OpenStorageIO(ms, "custom.bin", "rb");
    REQUIRE(rio != NULL);
    CHECK_INT((int)SDL_GetIOSize(rio), 11);
    char out[16];
    SDL_zero(out);
    CHECK_INT((int)SDL_ReadIO(rio, out, 11), 11);
    CHECK(SDL_strcmp(out, "STREAM_DATA") == 0);
    CHECK(SDL_CloseIO(rio));
    CHECK(SDL_CloseStorage(ms));
}

/* --- 6. SDL_AsyncIO integration with SDL_Storage (#12124) --- */
static void test_storage_asyncio_generic_and_custom(void)
{
    char root[512];
    REQUIRE(MakeTempRoot(root, sizeof(root), "st_async"));

    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    REQUIRE(queue != NULL);

    /* A. Generic filesystem storage -> native OS AsyncIO */
    SDL_Storage *fs = SDL_OpenFileStorage(root);
    REQUIRE(fs != NULL);
    REQUIRE(SDL_WriteStorageFile(fs, "asset.txt", "ASYNC_STORAGE_FS", 16));

    REQUIRE(SDL_ReadStorageFileAsync(fs, "asset.txt", queue, (void *)(uintptr_t)0xA1));
    SDL_AsyncIOOutcome outcome;
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT((int)outcome.bytes_transferred, 16);
    CHECK(outcome.userdata == (void *)(uintptr_t)0xA1);
    CHECK(SDL_strcmp((const char *)outcome.buffer, "ASYNC_STORAGE_FS") == 0);
    SDL_free(outcome.buffer);

    /* B. Custom non-filesystem storage -> worker-backed AsyncIO */
    SDL_Storage *ms = CreateCustomMemStorage();
    REQUIRE(ms != NULL);
    REQUIRE(SDL_WriteStorageFile(ms, "cloud.txt", "CLOUD_ASYNC_OK", 14));

    REQUIRE(SDL_ReadStorageFileAsync(ms, "cloud.txt", queue, (void *)(uintptr_t)0xB2));
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT((int)outcome.bytes_transferred, 14);
    CHECK(outcome.userdata == (void *)(uintptr_t)0xB2);
    CHECK(SDL_strcmp((const char *)outcome.buffer, "CLOUD_ASYNC_OK") == 0);
    SDL_free(outcome.buffer);

    SDL_DestroyAsyncIOQueue(queue);
    CHECK(SDL_CloseStorage(ms));
    CHECK(SDL_CloseStorage(fs));
    SDL_RemovePath(root);
    SDL_Quit();
}

/* --- 7. Asynchronous open via SDL_AsyncIOFromFileAsync (#11588) --- */
static void test_asyncio_open_file_async(void)
{
    char root[512];
    char fpath[768];
    char missing[768];
    REQUIRE(MakeTempRoot(root, sizeof(root), "async_open"));
    SDL_snprintf(fpath, sizeof(fpath), "%s/async_open_target.txt", root);
    SDL_snprintf(missing, sizeof(missing), "%s/does_not_exist_xyz.txt", root);
    WriteTextFile(fpath, "ASYNC_OPEN_PAYLOAD");

    SDL_AsyncIOQueue *queue = SDL_CreateAsyncIOQueue();
    REQUIRE(queue != NULL);

    /* 1. Successful async open -> async read -> async close */
    REQUIRE(SDL_AsyncIOFromFileAsync(fpath, "r", queue, (void *)(uintptr_t)0x1234));
    SDL_AsyncIOOutcome outcome;
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_OPEN);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK(outcome.userdata == (void *)(uintptr_t)0x1234);
    REQUIRE(outcome.asyncio != NULL);

    SDL_AsyncIO *io = outcome.asyncio;
    CHECK_INT((int)SDL_GetAsyncIOSize(io), 18);
    char *readbuf = (char *)SDL_calloc(1, 32);
    REQUIRE(readbuf != NULL);
    REQUIRE(SDL_ReadAsyncIO(io, readbuf, 0, 18, queue, (void *)(uintptr_t)0x5678));
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_READ);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);
    CHECK_INT((int)outcome.bytes_transferred, 18);
    CHECK(SDL_strcmp(readbuf, "ASYNC_OPEN_PAYLOAD") == 0);
    SDL_free(readbuf);

    REQUIRE(SDL_CloseAsyncIO(io, false, queue, (void *)(uintptr_t)0x9ABC));
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_CLOSE);
    CHECK_INT(outcome.result, SDL_ASYNCIO_COMPLETE);

    /* 2. Failed async open on non-existent file delivers FAILURE with NULL asyncio and zero leaks */
    REQUIRE(SDL_AsyncIOFromFileAsync(missing, "r", queue, (void *)(uintptr_t)0xDEAD));
    REQUIRE(SDL_WaitAsyncIOResult(queue, &outcome, 5000));
    CHECK_INT(outcome.type, SDL_ASYNCIO_TASK_OPEN);
    CHECK_INT(outcome.result, SDL_ASYNCIO_FAILURE);
    CHECK(outcome.asyncio == NULL);
    CHECK(outcome.userdata == (void *)(uintptr_t)0xDEAD);

    SDL_DestroyAsyncIOQueue(queue);
    SDL_RemovePath(root);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "stdio_iostreams", test_stdio_iostreams },
    { "recursive_double_star_glob", test_recursive_double_star_glob },
    { "storage_copy_and_rename_fallbacks", test_storage_copy_and_rename_fallbacks },
    { "storage_relative_subpaths", test_storage_relative_subpaths },
    { "storage_streaming_io", test_storage_streaming_io },
    { "storage_asyncio_generic_and_custom", test_storage_asyncio_generic_and_custom },
    { "asyncio_open_file_async", test_asyncio_open_file_async },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
