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

/* AVX2 256-bit YUV420 / NV12 / NV21 / YUV422 / YUV444 to 32-bit RGB converter.
 * Processes 32 pixels (x2 rows for 4:2:0 / NV12) per iteration with bit-exact
 * fixed-point arithmetic matching yuv_rgb_sse_func.h and yuv_rgb_std_func.h.
 *
 * Required macros before including:
 *   AVX2_FUNCTION_NAME
 *   STD_FUNCTION_NAME
 *   YUV_FORMAT (YUV_FORMAT_420, YUV_FORMAT_NV12, YUV_FORMAT_422, or YUV_FORMAT_444)
 *   RGB_FORMAT (RGB_FORMAT_RGBA / BGRA / ARGB / ABGR)
 */

#define AVX2_PACK_RGBA_32(C0, C1, C2, C3, PTR)                                                        \
    do {                                                                                              \
        {                                                                                             \
            const __m256i lo_01 = _mm256_unpacklo_epi8((C0), (C1));                                   \
            const __m256i lo_23 = _mm256_unpacklo_epi8((C2), (C3));                                   \
            const __m256i p0 = _mm256_unpacklo_epi16(lo_01, lo_23);                                   \
            const __m256i p1 = _mm256_unpackhi_epi16(lo_01, lo_23);                                   \
            _mm256_storeu_si256((SDL_m256i_u *)((PTR) + 0), _mm256_permute2x128_si256(p0, p1, 0x20)); \
            _mm256_storeu_si256((SDL_m256i_u *)((PTR) + 64), _mm256_permute2x128_si256(p0, p1, 0x31));\
        }                                                                                             \
        {                                                                                             \
            const __m256i hi_01 = _mm256_unpackhi_epi8((C0), (C1));                                   \
            const __m256i hi_23 = _mm256_unpackhi_epi8((C2), (C3));                                   \
            const __m256i p2 = _mm256_unpacklo_epi16(hi_01, hi_23);                                   \
            const __m256i p3 = _mm256_unpackhi_epi16(hi_01, hi_23);                                   \
            _mm256_storeu_si256((SDL_m256i_u *)((PTR) + 32), _mm256_permute2x128_si256(p2, p3, 0x20));\
            _mm256_storeu_si256((SDL_m256i_u *)((PTR) + 96), _mm256_permute2x128_si256(p2, p3, 0x31));\
        }                                                                                             \
    } while (0)

#if RGB_FORMAT == RGB_FORMAT_RGBA
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR)                                       \
    do {                                                                          \
        const __m256i v_alpha = _mm256_set1_epi8((char)0xFF);                     \
        AVX2_PACK_RGBA_32(v_alpha, (B8), (G8), (R8), (PTR));                      \
    } while (0)
#elif RGB_FORMAT == RGB_FORMAT_BGRA
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR)                                       \
    do {                                                                          \
        const __m256i v_alpha = _mm256_set1_epi8((char)0xFF);                     \
        AVX2_PACK_RGBA_32(v_alpha, (R8), (G8), (B8), (PTR));                      \
    } while (0)
#elif RGB_FORMAT == RGB_FORMAT_ARGB
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR)                                       \
    do {                                                                          \
        const __m256i v_alpha = _mm256_set1_epi8((char)0xFF);                     \
        AVX2_PACK_RGBA_32((B8), (G8), (R8), v_alpha, (PTR));                      \
    } while (0)
#elif RGB_FORMAT == RGB_FORMAT_ABGR
#define AVX2_STORE_RGB_ROW(R8, G8, B8, PTR)                                       \
    do {                                                                          \
        const __m256i v_alpha = _mm256_set1_epi8((char)0xFF);                     \
        AVX2_PACK_RGBA_32((R8), (G8), (B8), v_alpha, (PTR));                      \
    } while (0)
#else
#error AVX2_STORE_RGB_ROW unimplemented for RGB_FORMAT
#endif

#if YUV_FORMAT == YUV_FORMAT_420 || YUV_FORMAT == YUV_FORMAT_NV12

#define AVX2_CONVERT_Y_ROW_SCALED(Y_PTR, RGB_PTR, IS_FULL_RANGE)                                               \
    do {                                                                                                       \
        const __m256i y256 = _mm256_loadu_si256((const SDL_m256i_u *)(Y_PTR));                                 \
        const __m256i v_zero = _mm256_setzero_si256();                                                         \
        __m256i y_lo = _mm256_unpacklo_epi8(y256, v_zero);                                                     \
        __m256i y_hi = _mm256_unpackhi_epi8(y256, v_zero);                                                     \
        if (IS_FULL_RANGE) {                                                                                   \
            y_lo = _mm256_slli_epi16(y_lo, PRECISION);                                                         \
            y_hi = _mm256_slli_epi16(y_hi, PRECISION);                                                         \
        } else {                                                                                               \
            y_lo = _mm256_mullo_epi16(y_lo, v_y_factor);                                                       \
            y_hi = _mm256_mullo_epi16(y_hi, v_y_factor);                                                       \
        }                                                                                                      \
        {                                                                                                      \
            const __m256i r8 = _mm256_packus_epi16(                                                            \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(r_uv, r_uv), y_lo), PRECISION),      \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(r_uv, r_uv), y_hi), PRECISION));     \
            const __m256i g8 = _mm256_packus_epi16(                                                            \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(g_uv, g_uv), y_lo), PRECISION),      \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(g_uv, g_uv), y_hi), PRECISION));     \
            const __m256i b8 = _mm256_packus_epi16(                                                            \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(b_uv, b_uv), y_lo), PRECISION),      \
                _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(b_uv, b_uv), y_hi), PRECISION));     \
            AVX2_STORE_RGB_ROW(r8, g8, b8, (RGB_PTR));                                                         \
        }                                                                                                      \
    } while (0)

#if YUV_FORMAT == YUV_FORMAT_420
#define AVX2_LOAD_UV_420_OR_NV12()                                                                             \
    const __m256i u16 = _mm256_add_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)u_ptr)), v_neg128); \
    const __m256i v16 = _mm256_add_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)v_ptr)), v_neg128); \
    u_ptr += 16;                                                                                               \
    v_ptr += 16
#else
#define AVX2_LOAD_UV_420_OR_NV12()                                                                             \
    __m256i u16, v16;                                                                                          \
    {                                                                                                          \
        const __m256i uv256 = _mm256_loadu_si256((const SDL_m256i_u *)uv_ptr);                                 \
        const __m256i even16 = _mm256_add_epi16(_mm256_and_si256(uv256, v_mask_ff), v_neg128);                 \
        const __m256i odd16 = _mm256_add_epi16(_mm256_srli_epi16(uv256, 8), v_neg128);                         \
        if (nv_swap_uv) {                                                                                      \
            u16 = odd16;                                                                                       \
            v16 = even16;                                                                                      \
        } else {                                                                                               \
            u16 = even16;                                                                                      \
            v16 = odd16;                                                                                       \
        }                                                                                                      \
        uv_ptr += 32;                                                                                          \
    }
#endif

#define AVX2_COMPUTE_UV_TERMS(IS_FULL_RANGE)                                                                   \
    __m256i r_uv = _mm256_mullo_epi16(v16, v_v_r_factor);                                                      \
    __m256i g_uv = _mm256_add_epi16(_mm256_mullo_epi16(u16, v_u_g_factor),                                     \
                                    _mm256_mullo_epi16(v16, v_v_g_factor));                                    \
    __m256i b_uv = _mm256_mullo_epi16(u16, v_u_b_factor);                                                      \
    if (!(IS_FULL_RANGE)) {                                                                                    \
        r_uv = _mm256_add_epi16(r_uv, v_y_bias);                                                               \
        g_uv = _mm256_add_epi16(g_uv, v_y_bias);                                                               \
        b_uv = _mm256_add_epi16(b_uv, v_y_bias);                                                               \
    }

#define AVX2_RUN_420_OR_NV12_LOOP(IS_FULL_RANGE)                                                               \
    do {                                                                                                       \
        for (ypos = 0; ypos < simd_height; ypos += 2) {                                                        \
            const uint8_t *y_ptr1 = Y + (size_t)ypos * Y_stride;                                               \
            const uint8_t *y_ptr2 = Y + (size_t)(ypos + 1) * Y_stride;                                         \
            uint8_t *rgb_ptr1 = RGB + (size_t)ypos * RGB_stride;                                               \
            uint8_t *rgb_ptr2 = RGB + (size_t)(ypos + 1) * RGB_stride;                                         \
            AVX2_DECLARE_UV_PTRS(ypos >> 1);                                                                   \
            for (uint32_t xpos = 0; xpos < simd_width; xpos += 32) {                                           \
                AVX2_LOAD_UV_420_OR_NV12();                                                                    \
                AVX2_COMPUTE_UV_TERMS(IS_FULL_RANGE);                                                          \
                AVX2_CONVERT_Y_ROW_SCALED(y_ptr1, rgb_ptr1, IS_FULL_RANGE);                                    \
                AVX2_CONVERT_Y_ROW_SCALED(y_ptr2, rgb_ptr2, IS_FULL_RANGE);                                    \
                y_ptr1 += 32;                                                                                  \
                y_ptr2 += 32;                                                                                  \
                rgb_ptr1 += 128;                                                                               \
                rgb_ptr2 += 128;                                                                               \
            }                                                                                                  \
        }                                                                                                      \
        if (simd_height < height) {                                                                            \
            const uint8_t *y_ptr1 = Y + (size_t)simd_height * Y_stride;                                        \
            uint8_t *rgb_ptr1 = RGB + (size_t)simd_height * RGB_stride;                                        \
            AVX2_DECLARE_UV_PTRS(simd_height >> 1);                                                            \
            for (uint32_t xpos = 0; xpos < simd_width; xpos += 32) {                                           \
                AVX2_LOAD_UV_420_OR_NV12();                                                                    \
                AVX2_COMPUTE_UV_TERMS(IS_FULL_RANGE);                                                          \
                AVX2_CONVERT_Y_ROW_SCALED(y_ptr1, rgb_ptr1, IS_FULL_RANGE);                                    \
                y_ptr1 += 32;                                                                                  \
                rgb_ptr1 += 128;                                                                               \
            }                                                                                                  \
        }                                                                                                      \
    } while (0)

#if YUV_FORMAT == YUV_FORMAT_420
#define AVX2_DECLARE_UV_PTRS(UV_ROW)                         \
    const uint8_t *u_ptr = U + (size_t)(UV_ROW) * UV_stride; \
    const uint8_t *v_ptr = V + (size_t)(UV_ROW) * UV_stride
#else
#define AVX2_DECLARE_UV_PTRS(UV_ROW) \
    const uint8_t *uv_ptr = uv_plane + (size_t)(UV_ROW) * UV_stride
#endif

#elif YUV_FORMAT == YUV_FORMAT_422

#define AVX2_RUN_422_LOOP(IS_FULL_RANGE)                                                                       \
    do {                                                                                                       \
        for (uint32_t ypos = 0; ypos < height; ypos++) {                                                       \
            const uint8_t *p422 = base422 + (size_t)ypos * Y_stride;                                           \
            uint8_t *rgb_ptr = RGB + (size_t)ypos * RGB_stride;                                                \
            for (uint32_t xpos = 0; xpos < simd_width; xpos += 32) {                                           \
                const __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(p422 + 0));                        \
                const __m256i b1 = _mm256_loadu_si256((const SDL_m256i_u *)(p422 + 32));                       \
                const __m256i b0_e = _mm256_and_si256(b0, v_mask_ff);                                          \
                const __m256i b1_e = _mm256_and_si256(b1, v_mask_ff);                                          \
                const __m256i b0_o = _mm256_srli_epi16(b0, 8);                                                 \
                const __m256i b1_o = _mm256_srli_epi16(b1, 8);                                                 \
                const __m256i b0_y = y422_is_odd ? b0_o : b0_e;                                                \
                const __m256i b1_y = y422_is_odd ? b1_o : b1_e;                                                \
                const __m256i b0_c = y422_is_odd ? b0_e : b0_o;                                                \
                const __m256i b1_c = y422_is_odd ? b1_e : b1_o;                                                \
                __m256i y_lo = _mm256_permute2x128_si256(b0_y, b1_y, 0x20);                                    \
                __m256i y_hi = _mm256_permute2x128_si256(b0_y, b1_y, 0x31);                                    \
                const __m256i c_lo = _mm256_permute2x128_si256(b0_c, b1_c, 0x20);                              \
                const __m256i c_hi = _mm256_permute2x128_si256(b0_c, b1_c, 0x31);                              \
                const __m256i c_packed = _mm256_packus_epi16(c_lo, c_hi);                                      \
                const __m256i even16 = _mm256_add_epi16(_mm256_and_si256(c_packed, v_mask_ff), v_neg128);      \
                const __m256i odd16 = _mm256_add_epi16(_mm256_srli_epi16(c_packed, 8), v_neg128);              \
                const __m256i u16 = uv422_swapped ? odd16 : even16;                                            \
                const __m256i v16 = uv422_swapped ? even16 : odd16;                                            \
                __m256i r_uv = _mm256_mullo_epi16(v16, v_v_r_factor);                                          \
                __m256i g_uv = _mm256_add_epi16(_mm256_mullo_epi16(u16, v_u_g_factor),                         \
                                                _mm256_mullo_epi16(v16, v_v_g_factor));                        \
                __m256i b_uv = _mm256_mullo_epi16(u16, v_u_b_factor);                                          \
                if (IS_FULL_RANGE) {                                                                           \
                    y_lo = _mm256_slli_epi16(y_lo, PRECISION);                                                 \
                    y_hi = _mm256_slli_epi16(y_hi, PRECISION);                                                 \
                } else {                                                                                       \
                    r_uv = _mm256_add_epi16(r_uv, v_y_bias);                                                   \
                    g_uv = _mm256_add_epi16(g_uv, v_y_bias);                                                   \
                    b_uv = _mm256_add_epi16(b_uv, v_y_bias);                                                   \
                    y_lo = _mm256_mullo_epi16(y_lo, v_y_factor);                                               \
                    y_hi = _mm256_mullo_epi16(y_hi, v_y_factor);                                               \
                }                                                                                              \
                {                                                                                              \
                    const __m256i r8 = _mm256_packus_epi16(                                                    \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(r_uv, r_uv), y_lo), PRECISION), \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(r_uv, r_uv), y_hi), PRECISION)); \
                    const __m256i g8 = _mm256_packus_epi16(                                                    \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(g_uv, g_uv), y_lo), PRECISION), \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(g_uv, g_uv), y_hi), PRECISION)); \
                    const __m256i b8 = _mm256_packus_epi16(                                                    \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpacklo_epi16(b_uv, b_uv), y_lo), PRECISION), \
                        _mm256_srai_epi16(_mm256_adds_epi16(_mm256_unpackhi_epi16(b_uv, b_uv), y_hi), PRECISION)); \
                    AVX2_STORE_RGB_ROW(r8, g8, b8, rgb_ptr);                                                   \
                }                                                                                              \
                p422 += 64;                                                                                    \
                rgb_ptr += 128;                                                                                \
            }                                                                                                  \
        }                                                                                                      \
    } while (0)

#elif YUV_FORMAT == YUV_FORMAT_444

#define AVX2_RUN_444_LOOP(IS_FULL_RANGE)                                                                       \
    do {                                                                                                       \
        for (uint32_t ypos = 0; ypos < height; ypos++) {                                                       \
            const uint8_t *y_ptr = Y + (size_t)ypos * Y_stride;                                                \
            const uint8_t *u_ptr = U + (size_t)ypos * UV_stride;                                               \
            const uint8_t *v_ptr = V + (size_t)ypos * UV_stride;                                               \
            uint8_t *rgb_ptr = RGB + (size_t)ypos * RGB_stride;                                                \
            for (uint32_t xpos = 0; xpos < simd_width; xpos += 32) {                                           \
                const __m256i y256 = _mm256_loadu_si256((const SDL_m256i_u *)y_ptr);                           \
                const __m256i u256 = _mm256_loadu_si256((const SDL_m256i_u *)u_ptr);                           \
                const __m256i v256 = _mm256_loadu_si256((const SDL_m256i_u *)v_ptr);                           \
                const __m256i v_zero = _mm256_setzero_si256();                                                 \
                __m256i r_lo, g_lo, b_lo, r_hi, g_hi, b_hi;                                                    \
                {                                                                                              \
                    const __m256i u_lo = _mm256_add_epi16(_mm256_unpacklo_epi8(u256, v_zero), v_neg128);       \
                    const __m256i v_lo = _mm256_add_epi16(_mm256_unpacklo_epi8(v256, v_zero), v_neg128);       \
                    __m256i y_lo = _mm256_unpacklo_epi8(y256, v_zero);                                         \
                    __m256i r_uv = _mm256_mullo_epi16(v_lo, v_v_r_factor);                                     \
                    __m256i g_uv = _mm256_add_epi16(_mm256_mullo_epi16(u_lo, v_u_g_factor),                    \
                                                    _mm256_mullo_epi16(v_lo, v_v_g_factor));                   \
                    __m256i b_uv = _mm256_mullo_epi16(u_lo, v_u_b_factor);                                     \
                    if (IS_FULL_RANGE) {                                                                       \
                        y_lo = _mm256_slli_epi16(y_lo, PRECISION);                                             \
                    } else {                                                                                   \
                        r_uv = _mm256_add_epi16(r_uv, v_y_bias);                                               \
                        g_uv = _mm256_add_epi16(g_uv, v_y_bias);                                               \
                        b_uv = _mm256_add_epi16(b_uv, v_y_bias);                                               \
                        y_lo = _mm256_mullo_epi16(y_lo, v_y_factor);                                           \
                    }                                                                                          \
                    r_lo = _mm256_srai_epi16(_mm256_adds_epi16(r_uv, y_lo), PRECISION);                        \
                    g_lo = _mm256_srai_epi16(_mm256_adds_epi16(g_uv, y_lo), PRECISION);                        \
                    b_lo = _mm256_srai_epi16(_mm256_adds_epi16(b_uv, y_lo), PRECISION);                        \
                }                                                                                              \
                {                                                                                              \
                    const __m256i u_hi = _mm256_add_epi16(_mm256_unpackhi_epi8(u256, v_zero), v_neg128);       \
                    const __m256i v_hi = _mm256_add_epi16(_mm256_unpackhi_epi8(v256, v_zero), v_neg128);       \
                    __m256i y_hi = _mm256_unpackhi_epi8(y256, v_zero);                                         \
                    __m256i r_uv = _mm256_mullo_epi16(v_hi, v_v_r_factor);                                     \
                    __m256i g_uv = _mm256_add_epi16(_mm256_mullo_epi16(u_hi, v_u_g_factor),                    \
                                                    _mm256_mullo_epi16(v_hi, v_v_g_factor));                   \
                    __m256i b_uv = _mm256_mullo_epi16(u_hi, v_u_b_factor);                                     \
                    if (IS_FULL_RANGE) {                                                                       \
                        y_hi = _mm256_slli_epi16(y_hi, PRECISION);                                             \
                    } else {                                                                                   \
                        r_uv = _mm256_add_epi16(r_uv, v_y_bias);                                               \
                        g_uv = _mm256_add_epi16(g_uv, v_y_bias);                                               \
                        b_uv = _mm256_add_epi16(b_uv, v_y_bias);                                               \
                        y_hi = _mm256_mullo_epi16(y_hi, v_y_factor);                                           \
                    }                                                                                          \
                    r_hi = _mm256_srai_epi16(_mm256_adds_epi16(r_uv, y_hi), PRECISION);                        \
                    g_hi = _mm256_srai_epi16(_mm256_adds_epi16(g_uv, y_hi), PRECISION);                        \
                    b_hi = _mm256_srai_epi16(_mm256_adds_epi16(b_uv, y_hi), PRECISION);                        \
                }                                                                                              \
                AVX2_STORE_RGB_ROW(_mm256_packus_epi16(r_lo, r_hi),                                            \
                                   _mm256_packus_epi16(g_lo, g_hi),                                            \
                                   _mm256_packus_epi16(b_lo, b_hi), rgb_ptr);                                  \
                y_ptr += 32;                                                                                   \
                u_ptr += 32;                                                                                   \
                v_ptr += 32;                                                                                   \
                rgb_ptr += 128;                                                                                \
            }                                                                                                  \
        }                                                                                                      \
    } while (0)

#else
#error Unsupported YUV_FORMAT in yuv_rgb_avx2_func.h
#endif

void SDL_TARGETING("avx2") AVX2_FUNCTION_NAME(uint32_t width, uint32_t height,
    const uint8_t *Y, const uint8_t *U, const uint8_t *V, uint32_t Y_stride, uint32_t UV_stride,
    uint8_t *RGB, uint32_t RGB_stride,
    YCbCrType yuv_type)
{
    if (width == 0 || height == 0) {
        return;
    }

    if (width >= 32) {
        const YUV2RGBParam *const param = &(YUV2RGB[yuv_type]);
        const __m256i v_v_r_factor = _mm256_set1_epi16(param->v_r_factor);
        const __m256i v_u_g_factor = _mm256_set1_epi16(param->u_g_factor);
        const __m256i v_v_g_factor = _mm256_set1_epi16(param->v_g_factor);
        const __m256i v_u_b_factor = _mm256_set1_epi16(param->u_b_factor);
        const __m256i v_y_factor = _mm256_set1_epi16(param->y_factor);
        const __m256i v_y_bias = _mm256_set1_epi16((int16_t)(-(int)param->y_shift * (int)param->y_factor));
        const __m256i v_neg128 = _mm256_set1_epi16(-128);
        const bool is_full_range = (param->y_shift == 0 && param->y_factor == PRECISION_FACTOR);
        const uint32_t simd_width = width & ~31u;

#if YUV_FORMAT == YUV_FORMAT_NV12
        const __m256i v_mask_ff = _mm256_set1_epi16(0x00FF);
        const bool nv_swap_uv = (U > V);
        const uint8_t *const uv_plane = nv_swap_uv ? V : U;
#elif YUV_FORMAT == YUV_FORMAT_422
        const __m256i v_mask_ff = _mm256_set1_epi16(0x00FF);
        const bool y422_is_odd = (U < Y);
        const bool uv422_swapped = (V < U);
        const uint8_t *const base422 = y422_is_odd ? U : Y;
#endif

#if YUV_FORMAT == YUV_FORMAT_420 || YUV_FORMAT == YUV_FORMAT_NV12
        const uint32_t simd_height = height & ~1u;
        uint32_t ypos;
        if (is_full_range) {
            AVX2_RUN_420_OR_NV12_LOOP(1);
        } else {
            AVX2_RUN_420_OR_NV12_LOOP(0);
        }
#elif YUV_FORMAT == YUV_FORMAT_422
        if (is_full_range) {
            AVX2_RUN_422_LOOP(1);
        } else {
            AVX2_RUN_422_LOOP(0);
        }
#elif YUV_FORMAT == YUV_FORMAT_444
        if (is_full_range) {
            AVX2_RUN_444_LOOP(1);
        } else {
            AVX2_RUN_444_LOOP(0);
        }
#endif

        _mm256_zeroupper();

        // Handle right column remainder
        if (simd_width < width) {
#if YUV_FORMAT == YUV_FORMAT_420
            const size_t y_off = simd_width;
            const size_t uv_off = simd_width >> 1;
#elif YUV_FORMAT == YUV_FORMAT_NV12 || YUV_FORMAT == YUV_FORMAT_444
            const size_t y_off = simd_width;
            const size_t uv_off = simd_width;
#elif YUV_FORMAT == YUV_FORMAT_422
            const size_t y_off = (size_t)simd_width * 2u;
            const size_t uv_off = (size_t)simd_width * 2u;
#endif
            STD_FUNCTION_NAME(width - simd_width, height,
                              Y + y_off, U + uv_off, V + uv_off,
                              Y_stride, UV_stride,
                              RGB + (size_t)simd_width * 4u, RGB_stride, yuv_type);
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
#undef AVX2_CONVERT_Y_ROW_SCALED
#undef AVX2_LOAD_UV_420_OR_NV12
#undef AVX2_COMPUTE_UV_TERMS
#undef AVX2_RUN_420_OR_NV12_LOOP
#undef AVX2_DECLARE_UV_PTRS
#undef AVX2_RUN_422_LOOP
#undef AVX2_RUN_444_LOOP
