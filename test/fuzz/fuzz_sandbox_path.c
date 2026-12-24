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

#include <SDL3/SDL.h>
#include <stdlib.h> /* atexit */

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size);

static char *g_base_dir = NULL;
static char g_jail_dir[1024];
static char g_secret_path[1024];
static SDL_Storage *g_jail = NULL;
static const char g_secret_payload[] = "SDL_SZ_FUZZ_OUTSIDE_SECRET_DO_NOT_TOUCH";

static void fuzz_sandbox_cleanup(void)
{
    if (g_jail) {
        (void)SDL_CloseStorage(g_jail);
        g_jail = NULL;
    }
    if (g_base_dir) {
        (void)SDL_RemovePath(g_base_dir);
        SDL_free(g_base_dir);
        g_base_dir = NULL;
    }
}

static bool fuzz_sandbox_init(void)
{
    if (g_jail) {
        return true;
    }

    g_base_dir = SDL_CreateTempDirectory();
    if (!g_base_dir) {
        return false;
    }

    SDL_snprintf(g_jail_dir, sizeof(g_jail_dir), "%s/jail", g_base_dir);
    SDL_snprintf(g_secret_path, sizeof(g_secret_path), "%s/secret.txt", g_base_dir);

    if (!SDL_CreateDirectory(g_jail_dir)) {
        fuzz_sandbox_cleanup();
        return false;
    }

    if (!SDL_SaveFile(g_secret_path, g_secret_payload, sizeof(g_secret_payload) - 1u)) {
        fuzz_sandbox_cleanup();
        return false;
    }

    SDL_JailedStorageConfig policy;
    SDL_zero(policy);
    policy.capabilities = SDL_STORAGE_CAP_READ | SDL_STORAGE_CAP_WRITE | SDL_STORAGE_CAP_CREATE |
                          SDL_STORAGE_CAP_DELETE | SDL_STORAGE_CAP_ENUMERATE | SDL_STORAGE_CAP_MKDIR;
    policy.flags = SDL_JAILED_STORAGE_FLAG_NO_SYMLINKS | SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS;
    policy.max_file_size = 4096u;
    policy.max_total_bytes = 65536u;
    policy.max_files = 32u;

    g_jail = SDL_OpenJailedStorage(g_jail_dir, &policy);
    if (!g_jail) {
        fuzz_sandbox_cleanup();
        return false;
    }

    atexit(fuzz_sandbox_cleanup);
    return true;
}

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size)
{
    if (!data || size == 0 || size > 512u) {
        return 0;
    }

    if (!fuzz_sandbox_init()) {
        return 0;
    }

    char path[513];
    SDL_memcpy(path, data, size);
    path[size] = '\0';

    SDL_PathInfo info;
    SDL_zero(info);
    (void)SDL_GetStoragePathInfo(g_jail, path, &info);

    Uint64 fsize = 0;
    if (SDL_GetStorageFileSize(g_jail, path, &fsize) && fsize <= 4096u) {
        Uint8 rbuf[4096];
        if (SDL_ReadStorageFile(g_jail, path, rbuf, fsize)) {
            /* Must NEVER read outside secret file */
            if (fsize == sizeof(g_secret_payload) - 1u &&
                SDL_memcmp(rbuf, g_secret_payload, fsize) == 0) {
                SDL_TriggerBreakpoint();
            }
        }
    }

    /* Try write + remove on candidate path; must never escape to g_secret_path */
    static const Uint8 dummy_data[8] = { 'S', 'D', 'L', 'F', 'U', 'Z', 'Z', '!' };
    if (SDL_WriteStorageFile(g_jail, path, dummy_data, sizeof(dummy_data))) {
        (void)SDL_RemoveStoragePath(g_jail, path);
    }

    return 0;
}
