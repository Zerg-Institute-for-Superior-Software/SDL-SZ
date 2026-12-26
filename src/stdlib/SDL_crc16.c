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

/* Public domain CRC implementation adapted from:
   http://home.thep.lu.se/~bjorn/crc/crc32_simple.c

   This algorithm is compatible with the 16-bit CRC described here:
   https://www.lammertbies.nl/comm/info/crc-calculation
*/
/* NOTE: DO NOT CHANGE THIS ALGORITHM
   There is code that relies on this in the joystick code
*/

/* Slicing-by-8 CRC16 table (4 KiB, fits in L1d) breaks the 1-byte serial dependency chain */
static Uint16 crc16_tables[8][256];
static SDL_AtomicInt crc16_table_ready;

static Uint16 crc16_for_byte(Uint8 r)
{
    Uint16 crc = 0;
    for (int i = 0; i < 8; ++i) {
        crc = ((crc ^ r) & 1 ? 0xA001u : 0u) ^ (crc >> 1);
        r >>= 1;
    }
    return crc;
}

static void init_crc16_table(void)
{
    if (SDL_AtomicLoadIntAcquire(&crc16_table_ready) == 2) {
        return;
    }
    if (SDL_CompareAndSwapAtomicInt(&crc16_table_ready, 0, 1)) {
        for (int i = 0; i < 256; ++i) {
            crc16_tables[0][i] = crc16_for_byte((Uint8)i);
        }
        for (int t = 1; t < 8; ++t) {
            for (int i = 0; i < 256; ++i) {
                const Uint16 prev = crc16_tables[t - 1][i];
                crc16_tables[t][i] = (Uint16)((prev >> 8) ^ crc16_tables[0][prev & 0xFFu]);
            }
        }
        SDL_SetAtomicInt(&crc16_table_ready, 2);
    } else {
        while (SDL_AtomicLoadIntAcquire(&crc16_table_ready) != 2) {
            SDL_CPUPauseInstruction();
        }
    }
}

Uint16 SDL_crc16(Uint16 crc, const void *data, size_t len)
{
    const Uint8 *bytes = (const Uint8 *)data;
    if (len == 0) {
        return crc;
    }
    init_crc16_table();
    size_t i = 0;
    for (; i + 8u <= len; i += 8u) {
        const Uint8 b0 = (Uint8)((crc & 0xFFu) ^ bytes[i + 0]);
        const Uint8 b1 = (Uint8)((crc >> 8) ^ bytes[i + 1]);
        crc = (Uint16)(crc16_tables[7][b0] ^
                       crc16_tables[6][b1] ^
                       crc16_tables[5][bytes[i + 2]] ^
                       crc16_tables[4][bytes[i + 3]] ^
                       crc16_tables[3][bytes[i + 4]] ^
                       crc16_tables[2][bytes[i + 5]] ^
                       crc16_tables[1][bytes[i + 6]] ^
                       crc16_tables[0][bytes[i + 7]]);
    }
    for (; i < len; ++i) {
        crc = (Uint16)(crc16_tables[0][(Uint8)(crc ^ bytes[i])] ^ (crc >> 8));
    }
    return crc;
}
