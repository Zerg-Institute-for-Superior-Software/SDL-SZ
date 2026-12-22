/*
  Runs the D3D12 GPU driver on WARP, the software adapter that is part of Windows,
  so the tests don't depend on the GPU of the machine. The driver's source is included
  here, which allows a test to look at the calls that it makes.
*/
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include "video/directx/SDL_d3d12.h"

#include <d3dcompiler.h>

static HRESULT FindWarpAdapter(IDXGIFactory6 *factory, UINT index, REFIID riid, void **adapter)
{
    return (index == 0) ? IDXGIFactory6_EnumWarpAdapter(factory, riid, adapter) : DXGI_ERROR_NOT_FOUND;
}

#undef IDXGIFactory6_EnumAdapterByGpuPreference
#define IDXGIFactory6_EnumAdapterByGpuPreference(factory, index, preference, riid, adapter) \
    FindWarpAdapter(factory, index, riid, adapter)

/* Returned by the next reset of a command allocator that fails */
static HRESULT allocator_reset_error = S_OK;

static HRESULT ResetCommandAllocator(ID3D12CommandAllocator *allocator)
{
    return FAILED(allocator_reset_error) ? allocator_reset_error : ID3D12CommandAllocator_Reset(allocator);
}

#undef ID3D12CommandAllocator_Reset
#define ID3D12CommandAllocator_Reset(allocator) ResetCommandAllocator(allocator)

#include "gpu/d3d12/SDL_gpu_d3d12.c"

#include "regression.h"

typedef struct ShaderResources
{
    Uint32 samplers;
    Uint32 read_textures;
    Uint32 read_buffers;
    Uint32 write_textures;
    Uint32 write_buffers;
    Uint32 uniform_buffers;
} ShaderResources;

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12");
    if (!device) {
        SKIP(SDL_GetError());
    }
    return device;
}

static void DestroyDevice(SDL_GPUDevice *device)
{
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static ID3DBlob *CompileShader(const char *source, const char *profile)
{
    static pD3DCompile compile;
    ID3DBlob *code = NULL;
    ID3DBlob *messages = NULL;
    HRESULT result;

    if (!compile) {
        HMODULE compiler = LoadLibrary(TEXT("d3dcompiler_47.dll"));
        if (compiler) {
            compile = (pD3DCompile)(void *)GetProcAddress(compiler, "D3DCompile");
        }
        if (!compile) {
            SKIP("there is no HLSL compiler");
        }
    }
    result = compile(source, SDL_strlen(source), NULL, NULL, NULL, "main", profile, 0, 0, &code, &messages);
    if (messages) {
        printf("%s\n", (const char *)ID3D10Blob_GetBufferPointer(messages));
        ID3D10Blob_Release(messages);
    }
    REQUIRE(SUCCEEDED(result));
    return code;
}

static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const char *source, ShaderResources resources)
{
    ID3DBlob *code = CompileShader(source, (stage == SDL_GPU_SHADERSTAGE_VERTEX) ? "vs_5_1" : "ps_5_1");
    SDL_GPUShaderCreateInfo2 info;
    SDL_GPUShader *shader;

    SDL_zero(info);
    info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(code);
    info.code_size = ID3D10Blob_GetBufferSize(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.stage = stage;
    info.num_samplers = resources.samplers;
    info.num_readonly_storage_textures = resources.read_textures;
    info.num_readonly_storage_buffers = resources.read_buffers;
    info.num_readwrite_storage_textures = resources.write_textures;
    info.num_readwrite_storage_buffers = resources.write_buffers;
    info.num_uniform_buffers = resources.uniform_buffers;
    shader = SDL_CreateGPUShader2(device, &info);
    REQUIRE(shader != NULL);
    ID3D10Blob_Release(code);
    return shader;
}

/* Returns NULL if the driver can't create the pipeline. */
static SDL_GPUGraphicsPipeline *CreatePipeline(SDL_GPUDevice *device, const char *vertex_source, ShaderResources vertex_resources, const char *fragment_source, ShaderResources fragment_resources)
{
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    SDL_zero(info);
    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, vertex_resources);
    info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, fragment_resources);
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    return pipeline;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage, Uint32 size, Uint32 layers_or_depth, Uint32 levels)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = type;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = usage;
    info.width = size;
    info.height = size;
    info.layer_count_or_depth = layers_or_depth;
    info.num_levels = levels;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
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

static SDL_GPUTransferBuffer *CreateFilledTransferBuffer(SDL_GPUDevice *device, const void *data, Uint32 size)
{
    SDL_GPUTransferBuffer *buffer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size);
    void *mapped = SDL_MapGPUTransferBuffer(device, buffer, false);

    REQUIRE(mapped != NULL);
    SDL_memcpy(mapped, data, size);
    SDL_UnmapGPUTransferBuffer(device, buffer);
    return buffer;
}

static void UploadToBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, const void *data, Uint32 size)
{
    SDL_GPUTransferBuffer *transfer = CreateFilledTransferBuffer(device, data, size);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation source;
    SDL_GPUBufferRegion region;

    source.transfer_buffer = transfer;
    source.offset = 0;
    region.buffer = buffer;
    region.offset = 0;
    region.size = size;
    SDL_UploadToGPUBuffer(pass, &source, &region, false);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

/* Returns the first value in a buffer. */
static Uint32 ReadBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(Uint32));
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation destination;
    SDL_GPUBufferRegion region;
    const Uint32 *mapped;
    Uint32 value;

    region.buffer = buffer;
    region.offset = 0;
    region.size = sizeof(Uint32);
    destination.transfer_buffer = transfer;
    destination.offset = 0;
    SDL_DownloadFromGPUBuffer(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));

    mapped = (const Uint32 *)SDL_MapGPUTransferBuffer(device, transfer, false);
    REQUIRE(mapped != NULL);
    value = *mapped;
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    return value;
}

/* Selects a slice of a 3D texture or a layer of another one. */
static void SetTextureRegionSlice(SDL_GPUTextureRegion *region, Uint32 slice)
{
    if (((TextureCommonHeader *)region->texture)->info.type == SDL_GPU_TEXTURETYPE_3D) {
        region->z = slice;
    } else {
        region->layer = slice;
    }
}

/* Fills one slice of a mip level with a color that has red in the lowest byte. */
static void FillTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 slice, Uint32 size, Uint32 color)
{
    Uint32 *pixels = (Uint32 *)SDL_malloc(size * size * sizeof(Uint32));
    SDL_GPUTransferBuffer *transfer;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCopyPass *pass;
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion region;

    REQUIRE(pixels != NULL);
    SDL_memset4(pixels, color, size * size);
    transfer = CreateFilledTransferBuffer(device, pixels, size * size * sizeof(Uint32));
    SDL_free(pixels);

    SDL_zero(source);
    source.transfer_buffer = transfer;
    SDL_zero(region);
    region.texture = texture;
    region.mip_level = level;
    SetTextureRegionSlice(&region, slice);
    region.w = size;
    region.h = size;
    region.d = 1;
    commands = SDL_AcquireGPUCommandBuffer(device);
    pass = SDL_BeginGPUCopyPass(commands);
    SDL_UploadToGPUTexture(pass, &source, &region, false);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

/* Returns the first pixel in a slice of a mip level. */
static Uint32 ReadTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 slice)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(Uint32));
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo destination;
    SDL_GPUTextureRegion region;
    const Uint32 *mapped;
    Uint32 color;

    SDL_zero(region);
    region.texture = texture;
    region.mip_level = level;
    SetTextureRegionSlice(&region, slice);
    region.w = 1;
    region.h = 1;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));

    mapped = (const Uint32 *)SDL_MapGPUTransferBuffer(device, transfer, false);
    REQUIRE(mapped != NULL);
    color = *mapped;
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    return color;
}

/* The root signature is largest for a pipeline that uses every kind of resource in both of its shaders. */
static void pipeline_with_all_bindings(void)
{
    static const char vertex_source[] =
        "Texture2D<float4> image : register(t0, space0);\n"
        "SamplerState image_sampler : register(s0, space0);\n"
        "Texture2D<float4> read_texture : register(t1, space0);\n"
        "ByteAddressBuffer read_buffer : register(t2, space0);\n"
        "RWTexture2D<unorm float4> write_texture : register(u0, space0);\n"
        "RWByteAddressBuffer write_buffer : register(u1, space0);\n"
        "cbuffer Uniform0 : register(b0, space1) { uint uniform0; };\n"
        "cbuffer Uniform1 : register(b1, space1) { uint uniform1; };\n"
        "cbuffer Uniform2 : register(b2, space1) { uint uniform2; };\n"
        "cbuffer Uniform3 : register(b3, space1) { uint uniform3; };\n"
        "struct Output { nointerpolation uint sum : SUM; float4 position : SV_Position; };\n"
        "Output main(uint id : SV_VertexID)\n"
        "{\n"
        "    Output result;\n"
        "    result.position = float4((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0, 0.0, 1.0);\n"
        "    result.sum = (uint)round(image.SampleLevel(image_sampler, float2(0.5, 0.5), 0).r * 255.0) +\n"
        "                 (uint)round(read_texture.Load(int3(0, 0, 0)).r * 255.0) + read_buffer.Load(0) +\n"
        "                 uniform0 + uniform1 + uniform2 + uniform3;\n"
        "    write_texture[uint2(0, 0)] = float4(51.0 / 255.0, 0.0, 0.0, 0.0);\n"
        "    write_buffer.Store(0, 52);\n"
        "    return result;\n"
        "}\n";
    static const char fragment_source[] =
        "Texture2D<float4> image : register(t0, space2);\n"
        "SamplerState image_sampler : register(s0, space2);\n"
        "Texture2D<float4> read_texture : register(t1, space2);\n"
        "ByteAddressBuffer read_buffer : register(t2, space2);\n"
        "RWTexture2D<unorm float4> write_texture : register(u0, space2);\n"
        "RWByteAddressBuffer write_buffer : register(u1, space2);\n"
        "cbuffer Uniform0 : register(b0, space3) { uint uniform0; };\n"
        "cbuffer Uniform1 : register(b1, space3) { uint uniform1; };\n"
        "cbuffer Uniform2 : register(b2, space3) { uint uniform2; };\n"
        "cbuffer Uniform3 : register(b3, space3) { uint uniform3; };\n"
        "float4 main(nointerpolation uint vertex_sum : SUM) : SV_Target0\n"
        "{\n"
        "    uint sum = (uint)round(image.SampleLevel(image_sampler, float2(0.5, 0.5), 0).r * 255.0) +\n"
        "               (uint)round(read_texture.Load(int3(0, 0, 0)).r * 255.0) + read_buffer.Load(0) +\n"
        "               uniform0 + uniform1 + uniform2 + uniform3;\n"
        "    write_texture[uint2(0, 0)] = float4(53.0 / 255.0, 0.0, 0.0, 0.0);\n"
        "    write_buffer.Store(0, 54);\n"
        "    return float4(vertex_sum / 255.0, sum / 255.0, 0.0, 1.0);\n"
        "}\n";
    const ShaderResources resources = { 1, 1, 1, 1, 1, MAX_UNIFORM_BUFFERS_PER_STAGE };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, vertex_source, resources, fragment_source, resources);
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, 1, 1);
    SDL_GPUTexture *image[2];
    SDL_GPUTexture *read_texture[2];
    SDL_GPUBuffer *read_buffer[2];
    SDL_GPUTexture *write_texture[2];
    SDL_GPUBuffer *write_buffer[2];
    SDL_GPUStorageTextureReadWriteBinding write_texture_bindings[2];
    SDL_GPUStorageBufferReadWriteBinding write_buffer_bindings[2];
    SDL_GPUTextureSamplerBinding image_bindings[2];
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUSampler *sampler;
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo pass_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    Uint32 value;
    Uint32 i;

    REQUIRE(pipeline != NULL);

    SDL_zero(sampler_info);
    sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(sampler != NULL);

    /* Every resource adds a different bit to the sum, which shows whether all of them are bound to the right place. */
    for (i = 0; i < 2; ++i) {
        image[i] = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, 1);
        FillTexture(device, image[i], 0, 0, 1, 1);
        read_texture[i] = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ, 1, 1, 1);
        FillTexture(device, read_texture[i], 0, 0, 1, 2);
        read_buffer[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, sizeof(value));
        value = 4;
        UploadToBuffer(device, read_buffer[i], &value, sizeof(value));
        write_texture[i] = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE, 1, 1, 1);
        write_buffer[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, sizeof(value));
        image_bindings[i].texture = image[i];
        image_bindings[i].sampler = sampler;
        SDL_zero(write_texture_bindings[i]);
        write_texture_bindings[i].texture = write_texture[i];
        SDL_zero(write_buffer_bindings[i]);
        write_buffer_bindings[i].buffer = write_buffer[i];
    }

    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(pass_info);
    pass_info.color_target_infos = &target_info;
    pass_info.num_color_targets = 1;
    pass_info.readwrite_vertex_storage_texture_bindings = &write_texture_bindings[0];
    pass_info.num_readwrite_vertex_storage_texture_bindings = 1;
    pass_info.readwrite_vertex_storage_buffer_bindings = &write_buffer_bindings[0];
    pass_info.num_readwrite_vertex_storage_buffer_bindings = 1;
    pass_info.readwrite_fragment_storage_texture_bindings = &write_texture_bindings[1];
    pass_info.num_readwrite_fragment_storage_texture_bindings = 1;
    pass_info.readwrite_fragment_storage_buffer_bindings = &write_buffer_bindings[1];
    pass_info.num_readwrite_fragment_storage_buffer_bindings = 1;

    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    for (i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; ++i) {
        value = 8u << i;
        SDL_PushGPUVertexUniformData(commands, i, &value, sizeof(value));
        SDL_PushGPUFragmentUniformData(commands, i, &value, sizeof(value));
    }
    pass = SDL_BeginGPURenderPass2(commands, &pass_info);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexSamplers(pass, 0, &image_bindings[0], 1);
    SDL_BindGPUVertexStorageTextures(pass, 0, &read_texture[0], 1);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &read_buffer[0], 1);
    SDL_BindGPUFragmentSamplers(pass, 0, &image_bindings[1], 1);
    SDL_BindGPUFragmentStorageTextures(pass, 0, &read_texture[1], 1);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, &read_buffer[1], 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    value = ReadTexture(device, target, 0, 0);
    CHECK_INT(value & 0xFF, 127);
    CHECK_INT((value >> 8) & 0xFF, 127);
    CHECK_INT(ReadTexture(device, write_texture[0], 0, 0) & 0xFF, 51);
    CHECK_INT(ReadBuffer(device, write_buffer[0]), 52);
    CHECK_INT(ReadTexture(device, write_texture[1], 0, 0) & 0xFF, 53);
    CHECK_INT(ReadBuffer(device, write_buffer[1]), 54);

    for (i = 0; i < 2; ++i) {
        SDL_ReleaseGPUTexture(device, image[i]);
        SDL_ReleaseGPUTexture(device, read_texture[i]);
        SDL_ReleaseGPUBuffer(device, read_buffer[i]);
        SDL_ReleaseGPUTexture(device, write_texture[i]);
        SDL_ReleaseGPUBuffer(device, write_buffer[i]);
    }
    SDL_ReleaseGPUSampler(device, sampler);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    DestroyDevice(device);
}

static SDL_GPUFence *SubmitAndAcquireFence(SDL_GPUDevice *device)
{
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);

    REQUIRE(commands != NULL);
    return SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
}

static ID3D12Fence *CreateFence(D3D12Renderer *renderer)
{
    ID3D12Fence *fence = NULL;

    REQUIRE(SUCCEEDED(ID3D12Device_CreateFence(renderer->device, 0, D3D12_FENCE_FLAG_NONE, D3D_GUID(D3D_IID_ID3D12Fence), (void **)&fence)));
    return fence;
}

/* A program may release a fence that it no longer needs before the GPU has signaled it. */
static void fence_released_early(void)
{
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    ID3D12Fence *gate = CreateFence(renderer);
    ID3D12Fence *progress = CreateFence(renderer);
    SDL_GPUFence *first;
    SDL_GPUFence *second;
    Uint32 available;
    int i;

    /* The GPU runs the first command buffer when the gate is at 1 and the second one when it is at 2. */
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 1)));
    first = SubmitAndAcquireFence(device);
    REQUIRE(first != NULL);
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Signal(renderer->commandQueue, progress, 1)));
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 2)));

    CHECK(!SDL_QueryGPUFence(device, first));
    SDL_ReleaseGPUFence(device, first);
    second = SubmitAndAcquireFence(device);
    REQUIRE(second != NULL);
    CHECK(!SDL_QueryGPUFence(device, second));

    /* Wait until the GPU is done with the first command buffer. */
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 1)));
    REQUIRE(SUCCEEDED(ID3D12Fence_SetEventOnCompletion(progress, 1, NULL)));
    CHECK(!SDL_QueryGPUFence(device, second));

    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 2)));
    CHECK(SDL_WaitForGPUFences(device, true, &second, 1));
    CHECK(SDL_QueryGPUFence(device, second));
    SDL_ReleaseGPUFence(device, second);
    ID3D12Fence_Release(gate);
    ID3D12Fence_Release(progress);

    /* Every fence gets back to the pool exactly once, no matter when it is released. */
    CHECK(SDL_WaitForGPUIdle(device));
    available = renderer->availableFenceCount;
    for (i = 0; i < 4; ++i) {
        first = SubmitAndAcquireFence(device);
        REQUIRE(first != NULL);
        CHECK(SDL_WaitForGPUFences(device, true, &first, 1));
        CHECK_INT(renderer->availableFenceCount, available - 1);
        SDL_ReleaseGPUFence(device, first);
        CHECK_INT(renderer->availableFenceCount, available);

        first = SubmitAndAcquireFence(device);
        REQUIRE(first != NULL);
        SDL_ReleaseGPUFence(device, first);
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(renderer->availableFenceCount, available);

        CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(renderer->availableFenceCount, available);

        CHECK(SDL_CancelGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
        CHECK_INT(renderer->availableFenceCount, available);
    }

    DestroyDevice(device);
}

/* If a submission reports an error, then the caller doesn't get the fence and can't release it. */
static void fence_of_failed_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    ID3D12Fence *gate = CreateFence(renderer);
    Uint32 available;

    /* Make sure that there are enough fences, so that no new ones are needed below. */
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 1)));
    REQUIRE(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    REQUIRE(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 1)));
    REQUIRE(SDL_WaitForGPUIdle(device));
    available = renderer->availableFenceCount;

    /* The first command buffer can't be reset when it is done, which the second submission reports. */
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 2)));
    REQUIRE(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    REQUIRE(renderer->submittedCommandBufferCount == 1);
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 2)));
    REQUIRE(SUCCEEDED(ID3D12Fence_SetEventOnCompletion(renderer->submittedCommandBuffers[0]->inFlightFence->handle, D3D12_FENCE_SIGNAL_VALUE, NULL)));
    allocator_reset_error = E_FAIL;
    CHECK(SubmitAndAcquireFence(device) == NULL);
    allocator_reset_error = S_OK;

    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(renderer->availableFenceCount, available);
    ID3D12Fence_Release(gate);
    DestroyDevice(device);
}

/* The depth of these 3D textures is not a power of 2, and it gets down to 1 before the width does. */
#define VOLUME_SIZE         8
#define VOLUME_DEPTH        6
#define VOLUME_LEVELS       4

static Uint32 GetVolumeDepth(Uint32 level)
{
    return SDL_max(1u, (Uint32)VOLUME_DEPTH >> level);
}

/* Each mip level of a 3D texture has half as many slices as the one before. */
static void render_to_3d_texture_with_mips(void)
{
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, VOLUME_SIZE, VOLUME_DEPTH, VOLUME_LEVELS);
    SDL_GPUCommandBuffer *commands;
    SDL_GPUColorTargetInfo target_info;
    Uint32 level;
    Uint32 slice;

    /* An invalid view removes the device, and then nothing works anymore. */
    REQUIRE(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    for (level = 0; level < VOLUME_LEVELS; ++level) {
        for (slice = 0; slice < GetVolumeDepth(level); ++slice) {
            SDL_zero(target_info);
            target_info.texture = texture;
            target_info.mip_level = level;
            target_info.layer_or_depth_plane = slice;
            target_info.clear_color.r = (level + 1) / 255.0f;
            target_info.clear_color.g = (slice + 1) / 255.0f;
            target_info.clear_color.a = 1.0f;
            target_info.load_op = SDL_GPU_LOADOP_CLEAR;
            target_info.store_op = SDL_GPU_STOREOP_STORE;
            SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target_info, 1, NULL));
        }
    }
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    for (level = 0; level < VOLUME_LEVELS; ++level) {
        for (slice = 0; slice < GetVolumeDepth(level); ++slice) {
            CHECK_INT(ReadTexture(device, texture, level, slice), 0xFF000000 | ((slice + 1) << 8) | (level + 1));
        }
    }

    /* The mip levels of a texture with a single color have the same color. */
    for (slice = 0; slice < VOLUME_DEPTH; ++slice) {
        FillTexture(device, texture, 0, slice, VOLUME_SIZE, 0xFF332211);
    }
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    SDL_GenerateMipmapsForGPUTexture(commands, texture);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    for (level = 0; level < VOLUME_LEVELS; ++level) {
        for (slice = 0; slice < GetVolumeDepth(level); ++slice) {
            CHECK_INT(ReadTexture(device, texture, level, slice), 0xFF332211);
        }
    }
    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const char *source, ShaderResources resources)
{
    ID3DBlob *code = CompileShader(source, "cs_5_1");
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipeline;

    SDL_zero(info);
    info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(code);
    info.code_size = ID3D10Blob_GetBufferSize(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.num_samplers = resources.samplers;
    info.num_readonly_storage_textures = resources.read_textures;
    info.num_readonly_storage_buffers = resources.read_buffers;
    info.num_readwrite_storage_textures = resources.write_textures;
    info.num_readwrite_storage_buffers = resources.write_buffers;
    info.num_uniform_buffers = resources.uniform_buffers;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    ID3D10Blob_Release(code);
    REQUIRE(pipeline != NULL);
    return pipeline;
}

static void compute_to_3d_texture_with_mips(void)
{
    /* The size of the view is the size of the mip level, but its depth can be different. */
    static const char source[] =
        "RWTexture3D<unorm float4> image : register(u0, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID)\n"
        "{\n"
        "    uint width, height, depth;\n"
        "    image.GetDimensions(width, height, depth);\n"
        "    image[id] = float4(width, id.z + 1, depth, 255.0) / 255.0;\n"
        "}\n";
    const ShaderResources resources = { 0, 0, 0, 1, 0, 0 };
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, VOLUME_SIZE, VOLUME_DEPTH, VOLUME_LEVELS);
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *pass;
    Uint32 level;
    Uint32 slice;

    REQUIRE(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    pipeline = CreateComputePipeline(device, source, resources);
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    for (level = 0; level < VOLUME_LEVELS; ++level) {
        SDL_zero(binding);
        binding.texture = texture;
        binding.mip_level = level;
        pass = SDL_BeginGPUComputePass(commands, &binding, 1, NULL, 0);
        SDL_BindGPUComputePipeline(pass, pipeline);
        SDL_DispatchGPUCompute(pass, VOLUME_SIZE >> level, VOLUME_SIZE >> level, GetVolumeDepth(level));
        SDL_EndGPUComputePass(pass);
    }
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));

    for (level = 0; level < VOLUME_LEVELS; ++level) {
        for (slice = 0; slice < GetVolumeDepth(level); ++slice) {
            CHECK_INT(ReadTexture(device, texture, level, slice), 0xFF000000 | (GetVolumeDepth(level) << 16) | ((slice + 1) << 8) | (VOLUME_SIZE >> level));
        }
    }
    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

/* A slice in a mip level of a 3D texture is the average of two slices in the level before. The layers of an array don't mix. */
static void generate_mipmaps_for_slices_and_layers(void)
{
    static const Uint8 expected[4][8] = {
        { 0, 32, 64, 96, 128, 160, 192, 224 },
        { 16, 80, 144, 208 },
        { 48, 176 },
        { 112 }
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *volume = CreateTexture(device, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 8, 8, 4);
    SDL_GPUTexture *array = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 8, 8, 4);
    SDL_GPUCommandBuffer *commands;
    Uint32 level;
    Uint32 slice;

    for (slice = 0; slice < 8; ++slice) {
        FillTexture(device, volume, 0, slice, 8, expected[0][slice]);
        FillTexture(device, array, 0, slice, 8, expected[0][slice]);
    }
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    SDL_GenerateMipmapsForGPUTexture(commands, volume);
    SDL_GenerateMipmapsForGPUTexture(commands, array);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));

    for (level = 0; level < 4; ++level) {
        for (slice = 0; slice < 8; ++slice) {
            if (slice < (8u >> level)) {
                /* The rounding is up to the GPU. */
                const int red = (int)(ReadTexture(device, volume, level, slice) & 0xFF);
                if (SDL_abs(red - expected[level][slice]) > 1) {
                    printf("level %u, slice %u\n", (unsigned int)level, (unsigned int)slice);
                    CHECK_INT(red, expected[level][slice]);
                }
            }
            CHECK_INT(ReadTexture(device, array, level, slice), expected[0][slice]);
        }
    }

    SDL_ReleaseGPUTexture(device, volume);
    SDL_ReleaseGPUTexture(device, array);
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "pipeline_with_all_bindings", pipeline_with_all_bindings },
    { "fence_released_early", fence_released_early },
    { "fence_of_failed_submission", fence_of_failed_submission },
    { "render_to_3d_texture_with_mips", render_to_3d_texture_with_mips },
    { "compute_to_3d_texture_with_mips", compute_to_3d_texture_with_mips },
    { "generate_mipmaps_for_slices_and_layers", generate_mipmaps_for_slices_and_layers },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
