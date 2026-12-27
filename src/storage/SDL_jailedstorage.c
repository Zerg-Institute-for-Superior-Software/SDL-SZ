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
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"
#include "SDL_sysstorage.h"
#include "../core/SDL_sandbox_c.h"

#if defined(SDL_PLATFORM_WINDOWS)
#include "../core/windows/SDL_windows.h"
#elif defined(SDL_PLATFORM_UNIX) || defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_EMSCRIPTEN)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
// Some Unix-like targets lack the descriptor-relative operations needed for confinement.
#if defined(O_DIRECTORY) && defined(O_NOFOLLOW) && defined(O_CLOEXEC) && defined(AT_SYMLINK_NOFOLLOW) && defined(AT_REMOVEDIR)
#define SDL_JAILED_STORAGE_POSIX 1
#endif
#if defined(SDL_PLATFORM_LINUX)
#include <sys/syscall.h>
#endif
#endif

#define JAILED_DEFAULT_MAX_DEPTH  32u
#define JAILED_HARD_MAX_DEPTH     128u
#define JAILED_MAX_COMPONENT_LEN  255u

typedef struct JailedPathComponents
{
    char *storage_buf;
    const char *parts[JAILED_HARD_MAX_DEPTH];
    Uint32 count;
} JailedPathComponents;

typedef struct JailedStorageData
{
    SDL_Mutex *lock;
    SDL_JailedStorageConfig config;
    SDL_JailedStorageStats stats;
    char *canonical_root;

#if defined(SDL_PLATFORM_WINDOWS)
    HANDLE root_handle;
    WCHAR *win_root_final;
    size_t win_root_final_len;
#elif defined(SDL_JAILED_STORAGE_POSIX)
    int root_fd;
    bool openat2_unsupported;
#endif
} JailedStorageData;

/* ============================================================================
 * Strict Path Sanitization & Escape Detection (Cross-Platform)
 * ============================================================================ */

#if defined(SDL_PLATFORM_WINDOWS) || defined(SDL_JAILED_STORAGE_POSIX)
static bool Jailed_IsWindowsReservedName(const char *comp, size_t len)
{
    /* Strip optional trailing extension (e.g. "CON.txt", "nul.dat", "CON .txt") */
    size_t base_len = len;
    for (size_t i = 0; i < len; ++i) {
        if (comp[i] == '.') {
            base_len = i;
            break;
        }
    }
    while (base_len > 0 && comp[base_len - 1u] == ' ') {
        --base_len;
    }
    if (base_len == 3u) {
        if (SDL_strncasecmp(comp, "CON", 3) == 0 ||
            SDL_strncasecmp(comp, "PRN", 3) == 0 ||
            SDL_strncasecmp(comp, "AUX", 3) == 0 ||
            SDL_strncasecmp(comp, "NUL", 3) == 0) {
            return true;
        }
    } else if (base_len == 4u) {
        if ((SDL_strncasecmp(comp, "COM", 3) == 0 || SDL_strncasecmp(comp, "LPT", 3) == 0) &&
            comp[3] >= '0' && comp[3] <= '9') {
            return true;
        }
    } else if (base_len == 6u) {
        if (SDL_strncasecmp(comp, "CONIN$", 6) == 0) {
            return true;
        }
    } else if (base_len == 7u) {
        if (SDL_strncasecmp(comp, "CONOUT$", 7) == 0) {
            return true;
        }
    }
    return false;
}

static bool Jailed_ValidateComponent(const char *comp, size_t len)
{
    if (len == 0 || len > JAILED_MAX_COMPONENT_LEN) {
        return false;
    }
    if ((len == 1u && comp[0] == '.') ||
        (len == 2u && comp[0] == '.' && comp[1] == '.')) {
        return false;
    }
    /* Windows strips trailing dots and spaces, which can bypass extension/name checks */
    if (comp[len - 1u] == '.' || comp[len - 1u] == ' ') {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)comp[i];
        if (c < 0x20u || c == 0x7Fu) {
            return false; /* Control chars */
        }
        if (c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            return false; /* Backslash, NTFS ADS/drive letter, wildcards */
        }
    }
    if (Jailed_IsWindowsReservedName(comp, len)) {
        return false;
    }
    return true;
}

static void Jailed_FreeComponents(JailedPathComponents *out)
{
    SDL_free(out->storage_buf);
    out->storage_buf = NULL;
    out->count = 0;
}

static bool Jailed_ParsePath(
    JailedStorageData *jail,
    const char *rel_path,
    bool allow_empty,
    JailedPathComponents *out)
{
    SDL_zerop(out);

    if (!rel_path) {
        jail->stats.escape_attempts_blocked++;
        return SDL_InvalidParamError("path");
    }

    if (SDL_strchr(rel_path, '\\') != NULL || SDL_strchr(rel_path, ':') != NULL) {
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked disallowed path separator or colon");
    }

    /* Skip leading '/' (already trimmed by SDL_Storage, defensive) */
    while (*rel_path == '/') {
        ++rel_path;
    }

    if (*rel_path == '\0') {
        if (!allow_empty) {
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage requires a non-empty relative path");
        }
        return true;
    }

    char *copy = SDL_strdup(rel_path);
    if (!copy) {
        return false;
    }
    out->storage_buf = copy;

    Uint32 max_depth = jail->config.max_path_depth;
    char *p = copy;
    while (*p != '\0') {
        while (*p == '/') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        char *start = p;
        while (*p != '\0' && *p != '/') {
            ++p;
        }
        size_t len = (size_t)(p - start);
        if (*p == '/') {
            *p++ = '\0';
        }

        if (!Jailed_ValidateComponent(start, len)) {
            jail->stats.escape_attempts_blocked++;
            Jailed_FreeComponents(out);
            return SDL_SetError("Jailed storage blocked unsafe path component");
        }
        if (out->count >= max_depth || out->count >= JAILED_HARD_MAX_DEPTH) {
            jail->stats.escape_attempts_blocked++;
            Jailed_FreeComponents(out);
            return SDL_SetError("Jailed storage path exceeds maximum nesting depth (%u)", max_depth);
        }
        out->parts[out->count++] = start;
    }

    if (out->count == 0 && !allow_empty) {
        jail->stats.escape_attempts_blocked++;
        Jailed_FreeComponents(out);
        return SDL_SetError("Jailed storage requires a non-empty relative path");
    }

    return true;
}

#endif // SDL_PLATFORM_WINDOWS || SDL_JAILED_STORAGE_POSIX

static bool Jailed_RequireCap(JailedStorageData *jail, SDL_StorageCapabilityFlags required)
{
    if ((jail->config.capabilities & required) != required) {
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage operation denied by capability policy");
    }
    return true;
}

/* ============================================================================
 * Windows Implementation (Handle-Anchored Reparse-Point & FinalPath Confinement)
 * ============================================================================ */

#if defined(SDL_PLATFORM_WINDOWS)

static size_t JailedWin_WcsLen(const WCHAR *s)
{
    size_t n = 0;
    while (s[n] != 0) {
        ++n;
    }
    return n;
}

static WCHAR JailedWin_ToLower(WCHAR c)
{
    if (c >= L'A' && c <= L'Z') {
        return (WCHAR)(c + (L'a' - L'A'));
    }
    return c;
}

static bool JailedWin_IsInsideRoot(const WCHAR *root, size_t root_len, const WCHAR *candidate, bool allow_exact_root)
{
    size_t cand_len = JailedWin_WcsLen(candidate);
    if (cand_len < root_len) {
        return false;
    }
    for (size_t i = 0; i < root_len; ++i) {
        if (JailedWin_ToLower(root[i]) != JailedWin_ToLower(candidate[i])) {
            return false;
        }
    }
    if (cand_len == root_len) {
        return allow_exact_root;
    }
    if (root_len > 0 && root[root_len - 1u] == L'\\') {
        return true;
    }
    return (candidate[root_len] == L'\\');
}

static WCHAR *JailedWin_GetFinalPath(HANDLE h)
{
    DWORD needed = GetFinalPathNameByHandleW(h, NULL, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (needed == 0) {
        return NULL;
    }
    WCHAR *buf = (WCHAR *)SDL_calloc((size_t)needed + 1u, sizeof(WCHAR));
    if (!buf) {
        return NULL;
    }
    DWORD got = GetFinalPathNameByHandleW(h, buf, needed + 1u, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (got == 0 || got > needed) {
        SDL_free(buf);
        return NULL;
    }
    while (got > 1u && buf[got - 1u] == L'\\' && buf[got - 2u] != L':') {
        buf[--got] = 0;
    }
    return buf;
}

static bool JailedWin_VerifyHandleConfined(
    JailedStorageData *jail,
    HANDLE h,
    bool allow_exact_root,
    bool require_dir,
    bool require_regular_file,
    BY_HANDLE_FILE_INFORMATION *out_info)
{
    BY_HANDLE_FILE_INFORMATION bhfi;
    SDL_zero(bhfi);
    if (!GetFileInformationByHandle(h, &bhfi)) {
        return WIN_SetError("GetFileInformationByHandle failed");
    }

    if ((bhfi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked symlink or NTFS junction/reparse point");
    }

    bool is_dir = ((bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    if (require_dir && !is_dir) {
        return SDL_SetError("Jailed storage expected directory component");
    }
    if (require_regular_file && is_dir) {
        return SDL_SetError("Jailed storage expected regular file, found directory");
    }

    if (require_regular_file &&
        (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
        bhfi.nNumberOfLinks > 1u) {
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked hardlinked file (nNumberOfLinks=%lu)",
                            (unsigned long)bhfi.nNumberOfLinks);
    }

    WCHAR *final_path = JailedWin_GetFinalPath(h);
    if (!final_path) {
        jail->stats.escape_attempts_blocked++;
        return WIN_SetError("Jailed storage failed to resolve canonical handle path");
    }

    bool inside = JailedWin_IsInsideRoot(jail->win_root_final, jail->win_root_final_len, final_path, allow_exact_root);
    SDL_free(final_path);
    if (!inside) {
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked path escape outside root directory");
    }

    if (out_info) {
        *out_info = bhfi;
    }
    return true;
}

static WCHAR *JailedWin_BuildJoinedWPath(
    const WCHAR *root,
    size_t root_len,
    const char *const *parts,
    Uint32 count)
{
    /* Compute UTF-16 lengths safely */
    WCHAR *wparts[JAILED_HARD_MAX_DEPTH];
    size_t wlens[JAILED_HARD_MAX_DEPTH];
    const bool root_has_sep = (root_len > 0 && root[root_len - 1u] == L'\\');
    size_t total = root_len;

    for (Uint32 i = 0; i < count; ++i) {
        wparts[i] = WIN_UTF8ToStringW(parts[i]);
        if (!wparts[i]) {
            for (Uint32 k = 0; k < i; ++k) {
                SDL_free(wparts[k]);
            }
            return NULL;
        }
        wlens[i] = JailedWin_WcsLen(wparts[i]);
        total += ((i > 0 || !root_has_sep) ? 1u : 0u) + wlens[i];
    }

    WCHAR *out = (WCHAR *)SDL_calloc(total + 1u, sizeof(WCHAR));
    if (!out) {
        for (Uint32 i = 0; i < count; ++i) {
            SDL_free(wparts[i]);
        }
        return NULL;
    }

    size_t pos = 0;
    SDL_memcpy(out, root, root_len * sizeof(WCHAR));
    pos += root_len;

    for (Uint32 i = 0; i < count; ++i) {
        if (i > 0 || !root_has_sep) {
            out[pos++] = L'\\';
        }
        SDL_memcpy(out + pos, wparts[i], wlens[i] * sizeof(WCHAR));
        pos += wlens[i];
        SDL_free(wparts[i]);
    }
    out[pos] = 0;
    return out;
}

static bool JailedWin_VerifyParentDirs(
    JailedStorageData *jail,
    const JailedPathComponents *comps,
    Uint32 dir_count)
{
    for (Uint32 i = 0; i < dir_count; ++i) {
        WCHAR *wdir = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps->parts, i + 1u);
        if (!wdir) {
            return false;
        }
        HANDLE h = CreateFileW(
            wdir,
            FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
            NULL);
        SDL_free(wdir);
        if (h == INVALID_HANDLE_VALUE) {
            return WIN_SetError("Jailed storage failed to open parent directory");
        }
        bool ok = JailedWin_VerifyHandleConfined(jail, h, false, true, false, NULL);
        CloseHandle(h);
        if (!ok) {
            return false;
        }
    }
    return true;
}

static void JailedWin_ScanInitialQuota(JailedStorageData *jail, const WCHAR *dir_path, Uint32 depth)
{
    if (depth > jail->config.max_path_depth) {
        return;
    }

    size_t dir_len = JailedWin_WcsLen(dir_path);
    const bool has_sep = (dir_len > 0 && dir_path[dir_len - 1u] == L'\\');
    WCHAR *pattern = (WCHAR *)SDL_calloc(dir_len + (has_sep ? 2u : 3u), sizeof(WCHAR));
    if (!pattern) {
        return;
    }
    SDL_memcpy(pattern, dir_path, dir_len * sizeof(WCHAR));
    size_t pat_pos = dir_len;
    if (!has_sep) {
        pattern[pat_pos++] = L'\\';
    }
    pattern[pat_pos++] = L'*';
    pattern[pat_pos] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    SDL_free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }

    do {
        if ((fd.cFileName[0] == L'.' && fd.cFileName[1] == 0) ||
            (fd.cFileName[0] == L'.' && fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)) {
            continue;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            /* Never follow symlinks or NTFS junctions during quota scan */
            continue;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            size_t name_len = JailedWin_WcsLen(fd.cFileName);
            WCHAR *sub = (WCHAR *)SDL_calloc(dir_len + (has_sep ? 0u : 1u) + name_len + 1u, sizeof(WCHAR));
            if (sub) {
                SDL_memcpy(sub, dir_path, dir_len * sizeof(WCHAR));
                size_t sub_pos = dir_len;
                if (!has_sep) {
                    sub[sub_pos++] = L'\\';
                }
                SDL_memcpy(sub + sub_pos, fd.cFileName, (name_len + 1u) * sizeof(WCHAR));
                JailedWin_ScanInitialQuota(jail, sub, depth + 1u);
                SDL_free(sub);
            }
        } else {
            Uint64 fsz = (((Uint64)fd.nFileSizeHigh) << 32) | (Uint64)fd.nFileSizeLow;
            if (jail->stats.bytes_used > SDL_MAX_UINT64 - fsz) {
                jail->stats.bytes_used = SDL_MAX_UINT64;
            } else {
                jail->stats.bytes_used += fsz;
            }
            jail->stats.file_count++;
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
}

static Uint64 JailedWin_FileTimeToSDLTime(const FILETIME *ft)
{
    ULARGE_INTEGER uli;
    uli.LowPart = ft->dwLowDateTime;
    uli.HighPart = ft->dwHighDateTime;
    /* 100ns ticks since 1601-01-01 -> Unix epoch ns */
    const Uint64 epoch_diff_100ns = 116444736000000000ULL;
    if (uli.QuadPart <= epoch_diff_100ns) {
        return 0;
    }
    const Uint64 delta_100ns = uli.QuadPart - epoch_diff_100ns;
    if (delta_100ns > ((Uint64)SDL_MAX_SINT64 / 100ULL)) {
        return (Uint64)SDL_MAX_SINT64;
    }
    return delta_100ns * 100ULL;
}

static bool JailedWin_DeleteByHandle(HANDLE h)
{
    FILE_DISPOSITION_INFO fdi;
    fdi.DeleteFile = TRUE;
    return SetFileInformationByHandle(h, FileDispositionInfo, &fdi, sizeof(fdi)) != FALSE;
}

static bool JailedWin_Info(JailedStorageData *jail, const char *path, SDL_PathInfo *info)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_READ)) {
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, true, &comps)) {
        return false;
    }

    if (comps.count == 0) {
        BY_HANDLE_FILE_INFORMATION bhfi;
        bool ok = JailedWin_VerifyHandleConfined(jail, jail->root_handle, true, true, false, &bhfi);
        Jailed_FreeComponents(&comps);
        if (!ok) {
            return false;
        }
        info->type = SDL_PATHTYPE_DIRECTORY;
        info->size = 0;
        info->create_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftCreationTime);
        info->modify_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftLastWriteTime);
        info->access_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftLastAccessTime);
        return true;
    }

    if (!JailedWin_VerifyParentDirs(jail, &comps, comps.count - 1u)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wfull = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    Jailed_FreeComponents(&comps);
    if (!wfull) {
        return false;
    }

    HANDLE h = CreateFileW(
        wfull,
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    SDL_free(wfull);
    if (h == INVALID_HANDLE_VALUE) {
        return WIN_SetError("Path not found in jailed storage");
    }

    BY_HANDLE_FILE_INFORMATION bhfi;
    bool ok = JailedWin_VerifyHandleConfined(jail, h, false, false, false, &bhfi);
    CloseHandle(h);
    if (!ok) {
        return false;
    }

    bool is_dir = ((bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    if (!is_dir &&
        (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
        bhfi.nNumberOfLinks > 1u) {
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked hardlinked file");
    }

    info->type = is_dir ? SDL_PATHTYPE_DIRECTORY : SDL_PATHTYPE_FILE;
    info->size = is_dir ? 0u : ((((Uint64)bhfi.nFileSizeHigh) << 32) | (Uint64)bhfi.nFileSizeLow);
    info->create_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftCreationTime);
    info->modify_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftLastWriteTime);
    info->access_time = (SDL_Time)JailedWin_FileTimeToSDLTime(&bhfi.ftLastAccessTime);
    return true;
}

static bool JailedWin_ReadFile(JailedStorageData *jail, const char *path, void *destination, Uint64 length, bool check_budget)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_READ)) {
        return false;
    }
    if (length > (Uint64)SDL_SIZE_MAX) {
        return SDL_SetError("Read length exceeds SDL_SIZE_MAX");
    }
    if (jail->config.max_file_size > 0 && length > jail->config.max_file_size) {
        jail->stats.denied_operations++;
        return SDL_SetError("Read length (%" SDL_PRIu64 ") exceeds jailed storage max_file_size (%" SDL_PRIu64 ")",
                            length, jail->config.max_file_size);
    }
    if (check_budget && !SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, length)) {
        jail->stats.denied_operations++;
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    if (!JailedWin_VerifyParentDirs(jail, &comps, comps.count - 1u)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wfull = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    Jailed_FreeComponents(&comps);
    if (!wfull) {
        return false;
    }

    HANDLE h = CreateFileW(
        wfull,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    SDL_free(wfull);
    if (h == INVALID_HANDLE_VALUE) {
        return WIN_SetError("Failed to open file in jailed storage");
    }

    BY_HANDLE_FILE_INFORMATION bhfi;
    if (!JailedWin_VerifyHandleConfined(jail, h, false, false, true, &bhfi)) {
        CloseHandle(h);
        return false;
    }

    Uint64 file_size = (((Uint64)bhfi.nFileSizeHigh) << 32) | (Uint64)bhfi.nFileSizeLow;
    if (jail->config.max_file_size > 0 && file_size > jail->config.max_file_size) {
        CloseHandle(h);
        jail->stats.denied_operations++;
        return SDL_SetError("File size exceeds jailed storage max_file_size");
    }
    if (file_size < length) {
        CloseHandle(h);
        return SDL_SetError("File length shorter than requested read length");
    }

    Uint8 *dst = (Uint8 *)destination;
    Uint64 remaining = length;
    while (remaining > 0) {
        DWORD to_read = (remaining > 0x40000000ULL) ? 0x40000000u : (DWORD)remaining;
        DWORD got = 0;
        if (!ReadFile(h, dst, to_read, &got, NULL) || got == 0) {
            CloseHandle(h);
            return SDL_SetError("Short read from jailed storage file");
        }
        dst += got;
        remaining -= got;
    }

    CloseHandle(h);
    return true;
}

static bool JailedWin_WriteFile(JailedStorageData *jail, const char *path, const void *source, Uint64 length, bool check_budget)
{
    if ((jail->config.capabilities & (SDL_STORAGE_CAP_WRITE | SDL_STORAGE_CAP_CREATE)) == 0) {
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage write/create capability denied");
    }
    if (length > (Uint64)SDL_SIZE_MAX) {
        return SDL_SetError("Write length exceeds SDL_SIZE_MAX");
    }
    if (jail->config.max_file_size > 0 && length > jail->config.max_file_size) {
        jail->stats.denied_operations++;
        return SDL_SetError("Write length (%" SDL_PRIu64 ") exceeds jailed storage max_file_size (%" SDL_PRIu64 ")",
                            length, jail->config.max_file_size);
    }
    if (check_budget && !SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, length)) {
        jail->stats.denied_operations++;
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    if (!JailedWin_VerifyParentDirs(jail, &comps, comps.count - 1u)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wfull = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    Jailed_FreeComponents(&comps);
    if (!wfull) {
        return false;
    }

    DWORD disposition = OPEN_ALWAYS;
    if ((jail->config.capabilities & SDL_STORAGE_CAP_CREATE) == 0) {
        disposition = OPEN_EXISTING;
    } else if ((jail->config.capabilities & SDL_STORAGE_CAP_WRITE) == 0) {
        disposition = CREATE_NEW;
    }

    DWORD desired_access = GENERIC_WRITE | FILE_READ_ATTRIBUTES;
    if (disposition != OPEN_EXISTING) {
        desired_access |= DELETE;
    }

    SetLastError(ERROR_SUCCESS);
    HANDLE h = CreateFileW(
        wfull,
        desired_access,
        FILE_SHARE_READ | FILE_SHARE_DELETE,
        NULL,
        disposition,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    DWORD open_err = GetLastError();
    if (h == INVALID_HANDLE_VALUE && (desired_access & DELETE) != 0 && disposition == OPEN_ALWAYS && open_err == ERROR_ACCESS_DENIED) {
        /* Existing file may allow write without delete permission */
        SetLastError(ERROR_SUCCESS);
        h = CreateFileW(
            wfull,
            GENERIC_WRITE | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ,
            NULL,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
            NULL);
        open_err = GetLastError();
        if (h != INVALID_HANDLE_VALUE) {
            disposition = OPEN_EXISTING;
        }
    }
    if (h == INVALID_HANDLE_VALUE) {
        SDL_free(wfull);
        if (open_err == ERROR_FILE_EXISTS || open_err == ERROR_FILE_NOT_FOUND) {
            jail->stats.denied_operations++;
        }
        return WIN_SetError("Failed to open/create file in jailed storage");
    }

    bool existed = (disposition == OPEN_EXISTING) || (disposition == OPEN_ALWAYS && open_err == ERROR_ALREADY_EXISTS);

    BY_HANDLE_FILE_INFORMATION bhfi;
    if (!JailedWin_VerifyHandleConfined(jail, h, false, false, true, &bhfi)) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(h);
        }
        CloseHandle(h);
        SDL_free(wfull);
        return false;
    }

    Uint64 old_size = existed ? ((((Uint64)bhfi.nFileSizeHigh) << 32) | (Uint64)bhfi.nFileSizeLow) : 0u;
    Uint64 new_total = (jail->stats.bytes_used >= old_size) ? (jail->stats.bytes_used - old_size) : 0u;
    if (new_total > SDL_MAX_UINT64 - length) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(h);
        }
        CloseHandle(h);
        SDL_free(wfull);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage quota arithmetic overflow");
    }
    new_total += length;

    if (jail->config.max_total_bytes > 0 && new_total > jail->config.max_total_bytes) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(h);
        }
        CloseHandle(h);
        SDL_free(wfull);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage quota exceeded (need %" SDL_PRIu64 ", limit %" SDL_PRIu64 ")",
                            new_total, jail->config.max_total_bytes);
    }

    if (!existed && jail->config.max_files > 0 && jail->stats.file_count >= jail->config.max_files) {
        (void)JailedWin_DeleteByHandle(h);
        CloseHandle(h);
        SDL_free(wfull);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage max_files limit (%u) exceeded", jail->config.max_files);
    }

    /* Truncate AFTER reparse-point, hardlink, confinement, capability, and quota checks! */
    LARGE_INTEGER zero_pos;
    zero_pos.QuadPart = 0;
    if (!SetFilePointerEx(h, zero_pos, NULL, FILE_BEGIN) || !SetEndOfFile(h)) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(h);
        }
        CloseHandle(h);
        SDL_free(wfull);
        return WIN_SetError("Failed to truncate file in jailed storage");
    }

    const Uint8 *src = (const Uint8 *)source;
    Uint64 remaining = length;
    Uint64 written_total = 0;
    while (remaining > 0) {
        DWORD to_write = (remaining > 0x40000000ULL) ? 0x40000000u : (DWORD)remaining;
        DWORD wrote = 0;
        if (!WriteFile(h, src, to_write, &wrote, NULL) || wrote == 0) {
            CloseHandle(h);
            SDL_free(wfull);
            /* Update tracked bytes with partial written length */
            jail->stats.bytes_used = (jail->stats.bytes_used >= old_size ? (jail->stats.bytes_used - old_size) : 0u) + written_total;
            if (!existed) {
                jail->stats.file_count++;
            }
            return WIN_SetError("WriteFile failed in jailed storage");
        }
        src += wrote;
        remaining -= wrote;
        written_total += wrote;
    }

    CloseHandle(h);
    SDL_free(wfull);

    jail->stats.bytes_used = new_total;
    if (!existed) {
        jail->stats.file_count++;
    }
    return true;
}

static bool JailedWin_Mkdir(JailedStorageData *jail, const char *path)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_MKDIR)) {
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    if (!JailedWin_VerifyParentDirs(jail, &comps, comps.count - 1u)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wfull = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    Jailed_FreeComponents(&comps);
    if (!wfull) {
        return false;
    }

    BOOL created = CreateDirectoryW(wfull, NULL);
    DWORD err = GetLastError();
    if (!created && err != ERROR_ALREADY_EXISTS) {
        SDL_free(wfull);
        return WIN_SetError("CreateDirectoryW failed in jailed storage");
    }

    /* Verify resulting directory is a real directory (not a pre-existing junction) inside jail */
    HANDLE h = CreateFileW(
        wfull,
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    SDL_free(wfull);
    if (h == INVALID_HANDLE_VALUE) {
        return WIN_SetError("Failed to verify directory in jailed storage");
    }
    bool ok = JailedWin_VerifyHandleConfined(jail, h, false, true, false, NULL);
    CloseHandle(h);
    return ok;
}

static bool JailedWin_Remove(JailedStorageData *jail, const char *path)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_DELETE)) {
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    if (!JailedWin_VerifyParentDirs(jail, &comps, comps.count - 1u)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wfull = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    Jailed_FreeComponents(&comps);
    if (!wfull) {
        return false;
    }

    HANDLE h = CreateFileW(
        wfull,
        FILE_READ_ATTRIBUTES | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    SDL_free(wfull);
    if (h == INVALID_HANDLE_VALUE) {
        return WIN_SetError("Path not found for removal in jailed storage");
    }

    BY_HANDLE_FILE_INFORMATION bhfi;
    if (!JailedWin_VerifyHandleConfined(jail, h, false, false, false, &bhfi)) {
        CloseHandle(h);
        return false;
    }

    bool is_dir = ((bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    Uint64 old_size = is_dir ? 0u : ((((Uint64)bhfi.nFileSizeHigh) << 32) | (Uint64)bhfi.nFileSizeLow);
    bool removed = JailedWin_DeleteByHandle(h);
    DWORD del_err = removed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(h);
    if (!removed) {
        SetLastError(del_err);
        return WIN_SetError("Failed to remove path in jailed storage");
    }

    if (!is_dir) {
        jail->stats.bytes_used = (jail->stats.bytes_used >= old_size) ? (jail->stats.bytes_used - old_size) : 0u;
        if (jail->stats.file_count > 0) {
            jail->stats.file_count--;
        }
    }
    return true;
}

static Uint32 JailedWin_MeasureSubtreeDepth(const WCHAR *dir_path, Uint32 max_allowed)
{
    size_t dir_len = JailedWin_WcsLen(dir_path);
    const bool has_sep = (dir_len > 0 && dir_path[dir_len - 1u] == L'\\');
    WCHAR *pattern = (WCHAR *)SDL_calloc(dir_len + (has_sep ? 2u : 3u), sizeof(WCHAR));
    if (!pattern) {
        return max_allowed + 1u;
    }
    SDL_memcpy(pattern, dir_path, dir_len * sizeof(WCHAR));
    size_t pat_pos = dir_len;
    if (!has_sep) {
        pattern[pat_pos++] = L'\\';
    }
    pattern[pat_pos++] = L'*';
    pattern[pat_pos] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    SDL_free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) {
        return 0;
    }

    Uint32 deepest = 0;
    do {
        if ((fd.cFileName[0] == L'.' && fd.cFileName[1] == 0) ||
            (fd.cFileName[0] == L'.' && fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)) {
            continue;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        if (deepest < 1u) {
            deepest = 1u;
        }
        if (deepest > max_allowed) {
            break;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (max_allowed <= 1u) {
                /* Child directory may contain deeper items; check if non-empty. */
                size_t name_len = JailedWin_WcsLen(fd.cFileName);
                WCHAR *sub = (WCHAR *)SDL_calloc(dir_len + (has_sep ? 0u : 1u) + name_len + 1u, sizeof(WCHAR));
                if (!sub) {
                    deepest = max_allowed + 1u;
                    break;
                }
                SDL_memcpy(sub, dir_path, dir_len * sizeof(WCHAR));
                size_t sub_pos = dir_len;
                if (!has_sep) {
                    sub[sub_pos++] = L'\\';
                }
                SDL_memcpy(sub + sub_pos, fd.cFileName, (name_len + 1u) * sizeof(WCHAR));
                Uint32 sub_d = JailedWin_MeasureSubtreeDepth(sub, 0u);
                SDL_free(sub);
                if (sub_d > 0) {
                    deepest = max_allowed + 1u;
                    break;
                }
            } else {
                size_t name_len = JailedWin_WcsLen(fd.cFileName);
                WCHAR *sub = (WCHAR *)SDL_calloc(dir_len + (has_sep ? 0u : 1u) + name_len + 1u, sizeof(WCHAR));
                if (!sub) {
                    deepest = max_allowed + 1u;
                    break;
                }
                SDL_memcpy(sub, dir_path, dir_len * sizeof(WCHAR));
                size_t sub_pos = dir_len;
                if (!has_sep) {
                    sub[sub_pos++] = L'\\';
                }
                SDL_memcpy(sub + sub_pos, fd.cFileName, (name_len + 1u) * sizeof(WCHAR));
                Uint32 sub_d = 1u + JailedWin_MeasureSubtreeDepth(sub, max_allowed - 1u);
                SDL_free(sub);
                if (sub_d > deepest) {
                    deepest = sub_d;
                }
                if (deepest > max_allowed) {
                    break;
                }
            }
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return deepest;
}

static bool JailedWin_Rename(JailedStorageData *jail, const char *oldpath, const char *newpath)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_RENAME)) {
        return false;
    }

    JailedPathComponents old_c, new_c;
    if (!Jailed_ParsePath(jail, oldpath, false, &old_c)) {
        return false;
    }
    if (!Jailed_ParsePath(jail, newpath, false, &new_c)) {
        Jailed_FreeComponents(&old_c);
        return false;
    }

    if (!JailedWin_VerifyParentDirs(jail, &old_c, old_c.count - 1u) ||
        !JailedWin_VerifyParentDirs(jail, &new_c, new_c.count - 1u)) {
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        return false;
    }

    const Uint32 new_depth = new_c.count;
    WCHAR *wold = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, old_c.parts, old_c.count);
    WCHAR *wnew = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, new_c.parts, new_c.count);
    Jailed_FreeComponents(&old_c);
    Jailed_FreeComponents(&new_c);
    if (!wold || !wnew) {
        SDL_free(wold);
        SDL_free(wnew);
        return false;
    }

    /* Verify source is confined and not a reparse point */
    HANDLE hOld = CreateFileW(
        wold,
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    if (hOld == INVALID_HANDLE_VALUE) {
        SDL_free(wold);
        SDL_free(wnew);
        return WIN_SetError("Source path not found for rename in jailed storage");
    }
    BY_HANDLE_FILE_INFORMATION old_bhfi;
    bool old_ok = JailedWin_VerifyHandleConfined(jail, hOld, false, false, false, &old_bhfi);
    CloseHandle(hOld);
    if (!old_ok) {
        SDL_free(wold);
        SDL_free(wnew);
        return false;
    }

    const bool old_is_dir = ((old_bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    if (!old_is_dir &&
        (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
        old_bhfi.nNumberOfLinks > 1u) {
        SDL_free(wold);
        SDL_free(wnew);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked rename of hardlinked file");
    }
    if (old_is_dir) {
        const Uint32 max_sub = (jail->config.max_path_depth > new_depth) ? (jail->config.max_path_depth - new_depth) : 0u;
        const Uint32 sub_depth = JailedWin_MeasureSubtreeDepth(wold, max_sub);
        if (sub_depth > max_sub) {
            SDL_free(wold);
            SDL_free(wnew);
            jail->stats.denied_operations++;
            return SDL_SetError("Jailed storage directory rename exceeds max_path_depth (%u)", jail->config.max_path_depth);
        }
    }

    /* Verify destination does not already exist as a reparse point */
    DWORD dst_attrs = GetFileAttributesW(wnew);
    if (dst_attrs != INVALID_FILE_ATTRIBUTES && (dst_attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        SDL_free(wold);
        SDL_free(wnew);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked rename over reparse point");
    }

    BOOL moved = MoveFileExW(wold, wnew, 0);
    SDL_free(wold);
    SDL_free(wnew);
    if (!moved) {
        return WIN_SetError("Rename failed in jailed storage");
    }
    return true;
}

static bool JailedWin_Enumerate(
    JailedStorageData *jail,
    const char *path,
    SDL_EnumerateDirectoryCallback callback,
    void *callback_userdata)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_ENUMERATE)) {
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, true, &comps)) {
        return false;
    }
    if (comps.count > 0 && !JailedWin_VerifyParentDirs(jail, &comps, comps.count)) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    WCHAR *wdir = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, comps.parts, comps.count);
    if (!wdir) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    size_t wdir_len = JailedWin_WcsLen(wdir);
    const bool wdir_has_sep = (wdir_len > 0 && wdir[wdir_len - 1u] == L'\\');
    WCHAR *pattern = (WCHAR *)SDL_calloc(wdir_len + (wdir_has_sep ? 2u : 3u), sizeof(WCHAR));
    if (!pattern) {
        SDL_free(wdir);
        Jailed_FreeComponents(&comps);
        return false;
    }
    SDL_memcpy(pattern, wdir, wdir_len * sizeof(WCHAR));
    size_t pat_pos = wdir_len;
    if (!wdir_has_sep) {
        pattern[pat_pos++] = L'\\';
    }
    pattern[pat_pos++] = L'*';
    pattern[pat_pos] = 0;
    SDL_free(wdir);

    /* Build clean normalized dirname with trailing '/' for storage callback */
    char *rel_dirname = NULL;
    if (comps.count == 0) {
        rel_dirname = SDL_strdup("");
    } else {
        size_t total_len = 0;
        for (Uint32 i = 0; i < comps.count; ++i) {
            total_len += SDL_strlen(comps.parts[i]) + 1u;
        }
        rel_dirname = (char *)SDL_malloc(total_len + 1u);
        if (rel_dirname) {
            size_t pos = 0;
            for (Uint32 i = 0; i < comps.count; ++i) {
                size_t cl = SDL_strlen(comps.parts[i]);
                SDL_memcpy(rel_dirname + pos, comps.parts[i], cl);
                pos += cl;
                rel_dirname[pos++] = '/';
            }
            rel_dirname[pos] = '\0';
        }
    }
    Jailed_FreeComponents(&comps);
    if (!rel_dirname) {
        SDL_free(pattern);
        return false;
    }

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    SDL_free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) {
        SDL_free(rel_dirname);
        return WIN_SetError("Failed to enumerate directory in jailed storage");
    }

    SDL_EnumerationResult res = SDL_ENUM_CONTINUE;
    do {
        if ((fd.cFileName[0] == L'.' && fd.cFileName[1] == 0) ||
            (fd.cFileName[0] == L'.' && fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)) {
            continue;
        }
        /* Hide symlinks / NTFS junctions from enumeration completely */
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        char *utf8name = WIN_StringToUTF8W(fd.cFileName);
        if (!utf8name) {
            res = SDL_ENUM_FAILURE;
            break;
        }
        res = callback(callback_userdata, rel_dirname, utf8name);
        SDL_free(utf8name);
    } while (res == SDL_ENUM_CONTINUE && FindNextFileW(hFind, &fd));

    FindClose(hFind);
    SDL_free(rel_dirname);
    return (res != SDL_ENUM_FAILURE);
}

#elif defined(SDL_JAILED_STORAGE_POSIX)

/* ============================================================================
 * POSIX / Linux / macOS Implementation (openat2 RESOLVE_BENEATH + O_NOFOLLOW)
 * ============================================================================ */

#if defined(SDL_PLATFORM_LINUX) && defined(__NR_openat2)
typedef struct sdl_open_how
{
    Uint64 flags;
    Uint64 mode;
    Uint64 resolve;
} sdl_open_how;

#define SDL_RESOLVE_NO_MAGICLINKS 0x02ULL
#define SDL_RESOLVE_NO_SYMLINKS   0x04ULL
#define SDL_RESOLVE_BENEATH       0x08ULL

static int JailedPosix_TryOpenAt2(JailedStorageData *jail, const char *rel, int oflags, mode_t mode)
{
    if (jail->openat2_unsupported) {
        errno = ENOSYS;
        return -1;
    }
    sdl_open_how how;
    SDL_zero(how);
    how.flags = (Uint64)(unsigned int)oflags;
    how.mode = (oflags & O_CREAT) ? (Uint64)(unsigned int)mode : 0ULL;
    how.resolve = SDL_RESOLVE_BENEATH | SDL_RESOLVE_NO_SYMLINKS | SDL_RESOLVE_NO_MAGICLINKS;
    int fd = (int)syscall(__NR_openat2, jail->root_fd, rel, &how, sizeof(how));
    if (fd < 0 && (errno == ENOSYS || errno == EPERM)) {
        jail->openat2_unsupported = true;
    }
    return fd;
}
#endif

static bool JailedPosix_IsSymlinkErrno(int err)
{
    if (err == ELOOP) {
        return true;
    }
#ifdef EMLINK
    /* FreeBSD returns EMLINK when O_NOFOLLOW encounters a symlink. */
    if (err == EMLINK) {
        return true;
    }
#endif
#ifdef EFTYPE
    /* NetBSD returns EFTYPE when O_NOFOLLOW encounters a symlink. */
    if (err == EFTYPE) {
        return true;
    }
#endif
    return false;
}

static int JailedPosix_WalkParentDirFd(JailedStorageData *jail, const JailedPathComponents *comps, Uint32 dir_count)
{
    int cur = dup(jail->root_fd);
    if (cur < 0) {
        SDL_SetError("dup(root_fd) failed");
        return -1;
    }

    for (Uint32 i = 0; i < dir_count; ++i) {
        int next = openat(cur, comps->parts[i], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) {
            int saved_errno = errno;
            bool is_escape = (JailedPosix_IsSymlinkErrno(saved_errno) || saved_errno == EXDEV);
            if (!is_escape && saved_errno == ENOTDIR) {
                /* Linux returns ENOTDIR for openat(O_DIRECTORY | O_NOFOLLOW) on a symlink. */
                struct stat lst;
                if (fstatat(cur, comps->parts[i], &lst, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(lst.st_mode)) {
                    is_escape = true;
                }
            }
            close(cur);
            if (is_escape) {
                jail->stats.escape_attempts_blocked++;
                SDL_SetError("Jailed storage blocked symlink traversal");
            } else {
                SDL_SetError("Jailed storage failed to open parent directory");
            }
            return -1;
        }
        close(cur);
        cur = next;
    }
    return cur;
}

static int JailedPosix_OpenLeaf(
    JailedStorageData *jail,
    int parent_fd,
    const char *leaf,
    int oflags,
    mode_t mode,
    bool creating)
{
    int fd = openat(parent_fd, leaf, oflags | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) {
        int saved_errno = errno;
        if (JailedPosix_IsSymlinkErrno(saved_errno)) {
            jail->stats.escape_attempts_blocked++;
            SDL_SetError("Jailed storage blocked symlink leaf (O_NOFOLLOW)");
        } else if (creating && saved_errno == EEXIST) {
            SDL_SetError("Jailed storage destination already exists");
        } else {
            SDL_SetError("Jailed storage openat failed (errno=%d)", saved_errno);
        }
        errno = saved_errno;
        return -1;
    }
    return fd;
}

static int JailedPosix_OpenConfined(
    JailedStorageData *jail,
    const char *rel_path,
    const JailedPathComponents *comps,
    int oflags,
    mode_t mode)
{
#if defined(SDL_PLATFORM_LINUX) && defined(__NR_openat2)
    int fd2 = JailedPosix_TryOpenAt2(jail, rel_path, oflags | O_CLOEXEC, mode);
    if (fd2 >= 0) {
        return fd2;
    }
    if (errno != ENOSYS && errno != EPERM) {
        if (errno == ELOOP || errno == EXDEV) {
            jail->stats.escape_attempts_blocked++;
            SDL_SetError("Jailed storage blocked symlink or root escape (openat2)");
        } else {
            SDL_SetError("Jailed storage openat2 failed (errno=%d)", errno);
        }
        return -1;
    }
#else
    (void)rel_path;
#endif

    int parent_fd = JailedPosix_WalkParentDirFd(jail, comps, comps->count - 1u);
    if (parent_fd < 0) {
        return -1;
    }
    int fd = openat(parent_fd, comps->parts[comps->count - 1u], oflags | O_NOFOLLOW | O_CLOEXEC, mode);
    int saved_errno = errno;
    close(parent_fd);
    if (fd < 0) {
        if (JailedPosix_IsSymlinkErrno(saved_errno)) {
            jail->stats.escape_attempts_blocked++;
            SDL_SetError("Jailed storage blocked symlink leaf (O_NOFOLLOW)");
        } else {
            SDL_SetError("Jailed storage openat failed (errno=%d)", saved_errno);
        }
        return -1;
    }
    return fd;
}

static void JailedPosix_ScanInitialQuota(JailedStorageData *jail, int dir_fd, Uint32 depth)
{
    if (depth > jail->config.max_path_depth) {
        return;
    }
    int scan_fd = openat(dir_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (scan_fd < 0) {
        scan_fd = dup(dir_fd);
        if (scan_fd < 0) {
            return;
        }
    }
    DIR *d = fdopendir(scan_fd);
    if (!d) {
        close(scan_fd);
        return;
    }
    rewinddir(d);

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (SDL_strcmp(ent->d_name, ".") == 0 || SDL_strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        struct stat st;
        if (fstatat(dir_fd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        if (S_ISLNK(st.st_mode)) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            int sub_fd = openat(dir_fd, ent->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub_fd >= 0) {
                JailedPosix_ScanInitialQuota(jail, sub_fd, depth + 1u);
                close(sub_fd);
            }
        } else if (S_ISREG(st.st_mode)) {
            Uint64 fsz = (st.st_size > 0) ? (Uint64)st.st_size : 0u;
            if (jail->stats.bytes_used > SDL_MAX_UINT64 - fsz) {
                jail->stats.bytes_used = SDL_MAX_UINT64;
            } else {
                jail->stats.bytes_used += fsz;
            }
            jail->stats.file_count++;
        }
    }

    closedir(d);
}

static SDL_Time JailedPosix_TimeToSDLTime(Sint64 sec)
{
    const Sint64 max_sec = SDL_MAX_SINT64 / 1000000000LL;
    const Sint64 min_sec = SDL_MIN_SINT64 / 1000000000LL;
    if (sec > max_sec) {
        return SDL_MAX_SINT64;
    }
    if (sec < min_sec) {
        return SDL_MIN_SINT64;
    }
    return (SDL_Time)(sec * 1000000000LL);
}

static bool JailedPosix_Info(JailedStorageData *jail, const char *path, SDL_PathInfo *info)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_READ)) {
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, true, &comps)) {
        return false;
    }

    struct stat st;
    if (comps.count == 0) {
        Jailed_FreeComponents(&comps);
        if (fstat(jail->root_fd, &st) != 0) {
            return SDL_SetError("fstat(root_fd) failed");
        }
    } else {
        int parent_fd = JailedPosix_WalkParentDirFd(jail, &comps, comps.count - 1u);
        if (parent_fd < 0) {
            Jailed_FreeComponents(&comps);
            return false;
        }
        int r = fstatat(parent_fd, comps.parts[comps.count - 1u], &st, AT_SYMLINK_NOFOLLOW);
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        if (r != 0) {
            return SDL_SetError("Path not found in jailed storage");
        }
        if (S_ISLNK(st.st_mode)) {
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage blocked symlink stat");
        }
        if (S_ISREG(st.st_mode) &&
            (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
            st.st_nlink > 1) {
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage blocked hardlinked file");
        }
    }

    info->type = S_ISDIR(st.st_mode) ? SDL_PATHTYPE_DIRECTORY
                                     : (S_ISREG(st.st_mode) ? SDL_PATHTYPE_FILE : SDL_PATHTYPE_OTHER);
    info->size = S_ISREG(st.st_mode) ? (Uint64)st.st_size : 0u;
    info->create_time = JailedPosix_TimeToSDLTime((Sint64)st.st_ctime);
    info->modify_time = JailedPosix_TimeToSDLTime((Sint64)st.st_mtime);
    info->access_time = JailedPosix_TimeToSDLTime((Sint64)st.st_atime);
    return true;
}

static bool JailedPosix_ReadFile(JailedStorageData *jail, const char *path, void *destination, Uint64 length, bool check_budget)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_READ)) {
        return false;
    }
    if (length > (Uint64)SDL_SIZE_MAX) {
        return SDL_SetError("Read length exceeds SDL_SIZE_MAX");
    }
    if (jail->config.max_file_size > 0 && length > jail->config.max_file_size) {
        jail->stats.denied_operations++;
        return SDL_SetError("Read length exceeds jailed storage max_file_size");
    }
    if (check_budget && !SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, length)) {
        jail->stats.denied_operations++;
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }

    int fd = JailedPosix_OpenConfined(jail, path, &comps, O_RDONLY | O_NONBLOCK, 0);
    Jailed_FreeComponents(&comps);
    if (fd < 0) {
        return false;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return SDL_SetError("Jailed storage read target is not a regular file");
    }
    {
        int fl = fcntl(fd, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK) != 0) {
            (void)fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
        }
    }
    if ((jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 && st.st_nlink > 1) {
        close(fd);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked hardlinked file");
    }
    if (jail->config.max_file_size > 0 && (Uint64)st.st_size > jail->config.max_file_size) {
        close(fd);
        jail->stats.denied_operations++;
        return SDL_SetError("File size exceeds jailed storage max_file_size");
    }
    if ((Uint64)st.st_size < length) {
        close(fd);
        return SDL_SetError("File shorter than requested read length");
    }

    Uint8 *dst = (Uint8 *)destination;
    Uint64 rem = length;
    while (rem > 0) {
        size_t chunk = (rem > 0x40000000ULL) ? 0x40000000u : (size_t)rem;
        ssize_t n = read(fd, dst, chunk);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            close(fd);
            return SDL_SetError("Short read from jailed storage file");
        }
        dst += (size_t)n;
        rem -= (Uint64)n;
    }

    close(fd);
    return true;
}

static bool JailedPosix_WriteFile(JailedStorageData *jail, const char *path, const void *source, Uint64 length, bool check_budget)
{
    if ((jail->config.capabilities & (SDL_STORAGE_CAP_WRITE | SDL_STORAGE_CAP_CREATE)) == 0) {
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage write/create capability denied");
    }
    if (length > (Uint64)SDL_SIZE_MAX) {
        return SDL_SetError("Write length exceeds SDL_SIZE_MAX");
    }
    if (jail->config.max_file_size > 0 && length > jail->config.max_file_size) {
        jail->stats.denied_operations++;
        return SDL_SetError("Write length exceeds jailed storage max_file_size");
    }
    if (check_budget && !SDL_CheckSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_STORAGE, length)) {
        jail->stats.denied_operations++;
        return false;
    }

    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }

    int parent_fd = JailedPosix_WalkParentDirFd(jail, &comps, comps.count - 1u);
    if (parent_fd < 0) {
        Jailed_FreeComponents(&comps);
        return false;
    }
    const char *leaf = comps.parts[comps.count - 1u];

    struct stat pre_st;
    bool existed = false;
    int fd = -1;

    if ((jail->config.capabilities & SDL_STORAGE_CAP_CREATE) != 0) {
        fd = openat(parent_fd, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
        if (fd >= 0) {
            existed = false;
        } else if (errno == EEXIST) {
            if ((jail->config.capabilities & SDL_STORAGE_CAP_WRITE) == 0) {
                close(parent_fd);
                Jailed_FreeComponents(&comps);
                jail->stats.denied_operations++;
                return SDL_SetError("Jailed storage WRITE capability denied for existing file");
            }
            existed = true;
            fd = openat(parent_fd, leaf, O_WRONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        }
    } else {
        existed = true;
        fd = openat(parent_fd, leaf, O_WRONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    }

    if (fd < 0) {
        int err = errno;
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        if (JailedPosix_IsSymlinkErrno(err)) {
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage blocked write through symlink");
        }
        return SDL_SetError("Failed to open file for write in jailed storage (errno=%d)", err);
    }

    if (fstat(fd, &pre_st) != 0 || !S_ISREG(pre_st.st_mode)) {
        close(fd);
        if (!existed) {
            unlinkat(parent_fd, leaf, 0);
        }
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        return SDL_SetError("Jailed storage write target is not a regular file");
    }
    {
        int fl = fcntl(fd, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK) != 0) {
            (void)fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
        }
    }

    if ((jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 && pre_st.st_nlink > 1) {
        close(fd);
        if (!existed) {
            unlinkat(parent_fd, leaf, 0);
        }
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked write to hardlinked file");
    }

    Uint64 old_size = existed ? (Uint64)pre_st.st_size : 0u;
    Uint64 new_total = (jail->stats.bytes_used >= old_size) ? (jail->stats.bytes_used - old_size) : 0u;
    if (new_total > SDL_MAX_UINT64 - length) {
        close(fd);
        if (!existed) {
            unlinkat(parent_fd, leaf, 0);
        }
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage quota arithmetic overflow");
    }
    new_total += length;

    if (jail->config.max_total_bytes > 0 && new_total > jail->config.max_total_bytes) {
        close(fd);
        if (!existed) {
            unlinkat(parent_fd, leaf, 0);
        }
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage quota exceeded");
    }

    if (!existed && jail->config.max_files > 0 && jail->stats.file_count >= jail->config.max_files) {
        close(fd);
        unlinkat(parent_fd, leaf, 0);
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        jail->stats.denied_operations++;
        return SDL_SetError("Jailed storage max_files limit exceeded");
    }

    if (ftruncate(fd, 0) != 0) {
        close(fd);
        if (!existed) {
            unlinkat(parent_fd, leaf, 0);
        }
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        return SDL_SetError("ftruncate failed in jailed storage");
    }

    close(parent_fd);
    Jailed_FreeComponents(&comps);

    const Uint8 *src = (const Uint8 *)source;
    Uint64 rem = length;
    Uint64 written_total = 0;
    while (rem > 0) {
        size_t chunk = (rem > 0x40000000ULL) ? 0x40000000u : (size_t)rem;
        ssize_t n = write(fd, src, chunk);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            close(fd);
            jail->stats.bytes_used = (jail->stats.bytes_used >= old_size ? (jail->stats.bytes_used - old_size) : 0u) + written_total;
            if (!existed) {
                jail->stats.file_count++;
            }
            return SDL_SetError("write failed in jailed storage");
        }
        src += (size_t)n;
        rem -= (Uint64)n;
        written_total += (Uint64)n;
    }

    close(fd);
    jail->stats.bytes_used = new_total;
    if (!existed) {
        jail->stats.file_count++;
    }
    return true;
}

static bool JailedPosix_Mkdir(JailedStorageData *jail, const char *path)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_MKDIR)) {
        return false;
    }
    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    int parent_fd = JailedPosix_WalkParentDirFd(jail, &comps, comps.count - 1u);
    if (parent_fd < 0) {
        Jailed_FreeComponents(&comps);
        return false;
    }
    int r = mkdirat(parent_fd, comps.parts[comps.count - 1u], 0700);
    int err = errno;
    if (r != 0 && err == EEXIST) {
        struct stat st;
        if (fstatat(parent_fd, comps.parts[comps.count - 1u], &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode)) {
            r = 0;
        } else {
            jail->stats.escape_attempts_blocked++;
        }
    }
    close(parent_fd);
    Jailed_FreeComponents(&comps);
    if (r != 0) {
        return SDL_SetError("mkdirat failed in jailed storage");
    }
    return true;
}

static bool JailedPosix_Remove(JailedStorageData *jail, const char *path)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_DELETE)) {
        return false;
    }
    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, false, &comps)) {
        return false;
    }
    int parent_fd = JailedPosix_WalkParentDirFd(jail, &comps, comps.count - 1u);
    if (parent_fd < 0) {
        Jailed_FreeComponents(&comps);
        return false;
    }
    const char *leaf = comps.parts[comps.count - 1u];
    struct stat st;
    if (fstatat(parent_fd, leaf, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        return SDL_SetError("Path not found for removal in jailed storage");
    }
    if (S_ISLNK(st.st_mode)) {
        close(parent_fd);
        Jailed_FreeComponents(&comps);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked symlink removal");
    }
    bool is_dir = S_ISDIR(st.st_mode);
    int r = unlinkat(parent_fd, leaf, is_dir ? AT_REMOVEDIR : 0);
    close(parent_fd);
    Jailed_FreeComponents(&comps);
    if (r != 0) {
        return SDL_SetError("unlinkat failed in jailed storage");
    }
    if (!is_dir && S_ISREG(st.st_mode)) {
        Uint64 sz = (Uint64)st.st_size;
        jail->stats.bytes_used = (jail->stats.bytes_used >= sz) ? (jail->stats.bytes_used - sz) : 0u;
        if (jail->stats.file_count > 0) {
            jail->stats.file_count--;
        }
    }
    return true;
}

static Uint32 JailedPosix_MeasureSubtreeDepth(int dir_fd, Uint32 max_allowed)
{
    int scan_fd = openat(dir_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (scan_fd < 0) {
        return max_allowed + 1u;
    }
    DIR *d = fdopendir(scan_fd);
    if (!d) {
        close(scan_fd);
        return max_allowed + 1u;
    }
    rewinddir(d);

    Uint32 deepest = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (SDL_strcmp(ent->d_name, ".") == 0 || SDL_strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        struct stat st;
        if (fstatat(dir_fd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || S_ISLNK(st.st_mode)) {
            continue;
        }
        if (deepest < 1u) {
            deepest = 1u;
        }
        if (deepest > max_allowed) {
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            int sub_fd = openat(dir_fd, ent->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub_fd < 0) {
                continue;
            }
            if (max_allowed <= 1u) {
                Uint32 sub_d = JailedPosix_MeasureSubtreeDepth(sub_fd, 0u);
                close(sub_fd);
                if (sub_d > 0) {
                    deepest = max_allowed + 1u;
                    break;
                }
            } else {
                Uint32 sub_d = 1u + JailedPosix_MeasureSubtreeDepth(sub_fd, max_allowed - 1u);
                close(sub_fd);
                if (sub_d > deepest) {
                    deepest = sub_d;
                }
                if (deepest > max_allowed) {
                    break;
                }
            }
        }
    }

    closedir(d);
    return deepest;
}

static bool JailedPosix_Rename(JailedStorageData *jail, const char *oldpath, const char *newpath)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_RENAME)) {
        return false;
    }
    JailedPathComponents old_c, new_c;
    if (!Jailed_ParsePath(jail, oldpath, false, &old_c)) {
        return false;
    }
    if (!Jailed_ParsePath(jail, newpath, false, &new_c)) {
        Jailed_FreeComponents(&old_c);
        return false;
    }
    int old_parent = JailedPosix_WalkParentDirFd(jail, &old_c, old_c.count - 1u);
    if (old_parent < 0) {
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        return false;
    }
    int new_parent = JailedPosix_WalkParentDirFd(jail, &new_c, new_c.count - 1u);
    if (new_parent < 0) {
        close(old_parent);
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        return false;
    }

    const char *old_leaf = old_c.parts[old_c.count - 1u];
    const char *new_leaf = new_c.parts[new_c.count - 1u];

    struct stat st;
    if (fstatat(old_parent, old_leaf, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        close(old_parent);
        close(new_parent);
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        return SDL_SetError("Source path not found for rename in jailed storage");
    }
    if (S_ISLNK(st.st_mode)) {
        close(old_parent);
        close(new_parent);
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked rename of symlink path");
    }

    if (S_ISREG(st.st_mode) &&
        (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
        st.st_nlink > 1) {
        close(old_parent);
        close(new_parent);
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        jail->stats.escape_attempts_blocked++;
        return SDL_SetError("Jailed storage blocked rename of hardlinked file");
    }

    if (S_ISDIR(st.st_mode)) {
        int old_dir_fd = openat(old_parent, old_leaf, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (old_dir_fd < 0) {
            close(old_parent);
            close(new_parent);
            Jailed_FreeComponents(&old_c);
            Jailed_FreeComponents(&new_c);
            return SDL_SetError("Failed to inspect directory for rename in jailed storage");
        }
        const Uint32 max_sub = (jail->config.max_path_depth > new_c.count) ? (jail->config.max_path_depth - new_c.count) : 0u;
        const Uint32 sub_depth = JailedPosix_MeasureSubtreeDepth(old_dir_fd, max_sub);
        close(old_dir_fd);
        if (sub_depth > max_sub) {
            close(old_parent);
            close(new_parent);
            Jailed_FreeComponents(&old_c);
            Jailed_FreeComponents(&new_c);
            jail->stats.denied_operations++;
            return SDL_SetError("Jailed storage directory rename exceeds max_path_depth (%u)", jail->config.max_path_depth);
        }
    }

    const bool can_overwrite = ((jail->config.capabilities & (SDL_STORAGE_CAP_DELETE | SDL_STORAGE_CAP_WRITE)) != 0);
    bool overwrote_reg = false;
    Uint64 overwrote_size = 0;

    struct stat dst_st;
    if (fstatat(new_parent, new_leaf, &dst_st, AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(dst_st.st_mode)) {
            close(old_parent);
            close(new_parent);
            Jailed_FreeComponents(&old_c);
            Jailed_FreeComponents(&new_c);
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage blocked rename over symlink");
        }
        if (S_ISREG(dst_st.st_mode) &&
            (jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 &&
            dst_st.st_nlink > 1) {
            close(old_parent);
            close(new_parent);
            Jailed_FreeComponents(&old_c);
            Jailed_FreeComponents(&new_c);
            jail->stats.escape_attempts_blocked++;
            return SDL_SetError("Jailed storage blocked rename over hardlinked file");
        }
        if (!can_overwrite) {
            close(old_parent);
            close(new_parent);
            Jailed_FreeComponents(&old_c);
            Jailed_FreeComponents(&new_c);
            jail->stats.denied_operations++;
            return SDL_SetError("Jailed storage rename overwrite denied (requires DELETE or WRITE capability)");
        }
        if (S_ISREG(dst_st.st_mode) && (st.st_dev != dst_st.st_dev || st.st_ino != dst_st.st_ino)) {
            overwrote_reg = true;
            overwrote_size = (Uint64)dst_st.st_size;
        }
    }

    int r = -1;
#if defined(SDL_PLATFORM_LINUX) && defined(__NR_renameat2)
    if (!can_overwrite) {
        /* RENAME_NOREPLACE = 1u; never silently fall back to destructive renameat() */
        r = (int)syscall(__NR_renameat2, old_parent, old_leaf, new_parent, new_leaf, 1u);
        if (r != 0 && errno == EEXIST) {
            jail->stats.denied_operations++;
        }
    } else {
        r = renameat(old_parent, old_leaf, new_parent, new_leaf);
    }
#else
    r = renameat(old_parent, old_leaf, new_parent, new_leaf);
#endif

    close(old_parent);
    close(new_parent);
    Jailed_FreeComponents(&old_c);
    Jailed_FreeComponents(&new_c);
    if (r != 0) {
        return SDL_SetError("renameat failed in jailed storage");
    }
    if (overwrote_reg) {
        jail->stats.bytes_used = (jail->stats.bytes_used >= overwrote_size) ? (jail->stats.bytes_used - overwrote_size) : 0u;
        if (jail->stats.file_count > 0) {
            jail->stats.file_count--;
        }
    }
    return true;
}

static bool JailedPosix_Enumerate(
    JailedStorageData *jail,
    const char *path,
    SDL_EnumerateDirectoryCallback callback,
    void *callback_userdata)
{
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_ENUMERATE)) {
        return false;
    }
    JailedPathComponents comps;
    if (!Jailed_ParsePath(jail, path, true, &comps)) {
        return false;
    }
    int dir_fd = JailedPosix_WalkParentDirFd(jail, &comps, comps.count);
    if (dir_fd < 0) {
        Jailed_FreeComponents(&comps);
        return false;
    }

    char *rel_dirname = NULL;
    if (comps.count == 0) {
        rel_dirname = SDL_strdup("");
    } else {
        size_t total_len = 0;
        for (Uint32 i = 0; i < comps.count; ++i) {
            total_len += SDL_strlen(comps.parts[i]) + 1u;
        }
        rel_dirname = (char *)SDL_malloc(total_len + 1u);
        if (rel_dirname) {
            size_t pos = 0;
            for (Uint32 i = 0; i < comps.count; ++i) {
                size_t cl = SDL_strlen(comps.parts[i]);
                SDL_memcpy(rel_dirname + pos, comps.parts[i], cl);
                pos += cl;
                rel_dirname[pos++] = '/';
            }
            rel_dirname[pos] = '\0';
        }
    }
    Jailed_FreeComponents(&comps);
    if (!rel_dirname) {
        close(dir_fd);
        return false;
    }

    int enum_fd = openat(dir_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (enum_fd >= 0) {
        close(dir_fd);
        dir_fd = enum_fd;
    }
    DIR *d = fdopendir(dir_fd);
    if (!d) {
        close(dir_fd);
        SDL_free(rel_dirname);
        return SDL_SetError("fdopendir failed in jailed storage");
    }
    rewinddir(d);

    SDL_EnumerationResult res = SDL_ENUM_CONTINUE;
    struct dirent *ent;
    while (res == SDL_ENUM_CONTINUE && (ent = readdir(d)) != NULL) {
        if (SDL_strcmp(ent->d_name, ".") == 0 || SDL_strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        struct stat st;
        if (fstatat(dirfd(d), ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || S_ISLNK(st.st_mode)) {
            continue;
        }
        res = callback(callback_userdata, rel_dirname, ent->d_name);
    }

    closedir(d);
    SDL_free(rel_dirname);
    return (res != SDL_ENUM_FAILURE);
}

#endif

/* ============================================================================
 * SDL_StorageInterface Dispatch
 * ============================================================================ */

static bool SDLCALL JAILED_CloseStorage(void *userdata)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    if (!jail) {
        return true;
    }
#if defined(SDL_PLATFORM_WINDOWS)
    if (jail->root_handle && jail->root_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(jail->root_handle);
    }
    SDL_free(jail->win_root_final);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    if (jail->root_fd >= 0) {
        close(jail->root_fd);
    }
#endif
    SDL_free(jail->canonical_root);
    if (jail->lock) {
        SDL_DestroyMutex(jail->lock);
    }
    SDL_free(jail);
    return true;
}

static bool SDLCALL JAILED_Ready(void *userdata)
{
    return (userdata != NULL);
}

static bool SDLCALL JAILED_Info(void *userdata, const char *path, SDL_PathInfo *info)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_Info(jail, path, info);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_Info(jail, path, info);
#else
    (void)path;
    (void)info;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_ReadFile(void *userdata, const char *path, void *destination, Uint64 length)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_ReadFile(jail, path, destination, length, true);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_ReadFile(jail, path, destination, length, true);
#else
    (void)path;
    (void)destination;
    (void)length;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_WriteFile(void *userdata, const char *path, const void *source, Uint64 length)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_WriteFile(jail, path, source, length, true);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_WriteFile(jail, path, source, length, true);
#else
    (void)path;
    (void)source;
    (void)length;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_Mkdir(void *userdata, const char *path)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_Mkdir(jail, path);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_Mkdir(jail, path);
#else
    (void)path;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_Remove(void *userdata, const char *path)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_Remove(jail, path);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_Remove(jail, path);
#else
    (void)path;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_Rename(void *userdata, const char *oldpath, const char *newpath)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_Rename(jail, oldpath, newpath);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_Rename(jail, oldpath, newpath);
#else
    (void)oldpath;
    (void)newpath;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static bool SDLCALL JAILED_Copy(void *userdata, const char *oldpath, const char *newpath)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    const size_t chunk_cap = 65536u;
    bool ok = false;

    SDL_LockMutex(jail->lock);
    if (!Jailed_RequireCap(jail, SDL_STORAGE_CAP_READ)) {
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    if ((jail->config.capabilities & (SDL_STORAGE_CAP_WRITE | SDL_STORAGE_CAP_CREATE)) == 0) {
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage copy denied by capability policy");
    }

#if defined(SDL_PLATFORM_WINDOWS)
    JailedPathComponents old_c, new_c;
    if (!Jailed_ParsePath(jail, oldpath, false, &old_c)) {
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    if (!Jailed_ParsePath(jail, newpath, false, &new_c)) {
        Jailed_FreeComponents(&old_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    if (!JailedWin_VerifyParentDirs(jail, &old_c, old_c.count - 1u) ||
        !JailedWin_VerifyParentDirs(jail, &new_c, new_c.count - 1u)) {
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    WCHAR *wold = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, old_c.parts, old_c.count);
    WCHAR *wnew = JailedWin_BuildJoinedWPath(jail->win_root_final, jail->win_root_final_len, new_c.parts, new_c.count);
    Jailed_FreeComponents(&old_c);
    Jailed_FreeComponents(&new_c);
    if (!wold || !wnew) {
        SDL_free(wold);
        SDL_free(wnew);
        SDL_UnlockMutex(jail->lock);
        return false;
    }

    HANDLE hsrc = CreateFileW(wold, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    SDL_free(wold);
    if (hsrc == INVALID_HANDLE_VALUE) {
        SDL_free(wnew);
        SDL_UnlockMutex(jail->lock);
        return WIN_SetError("Failed to open copy source in jailed storage");
    }
    BY_HANDLE_FILE_INFORMATION src_bhfi;
    if (!JailedWin_VerifyHandleConfined(jail, hsrc, false, false, true, &src_bhfi)) {
        CloseHandle(hsrc);
        SDL_free(wnew);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    const Uint64 src_size = (((Uint64)src_bhfi.nFileSizeHigh) << 32) | (Uint64)src_bhfi.nFileSizeLow;
    if (jail->config.max_file_size > 0 && src_size > jail->config.max_file_size) {
        CloseHandle(hsrc);
        SDL_free(wnew);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Copy source exceeds jailed storage max_file_size");
    }

    DWORD disposition = OPEN_ALWAYS;
    if ((jail->config.capabilities & SDL_STORAGE_CAP_CREATE) == 0) {
        disposition = OPEN_EXISTING;
    } else if ((jail->config.capabilities & SDL_STORAGE_CAP_WRITE) == 0) {
        disposition = CREATE_NEW;
    }
    DWORD dst_access = GENERIC_WRITE | FILE_READ_ATTRIBUTES | ((disposition != OPEN_EXISTING) ? DELETE : 0u);
    SetLastError(ERROR_SUCCESS);
    HANDLE hdst = CreateFileW(wnew, dst_access, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, disposition, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    DWORD open_err = GetLastError();
    if (hdst == INVALID_HANDLE_VALUE && (dst_access & DELETE) != 0 && disposition == OPEN_ALWAYS && open_err == ERROR_ACCESS_DENIED) {
        SetLastError(ERROR_SUCCESS);
        hdst = CreateFileW(wnew, GENERIC_WRITE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        open_err = GetLastError();
        if (hdst != INVALID_HANDLE_VALUE) {
            disposition = OPEN_EXISTING;
        }
    }
    SDL_free(wnew);
    if (hdst == INVALID_HANDLE_VALUE) {
        CloseHandle(hsrc);
        if (open_err == ERROR_FILE_EXISTS || open_err == ERROR_FILE_NOT_FOUND) {
            jail->stats.denied_operations++;
        }
        SDL_UnlockMutex(jail->lock);
        return WIN_SetError("Failed to open copy destination in jailed storage");
    }
    const bool existed = (disposition == OPEN_EXISTING) || (disposition == OPEN_ALWAYS && open_err == ERROR_ALREADY_EXISTS);
    BY_HANDLE_FILE_INFORMATION dst_bhfi;
    if (!JailedWin_VerifyHandleConfined(jail, hdst, false, false, true, &dst_bhfi)) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    if (src_bhfi.dwVolumeSerialNumber == dst_bhfi.dwVolumeSerialNumber &&
        src_bhfi.nFileIndexHigh == dst_bhfi.nFileIndexHigh &&
        src_bhfi.nFileIndexLow == dst_bhfi.nFileIndexLow) {
        CloseHandle(hdst);
        CloseHandle(hsrc);
        SDL_UnlockMutex(jail->lock);
        return true; /* Copying file onto itself is a safe no-op */
    }
    const Uint64 old_size = existed ? ((((Uint64)dst_bhfi.nFileSizeHigh) << 32) | (Uint64)dst_bhfi.nFileSizeLow) : 0u;
    Uint64 new_total = (jail->stats.bytes_used >= old_size) ? (jail->stats.bytes_used - old_size) : 0u;
    if (new_total > SDL_MAX_UINT64 - src_size) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage quota arithmetic overflow");
    }
    new_total += src_size;
    if (jail->config.max_total_bytes > 0 && new_total > jail->config.max_total_bytes) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage quota exceeded during copy");
    }
    if (!existed && jail->config.max_files > 0 && jail->stats.file_count >= jail->config.max_files) {
        (void)JailedWin_DeleteByHandle(hdst);
        CloseHandle(hdst);
        CloseHandle(hsrc);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage max_files limit exceeded during copy");
    }

    const size_t alloc_size = (src_size > 0 && src_size < chunk_cap) ? (size_t)src_size : chunk_cap;
    if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size)) {
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    Uint8 *buf = (Uint8 *)SDL_malloc(alloc_size);
    if (!buf) {
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        SDL_UnlockMutex(jail->lock);
        return false;
    }

    LARGE_INTEGER zero_pos;
    zero_pos.QuadPart = 0;
    if (!SetFilePointerEx(hdst, zero_pos, NULL, FILE_BEGIN) || !SetEndOfFile(hdst)) {
        SDL_free(buf);
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
        if (!existed) {
            (void)JailedWin_DeleteByHandle(hdst);
        }
        CloseHandle(hdst);
        CloseHandle(hsrc);
        SDL_UnlockMutex(jail->lock);
        return WIN_SetError("Failed to truncate copy destination in jailed storage");
    }

    Uint64 remaining = src_size;
    Uint64 written_total = 0;
    ok = true;
    while (remaining > 0) {
        DWORD to_read = (remaining > (Uint64)alloc_size) ? (DWORD)alloc_size : (DWORD)remaining;
        DWORD got = 0;
        if (!ReadFile(hsrc, buf, to_read, &got, NULL) || got == 0) {
            SDL_SetError("Short read from jailed storage file during copy");
            ok = false;
            break;
        }
        DWORD off = 0;
        while (off < got) {
            DWORD wrote = 0;
            if (!WriteFile(hdst, buf + off, got - off, &wrote, NULL) || wrote == 0) {
                WIN_SetError("WriteFile failed during jailed storage copy");
                ok = false;
                break;
            }
            off += wrote;
            written_total += wrote;
        }
        if (!ok) {
            break;
        }
        remaining -= got;
    }

    SDL_free(buf);
    SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
    CloseHandle(hdst);
    CloseHandle(hsrc);
    jail->stats.bytes_used = (jail->stats.bytes_used >= old_size ? (jail->stats.bytes_used - old_size) : 0u) + written_total;
    if (!existed) {
        jail->stats.file_count++;
    }
    SDL_UnlockMutex(jail->lock);
    return ok;
#elif defined(SDL_JAILED_STORAGE_POSIX)
    JailedPathComponents old_c, new_c;
    if (!Jailed_ParsePath(jail, oldpath, false, &old_c)) {
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    if (!Jailed_ParsePath(jail, newpath, false, &new_c)) {
        Jailed_FreeComponents(&old_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    int old_parent = JailedPosix_WalkParentDirFd(jail, &old_c, old_c.count - 1u);
    if (old_parent < 0) {
        Jailed_FreeComponents(&old_c);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    int src_fd = JailedPosix_OpenLeaf(jail, old_parent, old_c.parts[old_c.count - 1u], O_RDONLY | O_NONBLOCK, 0, false);
    close(old_parent);
    Jailed_FreeComponents(&old_c);
    if (src_fd < 0) {
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    struct stat src_st;
    if (fstat(src_fd, &src_st) != 0 || !S_ISREG(src_st.st_mode)) {
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage copy source is not a regular file");
    }
    if ((jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 && src_st.st_nlink > 1) {
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.escape_attempts_blocked++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage blocked copy of hardlinked file");
    }
    const Uint64 src_size = (src_st.st_size > 0) ? (Uint64)src_st.st_size : 0u;
    if (jail->config.max_file_size > 0 && src_size > jail->config.max_file_size) {
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Copy source exceeds jailed storage max_file_size");
    }
    {
        int fl = fcntl(src_fd, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK) != 0) {
            (void)fcntl(src_fd, F_SETFL, fl & ~O_NONBLOCK);
        }
    }

    int new_parent = JailedPosix_WalkParentDirFd(jail, &new_c, new_c.count - 1u);
    if (new_parent < 0) {
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    const char *dst_leaf = new_c.parts[new_c.count - 1u];
    const bool allow_write = ((jail->config.capabilities & SDL_STORAGE_CAP_WRITE) != 0);
    const bool allow_create = ((jail->config.capabilities & SDL_STORAGE_CAP_CREATE) != 0);
    bool existed = false;
    int dst_fd = -1;
    if (allow_create && !allow_write) {
        dst_fd = JailedPosix_OpenLeaf(jail, new_parent, dst_leaf, O_WRONLY | O_CREAT | O_EXCL | O_NONBLOCK, 0600, true);
    } else if (!allow_create && allow_write) {
        dst_fd = JailedPosix_OpenLeaf(jail, new_parent, dst_leaf, O_WRONLY | O_NONBLOCK, 0600, false);
        existed = (dst_fd >= 0);
    } else {
        dst_fd = JailedPosix_OpenLeaf(jail, new_parent, dst_leaf, O_WRONLY | O_CREAT | O_EXCL | O_NONBLOCK, 0600, true);
        if (dst_fd < 0 && errno == EEXIST) {
            dst_fd = JailedPosix_OpenLeaf(jail, new_parent, dst_leaf, O_WRONLY | O_NONBLOCK, 0600, false);
            existed = (dst_fd >= 0);
        }
    }
    if (dst_fd < 0) {
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    struct stat dst_st;
    if (fstat(dst_fd, &dst_st) != 0 || !S_ISREG(dst_st.st_mode)) {
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage copy destination is not a regular file");
    }
    if ((jail->config.flags & SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS) != 0 && dst_st.st_nlink > 1) {
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.escape_attempts_blocked++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage blocked copy to hardlinked file");
    }
    if (src_st.st_dev == dst_st.st_dev && src_st.st_ino == dst_st.st_ino) {
        close(dst_fd);
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return true;
    }
    const Uint64 old_size = existed && dst_st.st_size > 0 ? (Uint64)dst_st.st_size : 0u;
    Uint64 new_total = (jail->stats.bytes_used >= old_size) ? (jail->stats.bytes_used - old_size) : 0u;
    if (new_total > SDL_MAX_UINT64 - src_size) {
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage quota arithmetic overflow");
    }
    new_total += src_size;
    if (jail->config.max_total_bytes > 0 && new_total > jail->config.max_total_bytes) {
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage quota exceeded during copy");
    }
    if (!existed && jail->config.max_files > 0 && jail->stats.file_count >= jail->config.max_files) {
        close(dst_fd);
        unlinkat(new_parent, dst_leaf, 0);
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("Jailed storage max_files limit exceeded during copy");
    }
    {
        int fl = fcntl(dst_fd, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK) != 0) {
            (void)fcntl(dst_fd, F_SETFL, fl & ~O_NONBLOCK);
        }
    }

    const size_t alloc_size = (src_size > 0 && src_size < chunk_cap) ? (size_t)src_size : chunk_cap;
    if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size)) {
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        jail->stats.denied_operations++;
        SDL_UnlockMutex(jail->lock);
        return false;
    }
    Uint8 *buf = (Uint8 *)SDL_malloc(alloc_size);
    if (!buf) {
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return false;
    }

    if (ftruncate(dst_fd, 0) != 0) {
        SDL_free(buf);
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
        close(dst_fd);
        if (!existed) {
            unlinkat(new_parent, dst_leaf, 0);
        }
        close(new_parent);
        close(src_fd);
        Jailed_FreeComponents(&new_c);
        SDL_UnlockMutex(jail->lock);
        return SDL_SetError("ftruncate failed during jailed storage copy");
    }
    close(new_parent);
    Jailed_FreeComponents(&new_c);

    Uint64 remaining = src_size;
    Uint64 written_total = 0;
    ok = true;
    while (remaining > 0) {
        size_t to_read = (remaining > (Uint64)alloc_size) ? alloc_size : (size_t)remaining;
        ssize_t got = read(src_fd, buf, to_read);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            SDL_SetError("Short read from jailed storage file during copy");
            ok = false;
            break;
        }
        size_t off = 0;
        while (off < (size_t)got) {
            ssize_t wrote = write(dst_fd, buf + off, (size_t)got - off);
            if (wrote < 0 && errno == EINTR) {
                continue;
            }
            if (wrote <= 0) {
                SDL_SetError("Write failed during jailed storage copy");
                ok = false;
                break;
            }
            off += (size_t)wrote;
            written_total += (Uint64)wrote;
        }
        if (!ok) {
            break;
        }
        remaining -= (Uint64)got;
    }

    SDL_free(buf);
    SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_STORAGE, (Uint64)alloc_size);
    close(dst_fd);
    close(src_fd);
    jail->stats.bytes_used = (jail->stats.bytes_used >= old_size ? (jail->stats.bytes_used - old_size) : 0u) + written_total;
    if (!existed) {
        jail->stats.file_count++;
    }
    SDL_UnlockMutex(jail->lock);
    return ok;
#else
    (void)oldpath;
    (void)newpath;
    (void)chunk_cap;
    ok = SDL_Unsupported();
    SDL_UnlockMutex(jail->lock);
    return ok;
#endif
}

static bool SDLCALL JAILED_Enumerate(
    void *userdata,
    const char *path,
    SDL_EnumerateDirectoryCallback callback,
    void *callback_userdata)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
#if defined(SDL_PLATFORM_WINDOWS)
    bool ok = JailedWin_Enumerate(jail, path, callback, callback_userdata);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    bool ok = JailedPosix_Enumerate(jail, path, callback, callback_userdata);
#else
    (void)path;
    (void)callback;
    (void)callback_userdata;
    bool ok = SDL_Unsupported();
#endif
    SDL_UnlockMutex(jail->lock);
    return ok;
}

static Uint64 SDLCALL JAILED_SpaceRemaining(void *userdata)
{
    JailedStorageData *jail = (JailedStorageData *)userdata;
    SDL_LockMutex(jail->lock);
    Uint64 rem = SDL_MAX_UINT64;
    if (jail->config.max_total_bytes > 0) {
        rem = (jail->stats.bytes_used < jail->config.max_total_bytes)
                  ? (jail->config.max_total_bytes - jail->stats.bytes_used)
                  : 0u;
    }
    SDL_UnlockMutex(jail->lock);
    return rem;
}

/* ============================================================================
 * Public Jailed Storage Entry Points
 * ============================================================================ */

SDL_Storage *SDL_OpenJailedStorage(const char *root_path, const SDL_JailedStorageConfig *config)
{
    CHECK_PARAM(root_path == NULL || root_path[0] == '\0') {
        SDL_InvalidParamError("root_path");
        return NULL;
    }

    SDL_JailedStorageConfig cfg;
    if (config) {
        cfg = *config;
    } else {
        SDL_zero(cfg);
    }

    if (cfg.capabilities == 0) {
        cfg.capabilities = SDL_STORAGE_CAP_READ | SDL_STORAGE_CAP_ENUMERATE;
    }
    cfg.flags |= SDL_JAILED_STORAGE_FLAG_NO_SYMLINKS;
    if (cfg.max_path_depth == 0) {
        cfg.max_path_depth = JAILED_DEFAULT_MAX_DEPTH;
    } else if (cfg.max_path_depth > JAILED_HARD_MAX_DEPTH) {
        cfg.max_path_depth = JAILED_HARD_MAX_DEPTH;
    }

    /* Strip trailing path separators (preserving "/" or "X:\") so "symlink/"
     * or "junction\" cannot bypass O_NOFOLLOW / FILE_FLAG_OPEN_REPARSE_POINT checks. */
    char *norm_root = SDL_strdup(root_path);
    if (!norm_root) {
        return NULL;
    }
    size_t rlen = SDL_strlen(norm_root);
    while (rlen > 1u && (norm_root[rlen - 1u] == '/' || norm_root[rlen - 1u] == '\\')) {
#if defined(SDL_PLATFORM_WINDOWS)
        if (rlen == 3u && norm_root[1] == ':') {
            break;
        }
#endif
        norm_root[--rlen] = '\0';
    }

    /* Check root_path without following symlinks first */
    SDL_PropertiesID pi_props = SDL_CreateProperties();
    if (!pi_props) {
        SDL_free(norm_root);
        return NULL;
    }
    SDL_SetBooleanProperty(pi_props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, false);

    SDL_PathInfo root_info;
    SDL_zero(root_info);
    bool exists = SDL_GetPathInfoWithProperties(norm_root, &root_info, pi_props);
    SDL_DestroyProperties(pi_props);

    if (!exists) {
        if ((cfg.flags & SDL_JAILED_STORAGE_FLAG_CREATE_ROOT) == 0) {
            SDL_free(norm_root);
            SDL_SetError("Jailed storage root_path does not exist");
            return NULL;
        }
        if (!SDL_CreateDirectory(norm_root)) {
            SDL_free(norm_root);
            return NULL;
        }
    } else if (root_info.type != SDL_PATHTYPE_DIRECTORY) {
        SDL_free(norm_root);
        SDL_SetError("Jailed storage root_path must be a real directory (not a symlink or file)");
        return NULL;
    }

    char *canonical = SDL_realpath(norm_root);
    if (!canonical) {
        SDL_free(norm_root);
        return NULL;
    }

    JailedStorageData *jail = (JailedStorageData *)SDL_calloc(1, sizeof(JailedStorageData));
    if (!jail) {
        SDL_free(norm_root);
        SDL_free(canonical);
        return NULL;
    }

    jail->lock = SDL_CreateMutex();
    if (!jail->lock) {
        SDL_free(norm_root);
        SDL_free(canonical);
        SDL_free(jail);
        return NULL;
    }

    jail->config = cfg;
    jail->canonical_root = canonical;
    jail->stats.max_total_bytes = cfg.max_total_bytes;
    jail->stats.max_files = cfg.max_files;

#if defined(SDL_PLATFORM_WINDOWS)
    WCHAR *wroot = WIN_UTF8ToStringW(norm_root);
    SDL_free(norm_root);
    if (!wroot) {
        JAILED_CloseStorage(jail);
        return NULL;
    }
    jail->root_handle = CreateFileW(
        wroot,
        FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL);
    SDL_free(wroot);
    if (jail->root_handle == INVALID_HANDLE_VALUE) {
        WIN_SetError("Failed to pin jailed storage root directory handle");
        JAILED_CloseStorage(jail);
        return NULL;
    }

    BY_HANDLE_FILE_INFORMATION bhfi;
    SDL_zero(bhfi);
    if (!GetFileInformationByHandle(jail->root_handle, &bhfi) ||
        (bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (bhfi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        SDL_SetError("Jailed storage root_path is a reparse point/junction or not a directory");
        JAILED_CloseStorage(jail);
        return NULL;
    }

    jail->win_root_final = JailedWin_GetFinalPath(jail->root_handle);
    if (!jail->win_root_final) {
        WIN_SetError("Failed to resolve canonical root directory path");
        JAILED_CloseStorage(jail);
        return NULL;
    }
    jail->win_root_final_len = JailedWin_WcsLen(jail->win_root_final);
    JailedWin_ScanInitialQuota(jail, jail->win_root_final, 0);
#elif defined(SDL_JAILED_STORAGE_POSIX)
    jail->root_fd = open(norm_root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    SDL_free(norm_root);
    if (jail->root_fd < 0) {
        SDL_SetError("Failed to pin jailed storage root directory descriptor (errno=%d)", errno);
        JAILED_CloseStorage(jail);
        return NULL;
    }
    JailedPosix_ScanInitialQuota(jail, jail->root_fd, 0);
#else
    SDL_free(norm_root);
    JAILED_CloseStorage(jail);
    SDL_Unsupported();
    return NULL;
#endif

    SDL_StorageInterface iface;
    SDL_INIT_INTERFACE(&iface);
    iface.close = JAILED_CloseStorage;
    iface.ready = JAILED_Ready;
    iface.enumerate = JAILED_Enumerate;
    iface.info = JAILED_Info;
    iface.read_file = JAILED_ReadFile;
    iface.write_file = JAILED_WriteFile;
    iface.mkdir = JAILED_Mkdir;
    iface.remove = JAILED_Remove;
    iface.rename = JAILED_Rename;
    iface.copy = JAILED_Copy;
    iface.space_remaining = JAILED_SpaceRemaining;

    SDL_Storage *storage = SDL_OpenStorage(&iface, jail);
    if (!storage) {
        JAILED_CloseStorage(jail);
        return NULL;
    }
    return storage;
}

void SDL_JailedStorage_NoteEscapeAttempt(SDL_Storage *storage)
{
    JailedStorageData *jail = (JailedStorageData *)SDL_GetStorageInterfaceUserdata(storage, JAILED_CloseStorage);
    if (jail) {
        SDL_LockMutex(jail->lock);
        jail->stats.escape_attempts_blocked++;
        SDL_UnlockMutex(jail->lock);
    }
}

bool SDL_GetJailedStorageStats(SDL_Storage *storage, SDL_JailedStorageStats *stats)
{
    CHECK_PARAM(storage == NULL) {
        return SDL_InvalidParamError("storage");
    }
    CHECK_PARAM(stats == NULL) {
        return SDL_InvalidParamError("stats");
    }

    JailedStorageData *jail = (JailedStorageData *)SDL_GetStorageInterfaceUserdata(storage, JAILED_CloseStorage);
    if (!jail) {
        return SDL_SetError("Storage handle was not opened with SDL_OpenJailedStorage()");
    }

    SDL_LockMutex(jail->lock);
    *stats = jail->stats;
    SDL_UnlockMutex(jail->lock);
    return true;
}
