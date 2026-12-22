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

static Uint8 *GetBufferData(SDL_GPUBuffer *buffer)
{
    return ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer->data;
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
    REQUIRE(CountResources() == num_resources);

    CHECK(SDL_CancelGPUCommandBuffer(UseResources(device, &resources)));
    ReleaseResources(device, &resources);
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
    REQUIRE(CountResources() == num_resources);

    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "index_buffer_offset", index_buffer_offset },
    { "cancelled_command_buffer", cancelled_command_buffer },
    { "failed_submission", failed_submission },
    { "upload_order", upload_order },
    { "cancelled_upload", cancelled_upload },
    { "unaligned_upload", unaligned_upload },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
