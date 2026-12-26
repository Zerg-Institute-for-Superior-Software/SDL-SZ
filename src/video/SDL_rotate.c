/*

SDL_rotate.c: rotates 32bit or 8bit surfaces

Shamelessly stolen from SDL_gfx by Andreas Schiffler. Original copyright follows:

Copyright (C) 2001-2011  Andreas Schiffler

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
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

   3. This notice may not be removed or altered from any source
   distribution.

Andreas Schiffler -- aschiffler at ferzkopp dot net

*/
#include "SDL_internal.h"

#include "SDL_surface_c.h"
#include "SDL_rotate.h"

// ---- Internally used structures

/**
A 32 bit RGBA pixel.
*/
typedef struct tColorRGBA
{
    Uint8 r;
    Uint8 g;
    Uint8 b;
    Uint8 a;
} tColorRGBA;

/**
A 8bit Y/palette pixel.
*/
typedef struct tColorY
{
    Uint8 y;
} tColorY;

/**
Number of guard rows added to destination surfaces.

This is a simple but effective workaround for observed issues.
These rows allocate extra memory and are then hidden from the surface.
Rows are added to the end of destination surfaces when they are allocated.
This catches any potential overflows which seem to happen with
just the right src image dimensions and scale/rotation and can lead
to a situation where the program can segfault.
*/
#define GUARD_ROWS (2)

/**
Returns colorkey info for a surface
*/
static Uint32 get_colorkey(SDL_Surface *src)
{
    Uint32 key = 0;
    if (SDL_SurfaceHasColorKey(src)) {
        SDL_GetSurfaceColorKey(src, &key);
    }
    return key;
}

// rotate (sx, sy) by (angle, center) into (dx, dy)
static void rotate(double sx, double sy, double sinangle, double cosangle, const SDL_FPoint *center, double *dx, double *dy)
{
    sx -= center->x;
    sy -= center->y;

    *dx = cosangle * sx - sinangle * sy;
    *dy = sinangle * sx + cosangle * sy;

    *dx += center->x;
    *dy += center->y;
}

/**
Internal target surface sizing function for rotations with trig result return.

\param width The source surface width.
\param height The source surface height.
\param angle The angle to rotate in degrees.
\param center The center of ratation
\param rect_dest Bounding box of rotated rectangle
\param cangle The sine of the angle
\param sangle The cosine of the angle

*/
void SDLgfx_rotozoomSurfaceSizeTrig(int width, int height, double angle, const SDL_FPoint *center,
                                    SDL_Rect *rect_dest, double *cangle, double *sangle)
{
    int minx, maxx, miny, maxy;
    double radangle;
    double x0, x1, x2, x3;
    double y0, y1, y2, y3;
    double sinangle;
    double cosangle;

    // Full turns don't change anything, and the number of quarter turns has to fit into an int
    angle = SDL_fmod(angle, 360.0);

    radangle = angle * (SDL_PI_D / 180.0);
    if (width < 0 || height < 0 || SDL_isnan(angle) || SDL_isinf(angle) || !center || SDL_isnanf(center->x) || SDL_isinff(center->x) || SDL_isnanf(center->y) || SDL_isinff(center->y)) {
        rect_dest->x = 0;
        rect_dest->y = 0;
        rect_dest->w = 0;
        rect_dest->h = 0;
        *sangle = 0.0;
        *cangle = 1.0;
        return;
    }

    sinangle = SDL_sin(radangle);
    cosangle = SDL_cos(radangle);

    /*
     * Determine destination width and height by rotating a source box, at pixel center
     */
    rotate(0.5, 0.5, sinangle, cosangle, center, &x0, &y0);
    rotate(width - 0.5, 0.5, sinangle, cosangle, center, &x1, &y1);
    rotate(0.5, height - 0.5, sinangle, cosangle, center, &x2, &y2);
    rotate(width - 0.5, height - 0.5, sinangle, cosangle, center, &x3, &y3);

    {
        const double dminx = SDL_floor(SDL_min(SDL_min(x0, x1), SDL_min(x2, x3)));
        const double dmaxx = SDL_ceil(SDL_max(SDL_max(x0, x1), SDL_max(x2, x3)));
        const double dminy = SDL_floor(SDL_min(SDL_min(y0, y1), SDL_min(y2, y3)));
        const double dmaxy = SDL_ceil(SDL_max(SDL_max(y0, y1), SDL_max(y2, y3)));
        const double coord_limit = (double)(SDL_MAX_SINT32 / 4);
        if (SDL_isnan(dminx) || SDL_isinf(dminx) || SDL_isnan(dmaxx) || SDL_isinf(dmaxx) ||
            SDL_isnan(dminy) || SDL_isinf(dminy) || SDL_isnan(dmaxy) || SDL_isinf(dmaxy) ||
            SDL_fabs(dminx) > coord_limit || SDL_fabs(dmaxx) > coord_limit ||
            SDL_fabs(dminy) > coord_limit || SDL_fabs(dmaxy) > coord_limit) {
            rect_dest->x = 0;
            rect_dest->y = 0;
            rect_dest->w = 0;
            rect_dest->h = 0;
            *sangle = 0.0;
            *cangle = 1.0;
            return;
        }
        minx = (int)dminx;
        maxx = (int)dmaxx;
        miny = (int)dminy;
        maxy = (int)dmaxy;
    }

    rect_dest->w = maxx - minx;
    rect_dest->h = maxy - miny;
    rect_dest->x = minx;
    rect_dest->y = miny;

    // reverse the angle because our rotations are clockwise
    *sangle = -sinangle;
    *cangle = cosangle;

    {
        // The trig code above gets the wrong size/origin (due to FP inaccuracy) when angle is a multiple of 90 degrees
        int angle90 = (int)(angle / 90);
        if (angle90 == angle / 90) { // if the angle is a multiple of 90 degrees
            angle90 %= 4;
            if (angle90 < 0) {
                angle90 += 4; // 0:0 deg, 1:90 deg, 2:180 deg, 3:270 deg
            }

            if (angle90 & 1) {
                rect_dest->w = height;
                rect_dest->h = width;
                *cangle = 0;
                *sangle = angle90 == 1 ? -1 : 1; // reversed because our rotations are clockwise
            } else {
                rect_dest->w = width;
                rect_dest->h = height;
                *cangle = angle90 == 0 ? 1 : -1;
                *sangle = 0;
            }
            // Recompute rect_dest->x/y using exact integer sin/cos to avoid -1e-16 floor off-by-1
            const double esin = -(*sangle);
            const double ecos = *cangle;
            rotate(0.5, 0.5, esin, ecos, center, &x0, &y0);
            rotate(width - 0.5, 0.5, esin, ecos, center, &x1, &y1);
            rotate(0.5, height - 0.5, esin, ecos, center, &x2, &y2);
            rotate(width - 0.5, height - 0.5, esin, ecos, center, &x3, &y3);
            rect_dest->x = (int)SDL_floor(SDL_min(SDL_min(x0, x1), SDL_min(x2, x3)));
            rect_dest->y = (int)SDL_floor(SDL_min(SDL_min(y0, y1), SDL_min(y2, y3)));
        }
    }
}

// Computes source pointer X/Y increments for a rotation that's a multiple of 90 degrees.
static void computeSourceIncrements90(SDL_Surface *src, int bpp, int angle, int flipx, int flipy,
                                      intptr_t *sincx, intptr_t *sincy, int *signx, int *signy)
{
    const intptr_t pitch = flipy ? -src->pitch : src->pitch;
    if (flipx) {
        bpp = -bpp;
    }
    switch (angle) { // 0:0 deg, 1:90 deg, 2:180 deg, 3:270 deg
    case 0:
        *sincx = bpp;
        *sincy = pitch - src->w * *sincx;
        *signx = *signy = 1;
        break;
    case 1:
        *sincx = -pitch;
        *sincy = bpp - *sincx * src->h;
        *signx = 1;
        *signy = -1;
        break;
    case 2:
        *sincx = -bpp;
        *sincy = -src->w * *sincx - pitch;
        *signx = *signy = -1;
        break;
    case 3:
    default:
        *sincx = pitch;
        *sincy = -*sincx * src->h - bpp;
        *signx = -1;
        *signy = 1;
        break;
    }
    if (flipx) {
        *signx = -*signx;
    }
    if (flipy) {
        *signy = -*signy;
    }
}

// Performs a relatively fast rotation/flip when the angle is a multiple of 90 degrees.
#define TRANSFORM_SURFACE_90(pixelType)                                                                     \
    int dy, signx, signy;                                                                                   \
    ptrdiff_t dincy = (ptrdiff_t)dst->pitch - (ptrdiff_t)dst->w * (ptrdiff_t)sizeof(pixelType);             \
    intptr_t sincx, sincy;                                                                                  \
    Uint8 *sp = (Uint8 *)src->pixels, *dp = (Uint8 *)dst->pixels, *de;                                      \
                                                                                                            \
    if (src->w <= 0 || src->h <= 0 || dst->w <= 0 || dst->h <= 0) {                                         \
        return;                                                                                             \
    }                                                                                                       \
    computeSourceIncrements90(src, sizeof(pixelType), angle, flipx, flipy, &sincx, &sincy, &signx, &signy); \
    if (signx < 0)                                                                                          \
        sp += (size_t)(src->w - 1) * sizeof(pixelType);                                                     \
    if (signy < 0)                                                                                          \
        sp += (size_t)(src->h - 1) * (size_t)src->pitch;                                                    \
                                                                                                            \
    for (dy = 0; dy < dst->h; sp += sincy, dp += dincy, dy++) {                                             \
        if (sincx == (intptr_t)sizeof(pixelType)) { /* if advancing src and dest equally, use SDL_memcpy */ \
            SDL_memcpy(dp, sp, (size_t)dst->w * sizeof(pixelType));                                         \
            sp += (size_t)dst->w * sizeof(pixelType);                                                       \
            dp += (size_t)dst->w * sizeof(pixelType);                                                       \
        } else {                                                                                            \
            for (de = dp + (size_t)dst->w * sizeof(pixelType); dp != de; sp += sincx, dp += sizeof(pixelType)) { \
                *(pixelType *)dp = *(pixelType *)sp;                                                        \
            }                                                                                               \
        }                                                                                                   \
    }

#ifdef SDL_SSE2_INTRINSICS
static void SDL_TARGETING("sse2") reverseRow32SSE2(Uint8 *dst, const Uint8 *src, int w)
{
    // Copy w 32-bit pixels from src[0..w-1] reversed into dst[0..w-1] (dst[0] = src[w-1], ...)
    const Uint8 *sp = src + (size_t)w * 4u;
    Uint8 *dp = dst;
    int x = 0;
    for (; x + 4 <= w; x += 4) {
        sp -= 16;
        __m128i v = _mm_loadu_si128((const SDL_m128i_u *)sp);
        v = _mm_shuffle_epi32(v, _MM_SHUFFLE(0, 1, 2, 3));
        _mm_storeu_si128((SDL_m128i_u *)dp, v);
        dp += 16;
    }
    for (; x < w; ++x) {
        sp -= 4;
        SDL_memcpy(dp, sp, 4);
        dp += 4;
    }
}

static void SDL_TARGETING("sse2") transpose4x4_u32_sse2(
    const Uint8 *r0, const Uint8 *r1, const Uint8 *r2, const Uint8 *r3,
    Uint8 *d0, Uint8 *d1, Uint8 *d2, Uint8 *d3)
{
    __m128i a0 = _mm_loadu_si128((const SDL_m128i_u *)r0);
    __m128i a1 = _mm_loadu_si128((const SDL_m128i_u *)r1);
    __m128i a2 = _mm_loadu_si128((const SDL_m128i_u *)r2);
    __m128i a3 = _mm_loadu_si128((const SDL_m128i_u *)r3);
    __m128i t0 = _mm_unpacklo_epi32(a0, a1);
    __m128i t1 = _mm_unpacklo_epi32(a2, a3);
    __m128i t2 = _mm_unpackhi_epi32(a0, a1);
    __m128i t3 = _mm_unpackhi_epi32(a2, a3);
    _mm_storeu_si128((SDL_m128i_u *)d0, _mm_unpacklo_epi64(t0, t1));
    _mm_storeu_si128((SDL_m128i_u *)d1, _mm_unpackhi_epi64(t0, t1));
    _mm_storeu_si128((SDL_m128i_u *)d2, _mm_unpacklo_epi64(t2, t3));
    _mm_storeu_si128((SDL_m128i_u *)d3, _mm_unpackhi_epi64(t2, t3));
}
#endif

static void transformSurfaceRGBA90(SDL_Surface *src, SDL_Surface *dst, int angle, int flipx, int flipy)
{
    if (src->w <= 0 || src->h <= 0 || dst->w <= 0 || dst->h <= 0) {
        return;
    }

    // Fast cache-blocked SIMD path for unflipped 90/180/270 rotations (the common SDL_RotateSurface path)
    if (!flipx && !flipy && angle != 0) {
        const Uint8 *src_base = (const Uint8 *)src->pixels;
        Uint8 *dst_base = (Uint8 *)dst->pixels;
        const ptrdiff_t spitch = (ptrdiff_t)src->pitch;
        const ptrdiff_t dpitch = (ptrdiff_t)dst->pitch;
        const int sw = src->w;
        const int sh = src->h;

        if (angle == 2 && dst->w == sw && dst->h == sh) {
            // 180 deg: dst(dx, dy) = src(sw - 1 - dx, sh - 1 - dy)
            for (int dy = 0; dy < sh; ++dy) {
                const Uint8 *srow = src_base + (ptrdiff_t)(sh - 1 - dy) * spitch;
                Uint8 *drow = dst_base + (ptrdiff_t)dy * dpitch;
#ifdef SDL_SSE2_INTRINSICS
                if (sw >= 4 && SDL_HasSSE2()) {
                    reverseRow32SSE2(drow, srow, sw);
                    continue;
                }
#endif
                const Uint8 *sp = srow + (size_t)sw * 4u;
                for (int dx = 0; dx < sw; ++dx) {
                    sp -= 4;
                    SDL_memcpy(drow + (size_t)dx * 4u, sp, 4);
                }
            }
            return;
        }

        if ((angle == 1 || angle == 3) && dst->w == sh && dst->h == sw) {
            // angle == 1 (90 deg CW):  dst(dx, dy) = src(dy, sh - 1 - dx)
            // angle == 3 (270 deg CW): dst(dx, dy) = src(sw - 1 - dy, dx)
            const int tile = 16;
#ifdef SDL_SSE2_INTRINSICS
            const bool use_sse2 = SDL_HasSSE2();
#endif
            for (int sy0 = 0; sy0 < sh; sy0 += tile) {
                const int sy_end = SDL_min(sy0 + tile, sh);
                for (int sx0 = 0; sx0 < sw; sx0 += tile) {
                    const int sx_end = SDL_min(sx0 + tile, sw);
                    int sy = sy0;
#ifdef SDL_SSE2_INTRINSICS
                    if (use_sse2) {
                        for (; sy + 4 <= sy_end; sy += 4) {
                            int sx = sx0;
                            const Uint8 *sr0 = src_base + (ptrdiff_t)(sy + 0) * spitch;
                            const Uint8 *sr1 = src_base + (ptrdiff_t)(sy + 1) * spitch;
                            const Uint8 *sr2 = src_base + (ptrdiff_t)(sy + 2) * spitch;
                            const Uint8 *sr3 = src_base + (ptrdiff_t)(sy + 3) * spitch;
                            if (angle == 1) {
                                // dst(dx = sh-1-sy, dy = sx): rows sy+3, sy+2, sy+1, sy+0 map to dx = sh-4-sy .. sh-1-sy
                                const size_t dx_off = (size_t)(sh - 4 - sy) * 4u;
                                for (; sx + 4 <= sx_end; sx += 4) {
                                    const size_t sx_off = (size_t)sx * 4u;
                                    Uint8 *d0 = dst_base + (ptrdiff_t)(sx + 0) * dpitch + dx_off;
                                    Uint8 *d1 = dst_base + (ptrdiff_t)(sx + 1) * dpitch + dx_off;
                                    Uint8 *d2 = dst_base + (ptrdiff_t)(sx + 2) * dpitch + dx_off;
                                    Uint8 *d3 = dst_base + (ptrdiff_t)(sx + 3) * dpitch + dx_off;
                                    transpose4x4_u32_sse2(sr3 + sx_off, sr2 + sx_off, sr1 + sx_off, sr0 + sx_off, d0, d1, d2, d3);
                                }
                                for (; sx < sx_end; ++sx) {
                                    const size_t sx_off = (size_t)sx * 4u;
                                    Uint8 *dr = dst_base + (ptrdiff_t)sx * dpitch + dx_off;
                                    SDL_memcpy(dr + 0, sr3 + sx_off, 4);
                                    SDL_memcpy(dr + 4, sr2 + sx_off, 4);
                                    SDL_memcpy(dr + 8, sr1 + sx_off, 4);
                                    SDL_memcpy(dr + 12, sr0 + sx_off, 4);
                                }
                            } else {
                                // angle == 3: dst(dx = sy, dy = sw - 1 - sx)
                                const size_t dx_off = (size_t)sy * 4u;
                                for (; sx + 4 <= sx_end; sx += 4) {
                                    const size_t sx_off = (size_t)sx * 4u;
                                    Uint8 *d0 = dst_base + (ptrdiff_t)(sw - 1 - sx) * dpitch + dx_off;
                                    Uint8 *d1 = dst_base + (ptrdiff_t)(sw - 2 - sx) * dpitch + dx_off;
                                    Uint8 *d2 = dst_base + (ptrdiff_t)(sw - 3 - sx) * dpitch + dx_off;
                                    Uint8 *d3 = dst_base + (ptrdiff_t)(sw - 4 - sx) * dpitch + dx_off;
                                    transpose4x4_u32_sse2(sr0 + sx_off, sr1 + sx_off, sr2 + sx_off, sr3 + sx_off, d0, d1, d2, d3);
                                }
                                for (; sx < sx_end; ++sx) {
                                    const size_t sx_off = (size_t)sx * 4u;
                                    Uint8 *dr = dst_base + (ptrdiff_t)(sw - 1 - sx) * dpitch + dx_off;
                                    SDL_memcpy(dr + 0, sr0 + sx_off, 4);
                                    SDL_memcpy(dr + 4, sr1 + sx_off, 4);
                                    SDL_memcpy(dr + 8, sr2 + sx_off, 4);
                                    SDL_memcpy(dr + 12, sr3 + sx_off, 4);
                                }
                            }
                        }
                    }
#endif
                    for (; sy < sy_end; ++sy) {
                        const Uint8 *sr = src_base + (ptrdiff_t)sy * spitch;
                        if (angle == 1) {
                            const size_t dx_off = (size_t)(sh - 1 - sy) * 4u;
                            for (int sx = sx0; sx < sx_end; ++sx) {
                                SDL_memcpy(dst_base + (ptrdiff_t)sx * dpitch + dx_off, sr + (size_t)sx * 4u, 4);
                            }
                        } else {
                            const size_t dx_off = (size_t)sy * 4u;
                            for (int sx = sx0; sx < sx_end; ++sx) {
                                SDL_memcpy(dst_base + (ptrdiff_t)(sw - 1 - sx) * dpitch + dx_off, sr + (size_t)sx * 4u, 4);
                            }
                        }
                    }
                }
            }
            return;
        }
    }

    TRANSFORM_SURFACE_90(tColorRGBA);
}

static void transformSurfaceY90(SDL_Surface *src, SDL_Surface *dst, int angle, int flipx, int flipy)
{
    TRANSFORM_SURFACE_90(tColorY);
}

#undef TRANSFORM_SURFACE_90

/**
Internal 32 bit rotozoomer with optional anti-aliasing.

Rotates and zooms 32 bit RGBA/ABGR 'src' surface to 'dst' surface based on the control
parameters by scanning the destination surface and applying optionally anti-aliasing
by bilinear interpolation.
Assumes src and dst surfaces are of 32 bit depth.
Assumes dst surface was allocated with the correct dimensions.

\param src Source surface.
\param dst Destination surface.
\param isin Integer version of sine of angle.
\param icos Integer version of cosine of angle.
\param flipx Flag indicating horizontal mirroring should be applied.
\param flipy Flag indicating vertical mirroring should be applied.
\param smooth Flag indicating anti-aliasing should be used.
\param rect_dest destination coordinates
\param center true center.
*/
static void transformSurfaceRGBA(SDL_Surface *src, SDL_Surface *dst, int isin, int icos,
                                 int flipx, int flipy, int smooth,
                                 const SDL_Rect *rect_dest,
                                 const SDL_FPoint *center)
{
    int sw, sh;
    Sint64 cx, cy;
    tColorRGBA c00, c01, c10, c11, cswap;
    tColorRGBA *pc, *sp;
    ptrdiff_t gap;
    const Sint64 fp_half = (1LL << 15);
    const Sint64 icos64 = (Sint64)icos;
    const Sint64 isin64 = (Sint64)isin;

    /*
     * Variable setup
     */
    if (src->w <= 0 || src->h <= 0 || dst->w <= 0 || dst->h <= 0) {
        return;
    }
    sw = src->w - 1;
    sh = src->h - 1;
    pc = (tColorRGBA *)dst->pixels;
    gap = (ptrdiff_t)dst->pitch - (ptrdiff_t)dst->w * 4;
    {
        const double dcx = center->x * 65536.0;
        const double dcy = center->y * 65536.0;
        const double fp_limit = 4503599627370496.0; // 2^52 (exact in IEEE-754 double, safe in Sint64)
        if (SDL_isnan(dcx) || SDL_isinf(dcx) || SDL_isnan(dcy) || SDL_isinf(dcy) || SDL_fabs(dcx) > fp_limit || SDL_fabs(dcy) > fp_limit) {
            return;
        }
        cx = (Sint64)dcx;
        cy = (Sint64)dcy;
    }

    /*
     * Switch between interpolating and non-interpolating code
     * Interpolating needs 2x2 source pixels
     */
    if (smooth && sw > 0 && sh > 0) {
        int y;
        for (y = 0; y < dst->h; y++) {
            int x;
            double src_x = ((double)rect_dest->x + 0 + 0.5 - center->x);
            double src_y = ((double)rect_dest->y + y + 0.5 - center->y);
            Sint64 sdx = (Sint64)((icos * src_x - isin * src_y) + (double)cx - (double)fp_half);
            Sint64 sdy = (Sint64)((isin * src_x + icos * src_y) + (double)cy - (double)fp_half);
            for (x = 0; x < dst->w; x++) {
                Sint64 dx = (sdx >> 16);
                Sint64 dy = (sdy >> 16);
                // The pixels dx + 1 and dy + 1 are used too, so they are the first ones if the image is flipped
                if (flipx) {
                    dx = sw - 1 - dx;
                }
                if (flipy) {
                    dy = sh - 1 - dy;
                }
                if ((dx > -1) && (dy > -1) && (dx < (src->w - 1)) && (dy < (src->h - 1))) {
                    int ex, ey;
                    int t1, t2;
                    sp = (tColorRGBA *)((Uint8 *)src->pixels + (size_t)src->pitch * (size_t)dy) + dx;
                    c00 = *sp;
                    sp += 1;
                    c01 = *sp;
                    sp = (tColorRGBA *)((Uint8 *)sp + src->pitch);
                    c11 = *sp;
                    sp -= 1;
                    c10 = *sp;
                    if (flipx) {
                        cswap = c00;
                        c00 = c01;
                        c01 = cswap;
                        cswap = c10;
                        c10 = c11;
                        c11 = cswap;
                    }
                    if (flipy) {
                        cswap = c00;
                        c00 = c10;
                        c10 = cswap;
                        cswap = c01;
                        c01 = c11;
                        c11 = cswap;
                    }
                    /*
                     * Interpolate colors
                     */
                    ex = (int)(sdx & 0xffff);
                    ey = (int)(sdy & 0xffff);
                    t1 = ((((c01.r - c00.r) * ex) >> 16) + c00.r) & 0xff;
                    t2 = ((((c11.r - c10.r) * ex) >> 16) + c10.r) & 0xff;
                    pc->r = (Uint8)((((t2 - t1) * ey) >> 16) + t1);
                    t1 = ((((c01.g - c00.g) * ex) >> 16) + c00.g) & 0xff;
                    t2 = ((((c11.g - c10.g) * ex) >> 16) + c10.g) & 0xff;
                    pc->g = (Uint8)((((t2 - t1) * ey) >> 16) + t1);
                    t1 = ((((c01.b - c00.b) * ex) >> 16) + c00.b) & 0xff;
                    t2 = ((((c11.b - c10.b) * ex) >> 16) + c10.b) & 0xff;
                    pc->b = (Uint8)((((t2 - t1) * ey) >> 16) + t1);
                    t1 = ((((c01.a - c00.a) * ex) >> 16) + c00.a) & 0xff;
                    t2 = ((((c11.a - c10.a) * ex) >> 16) + c10.a) & 0xff;
                    pc->a = (Uint8)((((t2 - t1) * ey) >> 16) + t1);
                }
                sdx += icos64;
                sdy += isin64;
                pc++;
            }
            pc = (tColorRGBA *)((Uint8 *)pc + gap);
        }
    } else {
        int y;
        for (y = 0; y < dst->h; y++) {
            int x;
            double src_x = ((double)rect_dest->x + 0 + 0.5 - center->x);
            double src_y = ((double)rect_dest->y + y + 0.5 - center->y);
            Sint64 sdx = (Sint64)((icos * src_x - isin * src_y) + (double)cx - (double)fp_half);
            Sint64 sdy = (Sint64)((isin * src_x + icos * src_y) + (double)cy - (double)fp_half);
            for (x = 0; x < dst->w; x++) {
                Sint64 dx = (sdx >> 16);
                Sint64 dy = (sdy >> 16);
                if (dx >= 0 && dx < src->w && dy >= 0 && dy < src->h) {
                    if (flipx) {
                        dx = sw - dx;
                    }
                    if (flipy) {
                        dy = sh - dy;
                    }
                    *pc = *((tColorRGBA *)((Uint8 *)src->pixels + (size_t)src->pitch * (size_t)dy) + dx);
                }
                sdx += icos64;
                sdy += isin64;
                pc++;
            }
            pc = (tColorRGBA *)((Uint8 *)pc + gap);
        }
    }
}

/**

Rotates and zooms 8 bit palette/Y 'src' surface to 'dst' surface without smoothing.

Rotates and zooms 8 bit RGBA/ABGR 'src' surface to 'dst' surface based on the control
parameters by scanning the destination surface.
Assumes src and dst surfaces are of 8 bit depth.
Assumes dst surface was allocated with the correct dimensions.

\param src Source surface.
\param dst Destination surface.
\param isin Integer version of sine of angle.
\param icos Integer version of cosine of angle.
\param flipx Flag indicating horizontal mirroring should be applied.
\param flipy Flag indicating vertical mirroring should be applied.
\param rect_dest destination coordinates
\param center true center.
*/
static void transformSurfaceY(SDL_Surface *src, SDL_Surface *dst, int isin, int icos, int flipx, int flipy,
                              const SDL_Rect *rect_dest,
                              const SDL_FPoint *center)
{
    int sw, sh;
    Sint64 cx, cy;
    tColorY *pc;
    ptrdiff_t gap;
    const Sint64 fp_half = (1LL << 15);
    const Sint64 icos64 = (Sint64)icos;
    const Sint64 isin64 = (Sint64)isin;
    int y;

    /*
     * Variable setup
     */
    if (src->w <= 0 || src->h <= 0 || dst->w <= 0 || dst->h <= 0) {
        return;
    }
    sw = src->w - 1;
    sh = src->h - 1;
    pc = (tColorY *)dst->pixels;
    gap = (ptrdiff_t)dst->pitch - (ptrdiff_t)dst->w;
    {
        const double dcx = center->x * 65536.0;
        const double dcy = center->y * 65536.0;
        const double fp_limit = 4503599627370496.0;
        if (SDL_isnan(dcx) || SDL_isinf(dcx) || SDL_isnan(dcy) || SDL_isinf(dcy) || SDL_fabs(dcx) > fp_limit || SDL_fabs(dcy) > fp_limit) {
            return;
        }
        cx = (Sint64)dcx;
        cy = (Sint64)dcy;
    }

    /*
     * Iterate through destination surface (caller already filled dst with colorkey)
     */
    for (y = 0; y < dst->h; y++) {
        int x;
        double src_x = ((double)rect_dest->x + 0 + 0.5 - center->x);
        double src_y = ((double)rect_dest->y + y + 0.5 - center->y);
        Sint64 sdx = (Sint64)((icos * src_x - isin * src_y) + (double)cx - (double)fp_half);
        Sint64 sdy = (Sint64)((isin * src_x + icos * src_y) + (double)cy - (double)fp_half);
        for (x = 0; x < dst->w; x++) {
            Sint64 dx = (sdx >> 16);
            Sint64 dy = (sdy >> 16);
            if (dx >= 0 && dx < src->w && dy >= 0 && dy < src->h) {
                if (flipx) {
                    dx = sw - dx;
                }
                if (flipy) {
                    dy = sh - dy;
                }
                *pc = *((tColorY *)src->pixels + (size_t)src->pitch * (size_t)dy + dx);
            }
            sdx += icos64;
            sdy += isin64;
            pc++;
        }
        pc += gap;
    }
}

/**
Rotates and zooms a surface with different horizontal and vertival scaling factors and optional anti-aliasing.

Rotates a 32-bit or 8-bit 'src' surface to newly created 'dst' surface.
'angle' is the rotation in degrees, 'center' the rotation center. If 'smooth' is set
then the destination 32-bit surface is anti-aliased. 8-bit surfaces must have a colorkey. 32-bit
surfaces must have a 8888 layout with red, green, blue and alpha masks (any ordering goes).
The blend mode of the 'src' surface has some effects on generation of the 'dst' surface: The NONE
mode will set the BLEND mode on the 'dst' surface. The MOD mode either generates a white 'dst'
surface and sets the colorkey or fills the it with the colorkey before copying the pixels.
When using the NONE and MOD modes, color and alpha modulation must be applied before using this function.

\param src The surface to rotozoom.
\param angle The angle to rotate in degrees.
\param smooth Antialiasing flag; set to SMOOTHING_ON to enable.
\param flipx Set to 1 to flip the image horizontally
\param flipy Set to 1 to flip the image vertically
\param rect_dest The destination rect bounding box
\param cangle The angle cosine
\param sangle The angle sine
\param center The true coordinate of the center of rotation
\return The new rotated surface.

*/

SDL_Surface *SDLgfx_rotateSurface(SDL_Surface *src, double angle, int smooth, int flipx, int flipy,
                     const SDL_Rect *rect_dest, double cangle, double sangle, const SDL_FPoint *center)
{
    SDL_Surface *rz_dst;
    int is8bit, angle90;
    SDL_BlendMode blendmode;
    Uint32 colorkey = 0;
    bool colorKeyAvailable = false;
    double sangleinv, cangleinv;

    // Sanity check
    if (!SDL_SurfaceValid(src)) {
        SDL_InvalidParamError("src");
        return NULL;
    }

    if (SDL_SurfaceHasColorKey(src)) {
        if (SDL_GetSurfaceColorKey(src, &colorkey)) {
            colorKeyAvailable = true;
        }
    }
    // This function requires a 32-bit surface or 8-bit surface with a colorkey
    is8bit = (src->format == SDL_PIXELFORMAT_INDEX8) && colorKeyAvailable;
    if (!is8bit &&
        !(SDL_BITSPERPIXEL(src->format) == 32 && SDL_PIXELLAYOUT(src->format) == SDL_PACKEDLAYOUT_8888)) {
        SDL_SetError("Unsupported surface format for rotation");
        return NULL;
    }

    // Calculate target factors from sine/cosine and zoom
    sangleinv = sangle * 65536.0;
    cangleinv = cangle * 65536.0;

    // Alloc space to completely contain the rotated surface
    if (!rect_dest || rect_dest->w < 0 || rect_dest->h < 0 || rect_dest->h > SDL_MAX_SINT32 - GUARD_ROWS ||
        !center || SDL_isnanf(center->x) || SDL_isinff(center->x) || SDL_isnanf(center->y) || SDL_isinff(center->y) ||
        SDL_isnan(angle) || SDL_isinf(angle) ||
        SDL_isnan(sangle) || SDL_isinf(sangle) || SDL_isnan(cangle) || SDL_isinf(cangle)) {
        SDL_InvalidParamError("rect_dest");
        return NULL;
    }

    /* check if the rotation is a multiple of 90 degrees so we can take a fast path and also somewhat reduce
     * the off-by-one problem in transformSurfaceRGBA that expresses itself when the rotation is near
     * multiples of 90 degrees.
     */
    angle = SDL_fmod(angle, 360.0);
    angle90 = (int)(angle / 90);
    if (angle90 == angle / 90) {
        angle90 %= 4;
        if (angle90 < 0) {
            angle90 += 4; // 0:0 deg, 1:90 deg, 2:180 deg, 3:270 deg
        }
    } else {
        angle90 = -1;
    }

    SDL_GetSurfaceBlendMode(src, &blendmode);

    // Avoid redundant full-buffer zeroing when every destination pixel will be overwritten or explicitly filled
    const bool will_overwrite_all = (angle90 >= 0 &&
        ((angle90 & 1) ? (rect_dest->w == src->h && rect_dest->h == src->w)
                       : (rect_dest->w == src->w && rect_dest->h == src->h)));
    const bool will_fill_bg = colorKeyAvailable || (blendmode == SDL_BLENDMODE_MOD);
    const bool need_zeroed = !(will_overwrite_all || will_fill_bg);

    rz_dst = need_zeroed
        ? SDL_CreateSurfaceZeroed(rect_dest->w, rect_dest->h + GUARD_ROWS, src->format)
        : SDL_CreateSurfaceUninitialized(rect_dest->w, rect_dest->h + GUARD_ROWS, src->format);
    if (is8bit && rz_dst) {
        SDL_SetSurfacePalette(rz_dst, src->palette);
    }

    // Check target
    if (!rz_dst) {
        return NULL;
    }

    // Adjust for guard rows
    rz_dst->h = rect_dest->h;
    SDL_SetSurfaceClipRect(rz_dst, NULL);

    SDL_SetSurfaceColorspace(rz_dst, src->colorspace);

    if (colorKeyAvailable) {
        // If available, the colorkey will be used to discard the pixels that are outside of the rotated area.
        SDL_SetSurfaceColorKey(rz_dst, true, colorkey);
        if (!will_overwrite_all) {
            SDL_FillSurfaceRect(rz_dst, NULL, colorkey);
        }
    } else if (blendmode == SDL_BLENDMODE_NONE) {
        blendmode = SDL_BLENDMODE_BLEND;
    } else if (blendmode == SDL_BLENDMODE_MOD) {
        /* Without a colorkey, the target texture has to be white for the MOD blend mode so
         * that the pixels outside the rotated area don't affect the destination surface.
         * For the MUL blend mode they are transparent black, white pixels aren't a no-op there.
         */
        colorkey = SDL_MapSurfaceRGBA(rz_dst, 255, 255, 255, 0);
        if (!will_overwrite_all) {
            SDL_FillSurfaceRect(rz_dst, NULL, colorkey);
        }
        /* Setting a white colorkey for the destination surface makes the final blit discard
         * all pixels outside of the rotated area. This doesn't interfere with anything because
         * white pixels are already a no-op and the MOD blend mode does not interact with alpha.
         */
        SDL_SetSurfaceColorKey(rz_dst, true, colorkey);
    }

    SDL_SetSurfaceBlendMode(rz_dst, blendmode);

    // Lock source surface
    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            SDL_DestroySurface(rz_dst);
            return NULL;
        }
    }

    if (is8bit) {
        // Call the 8-bit transformation routine to do the rotation
        if (angle90 >= 0) {
            transformSurfaceY90(src, rz_dst, angle90, flipx, flipy);
        } else {
            transformSurfaceY(src, rz_dst, (int)sangleinv, (int)cangleinv,
                              flipx, flipy, rect_dest, center);
        }
    } else {
        // Call the 32-bit transformation routine to do the rotation
        if (angle90 >= 0) {
            transformSurfaceRGBA90(src, rz_dst, angle90, flipx, flipy);
        } else {
            transformSurfaceRGBA(src, rz_dst, (int)sangleinv, (int)cangleinv,
                                 flipx, flipy, smooth, rect_dest, center);
        }
    }

    // Unlock source surface
    if (SDL_MUSTLOCK(src)) {
        SDL_UnlockSurface(src);
    }

    // Return rotated surface
    return rz_dst;
}

