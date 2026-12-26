/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"

#include "SDL_sysstorage.h"
#include "../filesystem/SDL_sysfilesystem.h"
#include "../io/SDL_asyncio_c.h"

// Available title storage drivers
static TitleStorageBootStrap *titlebootstrap[] = {
    &GENERIC_titlebootstrap,
    NULL
};

// Available user storage drivers
static UserStorageBootStrap *userbootstrap[] = {
#ifdef SDL_STORAGE_STEAM
    &STEAM_userbootstrap,
#endif
#ifdef SDL_STORAGE_PRIVATE
    &PRIVATE_userbootstrap,
#endif
    &GENERIC_userbootstrap,
    NULL
};

struct SDL_Storage
{
    SDL_StorageInterface iface;
    void *userdata;
};

#define CHECK_STORAGE_MAGIC()                             \
    CHECK_PARAM(!storage) {                               \
        return SDL_SetError("Invalid storage container"); \
    }

#define CHECK_STORAGE_MAGIC_RET(result)            \
    CHECK_PARAM(!storage) {                        \
        SDL_SetError("Invalid storage container"); \
        return result;                             \
    }

// we don't make any effort to convert path separators here, because a)
// everything including Windows will accept a '/' separator and b) that
// conversion should probably happen in the storage backend anyhow.

static bool IsWindowsReservedStorageComponent(const char *comp, size_t len)
{
    size_t base_len = len;
    for (size_t i = 0; i < len; ++i) {
        if (comp[i] == '.') {
            base_len = i;
            break;
        }
    }
    while (base_len > 0 && comp[base_len - 1] == ' ') {
        --base_len;
    }
    if (base_len == 3) {
        if (SDL_strncasecmp(comp, "CON", 3) == 0 ||
            SDL_strncasecmp(comp, "PRN", 3) == 0 ||
            SDL_strncasecmp(comp, "AUX", 3) == 0 ||
            SDL_strncasecmp(comp, "NUL", 3) == 0) {
            return true;
        }
    } else if (base_len == 4) {
        if ((SDL_strncasecmp(comp, "COM", 3) == 0 || SDL_strncasecmp(comp, "LPT", 3) == 0) &&
            comp[3] >= '0' && comp[3] <= '9') {
            return true;
        }
    } else if (base_len == 6) {
        if (SDL_strncasecmp(comp, "CONIN$", 6) == 0) {
            return true;
        }
    } else if (base_len == 7) {
        if (SDL_strncasecmp(comp, "CONOUT$", 7) == 0) {
            return true;
        }
    }
    return false;
}

static bool ValidateStorageComponent(const char *comp, size_t len)
{
    if (len == 0) {
        return true;
    }
    if ((len == 1 && comp[0] == '.') || (len == 2 && comp[0] == '.' && comp[1] == '.')) {
        return SDL_SetError("Relative paths not permitted");
    }
    if (comp[len - 1] == '.' || comp[len - 1] == ' ') {
        return SDL_SetError("Storage path components cannot end with '.' or space");
    }
    if (IsWindowsReservedStorageComponent(comp, len)) {
        return SDL_SetError("Reserved device names not permitted in storage paths");
    }
    return true;
}

static bool ValidateStoragePath(const char *path, const char *name)
{
    if (!path) {
        return SDL_InvalidParamError(name);
    }

    for (const char *p = path; *p; ++p) {
        const unsigned char c = (unsigned char)*p;
        if (c == '\\') {
            return SDL_SetError("Windows-style path separators ('\\') not permitted, use '/' instead.");
        }
        if (c == ':' || c < 0x20 || c == 0x7F) {
            return SDL_SetError("Invalid character in storage path");
        }
    }

    const char *ptr;
    const char *prev = path;
    while ((ptr = SDL_strchr(prev, '/')) != NULL) {
        if (!ValidateStorageComponent(prev, (size_t)(ptr - prev))) {
            return false;
        }
        prev = ptr + 1;
    }

    // check the last path element (or the only path element).
    if (!ValidateStorageComponent(prev, SDL_strlen(prev))) {
        return false;
    }

    return true;
}

bool SDL_ValidateStorageSubpath(const char *path, const char *name)
{
    return ValidateStoragePath(path, name);
}

static bool ValidateStoragePathFor(SDL_Storage *storage, const char *path, const char *name)
{
    if (!ValidateStoragePath(path, name)) {
        if (path) {
            SDL_JailedStorage_NoteEscapeAttempt(storage);
        }
        return false;
    }
    return true;
}
static const char *SkipRootSeparators(const char *path)
{
    while (*path == '/') {
        ++path;
    }
    return path;
}

SDL_Storage *SDL_OpenTitleStorage(const char *override, SDL_PropertiesID props)
{
    SDL_Storage *storage = NULL;
    int i = 0;

    // Select the proper storage driver
    const char *driver_name = SDL_GetHint(SDL_HINT_STORAGE_TITLE_DRIVER);
    if (driver_name && *driver_name != 0) {
        const char *driver_attempt = driver_name;
        while (driver_attempt && *driver_attempt != 0 && !storage) {
            const char *driver_attempt_end = SDL_strchr(driver_attempt, ',');
            size_t driver_attempt_len = (driver_attempt_end) ? (driver_attempt_end - driver_attempt)
                                                                     : SDL_strlen(driver_attempt);

            for (i = 0; titlebootstrap[i]; ++i) {
                if ((driver_attempt_len == SDL_strlen(titlebootstrap[i]->name)) &&
                    (SDL_strncasecmp(titlebootstrap[i]->name, driver_attempt, driver_attempt_len) == 0)) {
                    storage = titlebootstrap[i]->create(override, props);
                    break;
                }
            }

            driver_attempt = (driver_attempt_end) ? (driver_attempt_end + 1) : NULL;
        }
    } else {
        for (i = 0; titlebootstrap[i]; ++i) {
            storage = titlebootstrap[i]->create(override, props);
            if (storage) {
                break;
            }
        }
    }
    if (storage) {
        SDL_DebugLogBackend("title_storage", titlebootstrap[i]->name);
    } else {
        if (driver_name) {
            SDL_SetError("%s not available", driver_name);
        } else {
            SDL_SetError("No available title storage driver");
        }
    }
    return storage;
}

SDL_Storage *SDL_OpenUserStorage(const char *org, const char *app, SDL_PropertiesID props)
{
    SDL_Storage *storage = NULL;
    int i = 0;

    // Select the proper storage driver
    const char *driver_name = SDL_GetHint(SDL_HINT_STORAGE_USER_DRIVER);
    if (driver_name && *driver_name != 0) {
        const char *driver_attempt = driver_name;
        while (driver_attempt && *driver_attempt != 0 && !storage) {
            const char *driver_attempt_end = SDL_strchr(driver_attempt, ',');
            size_t driver_attempt_len = (driver_attempt_end) ? (driver_attempt_end - driver_attempt)
                                                                     : SDL_strlen(driver_attempt);

            for (i = 0; userbootstrap[i]; ++i) {
                if ((driver_attempt_len == SDL_strlen(userbootstrap[i]->name)) &&
                    (SDL_strncasecmp(userbootstrap[i]->name, driver_attempt, driver_attempt_len) == 0)) {
                    storage = userbootstrap[i]->create(org, app, props);
                    break;
                }
            }

            driver_attempt = (driver_attempt_end) ? (driver_attempt_end + 1) : NULL;
        }
    } else {
        for (i = 0; userbootstrap[i]; ++i) {
            storage = userbootstrap[i]->create(org, app, props);
            if (storage) {
                break;
            }
        }
    }
    if (storage) {
        SDL_DebugLogBackend("user_storage", userbootstrap[i]->name);
    } else {
        if (driver_name) {
            SDL_SetError("%s not available", driver_name);
        } else {
            SDL_SetError("No available user storage driver");
        }
    }
    return storage;
}

SDL_Storage *SDL_OpenFileStorage(const char *path)
{
    return GENERIC_OpenFileStorage(path);
}

SDL_Storage *SDL_OpenStorage(const SDL_StorageInterface *iface, void *userdata)
{
    SDL_Storage *storage;

    CHECK_PARAM(!iface) {
        SDL_InvalidParamError("iface");
        return NULL;
    }
    CHECK_PARAM(iface->version < sizeof(*iface)) {
        // Update this to handle older versions of this interface
        SDL_SetError("Invalid interface, should be initialized with SDL_INIT_INTERFACE()");
        return NULL;
    }

    storage = (SDL_Storage *)SDL_calloc(1, sizeof(*storage));
    if (storage) {
        SDL_copyp(&storage->iface, iface);
        storage->userdata = userdata;
    }
    return storage;
}

bool SDL_CloseStorage(SDL_Storage *storage)
{
    bool result = true;

    CHECK_STORAGE_MAGIC()

    if (storage->iface.close) {
        result = storage->iface.close(storage->userdata);
    }
    SDL_free(storage);
    return result;
}

bool SDL_StorageReady(SDL_Storage *storage)
{
    CHECK_STORAGE_MAGIC_RET(false)

    if (storage->iface.ready) {
        return storage->iface.ready(storage->userdata);
    }
    return true;
}

bool SDL_GetStorageFileSize(SDL_Storage *storage, const char *path, Uint64 *length)
{
    SDL_PathInfo info;

    if (SDL_GetStoragePathInfo(storage, path, &info)) {
        if (length) {
            *length = info.size;
        }
        return true;
    } else {
        if (length) {
            *length = 0;
        }
        return false;
    }
}

bool SDL_ReadStorageFile(SDL_Storage *storage, const char *path, void *destination, Uint64 length)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);

    CHECK_PARAM(length > 0 && !destination) {
        return SDL_InvalidParamError("destination");
    }

    if (!storage->iface.read_file) {
        return SDL_Unsupported();
    }

    return storage->iface.read_file(storage->userdata, path, destination, length);
}

bool SDL_WriteStorageFile(SDL_Storage *storage, const char *path, const void *source, Uint64 length)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);

    CHECK_PARAM(length > 0 && !source) {
        return SDL_InvalidParamError("source");
    }

    if (!storage->iface.write_file) {
        return SDL_Unsupported();
    }

    return storage->iface.write_file(storage->userdata, path, source, length);
}

bool SDL_CreateStorageDirectory(SDL_Storage *storage, const char *path)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);

    if (!storage->iface.mkdir) {
        return SDL_Unsupported();
    }

    return storage->iface.mkdir(storage->userdata, path);
}

bool SDL_EnumerateStorageDirectory(SDL_Storage *storage, const char *path, SDL_EnumerateDirectoryCallback callback, void *userdata)
{
    CHECK_STORAGE_MAGIC()

    if (!path) {
        path = "";  // we allow NULL to mean "root of the storage tree".
    }

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);

    if (!storage->iface.enumerate) {
        return SDL_Unsupported();
    }

    return storage->iface.enumerate(storage->userdata, path, callback, userdata);
}

bool SDL_RemoveStoragePath(SDL_Storage *storage, const char *path)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);
    CHECK_PARAM(!*path) {
        return SDL_InvalidParamError("path");
    }

    if (!storage->iface.remove) {
        return SDL_Unsupported();
    }

    return storage->iface.remove(storage->userdata, path);
}

static bool GenericCopyStorageFileFallback(SDL_Storage *storage, const char *oldpath, const char *newpath)
{
    SDL_PathInfo info;
    if (!storage->iface.info || !storage->iface.read_file || !storage->iface.write_file) {
        return SDL_Unsupported();
    }
    if (!storage->iface.info(storage->userdata, oldpath, &info)) {
        return false;
    }
    if (info.type != SDL_PATHTYPE_FILE) {
        return SDL_SetError("Cannot copy non-file storage path '%s'", oldpath);
    }
    if (info.size > SDL_SIZE_MAX) {
        return SDL_SetError("File too large to copy");
    }

    Uint8 empty_byte = 0;
    void *buffer = &empty_byte;
    if (info.size > 0) {
        buffer = SDL_malloc((size_t)info.size);
        if (!buffer) {
            return false;
        }
        if (!storage->iface.read_file(storage->userdata, oldpath, buffer, info.size)) {
            SDL_free(buffer);
            return false;
        }
    }

    const bool written = storage->iface.write_file(storage->userdata, newpath, buffer, info.size);
    if (info.size > 0) {
        SDL_free(buffer);
    }
    return written;
}

bool SDL_RenameStoragePath(SDL_Storage *storage, const char *oldpath, const char *newpath)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, oldpath, "oldpath")) {
        return false;
    }
    oldpath = SkipRootSeparators(oldpath);
    CHECK_PARAM(!*oldpath) {
        return SDL_InvalidParamError("oldpath");
    }

    if (!ValidateStoragePathFor(storage, newpath, "newpath")) {
        return false;
    }
    newpath = SkipRootSeparators(newpath);
    CHECK_PARAM(!*newpath) {
        return SDL_InvalidParamError("newpath");
    }

    if (storage->iface.rename) {
        return storage->iface.rename(storage->userdata, oldpath, newpath);
    }

    // Generic read-write-delete fallback for storage backends without native rename.
    if (!storage->iface.remove || !storage->iface.info || !storage->iface.read_file || !storage->iface.write_file) {
        return SDL_Unsupported();
    }
    if (SDL_strcmp(oldpath, newpath) == 0) {
        SDL_PathInfo info;
        return storage->iface.info(storage->userdata, oldpath, &info);
    }
    if (!GenericCopyStorageFileFallback(storage, oldpath, newpath)) {
        return false;
    }
    return storage->iface.remove(storage->userdata, oldpath);
}

bool SDL_CopyStorageFile(SDL_Storage *storage, const char *oldpath, const char *newpath)
{
    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, oldpath, "oldpath")) {
        return false;
    }
    oldpath = SkipRootSeparators(oldpath);
    CHECK_PARAM(!*oldpath) {
        return SDL_InvalidParamError("oldpath");
    }

    if (!ValidateStoragePathFor(storage, newpath, "newpath")) {
        return false;
    }
    newpath = SkipRootSeparators(newpath);
    CHECK_PARAM(!*newpath) {
        return SDL_InvalidParamError("newpath");
    }

    if (storage->iface.copy) {
        return storage->iface.copy(storage->userdata, oldpath, newpath);
    }

    // Generic read-write fallback for storage backends without native copy.
    return GenericCopyStorageFileFallback(storage, oldpath, newpath);
}

bool SDL_GetStoragePathInfo(SDL_Storage *storage, const char *path, SDL_PathInfo *info)
{
    SDL_PathInfo dummy;

    if (!info) {
        info = &dummy;
    }
    SDL_zerop(info);

    CHECK_STORAGE_MAGIC()

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);

    if (!storage->iface.info) {
        return SDL_Unsupported();
    }

    return storage->iface.info(storage->userdata, path, info);
}

Uint64 SDL_GetStorageSpaceRemaining(SDL_Storage *storage)
{
    CHECK_STORAGE_MAGIC_RET(0)

    if (!storage->iface.space_remaining) {
        SDL_Unsupported();
        return 0;
    }

    return storage->iface.space_remaining(storage->userdata);
}

static bool GlobStorageDirectoryGetPathInfo(const char *path, SDL_PathInfo *info, void *userdata)
{
    return SDL_GetStoragePathInfo((SDL_Storage *) userdata, path, info);
}

static bool GlobStorageDirectoryEnumerator(const char *path, SDL_EnumerateDirectoryCallback cb, void *cbuserdata, void *userdata)
{
    return SDL_EnumerateStorageDirectory((SDL_Storage *) userdata, path, cb, cbuserdata);
}

static bool GlobStorageDirectoryGetID(const char *path, Uint64 *device, Uint64 *inode, void *userdata)
{
    SDL_Storage *storage = (SDL_Storage *) userdata;
    return GENERIC_GetStorageDirectoryID(&storage->iface, storage->userdata, path, device, inode);
}

char **SDL_GlobStorageDirectory(SDL_Storage *storage, const char *path, const char *pattern, SDL_GlobFlags flags, int *count)
{
    CHECK_STORAGE_MAGIC_RET(NULL)

    if (!path) {
        path = "";  // we allow NULL to mean "root of the storage tree".
    }

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return NULL;
    }
    path = SkipRootSeparators(path);

    return SDL_InternalGlobDirectory(path, pattern, flags, count, GlobStorageDirectoryEnumerator, GlobStorageDirectoryGetPathInfo, GlobStorageDirectoryGetID, storage);
}

static bool ParseStorageStreamMode(const char *mode, bool *out_read, bool *out_write, bool *out_truncate, bool *out_append)
{
    if (!mode || !*mode) {
        return false;
    }
    bool r = false, w = false, trunc = false, app = false;
    if (SDL_strcmp(mode, "r") == 0 || SDL_strcmp(mode, "rb") == 0) {
        r = true;
    } else if (SDL_strcmp(mode, "w") == 0 || SDL_strcmp(mode, "wb") == 0) {
        w = true;
        trunc = true;
    } else if (SDL_strcmp(mode, "r+") == 0 || SDL_strcmp(mode, "r+b") == 0 || SDL_strcmp(mode, "rb+") == 0) {
        r = true;
        w = true;
    } else if (SDL_strcmp(mode, "w+") == 0 || SDL_strcmp(mode, "w+b") == 0 || SDL_strcmp(mode, "wb+") == 0) {
        r = true;
        w = true;
        trunc = true;
    } else if (SDL_strcmp(mode, "a") == 0 || SDL_strcmp(mode, "ab") == 0) {
        w = true;
        app = true;
    } else if (SDL_strcmp(mode, "a+") == 0 || SDL_strcmp(mode, "a+b") == 0 || SDL_strcmp(mode, "ab+") == 0) {
        r = true;
        w = true;
        app = true;
    } else {
        return false;
    }
    *out_read = r;
    *out_write = w;
    *out_truncate = trunc;
    *out_append = app;
    return true;
}

typedef struct StorageBufferedIOData
{
    SDL_Storage *storage;
    char *path;
    SDL_IOStream *backing;
    bool writable;
    bool append;
    bool dirty;
} StorageBufferedIOData;

static Sint64 SDLCALL StorageBufferedIO_Size(void *userdata)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    return SDL_GetIOSize(d->backing);
}

static Sint64 SDLCALL StorageBufferedIO_Seek(void *userdata, Sint64 offset, SDL_IOWhence whence)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    return SDL_SeekIO(d->backing, offset, whence);
}

static size_t SDLCALL StorageBufferedIO_Read(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    const size_t got = SDL_ReadIO(d->backing, ptr, size);
    *status = SDL_GetIOStatus(d->backing);
    return got;
}

static size_t SDLCALL StorageBufferedIO_Write(void *userdata, const void *ptr, size_t size, SDL_IOStatus *status)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    if (!d->writable) {
        SDL_SetError("Storage stream is read-only");
        *status = SDL_IO_STATUS_READONLY;
        return 0;
    }
    if (d->append) {
        SDL_SeekIO(d->backing, 0, SDL_IO_SEEK_END);
    }
    const size_t wrote = SDL_WriteIO(d->backing, ptr, size);
    *status = SDL_GetIOStatus(d->backing);
    if (wrote > 0) {
        d->dirty = true;
    }
    return wrote;
}

static bool SDLCALL StorageBufferedIO_Flush(void *userdata, SDL_IOStatus *status)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    if (!d->writable || !d->dirty) {
        return true;
    }
    const Sint64 cur_pos = SDL_TellIO(d->backing);
    const Sint64 total_size = SDL_GetIOSize(d->backing);
    if (total_size < 0) {
        *status = SDL_IO_STATUS_ERROR;
        return false;
    }
    const void *mem = SDL_GetPointerProperty(SDL_GetIOProperties(d->backing), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
    Uint8 dummy = 0;
    const bool ok = SDL_WriteStorageFile(d->storage, d->path, (total_size > 0 && mem) ? mem : &dummy, (Uint64)total_size);
    if (cur_pos >= 0) {
        SDL_SeekIO(d->backing, cur_pos, SDL_IO_SEEK_SET);
    }
    if (ok) {
        d->dirty = false;
    } else {
        *status = SDL_IO_STATUS_ERROR;
    }
    return ok;
}

static bool SDLCALL StorageBufferedIO_Close(void *userdata)
{
    StorageBufferedIOData *d = (StorageBufferedIOData *)userdata;
    SDL_IOStatus status = SDL_IO_STATUS_READY;
    bool ok = true;
    if (d->writable && d->dirty) {
        ok = StorageBufferedIO_Flush(d, &status);
    }
    if (d->backing) {
        if (!SDL_CloseIO(d->backing)) {
            ok = false;
        }
    }
    SDL_free(d->path);
    SDL_free(d);
    return ok;
}

SDL_IOStream *SDL_OpenStorageIO(SDL_Storage *storage, const char *path, const char *mode)
{
    CHECK_STORAGE_MAGIC_RET(NULL)

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return NULL;
    }
    path = SkipRootSeparators(path);
    CHECK_PARAM(!*path) {
        SDL_InvalidParamError("path");
        return NULL;
    }

    bool want_read = false, want_write = false, want_trunc = false, want_append = false;
    if (!ParseStorageStreamMode(mode, &want_read, &want_write, &want_trunc, &want_append)) {
        SDL_SetError("Unsupported storage stream mode '%s'", mode ? mode : "(null)");
        return NULL;
    }
    if (want_write && !storage->iface.write_file) {
        SDL_SetError("Storage container is read-only");
        return NULL;
    }
    if (want_read && !storage->iface.read_file) {
        SDL_SetError("Storage container does not support reading");
        return NULL;
    }

    // Native direct streaming path for filesystem-backed generic storage containers.
    char *fullpath = GENERIC_GetStorageFullPath(&storage->iface, storage->userdata, path);
    if (fullpath) {
        SDL_IOStream *io = SDL_IOFromFile(fullpath, mode);
        SDL_free(fullpath);
        return io;
    }

    // Universal adapter for custom/cloud SDL_StorageInterface backends.
    if (!want_write) {
        SDL_PathInfo info;
        if (!SDL_GetStoragePathInfo(storage, path, &info)) {
            return NULL;
        }
        if (info.type != SDL_PATHTYPE_FILE) {
            SDL_SetError("Storage path '%s' is not a file", path);
            return NULL;
        }
        if (info.size > SDL_SIZE_MAX) {
            SDL_SetError("Storage file exceeds addressable memory");
            return NULL;
        }
        void *buf = SDL_malloc(info.size > 0 ? (size_t)info.size : 1u);
        if (!buf) {
            return NULL;
        }
        if (info.size > 0 && !SDL_ReadStorageFile(storage, path, buf, info.size)) {
            SDL_free(buf);
            return NULL;
        }
        SDL_IOStream *io = SDL_IOFromConstMem(buf, (size_t)info.size);
        if (!io) {
            SDL_free(buf);
            return NULL;
        }
        if (!SDL_SetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_MEMORY_FREE_FUNC_POINTER, (void *)(uintptr_t)SDL_free)) {
            SDL_CloseIO(io);
            SDL_free(buf);
            return NULL;
        }
        return io;
    }

    StorageBufferedIOData *d = (StorageBufferedIOData *)SDL_calloc(1, sizeof(*d));
    if (!d) {
        return NULL;
    }
    d->storage = storage;
    d->path = SDL_strdup(path);
    d->backing = SDL_IOFromDynamicMem();
    d->writable = true;
    d->append = want_append;
    d->dirty = want_trunc;
    if (!d->path || !d->backing) {
        if (d->backing) {
            SDL_CloseIO(d->backing);
        }
        SDL_free(d->path);
        SDL_free(d);
        return NULL;
    }

    if (!want_trunc) {
        SDL_PathInfo info;
        if (SDL_GetStoragePathInfo(storage, path, &info)) {
            if (info.type != SDL_PATHTYPE_FILE || info.size > SDL_SIZE_MAX) {
                SDL_SetError("Invalid existing storage file '%s'", path);
                SDL_CloseIO(d->backing);
                SDL_free(d->path);
                SDL_free(d);
                return NULL;
            }
            if (info.size > 0) {
                void *buf = SDL_malloc((size_t)info.size);
                if (!buf || !SDL_ReadStorageFile(storage, path, buf, info.size) ||
                    SDL_WriteIO(d->backing, buf, (size_t)info.size) != (size_t)info.size) {
                    SDL_free(buf);
                    SDL_CloseIO(d->backing);
                    SDL_free(d->path);
                    SDL_free(d);
                    return NULL;
                }
                SDL_free(buf);
                if (!want_append) {
                    SDL_SeekIO(d->backing, 0, SDL_IO_SEEK_SET);
                }
            }
        } else if (want_read && !want_append) {
            // "r+" requires the file to already exist.
            SDL_CloseIO(d->backing);
            SDL_free(d->path);
            SDL_free(d);
            return NULL;
        } else {
            SDL_ClearError();
            d->dirty = true;
        }
    }

    SDL_IOStreamInterface iface;
    SDL_INIT_INTERFACE(&iface);
    iface.size = StorageBufferedIO_Size;
    iface.seek = StorageBufferedIO_Seek;
    iface.read = StorageBufferedIO_Read;
    iface.write = StorageBufferedIO_Write;
    iface.flush = StorageBufferedIO_Flush;
    iface.close = StorageBufferedIO_Close;

    SDL_IOStream *io = SDL_OpenIO(&iface, d);
    if (!io) {
        SDL_CloseIO(d->backing);
        SDL_free(d->path);
        SDL_free(d);
    }
    return io;
}

SDL_AsyncIO *SDL_OpenStorageAsyncIO(SDL_Storage *storage, const char *path, const char *mode)
{
    CHECK_STORAGE_MAGIC_RET(NULL)

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return NULL;
    }
    path = SkipRootSeparators(path);
    CHECK_PARAM(!*path) {
        SDL_InvalidParamError("path");
        return NULL;
    }
    CHECK_PARAM(!mode) {
        SDL_InvalidParamError("mode");
        return NULL;
    }

    const bool readonly = (SDL_strcmp(mode, "r") == 0);
    if (!readonly && SDL_strcmp(mode, "w") != 0 && SDL_strcmp(mode, "r+") != 0 && SDL_strcmp(mode, "w+") != 0) {
        SDL_SetError("Unsupported async storage mode '%s'", mode);
        return NULL;
    }
    if (!readonly && !storage->iface.write_file) {
        SDL_SetError("Storage container is read-only");
        return NULL;
    }
    if (readonly && !storage->iface.read_file) {
        SDL_SetError("Storage container does not support reading");
        return NULL;
    }

    char *fullpath = GENERIC_GetStorageFullPath(&storage->iface, storage->userdata, path);
    if (fullpath) {
        SDL_AsyncIO *asyncio = SDL_AsyncIOFromFile(fullpath, mode);
        SDL_free(fullpath);
        return asyncio;
    }

    // Fallback for custom non-filesystem SDL_StorageInterface backends: stream through async IOStream wrapper.
    const char *stream_mode = readonly ? "rb" : (SDL_strcmp(mode, "w") == 0 ? "wb" : (SDL_strcmp(mode, "r+") == 0 ? "r+b" : "w+b"));
    SDL_IOStream *io = SDL_OpenStorageIO(storage, path, stream_mode);
    if (!io) {
        return NULL;
    }
    SDL_AsyncIO *asyncio = SDL_AsyncIOFromIOStream_Internal(io, readonly);
    if (!asyncio) {
        SDL_CloseIO(io);
    }
    return asyncio;
}

bool SDL_ReadStorageFileAsync(SDL_Storage *storage, const char *path, SDL_AsyncIOQueue *queue, void *userdata)
{
    CHECK_STORAGE_MAGIC()
    CHECK_PARAM(!queue) {
        return SDL_InvalidParamError("queue");
    }

    if (!ValidateStoragePathFor(storage, path, "path")) {
        return false;
    }
    path = SkipRootSeparators(path);
    CHECK_PARAM(!*path) {
        return SDL_InvalidParamError("path");
    }

    char *fullpath = GENERIC_GetStorageFullPath(&storage->iface, storage->userdata, path);
    if (fullpath) {
        const bool ok = SDL_LoadFileAsync(fullpath, queue, userdata);
        SDL_free(fullpath);
        return ok;
    }

    SDL_AsyncIO *asyncio = SDL_OpenStorageAsyncIO(storage, path, "r");
    if (!asyncio) {
        return false;
    }
    return SDL_LoadAsyncIOOneshot_Internal(asyncio, queue, userdata);
}

void *SDL_GetStorageInterfaceUserdata(SDL_Storage *storage, bool (SDLCALL *expected_close)(void *))
{
    if (!storage || !expected_close) {
        return NULL;
    }
    if (storage->iface.close != expected_close) {
        return NULL;
    }
    return storage->userdata;
}

