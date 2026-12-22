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

#include "fake_webgpu.h"

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device = WebGPUDriver.CreateDevice(false, false, 0);

    REQUIRE(device != NULL);
    device->backend = WebGPUDriver.name;
    device->debug_mode = true; /* let the public functions check what the test does */
    return device;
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

static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, SDL_GPUShaderStage stage)
{
    static const Uint8 code[] = "fn main() {}";
    SDL_GPUShaderCreateInfo info;
    SDL_GPUShader *shader;

    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.stage = stage;
    shader = SDL_CreateGPUShader(device, &info);
    REQUIRE(shader != NULL);
    return shader;
}

/* Everything but the shaders comes from the caller */
static SDL_GPUGraphicsPipeline *CreatePipelineFromInfo(SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *pipeline_info)
{
    SDL_GPUGraphicsPipelineCreateInfo info = *pipeline_info;
    SDL_GPUGraphicsPipeline *pipeline;

    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX);
    info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT);
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    return pipeline;
}

/* A pipeline for a single color target */
static SDL_GPUGraphicsPipeline *CreatePipeline(SDL_GPUDevice *device, SDL_GPUTextureFormat format)
{
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUColorTargetDescription target;

    SDL_zero(target);
    target.format = format;
    SDL_zero(info);
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    return CreatePipelineFromInfo(device, &info);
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

static const RegressionCase cases[] = {
    { "index_buffer_offset", index_buffer_offset },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
