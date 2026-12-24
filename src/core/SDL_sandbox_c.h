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

#ifndef SDL_sandbox_c_h_
#define SDL_sandbox_c_h_

#include "SDL_internal.h"

/* Internal direct decoder entry points used inside sandbox worker / in-process guard
 * so SDL_HINT_SZ_SANDBOX_DECODERS never recurses infinitely. */
extern SDL_Surface *SDL_LoadBMPInternal_IO(SDL_IOStream *src, bool closeio);
extern bool SDL_LoadWAVInternal_IO(SDL_IOStream *src, bool closeio, SDL_AudioSpec *spec, Uint8 **audio_buf, Uint32 *audio_len);

/* Fast-path check whether sandbox decoder routing is active on this thread */
extern bool SDL_ShouldUseSandboxDecoders(void);

/* Helper for audio/clipboard one-shot budget cap check (when caller frees via SDL_free) */
extern bool SDL_CheckSubsystemMemoryBudget(SDL_MemorySubsystem subsystem, Uint64 bytes);

#endif /* SDL_sandbox_c_h_ */
