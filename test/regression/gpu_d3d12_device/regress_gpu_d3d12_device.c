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

/* Returned instead of creating textures and buffers if this is a failure */
static HRESULT resource_creation_error = S_OK;

static HRESULT CreateCommittedResource(ID3D12Device *device, const D3D12_HEAP_PROPERTIES *properties, D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC *desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *clear_value, REFIID riid, void **resource)
{
    if (FAILED(resource_creation_error)) {
        return resource_creation_error;
    }
    return ID3D12Device_CreateCommittedResource(device, properties, flags, desc, state, clear_value, riid, resource);
}

/* Returned instead of creating root signatures if this is a failure */
static HRESULT root_signature_creation_error = S_OK;

static HRESULT CreateRootSignature(ID3D12Device *device, UINT node_mask, const void *data, SIZE_T size, REFIID riid, void **signature)
{
    if (FAILED(root_signature_creation_error)) {
        return root_signature_creation_error;
    }
    return ID3D12Device_CreateRootSignature(device, node_mask, data, size, riid, signature);
}

#undef ID3D12Device_CreateRootSignature
#define ID3D12Device_CreateRootSignature(device, node_mask, data, size, riid, signature) \
    CreateRootSignature(device, node_mask, data, size, riid, signature)
#undef ID3D12Device_CreateCommittedResource
#define ID3D12Device_CreateCommittedResource(device, properties, flags, desc, state, clear_value, riid, resource) \
    CreateCommittedResource(device, properties, flags, desc, state, clear_value, riid, resource)

/* Follows which descriptor heaps the shaders can see. D3D12 trusts the driver to use them correctly and doesn't report errors. */
typedef struct DescriptorHeapRange
{
    D3D12_CPU_DESCRIPTOR_HANDLE cpu_start;
    D3D12_GPU_DESCRIPTOR_HANDLE gpu_start;
    UINT count;
    UINT increment;
} DescriptorHeapRange;

typedef struct DescriptorTables
{
    UINT64 addresses[32]; /* 0 for root parameters that are not set, or not tables */
} DescriptorTables;

static struct
{
    DescriptorHeapRange heaps[2]; /* one for views and one for samplers */
    DescriptorTables graphics_tables;
    DescriptorTables compute_tables;
    int writes_outside;
    int outdated_tables;
} descriptor_check;

static void SetDescriptorHeaps(ID3D12GraphicsCommandList *commands, UINT count, ID3D12DescriptorHeap *const *heaps)
{
    UINT i;

    for (i = 0; i < count; ++i) {
        D3D12_DESCRIPTOR_HEAP_DESC desc;
        DescriptorHeapRange *range;

        D3D_CALL_RET(heaps[i], GetDesc, &desc);
        range = &descriptor_check.heaps[desc.Type];
        range->count = desc.NumDescriptors;
        D3D_CALL_RET(heaps[i], GetCPUDescriptorHandleForHeapStart, &range->cpu_start);
        D3D_CALL_RET(heaps[i], GetGPUDescriptorHandleForHeapStart, &range->gpu_start);
    }
    ID3D12GraphicsCommandList_SetDescriptorHeaps(commands, count, heaps);
}

static void CopyDescriptor(ID3D12Device *device, D3D12_CPU_DESCRIPTOR_HANDLE destination, D3D12_CPU_DESCRIPTOR_HANDLE source, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    DescriptorHeapRange *range = &descriptor_check.heaps[type];

    range->increment = ID3D12Device_GetDescriptorHandleIncrementSize(device, type);
    if (destination.ptr < range->cpu_start.ptr || destination.ptr - range->cpu_start.ptr >= (SIZE_T)range->count * range->increment) {
        ++descriptor_check.writes_outside;
    } else {
        ID3D12Device_CopyDescriptorsSimple(device, 1, destination, source, type);
    }
}

/* All tables have to be in the heaps that are set when something is drawn or dispatched. */
static void CheckDescriptorTables(const DescriptorTables *tables)
{
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(tables->addresses); ++i) {
        bool found = (tables->addresses[i] == 0);
        for (j = 0; j < 2; ++j) {
            const DescriptorHeapRange *range = &descriptor_check.heaps[j];
            if (tables->addresses[i] >= range->gpu_start.ptr && tables->addresses[i] - range->gpu_start.ptr < (UINT64)range->count * range->increment) {
                found = true;
            }
        }
        if (!found) {
            ++descriptor_check.outdated_tables;
        }
    }
}

static void SetGraphicsRootSignature(ID3D12GraphicsCommandList *commands, ID3D12RootSignature *signature)
{
    SDL_zero(descriptor_check.graphics_tables);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(commands, signature);
}

static void SetComputeRootSignature(ID3D12GraphicsCommandList *commands, ID3D12RootSignature *signature)
{
    SDL_zero(descriptor_check.compute_tables);
    ID3D12GraphicsCommandList_SetComputeRootSignature(commands, signature);
}

static void SetGraphicsDescriptorTable(ID3D12GraphicsCommandList *commands, UINT index, D3D12_GPU_DESCRIPTOR_HANDLE table)
{
    descriptor_check.graphics_tables.addresses[index] = table.ptr;
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(commands, index, table);
}

static void SetComputeDescriptorTable(ID3D12GraphicsCommandList *commands, UINT index, D3D12_GPU_DESCRIPTOR_HANDLE table)
{
    descriptor_check.compute_tables.addresses[index] = table.ptr;
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(commands, index, table);
}

static void DrawInstanced(ID3D12GraphicsCommandList *commands, UINT vertices, UINT instances, UINT first_vertex, UINT first_instance)
{
    CheckDescriptorTables(&descriptor_check.graphics_tables);
    ID3D12GraphicsCommandList_DrawInstanced(commands, vertices, instances, first_vertex, first_instance);
}

static void Dispatch(ID3D12GraphicsCommandList *commands, UINT x, UINT y, UINT z)
{
    CheckDescriptorTables(&descriptor_check.compute_tables);
    ID3D12GraphicsCommandList_Dispatch(commands, x, y, z);
}

#undef ID3D12GraphicsCommandList_SetDescriptorHeaps
#define ID3D12GraphicsCommandList_SetDescriptorHeaps(commands, count, heaps) SetDescriptorHeaps(commands, count, heaps)
#undef ID3D12Device_CopyDescriptorsSimple
#define ID3D12Device_CopyDescriptorsSimple(device, count, destination, source, type) CopyDescriptor(device, destination, source, type)
#undef ID3D12GraphicsCommandList_SetGraphicsRootSignature
#define ID3D12GraphicsCommandList_SetGraphicsRootSignature(commands, signature) SetGraphicsRootSignature(commands, signature)
#undef ID3D12GraphicsCommandList_SetComputeRootSignature
#define ID3D12GraphicsCommandList_SetComputeRootSignature(commands, signature) SetComputeRootSignature(commands, signature)
#undef ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable
#define ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(commands, index, table) SetGraphicsDescriptorTable(commands, index, table)
#undef ID3D12GraphicsCommandList_SetComputeRootDescriptorTable
#define ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(commands, index, table) SetComputeDescriptorTable(commands, index, table)
#undef ID3D12GraphicsCommandList_DrawInstanced
#define ID3D12GraphicsCommandList_DrawInstanced(commands, vertices, instances, first_vertex, first_instance) DrawInstanced(commands, vertices, instances, first_vertex, first_instance)
#undef ID3D12GraphicsCommandList_Dispatch
#define ID3D12GraphicsCommandList_Dispatch(commands, x, y, z) Dispatch(commands, x, y, z)

/* Tracks buffer SRV/UAV descriptors created by the D3D12 driver. */
static struct
{
    D3D12_SHADER_RESOURCE_VIEW_DESC last_srv;
    D3D12_UNORDERED_ACCESS_VIEW_DESC last_uav;
    int srv_count;
    int uav_count;
} buffer_view_check;

static void CreateShaderResourceView(ID3D12Device *device, ID3D12Resource *resource, const D3D12_SHADER_RESOURCE_VIEW_DESC *desc, D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (desc && desc->ViewDimension == D3D12_SRV_DIMENSION_BUFFER) {
        buffer_view_check.last_srv = *desc;
        ++buffer_view_check.srv_count;
    }
    ID3D12Device_CreateShaderResourceView(device, resource, desc, dest);
}

static void CreateUnorderedAccessView(ID3D12Device *device, ID3D12Resource *resource, ID3D12Resource *counter, const D3D12_UNORDERED_ACCESS_VIEW_DESC *desc, D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (desc && desc->ViewDimension == D3D12_UAV_DIMENSION_BUFFER) {
        buffer_view_check.last_uav = *desc;
        ++buffer_view_check.uav_count;
    }
    ID3D12Device_CreateUnorderedAccessView(device, resource, counter, desc, dest);
}

#undef ID3D12Device_CreateShaderResourceView
#define ID3D12Device_CreateShaderResourceView(device, resource, desc, dest) \
    CreateShaderResourceView(device, resource, desc, dest)
#undef ID3D12Device_CreateUnorderedAccessView
#define ID3D12Device_CreateUnorderedAccessView(device, resource, counter, desc, dest) \
    CreateUnorderedAccessView(device, resource, counter, desc, dest)

#include "gpu/d3d12/SDL_gpu_d3d12.c"

#include "regression.h"

/* Draws a triangle that covers the whole viewport. */
static const char fullscreen_vertex_source[] =
    "float4 main(uint id : SV_VertexID) : SV_Position\n"
    "{\n"
    "    return float4((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0, 0.0, 1.0);\n"
    "}\n";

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

static void ReadValues(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, Uint32 count, Uint32 *values)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, count * sizeof(Uint32));
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation destination;
    SDL_GPUBufferRegion region;
    const void *mapped;

    region.buffer = buffer;
    region.offset = 0;
    region.size = count * sizeof(Uint32);
    destination.transfer_buffer = transfer;
    destination.offset = 0;
    SDL_DownloadFromGPUBuffer(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));

    mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
    REQUIRE(mapped != NULL);
    SDL_memcpy(values, mapped, count * sizeof(Uint32));
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

/* Returns the first value in a buffer. */
static Uint32 ReadBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer)
{
    Uint32 value = 0;

    ReadValues(device, buffer, 1, &value);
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

/* Reads a square of pixels in the corner of a slice of a mip level. */
static void ReadPixels(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 slice, Uint32 size, Uint32 *pixels)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size * size * sizeof(Uint32));
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo destination;
    SDL_GPUTextureRegion region;
    const void *mapped;

    SDL_zero(region);
    region.texture = texture;
    region.mip_level = level;
    SetTextureRegionSlice(&region, slice);
    region.w = size;
    region.h = size;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));

    mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
    REQUIRE(mapped != NULL);
    SDL_memcpy(pixels, mapped, size * size * sizeof(Uint32));
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

/* Returns the first pixel in a slice of a mip level. */
static Uint32 ReadTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 slice)
{
    Uint32 color = 0;

    ReadPixels(device, texture, level, slice, 1, &color);
    return color;
}

/* Selects the pixel for the draw call with this index. */
static void SetPixelViewport(SDL_GPURenderPass *pass, int index, int size)
{
    SDL_GPUViewport viewport;

    SDL_zero(viewport);
    viewport.x = (float)(index % size);
    viewport.y = (float)(index / size);
    viewport.w = 1.0f;
    viewport.h = 1.0f;
    viewport.max_depth = 1.0f;
    SDL_SetGPUViewport(pass, &viewport);
}

/* Filling the heap for textures and buffers takes 65536 of them, so pretend that it has happened. */
static void FillViewHeap(SDL_GPUCommandBuffer *commands)
{
    D3D12DescriptorHeap *heap = ((D3D12CommandBuffer *)commands)->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV];

    heap->currentDescriptorIndex = heap->maxDescriptors;
}

/*
  Uses every kind of resource in both shaders of a pipeline. There is one draw call for each
  pixel. A fragment sampler is replaced between them, and nothing else. If there are several,
  the last two start with a full heap, and nothing is replaced for the very last one.
*/
static void DrawWithAllBindings(int size)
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
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, size, 1, 1);
    Uint32 *pixels = (Uint32 *)SDL_calloc(size * size, sizeof(Uint32));
    SDL_GPUTexture *image[2];
    SDL_GPUTexture *read_texture[2];
    SDL_GPUBuffer *read_buffer[2];
    SDL_GPUTexture *write_texture[2];
    SDL_GPUBuffer *write_buffer[2];
    SDL_GPUStorageTextureReadWriteBinding write_texture_bindings[2];
    SDL_GPUStorageBufferReadWriteBinding write_buffer_bindings[2];
    SDL_GPUTextureSamplerBinding image_bindings[2];
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUSampler *samplers[2];
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo pass_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    int wrong_pixels = 0;
    Uint32 value;
    int i;

    REQUIRE(pipeline != NULL);
    REQUIRE(pixels != NULL);

    for (i = 0; i < 2; ++i) {
        SDL_zero(sampler_info);
        samplers[i] = SDL_CreateGPUSampler(device, &sampler_info);
        REQUIRE(samplers[i] != NULL);
    }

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
        image_bindings[i].sampler = samplers[0];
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
    SDL_BindGPUFragmentStorageTextures(pass, 0, &read_texture[1], 1);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, &read_buffer[1], 1);
    for (i = 0; i < size * size; ++i) {
        if (i > 0 && i >= size * size - 2) {
            FillViewHeap(commands);
        }
        if (i == 0 || i < size * size - 1) {
            image_bindings[1].sampler = samplers[i % 2];
            SDL_BindGPUFragmentSamplers(pass, 0, &image_bindings[1], 1);
        }
        SetPixelViewport(pass, i, size);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadPixels(device, target, 0, 0, size, pixels);
    for (i = 0; i < size * size; ++i) {
        if (pixels[i] != (0xFF000000 | (127 << 8) | 127)) {
            ++wrong_pixels;
        }
    }
    CHECK_INT(wrong_pixels, 0);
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
        SDL_ReleaseGPUSampler(device, samplers[i]);
    }
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_free(pixels);
    DestroyDevice(device);
}

/* The root signature is largest for a pipeline that uses every kind of resource in both of its shaders. */
static void pipeline_with_all_bindings(void)
{
    DrawWithAllBindings(1);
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

static SDL_GPUComputePipeline *TryCreateComputePipeline(SDL_GPUDevice *device, const char *source, ShaderResources resources)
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
    return pipeline;
}

static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const char *source, ShaderResources resources)
{
    SDL_GPUComputePipeline *pipeline = TryCreateComputePipeline(device, source, resources);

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

/*
  Memory that is allocated between GuardAllocations(true) and GuardAllocations(false) can't be
  accessed anymore after it was freed. Using it crashes the test, no matter how SDL was built.
*/
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    bool active;
    SDL_ThreadID thread;
    void *blocks[256];
    int num_blocks;
    int num_live_blocks;
} guarded_memory;

static bool IsGuarded(const void *mem)
{
    int i;

    for (i = 0; i < guarded_memory.num_blocks; ++i) {
        if (guarded_memory.blocks[i] == mem) {
            return true;
        }
    }
    return false;
}

static void *SDLCALL GuardedCalloc(size_t nmemb, size_t size)
{
    void *mem;

    if (!guarded_memory.active || SDL_GetCurrentThreadID() != guarded_memory.thread) {
        return guarded_memory.calloc_func(nmemb, size);
    }
    REQUIRE(guarded_memory.num_blocks < (int)SDL_arraysize(guarded_memory.blocks));
    mem = VirtualAlloc(NULL, nmemb * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(mem != NULL);
    guarded_memory.blocks[guarded_memory.num_blocks++] = mem;
    ++guarded_memory.num_live_blocks;
    return mem;
}

static void *SDLCALL GuardedMalloc(size_t size)
{
    return guarded_memory.active ? GuardedCalloc(1, size) : guarded_memory.malloc_func(size);
}

static void SDLCALL GuardedFree(void *mem)
{
    if (IsGuarded(mem)) {
        /* This keeps the addresses, so that nothing else can get them. */
        VirtualFree(mem, 0, MEM_DECOMMIT);
        --guarded_memory.num_live_blocks;
    } else {
        guarded_memory.free_func(mem);
    }
}

static void *SDLCALL GuardedRealloc(void *mem, size_t size)
{
    MEMORY_BASIC_INFORMATION info;
    void *new_mem;

    if (!mem) {
        return GuardedMalloc(size);
    }
    if (!IsGuarded(mem)) {
        return guarded_memory.realloc_func(mem, size);
    }
    REQUIRE(VirtualQuery(mem, &info, sizeof(info)) == sizeof(info));
    new_mem = guarded_memory.malloc_func(size);
    if (new_mem) {
        SDL_memcpy(new_mem, mem, SDL_min(size, info.RegionSize));
        GuardedFree(mem);
    }
    return new_mem;
}

static void GuardAllocations(bool active)
{
    if (!guarded_memory.malloc_func) {
        SDL_GetMemoryFunctions(&guarded_memory.malloc_func, &guarded_memory.calloc_func, &guarded_memory.realloc_func, &guarded_memory.free_func);
        REQUIRE(SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree));
        guarded_memory.thread = SDL_GetCurrentThreadID();
    }
    guarded_memory.active = active;
}

static SDL_GPUTexture *CreateMultisampleTexture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = 1;
    info.height = 1;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_4;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
}

/* Everything that a render pass uses can be released before the pass has ended, and is freed when the GPU is done. */
static void release_during_render_pass(void)
{
    static const char vertex_source[] =
        "float4 main(float2 position : TEXCOORD0) : SV_Position\n"
        "{\n"
        "    return float4(position, 0.5, 1.0);\n"
        "}\n";
    static const char fragment_source[] =
        "RWTexture2D<unorm float4> write_texture : register(u0, space2);\n"
        "RWByteAddressBuffer write_buffer : register(u1, space2);\n"
        "float4 main() : SV_Target0\n"
        "{\n"
        "    write_texture[uint2(0, 0)] = 1.0;\n"
        "    write_buffer.Store(0, 1);\n"
        "    return float4(0.0, 1.0, 0.0, 1.0);\n"
        "}\n";
    static const float vertices[] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };
    static const Uint64 no_queries[2] = { 0, 0 };
    const ShaderResources no_resources = { 0, 0, 0, 0, 0, 0 };
    const ShaderResources write_resources = { 0, 0, 0, 1, 1, 0 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUVertexBufferDescription vertex_buffer_description;
    SDL_GPUVertexAttribute vertex_attribute;
    SDL_GPUColorTargetDescription target_description;
    SDL_GPUGraphicsPipelineCreateInfo pipeline_info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUTexture *color_target;
    SDL_GPUTexture *depth_target;
    SDL_GPUTexture *resolve_target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, 1, 1);
    SDL_GPUTexture *write_texture;
    SDL_GPUBuffer *write_buffer;
    SDL_GPUBuffer *vertex_buffer;
    SDL_GPUBuffer *occlusion_buffer;
    SDL_GPUBuffer *timestamp_buffer;
    SDL_GPUColorTargetInfo color_info;
    SDL_GPUDepthStencilTargetInfo2 depth_info;
    SDL_GPUStorageTextureReadWriteBinding write_texture_binding;
    SDL_GPUStorageBufferReadWriteBinding write_buffer_binding;
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPURenderPassInfo pass_info;
    SDL_GPUBufferBinding vertex_binding;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;

    SDL_zero(vertex_buffer_description);
    vertex_buffer_description.pitch = 2 * sizeof(float);
    SDL_zero(vertex_attribute);
    vertex_attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    SDL_zero(target_description);
    target_description.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(pipeline_info);
    pipeline_info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, no_resources);
    pipeline_info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, write_resources);
    pipeline_info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer_description;
    pipeline_info.vertex_input_state.num_vertex_buffers = 1;
    pipeline_info.vertex_input_state.vertex_attributes = &vertex_attribute;
    pipeline_info.vertex_input_state.num_vertex_attributes = 1;
    pipeline_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_4;
    pipeline_info.target_info.color_target_descriptions = &target_description;
    pipeline_info.target_info.num_color_targets = 1;
    pipeline_info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
    pipeline_info.target_info.has_depth_stencil_target = true;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &pipeline_info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, pipeline_info.vertex_shader);
    SDL_ReleaseGPUShader(device, pipeline_info.fragment_shader);

    GuardAllocations(true);
    color_target = CreateMultisampleTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    depth_target = CreateMultisampleTexture(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    write_texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE, 1, 1, 1);
    write_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, sizeof(Uint32));
    vertex_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(vertices));
    occlusion_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, sizeof(no_queries));
    timestamp_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, sizeof(no_queries));
    GuardAllocations(false);
    UploadToBuffer(device, vertex_buffer, vertices, sizeof(vertices));

    SDL_zero(color_info);
    color_info.texture = color_target;
    color_info.load_op = SDL_GPU_LOADOP_CLEAR;
    color_info.store_op = SDL_GPU_STOREOP_RESOLVE;
    color_info.resolve_texture = resolve_target;
    SDL_zero(depth_info);
    depth_info.texture = depth_target;
    depth_info.clear_depth = 1.0f;
    depth_info.load_op = SDL_GPU_LOADOP_CLEAR;
    depth_info.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
    SDL_zero(write_texture_binding);
    write_texture_binding.texture = write_texture;
    SDL_zero(write_buffer_binding);
    write_buffer_binding.buffer = write_buffer;
    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = timestamp_buffer;
    timestamp_info.pass_end_timestamp_offset = sizeof(Uint64);
    SDL_zero(pass_info);
    pass_info.color_target_infos = &color_info;
    pass_info.num_color_targets = 1;
    pass_info.depth_stencil_target_info = &depth_info;
    pass_info.readwrite_fragment_storage_texture_bindings = &write_texture_binding;
    pass_info.num_readwrite_fragment_storage_texture_bindings = 1;
    pass_info.readwrite_fragment_storage_buffer_bindings = &write_buffer_binding;
    pass_info.num_readwrite_fragment_storage_buffer_bindings = 1;
    pass_info.occlusion_buffer = occlusion_buffer;
    pass_info.timestamp_info = &timestamp_info;

    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPURenderPass2(commands, &pass_info);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    vertex_binding.buffer = vertex_buffer;
    vertex_binding.offset = 0;
    SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);

    SDL_ReleaseGPUTexture(device, color_target);
    SDL_ReleaseGPUTexture(device, depth_target);
    SDL_ReleaseGPUTexture(device, write_texture);
    SDL_ReleaseGPUBuffer(device, write_buffer);
    SDL_ReleaseGPUBuffer(device, vertex_buffer);
    SDL_ReleaseGPUBuffer(device, occlusion_buffer);
    SDL_ReleaseGPUBuffer(device, timestamp_buffer);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    /* This destroys everything that no command buffer uses. */
    CHECK(SDL_WaitForGPUIdle(device));

    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK_INT(ReadTexture(device, resolve_target, 0, 0), 0xFF00FF00);

    /* A buffer that isn't released gets the timestamps, also if the same pass cycles it for its shaders. */
    timestamp_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE, sizeof(no_queries));
    timestamp_info.timestamp_buffer = timestamp_buffer;
    write_buffer_binding.buffer = timestamp_buffer;
    write_buffer_binding.cycle = true;
    SDL_zero(color_info);
    color_info.texture = resolve_target;
    SDL_zero(pass_info);
    pass_info.color_target_infos = &color_info;
    pass_info.num_color_targets = 1;
    pass_info.readwrite_fragment_storage_buffer_bindings = &write_buffer_binding;
    pass_info.num_readwrite_fragment_storage_buffer_bindings = 1;
    pass_info.timestamp_info = &timestamp_info;
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPURenderPass2(commands, &pass_info);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(ReadBuffer(device, timestamp_buffer) != 0);

    SDL_ReleaseGPUBuffer(device, timestamp_buffer);
    SDL_ReleaseGPUTexture(device, resolve_target);
    DestroyDevice(device);
}

static void release_during_compute_pass(void)
{
    static const char source[] =
        "Texture2D<float4> read_texture : register(t0, space0);\n"
        "ByteAddressBuffer read_buffer : register(t1, space0);\n"
        "RWTexture2D<unorm float4> write_texture : register(u0, space1);\n"
        "RWByteAddressBuffer write_buffer : register(u1, space1);\n"
        "RWByteAddressBuffer result : register(u2, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main()\n"
        "{\n"
        "    write_texture[uint2(0, 0)] = 1.0;\n"
        "    write_buffer.Store(0, 1);\n"
        "    result.Store(0, (uint)round(read_texture.Load(int3(0, 0, 0)).r * 255.0) + read_buffer.Load(0));\n"
        "}\n";
    const ShaderResources resources = { 0, 1, 1, 1, 2, 0 };
    const Uint32 read_value = 100;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, source, resources);
    SDL_GPUBuffer *result = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(Uint32));
    SDL_GPUTexture *read_texture;
    SDL_GPUBuffer *read_buffer;
    SDL_GPUTexture *write_texture;
    SDL_GPUBuffer *write_buffer;
    SDL_GPUBuffer *timestamp_buffer;
    SDL_GPUStorageTextureReadWriteBinding write_texture_binding;
    SDL_GPUStorageBufferReadWriteBinding write_buffer_bindings[2];
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPUComputePassInfo pass_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUComputePass *pass;

    GuardAllocations(true);
    read_texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, 1, 1, 1);
    read_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, sizeof(Uint32));
    write_texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 1, 1, 1);
    write_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(Uint32));
    timestamp_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, 2 * sizeof(Uint64));
    GuardAllocations(false);
    FillTexture(device, read_texture, 0, 0, 1, 23);
    UploadToBuffer(device, read_buffer, &read_value, sizeof(read_value));

    SDL_zero(write_texture_binding);
    write_texture_binding.texture = write_texture;
    SDL_zeroa(write_buffer_bindings);
    write_buffer_bindings[0].buffer = write_buffer;
    write_buffer_bindings[1].buffer = result;
    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = timestamp_buffer;
    timestamp_info.pass_end_timestamp_offset = sizeof(Uint64);
    SDL_zero(pass_info);
    pass_info.readwrite_storage_texture_bindings = &write_texture_binding;
    pass_info.num_readwrite_storage_texture_bindings = 1;
    pass_info.readwrite_storage_buffer_bindings = write_buffer_bindings;
    pass_info.num_readwrite_storage_buffer_bindings = 2;
    pass_info.timestamp_info = &timestamp_info;

    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPUComputePass2(commands, &pass_info);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_BindGPUComputeStorageTextures(pass, 0, &read_texture, 1);
    SDL_BindGPUComputeStorageBuffers(pass, 0, &read_buffer, 1);

    SDL_ReleaseGPUTexture(device, read_texture);
    SDL_ReleaseGPUBuffer(device, read_buffer);
    SDL_ReleaseGPUTexture(device, write_texture);
    SDL_ReleaseGPUBuffer(device, write_buffer);
    SDL_ReleaseGPUBuffer(device, timestamp_buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    /* This destroys everything that no command buffer uses. */
    CHECK(SDL_WaitForGPUIdle(device));

    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK_INT(ReadBuffer(device, result), 123);

    SDL_ReleaseGPUBuffer(device, result);
    DestroyDevice(device);
}

/* The timestamps of a copy pass must get to the right buffer, also if it is released early. The last pass has none. */
static void release_during_copy_pass(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *timestamp_buffers[3] = { NULL, NULL, NULL };
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPUCopyPassInfo pass_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCopyPass *pass;
    int i;

    GuardAllocations(true);
    for (i = 0; i < 2; ++i) {
        timestamp_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, 2 * sizeof(Uint64));
    }
    GuardAllocations(false);

    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    for (i = 0; i < 3; ++i) {
        SDL_zero(timestamp_info);
        timestamp_info.timestamp_buffer = timestamp_buffers[i];
        timestamp_info.pass_end_timestamp_offset = sizeof(Uint64);
        SDL_zero(pass_info);
        pass_info.timestamp_info = &timestamp_info;
        pass = SDL_BeginGPUCopyPass2(commands, &pass_info);
        if (i == 1) {
            SDL_ReleaseGPUBuffer(device, timestamp_buffers[i]);
            CHECK(SDL_WaitForGPUIdle(device));
        }
        SDL_EndGPUCopyPass(pass);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(ReadBuffer(device, timestamp_buffers[0]) != 0);

    SDL_ReleaseGPUBuffer(device, timestamp_buffers[0]);
    DestroyDevice(device);
}

/* A command buffer that is cancelled in the middle of a pass is used again later, and must not finish the queries of that pass. */
static void cancel_during_pass(void)
{
    static const Uint32 old_values[4] = { 1, 2, 3, 4 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, 1, 1);
    SDL_GPUBuffer *occlusion_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, sizeof(old_values));
    SDL_GPUBuffer *timestamp_buffer;
    SDL_GPUColorTargetInfo target_info;
    SDL_GPUTimestampInfo timestamp_info;
    SDL_GPURenderPassInfo pass_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCommandBuffer *cancelled_commands;
    SDL_GPURenderPass *pass;
    Uint32 values[4];

    UploadToBuffer(device, occlusion_buffer, old_values, sizeof(old_values));
    REQUIRE(SDL_WaitForGPUIdle(device));
    GuardAllocations(true);
    timestamp_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, 2 * sizeof(Uint64));
    GuardAllocations(false);

    SDL_zero(target_info);
    target_info.texture = target;
    SDL_zero(timestamp_info);
    timestamp_info.timestamp_buffer = timestamp_buffer;
    timestamp_info.pass_end_timestamp_offset = sizeof(Uint64);
    SDL_zero(pass_info);
    pass_info.color_target_infos = &target_info;
    pass_info.num_color_targets = 1;
    pass_info.occlusion_buffer = occlusion_buffer;
    pass_info.timestamp_info = &timestamp_info;
    cancelled_commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cancelled_commands != NULL);
    pass = SDL_BeginGPURenderPass2(cancelled_commands, &pass_info);
    SDL_BeginGPUOcclusionQuery(pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, sizeof(Uint64));
    SDL_EndGPUOcclusionQuery(pass, sizeof(Uint64));
    CHECK(SDL_CancelGPUCommandBuffer(cancelled_commands));

    SDL_ReleaseGPUBuffer(device, timestamp_buffer);
    CHECK(SDL_WaitForGPUIdle(device));

    /* This pass has a buffer for the results of queries, but no queries. */
    pass_info.timestamp_info = NULL;
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands == cancelled_commands);
    pass = SDL_BeginGPURenderPass2(commands, &pass_info);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    ReadValues(device, occlusion_buffer, 4, values);
    CHECK(SDL_memcmp(values, old_values, sizeof(values)) == 0);

    SDL_ReleaseGPUBuffer(device, occlusion_buffer);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

/* The descriptors of a draw must not be written past the end of a heap if its size is not a multiple of their number. */
static void full_descriptor_heap(void)
{
    static const char fragment_source[] =
        "Texture2D<float4> image[3] : register(t0, space2);\n"
        "SamplerState image_sampler[3] : register(s0, space2);\n"
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return float4(image[0].SampleLevel(image_sampler[0], float2(1.25, 0.25), 0).r,\n"
        "                  image[1].SampleLevel(image_sampler[1], float2(1.25, 0.25), 0).r,\n"
        "                  image[2].SampleLevel(image_sampler[2], float2(1.25, 0.25), 0).r, 1.0);\n"
        "}\n";
    enum
    {
        SIZE = 40,
        NUM_DRAWS = SIZE * SIZE
    };
    const ShaderResources no_resources = { 0, 0, 0, 0, 0, 0 };
    const ShaderResources fragment_resources = { 3, 0, 0, 0, 0, 0 };
    static Uint32 pixels[NUM_DRAWS];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipeline *pipeline = CreatePipeline(device, fullscreen_vertex_source, no_resources, fragment_source, fragment_resources);
    SDL_GPUTexture *image = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER, 2, 1, 1);
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, SIZE, 1, 1);
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUSampler *samplers[2];
    SDL_GPUColorTargetInfo target_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    int wrong_pixels = 0;
    int i, j;

    REQUIRE(pipeline != NULL);

    /* The coordinate in the shader is at the black pixel if the image is repeated, and next to a white one if not. */
    FillTexture(device, image, 0, 0, 2, 0xFFFFFFFF);
    FillTexture(device, image, 0, 0, 1, 0xFF000000);
    for (i = 0; i < 2; ++i) {
        SDL_zero(sampler_info);
        sampler_info.address_mode_u = (i == 0) ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        samplers[i] = SDL_CreateGPUSampler(device, &sampler_info);
        REQUIRE(samplers[i] != NULL);
    }

    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    for (i = 0; i < NUM_DRAWS; ++i) {
        SDL_GPUTextureSamplerBinding bindings[3];

        for (j = 0; j < 3; ++j) {
            bindings[j].texture = image;
            bindings[j].sampler = samplers[(i >> j) & 1];
        }
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 3);
        SetPixelViewport(pass, i, SIZE);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadPixels(device, target, 0, 0, SIZE, pixels);
    for (i = 0; i < NUM_DRAWS; ++i) {
        const Uint32 expected = 0xFF000000 | ((i & 1) ? 0x0000FF : 0) | ((i & 2) ? 0x00FF00 : 0) | ((i & 4) ? 0xFF0000 : 0);
        if (pixels[i] != expected) {
            ++wrong_pixels;
        }
    }
    CHECK_INT(wrong_pixels, 0);
    CHECK_INT(descriptor_check.writes_outside, 0);

    for (i = 0; i < 2; ++i) {
        SDL_ReleaseGPUSampler(device, samplers[i]);
    }
    SDL_ReleaseGPUTexture(device, image);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    DestroyDevice(device);
}

/* A new heap is needed after about 2048 samplers. This must not affect the resources that were bound before. */
static void new_descriptor_heap_in_render_pass(void)
{
    DrawWithAllBindings(48);
    CHECK_INT(descriptor_check.outdated_tables, 0);
    CHECK_INT(descriptor_check.writes_outside, 0);
}

static void new_descriptor_heap_in_compute_pass(void)
{
    static const char source[] =
        "Texture2D<float4> image : register(t0, space0);\n"
        "SamplerState image_sampler : register(s0, space0);\n"
        "Texture2D<float4> read_texture : register(t1, space0);\n"
        "ByteAddressBuffer read_buffer : register(t2, space0);\n"
        "RWTexture2D<unorm float4> write_texture : register(u0, space1);\n"
        "RWByteAddressBuffer write_buffer : register(u1, space1);\n"
        "cbuffer Uniform : register(b0, space2) { uint index; };\n"
        "[numthreads(1, 1, 1)]\n"
        "void main()\n"
        "{\n"
        "    uint sum = (uint)round(image.SampleLevel(image_sampler, float2(0.5, 0.5), 0).r * 255.0) +\n"
        "               (uint)round(read_texture.Load(int3(0, 0, 0)).r * 255.0) + read_buffer.Load(0);\n"
        "    write_buffer.Store(index * 4, index + sum);\n"
        "    write_texture[uint2(index % 48, index / 48)] = 1.0;\n"
        "}\n";
    enum
    {
        SIZE = 48,
        NUM_DISPATCHES = SIZE * SIZE
    };
    static Uint32 values[NUM_DISPATCHES];
    const ShaderResources resources = { 1, 1, 1, 1, 1, 1 };
    const Uint32 read_value = 10000;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, source, resources);
    SDL_GPUTexture *image = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, 1);
    SDL_GPUTexture *read_texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, 1, 1, 1);
    SDL_GPUBuffer *read_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, sizeof(read_value));
    SDL_GPUTexture *write_texture = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, SIZE, 1, 1);
    SDL_GPUBuffer *write_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(values));
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUSampler *samplers[2];
    SDL_GPUStorageTextureReadWriteBinding write_texture_binding;
    SDL_GPUStorageBufferReadWriteBinding write_buffer_binding;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUComputePass *pass;
    int wrong_values = 0;
    Uint32 i;

    FillTexture(device, image, 0, 0, 1, 200);
    FillTexture(device, read_texture, 0, 0, 1, 100);
    UploadToBuffer(device, read_buffer, &read_value, sizeof(read_value));
    for (i = 0; i < 2; ++i) {
        SDL_zero(sampler_info);
        samplers[i] = SDL_CreateGPUSampler(device, &sampler_info);
        REQUIRE(samplers[i] != NULL);
    }

    SDL_zero(write_texture_binding);
    write_texture_binding.texture = write_texture;
    SDL_zero(write_buffer_binding);
    write_buffer_binding.buffer = write_buffer;
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPUComputePass(commands, &write_texture_binding, 1, &write_buffer_binding, 1);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_BindGPUComputeStorageTextures(pass, 0, &read_texture, 1);
    SDL_BindGPUComputeStorageBuffers(pass, 0, &read_buffer, 1);
    for (i = 0; i < NUM_DISPATCHES; ++i) {
        SDL_GPUTextureSamplerBinding binding;

        if (i >= NUM_DISPATCHES - 2) {
            FillViewHeap(commands);
        }
        if (i < NUM_DISPATCHES - 1) {
            binding.texture = image;
            binding.sampler = samplers[i % 2];
            SDL_BindGPUComputeSamplers(pass, 0, &binding, 1);
        }
        SDL_PushGPUComputeUniformData(commands, 0, &i, sizeof(i));
        SDL_DispatchGPUCompute(pass, 1, 1, 1);
    }
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadValues(device, write_buffer, NUM_DISPATCHES, values);
    for (i = 0; i < NUM_DISPATCHES; ++i) {
        if (values[i] != i + 10300) {
            ++wrong_values;
        }
    }
    CHECK_INT(wrong_values, 0);
    ReadPixels(device, write_texture, 0, 0, SIZE, values);
    for (i = 0; i < NUM_DISPATCHES; ++i) {
        if (values[i] != 0xFFFFFFFF) {
            ++wrong_values;
        }
    }
    CHECK_INT(wrong_values, 0);
    CHECK_INT(descriptor_check.outdated_tables, 0);
    CHECK_INT(descriptor_check.writes_outside, 0);

    for (i = 0; i < 2; ++i) {
        SDL_ReleaseGPUSampler(device, samplers[i]);
    }
    SDL_ReleaseGPUTexture(device, image);
    SDL_ReleaseGPUTexture(device, read_texture);
    SDL_ReleaseGPUBuffer(device, read_buffer);
    SDL_ReleaseGPUTexture(device, write_texture);
    SDL_ReleaseGPUBuffer(device, write_buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/*
  Draws two instances with their position offset and color in one vertex buffer and the corners of
  a triangle in another one. The first instance covers the target, the second one its right half.
*/
static void DrawInstances(SDL_GPUDevice *device, const SDL_GPUVertexBufferDescription *descriptions, Uint32 corner_slot, Uint32 instance_slot)
{
    static const char vertex_source[] =
        "struct Output { float4 color : COLOR; float4 position : SV_Position; };\n"
        "Output main(float2 corner : TEXCOORD0, float offset : TEXCOORD1, float4 color : TEXCOORD2)\n"
        "{\n"
        "    Output output;\n"
        "    output.color = color;\n"
        "    output.position = float4(corner.x + offset, corner.y, 0.0, 1.0);\n"
        "    return output;\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main(float4 color : COLOR) : SV_Target0\n"
        "{\n"
        "    return color;\n"
        "}\n";
    static const float corners[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };
    const ShaderResources no_resources = { 0, 0, 0, 0, 0, 0 };
    struct
    {
        float offset;
        Uint32 color;
    } instances[3];
    SDL_GPUVertexAttribute attributes[3];
    SDL_GPUColorTargetDescription target_description;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 2, 1, 1);
    SDL_GPUBuffer *corner_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(corners));
    SDL_GPUBuffer *instance_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(instances));
    SDL_GPUBufferBinding bindings[4];
    SDL_GPUColorTargetInfo target_info;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    Uint32 pixels[4];
    Uint32 i;

    SDL_zeroa(instances);
    instances[0].color = 0xFF0000FF;
    instances[1].offset = 1.0f;
    instances[1].color = 0xFF00FF00;
    UploadToBuffer(device, corner_buffer, corners, sizeof(corners));
    UploadToBuffer(device, instance_buffer, instances, sizeof(instances));

    SDL_zeroa(attributes);
    attributes[0].location = 0;
    attributes[0].buffer_slot = corner_slot;
    attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attributes[1].location = 1;
    attributes[1].buffer_slot = instance_slot;
    attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT;
    attributes[2].location = 2;
    attributes[2].buffer_slot = instance_slot;
    attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    attributes[2].offset = sizeof(float);
    SDL_zero(target_description);
    target_description.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(info);
    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, no_resources);
    info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, no_resources);
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.vertex_input_state.vertex_buffer_descriptions = descriptions;
    info.vertex_input_state.num_vertex_buffers = 2;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = SDL_arraysize(attributes);
    info.target_info.color_target_descriptions = &target_description;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    REQUIRE(pipeline != NULL);

    for (i = 0; i < SDL_arraysize(bindings); ++i) {
        bindings[i].buffer = (i == instance_slot) ? instance_buffer : corner_buffer;
        bindings[i].offset = 0;
    }
    SDL_zero(target_info);
    target_info.texture = target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, bindings, SDL_arraysize(bindings));
    SDL_DrawGPUPrimitives(pass, 3, 2, 0, 0);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadPixels(device, target, 0, 0, 2, pixels);
    CHECK_INT(pixels[0], 0xFF0000FF);
    CHECK_INT(pixels[1], 0xFF00FF00);
    CHECK_INT(pixels[2], 0xFF0000FF);
    CHECK_INT(pixels[3], 0xFF00FF00);

    SDL_ReleaseGPUBuffer(device, corner_buffer);
    SDL_ReleaseGPUBuffer(device, instance_buffer);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
}

/* The slot in the description of a vertex buffer doesn't have to be its index in the array. */
static void vertex_buffer_descriptions_in_any_order(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUVertexBufferDescription descriptions[4];
    int i;

    SDL_zeroa(descriptions);
    for (i = 0; i < (int)SDL_arraysize(descriptions); ++i) {
        descriptions[i].pitch = 8;
    }

    descriptions[0].slot = 0;
    descriptions[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    descriptions[1].slot = 1;
    descriptions[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    DrawInstances(device, descriptions, 0, 1);

    descriptions[0].slot = 1;
    descriptions[0].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    descriptions[1].slot = 0;
    descriptions[1].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    DrawInstances(device, descriptions, 0, 1);

    /* The last two descriptions are not part of the pipeline and must not be used. */
    descriptions[0].slot = 2;
    descriptions[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    descriptions[1].slot = 3;
    descriptions[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    descriptions[2].slot = 2;
    descriptions[2].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    descriptions[3].slot = 3;
    descriptions[3].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    DrawInstances(device, descriptions, 2, 3);

    DestroyDevice(device);
}

/* A window may be claimed several times by one device, for example by a program and by its renderer. */
static void destroy_device_with_window_claimed_twice(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUDevice *other_device = CreateDevice();
    SDL_Window *window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_HIDDEN);
    HWND hwnd;

    /* The dummy video driver has no window that can be used for a swapchain. This one is never shown. */
    REQUIRE(window != NULL);
    hwnd = CreateWindow(TEXT("STATIC"), TEXT(""), WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    REQUIRE(hwnd != NULL);
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));

    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
        SKIP(SDL_GetError());
    }
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));

    /* It is claimed until the device has released it as often. */
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK(!SDL_ClaimWindowForGPUDevice(other_device, window));
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK(SDL_ClaimWindowForGPUDevice(other_device, window));
    SDL_ReleaseWindowFromGPUDevice(other_device, window);

    /* A device that is destroyed releases it completely. */
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    SDL_DestroyGPUDevice(device);
    CHECK(SDL_ClaimWindowForGPUDevice(other_device, window));
    SDL_ReleaseWindowFromGPUDevice(other_device, window);

    SDL_DestroyWindow(window);
    DestroyWindow(hwnd);
    DestroyDevice(other_device);
}

static void swapchain_property(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_HIDDEN);
    SDL_PropertiesID props;
    D3D12WindowData *data;
    const char *key = SDL_PROP_GPU_WINDOW_D3D12_SWAPCHAIN_POINTER;
    HWND hwnd;
    DXGI_SWAP_CHAIN_DESC1 desc;

    REQUIRE(window != NULL);
    props = SDL_GetWindowProperties(window);
    REQUIRE(SDL_ClearProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER));
    CHECK(!SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(!SDL_HasProperty(props, key));

    hwnd = CreateWindow(TEXT("STATIC"), TEXT(""), WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    REQUIRE(hwnd != NULL);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    data = D3D12_INTERNAL_FetchWindowData(window);
    REQUIRE(data && data->swapchain);
    CHECK(SDL_GetPointerProperty(props, key, NULL) == data->swapchain);
    CHECK(SUCCEEDED(IDXGISwapChain3_GetDesc1(data->swapchain, &desc)));

    /* A failed replacement must invalidate the old pointer even if DXGI
       subsequently reuses its address. */
    REQUIRE(SDL_ClearProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER));
    CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    CHECK(!SDL_HasProperty(props, key));
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));
    REQUIRE(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    REQUIRE(data->swapchain != NULL);
    CHECK(SDL_GetPointerProperty(props, key, NULL) == data->swapchain);
    CHECK(SUCCEEDED(IDXGISwapChain3_GetDesc1(data->swapchain, &desc)));

    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK(SDL_GetPointerProperty(props, key, NULL) == data->swapchain);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK(!SDL_HasProperty(props, key));
    SDL_DestroyWindow(window);
    DestroyWindow(hwnd);
    DestroyDevice(device);
}

/* The name of a swapchain texture is freed when the swapchain is replaced or destroyed. */
static void swapchain_texture_names(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_HIDDEN);
    HWND hwnd;
    int i;

    /* This window is never shown, see above. */
    REQUIRE(window != NULL);
    hwnd = CreateWindow(TEXT("STATIC"), TEXT(""), WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    REQUIRE(hwnd != NULL);
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));
    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
        SKIP(SDL_GetError());
    }

    for (i = 0; i < 2; ++i) {
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUTexture *texture = NULL;

        REQUIRE(commands != NULL);
        REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &texture, NULL, NULL));
        REQUIRE(texture != NULL);
        GuardAllocations(true);
        SDL_SetGPUTextureName(device, texture, "Swapchain texture");
        GuardAllocations(false);
        CHECK_INT(guarded_memory.num_live_blocks, 1);
        CHECK(SDL_SubmitGPUCommandBuffer(commands));

        if (i == 0) {
            CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
        } else {
            SDL_ReleaseWindowFromGPUDevice(device, window);
        }
        CHECK_INT(guarded_memory.num_live_blocks, 0);
    }

    SDL_DestroyWindow(window);
    DestroyWindow(hwnd);
    DestroyDevice(device);
}

/* All memory is freed if a texture can't be created, for example because there is not enough video memory. */
static void failed_texture_creation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;
    int i;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.props = SDL_CreateProperties();
    REQUIRE(info.props != 0);
    REQUIRE(SDL_SetStringProperty(info.props, SDL_PROP_GPU_TEXTURE_CREATE_NAME_STRING, "name"));

    /* The first call also allocates memory for the error message, which is used again later. */
    resource_creation_error = E_OUTOFMEMORY;
    for (i = 0; i < 4; ++i) {
        GuardAllocations(i > 0);
        texture = SDL_CreateGPUTexture(device, &info);
        GuardAllocations(false);
        CHECK(texture == NULL);
        CHECK_INT(guarded_memory.num_live_blocks, 0);
    }
    resource_creation_error = S_OK;

    texture = SDL_CreateGPUTexture(device, &info);
    CHECK(texture != NULL);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_DestroyProperties(info.props);
    DestroyDevice(device);
}

/* The serialized root signature of the last pipeline. The test has its own reference to it. */
static ID3DBlob *serialized_signature;
static PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize_root_signature;

static HRESULT WINAPI SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC *desc, D3D_ROOT_SIGNATURE_VERSION version, ID3DBlob **blob, ID3DBlob **error_blob)
{
    HRESULT result = serialize_root_signature(desc, version, blob, error_blob);

    REQUIRE(SUCCEEDED(result));
    serialized_signature = *blob;
    ID3D10Blob_AddRef(serialized_signature);
    return result;
}

static void CheckSerializedSignature(void)
{
    REQUIRE(serialized_signature != NULL);
    CHECK_INT(ID3D10Blob_Release(serialized_signature), 0);
    serialized_signature = NULL;
}

/* The root signature is serialized to create it, which is only needed until D3D12 has read it. */
static void serialized_root_signature_released(void)
{
    static const char fragment_source[] =
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return 1.0;\n"
        "}\n";
    static const char compute_source[] =
        "[numthreads(1, 1, 1)]\n"
        "void main()\n"
        "{\n"
        "}\n";
    const ShaderResources no_resources = { 0, 0, 0, 0, 0, 0 };
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUGraphicsPipeline *graphics_pipeline;
    SDL_GPUComputePipeline *compute_pipeline;

    serialize_root_signature = renderer->pD3D12SerializeRootSignature;
    renderer->pD3D12SerializeRootSignature = SerializeRootSignature;

    graphics_pipeline = CreatePipeline(device, fullscreen_vertex_source, no_resources, fragment_source, no_resources);
    CHECK(graphics_pipeline != NULL);
    CheckSerializedSignature();
    compute_pipeline = CreateComputePipeline(device, compute_source, no_resources);
    CheckSerializedSignature();
    SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);

    root_signature_creation_error = E_OUTOFMEMORY;
    CHECK(CreatePipeline(device, fullscreen_vertex_source, no_resources, fragment_source, no_resources) == NULL);
    CheckSerializedSignature();
    CHECK(TryCreateComputePipeline(device, compute_source, no_resources) == NULL);
    CheckSerializedSignature();
    root_signature_creation_error = S_OK;

    DestroyDevice(device);
}

/* All memory is freed if a compute pipeline can't be created, for example because its shader uses more resources than it should. */
static void failed_compute_pipeline_creation(void)
{
    static const char source[] =
        "RWByteAddressBuffer output : register(u0, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main()\n"
        "{\n"
        "    output.Store(0, 1);\n"
        "}\n";
    const ShaderResources no_resources = { 0, 0, 0, 0, 0, 0 };
    const ShaderResources resources = { 0, 0, 0, 0, 1, 0 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline;
    int i;

    /* The first call also allocates memory for the error message, which is used again later. */
    for (i = 0; i < 4; ++i) {
        GuardAllocations(i > 0);
        pipeline = TryCreateComputePipeline(device, source, no_resources);
        GuardAllocations(false);
        CHECK(pipeline == NULL);
        CHECK_INT(guarded_memory.num_live_blocks, 0);
    }

    pipeline = CreateComputePipeline(device, source, resources);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* Structured buffer views honor SDL_PROP_GPU_BUFFER_CREATE_D3D12_STRUCTURE_BYTE_STRIDE_NUMBER, including across cycling. */
static void structured_buffer_stride(void)
{
    static const char compute_source[] =
        "struct Item { uint a; uint b; uint c; };\n"
        "StructuredBuffer<Item> src : register(t0, space0);\n"
        "RWStructuredBuffer<Item> dst : register(u0, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID)\n"
        "{\n"
        "    uint idx = (id.x + 1u) & 3u;\n"
        "    Item item = src[idx];\n"
        "    Item out_item;\n"
        "    out_item.a = item.a + 1u;\n"
        "    out_item.b = item.b + 2u;\n"
        "    out_item.c = item.c + 3u;\n"
        "    dst[id.x] = out_item;\n"
        "}\n";
    typedef struct Item
    {
        Uint32 a;
        Uint32 b;
        Uint32 c;
    } Item;
    const ShaderResources resources = { 0, 0, 1, 0, 1, 0 };
    const Item input_items[4] = {
        { 10u, 20u, 30u },
        { 100u, 200u, 300u },
        { 1000u, 2000u, 3000u },
        { 10000u, 20000u, 30000u }
    };
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *raw_buffer;
    SDL_GPUBuffer *src_buffer;
    SDL_GPUBuffer *dst_buffer;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUComputePass *pass;
    SDL_GPUStorageBufferReadWriteBinding rw_binding;
    SDL_PropertiesID props;
    Item results[4];
    int i;

    /* Default (property omitted): raw ByteAddressBuffer / RWByteAddressBuffer views. */
    SDL_zero(buffer_view_check);
    raw_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 64);
    CHECK_INT(buffer_view_check.srv_count, 1);
    CHECK_INT(buffer_view_check.uav_count, 1);
    CHECK_INT(buffer_view_check.last_srv.Format, DXGI_FORMAT_R32_TYPELESS);
    CHECK_INT(buffer_view_check.last_srv.Buffer.Flags, D3D12_BUFFER_SRV_FLAG_RAW);
    CHECK_INT(buffer_view_check.last_srv.Buffer.StructureByteStride, 0);
    CHECK_INT(buffer_view_check.last_srv.Buffer.NumElements, 16);
    CHECK_INT(buffer_view_check.last_uav.Format, DXGI_FORMAT_R32_TYPELESS);
    CHECK_INT(buffer_view_check.last_uav.Buffer.Flags, D3D12_BUFFER_UAV_FLAG_RAW);
    CHECK_INT(buffer_view_check.last_uav.Buffer.StructureByteStride, 0);
    CHECK_INT(buffer_view_check.last_uav.Buffer.NumElements, 16);
    SDL_ReleaseGPUBuffer(device, raw_buffer);

    /* Reject negative, oversized, or non-dividing StructureByteStride values. */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
    info.size = sizeof(input_items);
    info.props = props;

    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_GPU_BUFFER_CREATE_D3D12_STRUCTURE_BYTE_STRIDE_NUMBER, -12));
    CHECK(SDL_CreateGPUBuffer(device, &info) == NULL);

    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_GPU_BUFFER_CREATE_D3D12_STRUCTURE_BYTE_STRIDE_NUMBER, (Sint64)sizeof(input_items) + 12));
    CHECK(SDL_CreateGPUBuffer(device, &info) == NULL);

    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_GPU_BUFFER_CREATE_D3D12_STRUCTURE_BYTE_STRIDE_NUMBER, 20));
    CHECK(SDL_CreateGPUBuffer(device, &info) == NULL);

    /* Valid 12-byte (non-power-of-two) structured SRV and UAV views. */
    REQUIRE(SDL_SetNumberProperty(props, SDL_PROP_GPU_BUFFER_CREATE_D3D12_STRUCTURE_BYTE_STRIDE_NUMBER, sizeof(Item)));
    SDL_zero(buffer_view_check);
    src_buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(src_buffer != NULL);
    CHECK_INT(buffer_view_check.srv_count, 1);
    CHECK_INT(buffer_view_check.last_srv.Format, DXGI_FORMAT_UNKNOWN);
    CHECK_INT(buffer_view_check.last_srv.Buffer.Flags, D3D12_BUFFER_SRV_FLAG_NONE);
    CHECK_INT(buffer_view_check.last_srv.Buffer.StructureByteStride, sizeof(Item));
    CHECK_INT(buffer_view_check.last_srv.Buffer.NumElements, 4);

    info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
    dst_buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(dst_buffer != NULL);
    CHECK_INT(buffer_view_check.uav_count, 1);
    CHECK_INT(buffer_view_check.last_uav.Format, DXGI_FORMAT_UNKNOWN);
    CHECK_INT(buffer_view_check.last_uav.Buffer.Flags, D3D12_BUFFER_UAV_FLAG_NONE);
    CHECK_INT(buffer_view_check.last_uav.Buffer.StructureByteStride, sizeof(Item));
    CHECK_INT(buffer_view_check.last_uav.Buffer.NumElements, 4);

    UploadToBuffer(device, src_buffer, input_items, sizeof(input_items));
    pipeline = CreateComputePipeline(device, compute_source, resources);

    /* Run two compute passes in one command buffer, cycling dst_buffer on the second pass to verify cycled structured views. */
    commands = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(commands != NULL);
    for (i = 0; i < 2; ++i) {
        SDL_zero(rw_binding);
        rw_binding.buffer = dst_buffer;
        rw_binding.cycle = (i == 1);
        pass = SDL_BeginGPUComputePass(commands, NULL, 0, &rw_binding, 1);
        SDL_BindGPUComputePipeline(pass, pipeline);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &src_buffer, 1);
        SDL_DispatchGPUCompute(pass, 4, 1, 1);
        SDL_EndGPUComputePass(pass);
    }
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));

    /* Cycling dst_buffer must have created a second structured UAV with the same stride. */
    CHECK_INT(buffer_view_check.uav_count, 2);
    CHECK_INT(buffer_view_check.last_uav.Format, DXGI_FORMAT_UNKNOWN);
    CHECK_INT(buffer_view_check.last_uav.Buffer.Flags, D3D12_BUFFER_UAV_FLAG_NONE);
    CHECK_INT(buffer_view_check.last_uav.Buffer.StructureByteStride, sizeof(Item));
    CHECK_INT(buffer_view_check.last_uav.Buffer.NumElements, 4);

    SDL_zeroa(results);
    ReadValues(device, dst_buffer, (Uint32)(SDL_arraysize(results) * (sizeof(Item) / sizeof(Uint32))), (Uint32 *)results);
    for (i = 0; i < 4; ++i) {
        const Item *expected = &input_items[(i + 1) & 3];
        CHECK_INT(results[i].a, expected->a + 1u);
        CHECK_INT(results[i].b, expected->b + 2u);
        CHECK_INT(results[i].c, expected->c + 3u);
    }
    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, dst_buffer);
    SDL_ReleaseGPUBuffer(device, src_buffer);
    SDL_DestroyProperties(props);
    DestroyDevice(device);
}

/* Bounded waits on D3D12 fences respect timeoutMS for 0, positive, and infinite waits. */
static void wait_for_fences_timeout(void)
{
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    ID3D12Fence *gate = CreateFence(renderer);
    ID3D12Fence *progress = CreateFence(renderer);
    SDL_GPUFence *fences[2];

    /* Gate the WARP command queue so fences[0] completes at gate==1 and fences[1] at gate==2. */
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 1)));
    fences[0] = SubmitAndAcquireFence(device);
    REQUIRE(fences[0] != NULL);
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Signal(renderer->commandQueue, progress, 1)));
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(renderer->commandQueue, gate, 2)));
    fences[1] = SubmitAndAcquireFence(device);
    REQUIRE(fences[1] != NULL);

    /* Non-blocking (0ms) and short bounded (20ms) waits time out cleanly with empty SDL_GetError(). */
    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 0));
    CHECK(*SDL_GetError() == '\0');

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, false, fences, 2, 20));
    CHECK(*SDL_GetError() == '\0');

    /* Release gate 1 -> fences[0] completes while fences[1] remains blocked. */
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 1)));
    REQUIRE(SUCCEEDED(ID3D12Fence_SetEventOnCompletion(progress, 1, NULL)));

    CHECK(SDL_WaitForGPUFencesTimeout(device, false, fences, 2, 1000));
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, &fences[0], 1, 0));

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 20));
    CHECK(*SDL_GetError() == '\0');

    /* Release gate 2 -> both fences complete with bounded and infinite waits. */
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 2)));
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 5000));
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, fences, 2, -1));
    CHECK(SDL_QueryGPUFence(device, fences[0]));
    CHECK(SDL_QueryGPUFence(device, fences[1]));

    SDL_ReleaseGPUFence(device, fences[0]);
    SDL_ReleaseGPUFence(device, fences[1]);
    ID3D12Fence_Release(gate);
    ID3D12Fence_Release(progress);
    DestroyDevice(device);
}

static void pipeline_cache_roundtrip(void)
{
    static const char vertex_source[] =
        "float4 main(uint id : SV_VertexID) : SV_Position {\n"
        "    float2 pos[3] = { float2(-1, -1), float2(-1, 3), float2(3, -1) };\n"
        "    return float4(pos[id], 0, 1);\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0 {\n"
        "    return float4(0.25, 0.5, 0.75, 1.0);\n"
        "}\n";
    static const char compute_source[] =
        "RWByteAddressBuffer dst : register(u0, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID) {\n"
        "    dst.Store(0, 0xCAFEBABEu);\n"
        "}\n";
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUPipelineCache *cache1;
    SDL_GPUPipelineCache *cache2;
    SDL_GPUPipelineCache *bad_cache;
    SDL_GPUPipelineCacheCreateInfo cache_info;
    SDL_PropertiesID props;
    ShaderResources empty_res;
    SDL_GPUShader *v_shader;
    SDL_GPUShader *f_shader;
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo gfx_info;
    SDL_GPUGraphicsPipeline *gfx_pipe1;
    SDL_GPUGraphicsPipeline *gfx_pipe2;
    ID3DBlob *cs_blob;
    SDL_GPUComputePipelineCreateInfo cmp_info;
    SDL_GPUComputePipeline *cmp_pipe1;
    SDL_GPUComputePipeline *cmp_pipe2;
    SDL_GPUTexture *color_tex;
    SDL_GPUBuffer *dst_buf;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUColorTargetInfo color_target;
    SDL_GPURenderPass *rpass;
    SDL_GPUStorageBufferReadWriteBinding rw_binding;
    SDL_GPUComputePass *cpass;
    void *blob = NULL;
    size_t blob_size = 0;
    Uint32 compute_val = 0;
    Uint32 pixel_val = 0;

    SDL_zero(empty_res);
    cache1 = SDL_CreateGPUPipelineCache(device, NULL);
    REQUIRE(cache1 != NULL);

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache1));
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache1));

    v_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, empty_res);
    f_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, empty_res);

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(gfx_info);
    gfx_info.vertex_shader = v_shader;
    gfx_info.fragment_shader = f_shader;
    gfx_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    gfx_info.target_info.color_target_descriptions = &target;
    gfx_info.target_info.num_color_targets = 1;
    gfx_info.props = props;

    gfx_pipe1 = SDL_CreateGPUGraphicsPipeline(device, &gfx_info);
    REQUIRE(gfx_pipe1 != NULL);

    cs_blob = CompileShader(compute_source, "cs_5_1");
    SDL_zero(cmp_info);
    cmp_info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(cs_blob);
    cmp_info.code_size = ID3D10Blob_GetBufferSize(cs_blob);
    cmp_info.entrypoint = "main";
    cmp_info.format = SDL_GPU_SHADERFORMAT_DXBC;
    cmp_info.num_readwrite_storage_buffers = 1;
    cmp_info.threadcount_x = cmp_info.threadcount_y = cmp_info.threadcount_z = 1;
    cmp_info.props = props;

    cmp_pipe1 = SDL_CreateGPUComputePipeline(device, &cmp_info);
    REQUIRE(cmp_pipe1 != NULL);

    /* Serialize populated D3D12 pipeline library */
    CHECK(((D3D12PipelineCache *)cache1)->library != NULL);
    blob = SDL_GetGPUPipelineCacheData(device, cache1, &blob_size);
    REQUIRE(blob != NULL);
    CHECK(blob_size > SDL_GPU_PIPELINECACHE_HEADER_SIZE);

    /* Release first cache BEFORE reloading from blob to verify self-contained backingBlob ownership */
    SDL_ReleaseGPUPipelineCache(device, cache1);

    /* Reload into a fresh cache and verify graphics + compute pipeline creation & live execution */
    SDL_zero(cache_info);
    cache_info.initial_data = blob;
    cache_info.initial_data_size = blob_size;
    cache2 = SDL_CreateGPUPipelineCache(device, &cache_info);
    REQUIRE(cache2 != NULL);
    CHECK(((D3D12PipelineCache *)cache2)->library != NULL);
    CHECK(((D3D12PipelineCache *)cache2)->backingBlob != NULL);
    CHECK_INT((int)((D3D12PipelineCache *)cache2)->backingBlobSize, (int)(blob_size - SDL_GPU_PIPELINECACHE_HEADER_SIZE));

    /* Free caller's blob immediately to prove D3D12PipelineCache owns its backing copy */
    SDL_free(blob);
    blob = NULL;

    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache2));
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache2));

    gfx_pipe2 = SDL_CreateGPUGraphicsPipeline(device, &gfx_info);
    REQUIRE(gfx_pipe2 != NULL);
    cmp_pipe2 = SDL_CreateGPUComputePipeline(device, &cmp_info);
    REQUIRE(cmp_pipe2 != NULL);

    /* Execute the cache-loaded graphics and compute pipelines on WARP and verify exact output */
    color_tex = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1, 1);
    dst_buf = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 16);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    SDL_zero(color_target);
    color_target.texture = color_tex;
    color_target.load_op = SDL_GPU_LOADOP_CLEAR;
    color_target.store_op = SDL_GPU_STOREOP_STORE;
    rpass = SDL_BeginGPURenderPass(cmd, &color_target, 1, NULL);
    SDL_BindGPUGraphicsPipeline(rpass, gfx_pipe2);
    SDL_DrawGPUPrimitives(rpass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(rpass);

    SDL_zero(rw_binding);
    rw_binding.buffer = dst_buf;
    cpass = SDL_BeginGPUComputePass(cmd, NULL, 0, &rw_binding, 1);
    SDL_BindGPUComputePipeline(cpass, cmp_pipe2);
    SDL_DispatchGPUCompute(cpass, 1, 1, 1);
    SDL_EndGPUComputePass(cpass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));

    pixel_val = ReadTexture(device, color_tex, 0, 0);
    CHECK((pixel_val & 0xFFu) >= 63u && (pixel_val & 0xFFu) <= 65u);
    CHECK(((pixel_val >> 8) & 0xFFu) >= 127u && ((pixel_val >> 8) & 0xFFu) <= 129u);
    CHECK(((pixel_val >> 16) & 0xFFu) >= 190u && ((pixel_val >> 16) & 0xFFu) <= 192u);
    CHECK_INT((int)((pixel_val >> 24) & 0xFFu), 255);

    ReadValues(device, dst_buf, 1, &compute_val);
    CHECK_INT((int)compute_val, (int)0xCAFEBABEu);

    /* Corrupted / truncated blob must safely fall back to an empty cache without error */
    {
        Uint8 garbage[96];
        SDL_memset(garbage, 0xA5, sizeof(garbage));
        SDL_zero(cache_info);
        cache_info.initial_data = garbage;
        cache_info.initial_data_size = sizeof(garbage);
        bad_cache = SDL_CreateGPUPipelineCache(device, &cache_info);
        REQUIRE(bad_cache != NULL);
        SDL_ReleaseGPUPipelineCache(device, bad_cache);
    }

    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    SDL_ReleaseGPUBuffer(device, dst_buf);
    SDL_ReleaseGPUTexture(device, color_tex);
    SDL_ReleaseGPUComputePipeline(device, cmp_pipe2);
    SDL_ReleaseGPUComputePipeline(device, cmp_pipe1);
    SDL_ReleaseGPUGraphicsPipeline(device, gfx_pipe2);
    SDL_ReleaseGPUGraphicsPipeline(device, gfx_pipe1);
    SDL_ReleaseGPUShader(device, v_shader);
    SDL_ReleaseGPUShader(device, f_shader);
    ID3D10Blob_Release(cs_blob);
    SDL_DestroyProperties(props);
    SDL_ReleaseGPUPipelineCache(device, cache2);
    DestroyDevice(device);
}

static void shared_dxgi_textures(void)
{
    static const IID kIID_IDXGIResource = { 0x035f3ab4, 0x482e, 0x4e50, { 0xb4, 0x1f, 0x8a, 0x7f, 0x8b, 0xd8, 0x96, 0x0b } };
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUTextureCreateInfo tex_info;
    SDL_GPUTexture *gpu_tex = NULL;

    REQUIRE(props != 0);
    SDL_zero(tex_info);
    tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tex_info.width = 4;
    tex_info.height = 4;
    tex_info.layer_count_or_depth = 1;
    tex_info.num_levels = 1;
    tex_info.props = props;

    /* 1. Invalid shared handle must fail cleanly without leaking or device removal */
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_DXGI_SHARED_HANDLE_POINTER, (void *)(uintptr_t)0x12345678));
    CHECK(SDL_CreateGPUTexture(device, &tex_info) == NULL);
    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));

    /* 2. Non-keyed-mutex D3D12 NT shared handle (CEF / D3D12 interop path) */
    {
        D3D12_HEAP_PROPERTIES heap_props;
        D3D12_RESOURCE_DESC res_desc;
        ID3D12Resource *shared_res = NULL;
        HANDLE nt_handle = NULL;
        HRESULT hr;
        Uint32 pixels[16];
        SDL_GPUTransferBufferCreateInfo tb_info;
        SDL_GPUTransferBuffer *tb;
        void *mapped;
        SDL_GPUCommandBuffer *cmd;
        SDL_GPUCopyPass *cpass;
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;

        SDL_zero(heap_props);
        heap_props.Type = D3D12_HEAP_TYPE_DEFAULT;
        SDL_zero(res_desc);
        res_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        res_desc.Width = 4;
        res_desc.Height = 4;
        res_desc.DepthOrArraySize = 1;
        res_desc.MipLevels = 1;
        res_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        res_desc.SampleDesc.Count = 1;
        res_desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        res_desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;

        hr = ID3D12Device_CreateCommittedResource(
            renderer->device,
            &heap_props,
            D3D12_HEAP_FLAG_SHARED,
            &res_desc,
            D3D12_RESOURCE_STATE_COMMON,
            NULL,
            D3D_GUID(D3D_IID_ID3D12Resource),
            (void **)&shared_res);
        REQUIRE(SUCCEEDED(hr) && shared_res != NULL);

        hr = ID3D12Device_CreateSharedHandle(
            renderer->device,
            (ID3D12DeviceChild *)shared_res,
            NULL,
            GENERIC_ALL,
            NULL,
            &nt_handle);
        REQUIRE(SUCCEEDED(hr) && nt_handle != NULL);

        REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_DXGI_SHARED_HANDLE_POINTER, nt_handle));
        gpu_tex = SDL_CreateGPUTexture(device, &tex_info);
        REQUIRE(gpu_tex != NULL);
        CHECK(!((D3D12TextureContainer *)gpu_tex)->canBeCycled);
        CHECK(((D3D12TextureContainer *)gpu_tex)->activeTexture->isShared);

        /* Upload and read back pixels through the imported NT shared texture */
        for (int i = 0; i < 16; ++i) {
            pixels[i] = 0xFF336699u;
        }
        SDL_zero(tb_info);
        tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tb_info.size = sizeof(pixels);
        tb = SDL_CreateGPUTransferBuffer(device, &tb_info);
        REQUIRE(tb != NULL);
        mapped = SDL_MapGPUTransferBuffer(device, tb, false);
        REQUIRE(mapped != NULL);
        SDL_memcpy(mapped, pixels, sizeof(pixels));
        SDL_UnmapGPUTransferBuffer(device, tb);

        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);
        cpass = SDL_BeginGPUCopyPass(cmd);
        SDL_zero(src);
        src.transfer_buffer = tb;
        SDL_zero(dst);
        dst.texture = gpu_tex;
        dst.w = 4;
        dst.h = 4;
        dst.d = 1;
        SDL_UploadToGPUTexture(cpass, &src, &dst, false);
        SDL_EndGPUCopyPass(cpass);
        REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));

        CHECK_INT((int)ReadTexture(device, gpu_tex, 0, 0), (int)0xFF336699u);

        SDL_ReleaseGPUTransferBuffer(device, tb);
        SDL_ReleaseGPUTexture(device, gpu_tex);
        gpu_tex = NULL;
        CloseHandle(nt_handle);
        ID3D12Resource_Release(shared_res);
    }

    /* 3. D3D11 D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX texture -> SDL_GPU D3D12 import & teardown */
    {
        SDL_SharedObject *d3d11_lib = SDL_LoadObject("d3d11.dll");
        if (d3d11_lib != NULL) {
            PFN_D3D11_CREATE_DEVICE pCreateD3D11 = (PFN_D3D11_CREATE_DEVICE)SDL_LoadFunction(d3d11_lib, "D3D11CreateDevice");
            if (pCreateD3D11 != NULL) {
                ID3D11Device *d3d11_dev = NULL;
                ID3D11DeviceContext *d3d11_ctx = NULL;
                D3D_FEATURE_LEVEL fl;
                HRESULT hr = pCreateD3D11(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d3d11_dev, &fl, &d3d11_ctx);
                if (SUCCEEDED(hr) && d3d11_dev != NULL) {
                    D3D11_TEXTURE2D_DESC d11_desc;
                    D3D11_SUBRESOURCE_DATA init_data;
                    Uint32 init_pixels[16];
                    ID3D11Texture2D *d11_tex = NULL;
                    IDXGIResource *dxgi_res = NULL;
                    IDXGIKeyedMutex *km = NULL;
                    HANDLE shared_handle = NULL;

                    for (int i = 0; i < 16; ++i) {
                        init_pixels[i] = 0xFF4488CCu;
                    }
                    SDL_zero(d11_desc);
                    d11_desc.Width = 4;
                    d11_desc.Height = 4;
                    d11_desc.MipLevels = 1;
                    d11_desc.ArraySize = 1;
                    d11_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    d11_desc.SampleDesc.Count = 1;
                    d11_desc.Usage = D3D11_USAGE_DEFAULT;
                    d11_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    d11_desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

                    SDL_zero(init_data);
                    init_data.pSysMem = init_pixels;
                    init_data.SysMemPitch = 4 * sizeof(Uint32);

                    hr = ID3D11Device_CreateTexture2D(d3d11_dev, &d11_desc, &init_data, &d11_tex);
                    REQUIRE(SUCCEEDED(hr) && d11_tex != NULL);

                    hr = ID3D11Texture2D_QueryInterface(d11_tex, &kIID_IDXGIResource, (void **)&dxgi_res);
                    REQUIRE(SUCCEEDED(hr) && dxgi_res != NULL);
                    hr = IDXGIResource_GetSharedHandle(dxgi_res, &shared_handle);
                    REQUIRE(SUCCEEDED(hr) && shared_handle != NULL);

                    hr = ID3D11Texture2D_QueryInterface(d11_tex, D3D_GUID(D3D_IID_IDXGIKeyedMutex), (void **)&km);
                    REQUIRE(SUCCEEDED(hr) && km != NULL);
                    REQUIRE(IDXGIKeyedMutex_AcquireSync(km, 0, INFINITE) == S_OK);
                    ID3D11DeviceContext_Flush(d3d11_ctx);
                    REQUIRE(IDXGIKeyedMutex_ReleaseSync(km, 0) == S_OK);
                    IDXGIKeyedMutex_Release(km);

                    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_DXGI_SHARED_HANDLE_POINTER, shared_handle));
                    gpu_tex = SDL_CreateGPUTexture(device, &tex_info);
                    REQUIRE(gpu_tex != NULL);
                    CHECK(((D3D12TextureContainer *)gpu_tex)->activeTexture->keyed_mutex != NULL);
                    CHECK_INT((int)ReadTexture(device, gpu_tex, 0, 0), (int)0xFF4488CCu);

                    /* Release gpu_tex right before DestroyDevice so pending destroy runs during renderer teardown (UAF regression test) */
                    SDL_ReleaseGPUTexture(device, gpu_tex);
                    gpu_tex = NULL;

                    IDXGIResource_Release(dxgi_res);
                    ID3D11Texture2D_Release(d11_tex);
                    ID3D11DeviceContext_Release(d3d11_ctx);
                    ID3D11Device_Release(d3d11_dev);
                }
            }
            SDL_UnloadObject(d3d11_lib);
        }
    }

    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));
    SDL_DestroyProperties(props);
    DestroyDevice(device);
}

static volatile Uint8 g_stack_sink = 0;

static void dirty_stack_with_byte(Uint8 fill)
{
    volatile Uint8 scratch[4096];
    for (size_t i = 0; i < sizeof(scratch); ++i) {
        scratch[i] = fill;
    }
    g_stack_sink = scratch[fill];
}

typedef struct ConcurrentCacheThreadArgs
{
    SDL_GPUDevice *device;
    SDL_GPUPipelineCache *cache;
    SDL_GPUShader *v_shader;
    SDL_GPUShader *f_shader;
    const Uint8 *cs_code;
    size_t cs_size;
    int worker_id;
    bool ok;
} ConcurrentCacheThreadArgs;

static int SDLCALL concurrent_pipeline_cache_worker(void *userdata)
{
    ConcurrentCacheThreadArgs *args = (ConcurrentCacheThreadArgs *)userdata;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo gfx_info;
    SDL_GPUComputePipelineCreateInfo cmp_info;

    args->ok = false;
    if (props == 0 ||
        !SDL_SetPointerProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_PIPELINE_CACHE_POINTER, args->cache) ||
        !SDL_SetPointerProperty(props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_PIPELINE_CACHE_POINTER, args->cache)) {
        if (props != 0) {
            SDL_DestroyProperties(props);
        }
        return 1;
    }

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    target.blend_state.enable_blend = (args->worker_id & 1) != 0;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_zero(gfx_info);
    gfx_info.vertex_shader = args->v_shader;
    gfx_info.fragment_shader = args->f_shader;
    gfx_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    gfx_info.target_info.color_target_descriptions = &target;
    gfx_info.target_info.num_color_targets = 1;
    gfx_info.props = props;

    SDL_zero(cmp_info);
    cmp_info.code = args->cs_code;
    cmp_info.code_size = args->cs_size;
    cmp_info.entrypoint = "main";
    cmp_info.format = SDL_GPU_SHADERFORMAT_DXBC;
    cmp_info.num_readwrite_storage_buffers = 1;
    cmp_info.threadcount_x = cmp_info.threadcount_y = cmp_info.threadcount_z = 1;
    cmp_info.props = props;

    for (int iter = 0; iter < 6; ++iter) {
        SDL_GPUGraphicsPipeline *gp;
        SDL_GPUComputePipeline *cp;
        void *snap;
        size_t snap_size = 0;

        dirty_stack_with_byte((Uint8)(0x30 + args->worker_id * 17 + iter));
        gp = SDL_CreateGPUGraphicsPipeline(args->device, &gfx_info);
        if (!gp) {
            SDL_DestroyProperties(props);
            return 1;
        }
        cp = SDL_CreateGPUComputePipeline(args->device, &cmp_info);
        if (!cp) {
            SDL_ReleaseGPUGraphicsPipeline(args->device, gp);
            SDL_DestroyProperties(props);
            return 1;
        }
        snap = SDL_GetGPUPipelineCacheData(args->device, args->cache, &snap_size);
        if (!snap || snap_size <= SDL_GPU_PIPELINECACHE_HEADER_SIZE) {
            SDL_free(snap);
            SDL_ReleaseGPUComputePipeline(args->device, cp);
            SDL_ReleaseGPUGraphicsPipeline(args->device, gp);
            SDL_DestroyProperties(props);
            return 1;
        }
        SDL_free(snap);
        SDL_ReleaseGPUComputePipeline(args->device, cp);
        SDL_ReleaseGPUGraphicsPipeline(args->device, gp);
    }

    SDL_DestroyProperties(props);
    args->ok = true;
    return 0;
}

static void pipeline_cache_determinism_and_concurrency(void)
{
    static const char vertex_source[] =
        "float4 main(uint id : SV_VertexID) : SV_Position {\n"
        "    float2 pos[3] = { float2(-1, -1), float2(-1, 3), float2(3, -1) };\n"
        "    return float4(pos[id], 0, 1);\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0 {\n"
        "    return float4(0.5, 0.25, 0.75, 1.0);\n"
        "}\n";
    static const char compute_source[] =
        "RWByteAddressBuffer dst : register(u0, space1);\n"
        "[numthreads(1, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID) {\n"
        "    dst.Store(0, 0x12345678u);\n"
        "}\n";
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_GPUPipelineCache *cache1;
    SDL_GPUPipelineCache *cache2;
    SDL_GPUPipelineCacheCreateInfo cache_info;
    SDL_PropertiesID props;
    ShaderResources empty_res;
    SDL_GPUShader *v_shader;
    SDL_GPUShader *f_shader;
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo gfx_info;
    SDL_GPUGraphicsPipeline *gfx_pipe1;
    ID3DBlob *cs_blob;
    void *blob = NULL;
    size_t blob_size = 0;

    SDL_zero(empty_res);
    cache1 = SDL_CreateGPUPipelineCache(device, NULL);
    REQUIRE(cache1 != NULL);

    /* 1. Verify persistent fingerprint uses stable hardware/driver IDs, NOT ephemeral per-boot AdapterLuid */
    if (renderer->adapter != NULL) {
        DXGI_ADAPTER_DESC1 ad;
        Uint8 *fp = ((D3D12PipelineCache *)cache1)->fingerprint;
        SDL_zero(ad);
        REQUIRE(SUCCEEDED(IDXGIAdapter1_GetDesc1(renderer->adapter, &ad)));
        CHECK_INT((int)SDL_GPU_ReadU32LE(fp + 0), (int)ad.VendorId);
        CHECK_INT((int)SDL_GPU_ReadU32LE(fp + 4), (int)ad.DeviceId);
        CHECK_INT((int)SDL_GPU_ReadU32LE(fp + 8), (int)ad.SubSysId);
        CHECK_INT((int)SDL_GPU_ReadU32LE(fp + 12), (int)ad.Revision);
    }

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache1));

    v_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, empty_res);
    f_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, empty_res);

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(gfx_info);
    gfx_info.vertex_shader = v_shader;
    gfx_info.fragment_shader = f_shader;
    gfx_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    gfx_info.target_info.color_target_descriptions = &target;
    gfx_info.target_info.num_color_targets = 1;
    gfx_info.props = props;

    /* 2. Dirty stack with 0xAA, create graphics pipeline, serialize, reload, dirty stack with 0x55,
     *    and assert DIRECT ID3D12PipelineLibrary_LoadGraphicsPipeline cache HIT (catches uninitialized
     *    padding bytes in D3D12_RENDER_TARGET_BLEND_DESC hashing). */
    dirty_stack_with_byte(0xAA);
    gfx_pipe1 = SDL_CreateGPUGraphicsPipeline(device, &gfx_info);
    REQUIRE(gfx_pipe1 != NULL);

    blob = SDL_GetGPUPipelineCacheData(device, cache1, &blob_size);
    REQUIRE(blob != NULL);
    CHECK(blob_size > SDL_GPU_PIPELINECACHE_HEADER_SIZE);

    SDL_zero(cache_info);
    cache_info.initial_data = blob;
    cache_info.initial_data_size = blob_size;
    cache2 = SDL_CreateGPUPipelineCache(device, &cache_info);
    REQUIRE(cache2 != NULL);
    REQUIRE(((D3D12PipelineCache *)cache2)->library != NULL);
    SDL_free(blob);

    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc;
        D3D12Shader *vs = (D3D12Shader *)v_shader;
        D3D12Shader *fs = (D3D12Shader *)f_shader;
        wchar_t key1[36];
        ID3D12PipelineState *loadedPso = NULL;
        HRESULT hr;

        dirty_stack_with_byte(0x55);
        SDL_zero(psoDesc);
        psoDesc.VS.pShaderBytecode = vs->bytecode;
        psoDesc.VS.BytecodeLength = vs->bytecodeSize;
        psoDesc.PS.pShaderBytecode = fs->bytecode;
        psoDesc.PS.BytecodeLength = fs->bytecodeSize;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        D3D12_INTERNAL_ConvertRasterizerState(gfx_info.rasterizer_state, &psoDesc.RasterizerState);
        dirty_stack_with_byte(0x55);
        D3D12_INTERNAL_ConvertBlendState(&gfx_info, &psoDesc.BlendState);
        D3D12_INTERNAL_ConvertDepthStencilState(gfx_info.depth_stencil_state, &psoDesc.DepthStencilState);
        psoDesc.SampleMask = 0xFFFFFFFF;
        psoDesc.SampleDesc.Count = 1;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.pRootSignature = ((D3D12GraphicsPipeline *)gfx_pipe1)->rootSignature->handle;

        D3D12_INTERNAL_ComputeGraphicsPSOKey(vs, fs, &psoDesc, key1);
        hr = ID3D12PipelineLibrary_LoadGraphicsPipeline(
            ((D3D12PipelineCache *)cache2)->library,
            key1,
            &psoDesc,
            D3D_GUID(D3D_IID_ID3D12PipelineState),
            (void **)&loadedPso);
        CHECK(SUCCEEDED(hr) && loadedPso != NULL);
        if (loadedPso) {
            ID3D12PipelineState_Release(loadedPso);
        }
    }

    /* 3. Concurrent multi-threaded graphics + compute PSO creation & serialization on same cache */
    cs_blob = CompileShader(compute_source, "cs_5_1");
    {
        SDL_Thread *threads[4];
        ConcurrentCacheThreadArgs args[4];
        for (int i = 0; i < 4; ++i) {
            args[i].device = device;
            args[i].cache = cache2;
            args[i].v_shader = v_shader;
            args[i].f_shader = f_shader;
            args[i].cs_code = (const Uint8 *)ID3D10Blob_GetBufferPointer(cs_blob);
            args[i].cs_size = ID3D10Blob_GetBufferSize(cs_blob);
            args[i].worker_id = i;
            args[i].ok = false;
            threads[i] = SDL_CreateThread(concurrent_pipeline_cache_worker, "d3d12_pcache", &args[i]);
            REQUIRE(threads[i] != NULL);
        }
        for (int i = 0; i < 4; ++i) {
            int status = -1;
            SDL_WaitThread(threads[i], &status);
            CHECK_INT(status, 0);
            CHECK(args[i].ok);
        }
    }

    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));
    ID3D10Blob_Release(cs_blob);
    SDL_ReleaseGPUGraphicsPipeline(device, gfx_pipe1);
    SDL_ReleaseGPUShader(device, v_shader);
    SDL_ReleaseGPUShader(device, f_shader);
    SDL_DestroyProperties(props);
    SDL_ReleaseGPUPipelineCache(device, cache2);
    SDL_ReleaseGPUPipelineCache(device, cache1);
    DestroyDevice(device);
}

static void shared_dxgi_nv12_plane_slice(void)
{
    SDL_GPUDevice *device = CreateDevice();
    D3D12Renderer *renderer = (D3D12Renderer *)device->driverData;
    SDL_PropertiesID props = SDL_CreateProperties();
    D3D12_HEAP_PROPERTIES heap_props;
    D3D12_RESOURCE_DESC res_desc;
    ID3D12Resource *nv12_res = NULL;
    HANDLE nt_handle = NULL;
    HRESULT hr;
    SDL_GPUTextureCreateInfo y_info;
    SDL_GPUTextureCreateInfo uv_info;
    SDL_GPUTexture *y_tex = NULL;
    SDL_GPUTexture *uv_tex = NULL;

    REQUIRE(props != 0);
    SDL_zero(heap_props);
    heap_props.Type = D3D12_HEAP_TYPE_DEFAULT;
    SDL_zero(res_desc);
    res_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    res_desc.Width = 4;
    res_desc.Height = 4;
    res_desc.DepthOrArraySize = 1;
    res_desc.MipLevels = 1;
    res_desc.Format = DXGI_FORMAT_NV12;
    res_desc.SampleDesc.Count = 1;
    res_desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    res_desc.Flags = D3D12_RESOURCE_FLAG_NONE;

    hr = ID3D12Device_CreateCommittedResource(
        renderer->device,
        &heap_props,
        D3D12_HEAP_FLAG_SHARED,
        &res_desc,
        D3D12_RESOURCE_STATE_COMMON,
        NULL,
        D3D_GUID(D3D_IID_ID3D12Resource),
        (void **)&nv12_res);
    REQUIRE(SUCCEEDED(hr) && nv12_res != NULL);

    hr = ID3D12Device_CreateSharedHandle(
        renderer->device,
        (ID3D12DeviceChild *)nv12_res,
        NULL,
        GENERIC_ALL,
        NULL,
        &nt_handle);
    REQUIRE(SUCCEEDED(hr) && nt_handle != NULL);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_DXGI_SHARED_HANDLE_POINTER, nt_handle));

    /* Incompatible mip count, 3D dimension, or missing RTV flag must be rejected cleanly */
    {
        SDL_GPUTextureCreateInfo bad_info;
        SDL_GPUTexture *bad_tex;
        SDL_zero(bad_info);
        bad_info.type = SDL_GPU_TEXTURETYPE_2D;
        bad_info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        bad_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        bad_info.width = 4;
        bad_info.height = 4;
        bad_info.layer_count_or_depth = 1;
        bad_info.num_levels = 3;
        bad_info.props = props;
        bad_tex = SDL_CreateGPUTexture(device, &bad_info);
        CHECK(bad_tex == NULL);
        if (bad_tex) {
            SDL_ReleaseGPUTexture(device, bad_tex);
        }

        bad_info.type = SDL_GPU_TEXTURETYPE_3D;
        bad_info.num_levels = 1;
        bad_tex = SDL_CreateGPUTexture(device, &bad_info);
        CHECK(bad_tex == NULL);
        if (bad_tex) {
            SDL_ReleaseGPUTexture(device, bad_tex);
        }

        bad_info.type = SDL_GPU_TEXTURETYPE_2D;
        bad_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        bad_tex = SDL_CreateGPUTexture(device, &bad_info);
        CHECK(bad_tex == NULL);
        if (bad_tex) {
            SDL_ReleaseGPUTexture(device, bad_tex);
        }
    }

    SDL_zero(y_info);
    y_info.type = SDL_GPU_TEXTURETYPE_2D;
    y_info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    y_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    y_info.width = 4;
    y_info.height = 4;
    y_info.layer_count_or_depth = 1;
    y_info.num_levels = 1;
    y_info.props = props;

    SDL_zero(uv_info);
    uv_info.type = SDL_GPU_TEXTURETYPE_2D;
    uv_info.format = SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
    uv_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    uv_info.width = 2;
    uv_info.height = 2;
    uv_info.layer_count_or_depth = 1;
    uv_info.num_levels = 1;
    uv_info.props = props;

    y_tex = SDL_CreateGPUTexture(device, &y_info);
    REQUIRE(y_tex != NULL);
    uv_tex = SDL_CreateGPUTexture(device, &uv_info);
    REQUIRE(uv_tex != NULL);

    /* Plane 0 subresource index must be 0; Plane 1 (UV) subresource index must be 1 */
    CHECK_INT((int)((D3D12TextureContainer *)y_tex)->activeTexture->subresources[0].index, 0);
    CHECK_INT((int)((D3D12TextureContainer *)uv_tex)->activeTexture->subresources[0].index, 1);

    /* Upload distinct patterns to Plane 0 (Y = 0x11) and Plane 1 (UV = 0x22, 0x33) and sample both planes in a shader */
    {
        static const char nv12_vs[] =
            "float4 main(uint id : SV_VertexID) : SV_Position {\n"
            "    float2 pos[3] = { float2(-1, -1), float2(-1, 3), float2(3, -1) };\n"
            "    return float4(pos[id], 0, 1);\n"
            "}\n";
        static const char nv12_fs[] =
            "Texture2D<float> yTex : register(t0, space2);\n"
            "Texture2D<float2> uvTex : register(t1, space2);\n"
            "SamplerState samp0 : register(s0, space2);\n"
            "SamplerState samp1 : register(s1, space2);\n"
            "float4 main() : SV_Target0 {\n"
            "    float y = yTex.Sample(samp0, float2(0.5, 0.5));\n"
            "    float2 uv = uvTex.Sample(samp1, float2(0.5, 0.5));\n"
            "    return float4(y, uv.x, uv.y, 1.0);\n"
            "}\n";
        SDL_GPUTransferBufferCreateInfo up_info;
        SDL_GPUTransferBuffer *up_buf;
        Uint8 *mapped;
        SDL_GPUCommandBuffer *cmd;
        SDL_GPUCopyPass *cpass;
        SDL_GPUTextureTransferInfo tinfo;
        SDL_GPUTextureRegion region;
        ShaderResources vs_res, fs_res;
        SDL_GPUShader *vs, *fs;
        SDL_GPUColorTargetDescription ct_desc;
        SDL_GPUGraphicsPipelineCreateInfo pipe_info;
        SDL_GPUGraphicsPipeline *pipe;
        SDL_GPUSamplerCreateInfo samp_info;
        SDL_GPUSampler *samp;
        SDL_GPUTexture *out_tex;
        SDL_GPUColorTargetInfo ct_info;
        SDL_GPUTextureSamplerBinding bindings[2];
        SDL_GPURenderPass *rpass;
        Uint32 px;

        SDL_zero(up_info);
        up_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        up_info.size = 64;
        up_buf = SDL_CreateGPUTransferBuffer(device, &up_info);
        REQUIRE(up_buf != NULL);

        mapped = (Uint8 *)SDL_MapGPUTransferBuffer(device, up_buf, false);
        REQUIRE(mapped != NULL);
        SDL_memset(mapped, 0x11, 16);
        for (int i = 0; i < 4; ++i) {
            mapped[32 + i * 2 + 0] = 0x22;
            mapped[32 + i * 2 + 1] = 0x33;
        }
        SDL_UnmapGPUTransferBuffer(device, up_buf);

        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);
        cpass = SDL_BeginGPUCopyPass(cmd);

        SDL_zero(tinfo);
        tinfo.transfer_buffer = up_buf;
        tinfo.offset = 0;
        SDL_zero(region);
        region.texture = y_tex;
        region.w = 4;
        region.h = 4;
        region.d = 1;
        SDL_UploadToGPUTexture(cpass, &tinfo, &region, false);

        tinfo.offset = 32;
        region.texture = uv_tex;
        region.w = 2;
        region.h = 2;
        region.d = 1;
        SDL_UploadToGPUTexture(cpass, &tinfo, &region, false);

        SDL_EndGPUCopyPass(cpass);
        REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));

        SDL_zero(vs_res);
        SDL_zero(fs_res);
        fs_res.samplers = 2;
        vs = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, nv12_vs, vs_res);
        fs = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, nv12_fs, fs_res);

        SDL_zero(ct_desc);
        ct_desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_zero(pipe_info);
        pipe_info.vertex_shader = vs;
        pipe_info.fragment_shader = fs;
        pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe_info.target_info.color_target_descriptions = &ct_desc;
        pipe_info.target_info.num_color_targets = 1;
        pipe = SDL_CreateGPUGraphicsPipeline(device, &pipe_info);
        REQUIRE(pipe != NULL);

        SDL_zero(samp_info);
        samp = SDL_CreateGPUSampler(device, &samp_info);
        REQUIRE(samp != NULL);
        out_tex = CreateTexture(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1, 1);

        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);
        SDL_zero(ct_info);
        ct_info.texture = out_tex;
        ct_info.load_op = SDL_GPU_LOADOP_CLEAR;
        ct_info.store_op = SDL_GPU_STOREOP_STORE;
        rpass = SDL_BeginGPURenderPass(cmd, &ct_info, 1, NULL);
        SDL_BindGPUGraphicsPipeline(rpass, pipe);
        bindings[0].texture = y_tex;
        bindings[0].sampler = samp;
        bindings[1].texture = uv_tex;
        bindings[1].sampler = samp;
        SDL_BindGPUFragmentSamplers(rpass, 0, bindings, 2);
        SDL_DrawGPUPrimitives(rpass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rpass);
        REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));

        px = ReadTexture(device, out_tex, 0, 0);
        CHECK_INT((int)(px & 0xFFu), 0x11);
        CHECK_INT((int)((px >> 8) & 0xFFu), 0x22);
        CHECK_INT((int)((px >> 16) & 0xFFu), 0x33);
        CHECK_INT((int)((px >> 24) & 0xFFu), 0xFF);

        SDL_ReleaseGPUTexture(device, out_tex);
        SDL_ReleaseGPUSampler(device, samp);
        SDL_ReleaseGPUGraphicsPipeline(device, pipe);
        SDL_ReleaseGPUShader(device, vs);
        SDL_ReleaseGPUShader(device, fs);
        SDL_ReleaseGPUTransferBuffer(device, up_buf);
    }

    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(renderer->device)));
    SDL_ReleaseGPUTexture(device, uv_tex);
    SDL_ReleaseGPUTexture(device, y_tex);
    CloseHandle(nt_handle);
    ID3D12Resource_Release(nv12_res);
    SDL_DestroyProperties(props);
    DestroyDevice(device);
}

static void allowed_frames_in_flight_one_paces_swapchain(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window;
    HWND hwnd;
    D3D12WindowData *windowData;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;
    Uint32 w = 0, h = 0;

    window = SDL_CreateWindow("d3d12-latency", 128, 128, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    hwnd = CreateWindow(TEXT("STATIC"), TEXT(""), WS_OVERLAPPEDWINDOW, 0, 0, 128, 128, NULL, NULL, NULL, NULL);
    REQUIRE(hwnd != NULL);
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));
    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
        DestroyWindow(hwnd);
        SDL_DestroyWindow(window);
        DestroyDevice(device);
        SKIP(SDL_GetError());
    }
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 1));

    windowData = D3D12_INTERNAL_FetchWindowData(window);
    REQUIRE(windowData != NULL);
    CHECK(windowData->usesWaitableObject);
    CHECK(windowData->frameLatencyWaitableObject != NULL);

    /* Present frame 0: frameCounter must wrap mod allowedFramesInFlight (1), keeping slot 0 populated */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &tex, &w, &h));
    REQUIRE(tex != NULL);
    CHECK_INT(w, 128);
    CHECK_INT(h, 128);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(windowData->frameCounter, 0);
    CHECK(windowData->inFlightFences[0] != NULL);
    CHECK(!windowData->frameLatencyWaited);

    /* WaitForGPUSwapchain consumes waitable object signal without double-waiting on Acquire */
    REQUIRE(SDL_WaitForGPUSwapchain(device, window));
    CHECK(windowData->frameLatencyWaited);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, &w, &h));
    REQUIRE(tex != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(windowData->frameCounter, 0);
    CHECK(!windowData->frameLatencyWaited);

    /* Resize preserves waitable swapchain flag cleanly */
    SDL_SetWindowSize(window, 160, 144);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &tex, &w, &h));
    REQUIRE(tex != NULL);
    CHECK(windowData->usesWaitableObject);
    CHECK(windowData->frameLatencyWaitableObject != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));

    /* Switching allowedFramesInFlight to 2 and presenting cycles frameCounter 0 -> 1 */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 2));
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &tex, &w, &h));
    REQUIRE(tex != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(windowData->frameCounter, 1);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    DestroyWindow(hwnd);
    SDL_DestroyWindow(window);
    DestroyDevice(device);
}

static void low_latency_property_pins_dxgi_latency_to_one(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    HWND hwnd;
    D3D12WindowData *windowData;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN, true);

    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    if (!device) {
        SDL_Quit();
        SKIP(SDL_GetError());
    }

    window = SDL_CreateWindow("d3d12-low-latency", 128, 128, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    hwnd = CreateWindow(TEXT("STATIC"), TEXT(""), WS_OVERLAPPEDWINDOW, 0, 0, 128, 128, NULL, NULL, NULL, NULL);
    REQUIRE(hwnd != NULL);
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, hwnd));
    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
        DestroyWindow(hwnd);
        SDL_DestroyWindow(window);
        DestroyDevice(device);
        SKIP(SDL_GetError());
    }

    /* Even with allowedFramesInFlight == 2 (default), low_latency pins DXGI max frame latency to 1 */
    windowData = D3D12_INTERNAL_FetchWindowData(window);
    REQUIRE(windowData != NULL);
    CHECK(windowData->usesWaitableObject);
    CHECK(windowData->frameLatencyWaitableObject != NULL);
    CHECK_INT((int)windowData->maximumFrameLatency, 1);

    /* Raising allowedFramesInFlight to 3 keeps DXGI max frame latency pinned at 1 */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 3));
    CHECK_INT((int)windowData->maximumFrameLatency, 1);

    for (int i = 0; i < 3; ++i) {
        REQUIRE(SDL_WaitForGPUSwapchain(device, window));
        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);
        REQUIRE(SDL_AcquireGPUSwapchainTexture(cmd, window, &tex, NULL, NULL));
        REQUIRE(tex != NULL);
        REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    }

    SDL_ReleaseWindowFromGPUDevice(device, window);
    DestroyWindow(hwnd);
    SDL_DestroyWindow(window);
    DestroyDevice(device);
}

static void gpu_based_validation_property(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *cmd;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_GPU_BASED_VALIDATION_BOOLEAN, true);

    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    if (!device) {
        SDL_Quit();
        SKIP(SDL_GetError());
    }

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "pipeline_with_all_bindings", pipeline_with_all_bindings },
    { "fence_released_early", fence_released_early },
    { "fence_of_failed_submission", fence_of_failed_submission },
    { "render_to_3d_texture_with_mips", render_to_3d_texture_with_mips },
    { "compute_to_3d_texture_with_mips", compute_to_3d_texture_with_mips },
    { "generate_mipmaps_for_slices_and_layers", generate_mipmaps_for_slices_and_layers },
    { "release_during_render_pass", release_during_render_pass },
    { "release_during_compute_pass", release_during_compute_pass },
    { "release_during_copy_pass", release_during_copy_pass },
    { "cancel_during_pass", cancel_during_pass },
    { "full_descriptor_heap", full_descriptor_heap },
    { "new_descriptor_heap_in_render_pass", new_descriptor_heap_in_render_pass },
    { "new_descriptor_heap_in_compute_pass", new_descriptor_heap_in_compute_pass },
    { "vertex_buffer_descriptions_in_any_order", vertex_buffer_descriptions_in_any_order },
    { "destroy_device_with_window_claimed_twice", destroy_device_with_window_claimed_twice },
    { "swapchain_property", swapchain_property },
    { "swapchain_texture_names", swapchain_texture_names },
    { "failed_texture_creation", failed_texture_creation },
    { "serialized_root_signature_released", serialized_root_signature_released },
    { "failed_compute_pipeline_creation", failed_compute_pipeline_creation },
    { "structured_buffer_stride", structured_buffer_stride },
    { "wait_for_fences_timeout", wait_for_fences_timeout },
    { "pipeline_cache_roundtrip", pipeline_cache_roundtrip },
    { "pipeline_cache_determinism_and_concurrency", pipeline_cache_determinism_and_concurrency },
    { "shared_dxgi_textures", shared_dxgi_textures },
    { "shared_dxgi_nv12_plane_slice", shared_dxgi_nv12_plane_slice },
    { "allowed_frames_in_flight_one_paces_swapchain", allowed_frames_in_flight_one_paces_swapchain },
    { "low_latency_property_pins_dxgi_latency_to_one", low_latency_property_pins_dxgi_latency_to_one },
    { "gpu_based_validation_property", gpu_based_validation_property },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
