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
        SDL_SetSubsystemMemoryBudget(SDL_MEM_SUBSYSTEM_AUDIO, 8u * 1024u * 1024u);
        g_initialized = true;
    }

    if (!data || size == 0 || size > 256u * 1024u) {
        return 0;
    }

    {
        SDL_IOStream *io = SDL_IOFromConstMem(data, size);
        if (io) {
            SDL_AudioSpec spec;
            Uint8 *buf = NULL;
            Uint32 len = 0;
            SDL_zero(spec);
            if (SDL_LoadWAV_IO(io, true, &spec, &buf, &len)) {
                if (buf && len > 0 && len <= 65536u && spec.freq > 0 && spec.freq <= 192000 && spec.channels > 0 && spec.channels <= 8) {
                    SDL_AudioSpec dst_spec;
                    Uint8 *dst_buf = NULL;
                    int dst_len = 0;
                    dst_spec.format = SDL_AUDIO_F32;
                    dst_spec.channels = 2;
                    dst_spec.freq = 48000;
                    if (SDL_ConvertAudioSamples(&spec, buf, (int)len, &dst_spec, &dst_buf, &dst_len)) {
                        SDL_free(dst_buf);
                    }
                }
                SDL_free(buf);
            }
        }
    }

    /* Also exercise the strict in-process sandboxed WAV decoder path */
    {
        SDL_IOStream *sio = SDL_IOFromConstMem(data, size);
        if (sio) {
            SDL_SandboxDecodeConfig opts;
            SDL_AudioSpec spec;
            Uint8 *buf = NULL;
            Uint32 len = 0;
            SDL_zero(opts);
            SDL_zero(spec);
            opts.max_input_bytes = 256u * 1024u;
            opts.max_output_bytes = 4u * 1024u * 1024u;
            opts.flags = SDL_SANDBOX_DECODE_IN_PROCESS;
            if (SDL_LoadWAVSandboxed_IO(sio, true, &spec, &buf, &len, &opts)) {
                SDL_free(buf);
            }
        }
    }

    return 0;
}
