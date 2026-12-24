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
        SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_SURFACE, 8u * 1024u * 1024u);
        g_initialized = true;
    }

    if (!data || size == 0 || size > 256u * 1024u) {
        return 0;
    }

    SDL_IOStream *io = SDL_IOFromConstMem(data, size);
    if (io) {
        SDL_Surface *surf = SDL_LoadBMP_IO(io, true);
        if (surf) {
            if (surf->w > 0 && surf->h > 0 && (Uint64)surf->w * (Uint64)surf->h <= 65536u) {
                (void)SDL_SetSurfaceRLE(surf, true);
                SDL_Surface *dst = SDL_CreateSurface(SDL_min(surf->w, 64), SDL_min(surf->h, 64), SDL_PIXELFORMAT_RGBA32);
                if (dst) {
                    (void)SDL_BlitSurface(surf, NULL, dst, NULL);
                    SDL_DestroySurface(dst);
                }
            }
            SDL_DestroySurface(surf);
        }
    }

    /* Also exercise the strict in-process sandboxed BMP decoder path */
    {
        SDL_IOStream *sio = SDL_IOFromConstMem(data, size);
        if (sio) {
            SDL_SandboxDecodeConfig opts;
            SDL_zero(opts);
            opts.max_input_bytes = 256u * 1024u;
            opts.max_output_bytes = 4u * 1024u * 1024u;
            opts.max_width = 2048;
            opts.max_height = 2048;
            opts.flags = SDL_SANDBOX_DECODE_IN_PROCESS;
            SDL_Surface *ssurf = SDL_LoadBMPSandboxed_IO(sio, true, &opts);
            if (ssurf) {
                SDL_DestroySurface(ssurf);
            }
        }
    }

    return 0;
}
