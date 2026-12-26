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

#ifndef SDL_sysstorage_h_
#define SDL_sysstorage_h_

#include "SDL_internal.h"

typedef struct TitleStorageBootStrap
{
    const char *name;
    const char *desc;
    SDL_Storage *(*create)(const char *, SDL_PropertiesID);
} TitleStorageBootStrap;

typedef struct UserStorageBootStrap
{
    const char *name;
    const char *desc;
    SDL_Storage *(*create)(const char *, const char *, SDL_PropertiesID);
} UserStorageBootStrap;

// Not all of these are available in a given build. Use #ifdefs, etc.

extern TitleStorageBootStrap GENERIC_titlebootstrap;
// Steam does not have title storage APIs

extern UserStorageBootStrap GENERIC_userbootstrap;
extern UserStorageBootStrap PRIVATE_userbootstrap;
extern UserStorageBootStrap STEAM_userbootstrap;

extern SDL_Storage *GENERIC_OpenFileStorage(const char *path);

// Works like SDL_SYS_GetDirectoryID(). Fails for a storage that isn't from the generic driver.
extern bool GENERIC_GetStorageDirectoryID(const SDL_StorageInterface *iface, void *userdata, const char *path, Uint64 *device, Uint64 *inode);

// Resolves the OS filesystem path for a generic storage container, or returns NULL for non-generic backends.
extern char *GENERIC_GetStorageFullPath(const SDL_StorageInterface *iface, void *userdata, const char *path);

// Validate a relative storage path/subpath without touching jail counters.
extern bool SDL_ValidateStorageSubpath(const char *path, const char *name);

// Safely returns storage->userdata only when storage->iface.close matches expected_close.
extern void *SDL_GetStorageInterfaceUserdata(SDL_Storage *storage, bool (SDLCALL *expected_close)(void *));
extern void SDL_JailedStorage_NoteEscapeAttempt(SDL_Storage *storage);

#endif // SDL_sysstorage_h_
