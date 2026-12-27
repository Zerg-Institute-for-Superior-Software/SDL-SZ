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

#if defined(SDL_FSOPS_WINDOWS)

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
// System dependent filesystem routines

#include "../../core/windows/SDL_windows.h"
#include "../../events/SDL_events_c.h"
#include "../../io/SDL_iostream_c.h"
#include "../SDL_sysfilesystem.h"

#ifdef SDL_PLATFORM_CYGWIN
#include <sys/cygwin.h>
#endif

#ifndef COPY_FILE_NO_BUFFERING
#define COPY_FILE_NO_BUFFERING 0x00001000
#endif

bool SDL_SYS_EnumerateDirectory(const char *path, SDL_EnumerateDirectoryCallback cb, void *userdata)
{
    SDL_EnumerationResult result = SDL_ENUM_CONTINUE;
    if (*path == '\0') {  // if empty (completely at the root), we need to enumerate drive letters.
        const DWORD drives = GetLogicalDrives();
        char name[] = { 0, ':', '\\', '\0' };
        for (int i = 'A'; (result == SDL_ENUM_CONTINUE) && (i <= 'Z'); i++) {
            if (drives & (1 << (i - 'A'))) {
                name[0] = (char) i;
                result = cb(userdata, "", name);
            }
        }
    } else {
        // you need a wildcard to enumerate through FindFirstFileEx(), but the wildcard is only checked in the
        // filename element at the end of the path string, so always tack on a "\\*" to get everything, and
        // also prevent any wildcards inserted by the app from being respected.
        char *pattern = NULL;
        int patternlen = SDL_asprintf(&pattern, "%s\\\\", path);  // we'll replace that second '\\' in the trimdown.
        if ((patternlen == -1) || (!pattern)) {
            return false;
        }

        // trim down to a single path separator at the end, in case the caller added one or more.
        patternlen--;
        while ((patternlen > 0) && ((pattern[patternlen] == '\\') || (pattern[patternlen] == '/'))) {
            pattern[patternlen--] ='\0';
        }
        if ((pattern[patternlen] != '\\') && (pattern[patternlen] != '/')) {
            patternlen++;  // the path isn't just the root directory, so the separator goes after it.
        }
        pattern[patternlen] = '\\';
        pattern[++patternlen] = '*';
        pattern[++patternlen] = '\0';

        WCHAR *wpattern = WIN_UTF8ToStringW(pattern);
        if (!wpattern) {
            SDL_free(pattern);
            return false;
        }

        pattern[--patternlen] = '\0';  // chop off the '*' so we just have the dirname with a path separator.

        WIN32_FIND_DATAW entw;
        HANDLE dir = FindFirstFileExW(wpattern, FindExInfoStandard, &entw, FindExSearchNameMatch, NULL, 0);
        SDL_free(wpattern);
        if (dir == INVALID_HANDLE_VALUE) {
            SDL_free(pattern);
            return WIN_SetError("Failed to enumerate directory");
        }

        do {
            const WCHAR *fn = entw.cFileName;

            if (fn[0] == '.') {  // ignore "." and ".."
                if ((fn[1] == '\0') || ((fn[1] == '.') && (fn[2] == '\0'))) {
                    continue;
                }
            }

            char *utf8fn = WIN_StringToUTF8W(fn);
            if (!utf8fn) {
                result = SDL_ENUM_FAILURE;
            } else {
                result = cb(userdata, pattern, utf8fn);
                SDL_free(utf8fn);
            }
        } while ((result == SDL_ENUM_CONTINUE) && (FindNextFileW(dir, &entw) != 0));

        FindClose(dir);
        SDL_free(pattern);
    }

    return (result != SDL_ENUM_FAILURE);
}

bool SDL_SYS_RemovePath(const char *path)
{
    WCHAR *wpath = WIN_UTF8ToStringW(path);
    if (!wpath) {
        return false;
    }

    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &info)) {
        SDL_free(wpath);
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            // Note that ERROR_PATH_NOT_FOUND means a parent dir is missing, and we consider that an error.
            return true;  // thing is already gone, call it a success.
        }
        return WIN_SetError("Couldn't get path's attributes");
    }

    const int isdir = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    const BOOL rc = isdir ? RemoveDirectoryW(wpath) : DeleteFileW(wpath);
    SDL_free(wpath);
    if (!rc) {
        return WIN_SetError("Couldn't remove path");
    }
    return true;
}

bool SDL_SYS_RenamePath(const char *oldpath, const char *newpath)
{
    WCHAR *woldpath = WIN_UTF8ToStringW(oldpath);
    if (!woldpath) {
        return false;
    }

    WCHAR *wnewpath = WIN_UTF8ToStringW(newpath);
    if (!wnewpath) {
        SDL_free(woldpath);
        return false;
    }

    const BOOL rc = MoveFileExW(woldpath, wnewpath, MOVEFILE_REPLACE_EXISTING);
    SDL_free(wnewpath);
    SDL_free(woldpath);
    if (!rc) {
        return WIN_SetError("Couldn't rename path");
    }
    return true;
}

bool SDL_SYS_CopyFile(const char *oldpath, const char *newpath)
{
    WCHAR *woldpath = WIN_UTF8ToStringW(oldpath);
    if (!woldpath) {
        return false;
    }

    WCHAR *wnewpath = WIN_UTF8ToStringW(newpath);
    if (!wnewpath) {
        SDL_free(woldpath);
        return false;
    }

    const BOOL rc = CopyFileExW(woldpath, wnewpath, NULL, NULL, NULL, COPY_FILE_ALLOW_DECRYPTED_DESTINATION|COPY_FILE_NO_BUFFERING);
    SDL_free(wnewpath);
    SDL_free(woldpath);
    if (!rc) {
        return WIN_SetError("Couldn't copy path");
    }
    return true;
}

bool SDL_SYS_CreateDirectory(const char *path)
{
    WCHAR *wpath = WIN_UTF8ToStringW(path);
    if (!wpath) {
        return false;
    }

    DWORD rc = CreateDirectoryW(wpath, NULL);
    if (!rc && (GetLastError() == ERROR_ALREADY_EXISTS)) {
        SDL_PathInfo info;
        if (SDL_SYS_GetPathInfo(path, &info) && (info.type == SDL_PATHTYPE_DIRECTORY)) {
            rc = 1;  // exists and is already a directory: cool.
        } else {
            SetLastError(ERROR_ALREADY_EXISTS);
        }
    }

    SDL_free(wpath);
    if (!rc) {
        return WIN_SetError("Couldn't create directory");
    }
    return true;
}

// GetFileAttributesExW() reports a symlink or junction itself, but opening one leads to what it points to.
static BOOL FollowLink(const WCHAR *wpath, WIN32_FILE_ATTRIBUTE_DATA *winstat)
{
    HANDLE file = CreateFileW(wpath, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        // Reparse points that aren't links, like the aliases of store apps, can fail with this error. They only have their own information.
        return (GetLastError() == ERROR_CANT_ACCESS_FILE);
    }

    BY_HANDLE_FILE_INFORMATION fileinfo;
    const BOOL rc = GetFileInformationByHandle(file, &fileinfo);
    if (rc) {
        winstat->dwFileAttributes = fileinfo.dwFileAttributes;
        winstat->ftCreationTime = fileinfo.ftCreationTime;
        winstat->ftLastAccessTime = fileinfo.ftLastAccessTime;
        winstat->ftLastWriteTime = fileinfo.ftLastWriteTime;
        winstat->nFileSizeHigh = fileinfo.nFileSizeHigh;
        winstat->nFileSizeLow = fileinfo.nFileSizeLow;
    }
    CloseHandle(file);
    return rc;
}

bool SDL_SYS_GetDirectoryID(const char *path, Uint64 *device, Uint64 *inode)
{
    // Without the separator, "C:" would be the current directory of that drive, but SDL_SYS_EnumerateDirectory() uses its root.
    const size_t slen = SDL_strlen(path);
    const bool need_sep = (slen > 0) && (path[slen - 1] != '\\') && (path[slen - 1] != '/');
    char *dirpath = NULL;
    if (SDL_asprintf(&dirpath, "%s%s", path, need_sep ? "\\" : "") < 0) {
        return false;
    }

    WCHAR *wpath = WIN_UTF8ToStringW(dirpath);
    SDL_free(dirpath);
    if (!wpath) {
        return false;
    }

    HANDLE dir = CreateFileW(wpath, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    SDL_free(wpath);
    if (dir == INVALID_HANDLE_VALUE) {
        return false;
    }

    BY_HANDLE_FILE_INFORMATION fileinfo;
    const BOOL rc = GetFileInformationByHandle(dir, &fileinfo);
    CloseHandle(dir);
    if (!rc) {
        return false;
    }

    // These values mean that the filesystem has no ID for the directory, or one that doesn't fit into 64 bits.
    const Uint64 index = (((Uint64) fileinfo.nFileIndexHigh) << 32) | fileinfo.nFileIndexLow;
    if ((index == 0) || (index == SDL_MAX_UINT64)) {
        return false;
    }

    *device = fileinfo.dwVolumeSerialNumber;
    *inode = index;
    return true;
}

#ifndef IO_REPARSE_TAG_SYMLINK
#define IO_REPARSE_TAG_SYMLINK 0xA000000CL
#endif
#ifndef IO_REPARSE_TAG_MOUNT_POINT
#define IO_REPARSE_TAG_MOUNT_POINT 0xA0000003L
#endif

static bool IsLinkReparsePoint(const WCHAR *wpath)
{
    HANDLE file = CreateFileW(
        wpath,
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    if (file != INVALID_HANDLE_VALUE) {
        FILE_ATTRIBUTE_TAG_INFO tag_info;
        const BOOL ok = GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag_info, sizeof(tag_info));
        CloseHandle(file);
        if (ok) {
            return (tag_info.ReparseTag == IO_REPARSE_TAG_SYMLINK) || (tag_info.ReparseTag == IO_REPARSE_TAG_MOUNT_POINT);
        }
    }

    // Fallback: query reparse tag via FindFirstFileExW (stripping trailing slashes unless drive root).
    size_t len = SDL_wcslen(wpath);
    while (len > 1 && (wpath[len - 1] == L'\\' || wpath[len - 1] == L'/')) {
        if (len == 3 && wpath[1] == L':') {
            break;
        }
        --len;
    }
    WCHAR *trimmed = (WCHAR *)SDL_malloc((len + 1) * sizeof(WCHAR));
    if (!trimmed) {
        return false;
    }
    SDL_memcpy(trimmed, wpath, len * sizeof(WCHAR));
    trimmed[len] = L'\0';

    WIN32_FIND_DATAW finddata;
    HANDLE hFind = FindFirstFileExW(trimmed, FindExInfoStandard, &finddata, FindExSearchNameMatch, NULL, 0);
    SDL_free(trimmed);
    if (hFind != INVALID_HANDLE_VALUE) {
        FindClose(hFind);
        return (finddata.dwReserved0 == IO_REPARSE_TAG_SYMLINK) || (finddata.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
    }
    return false;
}

bool SDL_SYS_GetPathInfoWithOptions(const char *path, SDL_PathInfo *info, bool follow_symlinks)
{
    WCHAR *wpath = WIN_UTF8ToStringW(path);
    if (!wpath) {
        return false;
    }

    WIN32_FILE_ATTRIBUTE_DATA winstat;
    BOOL rc = GetFileAttributesExW(wpath, GetFileExInfoStandard, &winstat);
    bool is_unfollowed_link = false;
    if (rc && (winstat.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (follow_symlinks) {
            rc = FollowLink(wpath, &winstat);
        } else {
            is_unfollowed_link = IsLinkReparsePoint(wpath);
        }
    }
    SDL_free(wpath);
    if (!rc) {
        return WIN_SetError("Can't stat");
    }

    if (is_unfollowed_link) {
        info->type = SDL_PATHTYPE_OTHER;
        info->size = ((((Uint64) winstat.nFileSizeHigh) << 32) | winstat.nFileSizeLow);
    } else if (winstat.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        info->type = SDL_PATHTYPE_DIRECTORY;
        info->size = 0;
    } else if (winstat.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE)) {
        info->type = SDL_PATHTYPE_OTHER;
        info->size = ((((Uint64) winstat.nFileSizeHigh) << 32) | winstat.nFileSizeLow);
    } else {
        info->type = SDL_PATHTYPE_FILE;
        info->size = ((((Uint64) winstat.nFileSizeHigh) << 32) | winstat.nFileSizeLow);
    }

    info->create_time = SDL_TimeFromWindows(winstat.ftCreationTime.dwLowDateTime, winstat.ftCreationTime.dwHighDateTime);
    info->modify_time = SDL_TimeFromWindows(winstat.ftLastWriteTime.dwLowDateTime, winstat.ftLastWriteTime.dwHighDateTime);
    info->access_time = SDL_TimeFromWindows(winstat.ftLastAccessTime.dwLowDateTime, winstat.ftLastAccessTime.dwHighDateTime);

    return true;
}

bool SDL_SYS_GetPathInfo(const char *path, SDL_PathInfo *info)
{
    return SDL_SYS_GetPathInfoWithOptions(path, info, true);
}

static char *WIN_FullPathFallback(const WCHAR *wpath)
{
    DWORD buflen = MAX_PATH + 1;
    WCHAR *wbuf = NULL;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (buflen > (DWORD)(SDL_MAX_SINT32 / sizeof(WCHAR) - 2)) {
            SDL_free(wbuf);
            SDL_OutOfMemory();
            return NULL;
        }
        WCHAR *newbuf = (WCHAR *)SDL_realloc(wbuf, (size_t)buflen * sizeof(WCHAR));
        if (!newbuf) {
            SDL_free(wbuf);
            return NULL;
        }
        wbuf = newbuf;

        DWORD len = GetFullPathNameW(wpath, buflen, wbuf, NULL);
        if (len == 0) {
            SDL_free(wbuf);
            WIN_SetError("Can't resolve path");
            return NULL;
        }
        if (len < buflen) {
            char *result = WIN_StringToUTF8W(wbuf);
            SDL_free(wbuf);
            return result;
        }
        buflen = len + 1;
    }

    SDL_free(wbuf);
    SDL_SetError("Path length kept changing");
    return NULL;
}

char *SDL_SYS_RealPath(const char *path)
{
    WCHAR *wpath = WIN_UTF8ToStringW(path);
    if (!wpath) {
        return NULL;
    }

    HANDLE hFile = CreateFileW(
        wpath,
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_CANT_ACCESS_FILE && GetFileAttributesW(wpath) != INVALID_FILE_ATTRIBUTES && !IsLinkReparsePoint(wpath)) {
            // Reparse points that are not links (such as store app execution aliases) cannot be opened without
            // FILE_FLAG_OPEN_REPARSE_POINT; reopen the reparse point itself so GetFinalPathNameByHandleW still
            // resolves parent junctions/symlinks and normalizes casing.
            hFile = CreateFileW(
                wpath,
                0,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                NULL,
                OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                NULL);
            if (hFile == INVALID_HANDLE_VALUE) {
                char *fallback = WIN_FullPathFallback(wpath);
                SDL_free(wpath);
                return fallback;
            }
        } else {
            SDL_free(wpath);
            SetLastError(err);
            WIN_SetError("Can't resolve path");
            return NULL;
        }
    }

    DWORD buflen = MAX_PATH + 1;
    WCHAR *wbuf = NULL;
    DWORD len = 0;
    bool ok = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (buflen > (DWORD)(SDL_MAX_SINT32 / sizeof(WCHAR) - 2)) {
            CloseHandle(hFile);
            SDL_free(wbuf);
            SDL_free(wpath);
            SDL_OutOfMemory();
            return NULL;
        }
        WCHAR *newbuf = (WCHAR *)SDL_realloc(wbuf, (size_t)buflen * sizeof(WCHAR));
        if (!newbuf) {
            CloseHandle(hFile);
            SDL_free(wbuf);
            SDL_free(wpath);
            return NULL;
        }
        wbuf = newbuf;

        len = GetFinalPathNameByHandleW(hFile, wbuf, buflen, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (len == 0) {
            const DWORD err = GetLastError();
            CloseHandle(hFile);
            SDL_free(wbuf);
            if (err == ERROR_INVALID_FUNCTION || err == ERROR_NOT_SUPPORTED || err == ERROR_PATH_NOT_FOUND) {
                char *fallback = WIN_FullPathFallback(wpath);
                SDL_free(wpath);
                return fallback;
            }
            SDL_free(wpath);
            SetLastError(err);
            WIN_SetError("Can't resolve path");
            return NULL;
        }
        if (len < buflen) {
            ok = true;
            break;
        }
        buflen = len + 1;
    }

    CloseHandle(hFile);
    SDL_free(wpath);

    if (!ok) {
        SDL_free(wbuf);
        SDL_SetError("Path length kept changing");
        return NULL;
    }

    const WCHAR *out_wpath = wbuf;
    const bool safe_end = (len > 0 && wbuf[len - 1] != L' ' && wbuf[len - 1] != L'.');
    if (safe_end && len >= 8 && (len - 6) < MAX_PATH && SDL_memcmp(wbuf, L"\\\\?\\UNC\\", 8 * sizeof(WCHAR)) == 0) {
        // Convert "\\?\UNC\server\share\..." to "\\server\share\..." when it fits in MAX_PATH.
        wbuf[6] = L'\\';
        out_wpath = wbuf + 6;
    } else if (safe_end && len >= 7 && (len - 4) < MAX_PATH &&
               SDL_memcmp(wbuf, L"\\\\?\\", 4 * sizeof(WCHAR)) == 0 &&
               ((wbuf[4] >= L'A' && wbuf[4] <= L'Z') || (wbuf[4] >= L'a' && wbuf[4] <= L'z')) &&
               wbuf[5] == L':' && wbuf[6] == L'\\') {
        // Convert "\\?\C:\..." to "C:\..." when it fits in MAX_PATH, preserving long paths and "\\?\Volume{...}\" paths.
        out_wpath = wbuf + 4;
    }

    char *result = WIN_StringToUTF8W(out_wpath);
    SDL_free(wbuf);
    return result;
}

#define SDL_TEMP_NAME_RANDOM_BYTES 16
#define SDL_TEMP_NAME_CHARS        (8 + (SDL_TEMP_NAME_RANDOM_BYTES * 2)) // "sdl-tmp-" + 32 hex chars
#define SDL_TEMP_MAX_ATTEMPTS      128

static bool WIN_GetTempDirW(WCHAR **out_dir, DWORD *out_len)
{
#ifdef SDL_PLATFORM_CYGWIN
    // Cygwin keeps its own environment. GetTempPathW can otherwise return the Windows directory.
    const char *dir = SDL_getenv("TMPDIR");
    if (!dir || !*dir) {
        dir = SDL_getenv("TMP");
    }
    if (!dir || !*dir) {
        dir = SDL_getenv("TEMP");
    }
    if (!dir || !*dir) {
        dir = "/tmp";
    }

    const ssize_t bytes = cygwin_conv_path(CCP_POSIX_TO_WIN_W, dir, NULL, 0);
    if (bytes <= 0 || bytes > SDL_MAX_UINT32) {
        return SDL_SetError("Couldn't convert Cygwin temporary directory");
    }
    WCHAR *buf = (WCHAR *)SDL_malloc((size_t)bytes + sizeof(WCHAR));
    if (!buf) {
        return false;
    }
    if (cygwin_conv_path(CCP_POSIX_TO_WIN_W, dir, buf, (size_t)bytes) < 0) {
        SDL_free(buf);
        return SDL_SetError("Couldn't convert Cygwin temporary directory");
    }
    DWORD len = (DWORD)SDL_wcslen(buf);
    if (len && buf[len - 1] != L'\\' && buf[len - 1] != L'/') {
        buf[len++] = L'\\';
        buf[len] = L'\0';
    }
    *out_dir = buf;
    *out_len = len;
    return true;
#else
    typedef DWORD(WINAPI *GetTempPath2W_t)(DWORD, LPWSTR);
    GetTempPath2W_t pGetTempPath2W = NULL;
#if defined(SDL_PLATFORM_WIN32)
    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    if (kernel32) {
        pGetTempPath2W = (GetTempPath2W_t)(void *)GetProcAddress(kernel32, "GetTempPath2W");
    }
#endif

    DWORD buflen = MAX_PATH + 1;
    WCHAR *buf = NULL;
    for (int attempt = 0; attempt < 4; ++attempt) {
        WCHAR *newbuf = (WCHAR *)SDL_realloc(buf, (size_t)(buflen + 2) * sizeof(WCHAR));
        if (!newbuf) {
            SDL_free(buf);
            return false;
        }
        buf = newbuf;

        DWORD len = pGetTempPath2W ? pGetTempPath2W(buflen, buf) : GetTempPathW(buflen, buf);
        if (len == 0) {
            SDL_free(buf);
            return WIN_SetError("Couldn't get temporary directory");
        }
        if (len < buflen) {
            if (buf[len - 1] != L'\\' && buf[len - 1] != L'/') {
                buf[len++] = L'\\';
                buf[len] = L'\0';
            }
            *out_dir = buf;
            *out_len = len;
            return true;
        }
        buflen = len + 1;
    }

    SDL_free(buf);
    return SDL_SetError("Temporary directory path length kept changing");
#endif
}

static void WIN_FillRandomBytes(Uint8 *buf, size_t len)
{
    typedef LONG(WINAPI *BCryptGenRandom_t)(void *, PUCHAR, ULONG, ULONG);
    typedef BOOLEAN(WINAPI *RtlGenRandom_t)(PVOID, ULONG);
    bool filled = false;

#if defined(SDL_PLATFORM_WIN32)
    HMODULE bcrypt = LoadLibraryExW(L"bcrypt.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (bcrypt) {
        BCryptGenRandom_t pBCryptGenRandom = (BCryptGenRandom_t)(void *)GetProcAddress(bcrypt, "BCryptGenRandom");
        if (pBCryptGenRandom && pBCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len, 0x00000002 /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */) == 0) {
            filled = true;
        }
        FreeLibrary(bcrypt);
    }

    if (!filled) {
        HMODULE advapi32 = LoadLibraryExW(L"advapi32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (advapi32) {
            RtlGenRandom_t pRtlGenRandom = (RtlGenRandom_t)(void *)GetProcAddress(advapi32, "SystemFunction036");
            if (pRtlGenRandom && pRtlGenRandom(buf, (ULONG)len)) {
                filled = true;
            }
            FreeLibrary(advapi32);
        }
    }
#endif

    if (!filled) {
        static SDL_AtomicInt s_fallback_seq;
        Uint64 state = SDL_GetPerformanceCounter() ^
                       ((Uint64)GetCurrentProcessId() << 32) ^
                       (Uint64)GetCurrentThreadId() ^
                       ((Uint64)(Uint32)SDL_AddAtomicInt(&s_fallback_seq, 1) * 0x9E3779B97F4A7C15ULL);
        for (size_t i = 0; i < len; ++i) {
            state += 0x9E3779B97F4A7C15ULL;
            Uint64 z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            buf[i] = (Uint8)(z ^ (z >> 31));
        }
    }
}

static void WIN_WriteTempLeafW(WCHAR *dst)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    Uint8 bytes[SDL_TEMP_NAME_RANDOM_BYTES];
    WIN_FillRandomBytes(bytes, sizeof(bytes));

    SDL_memcpy(dst, L"sdl-tmp-", 8 * sizeof(WCHAR));
    WCHAR *p = dst + 8;
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        *p++ = hex[(bytes[i] >> 4) & 0x0F];
        *p++ = hex[bytes[i] & 0x0F];
    }
    *p = L'\0';
}

SDL_IOStream *SDL_SYS_CreateSafeTempFile(void)
{
    WCHAR *tmpdir = NULL;
    DWORD dirlen = 0;
    if (!WIN_GetTempDirW(&tmpdir, &dirlen)) {
        return NULL;
    }

    WCHAR *path = (WCHAR *)SDL_malloc((size_t)(dirlen + SDL_TEMP_NAME_CHARS + 1) * sizeof(WCHAR));
    if (!path) {
        SDL_free(tmpdir);
        return NULL;
    }

    SDL_memcpy(path, tmpdir, (size_t)dirlen * sizeof(WCHAR));
    SDL_free(tmpdir);

    HANDLE hFile = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < SDL_TEMP_MAX_ATTEMPTS; ++attempt) {
        WIN_WriteTempLeafW(path + dirlen);
        hFile = CreateFileW(
            path,
            GENERIC_READ | GENERIC_WRITE,
            0,
            NULL,
            CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT,
            NULL);
        if (hFile != INVALID_HANDLE_VALUE) {
            break;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_EXISTS && err != ERROR_ALREADY_EXISTS) {
            SDL_free(path);
            WIN_SetError("Couldn't create temporary file");
            return NULL;
        }
    }

    SDL_free(path);
    if (hFile == INVALID_HANDLE_VALUE) {
        SDL_SetError("Couldn't create unique temporary file");
        return NULL;
    }

    return SDL_IOFromHandle(hFile, "w+b", true);
}

char *SDL_SYS_CreateTempDirectory(void)
{
    WCHAR *tmpdir = NULL;
    DWORD dirlen = 0;
    if (!WIN_GetTempDirW(&tmpdir, &dirlen)) {
        return NULL;
    }

    // Reserve space for trailing '\\' and NUL terminator.
    WCHAR *path = (WCHAR *)SDL_malloc((size_t)(dirlen + SDL_TEMP_NAME_CHARS + 2) * sizeof(WCHAR));
    if (!path) {
        SDL_free(tmpdir);
        return NULL;
    }

    SDL_memcpy(path, tmpdir, (size_t)dirlen * sizeof(WCHAR));
    SDL_free(tmpdir);

    bool created = false;
    for (int attempt = 0; attempt < SDL_TEMP_MAX_ATTEMPTS; ++attempt) {
        WIN_WriteTempLeafW(path + dirlen);
        if (CreateDirectoryW(path, NULL)) {
            created = true;
            break;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_ALREADY_EXISTS) {
            SDL_free(path);
            WIN_SetError("Couldn't create temporary directory");
            return NULL;
        }
    }

    if (!created) {
        SDL_free(path);
        SDL_SetError("Couldn't create unique temporary directory");
        return NULL;
    }

    path[dirlen + SDL_TEMP_NAME_CHARS] = L'\\';
    path[dirlen + SDL_TEMP_NAME_CHARS + 1] = L'\0';

    char *retval = WIN_StringToUTF8W(path);
    if (!retval) {
        path[dirlen + SDL_TEMP_NAME_CHARS] = L'\0';
        RemoveDirectoryW(path);
    }
    SDL_free(path);
    return retval;
}

struct SDL_MemoryMappedFile
{
    void *map_addr;
    const void *addr;
    size_t size;
};

SDL_MemoryMappedFile *SDL_SYS_MemoryMapFile(const char *file, size_t offset)
{
    WCHAR *wpath = WIN_UTF8ToStringW(file);
    if (!wpath) {
        return NULL;
    }

    HANDLE file_handle = CreateFileW(
        wpath,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL);
    SDL_free(wpath);

    if (file_handle == INVALID_HANDLE_VALUE) {
        WIN_SetError("Can't open file");
        return NULL;
    }

    if (GetFileType(file_handle) != FILE_TYPE_DISK) {
        CloseHandle(file_handle);
        SDL_SetError("Can't memory map non-regular file");
        return NULL;
    }

    LARGE_INTEGER file_size_li;
    if (!GetFileSizeEx(file_handle, &file_size_li)) {
        const DWORD err = GetLastError();
        CloseHandle(file_handle);
        SetLastError(err);
        WIN_SetError("Can't query file size");
        return NULL;
    }

    if (file_size_li.QuadPart <= 0) {
        CloseHandle(file_handle);
        SDL_SetError("Can't memory map empty file");
        return NULL;
    }

    const Uint64 file_size = (Uint64)file_size_li.QuadPart;
    if ((Uint64)offset >= file_size) {
        CloseHandle(file_handle);
        SDL_SetError("Offset out of range");
        return NULL;
    }

    SYSTEM_INFO sysinfo;
    GetSystemInfo(&sysinfo);
    const size_t granularity = (sysinfo.dwAllocationGranularity > 0) ? (size_t)sysinfo.dwAllocationGranularity : 65536;
    const size_t offset_delta = offset % granularity;
    const Uint64 aligned_offset = (Uint64)(offset - offset_delta);
    const Uint64 map_len_u64 = file_size - aligned_offset;
    if (map_len_u64 == 0 || map_len_u64 > (Uint64)SDL_SIZE_MAX) {
        CloseHandle(file_handle);
        SDL_SetError("Mapped region exceeds addressable size");
        return NULL;
    }

    const size_t map_size = (size_t)map_len_u64;
    const size_t view_size = map_size - offset_delta;

    SDL_MemoryMappedFile *mmfile = (SDL_MemoryMappedFile *)SDL_calloc(1, sizeof(*mmfile));
    if (!mmfile) {
        CloseHandle(file_handle);
        return NULL;
    }

    HANDLE map_handle = CreateFileMappingW(file_handle, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!map_handle) {
        const DWORD err = GetLastError();
        CloseHandle(file_handle);
        SDL_free(mmfile);
        SetLastError(err);
        WIN_SetError("Can't create file mapping");
        return NULL;
    }

    void *map_addr = MapViewOfFile(
        map_handle,
        FILE_MAP_READ,
        (DWORD)(aligned_offset >> 32),
        (DWORD)(aligned_offset & 0xFFFFFFFFu),
        map_size);
    const DWORD map_err = map_addr ? ERROR_SUCCESS : GetLastError();

    // Mapped views hold internal references to the section and file objects, so handles can be closed immediately.
    CloseHandle(map_handle);
    CloseHandle(file_handle);

    if (!map_addr) {
        SDL_free(mmfile);
        SetLastError(map_err);
        WIN_SetError("Can't map view of file");
        return NULL;
    }

    mmfile->map_addr = map_addr;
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
    } else if (!UnmapViewOfFile(mmfile->map_addr)) {
        WIN_SetError("Can't unmap view of file");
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

#if !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)
typedef struct WinWatchSub
{
    SDL_PathWatchCallback callback;
    void *userdata;
    char *orig_path;
    size_t orig_path_len;
    bool is_file;
    WCHAR *target_filename;
    struct WinWatchSub *next;
} WinWatchSub;

typedef struct WinWatchDir
{
    HANDLE dir_handle;
    DWORD volume_serial;
    DWORD file_index_high;
    DWORD file_index_low;
    bool has_file_id;
    WCHAR *canonical_dir;
    OVERLAPPED overlapped;
    DWORD notify_buf[16384 / sizeof(DWORD)];
    bool io_pending;
    bool closing;
    WinWatchSub *subs;
    struct WinWatchDir *next;
} WinWatchDir;

typedef struct WinWatchDispatch
{
    SDL_PathWatchCallback callback;
    void *userdata;
    char *path;
    SDL_PathWatchEventType event_type;
    bool send_sdl_event;
} WinWatchDispatch;

static SDL_InitState win_pathwatch_init;
static SDL_Mutex *win_pathwatch_lock = NULL;
static HANDLE win_pathwatch_iocp = NULL;
static SDL_Thread *win_pathwatch_thread = NULL;
static SDL_ThreadID win_pathwatch_worker_tid = 0;
static SDL_AtomicInt win_pathwatch_quit;
static SDL_AtomicInt win_pathwatch_active_calls;
static WinWatchDir *win_pathwatch_dirs = NULL;
static WinWatchDir *win_pathwatch_retiring = NULL;

static void WinFreeWatchSub(WinWatchSub *sub)
{
    if (sub) {
        SDL_free(sub->orig_path);
        SDL_free(sub->target_filename);
        SDL_free(sub);
    }
}

static void WinFreeWatchDir(WinWatchDir *dir)
{
    if (!dir) {
        return;
    }
    if (dir->dir_handle && dir->dir_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(dir->dir_handle);
        dir->dir_handle = INVALID_HANDLE_VALUE;
    }
    SDL_free(dir->canonical_dir);
    WinWatchSub *sub = dir->subs;
    while (sub) {
        WinWatchSub *next = sub->next;
        WinFreeWatchSub(sub);
        sub = next;
    }
    SDL_free(dir);
}

static void WinUnlinkDirFromList(WinWatchDir **head, WinWatchDir *target)
{
    WinWatchDir **pp = head;
    while (*pp) {
        if (*pp == target) {
            *pp = target->next;
            target->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static void WinRetireDirLocked(WinWatchDir *dir)
{
    WinUnlinkDirFromList(&win_pathwatch_dirs, dir);
    dir->closing = true;
    if (dir->io_pending) {
        dir->next = win_pathwatch_retiring;
        win_pathwatch_retiring = dir;
        if (dir->dir_handle != INVALID_HANDLE_VALUE) {
            (void)CancelIoEx(dir->dir_handle, &dir->overlapped);
        }
    } else {
        WinFreeWatchDir(dir);
    }
}

static bool WinArmDirWatchLocked(WinWatchDir *dir)
{
    SDL_zero(dir->overlapped);
    const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME |
                         FILE_NOTIFY_CHANGE_DIR_NAME |
                         FILE_NOTIFY_CHANGE_SIZE |
                         FILE_NOTIFY_CHANGE_LAST_WRITE |
                         FILE_NOTIFY_CHANGE_CREATION;
    if (!ReadDirectoryChangesW(dir->dir_handle,
                               dir->notify_buf,
                               sizeof(dir->notify_buf),
                               FALSE,
                               filter,
                               NULL,
                               &dir->overlapped,
                               NULL)) {
        return false;
    }
    dir->io_pending = true;
    return true;
}

static char *WinFormatWatchChildPath(const WinWatchSub *sub, const WCHAR *child_w, int child_chars)
{
    WCHAR *wcopy = (WCHAR *)SDL_malloc(((size_t)child_chars + 1) * sizeof(WCHAR));
    if (!wcopy) {
        return NULL;
    }
    SDL_memcpy(wcopy, child_w, (size_t)child_chars * sizeof(WCHAR));
    wcopy[child_chars] = L'\0';

    char *utf8_child = WIN_StringToUTF8W(wcopy);
    SDL_free(wcopy);
    if (!utf8_child) {
        return NULL;
    }

    const bool has_sep = (sub->orig_path_len > 0) &&
                         (sub->orig_path[sub->orig_path_len - 1] == '/' ||
                          sub->orig_path[sub->orig_path_len - 1] == '\\');
    const char *sep = "";
    if (!has_sep) {
        // Match caller's separator convention if forward slashes were used.
        sep = (SDL_strchr(sub->orig_path, '/') != NULL && SDL_strchr(sub->orig_path, '\\') == NULL) ? "/" : "\\";
    }

    char *full = NULL;
    if (SDL_asprintf(&full, "%s%s%s", sub->orig_path, sep, utf8_child) < 0) {
        full = NULL;
    }
    SDL_free(utf8_child);
    return full;
}

static bool WinAppendDispatch(WinWatchDispatch **batch, size_t *count, size_t *cap,
                              SDL_PathWatchCallback cb, void *userdata, char *path,
                              SDL_PathWatchEventType event_type, bool send_sdl_event)
{
    if (*count == *cap) {
        const size_t new_cap = (*cap == 0) ? 8 : (*cap * 2);
        WinWatchDispatch *grown = (WinWatchDispatch *)SDL_realloc(*batch, new_cap * sizeof(*grown));
        if (!grown) {
            SDL_free(path);
            return false;
        }
        *batch = grown;
        *cap = new_cap;
    }
    (*batch)[*count].callback = cb;
    (*batch)[*count].userdata = userdata;
    (*batch)[*count].path = path;
    (*batch)[*count].event_type = event_type;
    (*batch)[*count].send_sdl_event = send_sdl_event;
    ++(*count);
    return true;
}

static void WinDispatchWatchBatch(WinWatchDispatch *batch, size_t count)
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

static void WinAppendRemovedSelfLocked(WinWatchDir *dir, WinWatchDispatch **batch, size_t *batch_count, size_t *batch_cap)
{
    size_t idx = 0;
    for (WinWatchSub *s = dir->subs; s; s = s->next) {
        char *p = SDL_strdup(s->orig_path);
        if (p) {
            (void)WinAppendDispatch(batch, batch_count, batch_cap,
                                    s->callback, s->userdata, p,
                                    SDL_PATHWATCH_REMOVED_SELF, idx == 0);
            ++idx;
        }
    }
}

static int SDLCALL WinPathWatchThread(void *userdata)
{
    (void)userdata;

    for (;;) {
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        LPOVERLAPPED ov = NULL;

        BOOL ok = GetQueuedCompletionStatus(win_pathwatch_iocp, &bytes, &key, &ov, INFINITE);
        const DWORD err = ok ? ERROR_SUCCESS : GetLastError();

        if (key == 0 && ov == NULL) {
            SDL_LockMutex(win_pathwatch_lock);
            const bool done = (SDL_GetAtomicInt(&win_pathwatch_quit) != 0) &&
                              (win_pathwatch_dirs == NULL) &&
                              (win_pathwatch_retiring == NULL);
            SDL_UnlockMutex(win_pathwatch_lock);
            if (done) {
                break;
            }
            continue;
        }

        WinWatchDir *dir = (WinWatchDir *)key;
        if (!dir) {
            continue;
        }

        WinWatchDispatch *batch = NULL;
        size_t batch_count = 0;
        size_t batch_cap = 0;
        bool send_overflow_error = false;
        bool exit_now = false;

        SDL_LockMutex(win_pathwatch_lock);
        dir->io_pending = false;

        if (dir->closing || SDL_GetAtomicInt(&win_pathwatch_quit) != 0) {
            WinUnlinkDirFromList(&win_pathwatch_retiring, dir);
            WinUnlinkDirFromList(&win_pathwatch_dirs, dir);
            WinFreeWatchDir(dir);
            if (SDL_GetAtomicInt(&win_pathwatch_quit) != 0 &&
                win_pathwatch_dirs == NULL &&
                win_pathwatch_retiring == NULL) {
                exit_now = true;
            }
            SDL_UnlockMutex(win_pathwatch_lock);
            if (exit_now) {
                break;
            }
            continue;
        }

        if (!ok || bytes == 0) {
            /* On Windows IOCP, ReadDirectoryChangesW buffer overflow completes with
             * ok == TRUE and bytes == 0 (often with Internal == STATUS_NOTIFY_ENUM_DIR),
             * or with !ok and err == ERROR_NOTIFY_ENUM_DIR. Directory deletion also
             * completes with bytes == 0 / ERROR_ACCESS_DENIED, but re-arming immediately
             * fails with ERROR_ACCESS_DENIED (STATUS_DELETE_PENDING). */
            const bool overflow_candidate = (!ok && err == ERROR_NOTIFY_ENUM_DIR) || (ok && bytes == 0);
            if (overflow_candidate && dir->subs && WinArmDirWatchLocked(dir)) {
                send_overflow_error = true;
            } else {
                // Watched directory itself was removed or became inaccessible.
                WinAppendRemovedSelfLocked(dir, &batch, &batch_count, &batch_cap);
                WinRetireDirLocked(dir);
            }
            SDL_UnlockMutex(win_pathwatch_lock);
            if (send_overflow_error) {
                SDL_SendPathWatchEvent(SDL_EVENT_PATH_WATCH_ERROR, NULL);
            }
            if (batch) {
                WinDispatchWatchBatch(batch, batch_count);
            }
            continue;
        }

        const Uint8 *base = (const Uint8 *)dir->notify_buf;
        const size_t total = (bytes <= sizeof(dir->notify_buf)) ? (size_t)bytes : sizeof(dir->notify_buf);
        size_t offset = 0;

        while (offset + offsetof(FILE_NOTIFY_INFORMATION, FileName) <= total) {
            const FILE_NOTIFY_INFORMATION *fni = (const FILE_NOTIFY_INFORMATION *)(base + offset);
            const size_t header_sz = offsetof(FILE_NOTIFY_INFORMATION, FileName);
            const size_t max_name_bytes = total - offset - header_sz;
            if (fni->FileNameLength > max_name_bytes || (fni->FileNameLength & 1u) != 0) {
                break;
            }
            const int name_chars = (int)(fni->FileNameLength / sizeof(WCHAR));

            int dir_event = -1;
            if (fni->Action == FILE_ACTION_ADDED || fni->Action == FILE_ACTION_RENAMED_NEW_NAME) {
                dir_event = (int)SDL_PATHWATCH_CREATED;
            } else if (fni->Action == FILE_ACTION_REMOVED || fni->Action == FILE_ACTION_RENAMED_OLD_NAME) {
                dir_event = (int)SDL_PATHWATCH_REMOVED;
            } else if (fni->Action == FILE_ACTION_MODIFIED) {
                dir_event = (int)SDL_PATHWATCH_MODIFIED;
            }

            if (dir_event >= 0 && name_chars > 0) {
                bool dir_event_sent = false;
                bool file_event_sent = false;
                WinWatchSub **pp = &dir->subs;
                while (*pp) {
                    WinWatchSub *s = *pp;
                    if (!s->is_file) {
                        char *full = WinFormatWatchChildPath(s, fni->FileName, name_chars);
                        if (full) {
                            (void)WinAppendDispatch(&batch, &batch_count, &batch_cap,
                                                    s->callback, s->userdata, full,
                                                    (SDL_PathWatchEventType)dir_event, !dir_event_sent);
                            dir_event_sent = true;
                        }
                        pp = &s->next;
                    } else if (s->target_filename &&
                               CompareStringOrdinal(fni->FileName, name_chars, s->target_filename, -1, TRUE) == CSTR_EQUAL) {
                        int file_ev = -1;
                        bool remove_sub = false;
                        if (fni->Action == FILE_ACTION_REMOVED || fni->Action == FILE_ACTION_RENAMED_OLD_NAME) {
                            file_ev = (int)SDL_PATHWATCH_REMOVED_SELF;
                            remove_sub = true;
                        } else if (fni->Action == FILE_ACTION_MODIFIED) {
                            file_ev = (int)SDL_PATHWATCH_MODIFIED;
                        }
                        if (file_ev >= 0) {
                            char *p = SDL_strdup(s->orig_path);
                            if (p) {
                                (void)WinAppendDispatch(&batch, &batch_count, &batch_cap,
                                                        s->callback, s->userdata, p,
                                                        (SDL_PathWatchEventType)file_ev, !file_event_sent);
                                file_event_sent = true;
                            }
                        }
                        if (remove_sub) {
                            *pp = s->next;
                            WinFreeWatchSub(s);
                            continue;
                        }
                        pp = &s->next;
                    } else {
                        pp = &s->next;
                    }
                }
            }

            if (fni->NextEntryOffset == 0) {
                break;
            }
            if ((size_t)fni->NextEntryOffset > total - offset) {
                break;
            }
            offset += (size_t)fni->NextEntryOffset;
        }

        if (!dir->subs) {
            WinRetireDirLocked(dir);
        } else if (!WinArmDirWatchLocked(dir)) {
            WinAppendRemovedSelfLocked(dir, &batch, &batch_count, &batch_cap);
            WinRetireDirLocked(dir);
        }

        SDL_UnlockMutex(win_pathwatch_lock);

        if (batch) {
            WinDispatchWatchBatch(batch, batch_count);
        }
    }

    SDL_FreeTemporaryMemory();
    return 0;
}

static bool WinEnsurePathWatchInit(void)
{
    for (;;) {
        const int st = SDL_GetAtomicInt(&win_pathwatch_init.status);
        if (st == SDL_INIT_STATUS_INITIALIZED) {
            return (win_pathwatch_lock != NULL && win_pathwatch_iocp != NULL);
        }
        if (st == SDL_INIT_STATUS_UNINITIALIZING) {
            /* If a path watch callback invokes SDL_AddPathWatch() while SDL_Quit() is
             * joining the worker thread, spinning in SDL_ShouldInit() would deadlock. */
            if (SDL_GetCurrentThreadID() == win_pathwatch_worker_tid) {
                return SDL_SetError("Path watch subsystem is shutting down");
            }
            SDL_Delay(1);
            continue;
        }
        if (SDL_CompareAndSwapAtomicInt(&win_pathwatch_init.status,
                                        SDL_INIT_STATUS_UNINITIALIZED,
                                        SDL_INIT_STATUS_INITIALIZING)) {
            win_pathwatch_init.thread = SDL_GetCurrentThreadID();
            break;
        }
        SDL_Delay(1);
    }

    bool ok = false;
    win_pathwatch_iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
    if (!win_pathwatch_iocp) {
        WIN_SetError("Could not create path watch I/O completion port");
        goto done;
    }

    win_pathwatch_lock = SDL_CreateMutex();
    if (!win_pathwatch_lock) {
        goto done;
    }

    SDL_SetAtomicInt(&win_pathwatch_quit, 0);
    win_pathwatch_thread = SDL_CreateThread(WinPathWatchThread, "SDL_PathWatch", NULL);
    if (!win_pathwatch_thread) {
        goto done;
    }
    win_pathwatch_worker_tid = SDL_GetThreadID(win_pathwatch_thread);

    ok = true;

done:
    if (!ok) {
        win_pathwatch_worker_tid = 0;
        if (win_pathwatch_lock) {
            SDL_DestroyMutex(win_pathwatch_lock);
            win_pathwatch_lock = NULL;
        }
        if (win_pathwatch_iocp) {
            CloseHandle(win_pathwatch_iocp);
            win_pathwatch_iocp = NULL;
        }
    }
    SDL_SetInitialized(&win_pathwatch_init, ok);
    return ok;
}

static bool WinResolveWatchTarget(const char *path, bool *out_is_file, WCHAR **out_dir_w, WCHAR **out_file_w)
{
    *out_is_file = false;
    *out_dir_w = NULL;
    *out_file_w = NULL;

    WCHAR *wpath = WIN_UTF8ToStringW(path);
    if (!wpath) {
        return false;
    }

    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &attr)) {
        SDL_free(wpath);
        return WIN_SetError("Path does not exist");
    }

    DWORD needed = GetFullPathNameW(wpath, 0, NULL, NULL);
    if (needed == 0) {
        SDL_free(wpath);
        return WIN_SetError("GetFullPathNameW failed");
    }

    WCHAR *full_w = (WCHAR *)SDL_malloc(((size_t)needed + 1) * sizeof(WCHAR));
    if (!full_w) {
        SDL_free(wpath);
        return false;
    }
    DWORD got = GetFullPathNameW(wpath, needed + 1, full_w, NULL);
    SDL_free(wpath);
    if (got == 0 || got > needed) {
        SDL_free(full_w);
        return WIN_SetError("GetFullPathNameW failed");
    }

    if (attr.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        *out_is_file = false;
        *out_dir_w = full_w;
        return true;
    }

    // Regular file: split into parent directory and leaf filename.
    WCHAR *last_sep = NULL;
    for (WCHAR *p = full_w; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            last_sep = p;
        }
    }
    if (!last_sep || last_sep[1] == L'\0') {
        SDL_free(full_w);
        return SDL_SetError("Cannot resolve parent directory for watched file");
    }

    const size_t name_chars = SDL_wcslen(last_sep + 1);
    WCHAR *file_w = (WCHAR *)SDL_malloc((name_chars + 1) * sizeof(WCHAR));
    if (!file_w) {
        SDL_free(full_w);
        return false;
    }
    SDL_memcpy(file_w, last_sep + 1, (name_chars + 1) * sizeof(WCHAR));

    // Keep trailing separator for drive roots (e.g. "C:\").
    const size_t dir_chars = (size_t)(last_sep - full_w);
    const size_t keep_chars = (dir_chars <= 2 && full_w[1] == L':') ? (dir_chars + 1) : dir_chars;
    full_w[keep_chars] = L'\0';

    *out_is_file = true;
    *out_dir_w = full_w;
    *out_file_w = file_w;
    return true;
}
#endif // !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)

bool SDL_SYS_AddPathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata)
{
#if !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)
    bool is_file = false;
    WCHAR *watch_dir_w = NULL;
    WCHAR *target_file_w = NULL;

    if (!WinResolveWatchTarget(path, &is_file, &watch_dir_w, &target_file_w)) {
        return false;
    }

    if (!WinEnsurePathWatchInit()) {
        SDL_free(watch_dir_w);
        SDL_free(target_file_w);
        return false;
    }

    HANDLE dir_handle = CreateFileW(watch_dir_w,
                                    FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL,
                                    OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                                    NULL);
    if (dir_handle == INVALID_HANDLE_VALUE) {
        SDL_free(watch_dir_w);
        SDL_free(target_file_w);
        return WIN_SetError("Could not open directory for watching");
    }

    BY_HANDLE_FILE_INFORMATION fi;
    const bool has_fi = (GetFileInformationByHandle(dir_handle, &fi) != 0);

    WinWatchSub *sub = (WinWatchSub *)SDL_calloc(1, sizeof(*sub));
    if (!sub) {
        CloseHandle(dir_handle);
        SDL_free(watch_dir_w);
        SDL_free(target_file_w);
        return false;
    }
    sub->orig_path = SDL_strdup(path);
    if (!sub->orig_path) {
        WinFreeWatchSub(sub);
        CloseHandle(dir_handle);
        SDL_free(watch_dir_w);
        SDL_free(target_file_w);
        return false;
    }
    sub->orig_path_len = SDL_strlen(path);
    sub->callback = cb;
    sub->userdata = userdata;
    sub->is_file = is_file;
    sub->target_filename = target_file_w;
    target_file_w = NULL;

    SDL_AddAtomicInt(&win_pathwatch_active_calls, 1);
    if (SDL_GetAtomicInt(&win_pathwatch_quit) != 0 ||
        SDL_GetAtomicInt(&win_pathwatch_init.status) != SDL_INIT_STATUS_INITIALIZED ||
        !win_pathwatch_lock) {
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        WinFreeWatchSub(sub);
        CloseHandle(dir_handle);
        SDL_free(watch_dir_w);
        return SDL_SetError("Path watch subsystem is shutting down");
    }

    SDL_LockMutex(win_pathwatch_lock);
    if (SDL_GetAtomicInt(&win_pathwatch_quit) != 0) {
        SDL_UnlockMutex(win_pathwatch_lock);
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        WinFreeWatchSub(sub);
        CloseHandle(dir_handle);
        SDL_free(watch_dir_w);
        return SDL_SetError("Path watch subsystem is shutting down");
    }

    for (WinWatchDir *existing = win_pathwatch_dirs; existing; existing = existing->next) {
        if (existing->closing) {
            continue;
        }
        bool match = false;
        if (has_fi && existing->has_file_id) {
            match = (existing->volume_serial == fi.dwVolumeSerialNumber) &&
                    (existing->file_index_high == fi.nFileIndexHigh) &&
                    (existing->file_index_low == fi.nFileIndexLow);
        } else if (existing->canonical_dir) {
            match = (CompareStringOrdinal(existing->canonical_dir, -1, watch_dir_w, -1, TRUE) == CSTR_EQUAL);
        }
        if (match) {
            sub->next = existing->subs;
            existing->subs = sub;
            SDL_UnlockMutex(win_pathwatch_lock);
            SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
            CloseHandle(dir_handle);
            SDL_free(watch_dir_w);
            return true;
        }
    }

    WinWatchDir *dir = (WinWatchDir *)SDL_calloc(1, sizeof(*dir));
    if (!dir) {
        SDL_UnlockMutex(win_pathwatch_lock);
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        WinFreeWatchSub(sub);
        CloseHandle(dir_handle);
        SDL_free(watch_dir_w);
        return false;
    }
    dir->dir_handle = dir_handle;
    dir->has_file_id = has_fi;
    if (has_fi) {
        dir->volume_serial = fi.dwVolumeSerialNumber;
        dir->file_index_high = fi.nFileIndexHigh;
        dir->file_index_low = fi.nFileIndexLow;
    }
    dir->canonical_dir = watch_dir_w;
    dir->subs = sub;

    if (!CreateIoCompletionPort(dir->dir_handle, win_pathwatch_iocp, (ULONG_PTR)dir, 0)) {
        SDL_UnlockMutex(win_pathwatch_lock);
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        WinFreeWatchDir(dir);
        return WIN_SetError("Could not associate directory handle with completion port");
    }

    if (!WinArmDirWatchLocked(dir)) {
        const DWORD arm_err = GetLastError();
        SDL_UnlockMutex(win_pathwatch_lock);
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        WinFreeWatchDir(dir);
        SetLastError(arm_err);
        return WIN_SetError("ReadDirectoryChangesW failed");
    }

    dir->next = win_pathwatch_dirs;
    win_pathwatch_dirs = dir;

    SDL_UnlockMutex(win_pathwatch_lock);
    SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
    return true;
#else
    (void)path;
    (void)cb;
    (void)userdata;
    return SDL_Unsupported();
#endif
}

void SDL_SYS_RemovePathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata)
{
#if !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)
    SDL_AddAtomicInt(&win_pathwatch_active_calls, 1);
    if (SDL_GetAtomicInt(&win_pathwatch_quit) != 0 ||
        SDL_GetAtomicInt(&win_pathwatch_init.status) != SDL_INIT_STATUS_INITIALIZED ||
        !win_pathwatch_lock) {
        SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
        return;
    }

    const size_t slen = SDL_strlen(path);

    SDL_LockMutex(win_pathwatch_lock);
    if (SDL_GetAtomicInt(&win_pathwatch_quit) == 0) {
        for (WinWatchDir *dir = win_pathwatch_dirs; dir; dir = dir->next) {
            WinWatchSub **pp = &dir->subs;
            while (*pp) {
                WinWatchSub *s = *pp;
                if (s->callback == cb &&
                    s->userdata == userdata &&
                    s->orig_path_len == slen &&
                    SDL_strcmp(s->orig_path, path) == 0) {
                    *pp = s->next;
                    WinFreeWatchSub(s);
                    if (!dir->subs) {
                        WinRetireDirLocked(dir);
                    }
                    SDL_UnlockMutex(win_pathwatch_lock);
                    SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
                    return;
                }
                pp = &s->next;
            }
        }
    }
    SDL_UnlockMutex(win_pathwatch_lock);
    SDL_AddAtomicInt(&win_pathwatch_active_calls, -1);
#else
    (void)path;
    (void)cb;
    (void)userdata;
#endif
}

void SDL_SYS_QuitPathWatch(void)
{
#if !defined(SDL_PLATFORM_XBOXONE) && !defined(SDL_PLATFORM_XBOXSERIES)
    if (!SDL_ShouldQuit(&win_pathwatch_init)) {
        return;
    }

    SDL_SetAtomicInt(&win_pathwatch_quit, 1);

    SDL_LockMutex(win_pathwatch_lock);
    while (win_pathwatch_dirs) {
        WinRetireDirLocked(win_pathwatch_dirs);
    }
    (void)PostQueuedCompletionStatus(win_pathwatch_iocp, 0, 0, NULL);
    SDL_UnlockMutex(win_pathwatch_lock);

    if (win_pathwatch_thread) {
        SDL_WaitThread(win_pathwatch_thread, NULL);
        win_pathwatch_thread = NULL;
    }

    while (SDL_GetAtomicInt(&win_pathwatch_active_calls) > 0) {
        SDL_Delay(1);
    }
    win_pathwatch_worker_tid = 0;

    if (win_pathwatch_iocp) {
        CloseHandle(win_pathwatch_iocp);
        win_pathwatch_iocp = NULL;
    }
    if (win_pathwatch_lock) {
        SDL_DestroyMutex(win_pathwatch_lock);
        win_pathwatch_lock = NULL;
    }

    SDL_SetInitialized(&win_pathwatch_init, false);
#endif
}

#endif // SDL_FSOPS_WINDOWS

