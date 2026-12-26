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

#ifdef SDL_LSX_INTRINSICS
/* *INDENT-OFF* */ // clang-format off

#define LSX_BEGIN __m128i c128 = __lsx_vreplgr2vr_w(color);

#define LSX_WORK \
    for (i = n / 64; i--;) { \
        __lsx_vst(c128, p, 0); \
        __lsx_vst(c128, p, 16); \
        __lsx_vst(c128, p, 32); \
        __lsx_vst(c128, p, 48); \
        p += 64; \
    }

#define DEFINE_LSX_FILLRECT(bpp, type) \
static void SDL_TARGETING("lsx") SDL_FillSurfaceRect##bpp##LSX(Uint8 *pixels, int pitch, Uint32 color, int w, int h) \
{ \
    int i, n; \
    Uint8 *p = NULL; \
  \
    /* If the number of bytes per row is equal to the pitch, treat */ \
    /* all rows as one long continuous row (for better performance), */ \
    /* unless its size is too large for an int */ \
    if ((w) * (bpp) == pitch && h <= SDL_MAX_SINT32 / pitch) { \
        w = w * h; \
        h = 1; \
    } \
 \
    LSX_BEGIN; \
 \
    while (h--) { \
        n = (w) * (bpp); \
        p = pixels; \
 \
        if (n > 63) { \
            int adjust = 16 - ((uintptr_t)p & 15); \
            if (adjust < 16) { \
                n -= adjust; \
                adjust /= (bpp); \
                while (adjust--) { \
                    *((type *)p) = (type)color; \
                    p += (bpp); \
                } \
            } \
            LSX_WORK; \
        } \
        if (n & 63) { \
            int remainder = (n & 63); \
            remainder /= (bpp); \
            while (remainder--) { \
                *((type *)p) = (type)color; \
                p += (bpp); \
            } \
        } \
        pixels += pitch; \
    } \
 \
}

DEFINE_LSX_FILLRECT(4, Uint32)

/* *INDENT-ON* */ // clang-format on
#endif // SDL_LSX_INTRINSICS

static void SDL_FillSurfaceRect1(Uint8 *pixels, int pitch, Uint32 color, int w, int h)
{
    if (w == pitch && w > 0 && h > 0) {
        SDL_memset(pixels, (int)(color & 0xFF), (size_t)w * (size_t)h);
        return;
    }
    while (h--) {
        SDL_memset(pixels, (int)(color & 0xFF), (size_t)w);
        pixels += pitch;
    }
}

static void SDL_FillSurfaceRect2(Uint8 *pixels, int pitch, Uint32 color, int w, int h)
{
    if ((size_t)w * 2u == (size_t)pitch && w > 0 && h > 0) {
        SDL_memset2(pixels, (Uint16)color, (size_t)w * (size_t)h);
        return;
    }
    while (h--) {
        SDL_memset2(pixels, (Uint16)color, (size_t)w);
        pixels += pitch;
    }
}

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") SDL_FillSpan3AVX2(Uint8 *p, size_t pixels_count, Uint8 b1, Uint8 b2, Uint8 b3)
{
    Uint8 pat96[96];
    for (int k = 0; k < 96; k += 3) {
        pat96[k + 0] = b1;
        pat96[k + 1] = b2;
        pat96[k + 2] = b3;
    }
    const __m256i v0 = _mm256_loadu_si256((const SDL_m256i_u *)(pat96 + 0));
    const __m256i v1 = _mm256_loadu_si256((const SDL_m256i_u *)(pat96 + 32));
    const __m256i v2 = _mm256_loadu_si256((const SDL_m256i_u *)(pat96 + 64));

    while (pixels_count >= 32u) {
        _mm256_storeu_si256((SDL_m256i_u *)(p + 0), v0);
        _mm256_storeu_si256((SDL_m256i_u *)(p + 32), v1);
        _mm256_storeu_si256((SDL_m256i_u *)(p + 64), v2);
        p += 96u;
        pixels_count -= 32u;
    }
    if (pixels_count >= 16u) {
        _mm_storeu_si128((SDL_m128i_u *)(p + 0), _mm256_castsi256_si128(v0));
        _mm_storeu_si128((SDL_m128i_u *)(p + 16), _mm256_extracti128_si256(v0, 1));
        _mm_storeu_si128((SDL_m128i_u *)(p + 32), _mm256_castsi256_si128(v1));
        p += 48u;
        pixels_count -= 16u;
    }
    _mm256_zeroupper();

    if (pixels_count > 0u) {
        SDL_memcpy(p, pat96, pixels_count * 3u);
    }
}
#endif

static void SDL_FillSurfaceRect3(Uint8 *pixels, int pitch, Uint32 color, int w, int h)
{
#if SDL_BYTEORDER == SDL_LIL_ENDIAN
    const Uint8 b1 = (Uint8)(color & 0xFF);
    const Uint8 b2 = (Uint8)((color >> 8) & 0xFF);
    const Uint8 b3 = (Uint8)((color >> 16) & 0xFF);
#elif SDL_BYTEORDER == SDL_BIG_ENDIAN
    const Uint8 b1 = (Uint8)((color >> 16) & 0xFF);
    const Uint8 b2 = (Uint8)((color >> 8) & 0xFF);
    const Uint8 b3 = (Uint8)(color & 0xFF);
#endif
    if (w <= 0 || h <= 0) {
        return;
    }

    size_t row_pixels = (size_t)w;
    int rows = h;
    if (pitch > 0 && row_pixels * 3u == (size_t)pitch) {
        row_pixels *= (size_t)rows;
        rows = 1;
    }

    if (b1 == b2 && b2 == b3) {
        const size_t row_bytes = row_pixels * 3u;
        while (rows--) {
            SDL_memset(pixels, b1, row_bytes);
            pixels += pitch;
        }
        return;
    }

#ifdef SDL_AVX2_INTRINSICS
    if (row_pixels >= 32u && SDL_HasAVX2()) {
        while (rows--) {
            SDL_FillSpan3AVX2(pixels, row_pixels, b1, b2, b3);
            pixels += pitch;
        }
        return;
    }
#endif

    /* Pre-tile 16 pixels (48 bytes = 3x16-byte SIMD vectors) so bulk copies compile to vector moves */
    Uint8 pat48[48];
    for (int k = 0; k < 48; k += 3) {
        pat48[k + 0] = b1;
        pat48[k + 1] = b2;
        pat48[k + 2] = b3;
    }

    while (rows--) {
        size_t n = row_pixels;
        Uint8 *p = pixels;
        while (n >= 16u) {
            SDL_memcpy(p, pat48, 48u);
            p += 48u;
            n -= 16u;
        }
        while (n >= 4u) {
            SDL_memcpy(p, pat48, 12u);
            p += 12u;
            n -= 4u;
        }
        while (n--) {
            p[0] = b1;
            p[1] = b2;
            p[2] = b3;
            p += 3u;
        }
        pixels += pitch;
    }
}

static void SDL_FillSurfaceRect4(Uint8 *pixels, int pitch, Uint32 color, int w, int h)
{
    if ((size_t)w * 4u == (size_t)pitch && w > 0 && h > 0) {
        SDL_memset4(pixels, color, (size_t)w * (size_t)h);
        return;
    }
    while (h--) {
        SDL_memset4(pixels, color, (size_t)w);
        pixels += pitch;
    }
}

static bool SDL_FillSurfaceRectsInternal(SDL_Surface *dst, const SDL_Rect *rects, int count, Uint32 color, bool already_clipped)
{
    SDL_Rect clipped;
    Uint8 *pixels;
    const SDL_Rect *rect;
    void (*fill_function)(Uint8 * pixels, int pitch, Uint32 color, int w, int h) = NULL;
    int i;

    if (!dst->pixels && (dst->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        return SDL_SetError("SDL_FillSurfaceRects(): You must lock the surface");
    }

    // Nothing to do
    if (dst->w == 0 || dst->h == 0 || !dst->pixels || count <= 0) {
        return true;
    }

    // An RLE encoded surface with preallocated pixels has to be encoded again after this
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            return false;
        }
        SDL_UnlockSurface(dst);
    }

    /* This function doesn't usually work on surfaces < 8 bpp
     * Except: support for 4bits, when filling full size.
     */
    if (SDL_BITSPERPIXEL(dst->format) < 8) {
        bool any_non_empty = false;
        for (i = 0; i < count; ++i) {
            const SDL_Rect *r = already_clipped ? &rects[i] : (SDL_ClipRect(&rects[i], &dst->clip_rect, &clipped) ? &clipped : NULL);
            if (!r) {
                continue;
            }
            any_non_empty = true;
            if (count == 1 && r->x == 0 && r->y == 0 && r->w == dst->w && r->h == dst->h &&
                SDL_BITSPERPIXEL(dst->format) == 4) {
                const Uint8 c4 = (Uint8)(color & 0x0Fu);
                const Uint8 b = (Uint8)((c4 << 4) | c4);
                const int bytes = dst->w / 2;
                const Uint8 last_mask = (SDL_PIXELORDER(dst->format) == SDL_BITMAPORDER_1234) ? 0xF0 : 0x0F;

                pixels = (Uint8 *)dst->pixels;
                for (int y = 0; y < dst->h; ++y) {
                    SDL_memset(pixels, b, (size_t)bytes);
                    if (dst->w & 1) {
                        // The other half of this byte isn't part of the surface
                        pixels[bytes] = (Uint8)((pixels[bytes] & ~last_mask) | (b & last_mask));
                    }
                    pixels += dst->pitch;
                }
                return true;
            }
            break;
        }
        if (!any_non_empty) {
            return true;
        }
        return SDL_SetError("SDL_FillSurfaceRects(): Unsupported surface format");
    }

    const size_t bpp = (size_t)SDL_BYTESPERPIXEL(dst->format);
    switch (bpp) {
    case 1:
    {
        color &= 0xFFu;
        color |= (color << 8);
        color |= (color << 16);
        fill_function = SDL_FillSurfaceRect1;
        break;
    }

    case 2:
    {
        color &= 0xFFFFu;
        color |= (color << 16);
        fill_function = SDL_FillSurfaceRect2;
        break;
    }

    case 3:
    {
        fill_function = SDL_FillSurfaceRect3;
        break;
    }

    case 4:
    {
#ifdef SDL_LSX_INTRINSICS
        if (SDL_HasLSX() && (((uintptr_t)dst->pixels | (uintptr_t)dst->pitch) & 3) == 0) {
            fill_function = SDL_FillSurfaceRect4LSX;
            break;
        }
#endif
        fill_function = SDL_FillSurfaceRect4;
        break;
    }

    default:
        return SDL_SetError("Unsupported pixel format");
    }

    for (i = 0; i < count; ++i) {
        if (already_clipped) {
            rect = &rects[i];
        } else {
            if (!SDL_ClipRect(&rects[i], &dst->clip_rect, &clipped)) {
                continue;
            }
            rect = &clipped;
        }

        pixels = (Uint8 *)dst->pixels + (ptrdiff_t)rect->y * (ptrdiff_t)dst->pitch +
                 (size_t)rect->x * bpp;

        fill_function(pixels, dst->pitch, color, rect->w, rect->h);
    }

    // We're done!
    return true;
}

/*
 * This function performs a fast fill of the given rectangle with 'color'
 */
bool SDL_FillSurfaceRect(SDL_Surface *dst, const SDL_Rect *rect, Uint32 color)
{
    CHECK_PARAM(!SDL_SurfaceValid(dst)) {
        return SDL_InvalidParamError("SDL_FillSurfaceRect(): dst");
    }

    // If 'rect' == NULL, then fill the whole surface
    if (!rect) {
        rect = &dst->clip_rect;
        // Don't attempt to fill if the surface's clip_rect is empty
        if (SDL_RectEmpty(rect)) {
            return true;
        }
        return SDL_FillSurfaceRectsInternal(dst, rect, 1, color, true);
    }

    return SDL_FillSurfaceRectsInternal(dst, rect, 1, color, false);
}

bool SDL_FillSurfaceRects(SDL_Surface *dst, const SDL_Rect *rects, int count, Uint32 color)
{
    CHECK_PARAM(!SDL_SurfaceValid(dst)) {
        return SDL_InvalidParamError("SDL_FillSurfaceRects(): dst");
    }

    CHECK_PARAM(!rects) {
        return SDL_InvalidParamError("SDL_FillSurfaceRects(): rects");
    }

    return SDL_FillSurfaceRectsInternal(dst, rects, count, color, false);
}
