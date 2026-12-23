/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Metal driver of the GPU API, on a fake Metal device */
#include "SDL_internal.h"

#ifdef HAVE_GPU_OPENXR
#include "gpu/xr/SDL_openxr_internal.h"
#include "gpu/xr/SDL_openxrdyn.h"
#endif
#include "gpu/SDL_sysgpu.h"
#include "video/SDL_sysvideo.h"

/* The driver is built for macOS, but SDL's own headers have to match the library */
#define SDL_GPU_METAL      1
#define SDL_PLATFORM_MACOS 1
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtypedef-redefinition"
#include "gpu/metal/SDL_gpu_metal.m"
#pragma clang diagnostic pop
#undef SDL_PLATFORM_MACOS

#include "regression.h"

#include "fake_metal.h"

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device = MetalDriver.CreateDevice(false, false, 0);

    REQUIRE(device != NULL);
    device->backend = MetalDriver.name;
    device->debug_mode = true; /* let the public functions check what the test does */
    return device;
}

static void DestroyDevice(SDL_GPUDevice *device)
{
    SDL_DestroyGPUDevice(device);
    CHECK_INT(FakeMetal_CountObjects(), 0);
    CHECK_INT(fake_metal.num_errors, 0);
}

static SDL_GPUBuffer *CreateBuffer(SDL_GPUDevice *device, Uint32 size)
{
    SDL_GPUBufferCreateInfo info;

    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    info.size = size;
    return SDL_CreateGPUBuffer(device, &info);
}

static SDL_GPUTransferBuffer *CreateTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage, Uint32 size)
{
    SDL_GPUTransferBufferCreateInfo info;

    SDL_zero(info);
    info.usage = usage;
    info.size = size;
    return SDL_CreateGPUTransferBuffer(device, &info);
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

/* Copies the first bytes of one buffer to the other */
static void UploadBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *src, SDL_GPUBuffer *dst, Uint32 size, bool cycle)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation location;
    SDL_GPUBufferRegion region;

    SDL_zero(location);
    location.transfer_buffer = src;
    SDL_zero(region);
    region.buffer = dst;
    region.size = size;
    SDL_UploadToGPUBuffer(pass, &location, &region, cycle);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
}

/* Starts and ends a render pass that clears the texture */
static void ClearTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, bool cycle)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *pass;

    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.cycle = cycle;
    pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
}

static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, Uint32 num_uniform_buffers)
{
    static const Uint8 code[] = "kernel void main0() {}";
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipeline;

    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main0";
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.num_uniform_buffers = num_uniform_buffers;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipeline != NULL);
    return pipeline;
}

/* The first color target of the last render pass */
static const void *GetColorTarget(void)
{
    @autoreleasepool {
        return (__bridge const void *)FakeMetal_GetRenderPass().colorAttachments[0].texture;
    }
}

/* The device has no memory for a buffer */
static void failed_buffer(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *transfer_buffer;

    fake_metal.max_buffer_length = 1024;

    SDL_ClearError();
    CHECK(CreateBuffer(device, 2048) == NULL);
    CHECK(*SDL_GetError() != '\0');

    SDL_ClearError();
    CHECK(CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 2048) == NULL);
    CHECK(*SDL_GetError() != '\0');

    SDL_ClearError();
    CHECK(CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 2048) == NULL);
    CHECK(*SDL_GetError() != '\0');

    buffer = CreateBuffer(device, 1024);
    CHECK(buffer != NULL);
    transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 1024);
    CHECK(transfer_buffer != NULL);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    DestroyDevice(device);
}

/* The device has no memory for another buffer, so the one that is still in use has to do */
static void failed_buffer_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer = CreateBuffer(device, 1024);
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 1024);
    void *data, *cycled_data;

    REQUIRE(buffer != NULL && transfer_buffer != NULL);
    data = SDL_MapGPUTransferBuffer(device, transfer_buffer, true);
    CHECK(data != NULL);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    UploadBuffer(device, transfer_buffer, buffer, 1024, true);

    fake_metal.max_buffer_length = 0;
    CHECK(SDL_MapGPUTransferBuffer(device, transfer_buffer, true) == data);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    UploadBuffer(device, transfer_buffer, buffer, 1024, true);

    fake_metal.max_buffer_length = 1024;
    cycled_data = SDL_MapGPUTransferBuffer(device, transfer_buffer, true);
    CHECK(cycled_data != NULL && cycled_data != data);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    UploadBuffer(device, transfer_buffer, buffer, 1024, true);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    DestroyDevice(device);
}

/* The same for a texture */
static void failed_texture_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
    const void *first;

    ClearTexture(device, texture, false);
    first = GetColorTarget();
    CHECK(first != NULL);

    fake_metal.fail_textures = YES;
    ClearTexture(device, texture, true);
    CHECK(GetColorTarget() == first);

    fake_metal.fail_textures = NO;
    ClearTexture(device, texture, true);
    CHECK(GetColorTarget() != NULL && GetColorTarget() != first);

    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

/* Uniform data that is larger than the buffers for it */
static void large_uniform_data(void)
{
    static const Uint32 bad_lengths[] = { UNIFORM_BUFFER_SIZE + 1, UNIFORM_BUFFER_SIZE + 8192, SDL_MAX_UINT32 };
    static Uint8 large_data[UNIFORM_BUFFER_SIZE + 8192];
    static const Uint32 data[] = { 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, SDL_arraysize(data));
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePass *pass;
    Uint32 i, slot;

    SDL_memset(large_data, 0xDD, sizeof(large_data));
    for (slot = 0; slot < SDL_arraysize(data); ++slot) {
        SDL_PushGPUComputeUniformData(cmd, slot, &data[slot], sizeof(data[slot]));
    }
    pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
    SDL_BindGPUComputePipeline(pass, pipeline);

    for (i = 0; i < SDL_arraysize(bad_lengths); ++i) {
        SDL_ClearError();
        SDL_PushGPUComputeUniformData(cmd, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUVertexUniformData(cmd, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUFragmentUniformData(cmd, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');

        /* The old data stays */
        SDL_DispatchGPUCompute(pass, 1, 1, 1);
        CHECK_INT(fake_metal.num_dispatches, i + 1);
        for (slot = 0; slot < SDL_arraysize(data); ++slot) {
            CHECK(SDL_memcmp(fake_metal.compute_buffers[slot], &data[slot], sizeof(data[slot])) == 0);
        }
    }

    /* The whole buffer can be used */
    SDL_ClearError();
    SDL_PushGPUComputeUniformData(cmd, 1, large_data, UNIFORM_BUFFER_SIZE);
    CHECK(*SDL_GetError() == '\0');
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[0], &data[0], sizeof(data[0])) == 0);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[1], large_data, UNIFORM_BUFFER_SIZE) == 0);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[2], &data[2], sizeof(data[2])) == 0);

    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* Another thread submits work while SDL_WaitForGPUIdle() waits */
static struct
{
    SDL_GPUDevice *device;
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *transfer_buffer;
    SDL_GPUFence *fence;
    SDL_Semaphore *submitted;
    SDL_Thread *thread;
} submission;

static int SDLCALL SubmitDuringWait(void *userdata)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(submission.device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation location;
    SDL_GPUBufferRegion region;

    SDL_zero(location);
    location.transfer_buffer = submission.transfer_buffer;
    SDL_zero(region);
    region.buffer = submission.buffer;
    region.size = 16;
    SDL_UploadToGPUBuffer(pass, &location, &region, false);
    SDL_EndGPUCopyPass(pass);
    submission.fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_SignalSemaphore(submission.submitted);
    return 0;
}

static void StartSubmission(void)
{
    if (!submission.thread) {
        submission.thread = SDL_CreateThread(SubmitDuringWait, "submission", NULL);
        REQUIRE(submission.thread != NULL);

        /* The driver may also let the thread wait until it is done */
        SDL_WaitSemaphoreTimeout(submission.submitted, 250);
    }
}

static void submission_during_idle_wait(void)
{
    SDL_GPUDevice *device = CreateDevice();
    void *data;

    submission.device = device;
    submission.buffer = CreateBuffer(device, 16);
    submission.transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 16);
    submission.submitted = SDL_CreateSemaphore(0);
    REQUIRE(submission.buffer != NULL && submission.transfer_buffer != NULL && submission.submitted != NULL);
    data = SDL_MapGPUTransferBuffer(device, submission.transfer_buffer, false);
    SDL_UnmapGPUTransferBuffer(device, submission.transfer_buffer);

    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    fake_metal.wait_hook = StartSubmission;
    CHECK(SDL_WaitForGPUIdle(device));
    fake_metal.wait_hook = NULL;
    REQUIRE(submission.thread != NULL);
    SDL_WaitThread(submission.thread, NULL);
    REQUIRE(submission.fence != NULL);

    /* The new work still needs the data */
    CHECK(!SDL_QueryGPUFence(device, submission.fence));
    CHECK(SDL_MapGPUTransferBuffer(device, submission.transfer_buffer, true) != data);
    SDL_UnmapGPUTransferBuffer(device, submission.transfer_buffer);

    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(SDL_QueryGPUFence(device, submission.fence));

    SDL_ReleaseGPUFence(device, submission.fence);
    SDL_ReleaseGPUBuffer(device, submission.buffer);
    SDL_ReleaseGPUTransferBuffer(device, submission.transfer_buffer);
    SDL_DestroySemaphore(submission.submitted);
    DestroyDevice(device);
}

/* A render pass into one level and layer of a texture with depth and stencil */
static void stencil_level_and_layer(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;
    SDL_GPUDepthStencilTargetInfo target;
    SDL_GPUCommandBuffer *cmd;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.width = 64;
    info.height = 64;
    info.layer_count_or_depth = 4;
    info.num_levels = 3;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);

    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
    target.mip_level = 1;
    target.layer = 2;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, NULL, 0, &target));
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    @autoreleasepool {
        MTLRenderPassDescriptor *pass = FakeMetal_GetRenderPass();

        CHECK(pass.depthAttachment.texture != nil);
        CHECK_INT(pass.depthAttachment.level, 1);
        CHECK_INT(pass.depthAttachment.slice, 2);
        CHECK(pass.stencilAttachment.texture == pass.depthAttachment.texture);
        CHECK_INT(pass.stencilAttachment.level, 1);
        CHECK_INT(pass.stencilAttachment.slice, 2);
    }

    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "failed_buffer", failed_buffer },
    { "failed_buffer_cycle", failed_buffer_cycle },
    { "failed_texture_cycle", failed_texture_cycle },
    { "large_uniform_data", large_uniform_data },
    { "submission_during_idle_wait", submission_during_idle_wait },
    { "stencil_level_and_layer", stencil_level_and_layer },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
