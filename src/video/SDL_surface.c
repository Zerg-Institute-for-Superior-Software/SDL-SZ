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
#include "SDL_video_c.h"
#include "SDL_RLEaccel_c.h"
#include "SDL_pixels_c.h"
#include "SDL_rotate.h"
#include "SDL_stb_c.h"
#include "SDL_yuv_c.h"
#include "../core/SDL_sandbox_c.h"
#include "../render/SDL_sysrender.h"

#include "SDL_surface_c.h"

#ifdef SDL_PLATFORM_ANDROID
#include <fcntl.h>
#include <unistd.h>
#endif


// Check to make sure we can safely check multiplication of surface w and pitch and it won't overflow size_t
SDL_COMPILE_TIME_ASSERT(surface_size_assumptions,
                        sizeof(int) == sizeof(Sint32) && sizeof(size_t) >= sizeof(Sint32));

SDL_COMPILE_TIME_ASSERT(can_indicate_overflow, SDL_SIZE_MAX > SDL_MAX_SINT32);

// Magic!
static char SDL_surface_magic;

// Public routines

bool SDL_SurfaceValid(SDL_Surface *surface)
{
    return (surface && surface->reserved == &SDL_surface_magic);
}

void SDL_UpdateSurfaceLockFlag(SDL_Surface *surface)
{
    // We need to mark the surface as needing unlock while locked
    if ((surface->flags & SDL_SURFACE_LOCKED) ||
        (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        surface->flags |= SDL_SURFACE_LOCK_NEEDED;
    } else {
        surface->flags &= ~SDL_SURFACE_LOCK_NEEDED;
    }
}

/*
 * Calculate the pad-aligned scanline width of a surface.
 *
 * for FOURCC, use SDL_CalculateYUVSize()
 */
static bool SDL_CalculateRGBSize(Uint32 format, size_t width, size_t height, size_t *size, size_t *pitch, bool minimal)
{
    if (SDL_BITSPERPIXEL(format) >= 8) {
        if (!SDL_size_mul_check_overflow(width, SDL_BYTESPERPIXEL(format), pitch)) {
            return SDL_SetError("width * bpp would overflow");
        }
    } else {
        if (!SDL_size_mul_check_overflow(width, SDL_BITSPERPIXEL(format), pitch)) {
            return SDL_SetError("width * bpp would overflow");
        }
        if (!SDL_size_add_check_overflow(*pitch, 7, pitch)) {
            return SDL_SetError("aligning pitch would overflow");
        }
        *pitch /= 8;
    }
    if (!minimal) {
        // 4-byte aligning for speed
        if (!SDL_size_add_check_overflow(*pitch, 3, pitch)) {
            return SDL_SetError("aligning pitch would overflow");
        }
        *pitch &= ~3;
    }

    if (!SDL_size_mul_check_overflow(height, *pitch, size)) {
        return SDL_SetError("height * pitch would overflow");
    }

    return true;
}

bool SDL_CalculateSurfaceSize(SDL_PixelFormat format, int width, int height, size_t *size, size_t *pitch, bool minimalPitch)
{
    size_t p = 0, sz = 0;

    if (size) {
        *size = 0;
    }

    if (pitch) {
        *pitch = 0;
    }

    if (width < 0 || height < 0) {
        return SDL_SetError("Invalid surface dimensions (%dx%d)", width, height);
    }

    if (SDL_ISPIXELFORMAT_FOURCC(format)) {
        if (format == SDL_PIXELFORMAT_MJPG) {
            // We don't know in advance what it will be, we'll figure it out later.
            return true;
        }

        if (!SDL_CalculateYUVSize(format, width, height, &sz, &p)) {
            // Overflow...
            return false;
        }
    } else {
        if (!SDL_CalculateRGBSize(format, width, height, &sz, &p, minimalPitch)) {
            // Overflow...
            return false;
        }
    }

    if (size) {
        *size = sz;
    }

    if (pitch) {
        *pitch = p;
    }

    return true;
}

// Returns the bits in the last byte of a row that don't belong to its pixels
static Uint8 SDL_GetUnusedRowBits(SDL_PixelFormat format, int width)
{
    if (width > 0 && SDL_BITSPERPIXEL(format) < 8) {
        const int used = ((width % 8) * SDL_BITSPERPIXEL(format)) % 8;
        if (used) {
            return (SDL_PIXELORDER(format) == SDL_BITMAPORDER_4321) ? (Uint8)(0xFF << used) : (Uint8)(0xFF >> used);
        }
    }
    return 0;
}

static bool SDL_CopyPixels(int width, int height, SDL_PixelFormat format, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    const Uint8 unused_bits = SDL_GetUnusedRowBits(format, width);
    const Uint8 *src_row = (const Uint8 *)src;
    Uint8 *dst_row = (Uint8 *)dst;
    size_t length;

    if (width < 0 || height < 0) {
        return SDL_InvalidParamError("dimensions");
    }
    if (width == 0 || height == 0) {
        return true;
    }

    if (!SDL_CalculateSurfaceSize(format, width, height, NULL, &length, true /* minimal pitch */)) {
        return false;
    }

    if (height > 1 && !unused_bits && src_pitch == dst_pitch && length == (size_t)src_pitch) {
        // There's nothing between the rows
        length *= (size_t)height;
        height = 1;
    }

    for (int y = 0; y < height; ++y) {
        if (unused_bits) {
            const Uint8 last = (Uint8)((src_row[length - 1] & ~unused_bits) | (dst_row[length - 1] & unused_bits));
            SDL_memcpy(dst_row, src_row, length - 1);
            dst_row[length - 1] = last;
        } else {
            SDL_memcpy(dst_row, src_row, length);
        }
        src_row += src_pitch;
        dst_row += dst_pitch;
    }
    return true;
}

static bool SDL_InitializeSurface(SDL_Surface *surface, int width, int height, SDL_PixelFormat format, SDL_Colorspace colorspace, SDL_PropertiesID props, void *pixels, int pitch, bool onstack)
{
    SDL_zerop(surface);

    surface->flags = SDL_SURFACE_PREALLOCATED;
    surface->format = format;
    surface->w = width;
    surface->h = height;
    surface->pixels = pixels;
    surface->pitch = pitch;
    surface->reserved = &SDL_surface_magic;

    if (onstack) {
        surface->internal_flags |= SDL_INTERNAL_SURFACE_STACK;
    }

    surface->fmt = SDL_GetPixelFormatDetails(format);
    if (!surface->fmt) {
        SDL_DestroySurface(surface);
        return false;
    }

    // Initialize the clip rect
    surface->clip_rect.w = width;
    surface->clip_rect.h = height;

    // Allocate an empty mapping
    surface->map.info.r = 0xFF;
    surface->map.info.g = 0xFF;
    surface->map.info.b = 0xFF;
    surface->map.info.a = 0xFF;

    if (colorspace == SDL_COLORSPACE_UNKNOWN) {
        surface->colorspace = SDL_GetDefaultColorspaceForFormat(format);
    } else {
        surface->colorspace = colorspace;
    }

    if (props) {
        if (!SDL_CopyProperties(props, SDL_GetSurfaceProperties(surface))) {
            SDL_DestroySurface(surface);
            return false;
        }
    }

    // By default surfaces with an alpha mask are set up for blending
    if (SDL_ISPIXELFORMAT_ALPHA(surface->format)) {
        SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_BLEND);
    }

    // The surface is ready to go
    surface->refcount = 1;
    return true;
}

#ifdef SDL_PLATFORM_ANDROID
static Uint64 SDL_GetAndroidAvailableRAMBytes(void)
{
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }

    char buf[2048];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return 0;
    }
    buf[n] = '\0';

    const char *p = SDL_strstr(buf, "MemAvailable:");
    if (!p) {
        return 0;
    }
    p += 13;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    Uint64 kb = SDL_strtoull(p, NULL, 10);
    if (kb > SDL_MAX_UINT64 / 1024ULL) {
        return 0;
    }
    return kb * 1024ULL;
}
#endif

static bool SDL_SurfaceAllocationExceedsRAM(size_t size)
{
    if (size == 0) {
        return false;
    }

    const int total_ram_mb = SDL_GetSystemRAM();
    if (total_ram_mb > 0) {
        const Uint64 total_ram_bytes = (Uint64)total_ram_mb * 1024ULL * 1024ULL;
        if ((Uint64)size > total_ram_bytes) {
            return true;
        }
    }

#ifdef SDL_PLATFORM_ANDROID
    // On 64-bit Android, optimistic memory overcommit lets calloc()/memset() fault pages
    // beyond available RAM until LMKD kills the process instead of returning NULL.
    const Uint64 avail_bytes = SDL_GetAndroidAvailableRAMBytes();
    if (avail_bytes > 0 && (Uint64)size > avail_bytes) {
        return true;
    }
#endif

    return false;
}

/*
 * Create an empty surface of the appropriate depth using the given format
 */
static SDL_Surface *SDL_CreateSurfaceInternal(int width, int height, SDL_PixelFormat format, bool clear_surface)
{
    size_t pitch, size;
    SDL_Surface *surface;

    CHECK_PARAM(width < 0) {
        SDL_InvalidParamError("width");
        return NULL;
    }

    CHECK_PARAM(height < 0) {
        SDL_InvalidParamError("height");
        return NULL;
    }

    CHECK_PARAM(format == SDL_PIXELFORMAT_UNKNOWN) {
        SDL_InvalidParamError("format");
        return NULL;
    }

    if (!SDL_CalculateSurfaceSize(format, width, height, &size, &pitch, false /* not minimal pitch */)) {
        // Overflow...
        return NULL;
    }
    if (pitch > SDL_MAX_SINT32) {
        SDL_SetError("pitch would overflow");
        return NULL;
    }
    if (width > 0 && height > 0 && format != SDL_PIXELFORMAT_MJPG && SDL_SurfaceAllocationExceedsRAM(size)) {
        SDL_OutOfMemory();
        return NULL;
    }

    // Allocate and initialize the surface
    surface = (SDL_Surface *)SDL_malloc(sizeof(*surface));
    if (!surface) {
        return NULL;
    }

    if (!SDL_InitializeSurface(surface, width, height, format, SDL_COLORSPACE_UNKNOWN, 0, NULL, (int)pitch, false)) {
        return NULL;
    }

    if (surface->w && surface->h && format != SDL_PIXELFORMAT_MJPG) {
        if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_SURFACE, (Uint64)size)) {
            SDL_DestroySurface(surface);
            return NULL;
        }
        surface->budget_bytes = size;
        surface->flags &= ~SDL_SURFACE_PREALLOCATED;
        if (SDL_GetHintBoolean("SDL_SURFACE_MALLOC", false)) {
            if (clear_surface) {
                surface->pixels = SDL_calloc(1, size);
            } else {
                surface->pixels = SDL_malloc(size);
            }
        } else {
            surface->flags |= SDL_SURFACE_SIMD_ALIGNED;
            if (clear_surface) {
                surface->pixels = SDL_aligned_alloc_zero(SDL_GetSIMDAlignment(), size);
            } else {
                surface->pixels = SDL_aligned_alloc(SDL_GetSIMDAlignment(), size);
            }
        }
        if (!surface->pixels) {
            SDL_DestroySurface(surface);
            return NULL;
        }
    }
    return surface;
}

SDL_Surface *SDL_CreateSurfaceZeroed(int width, int height, SDL_PixelFormat format)
{
    return SDL_CreateSurfaceInternal(width, height, format, true);
}

SDL_Surface *SDL_CreateSurfaceUninitialized(int width, int height, SDL_PixelFormat format)
{
    return SDL_CreateSurfaceInternal(width, height, format, false);
}

SDL_Surface *SDL_CreateSurface(int width, int height, SDL_PixelFormat format)
{
    return SDL_CreateSurfaceZeroed(width, height, format);
}


/*
 * Create an RGB surface from an existing memory buffer using the given
 * enum SDL_PIXELFORMAT_* format
 */
SDL_Surface *SDL_CreateSurfaceFrom(int width, int height, SDL_PixelFormat format, void *pixels, int pitch)
{
    CHECK_PARAM(width < 0) {
        SDL_InvalidParamError("width");
        return NULL;
    }

    CHECK_PARAM(height < 0) {
        SDL_InvalidParamError("height");
        return NULL;
    }

    CHECK_PARAM(format == SDL_PIXELFORMAT_UNKNOWN) {
        SDL_InvalidParamError("format");
        return NULL;
    }

    if (pitch == 0 && !pixels) {
        // The application will fill these in later with valid values
    } else {
        size_t minimalPitch;

        if (!SDL_CalculateSurfaceSize(format, width, height, NULL, &minimalPitch, true /* minimal pitch */)) {
            // Overflow...
            return NULL;
        }

        CHECK_PARAM(pitch < 0 || (size_t)pitch < minimalPitch) {
            SDL_InvalidParamError("pitch");
            return NULL;
        }
    }

    // Allocate and initialize the surface
    SDL_Surface *surface = (SDL_Surface *)SDL_malloc(sizeof(*surface));
    if (!surface ||
        !SDL_InitializeSurface(surface, width, height, format, SDL_COLORSPACE_UNKNOWN, 0, pixels, pitch, false)) {
        return NULL;
    }
    return surface;
}

SDL_PropertiesID SDL_GetSurfaceProperties(SDL_Surface *surface)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return 0;
    }

    if (!surface->props) {
        surface->props = SDL_CreateProperties();
    }
    return surface->props;
}

bool SDL_SetSurfaceColorspace(SDL_Surface *surface, SDL_Colorspace colorspace)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (surface->colorspace != colorspace) {
        surface->colorspace = colorspace;
        SDL_InvalidateMap(&surface->map);
    }
    return true;
}

SDL_Colorspace SDL_GetSurfaceColorspace(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return SDL_COLORSPACE_UNKNOWN;
    }

    return surface->colorspace;
}

float SDL_GetDefaultSDRWhitePoint(SDL_Colorspace colorspace)
{
    return SDL_GetSurfaceSDRWhitePoint(NULL, colorspace);
}

float SDL_GetSurfaceSDRWhitePoint(SDL_Surface *surface, SDL_Colorspace colorspace)
{
    SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(colorspace);

    if (transfer == SDL_TRANSFER_CHARACTERISTICS_LINEAR ||
        transfer == SDL_TRANSFER_CHARACTERISTICS_PQ) {
        SDL_PropertiesID props;
        float default_value = 1.0f;

        if (SDL_SurfaceValid(surface)) {
            props = surface->props;
        } else {
            props = 0;
        }
        if (transfer == SDL_TRANSFER_CHARACTERISTICS_PQ) {
            /* The older standards use an SDR white point of 100 nits.
             * ITU-R BT.2408-6 recommends using an SDR white point of 203 nits.
             * This is the default Chrome uses, and what a lot of game content
             * assumes, so we'll go with that.
             */
            const float DEFAULT_PQ_SDR_WHITE_POINT = 203.0f;
            default_value = DEFAULT_PQ_SDR_WHITE_POINT;
        }
        return SDL_GetFloatProperty(props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, default_value);
    }
    return 1.0f;
}

float SDL_GetDefaultHDRHeadroom(SDL_Colorspace colorspace)
{
    return SDL_GetSurfaceHDRHeadroom(NULL, colorspace);
}

float SDL_GetSurfaceHDRHeadroom(SDL_Surface *surface, SDL_Colorspace colorspace)
{
    SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(colorspace);

    if (transfer == SDL_TRANSFER_CHARACTERISTICS_LINEAR ||
        transfer == SDL_TRANSFER_CHARACTERISTICS_PQ) {
        SDL_PropertiesID props;
        float default_value = 0.0f;

        if (SDL_SurfaceValid(surface)) {
            props = surface->props;
        } else {
            props = 0;
        }
        return SDL_GetFloatProperty(props, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, default_value);
    }
    return 1.0f;
}

SDL_Palette *SDL_CreateSurfacePalette(SDL_Surface *surface)
{
    SDL_Palette *palette;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    CHECK_PARAM(!SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
        SDL_SetError("The surface is not indexed format");
        return NULL;
    }

    palette = SDL_CreatePalette((1 << SDL_BITSPERPIXEL(surface->format)));
    if (!palette) {
        return NULL;
    }

    if (palette->ncolors == 2) {
        // Create a black and white bitmap palette
        palette->colors[0].r = 0xFF;
        palette->colors[0].g = 0xFF;
        palette->colors[0].b = 0xFF;
        palette->colors[1].r = 0x00;
        palette->colors[1].g = 0x00;
        palette->colors[1].b = 0x00;
    }

    if (!SDL_SetSurfacePalette(surface, palette)) {
        SDL_DestroyPalette(palette);
        return NULL;
    }

    // The surface has retained the palette, we can remove the reference here
    SDL_assert(palette->refcount == 2);
    SDL_DestroyPalette(palette);
    return palette;
}

bool SDL_SetSurfacePalette(SDL_Surface *surface, SDL_Palette *palette)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(palette && !SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
        return SDL_SetError("Surface doesn't use a palette");
    }

    CHECK_PARAM(palette && palette->ncolors > (1 << SDL_BITSPERPIXEL(surface->format))) {
        return SDL_SetError("Palette doesn't match surface format");
    }

    if (palette != surface->palette) {
        if (surface->palette) {
            SDL_DestroyPalette(surface->palette);
        }

        surface->palette = palette;

        if (surface->palette) {
            // The palette can be shared with surfaces on other threads
            SDL_AtomicIncRef((SDL_AtomicInt *)&surface->palette->refcount);
        }
    }

    SDL_InvalidateMap(&surface->map);

    return true;
}

SDL_Palette *SDL_GetSurfacePalette(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return NULL;
    }

    return surface->palette;
}

// Alternate images can be shared by surfaces on different threads, so changes of the reference count are atomic
static void SDL_AddSurfaceReference(SDL_Surface *surface)
{
    SDL_AtomicIncRef((SDL_AtomicInt *)&surface->refcount);
}

bool SDL_AddSurfaceAlternateImage(SDL_Surface *surface, SDL_Surface *image)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(!SDL_SurfaceValid(image) || surface == image) {
        return SDL_InvalidParamError("image");
    }

    SDL_Surface **images = (SDL_Surface **)SDL_realloc(surface->images, (surface->num_images + 1) * sizeof(*images));
    if (!images) {
        return false;
    }
    images[surface->num_images] = image;
    surface->images = images;
    ++surface->num_images;
    SDL_AddSurfaceReference(image);
    return true;
}

bool SDL_SurfaceHasAlternateImages(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    return (surface->num_images > 0);
}

SDL_Surface **SDL_GetSurfaceImages(SDL_Surface *surface, int *count)
{
    if (count) {
        *count = 0;
    }

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    int num_images = 1 + surface->num_images;
    SDL_Surface **images = (SDL_Surface **)SDL_malloc((num_images + 1) * sizeof(*images));
    if (!images) {
        return NULL;
    }
    images[0] = surface;
    if (surface->num_images > 0) {
        SDL_memcpy(&images[1], surface->images, (surface->num_images * sizeof(images[1])));
    }
    images[num_images] = NULL;

    if (count) {
        *count = num_images;
    }
    return images;
}

SDL_Surface *SDL_GetSurfaceImage(SDL_Surface *surface, float display_scale)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    if (!SDL_SurfaceHasAlternateImages(surface)) {
        SDL_AddSurfaceReference(surface);
        return surface;
    }

    // This surface has high DPI images, pick the best one available, or scale one to the correct size
    SDL_Surface **images = SDL_GetSurfaceImages(surface, NULL);
    if (!images) {
        // Failure, fall back to the existing surface
        SDL_AddSurfaceReference(surface);
        return surface;
    }

    // Find closest image. Images that are larger than the
    // desired size are preferred over images that are smaller.
    if (SDL_isnanf(display_scale) || SDL_isinff(display_scale) || display_scale <= 0.0f) {
        SDL_free(images);
        SDL_AddSurfaceReference(surface);
        return surface;
    }
    const double desired_w_d = SDL_round((double)surface->w * (double)display_scale);
    const double desired_h_d = SDL_round((double)surface->h * (double)display_scale);
    if (desired_w_d > (double)SDL_MAX_SINT32 || desired_h_d > (double)SDL_MAX_SINT32) {
        SDL_free(images);
        SDL_AddSurfaceReference(surface);
        return surface;
    }
    SDL_Surface *closest = NULL;
    int desired_w = (int)desired_w_d;
    int desired_h = (int)desired_h_d;
    Sint64 desired_size = (Sint64)desired_w * (Sint64)desired_h;
    Sint64 closest_distance = -1;
    Sint64 closest_size = -1;
    for (int i = 0; images[i]; ++i) {
        SDL_Surface *candidate = images[i];
        Sint64 size = (Sint64)candidate->w * (Sint64)candidate->h;
        Sint64 delta_w = (Sint64)candidate->w - (Sint64)desired_w;
        Sint64 delta_h = (Sint64)candidate->h - (Sint64)desired_h;
        Sint64 distance = (delta_w * delta_w) + (delta_h * delta_h);
        if (closest_distance < 0 || distance < closest_distance ||
            (size > desired_size && closest_size < desired_size)) {
            closest = candidate;
            closest_distance = distance;
            closest_size = size;
        }
    }
    SDL_free(images);
    SDL_assert(closest != NULL);    // We should always have at least one surface

    if (closest->w == desired_w && closest->h == desired_h) {
        SDL_AddSurfaceReference(closest);
        return closest;
    }

    // We need to scale the image to the correct size
    SDL_Surface *scaled = SDL_ScaleSurface(closest, desired_w, desired_h, SDL_SCALEMODE_LINEAR);
    if (!scaled) {
        // Failure, fall back to the closest surface
        SDL_AddSurfaceReference(closest);
        return closest;
    }
    return scaled;
}

void SDL_RemoveSurfaceAlternateImages(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return;
    }

    if (surface->num_images > 0) {
        for (int i = 0; i < surface->num_images; ++i) {
            SDL_DestroySurface(surface->images[i]);
        }
        SDL_free(surface->images);
        surface->images = NULL;
        surface->num_images = 0;
    }
}

bool SDL_SetSurfaceRLE(SDL_Surface *surface, bool enabled)
{
    int flags;

    CHECK_PARAM(!SDL_SurfaceValid(surface) || SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        return SDL_InvalidParamError("surface");
    }

    flags = surface->map.info.flags;
    if (enabled) {
        surface->map.info.flags |= SDL_COPY_RLE_DESIRED;
    } else {
        surface->map.info.flags &= ~SDL_COPY_RLE_DESIRED;
    }
    if (surface->map.info.flags != flags) {
        SDL_InvalidateMap(&surface->map);
    }
    return true;
}

bool SDL_SurfaceHasRLE(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    if (!(surface->map.info.flags & SDL_COPY_RLE_DESIRED)) {
        return false;
    }

    return true;
}

bool SDL_SetSurfaceColorKey(SDL_Surface *surface, bool enabled, Uint32 key)
{
    int flags;
    Uint32 old_key;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(surface->palette && key >= ((Uint32)surface->palette->ncolors)) {
        return SDL_InvalidParamError("key");
    }

    flags = surface->map.info.flags;
    old_key = surface->map.info.colorkey;
    if (enabled) {
        surface->map.info.flags |= SDL_COPY_COLORKEY;
        surface->map.info.colorkey = key;
    } else {
        surface->map.info.flags &= ~SDL_COPY_COLORKEY;
    }
    if (surface->map.info.flags != flags || surface->map.info.colorkey != old_key) {
        SDL_InvalidateMap(&surface->map);
    }

    return true;
}

bool SDL_SurfaceHasColorKey(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    if (!(surface->map.info.flags & SDL_COPY_COLORKEY)) {
        return false;
    }

    return true;
}

bool SDL_GetSurfaceColorKey(SDL_Surface *surface, Uint32 *key)
{
    if (key) {
        *key = 0;
    }

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(!(surface->map.info.flags & SDL_COPY_COLORKEY)) {
        return SDL_SetError("Surface doesn't have a colorkey");
    }

    if (key) {
        *key = surface->map.info.colorkey;
    }
    return true;
}

/* This is a fairly slow function to switch from colorkey to alpha
   NB: it doesn't handle bpp 1 or 3, because they have no alpha channel */
static void SDL_ConvertColorkeyToAlpha(SDL_Surface *surface, bool ignore_alpha)
{
    int x, y, bpp;

    if (!SDL_SurfaceValid(surface)) {
        return;
    }

    if (!(surface->map.info.flags & SDL_COPY_COLORKEY) ||
        !SDL_ISPIXELFORMAT_ALPHA(surface->format)) {
        return;
    }

    bpp = SDL_BYTESPERPIXEL(surface->format);

    SDL_LockSurface(surface);

    if (!surface->pixels) {
        // There's nothing to change, but the new surface doesn't have a colorkey either
    } else if (bpp == 2) {
        Uint16 *row, *spot;
        Uint16 ckey = (Uint16)surface->map.info.colorkey;
        Uint16 mask = (Uint16)(~surface->fmt->Amask);

        // Ignore, or not, alpha in colorkey comparison
        if (ignore_alpha) {
            ckey &= mask;
            row = (Uint16 *)surface->pixels;
            for (y = surface->h; y--;) {
                spot = row;
                for (x = surface->w; x--;) {
                    if ((*spot & mask) == ckey) {
                        *spot &= mask;
                    }
                    ++spot;
                }
                row += surface->pitch / 2;
            }
        } else {
            row = (Uint16 *)surface->pixels;
            for (y = surface->h; y--;) {
                spot = row;
                for (x = surface->w; x--;) {
                    if (*spot == ckey) {
                        *spot &= mask;
                    }
                    ++spot;
                }
                row += surface->pitch / 2;
            }
        }
    } else if (bpp == 4) {
        Uint32 *row, *spot;
        Uint32 ckey = surface->map.info.colorkey;
        Uint32 mask = ~surface->fmt->Amask;

        // Ignore, or not, alpha in colorkey comparison
        if (ignore_alpha) {
            ckey &= mask;
            row = (Uint32 *)surface->pixels;
            for (y = surface->h; y--;) {
                spot = row;
                for (x = surface->w; x--;) {
                    if ((*spot & mask) == ckey) {
                        *spot &= mask;
                    }
                    ++spot;
                }
                row += surface->pitch / 4;
            }
        } else {
            row = (Uint32 *)surface->pixels;
            for (y = surface->h; y--;) {
                spot = row;
                for (x = surface->w; x--;) {
                    if (*spot == ckey) {
                        *spot &= mask;
                    }
                    ++spot;
                }
                row += surface->pitch / 4;
            }
        }
    }

    SDL_UnlockSurface(surface);

    SDL_SetSurfaceColorKey(surface, false, 0);
    SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_BLEND);
}

/* The same for formats with more than 4 bytes per pixel. A colorkey has 32 bits,
   so these surfaces can't have one, and the key is a whole pixel instead.
   The alpha of the key is ignored. */
static void SDL_ConvertLargeColorkeyToAlpha(SDL_Surface *surface, const Uint8 *key)
{
    if (!surface->pixels || !SDL_ISPIXELFORMAT_ALPHA(surface->format)) {
        return;
    }

    const int bpp = SDL_BYTESPERPIXEL(surface->format);
    const int channel_size = bpp / 4;
    const bool alpha_first = (SDL_PIXELORDER(surface->format) == SDL_ARRAYORDER_ARGB ||
                              SDL_PIXELORDER(surface->format) == SDL_ARRAYORDER_ABGR);
    const int alpha_offset = alpha_first ? 0 : 3 * channel_size;
    const int color_offset = alpha_first ? channel_size : 0;

    Uint8 *row = (Uint8 *)surface->pixels;
    for (int y = surface->h; y--;) {
        Uint8 *spot = row;
        for (int x = surface->w; x--;) {
            if (SDL_memcmp(spot + color_offset, key + color_offset, 3 * channel_size) == 0) {
                SDL_memset(spot + alpha_offset, 0, channel_size);
            }
            spot += bpp;
        }
        row += surface->pitch;
    }
}

bool SDL_SetSurfaceColorMod(SDL_Surface *surface, Uint8 r, Uint8 g, Uint8 b)
{
    int flags;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    surface->map.info.r = r;
    surface->map.info.g = g;
    surface->map.info.b = b;

    flags = surface->map.info.flags;
    if (r != 0xFF || g != 0xFF || b != 0xFF) {
        surface->map.info.flags |= SDL_COPY_MODULATE_COLOR;
    } else {
        surface->map.info.flags &= ~SDL_COPY_MODULATE_COLOR;
    }
    if (surface->map.info.flags != flags) {
        SDL_InvalidateMap(&surface->map);
    }
    return true;
}

bool SDL_GetSurfaceColorMod(SDL_Surface *surface, Uint8 *r, Uint8 *g, Uint8 *b)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        if (r) {
            *r = 255;
        }
        if (g) {
            *g = 255;
        }
        if (b) {
            *b = 255;
        }
        return SDL_InvalidParamError("surface");
    }

    if (r) {
        *r = surface->map.info.r;
    }
    if (g) {
        *g = surface->map.info.g;
    }
    if (b) {
        *b = surface->map.info.b;
    }
    return true;
}

bool SDL_SetSurfaceAlphaMod(SDL_Surface *surface, Uint8 alpha)
{
    int flags;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    surface->map.info.a = alpha;

    flags = surface->map.info.flags;
    if (alpha != 0xFF) {
        surface->map.info.flags |= SDL_COPY_MODULATE_ALPHA;
    } else {
        surface->map.info.flags &= ~SDL_COPY_MODULATE_ALPHA;
    }
    if (surface->map.info.flags != flags) {
        SDL_InvalidateMap(&surface->map);
    }
    return true;
}

bool SDL_GetSurfaceAlphaMod(SDL_Surface *surface, Uint8 *alpha)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        if (alpha) {
            *alpha = 255;
        }
        return SDL_InvalidParamError("surface");
    }

    if (alpha) {
        *alpha = surface->map.info.a;
    }
    return true;
}

bool SDL_SetSurfaceBlendMode(SDL_Surface *surface, SDL_BlendMode blendMode)
{
    int flags;
    bool result = true;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(blendMode == SDL_BLENDMODE_INVALID) {
        return SDL_InvalidParamError("blendMode");
    }

    flags = surface->map.info.flags;
    surface->map.info.flags &= ~SDL_COPY_BLEND_MASK;
    switch (blendMode) {
    case SDL_BLENDMODE_NONE:
        break;
    case SDL_BLENDMODE_BLEND:
        surface->map.info.flags |= SDL_COPY_BLEND;
        break;
    case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
        surface->map.info.flags |= SDL_COPY_BLEND_PREMULTIPLIED;
        break;
    case SDL_BLENDMODE_ADD:
        surface->map.info.flags |= SDL_COPY_ADD;
        break;
    case SDL_BLENDMODE_ADD_PREMULTIPLIED:
        surface->map.info.flags |= SDL_COPY_ADD_PREMULTIPLIED;
        break;
    case SDL_BLENDMODE_MOD:
        surface->map.info.flags |= SDL_COPY_MOD;
        break;
    case SDL_BLENDMODE_MUL:
        surface->map.info.flags |= SDL_COPY_MUL;
        break;
    default:
        result = SDL_Unsupported();
        break;
    }

    if (surface->map.info.flags != flags) {
        SDL_InvalidateMap(&surface->map);
    }

    return result;
}

bool SDL_GetSurfaceBlendMode(SDL_Surface *surface, SDL_BlendMode *blendMode)
{
    if (blendMode) {
        *blendMode = SDL_BLENDMODE_INVALID;
    }

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (!blendMode) {
        return true;
    }

    switch (surface->map.info.flags & SDL_COPY_BLEND_MASK) {
    case SDL_COPY_BLEND:
        *blendMode = SDL_BLENDMODE_BLEND;
        break;
    case SDL_COPY_BLEND_PREMULTIPLIED:
        *blendMode = SDL_BLENDMODE_BLEND_PREMULTIPLIED;
        break;
    case SDL_COPY_ADD:
        *blendMode = SDL_BLENDMODE_ADD;
        break;
    case SDL_COPY_ADD_PREMULTIPLIED:
        *blendMode = SDL_BLENDMODE_ADD_PREMULTIPLIED;
        break;
    case SDL_COPY_MOD:
        *blendMode = SDL_BLENDMODE_MOD;
        break;
    case SDL_COPY_MUL:
        *blendMode = SDL_BLENDMODE_MUL;
        break;
    default:
        *blendMode = SDL_BLENDMODE_NONE;
        break;
    }
    return true;
}

// Clip a rectangle to an area of a surface. SDL_GetRectIntersection() doesn't accept very large rectangles, but they are fine here.
bool SDL_ClipRect(const SDL_Rect *rect, const SDL_Rect *clip, SDL_Rect *result)
{
    const int x = SDL_max(rect->x, clip->x);
    const int y = SDL_max(rect->y, clip->y);
    const Sint64 right = SDL_min((Sint64)rect->x + rect->w, (Sint64)clip->x + clip->w);
    const Sint64 bottom = SDL_min((Sint64)rect->y + rect->h, (Sint64)clip->y + clip->h);
    result->x = x;
    result->y = y;
    result->w = (int)SDL_max(right - x, SDL_MIN_SINT32);
    result->h = (int)SDL_max(bottom - y, SDL_MIN_SINT32);
    return !SDL_RectEmpty(result);
}

bool SDL_SetSurfaceClipRect(SDL_Surface *surface, const SDL_Rect *rect)
{
    SDL_Rect full_rect;

    // Don't do anything if there's no surface to act on
    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    // Set up the full surface rectangle
    full_rect.x = 0;
    full_rect.y = 0;
    full_rect.w = surface->w;
    full_rect.h = surface->h;

    // Set the clipping rectangle
    if (!rect) {
        surface->clip_rect = full_rect;
        return true;
    }

    return SDL_ClipRect(rect, &full_rect, &surface->clip_rect);
}

bool SDL_GetSurfaceClipRect(SDL_Surface *surface, SDL_Rect *rect)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        if (rect) {
            SDL_zerop(rect);
        }
        return SDL_InvalidParamError("surface");
    }
    CHECK_PARAM(!rect) {
        return SDL_InvalidParamError("rect");
    }
    *rect = surface->clip_rect;
    return true;
}

/*
 * Set up a blit between two surfaces -- split into three parts:
 * The upper part, SDL_BlitSurface(), performs clipping and rectangle
 * verification.  The lower part is a pointer to a low level
 * accelerated blitting function.
 *
 * These parts are separated out and each used internally by this
 * library in the optimum places.  They are exported so that if
 * you know exactly what you are doing, you can optimize your code
 * by calling the one(s) you need.
 */
bool SDL_BlitSurfaceUnchecked(SDL_Surface *src, const SDL_Rect *srcrect,
                             SDL_Surface *dst, const SDL_Rect *dstrect)
{
#ifdef SDL_HAVE_RLE
    // The RLE data is discarded when the surface is locked as the destination
    if (src == dst && (src->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        SDL_UnRLESurface(src);
    }
#endif

    // Check to make sure the blit mapping is valid
    if (!SDL_ValidateMap(src, dst)) {
        return false;
    }
    return src->map.blit(src, srcrect, dst, dstrect);
}

bool SDL_BlitSurface(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_Rect r_src, r_dst;

    // Make sure the surfaces aren't locked
    CHECK_PARAM(!SDL_SurfaceValid(src) || (!src->pixels && !SDL_MUSTLOCK(src))) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst) || (!dst->pixels && !SDL_MUSTLOCK(dst))) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM((src->flags & SDL_SURFACE_LOCKED) || (dst->flags & SDL_SURFACE_LOCKED)) {
        return SDL_SetError("Surfaces must not be locked during blit");
    }

    // Fast path for unclipped full-surface blits (avoids 64-bit SDL_ClipRect work on the hot path)
    if (!srcrect && !dstrect &&
        src->w > 0 && src->h > 0 &&
        dst->clip_rect.x == 0 && dst->clip_rect.y == 0 &&
        dst->clip_rect.w == dst->w && dst->clip_rect.h == dst->h &&
        src->w <= dst->w && src->h <= dst->h) {
        r_src.x = 0;
        r_src.y = 0;
        r_src.w = src->w;
        r_src.h = src->h;
        if (src->map.info.flags & SDL_COPY_NEAREST) {
            src->map.info.flags &= ~SDL_COPY_NEAREST;
            SDL_InvalidateMap(&src->map);
        }
        return SDL_BlitSurfaceUnchecked(src, &r_src, dst, &r_src);
    }

    // Full src surface
    r_src.x = 0;
    r_src.y = 0;
    r_src.w = src->w;
    r_src.h = src->h;

    if (dstrect) {
        r_dst.x = dstrect->x;
        r_dst.y = dstrect->y;
    } else {
        r_dst.x = 0;
        r_dst.y = 0;
    }

    // clip the source rectangle to the source surface
    if (srcrect) {
        SDL_Rect tmp;
        if (!SDL_ClipRect(srcrect, &r_src, &tmp)) {
            return true;
        }

        // Shift dstrect, if srcrect origin has changed
        r_dst.x = (int)SDL_clamp((Sint64)r_dst.x + (Sint64)tmp.x - (Sint64)srcrect->x, SDL_MIN_SINT32, SDL_MAX_SINT32);
        r_dst.y = (int)SDL_clamp((Sint64)r_dst.y + (Sint64)tmp.y - (Sint64)srcrect->y, SDL_MIN_SINT32, SDL_MAX_SINT32);

        // Update srcrect
        r_src = tmp;
    }

    // There're no dstrect.w/h parameters. It's the same as srcrect
    r_dst.w = r_src.w;
    r_dst.h = r_src.h;

    // clip the destination rectangle against the clip rectangle
    {
        SDL_Rect tmp;
        if (!SDL_ClipRect(&r_dst, &dst->clip_rect, &tmp)) {
            return true;
        }

        // Shift srcrect, if dstrect has changed
        r_src.x += tmp.x - r_dst.x;
        r_src.y += tmp.y - r_dst.y;
        r_src.w = tmp.w;
        r_src.h = tmp.h;

        // Update dstrect
        r_dst = tmp;
    }

    if (r_dst.w <= 0 || r_dst.h <= 0) {
        // No-op.
        return true;
    }

    // Switch back to a fast blit if we were previously stretching
    if (src->map.info.flags & SDL_COPY_NEAREST) {
        src->map.info.flags &= ~SDL_COPY_NEAREST;
        SDL_InvalidateMap(&src->map);
    }

    return SDL_BlitSurfaceUnchecked(src, &r_src, dst, &r_dst);
}

// Check that no pixel can be translucent, without the alpha mod
static bool SDL_SurfaceIsOpaque(SDL_Surface *surface)
{
    if (surface->palette) {
        bool is_opaque, has_alpha_channel;
        SDL_DetectPalette(surface->palette, &is_opaque, &has_alpha_channel);
        return is_opaque;
    }
    return !SDL_ISPIXELFORMAT_ALPHA(surface->format);
}

// Get the color of the colorkey. This fails if there is none, or if it can't match any pixel.
static bool SDL_GetSurfaceColorKeyRGB(SDL_Surface *surface, Uint8 *r, Uint8 *g, Uint8 *b)
{
    const Uint32 key = surface->map.info.colorkey;

    if (!SDL_SurfaceHasColorKey(surface) ||
        SDL_ISPIXELFORMAT_FOURCC(surface->format) || SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) ||
        (surface->palette && key >= (Uint32)surface->palette->ncolors)) {
        return false;
    }
    SDL_GetRGB(key, surface->fmt, surface->palette, r, g, b);
    return true;
}

// Scaling formats with less than 8 bits per pixel (this includes YUV) isn't supported, convert the surface to RGBA for that
static SDL_Surface *SDL_ConvertSurfaceForScaling(SDL_Surface *surface, SDL_PixelFormat dst_format)
{
    SDL_BlendMode blendMode;
    Uint8 r, g, b;
    SDL_PixelFormat format = SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(dst_format));
    SDL_Surface *convert = SDL_ConvertSurface(surface, format);
    if (!convert) {
        return NULL;
    }

    SDL_GetSurfaceBlendMode(surface, &blendMode);
    if (SDL_GetSurfaceColorKeyRGB(surface, &r, &g, &b)) {
        // The colorkey was converted to alpha
        if (blendMode == SDL_BLENDMODE_NONE && SDL_SurfaceIsOpaque(surface) &&
            (surface->map.info.a == SDL_ALPHA_OPAQUE || !SDL_ISPIXELFORMAT_ALPHA(dst_format))) {
            // Blending skips the transparent pixels and is the same as copying for the opaque ones, without the alpha mod
            blendMode = SDL_BLENDMODE_BLEND;
            SDL_SetSurfaceAlphaMod(convert, SDL_ALPHA_OPAQUE);
        } else if (blendMode != SDL_BLENDMODE_BLEND && blendMode != SDL_BLENDMODE_ADD) {
            // These modes would draw the transparent pixels, or the alpha mod is the new alpha of the destination
            SDL_SetSurfaceColorKey(convert, true, SDL_MapSurfaceRGB(convert, r, g, b));
        }
    }
    SDL_SetSurfaceBlendMode(convert, blendMode);
    return convert;
}

static SDL_Surface *SDL_ScaleSurfaceInternal(SDL_Surface *surface, int width, int height, SDL_ScaleMode scaleMode);
static bool SDL_CopyColorPropertiesToSurface(SDL_PropertiesID props, SDL_Surface *surface);

static bool SDL_BlitSurfaceClippedScaled(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect, SDL_ScaleMode scaleMode)
{
    // We need to scale first, then blit into dst because we're clipping in the destination surface pixel coordinates
    bool result;

    if (SDL_BITSPERPIXEL(src->format) < 8) {
        // Convert the whole surface, the source rectangle might not start at a byte boundary
        SDL_Surface *tmp = SDL_ConvertSurfaceForScaling(src, dst->format);
        if (!tmp) {
            return false;
        }
        result = SDL_BlitSurfaceClippedScaled(tmp, srcrect, dst, dstrect, scaleMode);
        SDL_DestroySurface(tmp);
        return result;
    }

    if (SDL_MUSTLOCK(src)) {
        // Locking restores the pixels of an RLE encoded surface, but the scaled blit doesn't accept locked surfaces
        if (!SDL_LockSurface(src)) {
            return false;
        }
        SDL_UnlockSurface(src);
    }

    // Use a read-only stack view of the source sub-rectangle rather than mutating src->w/h/pixels in place
    SDL_Surface sub_src;
    Uint8 *sub_pixels = (Uint8 *)src->pixels + (size_t)srcrect->y * (size_t)src->pitch +
                        (size_t)srcrect->x * (size_t)SDL_BYTESPERPIXEL(src->format);
    if (!SDL_InitializeSurface(&sub_src, srcrect->w, srcrect->h, src->format, src->colorspace, 0, sub_pixels, src->pitch, true)) {
        return false;
    }
    if (src->palette) {
        SDL_SetSurfacePalette(&sub_src, src->palette);
    }
    if (src->props && !SDL_CopyColorPropertiesToSurface(src->props, &sub_src)) {
        SDL_DestroySurface(&sub_src);
        return false;
    }
    sub_src.map.info.r = src->map.info.r;
    sub_src.map.info.g = src->map.info.g;
    sub_src.map.info.b = src->map.info.b;
    sub_src.map.info.a = src->map.info.a;
    sub_src.map.info.colorkey = src->map.info.colorkey;
    sub_src.map.info.flags = (src->map.info.flags & ~(SDL_COPY_RLE_DESIRED | SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY));

    SDL_Surface *scaled = SDL_ScaleSurfaceInternal(&sub_src, dstrect->w, dstrect->h, scaleMode);
    SDL_DestroySurface(&sub_src);
    if (scaled) {
        result = SDL_BlitSurface(scaled, NULL, dst, dstrect);
        SDL_DestroySurface(scaled);
    } else {
        result = false;
    }
    return result;
}

bool SDL_BlitSurfaceScaled(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect, SDL_ScaleMode scaleMode)
{
    SDL_Rect r_src, r_dst;
    bool result;

    // Make sure the surfaces aren't locked
    CHECK_PARAM(!SDL_SurfaceValid(src) || (!src->pixels && !SDL_MUSTLOCK(src))) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst) || (!dst->pixels && !SDL_MUSTLOCK(dst))) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM((src->flags & SDL_SURFACE_LOCKED) || (dst->flags & SDL_SURFACE_LOCKED)) {
        return SDL_SetError("Surfaces must not be locked during blit");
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

    int src_w = srcrect ? srcrect->w : src->w;
    int src_h = srcrect ? srcrect->h : src->h;
    int dst_w = dstrect ? dstrect->w : dst->w;
    int dst_h = dstrect ? dstrect->h : dst->h;
    if (src_w == dst_w && src_h == dst_h) {
        // No scaling, defer to regular blit
        return SDL_BlitSurface(src, srcrect, dst, dstrect);
    }

    if (src->w == 0 || src->h == 0) {
        // Nothing to do
        return true;
    }

    // Full src surface
    r_src.x = 0;
    r_src.y = 0;
    r_src.w = src->w;
    r_src.h = src->h;

    if (dstrect) {
        r_dst.x = dstrect->x;
        r_dst.y = dstrect->y;
        r_dst.w = dstrect->w;
        r_dst.h = dstrect->h;
    } else {
        r_dst.x = 0;
        r_dst.y = 0;
        r_dst.w = dst->w;
        r_dst.h = dst->h;
    }

    // clip the source rectangle to the source surface
    if (srcrect) {
        SDL_Rect desired, tmp;
        desired.x = srcrect->x;
        desired.y = srcrect->y;
        desired.w = SDL_max(srcrect->w, 1);
        desired.h = SDL_max(srcrect->h, 1);
        if (!SDL_ClipRect(&desired, &r_src, &tmp)) {
            return true;
        }

        // Shift dstrect, if srcrect origin has changed
        r_dst.x = (int)SDL_clamp((Sint64)r_dst.x + ((Sint64)tmp.x - (Sint64)desired.x) * (Sint64)r_dst.w / (Sint64)desired.w, SDL_MIN_SINT32, SDL_MAX_SINT32);
        r_dst.y = (int)SDL_clamp((Sint64)r_dst.y + ((Sint64)tmp.y - (Sint64)desired.y) * (Sint64)r_dst.h / (Sint64)desired.h, SDL_MIN_SINT32, SDL_MAX_SINT32);
        r_dst.w = (int)SDL_clamp((Sint64)r_dst.w + ((Sint64)tmp.w - (Sint64)desired.w) * (Sint64)r_dst.w / (Sint64)desired.w, 0, SDL_MAX_SINT32);
        r_dst.h = (int)SDL_clamp((Sint64)r_dst.h + ((Sint64)tmp.h - (Sint64)desired.h) * (Sint64)r_dst.h / (Sint64)desired.h, 0, SDL_MAX_SINT32);

        // Update srcrect
        r_src = tmp;
    }

    SDL_Rect tmp;
    if (SDL_GetRectIntersection(&r_dst, &dst->clip_rect, &tmp) == false) {
        return true;
    }

    if (tmp.x != r_dst.x || tmp.y != r_dst.y || tmp.w != r_dst.w || tmp.h != r_dst.h) {
        // Need to do a clipped and scaled blit
        return SDL_BlitSurfaceClippedScaled(src, &r_src, dst, &r_dst, scaleMode);
    }

    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            return false;
        }
    }
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            if (SDL_MUSTLOCK(src)) {
                SDL_UnlockSurface(src);
            }
            return false;
        }
    }

    result = SDL_BlitSurfaceUncheckedScaled(src, &r_src, dst, &r_dst, scaleMode);

    if (SDL_MUSTLOCK(src)) {
        SDL_UnlockSurface(src);
    }
    if (SDL_MUSTLOCK(dst)) {
        SDL_UnlockSurface(dst);
    }
    return result;
}

/**
 *  This is a semi-private blit function and it performs low-level surface
 *  scaled blitting only.
 */
bool SDL_BlitSurfaceUncheckedScaled(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect, SDL_ScaleMode scaleMode)
{
    static const Uint32 complex_copy_flags = (SDL_COPY_MODULATE_MASK | SDL_COPY_BLEND_MASK | SDL_COPY_COLORKEY);

    if (srcrect->w > SDL_MAX_UINT16 || srcrect->h > SDL_MAX_UINT16 ||
        dstrect->w > SDL_MAX_UINT16 || dstrect->h > SDL_MAX_UINT16) {
        return SDL_SetError("Size too large for scaling");
    }

    if (!(src->map.info.flags & SDL_COPY_NEAREST)) {
        src->map.info.flags |= SDL_COPY_NEAREST;
        SDL_InvalidateMap(&src->map);
    }

    if (scaleMode == SDL_SCALEMODE_NEAREST || scaleMode == SDL_SCALEMODE_PIXELART) {
        if (!(src->map.info.flags & complex_copy_flags) &&
            src->format == dst->format &&
            (!SDL_ISPIXELFORMAT_INDEXED(src->format) ||
             // Without a palette the indices are copied, see SDL_MapSurface()
             (SDL_BITSPERPIXEL(src->format) == 8 && (!src->palette || !dst->palette || SDL_IsSamePalette(src->palette, dst->palette)))) &&
            SDL_BYTESPERPIXEL(src->format) <= 4) {
            return SDL_StretchSurface(src, srcrect, dst, dstrect, SDL_SCALEMODE_NEAREST);
        } else if (SDL_BITSPERPIXEL(src->format) < 8) {
            // Scaling bitmap not yet supported, convert to RGBA for blit
            bool result = false;
            SDL_Surface *tmp = SDL_ConvertSurfaceForScaling(src, dst->format);
            if (tmp) {
                result = SDL_BlitSurfaceUncheckedScaled(tmp, srcrect, dst, dstrect, SDL_SCALEMODE_NEAREST);
                SDL_DestroySurface(tmp);
            }
            return result;
        } else {
            return SDL_BlitSurfaceUnchecked(src, srcrect, dst, dstrect);
        }
    } else {
        if (!(src->map.info.flags & complex_copy_flags) &&
            src->format == dst->format &&
            SDL_ISPIXELFORMAT_PACKED_8888(src->format)) {
            // fast path
            return SDL_StretchSurface(src, srcrect, dst, dstrect, SDL_SCALEMODE_LINEAR);
        } else if (SDL_BITSPERPIXEL(src->format) < 8) {
            // Scaling bitmap not yet supported, convert to RGBA for blit
            bool result = false;
            SDL_Surface *tmp = SDL_ConvertSurfaceForScaling(src, dst->format);
            if (tmp) {
                result = SDL_BlitSurfaceUncheckedScaled(tmp, srcrect, dst, dstrect, scaleMode);
                SDL_DestroySurface(tmp);
            }
            return result;
        } else {
            // Use intermediate surface(s)
            SDL_Surface *tmp1 = NULL;
            bool result;
            SDL_Rect srcrect2;
            int is_complex_copy_flags = (src->map.info.flags & complex_copy_flags);
            bool colorkey_to_alpha = false;

            Uint8 r, g, b;
            Uint8 key_r = 0, key_g = 0, key_b = 0;
            Uint8 alpha;
            SDL_BlendMode blendMode;

            // Save source infos
            SDL_GetSurfaceColorMod(src, &r, &g, &b);
            SDL_GetSurfaceAlphaMod(src, &alpha);
            SDL_GetSurfaceBlendMode(src, &blendMode);
            srcrect2.x = srcrect->x;
            srcrect2.y = srcrect->y;
            srcrect2.w = srcrect->w;
            srcrect2.h = srcrect->h;

            const bool has_colorkey = SDL_GetSurfaceColorKeyRGB(src, &key_r, &key_g, &key_b);
            if (has_colorkey) {
                // The filter mixes the colorkey with other colors, so convert it to alpha if the blend mode can skip these pixels
                if (blendMode == SDL_BLENDMODE_NONE && SDL_SurfaceIsOpaque(src) &&
                    (alpha == SDL_ALPHA_OPAQUE || !SDL_ISPIXELFORMAT_ALPHA(dst->format))) {
                    // Blending is the same as copying for opaque pixels, if the alpha mod isn't used
                    blendMode = SDL_BLENDMODE_BLEND;
                    alpha = SDL_ALPHA_OPAQUE;
                }
                colorkey_to_alpha = (blendMode == SDL_BLENDMODE_BLEND || blendMode == SDL_BLENDMODE_ADD);
            }

            // Change source format if not appropriate for scaling
            if (!SDL_ISPIXELFORMAT_PACKED_8888(src->format) || colorkey_to_alpha) {
                SDL_PixelFormat fmt = SDL_PromotePixelFormatTo8888(dst->format);
                if (is_complex_copy_flags && !SDL_ISPIXELFORMAT_ALPHA(fmt)) {
                    fmt = SDL_PromotePixelFormatToAlpha(fmt);
                }

                // Keep the source colorspace, the final blit will convert to the destination colorspace
                tmp1 = SDL_ConvertSurfaceRectAndColorspace(src, srcrect, fmt, NULL, src->colorspace, src->props);
                if (!tmp1) {
                    return false;
                }
                src = tmp1;
                srcrect2.x = 0;
                srcrect2.y = 0;
            }

            // Intermediate scaling
            if (is_complex_copy_flags || src->format != dst->format) {
                SDL_Rect tmprect;
                SDL_Surface *tmp2 = SDL_CreateSurfaceUninitialized(dstrect->w, dstrect->h, src->format);
                if (!tmp2) {
                    SDL_DestroySurface(tmp1);
                    return false;
                }
                SDL_SetSurfaceColorspace(tmp2, src->colorspace);
                if (src->props) {
                    SDL_PropertiesID tmp2_props = SDL_GetSurfaceProperties(tmp2);
                    SDL_CopyProperties(src->props, tmp2_props);
                    SDL_ClearProperty(tmp2_props, "sdl2-compat.surface2");
                }
                SDL_StretchSurface(src, &srcrect2, tmp2, NULL, SDL_SCALEMODE_LINEAR);

                SDL_SetSurfaceColorMod(tmp2, r, g, b);
                SDL_SetSurfaceAlphaMod(tmp2, alpha);
                SDL_SetSurfaceBlendMode(tmp2, blendMode);
                if (has_colorkey && !colorkey_to_alpha) {
                    SDL_SetSurfaceColorKey(tmp2, true, SDL_MapSurfaceRGB(tmp2, key_r, key_g, key_b));
                }

                tmprect.x = 0;
                tmprect.y = 0;
                tmprect.w = dstrect->w;
                tmprect.h = dstrect->h;
                result = SDL_BlitSurfaceUnchecked(tmp2, &tmprect, dst, dstrect);
                SDL_DestroySurface(tmp2);
            } else {
                result = SDL_StretchSurface(src, &srcrect2, dst, dstrect, SDL_SCALEMODE_LINEAR);
            }

            SDL_DestroySurface(tmp1);
            return result;
        }
    }
}

bool SDL_BlitSurfaceTiled(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_Rect r_src, r_dst;

    // Make sure the surfaces aren't locked
    CHECK_PARAM(!SDL_SurfaceValid(src) || (!src->pixels && !SDL_MUSTLOCK(src))) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst) || (!dst->pixels && !SDL_MUSTLOCK(dst))) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM((src->flags & SDL_SURFACE_LOCKED) || (dst->flags & SDL_SURFACE_LOCKED)) {
        return SDL_SetError("Surfaces must not be locked during blit");
    }

    // Full src surface
    r_src.x = 0;
    r_src.y = 0;
    r_src.w = src->w;
    r_src.h = src->h;

    if (dstrect) {
        r_dst.x = dstrect->x;
        r_dst.y = dstrect->y;
        r_dst.w = dstrect->w;
        r_dst.h = dstrect->h;
    } else {
        r_dst.x = 0;
        r_dst.y = 0;
        r_dst.w = dst->w;
        r_dst.h = dst->h;
    }

    // clip the source rectangle to the source surface
    if (srcrect) {
        if (!SDL_ClipRect(srcrect, &r_src, &r_src)) {
            return true;
        }

        // For tiling we don't adjust the destination rectangle
    }

    // clip the destination rectangle against the clip rectangle
    {
        if (!SDL_ClipRect(&r_dst, &dst->clip_rect, &r_dst)) {
            return true;
        }

        // For tiling we don't adjust the source rectangle
    }

    // Switch back to a fast blit if we were previously stretching
    if (src->map.info.flags & SDL_COPY_NEAREST) {
        src->map.info.flags &= ~SDL_COPY_NEAREST;
        SDL_InvalidateMap(&src->map);
    }

    if (r_src.w <= 0 || r_src.h <= 0) {
        // Nothing to do
        return true;
    }
    int rows = r_dst.h / r_src.h;
    int cols = r_dst.w / r_src.w;
    int remaining_w = r_dst.w % r_src.w;
    int remaining_h = r_dst.h % r_src.h;
    SDL_Rect curr_src, curr_dst;

    SDL_copyp(&curr_src, &r_src);
    curr_dst.y = r_dst.y;
    curr_dst.w = r_src.w;
    curr_dst.h = r_src.h;
    for (int y = 0; y < rows; ++y) {
        curr_dst.x = r_dst.x;
        for (int x = 0; x < cols; ++x) {
            if (!SDL_BlitSurfaceUnchecked(src, &curr_src, dst, &curr_dst)) {
                return false;
            }
            curr_dst.x += curr_dst.w;
        }
        if (remaining_w) {
            curr_src.w = remaining_w;
            curr_dst.w = remaining_w;
            if (!SDL_BlitSurfaceUnchecked(src, &curr_src, dst, &curr_dst)) {
                return false;
            }
            curr_src.w = r_src.w;
            curr_dst.w = r_src.w;
        }
        curr_dst.y += curr_dst.h;
    }
    if (remaining_h) {
        curr_src.h = remaining_h;
        curr_dst.h = remaining_h;
        curr_dst.x = r_dst.x;
        for (int x = 0; x < cols; ++x) {
            if (!SDL_BlitSurfaceUnchecked(src, &curr_src, dst, &curr_dst)) {
                return false;
            }
            curr_dst.x += curr_dst.w;
        }
        if (remaining_w) {
            curr_src.w = remaining_w;
            curr_dst.w = remaining_w;
            if (!SDL_BlitSurfaceUnchecked(src, &curr_src, dst, &curr_dst)) {
                return false;
            }
        }
    }
    return true;
}

bool SDL_BlitSurfaceTiledWithScale(SDL_Surface *src, const SDL_Rect *srcrect, float scale, SDL_ScaleMode scaleMode, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_Rect r_src, r_dst;

    // Make sure the surfaces aren't locked
    CHECK_PARAM(!SDL_SurfaceValid(src) || (!src->pixels && !SDL_MUSTLOCK(src))) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst) || (!dst->pixels && !SDL_MUSTLOCK(dst))) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM((src->flags & SDL_SURFACE_LOCKED) || (dst->flags & SDL_SURFACE_LOCKED)) {
        return SDL_SetError("Surfaces must not be locked during blit");
    }
    CHECK_PARAM(SDL_isnanf(scale) || SDL_isinff(scale) || scale < 0.0f) {
        return SDL_InvalidParamError("scale");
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

    // Full src surface
    r_src.x = 0;
    r_src.y = 0;
    r_src.w = src->w;
    r_src.h = src->h;

    if (dstrect) {
        r_dst.x = dstrect->x;
        r_dst.y = dstrect->y;
        r_dst.w = dstrect->w;
        r_dst.h = dstrect->h;
    } else {
        r_dst.x = 0;
        r_dst.y = 0;
        r_dst.w = dst->w;
        r_dst.h = dst->h;
    }

    // clip the source rectangle to the source surface
    if (srcrect) {
        if (!SDL_ClipRect(srcrect, &r_src, &r_src)) {
            return true;
        }

        // For tiling we don't adjust the destination rectangle
    }

    // clip the destination rectangle against the clip rectangle
    {
        if (!SDL_ClipRect(&r_dst, &dst->clip_rect, &r_dst)) {
            return true;
        }

        // For tiling we don't adjust the source rectangle
    }

    const double tile_width_d = SDL_round((double)r_src.w * (double)scale);
    const double tile_height_d = SDL_round((double)r_src.h * (double)scale);
    if (SDL_isnan(tile_width_d) || SDL_isinf(tile_width_d) || SDL_isnan(tile_height_d) || SDL_isinf(tile_height_d) ||
        tile_width_d > (double)SDL_MAX_SINT32 || tile_height_d > (double)SDL_MAX_SINT32) {
        return SDL_InvalidParamError("scale");
    }
    int tile_width = (int)tile_width_d;
    int tile_height = (int)tile_height_d;
    if (tile_width <= 0 || tile_height <= 0) {
        // Nothing to do
        return true;
    }
    int rows = r_dst.h / tile_height;
    int cols = r_dst.w / tile_width;
    int remaining_dst_w = (r_dst.w - cols * tile_width);
    int remaining_dst_h = (r_dst.h - rows * tile_height);
    // The remainder can be smaller than a scaled pixel
    int remaining_src_w = SDL_max((int)(remaining_dst_w / scale), 1);
    int remaining_src_h = SDL_max((int)(remaining_dst_h / scale), 1);
    SDL_Rect curr_src, curr_dst;

    // Pre-scale the tile once when tiling multiple identical full tiles (avoids rescaling rows*cols times)
    SDL_Surface *scaled_tile = NULL;
    if (rows > 0 && cols > 0 && ((Sint64)rows * (Sint64)cols >= 2) &&
        (tile_width != r_src.w || tile_height != r_src.h) &&
        tile_width <= 2048 && tile_height <= 2048 &&
        ((Uint64)tile_width * (Uint64)tile_height) <= (1024u * 1024u) &&
        !SDL_ISPIXELFORMAT_FOURCC(src->format) && !SDL_ISPIXELFORMAT_INDEXED(src->format) &&
        !SDL_SurfaceHasColorKey(src) && SDL_BITSPERPIXEL(src->format) >= 8) {
        const SDL_PixelFormat tile_fmt = (scaleMode == SDL_SCALEMODE_LINEAR && !SDL_ISPIXELFORMAT_PACKED_8888(src->format))
            ? SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(dst->format))
            : src->format;
        scaled_tile = SDL_CreateSurfaceUninitialized(tile_width, tile_height, tile_fmt);
        if (scaled_tile) {
            SDL_SetSurfaceColorspace(scaled_tile, src->colorspace);
            if (src->props) {
                SDL_CopyColorPropertiesToSurface(src->props, scaled_tile);
            }
            const Uint32 saved_flags = src->map.info.flags;
            const Uint8 sr = src->map.info.r, sg = src->map.info.g, sb = src->map.info.b, sa = src->map.info.a;
            src->map.info.r = 0xFF;
            src->map.info.g = 0xFF;
            src->map.info.b = 0xFF;
            src->map.info.a = 0xFF;
            src->map.info.flags &= ~(SDL_COPY_MODULATE_MASK | SDL_COPY_BLEND_MASK);
            SDL_InvalidateMap(&src->map);
            SDL_Rect tile_rect = { 0, 0, tile_width, tile_height };
            const bool scaled_ok = SDL_BlitSurfaceScaled(src, &r_src, scaled_tile, &tile_rect, scaleMode);
            src->map.info.r = sr;
            src->map.info.g = sg;
            src->map.info.b = sb;
            src->map.info.a = sa;
            src->map.info.flags = saved_flags;
            SDL_InvalidateMap(&src->map);
            if (scaled_ok) {
                SDL_BlendMode bm = SDL_BLENDMODE_NONE;
                SDL_GetSurfaceBlendMode(src, &bm);
                SDL_SetSurfaceBlendMode(scaled_tile, bm);
                SDL_SetSurfaceColorMod(scaled_tile, sr, sg, sb);
                SDL_SetSurfaceAlphaMod(scaled_tile, sa);
            } else {
                SDL_DestroySurface(scaled_tile);
                scaled_tile = NULL;
            }
        }
    }

    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            SDL_DestroySurface(scaled_tile);
            return false;
        }
    }
    if (SDL_MUSTLOCK(dst)) {
        if (!SDL_LockSurface(dst)) {
            if (SDL_MUSTLOCK(src)) {
                SDL_UnlockSurface(src);
            }
            SDL_DestroySurface(scaled_tile);
            return false;
        }
    }

    bool result = true;
    SDL_Rect full_tile_src = { 0, 0, tile_width, tile_height };
    SDL_copyp(&curr_src, &r_src);
    curr_dst.y = r_dst.y;
    curr_dst.w = tile_width;
    curr_dst.h = tile_height;
    for (int y = 0; y < rows; ++y) {
        curr_dst.x = r_dst.x;
        for (int x = 0; x < cols; ++x) {
            bool ok = scaled_tile
                ? SDL_BlitSurfaceUnchecked(scaled_tile, &full_tile_src, dst, &curr_dst)
                : SDL_BlitSurfaceUncheckedScaled(src, &curr_src, dst, &curr_dst, scaleMode);
            if (!ok) {
                result = false;
                goto done;
            }
            curr_dst.x += curr_dst.w;
        }
        if (remaining_dst_w > 0) {
            curr_src.w = remaining_src_w;
            curr_dst.w = remaining_dst_w;
            if (!SDL_BlitSurfaceUncheckedScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
                result = false;
                goto done;
            }
            curr_src.w = r_src.w;
            curr_dst.w = tile_width;
        }
        curr_dst.y += curr_dst.h;
    }
    if (remaining_dst_h > 0) {
        curr_src.h = remaining_src_h;
        curr_dst.h = remaining_dst_h;
        curr_dst.x = r_dst.x;
        for (int x = 0; x < cols; ++x) {
            if (!SDL_BlitSurfaceUncheckedScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
                result = false;
                goto done;
            }
            curr_dst.x += curr_dst.w;
        }
        if (remaining_dst_w > 0) {
            curr_src.w = remaining_src_w;
            curr_dst.w = remaining_dst_w;
            if (!SDL_BlitSurfaceUncheckedScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
                result = false;
                goto done;
            }
        }
    }

done:
    if (SDL_MUSTLOCK(dst)) {
        SDL_UnlockSurface(dst);
    }
    if (SDL_MUSTLOCK(src)) {
        SDL_UnlockSurface(src);
    }
    SDL_DestroySurface(scaled_tile);
    return result;
}

bool SDL_BlitSurface9Grid(SDL_Surface *src, const SDL_Rect *srcrect, int left_width, int right_width, int top_height, int bottom_height, float scale, SDL_ScaleMode scaleMode, SDL_Surface *dst, const SDL_Rect *dstrect)
{
    SDL_Rect full_src, full_dst;
    SDL_Rect curr_src, curr_dst;
    int dst_left_width;
    int dst_right_width;
    int dst_top_height;
    int dst_bottom_height;

    // Make sure the surfaces aren't locked
    CHECK_PARAM(!SDL_SurfaceValid(src)) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!SDL_SurfaceValid(dst)) {
        return SDL_InvalidParamError("dst");
    }

    if (!srcrect) {
        full_src.x = 0;
        full_src.y = 0;
        full_src.w = src->w;
        full_src.h = src->h;
        srcrect = &full_src;
    }

    if (!dstrect) {
        full_dst.x = 0;
        full_dst.y = 0;
        full_dst.w = dst->w;
        full_dst.h = dst->h;
        dstrect = &full_dst;
    }

    CHECK_PARAM(SDL_isnanf(scale) || SDL_isinff(scale)) {
        return SDL_InvalidParamError("scale");
    }
    CHECK_PARAM(left_width < 0 || right_width < 0 || top_height < 0 || bottom_height < 0) {
        return SDL_InvalidParamError("grid dimensions");
    }

    if (scale <= 0.0f || scale == 1.0f) {
        dst_left_width = left_width;
        dst_right_width = right_width;
        dst_top_height = top_height;
        dst_bottom_height = bottom_height;
    } else {
        const double dlw = SDL_round((double)left_width * (double)scale);
        const double drw = SDL_round((double)right_width * (double)scale);
        const double dth = SDL_round((double)top_height * (double)scale);
        const double dbh = SDL_round((double)bottom_height * (double)scale);
        if (dlw > (double)SDL_MAX_SINT32 || drw > (double)SDL_MAX_SINT32 ||
            dth > (double)SDL_MAX_SINT32 || dbh > (double)SDL_MAX_SINT32) {
            return SDL_InvalidParamError("scale");
        }
        dst_left_width = (int)dlw;
        dst_right_width = (int)drw;
        dst_top_height = (int)dth;
        dst_bottom_height = (int)dbh;
    }

    const int src_center_w = (int)SDL_clamp((Sint64)srcrect->w - (Sint64)left_width - (Sint64)right_width, 0, SDL_MAX_SINT32);
    const int src_center_h = (int)SDL_clamp((Sint64)srcrect->h - (Sint64)top_height - (Sint64)bottom_height, 0, SDL_MAX_SINT32);
    const int dst_center_w = (int)SDL_clamp((Sint64)dstrect->w - (Sint64)dst_left_width - (Sint64)dst_right_width, 0, SDL_MAX_SINT32);
    const int dst_center_h = (int)SDL_clamp((Sint64)dstrect->h - (Sint64)dst_top_height - (Sint64)dst_bottom_height, 0, SDL_MAX_SINT32);
    const int src_right_x = (int)SDL_clamp((Sint64)srcrect->x + (Sint64)srcrect->w - (Sint64)right_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    const int dst_right_x = (int)SDL_clamp((Sint64)dstrect->x + (Sint64)dstrect->w - (Sint64)dst_right_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    const int src_bottom_y = (int)SDL_clamp((Sint64)srcrect->y + (Sint64)srcrect->h - (Sint64)bottom_height, SDL_MIN_SINT32, SDL_MAX_SINT32);
    const int dst_bottom_y = (int)SDL_clamp((Sint64)dstrect->y + (Sint64)dstrect->h - (Sint64)dst_bottom_height, SDL_MIN_SINT32, SDL_MAX_SINT32);

    // Upper-left corner
    curr_src.x = srcrect->x;
    curr_src.y = srcrect->y;
    curr_src.w = left_width;
    curr_src.h = top_height;
    curr_dst.x = dstrect->x;
    curr_dst.y = dstrect->y;
    curr_dst.w = dst_left_width;
    curr_dst.h = dst_top_height;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Upper-right corner
    curr_src.x = src_right_x;
    curr_src.w = right_width;
    curr_dst.x = dst_right_x;
    curr_dst.w = dst_right_width;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Lower-right corner
    curr_src.y = src_bottom_y;
    curr_src.h = bottom_height;
    curr_dst.y = dst_bottom_y;
    curr_dst.h = dst_bottom_height;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Lower-left corner
    curr_src.x = srcrect->x;
    curr_src.w = left_width;
    curr_dst.x = dstrect->x;
    curr_dst.w = dst_left_width;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Left
    curr_src.y = (int)SDL_clamp((Sint64)srcrect->y + (Sint64)top_height, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_src.h = src_center_h;
    curr_dst.y = (int)SDL_clamp((Sint64)dstrect->y + (Sint64)dst_top_height, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_dst.h = dst_center_h;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Right
    curr_src.x = src_right_x;
    curr_src.w = right_width;
    curr_dst.x = dst_right_x;
    curr_dst.w = dst_right_width;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Top
    curr_src.x = (int)SDL_clamp((Sint64)srcrect->x + (Sint64)left_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_src.y = srcrect->y;
    curr_src.w = src_center_w;
    curr_src.h = top_height;
    curr_dst.x = (int)SDL_clamp((Sint64)dstrect->x + (Sint64)dst_left_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_dst.y = dstrect->y;
    curr_dst.w = dst_center_w;
    curr_dst.h = dst_top_height;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Bottom
    curr_src.y = src_bottom_y;
    curr_src.h = bottom_height;
    curr_dst.y = dst_bottom_y;
    curr_dst.h = dst_bottom_height;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    // Center
    curr_src.x = (int)SDL_clamp((Sint64)srcrect->x + (Sint64)left_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_src.y = (int)SDL_clamp((Sint64)srcrect->y + (Sint64)top_height, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_src.w = src_center_w;
    curr_src.h = src_center_h;
    curr_dst.x = (int)SDL_clamp((Sint64)dstrect->x + (Sint64)dst_left_width, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_dst.y = (int)SDL_clamp((Sint64)dstrect->y + (Sint64)dst_top_height, SDL_MIN_SINT32, SDL_MAX_SINT32);
    curr_dst.w = dst_center_w;
    curr_dst.h = dst_center_h;
    if (!SDL_BlitSurfaceScaled(src, &curr_src, dst, &curr_dst, scaleMode)) {
        return false;
    }

    return true;
}

/*
 * Lock a surface to directly access the pixels
 */
bool SDL_LockSurface(SDL_Surface *surface)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (!surface->locked) {
#ifdef SDL_HAVE_RLE
        // Perform the lock
        if (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL) {
            SDL_UnRLESurface(surface);
        }
#endif
    }

    // Increment the surface lock count, for recursive locks
    ++surface->locked;
    surface->flags |= SDL_SURFACE_LOCKED;
    SDL_UpdateSurfaceLockFlag(surface);

    // Ready to go..
    return true;
}

/*
 * Unlock a previously locked surface
 */
void SDL_UnlockSurface(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return;
    }

    // Only perform an unlock if we are locked
    if (!surface->locked || (--surface->locked > 0)) {
        return;
    }

    surface->flags &= ~SDL_SURFACE_LOCKED;
    SDL_UpdateSurfaceLockFlag(surface);
}

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") SDL_FlipRowHorizontal4_AVX2(Uint8 *row, int w)
{
    Uint8 *a = row;
    Uint8 *b = row + (size_t)w * 4u;
    while ((size_t)(b - a) >= 64u) {
        b -= 32;
        __m256i va = _mm256_loadu_si256((const SDL_m256i_u *)a);
        __m256i vb = _mm256_loadu_si256((const SDL_m256i_u *)b);
        va = _mm256_shuffle_epi32(va, _MM_SHUFFLE(0, 1, 2, 3));
        vb = _mm256_shuffle_epi32(vb, _MM_SHUFFLE(0, 1, 2, 3));
        va = _mm256_permute2x128_si256(va, va, 0x01);
        vb = _mm256_permute2x128_si256(vb, vb, 0x01);
        _mm256_storeu_si256((SDL_m256i_u *)a, vb);
        _mm256_storeu_si256((SDL_m256i_u *)b, va);
        a += 32;
    }
    while ((size_t)(b - a) >= 32u) {
        b -= 16;
        __m128i va = _mm_shuffle_epi32(_mm_loadu_si128((const SDL_m128i_u *)a), _MM_SHUFFLE(0, 1, 2, 3));
        __m128i vb = _mm_shuffle_epi32(_mm_loadu_si128((const SDL_m128i_u *)b), _MM_SHUFFLE(0, 1, 2, 3));
        _mm_storeu_si128((SDL_m128i_u *)a, vb);
        _mm_storeu_si128((SDL_m128i_u *)b, va);
        a += 16;
    }
    _mm256_zeroupper();
    while (b - a >= 8) {
        b -= 4;
        Uint32 va, vb;
        SDL_memcpy(&va, a, 4u);
        SDL_memcpy(&vb, b, 4u);
        SDL_memcpy(a, &vb, 4u);
        SDL_memcpy(b, &va, 4u);
        a += 4;
    }
}

static void SDL_TARGETING("avx2") SDL_FlipRowHorizontal2_AVX2(Uint8 *row, int w)
{
    const __m256i rev16 = _mm256_set_epi8(
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14,
        1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    Uint8 *a = row;
    Uint8 *b = row + (size_t)w * 2u;
    while ((size_t)(b - a) >= 64u) {
        b -= 32;
        __m256i va = _mm256_shuffle_epi8(_mm256_loadu_si256((const SDL_m256i_u *)a), rev16);
        __m256i vb = _mm256_shuffle_epi8(_mm256_loadu_si256((const SDL_m256i_u *)b), rev16);
        va = _mm256_permute2x128_si256(va, va, 0x01);
        vb = _mm256_permute2x128_si256(vb, vb, 0x01);
        _mm256_storeu_si256((SDL_m256i_u *)a, vb);
        _mm256_storeu_si256((SDL_m256i_u *)b, va);
        a += 32;
    }
    _mm256_zeroupper();
    while (b - a >= 4) {
        b -= 2;
        Uint16 va, vb;
        SDL_memcpy(&va, a, 2u);
        SDL_memcpy(&vb, b, 2u);
        SDL_memcpy(a, &vb, 2u);
        SDL_memcpy(b, &va, 2u);
        a += 2;
    }
}

static void SDL_TARGETING("avx2") SDL_FlipRowHorizontal1_AVX2(Uint8 *row, int w)
{
    const __m256i rev8 = _mm256_set_epi8(
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    Uint8 *a = row;
    Uint8 *b = row + (size_t)w;
    while ((size_t)(b - a) >= 64u) {
        b -= 32;
        __m256i va = _mm256_shuffle_epi8(_mm256_loadu_si256((const SDL_m256i_u *)a), rev8);
        __m256i vb = _mm256_shuffle_epi8(_mm256_loadu_si256((const SDL_m256i_u *)b), rev8);
        va = _mm256_permute2x128_si256(va, va, 0x01);
        vb = _mm256_permute2x128_si256(vb, vb, 0x01);
        _mm256_storeu_si256((SDL_m256i_u *)a, vb);
        _mm256_storeu_si256((SDL_m256i_u *)b, va);
        a += 32;
    }
    _mm256_zeroupper();
    while (b - a >= 2) {
        b -= 1;
        const Uint8 t = *a;
        *a++ = *b;
        *b = t;
    }
}

static void SDL_TARGETING("avx2") SDL_SwapRowsAVX2(Uint8 *a, Uint8 *b, size_t len)
{
    size_t i = 0;
    for (; i + 64u <= len; i += 64u) {
        __m256i a0 = _mm256_loadu_si256((const SDL_m256i_u *)(a + i));
        __m256i a1 = _mm256_loadu_si256((const SDL_m256i_u *)(a + i + 32));
        __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(b + i));
        __m256i b1 = _mm256_loadu_si256((const SDL_m256i_u *)(b + i + 32));
        _mm256_storeu_si256((SDL_m256i_u *)(a + i), b0);
        _mm256_storeu_si256((SDL_m256i_u *)(a + i + 32), b1);
        _mm256_storeu_si256((SDL_m256i_u *)(b + i), a0);
        _mm256_storeu_si256((SDL_m256i_u *)(b + i + 32), a1);
    }
    for (; i + 32u <= len; i += 32u) {
        __m256i a0 = _mm256_loadu_si256((const SDL_m256i_u *)(a + i));
        __m256i b0 = _mm256_loadu_si256((const SDL_m256i_u *)(b + i));
        _mm256_storeu_si256((SDL_m256i_u *)(a + i), b0);
        _mm256_storeu_si256((SDL_m256i_u *)(b + i), a0);
    }
    _mm256_zeroupper();
    for (; i + 8u <= len; i += 8u) {
        Uint64 va, vb;
        SDL_memcpy(&va, a + i, 8u);
        SDL_memcpy(&vb, b + i, 8u);
        SDL_memcpy(a + i, &vb, 8u);
        SDL_memcpy(b + i, &va, 8u);
    }
    for (; i < len; ++i) {
        const Uint8 t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static void SDL_TARGETING("sse2") SDL_FlipRowHorizontal4_SSE2(Uint8 *row, int w)
{
    Uint8 *a = row;
    Uint8 *b = row + (size_t)w * 4u;
    while ((size_t)(b - a) >= 32u) {
        b -= 16;
        __m128i va = _mm_shuffle_epi32(_mm_loadu_si128((const SDL_m128i_u *)a), _MM_SHUFFLE(0, 1, 2, 3));
        __m128i vb = _mm_shuffle_epi32(_mm_loadu_si128((const SDL_m128i_u *)b), _MM_SHUFFLE(0, 1, 2, 3));
        _mm_storeu_si128((SDL_m128i_u *)a, vb);
        _mm_storeu_si128((SDL_m128i_u *)b, va);
        a += 16;
    }
    while (b - a >= 8) {
        b -= 4;
        Uint32 va, vb;
        SDL_memcpy(&va, a, 4u);
        SDL_memcpy(&vb, b, 4u);
        SDL_memcpy(a, &vb, 4u);
        SDL_memcpy(b, &va, 4u);
        a += 4;
    }
}

static void SDL_TARGETING("sse2") SDL_SwapRowsSSE2(Uint8 *a, Uint8 *b, size_t len)
{
    size_t i = 0;
    for (; i + 32u <= len; i += 32u) {
        __m128i a0 = _mm_loadu_si128((const SDL_m128i_u *)(a + i));
        __m128i a1 = _mm_loadu_si128((const SDL_m128i_u *)(a + i + 16));
        __m128i b0 = _mm_loadu_si128((const SDL_m128i_u *)(b + i));
        __m128i b1 = _mm_loadu_si128((const SDL_m128i_u *)(b + i + 16));
        _mm_storeu_si128((SDL_m128i_u *)(a + i), b0);
        _mm_storeu_si128((SDL_m128i_u *)(a + i + 16), b1);
        _mm_storeu_si128((SDL_m128i_u *)(b + i), a0);
        _mm_storeu_si128((SDL_m128i_u *)(b + i + 16), a1);
    }
    for (; i + 16u <= len; i += 16u) {
        __m128i a0 = _mm_loadu_si128((const SDL_m128i_u *)(a + i));
        __m128i b0 = _mm_loadu_si128((const SDL_m128i_u *)(b + i));
        _mm_storeu_si128((SDL_m128i_u *)(a + i), b0);
        _mm_storeu_si128((SDL_m128i_u *)(b + i), a0);
    }
    for (; i + 8u <= len; i += 8u) {
        Uint64 va, vb;
        SDL_memcpy(&va, a + i, 8u);
        SDL_memcpy(&vb, b + i, 8u);
        SDL_memcpy(a + i, &vb, 8u);
        SDL_memcpy(b + i, &va, 8u);
    }
    for (; i < len; ++i) {
        const Uint8 t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}
#endif

static void SDL_SwapRowsScalar(Uint8 *a, Uint8 *b, size_t len)
{
    size_t i = 0;
    for (; i + 8u <= len; i += 8u) {
        Uint64 va, vb;
        SDL_memcpy(&va, a + i, 8u);
        SDL_memcpy(&vb, b + i, 8u);
        SDL_memcpy(a + i, &vb, 8u);
        SDL_memcpy(b + i, &va, 8u);
    }
    for (; i < len; ++i) {
        const Uint8 t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}

static bool SDL_FlipSurfaceHorizontal(SDL_Surface *surface)
{
    Uint8 *row;
    int i, j, bpp;
    const int half_w = surface->w / 2;

    if (SDL_BITSPERPIXEL(surface->format) < 8 || SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        // We could implement this if needed, but we'd have to flip sets of bits within a byte
        return SDL_Unsupported();
    }

    if (surface->h <= 0 || surface->w <= 1) {
        return true;
    }

    bpp = SDL_BYTESPERPIXEL(surface->format);
    row = (Uint8 *)surface->pixels;

    if (bpp == 4) {
#ifdef SDL_AVX2_INTRINSICS
        if (surface->w >= 16 && SDL_HasAVX2()) {
            for (i = surface->h; i--; ) {
                SDL_FlipRowHorizontal4_AVX2(row, surface->w);
                row += surface->pitch;
            }
            return true;
        }
#endif
#ifdef SDL_SSE2_INTRINSICS
        if (surface->w >= 8 && SDL_HasSSE2()) {
            for (i = surface->h; i--; ) {
                SDL_FlipRowHorizontal4_SSE2(row, surface->w);
                row += surface->pitch;
            }
            return true;
        }
#endif
        for (i = surface->h; i--; ) {
            Uint8 *a = row;
            Uint8 *b = row + (size_t)(surface->w - 1) * 4u;
            for (j = half_w; j--; ) {
                Uint32 va, vb;
                SDL_memcpy(&va, a, 4u);
                SDL_memcpy(&vb, b, 4u);
                SDL_memcpy(a, &vb, 4u);
                SDL_memcpy(b, &va, 4u);
                a += 4;
                b -= 4;
            }
            row += surface->pitch;
        }
        return true;
    }
    if (bpp == 2) {
#ifdef SDL_AVX2_INTRINSICS
        if (surface->w >= 32 && SDL_HasAVX2()) {
            for (i = surface->h; i--; ) {
                SDL_FlipRowHorizontal2_AVX2(row, surface->w);
                row += surface->pitch;
            }
            return true;
        }
#endif
        for (i = surface->h; i--; ) {
            Uint8 *a = row;
            Uint8 *b = row + (size_t)(surface->w - 1) * 2u;
            for (j = half_w; j--; ) {
                Uint16 va, vb;
                SDL_memcpy(&va, a, 2u);
                SDL_memcpy(&vb, b, 2u);
                SDL_memcpy(a, &vb, 2u);
                SDL_memcpy(b, &va, 2u);
                a += 2;
                b -= 2;
            }
            row += surface->pitch;
        }
        return true;
    }
    if (bpp == 1) {
#ifdef SDL_AVX2_INTRINSICS
        if (surface->w >= 64 && SDL_HasAVX2()) {
            for (i = surface->h; i--; ) {
                SDL_FlipRowHorizontal1_AVX2(row, surface->w);
                row += surface->pitch;
            }
            return true;
        }
#endif
        for (i = surface->h; i--; ) {
            Uint8 *a = row;
            Uint8 *b = row + (size_t)(surface->w - 1);
            for (j = half_w; j--; ) {
                const Uint8 t = *a;
                *a++ = *b;
                *b-- = t;
            }
            row += surface->pitch;
        }
        return true;
    }

    Uint8 stack_tmp[16];
    Uint8 *tmp = stack_tmp;
    bool isstack = true;
    if ((size_t)bpp > sizeof(stack_tmp)) {
        tmp = SDL_small_alloc(Uint8, (size_t)bpp, &isstack);
        if (!tmp) {
            return false;
        }
    }
    for (i = surface->h; i--; ) {
        Uint8 *a = row;
        Uint8 *b = row + (size_t)(surface->w - 1) * (size_t)bpp;
        for (j = half_w; j--; ) {
            SDL_memcpy(tmp, a, (size_t)bpp);
            SDL_memcpy(a, b, (size_t)bpp);
            SDL_memcpy(b, tmp, (size_t)bpp);
            a += bpp;
            b -= bpp;
        }
        row += surface->pitch;
    }
    if (tmp != stack_tmp) {
        SDL_small_free(tmp, isstack);
    }
    return true;
}

static bool SDL_FlipSurfaceVertical(SDL_Surface *surface)
{
    Uint8 *a, *b;
    Uint8 unused_bits;
    size_t length;
    int i;

    if (SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
        surface->format != SDL_PIXELFORMAT_YUY2 &&
        surface->format != SDL_PIXELFORMAT_UYVY &&
        surface->format != SDL_PIXELFORMAT_YVYU) {
        // We could implement this if needed, but we'd have to flip each plane
        return SDL_Unsupported();
    }

    if (surface->w <= 0 || surface->h <= 1) {
        return true;
    }

    // The surface may be part of a larger image, so leave everything outside of its width alone
    if (!SDL_CalculateSurfaceSize(surface->format, surface->w, surface->h, NULL, &length, true)) {
        return false;
    }
    unused_bits = SDL_GetUnusedRowBits(surface->format, surface->w);

    a = (Uint8 *)surface->pixels;
    b = a + (size_t)(surface->h - 1) * (size_t)surface->pitch;

    // Zero-allocation in-place register swap cuts memory traffic by 33% vs temp-buffer 3x memcpy
#ifdef SDL_AVX2_INTRINSICS
    const bool use_avx2 = (length >= 32u && SDL_HasAVX2());
#endif
#ifdef SDL_SSE2_INTRINSICS
    const bool use_sse2 = (length >= 16u && SDL_HasSSE2());
#endif
    for (i = surface->h / 2; i--; ) {
#ifdef SDL_AVX2_INTRINSICS
        if (use_avx2) {
            SDL_SwapRowsAVX2(a, b, length);
        } else
#endif
#ifdef SDL_SSE2_INTRINSICS
        if (use_sse2) {
            SDL_SwapRowsSSE2(a, b, length);
        } else
#endif
        {
            SDL_SwapRowsScalar(a, b, length);
        }
        if (unused_bits) {
            const Uint8 diff = (a[length - 1] ^ b[length - 1]) & unused_bits;
            a[length - 1] ^= diff;
            b[length - 1] ^= diff;
        }
        a += surface->pitch;
        b -= surface->pitch;
    }
    return true;
}

bool SDL_FlipSurface(SDL_Surface *surface, SDL_FlipMode flip)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }
    if (SDL_MUSTLOCK(surface)) {
        if (!SDL_LockSurface(surface)) {
            return false;
        }
    }
    if (!surface->pixels) {
        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
        return true;
    }

    bool result = true;
    switch (flip) {
    case SDL_FLIP_HORIZONTAL:
        result = SDL_FlipSurfaceHorizontal(surface);
        break;
    case SDL_FLIP_VERTICAL:
        result = SDL_FlipSurfaceVertical(surface);
        break;
    case SDL_FLIP_HORIZONTAL_AND_VERTICAL:
        if (SDL_BITSPERPIXEL(surface->format) < 8 || SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
            result = SDL_Unsupported();
        } else {
            result = SDL_FlipSurfaceHorizontal(surface) && SDL_FlipSurfaceVertical(surface);
        }
        break;
    default:
        result = SDL_InvalidParamError("flip");
        break;
    }

    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    return result;
}

static bool SDL_CopyColorPropertiesToSurface(SDL_PropertiesID props, SDL_Surface *surface)
{
    static const char * const float_names[] = {
        SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT,
        SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT
    };

    for (int i = 0; i < SDL_arraysize(float_names); ++i) {
        if (SDL_HasProperty(props, float_names[i]) &&
            !SDL_SetFloatProperty(SDL_GetSurfaceProperties(surface), float_names[i], SDL_GetFloatProperty(props, float_names[i], 0.0f))) {
            return false;
        }
    }

    const char *tonemap_operator = SDL_GetStringProperty(props, SDL_PROP_SURFACE_TONEMAP_OPERATOR_STRING, NULL);
    if (tonemap_operator &&
        !SDL_SetStringProperty(SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_TONEMAP_OPERATOR_STRING, tonemap_operator)) {
        return false;
    }
    return true;
}

static bool SDL_CopySurfaceImagesAndProperties(SDL_Surface *src, SDL_Surface *dst)
{
    for (int i = 0; i < src->num_images; ++i) {
        if (!SDL_AddSurfaceAlternateImage(dst, src->images[i])) {
            return false;
        }
    }

    if (src->props) {
        if (!SDL_CopyProperties(src->props, SDL_GetSurfaceProperties(dst))) {
            return false;
        }

        // Make sure the new surface doesn't reference an old SDL2 surface.
        SDL_ClearProperty(SDL_GetSurfaceProperties(dst), "sdl2-compat.surface2");
    }
    return true;
}

SDL_Surface *SDL_ConvertSurfaceRectAndColorspace(SDL_Surface *surface, const SDL_Rect *rect, SDL_PixelFormat format, SDL_Palette *palette, SDL_Colorspace colorspace, SDL_PropertiesID props)
{
    SDL_Palette *temp_palette = NULL;
    SDL_Surface *convert = NULL;
    SDL_Colorspace src_colorspace;
    SDL_PropertiesID src_properties;
    SDL_PropertiesID color_props;
    Uint32 copy_flags;
    SDL_Color copy_color;
    SDL_Rect bounds;
    bool result;
    bool has_colorkey;
    bool set_opaque = false;
    bool palette_ck_transform = false;
    bool new_white_point = false;
    SDL_Palette *saved_palette = NULL;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        goto error;
    }

    CHECK_PARAM(format == SDL_PIXELFORMAT_UNKNOWN) {
        SDL_InvalidParamError("format");
        goto error;
    }

    // Set the bounds of the new surface
    const bool is_subrect = (rect != NULL &&
        (rect->x != 0 || rect->y != 0 || rect->w != surface->w || rect->h != surface->h));
    bounds.x = 0;
    bounds.y = 0;
    bounds.w = surface->w;
    bounds.h = surface->h;
    if (rect) {
        if (rect->x < 0 || rect->y < 0 || rect->w < 0 || rect->h < 0 ||
            rect->w > surface->w - rect->x || rect->h > surface->h - rect->y) {
            SDL_InvalidParamError("rect");
            goto error;
        }
        bounds.w = rect->w;
        bounds.h = rect->h;
    } else {
        rect = &bounds;
    }

    if (!SDL_ISPIXELFORMAT_INDEXED(format)) {
        // The new surface can't have a palette
        palette = NULL;
    }

    // Check for empty destination palette! (results in empty image)
    if (palette) {
        int i;
        for (i = 0; i < palette->ncolors; ++i) {
            if ((palette->colors[i].r != 0xFF) || (palette->colors[i].g != 0xFF) || (palette->colors[i].b != 0xFF)) {
                break;
            }
        }
        if (i == palette->ncolors) {
            SDL_SetError("Empty destination palette");
            goto error;
        }
    } else if (SDL_ISPIXELFORMAT_INDEXED(format)) {
        // Create a dither palette for conversion
        temp_palette = SDL_CreatePalette(1 << SDL_BITSPERPIXEL(format));
        if (!temp_palette) {
            goto error;
        }
        SDL_DitherPalette(temp_palette);
        palette = temp_palette;
    }

    src_colorspace = surface->colorspace;
    src_properties = surface->props;

    // Create a new surface with the desired format
    if (surface->pixels || (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        convert = SDL_CreateSurfaceUninitialized(rect->w, rect->h, format);
    } else {
        convert = SDL_CreateSurfaceFrom(rect->w, rect->h, format, NULL, 0);
    }
    if (!convert) {
        goto error;
    }
    if (SDL_ISPIXELFORMAT_INDEXED(format) && !SDL_SetSurfacePalette(convert, palette)) {
        goto error;
    }

    if (colorspace == SDL_COLORSPACE_UNKNOWN) {
        colorspace = src_colorspace;
    }
    SDL_SetSurfaceColorspace(convert, colorspace);

    // The blit needs the color properties of the new surface
    color_props = props;
    if (colorspace != src_colorspace) {
        if (props == src_properties) {
            // These are for the original colorspace, the white point can have another unit in the new one
            color_props = 0;
        }
    } else if (!SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) && !SDL_ISPIXELFORMAT_ARRAY_WIDE(format)) {
        // The blit doesn't adjust the colors in this case, so the original properties still apply
        color_props = 0;
    }
    if (!SDL_CopyColorPropertiesToSurface(color_props, convert)) {
        goto error;
    }

    if (SDL_ISPIXELFORMAT_FOURCC(format) || SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        if (surface->format == SDL_PIXELFORMAT_MJPG && format == SDL_PIXELFORMAT_MJPG) {
            if (is_subrect) {
                SDL_SetError("Cannot extract a sub-rectangle from an MJPG surface directly");
                goto error;
            }
            // Just do a straight pixel copy of the JPEG image
            if (surface->pixels) {
                if (surface->pitch <= 0) {
                    SDL_InvalidParamError("surface->pitch");
                    goto error;
                }
                size_t size = (size_t)surface->pitch;
                if (!SDL_TryReserveSubsystemMemory(SDL_MEM_SUBSYSTEM_SURFACE, (Uint64)size)) {
                    goto error;
                }
                convert->pixels = SDL_malloc(size);
                if (!convert->pixels) {
                    SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_SURFACE, (Uint64)size);
                    goto error;
                }
                convert->budget_bytes = size;
                convert->flags &= ~SDL_SURFACE_PREALLOCATED;
                convert->pitch = surface->pitch;
                SDL_memcpy(convert->pixels, surface->pixels, size);
            }

        } else {
            // The pixels of an RLE encoded surface are restored when it's locked
            if (!SDL_LockSurface(surface)) {
                goto error;
            }
            if (!surface->pixels || rect->w == 0 || rect->h == 0) {
                result = true;
            } else if (!is_subrect) {
                result = SDL_ConvertPixelsAndColorspace(surface->w, surface->h, surface->format, src_colorspace, src_properties, surface->pixels, surface->pitch, convert->format, colorspace, props, convert->pixels, convert->pitch);
            } else if (!SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
                // RGB -> FOURCC sub-rectangle: offset directly into source pixel buffer
                if (SDL_BITSPERPIXEL(surface->format) < 8) {
                    SDL_Surface *rgb_sub = SDL_ConvertSurfaceRectAndColorspace(surface, rect, SDL_PIXELFORMAT_ARGB8888, NULL, src_colorspace, src_properties);
                    if (rgb_sub) {
                        result = SDL_ConvertPixelsAndColorspace(rect->w, rect->h, rgb_sub->format, rgb_sub->colorspace, rgb_sub->props, rgb_sub->pixels, rgb_sub->pitch, convert->format, colorspace, props, convert->pixels, convert->pitch);
                        SDL_DestroySurface(rgb_sub);
                    } else {
                        result = false;
                    }
                } else {
                    const Uint8 *src_sub = (const Uint8 *)surface->pixels +
                                           (size_t)rect->y * (size_t)surface->pitch +
                                           (size_t)rect->x * (size_t)SDL_BYTESPERPIXEL(surface->format);
                    result = SDL_ConvertPixelsAndColorspace(rect->w, rect->h, surface->format, src_colorspace, src_properties, src_sub, surface->pitch, convert->format, colorspace, props, convert->pixels, convert->pitch);
                }
            } else {
                // FOURCC -> RGB/FOURCC sub-rectangle: decode full frame to intermediate RGB, then crop sub-rect
                SDL_Surface *full_rgb = SDL_CreateSurfaceUninitialized(surface->w, surface->h, SDL_PIXELFORMAT_ARGB8888);
                if (!full_rgb) {
                    result = false;
                } else {
                    SDL_SetSurfaceColorspace(full_rgb, SDL_COLORSPACE_SRGB);
                    result = SDL_ConvertPixelsAndColorspace(surface->w, surface->h, surface->format, src_colorspace, src_properties, surface->pixels, surface->pitch, full_rgb->format, full_rgb->colorspace, full_rgb->props, full_rgb->pixels, full_rgb->pitch);
                    if (result) {
                        const Uint8 *sub_rgb = (const Uint8 *)full_rgb->pixels +
                                               (size_t)rect->y * (size_t)full_rgb->pitch +
                                               (size_t)rect->x * 4u;
                        result = SDL_ConvertPixelsAndColorspace(rect->w, rect->h, full_rgb->format, full_rgb->colorspace, full_rgb->props, sub_rgb, full_rgb->pitch, convert->format, colorspace, props, convert->pixels, convert->pitch);
                    }
                    SDL_DestroySurface(full_rgb);
                }
            }
            SDL_UnlockSurface(surface);
            if (!result) {
                goto error;
            }
        }

        // Save the original copy flags
        copy_flags = surface->map.info.flags;

        goto end;
    }

    // The blit adjusts the pixels to the white point of the new surface, except in the case above
    new_white_point = (colorspace != src_colorspace || SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) || SDL_ISPIXELFORMAT_ARRAY_WIDE(format));

    // Save the original copy flags
    copy_flags = surface->map.info.flags;
    copy_color.r = surface->map.info.r;
    copy_color.g = surface->map.info.g;
    copy_color.b = surface->map.info.b;
    copy_color.a = surface->map.info.a;
    surface->map.info.r = 0xFF;
    surface->map.info.g = 0xFF;
    surface->map.info.b = 0xFF;
    surface->map.info.a = 0xFF;
    surface->map.info.flags = (copy_flags & (SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY));
    SDL_InvalidateMap(&surface->map);

    has_colorkey = (copy_flags & SDL_COPY_COLORKEY) != 0;
    if (surface->palette && surface->map.info.colorkey >= (Uint32)surface->palette->ncolors) {
        // The palette was replaced with a smaller one after the colorkey was set
        has_colorkey = false;
    }

    /* Source surface has a palette with no real alpha (0 or OPAQUE).
     * Destination format has alpha.
     * -> set alpha channel to be opaque */
    if (surface->palette && SDL_ISPIXELFORMAT_ALPHA(format)) {
        bool is_opaque, has_alpha_channel;
        SDL_DetectPalette(surface->palette, &is_opaque, &has_alpha_channel);

        if (is_opaque) {
            if (!has_alpha_channel) {
                set_opaque = true;
            }
        }
    }

    // Transform colorkey to alpha. for cases where source palette has duplicate values, and colorkey is one of them
    if (has_colorkey) {
        if (surface->palette && !palette) {
            palette_ck_transform = true;
        }
    }

    result = true;
    if (set_opaque || palette_ck_transform) {
        // The palette can be shared with surfaces on other threads, so change the alpha values in a copy
        SDL_Palette *alpha_palette = SDL_CreatePalette(surface->palette->ncolors);
        if (alpha_palette) {
            SDL_memcpy(alpha_palette->colors, surface->palette->colors, alpha_palette->ncolors * sizeof(*alpha_palette->colors));
            if (set_opaque) {
                for (int i = 0; i < alpha_palette->ncolors; i++) {
                    alpha_palette->colors[i].a = SDL_ALPHA_OPAQUE;
                }
            }
            if (palette_ck_transform) {
                alpha_palette->colors[surface->map.info.colorkey].a = SDL_ALPHA_TRANSPARENT;
            }
            saved_palette = surface->palette;
            surface->palette = alpha_palette;
        } else {
            result = false;
        }
    }

    if (result && (surface->pixels || (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL))) {
        result = SDL_BlitSurfaceUnchecked(surface, rect, convert, &bounds);
    }

    // Restore the palette
    if (saved_palette) {
        SDL_DestroyPalette(surface->palette);
        surface->palette = saved_palette;
    }

    // Clean up the original surface, and update converted surface
    convert->map.info.r = copy_color.r;
    convert->map.info.g = copy_color.g;
    convert->map.info.b = copy_color.b;
    convert->map.info.a = copy_color.a;
    convert->map.info.flags =
        (copy_flags &
         ~(SDL_COPY_COLORKEY | SDL_COPY_BLEND | SDL_COPY_RLE_DESIRED | SDL_COPY_RLE_COLORKEY |
           SDL_COPY_RLE_ALPHAKEY));
    surface->map.info.r = copy_color.r;
    surface->map.info.g = copy_color.g;
    surface->map.info.b = copy_color.b;
    surface->map.info.a = copy_color.a;
    {
        // Only preserve active RLE copy flags if the surface is still RLE-encoded
        const Uint32 rle_active = (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)
                                      ? (SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY)
                                      : 0u;
        surface->map.info.flags = (copy_flags & ~(SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY)) | (copy_flags & rle_active);
    }
    SDL_InvalidateMap(&surface->map);

    // SDL_BlitSurfaceUnchecked failed, and so the conversion
    if (!result) {
        goto error;
    }

    if (has_colorkey) {
        bool set_colorkey_by_color = false;
        bool convert_colorkey = true;

        if (surface->palette) {
            if (palette &&
                surface->palette->ncolors <= palette->ncolors &&
                (SDL_memcmp(surface->palette->colors, palette->colors,
                            surface->palette->ncolors * sizeof(SDL_Color)) == 0)) {
                // The palette is identical, just set the same colorkey
                SDL_SetSurfaceColorKey(convert, true, surface->map.info.colorkey);
            } else if (!palette) {
                if (SDL_ISPIXELFORMAT_ALPHA(format)) {
                    // No need to add the colorkey, transparency is in the alpha channel
                } else {
                    // Only set the colorkey information
                    set_colorkey_by_color = true;
                    convert_colorkey = false;
                }
            } else {
                set_colorkey_by_color = true;
            }
        } else {
            set_colorkey_by_color = true;
        }

        if (SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format)) {
            // The colorkey can't match any pixel of this surface
            set_colorkey_by_color = false;
        }

        if (set_colorkey_by_color) {
            SDL_Surface *tmp;
            SDL_Surface *tmp2;
            Uint32 converted_colorkey = 0;

            // Create a dummy surface to get the colorkey converted
            // SDL_FillSurfaceRect() doesn't support all indexed formats, but the index means the same in all of them
            tmp = SDL_CreateSurfaceUninitialized(1, 1, SDL_ISPIXELFORMAT_INDEXED(surface->format) ? SDL_PIXELFORMAT_INDEX8 : surface->format);
            if (!tmp) {
                goto error;
            }

            // Share the palette, if any
            if (surface->palette) {
                SDL_SetSurfacePalette(tmp, surface->palette);
            }

            // Convert the colorkey the same way as the pixels
            SDL_SetSurfaceColorspace(tmp, src_colorspace);
            if (src_properties && !SDL_CopyProperties(src_properties, SDL_GetSurfaceProperties(tmp))) {
                SDL_DestroySurface(tmp);
                goto error;
            }

            SDL_FillSurfaceRect(tmp, NULL, surface->map.info.colorkey);

            tmp->map.info.flags &= ~SDL_COPY_COLORKEY;

            // Conversion of the colorkey
            tmp2 = SDL_ConvertSurfaceAndColorspace(tmp, format, palette, colorspace, color_props);
            if (!tmp2) {
                SDL_DestroySurface(tmp);
                goto error;
            }

            if (tmp2->fmt->bytes_per_pixel > sizeof(converted_colorkey)) {
                SDL_ConvertLargeColorkeyToAlpha(convert, (const Uint8 *)tmp2->pixels);
            } else {
                // Get the converted colorkey in host byte order
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
                SDL_memcpy(((Uint8 *)&converted_colorkey) + (sizeof(converted_colorkey) - tmp2->fmt->bytes_per_pixel), tmp2->pixels, tmp2->fmt->bytes_per_pixel);
#else
                SDL_memcpy(&converted_colorkey, tmp2->pixels, tmp2->fmt->bytes_per_pixel);
#endif

                // Set the converted colorkey on the new surface
                SDL_SetSurfaceColorKey(convert, true, converted_colorkey);

                // This is needed when converting for 3D texture upload
                if (convert_colorkey) {
                    SDL_ConvertColorkeyToAlpha(convert, true);
                }
            }

            SDL_DestroySurface(tmp);
            SDL_DestroySurface(tmp2);
        }
    }

end:
    if (temp_palette) {
        SDL_DestroyPalette(temp_palette);
        temp_palette = NULL;
    }

    if (!is_subrect) {
        SDL_SetSurfaceClipRect(convert, &surface->clip_rect);
    }

    /* Enable alpha blending by default if the new surface has an
     * alpha channel or alpha modulation */
    if (SDL_ISPIXELFORMAT_ALPHA(format) ||
        (copy_flags & SDL_COPY_MODULATE_ALPHA)) {
        SDL_SetSurfaceBlendMode(convert, SDL_BLENDMODE_BLEND);
    }
    if (copy_flags & SDL_COPY_RLE_DESIRED) {
        SDL_SetSurfaceRLE(convert, true);
    }

    if (!SDL_CopySurfaceImagesAndProperties(surface, convert)) {
        goto error;
    }

    // The requested color properties replace the ones of the original surface
    if (new_white_point && surface->props) {
        SDL_ClearProperty(SDL_GetSurfaceProperties(convert), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT);
    }
    if (!SDL_CopyColorPropertiesToSurface(color_props, convert)) {
        goto error;
    }

    // We're ready to go!
    return convert;

error:
    if (temp_palette) {
        SDL_DestroyPalette(temp_palette);
    }
    if (convert) {
        SDL_DestroySurface(convert);
    }
    return NULL;
}

SDL_Surface *SDL_ConvertSurfaceAndColorspace(SDL_Surface *surface, SDL_PixelFormat format, SDL_Palette *palette, SDL_Colorspace colorspace, SDL_PropertiesID props)
{
    return SDL_ConvertSurfaceRectAndColorspace(surface, NULL, format, palette, colorspace, props);
}

// Locking restores RLE pixels, but a placeholder surface can still have none.
static bool SDL_LockSurfacePixels(SDL_Surface *surface)
{
    if (!SDL_LockSurface(surface)) {
        return false;
    }
    if (!surface->pixels) {
        SDL_UnlockSurface(surface);
        return SDL_InvalidParamError("surface");
    }
    return true;
}

// Exact quarter turns need no interpolation or background. Copy the original
// samples so palette indices and wide channels never pass through RGBA8888.
static SDL_Surface *SDL_RotateSurfaceQuarterTurns(SDL_Surface *surface, int turns)
{
    const int w = surface->w;
    const int h = surface->h;
    const size_t bpp = SDL_BYTESPERPIXEL(surface->format);
    const bool swap_axes = (turns & 1) != 0;
    SDL_Surface *dst = SDL_CreateSurfaceUninitialized(swap_axes ? h : w, swap_axes ? w : h, surface->format);
    if (!dst) {
        return NULL;
    }

    if (w && h) {
        if (!SDL_LockSurfacePixels(surface)) {
            SDL_DestroySurface(dst);
            return NULL;
        }
        const size_t pitch = (size_t)surface->pitch;
        const size_t step = swap_axes ? pitch : bpp;
        const size_t row_step = swap_axes ? bpp : pitch;
        const bool reverse = turns == 1 || turns == 2;
        for (int y = 0; y < dst->h; ++y) {
            const int row = turns >= 2 ? dst->h - 1 - y : y;
            const Uint8 *src = (const Uint8 *)surface->pixels + row * row_step;
            Uint8 *out = (Uint8 *)dst->pixels + (size_t)y * dst->pitch;
            if (turns == 0) {
                SDL_memcpy(out, src, w * bpp);
            } else {
                for (int x = 0; x < dst->w; ++x) {
                    const int col = reverse ? dst->w - 1 - x : x;
                    SDL_memcpy(out + x * bpp, src + col * step, bpp);
                }
            }
        }
        SDL_UnlockSurface(surface);
    }

    SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;
    const bool keyed = SDL_SurfaceHasColorKey(surface);
    SDL_GetSurfaceBlendMode(surface, &blend_mode);
    // Match the default blend mode of the converted, unkeyed alpha surface.
    if (!keyed && blend_mode == SDL_BLENDMODE_NONE && SDL_ISPIXELFORMAT_ALPHA(surface->format)) {
        blend_mode = SDL_BLENDMODE_BLEND;
    }
    if (!SDL_SetSurfaceBlendMode(dst, blend_mode) ||
        !SDL_SetSurfacePalette(dst, surface->palette) ||
        !SDL_SetSurfaceColorspace(dst, surface->colorspace) ||
        (keyed && !SDL_SetSurfaceColorKey(dst, true, surface->map.info.colorkey)) ||
        (surface->props && !SDL_CopyColorPropertiesToSurface(surface->props, dst))) {
        SDL_DestroySurface(dst);
        return NULL;
    }
    return dst;
}

// Rotates the pixel values, so that the ones with the colorkey stay the same and no other pixel gets this value
static SDL_Surface *SDL_RotateSurfaceWithColorKey(SDL_Surface *surface, float angle, const SDL_Rect *rect_dest, double cangle, double sangle, const SDL_FPoint *center)
{
    const int bpp = SDL_BYTESPERPIXEL(surface->format);
    const int offset = (SDL_BYTEORDER == SDL_BIG_ENDIAN) ? (int)sizeof(Uint32) - bpp : 0;
    SDL_Surface *values;
    SDL_Surface *rotated_values;
    SDL_Surface *rotated;

    // Put the values into pixels with 32 bits, they aren't used as colors
    values = SDL_CreateSurfaceZeroed(surface->w, surface->h, SDL_PIXELFORMAT_ARGB8888);
    if (!values) {
        return NULL;
    }
    if (!SDL_LockSurface(surface)) {
        SDL_DestroySurface(values);
        return NULL;
    }
    for (int y = 0; y < surface->h; ++y) {
        const Uint8 *src = (const Uint8 *)surface->pixels + (size_t)y * surface->pitch;
        Uint8 *dst = (Uint8 *)values->pixels + (size_t)y * values->pitch + offset;
        for (int x = 0; x < surface->w; ++x) {
            SDL_memcpy(dst, src, bpp);
            src += bpp;
            dst += sizeof(Uint32);
        }
    }
    SDL_UnlockSurface(surface);

    SDL_SetSurfaceColorKey(values, true, surface->map.info.colorkey);
    rotated_values = SDLgfx_rotateSurface(values, angle, 0, 0, 0, rect_dest, cangle, sangle, center);
    SDL_DestroySurface(values);
    if (!rotated_values) {
        return NULL;
    }

    rotated = SDL_CreateSurfaceUninitialized(rotated_values->w, rotated_values->h, surface->format);
    if (rotated) {
        SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;

        for (int y = 0; y < rotated->h; ++y) {
            const Uint8 *src = (const Uint8 *)rotated_values->pixels + (size_t)y * rotated_values->pitch + offset;
            Uint8 *dst = (Uint8 *)rotated->pixels + (size_t)y * rotated->pitch;
            for (int x = 0; x < rotated->w; ++x) {
                SDL_memcpy(dst, src, bpp);
                src += sizeof(Uint32);
                dst += bpp;
            }
        }

        SDL_GetSurfaceBlendMode(surface, &blend_mode);
        SDL_SetSurfaceBlendMode(rotated, blend_mode);
        SDL_SetSurfacePalette(rotated, surface->palette);
        SDL_SetSurfaceColorspace(rotated, surface->colorspace);
        SDL_SetSurfaceColorKey(rotated, true, surface->map.info.colorkey);
        SDL_CopyColorPropertiesToSurface(surface->props, rotated);
    }
    SDL_DestroySurface(rotated_values);
    return rotated;
}

SDL_Surface *SDL_RotateSurface(SDL_Surface *surface, float angle)
{
    SDL_Surface *rotated = NULL;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }
    CHECK_PARAM(SDL_isnanf(angle) || SDL_isinff(angle)) {
        SDL_InvalidParamError("angle");
        return NULL;
    }

    SDL_Rect rect_dest;
    double cangle, sangle;
    SDL_FPoint center = { surface->w * 0.5f, surface->h * 0.5f };
    SDLgfx_rotozoomSurfaceSizeTrig(surface->w, surface->h, angle, &center, &rect_dest, &cangle, &sangle);

    if (surface->w > 0 && surface->h > 0 && !surface->pixels && !(surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        // There's nothing to rotate, but the new surface has another size
        rotated = SDL_CreateSurfaceFrom(rect_dest.w, rect_dest.h, surface->format, NULL, 0);
        if (rotated) {
            SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;
            SDL_GetSurfaceBlendMode(surface, &blend_mode);
            SDL_SetSurfaceBlendMode(rotated, blend_mode);
            SDL_SetSurfacePalette(rotated, surface->palette);
            SDL_SetSurfaceColorspace(rotated, surface->colorspace);
            SDL_SetSurfaceColorKey(rotated, SDL_SurfaceHasColorKey(surface), surface->map.info.colorkey);
            SDL_CopyColorPropertiesToSurface(surface->props, rotated);
        }
    } else if ((SDL_BITSPERPIXEL(surface->format) == 32 && SDL_PIXELLAYOUT(surface->format) == SDL_PACKEDLAYOUT_8888) ||
               (surface->format == SDL_PIXELFORMAT_INDEX8 && SDL_SurfaceHasColorKey(surface))) {
        // This function requires a 32-bit surface or 8-bit surface with a colorkey
        rotated = SDLgfx_rotateSurface(surface, angle, 1, 0, 0, &rect_dest, cangle, sangle, &center);
        if (rotated && surface->props) {
            SDL_CopyColorPropertiesToSurface(surface->props, rotated);
        }
    } else if (!SDL_ISPIXELFORMAT_FOURCC(surface->format) && SDL_BITSPERPIXEL(surface->format) >= 8 &&
               SDL_fmodf(angle, 90.0f) == 0.0f) {
        const int turns = (int)(SDL_fmodf(angle, 360.0f) / 90.0f);
        rotated = SDL_RotateSurfaceQuarterTurns(surface, (turns + 4) % 4);
    } else if (SDL_SurfaceHasColorKey(surface) && !SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
               SDL_BYTESPERPIXEL(surface->format) >= 1 && SDL_BYTESPERPIXEL(surface->format) <= 4) {
        rotated = SDL_RotateSurfaceWithColorKey(surface, angle, &rect_dest, cangle, sangle, &center);
    } else {
        SDL_Surface *convert = SDL_ConvertSurface(surface, SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(surface->format)));
        if (convert) {
            const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(surface->format);
            const bool has_colorkey = SDL_SurfaceHasColorKey(convert);
            SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;

            // The blend mode selects the background. Without alpha it has to be white for SDL_BLENDMODE_MUL, too.
            SDL_GetSurfaceBlendMode(surface, &blend_mode);
            SDL_SetSurfaceBlendMode(convert, (blend_mode == SDL_BLENDMODE_MUL && !has_alpha) ? SDL_BLENDMODE_MOD : blend_mode);

            SDL_Surface *tmp = SDLgfx_rotateSurface(convert, angle, 1, 0, 0, &rect_dest, cangle, sangle, &center);
            if (tmp) {
                if (!has_colorkey) {
                    // Don't turn the white background into a colorkey of the new surface
                    SDL_SetSurfaceColorKey(tmp, false, 0);
                }
                rotated = SDL_ConvertSurfaceAndColorspace(tmp, surface->format, surface->palette, surface->colorspace, surface->props);
                if (rotated && (blend_mode != SDL_BLENDMODE_NONE || !has_alpha)) {
                    SDL_SetSurfaceBlendMode(rotated, blend_mode);
                }
                SDL_DestroySurface(tmp);
            }
            SDL_DestroySurface(convert);
        }
    }

    if (rotated) {
        SDL_SetSurfaceColorMod(rotated, surface->map.info.r, surface->map.info.g, surface->map.info.b);
        SDL_SetSurfaceAlphaMod(rotated, surface->map.info.a);

        if (SDL_HasProperty(surface->props, SDL_PROP_SURFACE_ROTATION_FLOAT)) {
            const float rotation = (SDL_GetFloatProperty(surface->props, SDL_PROP_SURFACE_ROTATION_FLOAT, 0.0f) - angle);
            SDL_SetFloatProperty(SDL_GetSurfaceProperties(rotated), SDL_PROP_SURFACE_ROTATION_FLOAT, rotation);
        }
    }

    return rotated;
}

SDL_Surface *SDL_DuplicateSurface(SDL_Surface *surface)
{
    SDL_Surface *copy;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        // This copies the planes and the compressed data
        copy = SDL_ConvertSurfaceAndColorspace(surface, surface->format, NULL, surface->colorspace, surface->props);
        if (!copy) {
            return NULL;
        }
    } else {
        // Converting the surface would replace the colorkey and the blend mode, so just copy the pixels
        if (!SDL_LockSurface(surface)) {
            return NULL;
        }
        if (surface->pixels) {
            // With less than 8 bits per pixel a row can end with bits that aren't copied
            copy = SDL_CreateSurfaceInternal(surface->w, surface->h, surface->format, SDL_BITSPERPIXEL(surface->format) < 8);
        } else {
            copy = SDL_CreateSurfaceFrom(surface->w, surface->h, surface->format, NULL, 0);
        }
        if (copy && copy->pixels && !SDL_CopyPixels(surface->w, surface->h, surface->format, surface->pixels, surface->pitch, copy->pixels, copy->pitch)) {
            SDL_DestroySurface(copy);
            copy = NULL;
        }
        SDL_UnlockSurface(surface);
        if (!copy) {
            return NULL;
        }

        SDL_SetSurfacePalette(copy, surface->palette);
        SDL_SetSurfaceColorspace(copy, surface->colorspace);
        SDL_SetSurfaceClipRect(copy, &surface->clip_rect);
        if (!SDL_CopySurfaceImagesAndProperties(surface, copy)) {
            SDL_DestroySurface(copy);
            return NULL;
        }
    }

    // The copy isn't RLE encoded yet
    copy->map.info.r = surface->map.info.r;
    copy->map.info.g = surface->map.info.g;
    copy->map.info.b = surface->map.info.b;
    copy->map.info.a = surface->map.info.a;
    copy->map.info.flags = (surface->map.info.flags & ~(SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY));
    copy->map.info.colorkey = surface->map.info.colorkey;
    SDL_InvalidateMap(&copy->map);
    return copy;
}

SDL_Surface *SDL_ConvertSurfaceImages(SDL_Surface *surface, SDL_PixelFormat format)
{
    SDL_Surface *convert = SDL_ConvertSurface(surface, format);
    if (!convert) {
        return NULL;
    }

    // SDL_ConvertSurface() shares the alternate images, so replace them with converted copies
    for (int i = 0; i < convert->num_images; ++i) {
        SDL_Surface *image = convert->images[i];
        SDL_Surface *converted = SDL_ConvertSurface(image, format);
        if (!converted) {
            SDL_DestroySurface(convert);
            return NULL;
        }
        convert->images[i] = converted;
        SDL_DestroySurface(image);
    }
    return convert;
}

static SDL_Surface *SDL_ScaleSurfaceInternal(SDL_Surface *surface, int width, int height, SDL_ScaleMode scaleMode)
{
    SDL_Surface *convert = NULL;
    Uint32 copy_flags;
    SDL_Color copy_color;
    bool rc;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        goto error;
    }

    if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        // We can't directly scale a YUV surface (yet!)
        SDL_Surface *tmp = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
        if (!tmp) {
            return NULL;
        }

        SDL_Surface *scaled = SDL_ScaleSurfaceInternal(tmp, width, height, scaleMode);
        SDL_DestroySurface(tmp);
        if (!scaled) {
            return NULL;
        }

        SDL_Surface *result = SDL_ConvertSurfaceAndColorspace(scaled, surface->format, NULL, surface->colorspace, surface->props);
        SDL_DestroySurface(scaled);
        return result;
    }

    if (SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
        // Linear scaling requires conversion to RGBA and then slow pixel color lookup
        scaleMode = SDL_SCALEMODE_NEAREST;
    }

    if (scaleMode == SDL_SCALEMODE_LINEAR &&
        (surface->w > ((Sint64)width * 2) || surface->h > ((Sint64)height * 2)) && width > 0 && height > 0) {
        // Reduce width and height in steps to preserve image quality
        int step_width = SDL_max(width, surface->w - surface->w / 2);
        int step_height = SDL_max(height, surface->h - surface->h / 2);
        SDL_Surface *scaled = SDL_ScaleSurfaceInternal(surface, step_width, step_height, scaleMode);
        if (!scaled) {
            return NULL;
        }

        SDL_Surface *result;
        if (width == step_width && height == step_height) {
            result = scaled;
        } else {
            result = SDL_ScaleSurfaceInternal(scaled, width, height, scaleMode);
            SDL_DestroySurface(scaled);
        }
        return result;
    }

    // Create a new surface with the desired size
    if (surface->pixels || (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        convert = SDL_CreateSurfaceUninitialized(width, height, surface->format);
    } else {
        convert = SDL_CreateSurfaceFrom(width, height, surface->format, NULL, 0);
    }
    if (!convert) {
        goto error;
    }
    SDL_SetSurfacePalette(convert, surface->palette);
    SDL_SetSurfaceColorspace(convert, surface->colorspace);
    SDL_SetSurfaceRLE(convert, SDL_SurfaceHasRLE(surface));

    if (surface->pixels || (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) {
        // Save the original copy flags
        copy_flags = surface->map.info.flags;
        copy_color.r = surface->map.info.r;
        copy_color.g = surface->map.info.g;
        copy_color.b = surface->map.info.b;
        copy_color.a = surface->map.info.a;
        surface->map.info.r = 0xFF;
        surface->map.info.g = 0xFF;
        surface->map.info.b = 0xFF;
        surface->map.info.a = 0xFF;
        surface->map.info.flags = (copy_flags & (SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY));
        SDL_InvalidateMap(&surface->map);

        rc = SDL_BlitSurfaceScaled(surface, NULL, convert, NULL, scaleMode);

        // Clean up the original surface
        surface->map.info.r = copy_color.r;
        surface->map.info.g = copy_color.g;
        surface->map.info.b = copy_color.b;
        surface->map.info.a = copy_color.a;
        {
            const Uint32 rle_active = (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)
                                          ? (SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY)
                                          : 0u;
            surface->map.info.flags = (copy_flags & ~(SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY)) | (copy_flags & rle_active);
        }
        SDL_InvalidateMap(&surface->map);
    } else {
        rc = true;
    }

    // SDL_BlitSurfaceScaled failed, and so the conversion
    if (!rc) {
        goto error;
    }

    // Update converted surface
    convert->map.info.r = surface->map.info.r;
    convert->map.info.g = surface->map.info.g;
    convert->map.info.b = surface->map.info.b;
    convert->map.info.a = surface->map.info.a;
    convert->map.info.flags = (surface->map.info.flags & ~(SDL_COPY_RLE_COLORKEY | SDL_COPY_RLE_ALPHAKEY));
    convert->map.info.colorkey = surface->map.info.colorkey;

    // We're ready to go!
    return convert;

error:
    if (convert) {
        SDL_DestroySurface(convert);
    }
    return NULL;
}

#ifdef SDL_AVX2_INTRINSICS
static bool SDL_TARGETING("avx2") SDL_RowHasUniformAlpha8888_AVX2(const Uint8 *row, int w, Uint32 Amask, Uint32 alpha)
{
    const __m256i vmask = _mm256_set1_epi32((int)Amask);
    const __m256i valpha = _mm256_set1_epi32((int)alpha);
    int x = 0;
    for (; x + 8 <= w; x += 8) {
        const __m256i v = _mm256_and_si256(_mm256_loadu_si256((const SDL_m256i_u *)(row + (size_t)x * 4u)), vmask);
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(v, valpha)) != -1) {
            _mm256_zeroupper();
            return false;
        }
    }
    _mm256_zeroupper();
    for (; x < w; ++x) {
        Uint32 px;
        SDL_memcpy(&px, row + (size_t)x * 4u, 4u);
        if ((px & Amask) != alpha) {
            return false;
        }
    }
    return true;
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static bool SDL_TARGETING("sse2") SDL_RowHasUniformAlpha8888_SSE2(const Uint8 *row, int w, Uint32 Amask, Uint32 alpha)
{
    const __m128i vmask = _mm_set1_epi32((int)Amask);
    const __m128i valpha = _mm_set1_epi32((int)alpha);
    int x = 0;
    for (; x + 4 <= w; x += 4) {
        const __m128i v = _mm_and_si128(_mm_loadu_si128((const SDL_m128i_u *)(row + (size_t)x * 4u)), vmask);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(v, valpha)) != 0xFFFF) {
            return false;
        }
    }
    for (; x < w; ++x) {
        Uint32 px;
        SDL_memcpy(&px, row + (size_t)x * 4u, 4u);
        if ((px & Amask) != alpha) {
            return false;
        }
    }
    return true;
}
#endif

static bool SDL_SurfaceHasUniformAlpha8888(SDL_Surface *surface)
{
    bool uniform = true;

    if (surface->w <= 0 || surface->h <= 0) {
        return true;
    }

    if (!SDL_LockSurface(surface)) {
        return false;
    }

    const Uint32 Amask = surface->fmt->Amask;
    Uint32 first_px = 0;
    SDL_memcpy(&first_px, surface->pixels, 4u);
    const Uint32 alpha = (first_px & Amask);
    const Uint8 *row = (const Uint8 *)surface->pixels;
#ifdef SDL_AVX2_INTRINSICS
    const bool use_avx2 = (surface->w >= 8 && SDL_HasAVX2());
#endif
#ifdef SDL_SSE2_INTRINSICS
    const bool use_sse2 = (surface->w >= 4 && SDL_HasSSE2());
#endif
    for (int y = 0; y < surface->h && uniform; ++y) {
#ifdef SDL_AVX2_INTRINSICS
        if (use_avx2) {
            if (!SDL_RowHasUniformAlpha8888_AVX2(row, surface->w, Amask, alpha)) {
                uniform = false;
                break;
            }
            row += surface->pitch;
            continue;
        }
#endif
#ifdef SDL_SSE2_INTRINSICS
        if (use_sse2) {
            if (!SDL_RowHasUniformAlpha8888_SSE2(row, surface->w, Amask, alpha)) {
                uniform = false;
                break;
            }
            row += surface->pitch;
            continue;
        }
#endif
        for (int x = 0; x < surface->w && uniform; ++x) {
            Uint32 px;
            SDL_memcpy(&px, row + (size_t)x * 4u, 4u);
            if ((px & Amask) != alpha) {
                uniform = false;
                break;
            }
        }
        row += surface->pitch;
    }

    SDL_UnlockSurface(surface);

    return uniform;
}

SDL_Surface *SDL_ScaleSurface(SDL_Surface *surface, int width, int height, SDL_ScaleMode scaleMode)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    // Premultiplying turns the colorkey into alpha, that doesn't work with the blend modes that ignore it
    const bool keep_colorkey = (surface->map.info.flags & SDL_COPY_COLORKEY) &&
                               !(surface->map.info.flags & (SDL_COPY_BLEND | SDL_COPY_ADD | SDL_COPY_MUL));

    SDL_Surface *scaled;
    if (scaleMode != SDL_SCALEMODE_LINEAR ||
        (!surface->pixels && !(surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL)) ||
        !SDL_ISPIXELFORMAT_ALPHA(surface->format) ||
        keep_colorkey ||
        (surface->map.info.flags & (SDL_COPY_BLEND_PREMULTIPLIED | SDL_COPY_ADD_PREMULTIPLIED)) ||
        (SDL_ISPIXELFORMAT_PACKED_8888(surface->format) && !(surface->map.info.flags & SDL_COPY_COLORKEY) &&
         SDL_SurfaceHasUniformAlpha8888(surface))) {
        scaled = SDL_ScaleSurfaceInternal(surface, width, height, scaleMode);
        if (!scaled) {
            return NULL;
        }
    } else {
        // Premultiply the alpha so transparent pixel color doesn't bleed in while scaling

        SDL_BlendMode blend_mode;
        if (!SDL_GetSurfaceBlendMode(surface, &blend_mode)) {
            return NULL;
        }

        SDL_PixelFormat format = SDL_PromotePixelFormatTo8888(surface->format);
        SDL_Surface *premultiplied = SDL_ConvertSurfaceAndColorspace(surface, format, NULL, surface->colorspace, surface->props);
        if (!premultiplied) {
            return NULL;
        }

        // If the alpha is the same everywhere, weighting by alpha doesn't change anything and would lose precision
        if (SDL_SurfaceHasUniformAlpha8888(premultiplied)) {
            SDL_DestroySurface(premultiplied);

            scaled = SDL_ScaleSurfaceInternal(surface, width, height, scaleMode);
            if (!scaled) {
                return NULL;
            }
        } else {
            if (!SDL_PremultiplySurfaceAlpha(premultiplied, false)) {
                SDL_DestroySurface(premultiplied);
                return NULL;
            }

            scaled = SDL_ScaleSurfaceInternal(premultiplied, width, height, scaleMode);
            SDL_DestroySurface(premultiplied);
            if (!scaled) {
                return NULL;
            }

            if (!SDL_UnPremultiplySurfaceAlpha(scaled)) {
                SDL_DestroySurface(scaled);
                return NULL;
            }

            if (scaled->format != surface->format) {
                SDL_Surface *result = SDL_ConvertSurfaceAndColorspace(scaled, surface->format, NULL, surface->colorspace, surface->props);
                SDL_DestroySurface(scaled);
                if (!result) {
                    return NULL;
                }
                scaled = result;
            }

            // Converting to a format with alpha sets the blend mode to SDL_BLENDMODE_BLEND
            SDL_SetSurfaceBlendMode(scaled, blend_mode);
        }
    }

    if (surface->props) {
        SDL_PropertiesID props = SDL_GetSurfaceProperties(scaled);

        if (!SDL_CopyProperties(surface->props, props)) {
            SDL_DestroySurface(scaled);
            return NULL;
        }

        // Make sure the new surface doesn't reference an old SDL2 surface.
        SDL_ClearProperty(props, "sdl2-compat.surface2");

        // The hot spot is in surface coordinates, so scale it along with the surface
        if (surface->w > 0 && SDL_HasProperty(props, SDL_PROP_SURFACE_HOTSPOT_X_NUMBER)) {
            Sint64 hot_x = SDL_GetNumberProperty(props, SDL_PROP_SURFACE_HOTSPOT_X_NUMBER, 0);
            hot_x = hot_x * scaled->w / surface->w;
            SDL_SetNumberProperty(props, SDL_PROP_SURFACE_HOTSPOT_X_NUMBER, hot_x);
        }
        if (surface->h > 0 && SDL_HasProperty(props, SDL_PROP_SURFACE_HOTSPOT_Y_NUMBER)) {
            Sint64 hot_y = SDL_GetNumberProperty(props, SDL_PROP_SURFACE_HOTSPOT_Y_NUMBER, 0);
            hot_y = hot_y * scaled->h / surface->h;
            SDL_SetNumberProperty(props, SDL_PROP_SURFACE_HOTSPOT_Y_NUMBER, hot_y);
        }
    }

    return scaled;
}

SDL_Surface *SDL_ConvertSurfaceRect(SDL_Surface *surface, const SDL_Rect *rect, SDL_PixelFormat format)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return NULL;
    }

    SDL_Colorspace colorspace;
    if (SDL_ISPIXELFORMAT_FOURCC(surface->format) && SDL_ISPIXELFORMAT_FOURCC(format)) {
        // Converting between YUV formats keeps the source colorspace
        colorspace = surface->colorspace;
    } else {
        colorspace = SDL_GetDefaultColorspaceForFormat(format);
    }
    return SDL_ConvertSurfaceRectAndColorspace(surface, rect, format, NULL, colorspace, surface->props);
}

SDL_Surface *SDL_ConvertSurface(SDL_Surface *surface, SDL_PixelFormat format)
{
    return SDL_ConvertSurfaceRect(surface, NULL, format);
}

SDL_Surface *SDL_DuplicatePixels(int width, int height, SDL_PixelFormat format, SDL_Colorspace colorspace, void *pixels, int pitch)
{
    SDL_Surface *surface;
    if (pixels) {
        surface = SDL_CreateSurfaceUninitialized(width, height, format);
    } else {
        surface = SDL_CreateSurfaceFrom(width, height, format, NULL, 0);
    }
    if (!surface) {
        return NULL;
    }
    SDL_SetSurfaceColorspace(surface, colorspace);

    if (surface->pixels && !SDL_CopyPixels(width, height, format, pixels, pitch, surface->pixels, surface->pitch)) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    return surface;
}

bool SDL_ConvertPixelsAndColorspace(int width, int height,
                      SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                      SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
    SDL_Surface src_surface;
    SDL_Surface dst_surface;
    SDL_Rect rect;
    void *nonconst_src = (void *)src;
    bool result;

    CHECK_PARAM(width < 0) {
        return SDL_InvalidParamError("width");
    }
    CHECK_PARAM(height < 0) {
        return SDL_InvalidParamError("height");
    }
    CHECK_PARAM(src_format == SDL_PIXELFORMAT_UNKNOWN || (!SDL_ISPIXELFORMAT_FOURCC(src_format) && SDL_BITSPERPIXEL(src_format) == 0)) {
        return SDL_InvalidParamError("src_format");
    }
    CHECK_PARAM(dst_format == SDL_PIXELFORMAT_UNKNOWN || (!SDL_ISPIXELFORMAT_FOURCC(dst_format) && SDL_BITSPERPIXEL(dst_format) == 0)) {
        return SDL_InvalidParamError("dst_format");
    }
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!src_pitch) {
        return SDL_InvalidParamError("src_pitch");
    }
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM(!dst_pitch) {
        return SDL_InvalidParamError("dst_pitch");
    }

    if (width == 0 || height == 0) {
        return true;
    }

    if (src_colorspace == SDL_COLORSPACE_UNKNOWN) {
        src_colorspace = SDL_GetDefaultColorspaceForFormat(src_format);
    }
    if (dst_colorspace == SDL_COLORSPACE_UNKNOWN) {
        dst_colorspace = SDL_GetDefaultColorspaceForFormat(dst_format);
    }

    if (src_format == SDL_PIXELFORMAT_MJPG) {
        return SDL_ConvertPixels_STB(width, height, src_format, src_colorspace, src_properties, src, src_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    }

#ifdef SDL_HAVE_YUV
    if (SDL_ISPIXELFORMAT_FOURCC(src_format) && SDL_ISPIXELFORMAT_FOURCC(dst_format)) {
        return SDL_ConvertPixels_YUV_to_YUV(width, height, src_format, src_colorspace, src_properties, src, src_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    } else if (SDL_ISPIXELFORMAT_FOURCC(src_format)) {
        return SDL_ConvertPixels_YUV_to_RGB(width, height, src_format, src_colorspace, src_properties, src, src_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    } else if (SDL_ISPIXELFORMAT_FOURCC(dst_format)) {
        return SDL_ConvertPixels_RGB_to_YUV(width, height, src_format, src_colorspace, src_properties, src, src_pitch, dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
    }
#else
    if (SDL_ISPIXELFORMAT_FOURCC(src_format) || SDL_ISPIXELFORMAT_FOURCC(dst_format)) {
        return SDL_SetError("SDL not built with YUV support");
    }
#endif

    // Fast path for same format copy
    if (src_format == dst_format && src_colorspace == dst_colorspace) {
        return SDL_CopyPixels(width, height, src_format, src, src_pitch, dst, dst_pitch);
    }

    if (!SDL_InitializeSurface(&src_surface, width, height, src_format, src_colorspace, src_properties, nonconst_src, src_pitch, true)) {
        return false;
    }
    SDL_SetSurfaceBlendMode(&src_surface, SDL_BLENDMODE_NONE);

    if (!SDL_InitializeSurface(&dst_surface, width, height, dst_format, dst_colorspace, dst_properties, dst, dst_pitch, true)) {
        SDL_DestroySurface(&src_surface);
        return false;
    }

    // Set up the rect and go!
    rect.x = 0;
    rect.y = 0;
    rect.w = width;
    rect.h = height;
    result = SDL_BlitSurfaceUnchecked(&src_surface, &rect, &dst_surface, &rect);

    SDL_DestroySurface(&src_surface);
    SDL_DestroySurface(&dst_surface);

    return result;
}

bool SDL_ConvertPixels(int width, int height, SDL_PixelFormat src_format, const void *src, int src_pitch, SDL_PixelFormat dst_format, void *dst, int dst_pitch)
{
    return SDL_ConvertPixelsAndColorspace(width, height,
                      src_format, SDL_COLORSPACE_UNKNOWN, 0, src, src_pitch,
                      dst_format, SDL_COLORSPACE_UNKNOWN, 0, dst, dst_pitch);
}

/*
 * Premultiply the alpha on a block of pixels
 *
 * Here are some ideas for optimization:
 * https://github.com/Wizermil/premultiply_alpha/tree/master/premultiply_alpha
 * https://developer.arm.com/documentation/101964/0201/Pre-multiplied-alpha-channel-data
 */

static SDL_INLINE Uint32 SDL_Div255Exact(Uint32 t)
{
    // Exact integer truncation of t / 255 for all t in [0, 65025] (255 * 255).
    return ((t + 1u) + ((t + 1u) >> 8)) >> 8;
}

#if defined(SDL_AVX2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
static void SDL_TARGETING("avx2") SDL_PremultiplyAlpha_8888_AVX2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, int alpha_byte_idx)
{
    const char a = (char)alpha_byte_idx;
    const __m256i alpha_u16_mask = _mm256_set_epi8(
        -1, (char)(12 + a), -1, (char)(12 + a), -1, (char)(8 + a), -1, (char)(8 + a),
        -1, (char)(4 + a), -1, (char)(4 + a), -1, (char)(0 + a), -1, (char)(0 + a),
        -1, (char)(12 + a), -1, (char)(12 + a), -1, (char)(8 + a), -1, (char)(8 + a),
        -1, (char)(4 + a), -1, (char)(4 + a), -1, (char)(0 + a), -1, (char)(0 + a));
    const __m256i v_00ff = _mm256_set1_epi16(0x00FF);
    const __m256i v_one = _mm256_set1_epi16(1);
    const __m256i v_257 = _mm256_set1_epi16(257);
    const Uint32 amask_u32 = (0xFFu << (alpha_byte_idx * 8));
    const __m256i v_amask = _mm256_set1_epi32((int)amask_u32);

    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        int x = 0;
        for (; x + 8 <= width; x += 8) {
            const __m256i s = _mm256_loadu_si256((const SDL_m256i_u *)src_px);
            const __m256i sA16 = _mm256_shuffle_epi8(s, alpha_u16_mask);
            const __m256i se = _mm256_and_si256(s, v_00ff);
            const __m256i so = _mm256_srli_epi16(s, 8);
            const __m256i te = _mm256_add_epi16(_mm256_mullo_epi16(se, sA16), v_one);
            const __m256i to = _mm256_add_epi16(_mm256_mullo_epi16(so, sA16), v_one);
            const __m256i re = _mm256_mulhi_epu16(te, v_257);
            const __m256i ro = _mm256_slli_epi16(_mm256_mulhi_epu16(to, v_257), 8);
            const __m256i rgb = _mm256_andnot_si256(v_amask, _mm256_or_si256(re, ro));
            const __m256i out = _mm256_or_si256(rgb, _mm256_and_si256(s, v_amask));
            _mm256_storeu_si256((SDL_m256i_u *)dst_px, out);
            src_px += 32;
            dst_px += 32;
        }
        for (; x < width; ++x) {
            Uint32 srcpixel, dstpixel;
            SDL_memcpy(&srcpixel, src_px, 4u);
            if (alpha_byte_idx == 3) {
                Uint32 r, g, b, sa;
                RGBA_FROM_ARGB8888(srcpixel, r, g, b, sa);
                ARGB8888_FROM_RGBA(dstpixel, SDL_Div255Exact(sa * r), SDL_Div255Exact(sa * g), SDL_Div255Exact(sa * b), sa);
            } else {
                Uint32 r, g, b, sa;
                RGBA_FROM_RGBA8888(srcpixel, r, g, b, sa);
                RGBA8888_FROM_RGBA(dstpixel, SDL_Div255Exact(sa * r), SDL_Div255Exact(sa * g), SDL_Div255Exact(sa * b), sa);
            }
            SDL_memcpy(dst_px, &dstpixel, 4u);
            src_px += 4;
            dst_px += 4;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
    _mm256_zeroupper();
}
#endif

#if defined(SDL_SSE2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
static void SDL_TARGETING("sse2") SDL_PremultiplyAlpha_8888_SSE2(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, int alpha_byte_idx)
{
    const __m128i v_00ff = _mm_set1_epi16(0x00FF);
    const __m128i v_one = _mm_set1_epi16(1);
    const __m128i v_257 = _mm_set1_epi16(257);
    const Uint32 amask_u32 = (0xFFu << (alpha_byte_idx * 8));
    const __m128i v_amask = _mm_set1_epi32((int)amask_u32);

    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        int x = 0;
        for (; x + 4 <= width; x += 4) {
            const __m128i s = _mm_loadu_si128((const SDL_m128i_u *)src_px);
            __m128i sA16;
            if (alpha_byte_idx == 3) {
                const __m128i a32 = _mm_srli_epi32(s, 24);
                sA16 = _mm_or_si128(a32, _mm_slli_epi32(a32, 16));
            } else {
                const __m128i a32 = _mm_and_si128(s, _mm_set1_epi32(0xFF));
                sA16 = _mm_or_si128(a32, _mm_slli_epi32(a32, 16));
            }
            const __m128i se = _mm_and_si128(s, v_00ff);
            const __m128i so = _mm_srli_epi16(s, 8);
            const __m128i te = _mm_add_epi16(_mm_mullo_epi16(se, sA16), v_one);
            const __m128i to = _mm_add_epi16(_mm_mullo_epi16(so, sA16), v_one);
            const __m128i re = _mm_mulhi_epu16(te, v_257);
            const __m128i ro = _mm_slli_epi16(_mm_mulhi_epu16(to, v_257), 8);
            const __m128i rgb = _mm_andnot_si128(v_amask, _mm_or_si128(re, ro));
            const __m128i out = _mm_or_si128(rgb, _mm_and_si128(s, v_amask));
            _mm_storeu_si128((SDL_m128i_u *)dst_px, out);
            src_px += 16;
            dst_px += 16;
        }
        for (; x < width; ++x) {
            Uint32 srcpixel, dstpixel;
            SDL_memcpy(&srcpixel, src_px, 4u);
            if (alpha_byte_idx == 3) {
                Uint32 r, g, b, sa;
                RGBA_FROM_ARGB8888(srcpixel, r, g, b, sa);
                ARGB8888_FROM_RGBA(dstpixel, SDL_Div255Exact(sa * r), SDL_Div255Exact(sa * g), SDL_Div255Exact(sa * b), sa);
            } else {
                Uint32 r, g, b, sa;
                RGBA_FROM_RGBA8888(srcpixel, r, g, b, sa);
                RGBA8888_FROM_RGBA(dstpixel, SDL_Div255Exact(sa * r), SDL_Div255Exact(sa * g), SDL_Div255Exact(sa * b), sa);
            }
            SDL_memcpy(dst_px, &dstpixel, 4u);
            src_px += 4;
            dst_px += 4;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
}
#endif

static void SDL_PremultiplyAlpha_AXYZ8888(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    if (width <= 0 || height <= 0) {
        return;
    }
#if defined(SDL_AVX2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (width >= 8 && SDL_HasAVX2()) {
        SDL_PremultiplyAlpha_8888_AVX2(width, height, src, src_pitch, dst, dst_pitch, 3);
        return;
    }
#endif
#if defined(SDL_SSE2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (width >= 4 && SDL_HasSSE2()) {
        SDL_PremultiplyAlpha_8888_SSE2(width, height, src, src_pitch, dst, dst_pitch, 3);
        return;
    }
#endif
    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        for (int c = width; c; --c) {
            Uint32 srcpixel, dstpixel;
            Uint32 srcR, srcG, srcB, srcA;
            Uint32 dstR, dstG, dstB, dstA;
            SDL_memcpy(&srcpixel, src_px, sizeof(srcpixel));
            RGBA_FROM_ARGB8888(srcpixel, srcR, srcG, srcB, srcA);

            dstA = srcA;
            dstR = SDL_Div255Exact(srcA * srcR);
            dstG = SDL_Div255Exact(srcA * srcG);
            dstB = SDL_Div255Exact(srcA * srcB);

            ARGB8888_FROM_RGBA(dstpixel, dstR, dstG, dstB, dstA);
            SDL_memcpy(dst_px, &dstpixel, sizeof(dstpixel));
            src_px += 4;
            dst_px += 4;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
}

static void SDL_PremultiplyAlpha_XYZA8888(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    if (width <= 0 || height <= 0) {
        return;
    }
#if defined(SDL_AVX2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (width >= 8 && SDL_HasAVX2()) {
        SDL_PremultiplyAlpha_8888_AVX2(width, height, src, src_pitch, dst, dst_pitch, 0);
        return;
    }
#endif
#if defined(SDL_SSE2_INTRINSICS) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
    if (width >= 4 && SDL_HasSSE2()) {
        SDL_PremultiplyAlpha_8888_SSE2(width, height, src, src_pitch, dst, dst_pitch, 0);
        return;
    }
#endif
    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        for (int c = width; c; --c) {
            Uint32 srcpixel, dstpixel;
            Uint32 srcR, srcG, srcB, srcA;
            Uint32 dstR, dstG, dstB, dstA;
            SDL_memcpy(&srcpixel, src_px, sizeof(srcpixel));
            RGBA_FROM_RGBA8888(srcpixel, srcR, srcG, srcB, srcA);

            dstA = srcA;
            dstR = SDL_Div255Exact(srcA * srcR);
            dstG = SDL_Div255Exact(srcA * srcG);
            dstB = SDL_Div255Exact(srcA * srcB);

            RGBA8888_FROM_RGBA(dstpixel, dstR, dstG, dstB, dstA);
            SDL_memcpy(dst_px, &dstpixel, sizeof(dstpixel));
            src_px += 4;
            dst_px += 4;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
}

static void SDL_PremultiplyAlpha_AXYZ128(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        for (int c = width; c; --c) {
            float p[4];
            SDL_memcpy(p, src_px, sizeof(p));
            p[1] *= p[0];
            p[2] *= p[0];
            p[3] *= p[0];
            SDL_memcpy(dst_px, p, sizeof(p));
            src_px += 16;
            dst_px += 16;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
}

static void SDL_PremultiplyAlpha_XYZA128(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    while (height--) {
        const Uint8 *src_px = (const Uint8 *)src;
        Uint8 *dst_px = (Uint8 *)dst;
        for (int c = width; c; --c) {
            float p[4];
            SDL_memcpy(p, src_px, sizeof(p));
            p[0] *= p[3];
            p[1] *= p[3];
            p[2] *= p[3];
            SDL_memcpy(dst_px, p, sizeof(p));
            src_px += 16;
            dst_px += 16;
        }
        src = (const Uint8 *)src + src_pitch;
        dst = (Uint8 *)dst + dst_pitch;
    }
}

static SDL_InitState srgb_linear_premul_lut_init;
static Uint8 srgb_linear_premul_lut[256][256];

static void SDL_InitSRGBLinearPremulLUT(void)
{
    if (SDL_ShouldInit(&srgb_linear_premul_lut_init)) {
        float lin[256];
        for (int c = 0; c < 256; ++c) {
            lin[c] = SDL_sRGBtoLinear((float)c / 255.0f);
            srgb_linear_premul_lut[0][c] = 0;
            srgb_linear_premul_lut[255][c] = (Uint8)c;
        }
        for (int a = 1; a < 255; ++a) {
            const float fA = (float)a * (1.0f / 255.0f);
            srgb_linear_premul_lut[a][0] = 0;
            for (int c = 1; c < 256; ++c) {
                const float v = SDL_sRGBfromLinear(lin[c] * fA);
                const float clamped = (v > 0.0f) ? ((v < 1.0f) ? v : 1.0f) : 0.0f;
                srgb_linear_premul_lut[a][c] = (Uint8)SDL_roundf(clamped * 255.0f);
            }
        }
        SDL_SetInitialized(&srgb_linear_premul_lut_init, true);
    }
}

static void SDL_PremultiplyAlpha_8888_LinearSRGB(int width, int height, const void *src, int src_pitch, void *dst, int dst_pitch, bool alpha_hi)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    SDL_InitSRGBLinearPremulLUT();

    if (alpha_hi) {
        while (height--) {
            const Uint8 *src_px = (const Uint8 *)src;
            Uint8 *dst_px = (Uint8 *)dst;
            int x = 0;
            for (; x + 2 <= width; x += 2) {
                Uint32 p0, p1;
                SDL_memcpy(&p0, src_px, 4u);
                SDL_memcpy(&p1, src_px + 4, 4u);
                const Uint8 *lut0 = srgb_linear_premul_lut[p0 >> 24];
                const Uint8 *lut1 = srgb_linear_premul_lut[p1 >> 24];
                const Uint32 o0 = (p0 & 0xFF000000u) |
                                  (Uint32)lut0[p0 & 0xFFu] |
                                  ((Uint32)lut0[(p0 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut0[(p0 >> 16) & 0xFFu] << 16);
                const Uint32 o1 = (p1 & 0xFF000000u) |
                                  (Uint32)lut1[p1 & 0xFFu] |
                                  ((Uint32)lut1[(p1 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut1[(p1 >> 16) & 0xFFu] << 16);
                SDL_memcpy(dst_px, &o0, 4u);
                SDL_memcpy(dst_px + 4, &o1, 4u);
                src_px += 8;
                dst_px += 8;
            }
            if (x < width) {
                Uint32 p0;
                SDL_memcpy(&p0, src_px, 4u);
                const Uint8 *lut0 = srgb_linear_premul_lut[p0 >> 24];
                const Uint32 o0 = (p0 & 0xFF000000u) |
                                  (Uint32)lut0[p0 & 0xFFu] |
                                  ((Uint32)lut0[(p0 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut0[(p0 >> 16) & 0xFFu] << 16);
                SDL_memcpy(dst_px, &o0, 4u);
            }
            src = (const Uint8 *)src + src_pitch;
            dst = (Uint8 *)dst + dst_pitch;
        }
    } else {
        while (height--) {
            const Uint8 *src_px = (const Uint8 *)src;
            Uint8 *dst_px = (Uint8 *)dst;
            int x = 0;
            for (; x + 2 <= width; x += 2) {
                Uint32 p0, p1;
                SDL_memcpy(&p0, src_px, 4u);
                SDL_memcpy(&p1, src_px + 4, 4u);
                const Uint8 *lut0 = srgb_linear_premul_lut[p0 & 0xFFu];
                const Uint8 *lut1 = srgb_linear_premul_lut[p1 & 0xFFu];
                const Uint32 o0 = (p0 & 0x000000FFu) |
                                  ((Uint32)lut0[(p0 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut0[(p0 >> 16) & 0xFFu] << 16) |
                                  ((Uint32)lut0[p0 >> 24] << 24);
                const Uint32 o1 = (p1 & 0x000000FFu) |
                                  ((Uint32)lut1[(p1 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut1[(p1 >> 16) & 0xFFu] << 16) |
                                  ((Uint32)lut1[p1 >> 24] << 24);
                SDL_memcpy(dst_px, &o0, 4u);
                SDL_memcpy(dst_px + 4, &o1, 4u);
                src_px += 8;
                dst_px += 8;
            }
            if (x < width) {
                Uint32 p0;
                SDL_memcpy(&p0, src_px, 4u);
                const Uint8 *lut0 = srgb_linear_premul_lut[p0 & 0xFFu];
                const Uint32 o0 = (p0 & 0x000000FFu) |
                                  ((Uint32)lut0[(p0 >> 8) & 0xFFu] << 8) |
                                  ((Uint32)lut0[(p0 >> 16) & 0xFFu] << 16) |
                                  ((Uint32)lut0[p0 >> 24] << 24);
                SDL_memcpy(dst_px, &o0, 4u);
            }
            src = (const Uint8 *)src + src_pitch;
            dst = (Uint8 *)dst + dst_pitch;
        }
    }
}

static bool SDL_PremultiplyAlphaPixelsAndColorspace(int width, int height, SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch, SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch, bool linear)
{
    SDL_Surface *convert = NULL;
    void *final_dst = dst;
    int final_dst_pitch = dst_pitch;
    SDL_PixelFormat format;
    SDL_Colorspace colorspace;
    bool result = false;

    CHECK_PARAM(width < 0) {
        return SDL_InvalidParamError("width");
    }
    CHECK_PARAM(height < 0) {
        return SDL_InvalidParamError("height");
    }
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    CHECK_PARAM(!src_pitch) {
        return SDL_InvalidParamError("src_pitch");
    }
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM(!dst_pitch) {
        return SDL_InvalidParamError("dst_pitch");
    }

    if (width == 0 || height == 0) {
        return true;
    }

    // Zero-allocation exact LUT fast path for sRGB 8888 linear premultiplication
    if (linear &&
        src_format == dst_format &&
        src_colorspace == SDL_COLORSPACE_SRGB &&
        dst_colorspace == SDL_COLORSPACE_SRGB &&
        src_properties == 0 && dst_properties == 0 &&
        (src_format == SDL_PIXELFORMAT_ARGB8888 ||
         src_format == SDL_PIXELFORMAT_ABGR8888 ||
         src_format == SDL_PIXELFORMAT_RGBA8888 ||
         src_format == SDL_PIXELFORMAT_BGRA8888)) {
        const bool alpha_hi = (src_format == SDL_PIXELFORMAT_ARGB8888 || src_format == SDL_PIXELFORMAT_ABGR8888);
        SDL_PremultiplyAlpha_8888_LinearSRGB(width, height, src, src_pitch, dst, dst_pitch, alpha_hi);
        return true;
    }

    // Use a high precision format if we're converting to linear colorspace or using high precision pixel formats
    if (linear ||
        SDL_ISPIXELFORMAT_PACKED_10BIT(src_format) || SDL_BITSPERPIXEL(src_format) > 32 ||
        SDL_ISPIXELFORMAT_PACKED_10BIT(dst_format) || SDL_BITSPERPIXEL(dst_format) > 32) {
        if (src_format == SDL_PIXELFORMAT_ARGB128_FLOAT ||
            src_format == SDL_PIXELFORMAT_ABGR128_FLOAT ||
            src_format == SDL_PIXELFORMAT_RGBA128_FLOAT ||
            src_format == SDL_PIXELFORMAT_BGRA128_FLOAT) {
            format = src_format;
        } else {
            format = SDL_PIXELFORMAT_ARGB128_FLOAT;
        }
    } else {
        if (src_format == SDL_PIXELFORMAT_ARGB8888 ||
            src_format == SDL_PIXELFORMAT_ABGR8888 ||
            src_format == SDL_PIXELFORMAT_RGBA8888 ||
            src_format == SDL_PIXELFORMAT_BGRA8888) {
            format = src_format;
        } else {
            format = SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(dst_format));
        }
    }
    if (linear) {
        colorspace = SDL_COLORSPACE_SRGB_LINEAR;
    } else {
        colorspace = SDL_COLORSPACE_SRGB;
    }

    if (src_format != format || src_colorspace != colorspace) {
        convert = SDL_CreateSurfaceUninitialized(width, height, format);
        if (!convert) {
            goto done;
        }
        if (!SDL_ConvertPixelsAndColorspace(width, height, src_format, src_colorspace, src_properties, src, src_pitch, format, colorspace, 0, convert->pixels, convert->pitch)) {
            goto done;
        }

        src = convert->pixels;
        src_pitch = convert->pitch;
        dst = convert->pixels;
        dst_pitch = convert->pitch;

    } else if (dst_format != format || dst_colorspace != colorspace) {
        convert = SDL_CreateSurfaceUninitialized(width, height, format);
        if (!convert) {
            goto done;
        }
        dst = convert->pixels;
        dst_pitch = convert->pitch;
    }

    switch (format) {
    case SDL_PIXELFORMAT_ARGB8888:
    case SDL_PIXELFORMAT_ABGR8888:
        SDL_PremultiplyAlpha_AXYZ8888(width, height, src, src_pitch, dst, dst_pitch);
        break;
    case SDL_PIXELFORMAT_RGBA8888:
    case SDL_PIXELFORMAT_BGRA8888:
        SDL_PremultiplyAlpha_XYZA8888(width, height, src, src_pitch, dst, dst_pitch);
        break;
    case SDL_PIXELFORMAT_ARGB128_FLOAT:
    case SDL_PIXELFORMAT_ABGR128_FLOAT:
        SDL_PremultiplyAlpha_AXYZ128(width, height, src, src_pitch, dst, dst_pitch);
        break;
    case SDL_PIXELFORMAT_RGBA128_FLOAT:
    case SDL_PIXELFORMAT_BGRA128_FLOAT:
        SDL_PremultiplyAlpha_XYZA128(width, height, src, src_pitch, dst, dst_pitch);
        break;
    default:
        SDL_SetError("Unexpected internal pixel format");
        goto done;
    }

    if (dst != final_dst) {
        if (!SDL_ConvertPixelsAndColorspace(width, height, format, colorspace, 0, convert->pixels, convert->pitch, dst_format, dst_colorspace, dst_properties, final_dst, final_dst_pitch)) {
            goto done;
        }
    }
    result = true;

done:
    if (convert) {
        SDL_DestroySurface(convert);
    }
    return result;
}

bool SDL_PremultiplyAlpha(int width, int height,
                         SDL_PixelFormat src_format, const void *src, int src_pitch,
                         SDL_PixelFormat dst_format, void *dst, int dst_pitch, bool linear)
{
    SDL_Colorspace src_colorspace = SDL_GetDefaultColorspaceForFormat(src_format);
    SDL_Colorspace dst_colorspace = SDL_GetDefaultColorspaceForFormat(dst_format);

    return SDL_PremultiplyAlphaPixelsAndColorspace(width, height, src_format, src_colorspace, 0, src, src_pitch, dst_format, dst_colorspace, 0, dst, dst_pitch, linear);
}

bool SDL_PremultiplySurfaceAlpha(SDL_Surface *surface, bool linear)
{
    SDL_Colorspace colorspace;
    bool result;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (surface->w <= 0 || surface->h <= 0 || (!surface->pixels && !SDL_MUSTLOCK(surface))) {
        return true;
    }

    colorspace = surface->colorspace;

    // An RLE encoded surface has to be encoded again after this
    if (!SDL_LockSurface(surface)) {
        return false;
    }
    result = SDL_PremultiplyAlphaPixelsAndColorspace(surface->w, surface->h, surface->format, colorspace, surface->props, surface->pixels, surface->pitch, surface->format, colorspace, surface->props, surface->pixels, surface->pitch, linear);
    SDL_UnlockSurface(surface);
    return result;
}

bool SDL_UnPremultiplySurfaceAlpha(SDL_Surface *surface)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (!SDL_ISPIXELFORMAT_PACKED_8888(surface->format) ||
        !SDL_ISPIXELFORMAT_ALPHA(surface->format)) {
        return SDL_Unsupported();
    }

    if (surface->w <= 0 || surface->h <= 0 || (!surface->pixels && !SDL_MUSTLOCK(surface))) {
        return true;
    }

    if (!SDL_LockSurfacePixels(surface)) {
        return false;
    }

    // Exact 31-bit Barrett reciprocals: ((n * inv) >> 31) == (n / a) for all n <= 65152, a in [1..254].
    static SDL_InitState inv_table_init;
    static Uint32 inv_table[256];
    if (SDL_ShouldInit(&inv_table_init)) {
        for (Uint32 a = 1; a < 255; ++a) {
            inv_table[a] = (Uint32)((0x80000000ULL + (Uint64)a - 1ULL) / (Uint64)a);
        }
        SDL_SetInitialized(&inv_table_init, true);
    }

    const Uint32 Amask = surface->fmt->Amask;
    const Uint32 Ashift = surface->fmt->Ashift;
    const Uint32 s0 = (Ashift == 0) ? 8u : 0u;
    const Uint32 s1 = (Ashift <= 8) ? 16u : 8u;
    const Uint32 s2 = (Ashift <= 16) ? 24u : 16u;

    Uint8 *row = (Uint8 *)surface->pixels;
    for (int y = 0; y < surface->h; ++y) {
        Uint8 *px = row;
        for (int x = 0; x < surface->w; ++x) {
            Uint32 pixel;
            SDL_memcpy(&pixel, px, sizeof(pixel));
            const Uint32 a = (pixel & Amask) >> Ashift;
            if (a != 0u && a != 255u) {
                const Uint64 inv = (Uint64)inv_table[a];
                const Uint32 half_a = a >> 1;
                Uint32 c0 = (Uint32)((((Uint64)(((pixel >> s0) & 0xFFu) * 255u + half_a)) * inv) >> 31);
                Uint32 c1 = (Uint32)((((Uint64)(((pixel >> s1) & 0xFFu) * 255u + half_a)) * inv) >> 31);
                Uint32 c2 = (Uint32)((((Uint64)(((pixel >> s2) & 0xFFu) * 255u + half_a)) * inv) >> 31);
                if (c0 > 255u) { c0 = 255u; }
                if (c1 > 255u) { c1 = 255u; }
                if (c2 > 255u) { c2 = 255u; }
                const Uint32 result = (pixel & Amask) | (c0 << s0) | (c1 << s1) | (c2 << s2);
                SDL_memcpy(px, &result, sizeof(result));
            }
            px += 4;
        }
        row += surface->pitch;
    }

    SDL_UnlockSurface(surface);

    return true;
}

// SDL_FillSurfaceRect() doesn't support all formats with less than 8 bits per pixel
static bool SDL_ClearBitmapSurface(SDL_Surface *surface, Uint32 index)
{
    const Uint8 unused_bits = SDL_GetUnusedRowBits(surface->format, surface->w);
    Uint8 *row = (Uint8 *)surface->pixels;
    size_t length;

    if (!SDL_CalculateSurfaceSize(surface->format, surface->w, surface->h, NULL, &length, true /* minimal pitch */)) {
        return false;
    }
    if (!row || !length) {
        return true;
    }

    // Repeat the index for all pixels in a byte
    for (int bits = SDL_BITSPERPIXEL(surface->format); bits < 8; bits *= 2) {
        index |= (index << bits);
    }

    for (int y = 0; y < surface->h; ++y) {
        const Uint8 last = (Uint8)((index & ~unused_bits) | (row[length - 1] & unused_bits));
        SDL_memset(row, (int)(index & 0xFF), length);
        row[length - 1] = last;
        row += surface->pitch;
    }
    return true;
}

static SDL_INLINE Uint8 SDL_ClampFloat01ToU8(float v)
{
    if (!(v > 0.0f)) {
        return 0;
    }
    if (v >= 1.0f) {
        return 255;
    }
    return (Uint8)SDL_roundf(v * 255.0f);
}

static SDL_Colorspace SDL_ResolveSurfaceYUVColorspace(const SDL_Surface *surface)
{
    SDL_Colorspace cs = surface->colorspace;
    if (cs == SDL_COLORSPACE_UNKNOWN) {
        cs = SDL_GetDefaultColorspaceForFormat(surface->format);
    }
    if (SDL_COLORSPACEMATRIX(cs) == SDL_MATRIX_COEFFICIENTS_UNSPECIFIED) {
        const bool limited = SDL_ISCOLORSPACE_LIMITED_RANGE(cs);
        if (surface->format == SDL_PIXELFORMAT_P010 ||
            surface->format == SDL_PIXELFORMAT_I0FL ||
            surface->format == SDL_PIXELFORMAT_I4FL) {
            return limited ? SDL_COLORSPACE_BT2020_LIMITED : SDL_COLORSPACE_BT2020_FULL;
        }
        if (surface->h <= YUV_SD_THRESHOLD) {
            return limited ? SDL_COLORSPACE_BT601_LIMITED : SDL_COLORSPACE_BT601_FULL;
        }
        return limited ? SDL_COLORSPACE_BT709_LIMITED : SDL_COLORSPACE_BT709_FULL;
    }
    return cs;
}

static bool SDL_ClearYUVSurfaceFast(SDL_Surface *surface, Uint8 r8, Uint8 g8, Uint8 b8, Uint8 a8)
{
    const SDL_PixelFormat fmt = surface->format;
    const bool is_planar420 = (fmt == SDL_PIXELFORMAT_IYUV || fmt == SDL_PIXELFORMAT_YV12);
    const bool is_semiplanar420 = (fmt == SDL_PIXELFORMAT_NV12 || fmt == SDL_PIXELFORMAT_NV21);
    const bool is_packed422 = (fmt == SDL_PIXELFORMAT_YUY2 || fmt == SDL_PIXELFORMAT_UYVY || fmt == SDL_PIXELFORMAT_YVYU);
    const bool is_i444 = (fmt == SDL_PIXELFORMAT_I444);
    if (!is_planar420 && !is_semiplanar420 && !is_packed422 && !is_i444) {
        return false;
    }

    // Convert a 2x2 solid RGB block on the stack using SDL's exact YUV conversion matrix
    const Uint32 rgb_px = ((Uint32)a8 << 24) | ((Uint32)r8 << 16) | ((Uint32)g8 << 8) | (Uint32)b8;
    const Uint32 rgb_block[4] = { rgb_px, rgb_px, rgb_px, rgb_px };
    Uint8 sample[16];
    SDL_zeroa(sample);
    const int sample_pitch = is_packed422 ? 4 : 2;
    const SDL_Colorspace yuv_cs = SDL_ResolveSurfaceYUVColorspace(surface);

    if (!SDL_ConvertPixelsAndColorspace(2, 2, SDL_PIXELFORMAT_ARGB8888, SDL_COLORSPACE_SRGB, 0, rgb_block, 8, fmt, yuv_cs, surface->props, sample, sample_pitch)) {
        return false;
    }

    const int w = surface->w;
    const int h = surface->h;
    const int pitch = surface->pitch;
    Uint8 *dst = (Uint8 *)surface->pixels;

    if (is_packed422) {
        Uint32 packed4;
        SDL_memcpy(&packed4, sample, 4u);
        const size_t pairs = ((size_t)w + 1u) / 2u;
        if (pairs * 4u == (size_t)pitch) {
            SDL_memset4(dst, packed4, pairs * (size_t)h);
        } else {
            for (int y = 0; y < h; ++y) {
                SDL_memset4(dst + (size_t)y * (size_t)pitch, packed4, pairs);
            }
        }
        return true;
    }

    // Planar / semi-planar 8-bit YUV: fill Y plane, then U/V plane(s)
    const Uint8 y_val = sample[0];
    if ((size_t)w == (size_t)pitch) {
        SDL_memset(dst, y_val, (size_t)w * (size_t)h);
    } else {
        for (int y = 0; y < h; ++y) {
            SDL_memset(dst + (size_t)y * (size_t)pitch, y_val, (size_t)w);
        }
    }

    if (is_i444) {
        const Uint8 u_val = sample[4];
        const Uint8 v_val = sample[8];
        Uint8 *u_dst = dst + (size_t)h * (size_t)pitch;
        Uint8 *v_dst = u_dst + (size_t)h * (size_t)pitch;
        if ((size_t)w == (size_t)pitch) {
            SDL_memset(u_dst, u_val, (size_t)w * (size_t)h);
            SDL_memset(v_dst, v_val, (size_t)w * (size_t)h);
        } else {
            for (int y = 0; y < h; ++y) {
                SDL_memset(u_dst + (size_t)y * (size_t)pitch, u_val, (size_t)w);
                SDL_memset(v_dst + (size_t)y * (size_t)pitch, v_val, (size_t)w);
            }
        }
        return true;
    }

    const size_t uv_h = ((size_t)h + 1u) / 2u;
    if (is_planar420) {
        const Uint8 p1_val = sample[4];
        const Uint8 p2_val = sample[5];
        const size_t uv_w = ((size_t)w + 1u) / 2u;
        const size_t uv_pitch = ((size_t)pitch + 1u) / 2u;
        Uint8 *p1_dst = dst + (size_t)h * (size_t)pitch;
        Uint8 *p2_dst = p1_dst + uv_h * uv_pitch;
        if (uv_w == uv_pitch) {
            SDL_memset(p1_dst, p1_val, uv_w * uv_h);
            SDL_memset(p2_dst, p2_val, uv_w * uv_h);
        } else {
            for (size_t y = 0; y < uv_h; ++y) {
                SDL_memset(p1_dst + y * uv_pitch, p1_val, uv_w);
                SDL_memset(p2_dst + y * uv_pitch, p2_val, uv_w);
            }
        }
        return true;
    }

    // NV12 / NV21 interleaved UV plane
    Uint16 uv16;
    SDL_memcpy(&uv16, sample + 4, 2u);
    const size_t uv_pairs = ((size_t)w + 1u) / 2u;
    const size_t uv_pitch = (((size_t)pitch + 1u) / 2u) * 2u;
    Uint8 *uv_dst = dst + (size_t)h * (size_t)pitch;
    if (uv_pairs * 2u == uv_pitch) {
        SDL_memset2(uv_dst, uv16, uv_pairs * uv_h);
    } else {
        for (size_t y = 0; y < uv_h; ++y) {
            SDL_memset2(uv_dst + y * uv_pitch, uv16, uv_pairs);
        }
    }
    return true;
}

static bool SDL_ClearWideSurface(SDL_Surface *surface, float r, float g, float b, float a)
{
    // A 192-byte block holds whole pixels for every wide format (2, 4, 6, 8, 12 or 16 bytes).
    SDL_ALIGNED(16)
    Uint8 pattern[192];
    const float rgba[4] = { r, g, b, a };
    const size_t bpp = SDL_BYTESPERPIXEL(surface->format);
    size_t row_bytes = (size_t)surface->w * bpp;
    size_t rows = (size_t)surface->h;

    if (!bpp || bpp > sizeof(rgba) || sizeof(pattern) % bpp != 0) {
        return SDL_Unsupported();
    }
    if (surface->format == SDL_PIXELFORMAT_RGBA128_FLOAT) {
        SDL_memcpy(pattern, rgba, sizeof(rgba));
    } else if (!SDL_ConvertPixelsAndColorspace(1, 1, SDL_PIXELFORMAT_RGBA128_FLOAT, surface->colorspace, 0, rgba, sizeof(rgba),
                                               surface->format, surface->colorspace, surface->props, pattern, (int)bpp)) {
        return false;
    }

    if (row_bytes == (size_t)surface->pitch) {
        row_bytes *= rows;
        rows = 1;
    }

    // Double the initialized prefix until we have a full block or a whole short row.
    const size_t block_bytes = SDL_min(row_bytes, sizeof(pattern));
    for (size_t filled = bpp; filled < block_bytes; filled *= 2) {
        SDL_memcpy(pattern + filled, pattern, SDL_min(filled, block_bytes - filled));
    }
    for (size_t y = 0; y < rows; ++y) {
        Uint8 *dst = (Uint8 *)surface->pixels + y * (size_t)surface->pitch;
        size_t remaining = row_bytes;
        while (remaining >= sizeof(pattern)) {
            SDL_memcpy(dst, pattern, sizeof(pattern));
            dst += sizeof(pattern);
            remaining -= sizeof(pattern);
        }
        if (remaining) {
            SDL_memcpy(dst, pattern, remaining);
        }
    }
    return true;
}

bool SDL_ClearSurface(SDL_Surface *surface, float r, float g, float b, float a)
{
    bool must_lock;
    bool result = false;

    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (surface->w <= 0 || surface->h <= 0 || (!surface->pixels && !(surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL))) {
        return true;
    }

    // An RLE-encoded surface gets its pixels back when locked.
    must_lock = SDL_MUSTLOCK(surface);
    if (must_lock && !SDL_LockSurfacePixels(surface)) {
        return false;
    }

    if (!SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
        !SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format)) {
        Uint32 color;

        color = SDL_MapSurfaceRGBA(surface,
                    SDL_ClampFloat01ToU8(r),
                    SDL_ClampFloat01ToU8(g),
                    SDL_ClampFloat01ToU8(b),
                    SDL_ClampFloat01ToU8(a));
        if (SDL_BITSPERPIXEL(surface->format) < 8) {
            result = SDL_ClearBitmapSurface(surface, color);
        } else {
            const SDL_Rect clip_rect = surface->clip_rect;
            SDL_SetSurfaceClipRect(surface, NULL);
            result = SDL_FillSurfaceRect(surface, NULL, color);
            surface->clip_rect = clip_rect;
        }
    } else if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        const Uint8 r8 = SDL_ClampFloat01ToU8(r);
        const Uint8 g8 = SDL_ClampFloat01ToU8(g);
        const Uint8 b8 = SDL_ClampFloat01ToU8(b);
        const Uint8 a8 = SDL_ClampFloat01ToU8(a);
        if (SDL_ClearYUVSurfaceFast(surface, r8, g8, b8, a8)) {
            result = true;
        } else {
            // Fallback for high-bit-depth / uncommon FOURCC formats
            SDL_Surface *tmp = SDL_CreateSurfaceUninitialized(surface->w, surface->h, SDL_PIXELFORMAT_ARGB8888);
            if (!tmp) {
                goto done;
            }
            if (SDL_ClearSurface(tmp, r, g, b, a)) {
                result = SDL_ConvertPixelsAndColorspace(surface->w, surface->h, tmp->format, tmp->colorspace, tmp->props, tmp->pixels, tmp->pitch, surface->format, surface->colorspace, surface->props, surface->pixels, surface->pitch);
            }
            SDL_DestroySurface(tmp);
        }
    } else {
        result = SDL_ClearWideSurface(surface, r, g, b, a);
    }

done:
    if (must_lock) {
        SDL_UnlockSurface(surface);
    }
    return result;
}

Uint32 SDL_MapSurfaceRGB(SDL_Surface *surface, Uint8 r, Uint8 g, Uint8 b)
{
    return SDL_MapSurfaceRGBA(surface, r, g, b, SDL_ALPHA_OPAQUE);
}

Uint32 SDL_MapSurfaceRGBA(SDL_Surface *surface, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    CHECK_PARAM(!SDL_SurfaceValid(surface)) {
        SDL_InvalidParamError("surface");
        return 0;
    }
    return SDL_MapRGBA(surface->fmt, surface->palette, r, g, b, a);
}

static bool SDL_SurfaceHasPixels(SDL_Surface *surface)
{
    if (!surface->pixels && SDL_MUSTLOCK(surface)) {
        // The pixels of an RLE encoded surface are restored when it's locked
        if (SDL_LockSurface(surface)) {
            SDL_UnlockSurface(surface);
        }
    }
    return (surface->pixels != NULL);
}

static bool SDL_ReadYUVSurfacePixelFast(SDL_Surface *surface, int x, int y, Uint8 *r, Uint8 *g, Uint8 *b, Uint8 *a)
{
    const SDL_PixelFormat fmt = surface->format;
    const Uint8 *base = (const Uint8 *)surface->pixels;
    const size_t pitch = (size_t)surface->pitch;
    const size_t h = (size_t)surface->h;
    const SDL_Colorspace yuv_cs = SDL_ResolveSurfaceYUVColorspace(surface);

    if (fmt == SDL_PIXELFORMAT_YUY2 || fmt == SDL_PIXELFORMAT_UYVY || fmt == SDL_PIXELFORMAT_YVYU) {
        const size_t pair_x = (size_t)(x & ~1);
        Uint8 mini[4];
        SDL_memcpy(mini, base + (size_t)y * pitch + pair_x * 2u, 4u);
        Uint8 rgba[8];
        if (!SDL_ConvertPixelsAndColorspace(2, 1, fmt, yuv_cs, surface->props, mini, 4, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, 8)) {
            return false;
        }
        const int idx = (x & 1) * 4;
        *r = rgba[idx + 0];
        *g = rgba[idx + 1];
        *b = rgba[idx + 2];
        *a = rgba[idx + 3];
        return true;
    }

    if (fmt == SDL_PIXELFORMAT_IYUV || fmt == SDL_PIXELFORMAT_YV12) {
        const size_t uv_pitch = (pitch + 1u) / 2u;
        const size_t uv_h = (h + 1u) / 2u;
        const Uint8 *p1 = base + h * pitch;
        const Uint8 *p2 = p1 + uv_h * uv_pitch;
        Uint8 mini[3];
        mini[0] = base[(size_t)y * pitch + (size_t)x];
        mini[1] = p1[(size_t)(y >> 1) * uv_pitch + (size_t)(x >> 1)];
        mini[2] = p2[(size_t)(y >> 1) * uv_pitch + (size_t)(x >> 1)];
        Uint8 rgba[4];
        if (!SDL_ConvertPixelsAndColorspace(1, 1, fmt, yuv_cs, surface->props, mini, 1, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, 4)) {
            return false;
        }
        *r = rgba[0];
        *g = rgba[1];
        *b = rgba[2];
        *a = rgba[3];
        return true;
    }

    if (fmt == SDL_PIXELFORMAT_NV12 || fmt == SDL_PIXELFORMAT_NV21) {
        const size_t uv_pitch = ((pitch + 1u) / 2u) * 2u;
        const Uint8 *uv = base + h * pitch + (size_t)(y >> 1) * uv_pitch + (size_t)(x & ~1);
        Uint8 mini[4];
        mini[0] = base[(size_t)y * pitch + (size_t)x];
        mini[1] = mini[0];
        mini[2] = uv[0];
        mini[3] = uv[1];
        Uint8 rgba[4];
        if (!SDL_ConvertPixelsAndColorspace(1, 1, fmt, yuv_cs, surface->props, mini, 2, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, 4)) {
            return false;
        }
        *r = rgba[0];
        *g = rgba[1];
        *b = rgba[2];
        *a = rgba[3];
        return true;
    }

    if (fmt == SDL_PIXELFORMAT_I444) {
        const Uint8 *u_plane = base + h * pitch;
        const Uint8 *v_plane = u_plane + h * pitch;
        Uint8 mini[3];
        mini[0] = base[(size_t)y * pitch + (size_t)x];
        mini[1] = u_plane[(size_t)y * pitch + (size_t)x];
        mini[2] = v_plane[(size_t)y * pitch + (size_t)x];
        Uint8 rgba[4];
        if (!SDL_ConvertPixelsAndColorspace(1, 1, fmt, yuv_cs, surface->props, mini, 1, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, 4)) {
            return false;
        }
        *r = rgba[0];
        *g = rgba[1];
        *b = rgba[2];
        *a = rgba[3];
        return true;
    }

    return false;
}

// This function Copyright 2023 Collabora Ltd., contributed to SDL under the ZLib license
bool SDL_ReadSurfacePixel(SDL_Surface *surface, int x, int y, Uint8 *r, Uint8 *g, Uint8 *b, Uint8 *a)
{
    Uint32 pixel = 0;
    Uint32 mask = 0xffffffff;
    Uint32 shift = 0;
    size_t bytes_per_pixel;
    Uint8 unused;
    const Uint8 *p;
    bool result = false;

    if (r) {
        *r = 0;
    } else {
        r = &unused;
    }

    if (g) {
        *g = 0;
    } else {
        g = &unused;
    }

    if (b) {
        *b = 0;
    } else {
        b = &unused;
    }

    if (a) {
        *a = 0;
    } else {
        a = &unused;
    }

    CHECK_PARAM(!SDL_SurfaceValid(surface) || !surface->format) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(x < 0 || x >= surface->w) {
        return SDL_InvalidParamError("x");
    }

    CHECK_PARAM(y < 0 || y >= surface->h) {
        return SDL_InvalidParamError("y");
    }

    CHECK_PARAM(!SDL_SurfaceHasPixels(surface)) {
        return SDL_InvalidParamError("surface");
    }

    bytes_per_pixel = SDL_BYTESPERPIXEL(surface->format);

    if (SDL_MUSTLOCK(surface)) {
        if (!SDL_LockSurface(surface)) {
            return false;
        }
    }

    if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        if (SDL_ReadYUVSurfacePixelFast(surface, x, y, r, g, b, a)) {
            result = true;
        } else {
            SDL_Surface *converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
            if (converted) {
                result = SDL_ReadSurfacePixel(converted, x, y, r, g, b, a);
                SDL_DestroySurface(converted);
            }
        }
        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
        return result;
    }

    if (bytes_per_pixel == 0) {
        switch (surface->format) {
        case SDL_PIXELFORMAT_INDEX4MSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 2u;
            shift = 4 * (1 - (x & 0x1));
            mask = 0xf << shift;
            bytes_per_pixel = 1;
            break;
        case SDL_PIXELFORMAT_INDEX4LSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 2u;
            shift = 4 * (x & 0x1);
            mask = 0xf << shift;
            bytes_per_pixel = 1;
            break;
        case SDL_PIXELFORMAT_INDEX2MSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 4u;
            shift = 2 * (3 - (x & 0x3));
            mask = 0x3 << shift;
            bytes_per_pixel = 1;
            break;
        case SDL_PIXELFORMAT_INDEX2LSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 4u;
            shift = 2 * (x & 0x3);
            mask = 0x3 << shift;
            bytes_per_pixel = 1;
            break;
        case SDL_PIXELFORMAT_INDEX1MSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 8u;
            shift = 7 - (x & 0x7);
            mask = 0x1 << shift;
            bytes_per_pixel = 1;
            break;
        case SDL_PIXELFORMAT_INDEX1LSB:
            p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x / 8u;
            shift = x & 0x7;
            mask = 0x1 << shift;
            bytes_per_pixel = 1;
            break;
        default:
            if (SDL_MUSTLOCK(surface)) {
                SDL_UnlockSurface(surface);
            }
            return SDL_SetError("Unsupported format with 0 bpp");
        }
    } else {
        p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x * bytes_per_pixel;
    }

    if (bytes_per_pixel > 0 && bytes_per_pixel <= sizeof(pixel) &&
        !SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) &&
        (SDL_COLORSPACEPRIMARIES(surface->colorspace) == SDL_COLOR_PRIMARIES_BT709 || SDL_ISPIXELFORMAT_INDEXED(surface->format))) {
        /* Fill the appropriate number of least-significant bytes of pixel,
         * leaving the most-significant bytes set to zero */
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        SDL_memcpy(((Uint8 *)&pixel) + (sizeof(pixel) - bytes_per_pixel), p, bytes_per_pixel);
#else
        SDL_memcpy(&pixel, p, bytes_per_pixel);
#endif
        pixel = (pixel & mask) >> shift;
        SDL_GetRGBA(pixel, surface->fmt, surface->palette, r, g, b, a);
        result = true;
    } else {
        // This is really slow, but it gets the job done
        Uint8 rgba[4];

        if (SDL_ConvertPixelsAndColorspace(1, 1, surface->format, surface->colorspace, surface->props, p, surface->pitch, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, sizeof(rgba))) {
            *r = rgba[0];
            *g = rgba[1];
            *b = rgba[2];
            *a = rgba[3];
            result = true;
        }
    }

    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    return result;
}

bool SDL_ReadSurfacePixelFloat(SDL_Surface *surface, int x, int y, float *r, float *g, float *b, float *a)
{
    float unused;
    bool result = false;

    if (r) {
        *r = 0.0f;
    } else {
        r = &unused;
    }

    if (g) {
        *g = 0.0f;
    } else {
        g = &unused;
    }

    if (b) {
        *b = 0.0f;
    } else {
        b = &unused;
    }

    if (a) {
        *a = 0.0f;
    } else {
        a = &unused;
    }

    CHECK_PARAM(!SDL_SurfaceValid(surface) || !surface->format) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(x < 0 || x >= surface->w) {
        return SDL_InvalidParamError("x");
    }

    CHECK_PARAM(y < 0 || y >= surface->h) {
        return SDL_InvalidParamError("y");
    }

    CHECK_PARAM(!SDL_SurfaceHasPixels(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (!SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) &&
        !SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
        (SDL_COLORSPACEPRIMARIES(surface->colorspace) == SDL_COLOR_PRIMARIES_BT709 || SDL_ISPIXELFORMAT_INDEXED(surface->format))) {
        Uint8 r8, g8, b8, a8;

        if (SDL_ReadSurfacePixel(surface, x, y, &r8, &g8, &b8, &a8)) {
            *r = (float)r8 / 255.0f;
            *g = (float)g8 / 255.0f;
            *b = (float)b8 / 255.0f;
            *a = (float)a8 / 255.0f;
            result = true;
        }
    } else if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        Uint8 r8, g8, b8, a8;
        if (SDL_ReadYUVSurfacePixelFast(surface, x, y, &r8, &g8, &b8, &a8)) {
            *r = (float)r8 / 255.0f;
            *g = (float)g8 / 255.0f;
            *b = (float)b8 / 255.0f;
            *a = (float)a8 / 255.0f;
            result = true;
        } else {
            SDL_Surface *converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ARGB8888);
            if (converted) {
                result = SDL_ReadSurfacePixelFloat(converted, x, y, r, g, b, a);
                SDL_DestroySurface(converted);
            }
        }
    } else {
        // This is really slow, but it gets the job done
        float rgba[4];
        Uint8 *p;

        if (SDL_MUSTLOCK(surface)) {
            if (!SDL_LockSurface(surface)) {
                return false;
            }
        }

        p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x * (size_t)SDL_BYTESPERPIXEL(surface->format);

        if (surface->format == SDL_PIXELFORMAT_RGBA128_FLOAT) {
            SDL_memcpy(rgba, p, sizeof(rgba));
            result = true;
        } else {
            SDL_Colorspace src_colorspace = surface->colorspace;
            SDL_Colorspace dst_colorspace = (src_colorspace == SDL_COLORSPACE_SRGB_LINEAR ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB);

            if (SDL_ConvertPixelsAndColorspace(1, 1, surface->format, src_colorspace, surface->props, p, surface->pitch, SDL_PIXELFORMAT_RGBA128_FLOAT, dst_colorspace, 0, rgba, sizeof(rgba))) {
                result = true;
            }
        }

        if (result) {
            *r = rgba[0];
            *g = rgba[1];
            *b = rgba[2];
            *a = rgba[3];
        }

        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
    }
    return result;
}

bool SDL_WriteSurfacePixel(SDL_Surface *surface, int x, int y, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    Uint32 pixel = 0;
    size_t bytes_per_pixel;
    Uint8 *p;
    bool result = false;

    CHECK_PARAM(!SDL_SurfaceValid(surface) || !surface->format) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(x < 0 || x >= surface->w) {
        return SDL_InvalidParamError("x");
    }

    CHECK_PARAM(y < 0 || y >= surface->h) {
        return SDL_InvalidParamError("y");
    }

    CHECK_PARAM(!SDL_SurfaceHasPixels(surface)) {
        return SDL_InvalidParamError("surface");
    }

    bytes_per_pixel = SDL_BYTESPERPIXEL(surface->format);

    if (SDL_MUSTLOCK(surface)) {
        if (!SDL_LockSurface(surface)) {
            return false;
        }
    }

    p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x * bytes_per_pixel;

    if (bytes_per_pixel == 0 && !SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        // Change only the bits of this pixel, the byte has other ones as well
        const int bits = SDL_BITSPERPIXEL(surface->format);
        if (bits != 1 && bits != 2 && bits != 4) {
            if (SDL_MUSTLOCK(surface)) {
                SDL_UnlockSurface(surface);
            }
            return SDL_SetError("Unsupported format with %d bpp", bits);
        }
        const int pixels_per_byte = 8 / bits;
        int shift = (x % pixels_per_byte) * bits;
        if (SDL_PIXELORDER(surface->format) == SDL_BITMAPORDER_1234) {
            shift = 8 - bits - shift;
        }
        const Uint8 mask = (Uint8)(((1 << bits) - 1) << shift);

        p += x / pixels_per_byte;
        pixel = SDL_MapRGBA(surface->fmt, surface->palette, r, g, b, a);
        *p = (Uint8)((*p & ~mask) | ((pixel << shift) & mask));
        result = true;
    } else if (bytes_per_pixel <= sizeof(pixel) && !SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
               !SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) &&
               (SDL_COLORSPACEPRIMARIES(surface->colorspace) == SDL_COLOR_PRIMARIES_BT709 || SDL_ISPIXELFORMAT_INDEXED(surface->format))) {
        pixel = SDL_MapRGBA(surface->fmt, surface->palette, r, g, b, a);
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        SDL_memcpy(p, ((Uint8 *)&pixel) + (sizeof(pixel) - bytes_per_pixel), bytes_per_pixel);
#else
        SDL_memcpy(p, &pixel, bytes_per_pixel);
#endif
        result = true;
    } else if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        result = SDL_Unsupported();
    } else {
        // This is really slow, but it gets the job done
        Uint8 rgba[4];

        rgba[0] = r;
        rgba[1] = g;
        rgba[2] = b;
        rgba[3] = a;
        result = SDL_ConvertPixelsAndColorspace(1, 1, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0, rgba, sizeof(rgba), surface->format, surface->colorspace, surface->props, p, surface->pitch);
    }

    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    return result;
}

bool SDL_WriteSurfacePixelFloat(SDL_Surface *surface, int x, int y, float r, float g, float b, float a)
{
    bool result = false;

    CHECK_PARAM(!SDL_SurfaceValid(surface) || !surface->format) {
        return SDL_InvalidParamError("surface");
    }

    CHECK_PARAM(x < 0 || x >= surface->w) {
        return SDL_InvalidParamError("x");
    }

    CHECK_PARAM(y < 0 || y >= surface->h) {
        return SDL_InvalidParamError("y");
    }

    CHECK_PARAM(!SDL_SurfaceHasPixels(surface)) {
        return SDL_InvalidParamError("surface");
    }

    if (!SDL_ISPIXELFORMAT_ARRAY_WIDE(surface->format) && !SDL_ISPIXELFORMAT_FOURCC(surface->format) &&
        (SDL_COLORSPACEPRIMARIES(surface->colorspace) == SDL_COLOR_PRIMARIES_BT709 || SDL_ISPIXELFORMAT_INDEXED(surface->format))) {
        Uint8 r8, g8, b8, a8;

        r8 = SDL_ClampFloat01ToU8(r);
        g8 = SDL_ClampFloat01ToU8(g);
        b8 = SDL_ClampFloat01ToU8(b);
        a8 = SDL_ClampFloat01ToU8(a);
        if (SDL_WriteSurfacePixel(surface, x, y, r8, g8, b8, a8)) {
            result = true;
        }
    } else if (SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
        result = SDL_Unsupported();
    } else {
        // This is really slow, but it gets the job done
        float rgba[4];
        Uint8 *p;

        if (SDL_MUSTLOCK(surface)) {
            if (!SDL_LockSurface(surface)) {
                return false;
            }
        }

        p = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch + (size_t)x * (size_t)SDL_BYTESPERPIXEL(surface->format);

        rgba[0] = r;
        rgba[1] = g;
        rgba[2] = b;
        rgba[3] = a;

        if (surface->format == SDL_PIXELFORMAT_RGBA128_FLOAT) {
            SDL_memcpy(p, rgba, sizeof(rgba));
            result = true;
        } else {
            SDL_Colorspace dst_colorspace = surface->colorspace;
            SDL_Colorspace src_colorspace = (dst_colorspace == SDL_COLORSPACE_SRGB_LINEAR ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB);

            result = SDL_ConvertPixelsAndColorspace(1, 1, SDL_PIXELFORMAT_RGBA128_FLOAT, src_colorspace, 0, rgba, sizeof(rgba), surface->format, dst_colorspace, surface->props, p, surface->pitch);
        }

        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
    }
    return result;
}

/*
 * Free a surface created by the above function.
 */
void SDL_DestroySurface(SDL_Surface *surface)
{
    if (!SDL_SurfaceValid(surface)) {
        return;
    }
    if (surface->internal_flags & SDL_INTERNAL_SURFACE_DONTFREE) {
        return;
    }
    if (SDL_AddAtomicInt((SDL_AtomicInt *)&surface->refcount, -1) > 1) {
        return;
    }

    SDL_RemoveSurfaceAlternateImages(surface);

    SDL_DestroyProperties(surface->props);

    SDL_InvalidateMap(&surface->map);

    while (surface->locked > 0) {
        SDL_UnlockSurface(surface);
    }
#ifdef SDL_HAVE_RLE
    if (surface->internal_flags & SDL_INTERNAL_SURFACE_RLEACCEL) {
        SDL_UnRLESurface(surface);
    }
#endif
    SDL_SetSurfacePalette(surface, NULL);

    if (surface->flags & SDL_SURFACE_PREALLOCATED) {
        // Don't free
    } else if (surface->flags & SDL_SURFACE_SIMD_ALIGNED) {
        // Free aligned
        SDL_aligned_free(surface->pixels);
    } else {
        // Normal
        SDL_free(surface->pixels);
    }

    if (surface->budget_bytes > 0) {
        SDL_ReleaseSubsystemMemory(SDL_MEM_SUBSYSTEM_SURFACE, (Uint64)surface->budget_bytes);
        surface->budget_bytes = 0;
    }

    surface->reserved = NULL;

    if (!(surface->internal_flags & SDL_INTERNAL_SURFACE_STACK)) {
        SDL_free(surface);
    }
}

SDL_Surface *SDL_LoadSurface_IO(SDL_IOStream *src, bool closeio)
{
    CHECK_PARAM(!src) {
        SDL_InvalidParamError("src");
        return NULL;
    }

    if (SDL_IsBMP(src)) {
        return SDL_LoadBMP_IO(src, closeio);
    } else if (SDL_IsPNG(src)) {
        return SDL_LoadPNG_IO(src, closeio);
    } else if (SDL_IsJPG(src)) {
        return SDL_LoadJPG_IO(src, closeio);
    } else {
        if (closeio) {
            SDL_CloseIO(src);
        }
        SDL_SetError("Unsupported image format");
        return NULL;
    }
}

SDL_Surface *SDL_LoadSurface(const char *file)
{
    SDL_IOStream *stream = SDL_IOFromFile(file, "rb");
    if (!stream) {
        return NULL;
    }

    return SDL_LoadSurface_IO(stream, true);
}
