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
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_gpu_hotreload_c_h_
#define SDL_gpu_hotreload_c_h_

#include "SDL_internal.h"
#include "SDL_sysgpu.h"

extern void SDL_GPU_HotReload_InitDeviceFromProps(SDL_GPUDevice *device, SDL_PropertiesID props);
extern void SDL_GPU_HotReload_DestroyDeviceState(SDL_GPUDevice *device);

extern void SDL_GPU_HotReload_TrackShader(SDL_GPUDevice *device, SDL_GPUShader *shader, const SDL_GPUShaderCreateInfo2 *createinfo);
extern void SDL_GPU_HotReload_TrackGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline, const SDL_GPUGraphicsPipelineCreateInfo *createinfo);
extern void SDL_GPU_HotReload_TrackComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline, const SDL_GPUComputePipelineCreateInfo *createinfo);

extern SDL_GPUShader *SDL_GPU_HotReload_ResolveShader(SDL_GPUDevice *device, SDL_GPUShader *shader);
extern SDL_GPUGraphicsPipeline *SDL_GPU_HotReload_ResolveGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline);
extern SDL_GPUComputePipeline *SDL_GPU_HotReload_ResolveComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline);

/* Returns true if hot-reload intercepted & released the tracked object (including swapped active handles) */
extern bool SDL_GPU_HotReload_OnReleaseShader(SDL_GPUDevice *device, SDL_GPUShader *shader);
extern bool SDL_GPU_HotReload_OnReleaseGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline);
extern bool SDL_GPU_HotReload_OnReleaseComputePipeline(SDL_GPUDevice *device, SDL_GPUComputePipeline *pipeline);

extern void SDL_GPU_HotReload_OnFrameSubmitted(SDL_GPUDevice *device);
extern void SDL_GPU_HotReload_OnWaitIdle(SDL_GPUDevice *device);

#endif /* SDL_gpu_hotreload_c_h_ */
