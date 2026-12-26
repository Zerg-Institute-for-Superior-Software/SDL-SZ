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

#include "../SDL_sysrender.h"
#include "SDL_render_sw_c.h"

#include "SDL_draw.h"
#include "SDL_blendfillrect.h"
#include "SDL_blendline.h"
#include "SDL_blendpoint.h"
#include "SDL_drawline.h"
#include "SDL_drawpoint.h"
#include "SDL_triangle.h"
#include "../../video/SDL_pixels_c.h"
#include "../../video/SDL_rotate.h"
#include "../../video/SDL_sysvideo.h"

// SDL surface based renderer implementation

typedef struct
{
    const SDL_Rect *viewport;
    const SDL_Rect *cliprect;
    bool surface_cliprect_dirty;
    SDL_Color color;
} SW_DrawStateCache;

typedef struct
{
    SDL_Surface *surface;
    SDL_Surface *window;
    SDL_Surface *output; // The surface that we're holding a reference to
    bool output_is_window_surface;
} SW_RenderData;

static bool SW_IsWindowSurface(SDL_Surface *surface)
{
    // Windows set this flag on their surface, and clear it when they replace or destroy the surface
    return surface && (surface->internal_flags & SDL_INTERNAL_SURFACE_DONTFREE);
}

static void SW_ReleaseOutputSurface(SDL_Surface *surface)
{
    if (SW_IsWindowSurface(surface)) {
        // SDL_DestroySurface() ignores surfaces that are still used by their window
        --surface->refcount;
    } else {
        SDL_DestroySurface(surface);
    }
}

static void SW_SetOutputSurface(SDL_Renderer *renderer, SW_RenderData *data, SDL_Surface *surface)
{
    SDL_Surface *previous = data->output;

    // The surface has to stay alive for as long as we're drawing to it
    if (surface) {
        ++surface->refcount;
    }
    data->output = surface;
    data->output_is_window_surface = SW_IsWindowSurface(surface);
    data->window = surface;
    if (!renderer->target) {
        data->surface = surface;
    }

    SW_ReleaseOutputSurface(previous);
}

static SDL_Surface *SW_ActivateRenderer(SDL_Renderer *renderer)
{
    SW_RenderData *data = (SW_RenderData *)renderer->internal;
    SDL_Window *window = renderer->window;

    if (renderer->target) {
        // We're drawing to a texture, so it doesn't matter whether the window surface is valid
        return data->surface;
    }

    if (window) {
        // The old window surface is gone even if there isn't a new one
        data->window = SDL_GetWindowSurface(window);
    } else if (data->output_is_window_surface && !SW_IsWindowSurface(data->output)) {
        // The pixels are gone, only our reference keeps the surface itself alive
        SDL_SetError("Window surface is invalid, please call SDL_GetWindowSurface() to get a new surface");
        return NULL;
    }
    data->surface = data->window;
    return data->surface;
}

static void SW_WindowEvent(SDL_Renderer *renderer, const SDL_WindowEvent *event)
{
    SW_RenderData *data = (SW_RenderData *)renderer->internal;

    if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        if (!renderer->target) {
            data->surface = NULL;
        }
        data->window = NULL;
    }
}

static bool SW_GetOutputSize(SDL_Renderer *renderer, int *w, int *h)
{
    SW_RenderData *data = (SW_RenderData *)renderer->internal;
    SDL_Window *window = renderer->window;
    SDL_Surface *surface = data->window;

    if (window) {
        // The window surface can go away at any time, and it still has the old size while we handle a resize event
        surface = (data->window && window->surface_valid) ? window->surface : NULL;
    }

    if (surface) {
        if (w) {
            *w = surface->w;
        }
        if (h) {
            *h = surface->h;
        }
        return true;
    }

    if (window) {
        SDL_GetWindowSizeInPixels(window, w, h);
        return true;
    }

    return SDL_SetError("Software renderer doesn't have an output surface");
}

static bool SW_CreatePalette(SDL_Renderer *renderer, SDL_TexturePalette *palette)
{
    SDL_Palette *surface_palette = SDL_CreatePalette(256);
    if (!surface_palette) {
        return false;
    }
    palette->internal = surface_palette;
    return true;
}

static bool SW_UpdatePalette(SDL_Renderer *renderer, SDL_TexturePalette *palette, int ncolors, SDL_Color *colors)
{
    SDL_Palette *surface_palette = (SDL_Palette *)palette->internal;
    return SDL_SetPaletteColors(surface_palette, colors, 0, ncolors);
}

static void SW_DestroyPalette(SDL_Renderer *renderer, SDL_TexturePalette *palette)
{
    SDL_Palette *surface_palette = (SDL_Palette *)palette->internal;
    SDL_DestroyPalette(surface_palette);
}

static bool SW_ChangeTexturePalette(SDL_Renderer *renderer, SDL_Texture *texture)
{
    SDL_Surface *surface = (SDL_Surface *)texture->internal;
    SDL_Palette *surface_palette = NULL;
    if (texture->palette) {
        surface_palette = (SDL_Palette *)texture->palette->internal;
    }
    return SDL_SetSurfacePalette(surface, surface_palette);
}

static bool SW_CreateTexture(SDL_Renderer *renderer, SDL_Texture *texture, SDL_PropertiesID create_props)
{
    SDL_Surface *surface = SDL_CreateSurfaceUninitialized(texture->w, texture->h, texture->format);
    if (!surface) {
        return SDL_SetError("Can't create surface");
    }
    texture->internal = surface;

    // 10-bit surfaces are HDR10 by default, but everything that isn't HDR10 is drawn as sRGB
    if (SDL_COLORSPACETRANSFER(texture->colorspace) != SDL_TRANSFER_CHARACTERISTICS_PQ) {
        SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
    }

    Uint8 r = (Uint8)SDL_roundf(SDL_clamp(texture->color.r, 0.0f, 1.0f) * 255.0f);
    Uint8 g = (Uint8)SDL_roundf(SDL_clamp(texture->color.g, 0.0f, 1.0f) * 255.0f);
    Uint8 b = (Uint8)SDL_roundf(SDL_clamp(texture->color.b, 0.0f, 1.0f) * 255.0f);
    Uint8 a = (Uint8)SDL_roundf(SDL_clamp(texture->color.a, 0.0f, 1.0f) * 255.0f);
    SDL_SetSurfaceColorMod(surface, r, g, b);
    SDL_SetSurfaceAlphaMod(surface, a);
    SDL_SetSurfaceBlendMode(surface, texture->blendMode);

    if (SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
        surface->palette = SDL_CreatePalette((1 << SDL_BITSPERPIXEL(surface->format)));
        if (!surface->palette) {
            return SDL_SetError("Can't create palette");
        }
    }

    if (texture->access == SDL_TEXTUREACCESS_STATIC) {
        SDL_SetSurfaceRLE(surface, true);
    }

    return true;
}

static bool SW_UpdateTexture(SDL_Renderer *renderer, SDL_Texture *texture,
                            const SDL_Rect *rect, const void *pixels, int pitch)
{
    SDL_Surface *surface = (SDL_Surface *)texture->internal;
    Uint8 *src, *dst;
    int row;
    size_t length;

    if (SDL_MUSTLOCK(surface)) {
        if (!SDL_LockSurface(surface)) {
            return false;
        }
    }
    src = (Uint8 *)pixels;
    dst = (Uint8 *)surface->pixels +
          rect->y * surface->pitch +
          rect->x * surface->fmt->bytes_per_pixel;
    length = (size_t)rect->w * surface->fmt->bytes_per_pixel;
    for (row = 0; row < rect->h; ++row) {
        SDL_memcpy(dst, src, length);
        src += pitch;
        dst += surface->pitch;
    }
    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    return true;
}

static bool SW_LockTexture(SDL_Renderer *renderer, SDL_Texture *texture,
                          const SDL_Rect *rect, void **pixels, int *pitch)
{
    SDL_Surface *surface = (SDL_Surface *)texture->internal;

    *pixels =
        (void *)((Uint8 *)surface->pixels + rect->y * surface->pitch +
                 rect->x * surface->fmt->bytes_per_pixel);
    *pitch = surface->pitch;
    return true;
}

static void SW_UnlockTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
}

static bool SW_SetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture)
{
    SW_RenderData *data = (SW_RenderData *)renderer->internal;

    if (texture) {
        data->surface = (SDL_Surface *)texture->internal;
    } else {
        data->surface = data->window;
    }
    return true;
}

static bool SW_QueueNoOp(SDL_Renderer *renderer, SDL_RenderCommand *cmd)
{
    return true; // nothing to do in this backend.
}

static bool SW_QueueDrawPoints(SDL_Renderer *renderer, SDL_RenderCommand *cmd, const SDL_FPoint *points, int count)
{
    SDL_Point *verts = (SDL_Point *)SDL_AllocateRenderVertices(renderer, count * sizeof(SDL_Point), 0, &cmd->data.draw.first);
    int i;

    if (!verts) {
        return false;
    }

    cmd->data.draw.count = count;

    for (i = 0; i < count; i++, verts++, points++) {
        verts->x = (int)points->x;
        verts->y = (int)points->y;
    }

    return true;
}

// Convert a scaled position or size to pixels
static int GetPixels(float value)
{
    return (int)SDL_RemoveScaleError(value);
}

// Convert a range of pixels to integers, with edges that are far outside of any output but can still be added to the viewport
static void GetFillRange(float position, float size, int *pixel_position, int *pixel_size)
{
    const double limit = (double)(SDL_MAX_SINT32 / 2);
    const double first = SDL_trunc(SDL_RemoveScaleError(position));
    const double last = first + SDL_trunc(SDL_RemoveScaleError(size));
    const double start = SDL_min(first, last);
    const double end = SDL_max(first, last);

    *pixel_position = (int)SDL_clamp(start, -limit, limit);
    *pixel_size = (int)SDL_clamp(end, -limit, limit) - *pixel_position;
}

static bool SW_QueueFillRects(SDL_Renderer *renderer, SDL_RenderCommand *cmd, const SDL_FRect *rects, int count)
{
    SDL_Rect *verts = (SDL_Rect *)SDL_AllocateRenderVertices(renderer, count * sizeof(SDL_Rect), 0, &cmd->data.draw.first);
    int i;

    if (!verts) {
        return false;
    }

    cmd->data.draw.count = count;

    for (i = 0; i < count; i++, verts++, rects++) {
        GetFillRange(rects->x, rects->w, &verts->x, &verts->w);
        GetFillRange(rects->y, rects->h, &verts->y, &verts->h);
    }

    return true;
}

static bool SW_QueueCopy(SDL_Renderer *renderer, SDL_RenderCommand *cmd, SDL_Texture *texture,
                        const SDL_FRect *srcrect, const SDL_FRect *dstrect)
{
    SDL_Rect *verts = (SDL_Rect *)SDL_AllocateRenderVertices(renderer, 2 * sizeof(SDL_Rect), 0, &cmd->data.draw.first);

    if (!verts) {
        return false;
    }

    cmd->data.draw.count = 1;

    verts->x = (int)srcrect->x;
    verts->y = (int)srcrect->y;
    verts->w = (int)srcrect->w;
    verts->h = (int)srcrect->h;
    verts++;

    verts->x = GetPixels(dstrect->x);
    verts->y = GetPixels(dstrect->y);
    verts->w = GetPixels(dstrect->w);
    verts->h = GetPixels(dstrect->h);

    return true;
}

typedef struct CopyExData
{
    SDL_Rect srcrect;
    SDL_Rect dstrect;
    SDL_FPoint fraction; // The part of the position that's lost in dstrect, it can be whole pixels once it's scaled
    double angle;
    SDL_FPoint center;
    SDL_FlipMode flip;
    float scale_x;
    float scale_y;
    bool has_turned_rect;
    SDL_Rect turned_rect; // Where a flip or a right angle ends up on a scaled renderer, this is already scaled
} CopyExData;

typedef struct CopyExDataAlign
{
    char c;
    CopyExData d;
} CopyExDataAlign;

/* Flips and right angles on a scaled renderer don't need the detour over an image with the size of the unscaled
 * destination, which loses texels and fractions of the size: the turned image is a rectangle that can be scaled as
 * it is, like SW_QueueCopy() does it. */
static void SW_ScaleTurnedCopy(CopyExData *data, const SDL_FRect *dstrect)
{
    // This is calculated with doubles so that a side that doesn't move keeps its exact position
    const double center_x = (double)dstrect->x + data->center.x;
    const double center_y = (double)dstrect->y + data->center.y;
    int angle90 = (int)SDL_fmod(data->angle / 90.0, 4.0);
    SDL_FRect turned;
    int w, h;

    if (angle90 < 0) {
        angle90 += 4;
    }
    switch (angle90) {
    case 0:
        turned.x = dstrect->x;
        turned.y = dstrect->y;
        break;
    case 1:
        turned.x = (float)(center_x + data->center.y - dstrect->h);
        turned.y = (float)(center_y - data->center.x);
        break;
    case 2:
        turned.x = (float)(center_x + data->center.x - dstrect->w);
        turned.y = (float)(center_y + data->center.y - dstrect->h);
        break;
    default:
        turned.x = (float)(center_x - data->center.y);
        turned.y = (float)(center_y + data->center.x - dstrect->w);
        break;
    }
    turned.w = (angle90 & 1) ? dstrect->h : dstrect->w;
    turned.h = (angle90 & 1) ? dstrect->w : dstrect->h;

    data->has_turned_rect = true;
    data->turned_rect.x = GetPixels(turned.x * data->scale_x);
    data->turned_rect.y = GetPixels(turned.y * data->scale_y);
    data->turned_rect.w = GetPixels(turned.w * data->scale_x);
    data->turned_rect.h = GetPixels(turned.h * data->scale_y);

    // The image that gets turned doesn't have to be larger than the texture or the final size
    w = (angle90 & 1) ? data->turned_rect.h : data->turned_rect.w;
    h = (angle90 & 1) ? data->turned_rect.w : data->turned_rect.h;
    data->dstrect.w = SDL_min(w, SDL_max(data->srcrect.w, 1));
    data->dstrect.h = SDL_min(h, SDL_max(data->srcrect.h, 1));
}

/* Scaling the coordinates and rotating at the final size keeps all texels, but a scale that isn't uniform also changes
 * the shape of the rotated texture, so it has to be applied after the rotation. A difference that moves no corner by a
 * pixel doesn't matter, the scale of a logical presentation is often rounded like that. */
static bool SW_CanScaleBeforeRotation(const SDL_FRect *dstrect, const SDL_FPoint *center, float scale_x, float scale_y)
{
    // No corner is farther away from the center than this
    const float distance = SDL_max(SDL_fabsf(center->x), SDL_fabsf(dstrect->w - center->x)) +
                           SDL_max(SDL_fabsf(center->y), SDL_fabsf(dstrect->h - center->y));

    // SDLgfx_rotateSurface() has 16 bits for the integer part of its coordinates, stay well below that
    return SDL_fabsf(scale_x - scale_y) * distance < 1.0f && SDL_max(scale_x, scale_y) * distance < 8192.0f;
}

static bool SW_QueueCopyEx(SDL_Renderer *renderer, SDL_RenderCommand *cmd, SDL_Texture *texture,
                          const SDL_FRect *srcrect, const SDL_FRect *dstrect,
                          const double angle, const SDL_FPoint *center, const SDL_FlipMode flip, float scale_x, float scale_y)
{
    CopyExData *verts = (CopyExData *)SDL_AllocateRenderVertices(renderer, sizeof(CopyExData), offsetof(CopyExDataAlign, d), &cmd->data.draw.first);
    const bool right_angle = (SDL_fmod(angle, 90.0) == 0.0);
    SDL_FRect scaled_dstrect;
    SDL_FPoint scaled_center;

    if (!verts) {
        return false;
    }

    cmd->data.draw.count = 1;

    if (!right_angle && SW_CanScaleBeforeRotation(dstrect, center, scale_x, scale_y)) {
        scaled_dstrect.x = dstrect->x * scale_x;
        scaled_dstrect.y = dstrect->y * scale_y;
        scaled_dstrect.w = dstrect->w * scale_x;
        scaled_dstrect.h = dstrect->h * scale_y;
        scaled_center.x = center->x * scale_x;
        scaled_center.y = center->y * scale_y;
        dstrect = &scaled_dstrect;
        center = &scaled_center;
        scale_x = 1.0f;
        scale_y = 1.0f;
    }

    verts->srcrect.x = (int)srcrect->x;
    verts->srcrect.y = (int)srcrect->y;
    verts->srcrect.w = (int)srcrect->w;
    verts->srcrect.h = (int)srcrect->h;
    verts->dstrect.x = GetPixels(dstrect->x);
    verts->dstrect.y = GetPixels(dstrect->y);
    verts->dstrect.w = GetPixels(dstrect->w);
    verts->dstrect.h = GetPixels(dstrect->h);
    verts->fraction.x = (scale_x != 1.0f) ? (dstrect->x - verts->dstrect.x) : 0.0f;
    verts->fraction.y = (scale_y != 1.0f) ? (dstrect->y - verts->dstrect.y) : 0.0f;
    verts->angle = angle;
    SDL_copyp(&verts->center, center);
    verts->flip = flip;
    verts->scale_x = scale_x;
    verts->scale_y = scale_y;
    verts->has_turned_rect = false;

    if ((scale_x != 1.0f || scale_y != 1.0f) && right_angle) {
        SW_ScaleTurnedCopy(verts, dstrect);
    }

    return true;
}

static bool Blit_to_Screen(SDL_Surface *src, SDL_Rect *srcrect, SDL_Surface *surface, const SDL_Rect *dstrect,
                          const SDL_FPoint *fraction, const SDL_Rect *turned_rect, const SDL_Point *offset, float scale_x, float scale_y, SDL_ScaleMode scaleMode)
{
    bool result;
    SDL_Rect r = *dstrect;
    // Renderer scaling, if needed
    if (turned_rect) {
        r.x = turned_rect->x + offset->x;
        r.y = turned_rect->y + offset->y;
        r.w = turned_rect->w;
        r.h = turned_rect->h;
        result = SDL_BlitSurfaceScaled(src, srcrect, surface, &r, scaleMode);
    } else if (scale_x != 1.0f || scale_y != 1.0f) {
        r.x = GetPixels(((float)dstrect->x + fraction->x) * scale_x) + offset->x;
        r.y = GetPixels(((float)dstrect->y + fraction->y) * scale_y) + offset->y;
        r.w = GetPixels((float)dstrect->w * scale_x);
        r.h = GetPixels((float)dstrect->h * scale_y);
        result = SDL_BlitSurfaceScaled(src, srcrect, surface, &r, scaleMode);
    } else {
        r.x += offset->x;
        r.y += offset->y;
        result = SDL_BlitSurface(src, srcrect, surface, &r);
    }
    return result;
}

// The offset is in pixels of the surface, everything else is not scaled yet, except for the optional turned_rect that replaces the calculated destination
static bool SW_RenderCopyEx(SDL_Renderer *renderer, SDL_Surface *surface, SDL_Texture *texture,
                            const SDL_Rect *srcrect, const SDL_Rect *final_rect, const SDL_FPoint *fraction, const SDL_Rect *turned_rect, const SDL_Point *offset,
                            const double angle, const SDL_FPoint *center, const SDL_FlipMode flip, float scale_x, float scale_y, const SDL_ScaleMode scaleMode)
{
    SDL_Surface *src = (SDL_Surface *)texture->internal;
    SDL_Rect tmp_rect;
    SDL_Surface *src_clone = NULL, *src_rotated = NULL, *src_scaled = NULL;
    SDL_Surface *mask = NULL, *mask_rotated = NULL;
    bool result = true;
    SDL_BlendMode blendmode;
    Uint8 alphaMod, rMod, gMod, bMod;
    int applyModulation = false;
    int blitRequired = false;
    int isOpaque = false;
    SDL_PixelFormat tmp_format;

    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    // The source is clipped to the texture, but it can be an empty rectangle at its right or bottom edge
    if (srcrect->x >= src->w || srcrect->y >= src->h) {
        return true; // no texels to draw
    }

    tmp_rect.x = 0;
    tmp_rect.y = 0;
    tmp_rect.w = final_rect->w;
    tmp_rect.h = final_rect->h;

    /* It is possible to encounter an RLE encoded surface here and locking it is
     * necessary because this code is going to access the pixel buffer directly.
     */
    if (SDL_MUSTLOCK(src)) {
        if (!SDL_LockSurface(src)) {
            return false;
        }
    }

    /* Clone the source surface but use its pixel buffer directly.
     * The original source surface must be treated as read-only.
     */
    src_clone = SDL_CreateSurfaceFrom(src->w, src->h, src->format, src->pixels, src->pitch);
    if (!src_clone) {
        if (SDL_MUSTLOCK(src)) {
            SDL_UnlockSurface(src);
        }
        return false;
    }
    if (src->palette) {
        SDL_SetSurfacePalette(src_clone, src->palette);
    }
    SDL_SetSurfaceColorspace(src_clone, SDL_GetSurfaceColorspace(src));

    SDL_GetSurfaceBlendMode(src, &blendmode);
    SDL_GetSurfaceAlphaMod(src, &alphaMod);
    SDL_GetSurfaceColorMod(src, &rMod, &gMod, &bMod);

    // SDLgfx_rotateSurface only accepts 32-bit surfaces with a 8888 layout. Everything else has to be converted.
    if (!(SDL_BITSPERPIXEL(src->format) == 32 && SDL_PIXELLAYOUT(src->format) == SDL_PACKEDLAYOUT_8888)) {
        tmp_format = SDL_PromotePixelFormatTo8888(src->format);
        blitRequired = true;
    } else {
        tmp_format = src->format;
    }

    // If scaling and cropping is necessary, it has to be taken care of before the rotation.
    if (!(srcrect->w == final_rect->w && srcrect->h == final_rect->h && srcrect->x == 0 && srcrect->y == 0)) {
        blitRequired = true;
    }

    // srcrect is not selecting the whole src surface, so cropping is needed
    if (!(srcrect->w == src->w && srcrect->h == src->h && srcrect->x == 0 && srcrect->y == 0)) {
        blitRequired = true;
    }

    // The color and alpha modulation has to be applied before the rotation when using the NONE, MOD or MUL blend modes.
    if ((blendmode == SDL_BLENDMODE_NONE || blendmode == SDL_BLENDMODE_MOD || blendmode == SDL_BLENDMODE_MUL) && (alphaMod & rMod & gMod & bMod) != 255) {
        applyModulation = true;
        SDL_SetSurfaceAlphaMod(src_clone, alphaMod);
        SDL_SetSurfaceColorMod(src_clone, rMod, gMod, bMod);
    }

    // Opaque surfaces are much easier to handle with the NONE blend mode.
    if (blendmode == SDL_BLENDMODE_NONE && !SDL_ISPIXELFORMAT_ALPHA(src->format) && alphaMod == 255) {
        isOpaque = true;
    }

    /* The NONE blend mode requires a mask for non-opaque surfaces. This mask will be used
     * to clear the pixels in the destination surface. The other steps are explained below.
     */
    if (blendmode == SDL_BLENDMODE_NONE && !isOpaque) {
        SDL_PixelFormat mask_format = SDL_PromotePixelFormatToAlpha(tmp_format);
        mask = SDL_CreateSurfaceZeroed(final_rect->w, final_rect->h, mask_format);
        if (!mask) {
            result = false;
        } else {
            SDL_SetSurfaceBlendMode(mask, SDL_BLENDMODE_MOD);
        }
    }

    /* Create a new surface should there be a format mismatch or if scaling, cropping,
     * or modulation is required. It's possible to use the source surface directly otherwise.
     */
    if (result && (blitRequired || applyModulation)) {
        SDL_Rect scale_rect = tmp_rect;
        tmp_format = SDL_PromotePixelFormatToAlpha(tmp_format);
        src_scaled = SDL_CreateSurfaceUninitialized(final_rect->w, final_rect->h, tmp_format);
        if (!src_scaled) {
            result = false;
        } else {
            SDL_SetSurfaceBlendMode(src_clone, SDL_BLENDMODE_NONE);
            result = SDL_BlitSurfaceScaled(src_clone, srcrect, src_scaled, &scale_rect, scaleMode);
            SDL_DestroySurface(src_clone);
            src_clone = src_scaled;
            src_scaled = NULL;
        }
    }

    // SDLgfx_rotateSurface is going to make decisions depending on the blend mode.
    SDL_SetSurfaceBlendMode(src_clone, blendmode);

    if (result) {
        const int smooth = (scaleMode == SDL_SCALEMODE_NEAREST || scaleMode == SDL_SCALEMODE_PIXELART) ? 0 : 1;
        SDL_Rect rect_dest;
        double cangle, sangle;

        SDLgfx_rotozoomSurfaceSizeTrig(tmp_rect.w, tmp_rect.h, angle, center,
                                       &rect_dest, &cangle, &sangle);
        src_rotated = SDLgfx_rotateSurface(src_clone, angle,
                                           smooth, flip & SDL_FLIP_HORIZONTAL, flip & SDL_FLIP_VERTICAL,
                                           &rect_dest, cangle, sangle, center);
        if (!src_rotated) {
            result = false;
        }
        if (result && mask) {
            // The mask needed for the NONE blend mode gets rotated with the same parameters, so that it covers the same pixels.
            mask_rotated = SDLgfx_rotateSurface(mask, angle,
                                                smooth, 0, 0,
                                                &rect_dest, cangle, sangle, center);
            if (!mask_rotated) {
                result = false;
            }
        }
        if (result) {

            tmp_rect.x = final_rect->x + rect_dest.x;
            tmp_rect.y = final_rect->y + rect_dest.y;
            tmp_rect.w = rect_dest.w;
            tmp_rect.h = rect_dest.h;

            /* The NONE blend mode needs some special care with non-opaque surfaces.
             * Other blend modes or opaque surfaces can be blitted directly.
             */
            if (blendmode != SDL_BLENDMODE_NONE || isOpaque) {
                if (applyModulation == false) {
                    // If the modulation wasn't already applied, make it happen now.
                    SDL_SetSurfaceAlphaMod(src_rotated, alphaMod);
                    SDL_SetSurfaceColorMod(src_rotated, rMod, gMod, bMod);
                }
                // Renderer scaling, if needed
                result = Blit_to_Screen(src_rotated, NULL, surface, &tmp_rect, fraction, turned_rect, offset, scale_x, scale_y, scaleMode);
            } else {
                /* The NONE blend mode requires three steps to get the pixels onto the destination surface.
                 * First, the area where the rotated pixels will be blitted to get set to zero.
                 * This is accomplished by simply blitting a mask with the NONE blend mode.
                 * The colorkey set by the rotate function will discard the correct pixels.
                 *
                 * If the destination doesn't have alpha, the mask keeps the MOD blend mode and the second step isn't
                 * needed. Then the pixels at the edges, where a filter mixes the mask with the white colorkey, fade out
                 * the destination in the same way as the last step fades in the texture.
                 */
                const bool has_alpha = SDL_ISPIXELFORMAT_ALPHA(surface->format);
                if (has_alpha) {
                    SDL_SetSurfaceBlendMode(mask_rotated, SDL_BLENDMODE_NONE);
                }
                // Renderer scaling, if needed. With the NONE blend mode the mixed pixels would be copied.
                result = Blit_to_Screen(mask_rotated, NULL, surface, &tmp_rect, fraction, turned_rect, offset, scale_x, scale_y, has_alpha ? SDL_SCALEMODE_NEAREST : scaleMode);
                if (result && has_alpha) {
                    /* The next step copies the alpha value. This is done with the BLEND blend mode and
                     * by modulating the source colors with 0. Since the destination is all zeros, this
                     * will effectively set the destination alpha to the source alpha.
                     */
                    SDL_SetSurfaceColorMod(src_rotated, 0, 0, 0);
                    // Renderer scaling, if needed
                    result = Blit_to_Screen(src_rotated, NULL, surface, &tmp_rect, fraction, turned_rect, offset, scale_x, scale_y, scaleMode);
                }
                if (result) {
                    /* The last step gets the color values in place. The ADD blend mode simply adds them to
                     * the destination (where the color values are all zero). However, because the ADD blend
                     * mode modulates the colors with the alpha channel, a surface without an alpha mask needs
                     * to be created. This makes all source pixels opaque and the colors get copied correctly.
                     */
                    const SDL_PixelFormatDetails *fmt = src_rotated->fmt;
                    const SDL_PixelFormat format = SDL_GetPixelFormatForMasks(fmt->bits_per_pixel, fmt->Rmask, fmt->Gmask, fmt->Bmask, 0);
                    SDL_Surface *src_rotated_rgb = SDL_CreateSurfaceFrom(src_rotated->w, src_rotated->h, format, src_rotated->pixels, src_rotated->pitch);
                    if (!src_rotated_rgb) {
                        result = false;
                    } else {
                        SDL_SetSurfaceBlendMode(src_rotated_rgb, SDL_BLENDMODE_ADD);
                        // Renderer scaling, if needed
                        result = Blit_to_Screen(src_rotated_rgb, NULL, surface, &tmp_rect, fraction, turned_rect, offset, scale_x, scale_y, scaleMode);
                        SDL_DestroySurface(src_rotated_rgb);
                    }
                }
            }
        }
    }

    if (mask_rotated) {
        SDL_DestroySurface(mask_rotated);
    }
    if (src_rotated) {
        SDL_DestroySurface(src_rotated);
    }
    if (SDL_MUSTLOCK(src)) {
        SDL_UnlockSurface(src);
    }
    if (mask) {
        SDL_DestroySurface(mask);
    }
    if (src_clone) {
        SDL_DestroySurface(src_clone);
    }
    return result;
}

typedef struct GeometryFillData
{
    SDL_Point dst;
    SDL_Color color;
} GeometryFillData;

typedef struct GeometryCopyData
{
    SDL_Point src;
    SDL_Point dst;
    SDL_Color color;
} GeometryCopyData;

// Convert a position to pixels, and limit the positions that don't fit into an int
static int GetGeometryPosition(float pos)
{
    if (pos >= (float)SDL_MAX_SINT32) {
        return SDL_MAX_SINT32;
    } else if (pos > (float)SDL_MIN_SINT32) {
        return GetPixels(pos);
    }
    return SDL_MIN_SINT32;
}

/* Convert a texture coordinate to a texel. A coordinate that was calculated as "texel / size" can come out
 * slightly below the texel again, that must not select the previous one. */
static int GetGeometryTexel(float coord, int size)
{
    const float texel = coord * (float)size;
    if (SDL_isnanf(texel) || SDL_isinff(texel)) {
        return 0;
    }
    const float clamped = SDL_clamp(texel, (float)SDL_MIN_SINT32, (float)(SDL_MAX_SINT32 - 128));
    const float nearest = SDL_roundf(clamped);
    return (int)((SDL_fabsf(clamped - nearest) < (1.0f / 64.0f)) ? nearest : SDL_floorf(clamped));
}

static bool SW_QueueGeometry(SDL_Renderer *renderer, SDL_RenderCommand *cmd, SDL_Texture *texture,
                            const float *xy, int xy_stride, const SDL_FColor *color, int color_stride, const float *uv, int uv_stride,
                            int num_vertices, const void *indices, int num_indices, int size_indices,
                            float scale_x, float scale_y)
{
    int i;
    int count = indices ? num_indices : num_vertices;
    void *verts;
    size_t sz = texture ? sizeof(GeometryCopyData) : sizeof(GeometryFillData);
    const float color_scale = cmd->data.draw.color_scale;

    verts = SDL_AllocateRenderVertices(renderer, count * sz, 0, &cmd->data.draw.first);
    if (!verts) {
        return false;
    }

    cmd->data.draw.count = count;
    size_indices = indices ? size_indices : 0;

    if (texture) {
        GeometryCopyData *ptr = (GeometryCopyData *)verts;
        for (i = 0; i < count; i++) {
            int j;
            float *xy_;
            SDL_FColor col_;
            float *uv_;
            if (size_indices == 4) {
                j = ((const Uint32 *)indices)[i];
            } else if (size_indices == 2) {
                j = ((const Uint16 *)indices)[i];
            } else if (size_indices == 1) {
                j = ((const Uint8 *)indices)[i];
            } else {
                j = i;
            }

            xy_ = (float *)((char *)xy + j * xy_stride);
            col_ = *(SDL_FColor *)((char *)color + j * color_stride);

            uv_ = (float *)((char *)uv + j * uv_stride);

            ptr->src.x = GetGeometryTexel(uv_[0], texture->w);
            ptr->src.y = GetGeometryTexel(uv_[1], texture->h);

            ptr->dst.x = GetGeometryPosition(xy_[0] * scale_x);
            ptr->dst.y = GetGeometryPosition(xy_[1] * scale_y);

            ptr->color.r = (Uint8)SDL_roundf(SDL_clamp(col_.r * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.g = (Uint8)SDL_roundf(SDL_clamp(col_.g * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.b = (Uint8)SDL_roundf(SDL_clamp(col_.b * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.a = (Uint8)SDL_roundf(SDL_clamp(col_.a, 0.0f, 1.0f) * 255.0f);

            ptr++;
        }
    } else {
        GeometryFillData *ptr = (GeometryFillData *)verts;

        for (i = 0; i < count; i++) {
            int j;
            float *xy_;
            SDL_FColor col_;
            if (size_indices == 4) {
                j = ((const Uint32 *)indices)[i];
            } else if (size_indices == 2) {
                j = ((const Uint16 *)indices)[i];
            } else if (size_indices == 1) {
                j = ((const Uint8 *)indices)[i];
            } else {
                j = i;
            }

            xy_ = (float *)((char *)xy + j * xy_stride);
            col_ = *(SDL_FColor *)((char *)color + j * color_stride);

            ptr->dst.x = GetGeometryPosition(xy_[0] * scale_x);
            ptr->dst.y = GetGeometryPosition(xy_[1] * scale_y);

            ptr->color.r = (Uint8)SDL_roundf(SDL_clamp(col_.r * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.g = (Uint8)SDL_roundf(SDL_clamp(col_.g * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.b = (Uint8)SDL_roundf(SDL_clamp(col_.b * color_scale, 0.0f, 1.0f) * 255.0f);
            ptr->color.a = (Uint8)SDL_roundf(SDL_clamp(col_.a, 0.0f, 1.0f) * 255.0f);

            ptr++;
        }
    }
    return true;
}

static void PrepTextureForCopy(const SDL_RenderCommand *cmd, SW_DrawStateCache *drawstate, const SDL_Rect *srcrect)
{
    const Uint8 r = drawstate->color.r;
    const Uint8 g = drawstate->color.g;
    const Uint8 b = drawstate->color.b;
    const Uint8 a = drawstate->color.a;
    const SDL_BlendMode blend = cmd->data.draw.blend;
    SDL_Texture *texture = cmd->data.draw.texture;
    SDL_Surface *surface = (SDL_Surface *)texture->internal;

    if (SDL_SurfaceHasRLE(surface) &&
        srcrect &&
        texture->access == SDL_TEXTUREACCESS_STATIC &&
        SDL_ISPIXELFORMAT_ALPHA(surface->format) &&
        (srcrect->x != 0 || srcrect->y != 0 || srcrect->w != surface->w || srcrect->h != surface->h)) {
        SDL_SetSurfaceRLE(surface, false);
    }

    // !!! FIXME: we can probably avoid some of these calls.
    SDL_SetSurfaceColorMod(surface, r, g, b);
    SDL_SetSurfaceAlphaMod(surface, a);
    SDL_SetSurfaceBlendMode(surface, blend);
}

static void SetDrawState(SDL_Surface *surface, SW_DrawStateCache *drawstate)
{
    if (drawstate->surface_cliprect_dirty) {
        const SDL_Rect *viewport = drawstate->viewport;
        const SDL_Rect *cliprect = drawstate->cliprect;
        SDL_assert_release(viewport != NULL); // the higher level should have forced a SDL_RENDERCMD_SETVIEWPORT

        if (cliprect && viewport) {
            SDL_Rect clip_rect;
            clip_rect.x = cliprect->x + viewport->x;
            clip_rect.y = cliprect->y + viewport->y;
            clip_rect.w = cliprect->w;
            clip_rect.h = cliprect->h;
            SDL_GetRectIntersection(viewport, &clip_rect, &clip_rect);
            SDL_SetSurfaceClipRect(surface, &clip_rect);
        } else {
            SDL_SetSurfaceClipRect(surface, drawstate->viewport);
        }
        drawstate->surface_cliprect_dirty = false;
    }
}

static void SW_InvalidateCachedState(SDL_Renderer *renderer)
{
    // SW_DrawStateCache only lives during SW_RunCommandQueue, so nothing to do here!
}


static void SW_RunCommands(SDL_Renderer *renderer, SDL_Surface *surface, SDL_RenderCommand *cmd, void *vertices)
{
    SW_DrawStateCache drawstate;

    drawstate.viewport = NULL;
    drawstate.cliprect = NULL;
    drawstate.surface_cliprect_dirty = true;
    drawstate.color.r = 0;
    drawstate.color.g = 0;
    drawstate.color.b = 0;
    drawstate.color.a = 0;

    while (cmd) {
        switch (cmd->command) {
        case SDL_RENDERCMD_SETDRAWCOLOR:
        {
            drawstate.color.r = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.r * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            drawstate.color.g = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.g * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            drawstate.color.b = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.b * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            drawstate.color.a = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.a, 0.0f, 1.0f) * 255.0f);
            break;
        }

        case SDL_RENDERCMD_SETVIEWPORT:
        {
            drawstate.viewport = &cmd->data.viewport.rect;
            drawstate.surface_cliprect_dirty = true;
            break;
        }

        case SDL_RENDERCMD_SETCLIPRECT:
        {
            drawstate.cliprect = cmd->data.cliprect.enabled ? &cmd->data.cliprect.rect : NULL;
            drawstate.surface_cliprect_dirty = true;
            break;
        }

        case SDL_RENDERCMD_CLEAR:
        {
            const Uint8 r = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.r * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            const Uint8 g = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.g * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            const Uint8 b = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.b * cmd->data.color.color_scale, 0.0f, 1.0f) * 255.0f);
            const Uint8 a = (Uint8)SDL_roundf(SDL_clamp(cmd->data.color.color.a, 0.0f, 1.0f) * 255.0f);
            // By definition the clear ignores the clip rect
            SDL_SetSurfaceClipRect(surface, NULL);
            SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, r, g, b, a));
            drawstate.surface_cliprect_dirty = true;
            break;
        }

        case SDL_RENDERCMD_DRAW_POINTS:
        {
            const Uint8 r = drawstate.color.r;
            const Uint8 g = drawstate.color.g;
            const Uint8 b = drawstate.color.b;
            const Uint8 a = drawstate.color.a;
            const int count = (int)cmd->data.draw.count;
            SDL_Point *verts = (SDL_Point *)(((Uint8 *)vertices) + cmd->data.draw.first);
            const SDL_BlendMode blend = cmd->data.draw.blend;
            SetDrawState(surface, &drawstate);

            // Apply viewport
            if (drawstate.viewport && (drawstate.viewport->x || drawstate.viewport->y)) {
                int i;
                for (i = 0; i < count; i++) {
                    verts[i].x += drawstate.viewport->x;
                    verts[i].y += drawstate.viewport->y;
                }
            }

            if (blend == SDL_BLENDMODE_NONE) {
                SDL_DrawPoints(surface, verts, count, SDL_MapSurfaceRGBA(surface, r, g, b, a));
            } else {
                SDL_BlendPoints(surface, verts, count, blend, r, g, b, a);
            }
            break;
        }

        case SDL_RENDERCMD_DRAW_LINES:
        {
            const Uint8 r = drawstate.color.r;
            const Uint8 g = drawstate.color.g;
            const Uint8 b = drawstate.color.b;
            const Uint8 a = drawstate.color.a;
            const int count = (int)cmd->data.draw.count;
            SDL_Point *verts = (SDL_Point *)(((Uint8 *)vertices) + cmd->data.draw.first);
            const SDL_BlendMode blend = cmd->data.draw.blend;
            SetDrawState(surface, &drawstate);

            // Apply viewport
            if (drawstate.viewport && (drawstate.viewport->x || drawstate.viewport->y)) {
                int i;
                for (i = 0; i < count; i++) {
                    verts[i].x += drawstate.viewport->x;
                    verts[i].y += drawstate.viewport->y;
                }
            }

            if (blend == SDL_BLENDMODE_NONE) {
                SDL_DrawLines(surface, verts, count, SDL_MapSurfaceRGBA(surface, r, g, b, a));
            } else {
                SDL_BlendLines(surface, verts, count, blend, r, g, b, a);
            }
            break;
        }

        case SDL_RENDERCMD_FILL_RECTS:
        {
            const Uint8 r = drawstate.color.r;
            const Uint8 g = drawstate.color.g;
            const Uint8 b = drawstate.color.b;
            const Uint8 a = drawstate.color.a;
            const int count = (int)cmd->data.draw.count;
            SDL_Rect *verts = (SDL_Rect *)(((Uint8 *)vertices) + cmd->data.draw.first);
            const SDL_BlendMode blend = cmd->data.draw.blend;
            SetDrawState(surface, &drawstate);

            // Apply viewport
            if (drawstate.viewport && (drawstate.viewport->x || drawstate.viewport->y)) {
                int i;
                for (i = 0; i < count; i++) {
                    verts[i].x += drawstate.viewport->x;
                    verts[i].y += drawstate.viewport->y;
                }
            }

            if (blend == SDL_BLENDMODE_NONE) {
                SDL_FillSurfaceRects(surface, verts, count, SDL_MapSurfaceRGBA(surface, r, g, b, a));
            } else {
                SDL_BlendFillRects(surface, verts, count, blend, r, g, b, a);
            }
            break;
        }

        case SDL_RENDERCMD_COPY:
        {
            SDL_Rect *verts = (SDL_Rect *)(((Uint8 *)vertices) + cmd->data.draw.first);
            const SDL_Rect *srcrect = verts;
            SDL_Rect *dstrect = verts + 1;
            SDL_Texture *texture = cmd->data.draw.texture;
            SDL_Surface *src = (SDL_Surface *)texture->internal;

            SetDrawState(surface, &drawstate);

            PrepTextureForCopy(cmd, &drawstate, srcrect);

            // Apply viewport
            if (drawstate.viewport && (drawstate.viewport->x || drawstate.viewport->y)) {
                dstrect->x += drawstate.viewport->x;
                dstrect->y += drawstate.viewport->y;
            }

            if (srcrect->w == dstrect->w && srcrect->h == dstrect->h) {
                SDL_BlitSurface(src, srcrect, surface, dstrect);
            } else {
                // Prevent to do scaling + clipping on viewport boundaries as it may lose proportion
                if (dstrect->x < 0 || dstrect->y < 0 || dstrect->x + dstrect->w > surface->w || dstrect->y + dstrect->h > surface->h) {
                    // Palettes can have transparent colors, and the intermediate surface doesn't have a palette
                    SDL_PixelFormat tmp_format = surface->format;
                    if (SDL_ISPIXELFORMAT_ALPHA(src->format) || SDL_ISPIXELFORMAT_INDEXED(src->format) || SDL_ISPIXELFORMAT_INDEXED(surface->format)) {
                        tmp_format = SDL_PromotePixelFormatToAlpha(SDL_PromotePixelFormatTo8888(surface->format));
                    } else if (cmd->data.draw.texture_scale_mode == SDL_SCALEMODE_LINEAR) {
                        // Linear scaling expects an 8888 format - convert here to avoid extra steps later
                        tmp_format = SDL_PromotePixelFormatTo8888(surface->format);
                    }
                    SDL_Surface *tmp = SDL_CreateSurfaceUninitialized(dstrect->w, dstrect->h, tmp_format);
                    // Scale to an intermediate surface, then blit
                    if (tmp) {
                        SDL_Rect r;
                        SDL_BlendMode blendmode;
                        Uint8 alphaMod, rMod, gMod, bMod;

                        SDL_GetSurfaceBlendMode(src, &blendmode);
                        SDL_GetSurfaceAlphaMod(src, &alphaMod);
                        SDL_GetSurfaceColorMod(src, &rMod, &gMod, &bMod);

                        if (tmp_format == surface->format) {
                            SDL_SetSurfaceColorspace(tmp, SDL_GetSurfaceColorspace(surface));
                        }

                        r.x = 0;
                        r.y = 0;
                        r.w = dstrect->w;
                        r.h = dstrect->h;

                        SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
                        SDL_SetSurfaceColorMod(src, 255, 255, 255);
                        SDL_SetSurfaceAlphaMod(src, 255);

                        SDL_BlitSurfaceScaled(src, srcrect, tmp, &r, cmd->data.draw.texture_scale_mode);

                        SDL_SetSurfaceColorMod(tmp, rMod, gMod, bMod);
                        SDL_SetSurfaceAlphaMod(tmp, alphaMod);
                        SDL_SetSurfaceBlendMode(tmp, blendmode);

                        SDL_BlitSurface(tmp, NULL, surface, dstrect);
                        SDL_DestroySurface(tmp);
                        // No need to set back r/g/b/a/blendmode to 'src' since it's done in PrepTextureForCopy()
                    }
                } else {
                    SDL_BlitSurfaceScaled(src, srcrect, surface, dstrect, cmd->data.draw.texture_scale_mode);
                }
            }
            break;
        }

        case SDL_RENDERCMD_COPY_EX:
        {
            CopyExData *copydata = (CopyExData *)(((Uint8 *)vertices) + cmd->data.draw.first);
            SDL_Point offset = { 0, 0 };
            SetDrawState(surface, &drawstate);
            PrepTextureForCopy(cmd, &drawstate, &copydata->srcrect);

            // Apply viewport
            if (drawstate.viewport) {
                offset.x = drawstate.viewport->x;
                offset.y = drawstate.viewport->y;
            }

            SW_RenderCopyEx(renderer, surface, cmd->data.draw.texture, &copydata->srcrect,
                            &copydata->dstrect, &copydata->fraction, copydata->has_turned_rect ? &copydata->turned_rect : NULL, &offset, copydata->angle, &copydata->center, copydata->flip,
                            copydata->scale_x, copydata->scale_y, cmd->data.draw.texture_scale_mode);
            break;
        }

        case SDL_RENDERCMD_GEOMETRY:
        {
            int i;
            SDL_Rect *verts = (SDL_Rect *)(((Uint8 *)vertices) + cmd->data.draw.first);
            const int count = (int)cmd->data.draw.count;
            SDL_Texture *texture = cmd->data.draw.texture;
            const SDL_BlendMode blend = cmd->data.draw.blend;
            const int viewport_x = drawstate.viewport ? drawstate.viewport->x : 0;
            const int viewport_y = drawstate.viewport ? drawstate.viewport->y : 0;

            SetDrawState(surface, &drawstate);

            if (texture) {
                SDL_Surface *src = (SDL_Surface *)texture->internal;

                GeometryCopyData *ptr = (GeometryCopyData *)verts;

                PrepTextureForCopy(cmd, &drawstate, NULL);

                // Apply viewport
                for (i = 0; i < count; i++) {
                    trianglepoint_2_fixedpoint(&ptr[i].dst, viewport_x, viewport_y);
                }

                for (i = 0; i < count; i += 3, ptr += 3) {
                    SDL_SW_BlitTriangle(
                        src,
                        &(ptr[0].src), &(ptr[1].src), &(ptr[2].src),
                        surface,
                        &(ptr[0].dst), &(ptr[1].dst), &(ptr[2].dst),
                        ptr[0].color, ptr[1].color, ptr[2].color,
                        cmd->data.draw.texture_address_mode_u,
                        cmd->data.draw.texture_address_mode_v);
                }
            } else {
                GeometryFillData *ptr = (GeometryFillData *)verts;

                // Apply viewport
                for (i = 0; i < count; i++) {
                    trianglepoint_2_fixedpoint(&ptr[i].dst, viewport_x, viewport_y);
                }

                for (i = 0; i < count; i += 3, ptr += 3) {
                    SDL_SW_FillTriangle(surface, &(ptr[0].dst), &(ptr[1].dst), &(ptr[2].dst), blend, ptr[0].color, ptr[1].color, ptr[2].color);
                }
            }
            break;
        }

        case SDL_RENDERCMD_NO_OP:
            break;
        }

        cmd = cmd->next;
    }
}

static bool SW_RunCommandQueue(SDL_Renderer *renderer, SDL_RenderCommand *cmd, void *vertices, size_t vertsize)
{
    SDL_Surface *surface = SW_ActivateRenderer(renderer);

    if (!SDL_SurfaceValid(surface)) {
        return false;
    }

    if (surface->w == 0 || !surface->pixels || SDL_PixelsAligned(surface->format, NULL, surface->pitch)) {
        SW_RunCommands(renderer, surface, cmd, vertices);
        return true;
    }

    // The functions that draw lines and rects can only step over whole pixels, so use a copy with another pitch
    void *pixels = surface->pixels;
    const int pitch = surface->pitch;
    size_t copy_size, copy_pitch;
    void *copy;
    bool result = false;

    if (!SDL_CalculateSurfaceSize(surface->format, surface->w, surface->h, &copy_size, &copy_pitch, false)) {
        return false;
    }
    if (copy_pitch > SDL_MAX_SINT32) {
        return SDL_SetError("pitch would overflow");
    }
    copy = SDL_malloc(copy_size);
    if (!copy) {
        return false;
    }
    if (SDL_ConvertPixels(surface->w, surface->h, surface->format, pixels, pitch, surface->format, copy, (int)copy_pitch)) {
        surface->pixels = copy;
        surface->pitch = (int)copy_pitch;
        SW_RunCommands(renderer, surface, cmd, vertices);
        surface->pixels = pixels;
        surface->pitch = pitch;
        result = SDL_ConvertPixels(surface->w, surface->h, surface->format, copy, (int)copy_pitch, surface->format, pixels, pitch);
    }
    SDL_free(copy);
    return result;
}

static SDL_Surface *SW_RenderReadPixels(SDL_Renderer *renderer, const SDL_Rect *rect)
{
    SDL_Surface *surface = SW_ActivateRenderer(renderer);
    SDL_Surface *output;
    void *pixels;

    if (!SDL_SurfaceValid(surface)) {
        return NULL;
    }

    /* NOTE: The rect is already adjusted according to the viewport by
     * SDL_RenderReadPixels.
     */

    if (rect->x < 0 || rect->x + rect->w > surface->w ||
        rect->y < 0 || rect->y + rect->h > surface->h) {
        SDL_SetError("Tried to read outside of surface bounds");
        return NULL;
    }

    pixels = (void *)((Uint8 *)surface->pixels +
                      rect->y * surface->pitch +
                      rect->x * surface->fmt->bytes_per_pixel);

    output = SDL_DuplicatePixels(rect->w, rect->h, surface->format, SDL_COLORSPACE_SRGB, pixels, surface->pitch);
    if (output) {
        SDL_SetSurfacePalette(output, surface->palette);
    }
    return output;
}

static bool SW_RenderPresent(SDL_Renderer *renderer)
{
    SDL_Window *window = renderer->window;

    if (!window) {
        return false;
    }
    return SDL_UpdateWindowSurface(window);
}

static void SW_DestroyTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
    SDL_Surface *surface = (SDL_Surface *)texture->internal;

    SDL_DestroySurface(surface);
}

static void SW_DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_Window *window = renderer->window;
    SW_RenderData *data = (SW_RenderData *)renderer->internal;

    if (window) {
        SDL_DestroyWindowSurface(window);
    }
    if (data) {
        SW_ReleaseOutputSurface(data->output);
        SDL_free(data);
    }
}

static void SW_SelectBestFormats(SDL_Renderer *renderer, SDL_PixelFormat format)
{
    // Prefer the format used by the framebuffer by default, unless a texture needs a palette for it.
    if (!SDL_ISPIXELFORMAT_INDEXED(format)) {
        SDL_AddSupportedTextureFormat(renderer, format);
    }

    switch (format) {
    case SDL_PIXELFORMAT_XRGB4444:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ARGB4444);
        break;
    case SDL_PIXELFORMAT_XBGR4444:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ABGR4444);
        break;
    case SDL_PIXELFORMAT_ARGB4444:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XRGB4444);
        break;
    case SDL_PIXELFORMAT_ABGR4444:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XBGR4444);
        break;

    case SDL_PIXELFORMAT_XRGB1555:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ARGB1555);
        break;
    case SDL_PIXELFORMAT_XBGR1555:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ABGR1555);
        break;
    case SDL_PIXELFORMAT_ARGB1555:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XRGB1555);
        break;
    case SDL_PIXELFORMAT_ABGR1555:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XBGR1555);
        break;

    case SDL_PIXELFORMAT_XRGB8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ARGB8888);
        break;
    case SDL_PIXELFORMAT_RGBX8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_RGBA8888);
        break;
    case SDL_PIXELFORMAT_XBGR8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ABGR8888);
        break;
    case SDL_PIXELFORMAT_BGRX8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_BGRA8888);
        break;
    case SDL_PIXELFORMAT_ARGB8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XRGB8888);
        break;
    case SDL_PIXELFORMAT_RGBA8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_RGBX8888);
        break;
    case SDL_PIXELFORMAT_ABGR8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XBGR8888);
        break;
    case SDL_PIXELFORMAT_BGRA8888:
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_BGRX8888);
        break;
    default:
        break;
    }

    /* Ensure that we always have a SDL_PACKEDLAYOUT_8888 format. Having a matching component order increases the
     * chances of getting a fast path for blitting.
     */
    if (SDL_ISPIXELFORMAT_PACKED(format)) {
        if (SDL_PIXELLAYOUT(format) != SDL_PACKEDLAYOUT_8888) {
            switch (SDL_PIXELORDER(format)) {
            case SDL_PACKEDORDER_BGRX:
            case SDL_PACKEDORDER_BGRA:
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_BGRX8888);
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_BGRA8888);
                break;
            case SDL_PACKEDORDER_RGBX:
            case SDL_PACKEDORDER_RGBA:
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_RGBX8888);
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_RGBA8888);
                break;
            case SDL_PACKEDORDER_XBGR:
            case SDL_PACKEDORDER_ABGR:
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XBGR8888);
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ABGR8888);
                break;
            case SDL_PACKEDORDER_XRGB:
            case SDL_PACKEDORDER_ARGB:
            default:
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XRGB8888);
                SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ARGB8888);
                break;
            }
        }
    } else {
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_XRGB8888);
        SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_ARGB8888);
    }

    // Add 8-bit palettized format
    SDL_AddSupportedTextureFormat(renderer, SDL_PIXELFORMAT_INDEX8);
}

bool SW_UpdateRendererSurface(SDL_Renderer *renderer, SDL_Surface *surface)
{
    SW_RenderData *data = (SW_RenderData *)renderer->internal;

    if (surface) {
        CHECK_PARAM(!SDL_SurfaceValid(surface)) {
            return SDL_InvalidParamError("surface");
        }

        CHECK_PARAM(SDL_BITSPERPIXEL(surface->format) < 8 ||
                    SDL_BITSPERPIXEL(surface->format) > 32) {
            return SDL_SetError("Unsupported surface format");
        }
    }

    if (data->window != surface) {
        SW_SetOutputSurface(renderer, data, surface);

        if (surface) {
            renderer->num_texture_formats = 0;
            SW_SelectBestFormats(renderer, surface->format);
        }
    }
    return true;
}

bool SW_CreateRendererForSurface(SDL_Renderer *renderer, SDL_Surface *surface, SDL_PropertiesID create_props)
{
    SW_RenderData *data;

    if (surface) {
        CHECK_PARAM(!SDL_SurfaceValid(surface)) {
            return SDL_InvalidParamError("surface");
        }

        CHECK_PARAM(SDL_BITSPERPIXEL(surface->format) < 8 ||
                    SDL_BITSPERPIXEL(surface->format) > 32) {
            return SDL_SetError("Unsupported surface format");
        }
    }

    SDL_SetupRendererColorspace(renderer, create_props);

    if (renderer->output_colorspace != SDL_COLORSPACE_SRGB) {
        return SDL_SetError("Unsupported output colorspace");
    }

    renderer->software = true;

    data = (SW_RenderData *)SDL_calloc(1, sizeof(*data));
    if (!data) {
        return false;
    }
    SW_SetOutputSurface(renderer, data, surface);

    renderer->WindowEvent = SW_WindowEvent;
    renderer->GetOutputSize = SW_GetOutputSize;
    renderer->CreatePalette = SW_CreatePalette;
    renderer->UpdatePalette = SW_UpdatePalette;
    renderer->DestroyPalette = SW_DestroyPalette;
    renderer->ChangeTexturePalette = SW_ChangeTexturePalette;
    renderer->CreateTexture = SW_CreateTexture;
    renderer->UpdateTexture = SW_UpdateTexture;
    renderer->LockTexture = SW_LockTexture;
    renderer->UnlockTexture = SW_UnlockTexture;
    renderer->SetRenderTarget = SW_SetRenderTarget;
    renderer->QueueSetViewport = SW_QueueNoOp;
    renderer->QueueSetDrawColor = SW_QueueNoOp;
    renderer->QueueDrawPoints = SW_QueueDrawPoints;
    renderer->QueueDrawLines = SW_QueueDrawPoints; // lines and points queue vertices the same way.
    renderer->QueueFillRects = SW_QueueFillRects;
    renderer->QueueCopy = SW_QueueCopy;
    renderer->QueueCopyEx = SW_QueueCopyEx;
    renderer->QueueGeometry = SW_QueueGeometry;
    renderer->InvalidateCachedState = SW_InvalidateCachedState;
    renderer->RunCommandQueue = SW_RunCommandQueue;
    renderer->RenderReadPixels = SW_RenderReadPixels;
    renderer->RenderPresent = SW_RenderPresent;
    renderer->DestroyTexture = SW_DestroyTexture;
    renderer->DestroyRenderer = SW_DestroyRenderer;
    renderer->internal = data;
    SW_InvalidateCachedState(renderer);

    renderer->name = SW_RenderDriver.name;

    // Textures can be created before there is a surface
    SW_SelectBestFormats(renderer, surface ? surface->format : SDL_PIXELFORMAT_XRGB8888);

    return true;
}

static bool SW_CreateRenderer(SDL_Renderer *renderer, SDL_Window *window, SDL_PropertiesID create_props)
{
    // Set the vsync hint based on our flags, if it's not already set
    const char *hint = SDL_GetHint(SDL_HINT_RENDER_VSYNC);
    const bool no_hint_set = (!hint || !*hint);

    if (no_hint_set) {
        if (SDL_GetBooleanProperty(create_props, SDL_PROP_RENDERER_CREATE_PRESENT_VSYNC_NUMBER, 0)) {
            SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
        } else {
            SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
        }
    }

    SDL_Surface *surface = NULL;
    if (window) {
        surface = SDL_GetWindowSurface(window);
    }

    // Reset the vsync hint if we set it above
    if (no_hint_set) {
        SDL_SetHint(SDL_HINT_RENDER_VSYNC, "");
    }

    if (window && !SDL_SurfaceValid(surface)) {
        return false;
    }

    if (!SW_CreateRendererForSurface(renderer, surface, create_props)) {
        if (window) {
            SDL_DestroyWindowSurface(window);
        }
        return false;
    }
    return true;
}

SDL_RenderDriver SW_RenderDriver = {
    SW_CreateRenderer, SDL_SOFTWARE_RENDERER
};

#endif // SDL_VIDEO_RENDER_SW
