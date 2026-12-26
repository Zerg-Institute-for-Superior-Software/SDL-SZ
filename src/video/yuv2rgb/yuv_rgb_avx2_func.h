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

/* AVX2 256-bit YUV420 / NV12 / NV21 to 32-bit RGB converter.
 * Processes 32 pixels x 2 rows = 64 pixels per iteration with bit-exact
 * fixed-point arithmetic matching yuv_rgb_sse_func.h and yuv_rgb_std_func.h.
 *
 * Required macros before including:
 *   AVX2_FUNCTION_NAME
 *   STD_FUNCTION_NAME
 *   YUV_FORMAT (YUV_FORMAT_420 or YUV_FORMAT_NV12)
 *   RGB_FORMAT (RGB_FORMAT_RGBA / BGRA / ARGB / ABGR)
 */

#define AVX2_PACK_RGBA_32(C0, C1, C2, C3, PTR)                                       \
    do {                                                                              \
        __m256i lo_01 = _mm256_unpacklo_epi8((C0), (C1));                             \
        __m256i hi_01 = _mm256_unpackhi_epi8((C0), (C1));                             \
        __m256i lo_23 = _mm256_unpacklo_epi8((C2), (C3));                             \
        __m256i hi_23 = _mm256_unpackhi_epi8((C2), (C3));                             \
        __m256i p0 = _mm256_unpacklo_epi16(lo_01, lo_23);                             \
        __m256i p1 = _mm256_unpackhi_epi16(lo_01, lo_23);                             \
        __m256i p2 = _mm256_unpacklo_epi16(hi_01, hi_23);                             \
        __m256i p3 = _mm256_unpackhi_epi16(hi_01, hi_23);                             \
        _mm256_storeu_si256((__m256i *)((PTR) + 0), _mm256_permute2x128_si256(p0, p1, 0x20));  \
        _mm256_storeu_si256((__m256i *)((PTR) + 32), _mm256_permute2x128_si256(p2, p3, 0x20)); \
        _mm256_storeu_si256((__m256i *)((PTR) + 64), _mm256_permute2x128_si256(p0, p1, 0x31)); \
        _mm256_storeu_si256((__m256i *)((PTR) + 96), _mm256_permute2x128_si256(p2, p3, 0x31)); \
    } while (0)

#if RGB_FORMAT == RGB_FORMAT_RGBA
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR) AVX2_PACK_RGBA_32(v_alpha, (B8), (G8), (R8), (PTR))
#elif RGB_FORMAT == RGB_FORMAT_BGRA
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR) AVX2_PACK_RGBA_32(v_alpha, (R8), (G8), (B8), (PTR))
#elif RGB_FORMAT == RGB_FORMAT_ARGB
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR) AVX2_PACK_RGBA_32((B8), (G8), (R8), v_alpha, (PTR))
#elif RGB_FORMAT == RGB_FORMAT_ABGR
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR) AVX2_PACK_RGBA_32((R8), (G8), (B8), v_alpha, (PTR))
#else
#error AVX2_STORE_RGB_ROW unimplemented for RGB_FORMAT
#endif

#define AVX2_CONVERT_Y_ROW(Y_PTR, RGB_PTR)                                            \
    do {                                                                              \
        __m256i y256 = _mm256_loadu_si256((const __m256i *)(Y_PTR));                  \
        __m256i y_lo = _mm256_mullo_epi16(_mm256_sub_epi16(_mm256_unpacklo_epi8(y256, v_zero), v_y_shift), v_y_factor); \
        __m256i y_hi = _mm256_mullo_epi16(_mm256_sub_epi16(_mm256_unpackhi_epi8(y256, v_zero), v_y_shift), v_y_factor); \
        __m256i r_lo = _mm256_srai_epi16(_mm256_adds_epi16(r_uv_lo, y_lo), PRECISION); \
        __m256i g_lo = _mm256_srai_epi16(_mm256_adds_epi16(g_uv_lo, y_lo), PRECISION); \
        __m256i b_lo = _mm256_srai_epi16(_mm256_adds_epi16(b_uv_lo, y_lo), PRECISION); \
        __m256i r_hi = _mm256_srai_epi16(_mm256_adds_epi16(r_uv_hi, y_hi), PRECISION); \
        __m256i g_hi = _mm256_srai_epi16(_mm256_adds_epi16(g_uv_hi, y_hi), PRECISION); \
        __m256i b_hi = _mm256_srai_epi16(_mm256_adds_epi16(b_uv_hi, y_hi), PRECISION); \
        __m256i r8 = _mm256_packus_epi16(r_lo, r_hi);                                 \
        __m256i g8 = _mm256_packus_epi16(g_lo, g_hi);                                 \
        __m256i b8 = _mm256_packus_epi16(b_lo, b_hi);                                 \
        AVX2_STORE_RGB_ROW(r8, g8, b8, (RGB_PTR));                                    \
    } while (0)

void SDL_TARGETING("avx2") AVX2_FUNCTION_NAME(uint32_t width, uint32_t height,
    const uint8_t *Y, const uint8_t *U, const uint8_t *V, uint32_t Y_stride, uint32_t UV_stride,
    uint8_t *RGB, uint32_t RGB_stride,
    YCbCrType yuv_type)
{
    if (width >= 32 && height >= 2) {
        const YUV2RGBParam *const param = &(YUV2RGB[yuv_type]);
        const __m256i v_v_r_factor = _mm256_set1_epi16(param->v_r_factor);
        const __m256i v_u_g_factor = _mm256_set1_epi16(param->u_g_factor);
        const __m256i v_v_g_factor = _mm256_set1_epi16(param->v_g_factor);
        const __m256i v_u_b_factor = _mm256_set1_epi16(param->u_b_factor);
        const __m256i v_y_shift = _mm256_set1_epi16(param->y_shift);
        const __m256i v_y_factor = _mm256_set1_epi16(param->y_factor);
        const __m256i v_zero = _mm256_setzero_si256();
        const __m256i v_neg128 = _mm256_set1_epi16(-128);
        const __m256i v_alpha = _mm256_set1_epi8((char)0xFF);
#if YUV_FORMAT == YUV_FORMAT_NV12
        const __m256i v_mask_ff = _mm256_set1_epi16(0x00FF);
        const bool nv_swap_uv = (U > V);
        const uint8_t *const uv_plane = nv_swap_uv ? V : U;
#endif
        const uint32_t simd_width = width & ~31u;
        const uint32_t simd_height = height & ~1u;
        uint32_t ypos;

        for (ypos = 0; ypos < simd_height; ypos += 2) {
            const uint8_t *y_ptr1 = Y + (size_t)ypos * Y_stride;
            const uint8_t *y_ptr2 = Y + (size_t)(ypos + 1) * Y_stride;
#if YUV_FORMAT == YUV_FORMAT_420
            const uint8_t *u_ptr = U + (size_t)(ypos >> 1) * UV_stride;
            const uint8_t *v_ptr = V + (size_t)(ypos >> 1) * UV_stride;
#else
            const uint8_t *uv_ptr = uv_plane + (size_t)(ypos >> 1) * UV_stride;
#endif
            uint8_t *rgb_ptr1 = RGB + (size_t)ypos * RGB_stride;
            uint8_t *rgb_ptr2 = RGB + (size_t)(ypos + 1) * RGB_stride;

            for (uint32_t xpos = 0; xpos < simd_width; xpos += 32) {
                __m256i u16, v16;
#if YUV_FORMAT == YUV_FORMAT_420
                u16 = _mm256_add_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)u_ptr)), v_neg128);
                v16 = _mm256_add_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)v_ptr)), v_neg128);
                u_ptr += 16;
                v_ptr += 16;
#else
                __m256i uv256 = _mm256_loadu_si256((const __m256i *)uv_ptr);
                __m256i even16 = _mm256_add_epi16(_mm256_and_si256(uv256, v_mask_ff), v_neg128);
                __m256i odd16 = _mm256_add_epi16(_mm256_srli_epi16(uv256, 8), v_neg128);
                if (nv_swap_uv) {
                    u16 = odd16;
                    v16 = even16;
                } else {
                    u16 = even16;
                    v16 = odd16;
                }
                uv_ptr += 32;
#endif
                __m256i r_uv = _mm256_mullo_epi16(v16, v_v_r_factor);
                __m256i g_uv = _mm256_add_epi16(_mm256_mullo_epi16(u16, v_u_g_factor),
                                                _mm256_mullo_epi16(v16, v_v_g_factor));
                __m256i b_uv = _mm256_mullo_epi16(u16, v_u_b_factor);

                __m256i r_uv_lo = _mm256_unpacklo_epi16(r_uv, r_uv);
                __m256i g_uv_lo = _mm256_unpacklo_epi16(g_uv, g_uv);
                __m256i b_uv_lo = _mm256_unpacklo_epi16(b_uv, b_uv);
                __m256i r_uv_hi = _mm256_unpackhi_epi16(r_uv, r_uv);
                __m256i g_uv_hi = _mm256_unpackhi_epi16(g_uv, g_uv);
                __m256i b_uv_hi = _mm256_unpackhi_epi16(b_uv, b_uv);

                AVX2_CONVERT_Y_ROW(y_ptr1, rgb_ptr1);
                AVX2_CONVERT_Y_ROW(y_ptr2, rgb_ptr2);

                y_ptr1 += 32;
                y_ptr2 += 32;
                rgb_ptr1 += 128;
                rgb_ptr2 += 128;
            }
        }

        _mm256_zeroupper();

        // Handle odd final row
        if (simd_height < height) {
            const uint8_t *y_ptr = Y + (size_t)simd_height * Y_stride;
            const uint8_t *u_ptr = U + (size_t)(simd_height >> 1) * UV_stride;
            const uint8_t *v_ptr = V + (size_t)(simd_height >> 1) * UV_stride;
            uint8_t *rgb_ptr = RGB + (size_t)simd_height * RGB_stride;
            STD_FUNCTION_NAME(simd_width, 1, y_ptr, u_ptr, v_ptr, Y_stride, UV_stride, rgb_ptr, RGB_stride, yuv_type);
        }

        // Handle right column remainder
        if (simd_width < width) {
#if YUV_FORMAT == YUV_FORMAT_420
            const uint32_t uv_off = simd_width >> 1;
#else
            const uint32_t uv_off = simd_width;
#endif
            STD_FUNCTION_NAME(width - simd_width, height,
                              Y + simd_width, U + uv_off, V + uv_off,
                              Y_stride, UV_stride,
                              RGB + (size_t)simd_width * 4, RGB_stride, yuv_type);
        }
    } else {
        STD_FUNCTION_NAME(width, height, Y, U, V, Y_stride, UV_stride, RGB, RGB_stride, yuv_type);
    }
}

#undef AVX2_FUNCTION_NAME
#undef STD_FUNCTION_NAME
#undef YUV_FORMAT
#undef RGB_FORMAT
#undef AVX2_PACK_RGBA_32
#undef AVX2_STORE_RGB_ROW
#undef AVX2_CONVERT_Y_ROW
