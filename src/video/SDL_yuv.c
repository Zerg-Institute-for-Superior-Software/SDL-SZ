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
#include "SDL_yuv_c.h"

#include "yuv2rgb/yuv_rgb.h"


static bool IsPlanar1x1Format(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_I444 || format == SDL_PIXELFORMAT_I4FL;
}

static bool IsPlanar2x2Format(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_YV12 ||
           format == SDL_PIXELFORMAT_IYUV ||
           format == SDL_PIXELFORMAT_NV12 ||
           format == SDL_PIXELFORMAT_NV21 ||
           format == SDL_PIXELFORMAT_P010 ||
           format == SDL_PIXELFORMAT_I0FL;
}

static bool IsPacked4Format(Uint32 format)
{
    return format == SDL_PIXELFORMAT_YUY2 || format == SDL_PIXELFORMAT_UYVY || format == SDL_PIXELFORMAT_YVYU;
}

/*
 * Calculate YUV size and pitch. Check for overflow.
 * Output 'pitch' that can be used with SDL_ConvertPixels()
 */
bool SDL_CalculateYUVSize(SDL_PixelFormat format, int w, int h, size_t *size, size_t *pitch)
{
    size_t sz_plane = 0, sz_plane_chroma = 0, sz_plane_packed = 0;

    if (w < 0 || h < 0) {
        return SDL_SetError("Invalid negative YUV dimensions");
    }

    if (IsPlanar1x1Format(format)) {
        /* sz_plane == w * h * bpp; */
        size_t s1;
        if (!SDL_size_mul_check_overflow(w, h, &s1)) {
            return SDL_SetError("width * height would overflow");
        }
        if (!SDL_size_mul_check_overflow(s1, SDL_BYTESPERPIXEL(format), &s1)) {
            return SDL_SetError("width * height * bpp would overflow");
        }
        sz_plane = s1;
        sz_plane_chroma = sz_plane;
    } else if (IsPlanar2x2Format(format)) {
        {
            /* sz_plane == w * h * bpp; */
            size_t s1;
            if (!SDL_size_mul_check_overflow(w, h, &s1)) {
                return SDL_SetError("width * height would overflow");
            }
            if (!SDL_size_mul_check_overflow(s1, SDL_BYTESPERPIXEL(format), &s1)) {
                return SDL_SetError("width * height * bpp would overflow");
            }
            sz_plane = s1;
        }

        {
            /* sz_plane_chroma == ((w + 1) / 2) * ((h + 1) / 2) * bpp; */
            size_t s1, s2, s3;
            if (!SDL_size_add_check_overflow(w, 1, &s1)) {
                return SDL_SetError("width + 1 would overflow");
            }
            s1 = s1 / 2;
            if (!SDL_size_add_check_overflow(h, 1, &s2)) {
                return SDL_SetError("height + 1 would overflow");
            }
            s2 = s2 / 2;
            if (!SDL_size_mul_check_overflow(s1, s2, &s3)) {
                return SDL_SetError("width * height would overflow");
            }
            if (!SDL_size_mul_check_overflow(s3, SDL_BYTESPERPIXEL(format), &s3)) {
                return SDL_SetError("width * height * bpp would overflow");
            }
            sz_plane_chroma = s3;
        }
    } else if (IsPacked4Format(format)) {
        /* sz_plane_packed == ((w + 1) / 2) * h; */
        size_t s1, s2;
        if (!SDL_size_add_check_overflow(w, 1, &s1)) {
            return SDL_SetError("width + 1 would overflow");
        }
        s1 = s1 / 2;
        if (!SDL_size_mul_check_overflow(s1, h, &s2)) {
            return SDL_SetError("width * height would overflow");
        }
        sz_plane_packed = s2;
    } else {
        return SDL_Unsupported();
    }

    switch (format) {
    case SDL_PIXELFORMAT_YV12: /**< Planar mode: Y + V + U  (3 planes) */
    case SDL_PIXELFORMAT_IYUV: /**< Planar mode: Y + U + V  (3 planes) */
    case SDL_PIXELFORMAT_I444: /**< Planar mode: Y + U + V  (3 planes) */
    case SDL_PIXELFORMAT_I0FL: /**< Planar mode: Y + U + V  (3 planes) */
    case SDL_PIXELFORMAT_I4FL: /**< Planar mode: Y + U + V  (3 planes) */

        if (pitch) {
            *pitch = (size_t)w * SDL_BYTESPERPIXEL(format);
        }

        if (size) {
            // dst_size == sz_plane + sz_plane_chroma + sz_plane_chroma;
            size_t s1, s2;
            if (!SDL_size_add_check_overflow(sz_plane, sz_plane_chroma, &s1)) {
                return SDL_SetError("Y + U would overflow");
            }
            if (!SDL_size_add_check_overflow(s1, sz_plane_chroma, &s2)) {
                return SDL_SetError("Y + U + V would overflow");
            }
            *size = s2;
        }
        break;

    case SDL_PIXELFORMAT_YUY2: /**< Packed mode: Y0+U0+Y1+V0 (1 plane) */
    case SDL_PIXELFORMAT_UYVY: /**< Packed mode: U0+Y0+V0+Y1 (1 plane) */
    case SDL_PIXELFORMAT_YVYU: /**< Packed mode: Y0+V0+Y1+U0 (1 plane) */

        if (pitch) {
            /* pitch == ((w + 1) / 2) * 4; */
           size_t p1, p2;
           if (!SDL_size_add_check_overflow(w, 1, &p1)) {
               return SDL_SetError("width + 1 would overflow");
           }
           p1 = p1 / 2;
           if (!SDL_size_mul_check_overflow(p1, 4, &p2)) {
               return SDL_SetError("width * 4 would overflow");
           }
           *pitch = p2;
        }

        if (size) {
            /* dst_size == 4 * sz_plane_packed; */
            size_t s1;
            if (!SDL_size_mul_check_overflow(sz_plane_packed, 4, &s1)) {
                return SDL_SetError("plane * 4 would overflow");
            }
            *size = s1;
        }
        break;

    case SDL_PIXELFORMAT_NV12: /**< Planar mode: Y + U/V interleaved  (2 planes) */
    case SDL_PIXELFORMAT_NV21: /**< Planar mode: Y + V/U interleaved  (2 planes) */
    case SDL_PIXELFORMAT_P010: /**< Planar mode: Y + U/V interleaved, 10 bit  (2 planes) */
        if (pitch) {
            *pitch = (size_t)w * SDL_BYTESPERPIXEL(format);
        }

        if (size) {
            // dst_size == sz_plane + sz_plane_chroma + sz_plane_chroma;
            size_t s1, s2;
            if (!SDL_size_add_check_overflow(sz_plane, sz_plane_chroma, &s1)) {
                return SDL_SetError("Y + U would overflow");
            }
            if (!SDL_size_add_check_overflow(s1, sz_plane_chroma, &s2)) {
                return SDL_SetError("Y + U + V would overflow");
            }
            *size = s2;
        }
        break;

    default:
        return SDL_Unsupported();
    }

    // The pitch and the offsets of the planes are stored as int
    if ((size && *size > SDL_MAX_SINT32) || (pitch && *pitch > SDL_MAX_SINT32)) {
        return SDL_SetError("YUV size would overflow");
    }

    return true;
}

#ifdef SDL_HAVE_YUV

// Check whether the samples of all rows can be accessed as 16-bit values, if the format has them
static bool AreYUVSamplesAligned(SDL_PixelFormat format, const void *yuv, int pitch)
{
    if (SDL_BYTESPERPIXEL(format) != sizeof(Uint16) || IsPacked4Format(format)) {
        return true;
    }
    return ((((uintptr_t)yuv | (uintptr_t)pitch) & (sizeof(Uint16) - 1)) == 0);
}

static bool SDL_ConvertPixels_YUV_to_YUV_Copy(int width, int height, SDL_PixelFormat format, const void *src, int src_pitch, void *dst, int dst_pitch);

static int GetYUVBitsPerPixel(SDL_PixelFormat format)
{
    switch (format) {
    case SDL_PIXELFORMAT_P010:
        return 10;
    case SDL_PIXELFORMAT_I0FL:
    case SDL_PIXELFORMAT_I4FL:
        return 16;
    default:
        return 8;
    }
}

static bool GetYUVConversionType(SDL_Colorspace colorspace, int w, int h, int bits_per_pixel, YCbCrType *yuv_type)
{
    if (SDL_ISCOLORSPACE_MATRIX_BT601(colorspace)) {
        if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
            *yuv_type = YCBCR_601_LIMITED;
        } else {
            *yuv_type = YCBCR_601_FULL;
        }
        return true;
    }

    if (SDL_ISCOLORSPACE_MATRIX_BT709(colorspace)) {
        if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
            *yuv_type = YCBCR_709_LIMITED;
        } else {
            *yuv_type = YCBCR_709_FULL;
        }
        return true;
    }

    if (SDL_ISCOLORSPACE_MATRIX_BT2020_NCL(colorspace)) {
        if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
            *yuv_type = YCBCR_2020_NCL_LIMITED;
        } else {
            *yuv_type = YCBCR_2020_NCL_FULL;
        }
        return true;
    }

    if (SDL_COLORSPACEMATRIX(colorspace) == SDL_MATRIX_COEFFICIENTS_UNSPECIFIED) {
        switch (bits_per_pixel) {
        case 8:
            if (h <= YUV_SD_THRESHOLD) {
                if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
                    *yuv_type = YCBCR_601_LIMITED;
                } else {
                    *yuv_type = YCBCR_601_FULL;
                }
            } else {
                if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
                    *yuv_type = YCBCR_709_LIMITED;
                } else {
                    *yuv_type = YCBCR_709_FULL;
                }
            }
            return true;
        case 10:
        case 16:
            if (SDL_ISCOLORSPACE_LIMITED_RANGE(colorspace)) {
                *yuv_type = YCBCR_2020_NCL_LIMITED;
            } else {
                *yuv_type = YCBCR_2020_NCL_FULL;
            }
            return true;
        default:
            break;
        }
    }

    return SDL_SetError("Unsupported YUV colorspace");
}

static bool ValidateYUVPitch(int width, int height, SDL_PixelFormat format, int pitch, const char *param_name)
{
    size_t min_pitch;

    if (pitch < 0) {
        return SDL_InvalidParamError(param_name);
    }
    if (width <= 0 || height <= 0) {
        return true;
    }
    if (IsPacked4Format(format)) {
        min_pitch = (((size_t)width + 1u) / 2u) * 4u;
    } else if (IsPlanar1x1Format(format) || IsPlanar2x2Format(format)) {
        min_pitch = (size_t)width * (size_t)SDL_BYTESPERPIXEL(format);
    } else {
        return SDL_SetError("Unsupported YUV format: %s", SDL_GetPixelFormatName(format));
    }
    if ((size_t)pitch < min_pitch) {
        return SDL_SetError("%s is too small, expected at least %" SDL_PRIu64, param_name, (Uint64)min_pitch);
    }
    return true;
}

static bool GetYUVPlanes(int width, int height, SDL_PixelFormat format, const void *yuv, int yuv_pitch,
                         const Uint8 **y, const Uint8 **u, const Uint8 **v, Uint32 *y_stride, Uint32 *uv_stride)
{
    if (width < 0) {
        return SDL_InvalidParamError("width");
    }
    if (height < 0) {
        return SDL_InvalidParamError("height");
    }
    if (yuv_pitch < 0) {
        return SDL_InvalidParamError("yuv_pitch");
    }
    if (width > 0 && height > 0 && !yuv) {
        return SDL_InvalidParamError("yuv");
    }

    const Uint8 *base = (const Uint8 *)yuv;
    const size_t h = (size_t)height;
    const size_t half_h = ((size_t)height + 1u) / 2u;
    const size_t y_p = (size_t)yuv_pitch;
    size_t uv_p = 0;

    switch (format) {
    case SDL_PIXELFORMAT_YV12:
    case SDL_PIXELFORMAT_IYUV:
    case SDL_PIXELFORMAT_I0FL:
    {
        const size_t bpp = (size_t)SDL_BYTESPERPIXEL(format);
        if (width > 0 && height > 0 && y_p < (size_t)width * bpp) {
            return SDL_SetError("YUV pitch is too small, expected at least %" SDL_PRIu64, (Uint64)((size_t)width * bpp));
        }
        uv_p = (((y_p / bpp) + 1u) / 2u) * bpp;
        if (uv_p > SDL_MAX_UINT32) {
            return SDL_SetError("YUV stride overflow");
        }
        *y = base;
        *y_stride = (Uint32)y_p;
        *uv_stride = (Uint32)uv_p;
        if (format == SDL_PIXELFORMAT_YV12) {
            *v = base ? (base + y_p * h) : NULL;
            *u = base ? (*v + uv_p * half_h) : NULL;
        } else {
            *u = base ? (base + y_p * h) : NULL;
            *v = base ? (*u + uv_p * half_h) : NULL;
        }
        return true;
    }
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
    {
        const size_t min_p = (((size_t)width + 1u) / 2u) * 4u;
        if (width > 0 && height > 0 && y_p < min_p) {
            return SDL_SetError("YUV pitch is too small, expected at least %" SDL_PRIu64, (Uint64)min_p);
        }
        *y_stride = (Uint32)y_p;
        *uv_stride = (Uint32)y_p;
        if (!base) {
            *y = *u = *v = NULL;
        } else if (format == SDL_PIXELFORMAT_YUY2) {
            *y = base;
            *u = base + 1;
            *v = base + 3;
        } else if (format == SDL_PIXELFORMAT_UYVY) {
            *u = base;
            *y = base + 1;
            *v = base + 2;
        } else {
            *y = base;
            *v = base + 1;
            *u = base + 3;
        }
        return true;
    }
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    {
        if (width > 0 && height > 0 && y_p < (size_t)width) {
            return SDL_SetError("YUV pitch is too small, expected at least %" SDL_PRIu64, (Uint64)(size_t)width);
        }
        uv_p = 2u * ((y_p + 1u) / 2u);
        if (uv_p > SDL_MAX_UINT32) {
            return SDL_SetError("YUV stride overflow");
        }
        *y = base;
        *y_stride = (Uint32)y_p;
        *uv_stride = (Uint32)uv_p;
        if (!base) {
            *u = *v = NULL;
        } else if (format == SDL_PIXELFORMAT_NV12) {
            *u = base + y_p * h;
            *v = *u + 1;
        } else {
            *v = base + y_p * h;
            *u = *v + 1;
        }
        return true;
    }
    case SDL_PIXELFORMAT_P010:
    {
        const size_t bpp = (size_t)SDL_BYTESPERPIXEL(format);
        if (width > 0 && height > 0 && y_p < (size_t)width * bpp) {
            return SDL_SetError("YUV pitch is too small, expected at least %" SDL_PRIu64, (Uint64)((size_t)width * bpp));
        }
        uv_p = 2u * (((y_p / bpp) + 1u) / 2u) * bpp;
        if (uv_p > SDL_MAX_UINT32) {
            return SDL_SetError("YUV stride overflow");
        }
        *y = base;
        *y_stride = (Uint32)y_p;
        *uv_stride = (Uint32)uv_p;
        if (!base) {
            *u = *v = NULL;
        } else {
            *u = base + y_p * h;
            *v = *u + sizeof(Uint16);
        }
        return true;
    }
    case SDL_PIXELFORMAT_I444:
    case SDL_PIXELFORMAT_I4FL:
    {
        const size_t bpp = (size_t)SDL_BYTESPERPIXEL(format);
        if (width > 0 && height > 0 && y_p < (size_t)width * bpp) {
            return SDL_SetError("YUV pitch is too small, expected at least %" SDL_PRIu64, (Uint64)((size_t)width * bpp));
        }
        *y = base;
        *y_stride = (Uint32)y_p;
        *uv_stride = (Uint32)y_p;
        *u = base ? (base + y_p * h) : NULL;
        *v = base ? (*u + y_p * h) : NULL;
        return true;
    }
    default:
        return SDL_SetError("GetYUVPlanes(): Unsupported YUV format: %s", SDL_GetPixelFormatName(format));
    }
}

#ifdef SDL_AVX2_INTRINSICS
static bool SDL_TARGETING("avx2") yuv_rgb_avx2(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    if (!SDL_HasAVX2() || width < 32 || height < 1) {
        return false;
    }

    if (src_format == SDL_PIXELFORMAT_YV12 ||
        src_format == SDL_PIXELFORMAT_IYUV) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv420_rgba_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv420_bgra_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv420_argb_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv420_abgr_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_NV12 ||
        src_format == SDL_PIXELFORMAT_NV21) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuvnv12_rgba_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuvnv12_bgra_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuvnv12_argb_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuvnv12_abgr_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_YUY2 ||
        src_format == SDL_PIXELFORMAT_UYVY ||
        src_format == SDL_PIXELFORMAT_YVYU) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv422_rgba_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv422_bgra_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv422_argb_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv422_abgr_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_I444) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv444_rgba_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv444_bgra_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv444_argb_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv444_abgr_avx2(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }
    return false;
}
#else
static bool yuv_rgb_avx2(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    return false;
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static bool SDL_TARGETING("sse2") yuv_rgb_sse(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    if (!SDL_HasSSE2()) {
        return false;
    }

    if (src_format == SDL_PIXELFORMAT_YV12 ||
        src_format == SDL_PIXELFORMAT_IYUV) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuv420_rgb565_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuv420_rgb24_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv420_rgba_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv420_bgra_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv420_argb_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv420_abgr_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_YUY2 ||
        src_format == SDL_PIXELFORMAT_UYVY ||
        src_format == SDL_PIXELFORMAT_YVYU) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuv422_rgb565_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuv422_rgb24_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv422_rgba_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv422_bgra_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv422_argb_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv422_abgr_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_NV12 ||
        src_format == SDL_PIXELFORMAT_NV21) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuvnv12_rgb565_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuvnv12_rgb24_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuvnv12_rgba_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuvnv12_bgra_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuvnv12_argb_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuvnv12_abgr_sseu(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }
    return false;
}
#else
static bool yuv_rgb_sse(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    return false;
}
#endif

#ifdef SDL_LSX_INTRINSICS
static bool yuv_rgb_lsx(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    if (!SDL_HasLSX()) {
        return false;
    }
    if (src_format == SDL_PIXELFORMAT_YV12 ||
        src_format == SDL_PIXELFORMAT_IYUV) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB24:
            yuv420_rgb24_lsx(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv420_rgba_lsx(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv420_bgra_lsx(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv420_argb_lsx(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv420_abgr_lsx(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }
    return false;
}
#else
static bool yuv_rgb_lsx(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    return false;
}
#endif

static bool yuv_rgb_std(
    SDL_PixelFormat src_format, SDL_PixelFormat dst_format,
    Uint32 width, Uint32 height,
    const Uint8 *y, const Uint8 *u, const Uint8 *v, Uint32 y_stride, Uint32 uv_stride,
    Uint8 *rgb, Uint32 rgb_stride,
    YCbCrType yuv_type)
{
    if (src_format == SDL_PIXELFORMAT_YV12 ||
        src_format == SDL_PIXELFORMAT_IYUV) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuv420_rgb565_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuv420_rgb24_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv420_rgba_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv420_bgra_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv420_argb_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv420_abgr_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_I444) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv444_rgba_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv444_bgra_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv444_argb_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv444_abgr_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_YUY2 ||
        src_format == SDL_PIXELFORMAT_UYVY ||
        src_format == SDL_PIXELFORMAT_YVYU) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuv422_rgb565_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuv422_rgb24_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuv422_rgba_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuv422_bgra_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuv422_argb_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuv422_abgr_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_NV12 ||
        src_format == SDL_PIXELFORMAT_NV21) {

        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB565:
            yuvnv12_rgb565_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGB24:
            yuvnv12_rgb24_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_RGBA8888:
            yuvnv12_rgba_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_BGRA8888:
            yuvnv12_bgra_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_ARGB8888:
            yuvnv12_argb_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_ABGR8888:
            yuvnv12_abgr_std(width, height, y, u, v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_P010) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_XBGR2101010:
            yuvp010_xbgr2101010_std(width, height, (const uint16_t *)y, (const uint16_t *)u, (const uint16_t *)v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_I0FL) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB48:
            yuvi0fl_rgb48_std(width, height, (const uint16_t *)y, (const uint16_t *)u, (const uint16_t *)v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }

    if (src_format == SDL_PIXELFORMAT_I4FL) {
        switch (dst_format) {
        case SDL_PIXELFORMAT_RGB48:
            yuvi4fl_rgb48_std(width, height, (const uint16_t *)y, (const uint16_t *)u, (const uint16_t *)v, y_stride, uv_stride, rgb, rgb_stride, yuv_type);
            return true;
        default:
            break;
        }
    }
    return false;
}

// The RGB colorspace of pixels converted from YUV in the given colorspace
static SDL_Colorspace GetOutputRGBColorspace(SDL_Colorspace colorspace)
{
    if (SDL_COLORSPACETRANSFER(colorspace) == SDL_TRANSFER_CHARACTERISTICS_PQ) {
        return SDL_COLORSPACE_HDR10;
    }
    return SDL_COLORSPACE_SRGB;
}

static bool SDL_ConvertPixels_YUV_to_RGB_Intermediate(int width, int height,
                                                      SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                                                      SDL_PixelFormat tmp_format,
                                                      SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
    const SDL_Colorspace tmp_colorspace = GetOutputRGBColorspace(src_colorspace);
    size_t tmp_pitch_sz = 0;
    size_t tmp_size = 0;
    bool result;
    void *tmp;

    if (width <= 0 || height <= 0 ||
        !SDL_size_mul_check_overflow((size_t)width, (size_t)SDL_BYTESPERPIXEL(tmp_format), &tmp_pitch_sz) ||
        tmp_pitch_sz > (size_t)SDL_MAX_SINT32 ||
        !SDL_size_mul_check_overflow(tmp_pitch_sz, (size_t)height, &tmp_size)) {
        return SDL_OutOfMemory();
    }
    const int tmp_pitch = (int)tmp_pitch_sz;

    tmp = SDL_malloc(tmp_size);
    if (!tmp) {
        return false;
    }

    // convert src/src_format to tmp/tmp_format
    result = SDL_ConvertPixels_YUV_to_RGB(width, height, src_format, src_colorspace, src_properties, src, src_pitch, tmp_format, tmp_colorspace, src_properties, tmp, tmp_pitch);
    if (result) {
        // convert tmp/tmp_format to dst/RGB
        result = SDL_ConvertPixelsAndColorspace(width, height, tmp_format, tmp_colorspace, src_properties, tmp, tmp_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    }
    SDL_free(tmp);
    return result;
}

bool SDL_ConvertPixels_YUV_to_RGB(int width, int height,
                                  SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                                  SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
    const Uint8 *y = NULL;
    const Uint8 *u = NULL;
    const Uint8 *v = NULL;
    Uint32 y_stride = 0;
    Uint32 uv_stride = 0;
    YCbCrType yuv_type = YCBCR_601_LIMITED;
    SDL_PixelFormat tmp_format;

    if (width < 0) {
        return SDL_InvalidParamError("width");
    }
    if (height < 0) {
        return SDL_InvalidParamError("height");
    }
    if (dst_pitch < 0) {
        return SDL_InvalidParamError("dst_pitch");
    }

    if (!GetYUVPlanes(width, height, src_format, src, src_pitch, &y, &u, &v, &y_stride, &uv_stride)) {
        return false;
    }

    if (!GetYUVConversionType(src_colorspace, width, height, GetYUVBitsPerPixel(src_format), &yuv_type)) {
        return false;
    }

    // The conversion functions need at least one pixel
    if (width == 0 || height == 0) {
        return true;
    }

    if (!dst) {
        return SDL_InvalidParamError("dst");
    }
    {
        const size_t dst_bpp = (size_t)SDL_BYTESPERPIXEL(dst_format);
        if (dst_bpp > 0) {
            size_t min_dst_pitch = 0;
            if (!SDL_size_mul_check_overflow((size_t)width, dst_bpp, &min_dst_pitch) || (size_t)dst_pitch < min_dst_pitch) {
                return SDL_SetError("Destination pitch is too small, expected at least %" SDL_PRIu64, (Uint64)min_dst_pitch);
            }
        }
    }

    // The conversion functions step over whole samples to get to the next row
    if (!AreYUVSamplesAligned(src_format, src, src_pitch)) {
        bool result;
        void *tmp;
        size_t tmp_size, tmp_pitch;

        if (!SDL_CalculateYUVSize(src_format, width, height, &tmp_size, &tmp_pitch)) {
            return false;
        }
        tmp = SDL_malloc(tmp_size);
        if (!tmp) {
            return false;
        }
        result = SDL_ConvertPixels_YUV_to_YUV_Copy(width, height, src_format, src, src_pitch, tmp, (int)tmp_pitch) &&
                 SDL_ConvertPixels_YUV_to_RGB(width, height, src_format, src_colorspace, src_properties, tmp, (int)tmp_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
        SDL_free(tmp);
        return result;
    }

    if (src_format == SDL_PIXELFORMAT_P010) {
        tmp_format = SDL_PIXELFORMAT_XBGR2101010;
    } else if (src_format == SDL_PIXELFORMAT_I0FL || src_format == SDL_PIXELFORMAT_I4FL) {
        tmp_format = SDL_PIXELFORMAT_RGB48;
    } else {
        tmp_format = SDL_PromotePixelFormatTo8888(dst_format);
    }

    // The fast paths don't do colorspace conversion
    if (dst_colorspace != GetOutputRGBColorspace(src_colorspace)) {
        return SDL_ConvertPixels_YUV_to_RGB_Intermediate(width, height, src_format, src_colorspace, src_properties, src, src_pitch, tmp_format, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    }

    if (yuv_rgb_avx2(src_format, dst_format, width, height, y, u, v, y_stride, uv_stride, (Uint8 *)dst, dst_pitch, yuv_type)) {
        return true;
    }

    if (yuv_rgb_sse(src_format, dst_format, width, height, y, u, v, y_stride, uv_stride, (Uint8 *)dst, dst_pitch, yuv_type)) {
        return true;
    }

    if (yuv_rgb_lsx(src_format, dst_format, width, height, y, u, v, y_stride, uv_stride, (Uint8 *)dst, dst_pitch, yuv_type)) {
        return true;
    }

    if (yuv_rgb_std(src_format, dst_format, width, height, y, u, v, y_stride, uv_stride, (Uint8 *)dst, dst_pitch, yuv_type)) {
        return true;
    }

    // No fast path for the RGB format, instead convert using an intermediate buffer
    if (dst_format != tmp_format) {
        return SDL_ConvertPixels_YUV_to_RGB_Intermediate(width, height, src_format, src_colorspace, src_properties, src, src_pitch, tmp_format, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    }

    return SDL_SetError("Unsupported YUV conversion");
}

struct RGB2YUVFactors
{
    int y_offset;
    float y[3]; // Rfactor, Gfactor, Bfactor
    float u[3]; // Rfactor, Gfactor, Bfactor
    float v[3]; // Rfactor, Gfactor, Bfactor
};

static struct RGB2YUVFactors RGB2YUVFactorTables[] = {
    // ITU-T T.871 (JPEG)
    {
        0,
        { 0.2990f, 0.5870f, 0.1140f },
        { -0.1687f, -0.3313f, 0.5000f },
        { 0.5000f, -0.4187f, -0.0813f },
    },
    // ITU-R BT.601-7
    {
        16,
        { 0.2568f, 0.5041f, 0.0979f },
        { -0.1482f, -0.2910f, 0.4392f },
        { 0.4392f, -0.3678f, -0.0714f },
    },
    // ITU-R BT.709-6 full range
    {
        0,
        { 0.2126f, 0.7152f, 0.0722f },
        { -0.1141f, -0.3839f, 0.498f },
        { 0.498f, -0.4524f, -0.0457f },
    },
    // ITU-R BT.709-6
    {
        16,
        { 0.1826f, 0.6142f, 0.0620f },
        { -0.1006f, -0.3386f, 0.4392f },
        { 0.4392f, -0.3989f, -0.0403f },
    },
    // ITU-R BT.2020 10-bit full range
    {
        0,
        { 0.2627f, 0.6780f, 0.0593f },
        { -0.1395f, -0.3600f, 0.4995f },
        { 0.4995f, -0.4593f, -0.0402f },
    },
    // ITU-R BT.2020 10-bit limited range
    {
        16,
        { 0.2250f, 0.5806f, 0.0508f },
        { -0.1223f, -0.3156f, 0.4379f },
        { 0.4379f, -0.4027f, -0.0352f },
    },
};

SDL_COMPILE_TIME_ASSERT(RGB2YUVFactorTables_count, SDL_arraysize(RGB2YUVFactorTables) == 6);

SDL_FORCE_INLINE Uint32 ReadPixel32Unaligned(const Uint8 *row, size_t idx)
{
    Uint32 p;
    SDL_memcpy(&p, row + idx * sizeof(Uint32), sizeof(p));
    return p;
}

static bool GetRGB8888Shifts(SDL_PixelFormat format, int *r_shift, int *g_shift, int *b_shift)
{
    switch (format) {
    case SDL_PIXELFORMAT_ARGB8888:
    case SDL_PIXELFORMAT_XRGB8888:
        *r_shift = 16;
        *g_shift = 8;
        *b_shift = 0;
        return true;
    case SDL_PIXELFORMAT_ABGR8888:
    case SDL_PIXELFORMAT_XBGR8888:
        *r_shift = 0;
        *g_shift = 8;
        *b_shift = 16;
        return true;
    case SDL_PIXELFORMAT_RGBA8888:
    case SDL_PIXELFORMAT_RGBX8888:
        *r_shift = 24;
        *g_shift = 16;
        *b_shift = 8;
        return true;
    case SDL_PIXELFORMAT_BGRA8888:
    case SDL_PIXELFORMAT_BGRX8888:
        *r_shift = 8;
        *g_shift = 16;
        *b_shift = 24;
        return true;
    default:
        return false;
    }
}

#if defined(SDL_AVX2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
SDL_FORCE_INLINE Sint16 RoundQ15(float v)
{
    return (Sint16)(v >= 0.0f ? (int)(v * 32768.0f + 0.5f) : (int)(v * 32768.0f - 0.5f));
}

SDL_FORCE_INLINE __m256i SDL_TARGETING("avx2") MakeQ15CoeffVec(const float c[3], int r_byte, int g_byte, int b_byte)
{
    Sint16 arr[4] = { 0, 0, 0, 0 };
    Uint64 bits;
    arr[r_byte] = RoundQ15(c[0]);
    arr[g_byte] = RoundQ15(c[1]);
    arr[b_byte] = RoundQ15(c[2]);
    SDL_memcpy(&bits, arr, sizeof(bits));
    return _mm256_set1_epi64x((long long)bits);
}

SDL_FORCE_INLINE __m128i SDL_TARGETING("avx2") RGB16_DotQ15_ToU8(
    __m256i p0_lo, __m256i p0_hi, __m256i p1_lo, __m256i p1_hi, __m256i v_coeff, __m256i v_bias)
{
    const __m256i d0 = _mm256_srai_epi32(_mm256_add_epi32(
        _mm256_hadd_epi32(_mm256_madd_epi16(p0_lo, v_coeff), _mm256_madd_epi16(p0_hi, v_coeff)), v_bias), 15);
    const __m256i d1 = _mm256_srai_epi32(_mm256_add_epi32(
        _mm256_hadd_epi32(_mm256_madd_epi16(p1_lo, v_coeff), _mm256_madd_epi16(p1_hi, v_coeff)), v_bias), 15);
    const __m256i d16 = _mm256_permute4x64_epi64(_mm256_packs_epi32(d0, d1), 0xD8);
    return _mm_packus_epi16(_mm256_castsi256_si128(d16), _mm256_extracti128_si256(d16, 1));
}

SDL_FORCE_INLINE __m128i SDL_TARGETING("avx2") Avg8_UV_Q15_ToU8(
    __m256i avg0, __m256i avg1, __m256i v_cu, __m256i v_cv, __m256i v_uv_bias)
{
    const __m256i u32 = _mm256_permute4x64_epi64(_mm256_srai_epi32(_mm256_add_epi32(
        _mm256_hadd_epi32(_mm256_madd_epi16(avg0, v_cu), _mm256_madd_epi16(avg1, v_cu)), v_uv_bias), 15), 0xD8);
    const __m256i v32 = _mm256_permute4x64_epi64(_mm256_srai_epi32(_mm256_add_epi32(
        _mm256_hadd_epi32(_mm256_madd_epi16(avg0, v_cv), _mm256_madd_epi16(avg1, v_cv)), v_uv_bias), 15), 0xD8);
    const __m128i u16 = _mm_packs_epi32(_mm256_castsi256_si128(u32), _mm256_extracti128_si256(u32, 1));
    const __m128i v16 = _mm_packs_epi32(_mm256_castsi256_si128(v32), _mm256_extracti128_si256(v32, 1));
    return _mm_packus_epi16(u16, v16);
}

static bool SDL_TARGETING("avx2") SDL_ConvertPixels_RGB8888_to_YUV_AVX2(
    int width, int height, SDL_PixelFormat src_format, const void *src, int src_pitch,
    SDL_PixelFormat dst_format, void *dst, int dst_pitch, YCbCrType yuv_type,
    int r_shift, int g_shift, int b_shift)
{
    const struct RGB2YUVFactors *cvt = &RGB2YUVFactorTables[yuv_type];
    const int r_byte = r_shift >> 3;
    const int g_byte = g_shift >> 3;
    const int b_byte = b_shift >> 3;
    const __m256i v_cy = MakeQ15CoeffVec(cvt->y, r_byte, g_byte, b_byte);
    const __m256i v_cu = MakeQ15CoeffVec(cvt->u, r_byte, g_byte, b_byte);
    const __m256i v_cv = MakeQ15CoeffVec(cvt->v, r_byte, g_byte, b_byte);
    const __m256i v_y_bias = _mm256_set1_epi32((cvt->y_offset << 15) + 16384);
    const __m256i v_uv_bias = _mm256_set1_epi32((128 << 15) + 16384);
    const __m256i v_zero = _mm256_setzero_si256();
    (void)src_format;

#define MAKE_Y_SCALAR(r, g, b) (Uint8)SDL_clamp(((int)(cvt->y[0] * (r) + cvt->y[1] * (g) + cvt->y[2] * (b) + 0.5f) + cvt->y_offset), 0, 255)
#define MAKE_U_SCALAR(r, g, b) (Uint8)SDL_clamp((int)(cvt->u[0] * (r) + cvt->u[1] * (g) + cvt->u[2] * (b) + 128.5f), 0, 255)
#define MAKE_V_SCALAR(r, g, b) (Uint8)SDL_clamp((int)(cvt->v[0] * (r) + cvt->v[1] * (g) + cvt->v[2] * (b) + 128.5f), 0, 255)

    switch (dst_format) {
    case SDL_PIXELFORMAT_YV12:
    case SDL_PIXELFORMAT_IYUV:
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    {
        Uint8 *plane_y = NULL;
        Uint8 *plane_u = NULL;
        Uint8 *plane_v = NULL;
        Uint32 y_stride = 0, uv_stride = 0;
        const bool is_nv = (dst_format == SDL_PIXELFORMAT_NV12 || dst_format == SDL_PIXELFORMAT_NV21);
        const bool nv_swap = (dst_format == SDL_PIXELFORMAT_NV21);
        Uint8 *plane_uv = NULL;
        int j;

        if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                          (const Uint8 **)&plane_y, (const Uint8 **)&plane_u, (const Uint8 **)&plane_v,
                          &y_stride, &uv_stride)) {
            _mm256_zeroupper();
            return false;
        }
        plane_uv = nv_swap ? plane_v : plane_u;

        for (j = 0; j + 1 < height; j += 2) {
            const Uint8 *row0 = (const Uint8 *)src + (size_t)j * (size_t)src_pitch;
            const Uint8 *row1 = row0 + src_pitch;
            Uint8 *dst_y0 = plane_y + (size_t)j * (size_t)y_stride;
            Uint8 *dst_y1 = dst_y0 + y_stride;
            Uint8 *dst_u = plane_u + (size_t)(j >> 1) * (size_t)uv_stride;
            Uint8 *dst_v = plane_v + (size_t)(j >> 1) * (size_t)uv_stride;
            Uint8 *dst_uv = plane_uv + (size_t)(j >> 1) * (size_t)uv_stride;
            int x = 0;

            for (; x + 16 <= width; x += 16) {
                const __m256i r0_0 = _mm256_loadu_si256((const SDL_m256i_u *)(row0 + (size_t)x * 4u));
                const __m256i r0_1 = _mm256_loadu_si256((const SDL_m256i_u *)(row0 + (size_t)(x + 8) * 4u));
                const __m256i r1_0 = _mm256_loadu_si256((const SDL_m256i_u *)(row1 + (size_t)x * 4u));
                const __m256i r1_1 = _mm256_loadu_si256((const SDL_m256i_u *)(row1 + (size_t)(x + 8) * 4u));

                const __m256i r0_0_lo = _mm256_unpacklo_epi8(r0_0, v_zero);
                const __m256i r0_0_hi = _mm256_unpackhi_epi8(r0_0, v_zero);
                const __m256i r0_1_lo = _mm256_unpacklo_epi8(r0_1, v_zero);
                const __m256i r0_1_hi = _mm256_unpackhi_epi8(r0_1, v_zero);
                const __m256i r1_0_lo = _mm256_unpacklo_epi8(r1_0, v_zero);
                const __m256i r1_0_hi = _mm256_unpackhi_epi8(r1_0, v_zero);
                const __m256i r1_1_lo = _mm256_unpacklo_epi8(r1_1, v_zero);
                const __m256i r1_1_hi = _mm256_unpackhi_epi8(r1_1, v_zero);

                _mm_storeu_si128((SDL_m128i_u *)(dst_y0 + x), RGB16_DotQ15_ToU8(r0_0_lo, r0_0_hi, r0_1_lo, r0_1_hi, v_cy, v_y_bias));
                _mm_storeu_si128((SDL_m128i_u *)(dst_y1 + x), RGB16_DotQ15_ToU8(r1_0_lo, r1_0_hi, r1_1_lo, r1_1_hi, v_cy, v_y_bias));

                {
                    const __m256i v0_lo = _mm256_add_epi16(r0_0_lo, r1_0_lo);
                    const __m256i v0_hi = _mm256_add_epi16(r0_0_hi, r1_0_hi);
                    const __m256i v1_lo = _mm256_add_epi16(r0_1_lo, r1_1_lo);
                    const __m256i v1_hi = _mm256_add_epi16(r0_1_hi, r1_1_hi);
                    const __m256i avg0 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(v0_lo, v0_hi), _mm256_unpackhi_epi64(v0_lo, v0_hi)), 2);
                    const __m256i avg1 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(v1_lo, v1_hi), _mm256_unpackhi_epi64(v1_lo, v1_hi)), 2);
                    const __m128i uv8 = Avg8_UV_Q15_ToU8(avg0, avg1, v_cu, v_cv, v_uv_bias);
                    if (is_nv) {
                        const __m128i hi = _mm_srli_si128(uv8, 8);
                        const __m128i interleaved = nv_swap ? _mm_unpacklo_epi8(hi, uv8) : _mm_unpacklo_epi8(uv8, hi);
                        _mm_storeu_si128((SDL_m128i_u *)(dst_uv + x), interleaved);
                    } else {
                        _mm_storel_epi64((SDL_m128i_u *)(dst_u + (x >> 1)), uv8);
                        _mm_storel_epi64((SDL_m128i_u *)(dst_v + (x >> 1)), _mm_srli_si128(uv8, 8));
                    }
                }
            }

            for (; x + 1 < width; x += 2) {
                const Uint32 p00 = ReadPixel32Unaligned(row0, (size_t)x);
                const Uint32 p01 = ReadPixel32Unaligned(row0, (size_t)(x + 1));
                const Uint32 p10 = ReadPixel32Unaligned(row1, (size_t)x);
                const Uint32 p11 = ReadPixel32Unaligned(row1, (size_t)(x + 1));
                const Uint32 r00 = (p00 >> r_shift) & 0xFFu, g00 = (p00 >> g_shift) & 0xFFu, b00 = (p00 >> b_shift) & 0xFFu;
                const Uint32 r01 = (p01 >> r_shift) & 0xFFu, g01 = (p01 >> g_shift) & 0xFFu, b01 = (p01 >> b_shift) & 0xFFu;
                const Uint32 r10 = (p10 >> r_shift) & 0xFFu, g10 = (p10 >> g_shift) & 0xFFu, b10 = (p10 >> b_shift) & 0xFFu;
                const Uint32 r11 = (p11 >> r_shift) & 0xFFu, g11 = (p11 >> g_shift) & 0xFFu, b11 = (p11 >> b_shift) & 0xFFu;
                const Uint32 r = (r00 + r01 + r10 + r11) >> 2;
                const Uint32 g = (g00 + g01 + g10 + g11) >> 2;
                const Uint32 b = (b00 + b01 + b10 + b11) >> 2;
                dst_y0[x] = MAKE_Y_SCALAR(r00, g00, b00);
                dst_y0[x + 1] = MAKE_Y_SCALAR(r01, g01, b01);
                dst_y1[x] = MAKE_Y_SCALAR(r10, g10, b10);
                dst_y1[x + 1] = MAKE_Y_SCALAR(r11, g11, b11);
                if (is_nv) {
                    if (nv_swap) {
                        dst_uv[x] = MAKE_V_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_U_SCALAR(r, g, b);
                    } else {
                        dst_uv[x] = MAKE_U_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_V_SCALAR(r, g, b);
                    }
                } else {
                    dst_u[x >> 1] = MAKE_U_SCALAR(r, g, b);
                    dst_v[x >> 1] = MAKE_V_SCALAR(r, g, b);
                }
            }
            if (x < width) {
                const Uint32 p00 = ReadPixel32Unaligned(row0, (size_t)x);
                const Uint32 p10 = ReadPixel32Unaligned(row1, (size_t)x);
                const Uint32 r00 = (p00 >> r_shift) & 0xFFu, g00 = (p00 >> g_shift) & 0xFFu, b00 = (p00 >> b_shift) & 0xFFu;
                const Uint32 r10 = (p10 >> r_shift) & 0xFFu, g10 = (p10 >> g_shift) & 0xFFu, b10 = (p10 >> b_shift) & 0xFFu;
                const Uint32 r = (r00 + r10) >> 1;
                const Uint32 g = (g00 + g10) >> 1;
                const Uint32 b = (b00 + b10) >> 1;
                dst_y0[x] = MAKE_Y_SCALAR(r00, g00, b00);
                dst_y1[x] = MAKE_Y_SCALAR(r10, g10, b10);
                if (is_nv) {
                    if (nv_swap) {
                        dst_uv[x] = MAKE_V_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_U_SCALAR(r, g, b);
                    } else {
                        dst_uv[x] = MAKE_U_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_V_SCALAR(r, g, b);
                    }
                } else {
                    dst_u[x >> 1] = MAKE_U_SCALAR(r, g, b);
                    dst_v[x >> 1] = MAKE_V_SCALAR(r, g, b);
                }
            }
        }

        if (height & 1) {
            const Uint8 *row0 = (const Uint8 *)src + (size_t)j * (size_t)src_pitch;
            Uint8 *dst_y0 = plane_y + (size_t)j * (size_t)y_stride;
            Uint8 *dst_u = plane_u + (size_t)(j >> 1) * (size_t)uv_stride;
            Uint8 *dst_v = plane_v + (size_t)(j >> 1) * (size_t)uv_stride;
            Uint8 *dst_uv = plane_uv + (size_t)(j >> 1) * (size_t)uv_stride;
            int x = 0;

            for (; x + 16 <= width; x += 16) {
                const __m256i r0_0 = _mm256_loadu_si256((const SDL_m256i_u *)(row0 + (size_t)x * 4u));
                const __m256i r0_1 = _mm256_loadu_si256((const SDL_m256i_u *)(row0 + (size_t)(x + 8) * 4u));
                const __m256i p0_lo = _mm256_unpacklo_epi8(r0_0, v_zero);
                const __m256i p0_hi = _mm256_unpackhi_epi8(r0_0, v_zero);
                const __m256i p1_lo = _mm256_unpacklo_epi8(r0_1, v_zero);
                const __m256i p1_hi = _mm256_unpackhi_epi8(r0_1, v_zero);

                _mm_storeu_si128((SDL_m128i_u *)(dst_y0 + x), RGB16_DotQ15_ToU8(p0_lo, p0_hi, p1_lo, p1_hi, v_cy, v_y_bias));
                {
                    const __m256i avg0 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(p0_lo, p0_hi), _mm256_unpackhi_epi64(p0_lo, p0_hi)), 1);
                    const __m256i avg1 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(p1_lo, p1_hi), _mm256_unpackhi_epi64(p1_lo, p1_hi)), 1);
                    const __m128i uv8 = Avg8_UV_Q15_ToU8(avg0, avg1, v_cu, v_cv, v_uv_bias);
                    if (is_nv) {
                        const __m128i hi = _mm_srli_si128(uv8, 8);
                        const __m128i interleaved = nv_swap ? _mm_unpacklo_epi8(hi, uv8) : _mm_unpacklo_epi8(uv8, hi);
                        _mm_storeu_si128((SDL_m128i_u *)(dst_uv + x), interleaved);
                    } else {
                        _mm_storel_epi64((SDL_m128i_u *)(dst_u + (x >> 1)), uv8);
                        _mm_storel_epi64((SDL_m128i_u *)(dst_v + (x >> 1)), _mm_srli_si128(uv8, 8));
                    }
                }
            }
            for (; x + 1 < width; x += 2) {
                const Uint32 p00 = ReadPixel32Unaligned(row0, (size_t)x);
                const Uint32 p01 = ReadPixel32Unaligned(row0, (size_t)(x + 1));
                const Uint32 r00 = (p00 >> r_shift) & 0xFFu, g00 = (p00 >> g_shift) & 0xFFu, b00 = (p00 >> b_shift) & 0xFFu;
                const Uint32 r01 = (p01 >> r_shift) & 0xFFu, g01 = (p01 >> g_shift) & 0xFFu, b01 = (p01 >> b_shift) & 0xFFu;
                const Uint32 r = (r00 + r01) >> 1;
                const Uint32 g = (g00 + g01) >> 1;
                const Uint32 b = (b00 + b01) >> 1;
                dst_y0[x] = MAKE_Y_SCALAR(r00, g00, b00);
                dst_y0[x + 1] = MAKE_Y_SCALAR(r01, g01, b01);
                if (is_nv) {
                    if (nv_swap) {
                        dst_uv[x] = MAKE_V_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_U_SCALAR(r, g, b);
                    } else {
                        dst_uv[x] = MAKE_U_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_V_SCALAR(r, g, b);
                    }
                } else {
                    dst_u[x >> 1] = MAKE_U_SCALAR(r, g, b);
                    dst_v[x >> 1] = MAKE_V_SCALAR(r, g, b);
                }
            }
            if (x < width) {
                const Uint32 p00 = ReadPixel32Unaligned(row0, (size_t)x);
                const Uint32 r = (p00 >> r_shift) & 0xFFu, g = (p00 >> g_shift) & 0xFFu, b = (p00 >> b_shift) & 0xFFu;
                dst_y0[x] = MAKE_Y_SCALAR(r, g, b);
                if (is_nv) {
                    if (nv_swap) {
                        dst_uv[x] = MAKE_V_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_U_SCALAR(r, g, b);
                    } else {
                        dst_uv[x] = MAKE_U_SCALAR(r, g, b);
                        dst_uv[x + 1] = MAKE_V_SCALAR(r, g, b);
                    }
                } else {
                    dst_u[x >> 1] = MAKE_U_SCALAR(r, g, b);
                    dst_v[x >> 1] = MAKE_V_SCALAR(r, g, b);
                }
            }
        }
        _mm256_zeroupper();
        return true;
    }

    case SDL_PIXELFORMAT_I444:
    {
        Uint8 *plane_y = NULL;
        Uint8 *plane_u = NULL;
        Uint8 *plane_v = NULL;
        Uint32 y_stride = 0, uv_stride = 0;

        if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                          (const Uint8 **)&plane_y, (const Uint8 **)&plane_u, (const Uint8 **)&plane_v,
                          &y_stride, &uv_stride)) {
            _mm256_zeroupper();
            return false;
        }

        for (int j = 0; j < height; j++) {
            const Uint8 *row = (const Uint8 *)src + (size_t)j * (size_t)src_pitch;
            Uint8 *dst_y = plane_y + (size_t)j * (size_t)y_stride;
            Uint8 *dst_u = plane_u + (size_t)j * (size_t)uv_stride;
            Uint8 *dst_v = plane_v + (size_t)j * (size_t)uv_stride;
            int x = 0;

            for (; x + 16 <= width; x += 16) {
                const __m256i p0 = _mm256_loadu_si256((const SDL_m256i_u *)(row + (size_t)x * 4u));
                const __m256i p1 = _mm256_loadu_si256((const SDL_m256i_u *)(row + (size_t)(x + 8) * 4u));
                const __m256i p0_lo = _mm256_unpacklo_epi8(p0, v_zero);
                const __m256i p0_hi = _mm256_unpackhi_epi8(p0, v_zero);
                const __m256i p1_lo = _mm256_unpacklo_epi8(p1, v_zero);
                const __m256i p1_hi = _mm256_unpackhi_epi8(p1, v_zero);

                _mm_storeu_si128((SDL_m128i_u *)(dst_y + x), RGB16_DotQ15_ToU8(p0_lo, p0_hi, p1_lo, p1_hi, v_cy, v_y_bias));
                _mm_storeu_si128((SDL_m128i_u *)(dst_u + x), RGB16_DotQ15_ToU8(p0_lo, p0_hi, p1_lo, p1_hi, v_cu, v_uv_bias));
                _mm_storeu_si128((SDL_m128i_u *)(dst_v + x), RGB16_DotQ15_ToU8(p0_lo, p0_hi, p1_lo, p1_hi, v_cv, v_uv_bias));
            }
            for (; x < width; x++) {
                const Uint32 p = ReadPixel32Unaligned(row, (size_t)x);
                const Uint32 r = (p >> r_shift) & 0xFFu, g = (p >> g_shift) & 0xFFu, b = (p >> b_shift) & 0xFFu;
                dst_y[x] = MAKE_Y_SCALAR(r, g, b);
                dst_u[x] = MAKE_U_SCALAR(r, g, b);
                dst_v[x] = MAKE_V_SCALAR(r, g, b);
            }
        }
        _mm256_zeroupper();
        return true;
    }

    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
    {
        const size_t row_size = 4u * (((size_t)width + 1u) / 2u);
        const __m128i mask_ff128 = _mm_set1_epi16(0x00FF);
        const __m128i zero128 = _mm_setzero_si128();

        if ((size_t)dst_pitch < row_size) {
            _mm256_zeroupper();
            return SDL_SetError("Destination pitch is too small, expected at least %" SDL_PRIu64, (Uint64)row_size);
        }

        for (int j = 0; j < height; j++) {
            const Uint8 *row = (const Uint8 *)src + (size_t)j * (size_t)src_pitch;
            Uint8 *dst_row = (Uint8 *)dst + (size_t)j * (size_t)dst_pitch;
            int x = 0;

            for (; x + 16 <= width; x += 16) {
                const __m256i p0 = _mm256_loadu_si256((const SDL_m256i_u *)(row + (size_t)x * 4u));
                const __m256i p1 = _mm256_loadu_si256((const SDL_m256i_u *)(row + (size_t)(x + 8) * 4u));
                const __m256i p0_lo = _mm256_unpacklo_epi8(p0, v_zero);
                const __m256i p0_hi = _mm256_unpackhi_epi8(p0, v_zero);
                const __m256i p1_lo = _mm256_unpacklo_epi8(p1, v_zero);
                const __m256i p1_hi = _mm256_unpackhi_epi8(p1, v_zero);

                const __m128i y8 = RGB16_DotQ15_ToU8(p0_lo, p0_hi, p1_lo, p1_hi, v_cy, v_y_bias);
                const __m256i avg0 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(p0_lo, p0_hi), _mm256_unpackhi_epi64(p0_lo, p0_hi)), 1);
                const __m256i avg1 = _mm256_srli_epi16(_mm256_add_epi16(_mm256_unpacklo_epi64(p1_lo, p1_hi), _mm256_unpackhi_epi64(p1_lo, p1_hi)), 1);
                const __m128i uv8 = Avg8_UV_Q15_ToU8(avg0, avg1, v_cu, v_cv, v_uv_bias);
                const __m128i u8 = uv8;
                const __m128i v8 = _mm_srli_si128(uv8, 8);
                const __m128i y_even = _mm_packus_epi16(_mm_and_si128(y8, mask_ff128), zero128);
                const __m128i y_odd = _mm_packus_epi16(_mm_srli_epi16(y8, 8), zero128);
                __m128i c01, c23;
                if (dst_format == SDL_PIXELFORMAT_YUY2) {
                    c01 = _mm_unpacklo_epi8(y_even, u8);
                    c23 = _mm_unpacklo_epi8(y_odd, v8);
                } else if (dst_format == SDL_PIXELFORMAT_UYVY) {
                    c01 = _mm_unpacklo_epi8(u8, y_even);
                    c23 = _mm_unpacklo_epi8(v8, y_odd);
                } else {
                    c01 = _mm_unpacklo_epi8(y_even, v8);
                    c23 = _mm_unpacklo_epi8(y_odd, u8);
                }
                _mm_storeu_si128((SDL_m128i_u *)(dst_row + (size_t)x * 2u), _mm_unpacklo_epi16(c01, c23));
                _mm_storeu_si128((SDL_m128i_u *)(dst_row + (size_t)x * 2u + 16u), _mm_unpackhi_epi16(c01, c23));
            }
            for (; x + 1 < width; x += 2) {
                const Uint32 p0 = ReadPixel32Unaligned(row, (size_t)x);
                const Uint32 p1 = ReadPixel32Unaligned(row, (size_t)(x + 1));
                const Uint32 r0 = (p0 >> r_shift) & 0xFFu, g0 = (p0 >> g_shift) & 0xFFu, b0 = (p0 >> b_shift) & 0xFFu;
                const Uint32 r1 = (p1 >> r_shift) & 0xFFu, g1 = (p1 >> g_shift) & 0xFFu, b1 = (p1 >> b_shift) & 0xFFu;
                const Uint32 R = (r0 + r1) >> 1, G = (g0 + g1) >> 1, B = (b0 + b1) >> 1;
                Uint8 *out = dst_row + (size_t)x * 2u;
                if (dst_format == SDL_PIXELFORMAT_YUY2) {
                    out[0] = MAKE_Y_SCALAR(r0, g0, b0);
                    out[1] = MAKE_U_SCALAR(R, G, B);
                    out[2] = MAKE_Y_SCALAR(r1, g1, b1);
                    out[3] = MAKE_V_SCALAR(R, G, B);
                } else if (dst_format == SDL_PIXELFORMAT_UYVY) {
                    out[0] = MAKE_U_SCALAR(R, G, B);
                    out[1] = MAKE_Y_SCALAR(r0, g0, b0);
                    out[2] = MAKE_V_SCALAR(R, G, B);
                    out[3] = MAKE_Y_SCALAR(r1, g1, b1);
                } else {
                    out[0] = MAKE_Y_SCALAR(r0, g0, b0);
                    out[1] = MAKE_V_SCALAR(R, G, B);
                    out[2] = MAKE_Y_SCALAR(r1, g1, b1);
                    out[3] = MAKE_U_SCALAR(R, G, B);
                }
            }
            if (x < width) {
                const Uint32 p0 = ReadPixel32Unaligned(row, (size_t)x);
                const Uint32 r = (p0 >> r_shift) & 0xFFu, g = (p0 >> g_shift) & 0xFFu, b = (p0 >> b_shift) & 0xFFu;
                Uint8 *out = dst_row + (size_t)x * 2u;
                const Uint8 Y = MAKE_Y_SCALAR(r, g, b);
                const Uint8 U = MAKE_U_SCALAR(r, g, b);
                const Uint8 V = MAKE_V_SCALAR(r, g, b);
                if (dst_format == SDL_PIXELFORMAT_YUY2) {
                    out[0] = Y; out[1] = U; out[2] = Y; out[3] = V;
                } else if (dst_format == SDL_PIXELFORMAT_UYVY) {
                    out[0] = U; out[1] = Y; out[2] = V; out[3] = Y;
                } else {
                    out[0] = Y; out[1] = V; out[2] = Y; out[3] = U;
                }
            }
        }
        _mm256_zeroupper();
        return true;
    }

    default:
        _mm256_zeroupper();
        return SDL_SetError("Unsupported YUV destination format: %s", SDL_GetPixelFormatName(dst_format));
    }

#undef MAKE_Y_SCALAR
#undef MAKE_U_SCALAR
#undef MAKE_V_SCALAR
}
#endif

static bool SDL_ConvertPixels_RGB8888_to_YUV(int width, int height, SDL_PixelFormat src_format, const void *src, int src_pitch, SDL_PixelFormat dst_format, void *dst, int dst_pitch, YCbCrType yuv_type)
{
    int r_shift = 16, g_shift = 8, b_shift = 0;
    if (!GetRGB8888Shifts(src_format, &r_shift, &g_shift, &b_shift)) {
        return SDL_SetError("Unsupported RGB source format: %s", SDL_GetPixelFormatName(src_format));
    }

#if defined(SDL_AVX2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (SDL_HasAVX2() && width >= 16) {
        return SDL_ConvertPixels_RGB8888_to_YUV_AVX2(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch, yuv_type, r_shift, g_shift, b_shift);
    }
#endif

    const ptrdiff_t src_pitch_x_2 = (ptrdiff_t)src_pitch * 2;
    const int height_half = height / 2;
    const int height_remainder = (height & 0x1);
    const int width_half = width / 2;
    const int width_remainder = (width & 0x1);
    int i, j;

    const struct RGB2YUVFactors *cvt = &RGB2YUVFactorTables[yuv_type];

#define MAKE_Y(r, g, b) (Uint8)SDL_clamp(((int)(cvt->y[0] * (r) + cvt->y[1] * (g) + cvt->y[2] * (b) + 0.5f) + cvt->y_offset), 0, 255)
#define MAKE_U(r, g, b) (Uint8)SDL_clamp((int)(cvt->u[0] * (r) + cvt->u[1] * (g) + cvt->u[2] * (b) + 128.5f), 0, 255)
#define MAKE_V(r, g, b) (Uint8)SDL_clamp((int)(cvt->v[0] * (r) + cvt->v[1] * (g) + cvt->v[2] * (b) + 128.5f), 0, 255)

#define READ_2x2_PIXELS                                                                                                            \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));                                                             \
    const Uint32 p2 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i + 1));                                                         \
    const Uint32 p3 = ReadPixel32Unaligned(next_row, (size_t)(2 * i));                                                             \
    const Uint32 p4 = ReadPixel32Unaligned(next_row, (size_t)(2 * i + 1));                                                         \
    const Uint32 r = (((p1 >> r_shift) & 0xFFu) + ((p2 >> r_shift) & 0xFFu) + ((p3 >> r_shift) & 0xFFu) + ((p4 >> r_shift) & 0xFFu)) >> 2; \
    const Uint32 g = (((p1 >> g_shift) & 0xFFu) + ((p2 >> g_shift) & 0xFFu) + ((p3 >> g_shift) & 0xFFu) + ((p4 >> g_shift) & 0xFFu)) >> 2; \
    const Uint32 b = (((p1 >> b_shift) & 0xFFu) + ((p2 >> b_shift) & 0xFFu) + ((p3 >> b_shift) & 0xFFu) + ((p4 >> b_shift) & 0xFFu)) >> 2

#define READ_2x1_PIXELS                                                                           \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));                            \
    const Uint32 p2 = ReadPixel32Unaligned(next_row, (size_t)(2 * i));                            \
    const Uint32 r = (((p1 >> r_shift) & 0xFFu) + ((p2 >> r_shift) & 0xFFu)) >> 1;                \
    const Uint32 g = (((p1 >> g_shift) & 0xFFu) + ((p2 >> g_shift) & 0xFFu)) >> 1;                \
    const Uint32 b = (((p1 >> b_shift) & 0xFFu) + ((p2 >> b_shift) & 0xFFu)) >> 1

#define READ_1x2_PIXELS                                                                           \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));                            \
    const Uint32 p2 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i + 1));                        \
    const Uint32 r = (((p1 >> r_shift) & 0xFFu) + ((p2 >> r_shift) & 0xFFu)) >> 1;                \
    const Uint32 g = (((p1 >> g_shift) & 0xFFu) + ((p2 >> g_shift) & 0xFFu)) >> 1;                \
    const Uint32 b = (((p1 >> b_shift) & 0xFFu) + ((p2 >> b_shift) & 0xFFu)) >> 1

#define READ_1x1_PIXEL                                                         \
    const Uint32 p = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));          \
    const Uint32 r = (p >> r_shift) & 0xFFu;                                   \
    const Uint32 g = (p >> g_shift) & 0xFFu;                                   \
    const Uint32 b = (p >> b_shift) & 0xFFu

#define READ_TWO_RGB_PIXELS                                                    \
    const Uint32 p = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));          \
    const Uint32 r = (p >> r_shift) & 0xFFu;                                   \
    const Uint32 g = (p >> g_shift) & 0xFFu;                                   \
    const Uint32 b = (p >> b_shift) & 0xFFu;                                   \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i + 1));     \
    const Uint32 r1 = (p1 >> r_shift) & 0xFFu;                                 \
    const Uint32 g1 = (p1 >> g_shift) & 0xFFu;                                 \
    const Uint32 b1 = (p1 >> b_shift) & 0xFFu;                                 \
    const Uint32 R = (r + r1) >> 1;                                            \
    const Uint32 G = (g + g1) >> 1;                                            \
    const Uint32 B = (b + b1) >> 1

#define READ_ONE_RGB_PIXEL READ_1x1_PIXEL

    switch (dst_format) {
    case SDL_PIXELFORMAT_YV12:
    case SDL_PIXELFORMAT_IYUV:
    case SDL_PIXELFORMAT_I444:
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    {
        const Uint8 *curr_row, *next_row;

        Uint8 *plane_y;
        Uint8 *plane_u;
        Uint8 *plane_v;
        Uint8 *plane_interleaved_uv;
        Uint32 y_stride, uv_stride, y_skip, uv_skip;

        if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                          (const Uint8 **)&plane_y, (const Uint8 **)&plane_u, (const Uint8 **)&plane_v,
                          &y_stride, &uv_stride)) {
            return false;
        }

        plane_interleaved_uv = (dst_format == SDL_PIXELFORMAT_NV21) ? plane_v : plane_u;
        y_skip = (y_stride - (Uint32)width);

        curr_row = (const Uint8 *)src;

        // Write Y plane
        for (j = 0; j < height; j++) {
            for (i = 0; i < width; i++) {
                const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)i);
                const Uint32 r = (p1 >> r_shift) & 0xFFu;
                const Uint32 g = (p1 >> g_shift) & 0xFFu;
                const Uint32 b = (p1 >> b_shift) & 0xFFu;
                *plane_y++ = MAKE_Y(r, g, b);
            }
            plane_y += y_skip;
            curr_row += src_pitch;
        }

        curr_row = (const Uint8 *)src;
        next_row = (const Uint8 *)src;
        next_row += src_pitch;

        if (dst_format == SDL_PIXELFORMAT_YV12 || dst_format == SDL_PIXELFORMAT_IYUV) {
            // Write UV planes, not interleaved
            uv_skip = (uv_stride - (Uint32)((width + 1) / 2));
            for (j = 0; j < height_half; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_2x2_PIXELS;
                    *plane_u++ = MAKE_U(r, g, b);
                    *plane_v++ = MAKE_V(r, g, b);
                }
                if (width_remainder) {
                    READ_2x1_PIXELS;
                    *plane_u++ = MAKE_U(r, g, b);
                    *plane_v++ = MAKE_V(r, g, b);
                }
                plane_u += uv_skip;
                plane_v += uv_skip;
                curr_row += src_pitch_x_2;
                next_row += src_pitch_x_2;
            }
            if (height_remainder) {
                for (i = 0; i < width_half; i++) {
                    READ_1x2_PIXELS;
                    *plane_u++ = MAKE_U(r, g, b);
                    *plane_v++ = MAKE_V(r, g, b);
                }
                if (width_remainder) {
                    READ_1x1_PIXEL;
                    *plane_u++ = MAKE_U(r, g, b);
                    *plane_v++ = MAKE_V(r, g, b);
                }
                plane_u += uv_skip;
                plane_v += uv_skip;
            }
        } else if (dst_format == SDL_PIXELFORMAT_I444) {
            // Write UV planes, not interleaved
            uv_skip = (uv_stride - (Uint32)width);
            for (j = 0; j < height; j++) {
                for (i = 0; i < width; i++) {
                    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)i);
                    const Uint32 r = (p1 >> r_shift) & 0xFFu;
                    const Uint32 g = (p1 >> g_shift) & 0xFFu;
                    const Uint32 b = (p1 >> b_shift) & 0xFFu;
                    *plane_u++ = MAKE_U(r, g, b);
                    *plane_v++ = MAKE_V(r, g, b);
                }
                plane_u += uv_skip;
                plane_v += uv_skip;
                curr_row += src_pitch;
            }
        } else if (dst_format == SDL_PIXELFORMAT_NV12) {
            uv_skip = (uv_stride - (Uint32)(((width + 1) / 2) * 2));
            for (j = 0; j < height_half; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_2x2_PIXELS;
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                }
                if (width_remainder) {
                    READ_2x1_PIXELS;
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                }
                plane_interleaved_uv += uv_skip;
                curr_row += src_pitch_x_2;
                next_row += src_pitch_x_2;
            }
            if (height_remainder) {
                for (i = 0; i < width_half; i++) {
                    READ_1x2_PIXELS;
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                }
                if (width_remainder) {
                    READ_1x1_PIXEL;
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                }
            }
        } else /* dst_format == SDL_PIXELFORMAT_NV21 */ {
            uv_skip = (uv_stride - (Uint32)(((width + 1) / 2) * 2));
            for (j = 0; j < height_half; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_2x2_PIXELS;
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                }
                if (width_remainder) {
                    READ_2x1_PIXELS;
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                }
                plane_interleaved_uv += uv_skip;
                curr_row += src_pitch_x_2;
                next_row += src_pitch_x_2;
            }
            if (height_remainder) {
                for (i = 0; i < width_half; i++) {
                    READ_1x2_PIXELS;
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                }
                if (width_remainder) {
                    READ_1x1_PIXEL;
                    *plane_interleaved_uv++ = MAKE_V(r, g, b);
                    *plane_interleaved_uv++ = MAKE_U(r, g, b);
                }
            }
        }
    } break;

    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
    {
        const Uint8 *curr_row = (const Uint8 *)src;
        Uint8 *plane = (Uint8 *)dst;
        const size_t row_size = (4u * (((size_t)width + 1u) / 2u));
        size_t plane_skip;

        if ((size_t)dst_pitch < row_size) {
            return SDL_SetError("Destination pitch is too small, expected at least %" SDL_PRIu64, (Uint64)row_size);
        }
        plane_skip = ((size_t)dst_pitch - row_size);

        // Write YUV plane, packed
        if (dst_format == SDL_PIXELFORMAT_YUY2) {
            for (j = 0; j < height; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_TWO_RGB_PIXELS;
                    // Y U Y1 V
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_U(R, G, B);
                    *plane++ = MAKE_Y(r1, g1, b1);
                    *plane++ = MAKE_V(R, G, B);
                }
                if (width_remainder) {
                    READ_ONE_RGB_PIXEL;
                    // Y U Y V
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_U(r, g, b);
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_V(r, g, b);
                }
                plane += plane_skip;
                curr_row += src_pitch;
            }
        } else if (dst_format == SDL_PIXELFORMAT_UYVY) {
            for (j = 0; j < height; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_TWO_RGB_PIXELS;
                    // U Y V Y1
                    *plane++ = MAKE_U(R, G, B);
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_V(R, G, B);
                    *plane++ = MAKE_Y(r1, g1, b1);
                }
                if (width_remainder) {
                    READ_ONE_RGB_PIXEL;
                    // U Y V Y
                    *plane++ = MAKE_U(r, g, b);
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_V(r, g, b);
                    *plane++ = MAKE_Y(r, g, b);
                }
                plane += plane_skip;
                curr_row += src_pitch;
            }
        } else if (dst_format == SDL_PIXELFORMAT_YVYU) {
            for (j = 0; j < height; j++) {
                for (i = 0; i < width_half; i++) {
                    READ_TWO_RGB_PIXELS;
                    // Y V Y1 U
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_V(R, G, B);
                    *plane++ = MAKE_Y(r1, g1, b1);
                    *plane++ = MAKE_U(R, G, B);
                }
                if (width_remainder) {
                    READ_ONE_RGB_PIXEL;
                    // Y V Y U
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_V(r, g, b);
                    *plane++ = MAKE_Y(r, g, b);
                    *plane++ = MAKE_U(r, g, b);
                }
                plane += plane_skip;
                curr_row += src_pitch;
            }
        }
    } break;

    default:
        return SDL_SetError("Unsupported YUV destination format: %s", SDL_GetPixelFormatName(dst_format));
    }
#undef MAKE_Y
#undef MAKE_U
#undef MAKE_V
#undef READ_2x2_PIXELS
#undef READ_2x1_PIXELS
#undef READ_1x2_PIXELS
#undef READ_1x1_PIXEL
#undef READ_TWO_RGB_PIXELS
#undef READ_ONE_RGB_PIXEL
    return true;
}

static bool SDL_ConvertPixels_XBGR2101010_to_P010(int width, int height, const void *src, int src_pitch, SDL_PixelFormat dst_format, void *dst, int dst_pitch, YCbCrType yuv_type)
{
    const ptrdiff_t src_pitch_x_2 = (ptrdiff_t)src_pitch * 2;
    const int height_half = height / 2;
    const int height_remainder = (height & 0x1);
    const int width_half = width / 2;
    const int width_remainder = (width & 0x1);
    int i, j;

    const struct RGB2YUVFactors *cvt = &RGB2YUVFactorTables[yuv_type];

#define MAKE_Y(r, g, b) (Uint16)(SDL_clamp((int)(cvt->y[0] * (r) + cvt->y[1] * (g) + cvt->y[2] * (b) + 0.5f) + (cvt->y_offset << 2), 0, 1023) << 6)
#define MAKE_U(r, g, b) (Uint16)(SDL_clamp((int)(cvt->u[0] * (r) + cvt->u[1] * (g) + cvt->u[2] * (b) + 512.5f), 0, 1023) << 6)
#define MAKE_V(r, g, b) (Uint16)(SDL_clamp((int)(cvt->v[0] * (r) + cvt->v[1] * (g) + cvt->v[2] * (b) + 512.5f), 0, 1023) << 6)

#define READ_2x2_PIXELS                                                                                     \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));                                      \
    const Uint32 p2 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i + 1));                                  \
    const Uint32 p3 = ReadPixel32Unaligned(next_row, (size_t)(2 * i));                                      \
    const Uint32 p4 = ReadPixel32Unaligned(next_row, (size_t)(2 * i + 1));                                  \
    const Uint32 r = ((p1 & 0x000003ff) + (p2 & 0x000003ff) + (p3 & 0x000003ff) + (p4 & 0x000003ff)) >> 2;  \
    const Uint32 g = ((p1 & 0x000ffc00) + (p2 & 0x000ffc00) + (p3 & 0x000ffc00) + (p4 & 0x000ffc00)) >> 12; \
    const Uint32 b = ((p1 & 0x3ff00000) + (p2 & 0x3ff00000) + (p3 & 0x3ff00000) + (p4 & 0x3ff00000)) >> 22

#define READ_2x1_PIXELS                                             \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i)); \
    const Uint32 p2 = ReadPixel32Unaligned(next_row, (size_t)(2 * i)); \
    const Uint32 r = ((p1 & 0x000003ff) + (p2 & 0x000003ff)) >> 1;  \
    const Uint32 g = ((p1 & 0x000ffc00) + (p2 & 0x000ffc00)) >> 11; \
    const Uint32 b = ((p1 & 0x3ff00000) + (p2 & 0x3ff00000)) >> 21

#define READ_1x2_PIXELS                                                 \
    const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));  \
    const Uint32 p2 = ReadPixel32Unaligned(curr_row, (size_t)(2 * i + 1)); \
    const Uint32 r = ((p1 & 0x000003ff) + (p2 & 0x000003ff)) >> 1;      \
    const Uint32 g = ((p1 & 0x000ffc00) + (p2 & 0x000ffc00)) >> 11;     \
    const Uint32 b = ((p1 & 0x3ff00000) + (p2 & 0x3ff00000)) >> 21

#define READ_1x1_PIXEL                                                  \
    const Uint32 p = ReadPixel32Unaligned(curr_row, (size_t)(2 * i));   \
    const Uint32 r = (p & 0x000003ff);                                  \
    const Uint32 g = (p & 0x000ffc00) >> 10;                            \
    const Uint32 b = (p & 0x3ff00000) >> 20

    const Uint8 *curr_row, *next_row;

    const Uint8 *plane_y_bytes = NULL;
    const Uint8 *plane_u_bytes = NULL;
    const Uint8 *plane_v_bytes = NULL;
    Uint16 *plane_y = NULL;
    Uint16 *plane_interleaved_uv;
    Uint32 y_stride = 0, uv_stride = 0, y_skip, uv_skip;

    if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                      &plane_y_bytes, &plane_u_bytes, &plane_v_bytes,
                      &y_stride, &uv_stride)) {
        return false;
    }
    plane_y = (Uint16 *)(void *)plane_y_bytes;
    plane_interleaved_uv = (Uint16 *)(void *)plane_u_bytes;

    y_stride /= sizeof(Uint16);
    uv_stride /= sizeof(Uint16);

    y_skip = (y_stride - (Uint32)width);

    curr_row = (const Uint8 *)src;

    // Write Y plane
    for (j = 0; j < height; j++) {
        for (i = 0; i < width; i++) {
            const Uint32 p1 = ReadPixel32Unaligned(curr_row, (size_t)i);
            const Uint32 r = (p1 >>  0) & 0x03ff;
            const Uint32 g = (p1 >> 10) & 0x03ff;
            const Uint32 b = (p1 >> 20) & 0x03ff;
            *plane_y++ = MAKE_Y(r, g, b);
        }
        plane_y += y_skip;
        curr_row += src_pitch;
    }

    curr_row = (const Uint8 *)src;
    next_row = (const Uint8 *)src;
    next_row += src_pitch;

    uv_skip = (uv_stride - (Uint32)(((width + 1) / 2) * 2));
    for (j = 0; j < height_half; j++) {
        for (i = 0; i < width_half; i++) {
            READ_2x2_PIXELS;
            *plane_interleaved_uv++ = MAKE_U(r, g, b);
            *plane_interleaved_uv++ = MAKE_V(r, g, b);
        }
        if (width_remainder) {
            READ_2x1_PIXELS;
            *plane_interleaved_uv++ = MAKE_U(r, g, b);
            *plane_interleaved_uv++ = MAKE_V(r, g, b);
        }
        plane_interleaved_uv += uv_skip;
        curr_row += src_pitch_x_2;
        next_row += src_pitch_x_2;
    }
    if (height_remainder) {
        for (i = 0; i < width_half; i++) {
            READ_1x2_PIXELS;
            *plane_interleaved_uv++ = MAKE_U(r, g, b);
            *plane_interleaved_uv++ = MAKE_V(r, g, b);
        }
        if (width_remainder) {
            READ_1x1_PIXEL;
            *plane_interleaved_uv++ = MAKE_U(r, g, b);
            *plane_interleaved_uv++ = MAKE_V(r, g, b);
        }
    }

#undef MAKE_Y
#undef MAKE_U
#undef MAKE_V
#undef READ_2x2_PIXELS
#undef READ_2x1_PIXELS
#undef READ_1x2_PIXELS
#undef READ_1x1_PIXEL
    return true;
}

static bool IsSupportedRGBtoYUVDestFormat(SDL_PixelFormat dst_format)
{
    switch (dst_format) {
    case SDL_PIXELFORMAT_YV12:
    case SDL_PIXELFORMAT_IYUV:
    case SDL_PIXELFORMAT_I444:
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
    case SDL_PIXELFORMAT_P010:
        return true;
    default:
        return false;
    }
}

bool SDL_ConvertPixels_RGB_to_YUV(int width, int height,
                                  SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                                  SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
    YCbCrType yuv_type = YCBCR_601_LIMITED;
    int r_shift, g_shift, b_shift;

    if (width < 0) {
        return SDL_InvalidParamError("width");
    }
    if (height < 0) {
        return SDL_InvalidParamError("height");
    }
    if (src_pitch < 0) {
        return SDL_InvalidParamError("src_pitch");
    }
    if (!IsSupportedRGBtoYUVDestFormat(dst_format)) {
        return SDL_SetError("Unsupported YUV destination format: %s", SDL_GetPixelFormatName(dst_format));
    }
    if (!ValidateYUVPitch(width, height, dst_format, dst_pitch, "dst_pitch")) {
        return false;
    }
    if (!GetYUVConversionType(dst_colorspace, width, height, GetYUVBitsPerPixel(dst_format), &yuv_type)) {
        return false;
    }
    if (width == 0 || height == 0) {
        return true;
    }
    if (!src) {
        return SDL_InvalidParamError("src");
    }
    if (!dst) {
        return SDL_InvalidParamError("dst");
    }
    {
        const size_t src_bpp = (size_t)SDL_BYTESPERPIXEL(src_format);
        if (src_bpp > 0) {
            size_t min_src_pitch = 0;
            if (!SDL_size_mul_check_overflow((size_t)width, src_bpp, &min_src_pitch) || (size_t)src_pitch < min_src_pitch) {
                return SDL_SetError("Source pitch is too small, expected at least %" SDL_PRIu64, (Uint64)min_src_pitch);
            }
        }
    }

    const SDL_Colorspace rgb_colorspace = GetOutputRGBColorspace(dst_colorspace);

    // The conversion functions step over whole samples to get to the next row
    if (!AreYUVSamplesAligned(dst_format, dst, dst_pitch)) {
        bool result;
        void *tmp;
        size_t tmp_size, tmp_pitch;

        if (!SDL_CalculateYUVSize(dst_format, width, height, &tmp_size, &tmp_pitch)) {
            return false;
        }
        tmp = SDL_malloc(tmp_size);
        if (!tmp) {
            return false;
        }
        result = SDL_ConvertPixels_RGB_to_YUV(width, height, src_format, src_colorspace, src_properties, src, src_pitch, dst_format, dst_colorspace, dst_properties, tmp, (int)tmp_pitch) &&
                 SDL_ConvertPixels_YUV_to_YUV_Copy(width, height, dst_format, tmp, (int)tmp_pitch, dst, dst_pitch);
        SDL_free(tmp);
        return result;
    }

    if (dst_format == SDL_PIXELFORMAT_P010) {
        if ((src_format == SDL_PIXELFORMAT_XBGR2101010 || src_format == SDL_PIXELFORMAT_ABGR2101010) &&
            src_colorspace == rgb_colorspace) {
            return SDL_ConvertPixels_XBGR2101010_to_P010(width, height, src, src_pitch, dst_format, dst, dst_pitch, yuv_type);
        }

        // Convert to XBGR2101010 then P010
        bool result;
        void *tmp;
        size_t tmp_pitch_sz = 0;
        size_t tmp_size = 0;

        if (!SDL_size_mul_check_overflow((size_t)width, sizeof(Uint32), &tmp_pitch_sz) ||
            tmp_pitch_sz > (size_t)SDL_MAX_SINT32 ||
            !SDL_size_mul_check_overflow(tmp_pitch_sz, (size_t)height, &tmp_size)) {
            return SDL_OutOfMemory();
        }
        int tmp_pitch = (int)tmp_pitch_sz;

        tmp = SDL_malloc(tmp_size);
        if (!tmp) {
            return false;
        }

        // convert src/src_format to tmp/XBGR2101010
        result = SDL_ConvertPixelsAndColorspace(width, height, src_format, src_colorspace, src_properties, src, src_pitch, SDL_PIXELFORMAT_XBGR2101010, rgb_colorspace, dst_properties, tmp, tmp_pitch);
        if (!result) {
            SDL_free(tmp);
            return false;
        }

        // convert tmp/XBGR2101010 to dst/P010
        result = SDL_ConvertPixels_XBGR2101010_to_P010(width, height, tmp, tmp_pitch, dst_format, dst, dst_pitch, yuv_type);
        SDL_free(tmp);
        return result;
    }

    // Any packed 8888 RGB format directly to FOURCC (zero temp allocation)
    if (GetRGB8888Shifts(src_format, &r_shift, &g_shift, &b_shift) &&
        src_colorspace == rgb_colorspace) {
        return SDL_ConvertPixels_RGB8888_to_YUV(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch, yuv_type);
    }

    // Need an intermediate conversion to XRGB8888
    {
        bool result;
        void *tmp;
        size_t tmp_pitch_sz = 0;
        size_t tmp_size = 0;

        if (!SDL_size_mul_check_overflow((size_t)width, sizeof(Uint32), &tmp_pitch_sz) ||
            tmp_pitch_sz > (size_t)SDL_MAX_SINT32 ||
            !SDL_size_mul_check_overflow(tmp_pitch_sz, (size_t)height, &tmp_size)) {
            return SDL_OutOfMemory();
        }
        int tmp_pitch = (int)tmp_pitch_sz;

        tmp = SDL_malloc(tmp_size);
        if (!tmp) {
            return false;
        }

        // convert src/src_format to tmp/XRGB8888
        result = SDL_ConvertPixelsAndColorspace(width, height, src_format, src_colorspace, src_properties, src, src_pitch, SDL_PIXELFORMAT_XRGB8888, rgb_colorspace, dst_properties, tmp, tmp_pitch);
        if (!result) {
            SDL_free(tmp);
            return false;
        }

        // convert tmp/XRGB8888 to dst/FOURCC
        result = SDL_ConvertPixels_RGB8888_to_YUV(width, height, SDL_PIXELFORMAT_XRGB8888, tmp, tmp_pitch, dst_format, dst, dst_pitch, yuv_type);
        SDL_free(tmp);
        return result;
    }
}

static bool SDL_ConvertPixels_YUV_to_YUV_Copy(int width, int height, SDL_PixelFormat format, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    if (width <= 0 || height <= 0) {
        return true;
    }

    if (IsPlanar1x1Format(format)) {
        const size_t length = (size_t)width * (size_t)SDL_BYTESPERPIXEL(format);
        const size_t rows = (size_t)height * 3u;
        if (src_pitch == dst_pitch && (size_t)src_pitch == length) {
            SDL_memcpy(dst, src, length * rows);
        } else {
            const Uint8 *s = (const Uint8 *)src;
            Uint8 *d = (Uint8 *)dst;
            for (size_t i = rows; i--;) {
                SDL_memcpy(d, s, length);
                s += src_pitch;
                d += dst_pitch;
            }
        }
        return true;
    }

    if (IsPlanar2x2Format(format)) {
        const size_t bpp = (size_t)SDL_BYTESPERPIXEL(format);
        const size_t y_len = (size_t)width * bpp;
        const Uint8 *s = (const Uint8 *)src;
        Uint8 *d = (Uint8 *)dst;
        size_t uv_len, uv_rows, src_uv_pitch, dst_uv_pitch;

        if (format == SDL_PIXELFORMAT_YV12 ||
            format == SDL_PIXELFORMAT_IYUV ||
            format == SDL_PIXELFORMAT_I0FL) {
            uv_len = (((size_t)width + 1u) / 2u) * bpp;
            uv_rows = (((size_t)height + 1u) / 2u) * 2u;
            src_uv_pitch = ((((size_t)src_pitch / bpp) + 1u) / 2u) * bpp;
            dst_uv_pitch = ((((size_t)dst_pitch / bpp) + 1u) / 2u) * bpp;
        } else {
            uv_len = (((size_t)width + 1u) / 2u) * 2u * bpp;
            uv_rows = ((size_t)height + 1u) / 2u;
            src_uv_pitch = ((((size_t)src_pitch / bpp) + 1u) / 2u) * 2u * bpp;
            dst_uv_pitch = ((((size_t)dst_pitch / bpp) + 1u) / 2u) * 2u * bpp;
        }

        if (src_pitch == dst_pitch && (size_t)src_pitch == y_len && src_uv_pitch == dst_uv_pitch && src_uv_pitch == uv_len) {
            SDL_memcpy(d, s, y_len * (size_t)height + uv_len * uv_rows);
            return true;
        }

        if (src_pitch == dst_pitch && (size_t)src_pitch == y_len) {
            const size_t y_bytes = y_len * (size_t)height;
            SDL_memcpy(d, s, y_bytes);
            s += y_bytes;
            d += y_bytes;
        } else {
            for (int i = height; i--;) {
                SDL_memcpy(d, s, y_len);
                s += src_pitch;
                d += dst_pitch;
            }
        }

        if (src_uv_pitch == dst_uv_pitch && src_uv_pitch == uv_len) {
            SDL_memcpy(d, s, uv_len * uv_rows);
        } else {
            for (size_t i = uv_rows; i--;) {
                SDL_memcpy(d, s, uv_len);
                s += src_uv_pitch;
                d += dst_uv_pitch;
            }
        }
        return true;
    }

    if (IsPacked4Format(format)) {
        const size_t row_bytes = 4u * (((size_t)width + 1u) / 2u);
        if (src_pitch == dst_pitch && (size_t)src_pitch == row_bytes) {
            SDL_memcpy(dst, src, row_bytes * (size_t)height);
        } else {
            const Uint8 *s = (const Uint8 *)src;
            Uint8 *d = (Uint8 *)dst;
            for (int i = height; i--;) {
                SDL_memcpy(d, s, row_bytes);
                s += src_pitch;
                d += dst_pitch;
            }
        }
        return true;
    }

    return SDL_SetError("SDL_ConvertPixels_YUV_to_YUV_Copy: Unsupported YUV format: %s", SDL_GetPixelFormatName(format));
}

static bool SDL_ConvertPixels_SwapUVPlanes(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const int UVheight = (height + 1) / 2;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        const size_t UVpitch = ((size_t)dst_pitch + 1u) / 2u;
        Uint8 *tmp;
        Uint8 *row1 = (Uint8 *)dst;
        Uint8 *row2 = row1 + (size_t)UVheight * UVpitch;

        // Allocate a temporary row for the swap
        tmp = (Uint8 *)SDL_malloc(UVwidth);
        if (!tmp) {
            return false;
        }
        for (y = 0; y < UVheight; ++y) {
            SDL_memcpy(tmp, row1, UVwidth);
            SDL_memcpy(row1, row2, UVwidth);
            SDL_memcpy(row2, tmp, UVwidth);
            row1 += UVpitch;
            row2 += UVpitch;
        }
        SDL_free(tmp);
    } else {
        const Uint8 *srcUV;
        Uint8 *dstUV;
        const size_t srcUVPitch = ((size_t)src_pitch + 1u) / 2u;
        const size_t dstUVPitch = ((size_t)dst_pitch + 1u) / 2u;

        if (srcUVPitch == dstUVPitch && srcUVPitch == UVwidth) {
            const size_t plane_bytes = UVwidth * (size_t)UVheight;
            SDL_memcpy((Uint8 *)dst + plane_bytes, src, plane_bytes);
            SDL_memcpy(dst, (const Uint8 *)src + plane_bytes, plane_bytes);
        } else {
            // Copy the first plane
            srcUV = (const Uint8 *)src;
            dstUV = (Uint8 *)dst + (size_t)UVheight * dstUVPitch;
            for (y = 0; y < UVheight; ++y) {
                SDL_memcpy(dstUV, srcUV, UVwidth);
                srcUV += srcUVPitch;
                dstUV += dstUVPitch;
            }

            // Copy the second plane
            dstUV = (Uint8 *)dst;
            for (y = 0; y < UVheight; ++y) {
                SDL_memcpy(dstUV, srcUV, UVwidth);
                srcUV += srcUVPitch;
                dstUV += dstUVPitch;
            }
        }
    }
    return true;
}

#ifdef SDL_AVX2_INTRINSICS
static bool SDL_TARGETING("avx2") SDL_ConvertPixels_PackUVPlanes_to_NV_AVX2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = ((size_t)src_pitch + 1u) / 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth * 2u;
    const Uint8 *src1, *src2;
    Uint8 *dstUV;
    Uint8 *tmp = NULL;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        tmp = (Uint8 *)SDL_malloc(2u * UVheight * srcUVPitch);
        if (!tmp) {
            return false;
        }
        SDL_memcpy(tmp, src, 2u * UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        src2 = (const Uint8 *)src;
        src1 = src2 + UVheight * srcUVPitch;
    } else {
        src1 = (const Uint8 *)src;
        src2 = src1 + UVheight * srcUVPitch;
    }
    dstUV = (Uint8 *)dst;

    for (size_t y = UVheight; y--;) {
        size_t x = UVwidth;
        while (x >= 32) {
            const __m256i u = _mm256_loadu_si256((const SDL_m256i_u *)src1);
            const __m256i v = _mm256_loadu_si256((const SDL_m256i_u *)src2);
            const __m256i lo = _mm256_unpacklo_epi8(u, v);
            const __m256i hi = _mm256_unpackhi_epi8(u, v);
            _mm256_storeu_si256((SDL_m256i_u *)(dstUV + 0), _mm256_permute2x128_si256(lo, hi, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(dstUV + 32), _mm256_permute2x128_si256(lo, hi, 0x31));
            src1 += 32;
            src2 += 32;
            dstUV += 64;
            x -= 32;
        }
        while (x >= 16) {
            const __m128i u = _mm_loadu_si128((const SDL_m128i_u *)src1);
            const __m128i v = _mm_loadu_si128((const SDL_m128i_u *)src2);
            _mm_storeu_si128((SDL_m128i_u *)(dstUV + 0), _mm_unpacklo_epi8(u, v));
            _mm_storeu_si128((SDL_m128i_u *)(dstUV + 16), _mm_unpackhi_epi8(u, v));
            src1 += 16;
            src2 += 16;
            dstUV += 32;
            x -= 16;
        }
        while (x--) {
            *dstUV++ = *src1++;
            *dstUV++ = *src2++;
        }
        src1 += srcUVPitchLeft;
        src2 += srcUVPitchLeft;
        dstUV += dstUVPitchLeft;
    }

    _mm256_zeroupper();
    SDL_free(tmp);
    return true;
}

static bool SDL_TARGETING("avx2") SDL_ConvertPixels_SplitNV_to_UVPlanes_AVX2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth * 2u;
    const size_t dstUVPitch = ((size_t)dst_pitch + 1u) / 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth;
    const Uint8 *srcUV;
    Uint8 *dst1, *dst2;
    Uint8 *tmp = NULL;
    const __m256i mask256 = _mm256_set1_epi16(0x00FF);
    const __m128i mask128 = _mm_set1_epi16(0x00FF);

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        tmp = (Uint8 *)SDL_malloc(UVheight * srcUVPitch);
        if (!tmp) {
            return false;
        }
        SDL_memcpy(tmp, src, UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        dst2 = (Uint8 *)dst;
        dst1 = dst2 + UVheight * dstUVPitch;
    } else {
        dst1 = (Uint8 *)dst;
        dst2 = dst1 + UVheight * dstUVPitch;
    }
    srcUV = (const Uint8 *)src;

    for (size_t y = UVheight; y--;) {
        size_t x = UVwidth;
        while (x >= 32) {
            const __m256i uv0 = _mm256_loadu_si256((const SDL_m256i_u *)(srcUV + 0));
            const __m256i uv1 = _mm256_loadu_si256((const SDL_m256i_u *)(srcUV + 32));
            const __m256i u = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_and_si256(uv0, mask256), _mm256_and_si256(uv1, mask256)), 0xD8);
            const __m256i v = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_srli_epi16(uv0, 8), _mm256_srli_epi16(uv1, 8)), 0xD8);
            _mm256_storeu_si256((SDL_m256i_u *)dst1, u);
            _mm256_storeu_si256((SDL_m256i_u *)dst2, v);
            srcUV += 64;
            dst1 += 32;
            dst2 += 32;
            x -= 32;
        }
        while (x >= 16) {
            const __m128i uv0 = _mm_loadu_si128((const SDL_m128i_u *)(srcUV + 0));
            const __m128i uv1 = _mm_loadu_si128((const SDL_m128i_u *)(srcUV + 16));
            _mm_storeu_si128((SDL_m128i_u *)dst1, _mm_packus_epi16(_mm_and_si128(uv0, mask128), _mm_and_si128(uv1, mask128)));
            _mm_storeu_si128((SDL_m128i_u *)dst2, _mm_packus_epi16(_mm_srli_epi16(uv0, 8), _mm_srli_epi16(uv1, 8)));
            srcUV += 32;
            dst1 += 16;
            dst2 += 16;
            x -= 16;
        }
        while (x--) {
            *dst1++ = *srcUV++;
            *dst2++ = *srcUV++;
        }
        srcUV += srcUVPitchLeft;
        dst1 += dstUVPitchLeft;
        dst2 += dstUVPitchLeft;
    }

    _mm256_zeroupper();
    SDL_free(tmp);
    return true;
}

static bool SDL_TARGETING("avx2") SDL_ConvertPixels_SwapNV_AVX2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth * 2u;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth * 2u;
    const Uint8 *srcUV = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    Uint8 *dstUV = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;
    const __m256i swap_mask = _mm256_setr_epi8(
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14,
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);

    for (size_t y = UVheight; y--;) {
        size_t x = UVwidth;
        while (x >= 16) {
            const __m256i uv = _mm256_loadu_si256((const SDL_m256i_u *)srcUV);
            _mm256_storeu_si256((SDL_m256i_u *)dstUV, _mm256_shuffle_epi8(uv, swap_mask));
            srcUV += 32;
            dstUV += 32;
            x -= 16;
        }
        while (x--) {
            const Uint8 u = *srcUV++;
            const Uint8 v = *srcUV++;
            *dstUV++ = v;
            *dstUV++ = u;
        }
        srcUV += srcUVPitchLeft;
        dstUV += dstUVPitchLeft;
    }

    _mm256_zeroupper();
    return true;
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static bool SDL_TARGETING("sse2") SDL_ConvertPixels_PackUVPlanes_to_NV_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = ((size_t)src_pitch + 1u) / 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth * 2u;
    const Uint8 *src1, *src2;
    Uint8 *dstUV;
    Uint8 *tmp = NULL;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        // Need to make a copy of the buffer so we don't clobber it while converting
        tmp = (Uint8 *)SDL_malloc(2u * UVheight * srcUVPitch);
        if (tmp == NULL) {
            return false;
        }
        SDL_memcpy(tmp, src, 2u * UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        src2 = (const Uint8 *)src;
        src1 = src2 + UVheight * srcUVPitch;
    } else {
        src1 = (const Uint8 *)src;
        src2 = src1 + UVheight * srcUVPitch;
    }
    dstUV = (Uint8 *)dst;

    y = UVheight;
    while (y--) {
        x = UVwidth;
        while (x >= 16) {
            __m128i u = _mm_loadu_si128((const SDL_m128i_u *)src1);
            __m128i v = _mm_loadu_si128((const SDL_m128i_u *)src2);
            __m128i uv1 = _mm_unpacklo_epi8(u, v);
            __m128i uv2 = _mm_unpackhi_epi8(u, v);
            _mm_storeu_si128((SDL_m128i_u *)dstUV, uv1);
            _mm_storeu_si128((SDL_m128i_u *)(dstUV + 16), uv2);
            src1 += 16;
            src2 += 16;
            dstUV += 32;
            x -= 16;
        }
        while (x--) {
            *dstUV++ = *src1++;
            *dstUV++ = *src2++;
        }
        src1 += srcUVPitchLeft;
        src2 += srcUVPitchLeft;
        dstUV += dstUVPitchLeft;
    }

    if (tmp) {
        SDL_free(tmp);
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_SplitNV_to_UVPlanes_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth * 2u;
    const size_t dstUVPitch = ((size_t)dst_pitch + 1u) / 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth;
    const Uint8 *srcUV;
    Uint8 *dst1, *dst2;
    Uint8 *tmp = NULL;
    const __m128i mask = _mm_set1_epi16(0x00FF);

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        // Need to make a copy of the buffer so we don't clobber it while converting
        tmp = (Uint8 *)SDL_malloc(UVheight * srcUVPitch);
        if (tmp == NULL) {
            return false;
        }
        SDL_memcpy(tmp, src, UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        dst2 = (Uint8 *)dst;
        dst1 = dst2 + UVheight * dstUVPitch;
    } else {
        dst1 = (Uint8 *)dst;
        dst2 = dst1 + UVheight * dstUVPitch;
    }
    srcUV = (const Uint8 *)src;

    y = UVheight;
    while (y--) {
        x = UVwidth;
        while (x >= 16) {
            __m128i uv1 = _mm_loadu_si128((const SDL_m128i_u *)srcUV);
            __m128i uv2 = _mm_loadu_si128((const SDL_m128i_u *)(srcUV + 16));
            __m128i u1 = _mm_and_si128(uv1, mask);
            __m128i u2 = _mm_and_si128(uv2, mask);
            __m128i u = _mm_packus_epi16(u1, u2);
            __m128i v1 = _mm_srli_epi16(uv1, 8);
            __m128i v2 = _mm_srli_epi16(uv2, 8);
            __m128i v = _mm_packus_epi16(v1, v2);
            _mm_storeu_si128((SDL_m128i_u *)dst1, u);
            _mm_storeu_si128((SDL_m128i_u *)dst2, v);
            srcUV += 32;
            dst1 += 16;
            dst2 += 16;
            x -= 16;
        }
        while (x--) {
            *dst1++ = *srcUV++;
            *dst2++ = *srcUV++;
        }
        srcUV += srcUVPitchLeft;
        dst1 += dstUVPitchLeft;
        dst2 += dstUVPitchLeft;
    }

    if (tmp) {
        SDL_free(tmp);
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_SwapNV_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth * 2u;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth * 2u;
    const Uint8 *srcUV = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    Uint8 *dstUV = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    y = UVheight;
    while (y--) {
        x = UVwidth;
        while (x >= 8) {
            __m128i uv = _mm_loadu_si128((const SDL_m128i_u *)srcUV);
            __m128i v = _mm_slli_epi16(uv, 8);
            __m128i u = _mm_srli_epi16(uv, 8);
            __m128i vu = _mm_or_si128(v, u);
            _mm_storeu_si128((SDL_m128i_u *)dstUV, vu);
            srcUV += 16;
            dstUV += 16;
            x -= 8;
        }
        while (x--) {
            const Uint8 u = *srcUV++;
            const Uint8 v = *srcUV++;
            *dstUV++ = v;
            *dstUV++ = u;
        }
        srcUV += srcUVPitchLeft;
        dstUV += dstUVPitchLeft;
    }
    return true;
}
#endif

static bool SDL_ConvertPixels_PackUVPlanes_to_NV_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = ((size_t)src_pitch + 1u) / 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth * 2u;
    const Uint8 *src1, *src2;
    Uint8 *dstUV;
    Uint8 *tmp = NULL;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        // Need to make a copy of the buffer so we don't clobber it while converting
        tmp = (Uint8 *)SDL_malloc(2u * UVheight * srcUVPitch);
        if (!tmp) {
            return false;
        }
        SDL_memcpy(tmp, src, 2u * UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        src2 = (const Uint8 *)src;
        src1 = src2 + UVheight * srcUVPitch;
    } else {
        src1 = (const Uint8 *)src;
        src2 = src1 + UVheight * srcUVPitch;
    }
    dstUV = (Uint8 *)dst;

    y = UVheight;
    while (y--) {
        x = UVwidth;
        while (x--) {
            *dstUV++ = *src1++;
            *dstUV++ = *src2++;
        }
        src1 += srcUVPitchLeft;
        src2 += srcUVPitchLeft;
        dstUV += dstUVPitchLeft;
    }

    SDL_free(tmp);
    return true;
}

static bool SDL_ConvertPixels_SplitNV_to_UVPlanes_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t srcUVPitchLeft = srcUVPitch - UVwidth * 2u;
    const size_t dstUVPitch = ((size_t)dst_pitch + 1u) / 2u;
    const size_t dstUVPitchLeft = dstUVPitch - UVwidth;
    const Uint8 *srcUV;
    Uint8 *dst1, *dst2;
    Uint8 *tmp = NULL;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    if (src == dst) {
        // Need to make a copy of the buffer so we don't clobber it while converting
        tmp = (Uint8 *)SDL_malloc(UVheight * srcUVPitch);
        if (!tmp) {
            return false;
        }
        SDL_memcpy(tmp, src, UVheight * srcUVPitch);
        src = tmp;
    }

    if (reverseUV) {
        dst2 = (Uint8 *)dst;
        dst1 = dst2 + UVheight * dstUVPitch;
    } else {
        dst1 = (Uint8 *)dst;
        dst2 = dst1 + UVheight * dstUVPitch;
    }
    srcUV = (const Uint8 *)src;

    y = UVheight;
    while (y--) {
        x = UVwidth;
        while (x--) {
            *dst1++ = *srcUV++;
            *dst2++ = *srcUV++;
        }
        srcUV += srcUVPitchLeft;
        dst1 += dstUVPitchLeft;
        dst2 += dstUVPitchLeft;
    }

    SDL_free(tmp);
    return true;
}

static bool SDL_ConvertPixels_SwapNV_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    size_t x, y;
    const size_t UVwidth = ((size_t)width + 1u) / 2u;
    const size_t UVheight = ((size_t)height + 1u) / 2u;
    const size_t srcUVPitch = (((size_t)src_pitch + 1u) / 2u) * 2u;
    const size_t dstUVPitch = (((size_t)dst_pitch + 1u) / 2u) * 2u;

    // Skip the Y plane
    src = (const Uint8 *)src + (size_t)height * (size_t)src_pitch;
    dst = (Uint8 *)dst + (size_t)height * (size_t)dst_pitch;

    bool aligned = (((uintptr_t)src | (uintptr_t)dst) & 1) == 0;
    if (aligned) {
        const size_t srcUVPitchLeft = (srcUVPitch - UVwidth * 2u) / sizeof(Uint16);
        const size_t dstUVPitchLeft = (dstUVPitch - UVwidth * 2u) / sizeof(Uint16);
        const Uint16 *srcUV = (const Uint16 *)src;
        Uint16 *dstUV = (Uint16 *)dst;
        y = UVheight;
        while (y--) {
            x = UVwidth;
            while (x--) {
                *dstUV++ = SDL_Swap16(*srcUV++);
            }
            srcUV += srcUVPitchLeft;
            dstUV += dstUVPitchLeft;
        }
    } else {
        const size_t srcUVPitchLeft = (srcUVPitch - UVwidth * 2u);
        const size_t dstUVPitchLeft = (dstUVPitch - UVwidth * 2u);
        const Uint8 *srcUV = (const Uint8 *)src;
        Uint8 *dstUV = (Uint8 *)dst;
        y = UVheight;
        while (y--) {
            x = UVwidth;
            while (x--) {
                Uint8 u = *srcUV++;
                Uint8 v = *srcUV++;
                *dstUV++ = v;
                *dstUV++ = u;
            }
            srcUV += srcUVPitchLeft;
            dstUV += dstUVPitchLeft;
        }
    }
    return true;
}

static bool SDL_ConvertPixels_PackUVPlanes_to_NV(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_PackUVPlanes_to_NV_AVX2(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_PackUVPlanes_to_NV_SSE2(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
    }
#endif
    return SDL_ConvertPixels_PackUVPlanes_to_NV_std(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
}

static bool SDL_ConvertPixels_SplitNV_to_UVPlanes(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool reverseUV)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_SplitNV_to_UVPlanes_AVX2(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_SplitNV_to_UVPlanes_SSE2(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
    }
#endif
    return SDL_ConvertPixels_SplitNV_to_UVPlanes_std(width, height, src, src_pitch, dst, dst_pitch, reverseUV);
}

static bool SDL_ConvertPixels_SwapNV(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_SwapNV_AVX2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_SwapNV_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_SwapNV_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_Planar2x2_to_Planar2x2(int width, int height,
                                                     SDL_PixelFormat src_format, const void *src, int src_pitch,
                                                     SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    if (src != dst) {
        // Copy Y plane
        if (src_pitch == dst_pitch && src_pitch == width) {
            SDL_memcpy(dst, src, (size_t)height * (size_t)width);
        } else {
            int i;
            const Uint8 *srcY = (const Uint8 *)src;
            Uint8 *dstY = (Uint8 *)dst;
            for (i = height; i--;) {
                SDL_memcpy(dstY, srcY, (size_t)width);
                srcY += src_pitch;
                dstY += dst_pitch;
            }
        }
    }

    switch (src_format) {
    case SDL_PIXELFORMAT_YV12:
        switch (dst_format) {
        case SDL_PIXELFORMAT_IYUV:
            return SDL_ConvertPixels_SwapUVPlanes(width, height, src, src_pitch, dst, dst_pitch);
        case SDL_PIXELFORMAT_NV12:
            return SDL_ConvertPixels_PackUVPlanes_to_NV(width, height, src, src_pitch, dst, dst_pitch, true);
        case SDL_PIXELFORMAT_NV21:
            return SDL_ConvertPixels_PackUVPlanes_to_NV(width, height, src, src_pitch, dst, dst_pitch, false);
        default:
            break;
        }
        break;
    case SDL_PIXELFORMAT_IYUV:
        switch (dst_format) {
        case SDL_PIXELFORMAT_YV12:
            return SDL_ConvertPixels_SwapUVPlanes(width, height, src, src_pitch, dst, dst_pitch);
        case SDL_PIXELFORMAT_NV12:
            return SDL_ConvertPixels_PackUVPlanes_to_NV(width, height, src, src_pitch, dst, dst_pitch, false);
        case SDL_PIXELFORMAT_NV21:
            return SDL_ConvertPixels_PackUVPlanes_to_NV(width, height, src, src_pitch, dst, dst_pitch, true);
        default:
            break;
        }
        break;
    case SDL_PIXELFORMAT_NV12:
        switch (dst_format) {
        case SDL_PIXELFORMAT_YV12:
            return SDL_ConvertPixels_SplitNV_to_UVPlanes(width, height, src, src_pitch, dst, dst_pitch, true);
        case SDL_PIXELFORMAT_IYUV:
            return SDL_ConvertPixels_SplitNV_to_UVPlanes(width, height, src, src_pitch, dst, dst_pitch, false);
        case SDL_PIXELFORMAT_NV21:
            return SDL_ConvertPixels_SwapNV(width, height, src, src_pitch, dst, dst_pitch);
        default:
            break;
        }
        break;
    case SDL_PIXELFORMAT_NV21:
        switch (dst_format) {
        case SDL_PIXELFORMAT_YV12:
            return SDL_ConvertPixels_SplitNV_to_UVPlanes(width, height, src, src_pitch, dst, dst_pitch, false);
        case SDL_PIXELFORMAT_IYUV:
            return SDL_ConvertPixels_SplitNV_to_UVPlanes(width, height, src, src_pitch, dst, dst_pitch, true);
        case SDL_PIXELFORMAT_NV12:
            return SDL_ConvertPixels_SwapNV(width, height, src, src_pitch, dst, dst_pitch);
        default:
            break;
        }
        break;
    default:
        break;
    }
    return SDL_SetError("SDL_ConvertPixels_Planar2x2_to_Planar2x2: Unsupported YUV conversion: %s -> %s", SDL_GetPixelFormatName(src_format),
                        SDL_GetPixelFormatName(dst_format));
}

#ifdef SDL_AVX2_INTRINSICS
static bool SDL_TARGETING("avx2") SDL_ConvertPixels_Packed4_Shuffle_AVX2(
    int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch,
    char b0, char b1, char b2, char b3)
{
    const size_t YUVwidth = ((size_t)width + 1u) / 2u;
    const size_t srcYUVPitchLeft = (size_t)src_pitch - YUVwidth * 4u;
    const size_t dstYUVPitchLeft = (size_t)dst_pitch - YUVwidth * 4u;
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;
    const Uint32 pat = (Uint32)(Uint8)b0 |
                       ((Uint32)(Uint8)b1 << 8) |
                       ((Uint32)(Uint8)b2 << 16) |
                       ((Uint32)(Uint8)b3 << 24);
    const __m256i shuf = _mm256_add_epi8(
        _mm256_set1_epi32((int)pat),
        _mm256_setr_epi32(0x00000000, 0x04040404, 0x08080808, 0x0C0C0C0C,
                          0x00000000, 0x04040404, 0x08080808, 0x0C0C0C0C));

    for (int y = height; y--;) {
        size_t x = YUVwidth;
        while (x >= 8) {
            const __m256i v = _mm256_loadu_si256((const SDL_m256i_u *)srcYUV);
            _mm256_storeu_si256((SDL_m256i_u *)dstYUV, _mm256_shuffle_epi8(v, shuf));
            srcYUV += 32;
            dstYUV += 32;
            x -= 8;
        }
        while (x--) {
            const Uint8 s0 = srcYUV[0], s1 = srcYUV[1], s2 = srcYUV[2], s3 = srcYUV[3];
            const Uint8 s[4] = { s0, s1, s2, s3 };
            dstYUV[0] = s[(int)b0];
            dstYUV[1] = s[(int)b1];
            dstYUV[2] = s[(int)b2];
            dstYUV[3] = s[(int)b3];
            srcYUV += 4;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }

    _mm256_zeroupper();
    return true;
}
#endif

#ifdef SDL_SSE2_INTRINSICS
#define PACKED4_TO_PACKED4_ROW_SSE2(shuffle)                             \
    while (x >= 4) {                                                     \
        __m128i yuv = _mm_loadu_si128((const SDL_m128i_u *)srcYUV);      \
        __m128i lo = _mm_unpacklo_epi8(yuv, _mm_setzero_si128());        \
        __m128i hi = _mm_unpackhi_epi8(yuv, _mm_setzero_si128());        \
        lo = _mm_shufflelo_epi16(lo, shuffle);                           \
        lo = _mm_shufflehi_epi16(lo, shuffle);                           \
        hi = _mm_shufflelo_epi16(hi, shuffle);                           \
        hi = _mm_shufflehi_epi16(hi, shuffle);                           \
        yuv = _mm_packus_epi16(lo, hi);                                  \
        _mm_storeu_si128((SDL_m128i_u *)dstYUV, yuv);                    \
        srcYUV += 16;                                                    \
        dstYUV += 16;                                                    \
        x -= 4;                                                          \
    }

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_YUY2_to_UYVY_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(2, 3, 0, 1));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            U = srcYUV[1];
            Y2 = srcYUV[2];
            V = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = U;
            dstYUV[1] = Y1;
            dstYUV[2] = V;
            dstYUV[3] = Y2;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_YUY2_to_YVYU_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(1, 2, 3, 0));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            U = srcYUV[1];
            Y2 = srcYUV[2];
            V = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = V;
            dstYUV[2] = Y2;
            dstYUV[3] = U;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_UYVY_to_YUY2_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(2, 3, 0, 1));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            U = srcYUV[0];
            Y1 = srcYUV[1];
            V = srcYUV[2];
            Y2 = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = U;
            dstYUV[2] = Y2;
            dstYUV[3] = V;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_UYVY_to_YVYU_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(0, 3, 2, 1));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            U = srcYUV[0];
            Y1 = srcYUV[1];
            V = srcYUV[2];
            Y2 = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = V;
            dstYUV[2] = Y2;
            dstYUV[3] = U;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_YVYU_to_YUY2_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(1, 2, 3, 0));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            V = srcYUV[1];
            Y2 = srcYUV[2];
            U = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = U;
            dstYUV[2] = Y2;
            dstYUV[3] = V;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}

static bool SDL_TARGETING("sse2") SDL_ConvertPixels_YVYU_to_UYVY_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    x = YUVwidth;
    while (y--) {
        PACKED4_TO_PACKED4_ROW_SSE2(_MM_SHUFFLE(2, 1, 0, 3));
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            V = srcYUV[1];
            Y2 = srcYUV[2];
            U = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = U;
            dstYUV[1] = Y1;
            dstYUV[2] = V;
            dstYUV[3] = Y2;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
        x = YUVwidth;
    }
    return true;
}
#endif

static bool SDL_ConvertPixels_YUY2_to_UYVY_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            U = srcYUV[1];
            Y2 = srcYUV[2];
            V = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = U;
            dstYUV[1] = Y1;
            dstYUV[2] = V;
            dstYUV[3] = Y2;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_YUY2_to_YVYU_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            U = srcYUV[1];
            Y2 = srcYUV[2];
            V = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = V;
            dstYUV[2] = Y2;
            dstYUV[3] = U;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_UYVY_to_YUY2_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            U = srcYUV[0];
            Y1 = srcYUV[1];
            V = srcYUV[2];
            Y2 = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = U;
            dstYUV[2] = Y2;
            dstYUV[3] = V;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_UYVY_to_YVYU_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            U = srcYUV[0];
            Y1 = srcYUV[1];
            V = srcYUV[2];
            Y2 = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = V;
            dstYUV[2] = Y2;
            dstYUV[3] = U;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_YVYU_to_YUY2_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            V = srcYUV[1];
            Y2 = srcYUV[2];
            U = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = Y1;
            dstYUV[1] = U;
            dstYUV[2] = Y2;
            dstYUV[3] = V;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_YVYU_to_UYVY_std(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    int x, y;
    const int YUVwidth = (width + 1) / 2;
    const int srcYUVPitchLeft = (src_pitch - YUVwidth * 4);
    const int dstYUVPitchLeft = (dst_pitch - YUVwidth * 4);
    const Uint8 *srcYUV = (const Uint8 *)src;
    Uint8 *dstYUV = (Uint8 *)dst;

    y = height;
    while (y--) {
        x = YUVwidth;
        while (x--) {
            Uint8 Y1, U, Y2, V;

            Y1 = srcYUV[0];
            V = srcYUV[1];
            Y2 = srcYUV[2];
            U = srcYUV[3];
            srcYUV += 4;

            dstYUV[0] = U;
            dstYUV[1] = Y1;
            dstYUV[2] = V;
            dstYUV[3] = Y2;
            dstYUV += 4;
        }
        srcYUV += srcYUVPitchLeft;
        dstYUV += dstYUVPitchLeft;
    }
    return true;
}

static bool SDL_ConvertPixels_YUY2_to_UYVY(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 1, 0, 3, 2);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_YUY2_to_UYVY_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_YUY2_to_UYVY_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_YUY2_to_YVYU(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 0, 3, 2, 1);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_YUY2_to_YVYU_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_YUY2_to_YVYU_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_UYVY_to_YUY2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 1, 0, 3, 2);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_UYVY_to_YUY2_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_UYVY_to_YUY2_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_UYVY_to_YVYU(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 1, 2, 3, 0);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_UYVY_to_YVYU_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_UYVY_to_YVYU_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_YVYU_to_YUY2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 0, 3, 2, 1);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_YVYU_to_YUY2_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_YVYU_to_YUY2_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_YVYU_to_UYVY(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        return SDL_ConvertPixels_Packed4_Shuffle_AVX2(width, height, src, src_pitch, dst, dst_pitch, 3, 0, 1, 2);
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
      return SDL_ConvertPixels_YVYU_to_UYVY_SSE2(width, height, src, src_pitch, dst, dst_pitch);
    }
#endif
    return SDL_ConvertPixels_YVYU_to_UYVY_std(width, height, src, src_pitch, dst, dst_pitch);
}

static bool SDL_ConvertPixels_Packed4_to_Packed4(int width, int height,
                                                SDL_PixelFormat src_format, const void *src, int src_pitch,
                                                SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    switch (src_format) {
    case SDL_PIXELFORMAT_YUY2:
        switch (dst_format) {
        case SDL_PIXELFORMAT_UYVY:
            return SDL_ConvertPixels_YUY2_to_UYVY(width, height, src, src_pitch, dst, dst_pitch);
        case SDL_PIXELFORMAT_YVYU:
            return SDL_ConvertPixels_YUY2_to_YVYU(width, height, src, src_pitch, dst, dst_pitch);
        default:
            break;
        }
        break;
    case SDL_PIXELFORMAT_UYVY:
        switch (dst_format) {
        case SDL_PIXELFORMAT_YUY2:
            return SDL_ConvertPixels_UYVY_to_YUY2(width, height, src, src_pitch, dst, dst_pitch);
        case SDL_PIXELFORMAT_YVYU:
            return SDL_ConvertPixels_UYVY_to_YVYU(width, height, src, src_pitch, dst, dst_pitch);
        default:
            break;
        }
        break;
    case SDL_PIXELFORMAT_YVYU:
        switch (dst_format) {
        case SDL_PIXELFORMAT_YUY2:
            return SDL_ConvertPixels_YVYU_to_YUY2(width, height, src, src_pitch, dst, dst_pitch);
        case SDL_PIXELFORMAT_UYVY:
            return SDL_ConvertPixels_YVYU_to_UYVY(width, height, src, src_pitch, dst, dst_pitch);
        default:
            break;
        }
        break;
    default:
        break;
    }
    return SDL_SetError("SDL_ConvertPixels_Packed4_to_Packed4: Unsupported YUV conversion: %s -> %s", SDL_GetPixelFormatName(src_format),
                        SDL_GetPixelFormatName(dst_format));
}

#ifdef SDL_AVX2_INTRINSICS
SDL_FORCE_INLINE __m256i SDL_TARGETING("avx2") LoadUV16Interleaved_AVX2(
    const Uint8 *srcU, const Uint8 *srcV, bool src_is_nv, bool src_nv_swap, bool dst_swap_uv, __m128i mask_ff128)
{
    __m128i u16, v16;
    if (src_is_nv) {
        const Uint8 *uv_base = src_nv_swap ? srcV : srcU;
        const __m128i uv0 = _mm_loadu_si128((const SDL_m128i_u *)(uv_base + 0));
        const __m128i uv1 = _mm_loadu_si128((const SDL_m128i_u *)(uv_base + 16));
        const __m128i ev = _mm_packus_epi16(_mm_and_si128(uv0, mask_ff128), _mm_and_si128(uv1, mask_ff128));
        const __m128i od = _mm_packus_epi16(_mm_srli_epi16(uv0, 8), _mm_srli_epi16(uv1, 8));
        u16 = src_nv_swap ? od : ev;
        v16 = src_nv_swap ? ev : od;
    } else {
        u16 = _mm_loadu_si128((const SDL_m128i_u *)srcU);
        v16 = _mm_loadu_si128((const SDL_m128i_u *)srcV);
    }
    if (dst_swap_uv) {
        const __m128i tmp = u16;
        u16 = v16;
        v16 = tmp;
    }
    return _mm256_set_m128i(_mm_unpackhi_epi8(u16, v16), _mm_unpacklo_epi8(u16, v16));
}

static bool SDL_TARGETING("avx2") SDL_ConvertPixels_Planar2x2_to_Packed4_AVX2(
    int width, int height,
    SDL_PixelFormat src_format, const void *src, int src_pitch,
    SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    const Uint8 *srcY, *srcU, *srcV;
    Uint32 srcY_pitch, srcUV_pitch;
    const bool src_is_nv = (src_format == SDL_PIXELFORMAT_NV12 || src_format == SDL_PIXELFORMAT_NV21);
    const bool src_nv_swap = (src_format == SDL_PIXELFORMAT_NV21);
    const bool dst_is_uyvy = (dst_format == SDL_PIXELFORMAT_UYVY);
    const bool dst_swap_uv = (dst_format == SDL_PIXELFORMAT_YVYU);
    const size_t srcUV_step = src_is_nv ? 2u : 1u;
    const __m128i mask_ff128 = _mm_set1_epi16(0x00FF);
    int y;

    if (!GetYUVPlanes(width, height, src_format, src, src_pitch, &srcY, &srcU, &srcV, &srcY_pitch, &srcUV_pitch)) {
        return false;
    }

    for (y = 0; y + 1 < height; y += 2) {
        const Uint8 *y1 = srcY + (size_t)y * (size_t)srcY_pitch;
        const Uint8 *y2 = y1 + srcY_pitch;
        const Uint8 *u = srcU + (size_t)(y >> 1) * (size_t)srcUV_pitch;
        const Uint8 *v = srcV + (size_t)(y >> 1) * (size_t)srcUV_pitch;
        Uint8 *d1 = (Uint8 *)dst + (size_t)y * (size_t)dst_pitch;
        Uint8 *d2 = d1 + dst_pitch;
        int x = 0;

        for (; x + 32 <= width; x += 32) {
            const __m256i vy1 = _mm256_loadu_si256((const SDL_m256i_u *)(y1 + x));
            const __m256i vy2 = _mm256_loadu_si256((const SDL_m256i_u *)(y2 + x));
            const __m256i uv = LoadUV16Interleaved_AVX2(u + ((size_t)x >> 1) * srcUV_step, v + ((size_t)x >> 1) * srcUV_step,
                                                        src_is_nv, src_nv_swap, dst_swap_uv, mask_ff128);
            const __m256i lo1 = dst_is_uyvy ? _mm256_unpacklo_epi8(uv, vy1) : _mm256_unpacklo_epi8(vy1, uv);
            const __m256i hi1 = dst_is_uyvy ? _mm256_unpackhi_epi8(uv, vy1) : _mm256_unpackhi_epi8(vy1, uv);
            const __m256i lo2 = dst_is_uyvy ? _mm256_unpacklo_epi8(uv, vy2) : _mm256_unpacklo_epi8(vy2, uv);
            const __m256i hi2 = dst_is_uyvy ? _mm256_unpackhi_epi8(uv, vy2) : _mm256_unpackhi_epi8(vy2, uv);
            _mm256_storeu_si256((SDL_m256i_u *)(d1 + (size_t)x * 2u), _mm256_permute2x128_si256(lo1, hi1, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(d1 + (size_t)x * 2u + 32u), _mm256_permute2x128_si256(lo1, hi1, 0x31));
            _mm256_storeu_si256((SDL_m256i_u *)(d2 + (size_t)x * 2u), _mm256_permute2x128_si256(lo2, hi2, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(d2 + (size_t)x * 2u + 32u), _mm256_permute2x128_si256(lo2, hi2, 0x31));
        }

        for (; x + 1 < width; x += 2) {
            const Uint8 cu = u[((size_t)x >> 1) * srcUV_step];
            const Uint8 cv = v[((size_t)x >> 1) * srcUV_step];
            Uint8 *o1 = d1 + (size_t)x * 2u;
            Uint8 *o2 = d2 + (size_t)x * 2u;
            if (dst_is_uyvy) {
                o1[0] = cu; o1[1] = y1[x]; o1[2] = cv; o1[3] = y1[x + 1];
                o2[0] = cu; o2[1] = y2[x]; o2[2] = cv; o2[3] = y2[x + 1];
            } else if (dst_swap_uv) {
                o1[0] = y1[x]; o1[1] = cv; o1[2] = y1[x + 1]; o1[3] = cu;
                o2[0] = y2[x]; o2[1] = cv; o2[2] = y2[x + 1]; o2[3] = cu;
            } else {
                o1[0] = y1[x]; o1[1] = cu; o1[2] = y1[x + 1]; o1[3] = cv;
                o2[0] = y2[x]; o2[1] = cu; o2[2] = y2[x + 1]; o2[3] = cv;
            }
        }
        if (x < width) {
            const Uint8 cu = u[((size_t)x >> 1) * srcUV_step];
            const Uint8 cv = v[((size_t)x >> 1) * srcUV_step];
            Uint8 *o1 = d1 + (size_t)x * 2u;
            Uint8 *o2 = d2 + (size_t)x * 2u;
            if (dst_is_uyvy) {
                o1[0] = cu; o1[1] = y1[x]; o1[2] = cv; o1[3] = y1[x];
                o2[0] = cu; o2[1] = y2[x]; o2[2] = cv; o2[3] = y2[x];
            } else if (dst_swap_uv) {
                o1[0] = y1[x]; o1[1] = cv; o1[2] = y1[x]; o1[3] = cu;
                o2[0] = y2[x]; o2[1] = cv; o2[2] = y2[x]; o2[3] = cu;
            } else {
                o1[0] = y1[x]; o1[1] = cu; o1[2] = y1[x]; o1[3] = cv;
                o2[0] = y2[x]; o2[1] = cu; o2[2] = y2[x]; o2[3] = cv;
            }
        }
    }

    if (y < height) {
        const Uint8 *y1 = srcY + (size_t)y * (size_t)srcY_pitch;
        const Uint8 *u = srcU + (size_t)(y >> 1) * (size_t)srcUV_pitch;
        const Uint8 *v = srcV + (size_t)(y >> 1) * (size_t)srcUV_pitch;
        Uint8 *d1 = (Uint8 *)dst + (size_t)y * (size_t)dst_pitch;
        int x = 0;

        for (; x + 32 <= width; x += 32) {
            const __m256i vy1 = _mm256_loadu_si256((const SDL_m256i_u *)(y1 + x));
            const __m256i uv = LoadUV16Interleaved_AVX2(u + ((size_t)x >> 1) * srcUV_step, v + ((size_t)x >> 1) * srcUV_step,
                                                        src_is_nv, src_nv_swap, dst_swap_uv, mask_ff128);
            const __m256i lo1 = dst_is_uyvy ? _mm256_unpacklo_epi8(uv, vy1) : _mm256_unpacklo_epi8(vy1, uv);
            const __m256i hi1 = dst_is_uyvy ? _mm256_unpackhi_epi8(uv, vy1) : _mm256_unpackhi_epi8(vy1, uv);
            _mm256_storeu_si256((SDL_m256i_u *)(d1 + (size_t)x * 2u), _mm256_permute2x128_si256(lo1, hi1, 0x20));
            _mm256_storeu_si256((SDL_m256i_u *)(d1 + (size_t)x * 2u + 32u), _mm256_permute2x128_si256(lo1, hi1, 0x31));
        }
        for (; x + 1 < width; x += 2) {
            const Uint8 cu = u[((size_t)x >> 1) * srcUV_step];
            const Uint8 cv = v[((size_t)x >> 1) * srcUV_step];
            Uint8 *o1 = d1 + (size_t)x * 2u;
            if (dst_is_uyvy) {
                o1[0] = cu; o1[1] = y1[x]; o1[2] = cv; o1[3] = y1[x + 1];
            } else if (dst_swap_uv) {
                o1[0] = y1[x]; o1[1] = cv; o1[2] = y1[x + 1]; o1[3] = cu;
            } else {
                o1[0] = y1[x]; o1[1] = cu; o1[2] = y1[x + 1]; o1[3] = cv;
            }
        }
        if (x < width) {
            const Uint8 cu = u[((size_t)x >> 1) * srcUV_step];
            const Uint8 cv = v[((size_t)x >> 1) * srcUV_step];
            Uint8 *o1 = d1 + (size_t)x * 2u;
            if (dst_is_uyvy) {
                o1[0] = cu; o1[1] = y1[x]; o1[2] = cv; o1[3] = y1[x];
            } else if (dst_swap_uv) {
                o1[0] = y1[x]; o1[1] = cv; o1[2] = y1[x]; o1[3] = cu;
            } else {
                o1[0] = y1[x]; o1[1] = cu; o1[2] = y1[x]; o1[3] = cv;
            }
        }
    }

    _mm256_zeroupper();
    return true;
}

static bool SDL_TARGETING("avx2") SDL_ConvertPixels_Packed4_to_Planar2x2_AVX2(
    int width, int height,
    SDL_PixelFormat src_format, const void *src, int src_pitch,
    SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    Uint8 *dstY, *dstU, *dstV;
    Uint32 dstY_pitch, dstUV_pitch;
    const bool src_is_uyvy = (src_format == SDL_PIXELFORMAT_UYVY);
    const bool src_swap_uv = (src_format == SDL_PIXELFORMAT_YVYU);
    const bool dst_is_nv = (dst_format == SDL_PIXELFORMAT_NV12 || dst_format == SDL_PIXELFORMAT_NV21);
    const bool dst_nv_swap = (dst_format == SDL_PIXELFORMAT_NV21);
    const bool nv_needs_swap = (src_swap_uv != dst_nv_swap);
    Uint8 *dstUV_plane;
    const __m256i mask_ff256 = _mm256_set1_epi16(0x00FF);
    const __m256i v_7f = _mm256_set1_epi8(0x7F);
    const __m128i mask_ff128 = _mm_set1_epi16(0x00FF);
    const __m256i swap_mask = _mm256_setr_epi8(
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14,
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    int y;

    if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                      (const Uint8 **)&dstY, (const Uint8 **)&dstU, (const Uint8 **)&dstV,
                      &dstY_pitch, &dstUV_pitch)) {
        return false;
    }
    dstUV_plane = dst_nv_swap ? dstV : dstU;

    for (y = 0; y + 1 < height; y += 2) {
        const Uint8 *s1 = (const Uint8 *)src + (size_t)y * (size_t)src_pitch;
        const Uint8 *s2 = s1 + src_pitch;
        Uint8 *y1 = dstY + (size_t)y * (size_t)dstY_pitch;
        Uint8 *y2 = y1 + dstY_pitch;
        Uint8 *u = dstU + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        Uint8 *v = dstV + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        Uint8 *uv_out = dstUV_plane + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        int x = 0;

        for (; x + 32 <= width; x += 32) {
            const __m256i a0 = _mm256_loadu_si256((const SDL_m256i_u *)(s1 + (size_t)x * 2u));
            const __m256i a1 = _mm256_loadu_si256((const SDL_m256i_u *)(s1 + (size_t)x * 2u + 32u));
            const __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(s2 + (size_t)x * 2u));
            const __m256i b1 = _mm256_loadu_si256((const SDL_m256i_u *)(s2 + (size_t)x * 2u + 32u));

            const __m256i ev1 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_and_si256(a0, mask_ff256), _mm256_and_si256(a1, mask_ff256)), 0xD8);
            const __m256i od1 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_srli_epi16(a0, 8), _mm256_srli_epi16(a1, 8)), 0xD8);
            const __m256i ev2 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_and_si256(b0, mask_ff256), _mm256_and_si256(b1, mask_ff256)), 0xD8);
            const __m256i od2 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_srli_epi16(b0, 8), _mm256_srli_epi16(b1, 8)), 0xD8);

            const __m256i vy1 = src_is_uyvy ? od1 : ev1;
            const __m256i c1 = src_is_uyvy ? ev1 : od1;
            const __m256i vy2 = src_is_uyvy ? od2 : ev2;
            const __m256i c2 = src_is_uyvy ? ev2 : od2;

            _mm256_storeu_si256((SDL_m256i_u *)(y1 + x), vy1);
            _mm256_storeu_si256((SDL_m256i_u *)(y2 + x), vy2);

            // Bit-exact truncating average: (c1 + c2) / 2 == (c1 & c2) + ((c1 ^ c2) >> 1)
            const __m256i c_avg = _mm256_add_epi8(
                _mm256_and_si256(c1, c2),
                _mm256_and_si256(_mm256_srli_epi16(_mm256_xor_si256(c1, c2), 1), v_7f));

            if (dst_is_nv) {
                const __m256i out_uv = nv_needs_swap ? _mm256_shuffle_epi8(c_avg, swap_mask) : c_avg;
                _mm256_storeu_si256((SDL_m256i_u *)(uv_out + x), out_uv);
            } else {
                const __m128i lo = _mm256_castsi256_si128(c_avg);
                const __m128i hi = _mm256_extracti128_si256(c_avg, 1);
                const __m128i c_even = _mm_packus_epi16(_mm_and_si128(lo, mask_ff128), _mm_and_si128(hi, mask_ff128));
                const __m128i c_odd = _mm_packus_epi16(_mm_srli_epi16(lo, 8), _mm_srli_epi16(hi, 8));
                _mm_storeu_si128((SDL_m128i_u *)(u + (x >> 1)), src_swap_uv ? c_odd : c_even);
                _mm_storeu_si128((SDL_m128i_u *)(v + (x >> 1)), src_swap_uv ? c_even : c_odd);
            }
        }

        for (; x + 1 < width; x += 2) {
            const Uint8 *p1 = s1 + (size_t)x * 2u;
            const Uint8 *p2 = s2 + (size_t)x * 2u;
            Uint8 cu1, cv1, cu2, cv2;
            if (src_is_uyvy) {
                y1[x] = p1[1]; y1[x + 1] = p1[3]; cu1 = p1[0]; cv1 = p1[2];
                y2[x] = p2[1]; y2[x + 1] = p2[3]; cu2 = p2[0]; cv2 = p2[2];
            } else if (src_swap_uv) {
                y1[x] = p1[0]; y1[x + 1] = p1[2]; cv1 = p1[1]; cu1 = p1[3];
                y2[x] = p2[0]; y2[x + 1] = p2[2]; cv2 = p2[1]; cu2 = p2[3];
            } else {
                y1[x] = p1[0]; y1[x + 1] = p1[2]; cu1 = p1[1]; cv1 = p1[3];
                y2[x] = p2[0]; y2[x + 1] = p2[2]; cu2 = p2[1]; cv2 = p2[3];
            }
            {
                const Uint8 au = (Uint8)(((Uint32)cu1 + cu2) >> 1);
                const Uint8 av = (Uint8)(((Uint32)cv1 + cv2) >> 1);
                if (dst_is_nv) {
                    if (dst_nv_swap) { uv_out[x] = av; uv_out[x + 1] = au; }
                    else { uv_out[x] = au; uv_out[x + 1] = av; }
                } else {
                    u[x >> 1] = au;
                    v[x >> 1] = av;
                }
            }
        }
        if (x < width) {
            const Uint8 *p1 = s1 + (size_t)x * 2u;
            const Uint8 *p2 = s2 + (size_t)x * 2u;
            Uint8 cu1, cv1, cu2, cv2;
            if (src_is_uyvy) {
                y1[x] = p1[1]; cu1 = p1[0]; cv1 = p1[2];
                y2[x] = p2[1]; cu2 = p2[0]; cv2 = p2[2];
            } else if (src_swap_uv) {
                y1[x] = p1[0]; cv1 = p1[1]; cu1 = p1[3];
                y2[x] = p2[0]; cv2 = p2[1]; cu2 = p2[3];
            } else {
                y1[x] = p1[0]; cu1 = p1[1]; cv1 = p1[3];
                y2[x] = p2[0]; cu2 = p2[1]; cv2 = p2[3];
            }
            {
                const Uint8 au = (Uint8)(((Uint32)cu1 + cu2) >> 1);
                const Uint8 av = (Uint8)(((Uint32)cv1 + cv2) >> 1);
                if (dst_is_nv) {
                    if (dst_nv_swap) { uv_out[x] = av; uv_out[x + 1] = au; }
                    else { uv_out[x] = au; uv_out[x + 1] = av; }
                } else {
                    u[x >> 1] = au;
                    v[x >> 1] = av;
                }
            }
        }
    }

    if (y < height) {
        const Uint8 *s1 = (const Uint8 *)src + (size_t)y * (size_t)src_pitch;
        Uint8 *y1 = dstY + (size_t)y * (size_t)dstY_pitch;
        Uint8 *u = dstU + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        Uint8 *v = dstV + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        Uint8 *uv_out = dstUV_plane + (size_t)(y >> 1) * (size_t)dstUV_pitch;
        int x = 0;

        for (; x + 32 <= width; x += 32) {
            const __m256i a0 = _mm256_loadu_si256((const SDL_m256i_u *)(s1 + (size_t)x * 2u));
            const __m256i a1 = _mm256_loadu_si256((const SDL_m256i_u *)(s1 + (size_t)x * 2u + 32u));
            const __m256i ev1 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_and_si256(a0, mask_ff256), _mm256_and_si256(a1, mask_ff256)), 0xD8);
            const __m256i od1 = _mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_srli_epi16(a0, 8), _mm256_srli_epi16(a1, 8)), 0xD8);
            const __m256i vy1 = src_is_uyvy ? od1 : ev1;
            const __m256i c1 = src_is_uyvy ? ev1 : od1;

            _mm256_storeu_si256((SDL_m256i_u *)(y1 + x), vy1);
            if (dst_is_nv) {
                const __m256i out_uv = nv_needs_swap ? _mm256_shuffle_epi8(c1, swap_mask) : c1;
                _mm256_storeu_si256((SDL_m256i_u *)(uv_out + x), out_uv);
            } else {
                const __m128i lo = _mm256_castsi256_si128(c1);
                const __m128i hi = _mm256_extracti128_si256(c1, 1);
                const __m128i c_even = _mm_packus_epi16(_mm_and_si128(lo, mask_ff128), _mm_and_si128(hi, mask_ff128));
                const __m128i c_odd = _mm_packus_epi16(_mm_srli_epi16(lo, 8), _mm_srli_epi16(hi, 8));
                _mm_storeu_si128((SDL_m128i_u *)(u + (x >> 1)), src_swap_uv ? c_odd : c_even);
                _mm_storeu_si128((SDL_m128i_u *)(v + (x >> 1)), src_swap_uv ? c_even : c_odd);
            }
        }
        for (; x + 1 < width; x += 2) {
            const Uint8 *p1 = s1 + (size_t)x * 2u;
            Uint8 cu1, cv1;
            if (src_is_uyvy) { y1[x] = p1[1]; y1[x + 1] = p1[3]; cu1 = p1[0]; cv1 = p1[2]; }
            else if (src_swap_uv) { y1[x] = p1[0]; y1[x + 1] = p1[2]; cv1 = p1[1]; cu1 = p1[3]; }
            else { y1[x] = p1[0]; y1[x + 1] = p1[2]; cu1 = p1[1]; cv1 = p1[3]; }
            if (dst_is_nv) {
                if (dst_nv_swap) { uv_out[x] = cv1; uv_out[x + 1] = cu1; }
                else { uv_out[x] = cu1; uv_out[x + 1] = cv1; }
            } else {
                u[x >> 1] = cu1;
                v[x >> 1] = cv1;
            }
        }
        if (x < width) {
            const Uint8 *p1 = s1 + (size_t)x * 2u;
            Uint8 cu1, cv1;
            if (src_is_uyvy) { y1[x] = p1[1]; cu1 = p1[0]; cv1 = p1[2]; }
            else if (src_swap_uv) { y1[x] = p1[0]; cv1 = p1[1]; cu1 = p1[3]; }
            else { y1[x] = p1[0]; cu1 = p1[1]; cv1 = p1[3]; }
            if (dst_is_nv) {
                if (dst_nv_swap) { uv_out[x] = cv1; uv_out[x + 1] = cu1; }
                else { uv_out[x] = cu1; uv_out[x + 1] = cv1; }
            } else {
                u[x >> 1] = cu1;
                v[x >> 1] = cv1;
            }
        }
    }

    _mm256_zeroupper();
    return true;
}
#endif

static bool SDL_ConvertPixels_Planar2x2_to_Packed4(int width, int height,
                                                   SDL_PixelFormat src_format, const void *src, int src_pitch,
                                                   SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    int x, y;
    const Uint8 *srcY1, *srcY2, *srcU, *srcV;
    Uint32 srcY_pitch, srcUV_pitch;
    Uint32 srcY_pitch_left, srcUV_pitch_left, srcUV_pixel_stride;
    Uint8 *dstY1, *dstY2, *dstU1, *dstU2, *dstV1, *dstV2;
    Uint32 dstY_pitch, dstUV_pitch;
    Uint32 dst_pitch_left;

    if (src == dst) {
        return SDL_SetError("Can't change YUV plane types in-place");
    }

#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2() && width >= 32) {
        return SDL_ConvertPixels_Planar2x2_to_Packed4_AVX2(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    }
#endif

    if (!GetYUVPlanes(width, height, src_format, src, src_pitch,
                      &srcY1, &srcU, &srcV, &srcY_pitch, &srcUV_pitch)) {
        return false;
    }
    srcY2 = srcY1 + srcY_pitch;
    srcY_pitch_left = (srcY_pitch - width);

    if (src_format == SDL_PIXELFORMAT_NV12 || src_format == SDL_PIXELFORMAT_NV21) {
        srcUV_pixel_stride = 2;
        srcUV_pitch_left = (srcUV_pitch - 2 * ((width + 1) / 2));
    } else {
        srcUV_pixel_stride = 1;
        srcUV_pitch_left = (srcUV_pitch - ((width + 1) / 2));
    }

    if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                      (const Uint8 **)&dstY1, (const Uint8 **)&dstU1, (const Uint8 **)&dstV1,
                      &dstY_pitch, &dstUV_pitch)) {
        return false;
    }
    dstY2 = dstY1 + dstY_pitch;
    dstU2 = dstU1 + dstUV_pitch;
    dstV2 = dstV1 + dstUV_pitch;
    dst_pitch_left = (dstY_pitch - 4 * ((width + 1) / 2));

    // Copy 2x2 blocks of pixels at a time
    for (y = 0; y < (height - 1); y += 2) {
        for (x = 0; x < (width - 1); x += 2) {
            // Row 1
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstU1 = *srcU;
            *dstV1 = *srcV;

            // Row 2
            *dstY2 = *srcY2++;
            dstY2 += 2;
            *dstY2 = *srcY2++;
            dstY2 += 2;
            *dstU2 = *srcU;
            *dstV2 = *srcV;

            srcU += srcUV_pixel_stride;
            srcV += srcUV_pixel_stride;
            dstU1 += 4;
            dstU2 += 4;
            dstV1 += 4;
            dstV2 += 4;
        }

        // Last column
        if (x == (width - 1)) {
            // Row 1
            *dstY1 = *srcY1;
            dstY1 += 2;
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstU1 = *srcU;
            *dstV1 = *srcV;

            // Row 2
            *dstY2 = *srcY2;
            dstY2 += 2;
            *dstY2 = *srcY2++;
            dstY2 += 2;
            *dstU2 = *srcU;
            *dstV2 = *srcV;

            srcU += srcUV_pixel_stride;
            srcV += srcUV_pixel_stride;
            dstU1 += 4;
            dstU2 += 4;
            dstV1 += 4;
            dstV2 += 4;
        }

        srcY1 += srcY_pitch_left + srcY_pitch;
        srcY2 += srcY_pitch_left + srcY_pitch;
        srcU += srcUV_pitch_left;
        srcV += srcUV_pitch_left;
        dstY1 += dst_pitch_left + dstY_pitch;
        dstY2 += dst_pitch_left + dstY_pitch;
        dstU1 += dst_pitch_left + dstUV_pitch;
        dstU2 += dst_pitch_left + dstUV_pitch;
        dstV1 += dst_pitch_left + dstUV_pitch;
        dstV2 += dst_pitch_left + dstUV_pitch;
    }

    // Last row
    if (y == (height - 1)) {
        for (x = 0; x < (width - 1); x += 2) {
            // Row 1
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstU1 = *srcU;
            *dstV1 = *srcV;

            srcU += srcUV_pixel_stride;
            srcV += srcUV_pixel_stride;
            dstU1 += 4;
            dstV1 += 4;
        }

        // Last column
        if (x == (width - 1)) {
            // Row 1
            *dstY1 = *srcY1;
            dstY1 += 2;
            *dstY1 = *srcY1++;
            dstY1 += 2;
            *dstU1 = *srcU;
            *dstV1 = *srcV;

            srcU += srcUV_pixel_stride;
            srcV += srcUV_pixel_stride;
            dstU1 += 4;
            dstV1 += 4;
        }
    }
    return true;
}

static bool SDL_ConvertPixels_Packed4_to_Planar2x2(int width, int height,
                                                   SDL_PixelFormat src_format, const void *src, int src_pitch,
                                                   SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    int x, y;
    const Uint8 *srcY1, *srcY2, *srcU1, *srcU2, *srcV1, *srcV2;
    Uint32 srcY_pitch, srcUV_pitch;
    Uint32 src_pitch_left;
    Uint8 *dstY1, *dstY2, *dstU, *dstV;
    Uint32 dstY_pitch, dstUV_pitch;
    Uint32 dstY_pitch_left, dstUV_pitch_left, dstUV_pixel_stride;

    if (src == dst) {
        return SDL_SetError("Can't change YUV plane types in-place");
    }

#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2() && width >= 32) {
        return SDL_ConvertPixels_Packed4_to_Planar2x2_AVX2(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    }
#endif

    if (!GetYUVPlanes(width, height, src_format, src, src_pitch,
                      &srcY1, &srcU1, &srcV1, &srcY_pitch, &srcUV_pitch)) {
        return false;
    }
    srcY2 = srcY1 + srcY_pitch;
    srcU2 = srcU1 + srcUV_pitch;
    srcV2 = srcV1 + srcUV_pitch;
    src_pitch_left = (srcY_pitch - 4 * ((width + 1) / 2));

    if (!GetYUVPlanes(width, height, dst_format, dst, dst_pitch,
                      (const Uint8 **)&dstY1, (const Uint8 **)&dstU, (const Uint8 **)&dstV,
                      &dstY_pitch, &dstUV_pitch)) {
        return false;
    }
    dstY2 = dstY1 + dstY_pitch;
    dstY_pitch_left = (dstY_pitch - width);

    if (dst_format == SDL_PIXELFORMAT_NV12 || dst_format == SDL_PIXELFORMAT_NV21) {
        dstUV_pixel_stride = 2;
        dstUV_pitch_left = (dstUV_pitch - 2 * ((width + 1) / 2));
    } else {
        dstUV_pixel_stride = 1;
        dstUV_pitch_left = (dstUV_pitch - ((width + 1) / 2));
    }

    // Copy 2x2 blocks of pixels at a time
    for (y = 0; y < (height - 1); y += 2) {
        for (x = 0; x < (width - 1); x += 2) {
            // Row 1
            *dstY1++ = *srcY1;
            srcY1 += 2;
            *dstY1++ = *srcY1;
            srcY1 += 2;

            // Row 2
            *dstY2++ = *srcY2;
            srcY2 += 2;
            *dstY2++ = *srcY2;
            srcY2 += 2;

            *dstU = (Uint8)(((Uint32)*srcU1 + *srcU2) / 2);
            *dstV = (Uint8)(((Uint32)*srcV1 + *srcV2) / 2);

            srcU1 += 4;
            srcU2 += 4;
            srcV1 += 4;
            srcV2 += 4;
            dstU += dstUV_pixel_stride;
            dstV += dstUV_pixel_stride;
        }

        // Last column
        if (x == (width - 1)) {
            // Row 1
            *dstY1++ = *srcY1;
            srcY1 += 4;

            // Row 2
            *dstY2++ = *srcY2;
            srcY2 += 4;

            *dstU = (Uint8)(((Uint32)*srcU1 + *srcU2) / 2);
            *dstV = (Uint8)(((Uint32)*srcV1 + *srcV2) / 2);

            srcU1 += 4;
            srcU2 += 4;
            srcV1 += 4;
            srcV2 += 4;
            dstU += dstUV_pixel_stride;
            dstV += dstUV_pixel_stride;
        }

        srcY1 += src_pitch_left + srcY_pitch;
        srcY2 += src_pitch_left + srcY_pitch;
        srcU1 += src_pitch_left + srcUV_pitch;
        srcU2 += src_pitch_left + srcUV_pitch;
        srcV1 += src_pitch_left + srcUV_pitch;
        srcV2 += src_pitch_left + srcUV_pitch;
        dstY1 += dstY_pitch_left + dstY_pitch;
        dstY2 += dstY_pitch_left + dstY_pitch;
        dstU += dstUV_pitch_left;
        dstV += dstUV_pitch_left;
    }

    // Last row
    if (y == (height - 1)) {
        for (x = 0; x < (width - 1); x += 2) {
            *dstY1++ = *srcY1;
            srcY1 += 2;
            *dstY1++ = *srcY1;
            srcY1 += 2;

            *dstU = *srcU1;
            *dstV = *srcV1;

            srcU1 += 4;
            srcV1 += 4;
            dstU += dstUV_pixel_stride;
            dstV += dstUV_pixel_stride;
        }

        // Last column
        if (x == (width - 1)) {
            *dstY1 = *srcY1;
            *dstU = *srcU1;
            *dstV = *srcV1;
        }
    }
    return true;
}

#endif // SDL_HAVE_YUV

bool SDL_ConvertPixels_YUV_to_YUV(int width, int height,
                                  SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                                  SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
#ifdef SDL_HAVE_YUV
    if (width < 0) {
        return SDL_InvalidParamError("width");
    }
    if (height < 0) {
        return SDL_InvalidParamError("height");
    }
    if (src_colorspace != dst_colorspace) {
        return SDL_SetError("SDL_ConvertPixels_YUV_to_YUV: colorspace conversion not supported");
    }
    if (!ValidateYUVPitch(width, height, src_format, src_pitch, "src_pitch") ||
        !ValidateYUVPitch(width, height, dst_format, dst_pitch, "dst_pitch")) {
        return false;
    }

    if (width == 0 || height == 0) {
        if (src_format == dst_format ||
            (IsPlanar2x2Format(src_format) && SDL_BYTESPERPIXEL(src_format) == 1 && IsPlanar2x2Format(dst_format) && SDL_BYTESPERPIXEL(dst_format) == 1) ||
            (IsPacked4Format(src_format) && IsPacked4Format(dst_format)) ||
            (IsPlanar2x2Format(src_format) && SDL_BYTESPERPIXEL(src_format) == 1 && IsPacked4Format(dst_format)) ||
            (IsPacked4Format(src_format) && IsPlanar2x2Format(dst_format) && SDL_BYTESPERPIXEL(dst_format) == 1)) {
            return true;
        }
        return SDL_SetError("SDL_ConvertPixels_YUV_to_YUV: Unsupported YUV conversion: %s -> %s", SDL_GetPixelFormatName(src_format),
                            SDL_GetPixelFormatName(dst_format));
    }

    if (!src) {
        return SDL_InvalidParamError("src");
    }
    if (!dst) {
        return SDL_InvalidParamError("dst");
    }

    if (src == dst && src_pitch != dst_pitch) {
        // Safely handle in-place conversion when source and destination pitches differ
        void *tmp;
        size_t tmp_size, tmp_pitch;
        bool result;
        if (!SDL_CalculateYUVSize(src_format, width, height, &tmp_size, &tmp_pitch)) {
            return false;
        }
        tmp = SDL_malloc(tmp_size);
        if (!tmp) {
            return false;
        }
        result = SDL_ConvertPixels_YUV_to_YUV_Copy(width, height, src_format, src, src_pitch, tmp, (int)tmp_pitch) &&
                 SDL_ConvertPixels_YUV_to_YUV(width, height, src_format, src_colorspace, src_properties, tmp, (int)tmp_pitch,
                                              dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
        SDL_free(tmp);
        return result;
    }

    if (src_format == dst_format) {
        if (src == dst) {
            // Same buffer and same pitch: nothing to do
            return true;
        }
        return SDL_ConvertPixels_YUV_to_YUV_Copy(width, height, src_format, src, src_pitch, dst, dst_pitch);
    }

    if (IsPlanar2x2Format(src_format) && SDL_BYTESPERPIXEL(src_format) == 1 &&
        IsPlanar2x2Format(dst_format) && SDL_BYTESPERPIXEL(dst_format) == 1) {
        return SDL_ConvertPixels_Planar2x2_to_Planar2x2(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    } else if (IsPacked4Format(src_format) && IsPacked4Format(dst_format)) {
        return SDL_ConvertPixels_Packed4_to_Packed4(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    } else if (IsPlanar2x2Format(src_format) && SDL_BYTESPERPIXEL(src_format) == 1 && IsPacked4Format(dst_format)) {
        return SDL_ConvertPixels_Planar2x2_to_Packed4(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    } else if (IsPacked4Format(src_format) && IsPlanar2x2Format(dst_format) && SDL_BYTESPERPIXEL(dst_format) == 1) {
        return SDL_ConvertPixels_Packed4_to_Planar2x2(width, height, src_format, src, src_pitch, dst_format, dst, dst_pitch);
    } else {
        return SDL_SetError("SDL_ConvertPixels_YUV_to_YUV: Unsupported YUV conversion: %s -> %s", SDL_GetPixelFormatName(src_format),
                            SDL_GetPixelFormatName(dst_format));
    }
#else
    return SDL_SetError("SDL not built with YUV support");
#endif
}
