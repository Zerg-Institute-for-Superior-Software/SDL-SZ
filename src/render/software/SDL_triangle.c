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

#ifdef SDL_VIDEO_RENDER_SW

#include "SDL_triangle.h"

#include "../../video/SDL_pixels_c.h"
#include "../../video/SDL_surface_c.h"

/* fixed points bits precision
 * Set to 1, so that it can start rendering with middle of a pixel precision.
 * It doesn't need to be increased.
 * But, if increased too much, it overflows (srcx, srcy) coordinates used for filling with texture.
 * (which could be turned to int64).
 */
#define FP_BITS 1

/* Positions are limited to this number of pixels, so that the differences of two fixed point positions fit into 32 bits,
 * and the products of two differences fit into 64 bits.
 */
#define MAX_POSITION ((1 << (30 - FP_BITS)) - 32)

#define COLOR_EQ(c1, c2) ((c1).r == (c2).r && (c1).g == (c2).g && (c1).b == (c2).b && (c1).a == (c2).a)

static void SDL_BlitTriangle_Slow(SDL_BlitInfo *info,
                                  Sint64 s2_x_area, Sint64 s2_y_area, SDL_Rect dstrect, Sint64 area, int weight_shift, int bias_w0, int bias_w1, int bias_w2,
                                  Sint64 d2d1_y, Sint64 d1d2_x, Sint64 d0d2_y, Sint64 d2d0_x, Sint64 d1d0_y, Sint64 d0d1_x,
                                  int s2s0_x, int s2s1_x, int s2s0_y, int s2s1_y, Sint64 w0_row, Sint64 w1_row, Sint64 w2_row,
                                  SDL_Color c0, SDL_Color c1, SDL_Color c2, bool is_uniform,
                                  SDL_TextureAddressMode texture_address_mode_u,
                                  SDL_TextureAddressMode texture_address_mode_v);

#if 0
bool SDL_BlitTriangle(SDL_Surface *src, const SDL_Point srcpoints[3], SDL_Surface *dst, const SDL_Point dstpoints[3])
{
    int i;
    SDL_Point points[6];

    if (src == NULL || dst == NULL) {
        return false;
    }

    for (i = 0; i < 3; i++) {
        if (srcpoints[i].x < 0 || srcpoints[i].y < 0 || srcpoints[i].x >= src->w || srcpoints[i].y >= src->h) {
            return SDL_SetError("Values of 'srcpoints' out of bounds");
        }
    }

    points[0] = srcpoints[0];
    points[1] = dstpoints[0];
    points[2] = srcpoints[1];
    points[3] = dstpoints[1];
    points[4] = srcpoints[2];
    points[5] = dstpoints[2];
    for (i = 0; i < 3; i++) {
        trianglepoint_2_fixedpoint(&points[2 * i + 1], 0, 0);
    }
    return SDL_SW_BlitTriangle(src, dst, points);
}

bool SDL_FillTriangle(SDL_Surface *dst, const SDL_Point points[3], Uint32 color)
{
    int i;
    SDL_Point points_tmp[3];
    if (dst == NULL) {
        return false;
    }
    for (i = 0; i < 3; i++) {
        points_tmp[i] = points[i];
        trianglepoint_2_fixedpoint(&points_tmp[i], 0, 0);
    }
    return SDL_SW_FillTriangle(dst, points_tmp, SDL_BLENDMODE_NONE, color);
}
#endif

// cross product AB x AC
static Sint64 cross_product(const SDL_Point *a, const SDL_Point *b, int c_x, int c_y)
{
    return ((Sint64)(b->x - a->x)) * ((Sint64)(c_y - a->y)) - ((Sint64)(b->y - a->y)) * ((Sint64)(c_x - a->x));
}

// check for top left rules
static bool is_top_left(const SDL_Point *a, const SDL_Point *b, int is_clockwise)
{
    if (is_clockwise) {
        if (a->y == b->y && a->x < b->x) {
            return true;
        }
        if (b->y < a->y) {
            return true;
        }
    } else {
        if (a->y == b->y && b->x < a->x) {
            return true;
        }
        if (a->y < b->y) {
            return true;
        }
    }
    return false;
}

// x = (y << FP_BITS)
// prevent runtime error: left shift of negative value
#define PRECOMP(x, y)               \
        val = y;                    \
        if (val >= 0) {             \
            x = val << FP_BITS;     \
        } else {                    \
            val *= -1;              \
            x = val << FP_BITS;     \
            x *= -1;                \
        }

static int position_2_fixedpoint(int pos, int offset)
{
    int val = (int)SDL_clamp((Sint64)pos + offset, -MAX_POSITION, MAX_POSITION);
    int result;
    PRECOMP(result, val);
    return result;
}

void trianglepoint_2_fixedpoint(SDL_Point *a, int offset_x, int offset_y)
{
    a->x = position_2_fixedpoint(a->x, offset_x);
    a->y = position_2_fixedpoint(a->y, offset_y);
}

// bounding rect of three points (in fixed point) inside of a clip rect, returns false if it's empty
static bool bounding_rect_fixedpoint(const SDL_Point *a, const SDL_Point *b, const SDL_Point *c, const SDL_Rect *clip, SDL_Rect *r)
{
    // points are in fixed point, shift back
    int min_x = SDL_min(a->x, SDL_min(b->x, c->x)) >> FP_BITS;
    int max_x = SDL_max(a->x, SDL_max(b->x, c->x)) >> FP_BITS;
    int min_y = SDL_min(a->y, SDL_min(b->y, c->y)) >> FP_BITS;
    int max_y = SDL_max(a->y, SDL_max(b->y, c->y)) >> FP_BITS;

    min_x = SDL_max(min_x, clip->x);
    max_x = SDL_min(max_x, clip->x + clip->w);
    min_y = SDL_max(min_y, clip->y);
    max_y = SDL_min(max_y, clip->y + clip->h);
    if (min_x >= max_x || min_y >= max_y) {
        return false;
    }

    r->x = min_x;
    r->y = min_y;
    r->w = max_x - min_x;
    r->h = max_y - min_y;
    return true;
}

/* The weights are multiplied by values of up to 'range', and the sum of these products has to fit into 64 bits.
 * Returns how many bits of the weights have to be dropped for that, which is 0 unless the triangle is huge.
 */
static int get_weight_shift(Sint64 area, Sint64 range)
{
    int shift = 0;
    while ((area >> shift) > SDL_MAX_SINT64 / 2 / range) {
        ++shift;
    }
    return shift;
}

// The texel at a position that is multiplied with the area, positions can be negative
static SDL_INLINE int get_texel(Sint64 pos, Sint64 area)
{
    return (int)((pos >= 0) ? (pos / area) : -((area - 1 - pos) / area));
}

/* Triangle rendering, using Barycentric coordinates (w0, w1, w2)
 *
 * The cross product isn't computed from scratch at each iteration,
 * but optimized using constant step increments
 *
 */

/* Exact analytical per-scanline horizontal span [x_start, x_end] clipping for
 * the 3 linear edge functions (w0 + bias_w0 + x * d2d1_y >= 0, etc.). */
SDL_FORCE_INLINE bool compute_triangle_span(
    Sint64 w0, Sint64 dw0, Sint64 w1, Sint64 dw1, Sint64 w2, Sint64 dw2,
    int max_w, int *out_start, int *out_end)
{
    Sint64 xs = 0;
    Sint64 xe = (Sint64)max_w - 1;

    if (dw0 == 0) {
        if (w0 < 0) { return false; }
    } else if (dw0 > 0) {
        if (w0 < 0) {
            const Sint64 mx = (-w0 + dw0 - 1) / dw0;
            if (mx > xs) { xs = mx; }
        }
    } else {
        if (w0 < 0) { return false; }
        const Sint64 mx = w0 / (-dw0);
        if (mx < xe) { xe = mx; }
    }

    if (dw1 == 0) {
        if (w1 < 0) { return false; }
    } else if (dw1 > 0) {
        if (w1 < 0) {
            const Sint64 mx = (-w1 + dw1 - 1) / dw1;
            if (mx > xs) { xs = mx; }
        }
    } else {
        if (w1 < 0) { return false; }
        const Sint64 mx = w1 / (-dw1);
        if (mx < xe) { xe = mx; }
    }

    if (dw2 == 0) {
        if (w2 < 0) { return false; }
    } else if (dw2 > 0) {
        if (w2 < 0) {
            const Sint64 mx = (-w2 + dw2 - 1) / dw2;
            if (mx > xs) { xs = mx; }
        }
    } else {
        if (w2 < 0) { return false; }
        const Sint64 mx = w2 / (-dw2);
        if (mx < xe) { xe = mx; }
    }

    if (xs > xe) {
        return false;
    }
    *out_start = (int)xs;
    *out_end = (int)xe;
    return true;
}

SDL_FORCE_INLINE Uint32 tri_div255_u32(Uint32 v)
{
    return (v + 1u + ((v + 1u) >> 8)) >> 8;
}

SDL_FORCE_INLINE Uint32 tri_div255_wide(Uint32 v)
{
    return (Uint32)(((Uint64)v * 0x80808081ULL) >> 39);
}

// Solid spans need no interpolation weights, and texture-only spans use just w0 and w1.
#define TRIANGLE_BEGIN_LOOP                                                                            \
    {                                                                                                  \
        int y;                                                                                         \
        for (y = 0; y < dstrect.h; y++) {                                                              \
            int x_start, x_end;                                                                        \
            if (compute_triangle_span(w0_row + bias_w0, d2d1_y,                                        \
                                      w1_row + bias_w1, d0d2_y,                                        \
                                      w2_row + bias_w2, d1d0_y,                                        \
                                      dstrect.w, &x_start, &x_end)) {                                  \
                Sint64 w0 SDL_UNUSED = w0_row + (Sint64)x_start * d2d1_y;                              \
                Sint64 w1 SDL_UNUSED = w1_row + (Sint64)x_start * d0d2_y;                              \
                Sint64 w2 SDL_UNUSED = w2_row + (Sint64)x_start * d1d0_y;                              \
                Uint8 *dptr = (Uint8 *)dst_ptr + (ptrdiff_t)x_start * dstbpp;                          \
                for (int x = x_start; x <= x_end;                                                      \
                     ++x, w0 += d2d1_y, w1 += d0d2_y, w2 += d1d0_y, dptr += dstbpp) {                  \
                    {

// Use 64 bits precision to prevent overflow when interpolating color / texture with wide triangles
#define TRIANGLE_GET_TEXTCOORD                                                                             \
    int srcx = get_texel((w0 >> weight_shift) * s2s0_x + (w1 >> weight_shift) * s2s1_x + s2_x_area, area); \
    int srcy = get_texel((w0 >> weight_shift) * s2s0_y + (w1 >> weight_shift) * s2s1_y + s2_y_area, area); \
    if (texture_address_mode_u == SDL_TEXTURE_ADDRESS_WRAP) {                                              \
        srcx %= src_surface->w;                                                                            \
        if (srcx < 0) {                                                                                    \
            srcx += src_surface->w;                                                                        \
        }                                                                                                  \
    } else {                                                                                               \
        if (srcx < 0) {                                                                                    \
            srcx = 0;                                                                                      \
        } else if (srcx >= src_surface->w) {                                                               \
            srcx = src_surface->w - 1;                                                                     \
        }                                                                                                  \
    }                                                                                                      \
    if (texture_address_mode_v == SDL_TEXTURE_ADDRESS_WRAP) {                                              \
        srcy %= src_surface->h;                                                                            \
        if (srcy < 0) {                                                                                    \
            srcy += src_surface->h;                                                                        \
        }                                                                                                  \
    } else {                                                                                               \
        if (srcy < 0) {                                                                                    \
            srcy = 0;                                                                                      \
        } else if (srcy >= src_surface->h) {                                                               \
            srcy = src_surface->h - 1;                                                                     \
        }                                                                                                  \
    }

#define TRIANGLE_GET_MAPPED_COLOR                                                                                        \
    Uint8 r = (Uint8)(((w0 >> weight_shift) * c0.r + (w1 >> weight_shift) * c1.r + (w2 >> weight_shift) * c2.r) / area); \
    Uint8 g = (Uint8)(((w0 >> weight_shift) * c0.g + (w1 >> weight_shift) * c1.g + (w2 >> weight_shift) * c2.g) / area); \
    Uint8 b = (Uint8)(((w0 >> weight_shift) * c0.b + (w1 >> weight_shift) * c1.b + (w2 >> weight_shift) * c2.b) / area); \
    Uint8 a = (Uint8)(((w0 >> weight_shift) * c0.a + (w1 >> weight_shift) * c1.a + (w2 >> weight_shift) * c2.a) / area); \
    Uint32 color = SDL_MapRGBA(format, palette, r, g, b, a);

#define TRIANGLE_GET_COLOR                                                                                           \
    int r = (int)(((w0 >> weight_shift) * c0.r + (w1 >> weight_shift) * c1.r + (w2 >> weight_shift) * c2.r) / area); \
    int g = (int)(((w0 >> weight_shift) * c0.g + (w1 >> weight_shift) * c1.g + (w2 >> weight_shift) * c2.g) / area); \
    int b = (int)(((w0 >> weight_shift) * c0.b + (w1 >> weight_shift) * c1.b + (w2 >> weight_shift) * c2.b) / area); \
    int a = (int)(((w0 >> weight_shift) * c0.a + (w1 >> weight_shift) * c1.a + (w2 >> weight_shift) * c2.a) / area);

#define TRIANGLE_END_LOOP \
                    }     \
                }         \
            }             \
            /* y += 1 */  \
            w0_row += d1d2_x; \
            w1_row += d2d0_x; \
            w2_row += d0d1_x; \
            dst_ptr += dst_pitch; \
        }                 \
    }

bool SDL_SW_FillTriangle(SDL_Surface *dst, SDL_Point *d0, SDL_Point *d1, SDL_Point *d2, SDL_BlendMode blend, SDL_Color c0, SDL_Color c1, SDL_Color c2)
{
    bool result = true;
    int dst_locked = 0;

    SDL_Rect clip_rect, dstrect;

    int dstbpp;
    Uint8 *dst_ptr;
    int dst_pitch;

    Sint64 area;
    int is_clockwise;
    int weight_shift;

    Sint64 d2d1_y, d1d2_x, d0d2_y, d2d0_x, d1d0_y, d0d1_x;
    Sint64 w0_row, w1_row, w2_row;
    int bias_w0, bias_w1, bias_w2;

    bool is_uniform;

    SDL_Surface *tmp = NULL;

    if (!SDL_SurfaceValid(dst)) {
        return false;
    }

    area = cross_product(d0, d1, d2->x, d2->y);

    is_uniform = COLOR_EQ(c0, c1) && COLOR_EQ(c1, c2);

    // Flat triangle
    if (area == 0) {
        return true;
    }

    // Lock the destination, if needed
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            result = false;
            goto end;
        } else {
            dst_locked = 1;
        }
    }

    // The clip rect is always inside of the surface
    SDL_GetSurfaceClipRect(dst, &clip_rect);
    if (!bounding_rect_fixedpoint(d0, d1, d2, &clip_rect, &dstrect)) {
        goto end;
    }

    if (blend != SDL_BLENDMODE_NONE) {
        SDL_PixelFormat format = dst->format;

        // need a format that can store 8-bit alpha while matching dst channel order
        if (dst->fmt->Abits < 8) {
            format = SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(dst->format));
        }

        // Use an intermediate surface
        tmp = SDL_CreateSurfaceZeroed(dstrect.w, dstrect.h, format);
        if (!tmp) {
            result = false;
            goto end;
        }

        // The colors are already in the colorspace of the destination
        SDL_SetSurfaceColorspace(tmp, SDL_GetSurfaceColorspace(dst));

        if (blend == SDL_BLENDMODE_MOD) {
            Uint32 c = SDL_MapSurfaceRGBA(tmp, 255, 255, 255, 255);
            SDL_FillSurfaceRect(tmp, NULL, c);
        }

        SDL_SetSurfaceBlendMode(tmp, blend);

        dstbpp = tmp->fmt->bytes_per_pixel;
        dst_ptr = (Uint8 *)tmp->pixels;
        dst_pitch = tmp->pitch;

    } else {
        // Write directly to destination surface
        dstbpp = dst->fmt->bytes_per_pixel;
        dst_ptr = (Uint8 *)dst->pixels + dstrect.x * dstbpp + dstrect.y * dst->pitch;
        dst_pitch = dst->pitch;
    }

    is_clockwise = area > 0;
    if (area < 0) {
        area = -area;
    }

    {
        Sint64 val;
        PRECOMP(d2d1_y, d1->y - d2->y);
        PRECOMP(d0d2_y, d2->y - d0->y);
        PRECOMP(d1d0_y, d0->y - d1->y);
        PRECOMP(d1d2_x, d2->x - d1->x);
        PRECOMP(d2d0_x, d0->x - d2->x);
        PRECOMP(d0d1_x, d1->x - d0->x);
    }

    // Starting point for rendering, at the middle of a pixel
    {
        SDL_Point p;
        p.x = dstrect.x;
        p.y = dstrect.y;
        trianglepoint_2_fixedpoint(&p, 0, 0);
        p.x += (1 << FP_BITS) / 2;
        p.y += (1 << FP_BITS) / 2;
        w0_row = cross_product(d1, d2, p.x, p.y);
        w1_row = cross_product(d2, d0, p.x, p.y);
        w2_row = cross_product(d0, d1, p.x, p.y);
    }

    // Handle anti-clockwise triangles
    if (!is_clockwise) {
        d2d1_y *= -1;
        d0d2_y *= -1;
        d1d0_y *= -1;
        d1d2_x *= -1;
        d2d0_x *= -1;
        d0d1_x *= -1;
        w0_row *= -1;
        w1_row *= -1;
        w2_row *= -1;
    }

    // Add a bias to respect top-left rasterization rule
    bias_w0 = (is_top_left(d1, d2, is_clockwise) ? 0 : -1);
    bias_w1 = (is_top_left(d2, d0, is_clockwise) ? 0 : -1);
    bias_w2 = (is_top_left(d0, d1, is_clockwise) ? 0 : -1);

    if (is_uniform) {
        Uint32 color;
        if (tmp) {
            color = SDL_MapSurfaceRGBA(tmp, c0.r, c0.g, c0.b, c0.a);
        } else {
            color = SDL_MapSurfaceRGBA(dst, c0.r, c0.g, c0.b, c0.a);
        }

        if (dstbpp == 4) {
            for (int y = 0; y < dstrect.h; ++y) {
                int x_start, x_end;
                if (compute_triangle_span(w0_row + bias_w0, d2d1_y,
                                          w1_row + bias_w1, d0d2_y,
                                          w2_row + bias_w2, d1d0_y,
                                          dstrect.w, &x_start, &x_end)) {
                    SDL_memset4(dst_ptr + (ptrdiff_t)x_start * 4, color, (size_t)(x_end - x_start + 1));
                }
                w0_row += d1d2_x;
                w1_row += d2d0_x;
                w2_row += d0d1_x;
                dst_ptr += dst_pitch;
            }
        } else if (dstbpp == 3) {
            TRIANGLE_BEGIN_LOOP
            {
                Uint8 *s = (Uint8 *)&color;
                dptr[0] = s[0];
                dptr[1] = s[1];
                dptr[2] = s[2];
            }
            TRIANGLE_END_LOOP
        } else if (dstbpp == 2) {
            for (int y = 0; y < dstrect.h; ++y) {
                int x_start, x_end;
                if (compute_triangle_span(w0_row + bias_w0, d2d1_y,
                                          w1_row + bias_w1, d0d2_y,
                                          w2_row + bias_w2, d1d0_y,
                                          dstrect.w, &x_start, &x_end)) {
                    SDL_memset2(dst_ptr + (ptrdiff_t)x_start * 2, (Uint16)color, (size_t)(x_end - x_start + 1));
                }
                w0_row += d1d2_x;
                w1_row += d2d0_x;
                w2_row += d0d1_x;
                dst_ptr += dst_pitch;
            }
        } else if (dstbpp == 1) {
            for (int y = 0; y < dstrect.h; ++y) {
                int x_start, x_end;
                if (compute_triangle_span(w0_row + bias_w0, d2d1_y,
                                          w1_row + bias_w1, d0d2_y,
                                          w2_row + bias_w2, d1d0_y,
                                          dstrect.w, &x_start, &x_end)) {
                    SDL_memset(dst_ptr + x_start, (Uint8)color, (size_t)(x_end - x_start + 1));
                }
                w0_row += d1d2_x;
                w1_row += d2d0_x;
                w2_row += d0d1_x;
                dst_ptr += dst_pitch;
            }
        }
    } else {
        const SDL_PixelFormatDetails *format;
        SDL_Palette *palette;

        weight_shift = get_weight_shift(area, 255);
        area >>= weight_shift;

        if (tmp) {
            format = tmp->fmt;
            palette = tmp->palette;
        } else {
            format = dst->fmt;
            palette = dst->palette;
        }
        if (dstbpp == 4) {
            TRIANGLE_BEGIN_LOOP
            {
                TRIANGLE_GET_MAPPED_COLOR
                *(Uint32 *)dptr = color;
            }
            TRIANGLE_END_LOOP
        } else if (dstbpp == 3) {
            TRIANGLE_BEGIN_LOOP
            {
                TRIANGLE_GET_MAPPED_COLOR
                Uint8 *s = (Uint8 *)&color;
                dptr[0] = s[0];
                dptr[1] = s[1];
                dptr[2] = s[2];
            }
            TRIANGLE_END_LOOP
        } else if (dstbpp == 2) {
            TRIANGLE_BEGIN_LOOP
            {
                TRIANGLE_GET_MAPPED_COLOR
                *(Uint16 *)dptr = (Uint16)color;
            }
            TRIANGLE_END_LOOP
        } else if (dstbpp == 1) {
            TRIANGLE_BEGIN_LOOP
            {
                TRIANGLE_GET_MAPPED_COLOR
                *dptr = (Uint8)color;
            }
            TRIANGLE_END_LOOP
        }
    }

    if (tmp) {
        SDL_BlitSurface(tmp, NULL, dst, &dstrect);
        SDL_DestroySurface(tmp);
    }

end:
    if (dst_locked) {
        SDL_UnlockSurface(dst);
    }

    return result;
}

bool SDL_SW_BlitTriangle(
    SDL_Surface *src,
    SDL_Point *s0, SDL_Point *s1, SDL_Point *s2,
    SDL_Surface *dst,
    SDL_Point *d0, SDL_Point *d1, SDL_Point *d2,
    SDL_Color c0, SDL_Color c1, SDL_Color c2,
    SDL_TextureAddressMode texture_address_mode_u,
    SDL_TextureAddressMode texture_address_mode_v)
{
    bool result = true;
    SDL_Surface *src_surface = src;
    int src_locked = 0;
    int dst_locked = 0;

    SDL_BlendMode blend;

    SDL_Rect clip_rect, dstrect;

    Sint64 s2_x_area, s2_y_area;

    int dstbpp;
    Uint8 *dst_ptr;
    int dst_pitch;

    const int *src_ptr;
    int src_pitch;

    Sint64 area;
    int is_clockwise;
    int min_s, max_s, weight_shift;

    Sint64 d2d1_y, d1d2_x, d0d2_y, d2d0_x, d1d0_y, d0d1_x;
    int s2s0_x, s2s1_x, s2s0_y, s2s1_y;

    Sint64 w0_row, w1_row, w2_row;
    int bias_w0, bias_w1, bias_w2;

    bool is_uniform;

    bool has_modulation;

    CHECK_PARAM(!SDL_SurfaceValid(src)) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst)) {
        return SDL_InvalidParamError("dst");
    }

    area = cross_product(d0, d1, d2->x, d2->y);

    // Flat triangle
    if (area == 0) {
        return true;
    }

    // Lock the destination, if needed
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            result = false;
            goto end;
        } else {
            dst_locked = 1;
        }
    }

    // Lock the source, if needed
    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            result = false;
            goto end;
        } else {
            src_locked = 1;
        }
    }

    is_uniform = COLOR_EQ(c0, c1) && COLOR_EQ(c1, c2);

    // The clip rect is always inside of the surface
    SDL_GetSurfaceClipRect(dst, &clip_rect);
    if (!bounding_rect_fixedpoint(d0, d1, d2, &clip_rect, &dstrect)) {
        goto end;
    }

    SDL_GetSurfaceBlendMode(src, &blend);

    if (is_uniform) {
        // SDL_GetSurfaceColorMod(src, &r, &g, &b);
        has_modulation = c0.r != 255 || c0.g != 255 || c0.b != 255 || c0.a != 255;
    } else {
        has_modulation = true;
    }

    // Set destination pointer
    dstbpp = dst->fmt->bytes_per_pixel;
    dst_ptr = (Uint8 *)dst->pixels + dstrect.x * dstbpp + dstrect.y * dst->pitch;
    dst_pitch = dst->pitch;

    // Set source pointer
    src_ptr = (const int *)src->pixels;
    src_pitch = src->pitch;

    is_clockwise = area > 0;
    if (area < 0) {
        area = -area;
    }

    {
        Sint64 val;
        PRECOMP(d2d1_y, d1->y - d2->y);
        PRECOMP(d0d2_y, d2->y - d0->y);
        PRECOMP(d1d0_y, d0->y - d1->y);
        PRECOMP(d1d2_x, d2->x - d1->x);
        PRECOMP(d2d0_x, d0->x - d2->x);
        PRECOMP(d0d1_x, d1->x - d0->x);
    }

    s2s0_x = (Sint64)s0->x - (Sint64)s2->x;
    s2s1_x = (Sint64)s1->x - (Sint64)s2->x;
    s2s0_y = (Sint64)s0->y - (Sint64)s2->y;
    s2s1_y = (Sint64)s1->y - (Sint64)s2->y;

    // Starting point for rendering, at the middle of a pixel
    {
        SDL_Point p;
        p.x = dstrect.x;
        p.y = dstrect.y;
        trianglepoint_2_fixedpoint(&p, 0, 0);
        p.x += (1 << FP_BITS) / 2;
        p.y += (1 << FP_BITS) / 2;
        w0_row = cross_product(d1, d2, p.x, p.y);
        w1_row = cross_product(d2, d0, p.x, p.y);
        w2_row = cross_product(d0, d1, p.x, p.y);
    }

    // Handle anti-clockwise triangles
    if (!is_clockwise) {
        d2d1_y *= -1;
        d0d2_y *= -1;
        d1d0_y *= -1;
        d1d2_x *= -1;
        d2d0_x *= -1;
        d0d1_x *= -1;
        w0_row *= -1;
        w1_row *= -1;
        w2_row *= -1;
    }

    // Add a bias to respect top-left rasterization rule
    bias_w0 = (is_top_left(d1, d2, is_clockwise) ? 0 : -1);
    bias_w1 = (is_top_left(d2, d0, is_clockwise) ? 0 : -1);
    bias_w2 = (is_top_left(d0, d1, is_clockwise) ? 0 : -1);

    // Range of the texture coordinates and colors, and of the differences between them
    min_s = SDL_min(SDL_min(s0->x, s0->y), SDL_min(SDL_min(s1->x, s1->y), SDL_min(s2->x, s2->y)));
    max_s = SDL_max(SDL_max(s0->x, s0->y), SDL_max(SDL_max(s1->x, s1->y), SDL_max(s2->x, s2->y)));
    weight_shift = get_weight_shift(area, (Sint64)SDL_max(max_s, 255) - SDL_min(min_s, 0));
    area >>= weight_shift;

    /* precompute constant 's2->x * area' used in TRIANGLE_GET_TEXTCOORD */
    s2_x_area = s2->x * area;
    s2_y_area = s2->y * area;

    if (blend != SDL_BLENDMODE_NONE || src->format != dst->format || has_modulation || !is_uniform ||
        (src->palette && dst->palette && !SDL_IsSamePalette(src->palette, dst->palette))) {
        // Use SDL_BlitTriangle_Slow

        SDL_BlitInfo *info = &src->map.info;
        SDL_BlitInfo tmp_info;

        SDL_zero(tmp_info);

        tmp_info.src_fmt = src->fmt;
        tmp_info.dst_fmt = dst->fmt;
        tmp_info.flags = info->flags;
        /*
        tmp_info.r = info->r;
        tmp_info.g = info->g;
        tmp_info.b = info->b;
        tmp_info.a = info->a;
        */
        tmp_info.r = c0.r;
        tmp_info.g = c0.g;
        tmp_info.b = c0.b;
        tmp_info.a = c0.a;

        tmp_info.flags &= ~(SDL_COPY_MODULATE_COLOR | SDL_COPY_MODULATE_ALPHA);

        if (c0.r != 255 || c1.r != 255 || c2.r != 255 ||
            c0.g != 255 || c1.g != 255 || c2.g != 255 ||
            c0.b != 255 || c1.b != 255 || c2.b != 255) {
            tmp_info.flags |= SDL_COPY_MODULATE_COLOR;
        }

        if (c0.a != 255 || c1.a != 255 || c2.a != 255) {
            tmp_info.flags |= SDL_COPY_MODULATE_ALPHA;
        }

        tmp_info.colorkey = info->colorkey;

        // src
        tmp_info.src_surface = src_surface;
        tmp_info.src = (Uint8 *)src_ptr;
        tmp_info.src_pitch = src_pitch;

        // dst
        tmp_info.dst = dst_ptr;
        tmp_info.dst_pitch = dst_pitch;
        tmp_info.dst_pal = dst->palette;
        if (SDL_ISPIXELFORMAT_INDEXED(dst->format)) {
            tmp_info.palette_map = SDL_CreateHashTable(0, false, SDL_HashID, SDL_KeyMatchID, NULL, NULL);
        }

        SDL_BlitTriangle_Slow(&tmp_info, s2_x_area, s2_y_area, dstrect, area, weight_shift, bias_w0, bias_w1, bias_w2,
                              d2d1_y, d1d2_x, d0d2_y, d2d0_x, d1d0_y, d0d1_x,
                              s2s0_x, s2s1_x, s2s0_y, s2s1_y, w0_row, w1_row, w2_row,
                              c0, c1, c2, is_uniform, texture_address_mode_u, texture_address_mode_v);

        SDL_DestroyHashTable(tmp_info.palette_map);
        goto end;
    }

    if (dstbpp == 4) {
        TRIANGLE_BEGIN_LOOP
        {
            TRIANGLE_GET_TEXTCOORD
            Uint32 *sptr = (Uint32 *)((Uint8 *)src_ptr + srcy * src_pitch);
            *(Uint32 *)dptr = sptr[srcx];
        }
        TRIANGLE_END_LOOP
    } else if (dstbpp == 3) {
        TRIANGLE_BEGIN_LOOP
        {
            TRIANGLE_GET_TEXTCOORD
            Uint8 *sptr = (Uint8 *)src_ptr + srcy * src_pitch;
            dptr[0] = sptr[3 * srcx];
            dptr[1] = sptr[3 * srcx + 1];
            dptr[2] = sptr[3 * srcx + 2];
        }
        TRIANGLE_END_LOOP
    } else if (dstbpp == 2) {
        TRIANGLE_BEGIN_LOOP
        {
            TRIANGLE_GET_TEXTCOORD
            Uint16 *sptr = (Uint16 *)((Uint8 *)src_ptr + srcy * src_pitch);
            *(Uint16 *)dptr = sptr[srcx];
        }
        TRIANGLE_END_LOOP
    } else if (dstbpp == 1) {
        TRIANGLE_BEGIN_LOOP
        {
            TRIANGLE_GET_TEXTCOORD
            Uint8 *sptr = (Uint8 *)src_ptr + srcy * src_pitch;
            *dptr = sptr[srcx];
        }
        TRIANGLE_END_LOOP
    }

end:
    if (dst_locked) {
        SDL_UnlockSurface(dst);
    }
    if (src_locked) {
        SDL_UnlockSurface(src);
    }

    return result;
}

#define FORMAT_ALPHA                0
#define FORMAT_NO_ALPHA             -1
#define FORMAT_INDEX8               -2
#define FORMAT_ARGB2101010          1
#define FORMAT_ABGR2101010          2
#define FORMAT_INDEXED(format)      format == FORMAT_INDEX8
#define FORMAT_HAS_ALPHA(format)    format == 0
#define FORMAT_HAS_NO_ALPHA(format) format < 0
static int detect_format(const SDL_PixelFormatDetails *pf)
{
    if (SDL_ISPIXELFORMAT_INDEXED(pf->format)) {
        return FORMAT_INDEX8;
    } else if (pf->format == SDL_PIXELFORMAT_XRGB2101010 || pf->format == SDL_PIXELFORMAT_ARGB2101010) {
        return FORMAT_ARGB2101010;
    } else if (pf->format == SDL_PIXELFORMAT_XBGR2101010 || pf->format == SDL_PIXELFORMAT_ABGR2101010) {
        return FORMAT_ABGR2101010;
    } else if (pf->Amask) {
        return FORMAT_ALPHA;
    } else {
        return FORMAT_NO_ALPHA;
    }
}

SDL_FORCE_INLINE void SDL_BlitTriangle_Body(SDL_BlitInfo *info, const bool dst_indexed,
                                            Sint64 s2_x_area, Sint64 s2_y_area, SDL_Rect dstrect, Sint64 area, int weight_shift, int bias_w0, int bias_w1, int bias_w2,
                                            Sint64 d2d1_y, Sint64 d1d2_x, Sint64 d0d2_y, Sint64 d2d0_x, Sint64 d1d0_y, Sint64 d0d1_x,
                                            int s2s0_x, int s2s1_x, int s2s0_y, int s2s1_y, Sint64 w0_row, Sint64 w1_row, Sint64 w2_row,
                                            SDL_Color c0, SDL_Color c1, SDL_Color c2, bool is_uniform,
                                            SDL_TextureAddressMode texture_address_mode_u,
                                            SDL_TextureAddressMode texture_address_mode_v)
{
    SDL_Surface *src_surface = info->src_surface;
    SDL_Palette *palette = src_surface->palette;
    const SDL_Palette *dst_palette = info->dst_pal;
    const int flags = info->flags;
    Uint32 modulateR = info->r;
    Uint32 modulateG = info->g;
    Uint32 modulateB = info->b;
    Uint32 modulateA = info->a;
    Uint32 srcpixel;
    Uint32 srcR, srcG, srcB, srcA;
    Uint32 dstpixel;
    Uint32 dstR, dstG, dstB, dstA;
    const SDL_PixelFormatDetails *src_fmt = info->src_fmt;
    const SDL_PixelFormatDetails *dst_fmt = info->dst_fmt;
    int srcbpp = src_fmt->bytes_per_pixel;
    int dstbpp = dst_fmt->bytes_per_pixel;
    int srcfmt_val;
    int dstfmt_val;
    Uint32 last_pixel = 0;
    Uint8 last_index = 0;
    Uint32 rgbmask = ~src_fmt->Amask;
    Uint32 ckey = info->colorkey & rgbmask;

    Uint8 *dst_ptr = info->dst;
    int dst_pitch = info->dst_pitch;

    srcfmt_val = detect_format(src_fmt);
    dstfmt_val = detect_format(dst_fmt);
    if (dst_indexed) {
        last_index = SDL_LookupRGBAColor(info->palette_map, last_pixel, dst_palette);
    }

    TRIANGLE_BEGIN_LOOP
    {
        Uint8 *src;
        Uint8 *dst = dptr;
        TRIANGLE_GET_TEXTCOORD
        src = (info->src + (srcy * info->src_pitch) + (srcx * srcbpp));
        if (FORMAT_INDEXED(srcfmt_val)) {
            srcpixel = *src;
            if (palette && srcpixel < (Uint32)palette->ncolors) {
                const SDL_Color *color = &palette->colors[srcpixel];
                srcR = color->r;
                srcG = color->g;
                srcB = color->b;
                srcA = color->a;
            } else {
                srcR = 0;
                srcG = 0;
                srcB = 0;
                srcA = 0xFF;
            }
        } else if (FORMAT_HAS_ALPHA(srcfmt_val)) {
            DISEMBLE_RGBA(src, srcbpp, src_fmt, srcpixel, srcR, srcG, srcB, srcA);
        } else if (FORMAT_HAS_NO_ALPHA(srcfmt_val)) {
            DISEMBLE_RGB(src, srcbpp, src_fmt, srcpixel, srcR, srcG, srcB);
            srcA = 0xFF;
        } else {
            // 10 bits per channel
            srcpixel = *((Uint32 *)(src));
            if (srcfmt_val == FORMAT_ARGB2101010) {
                RGBA_FROM_ARGB2101010(srcpixel, srcR, srcG, srcB, srcA);
            } else {
                RGBA_FROM_ABGR2101010(srcpixel, srcR, srcG, srcB, srcA);
            }
            if (!src_fmt->Amask) {
                srcA = 0xFF;
            }
        }
        if (flags & SDL_COPY_COLORKEY) {
            // srcpixel isn't set for 24 bpp
            if (srcbpp == 3) {
                srcpixel = (srcR << src_fmt->Rshift) |
                           (srcG << src_fmt->Gshift) | (srcB << src_fmt->Bshift);
            }
            if ((srcpixel & rgbmask) == ckey) {
                continue;
            }
        }
        if (flags & SDL_COPY_BLEND_MASK) {
            if (dst_indexed) {
                dstpixel = *dst;
                if (dst_palette && dstpixel < (Uint32)dst_palette->ncolors) {
                    const SDL_Color *color = &dst_palette->colors[dstpixel];
                    dstR = color->r;
                    dstG = color->g;
                    dstB = color->b;
                    dstA = color->a;
                } else {
                    dstR = dstG = dstB = dstA = 0;
                }
            } else if (FORMAT_HAS_ALPHA(dstfmt_val)) {
                DISEMBLE_RGBA(dst, dstbpp, dst_fmt, dstpixel, dstR, dstG, dstB, dstA);
            } else if (FORMAT_HAS_NO_ALPHA(dstfmt_val)) {
                DISEMBLE_RGB(dst, dstbpp, dst_fmt, dstpixel, dstR, dstG, dstB);
                dstA = 0xFF;
            } else {
                // 10 bits per channel
                dstpixel = *((Uint32 *) (dst));
                if (dstfmt_val == FORMAT_ARGB2101010) {
                    RGBA_FROM_ARGB2101010(dstpixel, dstR, dstG, dstB, dstA);
                } else {
                    RGBA_FROM_ABGR2101010(dstpixel, dstR, dstG, dstB, dstA);
                }
                if (!dst_fmt->Amask) {
                    dstA = 0xFF;
                }
            }
        } else {
            // don't care
            dstR = dstG = dstB = dstA = 0;
        }

        if (!is_uniform) {
            TRIANGLE_GET_COLOR
            modulateR = r;
            modulateG = g;
            modulateB = b;
            modulateA = a;
        }

        if (flags & SDL_COPY_MODULATE_COLOR) {
            srcR = tri_div255_u32(srcR * modulateR);
            srcG = tri_div255_u32(srcG * modulateG);
            srcB = tri_div255_u32(srcB * modulateB);
        }
        if (flags & SDL_COPY_MODULATE_ALPHA) {
            srcA = tri_div255_u32(srcA * modulateA);
        }
        if (flags & (SDL_COPY_BLEND | SDL_COPY_ADD)) {
            // This goes away if we ever use premultiplied alpha
            if (srcA < 255) {
                srcR = tri_div255_u32(srcR * srcA);
                srcG = tri_div255_u32(srcG * srcA);
                srcB = tri_div255_u32(srcB * srcA);
            }
        }
        switch (flags & SDL_COPY_BLEND_MASK) {
        case 0:
            dstR = srcR;
            dstG = srcG;
            dstB = srcB;
            dstA = srcA;
            break;
        case SDL_COPY_BLEND:
            dstR = srcR + tri_div255_u32((255 - srcA) * dstR);
            dstG = srcG + tri_div255_u32((255 - srcA) * dstG);
            dstB = srcB + tri_div255_u32((255 - srcA) * dstB);
            dstA = srcA + tri_div255_u32((255 - srcA) * dstA);
            break;
        case SDL_COPY_BLEND_PREMULTIPLIED:
            dstR = srcR + tri_div255_u32((255 - srcA) * dstR);
            if (dstR > 255) {
                dstR = 255;
            }
            dstG = srcG + tri_div255_u32((255 - srcA) * dstG);
            if (dstG > 255) {
                dstG = 255;
            }
            dstB = srcB + tri_div255_u32((255 - srcA) * dstB);
            if (dstB > 255) {
                dstB = 255;
            }
            dstA = srcA + tri_div255_u32((255 - srcA) * dstA);
            if (dstA > 255) {
                dstA = 255;
            }
            break;
        case SDL_COPY_ADD:
        case SDL_COPY_ADD_PREMULTIPLIED:
            dstR = srcR + dstR;
            if (dstR > 255) {
                dstR = 255;
            }
            dstG = srcG + dstG;
            if (dstG > 255) {
                dstG = 255;
            }
            dstB = srcB + dstB;
            if (dstB > 255) {
                dstB = 255;
            }
            break;
        case SDL_COPY_MOD:
            dstR = tri_div255_u32(srcR * dstR);
            dstG = tri_div255_u32(srcG * dstG);
            dstB = tri_div255_u32(srcB * dstB);
            break;
        case SDL_COPY_MUL:
            dstR = tri_div255_wide((srcR * dstR) + (dstR * (255 - srcA)));
            if (dstR > 255) {
                dstR = 255;
            }
            dstG = tri_div255_wide((srcG * dstG) + (dstG * (255 - srcA)));
            if (dstG > 255) {
                dstG = 255;
            }
            dstB = tri_div255_wide((srcB * dstB) + (dstB * (255 - srcA)));
            if (dstB > 255) {
                dstB = 255;
            }
            break;
        }
        if (dst_indexed) {
            dstpixel = ((dstR << 24) | (dstG << 16) | (dstB << 8) | dstA);
            if (dstpixel != last_pixel) {
                last_pixel = dstpixel;
                last_index = SDL_LookupRGBAColor(info->palette_map, dstpixel, dst_palette);
            }
            *dst = last_index;
        } else if (FORMAT_HAS_ALPHA(dstfmt_val)) {
            ASSEMBLE_RGBA(dst, dstbpp, dst_fmt, dstR, dstG, dstB, dstA);
        } else if (FORMAT_HAS_NO_ALPHA(dstfmt_val)) {
            ASSEMBLE_RGB(dst, dstbpp, dst_fmt, dstR, dstG, dstB);
        } else {
            // 10 bits per channel
            Uint32 pixelvalue;
            if (dstfmt_val == FORMAT_ARGB2101010) {
                ARGB2101010_FROM_RGBA(pixelvalue, dstR, dstG, dstB, dstA);
            } else {
                ABGR2101010_FROM_RGBA(pixelvalue, dstR, dstG, dstB, dstA);
            }
            *(Uint32 *)dst = pixelvalue;
        }
    }
    TRIANGLE_END_LOOP
}

static void SDL_BlitTriangle_Slow(SDL_BlitInfo *info,
                                  Sint64 s2_x_area, Sint64 s2_y_area, SDL_Rect dstrect, Sint64 area, int weight_shift, int bias_w0, int bias_w1, int bias_w2,
                                  Sint64 d2d1_y, Sint64 d1d2_x, Sint64 d0d2_y, Sint64 d2d0_x, Sint64 d1d0_y, Sint64 d0d1_x,
                                  int s2s0_x, int s2s1_x, int s2s0_y, int s2s1_y, Sint64 w0_row, Sint64 w1_row, Sint64 w2_row,
                                  SDL_Color c0, SDL_Color c1, SDL_Color c2, bool is_uniform,
                                  SDL_TextureAddressMode texture_address_mode_u,
                                  SDL_TextureAddressMode texture_address_mode_v)
{
    // Finding colors in the palette of the destination would slow down the loop for the other formats
    if (SDL_ISPIXELFORMAT_INDEXED(info->dst_fmt->format)) {
        SDL_BlitTriangle_Body(info, true,
                              s2_x_area, s2_y_area, dstrect, area, weight_shift, bias_w0, bias_w1, bias_w2,
                              d2d1_y, d1d2_x, d0d2_y, d2d0_x, d1d0_y, d0d1_x,
                              s2s0_x, s2s1_x, s2s0_y, s2s1_y, w0_row, w1_row, w2_row,
                              c0, c1, c2, is_uniform, texture_address_mode_u, texture_address_mode_v);
    } else {
        SDL_BlitTriangle_Body(info, false,
                              s2_x_area, s2_y_area, dstrect, area, weight_shift, bias_w0, bias_w1, bias_w2,
                              d2d1_y, d1d2_x, d0d2_y, d2d0_x, d1d0_y, d0d1_x,
                              s2s0_x, s2s1_x, s2s0_y, s2s1_y, w0_row, w1_row, w2_row,
                              c0, c1, c2, is_uniform, texture_address_mode_u, texture_address_mode_v);
    }
}

#endif // SDL_VIDEO_RENDER_SW
