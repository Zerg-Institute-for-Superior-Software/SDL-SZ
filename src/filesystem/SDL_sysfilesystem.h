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

#ifndef SDL_sysfilesystem_h_
#define SDL_sysfilesystem_h_

// return a string that we can SDL_free(). It will be cached at the higher level.
extern char *SDL_SYS_GetBasePath(void);
extern char *SDL_SYS_GetExeName(void);
extern char *SDL_SYS_GetPrefPath(const char *org, const char *app);
extern char *SDL_SYS_GetCachePath(const char *org, const char *app);
extern char *SDL_SYS_GetUserFolder(SDL_Folder folder);
extern char *SDL_SYS_GetCurrentDirectory(void);
extern char *SDL_SYS_RealPath(const char *path);

extern bool SDL_SYS_EnumerateDirectory(const char *path, SDL_EnumerateDirectoryCallback cb, void *userdata);
extern bool SDL_SYS_RemovePath(const char *path);
extern bool SDL_SYS_RenamePath(const char *oldpath, const char *newpath);
extern bool SDL_SYS_CopyFile(const char *oldpath, const char *newpath);
extern bool SDL_SYS_CreateDirectory(const char *path);
extern bool SDL_SYS_GetPathInfo(const char *path, SDL_PathInfo *info);
extern bool SDL_SYS_GetPathInfoWithOptions(const char *path, SDL_PathInfo *info, bool follow_symlinks);
extern SDL_IOStream *SDL_SYS_CreateSafeTempFile(void);
extern char *SDL_SYS_CreateTempDirectory(void);
extern SDL_MemoryMappedFile *SDL_SYS_MemoryMapFile(const char *file, size_t offset);
extern bool SDL_SYS_UnmapMemoryFile(SDL_MemoryMappedFile *mmfile);
extern const void *SDL_SYS_GetMemoryMappedData(const SDL_MemoryMappedFile *mmfile, size_t *datasize);

extern bool SDL_SYS_AddPathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata);
extern void SDL_SYS_RemovePathWatch(const char *path, SDL_PathWatchCallback cb, void *userdata);
extern void SDL_SYS_QuitPathWatch(void);
extern void SDL_SendPathWatchEvent(SDL_EventType event_type, const char *path);

#if defined(SDL_FSOPS_POSIX) || defined(SDL_FSOPS_WINDOWS)
#define HAVE_DIRECTORY_ID
// Every path that leads to the same directory has the same ID. Fails if the filesystem doesn't have such a thing.
extern bool SDL_SYS_GetDirectoryID(const char *path, Uint64 *device, Uint64 *inode);
#endif

typedef bool (*SDL_GlobEnumeratorFunc)(const char *path, SDL_EnumerateDirectoryCallback cb, void *cbuserdata, void *userdata);
typedef bool (*SDL_GlobGetPathInfoFunc)(const char *path, SDL_PathInfo *info, void *userdata);
typedef bool (*SDL_GlobGetDirectoryIDFunc)(const char *path, Uint64 *device, Uint64 *inode, void *userdata);
// `getdirectoryid` works like SDL_SYS_GetDirectoryID(), and is NULL if there is no way to tell that two paths lead to the same directory.
extern char **SDL_InternalGlobDirectory(const char *path, const char *pattern, SDL_GlobFlags flags, int *count, SDL_GlobEnumeratorFunc enumerator, SDL_GlobGetPathInfoFunc getpathinfo, SDL_GlobGetDirectoryIDFunc getdirectoryid, void *userdata);

#endif

