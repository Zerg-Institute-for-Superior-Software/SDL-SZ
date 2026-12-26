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

#ifndef SDL_simd_dispatch_c_h_
#define SDL_simd_dispatch_c_h_

#include "SDL_internal.h"

/* Runtime multi-ISA SIMD dispatch table (AVX-512 / AVX2 / SSE4.1 / SSE2 / SVE2 / NEON / RVV 1.0 / Scalar). */
typedef struct SDL_SIMDDispatchTable
{
    const char *backend_name;
    void (*fn_memset4)(Uint32 *dst, Uint32 val, size_t dwords);
    void (*fn_swizzle_rgba32)(Uint8 *dst, const Uint8 *src, size_t num_pixels, const Uint8 map[4]);
    void (*fn_colorkey_copy32)(Uint32 *dst, const Uint32 *src, size_t num_pixels, Uint32 colorkey, Uint32 mask);
    void (*fn_yuv420_to_rgba32_row)(Uint8 *dst_rgba, const Uint8 *y_row, const Uint8 *u_row, const Uint8 *v_row, size_t width);
    void (*fn_audio_f32_to_s16)(Sint16 *dst, const float *src, size_t num_samples);
    Uint32 (*fn_crc32)(Uint32 crc, const Uint8 *data, size_t len);
    void (*fn_stream_copy)(void *dst, const void *src, size_t len);
} SDL_SIMDDispatchTable;

extern const SDL_SIMDDispatchTable *SDL_GetSIMDDispatchTable(void);
extern void SDL_QuitSIMDDispatch(void);

extern void SDL_SIMDDispatch_Memset4(Uint32 *dst, Uint32 val, size_t dwords);
extern void SDL_SIMDDispatch_SwizzleRGBA32(Uint8 *dst, const Uint8 *src, size_t num_pixels, const Uint8 map[4]);
extern void SDL_SIMDDispatch_ColorKeyCopy32(Uint32 *dst, const Uint32 *src, size_t num_pixels, Uint32 colorkey, Uint32 mask);
extern void SDL_SIMDDispatch_YUV420ToRGBA32Row(Uint8 *dst_rgba, const Uint8 *y_row, const Uint8 *u_row, const Uint8 *v_row, size_t width);
extern void SDL_SIMDDispatch_AudioF32ToS16(Sint16 *dst, const float *src, size_t num_samples);
extern Uint32 SDL_SIMDDispatch_CRC32(Uint32 crc, const Uint8 *data, size_t len);
extern void SDL_SIMDDispatch_StreamCopy(void *dst, const void *src, size_t len);

#endif /* SDL_simd_dispatch_c_h_ */
