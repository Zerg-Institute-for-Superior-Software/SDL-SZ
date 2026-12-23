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

static const RegressionCase cases[] = {
    { "failed_buffer", failed_buffer },
    { "failed_buffer_cycle", failed_buffer_cycle },
    { "failed_texture_cycle", failed_texture_cycle },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
