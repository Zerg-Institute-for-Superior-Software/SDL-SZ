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

#if defined(SDL_FSOPS_POSIX)

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
// System dependent filesystem routines

#include "../SDL_sysfilesystem.h"
#include "../../io/SDL_iostream_c.h"
#include "../../events/SDL_events_c.h"
#include "../../SDL_hashtable.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef HAVE_MMAP
#include <sys/mman.h>
#endif
#ifdef HAVE_INOTIFY
#include <sys/inotify.h>
#include <poll.h>
#endif

#ifdef SDL_PLATFORM_ANDROID
#include "../../core/android/SDL_android.h"
#endif

#ifdef SDL_PLATFORM_OPENHARMONY
#include "../../core/openharmony/SDL_openharmony.h"
#endif


bool SDL_SYS_EnumerateDirectory(const char *path, SDL_EnumerateDirectoryCallback cb, void *userdata)
{
    char *apath = NULL;  // absolute path (for Android, iOS, etc). Overrides `path`.

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path == '\0') {
        return SDL_SetError("No such file or directory");
    } else if (*path != '/') {
        #if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
        if (SDL_strncmp(path, "assets://", 9) == 0) {
            char *pathwithsep = NULL;
            SDL_asprintf(&pathwithsep, "%s%s", path, (path[SDL_strlen(path) - 1] != '/') ? "/" : "");
            const bool retval = pathwithsep ? SDL_PlatformEnumerateAssetDirectory(pathwithsep, cb, userdata) : false;
            SDL_free(pathwithsep);
            return retval;
        }
        #if defined(SDL_PLATFORM_ANDROID)
        else if (SDL_strncmp(path, "content://", 10) == 0) {
            return SDL_PlatformEnumerateContentDirectory(path, cb, userdata);
        }
        #endif
        SDL_asprintf(&apath, "%s/%s", SDL_GetPlatformInternalStoragePath(), path);
        #elif defined(SDL_PLATFORM_IOS)
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }

        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        #endif

        if (!apath) {
            return false;
        }
    }
#elif 0  // this is just for testing that `apath` works when you aren't on iOS or Android or HarmonyOS.
    if (*path != '/') {
        char *c = SDL_SYS_GetCurrentDirectory();
        SDL_asprintf(&apath, "%s%s", c, path);
        SDL_free(c);
        if (!apath) {
            return false;
        }
    }
#endif

    char *pathwithsep = NULL;
    int pathwithseplen = SDL_asprintf(&pathwithsep, "%s%s", apath ? apath : path, (apath ? *apath : *path) ? "/" : "");
    const size_t extralen = apath ? (SDL_strlen(apath) - SDL_strlen(path)) : 0;
    SDL_free(apath);
    if ((pathwithseplen == -1) || (!pathwithsep)) {
        return false;
    }

    // trim down to a single path separator at the end, in case the caller added one or more.
    pathwithseplen--;
    while ((pathwithseplen > 0) && (pathwithsep[pathwithseplen - 1] == '/')) {
        pathwithsep[pathwithseplen--] = '\0';
    }

    DIR *dir = opendir(pathwithsep);
    if (!dir) {
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY) // Maybe it's an asset... that didn't use an "assets://" URL?
        if (*pathwithsep != '/') {  // don't fall back to asset tree for absolute paths, in case opendir() failed for other reasons, like opendir("/") returning EACCES.
            const bool retval = SDL_PlatformEnumerateAssetDirectory(pathwithsep + extralen, cb, userdata);
            SDL_free(pathwithsep);
            return retval;
        }
#endif
        SDL_free(pathwithsep);
        return SDL_SetError("Can't open directory: %s", strerror(errno));
    }

    SDL_EnumerationResult result = SDL_ENUM_CONTINUE;
    struct dirent *ent;
    while ((result == SDL_ENUM_CONTINUE) && ((ent = readdir(dir)) != NULL)) {
        const char *name = ent->d_name;
        if ((SDL_strcmp(name, ".") == 0) || (SDL_strcmp(name, "..") == 0)) {
            continue;
        }
        result = cb(userdata, pathwithsep + extralen, name);
    }

    closedir(dir);

    SDL_free(pathwithsep);

    return (result != SDL_ENUM_FAILURE);
}

bool SDL_SYS_RemovePath(const char *path)
{
    int rc;

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path == '/') {
        rc = remove(path);
    } else {
        char *apath = NULL;
        SDL_asprintf(&apath, "%s/%s", SDL_GetPlatformInternalStoragePath(), path);
        if (!apath) {
            return false;
        }
        rc = remove(apath);
        SDL_free(apath);
    }
#elif defined(SDL_PLATFORM_IOS)
    if (*path == '/') {
        rc = remove(path);
    } else {
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }

        char *apath = NULL;
        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        if (!apath) {
            return false;
        }
        rc = remove(apath);
        SDL_free(apath);
    }
#else
    rc = remove(path);
#endif
    if (rc < 0) {
        if (errno == ENOENT) {
            // It's already gone, this is a success
            return true;
        }
        return SDL_SetError("Can't remove path: %s", strerror(errno));
    }
    return true;
}

bool SDL_SYS_RenamePath(const char *oldpath, const char *newpath)
{
    int rc;

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    char *aoldpath = NULL;
    char *anewpath = NULL;
    if (*oldpath != '/') {
        SDL_asprintf(&aoldpath, "%s/%s", SDL_GetPlatformInternalStoragePath(), oldpath);
        if (!aoldpath) {
            return false;
        }
        oldpath = aoldpath;
    }
    if (*newpath != '/') {
        SDL_asprintf(&anewpath, "%s/%s", SDL_GetPlatformInternalStoragePath(), newpath);
        if (!anewpath) {
            SDL_free(aoldpath);
            return false;
        }
        newpath = anewpath;
    }
    rc = rename(oldpath, newpath);
    SDL_free(aoldpath);
    SDL_free(anewpath);
#elif defined(SDL_PLATFORM_IOS)
    char *base = NULL;
    if (*oldpath != '/' || *newpath != '/') {
        base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }
    }

    char *aoldpath = NULL;
    char *anewpath = NULL;
    if (*oldpath != '/') {
        SDL_asprintf(&aoldpath, "%s%s", base, oldpath);
        if (!aoldpath) {
            SDL_free(base);
            return false;
        }
        oldpath = aoldpath;
    }
    if (*newpath != '/') {
        SDL_asprintf(&anewpath, "%s%s", base, newpath);
        if (!anewpath) {
            SDL_free(base);
            SDL_free(aoldpath);
            return false;
        }
        newpath = anewpath;
    }
    rc = rename(oldpath, newpath);
    SDL_free(base);
    SDL_free(aoldpath);
    SDL_free(anewpath);
#else
    rc = rename(oldpath, newpath);
#endif
    if (rc < 0) {
        return SDL_SetError("Can't rename path: %s", strerror(errno));
    }
    return true;
}

// Get the stat() data of a path. Relative paths are looked up where SDL_IOFromFile() creates files.
static bool StatPath(const char *path, struct stat *statbuf)
{
    int rc;

    SDL_zerop(statbuf);

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path != '/') {
        char *apath = NULL;
        #if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
        SDL_asprintf(&apath, "%s/%s", SDL_GetPlatformInternalStoragePath(), path);
        #elif defined(SDL_PLATFORM_IOS)
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }

        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        #endif
        if (!apath) {
            return false;
        }
        rc = stat(apath, statbuf);
        SDL_free(apath);
        return (rc == 0);
    }
#endif

    rc = stat(path, statbuf);
    return (rc == 0);
}

// This also finds out about different names of one file, like links.
static bool IsSameFile(const char *path1, const char *path2)
{
    struct stat stat1, stat2;

    if (!StatPath(path1, &stat1) || !StatPath(path2, &stat2)) {
        return false;
    }
    return (stat1.st_ino != 0) && (stat1.st_ino == stat2.st_ino) && (stat1.st_dev == stat2.st_dev);  // zero if the platform doesn't have inode numbers.
}

bool SDL_SYS_GetDirectoryID(const char *path, Uint64 *device, Uint64 *inode)
{
    struct stat statbuf;
    if (!StatPath(path, &statbuf) || (statbuf.st_ino == 0)) {
        return false;
    }
    *device = (Uint64) statbuf.st_dev;
    *inode = (Uint64) statbuf.st_ino;
    return true;
}

bool SDL_SYS_CopyFile(const char *oldpath, const char *newpath)
{
    char *buffer = NULL;
    SDL_IOStream *input = NULL;
    SDL_IOStream *output = NULL;
    const size_t maxlen = 4096;
    size_t len;
    bool result = false;

    input = SDL_IOFromFile(oldpath, "rb");
    if (!input) {
        goto done;
    }

    if (IsSameFile(oldpath, newpath)) {  // opening it for writing would erase the data that we want to read.
        SDL_SetError("Can't copy a file to itself");
        goto done;
    }

    output = SDL_IOFromFile(newpath, "wb");
    if (!output) {
        goto done;
    }

    buffer = (char *)SDL_malloc(maxlen);
    if (!buffer) {
        goto done;
    }

    while ((len = SDL_ReadIO(input, buffer, maxlen)) > 0) {
        if (SDL_WriteIO(output, buffer, len) < len) {
            goto done;
        }
    }
    if (SDL_GetIOStatus(input) != SDL_IO_STATUS_EOF) {
        goto done;
    }

    SDL_CloseIO(input);
    input = NULL;

    if (!SDL_FlushIO(output)) {
        goto done;
    }

    result = SDL_CloseIO(output);
    output = NULL;  // it's gone, even if it failed.

done:
    if (output) {
        SDL_CloseIO(output);
    }
    if (input) {
        SDL_CloseIO(input);
    }
    SDL_free(buffer);

    return result;
}

bool SDL_SYS_CreateDirectory(const char *path)
{
    int rc;
    const char *mkdir_path = path;
    char *apath = NULL;

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path != '/') {
        #if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
        SDL_asprintf(&apath, "%s/%s", SDL_GetPlatformInternalStoragePath(), path);
        #elif defined(SDL_PLATFORM_IOS)
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }

        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        #endif
        if (!apath) {
            return false;
        }
        mkdir_path = apath;
    }
#endif
    rc = mkdir(mkdir_path, 0770);
    if (rc < 0) {
        const int origerrno = errno;
        if (origerrno == EEXIST) {
            struct stat statbuf;
            if ((stat(mkdir_path, &statbuf) == 0) && (S_ISDIR(statbuf.st_mode))) {
                SDL_free(apath);
                return true;  // it already exists and it's a directory, consider it success.
            }
        }
        SDL_free(apath);
        return SDL_SetError("Can't create directory: %s", strerror(origerrno));
    }
    SDL_free(apath);
    return true;
}

static int POSIX_StatPath(const char *path, struct stat *statbuf, bool follow_symlinks)
{
#if defined(HAVE_LSTAT)
    return follow_symlinks ? stat(path, statbuf) : lstat(path, statbuf);
#else
    (void)follow_symlinks;
    return stat(path, statbuf);
#endif
}

bool SDL_SYS_GetPathInfoWithOptions(const char *path, SDL_PathInfo *info, bool follow_symlinks)
{
    struct stat statbuf;
    int rc;

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path == '\0') {
        return SDL_SetError("No such file or directory");
    } else if (*path == '/') {
        rc = POSIX_StatPath(path, &statbuf, follow_symlinks);
    } else if (SDL_strncmp(path, "assets://", 9) == 0) {
        return SDL_PlatformGetAssetPathInfo(path, info);
    #if defined(SDL_PLATFORM_ANDROID)
    } else if (SDL_strncmp(path, "content://", 10) == 0) {
        return SDL_PlatformGetContentInfo(path, info);
    #endif
    } else {
        char *apath = NULL;
        SDL_asprintf(&apath, "%s/%s", SDL_GetPlatformInternalStoragePath(), path);
        if (!apath) {
            return false;
        }
        rc = POSIX_StatPath(apath, &statbuf, follow_symlinks);
        SDL_free(apath);
    }
    if (rc < 0) {  // Maybe it's an asset... that didn't use an "assets://" URL?
        return SDL_PlatformGetAssetPathInfo(path, info);
    }
#elif defined(SDL_PLATFORM_IOS)
    if (*path == '/') {
        rc = POSIX_StatPath(path, &statbuf, follow_symlinks);
    } else {
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return false;
        }

        char *apath = NULL;
        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        if (!apath) {
            return false;
        }
        rc = POSIX_StatPath(apath, &statbuf, follow_symlinks);
        SDL_free(apath);

        if (rc < 0) {
            rc = POSIX_StatPath(path, &statbuf, follow_symlinks);
        }
    }
#else
    rc = POSIX_StatPath(path, &statbuf, follow_symlinks);
#endif
    if (rc < 0) {
        return SDL_SetError("Can't stat: %s", strerror(errno));
    } else if (S_ISREG(statbuf.st_mode)) {
        info->type = SDL_PATHTYPE_FILE;
        info->size = (Uint64) statbuf.st_size;
    } else if (S_ISDIR(statbuf.st_mode)) {
        info->type = SDL_PATHTYPE_DIRECTORY;
        info->size = 0;
    } else {
        info->type = SDL_PATHTYPE_OTHER;
        info->size = (Uint64) statbuf.st_size;
    }

#if defined(HAVE_ST_MTIM)
    // POSIX.1-2008 standard
    info->create_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_ctim.tv_sec) + statbuf.st_ctim.tv_nsec;
    info->modify_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_mtim.tv_sec) + statbuf.st_mtim.tv_nsec;
    info->access_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_atim.tv_sec) + statbuf.st_atim.tv_nsec;
#elif defined(SDL_PLATFORM_APPLE)
    /* Apple platform stat structs use 'st_*timespec' naming. */
    info->create_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_ctimespec.tv_sec) + statbuf.st_ctimespec.tv_nsec;
    info->modify_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_mtimespec.tv_sec) + statbuf.st_mtimespec.tv_nsec;
    info->access_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_atimespec.tv_sec) + statbuf.st_atimespec.tv_nsec;
#else
    info->create_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_ctime);
    info->modify_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_mtime);
    info->access_time = (SDL_Time)SDL_SECONDS_TO_NS(statbuf.st_atime);
#endif
    return true;
}

bool SDL_SYS_GetPathInfo(const char *path, SDL_PathInfo *info)
{
    return SDL_SYS_GetPathInfoWithOptions(path, info, true);
}

// Note that this is actually part of filesystem, not fsops, but everything that uses posix fsops uses this implementation, even with separate filesystem code.
char *SDL_SYS_GetCurrentDirectory(void)
{
    size_t buflen = 64;
    char *buf = NULL;

    while (true) {
        void *ptr = SDL_realloc(buf, buflen);
        if (!ptr) {
            SDL_free(buf);
            return NULL;
        }
        buf = (char *) ptr;

        if (getcwd(buf, buflen-1) != NULL) {
            break;  // we got it!
        }

        if (errno == ERANGE) {
            buflen *= 2;  // try again with a bigger buffer.
            continue;
        }

        SDL_free(buf);
        SDL_SetError("getcwd failed: %s", strerror(errno));
        return NULL;
    }

    // make sure there's a path separator at the end.
    SDL_assert(SDL_strlen(buf) < (buflen + 2));
    buflen = SDL_strlen(buf);
    if ((buflen == 0) || (buf[buflen-1] != '/')) {
        buf[buflen] = '/';
        buf[buflen + 1] = '\0';
    }

    return buf;
}

char *SDL_SYS_RealPath(const char *path)
{
#if defined(HAVE_REALPATH)
    if (*path == '\0') {
        SDL_SetError("Can't resolve path: %s", strerror(ENOENT));
        return NULL;
    }

    const char *target = path;
    char *apath = NULL;

#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    if (*path != '/') {
        const char *storage = SDL_GetPlatformInternalStoragePath();
        if (storage && *storage) {
            SDL_asprintf(&apath, "%s/%s", storage, path);
            if (!apath) {
                return NULL;
            }
            target = apath;
        }
    }
#elif defined(SDL_PLATFORM_IOS)
    if (*path != '/') {
        char *base = SDL_GetPrefPath("", "");
        if (!base) {
            return NULL;
        }
        SDL_asprintf(&apath, "%s%s", base, path);
        SDL_free(base);
        if (!apath) {
            return NULL;
        }
        target = apath;
    }
#endif

    // Prefer POSIX.1-2008 realpath(path, NULL) to avoid fixed PATH_MAX buffer overflows on
    // systems where PATH_MAX is undefined or resolved paths exceed PATH_MAX.
    char *sys_resolved = realpath(target, NULL);
    int origerrno = sys_resolved ? 0 : errno;
#if defined(SDL_PLATFORM_IOS)
    if (!sys_resolved && apath) {
        sys_resolved = realpath(path, NULL);
        origerrno = sys_resolved ? 0 : errno;
    }
#endif

    if (sys_resolved) {
        char *result = SDL_strdup(sys_resolved);
        free(sys_resolved); // This should NOT be SDL_free()
        SDL_free(apath);
        return result;
    }

#if defined(PATH_MAX)
    // Fallback for pre-POSIX.1-2008 libc implementations that reject a NULL buffer with EINVAL.
    if (origerrno == EINVAL) {
        char *resolved = (char *)SDL_malloc((size_t)PATH_MAX + 1);
        if (!resolved) {
            SDL_free(apath);
            return NULL;
        }

        char *rc = realpath(target, resolved);
        origerrno = rc ? 0 : errno;
#if defined(SDL_PLATFORM_IOS)
        if (!rc && apath) {
            rc = realpath(path, resolved);
            origerrno = rc ? 0 : errno;
        }
#endif
        SDL_free(apath);

        if (!rc) {
            SDL_free(resolved);
            SDL_SetError("Can't resolve path: %s", strerror(origerrno));
            return NULL;
        }

        const size_t len = SDL_strlen(resolved);
        char *shrunk = (char *)SDL_realloc(resolved, len + 1);
        return shrunk ? shrunk : resolved;
    }
#endif

    SDL_free(apath);
    SDL_SetError("Can't resolve path: %s", strerror(origerrno));
    return NULL;
#else
    (void)path;
    SDL_Unsupported();
    return NULL;
#endif
}

#define SDL_TEMP_NAME_RANDOM_BYTES 16
#define SDL_TEMP_NAME_CHARS        (8 + (SDL_TEMP_NAME_RANDOM_BYTES * 2)) // "sdl-tmp-" + 32 hex chars
#define SDL_TEMP_MAX_ATTEMPTS      128

static const char *POSIX_GetTempDir(void)
{
#ifdef SDL_PLATFORM_ANDROID
    const char *cache_path = SDL_GetAndroidCachePath();
    if (cache_path && *cache_path) {
        return cache_path;
    }
#endif

    bool allow_env = true;
#if defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE)
    if (getuid() != geteuid() || getgid() != getegid()) {
        allow_env = false;
    }
#endif
    if (allow_env) {
        const char *env = SDL_getenv_unsafe("TMPDIR");
        if (env && *env) {
            return env;
        }
    }

#ifdef P_tmpdir
    if (P_tmpdir[0] != '\0') {
        return P_tmpdir;
    }
#endif

    return "/tmp";
}

static void POSIX_FillRandomBytes(Uint8 *buf, size_t len)
{
    size_t got = 0;
    int flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int fd = open("/dev/urandom", flags);
    if (fd >= 0) {
        while (got < len) {
            ssize_t n = read(fd, buf + got, len - got);
            if (n > 0) {
                got += (size_t)n;
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        close(fd);
    }

    if (got < len) {
        static SDL_AtomicInt s_fallback_seq;
        Uint64 pid_mix = 0;
#if defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE)
        pid_mix = (Uint64)getpid();
#endif
        Uint64 state = SDL_GetPerformanceCounter() ^
                       (pid_mix << 32) ^
                       (Uint64)(uintptr_t)buf ^
                       ((Uint64)(Uint32)SDL_AddAtomicInt(&s_fallback_seq, 1) * 0x9E3779B97F4A7C15ULL);
        for (size_t i = got; i < len; ++i) {
            state += 0x9E3779B97F4A7C15ULL;
            Uint64 z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            buf[i] = (Uint8)(z ^ (z >> 31));
        }
    }
}

static void POSIX_WriteTempLeaf(char *dst)
{
    static const char hex[] = "0123456789abcdef";
    Uint8 bytes[SDL_TEMP_NAME_RANDOM_BYTES];
    POSIX_FillRandomBytes(bytes, sizeof(bytes));

    SDL_memcpy(dst, "sdl-tmp-", 8);
    char *p = dst + 8;
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        *p++ = hex[(bytes[i] >> 4) & 0x0F];
        *p++ = hex[bytes[i] & 0x0F];
    }
    *p = '\0';
}

static char *POSIX_AllocTempPathBuf(size_t *out_prefix_len, size_t extra_tail)
{
    const char *tmpdir = POSIX_GetTempDir();
    size_t dirlen = SDL_strlen(tmpdir);
    while (dirlen > 1 && tmpdir[dirlen - 1] == '/') {
        --dirlen;
    }

    const bool need_sep = (dirlen > 0 && tmpdir[dirlen - 1] != '/');
    const size_t prefix_len = dirlen + (need_sep ? 1 : 0);
    char *path = (char *)SDL_malloc(prefix_len + SDL_TEMP_NAME_CHARS + extra_tail + 1);
    if (!path) {
        return NULL;
    }

    SDL_memcpy(path, tmpdir, dirlen);
    if (need_sep) {
        path[dirlen] = '/';
    }
    path[prefix_len] = '\0';
    *out_prefix_len = prefix_len;
    return path;
}

SDL_IOStream *SDL_SYS_CreateSafeTempFile(void)
{
#ifdef O_TMPFILE
    {
        const char *tmpdir = POSIX_GetTempDir();
        int tmpfile_flags = O_TMPFILE | O_RDWR | O_EXCL;
#ifdef O_CLOEXEC
        tmpfile_flags |= O_CLOEXEC;
#endif
        int fd = open(tmpdir, tmpfile_flags, 0600);
        if (fd >= 0) {
            return SDL_IOFromFD(fd, true);
        }
        // Fall back if the filesystem or kernel doesn't support O_TMPFILE.
        if (errno != EOPNOTSUPP && errno != EISDIR && errno != EINVAL && errno != ENOSYS && errno != EACCES) {
            SDL_SetError("Couldn't create temporary file: %s", strerror(errno));
            return NULL;
        }
    }
#endif

    size_t prefix_len = 0;
    char *path = POSIX_AllocTempPathBuf(&prefix_len, 0);
    if (!path) {
        return NULL;
    }

    int open_flags = O_RDWR | O_CREAT | O_EXCL;
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif

    int fd = -1;
    for (int attempt = 0; attempt < SDL_TEMP_MAX_ATTEMPTS; ++attempt) {
        POSIX_WriteTempLeaf(path + prefix_len);
        fd = open(path, open_flags, 0600);
        if (fd >= 0) {
            break;
        }
        if (errno != EEXIST) {
            SDL_free(path);
            SDL_SetError("Couldn't create temporary file: %s", strerror(errno));
            return NULL;
        }
    }

    if (fd < 0) {
        SDL_free(path);
        SDL_SetError("Couldn't create unique temporary file");
        return NULL;
    }

    // Immediately unlink so no path remains and the kernel reclaims the file on close or crash.
    if (unlink(path) != 0) {
        const int unlink_errno = errno;
        close(fd);
        unlink(path);
        SDL_free(path);
        SDL_SetError("Couldn't unlink temporary file: %s", strerror(unlink_errno));
        return NULL;
    }

    SDL_free(path);
    return SDL_IOFromFD(fd, true);
}

char *SDL_SYS_CreateTempDirectory(void)
{
    size_t prefix_len = 0;
    char *path = POSIX_AllocTempPathBuf(&prefix_len, 1); // +1 for trailing '/'
    if (!path) {
        return NULL;
    }

    bool created = false;
    for (int attempt = 0; attempt < SDL_TEMP_MAX_ATTEMPTS; ++attempt) {
        POSIX_WriteTempLeaf(path + prefix_len);
        if (mkdir(path, 0700) == 0) {
            created = true;
            break;
        }
        if (errno != EEXIST) {
            SDL_free(path);
            SDL_SetError("Couldn't create temporary directory: %s", strerror(errno));
            return NULL;
        }
    }

    if (!created) {
        SDL_free(path);
        SDL_SetError("Couldn't create unique temporary directory");
        return NULL;
    }

    path[prefix_len + SDL_TEMP_NAME_CHARS] = '/';
    path[prefix_len + SDL_TEMP_NAME_CHARS + 1] = '\0';
    return path;
}

#ifdef HAVE_MMAP
struct SDL_MemoryMappedFile
{
    void *map_addr;
    size_t map_size;
    const void *addr;
    size_t size;
};

SDL_MemoryMappedFile *SDL_SYS_MemoryMapFile(const char *file, size_t offset)
{
    int open_flags = O_RDONLY;
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    const int fd = open(file, open_flags);
    if (fd < 0) {
        SDL_SetError("Can't open file: %s", strerror(errno));
        return NULL;
    }
#ifndef O_CLOEXEC
    fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif

    struct stat statbuf;
    if (fstat(fd, &statbuf) != 0) {
        const int err = errno;
        close(fd);
        SDL_SetError("Can't stat file: %s", strerror(err));
        return NULL;
    }

    if (!S_ISREG(statbuf.st_mode)) {
        close(fd);
        SDL_SetError("Can't memory map non-regular file");
        return NULL;
    }

    if (statbuf.st_size <= 0) {
        close(fd);
        SDL_SetError("Can't memory map empty file");
        return NULL;
    }

    const Uint64 file_size = (Uint64)statbuf.st_size;
    if ((Uint64)offset >= file_size) {
        close(fd);
        SDL_SetError("Offset out of range");
        return NULL;
    }

    const long page_size_l = sysconf(_SC_PAGESIZE);
    const size_t page_size = (page_size_l > 0) ? (size_t)page_size_l : 4096;
    const size_t offset_delta = offset % page_size;
    const Uint64 aligned_offset = (Uint64)(offset - offset_delta);
    const off_t off_val = (off_t)aligned_offset;
    if (off_val < 0 || (Uint64)off_val != aligned_offset) {
        close(fd);
        SDL_SetError("Offset overflows platform off_t");
        return NULL;
    }

    const Uint64 map_len_u64 = file_size - aligned_offset;
    if (map_len_u64 == 0 || map_len_u64 > (Uint64)SDL_SIZE_MAX) {
        close(fd);
        SDL_SetError("Mapped region exceeds addressable size");
        return NULL;
    }

    const size_t map_size = (size_t)map_len_u64;
    const size_t view_size = map_size - offset_delta;

    SDL_MemoryMappedFile *mmfile = (SDL_MemoryMappedFile *)SDL_calloc(1, sizeof(*mmfile));
    if (!mmfile) {
        close(fd);
        return NULL;
    }

    void *map_addr = mmap(NULL, map_size, PROT_READ, MAP_PRIVATE, fd, off_val);
    const int mmap_errno = (map_addr == MAP_FAILED) ? errno : 0;
    close(fd);

    if (map_addr == MAP_FAILED) {
        SDL_free(mmfile);
        SDL_SetError("Can't mmap file: %s", strerror(mmap_errno));
        return NULL;
    }

    mmfile->map_addr = map_addr;
    mmfile->map_size = map_size;
    mmfile->addr = (const Uint8 *)map_addr + offset_delta;
    mmfile->size = view_size;
    return mmfile;
}

bool SDL_SYS_UnmapMemoryFile(SDL_MemoryMappedFile *mmfile)
{
    bool ok = true;
    if (!mmfile->map_addr) {
        SDL_SetError("Invalid memory mapped file");
        ok = false;
    } else if (munmap(mmfile->map_addr, mmfile->map_size) != 0) {
        SDL_SetError("Can't munmap file: %s", strerror(errno));
        ok = false;
    }
    SDL_free(mmfile);
    return ok;
}

const void *SDL_SYS_GetMemoryMappedData(const SDL_MemoryMappedFile *mmfile, size_t *datasize)
{
    if (!mmfile->addr) {
        SDL_SetError("Invalid memory mapped file");
        return NULL;
    }
    if (datasize) {
        *datasize = mmfile->size;
    }
    return mmfile->addr;
}
#else
SDL_MemoryMappedFile *SDL_SYS_MemoryMapFile(const char *file, size_t offset)
{
    (void)file;
    (void)offset;
    SDL_Unsupported();
    return NULL;
}

bool SDL_SYS_UnmapMemoryFile(SDL_MemoryMappedFile *mmfile)
{
    (void)mmfile;
    return SDL_Unsupported();
}

const void *SDL_SYS_GetMemoryMappedData(const SDL_MemoryMappedFile *mmfile, size_t *datasize)
{
    (void)mmfile;
    if (datasize) {
        *datasize = 0;
    }
    SDL_Unsupported();
    return NULL;
}
#endif // HAVE_MMAP

#ifdef HAVE_INOTIFY
typedef struct PosixWatchSub
{
    SDL_PathWatchCallback callback;
    void *userdata;
    char *path;
    size_t path_len;
    struct PosixWatchSub *next;
} PosixWatchSub;

typedef struct PosixWatchGroup
{
    int wd;
    PosixWatchSub *subs;
} PosixWatchGroup;

typedef struct PosixWatchDispatch
{
    SDL_PathWatchCallback callback;
    void *userdata;
    char *path;
    SDL_PathWatchEventType event_type;
    bool send_sdl_event;
} PosixWatchDispatch;

static SDL_InitState pathwatch_init;
static SDL_Mutex *pathwatch_lock = NULL;
static SDL_HashTable *pathwatch_groups = NULL;
static SDL_Thread *pathwatch_thread = NULL;
static SDL_ThreadID pathwatch_worker_tid = 0;
static SDL_AtomicInt pathwatch_quit;
static SDL_AtomicInt pathwatch_active_calls;
static int pathwatch_inotify_fd = -1;
static int pathwatch_wakeup_pipe[2] = { -1, -1 };

static void SDLCALL DestroyPosixWatchGroup(void *userdata, const void *key, const void *value)
{
    PosixWatchGroup *group = (PosixWatchGroup *)value;
    (void)userdata;
    (void)key;
    if (group) {
        PosixWatchSub *sub = group->subs;
        while (sub) {
            PosixWatchSub *next = sub->next;
            SDL_free(sub->path);
            SDL_free(sub);
            sub = next;
        }
        SDL_free(group);
    }
}

static int PosixInotifyInit(void)
{
#ifdef HAVE_INOTIFY_INIT1
    return inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
#else
    int fd = inotify_init();
    if (fd < 0) {
        return -1;
    }
    (void)fcntl(fd, F_SETFL, O_NONBLOCK);
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
#endif
}

static char *PosixFormatWatchEventPath(const PosixWatchSub *sub, const char *child_name, size_t child_len, bool is_dir)
{
    char *result = NULL;
    if (child_name && child_len > 0) {
        const bool has_sep = (sub->path_len > 0) && (sub->path[sub->path_len - 1] == '/');
        if (SDL_asprintf(&result, "%s%s%.*s%s",
                         sub->path,
                         has_sep ? "" : "/",
                         (int)child_len,
                         child_name,
                         is_dir ? "/" : "") < 0) {
            return NULL;
        }
    } else {
        result = SDL_strdup(sub->path);
    }
    return result;
}

static void PosixDispatchWatchBatch(PosixWatchDispatch *batch, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (batch[i].callback) {
            batch[i].callback(batch[i].userdata, batch[i].path, batch[i].event_type);
        }
        if (batch[i].send_sdl_event) {
            SDL_SendPathWatchEvent((SDL_EventType)(SDL_EVENT_PATH_MODIFIED + batch[i].event_type), batch[i].path);
        }
        SDL_free(batch[i].path);
    }
    SDL_free(batch);
}

static int SDLCALL PosixPathWatchThread(void *userdata)
{
    (void)userdata;

    while (SDL_GetAtomicInt(&pathwatch_quit) == 0) {
        struct pollfd fds[2];
        fds[0].fd = pathwatch_inotify_fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = pathwatch_wakeup_pipe[0];
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        int prc = poll(fds, 2, -1);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (fds[1].revents & POLLIN) {
            char drain[64];
            while (read(pathwatch_wakeup_pipe[0], drain, sizeof(drain)) > 0) {
            }
            if (SDL_GetAtomicInt(&pathwatch_quit) != 0) {
                break;
            }
        }

        if (!(fds[0].revents & POLLIN)) {
            continue;
        }

        for (;;) {
            union
            {
                struct inotify_event align_ev;
                Uint8 storage[4096];
                Uint8 min_storage[sizeof(struct inotify_event) + NAME_MAX + 1];
            } buf;

            ssize_t bytes = read(pathwatch_inotify_fd, buf.storage, sizeof(buf));
            if (bytes <= 0) {
                if (bytes < 0 && errno == EINTR) {
                    continue;
                }
                break;
            }

            size_t pos = 0;
            const size_t total = (size_t)bytes;
            while (pos + sizeof(struct inotify_event) <= total) {
                struct inotify_event ev;
                SDL_memcpy(&ev, buf.storage + pos, sizeof(ev));

                const size_t avail_name = total - pos - sizeof(ev);
                if ((size_t)ev.len > avail_name) {
                    break;
                }

                const char *child_name = NULL;
                size_t child_len = 0;
                if (ev.len > 0) {
                    child_name = (const char *)(buf.storage + pos + sizeof(ev));
                    child_len = SDL_strnlen(child_name, ev.len);
                }
                pos += sizeof(ev) + (size_t)ev.len;

                if (ev.mask & IN_Q_OVERFLOW) {
                    SDL_SendPathWatchEvent(SDL_EVENT_PATH_WATCH_ERROR, NULL);
                    continue;
                }
                if (ev.mask & IN_IGNORED) {
                    continue;
                }

                int mapped_type = -1;
                bool remove_group = false;

                if (ev.mask & IN_UNMOUNT) {
                    mapped_type = (int)SDL_PATHWATCH_REMOVED_SELF;
                    remove_group = true;
                } else if (child_len > 0) {
                    if (ev.mask & (IN_CREATE | IN_MOVED_TO)) {
                        mapped_type = (int)SDL_PATHWATCH_CREATED;
                    } else if (ev.mask & (IN_DELETE | IN_MOVED_FROM)) {
                        mapped_type = (int)SDL_PATHWATCH_REMOVED;
                    } else if (ev.mask & IN_MODIFY) {
                        mapped_type = (int)SDL_PATHWATCH_MODIFIED;
                    }
                } else {
                    if (ev.mask & (IN_DELETE_SELF | IN_MOVE_SELF)) {
                        mapped_type = (int)SDL_PATHWATCH_REMOVED_SELF;
                        remove_group = true;
                    } else if (ev.mask & IN_MODIFY) {
                        mapped_type = (int)SDL_PATHWATCH_MODIFIED;
                    }
                }

                if (mapped_type < 0 && !remove_group) {
                    continue;
                }

                PosixWatchDispatch *batch = NULL;
                size_t batch_count = 0;

                SDL_LockMutex(pathwatch_lock);
                PosixWatchGroup *group = NULL;
                if (pathwatch_groups &&
                    SDL_FindInHashTable(pathwatch_groups, (const void *)(intptr_t)ev.wd, (const void **)&group) &&
                    group) {
                    if (mapped_type >= 0) {
                        size_t nsubs = 0;
                        for (PosixWatchSub *s = group->subs; s; s = s->next) {
                            ++nsubs;
                        }
                        if (nsubs > 0) {
                            batch = (PosixWatchDispatch *)SDL_calloc(nsubs, sizeof(*batch));
                            if (batch) {
                                const bool is_dir = (ev.mask & IN_ISDIR) != 0;
                                size_t idx = 0;
                                for (PosixWatchSub *s = group->subs; s; s = s->next) {
                                    char *formatted = PosixFormatWatchEventPath(s, child_name, child_len, is_dir);
                                    if (!formatted) {
                                        continue;
                                    }
                                    batch[idx].callback = s->callback;
                                    batch[idx].userdata = s->userdata;
                                    batch[idx].path = formatted;
                                    batch[idx].event_type = (SDL_PathWatchEventType)mapped_type;
                                    batch[idx].send_sdl_event = (idx == 0);
                                    ++idx;
                                }
                                batch_count = idx;
                            }
                        }
                    }

                    if (remove_group) {
                        (void)inotify_rm_watch(pathwatch_inotify_fd, ev.wd);
                        SDL_RemoveFromHashTable(pathwatch_groups, (const void *)(intptr_t)ev.wd);
                    }
                }
                SDL_UnlockMutex(pathwatch_lock);

                if (batch) {
                    PosixDispatchWatchBatch(batch, batch_count);
                }
            }
        }
    }

    SDL_FreeTemporaryMemory();
    return 0;
}

static bool PosixEnsurePathWatchInit(void)
{
    for (;;) {
        const int st = SDL_GetAtomicInt(&pathwatch_init.status);
        if (st == SDL_INIT_STATUS_INITIALIZED) {
            return (pathwatch_lock != NULL && pathwatch_groups != NULL && pathwatch_inotify_fd >= 0);
        }
        if (st == SDL_INIT_STATUS_UNINITIALIZING) {
            /* If a path watch callback invokes SDL_AddPathWatch() while SDL_Quit() is
             * joining the worker thread, spinning in SDL_ShouldInit() would deadlock. */
            if (SDL_GetCurrentThreadID() == pathwatch_worker_tid) {
                return SDL_SetError("Path watch subsystem is shutting down");
            }
            SDL_Delay(1);
            continue;
        }
        if (SDL_CompareAndSwapAtomicInt(&pathwatch_init.status,
                                        SDL_INIT_STATUS_UNINITIALIZED,
                                        SDL_INIT_STATUS_INITIALIZING)) {
            pathwatch_init.thread = SDL_GetCurrentThreadID();
            break;
        }
        SDL_Delay(1);
    }

    bool ok = false;
    pathwatch_inotify_fd = PosixInotifyInit();
    if (pathwatch_inotify_fd < 0) {
        SDL_SetError("Could not initialize inotify: %s", strerror(errno));
        goto done;
    }

    if (pipe(pathwatch_wakeup_pipe) != 0) {
        SDL_SetError("Could not create path watch wakeup pipe: %s", strerror(errno));
        goto done;
    }
    (void)fcntl(pathwatch_wakeup_pipe[0], F_SETFL, O_NONBLOCK);
    (void)fcntl(pathwatch_wakeup_pipe[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(pathwatch_wakeup_pipe[1], F_SETFL, O_NONBLOCK);
    (void)fcntl(pathwatch_wakeup_pipe[1], F_SETFD, FD_CLOEXEC);

    pathwatch_groups = SDL_CreateHashTable(0, false, SDL_HashID, SDL_KeyMatchID, DestroyPosixWatchGroup, NULL);
    if (!pathwatch_groups) {
        goto done;
    }

    pathwatch_lock = SDL_CreateMutex();
    if (!pathwatch_lock) {
        goto done;
    }

    SDL_SetAtomicInt(&pathwatch_quit, 0);
    pathwatch_thread = SDL_CreateThread(PosixPathWatchThread, "SDL_PathWatch", NULL);
    if (!pathwatch_thread) {
        goto done;
    }
    pathwatch_worker_tid = SDL_GetThreadID(pathwatch_thread);

    ok = true;

done:
    if (!ok) {
        pathwatch_worker_tid = 0;
        if (pathwatch_lock) {
            SDL_DestroyMutex(pathwatch_lock);
            pathwatch_lock = NULL;
        }
        if (pathwatch_groups) {
            SDL_DestroyHashTable(pathwatch_groups);
            pathwatch_groups = NULL;
        }
        if (pathwatch_wakeup_pipe[0] >= 0) {
            close(pathwatch_wakeup_pipe[0]);
            pathwatch_wakeup_pipe[0] = -1;
        }
        if (pathwatch_wakeup_pipe[1] >= 0) {
            close(pathwatch_wakeup_pipe[1]);
            pathwatch_wakeup_pipe[1] = -1;
        }
        if (pathwatch_inotify_fd >= 0) {
            close(pathwatch_inotify_fd);
            pathwatch_inotify_fd = -1;
        }
    }
    SDL_SetInitialized(&pathwatch_init, ok);
    return ok;
}

typedef struct PosixRemoveWatchCtx
{
    const char *path;
    size_t path_len;
    SDL_PathWatchCallback cb;
    void *userdata;
    int empty_wd;
    bool found;
} PosixRemoveWatchCtx;

static bool SDLCALL PosixRemoveWatchIter(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    PosixRemoveWatchCtx *ctx = (PosixRemoveWatchCtx *)userdata;
    PosixWatchGroup *group = (PosixWatchGroup *)value;
    PosixWatchSub **pp = &group->subs;
    (void)table;
    (void)key;

    while (*pp) {
        PosixWatchSub *sub = *pp;
        if (sub->callback == ctx->cb &&
            sub->userdata == ctx->userdata &&
            sub->path_len == ctx->path_len &&
            SDL_strcmp(sub->path, ctx->path) == 0) {
            *pp = sub->next;
            SDL_free(sub->path);
            SDL_free(sub);
            ctx->found = true;
            if (!group->subs) {
                ctx->empty_wd = group->wd;
            }
            return false; // stop iteration
        }
        pp = &sub->next;
    }
    return true;
}
#endif // HAVE_INOTIFY

bool SDL_SYS_AddPathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata)
{
#ifdef HAVE_INOTIFY
    if (!PosixEnsurePathWatchInit()) {
        return false;
    }

    const size_t slen = SDL_strlen(path);
    PosixWatchSub *sub = (PosixWatchSub *)SDL_calloc(1, sizeof(*sub));
    if (!sub) {
        return false;
    }
    sub->path = SDL_strdup(path);
    if (!sub->path) {
        SDL_free(sub);
        return false;
    }
    sub->path_len = slen;
    sub->callback = cb;
    sub->userdata = userdata;

    SDL_AddAtomicInt(&pathwatch_active_calls, 1);
    if (SDL_GetAtomicInt(&pathwatch_quit) != 0 ||
        SDL_GetAtomicInt(&pathwatch_init.status) != SDL_INIT_STATUS_INITIALIZED ||
        !pathwatch_lock) {
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        SDL_free(sub->path);
        SDL_free(sub);
        return SDL_SetError("Path watch subsystem is shutting down");
    }

    SDL_LockMutex(pathwatch_lock);
    if (SDL_GetAtomicInt(&pathwatch_quit) != 0 || pathwatch_inotify_fd < 0 || !pathwatch_groups) {
        SDL_UnlockMutex(pathwatch_lock);
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        SDL_free(sub->path);
        SDL_free(sub);
        return SDL_SetError("Path watch subsystem is shutting down");
    }

    const Uint32 mask = IN_MODIFY | IN_CREATE | IN_DELETE | IN_DELETE_SELF | IN_MOVED_TO | IN_MOVED_FROM | IN_MOVE_SELF;
    int wd = inotify_add_watch(pathwatch_inotify_fd, path, mask);
    if (wd < 0) {
        const int err = errno;
        SDL_UnlockMutex(pathwatch_lock);
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        SDL_free(sub->path);
        SDL_free(sub);
        return SDL_SetError("inotify_add_watch failed: %s", strerror(err));
    }

    PosixWatchGroup *group = NULL;
    if (SDL_FindInHashTable(pathwatch_groups, (const void *)(intptr_t)wd, (const void **)&group) && group) {
        sub->next = group->subs;
        group->subs = sub;
        SDL_UnlockMutex(pathwatch_lock);
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        return true;
    }

    group = (PosixWatchGroup *)SDL_calloc(1, sizeof(*group));
    if (!group) {
        (void)inotify_rm_watch(pathwatch_inotify_fd, wd);
        SDL_UnlockMutex(pathwatch_lock);
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        SDL_free(sub->path);
        SDL_free(sub);
        return false;
    }
    group->wd = wd;
    group->subs = sub;

    if (!SDL_InsertIntoHashTable(pathwatch_groups, (const void *)(intptr_t)wd, group, false)) {
        (void)inotify_rm_watch(pathwatch_inotify_fd, wd);
        SDL_UnlockMutex(pathwatch_lock);
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        SDL_free(sub->path);
        SDL_free(sub);
        SDL_free(group);
        return false;
    }

    SDL_UnlockMutex(pathwatch_lock);
    SDL_AddAtomicInt(&pathwatch_active_calls, -1);
    return true;
#else
    (void)path;
    (void)cb;
    (void)userdata;
    return SDL_Unsupported();
#endif // HAVE_INOTIFY
}

void SDL_SYS_RemovePathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata)
{
#ifdef HAVE_INOTIFY
    SDL_AddAtomicInt(&pathwatch_active_calls, 1);
    if (SDL_GetAtomicInt(&pathwatch_quit) != 0 ||
        SDL_GetAtomicInt(&pathwatch_init.status) != SDL_INIT_STATUS_INITIALIZED ||
        !pathwatch_lock) {
        SDL_AddAtomicInt(&pathwatch_active_calls, -1);
        return;
    }

    PosixRemoveWatchCtx ctx;
    ctx.path = path;
    ctx.path_len = SDL_strlen(path);
    ctx.cb = cb;
    ctx.userdata = userdata;
    ctx.empty_wd = -1;
    ctx.found = false;

    SDL_LockMutex(pathwatch_lock);
    if (SDL_GetAtomicInt(&pathwatch_quit) == 0 && pathwatch_groups) {
        (void)SDL_IterateHashTable(pathwatch_groups, PosixRemoveWatchIter, &ctx);
        if (ctx.empty_wd >= 0) {
            (void)inotify_rm_watch(pathwatch_inotify_fd, ctx.empty_wd);
            SDL_RemoveFromHashTable(pathwatch_groups, (const void *)(intptr_t)ctx.empty_wd);
        }
    }
    SDL_UnlockMutex(pathwatch_lock);
    SDL_AddAtomicInt(&pathwatch_active_calls, -1);
#else
    (void)path;
    (void)cb;
    (void)userdata;
#endif // HAVE_INOTIFY
}

void SDL_SYS_QuitPathWatch(void)
{
#ifdef HAVE_INOTIFY
    if (!SDL_ShouldQuit(&pathwatch_init)) {
        return;
    }

    SDL_SetAtomicInt(&pathwatch_quit, 1);
    if (pathwatch_wakeup_pipe[1] >= 0) {
        const Uint8 wake = 1;
        ssize_t ignored = write(pathwatch_wakeup_pipe[1], &wake, 1);
        (void)ignored;
    }

    if (pathwatch_thread) {
        SDL_WaitThread(pathwatch_thread, NULL);
        pathwatch_thread = NULL;
    }

    while (SDL_GetAtomicInt(&pathwatch_active_calls) > 0) {
        SDL_Delay(1);
    }
    pathwatch_worker_tid = 0;

    if (pathwatch_groups) {
        SDL_DestroyHashTable(pathwatch_groups);
        pathwatch_groups = NULL;
    }
    if (pathwatch_lock) {
        SDL_DestroyMutex(pathwatch_lock);
        pathwatch_lock = NULL;
    }
    if (pathwatch_wakeup_pipe[0] >= 0) {
        close(pathwatch_wakeup_pipe[0]);
        pathwatch_wakeup_pipe[0] = -1;
    }
    if (pathwatch_wakeup_pipe[1] >= 0) {
        close(pathwatch_wakeup_pipe[1]);
        pathwatch_wakeup_pipe[1] = -1;
    }
    if (pathwatch_inotify_fd >= 0) {
        close(pathwatch_inotify_fd);
        pathwatch_inotify_fd = -1;
    }

    SDL_SetInitialized(&pathwatch_init, false);
#endif // HAVE_INOTIFY
}

#endif // SDL_FSOPS_POSIX
