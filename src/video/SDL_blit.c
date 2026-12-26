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

#include "SDL_sysvideo.h"
#include "SDL_surface_c.h"
#include "SDL_blit_auto.h"
#include "SDL_blit_copy.h"
#include "SDL_blit_slow.h"
#include "SDL_RLEaccel_c.h"
#include "SDL_pixels_c.h"

// Check whether the pixels of all rows can be accessed as 16-bit or 32-bit values
bool SDL_PixelsAligned(SDL_PixelFormat format, const void *pixels, int pitch)
{
    size_t alignment;

    switch (SDL_PIXELTYPE(format)) {
    case SDL_PIXELTYPE_PACKED16:
    case SDL_PIXELTYPE_ARRAYU16:
    case SDL_PIXELTYPE_ARRAYF16:
        alignment = 2;
        break;
    case SDL_PIXELTYPE_PACKED32:
    case SDL_PIXELTYPE_ARRAYU32:
    case SDL_PIXELTYPE_ARRAYF32:
        alignment = 4;
        break;
    default:
        return true;
    }
    return ((((uintptr_t)pixels | (uintptr_t)pitch) & (alignment - 1)) == 0);
}

static void SDL_CopyRows(Uint8 *dst, ptrdiff_t dst_pitch, const Uint8 *src, ptrdiff_t src_pitch, size_t length, int rows)
{
    while (rows--) {
        SDL_memcpy(dst, src, length);
        src += src_pitch;
        dst += dst_pitch;
    }
}

static Uint8 *SDL_AllocateRows(size_t length, int rows)
{
    size_t size;

    if (rows <= 0 || !SDL_size_mul_check_overflow(length, (size_t)rows, &size)) {
        SDL_OutOfMemory();
        return NULL;
    }
    return (Uint8 *)SDL_malloc(size);
}

static bool SDL_BlitSupportsUnaligned(SDL_BlitFunc RunBlit)
{
    if (RunBlit == SDL_BlitCopy) {
        return true;
    }
#ifdef SDL_HAVE_BLIT_A
    if (SDL_BlitAIsUnalignedSafe(RunBlit)) {
        return true;
    }
#endif
#ifdef SDL_HAVE_BLIT_N
    if (SDL_BlitNIsUnalignedSafe(RunBlit)) {
        return true;
    }
#endif
    return false;
}

// The blitters need aligned pixels, and many of them step over whole pixels to get to the next row
static bool SDL_RunBlit(SDL_BlitFunc RunBlit, SDL_BlitInfo *info)
{
    bool src_aligned = true;
    bool dst_aligned = true;

    // Multiples of 4 are aligned for all formats
    if ((((uintptr_t)info->src | (uintptr_t)info->src_pitch | (uintptr_t)info->dst | (uintptr_t)info->dst_pitch) & 3) != 0 && !SDL_BlitSupportsUnaligned(RunBlit)) {
        src_aligned = SDL_PixelsAligned(info->src_fmt->format, info->src, info->src_pitch);
        dst_aligned = SDL_PixelsAligned(info->dst_fmt->format, info->dst, info->dst_pitch);
    }
    if (src_aligned && dst_aligned) {
        RunBlit(info);
        return true;
    }

    // Use aligned copies of the pixels, one row at a time if the blit isn't scaled
    const bool scaled = (info->src_w != info->dst_w || info->src_h != info->dst_h);
    const int src_rows = scaled ? info->src_h : 1;
    const int dst_rows = scaled ? info->dst_h : 1;
    const size_t src_length = (size_t)info->src_w * (size_t)info->src_fmt->bytes_per_pixel;
    const size_t dst_length = (size_t)info->dst_w * (size_t)info->dst_fmt->bytes_per_pixel;
    Uint8 *src = NULL;
    Uint8 *dst = NULL;
    bool result = false;

    if (src_length > (size_t)SDL_MAX_SINT32 || dst_length > (size_t)SDL_MAX_SINT32) {
        return SDL_OutOfMemory();
    }

    if (!src_aligned) {
        src = SDL_AllocateRows(src_length, src_rows);
        if (!src) {
            goto done;
        }
    }
    if (!dst_aligned) {
        dst = SDL_AllocateRows(dst_length, dst_rows);
        if (!dst) {
            goto done;
        }
    }

    for (int y = 0; y < info->dst_h; y += dst_rows) {
        SDL_BlitInfo rows = *info;

        rows.src_h = src_rows;
        rows.src += (ptrdiff_t)y * (ptrdiff_t)info->src_pitch;
        if (src) {
            SDL_CopyRows(src, (ptrdiff_t)src_length, rows.src, (ptrdiff_t)info->src_pitch, src_length, src_rows);
            rows.src = src;
            rows.src_pitch = (int)src_length;
            rows.src_skip = 0;
        }
        rows.dst_h = dst_rows;
        rows.dst += (ptrdiff_t)y * (ptrdiff_t)info->dst_pitch;
        if (dst) {
            SDL_CopyRows(dst, (ptrdiff_t)dst_length, rows.dst, (ptrdiff_t)info->dst_pitch, dst_length, dst_rows);
            rows.dst = dst;
            rows.dst_pitch = (int)dst_length;
            rows.dst_skip = 0;
        }
        RunBlit(&rows);
        if (dst) {
            SDL_CopyRows(info->dst + (ptrdiff_t)y * (ptrdiff_t)info->dst_pitch, (ptrdiff_t)info->dst_pitch, dst, (ptrdiff_t)dst_length, dst_length, dst_rows);
        }
    }
    result = true;

done:
    SDL_free(src);
    SDL_free(dst);
    return result;
}

// The slow blitters need at least one byte per pixel, so expand the pixels of bitmaps for them
static bool SDL_RunSlowBitmapBlit(SDL_BlitFunc RunBlit, const SDL_BlitInfo *info)
{
    const int bpp = info->src_fmt->bits_per_pixel;
    const Uint8 mask = (Uint8)((1 << bpp) - 1);
    const bool lsb_first = (SDL_PIXELORDER(info->src_fmt->format) == SDL_BITMAPORDER_4321);
    SDL_BlitInfo expanded = *info;
    size_t size;
    Uint8 *pixels, *dst;
    bool result;

    if (!info->src_pal) {
        return SDL_SetError("src does not have a palette set");
    }

    expanded.src_fmt = SDL_GetPixelFormatDetails(SDL_PIXELFORMAT_INDEX8);
    if (!expanded.src_fmt) {
        return false;
    }

    if (!SDL_size_mul_check_overflow(info->src_w, info->src_h, &size)) {
        return SDL_OutOfMemory();
    }
    pixels = (Uint8 *)SDL_malloc(size);
    if (!pixels) {
        return false;
    }

    dst = pixels;
    for (int y = 0; y < info->src_h; ++y) {
        const Uint8 *src = info->src + (size_t)y * info->src_pitch;
        for (int x = 0; x < info->src_w; ++x) {
            const size_t bit = ((size_t)info->leading_skip + x) * bpp;
            const int shift = (int)(bit % 8);
            *dst++ = (src[bit / 8] >> (lsb_first ? shift : (8 - bpp - shift))) & mask;
        }
    }

    expanded.src = pixels;
    expanded.src_pitch = info->src_w;
    expanded.src_skip = 0;
    expanded.leading_skip = 0;
    result = SDL_RunBlit(RunBlit, &expanded);

    SDL_free(pixels);
    return result;
}

// The general purpose software blit routine
static bool SDLCALL SDL_SoftBlit(SDL_Surface *src, const SDL_Rect *srcrect,
                                SDL_Surface *dst, const SDL_Rect *dstrect)
{
    bool okay;
    int src_locked;
    int dst_locked;

    // Everything is okay at the beginning...
    okay = true;

    // Lock the destination if it's in hardware
    dst_locked = 0;
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            okay = false;
        } else {
            dst_locked = 1;
        }
    }
    // Lock the source if it's in hardware
    src_locked = 0;
    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            okay = false;
        } else {
            src_locked = 1;
        }
    }

    // Set up source and destination buffer pointers, and BLIT!
    if (okay && srcrect->w > 0 && srcrect->h > 0 && dstrect->w > 0 && dstrect->h > 0) {
        SDL_BlitFunc RunBlit;
        SDL_BlitInfo *info = &src->map.info;

        // Set up the blit information
        if (info->src_fmt->bits_per_pixel == 0) {
            okay = SDL_SetError("Invalid source pixel format");
        } else {
            if (info->src_fmt->bits_per_pixel >= 8) {
                info->src = (Uint8 *)src->pixels +
                            (ptrdiff_t)srcrect->y * (ptrdiff_t)src->pitch +
                            (size_t)srcrect->x * (size_t)info->src_fmt->bytes_per_pixel;
                info->leading_skip = 0;
            } else {
                info->src = (Uint8 *)src->pixels +
                            (ptrdiff_t)srcrect->y * (ptrdiff_t)src->pitch +
                            ((size_t)srcrect->x * (size_t)info->src_fmt->bits_per_pixel) / 8;
                info->leading_skip = (int)((((size_t)srcrect->x * (size_t)info->src_fmt->bits_per_pixel) % 8) /
                                           (size_t)info->src_fmt->bits_per_pixel);
            }
            info->src_w = srcrect->w;
            info->src_h = srcrect->h;
            info->src_pitch = src->pitch;
            info->src_skip = (int)((ptrdiff_t)info->src_pitch -
                                   (ptrdiff_t)(((size_t)info->leading_skip + (size_t)info->src_w) * (size_t)info->src_fmt->bytes_per_pixel));
            info->dst = (Uint8 *)dst->pixels +
                        (ptrdiff_t)dstrect->y * (ptrdiff_t)dst->pitch +
                        (size_t)dstrect->x * (size_t)info->dst_fmt->bytes_per_pixel;
            info->dst_w = dstrect->w;
            info->dst_h = dstrect->h;
            info->dst_pitch = dst->pitch;
            info->dst_skip = (int)((ptrdiff_t)info->dst_pitch -
                                   (ptrdiff_t)((size_t)info->dst_w * (size_t)info->dst_fmt->bytes_per_pixel));
            RunBlit = (SDL_BlitFunc)src->map.data;

            // Run the actual software blit
            if (info->src_fmt->bits_per_pixel < 8 &&
                (RunBlit == SDL_Blit_Slow || RunBlit == SDL_Blit_Slow_Float)) {
                okay = SDL_RunSlowBitmapBlit(RunBlit, info);
            } else if ((((uintptr_t)info->src | (uintptr_t)info->src_pitch | (uintptr_t)info->dst | (uintptr_t)info->dst_pitch) & 3) == 0) {
                // Fast path: 4-byte aligned pointers and pitches are aligned for all pixel formats
                RunBlit(info);
            } else {
                okay = SDL_RunBlit(RunBlit, info);
            }
        }
    }

    // We need to unlock the surfaces if they're locked
    if (dst_locked) {
        SDL_UnlockSurface(dst);
    }
    if (src_locked) {
        SDL_UnlockSurface(src);
    }
    // Blit is done!
    return okay;
}

#ifdef SDL_HAVE_BLIT_AUTO

static SDL_BlitFunc SDL_ChooseBlitFunc(SDL_PixelFormat src_format, SDL_PixelFormat dst_format, int flags,
                                       SDL_BlitFuncEntry *entries)
{
    int i, flagcheck = (flags & (SDL_COPY_MODULATE_MASK | SDL_COPY_BLEND_MASK | SDL_COPY_COLORKEY | SDL_COPY_NEAREST));

    for (i = 0; entries[i].func; ++i) {
        // Check for matching pixel formats
        if (src_format != entries[i].src_format) {
            continue;
        }
        if (dst_format != entries[i].dst_format) {
            continue;
        }

        // Check flags
        if ((flagcheck & entries[i].flags) != flagcheck) {
            continue;
        }

        // We found the best one!
        return entries[i].func;
    }
    return NULL;
}
#endif // SDL_HAVE_BLIT_AUTO

// Figure out which of many blit routines to set up on a surface
bool SDL_CalculateBlit(SDL_Surface *surface, SDL_Surface *dst)
{
    SDL_BlitFunc blit = NULL;
    SDL_BlitMap *map = &surface->map;
    SDL_Colorspace src_colorspace = surface->colorspace;
    SDL_Colorspace dst_colorspace = dst->colorspace;

    // We don't currently support blitting to < 8 bpp surfaces or from 0 bpp formats
    if (SDL_BITSPERPIXEL(dst->format) < 8 || SDL_BITSPERPIXEL(surface->format) == 0) {
        SDL_InvalidateMap(map);
        return SDL_SetError("Blit combination not supported");
    }

    // YUV/FOURCC surfaces have to be converted first
    if (SDL_ISPIXELFORMAT_FOURCC(surface->format) || SDL_ISPIXELFORMAT_FOURCC(dst->format)) {
        SDL_InvalidateMap(map);
        return SDL_SetError("Blit combination not supported");
    }

    // We should have cleared out RLE at this point
    SDL_assert(!(surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL));

    map->blit = SDL_SoftBlit;
    map->info.src_surface = surface;
    map->info.src_fmt = surface->fmt;
    map->info.src_pal = surface->palette;
    map->info.dst_surface = dst;
    map->info.dst_fmt = dst->fmt;
    map->info.dst_pal = dst->palette;

#ifdef SDL_HAVE_RLE
    // See if we can do RLE acceleration, which doesn't convert between colorspaces or draw to the same surface
    if ((map->info.flags & SDL_COPY_RLE_DESIRED) && src_colorspace == dst_colorspace && surface != dst) {
        if (SDL_RLESurface(surface)) {
            return true;
        }
    }
#endif

    // Choose a standard blit function
    if (!blit) {
        // Identity copy with matching colorspace/HDR parameters bypasses float conversion
        // (preserving exact 32-bit integer bits, self-overlap safety, and full copy bandwidth).
        if (map->identity && !(map->info.flags & ~SDL_COPY_RLE_DESIRED) && src_colorspace == dst_colorspace) {
            if (!SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) ||
                (surface->props == 0 && dst->props == 0) ||
                (SDL_GetSurfaceSDRWhitePoint(surface, src_colorspace) == SDL_GetSurfaceSDRWhitePoint(dst, dst_colorspace) &&
                 SDL_GetSurfaceHDRHeadroom(surface, src_colorspace) == SDL_GetSurfaceHDRHeadroom(dst, dst_colorspace))) {
                blit = SDL_BlitCopy;
            }
        }
    }
    if (!blit) {
        if (src_colorspace != dst_colorspace ||
            SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) ||
            SDL_ISPIXELFORMAT_ARRAY_WIDE(dst->format)) {
            blit = SDL_Blit_Slow_Float;
        }
    }
    if (!blit) {
        if (SDL_ISPIXELFORMAT_PACKED_10BIT(surface->format) ||
            SDL_ISPIXELFORMAT_PACKED_10BIT(dst->format)) {
            blit = SDL_Blit_Slow;
        }
#ifdef SDL_HAVE_BLIT_0
        else if (SDL_BITSPERPIXEL(surface->format) < 8 &&
                 SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
            blit = SDL_CalculateBlit0(surface);
        }
#endif
#ifdef SDL_HAVE_BLIT_1
        else if (SDL_BYTESPERPIXEL(surface->format) == 1 &&
                 SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
            blit = SDL_CalculateBlit1(surface);
        }
#endif
#ifdef SDL_HAVE_BLIT_A
        else if (map->info.flags & SDL_COPY_BLEND_MASK) {
            blit = SDL_CalculateBlitA(surface);
        }
#endif
#ifdef SDL_HAVE_BLIT_N
        else {
            blit = SDL_CalculateBlitN(surface);
        }
#endif
    }
#ifdef SDL_HAVE_BLIT_AUTO
    if (!blit) {
        SDL_PixelFormat src_format = surface->format;
        SDL_PixelFormat dst_format = dst->format;

        blit =
            SDL_ChooseBlitFunc(src_format, dst_format, map->info.flags,
                               SDL_GeneratedBlitFuncTable);
    }
#endif

#ifndef TEST_SLOW_BLIT
    if (!blit)
#endif
    {
        SDL_PixelFormat src_format = surface->format;
        SDL_PixelFormat dst_format = dst->format;

        if ((!SDL_ISPIXELFORMAT_INDEXED(src_format) || surface->palette) &&
            !SDL_ISPIXELFORMAT_FOURCC(src_format) &&
            (!SDL_ISPIXELFORMAT_INDEXED(dst_format) ||
             (dst_format == SDL_PIXELFORMAT_INDEX8 && dst->palette)) &&
            !SDL_ISPIXELFORMAT_FOURCC(dst_format)) {
            blit = SDL_Blit_Slow;
        }
    }
    map->data = (void *)blit;

    // Make sure we have a blit function
    if (!blit) {
        SDL_InvalidateMap(map);
        return SDL_SetError("Blit combination not supported");
    }

    return true;
}
