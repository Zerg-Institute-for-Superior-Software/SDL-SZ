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

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size);

static bool g_initialized = false;

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size)
{
    if (!g_initialized) {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            return 0;
        }
        g_initialized = true;
    }

    if (!data || size == 0 || size > 16384u) {
        return 0;
    }

    char *str = (char *)SDL_malloc(size + 1u);
    if (!str) {
        return 0;
    }
    SDL_memcpy(str, data, size);
    str[size] = '\0';

    (void)SDL_AddGamepadMapping(str);
    SDL_free(str);

    SDL_IOStream *io = SDL_IOFromConstMem(data, size);
    if (io) {
        (void)SDL_AddGamepadMappingsFromIO(io, true);
    }

    if (size >= 32u) {
        char guid_str[33];
        SDL_memcpy(guid_str, data, 32u);
        guid_str[32] = '\0';
        SDL_GUID guid = SDL_StringToGUID(guid_str);
        char *mapped = SDL_GetGamepadMappingForGUID(guid);
        SDL_free(mapped);
    }

    return 0;
}
