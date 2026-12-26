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

    // Properly handle overlapping blits (including negative/bottom-up pitches) without signed 32-bit overflow.
    {
        uintptr_t src_min = (uintptr_t)src;
        uintptr_t src_end = src_min + w;
        if (h > 1) {
            if (srcskip >= 0) {
                src_end += (size_t)(h - 1) * (size_t)srcskip;
            } else {
                const size_t down = (size_t)(h - 1) * (size_t)(-(ptrdiff_t)srcskip);
                src_min = (src_min >= down) ? (src_min - down) : 0u;
            }
        }
        uintptr_t dst_min = (uintptr_t)dst;
        uintptr_t dst_end = dst_min + w;
        if (h > 1) {
            if (dstskip >= 0) {
                dst_end += (size_t)(h - 1) * (size_t)dstskip;
            } else {
                const size_t down = (size_t)(h - 1) * (size_t)(-(ptrdiff_t)dstskip);
                dst_min = (dst_min >= down) ? (dst_min - down) : 0u;
            }
        }
        overlap = (src_min < dst_end) && (dst_min < src_end);
    }
    if (overlap) {
        const bool copy_backward = (srcskip >= 0) ? (dst >= src) : (dst < src);
        if (!copy_backward) {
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

    // Coalesce contiguous full-width blits into a single bulk copy (NT streaming for >= 16 MiB).
    if (srcskip >= 0 && dstskip >= 0 && (size_t)srcskip == w && (size_t)dstskip == w) {
        const size_t total_bytes = w * (size_t)h;
        if (total_bytes >= (16u * 1024u * 1024u)) {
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
