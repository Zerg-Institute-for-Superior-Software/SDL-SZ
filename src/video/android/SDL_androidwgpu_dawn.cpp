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

#if defined(SDL_VIDEO_WEBGPU) && defined(SDL_VIDEO_DRIVER_ANDROID)

#include "../SDL_sysvideo.h"
#include "../SDL_wgpu_defs.h"
#include "SDL_androidwgpu.h"

bool Android_WGPU_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, WGPUInstance instance, WGPUSurface *surface)
{
    (void)_this;
    if (!window || !instance || !surface) {
        return SDL_InvalidParamError(!window ? "window" : (!instance ? "instance" : "surface"));
    }

    *surface = NULL;

    SDL_PropertiesID windowProperties = SDL_GetWindowProperties(window);
    void *window_pointer = SDL_GetPointerProperty(windowProperties, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
    if (!window_pointer) {
        return SDL_SetError("Android window has no native ANativeWindow pointer");
    }

    WGPUSurfaceSourceAndroidNativeWindow source;
    SDL_zero(source);
    source.chain.sType = WGPUSType_SurfaceSourceAndroidNativeWindow;
    source.chain.next = NULL;
    source.window = window_pointer;

    WGPUSurfaceDescriptor desc;
    SDL_zero(desc);
    desc.nextInChain = &source.chain;
    desc.label.data = NULL;
    desc.label.length = WGPU_STRLEN;

    *surface = wgpuInstanceCreateSurface(instance, &desc);
    if (!*surface) {
        return SDL_SetError("Failed to create Android WebGPU surface");
    }
    return true;
}

void Android_WGPU_DestroySurface(WGPUSurface surface)
{
    if (surface) {
        wgpuSurfaceRelease(surface);
    }
}

#endif // SDL_VIDEO_WEBGPU && SDL_VIDEO_DRIVER_ANDROID
