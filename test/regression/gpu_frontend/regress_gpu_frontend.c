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

#define DRIVER_NAME "private"

typedef struct FakePipeline
{
    GraphicsPipelineCommonHeader header;
    SDL_GPUTextureFormat format;
    SDL_GPUShader *fragment_shader;
} FakePipeline;

typedef struct FakeCommandBuffer
{
    CommandBufferCommonHeader common;

    int num_viewports; /* that were set */
    int num_scissors;

    FakePipeline *pipeline; /* bound now */
    SDL_GPUTextureSamplerBinding source;
    BlitFragmentUniforms uniforms;

    int num_draws;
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
    pipeline->header.num_fragment_samplers = 1;
    pipeline->header.num_fragment_uniform_buffers = 1;
    pipeline->format = info->target_info.color_target_descriptions[0].format;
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

static SDL_GPUCommandBuffer *Fake_AcquireCommandBuffer(SDL_GPURenderer *renderer)
{
    return (SDL_GPUCommandBuffer *)SDL_calloc(1, sizeof(FakeCommandBuffer));
}

static bool Fake_Submit(SDL_GPUCommandBuffer *command_buffer)
{
    SDL_free(command_buffer);
    return true;
}

static void Fake_BeginRenderPass(SDL_GPUCommandBuffer *command_buffer, const SDL_GPURenderPassInfo *info)
{
    ((FakeCommandBuffer *)command_buffer)->pipeline = NULL;
}

static void Fake_EndRenderPass(SDL_GPUCommandBuffer *command_buffer)
{
}

static void Fake_BeginComputePass(SDL_GPUCommandBuffer *command_buffer, const SDL_GPUComputePassInfo *info)
{
}

static void Fake_EndComputePass(SDL_GPUCommandBuffer *command_buffer)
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

static void Fake_BindFragmentSamplers(SDL_GPUCommandBuffer *command_buffer, Uint32 first_slot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 num_bindings)
{
    REQUIRE(first_slot == 0 && num_bindings == 1);
    ((FakeCommandBuffer *)command_buffer)->source = bindings[0];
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
    REQUIRE(result != NULL);

    SDL_zero(driver);
    driver.blit_pipeline_capacity = 2;
    driver.blit_pipelines = (BlitPipelineCacheEntry *)SDL_calloc(driver.blit_pipeline_capacity, sizeof(*driver.blit_pipelines));
    REQUIRE(driver.blit_pipelines != NULL);

    ASSIGN_DRIVER_FUNC(AcquireCommandBuffer, Fake)
    ASSIGN_DRIVER_FUNC(BeginComputePass, Fake)
    ASSIGN_DRIVER_FUNC(BeginRenderPass, Fake)
    ASSIGN_DRIVER_FUNC(BindFragmentSamplers, Fake)
    ASSIGN_DRIVER_FUNC(BindGraphicsPipeline, Fake)
    ASSIGN_DRIVER_FUNC(Blit, Fake)
    ASSIGN_DRIVER_FUNC(CreateGraphicsPipeline, Fake)
    ASSIGN_DRIVER_FUNC(CreateShader, Fake)
    ASSIGN_DRIVER_FUNC(CreateTexture, Fake)
    ASSIGN_DRIVER_FUNC(DestroyDevice, Fake)
    ASSIGN_DRIVER_FUNC(DrawPrimitives, Fake)
    ASSIGN_DRIVER_FUNC(EndComputePass, Fake)
    ASSIGN_DRIVER_FUNC(EndRenderPass, Fake)
    ASSIGN_DRIVER_FUNC(PushFragmentUniformData, Fake)
    ASSIGN_DRIVER_FUNC(ReleaseTexture, Fake)
    ASSIGN_DRIVER_FUNC(SetScissor, Fake)
    ASSIGN_DRIVER_FUNC(SetViewport, Fake)
    ASSIGN_DRIVER_FUNC(Submit, Fake)
    ASSIGN_DRIVER_FUNC(SupportsTextureFormat, Fake)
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
static SDL_AssertState SDLCALL IgnoreAssertion(const SDL_AssertData *data, void *userdata)
{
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

static void *SDLCALL FailingRealloc(void *memory, size_t size)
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
        REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, FailingRealloc, original_free));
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
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
