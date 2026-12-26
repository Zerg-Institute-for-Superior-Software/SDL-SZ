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

#include "SDL_filesystem_c.h"
#include "SDL_sysfilesystem.h"
#include "../events/SDL_events_c.h"
#include "../stdlib/SDL_sysstdlib.h"

bool SDL_RemovePath(const char *path)
{
    CHECK_PARAM(!path) {
        return SDL_InvalidParamError("path");
    }
    return SDL_SYS_RemovePath(path);
}

bool SDL_RenamePath(const char *oldpath, const char *newpath)
{
    CHECK_PARAM(!oldpath) {
        return SDL_InvalidParamError("oldpath");
    }
    CHECK_PARAM(!newpath) {
        return SDL_InvalidParamError("newpath");
    }
    return SDL_SYS_RenamePath(oldpath, newpath);
}

bool SDL_CopyFile(const char *oldpath, const char *newpath)
{
    CHECK_PARAM(!oldpath) {
        return SDL_InvalidParamError("oldpath");
    }
    CHECK_PARAM(!newpath) {
        return SDL_InvalidParamError("newpath");
    }
    return SDL_SYS_CopyFile(oldpath, newpath);
}

#ifdef SDL_PLATFORM_WINDOWS
static bool IsPathSeparator(char ch)
{
    return (ch == '/') || (ch == '\\');
}

// Find the end of the part that can't be created: a drive letter, the root of the current drive, or the server and
// share of a network path. "\\?\C:\" and "\\.\C:\" have the same form as a server and a share.
static char *SkipPathRoot(char *path)
{
    char *ptr = path;
    if (path[0] && (path[1] == ':')) {
        ptr += 2;
    } else if (IsPathSeparator(path[0]) && IsPathSeparator(path[1])) {
        ptr += 2;
        if ((*ptr == '?' || *ptr == '.') && IsPathSeparator(ptr[1]) &&
            (SDL_strncasecmp(ptr + 2, "UNC", 3) == 0) && IsPathSeparator(ptr[5])) {
            ptr += 6;  // the server comes after "\\?\UNC\".
        }
        for (int i = 0; (i < 2) && *ptr; i++) {
            while (*ptr && !IsPathSeparator(*ptr)) {
                ptr++;
            }
            if (*ptr) {
                ptr++;
            }
        }
    }
    while (IsPathSeparator(*ptr)) {
        ptr++;
    }
    return ptr;
}
#endif

bool SDL_CreateDirectory(const char *path)
{
    CHECK_PARAM(!path) {
        return SDL_InvalidParamError("path");
    }

    bool retval = SDL_SYS_CreateDirectory(path);
    if (!retval && *path) {  // maybe we're missing parent directories?
        char *parents = SDL_strdup(path);
        if (!parents) {
            return false;  // oh well.
        }

        // in case there was a separator at the end of the path and it was
        // upsetting something, chop it off.
        const size_t slen = SDL_strlen(parents);
        #ifdef SDL_PLATFORM_WINDOWS
        if ((parents[slen - 1] == '/') || (parents[slen - 1] == '\\'))
        #else
        if (parents[slen - 1] == '/')
        #endif
        {
            parents[slen - 1] = '\0';
            retval = SDL_SYS_CreateDirectory(parents);
        }

        if (!retval) {
            #ifdef SDL_PLATFORM_WINDOWS
            char *ptr = SkipPathRoot(parents);
            #else
            char *ptr = parents;
            #endif
            for (; *ptr; ptr++) {
                const char ch = *ptr;
                #ifdef SDL_PLATFORM_WINDOWS
                const bool issep = IsPathSeparator(ch);
                #else
                const bool issep = (ch == '/');
                if (issep && ((ptr - parents) == 0)) {
                    continue; // it's just the root directory, skip it.
                }
                #endif

                if (issep) {
                    *ptr = '\0';
                    // (this does not fail if the path already exists as a directory.)
                    retval = SDL_SYS_CreateDirectory(parents);
                    if (!retval) {  // still failing when making parents? Give up.
                        break;
                    }
                    *ptr = ch;
                }
            }

            // last chance: did it work this time?
            retval = SDL_SYS_CreateDirectory(parents);
        }

        SDL_free(parents);
    }
    return retval;
}

bool SDL_EnumerateDirectory(const char *path, SDL_EnumerateDirectoryCallback callback, void *userdata)
{
    CHECK_PARAM(!path) {
        return SDL_InvalidParamError("path");
    }
    CHECK_PARAM(!callback) {
        return SDL_InvalidParamError("callback");
    }
    return SDL_SYS_EnumerateDirectory(path, callback, userdata);
}

bool SDL_GetPathInfoWithProperties(const char *path, SDL_PathInfo *info, SDL_PropertiesID props)
{
    SDL_PathInfo dummy;

    if (!info) {
        info = &dummy;
    }
    SDL_zerop(info);

    CHECK_PARAM(!path) {
        return SDL_InvalidParamError("path");
    }

    const bool follow_symlinks = SDL_GetBooleanProperty(props, SDL_PROP_PATH_INFO_FOLLOW_SYMLINKS_BOOLEAN, true);
    return SDL_SYS_GetPathInfoWithOptions(path, info, follow_symlinks);
}

bool SDL_GetPathInfo(const char *path, SDL_PathInfo *info)
{
    return SDL_GetPathInfoWithProperties(path, info, 0);
}

static bool EverythingMatch(const char *pattern, const char *str, bool *matched_to_dir)
{
    SDL_assert(pattern == NULL);
    SDL_assert(str != NULL);
    SDL_assert(matched_to_dir != NULL);

    *matched_to_dir = true;
    return true;  // everything matches!
}

// this is just '*' and '?', with '/' matching nothing.
static bool WildcardMatch(const char *pattern, const char *str, bool *matched_to_dir)
{
    SDL_assert(pattern != NULL);
    SDL_assert(str != NULL);
    SDL_assert(matched_to_dir != NULL);

    const char *str_backtrack = NULL;
    const char *pattern_backtrack = NULL;
    char sch_backtrack = 0;
    char sch = *str;
    char pch = *pattern;

    while (sch) {
        if (pch == '*') {
            str_backtrack = str;
            pattern_backtrack = ++pattern;
            sch_backtrack = sch;
            pch = *pattern;
        } else if (pch == sch) {
            if (pch == '/') {
                str_backtrack = pattern_backtrack = NULL;
            }
            sch = *(++str);
            pch = *(++pattern);
        } else if ((pch == '?') && (sch != '/')) {  // end of string (checked at `while`) or path separator do not match '?'.
            do {
                sch = *(++str);
            } while ((sch & 0xC0) == 0x80);  // '?' matches a whole character, so skip the rest of its UTF-8 bytes, too.
            pch = *(++pattern);
        } else if (!pattern_backtrack || (sch_backtrack == '/')) { // we didn't have a match. Are we in a '*' and NOT on a path separator? Keep going. Otherwise, fail.
            *matched_to_dir = false;
            return false;
        } else {  // still here? Wasn't a match, but we're definitely in a '*' pattern.
            str = ++str_backtrack;
            pattern = pattern_backtrack;
            sch_backtrack = sch;
            sch = *str;
            pch = *pattern;
        }

        #ifdef SDL_PLATFORM_WINDOWS
        if (sch == '\\') {
            sch = '/';
        }
        #endif
    }

    // '*' at the end can be ignored, they are allowed to match nothing.
    while (pch == '*') {
        pch = *(++pattern);
    }

    *matched_to_dir = (pch == '/');  // end of string and the pattern failed at a '/'? We should descend into this directory.

    return (pch == '\0');  // survived the whole pattern? That's a match!
}

static char NormalizeGlobChar(char ch)
{
#ifdef SDL_PLATFORM_WINDOWS
    return (ch == '\\') ? '/' : ch;
#else
    return ch;
#endif
}

// Recursive glob matcher supporting `**` (cross-directory wildcard), `*` (single segment), and `?` (single UTF-8 codepoint).
// Sets `*matched_to_dir = true` whenever descending into `str/` could match `pattern`.
static bool RecursiveWildcardMatchImpl(const char *p, const char *s, bool *matched_to_dir, int depth)
{
    if (depth > 256) {
        return false;
    }

    while (true) {
        // Collapse consecutive "**/" segments to prevent exponential backtracking.
        while (p[0] == '*' && p[1] == '*' && p[2] == '/' && p[3] == '*' && p[4] == '*' && p[5] == '/') {
            p += 3;
        }

        if (p[0] == '*' && p[1] == '*') {
            // Skip any extra '*' beyond "**".
            const char *after = p + 2;
            while (*after == '*') {
                ++after;
            }

            if (*after == '\0') {
                // Trailing "**" matches everything at or beneath this path.
                *matched_to_dir = true;
                return true;
            }

            if (*after == '/') {
                // "**/" matches zero or more complete directory segments.
                const char *rest = after + 1;
                if (RecursiveWildcardMatchImpl(rest, s, matched_to_dir, depth + 1)) {
                    return true;
                }
                if (*s == '\0') {
                    // Directory `s` itself: descending into `s/` allows "**/" to match deeper entries.
                    *matched_to_dir = true;
                    return false;
                }
                // Advance past the current path segment (up to and including next '/').
                const char *seg = s;
                while (*seg && NormalizeGlobChar(*seg) != '/') {
                    ++seg;
                }
                if (*seg == '\0') {
                    // `s` is a single segment; descending into `s/` may still match `**/rest`.
                    *matched_to_dir = true;
                    return false;
                }
                // Consume the segment and its trailing '/', then retry "**/" on the remainder.
                s = seg + 1;
                continue;
            }

            // General "**<suffix>" (e.g., "**.txt"): matches any sequence including '/'.
            if (RecursiveWildcardMatchImpl(after, s, matched_to_dir, depth + 1)) {
                return true;
            }
            if (*s == '\0') {
                *matched_to_dir = true;
                return false;
            }
            ++s;
            continue;
        }

        if (*p == '*') {
            while (p[1] == '*') {
                ++p;
            }
            ++p;
            // Single '*' matches zero or more non-'/' characters.
            const char *cur = s;
            while (true) {
                if (RecursiveWildcardMatchImpl(p, cur, matched_to_dir, depth + 1)) {
                    return true;
                }
                if (*cur == '\0' || NormalizeGlobChar(*cur) == '/') {
                    break;
                }
                ++cur;
            }
            return false;
        }

        if (*s == '\0') {
            if (*p == '/') {
                *matched_to_dir = true;
            }
            return (*p == '\0');
        }

        const char sch = NormalizeGlobChar(*s);
        if (*p == '?') {
            if (sch == '/') {
                return false;
            }
            ++p;
            do {
                ++s;
            } while ((*s & 0xC0) == 0x80);
            continue;
        }

        if (*p == sch) {
            ++p;
            ++s;
            continue;
        }

        return false;
    }
}

static bool RecursiveWildcardMatch(const char *pattern, const char *str, bool *matched_to_dir)
{
    SDL_assert(pattern != NULL);
    SDL_assert(str != NULL);
    SDL_assert(matched_to_dir != NULL);

    *matched_to_dir = false;
    return RecursiveWildcardMatchImpl(pattern, str, matched_to_dir, 0);
}


// Note that this will currently encode illegal codepoints: UTF-16 surrogates, 0xFFFE, and 0xFFFF.
// and a codepoint > 0x10FFFF will fail the same as if there wasn't enough memory.
// clean this up if you want to move this to SDL_string.c.
static size_t EncodeCodepointToUtf8(char *ptr, Uint32 cp, size_t remaining)
{
    if (cp < 0x80) {  // fits in a single UTF-8 byte.
        if (remaining) {
            *ptr = (char) cp;
            return 1;
        }
    } else if (cp < 0x800) {  // fits in 2 bytes.
        if (remaining >= 2) {
            ptr[0] = (char) ((cp >> 6) | 128 | 64);
            ptr[1] = (char) (cp & 0x3F) | 128;
            return 2;
        }
    } else if (cp < 0x10000) { // fits in 3 bytes.
        if (remaining >= 3) {
            ptr[0] = (char) ((cp >> 12) | 128 | 64 | 32);
            ptr[1] = (char) ((cp >> 6) & 0x3F) | 128;
            ptr[2] = (char) (cp & 0x3F) | 128;
            return 3;
        }
    } else if (cp <= 0x10FFFF) {  // fits in 4 bytes.
        if (remaining >= 4) {
            ptr[0] = (char) ((cp >> 18) | 128 | 64 | 32 | 16);
            ptr[1] = (char) ((cp >> 12) & 0x3F) | 128;
            ptr[2] = (char) ((cp >> 6) & 0x3F) | 128;
            ptr[3] = (char) (cp & 0x3F) | 128;
            return 4;
        }
    }

    return 0;
}

static char *CaseFoldUtf8String(const char *fname)
{
    SDL_assert(fname != NULL);
    const size_t allocation = (SDL_strlen(fname) + 1) * 3 * 4;
    char *result = (char *) SDL_malloc(allocation);  // lazy: just allocating the max needed.
    if (!result) {
        return NULL;
    }

    Uint32 codepoint;
    char *ptr = result;
    size_t remaining = allocation;
    while ((codepoint = SDL_StepUTF8(&fname, NULL)) != 0) {
        Uint32 folded[3];
        const int num_folded = SDL_CaseFoldUnicode(codepoint, folded);
        SDL_assert(num_folded > 0);
        SDL_assert(num_folded <= SDL_arraysize(folded));
        for (int i = 0; i < num_folded; i++) {
            SDL_assert(remaining > 0);
            const size_t rc = EncodeCodepointToUtf8(ptr, folded[i], remaining);
            SDL_assert(rc > 0);
            SDL_assert(rc < remaining);
            remaining -= rc;
            ptr += rc;
        }
    }

    SDL_assert(remaining > 0);
    remaining--;
    *ptr = '\0';

    if (remaining > 0) {
        SDL_assert(allocation > remaining);
        ptr = (char *)SDL_realloc(result, allocation - remaining);  // shrink it down.
        if (ptr) {  // shouldn't fail, but if it does, `result` is still valid.
            result = ptr;
        }
    }

    return result;
}


// The directories that we are currently inside of, starting with the innermost one.
typedef struct GlobParentDirectory
{
    Uint64 device;
    Uint64 inode;
    const struct GlobParentDirectory *next;
} GlobParentDirectory;

typedef struct GlobDirCallbackData
{
    bool (*matcher)(const char *pattern, const char *str, bool *matched_to_dir);
    const char *pattern;
    int num_entries;
    SDL_GlobFlags flags;
    SDL_GlobEnumeratorFunc enumerator;
    SDL_GlobGetPathInfoFunc getpathinfo;
    SDL_GlobGetDirectoryIDFunc getdirectoryid;
    void *fsuserdata;
    const GlobParentDirectory *parents;
    size_t basedirlen;
    SDL_IOStream *string_stream;
    bool is_recursive;
} GlobDirCallbackData;

static bool EnumerateGlobDirectory(GlobDirCallbackData *data, const char *path);

static SDL_EnumerationResult SDLCALL GlobDirectoryCallback(void *userdata, const char *dirname, const char *fname)
{
    SDL_assert(userdata != NULL);
    SDL_assert(dirname != NULL);
    SDL_assert(fname != NULL);

    //SDL_Log("GlobDirectoryCallback('%s', '%s')", dirname, fname);

    GlobDirCallbackData *data = (GlobDirCallbackData *) userdata;

    // !!! FIXME: if we're careful, we can keep a single buffer in `data` that we push and pop paths off the end of as we walk the tree,
    // !!! FIXME: and only casefold the new pieces instead of allocating and folding full paths for all of this.

    char *fullpath = NULL;
    if (SDL_asprintf(&fullpath, "%s%s", dirname, fname) < 0) {
        return SDL_ENUM_FAILURE;
    }

    const char *subpath = fullpath + data->basedirlen;

    char *folded = NULL;
    if (data->flags & SDL_GLOB_CASEINSENSITIVE) {
        folded = CaseFoldUtf8String(subpath);
        if (!folded) {
            SDL_free(fullpath);
            return SDL_ENUM_FAILURE;
        }
    }

    bool matched_to_dir = false;
    const bool matched = data->matcher(data->pattern, folded ? folded : subpath, &matched_to_dir);
    //SDL_Log("GlobDirectoryCallback: Considered %spath='%s' vs pattern='%s': %smatched (matched_to_dir=%s)", folded ? "(folded) " : "", folded ? folded : subpath, data->pattern, matched ? "" : "NOT ", matched_to_dir ? "TRUE" : "FALSE");
    SDL_free(folded);

    if (matched) {
        const size_t slen = SDL_strlen(subpath) + 1;
        if (SDL_WriteIO(data->string_stream, subpath, slen) != slen) {
            SDL_free(fullpath);
            return SDL_ENUM_FAILURE;  // stop enumerating, return failure to the app.
        }
        data->num_entries++;
    }

    SDL_EnumerationResult result = SDL_ENUM_CONTINUE;  // keep enumerating by default.
    if (matched_to_dir) {
        SDL_PathInfo info;
        if (data->getpathinfo(fullpath, &info, data->fsuserdata) && (info.type == SDL_PATHTYPE_DIRECTORY)) {
            //SDL_Log("GlobDirectoryCallback: Descending into subdir '%s'", fname);
            if (!EnumerateGlobDirectory(data, fullpath)) {
                result = SDL_ENUM_FAILURE;
            }
        }
    }

    SDL_free(fullpath);

    return result;
}

static bool EnumerateGlobDirectory(GlobDirCallbackData *data, const char *path)
{
    GlobParentDirectory current;

    // A non-recursive pattern can't match deeper than its path separator count,
    // but NULL or recursive `**` patterns must track visited directories to prevent symlink loops.
    if ((data->pattern && !data->is_recursive) || !data->getdirectoryid || !data->getdirectoryid(path, &current.device, &current.inode, data->fsuserdata)) {
        return data->enumerator(path, GlobDirectoryCallback, data, data->fsuserdata);
    }

    for (const GlobParentDirectory *i = data->parents; i; i = i->next) {
        if ((i->inode == current.inode) && (i->device == current.device)) {
            return true;  // this is a link to a directory that we are inside of, following it would never end.
        }
    }

    current.next = data->parents;
    data->parents = &current;
    const bool result = data->enumerator(path, GlobDirectoryCallback, data, data->fsuserdata);
    data->parents = current.next;
    return result;
}

char **SDL_InternalGlobDirectory(const char *path, const char *pattern, SDL_GlobFlags flags, int *count, SDL_GlobEnumeratorFunc enumerator, SDL_GlobGetPathInfoFunc getpathinfo, SDL_GlobGetDirectoryIDFunc getdirectoryid, void *userdata)
{
    int dummycount;
    if (!count) {
        count = &dummycount;
    }
    *count = 0;

    CHECK_PARAM(!path) {
        SDL_InvalidParamError("path");
        return NULL;
    }

    char *pathcpy = NULL;
    size_t pathlen = SDL_strlen(path);

    // if path ends with any slash, chop them off, so we don't confuse the pattern matcher later.
    #if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    if (SDL_strcmp(path, "assets://") == 0) {  // don't chop '//' off this if we're looking for the root of the asset tree.
        pathlen--;  // we'll add a 1 again later.
    } else
    #endif
    {
        if ((pathlen > 1) && ((path[pathlen-1] == '/') || (path[pathlen-1] == '\\'))) {
            pathcpy = SDL_strdup(path);
            if (!pathcpy) {
                return NULL;
            }
            char *ptr = &pathcpy[pathlen-1];
            while ((ptr > pathcpy) && ((*ptr == '/') || (*ptr == '\\'))) {
                *(ptr--) = '\0';
                --pathlen;
            }
            path = pathcpy;
        }
    }

    if (!pattern) {
        flags &= ~SDL_GLOB_CASEINSENSITIVE;  // avoid some unnecessary allocations and work later.
    }

    char *folded = NULL;
    if (flags & SDL_GLOB_CASEINSENSITIVE) {
        SDL_assert(pattern != NULL);
        folded = CaseFoldUtf8String(pattern);
        if (!folded) {
            SDL_free(pathcpy);
            return NULL;
        }
    }

    GlobDirCallbackData data;
    SDL_zero(data);
    data.string_stream = SDL_IOFromDynamicMem();
    if (!data.string_stream) {
        SDL_free(folded);
        SDL_free(pathcpy);
        return NULL;
    }

    if (!pattern) {
        data.matcher = EverythingMatch;  // no pattern? Everything matches.
    } else if (SDL_strstr(pattern, "**") != NULL) {
        data.matcher = RecursiveWildcardMatch;
        data.is_recursive = true;
    } else {
        data.matcher = WildcardMatch;
    }

    data.pattern = folded ? folded : pattern;
    data.flags = flags;
    data.enumerator = enumerator;
    data.getpathinfo = getpathinfo;
    data.getdirectoryid = getdirectoryid;
    data.fsuserdata = userdata;

    data.basedirlen = 0;
    if (*path) {
        if (SDL_strcmp(path, "/") == 0 || SDL_strcmp(path, "\\") == 0) {
            data.basedirlen = 1;
        } else {
            data.basedirlen = pathlen + 1; // +1 for the '/' we'll be adding.
        }
    }

    char **result = NULL;
    if (EnumerateGlobDirectory(&data, path)) {
        const size_t streamlen = (size_t) SDL_GetIOSize(data.string_stream);
        const size_t buflen = streamlen + ((data.num_entries + 1) * sizeof (char *));  // +1 for NULL terminator at end of array.
        result = (char **) SDL_malloc(buflen);
        if (result) {
            if (data.num_entries > 0) {
                Sint64 iorc = SDL_SeekIO(data.string_stream, 0, SDL_IO_SEEK_SET);
                SDL_assert(iorc == 0);  // this should never fail for a memory stream!
                char *ptr = (char *) (result + (data.num_entries + 1));
                iorc = SDL_ReadIO(data.string_stream, ptr, streamlen);
                SDL_assert(iorc == (Sint64) streamlen);  // this should never fail for a memory stream!
                for (int i = 0; i < data.num_entries; i++) {
                    result[i] = ptr;
                    ptr += SDL_strlen(ptr) + 1;
                }
            }
            result[data.num_entries] = NULL;  // NULL terminate the list.
            *count = data.num_entries;
        }
    }

    SDL_CloseIO(data.string_stream);
    SDL_free(folded);
    SDL_free(pathcpy);

    return result;
}

static bool GlobDirectoryGetPathInfo(const char *path, SDL_PathInfo *info, void *userdata)
{
    return SDL_GetPathInfo(path, info);
}

static bool GlobDirectoryEnumerator(const char *path, SDL_EnumerateDirectoryCallback cb, void *cbuserdata, void *userdata)
{
    return SDL_EnumerateDirectory(path, cb, cbuserdata);
}

#ifdef HAVE_DIRECTORY_ID
static bool GlobDirectoryGetID(const char *path, Uint64 *device, Uint64 *inode, void *userdata)
{
    return SDL_SYS_GetDirectoryID(path, device, inode);
}
#else
#define GlobDirectoryGetID NULL
#endif

char **SDL_GlobDirectory(const char *path, const char *pattern, SDL_GlobFlags flags, int *count)
{
    //SDL_Log("SDL_GlobDirectory('%s', '%s') ...", path, pattern);
    return SDL_InternalGlobDirectory(path, pattern, flags, count, GlobDirectoryEnumerator, GlobDirectoryGetPathInfo, GlobDirectoryGetID, NULL);
}


static char *CachedBasePath = NULL;

const char *SDL_GetBasePath(void)
{
    if (!CachedBasePath) {
        CachedBasePath = SDL_SYS_GetBasePath();
    }
    return CachedBasePath;
}


static char *CachedUserFolders[SDL_FOLDER_COUNT];

const char *SDL_GetUserFolder(SDL_Folder folder)
{
    const int idx = (int) folder;

    CHECK_PARAM((idx < 0) || (idx >= SDL_arraysize(CachedUserFolders))) {
        SDL_InvalidParamError("folder");
        return NULL;
    }

    if (!CachedUserFolders[idx]) {
        CachedUserFolders[idx] = SDL_SYS_GetUserFolder(folder);
    }
    return CachedUserFolders[idx];
}

static char *CachedExeName = NULL;
const char *SDL_GetExeName(void)
{
    if (!CachedExeName) {
        CachedExeName = SDL_SYS_GetExeName();
    }
    return CachedExeName;
}

char *SDL_GetPrefPath(const char *org, const char *app)
{
    CHECK_PARAM(!app) {
        SDL_InvalidParamError("app");
        return NULL;
    }

    // if org is NULL, just make it "" so backends don't have to check both.
    if (!org) {
        org = "";
    }

    return SDL_SYS_GetPrefPath(org, app);
}

char *SDL_GetCachePath(const char *org, const char *app)
{
    CHECK_PARAM(!app) {
        SDL_InvalidParamError("app");
        return NULL;
    }
    CHECK_PARAM(!org) {
        SDL_InvalidParamError("org");
        return NULL;
    }
    CHECK_PARAM(!*org) {
        SDL_InvalidParamError("org");
        return NULL;
    }
    return SDL_SYS_GetCachePath(org, app);
}

char *SDL_GetCurrentDirectory(void)
{
    return SDL_SYS_GetCurrentDirectory();
}

char *SDL_realpath(const char *path)
{
    CHECK_PARAM(!path || !*path) {
        SDL_InvalidParamError("path");
        return NULL;
    }
    return SDL_SYS_RealPath(path);
}

SDL_IOStream *SDL_CreateTempFile(void)
{
    return SDL_SYS_CreateSafeTempFile();
}

char *SDL_CreateTempDirectory(void)
{
    return SDL_SYS_CreateTempDirectory();
}

SDL_MemoryMappedFile *SDL_MemoryMapFile(const char *file, size_t offset)
{
    CHECK_PARAM(!file || !*file) {
        SDL_InvalidParamError("file");
        return NULL;
    }
    return SDL_SYS_MemoryMapFile(file, offset);
}

bool SDL_UnmapMemoryFile(SDL_MemoryMappedFile *mmfile)
{
    CHECK_PARAM(!mmfile) {
        return SDL_InvalidParamError("mmfile");
    }
    return SDL_SYS_UnmapMemoryFile(mmfile);
}

const void *SDL_GetMemoryMappedData(const SDL_MemoryMappedFile *mmfile, size_t *datasize)
{
    if (datasize) {
        *datasize = 0;
    }
    CHECK_PARAM(!mmfile) {
        SDL_InvalidParamError("mmfile");
        return NULL;
    }
    return SDL_SYS_GetMemoryMappedData(mmfile, datasize);
}

bool SDL_AddPathWatch(const char *path, SDL_PathWatchCallback callback, void *userdata)
{
    CHECK_PARAM(!path || !*path) {
        return SDL_InvalidParamError("path");
    }
    return SDL_SYS_AddPathWatch(path, callback, userdata);
}

void SDL_RemovePathWatch(const char *path, SDL_PathWatchCallback callback, void *userdata)
{
    CHECK_PARAM(!path || !*path) {
        return;
    }
    SDL_SYS_RemovePathWatch(path, callback, userdata);
}

void SDL_SendPathWatchEvent(SDL_EventType event_type, const char *path)
{
    if (SDL_EventEnabled(event_type)) {
        SDL_Event event;
        SDL_zero(event);
        event.type = event_type;
        event.common.timestamp = 0;
        if (path) {
            event.path_watch.path = SDL_CreateTemporaryString(path);
            if (!event.path_watch.path) {
                return;
            }
        }
        if (!SDL_PushEvent(&event)) {
            SDL_FreeTemporaryMemory();
        }
    }
}

void SDL_QuitPathWatch(void)
{
    SDL_SYS_QuitPathWatch();
}

void SDL_InitFilesystem(void)
{
}

void SDL_QuitFilesystem(void)
{
    SDL_free(CachedBasePath);
    CachedBasePath = NULL;

    SDL_free(CachedExeName);
    CachedExeName = NULL;

    for (int i = 0; i < SDL_arraysize(CachedUserFolders); i++) {
        if (CachedUserFolders[i]) {
            SDL_free(CachedUserFolders[i]);
            CachedUserFolders[i] = NULL;
        }
    }
}

