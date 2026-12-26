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

int LLVMFuzzerTestOneInput(const Uint8 *data, size_t size)
{
    if (!data || size == 0 || size > 256u * 1024u) {
        return 0;
    }

    /* 1. Offline validation of untrusted .sdlrec trace */
    {
        SDL_IOStream *io = SDL_IOFromConstMem(data, size);
        if (io) {
            SDL_FlightRecorderStats stats;
            SDL_zero(stats);
            if (SDL_ValidateFlightRecordingIO(io, true, &stats)) {
                (void)stats;
            }
        }
    }

    /* 2. Full replay parser & playback step on untrusted stream */
    {
        SDL_IOStream *io = SDL_IOFromConstMem(data, size);
        if (io) {
            if (SDL_StartFlightReplayIO(io, true, NULL)) {
                (void)SDL_GetTicksNS();
                (void)SDL_GetPerformanceCounter();
                (void)SDL_rand(1024);
                (void)SDL_StepFlightRecorderFrame();
                SDL_FlightRecorderStats stats;
                SDL_zero(stats);
                (void)SDL_GetFlightRecorderStats(&stats);
                (void)SDL_StopFlightRecorder();
            }
        }
    }

    return 0;
}
