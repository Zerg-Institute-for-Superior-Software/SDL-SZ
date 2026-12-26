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
    }

    return SDL_FillSurfaceRects(dst, rect, 1, color);
}

bool SDL_FillSurfaceRects(SDL_Surface *dst, const SDL_Rect *rects, int count, Uint32 color)
{
    SDL_Rect clipped;
    Uint8 *pixels;
    const SDL_Rect *rect;
    void (*fill_function)(Uint8 * pixels, int pitch, Uint32 color, int w, int h) = NULL;
    int i;

    CHECK_PARAM(!SDL_SurfaceValid(dst)) {
        return SDL_InvalidParamError("SDL_FillSurfaceRects(): dst");
    }

    CHECK_PARAM(!rects) {
        return SDL_InvalidParamError("SDL_FillSurfaceRects(): rects");
    }

    if (!dst->pixels && (dst->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        return SDL_SetError("SDL_FillSurfaceRects(): You must lock the surface");
    }

    // Nothing to do
    if (dst->w == 0 || dst->h == 0 || !dst->pixels) {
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
        if (count == 1 && SDL_ClipRect(&rects[0], &dst->clip_rect, &clipped)) {
            const SDL_Rect *r = &clipped;
            if (r->x == 0 && r->y == 0 && r->w == dst->w && r->h == dst->h) {
                if (SDL_BITSPERPIXEL(dst->format) == 4) {
                    Uint8 b = (((Uint8)color << 4) | (Uint8)color);
                    const int bytes = dst->w / 2;
                    const Uint8 last_mask = (SDL_PIXELORDER(dst->format) == SDL_BITMAPORDER_1234) ? 0xF0 : 0x0F;

                    pixels = (Uint8 *)dst->pixels;
                    for (i = 0; i < dst->h; ++i) {
                        SDL_memset(pixels, b, bytes);
                        if (dst->w & 1) {
                            // The other half of this byte isn't part of the surface
                            pixels[bytes] = (Uint8)((pixels[bytes] & ~last_mask) | (b & last_mask));
                        }
                        pixels += dst->pitch;
                    }
                    return true;
                }
            }
        }
        return SDL_SetError("SDL_FillSurfaceRects(): Unsupported surface format");
    }

    if (fill_function == NULL) {
        switch (SDL_BYTESPERPIXEL(dst->format)) {
        case 1:
        {
            color |= (color << 8);
            color |= (color << 16);
            fill_function = SDL_FillSurfaceRect1;
            break;
        }

        case 2:
        {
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
    }

    for (i = 0; i < count; ++i) {
        rect = &rects[i];
        // Perform clipping
        if (!SDL_ClipRect(rect, &dst->clip_rect, &clipped)) {
            continue;
        }
        rect = &clipped;

        pixels = (Uint8 *)dst->pixels + (ptrdiff_t)rect->y * (ptrdiff_t)dst->pitch +
                 (size_t)rect->x * (size_t)SDL_BYTESPERPIXEL(dst->format);

        fill_function(pixels, dst->pitch, color, rect->w, rect->h);
    }

    // We're done!
    return true;
}
