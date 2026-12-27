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
#include "objc_runtime.h"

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

/* Downloads a 3D texture of 16x8x2 texels, and checks where the texels are */
static void CheckDownload(SDL_GPUTextureFormat format, Uint32 pixels_per_row, Uint32 rows_per_layer, Uint32 pitch, Uint32 slice_pitch)
{
    const Uint32 size = 8192;
    const Uint32 block_size = SDL_GPUTextureFormatTexelBlockSize(format);
    const Uint32 blocks_per_row = SDL_CalculateGPUTextureFormatSize(format, 16, 1, 1) / block_size;
    const Uint32 rows = SDL_CalculateGPUTextureFormatSize(format, 16, 8, 1) / (blocks_per_row * block_size);
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTransferBuffer *buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size);
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region;
    SDL_GPUTextureTransferInfo transfer;
    const Uint8 *data;
    Uint32 i, x, y, z, num_wrong = 0;

    REQUIRE(buffer != NULL);
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 16;
    info.height = 8;
    info.layer_count_or_depth = 2;
    info.num_levels = 1;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);

    SDL_zero(region);
    region.texture = texture;
    region.w = 16;
    region.h = 8;
    region.d = 2;
    SDL_zero(transfer);
    transfer.transfer_buffer = buffer;
    transfer.pixels_per_row = pixels_per_row;
    transfer.rows_per_layer = rows_per_layer;
    SDL_DownloadFromGPUTexture(pass, &region, &transfer);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));

    data = (const Uint8 *)SDL_MapGPUTransferBuffer(device, buffer, false);
    REQUIRE(data != NULL);
    for (i = 0; i < size; ++i) {
        Uint8 expected = 0;

        z = i / slice_pitch;
        y = (i % slice_pitch) / pitch;
        x = (i % slice_pitch) % pitch / block_size;
        if (z < 2 && y < rows && x < blocks_per_row) {
            expected = FakeMetal_GetTexel(x, y, z);
        }
        if (data[i] != expected) {
            ++num_wrong;
        }
    }
    printf("format %d, %u pixels per row, %u rows per layer\n", (int)format, (unsigned int)pixels_per_row, (unsigned int)rows_per_layer);
    CHECK_INT(num_wrong, 0);
    SDL_UnmapGPUTransferBuffer(device, buffer);

    SDL_ReleaseGPUTransferBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

/* The row and the layer pitch of a download are independent, and 0 means that there is no padding */
static void download_pitch(void)
{
    const SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    CheckDownload(format, 0, 0, 64, 64 * 8);
    CheckDownload(format, 32, 16, 128, 128 * 16);
    CheckDownload(format, 32, 0, 128, 128 * 8);
    CheckDownload(format, 0, 16, 64, 64 * 16);
}

/* A row of blocks has several rows of texels */
static void download_compressed_slices(void)
{
    const SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;

    CheckDownload(format, 0, 0, 32, 32 * 2);
    CheckDownload(format, 32, 16, 64, 64 * 4);
}

/* The dummy video driver with the functions for Metal. A view is just a layer here. */
static int num_views;

static SDL_MetalView CreateView(SDL_VideoDevice *_this, SDL_Window *window)
{
    CAMetalLayer *layer = [CAMetalLayer new];
    CGSize size = { 64, 48 };

    layer.drawableSize = size;
    ++num_views;
    return (__bridge_retained SDL_MetalView)layer;
}

static void DestroyView(SDL_VideoDevice *_this, SDL_MetalView view)
{
    CAMetalLayer *layer = (__bridge_transfer CAMetalLayer *)view;

    REQUIRE(layer != nil);
    --num_views;
}

static void *GetLayer(SDL_VideoDevice *_this, SDL_MetalView view)
{
    return view;
}

static SDL_Window *CreateClaimedWindow(SDL_GPUDevice *device)
{
    SDL_Window *window;

    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        SDL_VideoDevice *video;

        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        video = SDL_GetVideoDevice();
        video->Metal_CreateView = CreateView;
        video->Metal_DestroyView = DestroyView;
        video->Metal_GetLayer = GetLayer;
    }
    window = SDL_CreateWindow("regression", 64, 48, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    return window;
}

static void PresentFrame(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUTexture *texture = NULL;

    CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
    CHECK(texture != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
}

/* A window can be claimed more than once, but it doesn't outlive the device that way */
static void window_claimed_twice(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_Window *other_window = CreateClaimedWindow(device);

    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    SDL_ReleaseWindowFromGPUDevice(device, window);
    PresentFrame(device, window);
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    PresentFrame(device, window);
    PresentFrame(device, other_window);
    CHECK_INT(num_views, 2);
    DestroyDevice(device);
    CHECK_INT(num_views, 0);

    device = CreateDevice();
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, other_window));
    CHECK_INT(num_views, 2);
    PresentFrame(device, window);
    PresentFrame(device, other_window);
    DestroyDevice(device);
    CHECK_INT(num_views, 0);

    SDL_DestroyWindow(window);
    SDL_DestroyWindow(other_window);
    SDL_Quit();
}

/* The type of a texture doesn't change what the device can do with the format */
static void cube_array_formats(void)
{
    static const struct
    {
        SDL_GPUTextureFormat format;
        SDL_GPUTextureUsageFlags usage;
        bool supported; /* by the fake device, whose GPU is not from Apple */
    } formats[] = {
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, true },
        { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, true },
        { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, false },
        { SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, false },
        { SDL_GPU_TEXTUREFORMAT_ASTC_4x4_FLOAT, SDL_GPU_TEXTUREUSAGE_SAMPLER, false },
        { SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, false },
        { SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREUSAGE_SAMPLER, false },
    };
    SDL_GPUDevice *device = CreateDevice();
    size_t i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        printf("format %d\n", (int)formats[i].format);
        CHECK_INT(SDL_GPUTextureSupportsFormat(device, formats[i].format, SDL_GPU_TEXTURETYPE_CUBE, formats[i].usage), formats[i].supported);
        CHECK_INT(SDL_GPUTextureSupportsFormat(device, formats[i].format, SDL_GPU_TEXTURETYPE_CUBE_ARRAY, formats[i].usage), formats[i].supported);
    }
    DestroyDevice(device);
}

/* The label of the Metal buffer that is currently behind an SDL buffer */
static bool HasLabel(const void *buffer, const char *label)
{
    @autoreleasepool {
        return [((const MetalBufferContainer *)buffer)->activeBuffer->handle.label isEqualToString:@(label)];
    }
}

/* All the Metal buffers have the name that the SDL buffer was created with */
static void buffer_name_after_cycle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBufferCreateInfo info;
    SDL_GPUTransferBufferCreateInfo transfer_info;
    SDL_GPUBuffer *buffer, *renamed_buffer;
    SDL_GPUTransferBuffer *transfer_buffer;
    const void *data;

    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    info.size = 16;
    info.props = SDL_CreateProperties();
    SDL_SetStringProperty(info.props, SDL_PROP_GPU_BUFFER_CREATE_NAME_STRING, "particles");
    buffer = SDL_CreateGPUBuffer(device, &info);
    renamed_buffer = SDL_CreateGPUBuffer(device, &info);
    SDL_DestroyProperties(info.props);
    REQUIRE(buffer != NULL && renamed_buffer != NULL);
    SDL_SetGPUBufferName(device, renamed_buffer, "sparks");

    SDL_zero(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = 16;
    transfer_info.props = SDL_CreateProperties();
    SDL_SetStringProperty(transfer_info.props, SDL_PROP_GPU_TRANSFERBUFFER_CREATE_NAME_STRING, "staging");
    transfer_buffer = SDL_CreateGPUTransferBuffer(device, &transfer_info);
    SDL_DestroyProperties(transfer_info.props);
    REQUIRE(transfer_buffer != NULL);

    CHECK(HasLabel(buffer, "particles"));
    CHECK(HasLabel(renamed_buffer, "sparks"));
    CHECK(HasLabel(transfer_buffer, "staging"));

    /* The second upload can't use the same Metal buffers, because the first one is not done */
    UploadBuffer(device, transfer_buffer, buffer, 16, true);
    UploadBuffer(device, transfer_buffer, renamed_buffer, 16, true);
    data = SDL_MapGPUTransferBuffer(device, transfer_buffer, false);
    CHECK(SDL_MapGPUTransferBuffer(device, transfer_buffer, true) != data);
    UploadBuffer(device, transfer_buffer, buffer, 16, true);
    UploadBuffer(device, transfer_buffer, renamed_buffer, 16, true);

    CHECK_INT(((const MetalBufferContainer *)buffer)->bufferCount, 2);
    CHECK(HasLabel(buffer, "particles"));
    CHECK(HasLabel(renamed_buffer, "sparks"));
    CHECK(HasLabel(transfer_buffer, "staging"));

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUBuffer(device, renamed_buffer);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    DestroyDevice(device);
}

/* Nothing is left of a device, which DestroyDevice() checks */
static void released_device(void)
{
    SDL_GPUDevice *device;

    device = CreateDevice();
    CHECK(SDL_GetGPUTimestampFrequency(device) == 0.0f);
    DestroyDevice(device);

    /* A cancelled command buffer goes back to the pool, but the one of Metal can't be used again */
    device = CreateDevice();
    CHECK(SDL_CancelGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    DestroyDevice(device);

    /* There are more objects if the device supports timestamps */
    fake_metal.has_timestamps = YES;
    device = CreateDevice();
    CHECK(SDL_GetGPUTimestampFrequency(device) == 2.0f);
    DestroyDevice(device);
}

static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, SDL_GPUShaderStage stage)
{
    static const Uint8 code[] = "void main0() {}";
    SDL_GPUShaderCreateInfo info;
    SDL_GPUShader *shader;

    SDL_zero(info);
    info.code = code;
    info.code_size = sizeof(code) - 1;
    info.entrypoint = "main0";
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.stage = stage;
    info.num_uniform_buffers = 1;
    shader = SDL_CreateGPUShader(device, &info);
    REQUIRE(shader != NULL);
    return shader;
}

static void constant_vertex_pitch(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUVertexBufferDescription buffers[] = {
        { 0, 0, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 },
        { 1, 32, SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0 }
    };
    SDL_GPUVertexAttribute attributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2, 8 },
        { 1, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 16 },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 0 }
    };
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_zero(info);
    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX);
    info.vertex_input_state.vertex_buffer_descriptions = buffers;
    info.vertex_input_state.num_vertex_buffers = SDL_arraysize(buffers);
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = SDL_arraysize(attributes);
    SDL_GPUGraphicsPipeline *pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    CHECK_INT(fake_metal.vertex_step[0], MTLVertexStepFunctionConstant);
    CHECK_INT(fake_metal.vertex_rate[0], 0);
    CHECK_INT(fake_metal.vertex_stride[0], 12);
    CHECK_INT(fake_metal.vertex_step[1], MTLVertexStepFunctionPerInstance);
    CHECK_INT(fake_metal.vertex_rate[1], 1);
    CHECK_INT(fake_metal.vertex_stride[1], 32);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    attributes[0].offset = SDL_MAX_UINT32 - 2;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    CHECK(pipeline == NULL);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    DestroyDevice(device);
}

/* A pipeline with one uniform buffer for each stage */
static SDL_GPUGraphicsPipeline *CreateGraphicsPipeline(SDL_GPUDevice *device)
{
    SDL_GPUShader *vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX);
    SDL_GPUShader *fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT);
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(info);
    info.vertex_shader = vertex_shader;
    info.fragment_shader = fragment_shader;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, vertex_shader);
    SDL_ReleaseGPUShader(device, fragment_shader);
    return pipeline;
}

/* Makes each kind of draw call once, and returns how many of them the encoder got */
static int CountDraws(SDL_GPURenderPass *pass, SDL_GPUBuffer *buffer)
{
    const int num_draws = fake_metal.num_draws;

    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_DrawGPUIndexedPrimitives(pass, 3, 1, 0, 0, 0);
    SDL_DrawGPUPrimitivesIndirect(pass, buffer, 0, 1);
    SDL_DrawGPUIndexedPrimitivesIndirect(pass, buffer, 0, 1);
    return fake_metal.num_draws - num_draws;
}

static int CountDispatches(SDL_GPUComputePass *pass, SDL_GPUBuffer *buffer)
{
    const int num_dispatches = fake_metal.num_dispatches;

    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_DispatchGPUComputeIndirect(pass, buffer, 0);
    return fake_metal.num_dispatches - num_dispatches;
}

/* The device has no memory for uniform buffers, not even at the start */
static void missing_uniform_buffers(void)
{
    static const Uint32 data = 0x11111111;
    SDL_GPUDevice *device;
    SDL_GPUComputePipeline *compute_pipeline;
    SDL_GPUGraphicsPipeline *graphics_pipeline;
    SDL_GPUTexture *texture;
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffer;
    SDL_GPUBufferBinding binding;
    SDL_GPUColorTargetInfo target;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUComputePass *compute_pass;
    SDL_GPURenderPass *render_pass;

    fake_metal.max_buffer_length = 1024;
    device = CreateDevice();
    compute_pipeline = CreateComputePipeline(device, 1);
    graphics_pipeline = CreateGraphicsPipeline(device);
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_INDEX | SDL_GPU_BUFFERUSAGE_INDIRECT;
    info.size = 64;
    buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffer != NULL);
    cmd = SDL_AcquireGPUCommandBuffer(device);

    compute_pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
    SDL_ClearError();
    SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(CountDispatches(compute_pass, buffer), 0);
    SDL_ClearError();
    SDL_PushGPUComputeUniformData(cmd, 0, &data, sizeof(data));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(CountDispatches(compute_pass, buffer), 0);

    fake_metal.max_buffer_length = UNIFORM_BUFFER_SIZE;
    SDL_PushGPUComputeUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDispatches(compute_pass, buffer), 2);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[0], &data, sizeof(data)) == 0);
    SDL_EndGPUComputePass(compute_pass);

    fake_metal.max_buffer_length = 1024;
    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    render_pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    SDL_ClearError();
    SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
    CHECK(*SDL_GetError() != '\0');
    SDL_zero(binding);
    binding.buffer = buffer;
    SDL_BindGPUIndexBuffer(render_pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    CHECK_INT(CountDraws(render_pass, buffer), 0);
    SDL_ClearError();
    SDL_PushGPUVertexUniformData(cmd, 0, &data, sizeof(data));
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    SDL_PushGPUFragmentUniformData(cmd, 0, &data, sizeof(data));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(CountDraws(render_pass, buffer), 0);

    /* Both stages need their buffer */
    fake_metal.max_buffer_length = UNIFORM_BUFFER_SIZE;
    SDL_PushGPUVertexUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDraws(render_pass, buffer), 0);
    SDL_PushGPUFragmentUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDraws(render_pass, buffer), 4);
    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    /* Now the vertex shader gets its buffer last */
    fake_metal.max_buffer_length = 1024;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    render_pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
    SDL_BindGPUIndexBuffer(render_pass, &binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    fake_metal.max_buffer_length = UNIFORM_BUFFER_SIZE;
    SDL_PushGPUFragmentUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDraws(render_pass, buffer), 0);
    SDL_PushGPUVertexUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDraws(render_pass, buffer), 4);
    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
    DestroyDevice(device);
}

/* The uniform buffer is full, and the device has no memory for another one */
static void no_uniform_buffer_for_data(void)
{
    static Uint8 large_data[UNIFORM_BUFFER_SIZE];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, 1);
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffer;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePass *pass;
    int i;

    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_INDIRECT;
    info.size = 64;
    buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffer != NULL);
    pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
    SDL_BindGPUComputePipeline(pass, pipeline);

    /* The device has some buffers in reserve, and each of these needs a whole one */
    fake_metal.max_buffer_length = 1024;
    SDL_ClearError();
    for (i = 0; i < 1000 && *SDL_GetError() == '\0'; ++i) {
        SDL_memset(large_data, i, sizeof(large_data));
        SDL_PushGPUComputeUniformData(cmd, 0, large_data, sizeof(large_data));
        if (*SDL_GetError() == '\0') {
            CHECK_INT(CountDispatches(pass, buffer), 2);
            CHECK(SDL_memcmp(fake_metal.compute_buffers[0], large_data, sizeof(large_data)) == 0);
        }
    }
    CHECK(i > 1 && i < 1000);

    /* Nothing is done with the old data */
    CHECK_INT(CountDispatches(pass, buffer), 0);

    fake_metal.max_buffer_length = UNIFORM_BUFFER_SIZE;
    SDL_memset(large_data, 0xEE, sizeof(large_data));
    SDL_PushGPUComputeUniformData(cmd, 0, large_data, 16);
    CHECK_INT(CountDispatches(pass, buffer), 2);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[0], large_data, 16) == 0);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

static SDL_realloc_func original_realloc;

static void *SDLCALL FailingRealloc(void *mem, size_t size)
{
    return NULL;
}

/* While this is on, no list of the driver can get longer */
static void FailReallocations(bool fail)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &free_func);
    if (fail) {
        original_realloc = realloc_func;
    }
    SDL_SetMemoryFunctions(malloc_func, calloc_func, fail ? FailingRealloc : original_realloc, free_func);
}

/* A command buffer has lists of what it uses. This is more than a new one has room for. */
#define NUM_USED 6

static void UseBufferAndTexture(SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *buffer, SDL_GPUTexture *texture)
{
    SDL_GPUBufferBinding binding;
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *pass;

    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    SDL_zero(binding);
    binding.buffer = buffer;
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_EndGPURenderPass(pass);
}

/* Lets the command buffer use all of them, without memory to remember that */
static void UseResources(SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *const *buffers, SDL_GPUTexture *const *textures)
{
    int i;

    FailReallocations(true);
    for (i = 0; i < NUM_USED; ++i) {
        UseBufferAndTexture(cmd, buffers[i], textures[i]);
    }
    FailReallocations(false);
}

static void SubmitEmptyCommandBuffer(SDL_GPUDevice *device)
{
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    CHECK(SDL_WaitForGPUIdle(device));
}

/* The number of Metal buffers and textures that exist */
static int CountResources(void)
{
    FakeMetal_CountObjects(); /* this releases the last render pass, which has a reference to its textures */
    return FakeObjC_CountObjects("FakeMetalBuffer") + FakeObjC_CountObjects("FakeMetalTexture");
}

/* What was released must exist until the command buffer that uses it is done */
static void released_resources_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    int i, cancel;

    for (cancel = 0; cancel < 2; ++cancel) {
        SDL_GPUBuffer *buffers[NUM_USED];
        SDL_GPUTexture *textures[NUM_USED];
        SDL_GPUCommandBuffer *cmd;

        for (i = 0; i < NUM_USED; ++i) {
            buffers[i] = CreateBuffer(device, 16);
            REQUIRE(buffers[i] != NULL);
            textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
        }
        cmd = SDL_AcquireGPUCommandBuffer(device);
        UseResources(cmd, buffers, textures);
        for (i = 0; i < NUM_USED; ++i) {
            SDL_ReleaseGPUBuffer(device, buffers[i]);
            SDL_ReleaseGPUTexture(device, textures[i]);
        }

        SubmitEmptyCommandBuffer(device);
        CHECK_INT(CountResources(), num_resources + 2 * NUM_USED);

        if (cancel) {
            CHECK(SDL_CancelGPUCommandBuffer(cmd));
        } else {
            CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        }
        SubmitEmptyCommandBuffer(device);
        CHECK_INT(CountResources(), num_resources);
    }
    DestroyDevice(device);
}

/* The application can't see a failure of the release functions, so they have to work without memory */
static void release_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const int num_resources = CountResources();
    int round, i;

    for (round = 0; round < 3; ++round) {
        SDL_GPUBuffer *buffers[NUM_USED];
        SDL_GPUTexture *textures[NUM_USED];
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);

        /* A third of them is still in use */
        for (i = 0; i < NUM_USED; ++i) {
            buffers[i] = CreateBuffer(device, 16);
            REQUIRE(buffers[i] != NULL);
            textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
            if (i % 3 == round) {
                UseBufferAndTexture(cmd, buffers[i], textures[i]);
            }
        }

        FailReallocations(true);
        for (i = 0; i < NUM_USED; ++i) {
            SDL_ReleaseGPUBuffer(device, buffers[i]);
            SDL_ReleaseGPUTexture(device, textures[i]);
        }
        FailReallocations(false);
        CHECK_INT(CountResources(), num_resources + 2 * NUM_USED);

        SubmitEmptyCommandBuffer(device);
        CHECK_INT(CountResources(), num_resources + 2 * (NUM_USED / 3));

        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        SubmitEmptyCommandBuffer(device);
        CHECK_INT(CountResources(), num_resources);
    }
    DestroyDevice(device);
}

/* Cycling must not hand out what a command buffer still uses */
static void cycled_resources_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffers[NUM_USED];
    SDL_GPUTexture *textures[NUM_USED];
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 16);
    SDL_GPUCommandBuffer *cmd;
    const MetalBufferContainer *buffer;
    const MetalTextureContainer *texture;
    const MetalBuffer *active_buffer;
    const MetalTexture *active_texture;
    int i;

    REQUIRE(transfer_buffer != NULL);
    for (i = 0; i < NUM_USED; ++i) {
        buffers[i] = CreateBuffer(device, 16);
        REQUIRE(buffers[i] != NULL);
        textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
    }
    buffer = (const MetalBufferContainer *)buffers[NUM_USED - 1];
    texture = (const MetalTextureContainer *)textures[NUM_USED - 1];
    active_buffer = buffer->activeBuffer;
    active_texture = texture->activeTexture;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    UseResources(cmd, buffers, textures);

    UploadBuffer(device, transfer_buffer, buffers[NUM_USED - 1], 16, true);
    ClearTexture(device, textures[NUM_USED - 1], true);
    CHECK(buffer->activeBuffer != active_buffer);
    CHECK(texture->activeTexture != active_texture);
    CHECK_INT(buffer->bufferCount, 2);
    CHECK_INT(texture->textureCount, 2);

    /* They can all be used again when the command buffers are done */
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    for (i = 0; i < 2; ++i) {
        UploadBuffer(device, transfer_buffer, buffers[NUM_USED - 1], 16, true);
        ClearTexture(device, textures[NUM_USED - 1], true);
    }
    CHECK_INT(buffer->bufferCount, 2);
    CHECK_INT(texture->textureCount, 2);

    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUBuffer(device, buffers[i]);
        SDL_ReleaseGPUTexture(device, textures[i]);
    }
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    DestroyDevice(device);
}

/* The command buffer has to give its uniform buffers back, so it can't take one that it can't remember */
static void uniform_buffer_without_memory(void)
{
    static const Uint32 data = 0x11111111;
    SDL_GPUDevice *device = CreateDevice();
    const MetalRenderer *renderer = (const MetalRenderer *)device->driverData;
    const Uint32 num_available = renderer->uniformBufferPoolCount;
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, 1);
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffer;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePass *pass;

    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_INDIRECT;
    info.size = 64;
    buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffer != NULL);
    pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);

    FailReallocations(true);
    SDL_ClearError();
    SDL_BindGPUComputePipeline(pass, pipeline);
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(CountDispatches(pass, buffer), 0);
    SDL_ClearError();
    SDL_PushGPUComputeUniformData(cmd, 0, &data, sizeof(data));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(CountDispatches(pass, buffer), 0);
    FailReallocations(false);
    CHECK_INT(renderer->uniformBufferPoolCount, num_available);

    SDL_PushGPUComputeUniformData(cmd, 0, &data, sizeof(data));
    CHECK_INT(CountDispatches(pass, buffer), 2);
    CHECK(SDL_memcmp(fake_metal.compute_buffers[0], &data, sizeof(data)) == 0);
    CHECK_INT(renderer->uniformBufferPoolCount, num_available - 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(renderer->uniformBufferPoolCount, num_available);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

static bool HasDrawable(SDL_Window *window)
{
    @autoreleasepool {
        return METAL_INTERNAL_FetchWindowData(window)->drawable != nil;
    }
}

/* A command buffer can present to more than one window, but it has to remember them */
static void second_window_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *windows[2];
    int wait, i;

    windows[0] = CreateClaimedWindow(device);
    windows[1] = CreateClaimedWindow(device);
    for (wait = 0; wait < 2; ++wait) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUTexture *texture = NULL;
        Uint32 width = 1, height = 1;
        bool result;

        CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, windows[0], &texture, NULL, NULL));
        CHECK(texture != NULL);

        SDL_ClearError();
        FailReallocations(true);
        if (wait) {
            result = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, windows[1], &texture, &width, &height);
        } else {
            result = SDL_AcquireGPUSwapchainTexture(cmd, windows[1], &texture, &width, &height);
        }
        FailReallocations(false);
        CHECK(!result);
        CHECK(*SDL_GetError() != '\0');
        CHECK(texture == NULL);
        CHECK_INT(width, 0);
        CHECK_INT(height, 0);
        CHECK(HasDrawable(windows[0]));
        CHECK(!HasDrawable(windows[1])); /* the system has only a few, and this one would never be presented */
        CHECK(SDL_SubmitGPUCommandBuffer(cmd));
        CHECK(!HasDrawable(windows[0]));
        CHECK(SDL_WaitForGPUIdle(device));

        /* Only at the end, because the command buffer keeps the memory for the second window */
        if (wait) {
            cmd = SDL_AcquireGPUCommandBuffer(device);
            for (i = 0; i < 2; ++i) {
                CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, windows[i], &texture, &width, &height));
                CHECK(texture != NULL);
                CHECK_INT(width, 64);
                CHECK_INT(height, 48);
            }
            CHECK(HasDrawable(windows[0]) && HasDrawable(windows[1]));
            CHECK(SDL_SubmitGPUCommandBuffer(cmd));
            CHECK(!HasDrawable(windows[0]) && !HasDrawable(windows[1]));
        }
    }
    DestroyDevice(device);
    SDL_DestroyWindow(windows[0]);
    SDL_DestroyWindow(windows[1]);
    SDL_Quit();
}

/* A pass without timestamps is better than a crash */
static void timestamps_without_memory(void)
{
    SDL_GPUDevice *device;
    const MetalRenderer *renderer;
    SDL_GPUBufferCreateInfo info;
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPUCopyPassInfo copy_pass_info;
    SDL_GPUCommandBuffer *cmd;
    Uint32 num_available;
    int i;

    fake_metal.has_timestamps = YES;
    device = CreateDevice();
    renderer = (const MetalRenderer *)device->driverData;
    num_available = renderer->availableCounterSampleIndicesCount;
    CHECK(num_available > 1);
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_QUERY;
    info.size = 16;
    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = SDL_CreateGPUBuffer(device, &info);
    timestamp_info.pass_end_timestamp_offset = 8;
    REQUIRE(timestamp_info.timestamp_buffer != NULL);
    SDL_zero(copy_pass_info);
    copy_pass_info.timestamp_info = &timestamp_info;

    cmd = SDL_AcquireGPUCommandBuffer(device);
    for (i = 0; i < 2; ++i) {
        const bool fail = (i == 0);
        SDL_GPUCopyPass *pass;

        FailReallocations(fail);
        pass = SDL_BeginGPUCopyPass2(cmd, &copy_pass_info);
        FailReallocations(false);
        CHECK(pass != NULL);
        CHECK((((const MetalCommandBuffer *)cmd)->timestampBuffer == NULL) == fail);
        CHECK_INT(renderer->availableCounterSampleIndicesCount, fail ? num_available : num_available - 1);
        SDL_EndGPUCopyPass(pass);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(renderer->availableCounterSampleIndicesCount, num_available);

    SDL_ReleaseGPUBuffer(device, timestamp_info.timestamp_buffer);
    DestroyDevice(device);
}

/* The same as if the device had no memory for another one: What is still in use has to do */
static void cycling_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *buffer = CreateBuffer(device, 16);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 16);
    const MetalBufferContainer *buffer_container = (const MetalBufferContainer *)buffer;
    const MetalTextureContainer *texture_container = (const MetalTextureContainer *)texture;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    int i;

    REQUIRE(buffer != NULL && transfer_buffer != NULL);
    for (i = 0; i < 3; ++i) {
        const MetalBuffer *active_buffer = buffer_container->activeBuffer;
        const MetalTexture *active_texture = texture_container->activeTexture;
        const bool fail = (i == 1);
        SDL_GPUTransferBufferLocation location;
        SDL_GPUBufferRegion region;
        SDL_GPUColorTargetInfo target;
        SDL_GPUCopyPass *copy_pass;
        SDL_GPURenderPass *render_pass;

        printf("round %d\n", i);
        FailReallocations(fail);
        SDL_ClearError();
        SDL_zero(location);
        location.transfer_buffer = transfer_buffer;
        SDL_zero(region);
        region.buffer = buffer;
        region.size = 16;
        copy_pass = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(copy_pass, &location, &region, true);
        SDL_EndGPUCopyPass(copy_pass);
        CHECK((*SDL_GetError() != '\0') == fail);
        SDL_ClearError();
        SDL_zero(target);
        target.texture = texture;
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        target.cycle = true;
        render_pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
        SDL_EndGPURenderPass(render_pass);
        CHECK((*SDL_GetError() != '\0') == fail);
        FailReallocations(false);

        /* Nothing is in use in the first round, and there is memory in the last one */
        CHECK((buffer_container->activeBuffer != active_buffer) == (i == 2));
        CHECK((texture_container->activeTexture != active_texture) == (i == 2));
        CHECK_INT(buffer_container->bufferCount, i == 2 ? 2 : 1);
        CHECK_INT(texture_container->textureCount, i == 2 ? 2 : 1);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    DestroyDevice(device);
}

/* A window that couldn't be claimed can be claimed later */
static void claimed_window_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *windows[4];
    int num_failed = 0;
    int i;

    for (i = 0; i < SDL_arraysize(windows); ++i) {
        windows[i] = CreateClaimedWindow(device);
        SDL_ReleaseWindowFromGPUDevice(device, windows[i]);
    }

    for (i = 0; i < SDL_arraysize(windows); ++i) {
        bool result;

        CHECK_INT(num_views, i);
        SDL_ClearError();
        FailReallocations(true);
        result = SDL_ClaimWindowForGPUDevice(device, windows[i]);
        FailReallocations(false);
        if (!result) {
            ++num_failed;
            CHECK(*SDL_GetError() != '\0');
            CHECK_INT(num_views, i);
            CHECK(SDL_GetGPUSwapchainTextureFormat(device, windows[i]) == SDL_GPU_TEXTUREFORMAT_INVALID);
            CHECK(SDL_ClaimWindowForGPUDevice(device, windows[i]));
        }
        PresentFrame(device, windows[i]);
    }
    CHECK(num_failed > 0);
    CHECK_INT(num_views, SDL_arraysize(windows));

    DestroyDevice(device);
    CHECK_INT(num_views, 0);
    for (i = 0; i < SDL_arraysize(windows); ++i) {
        SDL_DestroyWindow(windows[i]);
    }
    SDL_Quit();
}

static SDL_calloc_func original_calloc;
static int num_good_callocs;

static void *SDLCALL FailingCalloc(size_t nmemb, size_t size)
{
    return --num_good_callocs < 0 ? NULL : original_calloc(nmemb, size);
}

static int calloc_index;
static int failing_calloc;

static void *SDLCALL OneFailingCalloc(size_t nmemb, size_t size)
{
    return calloc_index++ == failing_calloc ? NULL : original_calloc(nmemb, size);
}

/* SDL_AcquireGPUCommandBuffer() returns NULL on failure, and only then */
static void command_buffers_without_memory(void)
{
    int fail_at; /* the allocation that fails, or -1 for the reallocation */

    for (fail_at = -1; fail_at < 10; ++fail_at) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUCommandBuffer *cmds[16];
        SDL_malloc_func malloc_func;
        SDL_realloc_func realloc_func;
        SDL_free_func free_func;
        int num_cmds, i;

        printf("failure %d\n", fail_at);
        SDL_ClearError();
        SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
        if (fail_at < 0) {
            FailReallocations(true);
        } else {
            num_good_callocs = fail_at;
            SDL_SetMemoryFunctions(malloc_func, FailingCalloc, realloc_func, free_func);
        }
        for (num_cmds = 0; num_cmds < SDL_arraysize(cmds) - 1; ++num_cmds) {
            cmds[num_cmds] = SDL_AcquireGPUCommandBuffer(device);
            if (!cmds[num_cmds]) {
                break;
            }
        }
        SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func);
        CHECK(num_cmds > 0 && num_cmds < SDL_arraysize(cmds) - 1);
        CHECK(*SDL_GetError() != '\0');

        cmds[num_cmds] = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmds[num_cmds] != NULL);
        for (i = 0; i <= num_cmds; ++i) {
            CHECK(SDL_SubmitGPUCommandBuffer(cmds[i]));
        }
        DestroyDevice(device);
    }
}

/* How often there was no memory for a command buffer makes no difference when there is some again */
static void command_buffers_after_failures(void)
{
    const int num_failures[] = { 0, 1, 8 };
    int num_callocs[SDL_arraysize(num_failures)];
    int round, i;

    for (round = 0; round < SDL_arraysize(num_failures); ++round) {
        SDL_GPUDevice *device = CreateDevice();
        const MetalRenderer *renderer = (const MetalRenderer *)device->driverData;
        SDL_GPUCommandBuffer *cmds[16];
        SDL_malloc_func malloc_func;
        SDL_realloc_func realloc_func;
        SDL_free_func free_func;
        int num_cmds = 0;

        /* Use the ones that every device has */
        while (renderer->availableCommandBufferCount > 0) {
            REQUIRE(num_cmds < SDL_arraysize(cmds) - 1);
            cmds[num_cmds++] = SDL_AcquireGPUCommandBuffer(device);
        }

        SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
        SDL_SetMemoryFunctions(malloc_func, OneFailingCalloc, realloc_func, free_func);
        for (i = 0; i < num_failures[round]; ++i) {
            calloc_index = failing_calloc = 0;
            CHECK(SDL_AcquireGPUCommandBuffer(device) == NULL);
        }
        calloc_index = 0;
        failing_calloc = -1;
        cmds[num_cmds] = SDL_AcquireGPUCommandBuffer(device);
        num_callocs[round] = calloc_index;
        SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func);

        REQUIRE(cmds[num_cmds] != NULL);
        CHECK(num_callocs[round] > 0);
        CHECK_INT(num_callocs[round], num_callocs[0]);
        for (i = 0; i <= num_cmds; ++i) {
            CHECK(SDL_SubmitGPUCommandBuffer(cmds[i]));
        }
        DestroyDevice(device);
    }
}

/* A device has to work if there was a failure while it was created. Otherwise there is no device. */
static void device_without_memory(void)
{
    SDL_malloc_func malloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    int num_callocs, num_missing = 0;
    int fail_at; /* the allocation that fails, or -1 for the reallocations */

    DestroyDevice(CreateDevice()); /* some things are only allocated once */

    SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
    failing_calloc = -1;
    calloc_index = 0;
    SDL_SetMemoryFunctions(malloc_func, OneFailingCalloc, realloc_func, free_func);
    DestroyDevice(CreateDevice());
    num_callocs = calloc_index;
    SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func);
    REQUIRE(num_callocs > 10);

    /* The last allocation is the SDL_GPUDevice. The command buffers and the list for them come right before it. */
    for (fail_at = -1; fail_at < num_callocs - 1; fail_at = (fail_at < 0) ? num_callocs - 10 : fail_at + 1) {
        SDL_GPUDevice *device;

        printf("failure %d of %d\n", fail_at, num_callocs);
        SDL_ClearError();
        if (fail_at < 0) {
            FailReallocations(true);
        } else {
            failing_calloc = fail_at;
            calloc_index = 0;
            SDL_SetMemoryFunctions(malloc_func, OneFailingCalloc, realloc_func, free_func);
        }
        device = MetalDriver.CreateDevice(false, false, 0);
        SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func);
        CHECK(*SDL_GetError() != '\0');

        if (device) {
            SDL_GPUCommandBuffer *cmd;

            device->backend = MetalDriver.name;
            cmd = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(cmd != NULL);
            CHECK(SDL_SubmitGPUCommandBuffer(cmd));
            DestroyDevice(device);
        } else {
            ++num_missing;
            CHECK_INT(FakeMetal_CountObjects(), 0);
        }
    }
    CHECK(num_missing > 0);
}

/* What a finished command buffer gives back may not fit into the lists of the device */
static void finished_commands_without_memory(void)
{
    static const Uint32 data = 0x11111111;
    SDL_GPUDevice *device = CreateDevice();
    const MetalRenderer *renderer = (const MetalRenderer *)device->driverData;
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, MAX_UNIFORM_BUFFERS_PER_STAGE);
    SDL_GPUCommandBuffer *cmds[12];
    SDL_GPUFence *fences[SDL_arraysize(cmds)];
    int round, i;

    for (round = 0; round < 2; ++round) {
        const bool fail = (round == 0);

        printf("round %d\n", round);
        for (i = 0; i < SDL_arraysize(cmds); ++i) {
            const int num_dispatches = fake_metal.num_dispatches;
            SDL_GPUComputePass *pass;

            cmds[i] = SDL_AcquireGPUCommandBuffer(device);
            pass = SDL_BeginGPUComputePass(cmds[i], NULL, 0, NULL, 0);
            SDL_BindGPUComputePipeline(pass, pipeline);
            SDL_PushGPUComputeUniformData(cmds[i], 0, &data, sizeof(data));
            SDL_DispatchGPUCompute(pass, 1, 1, 1);
            CHECK_INT(fake_metal.num_dispatches, num_dispatches + 1);
            SDL_EndGPUComputePass(pass);
        }
        CHECK_INT(renderer->uniformBufferPoolCount, 0);

        FailReallocations(fail);
        for (i = 0; i < SDL_arraysize(cmds); ++i) {
            fences[i] = SDL_SubmitGPUCommandBufferAndAcquireFence(cmds[i]);
            REQUIRE(fences[i] != NULL);
        }
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(renderer->submittedCommandBufferCount, 0);
        CHECK(renderer->uniformBufferPoolCount > 0);
        for (i = 0; i < SDL_arraysize(cmds); ++i) {
            CHECK(SDL_QueryGPUFence(device, fences[i]));
            SDL_ReleaseGPUFence(device, fences[i]);
        }
        CHECK(renderer->availableFenceCount > 0);
        FailReallocations(false);
    }

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* If there is no memory for a fence, nothing is submitted, and the command buffer gives back what it used */
static void submission_without_memory(void)
{
    SDL_GPUDevice *device = CreateDevice();
    const MetalRenderer *renderer = (const MetalRenderer *)device->driverData;
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUFence *fence;
    int num_resources;
    int i;

    PresentFrame(device, window);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_AcquireGPUCommandBuffer(device));
    REQUIRE(fence != NULL);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(renderer->availableFenceCount, 0);
    num_resources = CountResources();

    for (i = 0; i < 4; ++i) {
        SDL_GPUBuffer *buffer = CreateBuffer(device, 16);
        SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 16, 16);
        SDL_GPUTexture *swapchain_texture = NULL;
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_malloc_func malloc_func;
        SDL_realloc_func realloc_func;
        SDL_free_func free_func;

        UseBufferAndTexture(cmd, buffer, texture);
        SDL_ReleaseGPUBuffer(device, buffer);
        SDL_ReleaseGPUTexture(device, texture);
        CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &swapchain_texture, NULL, NULL));

        SDL_ClearError();
        SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &free_func);
        num_good_callocs = 0;
        SDL_SetMemoryFunctions(malloc_func, FailingCalloc, realloc_func, free_func);
        if (i % 2 == 0) {
            CHECK(!SDL_SubmitGPUCommandBuffer(cmd));
        } else {
            CHECK(SDL_SubmitGPUCommandBufferAndAcquireFence(cmd) == NULL);
        }
        SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, free_func);
        CHECK(*SDL_GetError() != '\0');
        CHECK_INT(renderer->availableCommandBufferCount, renderer->availableCommandBufferCapacity);
        CHECK_INT(FakeObjC_CountObjects("FakeMetalDrawable"), 0);
    }

    PresentFrame(device, window);
    SubmitEmptyCommandBuffer(device);
    CHECK_INT(CountResources(), num_resources);

    SDL_ReleaseGPUFence(device, fence);
    DestroyDevice(device);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void low_latency_presented_handler_pacing(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN, true);
    device = MetalDriver.CreateDevice(false, false, props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    device->backend = MetalDriver.name;
    device->debug_mode = true;

    window = CreateClaimedWindow(device);

    /* Present frame 0: presented handler has not fired yet */
    PresentFrame(device, window);

    /* Non-blocking swapchain wait and acquire must reflect pending presentation */
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, NULL, NULL));
    CHECK(tex == NULL);
    CHECK(SDL_CancelGPUCommandBuffer(cmd));

    /* Once the drawable is presented, WaitForGPUSwapchain and Acquire unblock immediately */
    FakeMetal_CompletePresentedHandlers();
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, NULL, NULL));
    REQUIRE(tex != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    FakeMetal_CompletePresentedHandlers();
    SDL_ReleaseWindowFromGPUDevice(device, window);
    DestroyDevice(device);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void display_link_frame_pacing(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_METAL_USE_DISPLAY_LINK_BOOLEAN, true);
    device = MetalDriver.CreateDevice(false, false, props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    device->backend = MetalDriver.name;
    device->debug_mode = true;

    window = CreateClaimedWindow(device);
    CHECK_INT(FakeMetal_CountDisplayLinks(), 1);
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 1));

    /* Before a CVDisplayLink tick, non-blocking wait times out and acquire skips */
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, NULL, NULL));
    CHECK(tex == NULL);
    CHECK(SDL_CancelGPUCommandBuffer(cmd));

    /* After a display link tick, WaitForSwapchain + Acquire succeed without double-waiting */
    FakeMetal_TickDisplayLink();
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, NULL, NULL));
    REQUIRE(tex != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));

    /* Even after the GPU finishes and another display link tick arrives, allowedFramesInFlight=1 holds until previous drawable presents */
    FakeMetal_TickDisplayLink();
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    FakeMetal_CompletePresentedHandlers();
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));

    /* IMMEDIATE mode bypasses CVDisplayLink pacing and must not attach addPresentedHandler: */
    REQUIRE(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    PresentFrame(device, window);
    CHECK_INT(FakeMetal_CountPendingPresentedHandlers(), 0);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));

    /* Switching back to VSYNC resets stale displayLinkWaited/Signaled, and a stopped
     * CVDisplayLink must not hang infinite WaitForGPUSwapchain(). */
    REQUIRE(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    FakeMetal_StopActiveDisplayLink();
    CHECK(SDL_WaitForGPUSwapchain(device, window));

    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK_INT(FakeMetal_CountDisplayLinks(), 0);
    DestroyDevice(device);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Transient textures use MTLStorageModeMemoryless on Apple Silicon (MTLGPUFamilyApple1)
 * and safely stay MTLStorageModePrivate on non-Apple (Intel/AMD) Macs (#16203). */
static void transient_texture_memoryless_storage_mode(void)
{
    SDL_GPUDevice *device;
    SDL_PropertiesID props;
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *normal_tex;
    SDL_GPUTexture *transient_color;
    SDL_GPUTexture *transient_depth;

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_TRANSIENT_BOOLEAN, true));

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 64;
    info.height = 64;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;

    /* Non-Apple Mac GPU: transient textures must remain MTLStorageModePrivate */
    fake_metal.apple_gpu_family = NO;
    device = CreateDevice();
    info.props = props;
    transient_color = SDL_CreateGPUTexture(device, &info);
    REQUIRE(transient_color != NULL);
    CHECK_INT((int)fake_metal.last_texture_storage_mode, (int)MTLStorageModePrivate);
    SDL_ReleaseGPUTexture(device, transient_color);
    DestroyDevice(device);

    /* Apple Silicon GPU (MTLGPUFamilyApple1): transient attachments use MTLStorageModeMemoryless */
    fake_metal.apple_gpu_family = YES;
    device = CreateDevice();

    info.props = 0;
    normal_tex = SDL_CreateGPUTexture(device, &info);
    REQUIRE(normal_tex != NULL);
    CHECK_INT((int)fake_metal.last_texture_storage_mode, (int)MTLStorageModePrivate);

    info.props = props;
    transient_color = SDL_CreateGPUTexture(device, &info);
    REQUIRE(transient_color != NULL);
    CHECK_INT((int)fake_metal.last_texture_storage_mode, (int)MTLStorageModeMemoryless);

    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    transient_depth = SDL_CreateGPUTexture(device, &info);
    REQUIRE(transient_depth != NULL);
    CHECK_INT((int)fake_metal.last_texture_storage_mode, (int)MTLStorageModeMemoryless);

    SDL_ReleaseGPUTexture(device, transient_depth);
    SDL_ReleaseGPUTexture(device, transient_color);
    SDL_ReleaseGPUTexture(device, normal_tex);
    SDL_DestroyProperties(props);
    fake_metal.apple_gpu_family = NO;
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "constant_vertex_pitch", constant_vertex_pitch },
    { "failed_buffer", failed_buffer },
    { "failed_buffer_cycle", failed_buffer_cycle },
    { "failed_texture_cycle", failed_texture_cycle },
    { "large_uniform_data", large_uniform_data },
    { "submission_during_idle_wait", submission_during_idle_wait },
    { "stencil_level_and_layer", stencil_level_and_layer },
    { "download_pitch", download_pitch },
    { "download_compressed_slices", download_compressed_slices },
    { "window_claimed_twice", window_claimed_twice },
    { "cube_array_formats", cube_array_formats },
    { "buffer_name_after_cycle", buffer_name_after_cycle },
    { "released_device", released_device },
    { "missing_uniform_buffers", missing_uniform_buffers },
    { "no_uniform_buffer_for_data", no_uniform_buffer_for_data },
    { "released_resources_without_memory", released_resources_without_memory },
    { "release_without_memory", release_without_memory },
    { "cycled_resources_without_memory", cycled_resources_without_memory },
    { "uniform_buffer_without_memory", uniform_buffer_without_memory },
    { "second_window_without_memory", second_window_without_memory },
    { "timestamps_without_memory", timestamps_without_memory },
    { "cycling_without_memory", cycling_without_memory },
    { "claimed_window_without_memory", claimed_window_without_memory },
    { "command_buffers_without_memory", command_buffers_without_memory },
    { "finished_commands_without_memory", finished_commands_without_memory },
    { "submission_without_memory", submission_without_memory },
    { "device_without_memory", device_without_memory },
    { "command_buffers_after_failures", command_buffers_after_failures },
    { "low_latency_presented_handler_pacing", low_latency_presented_handler_pacing },
    { "display_link_frame_pacing", display_link_frame_pacing },
    { "transient_texture_memoryless_storage_mode", transient_texture_memoryless_storage_mode },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
