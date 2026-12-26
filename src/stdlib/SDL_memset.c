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


#ifdef SDL_memset
#undef SDL_memset
#endif
#if SDL_DYNAMIC_API
#define SDL_memset SDL_memset_REAL
#endif
void *SDL_memset(SDL_OUT_BYTECAP(len) void *dst, int c, size_t len)
{
#if defined(__GNUC__) && (defined(HAVE_LIBC) && HAVE_LIBC)
    return __builtin_memset(dst, c, len);
#elif defined(HAVE_MEMSET)
    return memset(dst, c, len);
#else
    size_t left;
    Uint32 *dstp4;
    Uint8 *dstp1 = (Uint8 *)dst;
    Uint8 value1;
    Uint32 value4;

    // The value used in memset() is a byte, passed as an int
    c &= 0xff;

    /* The destination pointer needs to be aligned on a 4-byte boundary to
     * execute a 32-bit set. Set first bytes manually if needed until it is
     * aligned. */
    value1 = (Uint8)c;
    while ((uintptr_t)dstp1 & 0x3) {
        if (len--) {
            *dstp1++ = value1;
        } else {
            return dst;
        }
    }

    value4 = ((Uint32)c | ((Uint32)c << 8) | ((Uint32)c << 16) | ((Uint32)c << 24));
    dstp4 = (Uint32 *)dstp1;
    left = (len % 4);
    len /= 4;
    SDL_memset4(dstp4, value4, len);
    dstp4 += len;

    dstp1 = (Uint8 *)dstp4;
    switch (left) {
    case 3:
        *dstp1++ = value1;
        SDL_FALLTHROUGH;
    case 2:
        *dstp1++ = value1;
        SDL_FALLTHROUGH;
    case 1:
        *dstp1++ = value1;
    }

    return dst;
#endif // HAVE_MEMSET
}

// Note that memset() is a byte assignment and this is a 16-bit assignment, so they're not directly equivalent.
void *SDL_memset2(void *dst, Uint16 val, size_t words)
{
    if (words == 0) {
        return dst;
    }

    if (((uintptr_t)dst & 1u) != 0) {
        Uint8 *b = (Uint8 *)dst;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        const Uint8 b0 = (Uint8)(val >> 8);
        const Uint8 b1 = (Uint8)(val & 0xFFu);
#else
        const Uint8 b0 = (Uint8)(val & 0xFFu);
        const Uint8 b1 = (Uint8)(val >> 8);
#endif
        b[0] = b0;
        if (words > 1u) {
            /* Advancing by 1 byte produces a 2-byte aligned buffer filled with byte-swapped val. */
            const Uint16 val_rot = (Uint16)((val >> 8) | (val << 8));
            SDL_memset2(b + 1, val_rot, words - 1u);
        }
        b[(words * 2u) - 1u] = b1;
        return dst;
    }

    Uint16 *p = SDL_static_cast(Uint16 *, dst);
    if (((uintptr_t)p & 2u) != 0) {
        *p++ = val;
        --words;
    }
    if (words >= 2u) {
        const Uint32 val4 = ((Uint32)val << 16) | (Uint32)val;
        const size_t dwords = words >> 1;
        SDL_memset4(p, val4, dwords);
        p += dwords << 1;
    }
    if (words & 1u) {
        *p = val;
    }

    return dst;
}

// Note that memset() is a byte assignment and this is a 32-bit assignment, so they're not directly equivalent.
void *SDL_memset4(void *dst, Uint32 val, size_t dwords)
{
    if (dwords == 0) {
        return dst;
    }

    const size_t misalign = (size_t)((uintptr_t)dst & 3u);
    if (misalign != 0) {
        Uint8 *b = (Uint8 *)dst;
        if (dwords == 1u) {
            SDL_memcpy(b, &val, 4u);
            return dst;
        }
        /* Write the leading (4 - misalign) bytes to reach 4-byte alignment, then SIMD-fill
         * the aligned interior with a byte-rotated pattern, then write the trailing misalign bytes. */
        const size_t lead = 4u - misalign;
        Uint8 pat[4];
        SDL_memcpy(pat, &val, 4u);
        for (size_t i = 0; i < lead; ++i) {
            b[i] = pat[i];
        }
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        const Uint32 val_rot = (val << (lead * 8u)) | (val >> (32u - lead * 8u));
#else
        const Uint32 val_rot = (val >> (lead * 8u)) | (val << (32u - lead * 8u));
#endif
        SDL_memset4(b + lead, val_rot, dwords - 1u);
        Uint8 *tail = b + lead + (dwords - 1u) * 4u;
        for (size_t i = 0; i < misalign; ++i) {
            tail[i] = pat[lead + i];
        }
        return dst;
    }

#if defined(__APPLE__) && defined(HAVE_STRING_H)
    memset_pattern4(dst, &val, dwords * 4);
#elif defined(__GNUC__) && defined(__i386__)
    int u0, u1, u2;
    __asm__ __volatile__(
        "cld \n\t"
        "rep ; stosl \n\t"
        : "=&D"(u0), "=&a"(u1), "=&c"(u2)
        : "0"(dst), "1"(val), "2"(SDL_static_cast(Uint32, dwords))
        : "memory");
#else
    Uint32 *p = SDL_static_cast(Uint32 *, dst);
    SDL_SIMDDispatch_Memset4(p, val, dwords);
#endif
    return dst;
}

/* The optimizer on Visual Studio 2005 and later generates memcpy() and memset() calls.
   We will provide our own implementation if we're not building with a C runtime. */
#ifndef HAVE_LIBC
// NOLINTNEXTLINE(readability-redundant-declaration)
extern void *memset(void *dst, int c, size_t len);
#if defined(_MSC_VER) && !defined(__INTEL_LLVM_COMPILER)
#pragma intrinsic(memset)
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#pragma function(memset)
#endif
// NOLINTNEXTLINE(readability-inconsistent-declaration-parameter-name)
void *memset(void *dst, int c, size_t len)
{
    return SDL_memset(dst, c, len);
}
#endif // !HAVE_LIBC

