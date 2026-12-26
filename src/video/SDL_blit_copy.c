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

#include "SDL_surface_c.h"
#include "SDL_blit_copy.h"
#include "../stdlib/SDL_simd_dispatch_c.h"

void SDL_BlitCopy(SDL_BlitInfo *info)
{
    bool overlap;
    Uint8 *src, *dst;
    size_t w;
    int h;
    int srcskip, dstskip;

    if (info->dst_w <= 0 || info->dst_h <= 0) {
        return;
    }

    w = (size_t)info->dst_w * (size_t)info->dst_fmt->bytes_per_pixel;
    h = info->dst_h;
    src = info->src;
    dst = info->dst;
    srcskip = info->src_pitch;
    dstskip = info->dst_pitch;

    // Properly handle overlapping blits without signed 32-bit overflow.
    {
        const uintptr_t src_addr = (uintptr_t)src;
        const uintptr_t dst_addr = (uintptr_t)dst;
        const size_t src_span = (srcskip >= 0) ? ((size_t)(h - 1) * (size_t)srcskip + w) : w;
        const size_t dst_span = (dstskip >= 0) ? ((size_t)(h - 1) * (size_t)dstskip + w) : w;
        if (src_addr < dst_addr) {
            overlap = ((dst_addr - src_addr) < src_span);
        } else {
            overlap = ((src_addr - dst_addr) < dst_span);
        }
    }
    if (overlap) {
        if (dst < src) {
            while (h--) {
                SDL_memmove(dst, src, w);
                src += srcskip;
                dst += dstskip;
            }
        } else {
            src += (ptrdiff_t)(h - 1) * (ptrdiff_t)srcskip;
            dst += (ptrdiff_t)(h - 1) * (ptrdiff_t)dstskip;
            while (h--) {
                SDL_memmove(dst, src, w);
                src -= srcskip;
                dst -= dstskip;
            }
        }
        return;
    }

    // Coalesce contiguous full-width blits into a single bulk copy (NT streaming for >= 4 MiB).
    if (srcskip >= 0 && dstskip >= 0 && (size_t)srcskip == w && (size_t)dstskip == w) {
        const size_t total_bytes = w * (size_t)h;
        if (total_bytes >= (4u * 1024u * 1024u)) {
            SDL_SIMDDispatch_StreamCopy(dst, src, total_bytes);
        } else {
            SDL_memcpy(dst, src, total_bytes);
        }
        return;
    }

    while (h--) {
        SDL_memcpy(dst, src, w);
        src += srcskip;
        dst += dstskip;
    }
}
