/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The code that all GPU drivers share, with a driver that only remembers what it was asked to draw */
#include "SDL_internal.h"

#include "gpu/SDL_sysgpu.h"

#include "regression.h"
#include "../../testautomation_memory.h"

#define DRIVER_NAME "private"

typedef struct FakePipeline
{
    GraphicsPipelineCommonHeader header;
    SDL_GPUTextureFormat format;
    SDL_GPUShader *fragment_shader;
} FakePipeline;

typedef struct FakeComputePipeline
{
    ComputePipelineCommonHeader header;
} FakeComputePipeline;

typedef struct FakeBuffer
{
    BufferCommonHeader header;
} FakeBuffer;

typedef struct FakeCommandBuffer
{
    CommandBufferCommonHeader common;

    int num_viewports; /* that were set */
    int num_scissors;

    FakePipeline *pipeline; /* bound now */
    SDL_GPUTextureSamplerBinding source;
    BlitFragmentUniforms uniforms;

    int num_draws;
    int num_backend_calls;
    FakePipeline *drawn_pipeline; /* used by the last draw */
} FakeCommandBuffer;

/* Like the drivers for D3D12, Metal and WebGPU, this one blits by drawing with pipelines that it keeps */
static struct
{
    int linear_sampler;
    int nearest_sampler;
    int vertex_shader;
    int blit_shaders[SDL_GPU_TEXTURETYPE_CUBE_ARRAY + 1]; /* one for each type of source texture */
    int created_shader;
    SDL_GPUShaderCreateInfo2 shader_info; /* of the last created shader */

    FakePipeline pipelines[16];
    SDL_AtomicInt num_pipelines;

    BlitPipelineCacheEntry *blit_pipelines;
    Uint32 blit_pipeline_count;
    Uint32 blit_pipeline_capacity;

    int fake_swapchain_texture;
    int fake_fences[2];
    bool wait_fences_result;
    bool wait_swapchain_result;
    bool acquire_swapchain_result;
    bool acquire_swapchain_gives_texture;
    Sint32 last_wait_fences_timeout;
    bool last_wait_fences_all;
    Uint32 last_wait_fences_count;
    Sint32 last_wait_swapchain_timeout;
    Sint32 last_acquire_swapchain_timeout;
    int wait_fences_calls;
    int wait_swapchain_calls;
    int acquire_swapchain_calls;
} driver;

static bool Fake_SupportsTextureFormat(SDL_GPURenderer *renderer, SDL_GPUTextureFormat format, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage)
{
    return true;
}

static SDL_GPUShader *Fake_CreateShader(SDL_GPURenderer *renderer, const SDL_GPUShaderCreateInfo2 *info)
{
    driver.shader_info = *info;
    return (SDL_GPUShader *)&driver.created_shader;
}

static SDL_GPUGraphicsPipeline *Fake_CreateGraphicsPipeline(SDL_GPURenderer *renderer, const SDL_GPUGraphicsPipelineCreateInfo *info)
{
    const int i = SDL_AddAtomicInt(&driver.num_pipelines, 1);
    FakePipeline *pipeline;

    REQUIRE(i < SDL_arraysize(driver.pipelines));
    pipeline = &driver.pipelines[i];
    pipeline->header.num_fragment_samplers = info->fragment_shader ? 1 : 0;
    pipeline->header.num_fragment_uniform_buffers = info->fragment_shader ? 1 : 0;
    pipeline->format = (info->target_info.num_color_targets > 0) ? info->target_info.color_target_descriptions[0].format : SDL_GPU_TEXTUREFORMAT_INVALID;
    pipeline->fragment_shader = info->fragment_shader;
    return (SDL_GPUGraphicsPipeline *)pipeline;
}

static SDL_GPUTexture *Fake_CreateTexture(SDL_GPURenderer *renderer, const SDL_GPUTextureCreateInfo *info)
{
    TextureCommonHeader *texture = (TextureCommonHeader *)SDL_calloc(1, sizeof(*texture));
    REQUIRE(texture != NULL);
    texture->info = *info;
    return (SDL_GPUTexture *)texture;
}

static void Fake_ReleaseTexture(SDL_GPURenderer *renderer, SDL_GPUTexture *texture)
{
    SDL_free(texture);
}

static SDL_GPUBuffer *Fake_CreateBuffer(SDL_GPURenderer *renderer, SDL_GPUBufferUsageFlags usage, Uint32 size, const char *debug_name, SDL_PropertiesID props)
{
    (void)props;
    FakeBuffer *buffer = (FakeBuffer *)SDL_calloc(1, sizeof(*buffer));
    REQUIRE(buffer != NULL);
    return (SDL_GPUBuffer *)buffer;
}

static void Fake_ReleaseBuffer(SDL_GPURenderer *renderer, SDL_GPUBuffer *buffer)
{
    SDL_free(buffer);
}

static SDL_GPUTransferBuffer *Fake_CreateTransferBuffer(SDL_GPURenderer *renderer, SDL_GPUTransferBufferUsage usage, Uint32 size, const char *debug_name)
{
    FakeBuffer *buffer = (FakeBuffer *)SDL_calloc(1, sizeof(*buffer));
    REQUIRE(buffer != NULL);
    return (SDL_GPUTransferBuffer *)buffer;
}

static void Fake_ReleaseTransferBuffer(SDL_GPURenderer *renderer, SDL_GPUTransferBuffer *buffer)
{
    SDL_free(buffer);
}

static SDL_GPUComputePipeline *Fake_CreateComputePipeline(SDL_GPURenderer *renderer, const SDL_GPUComputePipelineCreateInfo *info)
{
    FakeComputePipeline *pipeline = (FakeComputePipeline *)SDL_calloc(1, sizeof(*pipeline));
    REQUIRE(pipeline != NULL);
    pipeline->header.numSamplers = info->num_samplers;
    pipeline->header.numReadonlyStorageTextures = info->num_readonly_storage_textures;
    pipeline->header.numReadonlyStorageBuffers = info->num_readonly_storage_buffers;
    pipeline->header.numReadWriteStorageTextures = info->num_readwrite_storage_textures;
    pipeline->header.numReadWriteStorageBuffers = info->num_readwrite_storage_buffers;
    pipeline->header.numUniformBuffers = info->num_uniform_buffers;
    return (SDL_GPUComputePipeline *)pipeline;
}

static void Fake_ReleaseComputePipeline(SDL_GPURenderer *renderer, SDL_GPUComputePipeline *pipeline)
{
    SDL_free(pipeline);
}

static void Fake_ReleaseGraphicsPipeline(SDL_GPURenderer *renderer, SDL_GPUGraphicsPipeline *pipeline)
{
}

typedef struct FakePipelineCache
{
    size_t initial_size;
    Uint8 fingerprint[32];
} FakePipelineCache;

static SDL_GPUPipelineCache *Fake_CreatePipelineCache(SDL_GPURenderer *renderer, const SDL_GPUPipelineCacheCreateInfo *createinfo)
{
    FakePipelineCache *cache = (FakePipelineCache *)SDL_calloc(1, sizeof(*cache));
    REQUIRE(cache != NULL);
    cache->initial_size = createinfo->initial_data_size;
    return (SDL_GPUPipelineCache *)cache;
}

static void *Fake_GetPipelineCacheData(SDL_GPURenderer *renderer, SDL_GPUPipelineCache *pipelineCache, size_t *dataSize)
{
    FakePipelineCache *cache = (FakePipelineCache *)pipelineCache;
    static const Uint8 sample_payload[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
    return SDL_GPU_PackPipelineCacheBlob(SDL_GPU_PIPELINECACHE_BACKEND_VULK, cache->fingerprint, sample_payload, sizeof(sample_payload), dataSize);
}

static void Fake_ReleasePipelineCache(SDL_GPURenderer *renderer, SDL_GPUPipelineCache *pipelineCache)
{
    SDL_free(pipelineCache);
}

static SDL_GPUCommandBuffer *Fake_AcquireCommandBuffer(SDL_GPURenderer *renderer)
{
    return (SDL_GPUCommandBuffer *)SDL_calloc(1, sizeof(FakeCommandBuffer));
}

static bool Fake_Submit(SDL_GPUCommandBuffer *command_buffer)
{
    SDL_free(command_buffer);
    return true;
}

static bool Fake_Cancel(SDL_GPUCommandBuffer *command_buffer)
{
    SDL_free(command_buffer);
    return true;
}

static bool Fake_WaitForSwapchainTimeout(SDL_GPURenderer *renderer, SDL_Window *window, Sint32 timeoutMS)
{
    (void)renderer;
    (void)window;
    driver.last_wait_swapchain_timeout = timeoutMS;
    ++driver.wait_swapchain_calls;
    if (!driver.wait_swapchain_result) {
        SDL_ClearError();
    }
    return driver.wait_swapchain_result;
}

static bool Fake_WaitAndAcquireSwapchainTextureTimeout(
    SDL_GPUCommandBuffer *command_buffer,
    SDL_Window *window,
    SDL_GPUTexture **swapchain_texture,
    Uint32 *swapchain_texture_width,
    Uint32 *swapchain_texture_height,
    Sint32 timeoutMS)
{
    (void)command_buffer;
    (void)window;
    driver.last_acquire_swapchain_timeout = timeoutMS;
    ++driver.acquire_swapchain_calls;
    if (driver.acquire_swapchain_result && driver.acquire_swapchain_gives_texture) {
        *swapchain_texture = (SDL_GPUTexture *)&driver.fake_swapchain_texture;
        if (swapchain_texture_width) {
            *swapchain_texture_width = 320;
        }
        if (swapchain_texture_height) {
            *swapchain_texture_height = 200;
        }
    } else {
        *swapchain_texture = NULL;
        if (swapchain_texture_width) {
            *swapchain_texture_width = 0;
        }
        if (swapchain_texture_height) {
            *swapchain_texture_height = 0;
        }
    }
    return driver.acquire_swapchain_result;
}

static bool Fake_WaitForFencesTimeout(
    SDL_GPURenderer *renderer,
    bool wait_all,
    SDL_GPUFence *const *fences,
    Uint32 num_fences,
    Sint32 timeoutMS)
{
    (void)renderer;
    (void)fences;
    driver.last_wait_fences_all = wait_all;
    driver.last_wait_fences_count = num_fences;
    driver.last_wait_fences_timeout = timeoutMS;
    ++driver.wait_fences_calls;
    if (!driver.wait_fences_result) {
        SDL_ClearError();
    }
    return driver.wait_fences_result;
}

static void Fake_BeginRenderPass(SDL_GPUCommandBuffer *command_buffer, const SDL_GPURenderPassInfo *info)
{
    ((FakeCommandBuffer *)command_buffer)->pipeline = NULL;
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_EndRenderPass(SDL_GPUCommandBuffer *command_buffer)
{
}

static void Fake_BeginComputePass(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUComputePassInfo *info)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_EndComputePass(SDL_GPUCommandBuffer *command_buffer)
{
}

static void Fake_BeginCopyPass(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUCopyPassInfo *info)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_EndCopyPass(SDL_GPUCommandBuffer *command_buffer)
{
}

static void Fake_SetViewport(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUViewport *viewport)
{
    ++((FakeCommandBuffer *)command_buffer)->num_viewports;
}

static void Fake_SetScissor(SDL_GPUCommandBuffer *command_buffer, const SDL_Rect *scissor)
{
    ++((FakeCommandBuffer *)command_buffer)->num_scissors;
}

static void Fake_BindGraphicsPipeline(SDL_GPUCommandBuffer *command_buffer, SDL_GPUGraphicsPipeline *pipeline)
{
    ((FakeCommandBuffer *)command_buffer)->pipeline = (FakePipeline *)pipeline;
}

static void Fake_BindComputePipeline(SDL_GPUCommandBuffer *command_buffer, SDL_GPUComputePipeline *pipeline)
{
}

static void Fake_BindVertexBuffers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, const SDL_GPUBufferBinding *bindings, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindIndexBuffer(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUBufferBinding *binding, SDL_GPUIndexElementSize index_element_size)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindVertexSamplers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindVertexStorageTextures(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUTexture *const *textures, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindVertexStorageBuffers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUBuffer *const *buffers, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindFragmentSamplers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 num_bindings)
{
    REQUIRE(first_slot == 0 && num_bindings == 1);
    ((FakeCommandBuffer *)command_buffer)->source = bindings[0];
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindFragmentStorageTextures(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUTexture *const *textures, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindFragmentStorageBuffers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUBuffer *const *buffers, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindComputeSamplers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindComputeStorageTextures(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUTexture *const *textures, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_BindComputeStorageBuffers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, SDL_GPUBuffer *const *buffers, Uint32 num_bindings)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_DrawPrimitivesIndirect(SDL_GPUCommandBuffer *command_buffer, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 draw_count)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_DrawIndexedPrimitivesIndirect(SDL_GPUCommandBuffer *command_buffer, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 draw_count)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_DispatchComputeIndirect(SDL_GPUCommandBuffer *command_buffer, SDL_GPUBuffer *buffer, Uint32 offset)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_UploadToTexture(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUTextureTransferInfo *source, const SDL_GPUTextureRegion *destination, bool cycle)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_UploadToBuffer(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUTransferBufferLocation *source, const SDL_GPUBufferRegion *destination, bool cycle)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_DownloadFromTexture(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUTextureRegion *source, const SDL_GPUTextureTransferInfo *destination)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_DownloadFromBuffer(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUBufferRegion *source, const SDL_GPUTransferBufferLocation *destination)
{
    ++((FakeCommandBuffer *)command_buffer)->num_backend_calls;
}

static void Fake_PushFragmentUniformData(SDL_GPUCommandBuffer *command_buffer, Uint32 slot, const void *data, Uint32 length)
{
    REQUIRE(slot == 0 && length == sizeof(BlitFragmentUniforms));
    SDL_memcpy(&((FakeCommandBuffer *)command_buffer)->uniforms, data, length);
}

static void Fake_DrawPrimitives(SDL_GPUCommandBuffer *command_buffer, Uint32 num_vertices, Uint32 num_instances, Uint32 first_vertex, Uint32 first_instance)
{
    FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    ++fake_buffer->num_draws;
    fake_buffer->drawn_pipeline = fake_buffer->pipeline;
}

#define BLIT_SHADER(type) ((SDL_GPUShader *)&driver.blit_shaders[type])

static void Fake_Blit(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUBlitInfo *info)
{
    SDL_GPU_BlitCommon(
        command_buffer,
        info,
        (SDL_GPUSampler *)&driver.linear_sampler,
        (SDL_GPUSampler *)&driver.nearest_sampler,
        (SDL_GPUShader *)&driver.vertex_shader,
        BLIT_SHADER(SDL_GPU_TEXTURETYPE_2D),
        BLIT_SHADER(SDL_GPU_TEXTURETYPE_2D_ARRAY),
        BLIT_SHADER(SDL_GPU_TEXTURETYPE_3D),
        BLIT_SHADER(SDL_GPU_TEXTURETYPE_CUBE),
        BLIT_SHADER(SDL_GPU_TEXTURETYPE_CUBE_ARRAY),
        &driver.blit_pipelines,
        &driver.blit_pipeline_count,
        &driver.blit_pipeline_capacity);
}

static void Fake_DestroyDevice(SDL_GPUDevice *device)
{
    SDL_free(driver.blit_pipelines);
    SDL_free(device);
}

static bool Fake_PrepareDriver(SDL_VideoDevice *video, SDL_PropertiesID props)
{
    return true;
}

static SDL_GPUDevice *Fake_CreateDevice(bool debug_mode, bool prefer_low_power, SDL_PropertiesID props)
{
    SDL_GPUDevice *result = (SDL_GPUDevice *)SDL_calloc(1, sizeof(*result));
    if (!result) {
        return NULL;
    }

    SDL_zero(driver);
    driver.blit_pipeline_capacity = 2;
    driver.blit_pipelines = (BlitPipelineCacheEntry *)SDL_calloc(driver.blit_pipeline_capacity, sizeof(*driver.blit_pipelines));
    if (!driver.blit_pipelines) {
        SDL_free(result);
        return NULL;
    }

    ASSIGN_DRIVER_FUNC(AcquireCommandBuffer, Fake)
    ASSIGN_DRIVER_FUNC(BeginComputePass, Fake)
    ASSIGN_DRIVER_FUNC(BeginCopyPass, Fake)
    ASSIGN_DRIVER_FUNC(BeginRenderPass, Fake)
    ASSIGN_DRIVER_FUNC(BindComputePipeline, Fake)
    ASSIGN_DRIVER_FUNC(BindComputeSamplers, Fake)
    ASSIGN_DRIVER_FUNC(BindComputeStorageBuffers, Fake)
    ASSIGN_DRIVER_FUNC(BindComputeStorageTextures, Fake)
    ASSIGN_DRIVER_FUNC(BindFragmentSamplers, Fake)
    ASSIGN_DRIVER_FUNC(BindFragmentStorageBuffers, Fake)
    ASSIGN_DRIVER_FUNC(BindFragmentStorageTextures, Fake)
    ASSIGN_DRIVER_FUNC(BindGraphicsPipeline, Fake)
    ASSIGN_DRIVER_FUNC(BindIndexBuffer, Fake)
    ASSIGN_DRIVER_FUNC(BindVertexBuffers, Fake)
    ASSIGN_DRIVER_FUNC(BindVertexSamplers, Fake)
    ASSIGN_DRIVER_FUNC(BindVertexStorageBuffers, Fake)
    ASSIGN_DRIVER_FUNC(BindVertexStorageTextures, Fake)
    ASSIGN_DRIVER_FUNC(Blit, Fake)
    ASSIGN_DRIVER_FUNC(Cancel, Fake)
    ASSIGN_DRIVER_FUNC(CreateBuffer, Fake)
    ASSIGN_DRIVER_FUNC(CreateComputePipeline, Fake)
    ASSIGN_DRIVER_FUNC(CreateGraphicsPipeline, Fake)
    ASSIGN_DRIVER_FUNC(CreatePipelineCache, Fake)
    ASSIGN_DRIVER_FUNC(GetPipelineCacheData, Fake)
    ASSIGN_DRIVER_FUNC(CreateShader, Fake)
    ASSIGN_DRIVER_FUNC(CreateTexture, Fake)
    ASSIGN_DRIVER_FUNC(CreateTransferBuffer, Fake)
    ASSIGN_DRIVER_FUNC(DestroyDevice, Fake)
    ASSIGN_DRIVER_FUNC(DispatchComputeIndirect, Fake)
    ASSIGN_DRIVER_FUNC(DownloadFromBuffer, Fake)
    ASSIGN_DRIVER_FUNC(DownloadFromTexture, Fake)
    ASSIGN_DRIVER_FUNC(DrawIndexedPrimitivesIndirect, Fake)
    ASSIGN_DRIVER_FUNC(DrawPrimitives, Fake)
    ASSIGN_DRIVER_FUNC(DrawPrimitivesIndirect, Fake)
    ASSIGN_DRIVER_FUNC(EndComputePass, Fake)
    ASSIGN_DRIVER_FUNC(EndCopyPass, Fake)
    ASSIGN_DRIVER_FUNC(EndRenderPass, Fake)
    ASSIGN_DRIVER_FUNC(PushFragmentUniformData, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseBuffer, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseComputePipeline, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseGraphicsPipeline, Fake)
    ASSIGN_DRIVER_FUNC(ReleasePipelineCache, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseTexture, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseTransferBuffer, Fake)
    ASSIGN_DRIVER_FUNC(SetScissor, Fake)
    ASSIGN_DRIVER_FUNC(SetViewport, Fake)
    ASSIGN_DRIVER_FUNC(Submit, Fake)
    ASSIGN_DRIVER_FUNC(SupportsTextureFormat, Fake)
    ASSIGN_DRIVER_FUNC(UploadToBuffer, Fake)
    ASSIGN_DRIVER_FUNC(UploadToTexture, Fake)
    ASSIGN_DRIVER_FUNC(WaitAndAcquireSwapchainTextureTimeout, Fake)
    ASSIGN_DRIVER_FUNC(WaitForFencesTimeout, Fake)
    ASSIGN_DRIVER_FUNC(WaitForSwapchainTimeout, Fake)
    result->shader_formats = SDL_GPU_SHADERFORMAT_PRIVATE;
    return result;
}

SDL_GPUBootstrap PrivateGPUDriver = { DRIVER_NAME, Fake_PrepareDriver, Fake_CreateDevice };

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    if (SDL_GetNumGPUDrivers() == 0) {
        SKIP("SDL was built without the GPU API");
    }
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, DRIVER_NAME, SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("there is no dummy video driver");
    }
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_PRIVATE, true, DRIVER_NAME);
    REQUIRE(device != NULL);
    return device;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureType type, SDL_GPUTextureFormat format, Uint32 layer_count_or_depth, Uint32 num_levels)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = type;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 16;
    info.height = 16;
    info.layer_count_or_depth = layer_count_or_depth;
    info.num_levels = num_levels;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
}

/* For tests that make mistakes which are reported in debug mode */
static int assertion_count;

static SDL_AssertState SDLCALL IgnoreAssertion(const SDL_AssertData *data, void *userdata)
{
    ++assertion_count;
    return SDL_ASSERTION_IGNORE;
}

/* Blits from a whole layer or slice to the first level of a 2D texture */
static void BlitLayer(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *source, Uint32 mip_level, Uint32 layer_or_depth_plane, SDL_GPUFilter filter, SDL_GPUTexture *destination)
{
    FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    const int num_draws = fake_buffer->num_draws;
    SDL_GPUBlitInfo info;

    SDL_zero(info);
    info.source.texture = source;
    info.source.mip_level = mip_level;
    info.source.layer_or_depth_plane = layer_or_depth_plane;
    info.source.w = SDL_max(16u >> mip_level, 1u);
    info.source.h = SDL_max(16u >> mip_level, 1u);
    info.destination.texture = destination;
    info.destination.w = 16;
    info.destination.h = 16;
    info.filter = filter;
    SDL_BlitGPUTexture(command_buffer, &info);
    CHECK_INT(fake_buffer->num_draws, num_draws + 1);
}

/* Blits between two 2D textures. Returns the pipeline that was used. */
static const FakePipeline *Blit(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *source, SDL_GPUTexture *destination)
{
    BlitLayer(command_buffer, source, 0, 0, SDL_GPU_FILTER_NEAREST, destination);
    return ((FakeCommandBuffer *)command_buffer)->drawn_pipeline;
}

static struct
{
    SDL_GPUDevice *device;
    SDL_GPUTexture *source;
    SDL_GPUTexture *destination;
    const FakePipeline *used_pipeline;
    SDL_Semaphore *start;
    SDL_Semaphore *done;
} other_thread;

static BlitPipelineCacheEntry *old_pipelines;
static const size_t old_pipelines_size = 2 * sizeof(*old_pipelines);

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static int SDLCALL RunOtherThread(void *data)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(other_thread.device);

    REQUIRE(command_buffer != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(other_thread.start, 10000));
    other_thread.used_pipeline = Blit(command_buffer, other_thread.source, other_thread.destination);
    SDL_SignalSemaphore(other_thread.done);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    return 0;
}

/* Gives the other thread time to blit when the pipelines have moved to new memory, and the caller hasn't stored where that is */
static void *SDLCALL MovePipelines(void *memory, size_t size)
{
    void *result;

    if (memory != old_pipelines) {
        return original_realloc(memory, size);
    }
    REQUIRE(size > old_pipelines_size);
    result = original_calloc(1, size);
    REQUIRE(result != NULL);
    SDL_memcpy(result, old_pipelines, old_pipelines_size);
    SDL_memset(old_pipelines, 0xFF, old_pipelines_size); /* freed at the end of the test */
    SDL_SignalSemaphore(other_thread.start);
    SDL_WaitSemaphoreTimeout(other_thread.done, 500); /* it can't be done yet if it has to wait for this thread */
    return result;
}

/* Every thread can record its own command buffers, but the pipelines for blits belong to the device */
static void blit_in_two_threads(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *source = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    SDL_GPUTexture *old_format = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    SDL_GPUTexture *new_format = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 1, 1);
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    const FakePipeline *old_pipeline, *new_pipeline;
    SDL_Thread *thread;

    REQUIRE(command_buffer != NULL);
    old_pipeline = Blit(command_buffer, source, old_format);
    REQUIRE(old_pipeline != NULL);
    CHECK_INT(old_pipeline->format, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);

    other_thread.device = device;
    other_thread.source = source;
    other_thread.destination = old_format;
    other_thread.start = SDL_CreateSemaphore(0);
    other_thread.done = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(RunOtherThread, "OtherThread", NULL);
    REQUIRE(thread != NULL);

    old_pipelines = driver.blit_pipelines;
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, MovePipelines, original_free));
    new_pipeline = Blit(command_buffer, source, new_format);
    SDL_WaitThread(thread, NULL);
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
    REQUIRE(driver.blit_pipelines != old_pipelines);
    SDL_free(old_pipelines);

    REQUIRE(new_pipeline != NULL);
    CHECK_INT(new_pipeline->format, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    CHECK(other_thread.used_pipeline == old_pipeline);

    /* Both pipelines can still be found */
    CHECK(Blit(command_buffer, source, old_format) == old_pipeline);
    CHECK(Blit(command_buffer, source, new_format) == new_pipeline);
    CHECK_INT(SDL_GetAtomicInt(&driver.num_pipelines), 2);

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_DestroySemaphore(other_thread.start);
    SDL_DestroySemaphore(other_thread.done);
    SDL_ReleaseGPUTexture(device, source);
    SDL_ReleaseGPUTexture(device, old_format);
    SDL_ReleaseGPUTexture(device, new_format);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static void *SDLCALL AlwaysFailingRealloc(void *memory, size_t size)
{
    return NULL;
}

/* A new format needs a new pipeline. If there is no memory to keep it, it must not get lost, and the blit fails. */
static void blit_without_memory(void)
{
    static const SDL_GPUTextureFormat formats[] = {
        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
        SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
        SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
        SDL_GPU_TEXTUREFORMAT_R8_UNORM
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *source = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    SDL_GPUTexture *destinations[SDL_arraysize(formats)];
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    const FakePipeline *pipelines[SDL_arraysize(formats)];
    SDL_GPUBlitInfo info;
    SDL_Thread *thread;
    int i, j, num_failed = 0;

    REQUIRE(command_buffer != NULL);
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_zero(info);
    info.source.texture = source;
    info.source.w = 16;
    info.source.h = 16;
    info.destination.w = 16;
    info.destination.h = 16;
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int num_draws = fake_buffer->num_draws;

        destinations[i] = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, formats[i], 1, 1);
        info.destination.texture = destinations[i];
        SDL_ClearError();
        REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, AlwaysFailingRealloc, original_free));
        SDL_BlitGPUTexture(command_buffer, &info);
        for (j = 0; j < i; ++j) {
            CHECK(Blit(command_buffer, source, destinations[j]) == pipelines[j]);
        }
        REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
        if (fake_buffer->num_draws == num_draws + i) {
            CHECK(*SDL_GetError() != '\0');
            ++num_failed;
        }
        CHECK_INT(SDL_GetAtomicInt(&driver.num_pipelines), driver.blit_pipeline_count);

        pipelines[i] = Blit(command_buffer, source, destinations[i]);
        REQUIRE(pipelines[i] != NULL);
        CHECK_INT(pipelines[i]->format, formats[i]);
        CHECK_INT(SDL_GetAtomicInt(&driver.num_pipelines), i + 1);
        CHECK_INT(driver.blit_pipeline_count, i + 1);
    }
    CHECK(num_failed > 0);

    /* Another thread doesn't have to wait forever */
    other_thread.device = device;
    other_thread.source = source;
    other_thread.destination = destinations[0];
    other_thread.start = SDL_CreateSemaphore(1);
    other_thread.done = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(RunOtherThread, "OtherThread", NULL);
    REQUIRE(thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(other_thread.done, 10000));
    SDL_WaitThread(thread, NULL);
    CHECK(other_thread.used_pipeline == pipelines[0]);
    SDL_DestroySemaphore(other_thread.start);
    SDL_DestroySemaphore(other_thread.done);

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, source);
    for (i = 0; i < SDL_arraysize(destinations); ++i) {
        SDL_ReleaseGPUTexture(device, destinations[i]);
    }
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Every slice of a 3D texture has a value here that is far from those of its neighbors */
static float SliceValue(int slice, int depth)
{
    slice = SDL_clamp(slice, 0, depth - 1);
    return (float)((slice % 2) ? 100 + slice : slice);
}

/* Samples a 3D texture at the depth that the last blit used, like the hardware does it for a sampler with clamped coordinates */
static float SampleDepth(const FakeCommandBuffer *command_buffer, int depth)
{
    const float position = command_buffer->uniforms.layer_or_depth * (float)depth;
    int first;
    float weight;

    if (command_buffer->source.sampler == (SDL_GPUSampler *)&driver.nearest_sampler) {
        return SliceValue((int)SDL_floorf(position), depth);
    }
    CHECK(command_buffer->source.sampler == (SDL_GPUSampler *)&driver.linear_sampler);
    first = (int)SDL_floorf(position - 0.5f);
    weight = position - 0.5f - (float)first;
    return SliceValue(first, depth) * (1.0f - weight) + SliceValue(first + 1, depth) * weight;
}

static void blit_from_layers_and_slices(void)
{
    static const struct
    {
        SDL_GPUTextureType type;
        Uint32 layer_count_or_depth;
    } sources[] = {
        { SDL_GPU_TEXTURETYPE_2D, 1 },
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, 5 },
        { SDL_GPU_TEXTURETYPE_CUBE, 6 },
        { SDL_GPU_TEXTURETYPE_CUBE_ARRAY, 12 },
        { SDL_GPU_TEXTURETYPE_3D, 1 },
        { SDL_GPU_TEXTURETYPE_3D, 7 },
        { SDL_GPU_TEXTURETYPE_3D, 16 }
    };
    static const SDL_GPUFilter filters[] = { SDL_GPU_FILTER_NEAREST, SDL_GPU_FILTER_LINEAR };
    const Uint32 num_levels = 5;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *destination = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    const FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    int i, j;

    REQUIRE(command_buffer != NULL);
    for (i = 0; i < SDL_arraysize(sources); ++i) {
        const bool is_3d = (sources[i].type == SDL_GPU_TEXTURETYPE_3D);
        SDL_GPUTexture *source = CreateTexture(device, sources[i].type, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, sources[i].layer_count_or_depth, num_levels);
        Uint32 level, layer;

        for (level = 0; level < num_levels; ++level) {
            /* Only the slices get fewer in smaller mip levels */
            const Uint32 num_layers = is_3d ? SDL_max(sources[i].layer_count_or_depth >> level, 1u) : sources[i].layer_count_or_depth;
            for (layer = 0; layer < num_layers; ++layer) {
                for (j = 0; j < SDL_arraysize(filters); ++j) {
                    BlitLayer(command_buffer, source, level, layer, filters[j], destination);
                    CHECK(fake_buffer->source.texture == source);
                    CHECK(fake_buffer->drawn_pipeline->fragment_shader == BLIT_SHADER(sources[i].type));
                    CHECK_INT(fake_buffer->uniforms.mip_level, level);
                    if (is_3d) {
                        const float value = SampleDepth(fake_buffer, (int)num_layers);
                        const float expected = SliceValue((int)layer, (int)num_layers);
                        if (SDL_fabsf(value - expected) > 0.1f) {
                            printf("slice %u of %u, level %u, filter %d: got %g, expected %g\n",
                                   (unsigned int)layer, (unsigned int)num_layers, (unsigned int)level, (int)filters[j], value, expected);
                        }
                        CHECK(SDL_fabsf(value - expected) <= 0.1f);
                    } else {
                        CHECK(fake_buffer->uniforms.layer_or_depth == (float)layer);
                    }
                }
            }
        }
        SDL_ReleaseGPUTexture(device, source);
    }

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, destination);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static void shader_without_createinfo(void)
{
    static const Uint8 code[] = { 1, 2, 3 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo info;

    SDL_ClearError();
    CHECK(SDL_CreateGPUShader(device, NULL) == NULL);
    CHECK(SDL_strstr(SDL_GetError(), "createinfo") != NULL);
    CHECK(SDL_CreateGPUShader(NULL, NULL) == NULL);
    CHECK(driver.shader_info.code == NULL);

    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_PRIVATE;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = 1;
    info.num_storage_textures = 2;
    info.num_storage_buffers = 3;
    info.num_uniform_buffers = 4;
    info.props = SDL_CreateProperties();
    SDL_SetStringProperty(info.props, SDL_PROP_GPU_SHADER_CREATE_NAME_STRING, "name");
    CHECK(SDL_CreateGPUShader(NULL, &info) == NULL);
    CHECK(driver.shader_info.code == NULL);
    CHECK(SDL_CreateGPUShader(device, &info) == (SDL_GPUShader *)&driver.created_shader);
    CHECK(driver.shader_info.code == code);
    CHECK_INT(driver.shader_info.code_size, sizeof(code));
    CHECK(driver.shader_info.entrypoint == info.entrypoint);
    CHECK_INT(driver.shader_info.format, SDL_GPU_SHADERFORMAT_PRIVATE);
    CHECK_INT(driver.shader_info.stage, SDL_GPU_SHADERSTAGE_FRAGMENT);
    CHECK_INT(driver.shader_info.num_samplers, 1);
    CHECK_INT(driver.shader_info.num_readonly_storage_textures, 2);
    CHECK_INT(driver.shader_info.num_readonly_storage_buffers, 3);
    CHECK_INT(driver.shader_info.num_readwrite_storage_textures, 0);
    CHECK_INT(driver.shader_info.num_readwrite_storage_buffers, 0);
    CHECK_INT(driver.shader_info.num_uniform_buffers, 4);
    CHECK(driver.shader_info.debug_name && SDL_strcmp(driver.shader_info.debug_name, "name") == 0);
    CHECK(driver.shader_info.props == info.props);

    SDL_DestroyProperties(info.props);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Textures with integer formats can't be sampled, which is checked in debug mode */
static void sampled_integer_formats(void)
{
    static const SDL_GPUTextureFormat integer_formats[] = {
        SDL_GPU_TEXTUREFORMAT_R8_UINT,
        SDL_GPU_TEXTUREFORMAT_R8G8_UINT,
        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT,
        SDL_GPU_TEXTUREFORMAT_R16_UINT,
        SDL_GPU_TEXTUREFORMAT_R16G16_UINT,
        SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT,
        SDL_GPU_TEXTUREFORMAT_R32_UINT,
        SDL_GPU_TEXTUREFORMAT_R32G32_UINT,
        SDL_GPU_TEXTUREFORMAT_R32G32B32A32_UINT,
        SDL_GPU_TEXTUREFORMAT_R8_INT,
        SDL_GPU_TEXTUREFORMAT_R8G8_INT,
        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT,
        SDL_GPU_TEXTUREFORMAT_R16_INT,
        SDL_GPU_TEXTUREFORMAT_R16G16_INT,
        SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT,
        SDL_GPU_TEXTUREFORMAT_R32_INT,
        SDL_GPU_TEXTUREFORMAT_R32G32_INT,
        SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT
    };
    SDL_GPUDevice *device = CreateDevice();
    int format, i;

    SDL_SetAssertionHandler(IgnoreAssertion, NULL);
    for (format = SDL_GPU_TEXTUREFORMAT_INVALID + 1; format < SDL_GPU_TEXTUREFORMAT_MAX_ENUM_VALUE; ++format) {
        SDL_GPUTextureCreateInfo info;
        SDL_GPUTexture *texture;
        bool is_integer = false;

        for (i = 0; i < SDL_arraysize(integer_formats); ++i) {
            if (integer_formats[i] == (SDL_GPUTextureFormat)format) {
                is_integer = true;
            }
        }

        SDL_zero(info);
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = (SDL_GPUTextureFormat)format;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = 16;
        info.height = 16;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        texture = SDL_CreateGPUTexture(device, &info);
        if ((texture == NULL) != is_integer) {
            printf("wrong result for format %d\n", format);
        }
        CHECK((texture == NULL) == is_integer);
        SDL_ReleaseGPUTexture(device, texture);

        if (is_integer) {
            info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
            texture = SDL_CreateGPUTexture(device, &info);
            CHECK(texture != NULL);
            SDL_ReleaseGPUTexture(device, texture);
        }
    }

    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Starts a render pass with a layer or slice of a texture, returns false if debug mode reports an error */
static bool CanRenderTo(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture, Uint32 mip_level, Uint32 layer_or_depth_plane)
{
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;

    SDL_zero(target);
    target.texture = texture;
    target.mip_level = mip_level;
    target.layer_or_depth_plane = layer_or_depth_plane;
    render_pass = SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL);
    if (!render_pass) {
        return false;
    }
    SDL_EndGPURenderPass(render_pass);
    return true;
}

/* Color targets that don't exist are reported in debug mode */
static void render_to_layers_and_slices(void)
{
    static const struct
    {
        SDL_GPUTextureType type;
        Uint32 layer_count_or_depth;
        Uint32 num_layers[4]; /* in each mip level */
    } textures[] = {
        { SDL_GPU_TEXTURETYPE_2D, 1, { 1, 1, 1, 1 } },
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, 8, { 8, 8, 8, 8 } },
        { SDL_GPU_TEXTURETYPE_CUBE, 6, { 6, 6, 6, 6 } },
        { SDL_GPU_TEXTURETYPE_CUBE_ARRAY, 12, { 12, 12, 12, 12 } },
        { SDL_GPU_TEXTURETYPE_3D, 8, { 8, 4, 2, 1 } },
        { SDL_GPU_TEXTURETYPE_3D, 7, { 7, 3, 1, 1 } }
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    int i;

    REQUIRE(command_buffer != NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        const Uint32 num_levels = SDL_arraysize(textures[i].num_layers);
        SDL_GPUTexture *texture = CreateTexture(device, textures[i].type, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, textures[i].layer_count_or_depth, num_levels);
        Uint32 level, layer;

        for (level = 0; level < num_levels; ++level) {
            for (layer = 0; layer < textures[i].layer_count_or_depth + 2; ++layer) {
                const bool exists = (layer < textures[i].num_layers[level]);
                if (CanRenderTo(command_buffer, texture, level, layer) != exists) {
                    printf("wrong result for texture %d, level %u, layer %u\n", i, (unsigned int)level, (unsigned int)layer);
                    CHECK(!"only the layers that exist can be used");
                }
            }
        }
        CHECK(!CanRenderTo(command_buffer, texture, num_levels, 0));
        SDL_ReleaseGPUTexture(device, texture);
    }

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Starts a compute pass that writes to a layer of a texture, returns false if debug mode reports an error */
static bool CanComputeTo(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture, Uint32 mip_level, Uint32 layer)
{
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *compute_pass;

    SDL_zero(binding);
    binding.texture = texture;
    binding.mip_level = mip_level;
    binding.layer = layer;
    compute_pass = SDL_BeginGPUComputePass(command_buffer, &binding, 1, NULL, 0);
    if (!compute_pass) {
        return false;
    }
    SDL_EndGPUComputePass(compute_pass);
    return true;
}

/* A 3D texture is bound with all of its slices, it only has one layer */
static void compute_pass_with_3d_texture(void)
{
    static const struct
    {
        SDL_GPUTextureType type;
        Uint32 num_layers;
    } textures[] = {
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, 8 },
        { SDL_GPU_TEXTURETYPE_CUBE, 6 },
        { SDL_GPU_TEXTURETYPE_3D, 1 }
    };
    const Uint32 num_levels = 2;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    int i;

    REQUIRE(command_buffer != NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_GPUTextureCreateInfo info;
        SDL_GPUTexture *texture;
        Uint32 level, layer;

        SDL_zero(info);
        info.type = textures[i].type;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
        info.width = 16;
        info.height = 16;
        info.layer_count_or_depth = (info.type == SDL_GPU_TEXTURETYPE_CUBE) ? 6 : 8;
        info.num_levels = num_levels;
        texture = SDL_CreateGPUTexture(device, &info);
        REQUIRE(texture != NULL);

        for (level = 0; level < num_levels; ++level) {
            for (layer = 0; layer < info.layer_count_or_depth + 1; ++layer) {
                const bool exists = (layer < textures[i].num_layers);
                if (CanComputeTo(command_buffer, texture, level, layer) != exists) {
                    printf("wrong result for texture %d, level %u, layer %u\n", i, (unsigned int)level, (unsigned int)layer);
                    CHECK(!"only the layers that exist can be used");
                }
            }
        }
        CHECK(!CanComputeTo(command_buffer, texture, num_levels, 0));
        SDL_ReleaseGPUTexture(device, texture);
    }

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Checks if debug mode accepts a rectangle as the scissor */
static void CheckScissor(SDL_GPUCommandBuffer *command_buffer, SDL_GPURenderPass *render_pass, int x, int y, int w, int h, bool accepted)
{
    FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    const int num_scissors = fake_buffer->num_scissors;
    SDL_Rect scissor;

    scissor.x = x;
    scissor.y = y;
    scissor.w = w;
    scissor.h = h;
    SDL_SetGPUScissor(render_pass, &scissor);
    if (fake_buffer->num_scissors != num_scissors + (accepted ? 1 : 0)) {
        printf("wrong result for the scissor %d,%d %dx%d\n", x, y, w, h);
        CHECK(!"scissors are accepted if they are inside of the target");
    }
}

/* Checks if debug mode accepts a rectangle as the viewport, and also as the scissor */
static void CheckViewportAndScissor(SDL_GPUCommandBuffer *command_buffer, SDL_GPURenderPass *render_pass, int x, int y, int w, int h, bool accepted)
{
    FakeCommandBuffer *fake_buffer = (FakeCommandBuffer *)command_buffer;
    const int num_viewports = fake_buffer->num_viewports;
    SDL_GPUViewport viewport;

    SDL_zero(viewport);
    viewport.x = (float)x;
    viewport.y = (float)y;
    viewport.w = (float)w;
    viewport.h = (float)h;
    viewport.max_depth = 1.0f;
    SDL_SetGPUViewport(render_pass, &viewport);
    if (fake_buffer->num_viewports != num_viewports + (accepted ? 1 : 0)) {
        printf("wrong result for the viewport %d,%d %dx%d\n", x, y, w, h);
        CHECK(!"viewports are accepted if they are inside of the target");
    }
    CheckScissor(command_buffer, render_pass, x, y, w, h, accepted);
}

/* The targets of a render pass are mip levels, and the smallest one limits the viewport and the scissor */
static void viewport_of_mip_level(void)
{
    static const int color_sizes[][2] = { { 40, 8 }, { 20, 4 }, { 10, 2 }, { 5, 1 }, { 2, 1 } };
    static const int depth_sizes[][2] = { { 16, 33 }, { 8, 16 }, { 4, 8 }, { 2, 4 }, { 1, 2 } };
    const int num_levels = SDL_arraysize(color_sizes);
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *color_texture, *depth_texture;
    int color_level, depth_level;

    REQUIRE(command_buffer != NULL);
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = color_sizes[0][0];
    info.height = color_sizes[0][1];
    info.layer_count_or_depth = 1;
    info.num_levels = num_levels;
    color_texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(color_texture != NULL);
    info.format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = depth_sizes[0][0];
    info.height = depth_sizes[0][1];
    depth_texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(depth_texture != NULL);

    SDL_SetAssertionHandler(IgnoreAssertion, NULL);
    for (color_level = -1; color_level < num_levels; ++color_level) { /* -1 is a pass without this target */
        for (depth_level = -1; depth_level < num_levels; ++depth_level) {
            SDL_GPUColorTargetInfo color_target;
            SDL_GPUDepthStencilTargetInfo depth_target;
            SDL_GPURenderPass *render_pass;
            int w = SDL_MAX_SINT32, h = SDL_MAX_SINT32;

            if (color_level < 0 && depth_level < 0) {
                continue;
            }
            SDL_zero(color_target);
            if (color_level >= 0) {
                color_target.texture = color_texture;
                color_target.mip_level = color_level;
                w = SDL_min(w, color_sizes[color_level][0]);
                h = SDL_min(h, color_sizes[color_level][1]);
            }
            SDL_zero(depth_target);
            if (depth_level >= 0) {
                depth_target.texture = depth_texture;
                depth_target.mip_level = (Uint8)depth_level;
                w = SDL_min(w, depth_sizes[depth_level][0]);
                h = SDL_min(h, depth_sizes[depth_level][1]);
            }
            render_pass = SDL_BeginGPURenderPass(command_buffer, &color_target, (color_level >= 0) ? 1 : 0, (depth_level >= 0) ? &depth_target : NULL);
            REQUIRE(render_pass != NULL);
            printf("color level %d, depth level %d\n", color_level, depth_level);
            CheckViewportAndScissor(command_buffer, render_pass, 0, 0, w, h, true);
            CheckViewportAndScissor(command_buffer, render_pass, w - 1, h - 1, 1, 1, true);
            CheckViewportAndScissor(command_buffer, render_pass, 0, 0, w + 1, h, false);
            CheckViewportAndScissor(command_buffer, render_pass, 0, 0, w, h + 1, false);
            CheckViewportAndScissor(command_buffer, render_pass, 1, 0, w, h, false);
            CheckViewportAndScissor(command_buffer, render_pass, 0, 1, w, h, false);
            SDL_EndGPURenderPass(render_pass);
        }
    }

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, color_texture);
    SDL_ReleaseGPUTexture(device, depth_texture);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* The position of a scissor is unsigned in Metal and WebGPU, and must not be negative in Vulkan */
static void negative_scissor(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;

    REQUIRE(command_buffer != NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);
    SDL_zero(target);
    target.texture = texture; /* 16x16 */
    render_pass = SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL);
    REQUIRE(render_pass != NULL);

    CheckScissor(command_buffer, render_pass, 0, 0, 16, 16, true);
    CheckScissor(command_buffer, render_pass, 3, 5, 13, 11, true);
    CheckScissor(command_buffer, render_pass, 0, 0, 0, 0, true);
    CheckScissor(command_buffer, render_pass, 16, 16, 0, 0, true);

    /* These end inside of the target */
    CheckScissor(command_buffer, render_pass, -1, 0, 8, 8, false);
    CheckScissor(command_buffer, render_pass, 0, -1, 8, 8, false);
    CheckScissor(command_buffer, render_pass, -2, -3, 6, 6, false);
    CheckScissor(command_buffer, render_pass, 8, 0, -8, 8, false);
    CheckScissor(command_buffer, render_pass, 0, 8, 8, -8, false);

    CheckScissor(command_buffer, render_pass, -8, -8, 4, 4, false);
    CheckScissor(command_buffer, render_pass, 8, 0, SDL_MAX_SINT32, 8, false);
    CheckScissor(command_buffer, render_pass, 0, SDL_MAX_SINT32, 8, SDL_MAX_SINT32, false);

    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, texture);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static SDL_GPUTexture *CreateTextureWithUsage(SDL_GPUDevice *device, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = usage;
    info.width = 16;
    info.height = 16;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    return SDL_CreateGPUTexture(device, &info);
}

static SDL_GPUBuffer *CreateBufferWithUsage(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage)
{
    SDL_GPUBufferCreateInfo info;
    SDL_zero(info);
    info.usage = usage;
    info.size = 64;
    return SDL_CreateGPUBuffer(device, &info);
}

static SDL_GPUTransferBuffer *CreateTransferBufferWithUsage(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage)
{
    SDL_GPUTransferBufferCreateInfo info;
    SDL_zero(info);
    info.usage = usage;
    info.size = 64;
    return SDL_CreateGPUTransferBuffer(device, &info);
}

/* Debug mode must reject resources used in ways not declared by their creation usage flags,
 * and accept resources that carry the required usage flags. */
static void resource_usage_validation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    FakeCommandBuffer *fake_cmd = (FakeCommandBuffer *)cmd;
    SDL_GPUTexture *tex_color, *tex_sampler, *tex_gfx_ro, *tex_gfx_rw, *tex_cmp_ro, *tex_cmp_rw;
    SDL_GPUBuffer *buf_vertex, *buf_index, *buf_indirect, *buf_gfx_ro, *buf_gfx_rw, *buf_cmp_ro, *buf_cmp_rw, *buf_query;
    SDL_GPUTransferBuffer *tbuf_upload, *tbuf_download;
    SDL_GPUGraphicsPipeline *gfx_pipe;
    SDL_GPUComputePipeline *cmp_pipe;
    SDL_GPUColorTargetInfo color_target;
    SDL_GPUStorageTextureReadWriteBinding rw_tex_binding;
    SDL_GPUStorageBufferReadWriteBinding rw_buf_binding;
    SDL_GPUTimestampInfo ts_info;
    SDL_GPURenderPassInfo rp_info;
    SDL_GPUComputePassInfo cp_info;
    SDL_GPUCopyPassInfo copy_info;
    SDL_GPURenderPass *rp;
    SDL_GPUComputePass *cp;
    SDL_GPUCopyPass *copy_pass;
    SDL_GPUTextureSamplerBinding sampler_bind;
    SDL_GPUBufferBinding buf_bind;
    SDL_GPUTextureTransferInfo tex_xfer;
    SDL_GPUTextureRegion tex_region;
    SDL_GPUTransferBufferLocation buf_xfer;
    SDL_GPUBufferRegion buf_region;
    int calls;

    REQUIRE(cmd != NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    /* Zero or unknown usage flags on texture/buffer creation must assert and return NULL */
    assertion_count = 0;
    CHECK(CreateTextureWithUsage(device, 0) == NULL);
    CHECK_INT(assertion_count, 1);
    assertion_count = 0;
    CHECK(CreateTextureWithUsage(device, 1u << 30) == NULL);
    CHECK_INT(assertion_count, 1);
    assertion_count = 0;
    CHECK(CreateBufferWithUsage(device, 0) == NULL);
    CHECK_INT(assertion_count, 1);
    assertion_count = 0;
    CHECK(CreateBufferWithUsage(device, 1u << 30) == NULL);
    CHECK_INT(assertion_count, 1);

    /* Create one resource per distinct usage flag */
    tex_color = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    tex_sampler = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    tex_gfx_ro = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ);
    tex_gfx_rw = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE);
    tex_cmp_ro = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ);
    tex_cmp_rw = CreateTextureWithUsage(device, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    REQUIRE(tex_color && tex_sampler && tex_gfx_ro && tex_gfx_rw && tex_cmp_ro && tex_cmp_rw);

    buf_vertex = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_VERTEX);
    buf_index = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_INDEX);
    buf_indirect = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_INDIRECT);
    buf_gfx_ro = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);
    buf_gfx_rw = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE);
    buf_cmp_ro = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ);
    buf_cmp_rw = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
    buf_query = CreateBufferWithUsage(device, SDL_GPU_BUFFERUSAGE_QUERY);
    REQUIRE(buf_vertex && buf_index && buf_indirect && buf_gfx_ro && buf_gfx_rw && buf_cmp_ro && buf_cmp_rw && buf_query);

    tbuf_upload = CreateTransferBufferWithUsage(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    tbuf_download = CreateTransferBufferWithUsage(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    REQUIRE(tbuf_upload && tbuf_download);

    /* Create minimal pipelines for indirect draw/dispatch checks */
    {
        SDL_GPUColorTargetDescription desc;
        SDL_GPUGraphicsPipelineCreateInfo gpci;
        SDL_GPUComputePipelineCreateInfo cpci;
        SDL_zero(desc);
        desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_zero(gpci);
        gpci.vertex_shader = (SDL_GPUShader *)&driver.vertex_shader;
        gpci.fragment_shader = BLIT_SHADER(SDL_GPU_TEXTURETYPE_2D);
        gpci.target_info.color_target_descriptions = &desc;
        gpci.target_info.num_color_targets = 1;
        gfx_pipe = SDL_CreateGPUGraphicsPipeline(device, &gpci);
        REQUIRE(gfx_pipe != NULL);
        ((FakePipeline *)gfx_pipe)->header.num_fragment_samplers = 0;

        SDL_zero(cpci);
        cpci.format = SDL_GPU_SHADERFORMAT_PRIVATE;
        cpci.threadcount_x = 1;
        cpci.threadcount_y = 1;
        cpci.threadcount_z = 1;
        cmp_pipe = SDL_CreateGPUComputePipeline(device, &cpci);
        REQUIRE(cmp_pipe != NULL);
    }

    /* Render pass: non-COLOR_TARGET texture rejected */
    SDL_zero(color_target);
    color_target.texture = tex_sampler;
    assertion_count = 0;
    CHECK(SDL_BeginGPURenderPass(cmd, &color_target, 1, NULL) == NULL);
    CHECK_INT(assertion_count, 1);

    /* Render pass: non-GRAPHICS_STORAGE_WRITE texture/buffer and non-QUERY buffers rejected */
    color_target.texture = tex_color;
    SDL_zero(rp_info);
    rp_info.color_target_infos = &color_target;
    rp_info.num_color_targets = 1;

    SDL_zero(rw_tex_binding);
    rw_tex_binding.texture = tex_cmp_rw;
    rp_info.readwrite_fragment_storage_texture_bindings = &rw_tex_binding;
    rp_info.num_readwrite_fragment_storage_texture_bindings = 1;
    assertion_count = 0;
    CHECK(SDL_BeginGPURenderPass2(cmd, &rp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    rw_tex_binding.texture = tex_gfx_rw;
    SDL_zero(rw_buf_binding);
    rw_buf_binding.buffer = buf_cmp_rw;
    rp_info.readwrite_vertex_storage_buffer_bindings = &rw_buf_binding;
    rp_info.num_readwrite_vertex_storage_buffer_bindings = 1;
    assertion_count = 0;
    CHECK(SDL_BeginGPURenderPass2(cmd, &rp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    rw_buf_binding.buffer = buf_gfx_rw;
    rp_info.occlusion_buffer = buf_vertex;
    assertion_count = 0;
    CHECK(SDL_BeginGPURenderPass2(cmd, &rp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    rp_info.occlusion_buffer = buf_query;
    SDL_zero(ts_info);
    ts_info.timestamp_buffer = buf_vertex;
    rp_info.timestamp_info = &ts_info;
    assertion_count = 0;
    CHECK(SDL_BeginGPURenderPass2(cmd, &rp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    /* Valid render pass succeeds with 0 assertions */
    ts_info.timestamp_buffer = buf_query;
    assertion_count = 0;
    rp = SDL_BeginGPURenderPass2(cmd, &rp_info);
    REQUIRE(rp != NULL);
    CHECK_INT(assertion_count, 0);
    SDL_BindGPUGraphicsPipeline(rp, gfx_pipe);

    /* Vertex / index / sampler / storage / indirect bindings inside render pass */
    SDL_zero(buf_bind);
    buf_bind.buffer = buf_index;
    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUVertexBuffers(rp, 0, &buf_bind, 1);
    CHECK_INT(assertion_count, 1);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    buf_bind.buffer = buf_vertex;
    assertion_count = 0;
    SDL_BindGPUVertexBuffers(rp, 0, &buf_bind, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 1);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUIndexBuffer(rp, &buf_bind, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    CHECK_INT(assertion_count, 1);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    buf_bind.buffer = buf_index;
    assertion_count = 0;
    SDL_BindGPUIndexBuffer(rp, &buf_bind, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 1);

    SDL_zero(sampler_bind);
    sampler_bind.sampler = (SDL_GPUSampler *)&driver.nearest_sampler;
    sampler_bind.texture = tex_color;
    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUVertexSamplers(rp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 1);
    SDL_BindGPUFragmentSamplers(rp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    sampler_bind.texture = tex_sampler;
    sampler_bind.sampler = NULL;
    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUVertexSamplers(rp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 1);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    sampler_bind.sampler = (SDL_GPUSampler *)&driver.nearest_sampler;
    assertion_count = 0;
    SDL_BindGPUVertexSamplers(rp, 0, &sampler_bind, 1);
    SDL_BindGPUFragmentSamplers(rp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUVertexStorageTextures(rp, 0, &tex_cmp_ro, 1);
    SDL_BindGPUFragmentStorageTextures(rp, 0, &tex_sampler, 1);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    assertion_count = 0;
    SDL_BindGPUVertexStorageTextures(rp, 0, &tex_gfx_ro, 1);
    SDL_BindGPUFragmentStorageTextures(rp, 0, &tex_gfx_ro, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUVertexStorageBuffers(rp, 0, &buf_cmp_ro, 1);
    SDL_BindGPUFragmentStorageBuffers(rp, 0, &buf_vertex, 1);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    assertion_count = 0;
    SDL_BindGPUVertexStorageBuffers(rp, 0, &buf_gfx_ro, 1);
    SDL_BindGPUFragmentStorageBuffers(rp, 0, &buf_gfx_ro, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_DrawGPUPrimitivesIndirect(rp, buf_vertex, 0, 1);
    SDL_DrawGPUIndexedPrimitivesIndirect(rp, buf_index, 0, 1);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    assertion_count = 0;
    SDL_DrawGPUPrimitivesIndirect(rp, buf_indirect, 0, 1);
    SDL_DrawGPUIndexedPrimitivesIndirect(rp, buf_indirect, 0, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    SDL_EndGPURenderPass(rp);

    /* Compute pass: storage buffer write, timestamp, sampler, storage read, indirect */
    SDL_zero(cp_info);
    rw_buf_binding.buffer = buf_gfx_rw;
    cp_info.readwrite_storage_buffer_bindings = &rw_buf_binding;
    cp_info.num_readwrite_storage_buffer_bindings = 1;
    assertion_count = 0;
    CHECK(SDL_BeginGPUComputePass2(cmd, &cp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    rw_buf_binding.buffer = buf_cmp_rw;
    ts_info.timestamp_buffer = buf_indirect;
    cp_info.timestamp_info = &ts_info;
    assertion_count = 0;
    CHECK(SDL_BeginGPUComputePass2(cmd, &cp_info) == NULL);
    CHECK_INT(assertion_count, 1);

    ts_info.timestamp_buffer = buf_query;
    assertion_count = 0;
    cp = SDL_BeginGPUComputePass2(cmd, &cp_info);
    REQUIRE(cp != NULL);
    CHECK_INT(assertion_count, 0);
    SDL_BindGPUComputePipeline(cp, cmp_pipe);

    calls = fake_cmd->num_backend_calls;
    sampler_bind.texture = tex_cmp_ro;
    assertion_count = 0;
    SDL_BindGPUComputeSamplers(cp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 1);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    sampler_bind.texture = tex_sampler;
    assertion_count = 0;
    SDL_BindGPUComputeSamplers(cp, 0, &sampler_bind, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 1);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_BindGPUComputeStorageTextures(cp, 0, &tex_gfx_ro, 1);
    SDL_BindGPUComputeStorageBuffers(cp, 0, &buf_gfx_ro, 1);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    assertion_count = 0;
    SDL_BindGPUComputeStorageTextures(cp, 0, &tex_cmp_ro, 1);
    SDL_BindGPUComputeStorageBuffers(cp, 0, &buf_cmp_ro, 1);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_DispatchGPUComputeIndirect(cp, buf_cmp_rw, 0);
    CHECK_INT(assertion_count, 1);
    CHECK_INT(fake_cmd->num_backend_calls, calls);
    assertion_count = 0;
    SDL_DispatchGPUComputeIndirect(cp, buf_indirect, 0);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 1);

    SDL_EndGPUComputePass(cp);

    /* Copy pass: query timestamp buffer + upload/download transfer buffer direction checks */
    SDL_zero(copy_info);
    ts_info.timestamp_buffer = buf_vertex;
    copy_info.timestamp_info = &ts_info;
    assertion_count = 0;
    CHECK(SDL_BeginGPUCopyPass2(cmd, &copy_info) == NULL);
    CHECK_INT(assertion_count, 1);

    ts_info.timestamp_buffer = buf_query;
    assertion_count = 0;
    copy_pass = SDL_BeginGPUCopyPass2(cmd, &copy_info);
    REQUIRE(copy_pass != NULL);
    CHECK_INT(assertion_count, 0);

    SDL_zero(tex_xfer);
    SDL_zero(tex_region);
    tex_region.texture = tex_sampler;
    tex_region.w = 4;
    tex_region.h = 4;
    tex_region.d = 1;

    SDL_zero(buf_xfer);
    SDL_zero(buf_region);
    buf_region.buffer = buf_vertex;
    buf_region.size = 16;

    calls = fake_cmd->num_backend_calls;
    tex_xfer.transfer_buffer = tbuf_download;
    buf_xfer.transfer_buffer = tbuf_download;
    assertion_count = 0;
    SDL_UploadToGPUTexture(copy_pass, &tex_xfer, &tex_region, false);
    SDL_UploadToGPUBuffer(copy_pass, &buf_xfer, &buf_region, false);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);

    tex_xfer.transfer_buffer = tbuf_upload;
    buf_xfer.transfer_buffer = tbuf_upload;
    assertion_count = 0;
    SDL_UploadToGPUTexture(copy_pass, &tex_xfer, &tex_region, false);
    SDL_UploadToGPUBuffer(copy_pass, &buf_xfer, &buf_region, false);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    calls = fake_cmd->num_backend_calls;
    assertion_count = 0;
    SDL_DownloadFromGPUTexture(copy_pass, &tex_region, &tex_xfer);
    SDL_DownloadFromGPUBuffer(copy_pass, &buf_region, &buf_xfer);
    CHECK_INT(assertion_count, 2);
    CHECK_INT(fake_cmd->num_backend_calls, calls);

    tex_xfer.transfer_buffer = tbuf_download;
    buf_xfer.transfer_buffer = tbuf_download;
    assertion_count = 0;
    SDL_DownloadFromGPUTexture(copy_pass, &tex_region, &tex_xfer);
    SDL_DownloadFromGPUBuffer(copy_pass, &buf_region, &buf_xfer);
    CHECK_INT(assertion_count, 0);
    CHECK_INT(fake_cmd->num_backend_calls, calls + 2);

    SDL_EndGPUCopyPass(copy_pass);

    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    SDL_ReleaseGPUGraphicsPipeline(device, gfx_pipe);
    SDL_ReleaseGPUComputePipeline(device, cmp_pipe);
    SDL_ReleaseGPUTransferBuffer(device, tbuf_upload);
    SDL_ReleaseGPUTransferBuffer(device, tbuf_download);
    SDL_ReleaseGPUBuffer(device, buf_vertex);
    SDL_ReleaseGPUBuffer(device, buf_index);
    SDL_ReleaseGPUBuffer(device, buf_indirect);
    SDL_ReleaseGPUBuffer(device, buf_gfx_ro);
    SDL_ReleaseGPUBuffer(device, buf_gfx_rw);
    SDL_ReleaseGPUBuffer(device, buf_cmp_ro);
    SDL_ReleaseGPUBuffer(device, buf_cmp_rw);
    SDL_ReleaseGPUBuffer(device, buf_query);
    SDL_ReleaseGPUTexture(device, tex_color);
    SDL_ReleaseGPUTexture(device, tex_sampler);
    SDL_ReleaseGPUTexture(device, tex_gfx_ro);
    SDL_ReleaseGPUTexture(device, tex_gfx_rw);
    SDL_ReleaseGPUTexture(device, tex_cmp_ro);
    SDL_ReleaseGPUTexture(device, tex_cmp_rw);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Failing SDL_CreateProperties() or any SDL_Set*Property() inside SDL_CreateGPUDevice()
 * or SDL_GPUSupportsShaderFormats() must fail cleanly rather than proceeding with
 * missing shader format, debug_mode, or driver-name properties. */
static void create_device_properties_oom(void)
{
    int i;
    int oom_failures = 0;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    /* Warm up global properties table once so subsequent iterations fail inside CreateProperties/Set*Property */
    CHECK(SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_PRIVATE, DRIVER_NAME));

    for (i = 0; i < 16; ++i) {
        SDL_GPUDevice *device;
        bool supported;
        bool alloc_failed;

        FailAllocation(i);
        supported = SDL_GPUSupportsShaderFormats(
            SDL_GPU_SHADERFORMAT_PRIVATE | SDL_GPU_SHADERFORMAT_SPIRV,
            DRIVER_NAME);
        alloc_failed = RestoreAllocations();
        if (alloc_failed) {
            CHECK(!supported);
            ++oom_failures;
        }

        FailAllocation(i);
        device = SDL_CreateGPUDevice(
            SDL_GPU_SHADERFORMAT_PRIVATE | SDL_GPU_SHADERFORMAT_SPIRV,
            true,
            DRIVER_NAME);
        alloc_failed = RestoreAllocations();
        if (alloc_failed) {
            CHECK(device == NULL);
            ++oom_failures;
        } else if (device) {
            CHECK(device->debug_mode);
            SDL_DestroyGPUDevice(device);
        }
    }

    CHECK(oom_failures > 0);
    SDL_Quit();
}

static void dual_source_blending_validation(void)
{
    static const SDL_GPUBlendFactor dual_factors[] = {
        SDL_GPU_BLENDFACTOR_SRC1_COLOR,
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_COLOR,
        SDL_GPU_BLENDFACTOR_SRC1_ALPHA,
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA
    };
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_GPUColorTargetDescription desc;
    SDL_GPUGraphicsPipelineCreateInfo gpci;
    SDL_GPUGraphicsPipeline *pipe;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    SDL_zero(desc);
    desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    desc.blend_state.enable_blend = true;
    desc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    desc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_zero(gpci);
    gpci.vertex_shader = (SDL_GPUShader *)&driver.vertex_shader;
    gpci.fragment_shader = BLIT_SHADER(SDL_GPU_TEXTURETYPE_2D);
    gpci.target_info.color_target_descriptions = &desc;
    gpci.target_info.num_color_targets = 1;

    /* Default device has FEATURE_DUAL_SOURCE_BLENDING disabled: all 4 SRC1 factors must assert & fail */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, DRIVER_NAME);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_PRIVATE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    SDL_SetAtomicInt(&driver.num_pipelines, 0);

    for (size_t i = 0; i < SDL_arraysize(dual_factors); ++i) {
        desc.blend_state.src_color_blendfactor = dual_factors[i];
        desc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        desc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        desc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        assertion_count = 0;
        CHECK(SDL_CreateGPUGraphicsPipeline(device, &gpci) == NULL);
        CHECK_INT(assertion_count, 1);

        desc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        desc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        desc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        desc.blend_state.dst_alpha_blendfactor = dual_factors[i];
        assertion_count = 0;
        CHECK(SDL_CreateGPUGraphicsPipeline(device, &gpci) == NULL);
        CHECK_INT(assertion_count, 1);
    }
    SDL_DestroyGPUDevice(device);

    /* Enabling FEATURE_DUAL_SOURCE_BLENDING must accept all 4 SRC1 factors and still reject out-of-range enums */
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    SDL_SetAtomicInt(&driver.num_pipelines, 0);

    for (size_t i = 0; i < SDL_arraysize(dual_factors); ++i) {
        desc.blend_state.src_color_blendfactor = dual_factors[i];
        desc.blend_state.dst_color_blendfactor = dual_factors[(i + 1) % SDL_arraysize(dual_factors)];
        desc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC1_ALPHA;
        desc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA;
        assertion_count = 0;
        pipe = SDL_CreateGPUGraphicsPipeline(device, &gpci);
        REQUIRE(pipe != NULL);
        CHECK_INT(assertion_count, 0);
        SDL_ReleaseGPUGraphicsPipeline(device, pipe);
    }

    desc.blend_state.src_color_blendfactor = (SDL_GPUBlendFactor)(SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA + 1);
    assertion_count = 0;
    CHECK(SDL_CreateGPUGraphicsPipeline(device, &gpci) == NULL);
    CHECK_INT(assertion_count, 1);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyProperties(props);
    SDL_Quit();
}

static void overflow_and_invalid_enum_guards(void)
{
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    /* 1. SDL_CalculateGPUTextureFormatSize overflow & invalid format must return 0 cleanly */
    CHECK_INT(SDL_CalculateGPUTextureFormatSize(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 65536u, 65536u, 1u), 0);
    CHECK_INT(SDL_CalculateGPUTextureFormatSize(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_MAX_UINT32, 4u, 1u), 0);
    CHECK_INT(SDL_CalculateGPUTextureFormatSize(SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_MAX_UINT32, 4u, 1u), 0);
    CHECK_INT(SDL_CalculateGPUTextureFormatSize(SDL_GPU_TEXTUREFORMAT_INVALID, 16u, 16u, 1u), 0);
    CHECK_INT(SDL_CalculateGPUTextureFormatSize(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 16u, 16u, 1u), 1024u);

    /* 2. SDL_GPUTextureSupportsFormat with out-of-range enum must return false even with debug_mode == false */
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_PropertiesID props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, DRIVER_NAME);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_PRIVATE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_GPUDevice *device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);

    CHECK(!SDL_GPUTextureSupportsFormat(device, (SDL_GPUTextureFormat)9999, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE));
    CHECK(!SDL_GPUTextureSupportsFormat(device, (SDL_GPUTextureFormat)-1, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE));

    /* 3. Uint32 wraparound in BindGPU* (first_slot + num_bindings wrapping below MAX) must be rejected without calling backend */
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cb != NULL);
    FakeCommandBuffer *fake_cb = (FakeCommandBuffer *)cb;
    SDL_GPUTexture *color_tex = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
    REQUIRE(color_tex != NULL);

    SDL_GPUColorTargetInfo ct;
    SDL_zero(ct);
    ct.texture = color_tex;
    ct.load_op = SDL_GPU_LOADOP_DONT_CARE;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, NULL);
    REQUIRE(rp != NULL);

    const int calls_before = fake_cb->num_backend_calls;
    SDL_GPUBufferBinding vbs[2];
    SDL_zeroa(vbs);
    SDL_GPUTextureSamplerBinding sbs[2];
    SDL_zeroa(sbs);
    SDL_BindGPUVertexBuffers(rp, 0xFFFFFFFFu, vbs, 2u);
    SDL_BindGPUVertexSamplers(rp, 0xFFFFFFFFu, sbs, 2u);
    SDL_BindGPUFragmentSamplers(rp, 0xFFFFFFFFu, sbs, 2u);
    CHECK_INT(fake_cb->num_backend_calls, calls_before);

    SDL_EndGPURenderPass(rp);

    /* 4. Render pass on a non-graphics command buffer must fail BEFORE calling backend BeginRenderPass */
    fake_cb->common.queue_type = SDL_GPU_QUEUE_TRANSFER;
    const int calls_before_bad_rp = fake_cb->num_backend_calls;
    CHECK(SDL_BeginGPURenderPass(cb, &ct, 1, NULL) == NULL);
    CHECK_INT(fake_cb->num_backend_calls, calls_before_bad_rp);
    fake_cb->common.queue_type = SDL_GPU_QUEUE_GRAPHICS;

    CHECK(SDL_SubmitGPUCommandBuffer(cb));
    SDL_ReleaseGPUTexture(device, color_tex);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyProperties(props);
    SDL_Quit();
}

static void wait_timeouts(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = SDL_CreateWindow("gpu_wait_timeouts", 320, 200, 0);
    SDL_GPUFence *fences[2] = {
        (SDL_GPUFence *)&driver.fake_fences[0],
        (SDL_GPUFence *)&driver.fake_fences[1]
    };
    SDL_GPUFence *fences_with_null[2] = { fences[0], NULL };
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;
    Uint32 w = 999, h = 999;

    REQUIRE(window != NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    /* Invalid parameter validation */
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(NULL, true, fences, 1, 0));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, NULL, 1, 0));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences_with_null, 2, 10));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(driver.wait_fences_calls, 0);

    /* Zero fences succeeds immediately without calling the backend */
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, NULL, 0, 0));
    CHECK_INT(driver.wait_fences_calls, 0);

    /* Fence timeout propagation (timeout vs success, wait_all, negative/zero/positive) */
    driver.wait_fences_result = false;
    SDL_SetError("stale error");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 0));
    CHECK_INT(driver.wait_fences_calls, 1);
    CHECK(driver.last_wait_fences_all == true);
    CHECK_INT(driver.last_wait_fences_count, 2);
    CHECK_INT(driver.last_wait_fences_timeout, 0);
    CHECK(*SDL_GetError() == '\0');

    driver.wait_fences_result = true;
    CHECK(SDL_WaitForGPUFencesTimeout(device, false, fences, 2, 25));
    CHECK_INT(driver.wait_fences_calls, 2);
    CHECK(driver.last_wait_fences_all == false);
    CHECK_INT(driver.last_wait_fences_timeout, 25);

    CHECK(SDL_WaitForGPUFencesTimeout(device, true, fences, 1, -1));
    CHECK_INT(driver.wait_fences_calls, 3);
    CHECK_INT(driver.last_wait_fences_timeout, -1);

    /* Swapchain wait timeout validation and dispatch */
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUSwapchainTimeout(NULL, window, 0));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, NULL, 0));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(driver.wait_swapchain_calls, 0);

    driver.wait_swapchain_result = false;
    SDL_SetError("stale error");
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 15));
    CHECK_INT(driver.wait_swapchain_calls, 1);
    CHECK_INT(driver.last_wait_swapchain_timeout, 15);
    CHECK(*SDL_GetError() == '\0');

    driver.wait_swapchain_result = true;
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, -1));
    CHECK_INT(driver.wait_swapchain_calls, 2);
    CHECK_INT(driver.last_wait_swapchain_timeout, -1);

    /* WaitAndAcquireSwapchainTextureTimeout validation and swapchain_texture_acquired tracking */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);

    SDL_ClearError();
    CHECK(!SDL_WaitAndAcquireGPUSwapchainTextureTimeout(NULL, window, &tex, &w, &h, 0));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, NULL, &tex, &w, &h, 0));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, NULL, &w, &h, 0));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(driver.acquire_swapchain_calls, 0);

    /* Timeout yields true with NULL texture and leaves command buffer cancelable */
    driver.acquire_swapchain_result = true;
    driver.acquire_swapchain_gives_texture = false;
    tex = (SDL_GPUTexture *)&driver.fake_swapchain_texture;
    CHECK(SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &tex, &w, &h, 12));
    CHECK(tex == NULL);
    CHECK_INT(w, 0);
    CHECK_INT(h, 0);
    CHECK_INT(driver.last_acquire_swapchain_timeout, 12);
    assertion_count = 0;
    CHECK(SDL_CancelGPUCommandBuffer(cmd));
    CHECK_INT(assertion_count, 0);

    /* Successful acquire marks command buffer as having acquired swapchain texture */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    driver.acquire_swapchain_result = true;
    driver.acquire_swapchain_gives_texture = true;
    CHECK(SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &tex, &w, &h, 50));
    CHECK(tex == (SDL_GPUTexture *)&driver.fake_swapchain_texture);
    CHECK_INT(w, 320);
    CHECK_INT(h, 200);
    CHECK_INT(driver.last_acquire_swapchain_timeout, 50);
    assertion_count = 0;
    CHECK(!SDL_CancelGPUCommandBuffer(cmd));
    CHECK_INT(assertion_count, 1);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    /* Acquiring during an active pass asserts in debug mode */
    {
        SDL_GPUTexture *color_tex = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, 1);
        SDL_GPUColorTargetInfo color_target;
        SDL_GPURenderPass *pass;
        const int calls_before = driver.acquire_swapchain_calls;

        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);
        SDL_zero(color_target);
        color_target.texture = color_tex;
        color_target.load_op = SDL_GPU_LOADOP_DONT_CARE;
        color_target.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(cmd, &color_target, 1, NULL);
        REQUIRE(pass != NULL);

        assertion_count = 0;
        CHECK(!SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &tex, NULL, NULL, 10));
        CHECK_INT(assertion_count, 1);
        CHECK_INT(driver.acquire_swapchain_calls, calls_before);

        SDL_EndGPURenderPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        SDL_ReleaseGPUTexture(device, color_tex);
    }

    SDL_DestroyWindow(window);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static void pipeline_cache_validation(void)
{
    SDL_GPUDevice *device;
    SDL_GPUPipelineCache *cache;
    SDL_GPUPipelineCacheCreateInfo info;
    void *blob;
    size_t blob_size = 999;
    const void *payload = NULL;
    size_t payload_size = 0;
    Uint8 zero_fp[32];
    Uint8 wrong_fp[32];

    SDL_zeroa(zero_fp);
    SDL_memset(wrong_fp, 0x5A, sizeof(wrong_fp));

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, DRIVER_NAME);
    REQUIRE(device != NULL);

    /* Invalid parameters must fail cleanly */
    CHECK(SDL_CreateGPUPipelineCache(NULL, NULL) == NULL);
    SDL_zero(info);
    info.initial_data = NULL;
    info.initial_data_size = 128;
    CHECK(SDL_CreateGPUPipelineCache(device, &info) == NULL);

    CHECK(SDL_GetGPUPipelineCacheData(NULL, NULL, &blob_size) == NULL);
    CHECK_INT((int)blob_size, 0);

    /* NULL createinfo creates an empty cache */
    cache = SDL_CreateGPUPipelineCache(device, NULL);
    REQUIRE(cache != NULL);

    CHECK(SDL_GetGPUPipelineCacheData(device, NULL, &blob_size) == NULL);
    CHECK_INT((int)blob_size, 0);
    CHECK(SDL_GetGPUPipelineCacheData(device, cache, NULL) == NULL);

    /* Serialize and validate envelope integrity */
    blob = SDL_GetGPUPipelineCacheData(device, cache, &blob_size);
    REQUIRE(blob != NULL);
    CHECK_INT((int)blob_size, (int)(SDL_GPU_PIPELINECACHE_HEADER_SIZE + 4));
    CHECK(SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size, SDL_GPU_PIPELINECACHE_BACKEND_VULK, zero_fp, &payload, &payload_size));
    CHECK_INT((int)payload_size, 4);

    /* Wrong backend, wrong fingerprint, truncated blob, trailing byte, and flipped CRC bit must all fail validation */
    CHECK(!SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size, SDL_GPU_PIPELINECACHE_BACKEND_D3D12, zero_fp, &payload, &payload_size));
    CHECK(!SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size, SDL_GPU_PIPELINECACHE_BACKEND_VULK, wrong_fp, &payload, &payload_size));
    CHECK(!SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size - 1, SDL_GPU_PIPELINECACHE_BACKEND_VULK, zero_fp, &payload, &payload_size));
    CHECK(!SDL_GPU_ValidatePipelineCacheBlob(blob, 16, SDL_GPU_PIPELINECACHE_BACKEND_VULK, zero_fp, &payload, &payload_size));

    ((Uint8 *)blob)[SDL_GPU_PIPELINECACHE_HEADER_SIZE] ^= 0x01;
    CHECK(!SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size, SDL_GPU_PIPELINECACHE_BACKEND_VULK, zero_fp, &payload, &payload_size));
    ((Uint8 *)blob)[SDL_GPU_PIPELINECACHE_HEADER_SIZE] ^= 0x01;
    CHECK(SDL_GPU_ValidatePipelineCacheBlob(blob, blob_size, SDL_GPU_PIPELINECACHE_BACKEND_VULK, zero_fp, &payload, &payload_size));

    SDL_free(blob);

    /* NULL pipeline_cache release is a safe no-op */
    SDL_ReleaseGPUPipelineCache(device, NULL);
    SDL_ReleaseGPUPipelineCache(device, cache);

    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static void optional_fragment_shader(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUColorTargetDescription color_target;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_AssertionHandler old_handler;

    old_handler = SDL_GetAssertionHandler(NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    /* Depth-only pipeline with NULL fragment shader and zero color targets must succeed */
    SDL_zero(info);
    info.vertex_shader = (SDL_GPUShader *)&driver.vertex_shader;
    info.fragment_shader = NULL;
    info.target_info.num_color_targets = 0;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    assertion_count = 0;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    CHECK(pipeline != NULL);
    CHECK_INT(assertion_count, 0);
    if (pipeline) {
        CHECK(((FakePipeline *)pipeline)->fragment_shader == NULL);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    }

    /* Pipeline with color targets still requires a non-NULL fragment shader */
    SDL_zero(color_target);
    color_target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.target_info.num_color_targets = 1;
    info.target_info.color_target_descriptions = &color_target;
    assertion_count = 0;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    CHECK(pipeline == NULL);
    CHECK_INT(assertion_count, 1);

    SDL_SetAssertionHandler(old_handler, NULL);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static void transient_texture_validation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *tex;
    SDL_AssertionHandler old_handler;

    REQUIRE(props != 0);
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_TRANSIENT_BOOLEAN, true));

    old_handler = SDL_GetAssertionHandler(NULL);
    SDL_SetAssertionHandler(IgnoreAssertion, NULL);

    /* Transient color target succeeds with zero assertions */
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 16;
    info.height = 16;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.props = props;
    assertion_count = 0;
    tex = SDL_CreateGPUTexture(device, &info);
    CHECK(tex != NULL);
    CHECK_INT(assertion_count, 0);
    if (tex) {
        SDL_ReleaseGPUTexture(device, tex);
    }

    /* Transient depth-stencil target succeeds with zero assertions */
    info.format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    assertion_count = 0;
    tex = SDL_CreateGPUTexture(device, &info);
    CHECK(tex != NULL);
    CHECK_INT(assertion_count, 0);
    if (tex) {
        SDL_ReleaseGPUTexture(device, tex);
    }

    /* Transient texture with SAMPLER usage must fail debug validation */
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    assertion_count = 0;
    tex = SDL_CreateGPUTexture(device, &info);
    CHECK(tex == NULL);
    CHECK_INT(assertion_count, 1);

    /* Transient texture with COMPUTE_STORAGE_WRITE usage must fail debug validation */
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    assertion_count = 0;
    tex = SDL_CreateGPUTexture(device, &info);
    CHECK(tex == NULL);
    CHECK_INT(assertion_count, 1);

    SDL_SetAssertionHandler(old_handler, NULL);
    SDL_DestroyProperties(props);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "blit_in_two_threads", blit_in_two_threads },
    { "blit_without_memory", blit_without_memory },
    { "blit_from_layers_and_slices", blit_from_layers_and_slices },
    { "shader_without_createinfo", shader_without_createinfo },
    { "sampled_integer_formats", sampled_integer_formats },
    { "render_to_layers_and_slices", render_to_layers_and_slices },
    { "compute_pass_with_3d_texture", compute_pass_with_3d_texture },
    { "viewport_of_mip_level", viewport_of_mip_level },
    { "negative_scissor", negative_scissor },
    { "resource_usage_validation", resource_usage_validation },
    { "create_device_properties_oom", create_device_properties_oom },
    { "dual_source_blending_validation", dual_source_blending_validation },
    { "overflow_and_invalid_enum_guards", overflow_and_invalid_enum_guards },
    { "wait_timeouts", wait_timeouts },
    { "pipeline_cache_validation", pipeline_cache_validation },
    { "optional_fragment_shader", optional_fragment_shader },
    { "transient_texture_validation", transient_texture_validation },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
