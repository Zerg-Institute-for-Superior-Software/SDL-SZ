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

#ifdef SDL_VIDEO_DRIVER_N3DS

#include "../SDL_sysvideo.h"
#include "../../SDL_properties_c.h"
#include "SDL_n3dsframebuffer_c.h"
#include "SDL_n3dsvideo.h"

#define N3DS_SURFACE "SDL.internal.window.surface"

typedef struct
{
    int width, height;
} Dimensions;

static void CopyFramebuffertoN3DS_16(u16 *dest, const Dimensions dest_dim, const u16 *source, const Dimensions source_dim);
static void CopyFramebuffertoN3DS_24(u8  *dest, const Dimensions dest_dim, const u8  *source, const Dimensions source_dim);
static void CopyFramebuffertoN3DS_32(u32 *dest, const Dimensions dest_dim, const u32 *source, const Dimensions source_dim);
static int GetDestOffset(int x, int y, int dest_width);
static int GetSourceOffset(int x, int y, int source_width);
static void FlushN3DSBuffer(const void *buffer, u32 bufsize, gfxScreen_t screen, bool swap, bool stereo);


bool SDL_N3DS_CreateWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window, SDL_PixelFormat *format, void **pixels, int *pitch)
{
    SDL_VideoData *internal = (SDL_VideoData *)_this->internal;
    SDL_WindowData *drv_data = window->internal;
    SDL_Surface *framebuffer;
    const SDL_DisplayMode *mode;
    SDL_PixelFormat target_format;
    int w, h;

    SDL_N3DS_DestroyWindowFramebuffer(_this, window);

    mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    if (!mode) {
        return SDL_SetError("%s: Unable to get current display mode.", SDL_FUNCTION);
    }
    target_format = (drv_data && drv_data->screen == GFX_TOP && internal && internal->top_format != SDL_PIXELFORMAT_UNKNOWN)
                        ? internal->top_format
                        : mode->format;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    framebuffer = SDL_CreateSurfaceZeroed(w, h, target_format);

    if (!framebuffer) {
        return false;
    }

    if (!SDL_SetSurfaceProperty(SDL_GetWindowProperties(window), N3DS_SURFACE, framebuffer)) {
        return false; // This already destroyed the surface
    }
    *format = target_format;
    *pixels = framebuffer->pixels;
    *pitch = framebuffer->pitch;
    return true;
}

bool SDL_N3DS_UpdateWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window, const SDL_Rect *rects, int numrects)
{
    SDL_VideoData *internal = (SDL_VideoData *)_this->internal;
    SDL_WindowData *drv_data = window->internal;
    SDL_Surface *surface;
    u16 width, height;
    void *framebuffer;
    u32 bpp;
    u32 bufsize;

    surface = (SDL_Surface *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), N3DS_SURFACE, NULL);
    if (!surface) {
        return SDL_SetError("%s: Unable to get the window surface.", SDL_FUNCTION);
    }

    // Get the N3DS internal framebuffer and its size
    framebuffer = gfxGetFramebuffer(drv_data->screen, drv_data->side, &width, &height);
    if (!framebuffer) {
        return SDL_SetError("%s: Unable to get the N3DS framebuffer.", SDL_FUNCTION);
    }
    bpp = (u32)SDL_BYTESPERPIXEL(surface->format);
    bufsize = (u32)width * (u32)height * bpp;

    if (bpp == 2)
        CopyFramebuffertoN3DS_16(framebuffer, (Dimensions){ width, height },
                                 surface->pixels, (Dimensions){ surface->w, surface->h });
    else if (bpp == 3)
        CopyFramebuffertoN3DS_24(framebuffer, (Dimensions){ width, height },
                                 surface->pixels, (Dimensions){ surface->w, surface->h });
    else
        CopyFramebuffertoN3DS_32(framebuffer, (Dimensions){ width, height },
                                 surface->pixels, (Dimensions){ surface->w, surface->h });

    if (drv_data->screen == GFX_BOTTOM) {
        FlushN3DSBuffer(framebuffer, bufsize, GFX_BOTTOM, true, false);
    } else if (!gfxIs3D()) {
        internal->top_left_ready = false;
        internal->top_right_ready = false;
        // Only swap the top screen for the left eye when 3D stereoscopy is disabled
        FlushN3DSBuffer(framebuffer, bufsize, GFX_TOP, (drv_data->side == GFX_LEFT), false);
    } else if (drv_data->screen == GFX_TOP) {
        // Both stereoscopic eyes share one swap on GFX_TOP, so wait until both are updated.
        if (drv_data->side == GFX_LEFT) {
            internal->top_left_ready = true;
        } else if (drv_data->side == GFX_RIGHT) {
            internal->top_right_ready = true;
        }

        if (internal->top_left_ready && internal->top_right_ready) {
            void *left_fb;
            void *right_fb;
            u16 left_w = 0, left_h = 0;
            u16 right_w = 0, right_h = 0;

            internal->top_left_ready = false;
            internal->top_right_ready = false;

            left_fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &left_w, &left_h);
            if (left_fb) {
                FlushN3DSBuffer(left_fb, (u32)left_w * (u32)left_h * bpp, GFX_TOP, false, true);
            }

            right_fb = gfxGetFramebuffer(GFX_TOP, GFX_RIGHT, &right_w, &right_h);
            if (right_fb) {
                FlushN3DSBuffer(right_fb, (u32)right_w * (u32)right_h * bpp, GFX_TOP, true, true);
            } else if (left_fb) {
                gfxScreenSwapBuffers(GFX_TOP, true);
            }
        }
    }

    return true;
}

static void CopyFramebuffertoN3DS_16(u16 *dest, const Dimensions dest_dim, const u16 *source, const Dimensions source_dim)
{
    int rows = SDL_min(dest_dim.width, source_dim.height);
    int cols = SDL_min(dest_dim.height, source_dim.width);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const u16 *s = source + GetSourceOffset(x, y, source_dim.width);
            u16 *d = dest + GetDestOffset(x, y, dest_dim.width);
            *d = *s;
        }
    }
}

static void CopyFramebuffertoN3DS_24(u8 *dest, const Dimensions dest_dim, const u8 *source, const Dimensions source_dim)
{
    int rows = SDL_min(dest_dim.width, source_dim.height);
    int cols = SDL_min(dest_dim.height, source_dim.width);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const u8 *s = source + GetSourceOffset(x, y, source_dim.width) * 3;
            u8 *d = dest + GetDestOffset(x, y, dest_dim.width) * 3;
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
        }
    }
}

static void CopyFramebuffertoN3DS_32(u32 *dest, const Dimensions dest_dim, const u32 *source, const Dimensions source_dim)
{
    int rows = SDL_min(dest_dim.width, source_dim.height);
    int cols = SDL_min(dest_dim.height, source_dim.width);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const u32 *s = source + GetSourceOffset(x, y, source_dim.width);
            u32 *d = dest + GetDestOffset(x, y, dest_dim.width);
            *d = *s;
        }
    }
}

static int GetDestOffset(int x, int y, int dest_width)
{
    return dest_width - y - 1 + dest_width * x;
}

static int GetSourceOffset(int x, int y, int source_width)
{
    return x + y * source_width;
}

static void FlushN3DSBuffer(const void *buffer, u32 bufsize, gfxScreen_t screen, bool swap, bool stereo)
{
    GSPGPU_FlushDataCache(buffer, bufsize);
    if (swap) {
        gfxScreenSwapBuffers(screen, stereo);
    }
}

void SDL_N3DS_DestroyWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_ClearProperty(SDL_GetWindowProperties(window), N3DS_SURFACE);
}

#endif // SDL_VIDEO_DRIVER_N3DS
