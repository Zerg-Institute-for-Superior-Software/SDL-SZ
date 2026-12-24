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

    if (((uintptr_t)dst & 1) != 0) {
        Uint8 *p = (Uint8 *)dst;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        const Uint8 b0 = (Uint8)(val >> 8);
        const Uint8 b1 = (Uint8)(val & 0xFF);
#else
        const Uint8 b0 = (Uint8)(val & 0xFF);
        const Uint8 b1 = (Uint8)(val >> 8);
#endif
        for (size_t i = 0; i < words; ++i) {
            p[0] = b0;
            p[1] = b1;
            p += 2;
        }
        return dst;
    }

    Uint16 *p = SDL_static_cast(Uint16 *, dst);
    if (((uintptr_t)p & 2) != 0) {
        *p++ = val;
        --words;
    }
    if (words >= 2) {
        const Uint32 val4 = ((Uint32)val << 16) | (Uint32)val;
        const size_t dwords = words >> 1;
        SDL_memset4(p, val4, dwords);
        p += dwords << 1;
    }
    if (words & 1) {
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

    if (((uintptr_t)dst & 3) != 0) {
        Uint8 *p = (Uint8 *)dst;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        const Uint8 b0 = (Uint8)((val >> 24) & 0xFF);
        const Uint8 b1 = (Uint8)((val >> 16) & 0xFF);
        const Uint8 b2 = (Uint8)((val >> 8) & 0xFF);
        const Uint8 b3 = (Uint8)(val & 0xFF);
#else
        const Uint8 b0 = (Uint8)(val & 0xFF);
        const Uint8 b1 = (Uint8)((val >> 8) & 0xFF);
        const Uint8 b2 = (Uint8)((val >> 16) & 0xFF);
        const Uint8 b3 = (Uint8)((val >> 24) & 0xFF);
#endif
        for (size_t i = 0; i < dwords; ++i) {
            p[0] = b0;
            p[1] = b1;
            p[2] = b2;
            p[3] = b3;
            p += 4;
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
#if defined(SDL_SSE2_INTRINSICS) && (defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64))
    if (dwords >= 4) {
        while (((uintptr_t)p & 15) != 0) {
            *p++ = val;
            --dwords;
        }
        const __m128i v = _mm_set1_epi32((int)val);
        while (dwords >= 16) {
            _mm_store_si128((__m128i *)(p + 0), v);
            _mm_store_si128((__m128i *)(p + 4), v);
            _mm_store_si128((__m128i *)(p + 8), v);
            _mm_store_si128((__m128i *)(p + 12), v);
            p += 16;
            dwords -= 16;
        }
        while (dwords >= 4) {
            _mm_store_si128((__m128i *)p, v);
            p += 4;
            dwords -= 4;
        }
    }
    while (dwords--) {
        *p++ = val;
    }
#elif defined(SDL_NEON_INTRINSICS) && (defined(__aarch64__) || defined(_M_ARM64))
    if (dwords >= 4) {
        const uint32x4_t v = vdupq_n_u32(val);
        while (dwords >= 16) {
            vst1q_u32(p + 0, v);
            vst1q_u32(p + 4, v);
            vst1q_u32(p + 8, v);
            vst1q_u32(p + 12, v);
            p += 16;
            dwords -= 16;
        }
        while (dwords >= 4) {
            vst1q_u32(p, v);
            p += 4;
            dwords -= 4;
        }
    }
    while (dwords--) {
        *p++ = val;
    }
#else
    if (((uintptr_t)p & 4) != 0) {
        *p++ = val;
        --dwords;
    }
    if (dwords >= 2) {
        const Uint64 val8 = ((Uint64)val << 32) | (Uint64)val;
        const size_t qwords = dwords >> 1;
        Uint64 *p8 = SDL_static_cast(Uint64 *, (void *)p);
        for (size_t i = 0; i < qwords; ++i) {
            p8[i] = val8;
        }
        p += qwords << 1;
    }
    if (dwords & 1) {
        *p = val;
    }
#endif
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

