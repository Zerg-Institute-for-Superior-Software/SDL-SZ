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
#include "SDL_simd_dispatch_c.h"

/* Public domain CRC implementation adapted from:
   http://home.thep.lu.se/~bjorn/crc/crc32_simple.c

   This algorithm is compatible with the 32-bit CRC described here:
   https://www.lammertbies.nl/comm/info/crc-calculation
*/
/* NOTE: DO NOT CHANGE THIS ALGORITHM
   There is code that relies on this in the joystick code
*/
/* If you're looking for a faster CRC32 implementation,
   the crc32() in zlib is a convenient option.

   This is also Zlib licensed and extremely fast:
       https://github.com/corsix/fast-crc32
*/

Uint32 SDL_crc32(Uint32 crc, const void *data, size_t len)
{
    if (!data || len == 0) {
        return crc;
    }
    return SDL_SIMDDispatch_CRC32(crc, (const Uint8 *)data, len);
}
