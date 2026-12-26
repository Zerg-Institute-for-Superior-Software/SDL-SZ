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

#ifdef SDL_HAVE_BLIT_A

#include "SDL_pixels_c.h"
#include "SDL_surface_c.h"

#ifdef SDL_SVE2_INTRINSICS
#include "./arm/SDL_sve2_blit_A.h"
#endif

// Functions to perform alpha blended blitting

#ifdef SDL_SSE2_INTRINSICS

static void SDL_TARGETING("sse2") Blit888to888SurfaceAlphaSSE2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    Uint8 alpha = info->a;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const Uint32 src_alpha = ~(dstfmt->Rmask | dstfmt->Gmask | dstfmt->Bmask);
    const Uint32 fill = dstfmt->Amask ? 0 : src_alpha;

    const __m128i src_alpha_mask = _mm_set1_epi32((int)src_alpha);
    const __m128i alpha_fill_mask = _mm_set1_epi32((int)fill);
    const __m128i srcA = _mm_set1_epi16(alpha);

    while (height--) {
        int i = 0;

        for (; i + 4 <= width; i += 4) {
            // Load 4 src pixels
            __m128i src128 = _mm_loadu_si128((const SDL_m128i_u *)src);

            // Load 4 dst pixels
            __m128i dst128 = _mm_loadu_si128((const SDL_m128i_u *)dst);

            // The source is opaque
            src128 = _mm_or_si128(src128, src_alpha_mask);

            __m128i src_lo = _mm_unpacklo_epi8(src128, _mm_setzero_si128());
            __m128i src_hi = _mm_unpackhi_epi8(src128, _mm_setzero_si128());

            __m128i dst_lo = _mm_unpacklo_epi8(dst128, _mm_setzero_si128());
            __m128i dst_hi = _mm_unpackhi_epi8(dst128, _mm_setzero_si128());

            // dst = ((src - dst) * srcA) + ((dst << 8) - dst)
            dst_lo = _mm_add_epi16(_mm_mullo_epi16(_mm_sub_epi16(src_lo, dst_lo), srcA),
                                      _mm_sub_epi16(_mm_slli_epi16(dst_lo, 8), dst_lo));
            dst_hi = _mm_add_epi16(_mm_mullo_epi16(_mm_sub_epi16(src_hi, dst_hi), srcA),
                                      _mm_sub_epi16(_mm_slli_epi16(dst_hi, 8), dst_hi));

            // dst += 0x1U (use 0x80 to round instead of floor)
            dst_lo = _mm_add_epi16(dst_lo, _mm_set1_epi16(1));
            dst_hi = _mm_add_epi16(dst_hi, _mm_set1_epi16(1));

            // dst = (dst + (dst >> 8)) >> 8
            dst_lo = _mm_srli_epi16(_mm_add_epi16(dst_lo, _mm_srli_epi16(dst_lo, 8)), 8);
            dst_hi = _mm_srli_epi16(_mm_add_epi16(dst_hi, _mm_srli_epi16(dst_hi, 8)), 8);

            dst128 = _mm_packus_epi16(dst_lo, dst_hi);

            // Set the unused channels of dst to 255
            dst128 = _mm_or_si128(dst128, alpha_fill_mask);

            _mm_storeu_si128((SDL_m128i_u *)dst, dst128);

            src += 16;
            dst += 16;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            src32 |= src_alpha;

            FACTOR_BLEND_8888(src32, dst32, alpha);

            dst32 |= fill;
            SDL_memcpy(dst, &dst32, 4);

            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

#endif

#ifdef SDL_LSX_INTRINSICS

static void SDL_TARGETING("lsx") Blit8888to8888PixelAlphaSwizzleLSX(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    bool fill_alpha = !dstfmt->Amask;
    Uint32 dstAmask, dstAshift;
    const Uint8 offsets[] = {0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12};

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    const __m128i const_0xff00 = __lsx_vreplgr2vr_h(0xff00);
    const __m128i const_128 = __lsx_vreplgr2vr_b((Uint8)128);
    const __m128i const_32641 = __lsx_vreplgr2vr_h(32641);
    const __m128i const_257 = __lsx_vreplgr2vr_h(257);

    // The byte offsets for the start of each pixel
    const __m128i mask_offsets = __lsx_vld(offsets, 0);

    const __m128i convert_mask = __lsx_vadd_w(
        __lsx_vreplgr2vr_w(
            ((srcfmt->Rshift >> 3) << dstfmt->Rshift) |
            ((srcfmt->Gshift >> 3) << dstfmt->Gshift) |
            ((srcfmt->Bshift >> 3) << dstfmt->Bshift)),
        mask_offsets);

    const __m128i alpha_splat_mask = __lsx_vadd_b(__lsx_vreplgr2vr_b(srcfmt->Ashift >> 3), mask_offsets);
    const __m128i alpha_fill_mask = __lsx_vreplgr2vr_w((int)dstAmask);

    while (height--) {
        int i = 0;

        for (; i + 4 <= width; i += 4) {
            __m128i src128 = __lsx_vld(src, 0);
            __m128i dst128 = __lsx_vld(dst, 0);

            __m128i srcA = __lsx_vshuf_b(src128, src128, alpha_splat_mask);
            src128 = __lsx_vshuf_b(src128, src128, convert_mask);

            src128 = __lsx_vor_v(src128, alpha_fill_mask);

            __m128i srca_lo = __lsx_vilvl_b(srcA, srcA);
            __m128i srca_hi = __lsx_vilvh_b(srcA, srcA);

            srca_lo = __lsx_vxor_v(srca_lo, const_0xff00);
            srca_hi = __lsx_vxor_v(srca_hi, const_0xff00);

            src128 = __lsx_vsub_b(src128, const_128);
            dst128 = __lsx_vsub_b(dst128, const_128);

            __m128i tmp = __lsx_vilvl_b(dst128, src128);
            __m128i dst_lo = __lsx_vsadd_h(__lsx_vmulwev_h_bu_b(srca_lo, tmp), __lsx_vmulwod_h_bu_b(srca_lo, tmp));
            tmp = __lsx_vilvh_b(dst128, src128);
            __m128i dst_hi = __lsx_vsadd_h(__lsx_vmulwev_h_bu_b(srca_hi, tmp), __lsx_vmulwod_h_bu_b(srca_hi, tmp));

            dst_lo = __lsx_vadd_h(dst_lo, const_32641);
            dst_hi = __lsx_vadd_h(dst_hi, const_32641);

            dst_lo = __lsx_vmuh_hu(dst_lo, const_257);
            dst_hi = __lsx_vmuh_hu(dst_hi, const_257);

            dst128 = __lsx_vssrarni_bu_h(dst_hi, dst_lo, 0);
            if (fill_alpha) {
                dst128 = __lsx_vor_v(dst128, alpha_fill_mask);
            }
            __lsx_vst(dst128, dst, 0);

            src += 16;
            dst += 16;
        }

        for (; i < width; ++i) {
            Uint32 src32 = *(Uint32 *)src;
            Uint32 dst32 = *(Uint32 *)dst;
            ALPHA_BLEND_SWIZZLE_8888(src32, dst32, srcfmt, dstfmt);
            if (fill_alpha) {
                dst32 |= dstAmask;
            }
            *(Uint32 *)dst = dst32;
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

#endif

// fast RGB888->(A)RGB888 blending with surface alpha=128 special case
static void BlitRGBtoRGBSurfaceAlpha128(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint32 *srcp = (Uint32 *)info->src;
    int srcskip = info->src_skip >> 2;
    Uint32 *dstp = (Uint32 *)info->dst;
    int dstskip = info->dst_skip >> 2;
    const Uint32 fill = info->dst_fmt->Amask ? 0 : 0xff000000;

    while (height--) {
        /* *INDENT-OFF* */ // clang-format off
        DUFFS_LOOP({
            Uint32 s = *srcp++ | 0xff000000;
            Uint32 d = *dstp;
            *dstp++ = (((s & 0xfefefefe) >> 1) + ((d & 0xfefefefe) >> 1)
                   + (s & d & 0x01010101)) | fill;
        }, width);
        /* *INDENT-ON* */ // clang-format on
        srcp += srcskip;
        dstp += dstskip;
    }
}

// fast RGB888->(A)RGB888 blending with surface alpha
static void BlitRGBtoRGBSurfaceAlpha(SDL_BlitInfo *info)
{
    unsigned alpha = info->a;
    if (alpha == 128) {
        BlitRGBtoRGBSurfaceAlpha128(info);
    } else {
        int width = info->dst_w;
        int height = info->dst_h;
        Uint32 *srcp = (Uint32 *)info->src;
        int srcskip = info->src_skip >> 2;
        Uint32 *dstp = (Uint32 *)info->dst;
        int dstskip = info->dst_skip >> 2;
        const Uint32 fill = info->dst_fmt->Amask ? 0 : 0xff000000;
        Uint32 s;
        Uint32 d;

        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
            DUFFS_LOOP({
                s = *srcp | 0xff000000;
                d = *dstp;

                FACTOR_BLEND_8888(s, d, alpha);

                *dstp = d | fill;
                ++srcp;
                ++dstp;
            }, width);
            /* *INDENT-ON* */ // clang-format on
            srcp += srcskip;
            dstp += dstskip;
        }
    }
}

// 16bpp special case for per-surface alpha=50%: blend 2 pixels in parallel

// blend a single 16 bit pixel at 50%
#define BLEND16_50(d, s, mask) \
    ((((s & mask) + (d & mask)) >> 1) + (s & d & (~mask & 0xffff)))

// blend two 16 bit pixels at 50%
#define BLEND2x16_50(d, s, mask) \
    (((s & (mask | mask << 16)) >> 1) + ((d & (mask | mask << 16)) >> 1) + (s & d & (~(mask | mask << 16))))

static void Blit16to16SurfaceAlpha128(SDL_BlitInfo *info, Uint32 mask)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint16 *srcp = (Uint16 *)info->src;
    int srcskip = info->src_skip >> 1;
    Uint16 *dstp = (Uint16 *)info->dst;
    int dstskip = info->dst_skip >> 1;

    while (height--) {
        if (((uintptr_t)srcp ^ (uintptr_t)dstp) & 2) {
            // Source and destination have different 32-bit parity; align dstp and load srcp safely via memcpy.
            int w = width;

            // handle odd destination
            if (w > 0 && ((uintptr_t)dstp & 2)) {
                Uint16 d = *dstp, s = *srcp;
                *dstp = BLEND16_50(d, s, mask);
                dstp++;
                srcp++;
                w--;
            }

            while (w > 1) {
                Uint32 sw, dw;
                SDL_memcpy(&sw, srcp, sizeof(sw));
                dw = *(Uint32 *)dstp;
                *(Uint32 *)dstp = BLEND2x16_50(dw, sw, mask);
                dstp += 2;
                srcp += 2;
                w -= 2;
            }

            // final pixel if any
            if (w) {
                Uint16 d = *dstp, s = *srcp;
                *dstp = BLEND16_50(d, s, mask);
                srcp++;
                dstp++;
            }
            srcp += srcskip;
            dstp += dstskip;
        } else {
            // source and destination are aligned
            int w = width;

            // first odd pixel?
            if (w > 0 && ((uintptr_t)srcp & 2)) {
                Uint16 d = *dstp, s = *srcp;
                *dstp = BLEND16_50(d, s, mask);
                srcp++;
                dstp++;
                w--;
            }
            // srcp and dstp are now 32-bit aligned

            while (w > 1) {
                Uint32 sw = *(Uint32 *)srcp;
                Uint32 dw = *(Uint32 *)dstp;
                *(Uint32 *)dstp = BLEND2x16_50(dw, sw, mask);
                srcp += 2;
                dstp += 2;
                w -= 2;
            }

            // last odd pixel?
            if (w) {
                Uint16 d = *dstp, s = *srcp;
                *dstp = BLEND16_50(d, s, mask);
                srcp++;
                dstp++;
            }
            srcp += srcskip;
            dstp += dstskip;
        }
    }
}

#ifdef SDL_MMX_INTRINSICS

// fast RGB565->RGB565 blending with surface alpha
static void SDL_TARGETING("mmx") Blit565to565SurfaceAlphaMMX(SDL_BlitInfo *info)
{
    unsigned alpha = info->a;
    if (alpha == 128) {
        Blit16to16SurfaceAlpha128(info, 0xf7de);
    } else {
        int width = info->dst_w;
        int height = info->dst_h;
        Uint16 *srcp = (Uint16 *)info->src;
        int srcskip = info->src_skip >> 1;
        Uint16 *dstp = (Uint16 *)info->dst;
        int dstskip = info->dst_skip >> 1;
        Uint32 s, d;

#ifdef USE_DUFFS_LOOP
        __m64 src1, dst1, src2, dst2, gmask, bmask, mm_res, mm_alpha;

        alpha &= ~(1 + 2 + 4);             // cut alpha to get the exact same behaviour
        mm_alpha = _mm_set_pi32(0, alpha); // 0000000A -> mm_alpha
        alpha >>= 3;                       // downscale alpha to 5 bits

        mm_alpha = _mm_unpacklo_pi16(mm_alpha, mm_alpha); // 00000A0A -> mm_alpha
        mm_alpha = _mm_unpacklo_pi32(mm_alpha, mm_alpha); // 0A0A0A0A -> mm_alpha
        /* position alpha to allow for mullo and mulhi on diff channels
           to reduce the number of operations */
        mm_alpha = _mm_slli_si64(mm_alpha, 3);

        // Setup the 565 color channel masks
        gmask = _mm_set_pi32(0x07E007E0, 0x07E007E0); // MASKGREEN -> gmask
        bmask = _mm_set_pi32(0x001F001F, 0x001F001F); // MASKBLUE -> bmask
#endif

        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
            DUFFS_LOOP_124(
            {
                s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x07e0f81f;
                d = (d | d << 16) & 0x07e0f81f;
                d += (s - d) * alpha >> 5;
                d &= 0x07e0f81f;
                *dstp++ = (Uint16)(d | d >> 16);
            },{
                s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x07e0f81f;
                d = (d | d << 16) & 0x07e0f81f;
                d += (s - d) * alpha >> 5;
                d &= 0x07e0f81f;
                *dstp++ = (Uint16)(d | d >> 16);
                s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x07e0f81f;
                d = (d | d << 16) & 0x07e0f81f;
                d += (s - d) * alpha >> 5;
                d &= 0x07e0f81f;
                *dstp++ = (Uint16)(d | d >> 16);
            },{
                SDL_memcpy(&src1, srcp, sizeof(src1)); // 4 src pixels -> src1
                SDL_memcpy(&dst1, dstp, sizeof(dst1)); // 4 dst pixels -> dst1

                // red
                src2 = src1;
                src2 = _mm_srli_pi16(src2, 11); // src2 >> 11 -> src2 [000r 000r 000r 000r]

                dst2 = dst1;
                dst2 = _mm_srli_pi16(dst2, 11); // dst2 >> 11 -> dst2 [000r 000r 000r 000r]

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mullo_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_srli_pi16(src2, 11); // src2 >> 11 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2
                dst2 = _mm_slli_pi16(dst2, 11); // dst2 << 11 -> dst2

                mm_res = dst2; // RED -> mm_res

                // green -- process the bits in place
                src2 = src1;
                src2 = _mm_and_si64(src2, gmask); // src & MASKGREEN -> src2

                dst2 = dst1;
                dst2 = _mm_and_si64(dst2, gmask); // dst & MASKGREEN -> dst2

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mulhi_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_slli_pi16(src2, 5); // src2 << 5 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2

                mm_res = _mm_or_si64(mm_res, dst2); // RED | GREEN -> mm_res

                // blue
                src2 = src1;
                src2 = _mm_and_si64(src2, bmask); // src & MASKBLUE -> src2[000b 000b 000b 000b]

                dst2 = dst1;
                dst2 = _mm_and_si64(dst2, bmask); // dst & MASKBLUE -> dst2[000b 000b 000b 000b]

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mullo_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_srli_pi16(src2, 11); // src2 >> 11 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2
                dst2 = _mm_and_si64(dst2, bmask); // dst2 & MASKBLUE -> dst2

                mm_res = _mm_or_si64(mm_res, dst2); // RED | GREEN | BLUE -> mm_res

                SDL_memcpy(dstp, &mm_res, sizeof(mm_res)); // mm_res -> 4 dst pixels

                srcp += 4;
                dstp += 4;
            }, width);
            /* *INDENT-ON* */ // clang-format on
            srcp += srcskip;
            dstp += dstskip;
        }
        _mm_empty();
    }
}

// fast RGB555->RGB555 blending with surface alpha
static void SDL_TARGETING("mmx") Blit555to555SurfaceAlphaMMX(SDL_BlitInfo *info)
{
    unsigned alpha = info->a;
    if (alpha == 128) {
        Blit16to16SurfaceAlpha128(info, 0x7bde);
    } else {
        int width = info->dst_w;
        int height = info->dst_h;
        Uint16 *srcp = (Uint16 *)info->src;
        int srcskip = info->src_skip >> 1;
        Uint16 *dstp = (Uint16 *)info->dst;
        int dstskip = info->dst_skip >> 1;
        Uint32 s, d;

#ifdef USE_DUFFS_LOOP
        __m64 src1, dst1, src2, dst2, rmask, gmask, bmask, mm_res, mm_alpha;

        alpha &= ~(1 + 2 + 4);             // cut alpha to get the exact same behaviour
        mm_alpha = _mm_set_pi32(0, alpha); // 0000000A -> mm_alpha
        alpha >>= 3;                       // downscale alpha to 5 bits

        mm_alpha = _mm_unpacklo_pi16(mm_alpha, mm_alpha); // 00000A0A -> mm_alpha
        mm_alpha = _mm_unpacklo_pi32(mm_alpha, mm_alpha); // 0A0A0A0A -> mm_alpha
        /* position alpha to allow for mullo and mulhi on diff channels
           to reduce the number of operations */
        mm_alpha = _mm_slli_si64(mm_alpha, 3);

        // Setup the 555 color channel masks
        rmask = _mm_set_pi32(0x7C007C00, 0x7C007C00); // MASKRED -> rmask
        gmask = _mm_set_pi32(0x03E003E0, 0x03E003E0); // MASKGREEN -> gmask
        bmask = _mm_set_pi32(0x001F001F, 0x001F001F); // MASKBLUE -> bmask
#endif
        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
            DUFFS_LOOP_124(
            {
                s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x03e07c1f;
                d = (d | d << 16) & 0x03e07c1f;
                d += (s - d) * alpha >> 5;
                d &= 0x03e07c1f;
                *dstp++ = (Uint16)(d | d >> 16);
            },{
                s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x03e07c1f;
                d = (d | d << 16) & 0x03e07c1f;
                d += (s - d) * alpha >> 5;
                d &= 0x03e07c1f;
                *dstp++ = (Uint16)(d | d >> 16);
                    s = *srcp++;
                d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x03e07c1f;
                d = (d | d << 16) & 0x03e07c1f;
                d += (s - d) * alpha >> 5;
                d &= 0x03e07c1f;
                *dstp++ = (Uint16)(d | d >> 16);
            },{
                SDL_memcpy(&src1, srcp, sizeof(src1)); // 4 src pixels -> src1
                SDL_memcpy(&dst1, dstp, sizeof(dst1)); // 4 dst pixels -> dst1

                // red -- process the bits in place
                src2 = src1;
                src2 = _mm_and_si64(src2, rmask); // src & MASKRED -> src2

                dst2 = dst1;
                dst2 = _mm_and_si64(dst2, rmask); // dst & MASKRED -> dst2

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mulhi_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_slli_pi16(src2, 5); // src2 << 5 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2
                dst2 = _mm_and_si64(dst2, rmask); // dst2 & MASKRED -> dst2

                mm_res = dst2; // RED -> mm_res

                // green -- process the bits in place
                src2 = src1;
                src2 = _mm_and_si64(src2, gmask); // src & MASKGREEN -> src2

                dst2 = dst1;
                dst2 = _mm_and_si64(dst2, gmask); // dst & MASKGREEN -> dst2

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mulhi_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_slli_pi16(src2, 5); // src2 << 5 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2

                mm_res = _mm_or_si64(mm_res, dst2); // RED | GREEN -> mm_res

                // blue
                src2 = src1; // src -> src2
                src2 = _mm_and_si64(src2, bmask); // src & MASKBLUE -> src2[000b 000b 000b 000b]

                dst2 = dst1; // dst -> dst2
                dst2 = _mm_and_si64(dst2, bmask); // dst & MASKBLUE -> dst2[000b 000b 000b 000b]

                // blend
                src2 = _mm_sub_pi16(src2, dst2);// src - dst -> src2
                src2 = _mm_mullo_pi16(src2, mm_alpha); /* src2 * alpha -> src2 */
                src2 = _mm_srli_pi16(src2, 11); // src2 >> 11 -> src2
                dst2 = _mm_add_pi16(src2, dst2); // src2 + dst2 -> dst2
                dst2 = _mm_and_si64(dst2, bmask); // dst2 & MASKBLUE -> dst2

                mm_res = _mm_or_si64(mm_res, dst2); // RED | GREEN | BLUE -> mm_res

                SDL_memcpy(dstp, &mm_res, sizeof(mm_res)); // mm_res -> 4 dst pixels

                srcp += 4;
                dstp += 4;
            }, width);
            /* *INDENT-ON* */ // clang-format on
            srcp += srcskip;
            dstp += dstskip;
        }
        _mm_empty();
    }
}

#endif // SDL_MMX_INTRINSICS

// fast RGB565->RGB565 blending with surface alpha
static void Blit565to565SurfaceAlpha(SDL_BlitInfo *info)
{
    unsigned alpha = info->a;
    if (alpha == 128) {
        Blit16to16SurfaceAlpha128(info, 0xf7de);
    } else {
        int width = info->dst_w;
        int height = info->dst_h;
        Uint16 *srcp = (Uint16 *)info->src;
        int srcskip = info->src_skip >> 1;
        Uint16 *dstp = (Uint16 *)info->dst;
        int dstskip = info->dst_skip >> 1;
        alpha >>= 3; // downscale alpha to 5 bits

        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
            DUFFS_LOOP({
                Uint32 s = *srcp++;
                Uint32 d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x07e0f81f;
                d = (d | d << 16) & 0x07e0f81f;
                d += (s - d) * alpha >> 5;
                d &= 0x07e0f81f;
                *dstp++ = (Uint16)(d | d >> 16);
            }, width);
            /* *INDENT-ON* */ // clang-format on
            srcp += srcskip;
            dstp += dstskip;
        }
    }
}

// fast RGB555->RGB555 blending with surface alpha
static void Blit555to555SurfaceAlpha(SDL_BlitInfo *info)
{
    unsigned alpha = info->a; // downscale alpha to 5 bits
    if (alpha == 128) {
        Blit16to16SurfaceAlpha128(info, 0x7bde);
    } else {
        int width = info->dst_w;
        int height = info->dst_h;
        Uint16 *srcp = (Uint16 *)info->src;
        int srcskip = info->src_skip >> 1;
        Uint16 *dstp = (Uint16 *)info->dst;
        int dstskip = info->dst_skip >> 1;
        alpha >>= 3; // downscale alpha to 5 bits

        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
            DUFFS_LOOP({
                Uint32 s = *srcp++;
                Uint32 d = *dstp;
                /*
                 * shift out the middle component (green) to
                 * the high 16 bits, and process all three RGB
                 * components at the same time.
                 */
                s = (s | s << 16) & 0x03e07c1f;
                d = (d | d << 16) & 0x03e07c1f;
                d += (s - d) * alpha >> 5;
                d &= 0x03e07c1f;
                *dstp++ = (Uint16)(d | d >> 16);
            }, width);
            /* *INDENT-ON* */ // clang-format on
            srcp += srcskip;
            dstp += dstskip;
        }
    }
}

// fast ARGB8888->RGB565 blending with pixel alpha
static void BlitARGBto565PixelAlpha(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint32 *srcp = (Uint32 *)info->src;
    int srcskip = info->src_skip >> 2;
    Uint16 *dstp = (Uint16 *)info->dst;
    int dstskip = info->dst_skip >> 1;

    while (height--) {
        /* *INDENT-OFF* */ // clang-format off
        DUFFS_LOOP({
        Uint32 s = *srcp;
        unsigned alpha = s >> 27; // downscale alpha to 5 bits
        /* Here we special-case opaque alpha since the
           compositioning used (>>8 instead of /255) doesn't handle
           it correctly. */
        if (alpha) {
          if (alpha == (SDL_ALPHA_OPAQUE >> 3)) {
            *dstp = (Uint16)((s >> 8 & 0xf800) + (s >> 5 & 0x7e0) + (s >> 3  & 0x1f));
          } else {
            Uint32 d = *dstp;
            /*
             * convert source and destination to G0RAB65565
             * and blend all components at the same time
             */
            s = ((s & 0xfc00) << 11) + (s >> 8 & 0xf800) + (s >> 3 & 0x1f);
            d = (d | d << 16) & 0x07e0f81f;
            d += (s - d) * alpha >> 5;
            d &= 0x07e0f81f;
            *dstp = (Uint16)(d | d >> 16);
          }
        }
        srcp++;
        dstp++;
        }, width);
        /* *INDENT-ON* */ // clang-format on
        srcp += srcskip;
        dstp += dstskip;
    }
}

// fast ARGB8888->RGB555 blending with pixel alpha
static void BlitARGBto555PixelAlpha(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint32 *srcp = (Uint32 *)info->src;
    int srcskip = info->src_skip >> 2;
    Uint16 *dstp = (Uint16 *)info->dst;
    int dstskip = info->dst_skip >> 1;

    while (height--) {
        /* *INDENT-OFF* */ // clang-format off
        DUFFS_LOOP({
        unsigned alpha;
        Uint32 s = *srcp;
        alpha = s >> 27; // downscale alpha to 5 bits
        /* Here we special-case opaque alpha since the
           compositioning used (>>8 instead of /255) doesn't handle
           it correctly. */
        if (alpha) {
          if (alpha == (SDL_ALPHA_OPAQUE >> 3)) {
            *dstp = (Uint16)((s >> 9 & 0x7c00) + (s >> 6 & 0x3e0) + (s >> 3  & 0x1f));
          } else {
            Uint32 d = *dstp;
            /*
             * convert source and destination to G0RAB55555
             * and blend all components at the same time
             */
            s = ((s & 0xf800) << 10) + (s >> 9 & 0x7c00) + (s >> 3 & 0x1f);
            d = (d | d << 16) & 0x03e07c1f;
            d += (s - d) * alpha >> 5;
            d &= 0x03e07c1f;
            *dstp = (Uint16)(d | d >> 16);
          }
        }
        srcp++;
        dstp++;
        }, width);
        /* *INDENT-ON* */ // clang-format on
        srcp += srcskip;
        dstp += dstskip;
    }
}

// General (slow) N->N blending with per-surface alpha
static void BlitNtoNSurfaceAlpha(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    int srcbpp = srcfmt->bytes_per_pixel;
    int dstbpp = dstfmt->bytes_per_pixel;
    Uint32 Pixel;
    unsigned sR, sG, sB;
    unsigned dR, dG, dB, dA;
    const unsigned sA = info->a;

    if (sA) {
        while (height--) {
            /* *INDENT-OFF* */ // clang-format off
        DUFFS_LOOP(
        {
        DISEMBLE_RGB(src, srcbpp, srcfmt, Pixel, sR, sG, sB);
        DISEMBLE_RGBA(dst, dstbpp, dstfmt, Pixel, dR, dG, dB, dA);
        ALPHA_BLEND_RGBA(sR, sG, sB, sA, dR, dG, dB, dA);
        ASSEMBLE_RGBA(dst, dstbpp, dstfmt, dR, dG, dB, dA);
        src += srcbpp;
        dst += dstbpp;
        },
        width);
        /* *INDENT-ON* */ // clang-format on
            src += srcskip;
            dst += dstskip;
        }
    }
}

// General (slow) colorkeyed N->N blending with per-surface alpha
static void BlitNtoNSurfaceAlphaKey(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    Uint32 rgbmask = srcfmt->Rmask | srcfmt->Gmask | srcfmt->Bmask;
    Uint32 ckey = info->colorkey & rgbmask;
    int srcbpp = srcfmt->bytes_per_pixel;
    int dstbpp = dstfmt->bytes_per_pixel;
    Uint32 Pixel;
    unsigned sR, sG, sB;
    unsigned dR, dG, dB, dA;
    const unsigned sA = info->a;

    while (height--) {
        /* *INDENT-OFF* */ // clang-format off
        DUFFS_LOOP(
        {
        RETRIEVE_RGB_PIXEL(src, srcbpp, Pixel);
        if (sA && (Pixel & rgbmask) != ckey) {
            RGB_FROM_PIXEL(Pixel, srcfmt, sR, sG, sB);
            DISEMBLE_RGBA(dst, dstbpp, dstfmt, Pixel, dR, dG, dB, dA);
            ALPHA_BLEND_RGBA(sR, sG, sB, sA, dR, dG, dB, dA);
            ASSEMBLE_RGBA(dst, dstbpp, dstfmt, dR, dG, dB, dA);
        }
        src += srcbpp;
        dst += dstbpp;
        },
        width);
        /* *INDENT-ON* */ // clang-format on
        src += srcskip;
        dst += dstskip;
    }
}

// Fast 32-bit RGBA->RGBA blending with pixel alpha
static void Blit8888to8888PixelAlpha(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;

    while (height--) {
        int i = 0;

        for (; i < width; ++i) {
            Uint32 src32 = *(Uint32 *)src;
            Uint32 dst32 = *(Uint32 *)dst;
            ALPHA_BLEND_8888(src32, dst32, srcfmt);
            *(Uint32 *)dst = dst32;
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

// Fast 32-bit RGBA->RGB(A) blending with pixel alpha and src swizzling
static void Blit8888to8888PixelAlphaSwizzle(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    bool fill_alpha = !dstfmt->Amask;
    Uint32 dstAmask, dstAshift;

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    while (height--) {
        int i = 0;

        for (; i < width; ++i) {
            Uint32 src32 = *(Uint32 *)src;
            Uint32 dst32 = *(Uint32 *)dst;
            ALPHA_BLEND_SWIZZLE_8888(src32, dst32, srcfmt, dstfmt);
            if (fill_alpha) {
                dst32 |= dstAmask;
            }
            *(Uint32 *)dst = dst32;
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

#ifdef SDL_SSE4_1_INTRINSICS

static void SDL_TARGETING("sse4.1") Blit8888to8888PixelAlphaSwizzleSSE41(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    bool fill_alpha = !dstfmt->Amask;
    Uint32 dstAmask, dstAshift;

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    // The byte offsets for the start of each pixel
    const __m128i mask_offsets = _mm_set_epi8(
        12, 12, 12, 12, 8, 8, 8, 8, 4, 4, 4, 4, 0, 0, 0, 0);

    const __m128i convert_mask = _mm_add_epi32(
        _mm_set1_epi32(
            ((srcfmt->Rshift >> 3) << dstfmt->Rshift) |
            ((srcfmt->Gshift >> 3) << dstfmt->Gshift) |
            ((srcfmt->Bshift >> 3) << dstfmt->Bshift)),
        mask_offsets);

    const __m128i alpha_splat_mask = _mm_add_epi8(_mm_set1_epi8(srcfmt->Ashift >> 3), mask_offsets);
    const __m128i alpha_fill_mask = _mm_set1_epi32((int)dstAmask);

    while (height--) {
        int i = 0;

        for (; i + 4 <= width; i += 4) {
            // Load 4 src pixels
            __m128i src128 = _mm_loadu_si128((const SDL_m128i_u *)src);

            // Load 4 dst pixels
            __m128i dst128 = _mm_loadu_si128((const SDL_m128i_u *)dst);

            // Extract the alpha from each pixel and splat it into all the channels
            __m128i srcA = _mm_shuffle_epi8(src128, alpha_splat_mask);

            // Convert to dst format
            src128 = _mm_shuffle_epi8(src128, convert_mask);

            // Set the alpha channels of src to 255
            src128 = _mm_or_si128(src128, alpha_fill_mask);

            // Duplicate each 8-bit alpha value into both bytes of 16-bit lanes
            __m128i srca_lo = _mm_unpacklo_epi8(srcA, srcA);
            __m128i srca_hi = _mm_unpackhi_epi8(srcA, srcA);

            // Calculate 255-srcA in every second 8-bit lane (255-srcA = srcA^0xff)
            srca_lo = _mm_xor_si128(srca_lo, _mm_set1_epi16(0xff00));
            srca_hi = _mm_xor_si128(srca_hi, _mm_set1_epi16(0xff00));

            // maddubs expects second argument to be signed, so subtract 128
            src128 = _mm_sub_epi8(src128, _mm_set1_epi8((Uint8)128));
            dst128 = _mm_sub_epi8(dst128, _mm_set1_epi8((Uint8)128));

            // dst = srcA*(src-128) + (255-srcA)*(dst-128) = srcA*src + (255-srcA)*dst - 128*255
            __m128i dst_lo = _mm_maddubs_epi16(srca_lo, _mm_unpacklo_epi8(src128, dst128));
            __m128i dst_hi = _mm_maddubs_epi16(srca_hi, _mm_unpackhi_epi8(src128, dst128));

            // dst += 0x1U (use 0x80 to round instead of floor) + 128*255 (to fix maddubs result)
            dst_lo = _mm_add_epi16(dst_lo, _mm_set1_epi16(1 + 128 * 255));
            dst_hi = _mm_add_epi16(dst_hi, _mm_set1_epi16(1 + 128 * 255));

            // dst = (dst + (dst >> 8)) >> 8 = (dst * 257) >> 16
            dst_lo = _mm_mulhi_epu16(dst_lo, _mm_set1_epi16(257));
            dst_hi = _mm_mulhi_epu16(dst_hi, _mm_set1_epi16(257));

            // Blend the pixels together and save the result
            dst128 = _mm_packus_epi16(dst_lo, dst_hi);
            if (fill_alpha) {
                dst128 = _mm_or_si128(dst128, alpha_fill_mask);
            }
            _mm_storeu_si128((SDL_m128i_u *)dst, dst128);

            src += 16;
            dst += 16;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            ALPHA_BLEND_SWIZZLE_8888(src32, dst32, srcfmt, dstfmt);
            if (fill_alpha) {
                dst32 |= dstAmask;
            }
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

#endif

#ifdef SDL_AVX2_INTRINSICS

/* 5-shuffle 2x-unrolled AVX2 vpmaddubsw alpha blend (16 pixels/iter):
 * Shuffles src alpha directly into a_lo and a_hi (saving 1 Port-5 shuffle and breaking
 * the sA->unpack dependency chain vs 6-shuffle unpack), preloads (s1, d1) before storing
 * d0 to prevent non-restrict aliasing stalls while keeping live YMMs <= 14 (zero spills). */
#define BLIT_ALPHA_AVX2_BLEND8(S_VEC, D_VEC, DO_SWIZZLE, DO_FILL_ALPHA)                     \
    do {                                                                                    \
        __m256i _s = (S_VEC);                                                               \
        __m256i _d = (D_VEC);                                                               \
        const __m256i _a_lo = _mm256_xor_si256(_mm256_shuffle_epi8(_s, a_lo_mask), c_ff00); \
        const __m256i _a_hi = _mm256_xor_si256(_mm256_shuffle_epi8(_s, a_hi_mask), c_ff00); \
        if (DO_SWIZZLE) {                                                                   \
            _s = _mm256_shuffle_epi8(_s, convert_mask);                                     \
        }                                                                                   \
        if (!DO_FILL_ALPHA) {                                                               \
            _s = _mm256_or_si256(_s, alpha_fill_mask);                                      \
        }                                                                                   \
        _s = _mm256_sub_epi8(_s, c_128);                                                    \
        _d = _mm256_sub_epi8(_d, c_128);                                                    \
        __m256i _d_lo = _mm256_maddubs_epi16(_a_lo, _mm256_unpacklo_epi8(_s, _d));          \
        __m256i _d_hi = _mm256_maddubs_epi16(_a_hi, _mm256_unpackhi_epi8(_s, _d));          \
        _d_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_d_lo, c_bias), c_257);                 \
        _d_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_d_hi, c_bias), c_257);                 \
        _d = _mm256_packus_epi16(_d_lo, _d_hi);                                             \
        if (DO_FILL_ALPHA) {                                                                \
            _d = _mm256_or_si256(_d, alpha_fill_mask);                                      \
        }                                                                                   \
        (D_VEC) = _d;                                                                       \
    } while (0)

#define BLIT_ALPHA_AVX2_STEP(SRC_PTR, DST_PTR, DO_SWIZZLE, DO_FILL_ALPHA)                   \
    do {                                                                                    \
        const __m256i _s0 = _mm256_loadu_si256((const SDL_m256i_u *)(SRC_PTR));             \
        __m256i _d0 = _mm256_loadu_si256((const SDL_m256i_u *)(DST_PTR));                   \
        BLIT_ALPHA_AVX2_BLEND8(_s0, _d0, DO_SWIZZLE, DO_FILL_ALPHA);                        \
        _mm256_storeu_si256((SDL_m256i_u *)(DST_PTR), _d0);                                 \
    } while (0)

#define BLIT_ALPHA_AVX2_STEP2(SRC_PTR, DST_PTR, DO_SWIZZLE, DO_FILL_ALPHA)                  \
    do {                                                                                    \
        const __m256i _s0 = _mm256_loadu_si256((const SDL_m256i_u *)((SRC_PTR) + 0));       \
        __m256i _d0 = _mm256_loadu_si256((const SDL_m256i_u *)((DST_PTR) + 0));             \
        const __m256i _s1 = _mm256_loadu_si256((const SDL_m256i_u *)((SRC_PTR) + 32));      \
        __m256i _d1 = _mm256_loadu_si256((const SDL_m256i_u *)((DST_PTR) + 32));            \
        BLIT_ALPHA_AVX2_BLEND8(_s0, _d0, DO_SWIZZLE, DO_FILL_ALPHA);                        \
        _mm256_storeu_si256((SDL_m256i_u *)((DST_PTR) + 0), _d0);                           \
        BLIT_ALPHA_AVX2_BLEND8(_s1, _d1, DO_SWIZZLE, DO_FILL_ALPHA);                        \
        _mm256_storeu_si256((SDL_m256i_u *)((DST_PTR) + 32), _d1);                          \
    } while (0)

#define BLIT_ALPHA_AVX2_CORE(DO_SWIZZLE, DO_FILL_ALPHA)                                       \
    const __m256i mask_offsets = _mm256_set_epi8(                                             \
        12, 12, 12, 12, 8, 8, 8, 8, 4, 4, 4, 4, 0, 0, 0, 0,                                   \
        12, 12, 12, 12, 8, 8, 8, 8, 4, 4, 4, 4, 0, 0, 0, 0);                                  \
    const __m256i convert_mask = _mm256_add_epi32(                                            \
        _mm256_set1_epi32(                                                                    \
            ((srcfmt->Rshift >> 3) << dstfmt->Rshift) |                                       \
            ((srcfmt->Gshift >> 3) << dstfmt->Gshift) |                                       \
            ((srcfmt->Bshift >> 3) << dstfmt->Bshift)),                                       \
        mask_offsets);                                                                        \
    const char a_byte = (char)(srcfmt->Ashift >> 3);                                          \
    const __m256i a_lo_mask = _mm256_set_epi8(                                                \
        (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte),       \
        (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte),       \
        (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte),       \
        (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte),       \
        (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte),       \
        (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte), (char)(4 + a_byte),       \
        (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte),       \
        (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte), (char)(0 + a_byte));      \
    const __m256i a_hi_mask = _mm256_set_epi8(                                                \
        (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte),   \
        (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte),   \
        (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte),       \
        (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte),       \
        (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte),   \
        (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte), (char)(12 + a_byte),   \
        (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte),       \
        (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte), (char)(8 + a_byte));      \
    const __m256i alpha_fill_mask = _mm256_set1_epi32((int)dstAmask);                         \
    const __m256i c_ff00 = _mm256_set1_epi16(-256);                                           \
    const __m256i c_128 = _mm256_set1_epi8(-128);                                             \
    const __m256i c_bias = _mm256_set1_epi16((short)(1 + 128 * 255));                         \
    const __m256i c_257 = _mm256_set1_epi16(257);                                             \
    (void)convert_mask;                                                                       \
    while (height--) {                                                                        \
        int i = 0;                                                                            \
        if (((uintptr_t)dst - (uintptr_t)src + (uintptr_t)63u) >= (uintptr_t)127u) {          \
            for (; i + 16 <= width; i += 16) {                                                \
                BLIT_ALPHA_AVX2_STEP2(src, dst, DO_SWIZZLE, DO_FILL_ALPHA);                   \
                src += 64;                                                                    \
                dst += 64;                                                                    \
            }                                                                                 \
        } else {                                                                              \
            for (; i + 16 <= width; i += 16) {                                                \
                BLIT_ALPHA_AVX2_STEP(src + 0, dst + 0, DO_SWIZZLE, DO_FILL_ALPHA);            \
                BLIT_ALPHA_AVX2_STEP(src + 32, dst + 32, DO_SWIZZLE, DO_FILL_ALPHA);          \
                src += 64;                                                                    \
                dst += 64;                                                                    \
            }                                                                                 \
        }                                                                                     \
        for (; i + 8 <= width; i += 8) {                                                      \
            BLIT_ALPHA_AVX2_STEP(src, dst, DO_SWIZZLE, DO_FILL_ALPHA);                        \
            src += 32;                                                                        \
            dst += 32;                                                                        \
        }                                                                                     \
        for (; i < width; ++i) {                                                              \
            Uint32 src32, dst32;                                                              \
            SDL_memcpy(&src32, src, 4);                                                       \
            SDL_memcpy(&dst32, dst, 4);                                                       \
            ALPHA_BLEND_SWIZZLE_8888(src32, dst32, srcfmt, dstfmt);                           \
            if (DO_FILL_ALPHA) {                                                              \
                dst32 |= dstAmask;                                                            \
            }                                                                                 \
            SDL_memcpy(dst, &dst32, 4);                                                       \
            src += 4;                                                                         \
            dst += 4;                                                                         \
        }                                                                                     \
        src += srcskip;                                                                       \
        dst += dstskip;                                                                       \
    }                                                                                         \
    _mm256_zeroupper();

static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaAVX2_SameNoFill(
    Uint8 *src, int srcskip, Uint8 *dst, int dstskip, int width, int height,
    const SDL_PixelFormatDetails *srcfmt, const SDL_PixelFormatDetails *dstfmt, Uint32 dstAmask)
{
    BLIT_ALPHA_AVX2_CORE(0, 0)
}

static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaAVX2_SameFill(
    Uint8 *src, int srcskip, Uint8 *dst, int dstskip, int width, int height,
    const SDL_PixelFormatDetails *srcfmt, const SDL_PixelFormatDetails *dstfmt, Uint32 dstAmask)
{
    BLIT_ALPHA_AVX2_CORE(0, 1)
}

static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaAVX2_SwizzleNoFill(
    Uint8 *src, int srcskip, Uint8 *dst, int dstskip, int width, int height,
    const SDL_PixelFormatDetails *srcfmt, const SDL_PixelFormatDetails *dstfmt, Uint32 dstAmask)
{
    BLIT_ALPHA_AVX2_CORE(1, 0)
}

static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaAVX2_SwizzleFill(
    Uint8 *src, int srcskip, Uint8 *dst, int dstskip, int width, int height,
    const SDL_PixelFormatDetails *srcfmt, const SDL_PixelFormatDetails *dstfmt, Uint32 dstAmask)
{
    BLIT_ALPHA_AVX2_CORE(1, 1)
}

static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaSwizzleAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool fill_alpha = !dstfmt->Amask;
    const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                           srcfmt->Gshift == dstfmt->Gshift &&
                           srcfmt->Bshift == dstfmt->Bshift);
    Uint32 dstAmask, dstAshift;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    if (width < 8) {
#ifdef SDL_SSE4_1_INTRINSICS
        if (SDL_HasSSE41()) {
            Blit8888to8888PixelAlphaSwizzleSSE41(info);
            return;
        }
#endif
    }

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    if (same_rgb) {
        if (fill_alpha) {
            Blit8888to8888PixelAlphaAVX2_SameFill(src, srcskip, dst, dstskip, width, height, srcfmt, dstfmt, dstAmask);
        } else {
            Blit8888to8888PixelAlphaAVX2_SameNoFill(src, srcskip, dst, dstskip, width, height, srcfmt, dstfmt, dstAmask);
        }
    } else {
        if (fill_alpha) {
            Blit8888to8888PixelAlphaAVX2_SwizzleFill(src, srcskip, dst, dstskip, width, height, srcfmt, dstfmt, dstAmask);
        } else {
            Blit8888to8888PixelAlphaAVX2_SwizzleNoFill(src, srcskip, dst, dstskip, width, height, srcfmt, dstfmt, dstAmask);
        }
    }
}

#undef BLIT_ALPHA_AVX2_BLEND8
#undef BLIT_ALPHA_AVX2_STEP2
#undef BLIT_ALPHA_AVX2_STEP
#undef BLIT_ALPHA_AVX2_CORE

// Build per-128-bit-lane shuffle masks extracting 1-byte src alpha into 16-bit unsigned lanes.
// If zero_dst_a_idx >= 0, byte lane zero_dst_a_idx within each pixel is zeroed (0x80) instead of alpha.
SDL_FORCE_INLINE void SDL_TARGETING("avx2") SDL_BuildAlpha16MasksAVX2(int a_byte, int zero_dst_a_idx, __m256i *out_lo, __m256i *out_hi)
{
    Uint8 m_lo[32];
    Uint8 m_hi[32];
    SDL_memset(m_lo, 0x80, sizeof(m_lo));
    SDL_memset(m_hi, 0x80, sizeof(m_hi));
    for (int lane = 0; lane < 2; ++lane) {
        const int base = lane * 16;
        for (int p = 0; p < 2; ++p) {
            for (int c = 0; c < 4; ++c) {
                if (c != zero_dst_a_idx) {
                    m_lo[base + p * 8 + c * 2] = (Uint8)(p * 4 + a_byte);
                    m_hi[base + p * 8 + c * 2] = (Uint8)((p + 2) * 4 + a_byte);
                }
            }
        }
    }
    *out_lo = _mm256_loadu_si256((const SDL_m256i_u *)m_lo);
    *out_hi = _mm256_loadu_si256((const SDL_m256i_u *)m_hi);
}

SDL_FORCE_INLINE __m256i SDL_TARGETING("avx2") SDL_BuildSwizzleMaskAVX2(const SDL_PixelFormatDetails *srcfmt, const SDL_PixelFormatDetails *dstfmt, bool copy_alpha)
{
    Uint32 dstAmask, dstAshift;
    Uint8 mask[32];
    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);
    SDL_memset(mask, 0x80, sizeof(mask));
    const int sr = (int)(srcfmt->Rshift >> 3);
    const int sg = (int)(srcfmt->Gshift >> 3);
    const int sb = (int)(srcfmt->Bshift >> 3);
    const int sa = (int)(srcfmt->Ashift >> 3);
    const int dr = (int)(dstfmt->Rshift >> 3);
    const int dg = (int)(dstfmt->Gshift >> 3);
    const int db = (int)(dstfmt->Bshift >> 3);
    const int da = (int)(dstAshift >> 3);
    for (int lane = 0; lane < 2; ++lane) {
        const int base = lane * 16;
        for (int p = 0; p < 4; ++p) {
            mask[base + p * 4 + dr] = (Uint8)(p * 4 + sr);
            mask[base + p * 4 + dg] = (Uint8)(p * 4 + sg);
            mask[base + p * 4 + db] = (Uint8)(p * 4 + sb);
            if (copy_alpha && srcfmt->Amask) {
                mask[base + p * 4 + da] = (Uint8)(p * 4 + sa);
            }
        }
    }
    return _mm256_loadu_si256((const SDL_m256i_u *)mask);
}

// Fast AVX2 888->8888 per-surface alpha blend (supports both same-order and swizzled 8888)
static void SDL_TARGETING("avx2") Blit888to888SurfaceAlphaAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const Uint8 alpha = info->a;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool fill_alpha = !dstfmt->Amask;
    const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                           srcfmt->Gshift == dstfmt->Gshift &&
                           srcfmt->Bshift == dstfmt->Bshift);
    Uint32 dstAmask, dstAshift;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    const __m256i convert_mask = SDL_BuildSwizzleMaskAVX2(srcfmt, dstfmt, false);
    const __m256i alpha_fill_mask = _mm256_set1_epi32((int)dstAmask);
    const __m256i a_pair = _mm256_set1_epi16((short)(((255u - (Uint32)alpha) << 8) | (Uint32)alpha));
    const __m256i c_128 = _mm256_set1_epi8(-128);
    const __m256i c_bias = _mm256_set1_epi16((short)(1 + 128 * 255));
    const __m256i c_257 = _mm256_set1_epi16(257);

    while (height--) {
        int i = 0;

        if (same_rgb) {
            if (((uintptr_t)dst - (uintptr_t)src + (uintptr_t)63u) >= (uintptr_t)127u) {
                for (; i + 16 <= width; i += 16) {
                    __m256i s0 = _mm256_loadu_si256((const SDL_m256i_u *)(src + 0));
                    __m256i d0 = _mm256_loadu_si256((const SDL_m256i_u *)(dst + 0));
                    __m256i s1 = _mm256_loadu_si256((const SDL_m256i_u *)(src + 32));
                    __m256i d1 = _mm256_loadu_si256((const SDL_m256i_u *)(dst + 32));

                    if (!fill_alpha) {
                        s0 = _mm256_or_si256(s0, alpha_fill_mask);
                        s1 = _mm256_or_si256(s1, alpha_fill_mask);
                    }
                    s0 = _mm256_sub_epi8(s0, c_128);
                    d0 = _mm256_sub_epi8(d0, c_128);
                    __m256i lo0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpacklo_epi8(s0, d0)), c_bias), c_257);
                    __m256i hi0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpackhi_epi8(s0, d0)), c_bias), c_257);
                    d0 = _mm256_packus_epi16(lo0, hi0);
                    if (fill_alpha) {
                        d0 = _mm256_or_si256(d0, alpha_fill_mask);
                    }
                    _mm256_storeu_si256((SDL_m256i_u *)(dst + 0), d0);

                    s1 = _mm256_sub_epi8(s1, c_128);
                    d1 = _mm256_sub_epi8(d1, c_128);
                    __m256i lo1 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpacklo_epi8(s1, d1)), c_bias), c_257);
                    __m256i hi1 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpackhi_epi8(s1, d1)), c_bias), c_257);
                    d1 = _mm256_packus_epi16(lo1, hi1);
                    if (fill_alpha) {
                        d1 = _mm256_or_si256(d1, alpha_fill_mask);
                    }
                    _mm256_storeu_si256((SDL_m256i_u *)(dst + 32), d1);

                    src += 64;
                    dst += 64;
                }
            }
            for (; i + 8 <= width; i += 8) {
                __m256i s0 = _mm256_loadu_si256((const SDL_m256i_u *)src);
                __m256i d0 = _mm256_loadu_si256((const SDL_m256i_u *)dst);
                if (!fill_alpha) {
                    s0 = _mm256_or_si256(s0, alpha_fill_mask);
                }
                s0 = _mm256_sub_epi8(s0, c_128);
                d0 = _mm256_sub_epi8(d0, c_128);
                __m256i lo0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpacklo_epi8(s0, d0)), c_bias), c_257);
                __m256i hi0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpackhi_epi8(s0, d0)), c_bias), c_257);
                d0 = _mm256_packus_epi16(lo0, hi0);
                if (fill_alpha) {
                    d0 = _mm256_or_si256(d0, alpha_fill_mask);
                }
                _mm256_storeu_si256((SDL_m256i_u *)dst, d0);
                src += 32;
                dst += 32;
            }
        } else {
            for (; i + 8 <= width; i += 8) {
                __m256i s0 = _mm256_shuffle_epi8(_mm256_loadu_si256((const SDL_m256i_u *)src), convert_mask);
                __m256i d0 = _mm256_loadu_si256((const SDL_m256i_u *)dst);
                if (!fill_alpha) {
                    s0 = _mm256_or_si256(s0, alpha_fill_mask);
                }
                s0 = _mm256_sub_epi8(s0, c_128);
                d0 = _mm256_sub_epi8(d0, c_128);
                __m256i lo0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpacklo_epi8(s0, d0)), c_bias), c_257);
                __m256i hi0 = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_maddubs_epi16(a_pair, _mm256_unpackhi_epi8(s0, d0)), c_bias), c_257);
                d0 = _mm256_packus_epi16(lo0, hi0);
                if (fill_alpha) {
                    d0 = _mm256_or_si256(d0, alpha_fill_mask);
                }
                _mm256_storeu_si256((SDL_m256i_u *)dst, d0);
                src += 32;
                dst += 32;
            }
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32, tmp;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            if (same_rgb) {
                tmp = src32 | dstAmask;
            } else {
                tmp = (((src32 >> srcfmt->Rshift) & 0xFFu) << dstfmt->Rshift) |
                      (((src32 >> srcfmt->Gshift) & 0xFFu) << dstfmt->Gshift) |
                      (((src32 >> srcfmt->Bshift) & 0xFFu) << dstfmt->Bshift) |
                      dstAmask;
            }
            FACTOR_BLEND_8888(tmp, dst32, alpha);
            if (fill_alpha) {
                dst32 |= dstAmask;
            }
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
    _mm256_zeroupper();
}

// Fast AVX2 8888->8888 pixel-alpha + surface-alpha modulation blend (SDL_COPY_MODULATE_ALPHA | SDL_COPY_BLEND)
static void SDL_TARGETING("avx2") Blit8888to8888PixelAlphaModAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const Uint32 modA = info->a;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                           srcfmt->Gshift == dstfmt->Gshift &&
                           srcfmt->Bshift == dstfmt->Bshift);
    Uint32 dstAmask, dstAshift;
    const Uint32 dst_out_mask = dstfmt->Rmask | dstfmt->Gmask | dstfmt->Bmask | dstfmt->Amask;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    __m256i a_lo_mask, a_hi_mask;
    SDL_BuildAlpha16MasksAVX2((int)(srcfmt->Ashift >> 3), -1, &a_lo_mask, &a_hi_mask);
    const __m256i convert_mask = SDL_BuildSwizzleMaskAVX2(srcfmt, dstfmt, false);
    const __m256i v_dst_amask = _mm256_set1_epi32((int)dstAmask);
    const __m256i v_dst_out_mask = _mm256_set1_epi32((int)dst_out_mask);
    const __m256i v_modA = _mm256_set1_epi16((short)modA);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_one = _mm256_set1_epi16(1);
    const __m256i v_255 = _mm256_set1_epi16(255);
    const __m256i v_257 = _mm256_set1_epi16(257);

    while (height--) {
        int i = 0;

        for (; i + 8 <= width; i += 8) {
            __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
            __m256i d = _mm256_loadu_si256((const SDL_m256i_u *)dst);

            __m256i sa_lo = _mm256_shuffle_epi8(s, a_lo_mask);
            __m256i sa_hi = _mm256_shuffle_epi8(s, a_hi_mask);
            sa_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(sa_lo, v_modA), v_one), v_257);
            sa_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(sa_hi, v_modA), v_one), v_257);

            const __m256i invA_lo = _mm256_sub_epi16(v_255, sa_lo);
            const __m256i invA_hi = _mm256_sub_epi16(v_255, sa_hi);

            if (!same_rgb) {
                s = _mm256_shuffle_epi8(s, convert_mask);
            }
            // Set src alpha byte to 255 so MULT_DIV_255(255, sA) == sA in the A lane
            s = _mm256_or_si256(s, v_dst_amask);

            __m256i s_lo = _mm256_unpacklo_epi8(s, v_zero);
            __m256i s_hi = _mm256_unpackhi_epi8(s, v_zero);
            __m256i d_lo = _mm256_unpacklo_epi8(d, v_zero);
            __m256i d_hi = _mm256_unpackhi_epi8(d, v_zero);

            s_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_lo, sa_lo), v_one), v_257);
            s_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_hi, sa_hi), v_one), v_257);
            d_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_lo, invA_lo), v_one), v_257);
            d_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_hi, invA_hi), v_one), v_257);

            __m256i res = _mm256_packus_epi16(_mm256_add_epi16(s_lo, d_lo), _mm256_add_epi16(s_hi, d_hi));
            if (!dstfmt->Amask) {
                res = _mm256_and_si256(res, v_dst_out_mask);
            }
            _mm256_storeu_si256((SDL_m256i_u *)dst, res);
            src += 32;
            dst += 32;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
            Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
            Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
            Uint32 sA = (src32 >> srcfmt->Ashift) & 0xFFu;
            Uint32 dR = (dst32 >> dstfmt->Rshift) & 0xFFu;
            Uint32 dG = (dst32 >> dstfmt->Gshift) & 0xFFu;
            Uint32 dB = (dst32 >> dstfmt->Bshift) & 0xFFu;
            Uint32 dA = dstfmt->Amask ? ((dst32 >> dstfmt->Ashift) & 0xFFu) : 0u;
            MULT_DIV_255(sA, modA, sA);
            MULT_DIV_255(sR, sA, sR);
            MULT_DIV_255(sG, sA, sG);
            MULT_DIV_255(sB, sA, sB);
            MULT_DIV_255((255u - sA), dR, dR);
            MULT_DIV_255((255u - sA), dG, dG);
            MULT_DIV_255((255u - sA), dB, dB);
            dR += sR;
            dG += sG;
            dB += sB;
            if (dstfmt->Amask) {
                MULT_DIV_255((255u - sA), dA, dA);
                dA += sA;
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dA << dstfmt->Ashift);
            } else {
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift);
            }
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
    _mm256_zeroupper();
}

// Fast AVX2 8888->8888 premultiplied alpha blend (SDL_COPY_BLEND_PREMULTIPLIED)
static void SDL_TARGETING("avx2") Blit8888to8888PremulAlphaAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool same_fmt = (srcfmt->format == dstfmt->format);
    const Uint32 dst_out_mask = dstfmt->Rmask | dstfmt->Gmask | dstfmt->Bmask | dstfmt->Amask;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    const __m256i convert_mask = SDL_BuildSwizzleMaskAVX2(srcfmt, dstfmt, true);
    const __m256i v_dst_out_mask = _mm256_set1_epi32((int)dst_out_mask);

    if (!srcfmt->Amask) {
        // Source alpha is constant 0xFF => dst = src (with dst alpha = 0xFF if present, else 0)
        const __m256i v_dst_amask = _mm256_set1_epi32((int)dstfmt->Amask);
        const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                               srcfmt->Gshift == dstfmt->Gshift &&
                               srcfmt->Bshift == dstfmt->Bshift);
        while (height--) {
            int i = 0;
            for (; i + 8 <= width; i += 8) {
                __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
                if (!same_rgb) {
                    s = _mm256_shuffle_epi8(s, convert_mask);
                }
                s = _mm256_and_si256(s, v_dst_out_mask);
                if (dstfmt->Amask) {
                    s = _mm256_or_si256(s, v_dst_amask);
                }
                _mm256_storeu_si256((SDL_m256i_u *)dst, s);
                src += 32;
                dst += 32;
            }
            for (; i < width; ++i) {
                Uint32 src32, dst32;
                SDL_memcpy(&src32, src, 4);
                dst32 = (((src32 >> srcfmt->Rshift) & 0xFFu) << dstfmt->Rshift) |
                        (((src32 >> srcfmt->Gshift) & 0xFFu) << dstfmt->Gshift) |
                        (((src32 >> srcfmt->Bshift) & 0xFFu) << dstfmt->Bshift) |
                        dstfmt->Amask;
                SDL_memcpy(dst, &dst32, 4);
                src += 4;
                dst += 4;
            }
            src += srcskip;
            dst += dstskip;
        }
        _mm256_zeroupper();
        return;
    }

    __m256i a_lo_mask, a_hi_mask;
    SDL_BuildAlpha16MasksAVX2((int)(srcfmt->Ashift >> 3), -1, &a_lo_mask, &a_hi_mask);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_one = _mm256_set1_epi16(1);
    const __m256i v_255 = _mm256_set1_epi16(255);
    const __m256i v_257 = _mm256_set1_epi16(257);

    while (height--) {
        int i = 0;

        for (; i + 8 <= width; i += 8) {
            __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
            __m256i d = _mm256_loadu_si256((const SDL_m256i_u *)dst);

            const __m256i invA_lo = _mm256_sub_epi16(v_255, _mm256_shuffle_epi8(s, a_lo_mask));
            const __m256i invA_hi = _mm256_sub_epi16(v_255, _mm256_shuffle_epi8(s, a_hi_mask));

            if (!same_fmt) {
                s = _mm256_shuffle_epi8(s, convert_mask);
            }

            __m256i d_lo = _mm256_unpacklo_epi8(d, v_zero);
            __m256i d_hi = _mm256_unpackhi_epi8(d, v_zero);
            d_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_lo, invA_lo), v_one), v_257);
            d_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_hi, invA_hi), v_one), v_257);

            __m256i res = _mm256_adds_epu8(_mm256_packus_epi16(d_lo, d_hi), s);
            if (!dstfmt->Amask) {
                res = _mm256_and_si256(res, v_dst_out_mask);
            }
            _mm256_storeu_si256((SDL_m256i_u *)dst, res);
            src += 32;
            dst += 32;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
            Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
            Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
            Uint32 sA = (src32 >> srcfmt->Ashift) & 0xFFu;
            Uint32 dR = (dst32 >> dstfmt->Rshift) & 0xFFu;
            Uint32 dG = (dst32 >> dstfmt->Gshift) & 0xFFu;
            Uint32 dB = (dst32 >> dstfmt->Bshift) & 0xFFu;
            Uint32 dA = dstfmt->Amask ? ((dst32 >> dstfmt->Ashift) & 0xFFu) : 0u;
            MULT_DIV_255((255u - sA), dR, dR);
            dR = SDL_min(255u, dR + sR);
            MULT_DIV_255((255u - sA), dG, dG);
            dG = SDL_min(255u, dG + sG);
            MULT_DIV_255((255u - sA), dB, dB);
            dB = SDL_min(255u, dB + sB);
            if (dstfmt->Amask) {
                MULT_DIV_255((255u - sA), dA, dA);
                dA = SDL_min(255u, dA + sA);
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dA << dstfmt->Ashift);
            } else {
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift);
            }
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
    _mm256_zeroupper();
}

// Fast AVX2 8888->8888 additive blend (SDL_COPY_ADD and SDL_COPY_ADD_PREMULTIPLIED)
static void SDL_TARGETING("avx2") Blit8888to8888AddAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool premul = ((info->flags & SDL_COPY_ADD_PREMULTIPLIED) != 0) || !srcfmt->Amask;
    const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                           srcfmt->Gshift == dstfmt->Gshift &&
                           srcfmt->Bshift == dstfmt->Bshift);
    const Uint32 dst_rgb_mask = dstfmt->Rmask | dstfmt->Gmask | dstfmt->Bmask;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    const __m256i convert_mask = SDL_BuildSwizzleMaskAVX2(srcfmt, dstfmt, false);
    const __m256i v_dst_rgb_mask = _mm256_set1_epi32((int)dst_rgb_mask);

    if (premul) {
        while (height--) {
            int i = 0;
            for (; i + 16 <= width; i += 16) {
                __m256i s0 = _mm256_loadu_si256((const SDL_m256i_u *)(src + 0));
                __m256i d0 = _mm256_loadu_si256((const SDL_m256i_u *)(dst + 0));
                __m256i s1 = _mm256_loadu_si256((const SDL_m256i_u *)(src + 32));
                __m256i d1 = _mm256_loadu_si256((const SDL_m256i_u *)(dst + 32));
                if (same_rgb) {
                    s0 = _mm256_and_si256(s0, v_dst_rgb_mask);
                    s1 = _mm256_and_si256(s1, v_dst_rgb_mask);
                } else {
                    s0 = _mm256_shuffle_epi8(s0, convert_mask);
                    s1 = _mm256_shuffle_epi8(s1, convert_mask);
                }
                d0 = _mm256_adds_epu8(s0, d0);
                d1 = _mm256_adds_epu8(s1, d1);
                if (!dstfmt->Amask) {
                    d0 = _mm256_and_si256(d0, v_dst_rgb_mask);
                    d1 = _mm256_and_si256(d1, v_dst_rgb_mask);
                }
                _mm256_storeu_si256((SDL_m256i_u *)(dst + 0), d0);
                _mm256_storeu_si256((SDL_m256i_u *)(dst + 32), d1);
                src += 64;
                dst += 64;
            }
            for (; i + 8 <= width; i += 8) {
                __m256i s0 = _mm256_loadu_si256((const SDL_m256i_u *)src);
                __m256i d0 = _mm256_loadu_si256((const SDL_m256i_u *)dst);
                s0 = same_rgb ? _mm256_and_si256(s0, v_dst_rgb_mask) : _mm256_shuffle_epi8(s0, convert_mask);
                d0 = _mm256_adds_epu8(s0, d0);
                if (!dstfmt->Amask) {
                    d0 = _mm256_and_si256(d0, v_dst_rgb_mask);
                }
                _mm256_storeu_si256((SDL_m256i_u *)dst, d0);
                src += 32;
                dst += 32;
            }
            for (; i < width; ++i) {
                Uint32 src32, dst32;
                SDL_memcpy(&src32, src, 4);
                SDL_memcpy(&dst32, dst, 4);
                Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
                Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
                Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
                Uint32 dR = SDL_min(255u, sR + ((dst32 >> dstfmt->Rshift) & 0xFFu));
                Uint32 dG = SDL_min(255u, sG + ((dst32 >> dstfmt->Gshift) & 0xFFu));
                Uint32 dB = SDL_min(255u, sB + ((dst32 >> dstfmt->Bshift) & 0xFFu));
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dst32 & dstfmt->Amask);
                SDL_memcpy(dst, &dst32, 4);
                src += 4;
                dst += 4;
            }
            src += srcskip;
            dst += dstskip;
        }
        _mm256_zeroupper();
        return;
    }

    __m256i a_lo_mask, a_hi_mask;
    SDL_BuildAlpha16MasksAVX2((int)(srcfmt->Ashift >> 3), -1, &a_lo_mask, &a_hi_mask);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_one = _mm256_set1_epi16(1);
    const __m256i v_257 = _mm256_set1_epi16(257);

    while (height--) {
        int i = 0;

        for (; i + 8 <= width; i += 8) {
            __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
            __m256i d = _mm256_loadu_si256((const SDL_m256i_u *)dst);

            const __m256i sa_lo = _mm256_shuffle_epi8(s, a_lo_mask);
            const __m256i sa_hi = _mm256_shuffle_epi8(s, a_hi_mask);
            s = same_rgb ? _mm256_and_si256(s, v_dst_rgb_mask) : _mm256_shuffle_epi8(s, convert_mask);

            __m256i s_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(s, v_zero), sa_lo), v_one), v_257);
            __m256i s_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(s, v_zero), sa_hi), v_one), v_257);

            __m256i res = _mm256_adds_epu8(_mm256_packus_epi16(s_lo, s_hi), d);
            if (!dstfmt->Amask) {
                res = _mm256_and_si256(res, v_dst_rgb_mask);
            }
            _mm256_storeu_si256((SDL_m256i_u *)dst, res);
            src += 32;
            dst += 32;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
            Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
            Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
            Uint32 sA = (src32 >> srcfmt->Ashift) & 0xFFu;
            MULT_DIV_255(sR, sA, sR);
            MULT_DIV_255(sG, sA, sG);
            MULT_DIV_255(sB, sA, sB);
            Uint32 dR = SDL_min(255u, sR + ((dst32 >> dstfmt->Rshift) & 0xFFu));
            Uint32 dG = SDL_min(255u, sG + ((dst32 >> dstfmt->Gshift) & 0xFFu));
            Uint32 dB = SDL_min(255u, sB + ((dst32 >> dstfmt->Bshift) & 0xFFu));
            dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dst32 & dstfmt->Amask);
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
    _mm256_zeroupper();
}

// Fast AVX2 8888->8888 modulate / multiply blend (SDL_COPY_MOD and SDL_COPY_MUL)
static void SDL_TARGETING("avx2") Blit8888to8888ModMulAVX2(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    const bool do_mul = ((info->flags & SDL_COPY_MUL) != 0) && (srcfmt->Amask != 0);
    const bool same_rgb = (srcfmt->Rshift == dstfmt->Rshift &&
                           srcfmt->Gshift == dstfmt->Gshift &&
                           srcfmt->Bshift == dstfmt->Bshift);
    const Uint32 dst_rgb_mask = dstfmt->Rmask | dstfmt->Gmask | dstfmt->Bmask;
    Uint32 dstAmask, dstAshift;

    if (srcskip == 0 && dstskip == 0 && width > 0 && height > 1 &&
        ((Uint64)width * (Uint64)height) <= (Uint64)SDL_MAX_SINT32) {
        width *= height;
        height = 1;
    }

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    const __m256i convert_mask = SDL_BuildSwizzleMaskAVX2(srcfmt, dstfmt, false);
    const __m256i v_dst_rgb_mask = _mm256_set1_epi32((int)dst_rgb_mask);
    const __m256i v_dst_amask = _mm256_set1_epi32((int)dstfmt->Amask);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_one = _mm256_set1_epi16(1);
    const __m256i v_257 = _mm256_set1_epi16(257);

    if (!do_mul) {
        while (height--) {
            int i = 0;
            for (; i + 8 <= width; i += 8) {
                __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
                __m256i d = _mm256_loadu_si256((const SDL_m256i_u *)dst);
                s = same_rgb ? _mm256_and_si256(s, v_dst_rgb_mask) : _mm256_shuffle_epi8(s, convert_mask);
                // Put 0xFF in dstA lane when dst has alpha so MULT_DIV_255(255, dA) == dA
                if (dstfmt->Amask) {
                    s = _mm256_or_si256(s, v_dst_amask);
                }
                __m256i lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(s, v_zero), _mm256_unpacklo_epi8(d, v_zero)), v_one), v_257);
                __m256i hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(s, v_zero), _mm256_unpackhi_epi8(d, v_zero)), v_one), v_257);
                _mm256_storeu_si256((SDL_m256i_u *)dst, _mm256_packus_epi16(lo, hi));
                src += 32;
                dst += 32;
            }
            for (; i < width; ++i) {
                Uint32 src32, dst32;
                SDL_memcpy(&src32, src, 4);
                SDL_memcpy(&dst32, dst, 4);
                Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
                Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
                Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
                Uint32 dR = (dst32 >> dstfmt->Rshift) & 0xFFu;
                Uint32 dG = (dst32 >> dstfmt->Gshift) & 0xFFu;
                Uint32 dB = (dst32 >> dstfmt->Bshift) & 0xFFu;
                MULT_DIV_255(sR, dR, dR);
                MULT_DIV_255(sG, dG, dG);
                MULT_DIV_255(sB, dB, dB);
                dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dst32 & dstfmt->Amask);
                SDL_memcpy(dst, &dst32, 4);
                src += 4;
                dst += 4;
            }
            src += srcskip;
            dst += dstskip;
        }
        _mm256_zeroupper();
        return;
    }

    // Zero dstA lane in sa_lo/sa_hi so invA = 255 - 0 = 255 in dstA lane => MULT_DIV_255(dA, 255) == dA
    __m256i a_lo_mask, a_hi_mask;
    SDL_BuildAlpha16MasksAVX2((int)(srcfmt->Ashift >> 3), (int)(dstAshift >> 3), &a_lo_mask, &a_hi_mask);
    const __m256i v_255 = _mm256_set1_epi16(255);

    while (height--) {
        int i = 0;

        for (; i + 8 <= width; i += 8) {
            __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src);
            __m256i d = _mm256_loadu_si256((const SDL_m256i_u *)dst);

            const __m256i invA_lo = _mm256_sub_epi16(v_255, _mm256_shuffle_epi8(s, a_lo_mask));
            const __m256i invA_hi = _mm256_sub_epi16(v_255, _mm256_shuffle_epi8(s, a_hi_mask));
            s = same_rgb ? _mm256_and_si256(s, v_dst_rgb_mask) : _mm256_shuffle_epi8(s, convert_mask);

            const __m256i s_lo = _mm256_unpacklo_epi8(s, v_zero);
            const __m256i s_hi = _mm256_unpackhi_epi8(s, v_zero);
            const __m256i d_lo = _mm256_unpacklo_epi8(d, v_zero);
            const __m256i d_hi = _mm256_unpackhi_epi8(d, v_zero);

            const __m256i t1_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_lo, d_lo), v_one), v_257);
            const __m256i t1_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_hi, d_hi), v_one), v_257);
            const __m256i t2_lo = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_lo, invA_lo), v_one), v_257);
            const __m256i t2_hi = _mm256_mulhi_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_hi, invA_hi), v_one), v_257);

            __m256i res = _mm256_adds_epu8(_mm256_packus_epi16(t1_lo, t1_hi), _mm256_packus_epi16(t2_lo, t2_hi));
            if (!dstfmt->Amask) {
                res = _mm256_and_si256(res, v_dst_rgb_mask);
            }
            _mm256_storeu_si256((SDL_m256i_u *)dst, res);
            src += 32;
            dst += 32;
        }

        for (; i < width; ++i) {
            Uint32 src32, dst32;
            SDL_memcpy(&src32, src, 4);
            SDL_memcpy(&dst32, dst, 4);
            Uint32 sR = (src32 >> srcfmt->Rshift) & 0xFFu;
            Uint32 sG = (src32 >> srcfmt->Gshift) & 0xFFu;
            Uint32 sB = (src32 >> srcfmt->Bshift) & 0xFFu;
            Uint32 sA = (src32 >> srcfmt->Ashift) & 0xFFu;
            Uint32 dR = (dst32 >> dstfmt->Rshift) & 0xFFu;
            Uint32 dG = (dst32 >> dstfmt->Gshift) & 0xFFu;
            Uint32 dB = (dst32 >> dstfmt->Bshift) & 0xFFu;
            Uint32 t1, t2;
            MULT_DIV_255(sR, dR, t1);
            MULT_DIV_255(dR, (255u - sA), t2);
            dR = SDL_min(255u, t1 + t2);
            MULT_DIV_255(sG, dG, t1);
            MULT_DIV_255(dG, (255u - sA), t2);
            dG = SDL_min(255u, t1 + t2);
            MULT_DIV_255(sB, dB, t1);
            MULT_DIV_255(dB, (255u - sA), t2);
            dB = SDL_min(255u, t1 + t2);
            dst32 = (dR << dstfmt->Rshift) | (dG << dstfmt->Gshift) | (dB << dstfmt->Bshift) | (dst32 & dstfmt->Amask);
            SDL_memcpy(dst, &dst32, 4);
            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
    _mm256_zeroupper();
}

#endif

#if defined(SDL_NEON_INTRINSICS) && (__ARM_ARCH >= 8) && (defined(__aarch64__) || defined(_M_ARM64)) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)

static void Blit8888to8888PixelAlphaSwizzleNEON(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    bool fill_alpha = !dstfmt->Amask;
    Uint32 dstAmask, dstAshift;

    SDL_Get8888AlphaMaskAndShift(dstfmt, &dstAmask, &dstAshift);

    // The byte offsets for the start of each pixel
    const uint8x16_t mask_offsets = vreinterpretq_u8_u64(vcombine_u64(
        vcreate_u64(0x0404040400000000), vcreate_u64(0x0c0c0c0c08080808)));

    const uint8x16_t convert_mask = vreinterpretq_u8_u32(vaddq_u32(
        vreinterpretq_u32_u8(mask_offsets),
        vdupq_n_u32(
            ((srcfmt->Rshift >> 3) << dstfmt->Rshift) |
            ((srcfmt->Gshift >> 3) << dstfmt->Gshift) |
            ((srcfmt->Bshift >> 3) << dstfmt->Bshift))));

    const uint8x16_t alpha_splat_mask = vaddq_u8(vdupq_n_u8(srcfmt->Ashift >> 3), mask_offsets);
    const uint8x16_t alpha_fill_mask = vreinterpretq_u8_u32(vdupq_n_u32(dstAmask));

    while (height--) {
        int i = 0;

        for (; i + 4 <= width; i += 4) {
            // Load 4 src pixels
            uint8x16_t src128 = vld1q_u8(src);

            // Load 4 dst pixels
            uint8x16_t dst128 = vld1q_u8(dst);

            // Extract the alpha from each pixel and splat it into all the channels
            uint8x16_t srcA = vqtbl1q_u8(src128, alpha_splat_mask);

            // Convert to dst format
            src128 = vqtbl1q_u8(src128, convert_mask);

            // Set the alpha channels of src to 255
            src128 = vorrq_u8(src128, alpha_fill_mask);

            // 255 - srcA = ~srcA
            uint8x16_t srcInvA = vmvnq_u8(srcA);

            // Result initialized with 1, this is for truncated divide later
            uint16x8_t res_lo = vdupq_n_u16(1);
            uint16x8_t res_hi = vdupq_n_u16(1);

            // res = alpha * src + (255 - alpha) * dst
            res_lo = vmlal_u8(res_lo, vget_low_u8(srcA),    vget_low_u8(src128));
            res_lo = vmlal_u8(res_lo, vget_low_u8(srcInvA), vget_low_u8(dst128));
            res_hi = vmlal_high_u8(res_hi, srcA,    src128);
            res_hi = vmlal_high_u8(res_hi, srcInvA, dst128);

            // Now result has +1 already added for truncated division
            // dst = (res + (res >> 8)) >> 8
            uint8x8_t temp;
            temp   = vaddhn_u16(res_lo, vshrq_n_u16(res_lo, 8));
            dst128 = vaddhn_high_u16(temp, res_hi, vshrq_n_u16(res_hi, 8));

            // For rounded division remove the constant 1 and change first two vmlal_u8 to vmull_u8
            // Then replace two previous lines with following code:
            // temp   = vraddhn_u16(res_lo, vrshrq_n_u16(res_lo, 8));
            // dst128 = vraddhn_high_u16(temp, res_hi, vrshrq_n_u16(res_hi, 8));

            if (fill_alpha) {
                dst128 = vorrq_u8(dst128, alpha_fill_mask);
            }

            // Save the result
            vst1q_u8(dst, dst128);

            src += 16;
            dst += 16;
        }

        // Process 1 pixel per iteration, max 3 iterations, same calculations as above
        for (; i < width; ++i) {
            Uint32 src_px, dst_px;
            SDL_memcpy(&src_px, src, sizeof(src_px));
            SDL_memcpy(&dst_px, dst, sizeof(dst_px));
            // Top 32-bits will be not used in src32 & dst32
            uint8x8_t src32 = vreinterpret_u8_u32(vdup_n_u32(src_px));
            uint8x8_t dst32 = vreinterpret_u8_u32(vdup_n_u32(dst_px));

            uint8x8_t srcA = vtbl1_u8(src32, vget_low_u8(alpha_splat_mask));
            src32 = vtbl1_u8(src32, vget_low_u8(convert_mask));
            src32 = vorr_u8(src32, vget_low_u8(alpha_fill_mask));
            uint8x8_t srcInvA = vmvn_u8(srcA);

            uint16x8_t res = vdupq_n_u16(1);
            res = vmlal_u8(res, srcA,    src32);
            res = vmlal_u8(res, srcInvA, dst32);

            dst32 = vaddhn_u16(res, vshrq_n_u16(res, 8));

            if (fill_alpha) {
                dst32 = vorr_u8(dst32, vget_low_u8(alpha_fill_mask));
            }

            // Save the result, only low 32-bits
            dst_px = vget_lane_u32(vreinterpret_u32_u8(dst32), 0);
            SDL_memcpy(dst, &dst_px, sizeof(dst_px));

            src += 4;
            dst += 4;
        }

        src += srcskip;
        dst += dstskip;
    }
}

#endif

// General (slow) N->N blending with pixel alpha
static void BlitNtoNPixelAlpha(SDL_BlitInfo *info)
{
    int width = info->dst_w;
    int height = info->dst_h;
    Uint8 *src = info->src;
    int srcskip = info->src_skip;
    Uint8 *dst = info->dst;
    int dstskip = info->dst_skip;
    const SDL_PixelFormatDetails *srcfmt = info->src_fmt;
    const SDL_PixelFormatDetails *dstfmt = info->dst_fmt;
    int srcbpp;
    int dstbpp;
    Uint32 Pixel;
    unsigned sR, sG, sB, sA;
    unsigned dR, dG, dB, dA;

    // Set up some basic variables
    srcbpp = srcfmt->bytes_per_pixel;
    dstbpp = dstfmt->bytes_per_pixel;

    while (height--) {
        DUFFS_LOOP(
        {
        DISEMBLE_RGBA(src, srcbpp, srcfmt, Pixel, sR, sG, sB, sA);
        if (sA) {
            DISEMBLE_RGBA(dst, dstbpp, dstfmt, Pixel, dR, dG, dB, dA);
            ALPHA_BLEND_RGBA(sR, sG, sB, sA, dR, dG, dB, dA);
            ASSEMBLE_RGBA(dst, dstbpp, dstfmt, dR, dG, dB, dA);
        }
        src += srcbpp;
        dst += dstbpp;
        },
        width);
        /* *INDENT-ON* */ // clang-format on
        src += srcskip;
        dst += dstskip;
    }
}

SDL_BlitFunc SDL_CalculateBlitA(SDL_Surface *surface)
{
    const SDL_PixelFormatDetails *sf = surface->fmt;
    const SDL_PixelFormatDetails *df = surface->map.info.dst_fmt;

    if (SDL_ISPIXELFORMAT_INDEXED(df->format)) {
        // SDL_Blit_Slow() looks up the closest palette colors
        return NULL;
    }

    switch (surface->map.info.flags & ~SDL_COPY_RLE_MASK) {
    case SDL_COPY_BLEND:
        // Per-pixel alpha blits
        switch (df->bytes_per_pixel) {
        case 1:
            if (surface->map.info.dst_pal) {
                // Use the slow blitter for palette lookup
                return NULL;
            }
            return BlitNtoNPixelAlpha;

        case 2:
#ifdef SDL_SVE2_INTRINSICS
            if (SDL_HasSVE2()) {
                if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
                    df->bytes_per_pixel == 2 &&
                    df->Rmask == 0x0000F800 &&
                    df->Gmask == 0x000007E0 &&
                    df->Bmask == 0x0000001F) {
                    return Blit8888to565PixelAlphaSwizzleSVE2;
                }
            }
#endif
            if (sf->bytes_per_pixel == 4 && sf->Amask == 0xff000000 && sf->Gmask == 0xff00 && ((sf->Rmask == 0xff && df->Rmask == 0x1f) || (sf->Bmask == 0xff && df->Bmask == 0x1f))) {
                if (df->Gmask == 0x7e0) {
                    return BlitARGBto565PixelAlpha;
                } else if (df->Gmask == 0x3e0 && !df->Amask) {
                    return BlitARGBto555PixelAlpha;
                }
            }
            return BlitNtoNPixelAlpha;

        case 4:
            if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 && sf->Amask &&
                SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888) {
#ifdef SDL_AVX2_INTRINSICS
                if (SDL_HasAVX2()) {
                    return Blit8888to8888PixelAlphaSwizzleAVX2;
                }
#endif
#ifdef SDL_SSE4_1_INTRINSICS
                if (SDL_HasSSE41()) {
                    return Blit8888to8888PixelAlphaSwizzleSSE41;
                }
#endif
#ifdef SDL_LSX_INTRINSICS
                if (SDL_HasLSX()) {
                    return Blit8888to8888PixelAlphaSwizzleLSX;
                }
#endif
#ifdef SDL_SVE2_INTRINSICS
                if (SDL_HasSVE2() 
            /* NEON is faster than SVE2 when vector size is 128bit */
            #if defined(SDL_NEON_INTRINSICS)
                && (SDL_GetSVEVectorSize() > 128 || !SDL_HasNEON())
            #endif
                ) {
                    // To prevent "unused function" compiler warnings/errors
                    (void)Blit8888to8888PixelAlpha;
                    (void)Blit8888to8888PixelAlphaSwizzle;
                    return Blit8888to8888PixelAlphaSwizzleSVE2;
                }
#endif
#if defined(SDL_NEON_INTRINSICS) && (__ARM_ARCH >= 8) && (defined(__aarch64__) || defined(_M_ARM64)) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
                if (SDL_HasNEON()) {
                    return Blit8888to8888PixelAlphaSwizzleNEON;
                }
#endif
                if (sf->format == df->format) {
                    return Blit8888to8888PixelAlpha;
                } else {
                    return Blit8888to8888PixelAlphaSwizzle;
                }
            }
            return BlitNtoNPixelAlpha;

        case 3:
        default:
            break;
        }
        return BlitNtoNPixelAlpha;

    case SDL_COPY_MODULATE_ALPHA | SDL_COPY_BLEND:
        if (sf->Amask == 0) {
            // Per-surface alpha blits
            switch (df->bytes_per_pixel) {
            case 1:
                if (surface->map.info.dst_pal) {
                    // Use the slow blitter for palette lookup
                    return NULL;
                }
                return BlitNtoNSurfaceAlpha;

            case 2:
                if (surface->map.identity) {
                    if (df->Gmask == 0x7e0) {
#ifdef SDL_MMX_INTRINSICS
                        if (SDL_HasMMX()) {
                            return Blit565to565SurfaceAlphaMMX;
                        } else
#endif
#ifdef SDL_SVE2_INTRINSICS
                        if (SDL_HasSVE2()) {
                            return Blit565to565SurfaceAlphaSVE2;
                        } else 
#endif
                        {
                            return Blit565to565SurfaceAlpha;
                        }
                    } else if (df->Gmask == 0x3e0) {
#ifdef SDL_MMX_INTRINSICS
                        if (SDL_HasMMX()) {
                            return Blit555to555SurfaceAlphaMMX;
                        } else
#endif
                        {
                            return Blit555to555SurfaceAlpha;
                        }
                    }
                }
                return BlitNtoNSurfaceAlpha;

            case 4:
#ifdef SDL_AVX2_INTRINSICS
                if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
                    SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888 &&
                    SDL_HasAVX2()) {
                    return Blit888to888SurfaceAlphaAVX2;
                }
#endif
                if (sf->Rmask == df->Rmask && sf->Gmask == df->Gmask && sf->Bmask == df->Bmask && sf->bytes_per_pixel == 4) {
#ifdef SDL_SSE2_INTRINSICS
                    if (sf->Rshift % 8 == 0 && sf->Gshift % 8 == 0 && sf->Bshift % 8 == 0 && SDL_HasSSE2()) {
                        return Blit888to888SurfaceAlphaSSE2;
                    }
#endif
                    if ((sf->Rmask | sf->Gmask | sf->Bmask) == 0xffffff) {
                        return BlitRGBtoRGBSurfaceAlpha;
                    }
                }
                return BlitNtoNSurfaceAlpha;

            case 3:
            default:
                return BlitNtoNSurfaceAlpha;
            }
        }
#ifdef SDL_AVX2_INTRINSICS
        if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_HasAVX2()) {
            return Blit8888to8888PixelAlphaModAVX2;
        }
#endif
        break;

    case SDL_COPY_BLEND_PREMULTIPLIED:
#ifdef SDL_AVX2_INTRINSICS
        if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_HasAVX2()) {
            return Blit8888to8888PremulAlphaAVX2;
        }
#endif
        break;

    case SDL_COPY_ADD:
    case SDL_COPY_ADD_PREMULTIPLIED:
#ifdef SDL_AVX2_INTRINSICS
        if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_HasAVX2()) {
            return Blit8888to8888AddAVX2;
        }
#endif
        break;

    case SDL_COPY_MOD:
    case SDL_COPY_MUL:
#ifdef SDL_AVX2_INTRINSICS
        if (SDL_PIXELLAYOUT(sf->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_PIXELLAYOUT(df->format) == SDL_PACKEDLAYOUT_8888 &&
            SDL_HasAVX2()) {
            return Blit8888to8888ModMulAVX2;
        }
#endif
        break;

    case SDL_COPY_COLORKEY | SDL_COPY_MODULATE_ALPHA | SDL_COPY_BLEND:
        if (sf->Amask == 0) {
            if (df->bytes_per_pixel == 1 && surface->map.info.dst_pal) {
                // Use the slow blitter for palette lookup
                return NULL;
            }
            return BlitNtoNSurfaceAlphaKey;
        }
        break;
    }

    return NULL;
}

bool SDL_BlitAIsUnalignedSafe(SDL_BlitFunc func)
{
#ifdef SDL_AVX2_INTRINSICS
    if (func == Blit8888to8888PixelAlphaSwizzleAVX2 ||
        func == Blit888to888SurfaceAlphaAVX2 ||
        func == Blit8888to8888PixelAlphaModAVX2 ||
        func == Blit8888to8888PremulAlphaAVX2 ||
        func == Blit8888to8888AddAVX2 ||
        func == Blit8888to8888ModMulAVX2) {
        return true;
    }
#endif
#ifdef SDL_SSE4_1_INTRINSICS
    if (func == Blit8888to8888PixelAlphaSwizzleSSE41) {
        return true;
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (func == Blit888to888SurfaceAlphaSSE2) {
        return true;
    }
#endif
#if defined(SDL_NEON_INTRINSICS) && (__ARM_ARCH >= 8) && (defined(__aarch64__) || defined(_M_ARM64)) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (func == Blit8888to8888PixelAlphaSwizzleNEON) {
        return true;
    }
#endif
    (void)func;
    return false;
}

#endif // SDL_HAVE_BLIT_A

