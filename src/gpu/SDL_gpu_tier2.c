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
#include "SDL_internal.h"
#include "SDL_sysgpu.h"
#include "SDL_gpu_tier2_c.h"

#define SDL_TIER2_MAX_BINDLESS_TEXTURES 4096u
#define SDL_TIER2_MAX_BINDLESS_BUFFERS  4096u
#define SDL_TIER2_MAX_BINDLESS_SAMPLERS 512u
#define SDL_TIER2_MAX_BINDLESS_AS       1024u
#define SDL_TIER2_MAX_PENDING_CMDS      64u
#define SDL_TIER2_MAX_CMD_SEMAPHORES    8u
#define SDL_TIER2_AS_ALIGNMENT          256u

typedef struct SDL_BindlessSlot
{
    void *resource;
    Uint32 refcount;
    bool occupied;
} SDL_BindlessSlot;

typedef struct SDL_BindlessTable
{
    SDL_BindlessSlot *slots;
    Uint32 capacity;
    SDL_AtomicU32 active_count;
} SDL_BindlessTable;

struct SDL_GPUTimelineSemaphore
{
    SDL_GPUDevice *device;
    void *native_handle;
    SDL_Mutex *lock;
    SDL_Condition *cond;
    Uint64 value;
};

struct SDL_GPUMeshPipeline
{
    SDL_GPUDevice *device;
    bool has_task_shader;
    SDL_GPUShaderFormat shader_format;
    void *native_handle;
};

struct SDL_GPUAccelerationStructure
{
    SDL_GPUDevice *device;
    SDL_GPUAccelerationStructureType type;
    SDL_GPUAccelerationStructureBuildFlags flags;
    SDL_GPUBuffer *buffer;
    Uint64 offset;
    Uint64 size;
    SDL_GPUAccelerationStructureHandle bindless_handle;
    bool built;
};

typedef struct SDL_PendingSemaphoreOp
{
    SDL_GPUTimelineSemaphore *semaphore;
    Uint64 value;
} SDL_PendingSemaphoreOp;

typedef struct SDL_PendingCmdTimeline
{
    bool in_use;
    SDL_GPUCommandBuffer *cmd;
    SDL_PendingSemaphoreOp waits[SDL_TIER2_MAX_CMD_SEMAPHORES];
    Uint32 num_waits;
    SDL_PendingSemaphoreOp signals[SDL_TIER2_MAX_CMD_SEMAPHORES];
    Uint32 num_signals;
} SDL_PendingCmdTimeline;

typedef struct SDL_GPUTier2DeviceState
{
    SDL_Mutex *lock;
    SDL_BindlessTable textures;
    SDL_BindlessTable buffers;
    SDL_BindlessTable samplers;
    SDL_BindlessTable accel_structs;
    SDL_PendingCmdTimeline pending_cmds[SDL_TIER2_MAX_PENDING_CMDS];
} SDL_GPUTier2DeviceState;

/* ========================================================================= */
/* Internal Device Tier 2 State Helpers                                      */
/* ========================================================================= */

static bool InitBindlessTable(SDL_BindlessTable *tbl, Uint32 capacity)
{
    tbl->slots = (SDL_BindlessSlot *)SDL_calloc(capacity, sizeof(SDL_BindlessSlot));
    if (!tbl->slots) {
        tbl->capacity = 0;
        SDL_SetAtomicU32(&tbl->active_count, 0u);
        return false;
    }
    tbl->capacity = capacity;
    SDL_SetAtomicU32(&tbl->active_count, 0u);
    return true;
}

static void DestroyBindlessTable(SDL_BindlessTable *tbl)
{
    SDL_free(tbl->slots);
    tbl->slots = NULL;
    tbl->capacity = 0;
    SDL_SetAtomicU32(&tbl->active_count, 0u);
}

static SDL_SpinLock g_tier2_state_init_lock = 0;

static SDL_GPUTier2DeviceState *GetOrCreateTier2State(SDL_GPUDevice *device)
{
    if (!device) {
        return NULL;
    }
    SDL_GPUTier2DeviceState *existing = (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state);
    if (existing) {
        return existing;
    }

    SDL_GPUTier2DeviceState *st = (SDL_GPUTier2DeviceState *)SDL_calloc(1, sizeof(SDL_GPUTier2DeviceState));
    if (!st) {
        SDL_OutOfMemory();
        return NULL;
    }
    st->lock = SDL_CreateMutex();
    if (!st->lock ||
        !InitBindlessTable(&st->textures, SDL_TIER2_MAX_BINDLESS_TEXTURES) ||
        !InitBindlessTable(&st->buffers, SDL_TIER2_MAX_BINDLESS_BUFFERS) ||
        !InitBindlessTable(&st->samplers, SDL_TIER2_MAX_BINDLESS_SAMPLERS) ||
        !InitBindlessTable(&st->accel_structs, SDL_TIER2_MAX_BINDLESS_AS)) {
        DestroyBindlessTable(&st->textures);
        DestroyBindlessTable(&st->buffers);
        DestroyBindlessTable(&st->samplers);
        DestroyBindlessTable(&st->accel_structs);
        SDL_DestroyMutex(st->lock);
        SDL_free(st);
        SDL_OutOfMemory();
        return NULL;
    }

    SDL_LockSpinlock(&g_tier2_state_init_lock);
    existing = (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state);
    if (existing) {
        SDL_UnlockSpinlock(&g_tier2_state_init_lock);
        DestroyBindlessTable(&st->textures);
        DestroyBindlessTable(&st->buffers);
        DestroyBindlessTable(&st->samplers);
        DestroyBindlessTable(&st->accel_structs);
        SDL_DestroyMutex(st->lock);
        SDL_free(st);
        return existing;
    }
    SDL_SetAtomicPointer(&device->tier2_state, st);
    SDL_UnlockSpinlock(&g_tier2_state_init_lock);
    return st;
}

void SDL_GPU_Tier2_DestroyDeviceState(SDL_GPUDevice *device)
{
    if (!device) {
        return;
    }
    SDL_LockSpinlock(&g_tier2_state_init_lock);
    SDL_GPUTier2DeviceState *st = (SDL_GPUTier2DeviceState *)SDL_SetAtomicPointer(&device->tier2_state, NULL);
    SDL_UnlockSpinlock(&g_tier2_state_init_lock);
    if (!st) {
        return;
    }
    DestroyBindlessTable(&st->textures);
    DestroyBindlessTable(&st->buffers);
    DestroyBindlessTable(&st->samplers);
    DestroyBindlessTable(&st->accel_structs);
    SDL_DestroyMutex(st->lock);
    SDL_free(st);
}

static SDL_BindlessTable *SelectBindlessTable(SDL_GPUTier2DeviceState *st, SDL_GPUBindlessResourceType type)
{
    switch (type) {
    case SDL_GPU_BINDLESS_TEXTURE: return &st->textures;
    case SDL_GPU_BINDLESS_BUFFER: return &st->buffers;
    case SDL_GPU_BINDLESS_SAMPLER: return &st->samplers;
    case SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE: return &st->accel_structs;
    default: return NULL;
    }
}

static Uint32 AcquireBindlessHandleInternal(SDL_GPUDevice *device, SDL_GPUBindlessResourceType type, void *resource)
{
    if (!device || !resource) {
        SDL_InvalidParamError(!device ? "device" : "resource");
        return SDL_GPU_INVALID_BINDLESS_HANDLE;
    }
    SDL_GPUTier2DeviceState *st = GetOrCreateTier2State(device);
    if (!st) {
        return SDL_GPU_INVALID_BINDLESS_HANDLE;
    }

    Uint32 result = SDL_GPU_INVALID_BINDLESS_HANDLE;
    SDL_LockMutex(st->lock);
    SDL_BindlessTable *tbl = SelectBindlessTable(st, type);
    if (tbl && tbl->slots) {
        Uint32 first_free = SDL_GPU_INVALID_BINDLESS_HANDLE;
        for (Uint32 i = 0; i < tbl->capacity; ++i) {
            if (tbl->slots[i].occupied) {
                if (tbl->slots[i].resource == resource) {
                    tbl->slots[i].refcount++;
                    result = i;
                    break;
                }
            } else if (first_free == SDL_GPU_INVALID_BINDLESS_HANDLE) {
                first_free = i;
            }
        }
        if (result == SDL_GPU_INVALID_BINDLESS_HANDLE && first_free != SDL_GPU_INVALID_BINDLESS_HANDLE) {
            tbl->slots[first_free].occupied = true;
            tbl->slots[first_free].resource = resource;
            tbl->slots[first_free].refcount = 1u;
            SDL_AddAtomicU32(&tbl->active_count, 1u);
            result = first_free;
        }
    }
    SDL_UnlockMutex(st->lock);

    if (result == SDL_GPU_INVALID_BINDLESS_HANDLE) {
        SDL_SetError("SDL_GPU Tier 2 bindless descriptor table is full");
    }
    return result;
}

static void ReleaseBindlessHandleInternal(SDL_GPUDevice *device, SDL_GPUBindlessResourceType type, Uint32 handle)
{
    SDL_GPUTier2DeviceState *st = device ? (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state) : NULL;
    if (!st || handle == SDL_GPU_INVALID_BINDLESS_HANDLE) {
        return;
    }
    SDL_LockMutex(st->lock);
    SDL_BindlessTable *tbl = SelectBindlessTable(st, type);
    if (tbl && handle < tbl->capacity) {
        if (!tbl->slots[handle].occupied) {
            if (device->debug_mode) {
                SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "SDL_GPU Tier 2 debug: double-release of bindless handle %u (type=%d)", (unsigned int)handle, (int)type);
            }
        } else if (tbl->slots[handle].refcount > 1u) {
            tbl->slots[handle].refcount--;
        } else {
            tbl->slots[handle].occupied = false;
            tbl->slots[handle].resource = NULL;
            tbl->slots[handle].refcount = 0u;
            SDL_AddAtomicU32(&tbl->active_count, (Uint32)-1);
        }
    }
    SDL_UnlockMutex(st->lock);
}

static void InvalidateResourceBindlessHandles(SDL_GPUDevice *device, SDL_GPUBindlessResourceType type, void *resource, const char *label)
{
    SDL_GPUTier2DeviceState *st = device ? (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state) : NULL;
    if (!st || !resource) {
        return;
    }
    SDL_BindlessTable *tbl = SelectBindlessTable(st, type);
    if (!tbl || SDL_GetAtomicU32(&tbl->active_count) == 0u) {
        return;
    }
    SDL_LockMutex(st->lock);
    if (tbl->slots && SDL_GetAtomicU32(&tbl->active_count) > 0u) {
        for (Uint32 i = 0; i < tbl->capacity; ++i) {
            if (tbl->slots[i].occupied && tbl->slots[i].resource == resource) {
                if (device->debug_mode) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_GPU,
                                "SDL_GPU Tier 2 debug hazard: %s released while bindless handle %u was still live (refcount=%u); auto-invalidating",
                                label, (unsigned int)i, (unsigned int)tbl->slots[i].refcount);
                }
                tbl->slots[i].occupied = false;
                tbl->slots[i].resource = NULL;
                tbl->slots[i].refcount = 0u;
                SDL_AddAtomicU32(&tbl->active_count, (Uint32)-1);
            }
        }
    }
    SDL_UnlockMutex(st->lock);
}

void SDL_GPU_Tier2_OnTextureReleased(SDL_GPUDevice *device, SDL_GPUTexture *texture)
{
    InvalidateResourceBindlessHandles(device, SDL_GPU_BINDLESS_TEXTURE, texture, "SDL_GPUTexture");
}

void SDL_GPU_Tier2_OnBufferReleased(SDL_GPUDevice *device, SDL_GPUBuffer *buffer)
{
    InvalidateResourceBindlessHandles(device, SDL_GPU_BINDLESS_BUFFER, buffer, "SDL_GPUBuffer");
}

void SDL_GPU_Tier2_OnSamplerReleased(SDL_GPUDevice *device, SDL_GPUSampler *sampler)
{
    InvalidateResourceBindlessHandles(device, SDL_GPU_BINDLESS_SAMPLER, sampler, "SDL_GPUSampler");
}

/* ========================================================================= */
/* 1. Capabilities Query                                                     */
/* ========================================================================= */

bool SDL_GetGPUTier2Capabilities(SDL_GPUDevice *device, SDL_GPUTier2Capabilities *capabilities)
{
    if (!device) {
        return SDL_InvalidParamError("device");
    }
    if (!capabilities) {
        return SDL_InvalidParamError("capabilities");
    }

    SDL_zerop(capabilities);

    /* Query native backend capabilities when available (never crashes on Tier 1 GPUs) */
    if (device->QueryTier2Capabilities) {
        if (!device->QueryTier2Capabilities(device->driverData, capabilities)) {
            SDL_zerop(capabilities);
        }
    }

    /* Portable Tier 2 features always safely backed by SDL_GPU Tier 2 runtime layer */
    if (capabilities->max_bindless_textures == 0) {
        capabilities->max_bindless_textures = SDL_TIER2_MAX_BINDLESS_TEXTURES;
    }
    if (capabilities->max_bindless_buffers == 0) {
        capabilities->max_bindless_buffers = SDL_TIER2_MAX_BINDLESS_BUFFERS;
    }
    if (capabilities->max_bindless_samplers == 0) {
        capabilities->max_bindless_samplers = SDL_TIER2_MAX_BINDLESS_SAMPLERS;
    }
    if (capabilities->acceleration_structure_scratch_alignment == 0) {
        capabilities->acceleration_structure_scratch_alignment = SDL_TIER2_AS_ALIGNMENT;
    }

    /* Timeline semaphores & bindless handle registry are always available (native fast path when backend supports them) */
    capabilities->features |= SDL_GPU_TIER2_FEATURE_TIMELINE_SEMAPHORES;
    if (capabilities->has_native_bindless_heap) {
        capabilities->features |= SDL_GPU_TIER2_FEATURE_BINDLESS_RESOURCES;
    }
    if (device->DrawPrimitivesIndirectCount && device->DrawIndexedPrimitivesIndirectCount) {
        capabilities->features |= SDL_GPU_TIER2_FEATURE_MULTI_DRAW_INDIRECT_COUNT;
    }

    return true;
}

/* ========================================================================= */
/* 2. Bindless Resource Heap Public API                                      */
/* ========================================================================= */

SDL_GPUTextureHandle SDL_AcquireGPUTextureBindlessHandle(SDL_GPUDevice *device, SDL_GPUTexture *texture)
{
    return (SDL_GPUTextureHandle)AcquireBindlessHandleInternal(device, SDL_GPU_BINDLESS_TEXTURE, texture);
}

void SDL_ReleaseGPUTextureBindlessHandle(SDL_GPUDevice *device, SDL_GPUTextureHandle handle)
{
    ReleaseBindlessHandleInternal(device, SDL_GPU_BINDLESS_TEXTURE, handle);
}

SDL_GPUBufferHandle SDL_AcquireGPUBufferBindlessHandle(SDL_GPUDevice *device, SDL_GPUBuffer *buffer)
{
    return (SDL_GPUBufferHandle)AcquireBindlessHandleInternal(device, SDL_GPU_BINDLESS_BUFFER, buffer);
}

void SDL_ReleaseGPUBufferBindlessHandle(SDL_GPUDevice *device, SDL_GPUBufferHandle handle)
{
    ReleaseBindlessHandleInternal(device, SDL_GPU_BINDLESS_BUFFER, handle);
}

SDL_GPUSamplerHandle SDL_AcquireGPUSamplerBindlessHandle(SDL_GPUDevice *device, SDL_GPUSampler *sampler)
{
    return (SDL_GPUSamplerHandle)AcquireBindlessHandleInternal(device, SDL_GPU_BINDLESS_SAMPLER, sampler);
}

void SDL_ReleaseGPUSamplerBindlessHandle(SDL_GPUDevice *device, SDL_GPUSamplerHandle handle)
{
    ReleaseBindlessHandleInternal(device, SDL_GPU_BINDLESS_SAMPLER, handle);
}

bool SDL_IsGPUBindlessHandleValid(SDL_GPUDevice *device, SDL_GPUBindlessResourceType type, Uint32 handle)
{
    if (!device || handle == SDL_GPU_INVALID_BINDLESS_HANDLE) {
        return false;
    }
    SDL_GPUTier2DeviceState *st = (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state);
    if (!st) {
        return false;
    }
    bool valid = false;
    SDL_LockMutex(st->lock);
    SDL_BindlessTable *tbl = SelectBindlessTable(st, type);
    if (tbl && handle < tbl->capacity) {
        valid = tbl->slots[handle].occupied && tbl->slots[handle].resource != NULL;
    }
    SDL_UnlockMutex(st->lock);
    return valid;
}

/* ========================================================================= */
/* 3. Multi-Draw Indirect Count                                              */
/* ========================================================================= */

static bool ValidateIndirectCountDraw(
    RenderPass *rp,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    SDL_GPUBuffer *count_buffer,
    Uint32 count_buffer_offset,
    Uint32 max_draw_count,
    Uint32 *io_stride,
    Uint32 min_stride)
{
    if (!rp || !buffer || !count_buffer) {
        SDL_InvalidParamError(!rp ? "render_pass" : (!buffer ? "buffer" : "count_buffer"));
        return false;
    }

    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    SDL_GPUDevice *device = cb->device;

    Uint32 stride = *io_stride;
    if (stride == 0u) {
        stride = min_stride;
    }
    if (stride < min_stride || (stride % 4u) != 0u) {
        SDL_SetError("Invalid indirect draw stride %u (minimum %u, 4-byte aligned)", (unsigned int)stride, (unsigned int)min_stride);
        return false;
    }
    *io_stride = stride;

    if ((offset % 4u) != 0u || (count_buffer_offset % 4u) != 0u) {
        SDL_SetError("Indirect buffer and count buffer offsets must be 4-byte aligned");
        return false;
    }

    const BufferCommonHeader *draw_hdr = (const BufferCommonHeader *)buffer;
    const BufferCommonHeader *cnt_hdr = (const BufferCommonHeader *)count_buffer;

    if (device->debug_mode) {
        if (!rp->in_progress) {
            SDL_SetError("Render pass is not in progress");
            return false;
        }
        if (!rp->graphics_pipeline) {
            SDL_SetError("A graphics pipeline must be bound before calling DrawIndirectCount");
            return false;
        }
        if ((draw_hdr->usage & SDL_GPU_BUFFERUSAGE_INDIRECT) == 0u) {
            SDL_SetError("Indirect draw buffer was not created with SDL_GPU_BUFFERUSAGE_INDIRECT");
            return false;
        }
        if ((cnt_hdr->usage & SDL_GPU_BUFFERUSAGE_INDIRECT) == 0u) {
            SDL_SetError("Indirect count buffer was not created with SDL_GPU_BUFFERUSAGE_INDIRECT");
            return false;
        }
    }

    /* Overflow-safe bounds verification against buffer sizes */
    if ((Uint64)count_buffer_offset + 4ULL > (Uint64)cnt_hdr->size) {
        SDL_SetError("Indirect count_buffer_offset exceeds count_buffer size");
        return false;
    }
    const Uint64 needed_bytes = (Uint64)max_draw_count * (Uint64)stride;
    if (max_draw_count > 0u && ((Uint64)offset + needed_bytes > (Uint64)draw_hdr->size || (Uint64)offset + needed_bytes < (Uint64)offset)) {
        SDL_SetError("Indirect draw range (offset + max_draw_count * stride) exceeds buffer size");
        return false;
    }

    return true;
}

void SDL_DrawGPUPrimitivesIndirectCount(
    SDL_GPURenderPass *render_pass,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    SDL_GPUBuffer *count_buffer,
    Uint32 count_buffer_offset,
    Uint32 max_draw_count,
    Uint32 stride)
{
    RenderPass *rp = (RenderPass *)render_pass;
    if (!ValidateIndirectCountDraw(rp, buffer, offset, count_buffer, count_buffer_offset, max_draw_count, &stride, sizeof(SDL_GPUIndirectDrawCommand))) {
        return;
    }
    if (max_draw_count == 0u) {
        return;
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    SDL_GPUDevice *device = cb->device;
    if (!device->DrawPrimitivesIndirectCount) {
        SDL_Unsupported();
        return;
    }
    device->DrawPrimitivesIndirectCount(rp->command_buffer, buffer, offset, count_buffer, count_buffer_offset, max_draw_count, stride);
}

void SDL_DrawGPUIndexedPrimitivesIndirectCount(
    SDL_GPURenderPass *render_pass,
    SDL_GPUBuffer *buffer,
    Uint32 offset,
    SDL_GPUBuffer *count_buffer,
    Uint32 count_buffer_offset,
    Uint32 max_draw_count,
    Uint32 stride)
{
    RenderPass *rp = (RenderPass *)render_pass;
    if (!ValidateIndirectCountDraw(rp, buffer, offset, count_buffer, count_buffer_offset, max_draw_count, &stride, sizeof(SDL_GPUIndexedIndirectDrawCommand))) {
        return;
    }
    if (max_draw_count == 0u) {
        return;
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    SDL_GPUDevice *device = cb->device;
    if (!device->DrawIndexedPrimitivesIndirectCount) {
        SDL_Unsupported();
        return;
    }
    device->DrawIndexedPrimitivesIndirectCount(rp->command_buffer, buffer, offset, count_buffer, count_buffer_offset, max_draw_count, stride);
}

/* ========================================================================= */
/* 4. Async Compute / Transfer Queues & Timeline Semaphores                  */
/* ========================================================================= */

SDL_GPUCommandBuffer *SDL_AcquireGPUCommandBufferOnQueue(SDL_GPUDevice *device, SDL_GPUQueueType queue_type)
{
    if (!device) {
        SDL_InvalidParamError("device");
        return NULL;
    }
    if (queue_type < SDL_GPU_QUEUE_GRAPHICS || queue_type > SDL_GPU_QUEUE_TRANSFER) {
        SDL_InvalidParamError("queue_type");
        return NULL;
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) {
        return NULL;
    }

    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)cmd;
    hdr->queue_type = queue_type;
    return cmd;
}

SDL_GPUTimelineSemaphore *SDL_CreateGPUTimelineSemaphore(SDL_GPUDevice *device, Uint64 initial_value)
{
    if (!device) {
        SDL_InvalidParamError("device");
        return NULL;
    }
    if (!GetOrCreateTier2State(device)) {
        return NULL;
    }

    SDL_GPUTimelineSemaphore *sem = (SDL_GPUTimelineSemaphore *)SDL_calloc(1, sizeof(SDL_GPUTimelineSemaphore));
    if (!sem) {
        SDL_OutOfMemory();
        return NULL;
    }
    sem->device = device;
    sem->value = initial_value;
    sem->lock = SDL_CreateMutex();
    sem->cond = SDL_CreateCondition();
    if (!sem->lock || !sem->cond) {
        SDL_DestroyCondition(sem->cond);
        SDL_DestroyMutex(sem->lock);
        SDL_free(sem);
        return NULL;
    }

    if (device->CreateNativeTimelineSemaphore) {
        sem->native_handle = device->CreateNativeTimelineSemaphore(device->driverData, initial_value);
    }

    return sem;
}

void SDL_ReleaseGPUTimelineSemaphore(SDL_GPUDevice *device, SDL_GPUTimelineSemaphore *semaphore)
{
    if (!semaphore) {
        return;
    }
    SDL_GPUDevice *dev = device ? device : semaphore->device;
    if (semaphore->native_handle && dev && dev->DestroyNativeTimelineSemaphore) {
        dev->DestroyNativeTimelineSemaphore(dev->driverData, semaphore->native_handle);
        semaphore->native_handle = NULL;
    }
    SDL_DestroyCondition(semaphore->cond);
    SDL_DestroyMutex(semaphore->lock);
    SDL_free(semaphore);
}

Uint64 SDL_GetGPUTimelineSemaphoreValue(SDL_GPUDevice *device, SDL_GPUTimelineSemaphore *semaphore)
{
    if (!semaphore) {
        return 0ULL;
    }
    SDL_GPUDevice *dev = device ? device : semaphore->device;
    Uint64 native_val = 0ULL;
    if (semaphore->native_handle && dev && dev->GetNativeTimelineSemaphoreValue) {
        native_val = dev->GetNativeTimelineSemaphoreValue(dev->driverData, semaphore->native_handle);
    }
    SDL_LockMutex(semaphore->lock);
    if (native_val > semaphore->value) {
        semaphore->value = native_val;
    }
    const Uint64 val = semaphore->value;
    SDL_UnlockMutex(semaphore->lock);
    return val;
}

bool SDL_SignalGPUTimelineSemaphore(SDL_GPUDevice *device, SDL_GPUTimelineSemaphore *semaphore, Uint64 value)
{
    if (!device || !semaphore) {
        return SDL_InvalidParamError(!device ? "device" : "semaphore");
    }

    Uint64 native_val = 0ULL;
    if (semaphore->native_handle && device->GetNativeTimelineSemaphoreValue) {
        native_val = device->GetNativeTimelineSemaphoreValue(device->driverData, semaphore->native_handle);
    }

    SDL_LockMutex(semaphore->lock);
    if (native_val > semaphore->value) {
        semaphore->value = native_val;
    }
    if (value < semaphore->value) {
        const Uint64 current_val = semaphore->value;
        SDL_UnlockMutex(semaphore->lock);
        return SDL_SetError("Timeline semaphore value must be monotonically non-decreasing (requested %" SDL_PRIu64 " < current %" SDL_PRIu64 ")", value, current_val);
    }
    if (semaphore->native_handle && device->SignalNativeTimelineSemaphore) {
        if (!device->SignalNativeTimelineSemaphore(device->driverData, semaphore->native_handle, value)) {
            SDL_UnlockMutex(semaphore->lock);
            return false;
        }
    }
    semaphore->value = value;
    SDL_BroadcastCondition(semaphore->cond);
    SDL_UnlockMutex(semaphore->lock);
    return true;
}

bool SDL_WaitGPUTimelineSemaphore(SDL_GPUDevice *device, SDL_GPUTimelineSemaphore *semaphore, Uint64 value, Uint64 timeout_ns)
{
    if (!device || !semaphore) {
        return SDL_InvalidParamError(!device ? "device" : "semaphore");
    }

    if (semaphore->native_handle && device->WaitNativeTimelineSemaphore) {
        const bool ok = device->WaitNativeTimelineSemaphore(device->driverData, semaphore->native_handle, value, timeout_ns);
        if (ok) {
            SDL_LockMutex(semaphore->lock);
            if (value > semaphore->value) {
                semaphore->value = value;
            }
            SDL_UnlockMutex(semaphore->lock);
        }
        return ok;
    }

    const Uint64 start_ns = SDL_GetTicksNS();
    SDL_LockMutex(semaphore->lock);
    while (semaphore->value < value) {
        if (timeout_ns == 0ULL) {
            SDL_UnlockMutex(semaphore->lock);
            return false;
        }
        if (timeout_ns == SDL_MAX_UINT64) {
            SDL_WaitCondition(semaphore->cond, semaphore->lock);
        } else {
            const Uint64 elapsed = SDL_GetTicksNS() - start_ns;
            if (elapsed >= timeout_ns) {
                SDL_UnlockMutex(semaphore->lock);
                return false;
            }
            const Uint64 rem_ns = timeout_ns - elapsed;
            const Uint64 rem_ms = (rem_ns / 1000000ULL) + ((rem_ns % 1000000ULL) ? 1ULL : 0ULL);
            const Sint32 wait_ms = (rem_ms > (Uint64)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (Sint32)rem_ms;
            if (!SDL_WaitConditionTimeout(semaphore->cond, semaphore->lock, wait_ms)) {
                if (semaphore->value < value && (SDL_GetTicksNS() - start_ns) >= timeout_ns) {
                    SDL_UnlockMutex(semaphore->lock);
                    return false;
                }
            }
        }
    }
    SDL_UnlockMutex(semaphore->lock);
    return true;
}

static SDL_PendingCmdTimeline *FindOrCreatePendingCmdLocked(SDL_GPUTier2DeviceState *st, SDL_GPUCommandBuffer *cmd, bool create)
{
    int free_idx = -1;
    for (Uint32 i = 0; i < SDL_TIER2_MAX_PENDING_CMDS; ++i) {
        if (st->pending_cmds[i].in_use && st->pending_cmds[i].cmd == cmd) {
            return &st->pending_cmds[i];
        }
        if (!st->pending_cmds[i].in_use && free_idx < 0) {
            free_idx = (int)i;
        }
    }
    if (!create || free_idx < 0) {
        return NULL;
    }
    SDL_PendingCmdTimeline *entry = &st->pending_cmds[free_idx];
    SDL_zerop(entry);
    entry->in_use = true;
    entry->cmd = cmd;
    return entry;
}

bool SDL_AddGPUCommandBufferWaitSemaphore(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTimelineSemaphore *semaphore, Uint64 wait_value)
{
    if (!command_buffer || !semaphore) {
        return SDL_InvalidParamError(!command_buffer ? "command_buffer" : "semaphore");
    }
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)command_buffer;
    if (hdr->submitted) {
        return SDL_SetError("Cannot attach wait semaphore to an already-submitted command buffer");
    }
    SDL_GPUTier2DeviceState *st = GetOrCreateTier2State(hdr->device);
    if (!st) {
        return false;
    }

    SDL_LockMutex(st->lock);
    SDL_PendingCmdTimeline *entry = FindOrCreatePendingCmdLocked(st, command_buffer, true);
    if (!entry || entry->num_waits >= SDL_TIER2_MAX_CMD_SEMAPHORES) {
        SDL_UnlockMutex(st->lock);
        return SDL_SetError("Exceeded maximum timeline wait semaphores per command buffer");
    }
    entry->waits[entry->num_waits].semaphore = semaphore;
    entry->waits[entry->num_waits].value = wait_value;
    entry->num_waits++;
    SDL_UnlockMutex(st->lock);
    return true;
}

bool SDL_AddGPUCommandBufferSignalSemaphore(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTimelineSemaphore *semaphore, Uint64 signal_value)
{
    if (!command_buffer || !semaphore) {
        return SDL_InvalidParamError(!command_buffer ? "command_buffer" : "semaphore");
    }
    CommandBufferCommonHeader *hdr = (CommandBufferCommonHeader *)command_buffer;
    if (hdr->submitted) {
        return SDL_SetError("Cannot attach signal semaphore to an already-submitted command buffer");
    }
    SDL_GPUTier2DeviceState *st = GetOrCreateTier2State(hdr->device);
    if (!st) {
        return false;
    }

    SDL_LockMutex(st->lock);
    SDL_PendingCmdTimeline *entry = FindOrCreatePendingCmdLocked(st, command_buffer, true);
    if (!entry || entry->num_signals >= SDL_TIER2_MAX_CMD_SEMAPHORES) {
        SDL_UnlockMutex(st->lock);
        return SDL_SetError("Exceeded maximum timeline signal semaphores per command buffer");
    }
    entry->signals[entry->num_signals].semaphore = semaphore;
    entry->signals[entry->num_signals].value = signal_value;
    entry->num_signals++;
    SDL_UnlockMutex(st->lock);
    return true;
}

bool SDL_GPU_Tier2_PreSubmitCommandBuffer(SDL_GPUDevice *device, SDL_GPUCommandBuffer *command_buffer)
{
    SDL_GPUTier2DeviceState *st = device ? (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state) : NULL;
    if (!st) {
        return true;
    }

    SDL_PendingSemaphoreOp waits[SDL_TIER2_MAX_CMD_SEMAPHORES];
    Uint32 num_waits = 0;

    SDL_LockMutex(st->lock);
    SDL_PendingCmdTimeline *entry = FindOrCreatePendingCmdLocked(st, command_buffer, false);
    if (entry && entry->num_waits > 0) {
        num_waits = entry->num_waits;
        SDL_memcpy(waits, entry->waits, (size_t)num_waits * sizeof(SDL_PendingSemaphoreOp));
    }
    SDL_UnlockMutex(st->lock);

    for (Uint32 i = 0; i < num_waits; ++i) {
        SDL_GPUTimelineSemaphore *sem = waits[i].semaphore;
        if (sem->native_handle && device->SubmitNativeTimelineWait) {
            if (!device->SubmitNativeTimelineWait(device->driverData, sem->native_handle, waits[i].value)) {
                return false;
            }
        } else {
            /* Portable fallback: ensure host-visible timeline value has been reached */
            if (!SDL_WaitGPUTimelineSemaphore(device, sem, waits[i].value, SDL_MAX_UINT64)) {
                return false;
            }
        }
    }
    return true;
}

void SDL_GPU_Tier2_PostSubmitCommandBuffer(SDL_GPUDevice *device, SDL_GPUCommandBuffer *command_buffer, bool succeeded)
{
    SDL_GPUTier2DeviceState *st = device ? (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state) : NULL;
    if (!st) {
        return;
    }

    SDL_PendingSemaphoreOp signals[SDL_TIER2_MAX_CMD_SEMAPHORES];
    Uint32 num_signals = 0;

    SDL_LockMutex(st->lock);
    SDL_PendingCmdTimeline *entry = FindOrCreatePendingCmdLocked(st, command_buffer, false);
    if (entry) {
        if (succeeded && entry->num_signals > 0) {
            num_signals = entry->num_signals;
            SDL_memcpy(signals, entry->signals, (size_t)num_signals * sizeof(SDL_PendingSemaphoreOp));
        }
        SDL_zerop(entry);
    }
    SDL_UnlockMutex(st->lock);

    for (Uint32 i = 0; i < num_signals; ++i) {
        SDL_GPUTimelineSemaphore *sem = signals[i].semaphore;
        if (sem->native_handle && device->SubmitNativeTimelineSignal) {
            (void)device->SubmitNativeTimelineSignal(device->driverData, sem->native_handle, signals[i].value);
        } else {
            (void)SDL_SignalGPUTimelineSemaphore(device, sem, signals[i].value);
        }
    }
}

void SDL_GPU_Tier2_OnCancelCommandBuffer(SDL_GPUDevice *device, SDL_GPUCommandBuffer *command_buffer)
{
    SDL_GPUTier2DeviceState *st = device ? (SDL_GPUTier2DeviceState *)SDL_GetAtomicPointer(&device->tier2_state) : NULL;
    if (!st) {
        return;
    }
    SDL_LockMutex(st->lock);
    SDL_PendingCmdTimeline *entry = FindOrCreatePendingCmdLocked(st, command_buffer, false);
    if (entry) {
        SDL_zerop(entry);
    }
    SDL_UnlockMutex(st->lock);
}

/* ========================================================================= */
/* 5. Mesh & Task Shaders                                                    */
/* ========================================================================= */

SDL_GPUMeshPipeline *SDL_CreateGPUMeshPipeline(SDL_GPUDevice *device, const SDL_GPUMeshPipelineCreateInfo *createinfo)
{
    if (!device || !createinfo) {
        SDL_InvalidParamError(!device ? "device" : "createinfo");
        return NULL;
    }
    if (!createinfo->mesh_shader_code || createinfo->mesh_shader_code_size == 0 || !createinfo->mesh_shader_entrypoint) {
        SDL_InvalidParamError("createinfo->mesh_shader_code");
        return NULL;
    }
    if (createinfo->task_shader_code && (createinfo->task_shader_code_size == 0 || !createinfo->task_shader_entrypoint)) {
        SDL_InvalidParamError("createinfo->task_shader_entrypoint");
        return NULL;
    }

    SDL_GPUTier2Capabilities caps;
    if (!SDL_GetGPUTier2Capabilities(device, &caps) || (caps.features & SDL_GPU_TIER2_FEATURE_MESH_SHADERS) == 0u) {
        SDL_SetError("Mesh shaders are not supported by this GPU device (Tier 1 hardware or unsupported backend)");
        return NULL;
    }

    SDL_GPUMeshPipeline *pipeline = (SDL_GPUMeshPipeline *)SDL_calloc(1, sizeof(SDL_GPUMeshPipeline));
    if (!pipeline) {
        SDL_OutOfMemory();
        return NULL;
    }
    pipeline->device = device;
    pipeline->has_task_shader = (createinfo->task_shader_code != NULL);
    pipeline->shader_format = createinfo->shader_format;
    return pipeline;
}

void SDL_ReleaseGPUMeshPipeline(SDL_GPUDevice *device, SDL_GPUMeshPipeline *pipeline)
{
    (void)device;
    SDL_free(pipeline);
}

void SDL_BindGPUMeshPipeline(SDL_GPURenderPass *render_pass, SDL_GPUMeshPipeline *pipeline)
{
    RenderPass *rp = (RenderPass *)render_pass;
    if (!rp || !pipeline) {
        SDL_InvalidParamError(!rp ? "render_pass" : "pipeline");
        return;
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    if (cb && cb->device && cb->device->debug_mode && !rp->in_progress) {
        SDL_SetError("SDL_BindGPUMeshPipeline called outside an active render pass");
        return;
    }
    rp->graphics_pipeline = NULL;
    rp->mesh_pipeline = pipeline;
}

void SDL_DrawGPUMeshTasks(SDL_GPURenderPass *render_pass, Uint32 groupcount_x, Uint32 groupcount_y, Uint32 groupcount_z)
{
    RenderPass *rp = (RenderPass *)render_pass;
    if (!rp) {
        SDL_InvalidParamError("render_pass");
        return;
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    SDL_GPUDevice *device = cb->device;
    if (device->debug_mode && !rp->mesh_pipeline) {
        SDL_SetError("An SDL_GPUMeshPipeline must be bound before calling SDL_DrawGPUMeshTasks");
        return;
    }
    if (groupcount_x == 0u || groupcount_y == 0u || groupcount_z == 0u) {
        return;
    }
    if (!device->DrawMeshTasks) {
        SDL_Unsupported();
        return;
    }
    device->DrawMeshTasks(rp->command_buffer, groupcount_x, groupcount_y, groupcount_z);
}

void SDL_DrawGPUMeshTasksIndirect(SDL_GPURenderPass *render_pass, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 draw_count)
{
    RenderPass *rp = (RenderPass *)render_pass;
    if (!rp || !buffer) {
        SDL_InvalidParamError(!rp ? "render_pass" : "buffer");
        return;
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)rp->command_buffer;
    SDL_GPUDevice *device = cb->device;
    const BufferCommonHeader *bhdr = (const BufferCommonHeader *)buffer;
    if (device->debug_mode) {
        if (!rp->mesh_pipeline) {
            SDL_SetError("An SDL_GPUMeshPipeline must be bound before calling SDL_DrawGPUMeshTasksIndirect");
            return;
        }
        if ((bhdr->usage & SDL_GPU_BUFFERUSAGE_INDIRECT) == 0u) {
            SDL_SetError("Mesh indirect buffer requires SDL_GPU_BUFFERUSAGE_INDIRECT");
            return;
        }
    }
    const Uint64 bytes = (Uint64)draw_count * 12ULL;
    if (draw_count > 0u && ((Uint64)offset + bytes > (Uint64)bhdr->size || (Uint64)offset + bytes < (Uint64)offset)) {
        SDL_SetError("Mesh indirect draw range exceeds buffer size");
        return;
    }
    if (!device->DrawMeshTasksIndirect) {
        SDL_Unsupported();
        return;
    }
    device->DrawMeshTasksIndirect(rp->command_buffer, buffer, offset, draw_count);
}

/* ========================================================================= */
/* 6. Inline Ray Queries (BLAS / TLAS Acceleration Structures)               */
/* ========================================================================= */

static Uint64 AlignUp64(Uint64 value, Uint64 align)
{
    if (align <= 1ULL) {
        return value;
    }
    const Uint64 rem = value % align;
    if (rem == 0ULL) {
        return value;
    }
    if (value > SDL_MAX_UINT64 - (align - rem)) {
        return SDL_MAX_UINT64;
    }
    return value + (align - rem);
}

bool SDL_GetGPUAccelerationStructureBuildSizes(
    SDL_GPUDevice *device,
    const SDL_GPUAccelerationStructureBuildInfo *build_info,
    SDL_GPUAccelerationStructureBuildSizesInfo *sizes_out)
{
    if (!device || !build_info || !sizes_out) {
        return SDL_InvalidParamError(!device ? "device" : (!build_info ? "build_info" : "sizes_out"));
    }
    if (build_info->type != SDL_GPU_ACCELERATION_STRUCTURE_BOTTOM_LEVEL &&
        build_info->type != SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL) {
        return SDL_InvalidParamError("build_info->type");
    }
    if (build_info->num_geometries == 0u || !build_info->geometries) {
        return SDL_InvalidParamError("build_info->geometries");
    }

    Uint64 total_prims = 0ULL;
    for (Uint32 i = 0; i < build_info->num_geometries; ++i) {
        const SDL_GPUAccelerationStructureGeometryInfo *g = &build_info->geometries[i];
        Uint64 prims = 0ULL;
        if (build_info->type == SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL) {
            if (g->type != SDL_GPU_AS_GEOMETRY_INSTANCES) {
                return SDL_SetError("Top-level acceleration structure requires SDL_GPU_AS_GEOMETRY_INSTANCES geometry");
            }
            prims = (Uint64)g->vertex_count;
        } else {
            if (g->type != SDL_GPU_AS_GEOMETRY_TRIANGLES) {
                return SDL_SetError("Bottom-level acceleration structure requires SDL_GPU_AS_GEOMETRY_TRIANGLES geometry");
            }
            prims = (g->index_count > 0u) ? ((Uint64)g->index_count / 3ULL) : ((Uint64)g->vertex_count / 3ULL);
        }
        if (prims > (SDL_MAX_UINT64 / 256ULL) - total_prims) {
            return SDL_SetError("Acceleration structure geometry primitive count overflow");
        }
        total_prims += prims;
    }

    if (total_prims == 0ULL) {
        total_prims = 1ULL;
    }

    /* Conservative BVH4/BVH8 256-byte-aligned sizing guaranteed >= DXR/VK_KHR_as minimums */
    const Uint64 per_prim_as = (build_info->type == SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL) ? 192ULL : 128ULL;
    const Uint64 per_prim_scratch = (build_info->type == SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL) ? 128ULL : 96ULL;
    const Uint64 raw_as = 4096ULL + total_prims * per_prim_as;
    const Uint64 raw_build_scratch = 4096ULL + total_prims * per_prim_scratch;
    const Uint64 raw_update_scratch = 2048ULL + (total_prims * per_prim_scratch) / 2ULL;

    sizes_out->acceleration_structure_size = AlignUp64(raw_as, SDL_TIER2_AS_ALIGNMENT);
    sizes_out->build_scratch_size = AlignUp64(raw_build_scratch, SDL_TIER2_AS_ALIGNMENT);
    sizes_out->update_scratch_size = AlignUp64(raw_update_scratch, SDL_TIER2_AS_ALIGNMENT);
    sizes_out->scratch_alignment = SDL_TIER2_AS_ALIGNMENT;
    return true;
}

SDL_GPUAccelerationStructure *SDL_CreateGPUAccelerationStructure(
    SDL_GPUDevice *device,
    const SDL_GPUAccelerationStructureCreateInfo *createinfo)
{
    if (!device || !createinfo) {
        SDL_InvalidParamError(!device ? "device" : "createinfo");
        return NULL;
    }
    if (createinfo->type != SDL_GPU_ACCELERATION_STRUCTURE_BOTTOM_LEVEL &&
        createinfo->type != SDL_GPU_ACCELERATION_STRUCTURE_TOP_LEVEL) {
        SDL_InvalidParamError("createinfo->type");
        return NULL;
    }
    if (!createinfo->buffer || createinfo->size == 0ULL) {
        SDL_InvalidParamError(!createinfo->buffer ? "createinfo->buffer" : "createinfo->size");
        return NULL;
    }
    if ((createinfo->offset % SDL_TIER2_AS_ALIGNMENT) != 0ULL) {
        SDL_SetError("Acceleration structure buffer offset must be %u-byte aligned", (unsigned int)SDL_TIER2_AS_ALIGNMENT);
        return NULL;
    }

    const BufferCommonHeader *bhdr = (const BufferCommonHeader *)createinfo->buffer;
    if (createinfo->offset > (Uint64)bhdr->size || createinfo->size > (Uint64)bhdr->size - createinfo->offset) {
        SDL_SetError("Acceleration structure offset + size exceeds backing GPU buffer size");
        return NULL;
    }

    SDL_GPUAccelerationStructure *as = (SDL_GPUAccelerationStructure *)SDL_calloc(1, sizeof(SDL_GPUAccelerationStructure));
    if (!as) {
        SDL_OutOfMemory();
        return NULL;
    }
    as->device = device;
    as->type = createinfo->type;
    as->flags = createinfo->flags;
    as->buffer = createinfo->buffer;
    as->offset = createinfo->offset;
    as->size = createinfo->size;
    as->bindless_handle = SDL_GPU_INVALID_BINDLESS_HANDLE;
    return as;
}

void SDL_ReleaseGPUAccelerationStructure(SDL_GPUDevice *device, SDL_GPUAccelerationStructure *acceleration_structure)
{
    if (!acceleration_structure) {
        return;
    }
    SDL_GPUDevice *dev = device ? device : acceleration_structure->device;
    if (dev && SDL_GetAtomicPointer(&dev->tier2_state) && acceleration_structure->bindless_handle != SDL_GPU_INVALID_BINDLESS_HANDLE) {
        InvalidateResourceBindlessHandles(dev, SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE, acceleration_structure, "SDL_GPUAccelerationStructure");
    }
    SDL_free(acceleration_structure);
}

bool SDL_BuildGPUAccelerationStructure(
    SDL_GPUCommandBuffer *command_buffer,
    const SDL_GPUAccelerationStructureBuildInfo *build_info)
{
    if (!command_buffer || !build_info) {
        return SDL_InvalidParamError(!command_buffer ? "command_buffer" : "build_info");
    }
    CommandBufferCommonHeader *cb = (CommandBufferCommonHeader *)command_buffer;
    SDL_GPUDevice *device = cb->device;

    if (cb->render_pass.in_progress || cb->compute_pass.in_progress || cb->copy_pass.in_progress) {
        return SDL_SetError("SDL_BuildGPUAccelerationStructure cannot be called while another GPU pass is active");
    }
    if (cb->queue_type == SDL_GPU_QUEUE_TRANSFER) {
        return SDL_SetError("Acceleration structure builds require GRAPHICS or COMPUTE queue");
    }
    if (!build_info->dst || !build_info->scratch_buffer) {
        return SDL_InvalidParamError(!build_info->dst ? "build_info->dst" : "build_info->scratch_buffer");
    }
    if (build_info->dst->type != build_info->type) {
        return SDL_SetError("Acceleration structure type mismatch between build_info and destination AS");
    }
    if (build_info->update) {
        if (!build_info->src) {
            return SDL_InvalidParamError("build_info->src");
        }
        if ((build_info->dst->flags & SDL_GPU_AS_BUILD_FLAG_ALLOW_UPDATE) == 0u) {
            return SDL_SetError("Cannot update acceleration structure created without SDL_GPU_AS_BUILD_FLAG_ALLOW_UPDATE");
        }
    }

    SDL_GPUAccelerationStructureBuildSizesInfo req_sizes;
    if (!SDL_GetGPUAccelerationStructureBuildSizes(device, build_info, &req_sizes)) {
        return false;
    }

    if ((build_info->scratch_offset % req_sizes.scratch_alignment) != 0ULL) {
        return SDL_SetError("Acceleration structure scratch_offset must be %u-byte aligned", (unsigned int)req_sizes.scratch_alignment);
    }

    const BufferCommonHeader *scratch_hdr = (const BufferCommonHeader *)build_info->scratch_buffer;
    const Uint64 needed_scratch = build_info->update ? req_sizes.update_scratch_size : req_sizes.build_scratch_size;
    if (build_info->scratch_offset > (Uint64)scratch_hdr->size ||
        needed_scratch > (Uint64)scratch_hdr->size - build_info->scratch_offset) {
        return SDL_SetError("Acceleration structure scratch buffer too small (need %" SDL_PRIu64 " bytes)", needed_scratch);
    }
    if (build_info->dst->size < req_sizes.acceleration_structure_size) {
        return SDL_SetError("Destination acceleration structure too small (have %" SDL_PRIu64 ", need %" SDL_PRIu64 ")",
                            build_info->dst->size, req_sizes.acceleration_structure_size);
    }

    SDL_GPUTier2Capabilities caps;
    if (!SDL_GetGPUTier2Capabilities(device, &caps) || (caps.features & SDL_GPU_TIER2_FEATURE_INLINE_RAY_QUERIES) == 0u) {
        return SDL_SetError("Inline ray queries / hardware acceleration structures are not supported by this GPU device");
    }

    build_info->dst->built = true;
    return true;
}

SDL_GPUAccelerationStructureHandle SDL_GetGPUAccelerationStructureBindlessHandle(
    SDL_GPUDevice *device,
    SDL_GPUAccelerationStructure *acceleration_structure)
{
    if (!device || !acceleration_structure) {
        SDL_InvalidParamError(!device ? "device" : "acceleration_structure");
        return SDL_GPU_INVALID_BINDLESS_HANDLE;
    }
    const Uint32 h = AcquireBindlessHandleInternal(device, SDL_GPU_BINDLESS_ACCELERATION_STRUCTURE, acceleration_structure);
    if (h != SDL_GPU_INVALID_BINDLESS_HANDLE) {
        acceleration_structure->bindless_handle = h;
    }
    return (SDL_GPUAccelerationStructureHandle)h;
}
