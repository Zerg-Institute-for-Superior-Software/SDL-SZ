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
  2. Altered source versions must be plainly marked as such, and must not
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#if defined(SDL_VIDEO_WEBGPU) && defined(SDL_VIDEO_DRIVER_COCOA)

#include <CoreFoundation/CoreFoundation.h>

#include "../SDL_sysvideo.h"
#include "../SDL_wgpu_defs.h"
#include "SDL_cocoawgpu.h"

extern "C" {
extern SDL_MetalView Cocoa_Metal_CreateView(SDL_VideoDevice *_this, SDL_Window *window);
extern void Cocoa_Metal_DestroyView(SDL_VideoDevice *_this, SDL_MetalView view);
extern void *Cocoa_Metal_GetLayer(SDL_VideoDevice *_this, SDL_MetalView view);
}

bool Cocoa_WGPU_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, WGPUInstance instance, WGPUSurface *surface)
{
    if (!_this || !window || !instance || !surface) {
        return SDL_InvalidParamError(!_this ? "_this" : (!window ? "window" : (!instance ? "instance" : "surface")));
    }

    *surface = NULL;

    SDL_MetalView metalview = Cocoa_Metal_CreateView(_this, window);
    if (!metalview) {
        return false;
    }

    void *layer = Cocoa_Metal_GetLayer(_this, metalview);
    if (!layer) {
        Cocoa_Metal_DestroyView(_this, metalview);
        return SDL_SetError("Failed to obtain CAMetalLayer from Cocoa Metal view");
    }

    WGPUSurfaceSourceMetalLayer source;
    SDL_zero(source);
    source.chain.sType = WGPUSType_SurfaceSourceMetalLayer;
    source.chain.next = NULL;
    source.layer = layer;

    WGPUSurfaceDescriptor desc;
    SDL_zero(desc);
    desc.nextInChain = &source.chain;
    desc.label.data = NULL;
    desc.label.length = WGPU_STRLEN;

    *surface = wgpuInstanceCreateSurface(instance, &desc);
    if (!*surface) {
        Cocoa_Metal_DestroyView(_this, metalview);
        return SDL_SetError("Failed to create macOS WebGPU surface");
    }

    /* Drop our extra CFBridgingRetain reference so the superview owns the Metal view's
     * lifetime until the window is destroyed (matching Cocoa_Vulkan_CreateSurfaceViaMetalView). */
    CFRelease(metalview);
    return true;
}

void Cocoa_WGPU_DestroySurface(WGPUSurface surface)
{
    if (surface) {
        wgpuSurfaceRelease(surface);
    }
}

#endif // SDL_VIDEO_WEBGPU && SDL_VIDEO_DRIVER_COCOA
