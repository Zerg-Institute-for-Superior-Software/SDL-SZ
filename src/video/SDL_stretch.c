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

#include "SDL_pixels_c.h"
#include "SDL_surface_c.h"

static bool SDL_StretchSurfaceUncheckedNearest(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect);
static bool SDL_StretchSurfaceUncheckedLinear(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect);
static bool SDL_ConvertAndStretchSurfaceUncheckedLinear(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect);

static bool SDL_CanLinearStretchFormat(SDL_PixelFormat format)
{
    if (SDL_ISPIXELFORMAT_PACKED(format)) {
        if (!SDL_ISPIXELFORMAT_PACKED_10BIT(format)) {
            return true;
        }
    } else if (SDL_ISPIXELFORMAT_ARRAY(format)) {
        if (SDL_PIXELTYPE(format) == SDL_PIXELTYPE_ARRAYU8) {
            return true;
        }
    }
    return false;
}

// Check whether a part of a YUV surface can be written like a smaller image with the same pitch
static bool SDL_CanWriteYUVRect(const SDL_Surface *surface, const SDL_Rect *rect)
{
    switch (surface->format) {
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
        // U and V are swapped if this begins with the second pixel of a pair
        return (rect->x & 1) == 0;
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    case SDL_PIXELFORMAT_P010:
        // The color plane has the same number of bytes per pixel, and is found using the height
        return (rect->x & 1) == 0 && rect->h == surface->h;
    case SDL_PIXELFORMAT_I444:
    case SDL_PIXELFORMAT_I4FL:
        return rect->h == surface->h;
    default:
        return rect->x == 0 && rect->h == surface->h;
    }
}

bool SDL_StretchSurface(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect, SDL_ScaleMode scaleMode)
{
    bool result;
    int src_locked;
    int dst_locked;
    SDL_Rect full_src;
    SDL_Rect full_dst;

    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }

    // Verify the blit rectangles
    if (srcrect) {
        if ((srcrect->x < 0) || (srcrect->y < 0) ||
            (srcrect->w > (src->w - srcrect->x)) ||
            (srcrect->h > (src->h - srcrect->y))) {
            return SDL_SetError("Invalid source blit rectangle");
        }
    } else {
        full_src.x = 0;
        full_src.y = 0;
        full_src.w = src->w;
        full_src.h = src->h;
        srcrect = &full_src;
    }
    if (dstrect) {
        if ((dstrect->x < 0) || (dstrect->y < 0) ||
            (dstrect->w > (dst->w - dstrect->x)) ||
            (dstrect->h > (dst->h - dstrect->y))) {
            return SDL_SetError("Invalid destination blit rectangle");
        }
    } else {
        full_dst.x = 0;
        full_dst.y = 0;
        full_dst.w = dst->w;
        full_dst.h = dst->h;
        dstrect = &full_dst;
    }

    if (srcrect->w <= 0 || srcrect->h <= 0 || dstrect->w <= 0 || dstrect->h <= 0) {
        return true;
    }

    CHECK_PARAM(!src->pixels && !(src->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!dst->pixels && !(dst->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        return SDL_InvalidParamError("dst");
    }

    if (SDL_ISPIXELFORMAT_FOURCC(dst->format) && !SDL_CanWriteYUVRect(dst, dstrect)) {
        return SDL_SetError("Can't stretch to this part of a YUV surface");
    }

    if (srcrect->w > SDL_MAX_UINT16 || srcrect->h > SDL_MAX_UINT16 ||
        dstrect->w > SDL_MAX_UINT16 || dstrect->h > SDL_MAX_UINT16) {
        return SDL_SetError("Size too large for scaling");
    }

    if (src->format != dst->format ||
        (src->colorspace != dst->colorspace && dst->colorspace != SDL_COLORSPACE_UNKNOWN)) {
        // Slow!
        SDL_Surface *src_tmp = SDL_ConvertSurfaceAndColorspace(src, dst->format, dst->palette, dst->colorspace, dst->props);
        if (!src_tmp) {
            return false;
        }
        result = SDL_StretchSurface(src_tmp, srcrect, dst, dstrect, scaleMode);
        SDL_DestroySurface(src_tmp);
        return result;
    }

    if (SDL_ISPIXELFORMAT_FOURCC(src->format)) {
        // Slow!
        SDL_Surface *src_tmp = SDL_ConvertSurface(src, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *dst_tmp = SDL_CreateSurfaceUninitialized(dstrect->w, dstrect->h, SDL_PIXELFORMAT_XRGB8888);
        if (src_tmp && dst_tmp) {
            result = SDL_StretchSurface(src_tmp, srcrect, dst_tmp, NULL, scaleMode);
            if (result) {
                result = SDL_ConvertPixelsAndColorspace(dstrect->w, dstrect->h,
                            dst_tmp->format, SDL_COLORSPACE_SRGB, 0,
                            dst_tmp->pixels, dst_tmp->pitch,
                            dst->format, dst->colorspace, dst->props,
                            (Uint8 *)dst->pixels + (size_t)dstrect->y * (size_t)dst->pitch + (size_t)dstrect->x * (size_t)SDL_BYTESPERPIXEL(dst->format), dst->pitch);
            }
        } else {
            result = false;
        }
        SDL_DestroySurface(src_tmp);
        SDL_DestroySurface(dst_tmp);
        return result;
    }

    switch (scaleMode) {
    case SDL_SCALEMODE_NEAREST:
        break;
    case SDL_SCALEMODE_LINEAR:
        break;
    case SDL_SCALEMODE_PIXELART:
        scaleMode = SDL_SCALEMODE_NEAREST;
        break;
    default:
        return SDL_InvalidParamError("scaleMode");
    }

    if (scaleMode == SDL_SCALEMODE_LINEAR) {
        if (!SDL_CanLinearStretchFormat(src->format)) {
            return SDL_SetError("Wrong format");
        }
    } else if (SDL_BITSPERPIXEL(src->format) < 8) {
        return SDL_SetError("Wrong format");
    }

    // Lock the destination if it's in hardware
    dst_locked = 0;
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            return SDL_SetError("Unable to lock destination surface");
        }
        dst_locked = 1;
    }
    // Lock the source if it's in hardware
    src_locked = 0;
    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            if (dst_locked) {
                SDL_UnlockSurface(dst);
            }
            return SDL_SetError("Unable to lock source surface");
        }
        src_locked = 1;
    }

    if (scaleMode == SDL_SCALEMODE_NEAREST) {
        result = SDL_StretchSurfaceUncheckedNearest(src, srcrect, dst, dstrect);
    } else if (SDL_ISPIXELFORMAT_PACKED_8888(src->format)) {
        result = SDL_StretchSurfaceUncheckedLinear(src, srcrect, dst, dstrect);
    } else {
        result = SDL_ConvertAndStretchSurfaceUncheckedLinear(src, srcrect, dst, dstrect);
    }

    // We need to unlock the surfaces if they're locked
    if (dst_locked) {
        SDL_UnlockSurface(dst);
    }
    if (src_locked) {
        SDL_UnlockSurface(src);
    }

    return result;
}

/* bilinear interpolation precision must be < 8
   Because with SSE: add-multiply: _mm_madd_epi16 works with signed int
   so pixels 0xb1...... are negatives and false the result
   same in NEON probably */
#define PRECISION 7

#define FIXED_POINT(i) ((Uint32)(i) << 16)
#define SRC_INDEX(fp)  ((Uint32)(fp) >> 16)
#define INTEGER(fp)    ((Uint32)(fp) >> PRECISION)
#define FRAC(fp)       ((Uint32)((fp) >> (16 - PRECISION)) & ((1 << PRECISION) - 1))
#define FRAC_ZERO      0
#define FRAC_ONE       (1 << PRECISION)
#define FP_ONE         FIXED_POINT(1)

#define BILINEAR___START                                                              \
    int i;                                                                            \
    Sint64 fp_sum_h, fp_step_h;                                                       \
    int left_pad_h, right_pad_h;                                                      \
    Sint64 fp_sum_w, fp_step_w;                                                       \
    int left_pad_w, right_pad_w;                                                      \
    Sint64 fp_sum_w_init;                                                             \
    int left_pad_w_init, right_pad_w_init, dst_gap, middle_init;                      \
    get_scaler_datas(src_h, dst_h, &fp_sum_h, &fp_step_h, &left_pad_h, &right_pad_h); \
    get_scaler_datas(src_w, dst_w, &fp_sum_w, &fp_step_w, &left_pad_w, &right_pad_w); \
    fp_sum_w_init = fp_sum_w + (Sint64)left_pad_w * fp_step_w;                        \
    left_pad_w_init = left_pad_w;                                                     \
    right_pad_w_init = right_pad_w;                                                   \
    dst_gap = dst_pitch - 4 * dst_w;                                                  \
    middle_init = dst_w - left_pad_w - right_pad_w;

#define BILINEAR___HEIGHT                                              \
    int index_h, frac_h0, frac_h1, middle;                             \
    const Uint32 *src_h0, *src_h1;                                     \
    int no_padding;                                                    \
    Uint64 incr_h0, incr_h1;                                           \
                                                                       \
    no_padding = !(i < left_pad_h || i > dst_h - 1 - right_pad_h);     \
    index_h = SRC_INDEX(fp_sum_h);                                     \
    frac_h0 = FRAC(fp_sum_h);                                          \
                                                                       \
    index_h = no_padding ? index_h : (i < left_pad_h ? 0 : src_h - 1); \
    frac_h0 = no_padding ? frac_h0 : 0;                                \
    incr_h1 = no_padding ? src_pitch : 0;                              \
    incr_h0 = (Uint64)index_h * src_pitch;                             \
                                                                       \
    src_h0 = (const Uint32 *)((const Uint8 *)src + incr_h0);           \
    src_h1 = (const Uint32 *)((const Uint8 *)src_h0 + incr_h1);        \
                                                                       \
    fp_sum_h += fp_step_h;                                             \
                                                                       \
    frac_h1 = FRAC_ONE - frac_h0;                                      \
    fp_sum_w = fp_sum_w_init;                                          \
    right_pad_w = right_pad_w_init;                                    \
    left_pad_w = left_pad_w_init;                                      \
    middle = middle_init;

#ifdef __clang__
// Remove inlining of this function
// Compiler crash with clang 9.0.8 / android-ndk-r21d
// Compiler crash with clang 11.0.3 / Xcode
// OK with clang 11.0.5 / android-ndk-22
// OK with clang 12.0.0 / Xcode
__attribute__((noinline))
#endif
static void get_scaler_datas(int src_nb, int dst_nb, Sint64 *fp_start, Sint64 *fp_step, int *left_pad, int *right_pad)
{
    Sint64 step = ((Sint64)src_nb << 16) / (Sint64)dst_nb; // source step in fixed point (64-bit to avoid overflow for src_nb >= 32768)
    Sint64 x0 = (Sint64)(FP_ONE / 2);                      // dst first pixel center at 0.5 in fixed point
    Sint64 fp_sum;
    int i;
    // Use this code for perfect match with pixman
    Sint64 tmp[2];
    tmp[0] = step * (x0 >> 16);
    tmp[1] = step * (x0 & 0xFFFF);
    x0 = tmp[0] + ((tmp[1] + 0x8000) >> 16); // x0 == (step + 1) / 2
    // -= 0.5, get back the pixel origin, in source coordinates
    x0 -= (Sint64)(FP_ONE / 2);

    *fp_start = x0;
    *fp_step = step;
    *left_pad = 0;
    *right_pad = 0;

    fp_sum = x0;
    for (i = 0; i < dst_nb; i++) {
        if (fp_sum < 0) {
            *left_pad += 1;
        } else {
            int index = (int)(fp_sum >> 16);
            if (index > src_nb - 2) {
                *right_pad += 1;
            }
        }
        fp_sum += step;
    }
}

typedef struct color_t
{
    Uint8 a;
    Uint8 b;
    Uint8 c;
    Uint8 d;
} color_t;

/* Interpolated == x0 + frac * (x1 - x0) == x0 * (1 - frac) + x1 * frac */

static SDL_INLINE void INTERPOL(const Uint32 *src_x0, const Uint32 *src_x1, int frac0, int frac1, Uint32 *dst)
{
    const color_t *c0 = (const color_t *)src_x0;
    const color_t *c1 = (const color_t *)src_x1;
    color_t *cx = (color_t *)dst;
#if 0
    cx->a = c0->a + INTEGER(frac0 * (c1->a - c0->a));
    cx->b = c0->b + INTEGER(frac0 * (c1->b - c0->b));
    cx->c = c0->c + INTEGER(frac0 * (c1->c - c0->c));
    cx->d = c0->d + INTEGER(frac0 * (c1->d - c0->d));
#else
    cx->a = (Uint8)INTEGER(frac1 * c0->a + frac0 * c1->a);
    cx->b = (Uint8)INTEGER(frac1 * c0->b + frac0 * c1->b);
    cx->c = (Uint8)INTEGER(frac1 * c0->c + frac0 * c1->c);
    cx->d = (Uint8)INTEGER(frac1 * c0->d + frac0 * c1->d);
#endif
}

static SDL_INLINE void INTERPOL_BILINEAR(const Uint32 *s0, const Uint32 *s1, int frac_w0, int frac_h0, int frac_h1, Uint32 *dst)
{
    Uint32 tmp[2];
    unsigned int frac_w1 = FRAC_ONE - frac_w0;

    // Vertical first, store to 'tmp'
    INTERPOL(s0, s1, frac_h0, frac_h1, tmp);
    INTERPOL(s0 + 1, s1 + 1, frac_h0, frac_h1, tmp + 1);

    // Horizontal, store to 'dst'
    INTERPOL(tmp, tmp + 1, frac_w0, frac_w1, dst);
}

static bool scale_mat(const Uint32 *src, int src_w, int src_h, int src_pitch, Uint32 *dst, int dst_w, int dst_h, int dst_pitch)
{
    BILINEAR___START

    for (i = 0; i < dst_h; i++) {

        BILINEAR___HEIGHT

        while (left_pad_w--) {
            INTERPOL_BILINEAR(src_h0, src_h1, FRAC_ZERO, frac_h0, frac_h1, dst);
            dst += 1;
        }

        while (middle--) {
            const Uint32 *s_00_01;
            const Uint32 *s_10_11;
            int index_w = 4 * SRC_INDEX(fp_sum_w);
            int frac_w = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;

            /*
                        x00 ... x0_ ..... x01
                        .       .         .
                        .       x         .
                        .       .         .
                        .       .         .
                        x10 ... x1_ ..... x11
            */
            s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);

            INTERPOL_BILINEAR(s_00_01, s_10_11, frac_w, frac_h0, frac_h1, dst);

            dst += 1;
        }

        while (right_pad_w--) {
            int index_w = 4 * (src_w - 2);
            const Uint32 *s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            const Uint32 *s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);
            INTERPOL_BILINEAR(s_00_01, s_10_11, FRAC_ONE, frac_h0, frac_h1, dst);
            dst += 1;
        }
        dst = (Uint32 *)((Uint8 *)dst + dst_gap);
    }
    return true;
}

// All other functions read two pixels of a row, so they need a source with at least two columns
static bool scale_mat_one_column(const Uint32 *src, int src_h, int src_pitch, Uint32 *dst, int dst_w, int dst_h, int dst_pitch)
{
    Sint64 fp_sum_h, fp_step_h;
    int left_pad_h, right_pad_h;
    int i;

    get_scaler_datas(src_h, dst_h, &fp_sum_h, &fp_step_h, &left_pad_h, &right_pad_h);

    for (i = 0; i < dst_h; i++) {
        Uint32 color;

        if (i < left_pad_h) {
            SDL_memcpy(&color, src, sizeof(color));
        } else if (i > dst_h - 1 - right_pad_h) {
            SDL_memcpy(&color, (const Uint8 *)src + (size_t)(src_h - 1) * (size_t)src_pitch, sizeof(color));
        } else {
            const Uint32 *src_h0 = (const Uint32 *)((const Uint8 *)src + (size_t)SRC_INDEX(fp_sum_h) * (size_t)src_pitch);
            const Uint32 *src_h1 = (const Uint32 *)((const Uint8 *)src_h0 + src_pitch);
            const int frac_h0 = FRAC(fp_sum_h);

            INTERPOL(src_h0, src_h1, frac_h0, FRAC_ONE - frac_h0, &color);
        }
        fp_sum_h += fp_step_h;

        SDL_memset4(dst, color, dst_w);
        dst = (Uint32 *)((Uint8 *)dst + dst_pitch);
    }
    return true;
}

#ifdef SDL_AVX2_INTRINSICS

#define STRETCH_AVX2_VROW_MAX 4096

#define STRETCH_W1(f)                                                                     \
    {                                                                                     \
        (Sint16)(FRAC_ONE - (f)), (Sint16)(f), (Sint16)(FRAC_ONE - (f)), (Sint16)(f),     \
        (Sint16)(FRAC_ONE - (f)), (Sint16)(f), (Sint16)(FRAC_ONE - (f)), (Sint16)(f)      \
    }
#define STRETCH_W8(f)                                                                     \
    STRETCH_W1((f) + 0), STRETCH_W1((f) + 1), STRETCH_W1((f) + 2), STRETCH_W1((f) + 3),   \
    STRETCH_W1((f) + 4), STRETCH_W1((f) + 5), STRETCH_W1((f) + 6), STRETCH_W1((f) + 7)
#define STRETCH_W32(f)                                                                    \
    STRETCH_W8((f) + 0), STRETCH_W8((f) + 8), STRETCH_W8((f) + 16), STRETCH_W8((f) + 24)

static SDL_ALIGNED(16) const Sint16 k_stretch_weight_lut[129][8] = {
    STRETCH_W32(0), STRETCH_W32(32), STRETCH_W32(64), STRETCH_W32(96), STRETCH_W1(128)
};

#undef STRETCH_W32
#undef STRETCH_W8
#undef STRETCH_W1

static SDL_INLINE Uint32 pack_vrow_pixel(const Uint16 *vp)
{
    return ((Uint32)(vp[0] >> PRECISION)) |
           ((Uint32)(vp[1] >> PRECISION) << 8) |
           ((Uint32)(vp[2] >> PRECISION) << 16) |
           ((Uint32)(vp[3] >> PRECISION) << 24);
}

static SDL_INLINE Uint32 horiz_interp_vrow_scalar(const Uint16 *v0, const Uint16 *v1, Uint32 fw0, Uint32 fw1)
{
    const Uint32 c0 = ((Uint32)v0[0] * fw1 + (Uint32)v1[0] * fw0) >> (PRECISION * 2);
    const Uint32 c1 = ((Uint32)v0[1] * fw1 + (Uint32)v1[1] * fw0) >> (PRECISION * 2);
    const Uint32 c2 = ((Uint32)v0[2] * fw1 + (Uint32)v1[2] * fw0) >> (PRECISION * 2);
    const Uint32 c3 = ((Uint32)v0[3] * fw1 + (Uint32)v1[3] * fw0) >> (PRECISION * 2);
    return c0 | (c1 << 8) | (c2 << 16) | (c3 << 24);
}

SDL_FORCE_INLINE __m256i SDL_TARGETING("avx2") stretch_avx2_interp2_direct(const Uint32 *src_h0, int idx_lo, Uint32 f_lo, int idx_hi, Uint32 f_hi, __m256i shuf_u8)
{
    const __m128i q_lo = _mm_loadl_epi64((const SDL_m128i_u *)(src_h0 + idx_lo));
    const __m128i q_hi = _mm_loadl_epi64((const SDL_m128i_u *)(src_h0 + idx_hi));
    const __m256i q = _mm256_inserti128_si256(_mm256_castsi128_si256(q_lo), q_hi, 1);
    const __m256i interleaved = _mm256_shuffle_epi8(q, shuf_u8);
    const __m128i w_lo = _mm_load_si128((const __m128i *)k_stretch_weight_lut[f_lo]);
    const __m256i w = _mm256_inserti128_si256(_mm256_castsi128_si256(w_lo), _mm_load_si128((const __m128i *)k_stretch_weight_lut[f_hi]), 1);
    return _mm256_srli_epi32(_mm256_madd_epi16(interleaved, w), PRECISION);
}

SDL_FORCE_INLINE __m256i SDL_TARGETING("avx2") stretch_avx2_interp2_vrow(const Uint16 *vrow, int idx_lo, Uint32 f_lo, int idx_hi, Uint32 f_hi, __m256i shuf_u16)
{
    const __m128i p_lo = _mm_loadu_si128((const SDL_m128i_u *)(vrow + idx_lo * 4));
    const __m128i p_hi = _mm_loadu_si128((const SDL_m128i_u *)(vrow + idx_hi * 4));
    const __m256i p = _mm256_inserti128_si256(_mm256_castsi128_si256(p_lo), p_hi, 1);
    const __m256i interleaved = _mm256_shuffle_epi8(p, shuf_u16);
    const __m128i w_lo = _mm_load_si128((const __m128i *)k_stretch_weight_lut[f_lo]);
    const __m256i w = _mm256_inserti128_si256(_mm256_castsi128_si256(w_lo), _mm_load_si128((const __m128i *)k_stretch_weight_lut[f_hi]), 1);
    return _mm256_srli_epi32(_mm256_madd_epi16(interleaved, w), PRECISION * 2);
}

static bool SDL_TARGETING("avx2") scale_mat_AVX2(const Uint32 *src, int src_w, int src_h, int src_pitch, Uint32 *dst, int dst_w, int dst_h, int dst_pitch)
{
    if (src_w < 8 && dst_w < 8) {
        return false;
    }

    // 32-byte aligned stack buffer for vertically interpolated row (4 x Uint16 per source pixel);
    // covers up to 4K (4096px) with zero heap allocations, with lazy heap fallback for wider rows.
    SDL_ALIGNED(32) Uint16 vrow_stack[STRETCH_AVX2_VROW_MAX * 4];
    Uint16 *vrow_heap = NULL;
    Uint16 *vrow = (src_w <= STRETCH_AVX2_VROW_MAX) ? vrow_stack : NULL;

    BILINEAR___START
    (void)dst_gap;

    const bool is_exact_2x = (dst_w == src_w * 2) && (fp_step_w == 0x8000) && (left_pad_w_init == 1) && (right_pad_w_init == 1);
    const Sint64 fp_step2 = fp_step_w * 2;
    const Sint64 fp_step3 = fp_step_w * 3;
    const Sint64 fp_step4 = fp_step_w * 4;
    const Sint64 fp_step5 = fp_step_w * 5;
    const Sint64 fp_step6 = fp_step_w * 6;
    const Sint64 fp_step7 = fp_step_w * 7;
    const Sint64 fp_step8 = fp_step_w * 8;
    const __m256i shuf_u8_interleave = _mm256_setr_epi8(
        0, -1, 4, -1, 1, -1, 5, -1, 2, -1, 6, -1, 3, -1, 7, -1,
        0, -1, 4, -1, 1, -1, 5, -1, 2, -1, 6, -1, 3, -1, 7, -1);
    const __m256i shuf_u16_interleave = _mm256_setr_epi8(
        0, 1, 8, 9, 2, 3, 10, 11, 4, 5, 12, 13, 6, 7, 14, 15,
        0, 1, 8, 9, 2, 3, 10, 11, 4, 5, 12, 13, 6, 7, 14, 15);

    int prev_index_h = -1;
    int prev_frac_h0 = -1;
    const Uint32 *prev_dst_row = NULL;

    for (i = 0; i < dst_h; i++) {
        BILINEAR___HEIGHT

        if (prev_dst_row && index_h == prev_index_h && frac_h0 == prev_frac_h0) {
            SDL_memcpy(dst, prev_dst_row, (size_t)dst_w * sizeof(Uint32));
            dst = (Uint32 *)((Uint8 *)dst + dst_pitch);
            continue;
        }

        Uint32 *row_dst = dst;

        // Direct horizontal-only fast path when frac_h0 == 0 (skips Pass 1 vrow write/read entirely; bit-exact)
        if (frac_h0 == 0 && !is_exact_2x) {
            if (left_pad_w > 0) {
                Uint32 left_px;
                SDL_memcpy(&left_px, src_h0, 4);
                SDL_memset4(dst, left_px, (size_t)left_pad_w);
                dst += left_pad_w;
            }

            while (middle >= 8) {
                const Sint64 fp0 = fp_sum_w;
                const Sint64 fp1 = fp0 + fp_step_w;
                const Sint64 fp2 = fp0 + fp_step2;
                const Sint64 fp3 = fp0 + fp_step3;
                const Sint64 fp4 = fp0 + fp_step4;
                const Sint64 fp5 = fp0 + fp_step5;
                const Sint64 fp6 = fp0 + fp_step6;
                const Sint64 fp7 = fp0 + fp_step7;
                fp_sum_w = fp0 + fp_step8;

                const __m256i d04 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp0), FRAC(fp0), (int)SRC_INDEX(fp4), FRAC(fp4), shuf_u8_interleave);
                const __m256i d15 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp1), FRAC(fp1), (int)SRC_INDEX(fp5), FRAC(fp5), shuf_u8_interleave);
                const __m256i p16_0 = _mm256_packs_epi32(d04, d15);

                const __m256i d26 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp2), FRAC(fp2), (int)SRC_INDEX(fp6), FRAC(fp6), shuf_u8_interleave);
                const __m256i d37 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp3), FRAC(fp3), (int)SRC_INDEX(fp7), FRAC(fp7), shuf_u8_interleave);
                const __m256i p16_1 = _mm256_packs_epi32(d26, d37);

                _mm256_storeu_si256((SDL_m256i_u *)dst, _mm256_packus_epi16(p16_0, p16_1));
                dst += 8;
                middle -= 8;
            }

            if (middle >= 4) {
                const Sint64 fp0 = fp_sum_w;
                const Sint64 fp1 = fp0 + fp_step_w;
                const Sint64 fp2 = fp0 + fp_step2;
                const Sint64 fp3 = fp0 + fp_step3;
                fp_sum_w = fp0 + fp_step4;

                const __m256i d02 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp0), FRAC(fp0), (int)SRC_INDEX(fp2), FRAC(fp2), shuf_u8_interleave);
                const __m256i d13 = stretch_avx2_interp2_direct(src_h0, (int)SRC_INDEX(fp1), FRAC(fp1), (int)SRC_INDEX(fp3), FRAC(fp3), shuf_u8_interleave);
                const __m256i p16 = _mm256_packs_epi32(d02, d13);
                const __m256i p8 = _mm256_packus_epi16(p16, p16);
                _mm_storeu_si128((SDL_m128i_u *)dst, _mm_unpacklo_epi64(_mm256_castsi256_si128(p8), _mm256_extracti128_si256(p8, 1)));
                dst += 4;
                middle -= 4;
            }

            while (middle--) {
                const int idx = (int)SRC_INDEX(fp_sum_w);
                const int fw0 = (int)FRAC(fp_sum_w);
                fp_sum_w += fp_step_w;
                Uint32 px;
                INTERPOL(src_h0 + idx, src_h0 + idx + 1, fw0, FRAC_ONE - fw0, &px);
                SDL_memcpy(dst, &px, 4);
                dst++;
            }

            if (right_pad_w > 0) {
                Uint32 right_px;
                SDL_memcpy(&right_px, src_h0 + (src_w - 1), 4);
                SDL_memset4(dst, right_px, (size_t)right_pad_w);
                dst += right_pad_w;
            }

            prev_index_h = index_h;
            prev_frac_h0 = frac_h0;
            prev_dst_row = row_dst;
            dst = (Uint32 *)((Uint8 *)row_dst + dst_pitch);
            continue;
        }

        if (!vrow) {
            vrow_heap = (Uint16 *)SDL_aligned_alloc(32u, (size_t)src_w * 4u * sizeof(Uint16));
            if (!vrow_heap) {
                _mm256_zeroupper();
                return false;
            }
            vrow = vrow_heap;
        }

        // Pass 1: Vertical blend src_h0 & src_h1 into vrow[0..src_w-1] (guard-page safe: never reads past src_w)
        if (frac_h0 == 0) {
            int x = 0;
            for (; x + 8 <= src_w; x += 8) {
                __m256i p0 = _mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x))), PRECISION);
                __m256i p1 = _mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x + 4))), PRECISION);
                _mm256_store_si256((__m256i *)(vrow + x * 4), p0);
                _mm256_store_si256((__m256i *)(vrow + (x + 4) * 4), p1);
            }
            for (; x + 4 <= src_w; x += 4) {
                __m256i p0 = _mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x))), PRECISION);
                _mm256_store_si256((__m256i *)(vrow + x * 4), p0);
            }
            for (; x < src_w; ++x) {
                const Uint8 *p = (const Uint8 *)(src_h0 + x);
                vrow[x * 4 + 0] = (Uint16)((Uint32)p[0] << PRECISION);
                vrow[x * 4 + 1] = (Uint16)((Uint32)p[1] << PRECISION);
                vrow[x * 4 + 2] = (Uint16)((Uint32)p[2] << PRECISION);
                vrow[x * 4 + 3] = (Uint16)((Uint32)p[3] << PRECISION);
            }
        } else {
            const __m256i v_fh0 = _mm256_set1_epi16((short)frac_h0);
            const __m256i v_fh1 = _mm256_set1_epi16((short)frac_h1);
            int x = 0;
            for (; x + 8 <= src_w; x += 8) {
                __m256i a0 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x)));
                __m256i b0 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h1 + x)));
                __m256i a1 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x + 4)));
                __m256i b1 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h1 + x + 4)));
                __m256i r0 = _mm256_add_epi16(_mm256_mullo_epi16(a0, v_fh1), _mm256_mullo_epi16(b0, v_fh0));
                __m256i r1 = _mm256_add_epi16(_mm256_mullo_epi16(a1, v_fh1), _mm256_mullo_epi16(b1, v_fh0));
                _mm256_store_si256((__m256i *)(vrow + x * 4), r0);
                _mm256_store_si256((__m256i *)(vrow + (x + 4) * 4), r1);
            }
            for (; x + 4 <= src_w; x += 4) {
                __m256i a0 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h0 + x)));
                __m256i b0 = _mm256_cvtepu8_epi16(_mm_loadu_si128((const SDL_m128i_u *)(src_h1 + x)));
                __m256i r0 = _mm256_add_epi16(_mm256_mullo_epi16(a0, v_fh1), _mm256_mullo_epi16(b0, v_fh0));
                _mm256_store_si256((__m256i *)(vrow + x * 4), r0);
            }
            for (; x < src_w; ++x) {
                const Uint8 *p0 = (const Uint8 *)(src_h0 + x);
                const Uint8 *p1 = (const Uint8 *)(src_h1 + x);
                vrow[x * 4 + 0] = (Uint16)(p0[0] * frac_h1 + p1[0] * frac_h0);
                vrow[x * 4 + 1] = (Uint16)(p0[1] * frac_h1 + p1[1] * frac_h0);
                vrow[x * 4 + 2] = (Uint16)(p0[2] * frac_h1 + p1[2] * frac_h0);
                vrow[x * 4 + 3] = (Uint16)(p0[3] * frac_h1 + p1[3] * frac_h0);
            }
        }

        // Pass 2: Horizontal interpolation from vrow
        if (is_exact_2x) {
            // Exact 2x upscale: weights alternate (96, 32) and (32, 96) => floor((3*a + b) / 512)
            // Using exact identity floor(floor((a + b) / 2 + a) / 256) == (3*a + b) >> 9 (zero u16 overflow since 2*32640 <= 65280)
            Uint32 edge_px = pack_vrow_pixel(vrow);
            SDL_memcpy(dst, &edge_px, 4);
            dst++;
            int k = 0;
            const int pairs = src_w - 1;
            for (; k + 8 <= pairs; k += 8) {
                __m256i a0 = _mm256_load_si256((const __m256i *)(vrow + k * 4));
                __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(vrow + (k + 1) * 4));
                __m256i a1 = _mm256_load_si256((const __m256i *)(vrow + (k + 4) * 4));
                __m256i b1 = _mm256_loadu_si256((const SDL_m256i_u *)(vrow + (k + 5) * 4));

                __m256i h0 = _mm256_srli_epi16(_mm256_add_epi16(a0, b0), 1);
                __m256i h1 = _mm256_srli_epi16(_mm256_add_epi16(a1, b1), 1);

                __m256i e0 = _mm256_srli_epi16(_mm256_add_epi16(a0, h0), 8);
                __m256i o0 = _mm256_srli_epi16(_mm256_add_epi16(b0, h0), 8);
                __m256i e1 = _mm256_srli_epi16(_mm256_add_epi16(a1, h1), 8);
                __m256i o1 = _mm256_srli_epi16(_mm256_add_epi16(b1, h1), 8);

                __m256i p0 = _mm256_shuffle_epi32(_mm256_packus_epi16(e0, o0), _MM_SHUFFLE(3, 1, 2, 0));
                __m256i p1 = _mm256_shuffle_epi32(_mm256_packus_epi16(e1, o1), _MM_SHUFFLE(3, 1, 2, 0));
                _mm256_storeu_si256((SDL_m256i_u *)(dst + 0), p0);
                _mm256_storeu_si256((SDL_m256i_u *)(dst + 8), p1);
                dst += 16;
            }
            for (; k + 4 <= pairs; k += 4) {
                __m256i a0 = _mm256_load_si256((const __m256i *)(vrow + k * 4));
                __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(vrow + (k + 1) * 4));
                __m256i h0 = _mm256_srli_epi16(_mm256_add_epi16(a0, b0), 1);
                __m256i e0 = _mm256_srli_epi16(_mm256_add_epi16(a0, h0), 8);
                __m256i o0 = _mm256_srli_epi16(_mm256_add_epi16(b0, h0), 8);
                __m256i p0 = _mm256_shuffle_epi32(_mm256_packus_epi16(e0, o0), _MM_SHUFFLE(3, 1, 2, 0));
                _mm256_storeu_si256((SDL_m256i_u *)dst, p0);
                dst += 8;
            }
            for (; k < pairs; ++k) {
                const Uint16 *v0 = vrow + k * 4;
                const Uint16 *v1 = vrow + (k + 1) * 4;
                Uint32 px0 = horiz_interp_vrow_scalar(v0, v1, 32u, 96u);
                Uint32 px1 = horiz_interp_vrow_scalar(v0, v1, 96u, 32u);
                SDL_memcpy(dst, &px0, 4);
                SDL_memcpy(dst + 1, &px1, 4);
                dst += 2;
            }
            edge_px = pack_vrow_pixel(vrow + (src_w - 1) * 4);
            SDL_memcpy(dst, &edge_px, 4);
            dst++;
        } else {
            if (left_pad_w > 0) {
                const Uint32 left_px = pack_vrow_pixel(vrow);
                SDL_memset4(dst, left_px, (size_t)left_pad_w);
                dst += left_pad_w;
            }

            while (middle >= 8) {
                const Sint64 fp0 = fp_sum_w;
                const Sint64 fp1 = fp0 + fp_step_w;
                const Sint64 fp2 = fp0 + fp_step2;
                const Sint64 fp3 = fp0 + fp_step3;
                const Sint64 fp4 = fp0 + fp_step4;
                const Sint64 fp5 = fp0 + fp_step5;
                const Sint64 fp6 = fp0 + fp_step6;
                const Sint64 fp7 = fp0 + fp_step7;
                fp_sum_w = fp0 + fp_step8;

                const __m256i d04 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp0), FRAC(fp0), (int)SRC_INDEX(fp4), FRAC(fp4), shuf_u16_interleave);
                const __m256i d15 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp1), FRAC(fp1), (int)SRC_INDEX(fp5), FRAC(fp5), shuf_u16_interleave);
                const __m256i p16_0 = _mm256_packs_epi32(d04, d15);

                const __m256i d26 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp2), FRAC(fp2), (int)SRC_INDEX(fp6), FRAC(fp6), shuf_u16_interleave);
                const __m256i d37 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp3), FRAC(fp3), (int)SRC_INDEX(fp7), FRAC(fp7), shuf_u16_interleave);
                const __m256i p16_1 = _mm256_packs_epi32(d26, d37);

                _mm256_storeu_si256((SDL_m256i_u *)dst, _mm256_packus_epi16(p16_0, p16_1));
                dst += 8;
                middle -= 8;
            }

            if (middle >= 4) {
                const Sint64 fp0 = fp_sum_w;
                const Sint64 fp1 = fp0 + fp_step_w;
                const Sint64 fp2 = fp0 + fp_step2;
                const Sint64 fp3 = fp0 + fp_step3;
                fp_sum_w = fp0 + fp_step4;

                const __m256i d02 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp0), FRAC(fp0), (int)SRC_INDEX(fp2), FRAC(fp2), shuf_u16_interleave);
                const __m256i d13 = stretch_avx2_interp2_vrow(vrow, (int)SRC_INDEX(fp1), FRAC(fp1), (int)SRC_INDEX(fp3), FRAC(fp3), shuf_u16_interleave);
                const __m256i p16 = _mm256_packs_epi32(d02, d13);
                const __m256i p8 = _mm256_packus_epi16(p16, p16);
                _mm_storeu_si128((SDL_m128i_u *)dst, _mm_unpacklo_epi64(_mm256_castsi256_si128(p8), _mm256_extracti128_si256(p8, 1)));
                dst += 4;
                middle -= 4;
            }

            while (middle--) {
                const int idx = (int)SRC_INDEX(fp_sum_w);
                const Uint32 fw0 = FRAC(fp_sum_w);
                const Uint32 fw1 = FRAC_ONE - fw0;
                fp_sum_w += fp_step_w;
                Uint32 px = horiz_interp_vrow_scalar(vrow + idx * 4, vrow + (idx + 1) * 4, fw0, fw1);
                SDL_memcpy(dst, &px, 4);
                dst++;
            }

            if (right_pad_w > 0) {
                const Uint32 right_px = pack_vrow_pixel(vrow + (src_w - 1) * 4);
                SDL_memset4(dst, right_px, (size_t)right_pad_w);
                dst += right_pad_w;
            }
        }

        prev_index_h = index_h;
        prev_frac_h0 = frac_h0;
        prev_dst_row = row_dst;
        dst = (Uint32 *)((Uint8 *)row_dst + dst_pitch);
    }

    _mm256_zeroupper();
    if (vrow_heap) {
        SDL_aligned_free(vrow_heap);
    }
    return true;
}

#endif // SDL_AVX2_INTRINSICS

#ifdef SDL_SSE2_INTRINSICS

static SDL_INLINE void SDL_TARGETING("sse2") INTERPOL_BILINEAR_SSE(const Uint32 *s0, const Uint32 *s1, int frac_w, __m128i v_frac_h0, __m128i v_frac_h1, Uint32 *dst, __m128i zero)
{
    __m128i x_00_01, x_10_11; /* Pixels in 4*uint8 in row */
    __m128i v_frac_w0, k0, l0, d0, e0;

    const Uint32 wpair = ((Uint32)(Uint16)frac_w << 16) | (Uint32)(Uint16)(FRAC_ONE - frac_w);
    v_frac_w0 = _mm_set1_epi32((int)wpair);

    x_00_01 = _mm_loadl_epi64((const __m128i *)s0); // Load x00 and x01
    x_10_11 = _mm_loadl_epi64((const __m128i *)s1);

    /* Interpolated == x0 + frac * (x1 - x0) == x0 * (1 - frac) + x1 * frac */

    // Interpolation vertical
    k0 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_00_01, zero), v_frac_h1);
    l0 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_10_11, zero), v_frac_h0);
    k0 = _mm_add_epi16(k0, l0);

    // For perfect match, clear the factionnal part eventually.
    /*
    k0 = _mm_srli_epi16(k0, PRECISION);
    k0 = _mm_slli_epi16(k0, PRECISION);
    */

    // Interpolation horizontal
    l0 = _mm_unpacklo_epi64(/* unused */ l0, k0);
    k0 = _mm_madd_epi16(_mm_unpackhi_epi16(l0, k0), v_frac_w0);

    // Store 1 pixel
    d0 = _mm_srli_epi32(k0, PRECISION * 2);
    e0 = _mm_packs_epi32(d0, d0);
    e0 = _mm_packus_epi16(e0, e0);
    *dst = _mm_cvtsi128_si32(e0);
}

static bool SDL_TARGETING("sse2") scale_mat_SSE(const Uint32 *src, int src_w, int src_h, int src_pitch, Uint32 *dst, int dst_w, int dst_h, int dst_pitch)
{
    BILINEAR___START

    for (i = 0; i < dst_h; i++) {
        int nb_block2;
        __m128i v_frac_h0;
        __m128i v_frac_h1;
        __m128i zero;

        BILINEAR___HEIGHT

        nb_block2 = middle / 2;

        v_frac_h0 = _mm_set1_epi16((short)frac_h0);
        v_frac_h1 = _mm_set1_epi16((short)frac_h1);
        zero = _mm_setzero_si128();

        while (left_pad_w--) {
            INTERPOL_BILINEAR_SSE(src_h0, src_h1, FRAC_ZERO, v_frac_h0, v_frac_h1, dst, zero);
            dst += 1;
        }

        while (nb_block2--) {
            int index_w_0, frac_w_0;
            int index_w_1, frac_w_1;

            const Uint32 *s_00_01, *s_02_03, *s_10_11, *s_12_13;

            __m128i x_00_01, x_10_11, x_02_03, x_12_13; /* Pixels in 4*uint8 in row */
            __m128i v_frac_w0, k0, l0, d0, e0;
            __m128i v_frac_w1, k1, l1, d1, e1;

            index_w_0 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_0 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            index_w_1 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_1 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            /*
                        x00............ x01   x02...........x03
                        .      .         .     .       .     .
                        j0     f0        j1    j2      f1    j3
                        .      .         .     .       .     .
                        .      .         .     .       .     .
                        .      .         .     .       .     .
                        x10............ x11   x12...........x13
             */
            s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_0);
            s_02_03 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_1);
            s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_0);
            s_12_13 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_1);

            const Uint32 wp0 = ((Uint32)(Uint16)frac_w_0 << 16) | (Uint32)(Uint16)(FRAC_ONE - frac_w_0);
            const Uint32 wp1 = ((Uint32)(Uint16)frac_w_1 << 16) | (Uint32)(Uint16)(FRAC_ONE - frac_w_1);
            v_frac_w0 = _mm_set1_epi32((int)wp0);
            v_frac_w1 = _mm_set1_epi32((int)wp1);

            x_00_01 = _mm_loadl_epi64((const __m128i *)s_00_01); // Load x00 and x01
            x_02_03 = _mm_loadl_epi64((const __m128i *)s_02_03);
            x_10_11 = _mm_loadl_epi64((const __m128i *)s_10_11);
            x_12_13 = _mm_loadl_epi64((const __m128i *)s_12_13);

            // Interpolation vertical
            k0 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_00_01, zero), v_frac_h1);
            l0 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_10_11, zero), v_frac_h0);
            k0 = _mm_add_epi16(k0, l0);
            k1 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_02_03, zero), v_frac_h1);
            l1 = _mm_mullo_epi16(_mm_unpacklo_epi8(x_12_13, zero), v_frac_h0);
            k1 = _mm_add_epi16(k1, l1);

            // Interpolation horizontal
            l0 = _mm_unpacklo_epi64(/* unused */ l0, k0);
            k0 = _mm_madd_epi16(_mm_unpackhi_epi16(l0, k0), v_frac_w0);
            l1 = _mm_unpacklo_epi64(/* unused */ l1, k1);
            k1 = _mm_madd_epi16(_mm_unpackhi_epi16(l1, k1), v_frac_w1);

            // Store 1 pixel
            d0 = _mm_srli_epi32(k0, PRECISION * 2);
            e0 = _mm_packs_epi32(d0, d0);
            e0 = _mm_packus_epi16(e0, e0);
            *dst++ = _mm_cvtsi128_si32(e0);

            // Store 1 pixel
            d1 = _mm_srli_epi32(k1, PRECISION * 2);
            e1 = _mm_packs_epi32(d1, d1);
            e1 = _mm_packus_epi16(e1, e1);
            *dst++ = _mm_cvtsi128_si32(e1);
        }

        // Last point
        if (middle & 0x1) {
            const Uint32 *s_00_01;
            const Uint32 *s_10_11;
            int index_w = 4 * SRC_INDEX(fp_sum_w);
            int frac_w = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);
            INTERPOL_BILINEAR_SSE(s_00_01, s_10_11, frac_w, v_frac_h0, v_frac_h1, dst, zero);
            dst += 1;
        }

        while (right_pad_w--) {
            int index_w = 4 * (src_w - 2);
            const Uint32 *s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            const Uint32 *s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);
            INTERPOL_BILINEAR_SSE(s_00_01, s_10_11, FRAC_ONE, v_frac_h0, v_frac_h1, dst, zero);
            dst += 1;
        }
        dst = (Uint32 *)((Uint8 *)dst + dst_gap);
    }
    return true;
}
#endif

#ifdef SDL_NEON_INTRINSICS

static SDL_INLINE void INTERPOL_BILINEAR_NEON(const Uint32 *s0, const Uint32 *s1, int frac_w, uint8x8_t v_frac_h0, uint8x8_t v_frac_h1, Uint32 *dst)
{
    uint8x8_t x_00_01, x_10_11; /* Pixels in 4*uint8 in row */
    uint16x8_t k0;
    uint32x4_t l0;
    uint16x8_t d0;
    uint8x8_t e0;

    x_00_01 = vreinterpret_u8_u32(vld1_u32(s0)); // Load 2 pixels
    x_10_11 = vreinterpret_u8_u32(vld1_u32(s1));

    /* Interpolated == x0 + frac * (x1 - x0) == x0 * (1 - frac) + x1 * frac */
    k0 = vmull_u8(x_00_01, v_frac_h1);     /* k0 := x0 * (1 - frac)    */
    k0 = vmlal_u8(k0, x_10_11, v_frac_h0); /* k0 += x1 * frac          */

    // k0 now contains 2 interpolated pixels { j0, j1 }
    l0 = vshll_n_u16(vget_low_u16(k0), PRECISION);
    l0 = vmlsl_n_u16(l0, vget_low_u16(k0), frac_w);
    l0 = vmlal_n_u16(l0, vget_high_u16(k0), frac_w);

    // Shift and narrow
    d0 = vcombine_u16(
        /* uint16x4_t */ vshrn_n_u32(l0, 2 * PRECISION),
        /* uint16x4_t */ vshrn_n_u32(l0, 2 * PRECISION));

    // Narrow again
    e0 = vmovn_u16(d0);

    // Store 1 pixel
    *dst = vget_lane_u32(vreinterpret_u32_u8(e0), 0);
}

static bool scale_mat_NEON(const Uint32 *src, int src_w, int src_h, int src_pitch, Uint32 *dst, int dst_w, int dst_h, int dst_pitch)
{
    BILINEAR___START

    for (i = 0; i < dst_h; i++) {
        int nb_block4;
        uint8x8_t v_frac_h0, v_frac_h1;

        BILINEAR___HEIGHT

        nb_block4 = middle / 4;

        v_frac_h0 = vmov_n_u8(frac_h0);
        v_frac_h1 = vmov_n_u8(frac_h1);

        while (left_pad_w--) {
            INTERPOL_BILINEAR_NEON(src_h0, src_h1, FRAC_ZERO, v_frac_h0, v_frac_h1, dst);
            dst += 1;
        }

        while (nb_block4--) {
            int index_w_0, frac_w_0;
            int index_w_1, frac_w_1;
            int index_w_2, frac_w_2;
            int index_w_3, frac_w_3;

            const Uint32 *s_00_01, *s_02_03, *s_04_05, *s_06_07;
            const Uint32 *s_10_11, *s_12_13, *s_14_15, *s_16_17;

            uint8x8_t x_00_01, x_10_11, x_02_03, x_12_13; /* Pixels in 4*uint8 in row */
            uint8x8_t x_04_05, x_14_15, x_06_07, x_16_17;

            uint16x8_t k0, k1, k2, k3;
            uint32x4_t l0, l1, l2, l3;
            uint16x8_t d0, d1;
            uint8x8_t e0, e1;
            uint32x4_t f0;

            index_w_0 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_0 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            index_w_1 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_1 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            index_w_2 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_2 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            index_w_3 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_3 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;

            s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_0);
            s_02_03 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_1);
            s_04_05 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_2);
            s_06_07 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_3);
            s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_0);
            s_12_13 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_1);
            s_14_15 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_2);
            s_16_17 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_3);

            // Interpolation vertical
            x_00_01 = vreinterpret_u8_u32(vld1_u32(s_00_01)); // Load 2 pixels
            x_02_03 = vreinterpret_u8_u32(vld1_u32(s_02_03));
            x_04_05 = vreinterpret_u8_u32(vld1_u32(s_04_05));
            x_06_07 = vreinterpret_u8_u32(vld1_u32(s_06_07));
            x_10_11 = vreinterpret_u8_u32(vld1_u32(s_10_11));
            x_12_13 = vreinterpret_u8_u32(vld1_u32(s_12_13));
            x_14_15 = vreinterpret_u8_u32(vld1_u32(s_14_15));
            x_16_17 = vreinterpret_u8_u32(vld1_u32(s_16_17));

            /* Interpolated == x0 + frac * (x1 - x0) == x0 * (1 - frac) + x1 * frac */
            k0 = vmull_u8(x_00_01, v_frac_h1);     /* k0 := x0 * (1 - frac)    */
            k0 = vmlal_u8(k0, x_10_11, v_frac_h0); /* k0 += x1 * frac          */

            k1 = vmull_u8(x_02_03, v_frac_h1);
            k1 = vmlal_u8(k1, x_12_13, v_frac_h0);

            k2 = vmull_u8(x_04_05, v_frac_h1);
            k2 = vmlal_u8(k2, x_14_15, v_frac_h0);

            k3 = vmull_u8(x_06_07, v_frac_h1);
            k3 = vmlal_u8(k3, x_16_17, v_frac_h0);

            // k0 now contains 2 interpolated pixels { j0, j1 }
            // k1 now contains 2 interpolated pixels { j2, j3 }
            // k2 now contains 2 interpolated pixels { j4, j5 }
            // k3 now contains 2 interpolated pixels { j6, j7 }

            l0 = vshll_n_u16(vget_low_u16(k0), PRECISION);
            l0 = vmlsl_n_u16(l0, vget_low_u16(k0), frac_w_0);
            l0 = vmlal_n_u16(l0, vget_high_u16(k0), frac_w_0);

            l1 = vshll_n_u16(vget_low_u16(k1), PRECISION);
            l1 = vmlsl_n_u16(l1, vget_low_u16(k1), frac_w_1);
            l1 = vmlal_n_u16(l1, vget_high_u16(k1), frac_w_1);

            l2 = vshll_n_u16(vget_low_u16(k2), PRECISION);
            l2 = vmlsl_n_u16(l2, vget_low_u16(k2), frac_w_2);
            l2 = vmlal_n_u16(l2, vget_high_u16(k2), frac_w_2);

            l3 = vshll_n_u16(vget_low_u16(k3), PRECISION);
            l3 = vmlsl_n_u16(l3, vget_low_u16(k3), frac_w_3);
            l3 = vmlal_n_u16(l3, vget_high_u16(k3), frac_w_3);

            // shift and narrow
            d0 = vcombine_u16(
                /* uint16x4_t */ vshrn_n_u32(l0, 2 * PRECISION),
                /* uint16x4_t */ vshrn_n_u32(l1, 2 * PRECISION));
            // narrow again
            e0 = vmovn_u16(d0);

            // Shift and narrow
            d1 = vcombine_u16(
                /* uint16x4_t */ vshrn_n_u32(l2, 2 * PRECISION),
                /* uint16x4_t */ vshrn_n_u32(l3, 2 * PRECISION));
            // Narrow again
            e1 = vmovn_u16(d1);

            f0 = vcombine_u32(vreinterpret_u32_u8(e0), vreinterpret_u32_u8(e1));
            // Store 4 pixels
            vst1q_u32(dst, f0);

            dst += 4;
        }

        if (middle & 0x2) {
            int index_w_0, frac_w_0;
            int index_w_1, frac_w_1;
            const Uint32 *s_00_01, *s_02_03;
            const Uint32 *s_10_11, *s_12_13;
            uint8x8_t x_00_01, x_10_11, x_02_03, x_12_13; /* Pixels in 4*uint8 in row */
            uint16x8_t k0, k1;
            uint32x4_t l0, l1;
            uint16x8_t d0;
            uint8x8_t e0;

            index_w_0 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_0 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            index_w_1 = 4 * SRC_INDEX(fp_sum_w);
            frac_w_1 = FRAC(fp_sum_w);
            fp_sum_w += fp_step_w;
            /*
                        x00............ x01   x02...........x03
                        .      .         .     .       .     .
                        j0   dest0       j1    j2    dest1   j3
                        .      .         .     .       .     .
                        .      .         .     .       .     .
                        .      .         .     .       .     .
                        x10............ x11   x12...........x13
            */
            s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_0);
            s_02_03 = (const Uint32 *)((const Uint8 *)src_h0 + index_w_1);
            s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_0);
            s_12_13 = (const Uint32 *)((const Uint8 *)src_h1 + index_w_1);

            // Interpolation vertical
            x_00_01 = vreinterpret_u8_u32(vld1_u32(s_00_01)); // Load 2 pixels
            x_02_03 = vreinterpret_u8_u32(vld1_u32(s_02_03));
            x_10_11 = vreinterpret_u8_u32(vld1_u32(s_10_11));
            x_12_13 = vreinterpret_u8_u32(vld1_u32(s_12_13));

            /* Interpolated == x0 + frac * (x1 - x0) == x0 * (1 - frac) + x1 * frac */
            k0 = vmull_u8(x_00_01, v_frac_h1);     /* k0 := x0 * (1 - frac)    */
            k0 = vmlal_u8(k0, x_10_11, v_frac_h0); /* k0 += x1 * frac          */

            k1 = vmull_u8(x_02_03, v_frac_h1);
            k1 = vmlal_u8(k1, x_12_13, v_frac_h0);

            // k0 now contains 2 interpolated pixels { j0, j1 }
            // k1 now contains 2 interpolated pixels { j2, j3 }

            l0 = vshll_n_u16(vget_low_u16(k0), PRECISION);
            l0 = vmlsl_n_u16(l0, vget_low_u16(k0), frac_w_0);
            l0 = vmlal_n_u16(l0, vget_high_u16(k0), frac_w_0);

            l1 = vshll_n_u16(vget_low_u16(k1), PRECISION);
            l1 = vmlsl_n_u16(l1, vget_low_u16(k1), frac_w_1);
            l1 = vmlal_n_u16(l1, vget_high_u16(k1), frac_w_1);

            // Shift and narrow

            d0 = vcombine_u16(
                /* uint16x4_t */ vshrn_n_u32(l0, 2 * PRECISION),
                /* uint16x4_t */ vshrn_n_u32(l1, 2 * PRECISION));

            // Narrow again
            e0 = vmovn_u16(d0);

            // Store 2 pixels
            vst1_u32(dst, vreinterpret_u32_u8(e0));
            dst += 2;
        }

        // Last point
        if (middle & 0x1) {
            int index_w = 4 * SRC_INDEX(fp_sum_w);
            int frac_w = FRAC(fp_sum_w);
            const Uint32 *s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            const Uint32 *s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);
            INTERPOL_BILINEAR_NEON(s_00_01, s_10_11, frac_w, v_frac_h0, v_frac_h1, dst);
            dst += 1;
        }

        while (right_pad_w--) {
            int index_w = 4 * (src_w - 2);
            const Uint32 *s_00_01 = (const Uint32 *)((const Uint8 *)src_h0 + index_w);
            const Uint32 *s_10_11 = (const Uint32 *)((const Uint8 *)src_h1 + index_w);
            INTERPOL_BILINEAR_NEON(s_00_01, s_10_11, FRAC_ONE, v_frac_h0, v_frac_h1, dst);
            dst += 1;
        }

        dst = (Uint32 *)((Uint8 *)dst + dst_gap);
    }
    return true;
}
#endif

bool SDL_StretchSurfaceUncheckedLinear(SDL_Surface *s, const SDL_Rect *srcrect, SDL_Surface *d, const SDL_Rect *dstrect)
{
    bool result = false;
    int src_w = srcrect->w;
    int src_h = srcrect->h;
    int dst_w = dstrect->w;
    int dst_h = dstrect->h;
    int src_pitch = s->pitch;
    int dst_pitch = d->pitch;
    Uint32 *src = (Uint32 *)((Uint8 *)s->pixels + (size_t)srcrect->x * 4u + (ptrdiff_t)srcrect->y * (ptrdiff_t)src_pitch);
    Uint32 *dst = (Uint32 *)((Uint8 *)d->pixels + (size_t)dstrect->x * 4u + (ptrdiff_t)dstrect->y * (ptrdiff_t)dst_pitch);

    if (src_w == 1) {
        return scale_mat_one_column(src, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    }

#ifdef SDL_NEON_INTRINSICS
    if (!result && SDL_HasNEON()) {
        result = scale_mat_NEON(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    }
#endif

#ifdef SDL_AVX2_INTRINSICS
    if (!result && SDL_HasAVX2()) {
        result = scale_mat_AVX2(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    }
#endif

#ifdef SDL_SSE2_INTRINSICS
    if (!result && SDL_HasSSE2()) {
        result = scale_mat_SSE(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    }
#endif

    if (!result) {
        result = scale_mat(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    }

    return result;
}

static bool SDL_ConvertAndStretchSurfaceUncheckedLinear(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_PixelFormat format = SDL_PromotePixelFormatTo8888(src->format);
    SDL_Colorspace colorspace = src->colorspace;
    SDL_PropertiesID props = src->props;
    SDL_Surface *src_tmp = NULL;
    SDL_Surface *dst_tmp = NULL;
    SDL_Rect src_tmp_rect = { 0, 0, srcrect->w, srcrect->h };
    SDL_Rect dst_tmp_rect = { 0, 0, dstrect->w, dstrect->h };
    bool result = false;

    src_tmp = SDL_CreateSurfaceUninitialized(srcrect->w, srcrect->h, format);
    if (!src_tmp) {
        goto done;
    }
    if (!SDL_ConvertPixelsAndColorspace(srcrect->w, srcrect->h, src->format, src->colorspace, src->props,
                                        (const Uint8 *)src->pixels + (size_t)srcrect->y * (size_t)src->pitch + (size_t)srcrect->x * (size_t)SDL_BYTESPERPIXEL(src->format), src->pitch,
                                        format, colorspace, props,
                                        src_tmp->pixels, src_tmp->pitch)) {
        goto done;
    }
    src = src_tmp;
    srcrect = &src_tmp_rect;

    dst_tmp = SDL_CreateSurfaceUninitialized(dstrect->w, dstrect->h, format);
    if (!dst_tmp) {
        goto done;
    }

    if (SDL_StretchSurfaceUncheckedLinear(src, srcrect, dst_tmp, &dst_tmp_rect)) {
        result = SDL_ConvertPixelsAndColorspace(dstrect->w, dstrect->h,
                                                format, colorspace, props,
                                                dst_tmp->pixels, dst_tmp->pitch,
                                                dst->format, dst->colorspace, dst->props,
                                                (Uint8 *)dst->pixels + (size_t)dstrect->y * (size_t)dst->pitch + (size_t)dstrect->x * (size_t)SDL_BYTESPERPIXEL(dst->format), dst->pitch);
    }

done:
    SDL_DestroySurface(src_tmp);
    SDL_DestroySurface(dst_tmp);
    return result;
}

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") scale_row_nearest_4_2x_avx2(Uint8 *dst, const Uint8 *src, int src_w)
{
    int x = 0;
    if (src_w >= 8) {
        for (; x + 16 <= src_w; x += 16) {
            const __m256i s0 = _mm256_loadu_si256((const SDL_m256i_u *)(const void *)(src + (size_t)x * 4u));
            const __m256i s1 = _mm256_loadu_si256((const SDL_m256i_u *)(const void *)(src + (size_t)(x + 8) * 4u));
            const __m256i u0_lo = _mm256_unpacklo_epi32(s0, s0);
            const __m256i u0_hi = _mm256_unpackhi_epi32(s0, s0);
            const __m256i u1_lo = _mm256_unpacklo_epi32(s1, s1);
            const __m256i u1_hi = _mm256_unpackhi_epi32(s1, s1);
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 0u), _mm256_permute2x128_si256(u0_lo, u0_hi, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 32u), _mm256_permute2x128_si256(u0_lo, u0_hi, 0x31));
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 64u), _mm256_permute2x128_si256(u1_lo, u1_hi, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 96u), _mm256_permute2x128_si256(u1_lo, u1_hi, 0x31));
        }
        for (; x + 8 <= src_w; x += 8) {
            const __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)(const void *)(src + (size_t)x * 4u));
            const __m256i u_lo = _mm256_unpacklo_epi32(s, s);
            const __m256i u_hi = _mm256_unpackhi_epi32(s, s);
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 0u), _mm256_permute2x128_si256(u_lo, u_hi, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(void *)(dst + (size_t)x * 8u + 32u), _mm256_permute2x128_si256(u_lo, u_hi, 0x31));
        }
        _mm256_zeroupper();
    }
    for (; x < src_w; ++x) {
        Uint32 p;
        SDL_memcpy(&p, src + (size_t)x * 4u, 4);
        SDL_memcpy(dst + (size_t)x * 8u, &p, 4);
        SDL_memcpy(dst + (size_t)x * 8u + 4u, &p, 4);
    }
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static void SDL_TARGETING("sse2") scale_row_nearest_4_2x_sse2(Uint8 *dst, const Uint8 *src, int src_w)
{
    int x = 0;
    for (; x + 4 <= src_w; x += 4) {
        const __m128i s = _mm_loadu_si128((const SDL_m128i_u *)(const void *)(src + (size_t)x * 4u));
        const __m128i lo = _mm_unpacklo_epi32(s, s);
        const __m128i hi = _mm_unpackhi_epi32(s, s);
        _mm_storeu_si128((SDL_m128i_u *)(void *)(dst + (size_t)x * 8u), lo);
        _mm_storeu_si128((SDL_m128i_u *)(void *)(dst + (size_t)x * 8u + 16u), hi);
    }
    for (; x < src_w; ++x) {
        Uint32 p;
        SDL_memcpy(&p, src + (size_t)x * 4u, 4);
        SDL_memcpy(dst + (size_t)x * 8u, &p, 4);
        SDL_memcpy(dst + (size_t)x * 8u + 4u, &p, 4);
    }
}
#endif

#define SDL_SCALE_NEAREST__START                        \
    int i;                                              \
    Uint64 posy, incy;                                  \
    Uint64 posx, incx;                                  \
    Uint64 srcy;                                        \
    Uint64 prev_srcy = (Uint64)-1;                      \
    const Uint8 *prev_dst_row = NULL;                   \
    const size_t row_bytes = (size_t)bpp * (size_t)dst_w; \
    int n;                                              \
    const Uint8 *src_h0;                                \
    incy = ((Uint64)src_h << 16) / dst_h;               \
    incx = ((Uint64)src_w << 16) / dst_w;               \
    posy = incy / 2;

#define SDL_SCALE_NEAREST__ROW_BEGIN                               \
    srcy = (posy >> 16);                                           \
    posy += incy;                                                  \
    if (srcy == prev_srcy && prev_dst_row != NULL) {               \
        SDL_memcpy(dst, prev_dst_row, row_bytes);                  \
        dst += dst_pitch;                                          \
        continue;                                                  \
    }                                                              \
    prev_srcy = srcy;                                              \
    prev_dst_row = dst;                                            \
    src_h0 = src_ptr + (ptrdiff_t)srcy * (ptrdiff_t)src_pitch;     \
    posx = incx / 2;                                               \
    n = dst_w;

static bool scale_mat_nearest_1(const Uint8 *src_ptr, int src_w, int src_h, int src_pitch, Uint8 *dst, int dst_w, int dst_h, int dst_pitch)
{
    Uint32 bpp = 1;
    SDL_SCALE_NEAREST__START
    for (i = 0; i < dst_h; i++) {
        SDL_SCALE_NEAREST__ROW_BEGIN
        const Uint8 *src_row = src_h0;
        Uint8 *dst_row = dst;
        while (n--) {
            *dst_row++ = src_row[posx >> 16];
            posx += incx;
        }
        dst += dst_pitch;
    }
    return true;
}

static bool scale_mat_nearest_2(const Uint8 *src_ptr, int src_w, int src_h, int src_pitch, Uint8 *dst, int dst_w, int dst_h, int dst_pitch)
{
    Uint32 bpp = 2;
    SDL_SCALE_NEAREST__START
    for (i = 0; i < dst_h; i++) {
        SDL_SCALE_NEAREST__ROW_BEGIN
        if ((((uintptr_t)src_h0 | (uintptr_t)dst) & 1u) == 0) {
            const Uint16 *src_row = (const Uint16 *)src_h0;
            Uint16 *dst_row = (Uint16 *)dst;
            while (n--) {
                *dst_row++ = src_row[posx >> 16];
                posx += incx;
            }
        } else {
            Uint8 *dst_row = dst;
            while (n--) {
                const Uint8 *s = src_h0 + (size_t)(posx >> 16) * 2u;
                dst_row[0] = s[0];
                dst_row[1] = s[1];
                dst_row += 2;
                posx += incx;
            }
        }
        dst += dst_pitch;
    }
    return true;
}

static bool scale_mat_nearest_3(const Uint8 *src_ptr, int src_w, int src_h, int src_pitch, Uint8 *dst, int dst_w, int dst_h, int dst_pitch)
{
    Uint32 bpp = 3;
    SDL_SCALE_NEAREST__START
    for (i = 0; i < dst_h; i++) {
        SDL_SCALE_NEAREST__ROW_BEGIN
        Uint8 *dst_row = dst;
        while (n--) {
            const Uint8 *src = src_h0 + (size_t)bpp * (size_t)(posx >> 16);
            posx += incx;
            dst_row[0] = src[0];
            dst_row[1] = src[1];
            dst_row[2] = src[2];
            dst_row += 3;
        }
        dst += dst_pitch;
    }
    return true;
}

static bool scale_mat_nearest_4(const Uint8 *src_ptr, int src_w, int src_h, int src_pitch, Uint8 *dst, int dst_w, int dst_h, int dst_pitch)
{
    Uint32 bpp = 4;
    SDL_SCALE_NEAREST__START
    const bool is_exact_2x = (dst_w == src_w * 2) && (incx == 0x8000u);
    const bool use_u32_fp = (src_w <= 65535 && dst_w <= 65535 && incx <= 0xFFFFFFFFULL);
#ifdef SDL_AVX2_INTRINSICS
    const bool use_avx2_2x = is_exact_2x && SDL_HasAVX2();
#endif
#ifdef SDL_SSE2_INTRINSICS
    const bool use_sse2_2x = is_exact_2x && SDL_HasSSE2();
#endif

    for (i = 0; i < dst_h; i++) {
        SDL_SCALE_NEAREST__ROW_BEGIN
        if (dst_w == src_w) {
            SDL_memcpy(dst, src_h0, row_bytes);
            dst += dst_pitch;
            continue;
        }
        if (is_exact_2x) {
#ifdef SDL_AVX2_INTRINSICS
            if (use_avx2_2x) {
                scale_row_nearest_4_2x_avx2(dst, src_h0, src_w);
            } else
#endif
#ifdef SDL_SSE2_INTRINSICS
            if (use_sse2_2x) {
                scale_row_nearest_4_2x_sse2(dst, src_h0, src_w);
            } else
#endif
            if ((((uintptr_t)src_h0 | (uintptr_t)dst) & 3u) == 0) {
                const Uint32 *s = (const Uint32 *)src_h0;
                Uint32 *d = (Uint32 *)dst;
                for (int x = 0; x < src_w; ++x) {
                    const Uint32 p = s[x];
                    d[0] = p;
                    d[1] = p;
                    d += 2;
                }
            } else {
                for (int x = 0; x < src_w; ++x) {
                    Uint32 p;
                    SDL_memcpy(&p, src_h0 + (size_t)x * 4u, 4);
                    SDL_memcpy(dst + (size_t)x * 8u, &p, 4);
                    SDL_memcpy(dst + (size_t)x * 8u + 4u, &p, 4);
                }
            }
            dst += dst_pitch;
            continue;
        }
        if ((((uintptr_t)src_h0 | (uintptr_t)dst) & 3u) == 0) {
            const Uint32 *s = (const Uint32 *)src_h0;
            Uint32 *d = (Uint32 *)dst;
            if (use_u32_fp) {
                Uint32 px = (Uint32)posx;
                const Uint32 ix = (Uint32)incx;
                while (n >= 4) {
                    d[0] = s[px >> 16];
                    px += ix;
                    d[1] = s[px >> 16];
                    px += ix;
                    d[2] = s[px >> 16];
                    px += ix;
                    d[3] = s[px >> 16];
                    px += ix;
                    d += 4;
                    n -= 4;
                }
                while (n--) {
                    *d++ = s[px >> 16];
                    px += ix;
                }
            } else {
                while (n--) {
                    *d++ = s[posx >> 16];
                    posx += incx;
                }
            }
        } else {
            Uint8 *d = dst;
            while (n--) {
                SDL_memcpy(d, src_h0 + (size_t)(posx >> 16) * 4u, 4);
                d += 4;
                posx += incx;
            }
        }
        dst += dst_pitch;
    }
    return true;
}

static bool scale_mat_nearest_n(const Uint8 *src_ptr, int src_w, int src_h, int src_pitch, Uint8 *dst, int dst_w, int dst_h, int dst_pitch, Uint32 bpp)
{
    SDL_SCALE_NEAREST__START
    for (i = 0; i < dst_h; i++) {
        SDL_SCALE_NEAREST__ROW_BEGIN
        Uint8 *dst_row = dst;
        while (n--) {
            const Uint64 srcx = bpp * (posx >> 16);
            posx += incx;
            SDL_memcpy(dst_row, src_h0 + srcx, bpp);
            dst_row += bpp;
        }
        dst += dst_pitch;
    }
    return true;
}

bool SDL_StretchSurfaceUncheckedNearest(SDL_Surface *s, const SDL_Rect *srcrect, SDL_Surface *d, const SDL_Rect *dstrect)
{
    int src_w = srcrect->w;
    int src_h = srcrect->h;
    int dst_w = dstrect->w;
    int dst_h = dstrect->h;
    int src_pitch = s->pitch;
    int dst_pitch = d->pitch;
    int bpp = SDL_BYTESPERPIXEL(d->format);

    const Uint8 *src = (const Uint8 *)s->pixels + (size_t)srcrect->x * (size_t)bpp + (ptrdiff_t)srcrect->y * (ptrdiff_t)src_pitch;
    Uint8 *dst = (Uint8 *)d->pixels + (size_t)dstrect->x * (size_t)bpp + (ptrdiff_t)dstrect->y * (ptrdiff_t)dst_pitch;

    if (bpp == 4) {
        return scale_mat_nearest_4(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    } else if (bpp == 3) {
        return scale_mat_nearest_3(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    } else if (bpp == 2) {
        return scale_mat_nearest_2(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    } else if (bpp == 1) {
        return scale_mat_nearest_1(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch);
    } else {
        return scale_mat_nearest_n(src, src_w, src_h, src_pitch, dst, dst_w, dst_h, dst_pitch, bpp);
    }
}
