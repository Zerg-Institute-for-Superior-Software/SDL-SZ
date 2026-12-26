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
#include "../../io/SDL_iostream_c.h"
#include "../SDL_sysfilesystem.h"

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

#endif // SDL_FSOPS_WINDOWS

