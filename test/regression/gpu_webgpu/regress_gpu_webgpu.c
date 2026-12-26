/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The WebGPU driver of the GPU API. It is built into this test, because most
 * builds of the library don't have it, and it runs on a fake WebGPU.
 */
#include "SDL_internal.h"

#ifndef SDL_GPU_WEBGPU
#define SDL_GPU_WEBGPU 1
#endif
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtypedef-redefinition"
#endif
#include "gpu/webgpu/SDL_gpu_webgpu.c"
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#include "regression.h"

#include "../../testautomation_memory.h"
#include "fake_webgpu.h"

static SDL_GPUDevice *CreateDeviceWithProperties(SDL_PropertiesID props)
{
    SDL_GPUDevice *device = WebGPUDriver.CreateDevice(false, false, props);

    REQUIRE(device != NULL);
    device->backend = WebGPUDriver.name;
    device->debug_mode = true; /* let the public functions check what the test does */
    return device;
}

static SDL_GPUDevice *CreateDevice(void)
{
    return CreateDeviceWithProperties(0);
}

static void DestroyDevice(SDL_GPUDevice *device)
{
    SDL_DestroyGPUDevice(device);
    CHECK_INT(FakeWebGPU_CountObjects(), 0);
    CHECK_INT(fake.num_errors, 0);
    FakeWebGPU_Quit();
}

static SDL_GPUBuffer *CreateBuffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, Uint32 size)
{
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffer;

    SDL_zero(info);
    info.usage = usage;
    info.size = size;
    buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffer != NULL);
    return buffer;
}

static SDL_GPUTransferBuffer *CreateTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage, Uint32 size)
{
    SDL_GPUTransferBufferCreateInfo info;
    SDL_GPUTransferBuffer *buffer;

    SDL_zero(info);
    info.usage = usage;
    info.size = size;
    buffer = SDL_CreateGPUTransferBuffer(device, &info);
    REQUIRE(buffer != NULL);
    return buffer;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, Uint32 width, Uint32 height)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
}

/* Creates a shader. Only the numbers of bindings are taken from the description, which may be NULL. */
static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const SDL_GPUShaderCreateInfo2 *bindings)
{
    static const Uint8 code[] = "fn main() {}";
    SDL_GPUShaderCreateInfo2 info;

    if (bindings) {
        info = *bindings;
    } else {
        SDL_zero(info);
    }
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.stage = stage;
    return SDL_CreateGPUShader2(device, &info);
}

/* Everything but the shaders comes from the caller */
static SDL_GPUGraphicsPipeline *CreatePipelineFromInfo(SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *pipeline_info, const SDL_GPUShaderCreateInfo2 *vertex_bindings, const SDL_GPUShaderCreateInfo2 *fragment_bindings)
{
    SDL_GPUGraphicsPipelineCreateInfo info = *pipeline_info;
    SDL_GPUGraphicsPipeline *pipeline;

    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_bindings);
    info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_bindings);
    REQUIRE(info.vertex_shader != NULL && info.fragment_shader != NULL);
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    return pipeline;
}

/* A pipeline for a single color target, with these bindings in the shaders */
static SDL_GPUGraphicsPipeline *CreatePipelineWithAllBindings(SDL_GPUDevice *device, SDL_GPUTextureFormat format, const SDL_GPUShaderCreateInfo2 *vertex_bindings, const SDL_GPUShaderCreateInfo2 *fragment_bindings)
{
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUColorTargetDescription target;

    SDL_zero(target);
    target.format = format;
    SDL_zero(info);
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    return CreatePipelineFromInfo(device, &info, vertex_bindings, fragment_bindings);
}

static SDL_GPUGraphicsPipeline *CreatePipelineWithBindings(SDL_GPUDevice *device, SDL_GPUTextureFormat format, const SDL_GPUShaderCreateInfo2 *fragment_bindings)
{
    return CreatePipelineWithAllBindings(device, format, NULL, fragment_bindings);
}

static SDL_GPUGraphicsPipeline *CreatePipeline(SDL_GPUDevice *device, SDL_GPUTextureFormat format)
{
    return CreatePipelineWithBindings(device, format, NULL);
}

static SDL_GPURenderPass *BeginRenderPass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target)
{
    SDL_GPUColorTargetInfo info;
    SDL_GPURenderPass *pass;

    SDL_zero(info);
    info.texture = target;
    info.load_op = SDL_GPU_LOADOP_CLEAR;
    info.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, &info, 1, NULL);
    REQUIRE(pass != NULL);
    return pass;
}

/* The index data starts in the middle of the buffer */
static void index_buffer_offset(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDEX, 64);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass = BeginRenderPass(cmd, target);
    SDL_GPUBufferBinding binding;

    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    binding.buffer = buffer;
    binding.offset = 0;
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 16, 1, 0, 0, 0);
    binding.offset = 40;
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 3, 1, 9, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    CHECK_INT(fake.num_draws, 2);
    CHECK_INT(fake.draws[0].index_offset, 0);
    CHECK_INT(fake.draws[0].index_size, 64);
    CHECK_INT(fake.draws[1].index_offset, 40);
    CHECK_INT(fake.draws[1].index_size, 24);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* Draws with a pipeline that has a depth target, and returns the depth state that was used */
static WGPUDepthStencilState DrawWithDepthState(SDL_GPUDevice *device, const SDL_GPUDepthStencilState *depth_stencil_state, const SDL_GPURasterizerState *rasterizer_state)
{
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 4, 4);
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUDepthStencilTargetInfo target_info;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;
    WGPUDepthStencilState result;

    SDL_zero(info);
    info.depth_stencil_state = *depth_stencil_state;
    info.rasterizer_state = *rasterizer_state;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    pipeline = CreatePipelineFromInfo(device, &info, NULL, NULL);

    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &target_info);
    REQUIRE(pass != NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    REQUIRE(fake.num_draws > 0 && fake.draws[fake.num_draws - 1].render_pipeline != NULL);
    result = fake.draws[fake.num_draws - 1].render_pipeline->depth_stencil;

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    return result;
}

static void depth_test_and_write(void)
{
    static const struct
    {
        bool enable_depth_test;
        bool enable_depth_write;
        SDL_GPUCompareOp compare_op;
        WGPUCompareFunction expected_compare;
        bool expected_write;
    } tests[] = {
        { true, true, SDL_GPU_COMPAREOP_LESS, WGPUCompareFunction_Less, true },
        { true, false, SDL_GPU_COMPAREOP_LESS, WGPUCompareFunction_Less, false },
        { true, false, SDL_GPU_COMPAREOP_EQUAL, WGPUCompareFunction_Equal, false },
        { false, true, SDL_GPU_COMPAREOP_LESS, WGPUCompareFunction_Always, false },
        { false, false, SDL_GPU_COMPAREOP_LESS, WGPUCompareFunction_Always, false },
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUDepthStencilState depth_stencil_state;
    SDL_GPURasterizerState rasterizer_state;
    WGPUDepthStencilState state;
    int i;

    SDL_zero(rasterizer_state);
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_zero(depth_stencil_state);
        depth_stencil_state.enable_depth_test = tests[i].enable_depth_test;
        depth_stencil_state.enable_depth_write = tests[i].enable_depth_write;
        depth_stencil_state.compare_op = tests[i].compare_op;
        state = DrawWithDepthState(device, &depth_stencil_state, &rasterizer_state);
        printf("depth test %d, depth write %d\n", tests[i].enable_depth_test, tests[i].enable_depth_write);
        CHECK_INT(state.depthCompare, tests[i].expected_compare);
        CHECK_INT(state.depthWriteEnabled, tests[i].expected_write ? WGPUOptionalBool_True : WGPUOptionalBool_False);
    }
    DestroyDevice(device);
}

static void depth_bias(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUDepthStencilState depth_stencil_state;
    SDL_GPURasterizerState rasterizer_state;
    WGPUDepthStencilState state;

    SDL_zero(depth_stencil_state);
    SDL_zero(rasterizer_state);
    rasterizer_state.depth_bias_constant_factor = 1000.0f;
    rasterizer_state.depth_bias_slope_factor = -2.5f;
    rasterizer_state.depth_bias_clamp = 0.25f;
    state = DrawWithDepthState(device, &depth_stencil_state, &rasterizer_state);
    CHECK_INT(state.depthBias, 0);
    CHECK(state.depthBiasSlopeScale == 0.0f);
    CHECK(state.depthBiasClamp == 0.0f);

    rasterizer_state.enable_depth_bias = true;
    state = DrawWithDepthState(device, &depth_stencil_state, &rasterizer_state);
    CHECK_INT(state.depthBias, 1000);
    CHECK(state.depthBiasSlopeScale == -2.5f);
    CHECK(state.depthBiasClamp == 0.25f);

    rasterizer_state.depth_bias_constant_factor = -3.0f;
    state = DrawWithDepthState(device, &depth_stencil_state, &rasterizer_state);
    CHECK_INT(state.depthBias, -3);
    DestroyDevice(device);
}

static void blend_constants(void)
{
    const SDL_FColor color = { 0.125f, 0.25f, 0.5f, 0.75f };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass = BeginRenderPass(cmd, target);

    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_SetGPUBlendConstants(pass, color);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    REQUIRE(fake.num_draws == 1);
    CHECK(fake.draws[0].blend_constant.r == 0.125);
    CHECK(fake.draws[0].blend_constant.g == 0.25);
    CHECK(fake.draws[0].blend_constant.b == 0.5);
    CHECK(fake.draws[0].blend_constant.a == 0.75);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static SDL_GPUTexture *CreateTextureWithMips(SDL_GPUDevice *device, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = type;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = usage;
    info.width = 16;
    info.height = 16;
    info.layer_count_or_depth = (type == SDL_GPU_TEXTURETYPE_CUBE) ? 6 : (type == SDL_GPU_TEXTURETYPE_2D) ? 1 : 12;
    info.num_levels = 4;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
}

/* Checks that all bytes of a part of the texture have this value, and that the rest of the texture is empty */
static void CheckTextureFill(SDL_GPUTexture *texture, Uint32 mip_level, Uint32 first_layer, Uint32 num_layers, Uint8 value)
{
    WGPUTexture wgpu_texture = ((WebGPUTextureContainer *)texture)->activeTexture->texture;
    int num_wrong = 0;
    size_t i, layer_size;
    Uint32 mip, z;

    for (mip = 0; mip < wgpu_texture->desc.mipLevelCount; ++mip) {
        const WGPUExtent3D size = FakeMipSize(wgpu_texture, mip);
        layer_size = (size_t)size.width * size.height * 4;
        for (z = 0; z < size.depthOrArrayLayers; ++z) {
            const Uint8 expected = (mip == mip_level && z >= first_layer && z - first_layer < num_layers) ? value : 0;
            for (i = 0; i < layer_size; ++i) {
                if (wgpu_texture->data[mip][z * layer_size + i] != expected && ++num_wrong == 1) {
                    printf("mip level %u, layer %u: byte %u is not 0x%02x\n", (unsigned int)mip, (unsigned int)z, (unsigned int)i, expected);
                }
            }
        }
    }
    CHECK_INT(num_wrong, 0);
}

static void TestRenderToMipLevel(SDL_GPUTextureType type)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTextureWithMips(device, type, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUColorTargetInfo info;

    SDL_zero(info);
    info.texture = texture;
    info.mip_level = 2;
    info.layer_or_depth_plane = 1;
    info.clear_color.r = info.clear_color.g = info.clear_color.b = info.clear_color.a = 1.0f;
    info.load_op = SDL_GPU_LOADOP_CLEAR;
    info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &info, 1, NULL));
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(texture, 2, 1, 1, 0xFF);

    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void render_to_mip_level(void)
{
    TestRenderToMipLevel(SDL_GPU_TEXTURETYPE_2D_ARRAY);
    TestRenderToMipLevel(SDL_GPU_TEXTURETYPE_CUBE_ARRAY);
}

static void render_to_3d_mip_level(void)
{
    TestRenderToMipLevel(SDL_GPU_TEXTURETYPE_3D);
}

/* A pipeline that writes to a texture */
static SDL_GPUComputePipeline *CreateComputePipelineFromCode(SDL_GPUDevice *device, const void *code, size_t code_size)
{
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipeline;

    SDL_zero(info);
    info.code = (const Uint8 *)code;
    info.code_size = code_size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.num_readwrite_storage_textures = 1;
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipeline != NULL);
    return pipeline;
}

static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device)
{
    static const char code[] = "fn main() {}";

    return CreateComputePipelineFromCode(device, code, sizeof(code) - 1);
}

/* The shader gets exactly the code that the app passes */
static void TestComputeShaderCode(const char *code, size_t code_size)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 4, 4);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *pass;
    WGPUShaderModule module;
    char *copy = (char *)SDL_malloc(code_size);

    REQUIRE(copy != NULL);
    SDL_memcpy(copy, code, code_size);
    pipeline = CreateComputePipelineFromCode(device, copy, code_size);
    SDL_memset(copy, 0xEE, code_size);
    SDL_free(copy);

    SDL_zero(binding);
    binding.texture = texture;
    pass = SDL_BeginGPUComputePass(cmd, &binding, 1, NULL, 0);
    REQUIRE(pass != NULL);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    REQUIRE(fake.num_draws == 1);
    module = fake.draws[0].compute_pipeline->module;
    REQUIRE(module->code_size == code_size);
    CHECK(SDL_memcmp(module->code, code, code_size) == 0);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void compute_shader_code(void)
{
    static const char code[] =
        "// \0 is not the end of the code, because its size says where that is.\n"
        "@group(1) @binding(0) var image: texture_storage_2d<rgba8unorm, write>;\n"
        "@compute @workgroup_size(1) fn main() { textureStore(image, vec2(0, 0), vec4(1.0)); }\n";

    TestComputeShaderCode(code, sizeof(code) - 1);
}

static void compute_shader_unterminated(void)
{
    static const char code[] = "@compute @workgroup_size(1) fn main() {}";

    TestComputeShaderCode(code, sizeof(code) - 1);
}

static void TestComputeMipLevel(SDL_GPUTextureType type, Uint32 num_written_layers)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTextureWithMips(device, type, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *pass;

    SDL_zero(binding);
    binding.texture = texture;
    binding.mip_level = 2;
    pass = SDL_BeginGPUComputePass(cmd, &binding, 1, NULL, 0);
    REQUIRE(pass != NULL);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(texture, 2, 0, num_written_layers, FAKE_SHADER_BYTE);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void compute_mip_level(void)
{
    TestComputeMipLevel(SDL_GPU_TEXTURETYPE_2D_ARRAY, 1);
}

static void compute_3d_mip_level(void)
{
    TestComputeMipLevel(SDL_GPU_TEXTURETYPE_3D, 3);
}

static Uint8 *GetBufferData(SDL_GPUBuffer *buffer)
{
    return ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer->data;
}

/* A render pass that lets the fragment shader write to these textures and buffers */
static SDL_GPURenderPass *BeginStoragePass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, SDL_GPUTexture *const *textures, int num_textures, SDL_GPUBuffer *const *buffers, int num_buffers)
{
    SDL_GPUStorageTextureReadWriteBinding texture_bindings[MAX_STORAGE_TEXTURES_PER_STAGE];
    SDL_GPUStorageBufferReadWriteBinding buffer_bindings[MAX_STORAGE_BUFFERS_PER_STAGE];
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo info;
    SDL_GPURenderPass *pass;
    int i;

    SDL_zeroa(texture_bindings);
    for (i = 0; i < num_textures; ++i) {
        texture_bindings[i].texture = textures[i];
    }
    SDL_zeroa(buffer_bindings);
    for (i = 0; i < num_buffers; ++i) {
        buffer_bindings[i].buffer = buffers[i];
    }
    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target_info;
    info.num_color_targets = 1;
    info.readwrite_fragment_storage_texture_bindings = texture_bindings;
    info.num_readwrite_fragment_storage_texture_bindings = num_textures;
    info.readwrite_fragment_storage_buffer_bindings = buffer_bindings;
    info.num_readwrite_fragment_storage_buffer_bindings = num_buffers;
    pass = SDL_BeginGPURenderPass2(cmd, &info);
    REQUIRE(pass != NULL);
    return pass;
}

/* The bindings for samplers, storage textures and storage buffers of the fragment shader */
static WGPUBindGroup GetFragmentBindings(int draw)
{
    REQUIRE(draw < fake.num_draws && fake.draws[draw].groups[2] != NULL);
    return fake.draws[draw].groups[2];
}

/* A fragment shader with as many bindings as possible */
static void all_fragment_bindings(void)
{
    SDL_GPUDevice *device;
    SDL_GPUTexture *target;
    SDL_GPUTexture *textures[MAX_TEXTURE_SAMPLERS_PER_STAGE + 2 * MAX_STORAGE_TEXTURES_PER_STAGE];
    SDL_GPUBuffer *buffers[2 * MAX_STORAGE_BUFFERS_PER_STAGE];
    SDL_GPUTexture *const *readonly_textures = &textures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    SDL_GPUTexture *const *readwrite_textures = &readonly_textures[MAX_STORAGE_TEXTURES_PER_STAGE];
    SDL_GPUTextureSamplerBinding samplers[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUSampler *sampler;
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *pass;
    WGPUBindGroup group;
    int i;

    fake.no_storage_limits = true;
    device = CreateDevice();
    target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_zero(sampler_info);
    sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(sampler != NULL);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE;
        if (i < MAX_TEXTURE_SAMPLERS_PER_STAGE) {
            usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        } else if (i < MAX_TEXTURE_SAMPLERS_PER_STAGE + MAX_STORAGE_TEXTURES_PER_STAGE) {
            usage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ;
        }
        textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, usage, 4, 4);
    }
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        buffers[i] = CreateBuffer(device, i < MAX_STORAGE_BUFFERS_PER_STAGE ? SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ : SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    }
    for (i = 0; i < SDL_arraysize(samplers); ++i) {
        samplers[i].texture = textures[i];
        samplers[i].sampler = sampler;
    }
    SDL_zero(bindings);
    bindings.num_samplers = MAX_TEXTURE_SAMPLERS_PER_STAGE;
    bindings.num_readonly_storage_textures = MAX_STORAGE_TEXTURES_PER_STAGE;
    bindings.num_readonly_storage_buffers = MAX_STORAGE_BUFFERS_PER_STAGE;
    bindings.num_readwrite_storage_textures = MAX_STORAGE_TEXTURES_PER_STAGE;
    bindings.num_readwrite_storage_buffers = MAX_STORAGE_BUFFERS_PER_STAGE;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = BeginStoragePass(cmd, target, readwrite_textures, MAX_STORAGE_TEXTURES_PER_STAGE, &buffers[MAX_STORAGE_BUFFERS_PER_STAGE], MAX_STORAGE_BUFFERS_PER_STAGE);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, MAX_TEXTURE_SAMPLERS_PER_STAGE);
    SDL_BindGPUFragmentStorageTextures(pass, 0, readonly_textures, MAX_STORAGE_TEXTURES_PER_STAGE);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, buffers, MAX_STORAGE_BUFFERS_PER_STAGE);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    group = GetFragmentBindings(0);
    REQUIRE(group->num_entries == 64);
    for (i = 0; i < 64; ++i) {
        const WGPUBindGroupEntry *entry = &group->entries[i];
        CHECK_INT(entry->binding, i);
        if (i < 32) {
            if (i % 2 == 0) {
                CHECK(entry->textureView != NULL && entry->textureView->texture == ((WebGPUTextureContainer *)textures[i / 2])->activeTexture->texture);
            } else {
                CHECK(entry->sampler != NULL);
            }
        } else if (i < 40) {
            CHECK(entry->textureView != NULL && entry->textureView->texture == ((WebGPUTextureContainer *)readonly_textures[i - 32])->activeTexture->texture);
        } else if (i < 48) {
            CHECK(entry->buffer == ((WebGPUBufferContainer *)buffers[i - 40])->activeBuffer->buffer);
        } else if (i < 56) {
            CHECK(entry->textureView != NULL && entry->textureView->texture == ((WebGPUTextureContainer *)readwrite_textures[i - 48])->activeTexture->texture);
        } else {
            CHECK(entry->buffer == ((WebGPUBufferContainer *)buffers[i - 56 + 8])->activeBuffer->buffer);
        }
    }

    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_ReleaseGPUTexture(device, textures[i]);
    }
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        SDL_ReleaseGPUBuffer(device, buffers[i]);
    }
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUSampler(device, sampler);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    DestroyDevice(device);
}

static WGPUTexture GetTexture(SDL_GPUTexture *texture)
{
    return ((WebGPUTextureContainer *)texture)->activeTexture->texture;
}

static WGPUBuffer GetBuffer(SDL_GPUBuffer *buffer)
{
    return ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer;
}

/* Each pipeline uses the bindings that it has, no matter what else is bound, and the other ones are still there for the next pipeline */
static void switched_pipelines(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUTexture *sampled = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
    SDL_GPUTexture *readonly_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ, 4, 4);
    SDL_GPUTexture *readwrite_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE, 4, 4);
    SDL_GPUBuffer *readonly_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 16);
    SDL_GPUBuffer *readwrite_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    SDL_GPUGraphicsPipeline *pipelines[2];
    SDL_GPUShaderCreateInfo2 vertex_bindings, fragment_bindings;
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;
    WGPUBindGroup group;
    int i;

    SDL_zero(sampler_info);
    binding.texture = sampled;
    binding.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(binding.sampler != NULL);

    /* the first pipeline has everything, the second one only has what comes last */
    SDL_zero(vertex_bindings);
    SDL_zero(fragment_bindings);
    vertex_bindings.num_readonly_storage_buffers = 1;
    fragment_bindings.num_readwrite_storage_buffers = 1;
    pipelines[1] = CreatePipelineWithAllBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &vertex_bindings, &fragment_bindings);
    vertex_bindings.num_samplers = 1;
    vertex_bindings.num_readonly_storage_textures = 1;
    fragment_bindings.num_samplers = 1;
    fragment_bindings.num_readonly_storage_textures = 1;
    fragment_bindings.num_readonly_storage_buffers = 1;
    fragment_bindings.num_readwrite_storage_textures = 1;
    pipelines[0] = CreatePipelineWithAllBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &vertex_bindings, &fragment_bindings);

    pass = BeginStoragePass(cmd, target, &readwrite_texture, 1, &readwrite_buffer, 1);
    SDL_BindGPUVertexSamplers(pass, 0, &binding, 1);
    SDL_BindGPUVertexStorageTextures(pass, 0, &readonly_texture, 1);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &readonly_buffer, 1);
    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
    SDL_BindGPUFragmentStorageTextures(pass, 0, &readonly_texture, 1);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, &readonly_buffer, 1);
    for (i = 0; i < 3; ++i) {
        SDL_BindGPUGraphicsPipeline(pass, pipelines[i % 2]);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    REQUIRE(fake.num_draws == 3);
    for (i = 0; i < 3; i += 2) {
        group = fake.draws[i].groups[0];
        REQUIRE(group != NULL && group->num_entries == 4);
        CHECK(group->entries[0].textureView != NULL && group->entries[0].textureView->texture == GetTexture(sampled));
        CHECK(group->entries[1].sampler != NULL);
        CHECK(group->entries[2].textureView != NULL && group->entries[2].textureView->texture == GetTexture(readonly_texture));
        CHECK(group->entries[3].buffer == GetBuffer(readonly_buffer));

        group = GetFragmentBindings(i);
        REQUIRE(group->num_entries == 6);
        CHECK(group->entries[0].textureView != NULL && group->entries[0].textureView->texture == GetTexture(sampled));
        CHECK(group->entries[1].sampler != NULL);
        CHECK(group->entries[2].textureView != NULL && group->entries[2].textureView->texture == GetTexture(readonly_texture));
        CHECK(group->entries[3].buffer == GetBuffer(readonly_buffer));
        CHECK(group->entries[4].textureView != NULL && group->entries[4].textureView->texture == GetTexture(readwrite_texture));
        CHECK(group->entries[5].buffer == GetBuffer(readwrite_buffer));
    }
    group = fake.draws[1].groups[0];
    REQUIRE(group != NULL && group->num_entries == 1);
    CHECK(group->entries[0].buffer == GetBuffer(readonly_buffer));
    group = GetFragmentBindings(1);
    REQUIRE(group->num_entries == 1);
    CHECK(group->entries[0].buffer == GetBuffer(readwrite_buffer));

    SDL_ReleaseGPUGraphicsPipeline(device, pipelines[0]);
    SDL_ReleaseGPUGraphicsPipeline(device, pipelines[1]);
    SDL_ReleaseGPUSampler(device, binding.sampler);
    SDL_ReleaseGPUBuffer(device, readonly_buffer);
    SDL_ReleaseGPUBuffer(device, readwrite_buffer);
    SDL_ReleaseGPUTexture(device, readonly_texture);
    SDL_ReleaseGPUTexture(device, readwrite_texture);
    SDL_ReleaseGPUTexture(device, sampled);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* What is bound in a render pass is not bound in the next one, and also not for a pipeline that doesn't have such bindings */
static void stale_bindings(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUBuffer *vertices = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_INDEX, 16);
    SDL_GPUBuffer *readonly[2], *readwrite;
    SDL_GPUGraphicsPipeline *pipelines[4];
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUBufferBinding binding;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;
    int i;

    readonly[0] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 16);
    readonly[1] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 16);
    readwrite = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    for (i = 0; i < SDL_arraysize(pipelines); ++i) {
        SDL_zero(bindings);
        bindings.num_readonly_storage_buffers = (i < 3) ? 2 - i : 1;
        bindings.num_readwrite_storage_buffers = (i < 3) ? 1 : 0;
        pipelines[i] = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);
    }

    pass = BeginStoragePass(cmd, target, NULL, 0, &readwrite, 1);
    binding.buffer = vertices;
    binding.offset = 0;
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_BindGPUGraphicsPipeline(pass, pipelines[0]);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, readonly, 2);
    for (i = 0; i < 3; ++i) {
        SDL_BindGPUGraphicsPipeline(pass, pipelines[i]);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);

    pass = BeginStoragePass(cmd, target, NULL, 0, NULL, 0);
    SDL_BindGPUGraphicsPipeline(pass, pipelines[3]);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, readonly, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    REQUIRE(fake.num_draws == 4);
    CHECK_INT(GetFragmentBindings(0)->num_entries, 3);
    CHECK_INT(GetFragmentBindings(1)->num_entries, 2);
    CHECK(GetFragmentBindings(1)->entries[0].buffer == ((WebGPUBufferContainer *)readonly[0])->activeBuffer->buffer);
    CHECK_INT(GetFragmentBindings(2)->num_entries, 1);
    CHECK(GetFragmentBindings(2)->entries[0].buffer == ((WebGPUBufferContainer *)readwrite)->activeBuffer->buffer);
    CHECK(fake.draws[2].vertex_buffers[0] != NULL && fake.draws[2].index_buffer != NULL);
    CHECK_INT(GetFragmentBindings(3)->num_entries, 1);
    CHECK(GetFragmentBindings(3)->entries[0].buffer == ((WebGPUBufferContainer *)readonly[0])->activeBuffer->buffer);
    CHECK(fake.draws[3].vertex_buffers[0] == NULL && fake.draws[3].index_buffer == NULL);

    for (i = 0; i < SDL_arraysize(pipelines); ++i) {
        SDL_ReleaseGPUGraphicsPipeline(device, pipelines[i]);
    }
    SDL_ReleaseGPUBuffer(device, vertices);
    SDL_ReleaseGPUBuffer(device, readonly[0]);
    SDL_ReleaseGPUBuffer(device, readonly[1]);
    SDL_ReleaseGPUBuffer(device, readwrite);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* A fragment shader writes to a buffer and two textures that were only created for that */
static void TestFragmentStorageWrite(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    SDL_GPUTexture *textures[2];
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *pass;
    int i;

    textures[0] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE, 4, 4);
    textures[1] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE, 4, 4);
    SDL_zero(bindings);
    bindings.num_readwrite_storage_textures = 2;
    bindings.num_readwrite_storage_buffers = 1;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = BeginStoragePass(cmd, target, textures, 2, &buffer, 1);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    for (i = 0; i < 16; ++i) {
        CHECK_INT(GetBufferData(buffer)[i], FAKE_SHADER_BYTE);
    }
    CheckTextureFill(textures[0], 0, 0, 1, FAKE_SHADER_BYTE);
    CheckTextureFill(textures[1], 0, 0, 1, FAKE_SHADER_BYTE);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, textures[0]);
    SDL_ReleaseGPUTexture(device, textures[1]);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

static void fragment_storage_write(void)
{
    TestFragmentStorageWrite();
}

/* The shader can only write to the RGBA texture here */
static void fragment_storage_write_only(void)
{
    FakeWebGPU_RemoveFeature(WGPUFeatureName_TextureFormatsTier2);
    TestFragmentStorageWrite();
}

/* WebGPU has no writable storage in vertex shaders, so it has to be left out if the vertex shader does not use it */
static void vertex_storage_write(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE, 4, 4);
    SDL_GPUBuffer *buffers[2];
    SDL_GPUStorageTextureReadWriteBinding texture_binding;
    SDL_GPUStorageBufferReadWriteBinding buffer_bindings[2];
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo info;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *pass;

    buffers[0] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    buffers[1] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, 16);
    SDL_zero(bindings);
    bindings.num_readwrite_storage_buffers = 1;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);

    SDL_zero(texture_binding);
    texture_binding.texture = texture;
    SDL_zeroa(buffer_bindings);
    buffer_bindings[0].buffer = buffers[0];
    buffer_bindings[1].buffer = buffers[1];
    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target_info;
    info.num_color_targets = 1;
    info.readwrite_vertex_storage_texture_bindings = &texture_binding;
    info.num_readwrite_vertex_storage_texture_bindings = 1;
    info.readwrite_vertex_storage_buffer_bindings = &buffer_bindings[0];
    info.num_readwrite_vertex_storage_buffer_bindings = 1;
    info.readwrite_fragment_storage_buffer_bindings = &buffer_bindings[1];
    info.num_readwrite_fragment_storage_buffer_bindings = 1;

    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPURenderPass2(cmd, &info);
    REQUIRE(pass != NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(fake.num_draws, 1);
    CHECK_INT(GetBufferData(buffers[1])[0], FAKE_SHADER_BYTE);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUBuffer(device, buffers[0]);
    SDL_ReleaseGPUBuffer(device, buffers[1]);
    DestroyDevice(device);
}

static void clip_distances(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, true);
    CHECK(WebGPUDriver.PrepareDriver(NULL, props));
    device = CreateDeviceWithProperties(props);
    CHECK(FakeDeviceHasFeature(((WebGPURenderer *)device->driverData)->device, WGPUFeatureName_ClipDistances));
    DestroyDevice(device);
    SDL_DestroyProperties(props);
}

/* The driver can't be used if the adapter has no clip distances, but only if the app wants them */
static void missing_clip_distances(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();

    FakeWebGPU_RemoveFeature(WGPUFeatureName_ClipDistances);
    CHECK(WebGPUDriver.PrepareDriver(NULL, props));
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, true);
    CHECK(!WebGPUDriver.PrepareDriver(NULL, props));
    CHECK_INT(FakeWebGPU_CountObjects(), 0);
    CHECK_INT(fake.num_errors, 0);
    SDL_DestroyProperties(props);
}

static void dual_source_blending(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;
    SDL_GPUShader *vertex_shader;
    SDL_GPUShader *fragment_shader;
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, true);
    CHECK(WebGPUDriver.PrepareDriver(NULL, props));
    device = CreateDeviceWithProperties(props);
    CHECK(FakeDeviceHasFeature(((WebGPURenderer *)device->driverData)->device, WGPUFeatureName_DualSourceBlending));

    vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, NULL);
    fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, NULL);
    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    target.blend_state.enable_blend = true;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC1_COLOR;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_COLOR;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC1_ALPHA;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_zero(info);
    info.vertex_shader = vertex_shader;
    info.fragment_shader = fragment_shader;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.target_info.num_color_targets = 1;
    info.target_info.color_target_descriptions = &target;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUShader(device, vertex_shader);
    SDL_ReleaseGPUShader(device, fragment_shader);
    DestroyDevice(device);
    SDL_DestroyProperties(props);
}

static void missing_dual_source_blending(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();

    FakeWebGPU_RemoveFeature(WGPUFeatureName_DualSourceBlending);
    CHECK(WebGPUDriver.PrepareDriver(NULL, props));
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, true);
    CHECK(!WebGPUDriver.PrepareDriver(NULL, props));
    CHECK_INT(FakeWebGPU_CountObjects(), 0);
    CHECK_INT(fake.num_errors, 0);
    SDL_DestroyProperties(props);
}

/* A buffer for query results that is full of 0xEE */
static SDL_GPUBuffer *CreateQueryBuffer(SDL_GPUDevice *device, Uint32 size)
{
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, size);

    memset(GetBufferData(buffer), 0xEE, size);
    return buffer;
}

static Uint64 GetQueryResult(SDL_GPUBuffer *buffer, Uint32 offset)
{
    Uint64 result;

    memcpy(&result, GetBufferData(buffer) + offset, sizeof(result));
    return result;
}

static void ClearTargetWithTimestamps(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, SDL_GPUBuffer *buffer, Uint32 start_offset, Uint32 end_offset)
{
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo info;
    SDL_GPURenderPass *pass;

    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = buffer;
    timestamp_info.pass_start_timestamp_offset = start_offset;
    timestamp_info.pass_end_timestamp_offset = end_offset;
    SDL_zero(target_info);
    target_info.texture = target;
    target_info.clear_color.r = target_info.clear_color.g = target_info.clear_color.b = target_info.clear_color.a = 1.0f;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target_info;
    info.num_color_targets = 1;
    info.timestamp_info = &timestamp_info;
    pass = SDL_BeginGPURenderPass2(cmd, &info);
    REQUIRE(pass != NULL);
    SDL_EndGPURenderPass(pass);
}

static void ComputeWithTimestamps(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *texture, SDL_GPUComputePipeline *pipeline, SDL_GPUBuffer *buffer, Uint32 start_offset, Uint32 end_offset)
{
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePassInfo info;
    SDL_GPUComputePass *pass;

    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = buffer;
    timestamp_info.pass_start_timestamp_offset = start_offset;
    timestamp_info.pass_end_timestamp_offset = end_offset;
    SDL_zero(binding);
    binding.texture = texture;
    SDL_zero(info);
    info.readwrite_storage_texture_bindings = &binding;
    info.num_readwrite_storage_texture_bindings = 1;
    info.timestamp_info = &timestamp_info;
    pass = SDL_BeginGPUComputePass2(cmd, &info);
    REQUIRE(pass != NULL);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
}

/* Without timestamps, the passes still work, and the results are 0 */
static void missing_timestamps(void)
{
    SDL_GPUDevice *device;
    SDL_GPUTexture *target, *texture;
    SDL_GPUBuffer *buffer;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *cmd;

    FakeWebGPU_RemoveFeature(WGPUFeatureName_TimestampQuery);
    device = CreateDevice();
    target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 4, 4);
    buffer = CreateQueryBuffer(device, 40);
    pipeline = CreateComputePipeline(device);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    ClearTargetWithTimestamps(cmd, target, buffer, 0, 8);
    ComputeWithTimestamps(cmd, texture, pipeline, buffer, 24, 32);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(target, 0, 0, 1, 0xFF);
    CheckTextureFill(texture, 0, 0, 1, FAKE_SHADER_BYTE);
    CHECK_INT(GetQueryResult(buffer, 0), 0);
    CHECK_INT(GetQueryResult(buffer, 8), 0);
    CHECK_INT(GetBufferData(buffer)[16], 0xEE);
    CHECK_INT(GetQueryResult(buffer, 24), 0);
    CHECK_INT(GetQueryResult(buffer, 32), 0);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* Each timestamp is written to where it was asked for, and nothing else is */
static void timestamps(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 4, 4);
    SDL_GPUBuffer *buffer = CreateQueryBuffer(device, 8192);
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    int num_changed = 0;
    int i;

    ClearTargetWithTimestamps(cmd, target, buffer, 8, 16);
    ComputeWithTimestamps(cmd, texture, pipeline, buffer, 40, 32);
    ClearTargetWithTimestamps(cmd, target, buffer, 8000, 8184);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(GetQueryResult(buffer, 8), 1);
    CHECK_INT(GetQueryResult(buffer, 16), 2);
    CHECK_INT(GetQueryResult(buffer, 40), 3);
    CHECK_INT(GetQueryResult(buffer, 32), 4);
    CHECK_INT(GetQueryResult(buffer, 8000), 5);
    CHECK_INT(GetQueryResult(buffer, 8184), 6);
    for (i = 0; i < 8192; ++i) {
        num_changed += (GetBufferData(buffer)[i] != 0xEE);
    }
    CHECK_INT(num_changed, 6 * 8);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* A pass with an occlusion query for each offset. The first one contains one draw, the second one two, and so on. */
static void DrawWithQueries(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, const Uint32 *offsets, int num_queries)
{
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo info;
    SDL_GPURenderPass *pass;
    int i, j;

    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target_info;
    info.num_color_targets = 1;
    info.occlusion_buffer = buffer;
    pass = SDL_BeginGPURenderPass2(cmd, &info);
    REQUIRE(pass != NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    for (i = 0; i < num_queries; ++i) {
        SDL_BeginGPUOcclusionQuery(pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, offsets[i]);
        for (j = 0; j <= i; ++j) {
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        }
        SDL_EndGPUOcclusionQuery(pass, offsets[i]);
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
}

static void occlusion_queries(void)
{
    static const Uint32 all_offsets[] = { 0, 8 };
    static const Uint32 single_offset[] = { 16 };
    static const Uint32 mixed_offsets[] = { 48, 8, 1016 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer;
    int num_changed = 0;
    int i;

    /* the queries fill the buffer */
    buffer = CreateQueryBuffer(device, 16);
    DrawWithQueries(device, buffer, all_offsets, 2);
    CHECK_INT(GetQueryResult(buffer, 0), 1);
    CHECK_INT(GetQueryResult(buffer, 8), 2);
    SDL_ReleaseGPUBuffer(device, buffer);

    buffer = CreateQueryBuffer(device, 1024);
    DrawWithQueries(device, buffer, single_offset, 1);
    DrawWithQueries(device, buffer, mixed_offsets, 3);
    DrawWithQueries(device, buffer, NULL, 0);
    CHECK_INT(GetQueryResult(buffer, 16), 1);
    CHECK_INT(GetQueryResult(buffer, 48), 1);
    CHECK_INT(GetQueryResult(buffer, 8), 2);
    CHECK_INT(GetQueryResult(buffer, 1016), 3);
    for (i = 0; i < 1024; ++i) {
        num_changed += (GetBufferData(buffer)[i] != 0xEE);
    }
    CHECK_INT(num_changed, 4 * 8);
    SDL_ReleaseGPUBuffer(device, buffer);

    DestroyDevice(device);
}

/* The extra queries are ignored */
static void too_many_occlusion_queries(void)
{
    Uint32 offsets[MAX_OCCLUSION_QUERIES_PER_PASS + 8];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer = CreateQueryBuffer(device, sizeof(Uint64) * SDL_arraysize(offsets));
    int i;

    device->debug_mode = false;
    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        offsets[i] = i * sizeof(Uint64);
    }
    DrawWithQueries(device, buffer, offsets, SDL_arraysize(offsets));
    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        if (i < MAX_OCCLUSION_QUERIES_PER_PASS) {
            CHECK_INT(GetQueryResult(buffer, offsets[i]), i + 1);
        } else {
            CHECK_INT(GetBufferData(buffer)[offsets[i]], 0xEE);
        }
    }

    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

/* Fills the transfer buffer with consecutive numbers */
static void FillTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *buffer, Uint32 size, Uint8 first, bool cycle)
{
    Uint8 *data = (Uint8 *)SDL_MapGPUTransferBuffer(device, buffer, cycle);
    Uint32 i;

    REQUIRE(data != NULL);
    for (i = 0; i < size; ++i) {
        data[i] = (Uint8)(first + i);
    }
    SDL_UnmapGPUTransferBuffer(device, buffer);
}

static void CheckBuffer(SDL_GPUBuffer *buffer, Uint32 offset, Uint32 size, Uint8 first)
{
    const Uint8 *data = GetBufferData(buffer);
    Uint32 i;

    for (i = 0; i < size; ++i) {
        if (data[offset + i] != (Uint8)(first + i)) {
            printf("byte %u of the buffer\n", (unsigned int)(offset + i));
            CHECK_INT(data[offset + i], (Uint8)(first + i));
            break;
        }
    }
}

static void Upload(SDL_GPUCopyPass *pass, SDL_GPUTransferBuffer *transfer_buffer, Uint32 transfer_offset, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 size)
{
    SDL_GPUTransferBufferLocation source;
    SDL_GPUBufferRegion destination;

    source.transfer_buffer = transfer_buffer;
    source.offset = transfer_offset;
    destination.buffer = buffer;
    destination.offset = offset;
    destination.size = size;
    SDL_UploadToGPUBuffer(pass, &source, &destination, false);
}

/* Each command sees what was uploaded before it, and not what is uploaded later */
static void TestUploadOrder(Uint32 pseudo_map_threshold)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTransferBuffer *transfer_buffer;
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUBuffer *copies = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 48);
    SDL_GPUBufferLocation from, to;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);

    ((WebGPURenderer *)device->driverData)->pseudoMapBufferSizeThreshold = pseudo_map_threshold;
    transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 32);

    from.buffer = buffer;
    from.offset = 0;
    to.buffer = copies;
    to.offset = 0;
    FillTransferBuffer(device, transfer_buffer, 32, 10, false);
    Upload(pass, transfer_buffer, 0, buffer, 0, 16);
    SDL_CopyGPUBufferToBuffer(pass, &from, &to, 16, false);
    Upload(pass, transfer_buffer, 16, buffer, 0, 16);
    to.offset = 16;
    SDL_CopyGPUBufferToBuffer(pass, &from, &to, 16, false);
    FillTransferBuffer(device, transfer_buffer, 32, 100, true);
    Upload(pass, transfer_buffer, 4, buffer, 0, 16);
    to.offset = 32;
    SDL_CopyGPUBufferToBuffer(pass, &from, &to, 16, false);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    CheckBuffer(copies, 0, 16, 10);
    CheckBuffer(copies, 16, 16, 26);
    CheckBuffer(copies, 32, 16, 104);
    CheckBuffer(buffer, 0, 16, 104);

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUBuffer(device, copies);
    DestroyDevice(device);
}

static void upload_order(void)
{
    TestUploadOrder(1024);
    TestUploadOrder(0);
}

static void cancelled_upload(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 16);
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);

    FillTransferBuffer(device, transfer_buffer, 16, 10, false);
    Upload(pass, transfer_buffer, 0, buffer, 0, 16);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckBuffer(buffer, 0, 16, 10);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(cmd);
    FillTransferBuffer(device, transfer_buffer, 16, 100, true);
    Upload(pass, transfer_buffer, 0, buffer, 0, 16);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_CancelGPUCommandBuffer(cmd));
    CheckBuffer(buffer, 0, 16, 10);

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

/* WebGPU copies between buffers only from and to multiples of 4 */
static void unaligned_upload(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 23);
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 64);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);

    FillTransferBuffer(device, transfer_buffer, 23, 1, false);
    Upload(pass, transfer_buffer, 0, buffer, 0, 23);
    Upload(pass, transfer_buffer, 5, buffer, 24, 16);
    Upload(pass, transfer_buffer, 14, buffer, 44, 9);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    CheckBuffer(buffer, 0, 23, 1);
    CheckBuffer(buffer, 24, 16, 6);
    CHECK_INT(GetBufferData(buffer)[40], 0);
    CheckBuffer(buffer, 44, 9, 15);
    CHECK_INT(GetBufferData(buffer)[56], 0);

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

/* A copy between a transfer buffer and a part of a texture */
typedef struct TexelCopy
{
    SDL_GPUTextureFormat format;
    SDL_GPUTextureType type;
    Uint32 size[3]; /* of the texture, the last one is the depth or the number of layers */
    Uint32 num_levels;

    Uint32 mip_level;
    Uint32 layer;
    Uint32 pos[3];
    Uint32 region[3];

    Uint32 offset;
    Uint32 pixels_per_row;
    Uint32 rows_per_layer;
} TexelCopy;

/* Never 0 */
static Uint8 GetPattern(size_t i)
{
    return (Uint8)(1 + (i * 7 + i / 256 * 3) % 255);
}

/* Checks that a texture (data is NULL) or a buffer has the copied bytes in the right place, and nothing else has changed */
static void CheckTexels(const TexelCopy *copy, WGPUTexture texture, const Uint8 *data, size_t size, const FakeFormat *format)
{
    const Uint32 row_size = (copy->region[0] + format->block_width - 1) / format->block_width * format->bytes;
    const Uint32 num_rows = (copy->region[1] + format->block_height - 1) / format->block_height;
    const size_t row_pitch = copy->pixels_per_row ? copy->pixels_per_row / format->block_width * format->bytes : row_size;
    const size_t layer_pitch = row_pitch * (copy->rows_per_layer ? copy->rows_per_layer / format->block_height : num_rows);
    const Uint8 *region = FakeTexel(texture, copy->mip_level, copy->pos[0] / format->block_width, copy->pos[1] / format->block_height, copy->pos[2] + copy->layer);
    const WGPUExtent3D blocks = FakeMipBlocks(texture, copy->mip_level);
    const size_t texture_row_pitch = (size_t)blocks.width * format->bytes;
    int num_wrong = 0;
    size_t num_changed = 0;
    size_t i, x, y, z;
    Uint32 mip;

    for (z = 0; z < copy->region[2]; ++z) {
        for (y = 0; y < num_rows; ++y) {
            for (x = 0; x < row_size; ++x) {
                const size_t pos = copy->offset + z * layer_pitch + y * row_pitch + x;
                const Uint8 *texel = region + (z * blocks.height + y) * texture_row_pitch + x;
                const Uint8 expected = data ? *texel : GetPattern(pos);
                const Uint8 value = data ? data[pos] : *texel;
                if (value != expected && ++num_wrong == 1) {
                    printf("byte %d of row %d in layer %d is 0x%02x, expected 0x%02x\n", (int)x, (int)y, (int)z, value, expected);
                }
            }
        }
    }
    CHECK_INT(num_wrong, 0);

    if (data) {
        for (i = 0; i < size; ++i) {
            num_changed += (data[i] != 0);
        }
    } else {
        for (mip = 0; mip < texture->desc.mipLevelCount; ++mip) {
            const WGPUExtent3D mip_blocks = FakeMipBlocks(texture, mip);
            size = (size_t)mip_blocks.width * mip_blocks.height * mip_blocks.depthOrArrayLayers * format->bytes;
            for (i = 0; i < size; ++i) {
                num_changed += (texture->data[mip][i] != 0);
            }
        }
    }
    CHECK_INT(num_changed, row_size * num_rows * copy->region[2]);
}

/* Uploads to a texture, and downloads from it. The buffers are as small as possible. */
static void TestTexelCopy(const TexelCopy *copy, Uint32 pseudo_map_threshold)
{
    SDL_GPUDevice *device = CreateDevice();
    const FakeFormat format = FakeGetFormat(SDLToWebGPU_TextureFormat[copy->format]);
    const Uint32 row_size = (copy->region[0] + format.block_width - 1) / format.block_width * format.bytes;
    const Uint32 num_rows = (copy->region[1] + format.block_height - 1) / format.block_height;
    const Uint32 row_pitch = copy->pixels_per_row ? copy->pixels_per_row / format.block_width * format.bytes : row_size;
    const Uint32 layer_pitch = row_pitch * (copy->rows_per_layer ? copy->rows_per_layer / format.block_height : num_rows);
    const Uint32 size = copy->offset + (copy->region[2] - 1) * layer_pitch + (num_rows - 1) * row_pitch + row_size;
    SDL_GPUTextureCreateInfo texture_info;
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *upload_buffer, *download_buffer;
    SDL_GPUTextureTransferInfo info;
    SDL_GPUTextureRegion region;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *pass;
    WGPUTexture wgpu_texture;
    WGPUBuffer wgpu_buffer;
    Uint8 *data;
    Uint32 i;

    ((WebGPURenderer *)device->driverData)->pseudoMapBufferSizeThreshold = pseudo_map_threshold;
    SDL_zero(texture_info);
    texture_info.type = copy->type;
    texture_info.format = copy->format;
    texture_info.usage = format.depth ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET : SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = copy->size[0];
    texture_info.height = copy->size[1];
    texture_info.layer_count_or_depth = copy->size[2];
    texture_info.num_levels = copy->num_levels;
    texture = SDL_CreateGPUTexture(device, &texture_info);
    REQUIRE(texture != NULL);
    wgpu_texture = ((WebGPUTextureContainer *)texture)->activeTexture->texture;

    upload_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size);
    data = (Uint8 *)SDL_MapGPUTransferBuffer(device, upload_buffer, false);
    REQUIRE(data != NULL);
    for (i = 0; i < size; ++i) {
        data[i] = GetPattern(i);
    }
    SDL_UnmapGPUTransferBuffer(device, upload_buffer);

    SDL_zero(info);
    info.transfer_buffer = upload_buffer;
    info.offset = copy->offset;
    info.pixels_per_row = copy->pixels_per_row;
    info.rows_per_layer = copy->rows_per_layer;
    SDL_zero(region);
    region.texture = texture;
    region.mip_level = copy->mip_level;
    region.layer = copy->layer;
    region.x = copy->pos[0];
    region.y = copy->pos[1];
    region.z = copy->pos[2];
    region.w = copy->region[0];
    region.h = copy->region[1];
    region.d = copy->region[2];
    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(pass, &info, &region, false);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTexels(copy, wgpu_texture, NULL, 0, &format);

    download_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size);
    wgpu_buffer = ((WebGPUBufferContainer *)download_buffer)->activeBuffer->buffer;
    info.transfer_buffer = download_buffer;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(pass, &region, &info);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTexels(copy, wgpu_texture, wgpu_buffer->data, (size_t)wgpu_buffer->size, &format);

    if (fake.num_errors) {
        printf("^ format %d, region %ux%ux%u, %u pixels per row, %u rows per layer, offset %u\n", (int)copy->format,
               (unsigned int)copy->region[0], (unsigned int)copy->region[1], (unsigned int)copy->region[2],
               (unsigned int)copy->pixels_per_row, (unsigned int)copy->rows_per_layer, (unsigned int)copy->offset);
    }

    SDL_ReleaseGPUTransferBuffer(device, upload_buffer);
    SDL_ReleaseGPUTransferBuffer(device, download_buffer);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void TestTexelCopies(const TexelCopy *copies, int num_copies)
{
    int i;

    for (i = 0; i < num_copies; ++i) {
        TestTexelCopy(&copies[i], 1024 * 1024);
        TestTexelCopy(&copies[i], 0);
    }
}

/* Tightly packed rows, whole and in the middle of a mip level and layer */
static void texture_copy(void)
{
    static const TexelCopy copies[] = {
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 4, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 4, 1 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 1, 1, 1 }, 1, 0, 0, { 0, 0, 0 }, { 1, 1, 1 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D_ARRAY, { 64, 32, 3 }, 3, 1, 2, { 5, 3, 0 }, { 17, 9, 1 }, 12, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 4, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 4, 1 }, 8, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, { 128, 4, 1 }, 1, 0, 0, { 0, 0, 0 }, { 128, 4, 1 }, 0, 0, 0 },
    };

    TestTexelCopies(copies, SDL_arraysize(copies));
}

/* The rows are further apart than they are long */
static void texture_copy_pitch(void)
{
    static const TexelCopy copies[] = {
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 8, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 8, 1 }, 0, 128, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 8, 1 }, 1, 0, 0, { 8, 2, 0 }, { 30, 5, 1 }, 20, 40, 7 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 8, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 1, 1 }, 0, 100, 0 },
        { SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 4, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 4, 1 }, 4, 70, 0 },
    };

    TestTexelCopies(copies, SDL_arraysize(copies));
}

/* More than one layer at a time */
static void texture_copy_3d(void)
{
    static const TexelCopy copies[] = {
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, { 64, 4, 3 }, 1, 0, 0, { 0, 0, 0 }, { 64, 4, 3 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, { 64, 4, 3 }, 1, 0, 0, { 0, 0, 0 }, { 64, 4, 3 }, 256, 0, 6 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, { 16, 16, 16 }, 2, 1, 0, { 2, 1, 3 }, { 5, 3, 4 }, 4, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, { 16, 16, 16 }, 2, 1, 0, { 0, 0, 1 }, { 8, 3, 4 }, 0, 12, 5 },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, { 64, 1, 4 }, 1, 0, 0, { 0, 0, 0 }, { 64, 1, 4 }, 0, 0, 0 },
    };

    TestTexelCopies(copies, SDL_arraysize(copies));
}

/* The rows of compressed textures consist of blocks */
static void texture_copy_blocks(void)
{
    static const TexelCopy copies[] = {
        { SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, { 32, 32, 1 }, 5, 0, 0, { 0, 0, 0 }, { 32, 32, 1 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, { 32, 32, 1 }, 5, 4, 0, { 0, 0, 0 }, { 2, 2, 1 }, 8, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 32, 1 }, 1, 0, 0, { 0, 0, 0 }, { 64, 32, 1 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, { 64, 32, 1 }, 1, 0, 0, { 8, 4, 0 }, { 24, 12, 1 }, 16, 40, 16 },
        { SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM, SDL_GPU_TEXTURETYPE_2D, { 40, 40, 1 }, 1, 0, 0, { 8, 5, 0 }, { 24, 20, 1 }, 16, 0, 0 },
    };

    TestTexelCopies(copies, SDL_arraysize(copies));
}

/* The length of the rows is not a multiple of 4 bytes */
static void texture_copy_small_texels(void)
{
    static const TexelCopy copies[] = {
        { SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 5, 5, 1 }, 1, 0, 0, { 0, 0, 0 }, { 5, 5, 1 }, 0, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 32, 8, 1 }, 1, 0, 0, { 3, 1, 0 }, { 7, 3, 1 }, 3, 9, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 1, 1, 1 }, 1, 0, 0, { 0, 0, 0 }, { 1, 1, 1 }, 1, 0, 0 },
        { SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, SDL_GPU_TEXTURETYPE_2D, { 8, 8, 1 }, 1, 0, 0, { 1, 1, 0 }, { 3, 3, 1 }, 2, 0, 0 },
    };

    TestTexelCopies(copies, SDL_arraysize(copies));
}

/* A buffer that is in use is replaced if the copy asks for it */
static void texture_to_buffer_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 64, 1);
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 256);
    const WebGPUBuffer *first = ((WebGPUBufferContainer *)buffer)->activeBuffer;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureCopyInfo info;
    SDL_GPUTextureRegion region;

    memset(((WebGPUTextureContainer *)texture)->activeTexture->texture->data[0], 0x11, 256);
    SDL_zero(info);
    info.buffer = buffer;
    SDL_zero(region);
    region.texture = texture;
    region.w = 64;
    region.h = 1;
    region.d = 1;
    SDL_CopyGPUTextureToBuffer(pass, &region, &info, true);
    CHECK(((WebGPUBufferContainer *)buffer)->activeBuffer == first);
    SDL_CopyGPUTextureToBuffer(pass, &region, &info, false);
    CHECK(((WebGPUBufferContainer *)buffer)->activeBuffer == first);
    SDL_CopyGPUTextureToBuffer(pass, &region, &info, true);
    CHECK(((WebGPUBufferContainer *)buffer)->activeBuffer != first);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(GetBufferData(buffer)[255], 0x11);

    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

typedef struct UsedResources
{
    SDL_GPUTransferBuffer *transfer_buffer;
    SDL_GPUBuffer *buffer;
    SDL_GPUTexture *texture;
    SDL_GPUTexture *target;
} UsedResources;

static int CountResources(void)
{
    return fake.num_objects[FAKE_BUFFER] + fake.num_objects[FAKE_TEXTURE] + fake.num_objects[FAKE_TEXTURE_VIEW] + fake.num_objects[FAKE_COMMAND_ENCODER];
}

/* Records commands that use buffers and textures, and data for a shader */
static SDL_GPUCommandBuffer *UseResources(SDL_GPUDevice *device, UsedResources *resources)
{
    const Uint32 uniform[4] = { 1, 2, 3, 4 };
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy_pass;
    SDL_GPURenderPass *render_pass;
    SDL_GPUTransferBufferLocation location;
    SDL_GPUBufferRegion region;
    SDL_GPUTextureTransferInfo transfer_info;
    SDL_GPUTextureRegion texture_region;

    REQUIRE(cmd != NULL);
    resources->transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 1024);
    resources->buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 1024);
    resources->texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
    resources->target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);

    REQUIRE(SDL_MapGPUTransferBuffer(device, resources->transfer_buffer, false) != NULL);
    SDL_UnmapGPUTransferBuffer(device, resources->transfer_buffer);
    copy_pass = SDL_BeginGPUCopyPass(cmd);
    SDL_zero(location);
    location.transfer_buffer = resources->transfer_buffer;
    SDL_zero(region);
    region.buffer = resources->buffer;
    region.size = 1024;
    SDL_UploadToGPUBuffer(copy_pass, &location, &region, false);
    SDL_zero(transfer_info);
    transfer_info.transfer_buffer = resources->transfer_buffer;
    SDL_zero(texture_region);
    texture_region.texture = resources->texture;
    texture_region.w = 4;
    texture_region.h = 4;
    texture_region.d = 1;
    SDL_UploadToGPUTexture(copy_pass, &transfer_info, &texture_region, false);
    SDL_EndGPUCopyPass(copy_pass);

    render_pass = BeginRenderPass(cmd, resources->target);
    SDL_EndGPURenderPass(render_pass);
    SDL_PushGPUVertexUniformData(cmd, 0, uniform, sizeof(uniform));
    return cmd;
}

static void ReleaseResources(SDL_GPUDevice *device, UsedResources *resources)
{
    SDL_ReleaseGPUTransferBuffer(device, resources->transfer_buffer);
    SDL_ReleaseGPUBuffer(device, resources->buffer);
    SDL_ReleaseGPUTexture(device, resources->texture);
    SDL_ReleaseGPUTexture(device, resources->target);
}

static void DestroyReleasedResources(SDL_GPUDevice *device)
{
    /* once to drop the references of finished command buffers, and once to destroy the resources */
    WEBGPU_INTERNAL_HandlePendingDestroys((WebGPURenderer *)device->driverData);
    WEBGPU_INTERNAL_HandlePendingDestroys((WebGPURenderer *)device->driverData);
}

/* Without this, destroying the device waits forever for the last reference */
static void cancelled_command_buffer(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    UsedResources resources;

    CHECK(SDL_SubmitGPUCommandBuffer(UseResources(device, &resources)));
    ReleaseResources(device, &resources);
    DestroyReleasedResources(device);
    REQUIRE(CountResources() == num_resources);

    CHECK(SDL_CancelGPUCommandBuffer(UseResources(device, &resources)));
    ReleaseResources(device, &resources);
    DestroyReleasedResources(device);
    REQUIRE(CountResources() == num_resources);

    DestroyDevice(device);
}

static void failed_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    UsedResources resources;
    SDL_GPUCommandBuffer *cmd = UseResources(device, &resources);

    fake.fail_finish = true;
    CHECK(!SDL_SubmitGPUCommandBuffer(cmd));
    fake.fail_finish = false;
    ReleaseResources(device, &resources);
    DestroyReleasedResources(device);
    REQUIRE(CountResources() == num_resources);

    DestroyDevice(device);
}

static void failed_submission_fence(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUFence *fence;

    fake.fail_finish = true;
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_AcquireGPUCommandBuffer(device));
    fake.fail_finish = false;
    CHECK(fence == NULL);
    SDL_ReleaseGPUFence(device, fence);

    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_AcquireGPUCommandBuffer(device));
    CHECK(fence != NULL);
    SDL_ReleaseGPUFence(device, fence);
    DestroyDevice(device);
}

/* Apps without a window never acquire a swapchain texture */
static void reclaim_after_idle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    UsedResources resources;
    int i;

    for (i = 0; i < 3; ++i) {
        fake.hold_queue = 3;
        CHECK(SDL_SubmitGPUCommandBuffer(UseResources(device, &resources)));
        ReleaseResources(device, &resources);
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(CountResources(), num_resources);
        CHECK_INT(((WebGPURenderer *)device->driverData)->submittedCommandBufferCount, 0);
    }
    DestroyDevice(device);
}

static void reclaim_after_fence(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    UsedResources resources;
    SDL_GPUFence *fence;
    int i;

    for (i = 0; i < 3; ++i) {
        fake.hold_queue = 3;
        fence = SDL_SubmitGPUCommandBufferAndAcquireFence(UseResources(device, &resources));
        REQUIRE(fence != NULL);
        ReleaseResources(device, &resources);
        CHECK(SDL_WaitForGPUFences(device, true, &fence, 1));
        CHECK_INT(CountResources(), num_resources);
        SDL_ReleaseGPUFence(device, fence);
    }
    DestroyDevice(device);
}

/* The app never waits, but the GPU is done with the work before the next submission */
static void reclaim_after_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    UsedResources resources;
    int i;

    for (i = 0; i < 3; ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(UseResources(device, &resources)));
        ReleaseResources(device, &resources);
        CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
        CHECK_INT(CountResources(), num_resources);
    }
    DestroyDevice(device);
}

/* What unfinished work uses is destroyed later, and nothing waits for that work without need */
static void unfinished_work(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    SDL_GPUFence *finished_fence, *unfinished_fence;
    UsedResources resources;

    finished_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_AcquireGPUCommandBuffer(device));
    REQUIRE(finished_fence != NULL);
    CHECK(SDL_QueryGPUFence(device, finished_fence));

    fake.hold_queue = -1;
    unfinished_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(UseResources(device, &resources));
    REQUIRE(unfinished_fence != NULL);
    SDL_ReleaseGPUFence(device, unfinished_fence);
    ReleaseResources(device, &resources);
    CHECK(SDL_WaitForGPUFences(device, true, &finished_fence, 1));
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    CHECK(CountResources() > num_resources);

    fake.hold_queue = 0;
    SDL_ReleaseGPUFence(device, finished_fence);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(CountResources(), num_resources);
    DestroyDevice(device);
}

/* A sampler can be released while the command buffer that uses it is still being recorded */
static void released_sampler(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;

    SDL_zero(sampler_info);
    binding.texture = texture;
    binding.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(binding.sampler != NULL);
    SDL_zero(bindings);
    bindings.num_samplers = 1;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);

    pass = BeginRenderPass(cmd, target);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
    SDL_ReleaseGPUSampler(device, binding.sampler);
    SDL_ReleaseGPUTexture(device, texture);
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    CHECK(SDL_WaitForGPUIdle(device));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(GetFragmentBindings(0)->num_entries, 2);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* No properties are left of a device and its objects */
static void leaked_properties(void)
{
    const SDL_PropertiesID first = SDL_CreateProperties();
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipeline *graphics_pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUComputePipeline *compute_pipeline = CreateComputePipeline(device);
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *textures[2];
    SDL_PropertiesID last, props;
    int num_leaked = 0;

    SDL_zero(info);
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    textures[0] = SDL_CreateGPUTexture(device, &info);
    info.props = first;
    SDL_SetStringProperty(first, SDL_PROP_GPU_TEXTURE_CREATE_NAME_STRING, "texture");
    textures[1] = SDL_CreateGPUTexture(device, &info);
    REQUIRE(textures[0] != NULL && textures[1] != NULL);

    SDL_ReleaseGPUTexture(device, textures[0]);
    SDL_ReleaseGPUTexture(device, textures[1]);
    SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    DestroyDevice(device);

    last = SDL_CreateProperties();
    for (props = first + 1; props < last; ++props) {
        if (SDL_LockProperties(props)) {
            SDL_UnlockProperties(props);
            ++num_leaked;
        }
    }
    CHECK_INT(num_leaked, 0);
    CHECK(SDL_LockProperties(first)); /* this one belongs to the app */
    SDL_UnlockProperties(first);
    SDL_DestroyProperties(first);
    SDL_DestroyProperties(last);
}

/* The formats that SDL_gpu.h describes as universally supported */
static const SDL_GPUTextureFormat sampler_formats[] = {
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R8_SNORM,
    SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8_SNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM, SDL_GPU_TEXTUREFORMAT_R16_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB,
    SDL_GPU_TEXTUREFORMAT_D16_UNORM
};
static const SDL_GPUTextureFormat color_target_formats[] = {
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R16_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTUREFORMAT_R8_UINT, SDL_GPU_TEXTUREFORMAT_R8G8_UINT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT,
    SDL_GPU_TEXTUREFORMAT_R16_UINT, SDL_GPU_TEXTUREFORMAT_R16G16_UINT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT, SDL_GPU_TEXTUREFORMAT_R8_INT,
    SDL_GPU_TEXTUREFORMAT_R8G8_INT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT, SDL_GPU_TEXTUREFORMAT_R16_INT, SDL_GPU_TEXTUREFORMAT_R16G16_INT,
    SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB
};
static const SDL_GPUTextureFormat storage_formats[] = {
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
    SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT,
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT
};
static const SDL_GPUTextureFormat simultaneous_formats[] = {
    SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32_UINT, SDL_GPU_TEXTUREFORMAT_R32_INT
};

static void CheckFormats(SDL_GPUDevice *device, const SDL_GPUTextureFormat *formats, int num_formats, SDL_GPUTextureUsageFlags usage)
{
    int i;

    for (i = 0; i < num_formats; ++i) {
        if (!SDL_GPUTextureSupportsFormat(device, formats[i], SDL_GPU_TEXTURETYPE_2D, usage)) {
            printf("format %d, usage 0x%x\n", (int)formats[i], (unsigned int)usage);
            CHECK(!"the format is not supported");
        }
    }
}

static void RemoveOptionalFeatures(void)
{
    int i;

    for (i = 0; i < SDL_arraysize(WEBGPU_INTERNAL_OptionalFeatures); ++i) {
        FakeWebGPU_RemoveFeature(WEBGPU_INTERNAL_OptionalFeatures[i]);
    }
}

static void guaranteed_formats(void)
{
    static const SDL_GPUTextureUsageFlags storage_usages[] = {
        SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE
    };
    const SDL_GPUTextureFormat rgb10a2 = SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
    SDL_GPUDevice *device;
    int i;

    RemoveOptionalFeatures();
    device = CreateDevice();
    CheckFormats(device, sampler_formats, SDL_arraysize(sampler_formats), SDL_GPU_TEXTUREUSAGE_SAMPLER);
    CheckFormats(device, color_target_formats, SDL_arraysize(color_target_formats), SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    for (i = 0; i < SDL_arraysize(storage_usages); ++i) {
        CheckFormats(device, storage_formats, SDL_arraysize(storage_formats), storage_usages[i]);
    }
    CheckFormats(device, simultaneous_formats, SDL_arraysize(simultaneous_formats), SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE);
    CheckFormats(device, simultaneous_formats, SDL_arraysize(simultaneous_formats), SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE);

    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ||
          SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ||
          SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET));

    /* These are not in that list, but every WebGPU device has them */
    CheckFormats(device, &rgb10a2, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    CheckFormats(device, &rgb10a2, 1, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER));
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET));
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ));
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ));
    DestroyDevice(device);
}

/* The fragment shader samples a texture of each format, with a sampler that filters if it can */
static void TestSampledFormats(const SDL_GPUTextureFormat *formats, int num_formats)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPURenderPass *pass;
    int i;

    SDL_zero(sampler_info);
    sampler_info.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    binding.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(binding.sampler != NULL);
    SDL_zero(bindings);
    bindings.num_samplers = 1;

    pass = BeginRenderPass(cmd, target);
    for (i = 0; i < num_formats; ++i) {
        const int num_errors = fake.num_errors;

        pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings);
        binding.texture = CreateTexture(device, formats[i], SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_ReleaseGPUTexture(device, binding.texture);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        if (fake.num_errors != num_errors) {
            printf("format %d\n", (int)formats[i]);
        }
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(fake.num_draws, num_formats);

    SDL_ReleaseGPUSampler(device, binding.sampler);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static void sample_formats(void)
{
    TestSampledFormats(sampler_formats, SDL_arraysize(sampler_formats));
}

/* WebGPU can only filter these with an optional feature, but they can always be sampled */
static void sample_unfilterable_formats(void)
{
    static const SDL_GPUTextureFormat formats[] = {
        SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT
    };

    FakeWebGPU_RemoveFeature(WGPUFeatureName_Float32Filterable);
    TestSampledFormats(formats, SDL_arraysize(formats));
}

static void AddDebugGroup(SDL_GPUCommandBuffer *cmd)
{
    SDL_PushGPUDebugGroup(cmd, "group");
    SDL_InsertGPUDebugLabel(cmd, "label");
    SDL_PopGPUDebugGroup(cmd);
}

static void TestDebugGroups(bool debug_mode)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *render_pass;
    SDL_GPUComputePass *compute_pass;
    SDL_GPUCopyPass *copy_pass;

    device->debug_mode = debug_mode;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    AddDebugGroup(cmd);
    render_pass = BeginRenderPass(cmd, target);
    AddDebugGroup(cmd);
    SDL_EndGPURenderPass(render_pass);
    AddDebugGroup(cmd);
    compute_pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    AddDebugGroup(cmd);
    SDL_EndGPUComputePass(compute_pass);
    AddDebugGroup(cmd);
    copy_pass = SDL_BeginGPUCopyPass(cmd);
    AddDebugGroup(cmd);
    SDL_EndGPUCopyPass(copy_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static void debug_groups(void)
{
    TestDebugGroups(false);
}

static void debug_groups_debug_mode(void)
{
    TestDebugGroups(true);
}

/* The same as switched_pipelines for compute passes, which have a bind group for what the shader can only read, and one for the rest */
static void switched_compute_pipelines(void)
{
    static const Uint8 code[] = "@compute @workgroup_size(1) fn main() {}";
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *sampled = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
    SDL_GPUTexture *readonly_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, 4, 4);
    SDL_GPUBuffer *readonly_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, 16);
    SDL_GPUStorageTextureReadWriteBinding readwrite_texture;
    SDL_GPUStorageBufferReadWriteBinding readwrite_buffer;
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipelines[2];
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePass *pass;
    WGPUBindGroup group;
    int i;

    SDL_zero(sampler_info);
    binding.texture = sampled;
    binding.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(binding.sampler != NULL);
    SDL_zero(readwrite_texture);
    readwrite_texture.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 4, 4);
    SDL_zero(readwrite_buffer);
    readwrite_buffer.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 16);

    /* the first pipeline has everything, the second one only has the buffers */
    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;
    info.num_readonly_storage_buffers = 1;
    info.num_readwrite_storage_buffers = 1;
    pipelines[1] = SDL_CreateGPUComputePipeline(device, &info);
    info.num_samplers = 1;
    info.num_readonly_storage_textures = 1;
    info.num_readwrite_storage_textures = 1;
    pipelines[0] = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipelines[0] != NULL && pipelines[1] != NULL);

    pass = SDL_BeginGPUComputePass(cmd, &readwrite_texture, 1, &readwrite_buffer, 1);
    SDL_BindGPUComputeSamplers(pass, 0, &binding, 1);
    SDL_BindGPUComputeStorageTextures(pass, 0, &readonly_texture, 1);
    SDL_BindGPUComputeStorageBuffers(pass, 0, &readonly_buffer, 1);
    for (i = 0; i < 3; ++i) {
        SDL_BindGPUComputePipeline(pass, pipelines[i % 2]);
        SDL_DispatchGPUCompute(pass, 1, 1, 1);
    }
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    REQUIRE(fake.num_draws == 3);
    for (i = 0; i < 3; i += 2) {
        group = fake.draws[i].groups[0];
        REQUIRE(group != NULL && group->num_entries == 4);
        CHECK(group->entries[0].textureView != NULL && group->entries[0].textureView->texture == GetTexture(sampled));
        CHECK(group->entries[1].sampler != NULL);
        CHECK(group->entries[2].textureView != NULL && group->entries[2].textureView->texture == GetTexture(readonly_texture));
        CHECK(group->entries[3].buffer == GetBuffer(readonly_buffer));

        group = fake.draws[i].groups[1];
        REQUIRE(group != NULL && group->num_entries == 2);
        CHECK(group->entries[0].textureView != NULL && group->entries[0].textureView->texture == GetTexture(readwrite_texture.texture));
        CHECK(group->entries[1].buffer == GetBuffer(readwrite_buffer.buffer));
    }
    group = fake.draws[1].groups[0];
    REQUIRE(group != NULL && group->num_entries == 1);
    CHECK(group->entries[0].buffer == GetBuffer(readonly_buffer));
    group = fake.draws[1].groups[1];
    REQUIRE(group != NULL && group->num_entries == 1);
    CHECK(group->entries[0].buffer == GetBuffer(readwrite_buffer.buffer));

    SDL_ReleaseGPUComputePipeline(device, pipelines[0]);
    SDL_ReleaseGPUComputePipeline(device, pipelines[1]);
    SDL_ReleaseGPUSampler(device, binding.sampler);
    SDL_ReleaseGPUBuffer(device, readonly_buffer);
    SDL_ReleaseGPUBuffer(device, readwrite_buffer.buffer);
    SDL_ReleaseGPUTexture(device, readonly_texture);
    SDL_ReleaseGPUTexture(device, readwrite_texture.texture);
    SDL_ReleaseGPUTexture(device, sampled);
    DestroyDevice(device);
}

/* The pass has nowhere to write the result, and the next pass doesn't write it either */
static void occlusion_query_without_buffer(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUBuffer *buffer = CreateQueryBuffer(device, 16);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo info;
    SDL_GPURenderPass *pass;
    int i;

    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target_info;
    info.num_color_targets = 1;
    for (i = 0; i < 2; ++i) {
        info.occlusion_buffer = (i == 0) ? NULL : buffer;
        pass = SDL_BeginGPURenderPass2(cmd, &info);
        REQUIRE(pass != NULL);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BeginGPUOcclusionQuery(pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, (i == 0) ? 8 : 0);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPUOcclusionQuery(pass, (i == 0) ? 8 : 0);
        SDL_EndGPURenderPass(pass);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    CHECK_INT(fake.num_draws, 2);
    CHECK(GetBufferData(buffer)[0] != 0xEE);
    for (i = 8; i < 16; ++i) {
        CHECK_INT(GetBufferData(buffer)[i], 0xEE);
    }

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* Without an optional feature, only the first one of these can be filtered. The same shader can sample both. */
static const SDL_GPUTextureFormat mixed_formats[2] = { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R32_FLOAT };

static SDL_GPUDevice *CreateDeviceWithMixedFormats(SDL_GPUTextureSamplerBinding *bindings)
{
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUDevice *device;
    int i;

    FakeWebGPU_RemoveFeature(WGPUFeatureName_Float32Filterable);
    device = CreateDevice();
    SDL_zero(sampler_info);
    for (i = 0; i < SDL_arraysize(mixed_formats); ++i) {
        bindings[i].texture = CreateTexture(device, mixed_formats[i], SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
        bindings[i].sampler = SDL_CreateGPUSampler(device, &sampler_info);
        REQUIRE(bindings[i].sampler != NULL);
    }
    return device;
}

static void DestroyDeviceWithMixedFormats(SDL_GPUDevice *device, SDL_GPUTextureSamplerBinding *bindings)
{
    int i;

    for (i = 0; i < SDL_arraysize(mixed_formats); ++i) {
        SDL_ReleaseGPUTexture(device, bindings[i].texture);
        SDL_ReleaseGPUSampler(device, bindings[i].sampler);
    }
    DestroyDevice(device);
}

/* What is drawn with a single pipeline, in two command buffers at the same time */
static const struct
{
    int command_buffer;
    int texture;
} mixed_draws[] = {
    { 0, 0 }, { 0, 1 }, { 1, 0 }, { 0, 0 }, { 0, 0 }, { 1, 1 }, { 1, 1 }, { 0, 1 }
};

static void changed_sample_type(void)
{
    SDL_GPUTextureSamplerBinding bindings[2];
    SDL_GPUDevice *device = CreateDeviceWithMixedFormats(bindings);
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUCommandBuffer *cmds[2];
    SDL_GPURenderPass *passes[2];
    int i;

    SDL_zero(shader_info);
    shader_info.num_samplers = 1;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &shader_info);

    for (i = 0; i < SDL_arraysize(cmds); ++i) {
        cmds[i] = SDL_AcquireGPUCommandBuffer(device);
        passes[i] = BeginRenderPass(cmds[i], target);
        SDL_BindGPUGraphicsPipeline(passes[i], pipeline);
    }
    for (i = 0; i < SDL_arraysize(mixed_draws); ++i) {
        SDL_GPURenderPass *pass = passes[mixed_draws[i].command_buffer];
        SDL_BindGPUFragmentSamplers(pass, 0, &bindings[mixed_draws[i].texture], 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        CHECK(GetFragmentBindings(i)->entries[0].textureView->texture == GetTexture(bindings[mixed_draws[i].texture].texture));
    }
    for (i = 0; i < SDL_arraysize(cmds); ++i) {
        SDL_EndGPURenderPass(passes[i]);
        CHECK(SDL_SubmitGPUCommandBuffer(cmds[i]));
    }

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDeviceWithMixedFormats(device, bindings);
}

static void changed_sample_type_compute(void)
{
    static const Uint8 code[] = "fn main() {}";
    SDL_GPUTextureSamplerBinding bindings[2];
    SDL_GPUDevice *device = CreateDeviceWithMixedFormats(bindings);
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUStorageBufferReadWriteBinding output;
    SDL_GPUCommandBuffer *cmds[2];
    SDL_GPUComputePass *passes[2];
    WGPUBindGroup group;
    int i;

    SDL_zero(output);
    output.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 16);
    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.num_samplers = 1;
    info.num_readwrite_storage_buffers = 1;
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipeline != NULL);

    for (i = 0; i < SDL_arraysize(cmds); ++i) {
        cmds[i] = SDL_AcquireGPUCommandBuffer(device);
        passes[i] = SDL_BeginGPUComputePass(cmds[i], NULL, 0, &output, 1);
        REQUIRE(passes[i] != NULL);
        SDL_BindGPUComputePipeline(passes[i], pipeline);
    }
    for (i = 0; i < SDL_arraysize(mixed_draws); ++i) {
        SDL_GPUComputePass *pass = passes[mixed_draws[i].command_buffer];
        SDL_BindGPUComputeSamplers(pass, 0, &bindings[mixed_draws[i].texture], 1);
        SDL_DispatchGPUCompute(pass, 1, 1, 1);
        group = fake.draws[i].groups[0];
        REQUIRE(fake.num_draws == i + 1 && group != NULL);
        CHECK(group->entries[0].textureView->texture == GetTexture(bindings[mixed_draws[i].texture].texture));
    }
    for (i = 0; i < SDL_arraysize(cmds); ++i) {
        SDL_EndGPUComputePass(passes[i]);
        CHECK(SDL_SubmitGPUCommandBuffer(cmds[i]));
    }

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, output.buffer);
    DestroyDeviceWithMixedFormats(device, bindings);
}

/* The driver uses the same pipeline for these blits, because the target has the same format */
static void blit_sample_types(void)
{
    SDL_GPUTextureSamplerBinding bindings[2];
    SDL_GPUDevice *device = CreateDeviceWithMixedFormats(bindings);
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUBlitInfo info;
    int i;

    SDL_zero(info);
    info.source.w = info.destination.w = 4;
    info.source.h = info.destination.h = 4;
    info.destination.texture = target;
    info.load_op = SDL_GPU_LOADOP_DONT_CARE;
    for (i = 0; i < 4; ++i) {
        info.source.texture = bindings[i % 2].texture;
        SDL_BlitGPUTexture(cmd, &info);
        CHECK(GetFragmentBindings(i)->entries[0].textureView->texture == GetTexture(info.source.texture));
    }
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTexture(device, target);
    DestroyDeviceWithMixedFormats(device, bindings);
}

/* A shader writes to a single face of a cube, which is a 2D texture for it */
static void TestWriteCubeFace(SDL_GPUTextureType type)
{
    static const Uint32 face = 5;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTextureWithMips(device, type, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *pass;

    SDL_zero(binding);
    binding.texture = texture;
    binding.mip_level = 1;
    binding.layer = face;
    pass = SDL_BeginGPUComputePass(cmd, &binding, 1, NULL, 0);
    REQUIRE(pass != NULL);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(texture, 1, face, 1, FAKE_SHADER_BYTE);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void compute_cube_face(void)
{
    TestWriteCubeFace(SDL_GPU_TEXTURETYPE_CUBE);
    TestWriteCubeFace(SDL_GPU_TEXTURETYPE_CUBE_ARRAY);
}

static void fragment_cube_face(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
    SDL_GPUTexture *texture = CreateTextureWithMips(device, SDL_GPU_TEXTURETYPE_CUBE, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE);
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;

    SDL_zero(shader_info);
    shader_info.num_readwrite_storage_textures = 1;
    pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &shader_info);
    pass = BeginStoragePass(cmd, target, &texture, 1, NULL, 0);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(texture, 0, 0, 1, FAKE_SHADER_BYTE);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static const SDL_GPUTextureType all_texture_types[] = {
    SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTURETYPE_CUBE, SDL_GPU_TEXTURETYPE_CUBE_ARRAY
};

/* The first binding is the largest mip level of the whole texture */
static void CheckStorageReadBinding(WGPUBindGroup group, SDL_GPUTexture *texture)
{
    const SDL_GPUTextureCreateInfo *info = &((WebGPUTextureContainer *)texture)->header.info;
    const WGPUTextureViewDescriptor *view;

    REQUIRE(group != NULL && group->num_entries > 0 && group->entries[0].textureView != NULL);
    CHECK(group->entries[0].textureView->texture == GetTexture(texture));
    view = &group->entries[0].textureView->desc;
    CHECK_INT(view->baseMipLevel, 0);
    CHECK_INT(view->mipLevelCount, 1);
    CHECK_INT(view->baseArrayLayer, 0);
    CHECK_INT(view->arrayLayerCount, (info->type == SDL_GPU_TEXTURETYPE_3D) ? 1 : info->layer_count_or_depth);
}

static void compute_storage_read_mips(void)
{
    static const Uint8 code[] = "fn main() {}";
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUStorageBufferReadWriteBinding output;
    SDL_GPUComputePipelineCreateInfo info;
    int i;

    SDL_zero(output);
    output.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 16);
    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.num_readonly_storage_textures = 1;
    info.num_readwrite_storage_buffers = 1;
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;

    for (i = 0; i < SDL_arraysize(all_texture_types); ++i) {
        SDL_GPUTexture *texture = CreateTextureWithMips(device, all_texture_types[i], SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ);
        SDL_GPUComputePipeline *pipeline = SDL_CreateGPUComputePipeline(device, &info);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, NULL, 0, &output, 1);

        REQUIRE(pipeline != NULL && pass != NULL);
        SDL_BindGPUComputePipeline(pass, pipeline);
        SDL_BindGPUComputeStorageTextures(pass, 0, &texture, 1);
        SDL_DispatchGPUCompute(pass, 1, 1, 1);
        SDL_EndGPUComputePass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        REQUIRE(fake.num_draws == i + 1);
        CheckStorageReadBinding(fake.draws[i].groups[0], texture);
        SDL_ReleaseGPUComputePipeline(device, pipeline);
        SDL_ReleaseGPUTexture(device, texture);
    }

    SDL_ReleaseGPUBuffer(device, output.buffer);
    DestroyDevice(device);
}

/* Both stages read the same texture */
static void graphics_storage_read_mips(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUShaderCreateInfo2 shader_info;
    int i;

    SDL_zero(shader_info);
    shader_info.num_readonly_storage_textures = 1;
    for (i = 0; i < SDL_arraysize(all_texture_types); ++i) {
        SDL_GPUTexture *texture = CreateTextureWithMips(device, all_texture_types[i], SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ);
        SDL_GPUGraphicsPipeline *pipeline = CreatePipelineWithAllBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &shader_info, &shader_info);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPURenderPass *pass = BeginRenderPass(cmd, target);

        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUVertexStorageTextures(pass, 0, &texture, 1);
        SDL_BindGPUFragmentStorageTextures(pass, 0, &texture, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        REQUIRE(fake.num_draws == i + 1);
        CheckStorageReadBinding(fake.draws[i].groups[0], texture);
        CheckStorageReadBinding(fake.draws[i].groups[2], texture);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        SDL_ReleaseGPUTexture(device, texture);
    }

    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* The shader samples the depth of a texture that also has stencil, after it was a target */
static void sample_depth_stencil(void)
{
    static const SDL_GPUTextureFormat formats[] = {
        SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT
    };
    static const WGPUTextureFormat expected_formats[] = {
        WGPUTextureFormat_Depth24Plus, WGPUTextureFormat_Depth32Float, WGPUTextureFormat_Depth32Float
    };
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding binding;
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUDepthStencilTargetInfo target_info;
    int i;

    SDL_zero(sampler_info);
    sampler_info.min_filter = SDL_GPU_FILTER_LINEAR;
    binding.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(binding.sampler != NULL);
    SDL_zero(shader_info);
    shader_info.num_samplers = 1;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_GPUGraphicsPipeline *pipeline = CreatePipelineWithBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &shader_info);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPURenderPass *pass;
        const WGPUTextureViewDescriptor *view;

        CHECK(SDL_GPUTextureSupportsFormat(device, formats[i], SDL_GPU_TEXTURETYPE_2D, usage));
        binding.texture = CreateTexture(device, formats[i], usage, 4, 4);

        SDL_zero(target_info);
        target_info.texture = binding.texture;
        target_info.load_op = SDL_GPU_LOADOP_CLEAR;
        target_info.store_op = SDL_GPU_STOREOP_STORE;
        target_info.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        target_info.stencil_store_op = SDL_GPU_STOREOP_STORE;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, NULL, 0, &target_info));

        pass = BeginRenderPass(cmd, target);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));

        CHECK(GetFragmentBindings(i)->entries[0].textureView->texture == GetTexture(binding.texture));
        view = &GetFragmentBindings(i)->entries[0].textureView->desc;
        CHECK_INT(view->format, expected_formats[i]);
        SDL_ReleaseGPUTexture(device, binding.texture);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    }

    SDL_ReleaseGPUSampler(device, binding.sampler);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* Uploads consecutive numbers with a command buffer of its own */
static void UploadNumbers(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, Uint32 size, Uint8 first, bool cycle)
{
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation source;
    SDL_GPUBufferRegion destination;

    FillTransferBuffer(device, transfer_buffer, size, first, false);
    SDL_zero(source);
    source.transfer_buffer = transfer_buffer;
    SDL_zero(destination);
    destination.buffer = buffer;
    destination.size = size;
    SDL_UploadToGPUBuffer(pass, &source, &destination, cycle);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
}

typedef enum IndirectCommand
{
    INDIRECT_DRAW,
    INDIRECT_INDEXED_DRAW,
    INDIRECT_DISPATCH,
    NUM_INDIRECT_COMMANDS
} IndirectCommand;

/* The arguments of a recorded command stay the same when others are uploaded with cycling, even if that is submitted first */
static void indirect_buffer_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    SDL_GPUComputePipeline *compute_pipeline = CreateComputePipeline(device);
    SDL_GPUStorageTextureReadWriteBinding output;
    SDL_GPUBufferBinding index_buffer;
    int i, j;

    SDL_zero(output);
    output.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 4, 4);
    SDL_zero(index_buffer);
    index_buffer.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDEX, 16);

    for (i = 0; i < NUM_INDIRECT_COMMANDS; ++i) {
        SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDIRECT, 20);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        WGPUBuffer recorded;

        UploadNumbers(device, buffer, 20, 10, false);
        if (i == INDIRECT_DISPATCH) {
            SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, &output, 1, NULL, 0);
            SDL_BindGPUComputePipeline(pass, compute_pipeline);
            SDL_DispatchGPUComputeIndirect(pass, buffer, 0);
            SDL_EndGPUComputePass(pass);
        } else {
            SDL_GPURenderPass *pass = BeginRenderPass(cmd, target);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            if (i == INDIRECT_INDEXED_DRAW) {
                SDL_BindGPUIndexBuffer(pass, &index_buffer, SDL_GPU_INDEXELEMENTSIZE_16BIT);
                SDL_DrawGPUIndexedPrimitivesIndirect(pass, buffer, 0, 1);
            } else {
                SDL_DrawGPUPrimitivesIndirect(pass, buffer, 0, 1);
            }
            SDL_EndGPURenderPass(pass);
        }
        REQUIRE(fake.num_draws == i + 1);
        recorded = fake.draws[i].indirect_buffer;
        REQUIRE(recorded != NULL && recorded->data == GetBufferData(buffer));

        UploadNumbers(device, buffer, 20, 100, true);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        for (j = 0; j < 20; ++j) {
            if (recorded->data[j] != 10 + j) {
                printf("command %d, byte %d\n", i, j);
                CHECK_INT(recorded->data[j], 10 + j);
                break;
            }
        }
        CheckBuffer(buffer, 0, 20, 100);
        SDL_ReleaseGPUBuffer(device, buffer);
    }

    SDL_ReleaseGPUBuffer(device, index_buffer.buffer);
    SDL_ReleaseGPUTexture(device, output.texture);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* A recorded download is not changed by cycling its buffers before it is submitted */
static void download_buffer_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 16);
    const WebGPUBuffer *first = ((WebGPUBufferContainer *)transfer_buffer)->activeBuffer;
    SDL_GPUTransferBufferLocation destination;
    SDL_GPUBufferRegion source;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *pass;
    const Uint8 *data;

    UploadNumbers(device, buffer, 16, 10, false);
    SDL_zero(source);
    source.buffer = buffer;
    source.size = 16;
    SDL_zero(destination);
    destination.transfer_buffer = transfer_buffer;

    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUBuffer(pass, &source, &destination);
    SDL_EndGPUCopyPass(pass);

    UploadNumbers(device, buffer, 16, 100, true);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CheckBuffer(buffer, 0, 16, 100);
    data = (const Uint8 *)SDL_MapGPUTransferBuffer(device, transfer_buffer, false);
    REQUIRE(data != NULL);
    CHECK_INT(data[0], 10);
    CHECK_INT(data[15], 25);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);

    /* Nothing uses the transfer buffer now, but the next download does */
    CHECK(SDL_MapGPUTransferBuffer(device, transfer_buffer, true) != NULL);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    CHECK(((WebGPUBufferContainer *)transfer_buffer)->activeBuffer == first);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUBuffer(pass, &source, &destination);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_MapGPUTransferBuffer(device, transfer_buffer, true) != NULL);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    CHECK(((WebGPUBufferContainer *)transfer_buffer)->activeBuffer != first);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    DestroyDevice(device);
}

static WebGPUTexture *GetActiveTexture(SDL_GPUTexture *texture)
{
    return ((WebGPUTextureContainer *)texture)->activeTexture;
}

/* Clears a color target */
static void ClearTarget(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *texture, float value, bool cycle)
{
    SDL_GPUColorTargetInfo info;

    SDL_zero(info);
    info.texture = texture;
    info.clear_color.r = info.clear_color.g = info.clear_color.b = info.clear_color.a = value;
    info.load_op = SDL_GPU_LOADOP_CLEAR;
    info.store_op = SDL_GPU_STOREOP_STORE;
    info.cycle = cycle;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &info, 1, NULL));
}

static void CopyToTexture(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *from, SDL_GPUTexture *to, bool cycle)
{
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureLocation source, destination;

    SDL_zero(source);
    source.texture = from;
    SDL_zero(destination);
    destination.texture = to;
    SDL_CopyGPUTextureToTexture(pass, &source, &destination, 4, 4, 1, cycle);
    SDL_EndGPUCopyPass(pass);
}

/* A texture that a recorded command buffer uses keeps its content when it is cycled, even if that is submitted first */
static void color_target_cycle(void)
{
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, usage, 4, 4);
    SDL_GPUTexture *copy = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, usage, 4, 4);
    WebGPUTexture *first = GetActiveTexture(texture);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCommandBuffer *cmd2;

    /* It is not cycled if nothing uses it */
    ClearTarget(cmd, texture, 0.2f, true);
    CHECK(GetActiveTexture(texture) == first);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CheckTextureFill(texture, 0, 0, 1, 51);

    /* Read the texture, and render to it */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    CopyToTexture(cmd, texture, copy, false);
    cmd2 = SDL_AcquireGPUCommandBuffer(device);
    ClearTarget(cmd2, texture, 1.0f, true);
    CHECK(GetActiveTexture(texture) != first);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd2));
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CheckTextureFill(copy, 0, 0, 1, 51);
    CheckTextureFill(texture, 0, 0, 1, 255);

    /* Render to the texture, and copy to it */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    ClearTarget(cmd, texture, 0.4f, false);
    cmd2 = SDL_AcquireGPUCommandBuffer(device);
    CopyToTexture(cmd2, copy, texture, true);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd2));
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CheckTextureFill(texture, 0, 0, 1, 51);

    SDL_ReleaseGPUTexture(device, copy);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static void resolve_target_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo texture_info;
    SDL_GPUColorTargetInfo info;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    WebGPUTexture *first;

    SDL_zero(texture_info);
    texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    texture_info.width = texture_info.height = 4;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 1;
    texture_info.sample_count = SDL_GPU_SAMPLECOUNT_4;
    SDL_zero(info);
    info.texture = SDL_CreateGPUTexture(device, &texture_info);
    REQUIRE(info.texture != NULL);
    info.resolve_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    first = GetActiveTexture(info.resolve_texture);
    info.load_op = SDL_GPU_LOADOP_CLEAR;
    info.store_op = SDL_GPU_STOREOP_RESOLVE;

    info.cycle_resolve_texture = true;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &info, 1, NULL));
    CHECK(GetActiveTexture(info.resolve_texture) == first);
    info.cycle_resolve_texture = false;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &info, 1, NULL));
    CHECK(GetActiveTexture(info.resolve_texture) == first);
    info.cycle_resolve_texture = true;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &info, 1, NULL));
    CHECK(GetActiveTexture(info.resolve_texture) != first);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTexture(device, info.resolve_texture);
    SDL_ReleaseGPUTexture(device, info.texture);
    DestroyDevice(device);
}

static void depth_target_cycle(void)
{
    static const struct
    {
        SDL_GPUTextureFormat format;
        SDL_GPULoadOp load_op;
        SDL_GPULoadOp stencil_load_op;
        bool cycle;
        bool expected;
    } passes[] = {
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE, false, false },
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE, true, true },
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_LOAD, true, true }, /* there is no stencil */
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_DONT_CARE, true, false },
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_CLEAR, true, true },
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_LOAD, true, false },
    };
    SDL_GPUDevice *device = CreateDevice();
    int i;

    device->debug_mode = false; /* it doesn't allow to load and cycle */
    for (i = 0; i < SDL_arraysize(passes); ++i) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUDepthStencilTargetInfo info;
        WebGPUTexture *first;

        SDL_zero(info);
        info.texture = CreateTexture(device, passes[i].format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 4, 4);
        info.load_op = info.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        first = GetActiveTexture(info.texture);
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, NULL, 0, &info));

        info.load_op = passes[i].load_op;
        info.stencil_load_op = passes[i].stencil_load_op;
        info.cycle = passes[i].cycle;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, NULL, 0, &info));
        printf("pass %d\n", i);
        CHECK_INT(GetActiveTexture(info.texture) != first, passes[i].expected);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        SDL_ReleaseGPUTexture(device, info.texture);
    }
    DestroyDevice(device);
}

static void CopyBufferToTexture(SDL_GPUCommandBuffer *cmd, SDL_GPUTransferBuffer *from, SDL_GPUTexture *to, bool cycle)
{
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion destination;

    SDL_zero(source);
    source.transfer_buffer = from;
    SDL_zero(destination);
    destination.texture = to;
    destination.w = destination.h = 4;
    destination.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &destination, cycle);
    SDL_EndGPUCopyPass(pass);
}

/* Only one texture is presented, so everything has to be written to that */
static void TestSwapchainCycle(bool copy)
{
    struct WGPUSurfaceImpl surface;
    SDL_GPUDevice *device;
    SDL_Window *window;
    WebGPUWindowData *window_data;
    SDL_GPUTexture *texture = NULL;
    SDL_GPUTexture *source;
    SDL_GPUTransferBuffer *transfer_buffer;
    WebGPUTexture *first;
    SDL_GPUCommandBuffer *cmd;

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("there is no dummy video driver");
    }
    window = SDL_CreateWindow("test", 4, 4, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    device = CreateDevice();
    SDL_zero(surface);
    surface.device = ((WebGPURenderer *)device->driverData)->device;
    surface.width = surface.height = 4;
    window_data = (WebGPUWindowData *)SDL_calloc(1, sizeof(*window_data));
    REQUIRE(window_data != NULL);
    window_data->window = window;
    window_data->surface = &surface;
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, window_data);
    source = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 64);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
    REQUIRE(texture != NULL);
    first = GetActiveTexture(texture);
    if (copy) {
        CopyToTexture(cmd, source, texture, true);
        CopyToTexture(cmd, source, texture, true);
        CHECK(GetActiveTexture(texture) == first);
        CopyBufferToTexture(cmd, transfer_buffer, texture, true);
        CHECK(GetActiveTexture(texture) == first);
    }
    ClearTarget(cmd, texture, 0.2f, true);
    ClearTarget(cmd, texture, 1.0f, true);
    CHECK(GetActiveTexture(texture) == first);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUTexture(device, source);
    SDL_ClearProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA);
    SDL_free(window_data);
    DestroyDevice(device);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

static void swapchain_target_cycle(void)
{
    TestSwapchainCycle(false);
}

static void swapchain_copy_cycle(void)
{
    TestSwapchainCycle(true);
}

static void swapchain_single_texture_view(void)
{
    SDL_Window *window;
    SDL_GPUDevice *device;
    struct WGPUSurfaceImpl surface;
    WebGPUWindowData *window_data;
    SDL_GPUTexture *texture;
    WebGPUTexture *active;
    SDL_GPUCommandBuffer *cmd;
    Uint32 width = 0, height = 0;
    int views_before;

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("there is no dummy video driver");
    }
    window = SDL_CreateWindow("test", 8, 6, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    device = CreateDevice();
    SDL_zero(surface);
    surface.device = ((WebGPURenderer *)device->driverData)->device;
    surface.width = 8;
    surface.height = 6;
    window_data = (WebGPUWindowData *)SDL_calloc(1, sizeof(*window_data));
    REQUIRE(window_data != NULL);
    window_data->window = window;
    window_data->surface = &surface;
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, window_data);

    views_before = fake.num_objects[FAKE_TEXTURE_VIEW];
    cmd = SDL_AcquireGPUCommandBuffer(device);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &texture, &width, &height));
    REQUIRE(texture != NULL);
    CHECK_INT(width, 8);
    CHECK_INT(height, 6);
    CHECK_INT(fake.num_objects[FAKE_TEXTURE_VIEW] - views_before, 1);

    active = GetActiveTexture(texture);
    REQUIRE(active != NULL);
    CHECK(active->fullTextureView != NULL);
    CHECK_INT(active->textureViewCount, 0);
    CHECK(active->textureViews == NULL);

    ClearTarget(cmd, texture, 0.5f, false);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(fake.num_objects[FAKE_TEXTURE_VIEW], views_before);

    SDL_ClearProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA);
    SDL_free(window_data);
    DestroyDevice(device);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

static bool FakeSupportsUsage(WGPUDevice device, WGPUTextureFormat format, SDL_GPUTextureUsageFlags usage)
{
    if ((usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ)) &&
        !FakeFormatSupportsStorage(device, format, WGPUStorageTextureAccess_ReadOnly)) {
        return false;
    }
    if ((usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE)) &&
        !FakeFormatSupportsStorage(device, format, WGPUStorageTextureAccess_ReadWrite)) {
        return false;
    }
    return true;
}

/* Creates a texture of every format, type and usage that the driver says it supports */
static void TestSupportedFormats(void)
{
    static const SDL_GPUTextureUsageFlags usages[] = {
        SDL_GPU_TEXTUREUSAGE_SAMPLER,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ,
        SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE,
        SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER
    };
    SDL_GPUDevice *device = CreateDevice();
    WGPUDevice wgpu_device = ((WebGPURenderer *)device->driverData)->device;
    int num_wrong = 0;
    int format, i, j;

    device->debug_mode = false; /* only WebGPU decides here */
    for (format = SDL_GPU_TEXTUREFORMAT_INVALID + 1; format < SDL_arraysize(SDLToWebGPU_TextureFormat); ++format) {
        for (i = 0; i < SDL_arraysize(all_texture_types); ++i) {
            for (j = 0; j < SDL_arraysize(usages); ++j) {
                const int num_errors = fake.num_errors;
                SDL_GPUTextureCreateInfo info;

                if (!SDL_GPUTextureSupportsFormat(device, (SDL_GPUTextureFormat)format, all_texture_types[i], usages[j])) {
                    continue;
                }
                SDL_zero(info);
                info.type = all_texture_types[i];
                info.format = (SDL_GPUTextureFormat)format;
                info.usage = usages[j];
                info.width = info.height = 4;
                info.layer_count_or_depth = (info.type == SDL_GPU_TEXTURETYPE_2D) ? 1 : 6;
                info.num_levels = 1;
                SDL_ReleaseGPUTexture(device, SDL_CreateGPUTexture(device, &info));
                if (fake.num_errors != num_errors || !FakeSupportsUsage(wgpu_device, SDLToWebGPU_TextureFormat[format], usages[j])) {
                    if (++num_wrong <= 5) {
                        printf("format %d, type %d, usage 0x%x is not supported\n", format, (int)info.type, (unsigned int)info.usage);
                    }
                }
            }
        }
    }
    CHECK_INT(num_wrong, 0);
    fake.num_errors = 0; /* they were counted already */
    DestroyDevice(device);
}

static void supported_formats(void)
{
    static const SDL_GPUTextureFormat tier1_formats[] = {
        SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, SDL_GPU_TEXTUREFORMAT_R8_SNORM, SDL_GPU_TEXTUREFORMAT_R16_FLOAT,
        SDL_GPU_TEXTUREFORMAT_R16_UNORM, SDL_GPU_TEXTUREFORMAT_R16_SNORM, SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM, SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT
    };
    SDL_GPUDevice *device;

    TestSupportedFormats();

    RemoveOptionalFeatures();
    TestSupportedFormats();

    FakeWebGPU_RemoveFeature(WGPUFeatureName_TextureFormatsTier1);
    FakeWebGPU_RemoveFeature(WGPUFeatureName_TextureFormatsTier2); /* it includes the other one */
    TestSupportedFormats();

    FakeWebGPU_RemoveFeature(WGPUFeatureName_TextureCompressionBCSliced3D);
    FakeWebGPU_RemoveFeature(WGPUFeatureName_TextureCompressionASTCSliced3D);
    TestSupportedFormats();

    /* The optional features are used if they are there */
    device = CreateDevice();
    CheckFormats(device, tier1_formats, SDL_arraysize(tier1_formats), SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    CheckFormats(device, tier1_formats, SDL_arraysize(tier1_formats), SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ);
    CheckFormats(device, tier1_formats, SDL_arraysize(tier1_formats), SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER));

    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET));
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET));
    DestroyDevice(device);
}

/* Only triangles have a depth bias */
static void depth_bias_lines(void)
{
    static const struct
    {
        SDL_GPUPrimitiveType type;
        bool expected;
    } tests[] = {
        { SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, true },
        { SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP, true },
        { SDL_GPU_PRIMITIVETYPE_LINELIST, false },
        { SDL_GPU_PRIMITIVETYPE_LINESTRIP, false },
        { SDL_GPU_PRIMITIVETYPE_POINTLIST, false },
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUDepthStencilTargetInfo target_info;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;
    int i;

    SDL_zero(target_info);
    target_info.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 4, 4);
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &target_info);
    REQUIRE(pass != NULL);

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_GPUGraphicsPipelineCreateInfo info;
        SDL_GPUGraphicsPipeline *pipeline;
        const WGPUDepthStencilState *state;

        SDL_zero(info);
        info.primitive_type = tests[i].type;
        info.rasterizer_state.enable_depth_bias = true;
        info.rasterizer_state.depth_bias_constant_factor = 2.0f;
        info.rasterizer_state.depth_bias_slope_factor = 1.5f;
        info.rasterizer_state.depth_bias_clamp = 0.25f;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
        pipeline = CreatePipelineFromInfo(device, &info, NULL, NULL);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);

        REQUIRE(fake.num_draws == i + 1);
        state = &fake.draws[i].render_pipeline->depth_stencil;
        printf("primitive type %d\n", (int)tests[i].type);
        CHECK_INT(state->depthBias, tests[i].expected ? 2 : 0);
        CHECK(state->depthBiasSlopeScale == (tests[i].expected ? 1.5f : 0.0f));
        CHECK(state->depthBiasClamp == (tests[i].expected ? 0.25f : 0.0f));
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUTexture(device, target_info.texture);
    DestroyDevice(device);
}

/* Strips can be drawn with both types of indices, and without them */
static void TestStripIndices(SDL_GPUPrimitiveType primitive_type)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_GPUBuffer *indirect_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDIRECT, 20);
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUColorTargetDescription target_info;
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding sampler;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUBufferBinding binding;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *pass;
    int i;

    SDL_zero(target_info);
    target_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(info);
    info.primitive_type = primitive_type;
    info.target_info.color_target_descriptions = &target_info;
    info.target_info.num_color_targets = 1;
    SDL_zero(shader_info);
    shader_info.num_samplers = 1;
    pipeline = CreatePipelineFromInfo(device, &info, NULL, &shader_info);
    SDL_zero(sampler_info);
    sampler.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(sampler.sampler != NULL);
    sampler.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4);
    SDL_zero(binding);
    binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDEX, 32);

    pass = BeginRenderPass(cmd, target);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
    SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 4, 1, 0, 0, 0);
    SDL_DrawGPUIndexedPrimitivesIndirect(pass, indirect_buffer, 0, 1);
    SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 4, 1, 0, 0, 0);
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 4, 1, 0, 0, 0);
    SDL_EndGPURenderPass(pass);

    /* The first draw of another pass has no index buffer, so the pipeline doesn't have to change for it */
    pass = BeginRenderPass(cmd, target);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
    SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
    SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    SDL_DrawGPUIndexedPrimitives(pass, 4, 1, 0, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    CHECK_INT(fake.num_draws, 8);
    for (i = 1; i < 4; ++i) {
        CHECK(fake.draws[i].render_pipeline == fake.draws[1].render_pipeline);
    }
    for (i = 5; i < 8; ++i) {
        CHECK(fake.draws[i].render_pipeline == fake.draws[5].render_pipeline);
    }

    SDL_ReleaseGPUTexture(device, sampler.texture);
    SDL_ReleaseGPUSampler(device, sampler.sampler);
    SDL_ReleaseGPUBuffer(device, binding.buffer);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, indirect_buffer);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static void strip_indices(void)
{
    TestStripIndices(SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP);
    TestStripIndices(SDL_GPU_PRIMITIVETYPE_LINESTRIP);
    TestStripIndices(SDL_GPU_PRIMITIVETYPE_TRIANGLELIST);
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int num_allocations; /* that weren't freed yet */

static void *SDLCALL CountingMalloc(size_t size)
{
    void *memory = original_malloc(size);
    if (memory) {
        ++num_allocations;
    }
    return memory;
}

static void *SDLCALL CountingCalloc(size_t count, size_t size)
{
    void *memory = original_calloc(count, size);
    if (memory) {
        ++num_allocations;
    }
    return memory;
}

static void *SDLCALL CountingRealloc(void *memory, size_t size)
{
    void *new_memory = original_realloc(memory, size);
    if (new_memory && !memory) {
        ++num_allocations;
    }
    return new_memory;
}

static void SDLCALL CountingFree(void *memory)
{
    if (memory) {
        --num_allocations;
    }
    original_free(memory);
}

/* Nothing is left of a device that couldn't be created, or that was destroyed */
static void failed_device(void)
{
    static const char * const failing_functions[] = {
        NULL,
        "wgpuCreateInstance",
        "wgpuInstanceRequestAdapter",
        "wgpuAdapterRequestDevice"
    };
    int i, j;

    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));

    for (i = 0; i < SDL_arraysize(failing_functions); ++i) {
        int allocations = 0;

        /* The first time also allocates what SDL keeps, like the error message */
        for (j = 0; j < 2; ++j) {
            SDL_GPUDevice *device;

            allocations = num_allocations;
            fake.failing_function = failing_functions[i];
            device = WebGPUDriver.CreateDevice(false, false, 0);
            CHECK((device != NULL) == (failing_functions[i] == NULL));
            if (device) {
                SDL_DestroyGPUDevice(device);
            }
            CHECK_INT(FakeWebGPU_CountObjects(), 0);
            CHECK_INT(fake.num_errors, 0);
            FakeWebGPU_Quit();
        }
        printf("%s\n", failing_functions[i] ? failing_functions[i] : "no failure");
        CHECK_INT(num_allocations - allocations, 0);
    }
    CHECK(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
}

/* The driver looks at the adapter that the device will use */
static void low_power_adapter(void)
{
    static const WGPUPowerPreference weak_adapters[] = { WGPUPowerPreference_LowPower, WGPUPowerPreference_HighPerformance };
    int i, low_power;

    for (i = 0; i < SDL_arraysize(weak_adapters); ++i) {
        for (low_power = 0; low_power < 2; ++low_power) {
            const bool expected = (weak_adapters[i] == WGPUPowerPreference_LowPower) != (low_power != 0);
            SDL_PropertiesID props = SDL_CreateProperties();
            bool supported;

            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, low_power != 0);
            FakeWebGPU_RemoveFeature(WGPUFeatureName_ClipDistances);
            fake.weak_adapter = weak_adapters[i];

            supported = WebGPUDriver.PrepareDriver(NULL, props);
            printf("%s, the adapter for %s has no clip distances\n", low_power ? "low power" : "high performance", i == 0 ? "low power" : "high performance");
            CHECK_INT(supported, expected);
            if (supported && expected) {
                SDL_GPUDevice *device = WebGPUDriver.CreateDevice(false, low_power != 0, props);
                REQUIRE(device != NULL);
                SDL_DestroyGPUDevice(device);
            }
            CHECK_INT(FakeWebGPU_CountObjects(), 0);
            CHECK_INT(fake.num_errors, 0);
            FakeWebGPU_Quit();
            SDL_DestroyProperties(props);
        }
    }
}

typedef enum UniformStage
{
    UNIFORMS_VERTEX,
    UNIFORMS_FRAGMENT,
    UNIFORMS_COMPUTE,
    NUM_UNIFORM_STAGES
} UniformStage;

static void PushUniformData(SDL_GPUCommandBuffer *cmd, UniformStage stage, Uint32 slot, const void *data, Uint32 length)
{
    if (stage == UNIFORMS_VERTEX) {
        SDL_PushGPUVertexUniformData(cmd, slot, data, length);
    } else if (stage == UNIFORMS_FRAGMENT) {
        SDL_PushGPUFragmentUniformData(cmd, slot, data, length);
    } else {
        SDL_PushGPUComputeUniformData(cmd, slot, data, length);
    }
}

/* Pipelines with three uniform buffers in each stage, and what is needed to use them */
typedef struct UniformPipelines
{
    SDL_GPUTexture *target;
    SDL_GPUGraphicsPipeline *graphics;
    SDL_GPUComputePipeline *compute;
} UniformPipelines;

static void CreateUniformPipelines(SDL_GPUDevice *device, UniformPipelines *pipelines)
{
    static const Uint8 code[] = "fn main() {}";
    SDL_GPUShaderCreateInfo2 bindings;
    SDL_GPUComputePipelineCreateInfo info;

    pipelines->target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 4);
    SDL_zero(bindings);
    bindings.num_uniform_buffers = 3;
    pipelines->graphics = CreatePipelineWithAllBindings(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &bindings, &bindings);
    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.num_uniform_buffers = 3;
    info.threadcount_x = info.threadcount_y = info.threadcount_z = 1;
    pipelines->compute = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipelines->compute != NULL);
}

static void ReleaseUniformPipelines(SDL_GPUDevice *device, UniformPipelines *pipelines)
{
    SDL_ReleaseGPUTexture(device, pipelines->target);
    SDL_ReleaseGPUGraphicsPipeline(device, pipelines->graphics);
    SDL_ReleaseGPUComputePipeline(device, pipelines->compute);
}

/* Begins a pass for a shader in this stage */
static void BeginUniformPass(SDL_GPUCommandBuffer *cmd, UniformStage stage, const UniformPipelines *pipelines, SDL_GPURenderPass **render_pass, SDL_GPUComputePass **compute_pass)
{
    *render_pass = NULL;
    *compute_pass = NULL;
    if (stage == UNIFORMS_COMPUTE) {
        *compute_pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
        REQUIRE(*compute_pass != NULL);
        SDL_BindGPUComputePipeline(*compute_pass, pipelines->compute);
    } else {
        *render_pass = BeginRenderPass(cmd, pipelines->target);
        SDL_BindGPUGraphicsPipeline(*render_pass, pipelines->graphics);
    }
}

static void RunUniformShader(SDL_GPURenderPass *render_pass, SDL_GPUComputePass *compute_pass)
{
    if (compute_pass) {
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    } else {
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    }
}

static void EndUniformPass(SDL_GPURenderPass *render_pass, SDL_GPUComputePass *compute_pass)
{
    if (compute_pass) {
        SDL_EndGPUComputePass(compute_pass);
    } else {
        SDL_EndGPURenderPass(render_pass);
    }
}

/* What the shader saw in a slot during an executed draw or dispatch */
static Uint32 GetUniform(UniformStage stage, int draw, Uint32 slot)
{
    const int index = (stage == UNIFORMS_COMPUTE) ? draw * 4 + slot : draw * 8 + (stage == UNIFORMS_FRAGMENT ? 4 : 0) + slot;

    REQUIRE(index < fake.num_uniforms);
    return fake.uniforms[index];
}

/* Each draw and dispatch gets the last data that was pushed before it, no matter how much that is in a command buffer */
static void many_uniform_pushes(void)
{
    const int num_draws = 2500;
    UniformStage stage;
    Uint32 data[256];

    for (stage = UNIFORMS_VERTEX; stage < NUM_UNIFORM_STAGES; ++stage) {
        SDL_GPUDevice *device = CreateDevice();
        UniformPipelines pipelines;
        int num_buffers = 0;
        int round;

        printf("stage %d\n", (int)stage);
        CreateUniformPipelines(device, &pipelines);
        SDL_zeroa(data);
        for (round = 0; round < 2; ++round) {
            const int first_uniform = fake.num_uniforms / (stage == UNIFORMS_COMPUTE ? 4 : 8);
            const Uint32 first_value = 1000000 * (round + 1);
            SDL_GPUCommandBuffer *cmds[2];
            SDL_GPURenderPass *render_passes[2];
            SDL_GPUComputePass *compute_passes[2];
            int num_wrong = 0;
            int i, j;

            /* Both command buffers are recorded at the same time */
            for (i = 0; i < 2; ++i) {
                cmds[i] = SDL_AcquireGPUCommandBuffer(device);
                BeginUniformPass(cmds[i], stage, &pipelines, &render_passes[i], &compute_passes[i]);
                data[0] = first_value + i;
                PushUniformData(cmds[i], stage, 2, data, 16);
                PushUniformData(cmds[i], stage, 0, data, 16); /* moves the other data by 256 bytes */
            }
            for (j = 0; j < num_draws; ++j) {
                for (i = 0; i < 2; ++i) {
                    data[0] = first_value + 2 * j + i;
                    PushUniformData(cmds[i], stage, 0, data, sizeof(data));
                    if (j % 2 == 0) {
                        PushUniformData(cmds[i], stage, 1, data, 900);
                    }
                    RunUniformShader(render_passes[i], compute_passes[i]);
                }
            }
            for (i = 0; i < 2; ++i) {
                EndUniformPass(render_passes[i], compute_passes[i]);
                CHECK(SDL_SubmitGPUCommandBuffer(cmds[i]));
            }

            for (i = 0; i < 2; ++i) {
                for (j = 0; j < num_draws; ++j) {
                    const int draw = first_uniform + i * num_draws + j;
                    const Uint32 expected[3] = { first_value + 2 * j + i, first_value + 2 * (j / 2 * 2) + i, first_value + i };
                    Uint32 slot;

                    for (slot = 0; slot < 3; ++slot) {
                        const Uint32 value = GetUniform(stage, draw, slot);
                        if (value != expected[slot] && ++num_wrong == 1) {
                            printf("draw %d of command buffer %d sees %u in slot %u, expected %u\n", j, i, (unsigned int)value, (unsigned int)slot, (unsigned int)expected[slot]);
                        }
                    }
                }
            }
            CHECK_INT(num_wrong, 0);

            /* The same buffers are used again */
            if (round == 0) {
                num_buffers = fake.num_objects[FAKE_BUFFER];
            } else {
                CHECK_INT(fake.num_objects[FAKE_BUFFER], num_buffers);
            }
        }
        ReleaseUniformPipelines(device, &pipelines);
        DestroyDevice(device);
    }
}

/* A shader can see 32 KiB of a uniform buffer. More data is refused, and the slot keeps what it had. */
static void large_uniform_data(void)
{
    static Uint32 data[40000 / sizeof(Uint32)];
    SDL_GPUDevice *device = CreateDevice();
    UniformPipelines pipelines;
    UniformStage stage;

    CreateUniformPipelines(device, &pipelines);
    data[32768 / sizeof(Uint32) - 1] = 5;
    for (stage = UNIFORMS_VERTEX; stage < NUM_UNIFORM_STAGES; ++stage) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPURenderPass *render_pass;
        SDL_GPUComputePass *compute_pass;
        const Uint32 *buffer;

        printf("stage %d\n", (int)stage);
        fake.num_uniforms = 0;
        BeginUniformPass(cmd, stage, &pipelines, &render_pass, &compute_pass);
        SDL_ClearError();
        data[0] = 1;
        PushUniformData(cmd, stage, 1, data, 32768);
        CHECK(SDL_strcmp(SDL_GetError(), "") == 0);
        RunUniformShader(render_pass, compute_pass);
        data[0] = 2;
        PushUniformData(cmd, stage, 1, data, 32769);
        CHECK(SDL_strcmp(SDL_GetError(), "Uniform data is too large!") == 0);
        RunUniformShader(render_pass, compute_pass);
        SDL_ClearError();
        data[0] = 3;
        PushUniformData(cmd, stage, 1, data, sizeof(data));
        CHECK(SDL_strcmp(SDL_GetError(), "Uniform data is too large!") == 0);
        RunUniformShader(render_pass, compute_pass);
        data[0] = 4;
        PushUniformData(cmd, stage, 1, data, 64);
        RunUniformShader(render_pass, compute_pass);
        EndUniformPass(render_pass, compute_pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));

        CHECK_INT(GetUniform(stage, 0, 1), 1);
        CHECK_INT(GetUniform(stage, 1, 1), 1);
        CHECK_INT(GetUniform(stage, 2, 1), 1);
        CHECK_INT(GetUniform(stage, 3, 1), 4);

        /* The small data is behind all of the large data */
        buffer = (const Uint32 *)GetBufferData((SDL_GPUBuffer *)((WebGPURenderer *)device->driverData)->uniformBuffers[stage * MAX_UNIFORM_BUFFERS_PER_STAGE + 1]);
        CHECK_INT(buffer[32768 / sizeof(Uint32) - 1], 5);
        CHECK_INT(buffer[32768 / sizeof(Uint32)], 4);
    }
    ReleaseUniformPipelines(device, &pipelines);
    DestroyDevice(device);
}

/* WebGPU only writes multiples of 4 bytes to a buffer */
static void small_uniform_data(void)
{
    static const Uint8 data[] = { 1, 2, 3, 4, 5, 6, 7 };
    SDL_GPUDevice *device = CreateDevice();
    UniformPipelines pipelines;
    UniformStage stage;

    CreateUniformPipelines(device, &pipelines);
    for (stage = UNIFORMS_VERTEX; stage < NUM_UNIFORM_STAGES; ++stage) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPURenderPass *render_pass;
        SDL_GPUComputePass *compute_pass;
        Uint32 length;

        printf("stage %d\n", (int)stage);
        fake.num_uniforms = 0;
        BeginUniformPass(cmd, stage, &pipelines, &render_pass, &compute_pass);
        for (length = 1; length <= sizeof(data); ++length) {
            PushUniformData(cmd, stage, 0, data, length);
            RunUniformShader(render_pass, compute_pass);
        }
        EndUniformPass(render_pass, compute_pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));

        for (length = 1; length <= sizeof(data); ++length) {
            const Uint32 value = GetUniform(stage, (int)length - 1, 0);
            CHECK(SDL_memcmp(&value, data, SDL_min(length, 4)) == 0);
        }
    }
    ReleaseUniformPipelines(device, &pipelines);
    DestroyDevice(device);
}

/* If there is no memory for uniform data, the slot keeps what it had */
static void uniform_data_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    UniformPipelines pipelines;
    UniformStage stage;
    int num_pushes, i, j;

    CreateUniformPipelines(device, &pipelines);
    for (stage = UNIFORMS_VERTEX; stage < NUM_UNIFORM_STAGES; ++stage) {
        for (num_pushes = 1; num_pushes < 6; ++num_pushes) {
            bool failed = true;

            for (i = 0; failed; ++i) {
                SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
                SDL_GPURenderPass *render_pass;
                SDL_GPUComputePass *compute_pass;
                Uint32 data;

                fake.num_uniforms = 0;
                BeginUniformPass(cmd, stage, &pipelines, &render_pass, &compute_pass);

                /* The push that fails can be the first one of the command buffer, or a later one */
                for (j = 1; j <= num_pushes; ++j) {
                    data = j;
                    if (j == num_pushes) {
                        SDL_ClearError();
                        FailAllocation(i);
                    }
                    PushUniformData(cmd, stage, 0, &data, sizeof(data));
                }
                failed = RestoreAllocations();
                CHECK((*SDL_GetError() != '\0') == failed);
                CHECK(failed || i > 0);
                RunUniformShader(render_pass, compute_pass);
                data = 100;
                PushUniformData(cmd, stage, 0, &data, sizeof(data));
                RunUniformShader(render_pass, compute_pass);
                EndUniformPass(render_pass, compute_pass);
                CHECK(SDL_SubmitGPUCommandBuffer(cmd));

                if (!failed) {
                    CHECK_INT(GetUniform(stage, 0, 0), num_pushes);
                } else if (num_pushes > 1) {
                    CHECK_INT(GetUniform(stage, 0, 0), num_pushes - 1);
                }
                CHECK_INT(GetUniform(stage, 1, 0), 100);
            }
        }
    }
    ReleaseUniformPipelines(device, &pipelines);
    DestroyDevice(device);
}

static void Download(SDL_GPUCopyPass *pass, SDL_GPUBuffer *buffer, Uint32 offset, SDL_GPUTransferBuffer *transfer_buffer, Uint32 transfer_offset, Uint32 size)
{
    SDL_GPUBufferRegion source;
    SDL_GPUTransferBufferLocation destination;

    source.buffer = buffer;
    source.offset = offset;
    source.size = size;
    destination.transfer_buffer = transfer_buffer;
    destination.offset = transfer_offset;
    SDL_DownloadFromGPUBuffer(pass, &source, &destination);
}

static void CopyBuffer(SDL_GPUCopyPass *pass, SDL_GPUBuffer *from, Uint32 from_offset, SDL_GPUBuffer *to, Uint32 to_offset, Uint32 size)
{
    SDL_GPUBufferLocation source, destination;

    source.buffer = from;
    source.offset = from_offset;
    destination.buffer = to;
    destination.offset = to_offset;
    SDL_CopyGPUBufferToBuffer(pass, &source, &destination, size, false);
}

/* WebGPU copies only multiples of 4 bytes between buffers, but the bytes behind the data have to stay the same */
static void copy_small_sizes(void)
{
    static const struct
    {
        Uint32 pseudo_map_threshold;
        Uint32 upload_offset;
    } uploads[] = { { 1024, 4 }, { 1024, 5 }, { 1024, 6 }, { 0, 4 } };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 24);
    SDL_GPUBuffer *copy = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDEX, 24);
    SDL_GPUTransferBuffer *download_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 24);
    Uint32 size;
    int i;

    for (i = 0; i < SDL_arraysize(uploads); ++i) {
        SDL_GPUTransferBuffer *upload_buffer;

        ((WebGPURenderer *)device->driverData)->pseudoMapBufferSizeThreshold = uploads[i].pseudo_map_threshold;
        upload_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 32);
        FillTransferBuffer(device, upload_buffer, 32, 1, false);

        for (size = 1; size <= 9; ++size) {
            const Uint8 first = (Uint8)(1 + uploads[i].upload_offset);
            SDL_GPUBuffer *downloaded = (SDL_GPUBuffer *)download_buffer;
            SDL_GPUCommandBuffer *cmd;
            SDL_GPUCopyPass *pass;

            printf("%u bytes from offset %u, pseudo-map threshold %u\n", (unsigned int)size, (unsigned int)uploads[i].upload_offset, (unsigned int)uploads[i].pseudo_map_threshold);
            UploadNumbers(device, buffer, 24, 100, false);
            UploadNumbers(device, copy, 24, 150, false);
            cmd = SDL_AcquireGPUCommandBuffer(device);
            pass = SDL_BeginGPUCopyPass(cmd);
            Download(pass, copy, 0, download_buffer, 0, 24);
            Upload(pass, upload_buffer, uploads[i].upload_offset, buffer, 8, size);
            CopyBuffer(pass, buffer, 8, copy, 4, size);
            Download(pass, copy, 4, download_buffer, 12, size);
            SDL_EndGPUCopyPass(pass);
            CHECK(SDL_SubmitGPUCommandBuffer(cmd));
            CHECK(SDL_WaitForGPUIdle(device));

            CheckBuffer(buffer, 0, 8, 100);
            CheckBuffer(buffer, 8, size, first);
            CheckBuffer(buffer, 8 + size, 16 - size, (Uint8)(108 + size));
            CheckBuffer(copy, 0, 4, 150);
            CheckBuffer(copy, 4, size, first);
            CheckBuffer(copy, 4 + size, 20 - size, (Uint8)(154 + size));
            CheckBuffer(downloaded, 0, 12, 150);
            CheckBuffer(downloaded, 12, size, first);
            CheckBuffer(downloaded, 12 + size, 12 - size, (Uint8)(162 + size));
        }
        SDL_ReleaseGPUTransferBuffer(device, upload_buffer);
    }

    SDL_ReleaseGPUTransferBuffer(device, download_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUBuffer(device, copy);
    DestroyDevice(device);
}

/* The rows of a depth texture go through another buffer, and what is between and behind them has to stay the same */
static void depth_download_padding(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 3, 3);
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 32);
    Uint8 *texels = GetTexture(texture)->data[0];
    const Uint8 *data = GetBufferData((SDL_GPUBuffer *)transfer_buffer);
    SDL_GPUTextureTransferInfo info;
    SDL_GPUTextureRegion region;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    int i;

    for (i = 0; i < 18; ++i) {
        texels[i] = (Uint8)(1 + i);
    }
    SDL_memset(GetBufferData((SDL_GPUBuffer *)transfer_buffer), 0xEE, 32);

    SDL_zero(region);
    region.texture = texture;
    region.w = 3;
    region.h = 3;
    region.d = 1;
    SDL_zero(info);
    info.transfer_buffer = transfer_buffer;
    info.offset = 4;
    info.pixels_per_row = 4;
    SDL_DownloadFromGPUTexture(pass, &region, &info);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    for (i = 0; i < 32; ++i) {
        const int row = (i - 4) / 8;
        const int x = (i - 4) % 8;
        const Uint8 expected = (i >= 4 && row < 3 && x < 6) ? (Uint8)(1 + row * 6 + x) : 0xEE;
        if (data[i] != expected) {
            printf("byte %d\n", i);
            CHECK_INT(data[i], expected);
        }
    }

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

typedef enum BufferCopy
{
    COPY_UPLOAD,
    COPY_DOWNLOAD,
    COPY_BUFFER
} BufferCopy;

/* A copy that WebGPU can't do is left out, and the rest of the command buffer still works */
static void unaligned_copy(void)
{
    static const struct
    {
        BufferCopy type;
        Uint32 pseudo_map_threshold;
        Uint32 from;
        Uint32 to;
    } tests[] = {
        { COPY_UPLOAD, 1024, 0, 6 },
        { COPY_UPLOAD, 1024, 6, 6 },
        { COPY_UPLOAD, 0, 0, 6 },
        { COPY_UPLOAD, 0, 6, 8 },
        { COPY_UPLOAD, 0, 5, 5 },
        { COPY_DOWNLOAD, 1024, 0, 5 },
        { COPY_DOWNLOAD, 1024, 6, 0 },
        { COPY_DOWNLOAD, 1024, 6, 6 },
        { COPY_BUFFER, 1024, 0, 7 },
        { COPY_BUFFER, 1024, 6, 0 },
        { COPY_BUFFER, 1024, 2, 2 },
    };
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUBuffer *buffers[2];
        SDL_GPUTransferBuffer *upload_buffer, *download_buffer;
        SDL_GPUBuffer *downloaded;
        SDL_GPUBuffer *destination;
        const WebGPUBuffer *active;
        SDL_GPUCommandBuffer *cmd;
        SDL_GPUCopyPass *pass;

        printf("copy type %d from offset %u to offset %u, pseudo-map threshold %u\n", (int)tests[i].type, (unsigned int)tests[i].from, (unsigned int)tests[i].to, (unsigned int)tests[i].pseudo_map_threshold);
        ((WebGPURenderer *)device->driverData)->pseudoMapBufferSizeThreshold = tests[i].pseudo_map_threshold;
        buffers[0] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
        buffers[1] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
        upload_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 32);
        download_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 16);
        downloaded = (SDL_GPUBuffer *)download_buffer;
        FillTransferBuffer(device, upload_buffer, 32, 1, false);

        cmd = SDL_AcquireGPUCommandBuffer(device);
        pass = SDL_BeginGPUCopyPass(cmd);
        Upload(pass, upload_buffer, 0, buffers[0], 0, 16);
        Upload(pass, upload_buffer, 16, buffers[1], 0, 16);
        Download(pass, buffers[1], 0, download_buffer, 0, 16);
        CHECK(SDL_strcmp(SDL_GetError(), "") == 0);

        /* This would also cycle the buffer, because it's in use */
        destination = (tests[i].type == COPY_DOWNLOAD) ? downloaded : buffers[1];
        active = ((WebGPUBufferContainer *)destination)->activeBuffer;
        if (tests[i].type == COPY_UPLOAD) {
            SDL_GPUTransferBufferLocation source;
            SDL_GPUBufferRegion region;

            source.transfer_buffer = upload_buffer;
            source.offset = tests[i].from;
            region.buffer = buffers[1];
            region.offset = tests[i].to;
            region.size = 8;
            SDL_UploadToGPUBuffer(pass, &source, &region, true);
        } else if (tests[i].type == COPY_DOWNLOAD) {
            Download(pass, buffers[0], tests[i].from, download_buffer, tests[i].to, 8);
        } else {
            SDL_GPUBufferLocation source, location;

            source.buffer = buffers[0];
            source.offset = tests[i].from;
            location.buffer = buffers[1];
            location.offset = tests[i].to;
            SDL_CopyGPUBufferToBuffer(pass, &source, &location, 8, true);
        }
        CHECK(SDL_strcmp(SDL_GetError(), "") != 0);
        SDL_ClearError();
        CHECK(((WebGPUBufferContainer *)destination)->activeBuffer == active);
        CHECK_INT(fake.num_errors, 0);

        CopyBuffer(pass, buffers[1], 0, buffers[0], 0, 8);
        SDL_EndGPUCopyPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        CHECK(SDL_WaitForGPUIdle(device));
        CheckBuffer(buffers[0], 0, 8, 17);
        CheckBuffer(buffers[0], 8, 8, 9);
        CheckBuffer(buffers[1], 0, 16, 17);
        CheckBuffer(downloaded, 0, 16, 17);

        SDL_ReleaseGPUTransferBuffer(device, upload_buffer);
        SDL_ReleaseGPUTransferBuffer(device, download_buffer);
        SDL_ReleaseGPUBuffer(device, buffers[0]);
        SDL_ReleaseGPUBuffer(device, buffers[1]);
        DestroyDevice(device);
    }
}

static void pipeline_cache_noop_lifecycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUPipelineCache *cache = SDL_CreateGPUPipelineCache(device, NULL);
    SDL_GPUPipelineCacheCreateInfo info;
    SDL_GPUPipelineCache *reloaded;
    void *blob;
    size_t blob_size = 0;

    REQUIRE(cache != NULL);
    blob = SDL_GetGPUPipelineCacheData(device, cache, &blob_size);
    REQUIRE(blob != NULL);
    CHECK_INT((int)blob_size, (int)SDL_GPU_PIPELINECACHE_HEADER_SIZE);

    SDL_zero(info);
    info.initial_data = blob;
    info.initial_data_size = blob_size;
    reloaded = SDL_CreateGPUPipelineCache(device, &info);
    REQUIRE(reloaded != NULL);

    SDL_free(blob);
    SDL_ReleaseGPUPipelineCache(device, reloaded);
    SDL_ReleaseGPUPipelineCache(device, cache);
    CHECK_INT(fake.num_errors, 0);
    DestroyDevice(device);
}

static void depth_only_without_fragment_shader(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *depth_target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 4, 4);
    SDL_GPUShader *vert = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, NULL);
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUDepthStencilTargetInfo ds_info;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *pass;

    REQUIRE(vert != NULL);
    SDL_zero(info);
    info.vertex_shader = vert;
    info.fragment_shader = NULL;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, vert);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    SDL_zero(ds_info);
    ds_info.texture = depth_target;
    ds_info.load_op = SDL_GPU_LOADOP_CLEAR;
    ds_info.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &ds_info);
    REQUIRE(pass != NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(fake.num_draws, 1);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, depth_target);
    DestroyDevice(device);
}

static void blit_preserves_fragment_uniform_slot0(void)
{
    SDL_GPUDevice *device = CreateDevice();
    UniformPipelines pipelines;
    SDL_GPUTexture *src = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 8, 8);
    SDL_GPUTexture *dst = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 8, 8);
    SDL_GPUCommandBuffer *cmd;
    SDL_GPURenderPass *render_pass = NULL;
    SDL_GPUComputePass *compute_pass = NULL;
    SDL_GPUBlitInfo blit_info;
    Uint32 user_uniform[4] = { 0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u };
    Uint32 filler[256];
    int draw_before_blit;
    int draw_after_blit;

    CreateUniformPipelines(device, &pipelines);
    SDL_zeroa(filler);

    /* Case 1: Normal blit in the same uniform buffer preserves slot 0 */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    SDL_PushGPUFragmentUniformData(cmd, 0, user_uniform, sizeof(user_uniform));
    BeginUniformPass(cmd, UNIFORMS_FRAGMENT, &pipelines, &render_pass, &compute_pass);
    RunUniformShader(render_pass, compute_pass);
    EndUniformPass(render_pass, compute_pass);

    SDL_zero(blit_info);
    blit_info.source.texture = src;
    blit_info.source.w = 8;
    blit_info.source.h = 8;
    blit_info.destination.texture = dst;
    blit_info.destination.w = 8;
    blit_info.destination.h = 8;
    blit_info.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit_info.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &blit_info);

    BeginUniformPass(cmd, UNIFORMS_FRAGMENT, &pipelines, &render_pass, &compute_pass);
    RunUniformShader(render_pass, compute_pass);
    EndUniformPass(render_pass, compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    /* Draws recorded: 0 = before blit, 1 = internal blit draw, 2 = after blit */
    CHECK_INT(fake.num_uniforms / 8, 3);
    draw_before_blit = 0;
    draw_after_blit = 2;
    CHECK_INT((int)GetUniform(UNIFORMS_FRAGMENT, draw_before_blit, 0), (int)user_uniform[0]);
    CHECK_INT((int)GetUniform(UNIFORMS_FRAGMENT, draw_after_blit, 0), (int)user_uniform[0]);

    /* Case 2: Blit right on a uniform-buffer rollover boundary also preserves slot 0 */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    /* Rollover triggers at writeOffset + UNIFORM_BUFFER_SIZE > DEFAULT_UNIFORM_BUFFER_SIZE.
     * Filling to DEFAULT_UNIFORM_BUFFER_SIZE - UNIFORM_BUFFER_SIZE places user_uniform at the last
     * slot of buffer 0 so SDL_BlitGPUTexture triggers rollover to buffer 1. */
    for (int i = 0; i < (DEFAULT_UNIFORM_BUFFER_SIZE - UNIFORM_BUFFER_SIZE) / 256; ++i) {
        filler[0] = (Uint32)i;
        SDL_PushGPUFragmentUniformData(cmd, 0, filler, 256);
    }
    user_uniform[0] = 0xCAFEBABEu;
    SDL_PushGPUFragmentUniformData(cmd, 0, user_uniform, sizeof(user_uniform));
    CHECK_INT((int)((WebGPUCommandBuffer *)cmd)->uniformBufferIndices[MAX_UNIFORM_BUFFERS_PER_STAGE], 0);
    SDL_BlitGPUTexture(cmd, &blit_info);
    CHECK_INT((int)((WebGPUCommandBuffer *)cmd)->uniformBufferIndices[MAX_UNIFORM_BUFFERS_PER_STAGE], 1);

    BeginUniformPass(cmd, UNIFORMS_FRAGMENT, &pipelines, &render_pass, &compute_pass);
    RunUniformShader(render_pass, compute_pass);
    EndUniformPass(render_pass, compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    /* Draws recorded: 3 = internal blit draw, 4 = after blit */
    CHECK_INT(fake.num_uniforms / 8, 5);
    draw_after_blit = 4;
    CHECK_INT((int)GetUniform(UNIFORMS_FRAGMENT, draw_after_blit, 0), (int)user_uniform[0]);

    ReleaseUniformPipelines(device, &pipelines);
    SDL_ReleaseGPUTexture(device, dst);
    SDL_ReleaseGPUTexture(device, src);
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "index_buffer_offset", index_buffer_offset },
    { "cancelled_command_buffer", cancelled_command_buffer },
    { "failed_submission", failed_submission },
    { "upload_order", upload_order },
    { "cancelled_upload", cancelled_upload },
    { "unaligned_upload", unaligned_upload },
    { "texture_copy", texture_copy },
    { "texture_copy_pitch", texture_copy_pitch },
    { "texture_copy_3d", texture_copy_3d },
    { "texture_copy_blocks", texture_copy_blocks },
    { "texture_copy_small_texels", texture_copy_small_texels },
    { "texture_to_buffer_cycle", texture_to_buffer_cycle },
    { "depth_test_and_write", depth_test_and_write },
    { "depth_bias", depth_bias },
    { "blend_constants", blend_constants },
    { "render_to_mip_level", render_to_mip_level },
    { "render_to_3d_mip_level", render_to_3d_mip_level },
    { "compute_mip_level", compute_mip_level },
    { "compute_3d_mip_level", compute_3d_mip_level },
    { "missing_timestamps", missing_timestamps },
    { "timestamps", timestamps },
    { "occlusion_queries", occlusion_queries },
    { "too_many_occlusion_queries", too_many_occlusion_queries },
    { "all_fragment_bindings", all_fragment_bindings },
    { "stale_bindings", stale_bindings },
    { "switched_pipelines", switched_pipelines },
    { "fragment_storage_write", fragment_storage_write },
    { "fragment_storage_write_only", fragment_storage_write_only },
    { "vertex_storage_write", vertex_storage_write },
    { "clip_distances", clip_distances },
    { "missing_clip_distances", missing_clip_distances },
    { "dual_source_blending", dual_source_blending },
    { "missing_dual_source_blending", missing_dual_source_blending },
    { "reclaim_after_idle", reclaim_after_idle },
    { "reclaim_after_fence", reclaim_after_fence },
    { "reclaim_after_submission", reclaim_after_submission },
    { "unfinished_work", unfinished_work },
    { "released_sampler", released_sampler },
    { "compute_shader_code", compute_shader_code },
    { "compute_shader_unterminated", compute_shader_unterminated },
    { "leaked_properties", leaked_properties },
    { "guaranteed_formats", guaranteed_formats },
    { "sample_formats", sample_formats },
    { "sample_unfilterable_formats", sample_unfilterable_formats },
    { "failed_submission_fence", failed_submission_fence },
    { "debug_groups", debug_groups },
    { "debug_groups_debug_mode", debug_groups_debug_mode },
    { "switched_compute_pipelines", switched_compute_pipelines },
    { "occlusion_query_without_buffer", occlusion_query_without_buffer },
    { "changed_sample_type", changed_sample_type },
    { "changed_sample_type_compute", changed_sample_type_compute },
    { "blit_sample_types", blit_sample_types },
    { "compute_cube_face", compute_cube_face },
    { "fragment_cube_face", fragment_cube_face },
    { "compute_storage_read_mips", compute_storage_read_mips },
    { "graphics_storage_read_mips", graphics_storage_read_mips },
    { "sample_depth_stencil", sample_depth_stencil },
    { "indirect_buffer_cycle", indirect_buffer_cycle },
    { "download_buffer_cycle", download_buffer_cycle },
    { "color_target_cycle", color_target_cycle },
    { "resolve_target_cycle", resolve_target_cycle },
    { "depth_target_cycle", depth_target_cycle },
    { "swapchain_target_cycle", swapchain_target_cycle },
    { "swapchain_copy_cycle", swapchain_copy_cycle },
    { "swapchain_single_texture_view", swapchain_single_texture_view },
    { "supported_formats", supported_formats },
    { "depth_bias_lines", depth_bias_lines },
    { "strip_indices", strip_indices },
    { "failed_device", failed_device },
    { "low_power_adapter", low_power_adapter },
    { "many_uniform_pushes", many_uniform_pushes },
    { "large_uniform_data", large_uniform_data },
    { "small_uniform_data", small_uniform_data },
    { "uniform_data_without_memory", uniform_data_without_memory },
    { "copy_small_sizes", copy_small_sizes },
    { "depth_download_padding", depth_download_padding },
    { "unaligned_copy", unaligned_copy },
    { "pipeline_cache_noop_lifecycle", pipeline_cache_noop_lifecycle },
    { "depth_only_without_fragment_shader", depth_only_without_fragment_shader },
    { "blit_preserves_fragment_uniform_slot0", blit_preserves_fragment_uniform_slot0 },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
