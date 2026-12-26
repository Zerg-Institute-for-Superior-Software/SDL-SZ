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


#ifdef SDL_memcpy
#undef SDL_memcpy
#endif
#if SDL_DYNAMIC_API
#define SDL_memcpy SDL_memcpy_REAL
#endif
void *SDL_memcpy(SDL_OUT_BYTECAP(len) void *dst, SDL_IN_BYTECAP(len) const void *src, size_t len)
{
    if (len == 0 || dst == src) {
        return dst;
    }
    if (len >= (16u * 1024u * 1024u)) {
        SDL_SIMDDispatch_StreamCopy(dst, src, len);
        return dst;
    }
#if defined(__GNUC__) && (defined(HAVE_LIBC) && HAVE_LIBC)
    /* Presumably this is well tuned for speed.
       On my machine this is twice as fast as the C code below.
     */
    return __builtin_memcpy(dst, src, len);
#elif defined(HAVE_MEMCPY)
    return memcpy(dst, src, len);
#elif defined(HAVE_BCOPY)
    bcopy(src, dst, len);
    return dst;
#else
    /* GCC 4.9.0 with -O3 will generate movaps instructions with the loop
       using aligned word pointers, so we align both pointers before looping.
     */
    const Uint8 *srcp1 = (const Uint8 *)src;
    Uint8 *dstp1 = (Uint8 *)dst;

    if ((((uintptr_t)srcp1 ^ (uintptr_t)dstp1) & (sizeof(size_t) - 1u)) == 0 && len >= sizeof(size_t) * 2u) {
        while (((uintptr_t)dstp1 & (sizeof(size_t) - 1u)) != 0) {
            *dstp1++ = *srcp1++;
            --len;
        }
        const size_t *srcw = (const size_t *)(const void *)srcp1;
        size_t *dstw = (size_t *)(void *)dstp1;
        size_t words = len / sizeof(size_t);
        len &= (sizeof(size_t) - 1u);
        while (words >= 4u) {
            dstw[0] = srcw[0];
            dstw[1] = srcw[1];
            dstw[2] = srcw[2];
            dstw[3] = srcw[3];
            srcw += 4u;
            dstw += 4u;
            words -= 4u;
        }
        while (words--) {
            *dstw++ = *srcw++;
        }
        srcp1 = (const Uint8 *)srcw;
        dstp1 = (Uint8 *)dstw;
    }
    while (len--) {
        *dstp1++ = *srcp1++;
    }
    return dst;
#endif // HAVE_MEMCPY
}

/* The optimizer on Visual Studio 2005 and later generates memcpy() and memset() calls.
   We will provide our own implementation if we're not building with a C runtime. */
#ifndef HAVE_LIBC
// NOLINTNEXTLINE(readability-redundant-declaration)
extern void *memcpy(void *dst, const void *src, size_t len);
#if defined(_MSC_VER) && !defined(__INTEL_LLVM_COMPILER)
#pragma intrinsic(memcpy)
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#pragma function(memcpy)
#endif
// NOLINTNEXTLINE(readability-inconsistent-declaration-parameter-name)
void *memcpy(void *dst, const void *src, size_t len)
{
    return SDL_memcpy(dst, src, len);
}
#endif // !HAVE_LIBC
