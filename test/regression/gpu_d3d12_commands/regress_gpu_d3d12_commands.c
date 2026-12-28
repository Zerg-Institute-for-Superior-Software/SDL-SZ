/*
  Records and submits commands with the D3D12 GPU driver. It runs on WARP, the software
  adapter that is part of Windows, so the tests don't depend on the GPU of the machine.
  The driver's source is included here, which allows a test to look at the calls that it
  makes and to decide when the GPU gets to its work.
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

static void CopyDescriptorsSimple(ID3D12Device *device, UINT count, D3D12_CPU_DESCRIPTOR_HANDLE destination, D3D12_CPU_DESCRIPTOR_HANDLE source, D3D12_DESCRIPTOR_HEAP_TYPE type);

#undef ID3D12Device_CopyDescriptorsSimple
#define ID3D12Device_CopyDescriptorsSimple(device, count, destination, source, type) \
    CopyDescriptorsSimple(device, count, destination, source, type)

/* Returned instead of asking for an event when a fence is signaled */
static HRESULT fence_event_error = S_OK;

static HRESULT SetEventOnCompletion(ID3D12Fence *fence, UINT64 value, HANDLE event)
{
    return FAILED(fence_event_error) ? fence_event_error : ID3D12Fence_SetEventOnCompletion(fence, value, event);
}

#undef ID3D12Fence_SetEventOnCompletion
#define ID3D12Fence_SetEventOnCompletion(fence, value, event) SetEventOnCompletion(fence, value, event)

/* If this is set, shaders can only read from textures that they also write to if these have the R32 formats
   that are supported by every GPU. */
static bool only_basic_typed_loads;

static HRESULT CheckFeatureSupport(ID3D12Device *device, D3D12_FEATURE feature, void *data, UINT size)
{
    HRESULT result = ID3D12Device_CheckFeatureSupport(device, feature, data, size);

    if (SUCCEEDED(result) && feature == D3D12_FEATURE_FORMAT_SUPPORT && only_basic_typed_loads) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT *support = (D3D12_FEATURE_DATA_FORMAT_SUPPORT *)data;

        if (support->Format != DXGI_FORMAT_R32_FLOAT && support->Format != DXGI_FORMAT_R32_UINT && support->Format != DXGI_FORMAT_R32_SINT) {
            support->Support2 = (D3D12_FORMAT_SUPPORT2)(support->Support2 & ~D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD);
        }
    }
    return result;
}

#undef ID3D12Device_CheckFeatureSupport
#define ID3D12Device_CheckFeatureSupport(device, feature, data, size) CheckFeatureSupport(device, feature, data, size)

/* Returned instead of creating the command queue of a device */
static HRESULT create_command_queue_error = S_OK;

static HRESULT CreateCommandQueue(ID3D12Device *device, const D3D12_COMMAND_QUEUE_DESC *desc, REFIID riid, void **queue)
{
    return FAILED(create_command_queue_error) ? create_command_queue_error : ID3D12Device_CreateCommandQueue(device, desc, riid, queue);
}

#undef ID3D12Device_CreateCommandQueue
#define ID3D12Device_CreateCommandQueue(device, desc, riid, queue) CreateCommandQueue(device, desc, riid, queue)

/* Returned instead of creating a descriptor heap */
static HRESULT create_descriptor_heap_error = S_OK;

static HRESULT CreateDescriptorHeap(ID3D12Device *device, const D3D12_DESCRIPTOR_HEAP_DESC *desc, REFIID riid, void **heap)
{
    return FAILED(create_descriptor_heap_error) ? create_descriptor_heap_error : ID3D12Device_CreateDescriptorHeap(device, desc, riid, heap);
}

#undef ID3D12Device_CreateDescriptorHeap
#define ID3D12Device_CreateDescriptorHeap(device, desc, riid, heap) CreateDescriptorHeap(device, desc, riid, heap)

/* Returned instead of creating a swapchain for this window */
static HRESULT create_swapchain_error = S_OK;
static HWND create_swapchain_error_window;

static HRESULT CreateSwapChainForHwnd(IDXGIFactory4 *factory, IUnknown *queue, HWND window, const DXGI_SWAP_CHAIN_DESC1 *desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fullscreen_desc, IDXGIOutput *output, IDXGISwapChain1 **swapchain)
{
    if (FAILED(create_swapchain_error) && window == create_swapchain_error_window) {
        return create_swapchain_error;
    }
    return IDXGIFactory4_CreateSwapChainForHwnd(factory, queue, window, desc, fullscreen_desc, output, swapchain);
}

#undef IDXGIFactory4_CreateSwapChainForHwnd
#define IDXGIFactory4_CreateSwapChainForHwnd(factory, queue, window, desc, fullscreen_desc, output, swapchain) \
    CreateSwapChainForHwnd(factory, queue, window, desc, fullscreen_desc, output, swapchain)

/* Returned instead of the factory of a swapchain */
static HRESULT swapchain_parent_error = S_OK;

static HRESULT GetSwapchainParent(IDXGISwapChain3 *swapchain, REFIID riid, void **parent)
{
    return FAILED(swapchain_parent_error) ? swapchain_parent_error : IDXGISwapChain3_GetParent(swapchain, riid, parent);
}

#undef IDXGISwapChain3_GetParent
#define IDXGISwapChain3_GetParent(swapchain, riid, parent) GetSwapchainParent(swapchain, riid, parent)

/* Returned instead of resizing a swapchain */
static HRESULT resize_buffers_error = S_OK;

static HRESULT ResizeBuffers(IDXGISwapChain3 *swapchain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags)
{
    return FAILED(resize_buffers_error) ? resize_buffers_error : IDXGISwapChain_ResizeBuffers(swapchain, count, width, height, format, flags);
}

#undef IDXGISwapChain_ResizeBuffers
#define IDXGISwapChain_ResizeBuffers(swapchain, count, width, height, format, flags) \
    ResizeBuffers(swapchain, count, width, height, format, flags)

/* Returned instead of the second texture of a swapchain */
static HRESULT second_buffer_error = S_OK;

static HRESULT GetBuffer(IDXGISwapChain3 *swapchain, UINT index, REFIID riid, void **buffer)
{
    return (index == 1 && FAILED(second_buffer_error)) ? second_buffer_error : IDXGISwapChain_GetBuffer(swapchain, index, riid, buffer);
}

#undef IDXGISwapChain_GetBuffer
#define IDXGISwapChain_GetBuffer(swapchain, index, riid, buffer) GetBuffer(swapchain, index, riid, buffer)

/* Each barrier of this texture has to start with the state that the previous one left */
static ID3D12Resource *checked_texture;
static D3D12_RESOURCE_STATES checked_texture_state;
static int checked_barriers;
static int wrong_barriers;

static void ResourceBarrier(ID3D12GraphicsCommandList *list, UINT count, const D3D12_RESOURCE_BARRIER *barriers)
{
    UINT i;

    for (i = 0; i < count; ++i) {
        const D3D12_RESOURCE_TRANSITION_BARRIER *transition = &barriers[i].Transition;

        if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && transition->pResource == checked_texture) {
            if (checked_barriers > 0 && transition->StateBefore != checked_texture_state) {
                ++wrong_barriers;
            }
            ++checked_barriers;
            checked_texture_state = transition->StateAfter;
        }
    }
    ID3D12GraphicsCommandList_ResourceBarrier(list, count, barriers);
}

#undef ID3D12GraphicsCommandList_ResourceBarrier
#define ID3D12GraphicsCommandList_ResourceBarrier(list, count, barriers) ResourceBarrier(list, count, barriers)

#include "gpu/d3d12/SDL_gpu_d3d12.c"

#include "regression.h"

static D3D12Renderer *test_renderer;
static int invalid_descriptor_copies;

/* D3D12 reads whatever is at the address of a descriptor, so report those that aren't in a heap and don't copy them. */
static void CopyDescriptorsSimple(ID3D12Device *device, UINT count, D3D12_CPU_DESCRIPTOR_HANDLE destination, D3D12_CPU_DESCRIPTOR_HANDLE source, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    const D3D12StagingDescriptorPool *pool = test_renderer->stagingDescriptorPools[type];
    Uint32 i;

    for (i = 0; i < pool->heapCount; ++i) {
        const D3D12DescriptorHeap *heap = pool->heaps[i];
        const SIZE_T start = heap->descriptorHeapCPUStart.ptr;
        const SIZE_T end = start + (SIZE_T)heap->maxDescriptors * heap->descriptorSize;

        if (source.ptr >= start && source.ptr < end && (source.ptr - start) % heap->descriptorSize == 0) {
            device->lpVtbl->CopyDescriptorsSimple(device, count, destination, source, type);
            return;
        }
    }
    ++invalid_descriptor_copies;
}

typedef struct MemoryBlock
{
    size_t size;
    size_t used;
} MemoryBlock;

static SDL_malloc_func original_malloc;
static int used_blocks;
static int double_frees;
static int allocations_until_failure; /* if this is 1, then the next one fails */
static bool out_of_memory; /* if this is true, then all of them fail */

static void *SDLCALL CheckedMalloc(size_t size)
{
    MemoryBlock *block;

    if (out_of_memory || (allocations_until_failure > 0 && --allocations_until_failure == 0)) {
        return NULL;
    }
    block = (MemoryBlock *)original_malloc(sizeof(*block) + size);
    if (!block) {
        return NULL;
    }
    block->size = size;
    block->used = 1;
    ++used_blocks;
    return block + 1;
}

static void *SDLCALL CheckedCalloc(size_t count, size_t size)
{
    void *memory = CheckedMalloc(count * size);

    if (memory) {
        SDL_memset(memory, 0, count * size);
    }
    return memory;
}

static void SDLCALL CheckedFree(void *memory)
{
    if (memory) {
        MemoryBlock *block = (MemoryBlock *)memory - 1;

        if (block->used) {
            block->used = 0;
            --used_blocks;
            SDL_memset(memory, 0xDD, block->size);
        } else {
            ++double_frees;
        }
    }
}

static void *SDLCALL CheckedRealloc(void *memory, size_t size)
{
    void *new_memory = CheckedMalloc(size);

    if (memory && new_memory) {
        SDL_memcpy(new_memory, memory, SDL_min(size, ((MemoryBlock *)memory - 1)->size));
        CheckedFree(memory);
    }
    return new_memory;
}

/* From now on, freed memory is never used again, but overwritten. So SDL crashes if it still has a pointer in it. */
static void CheckFreedMemory(void)
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, NULL, NULL, NULL);
    REQUIRE(SDL_SetMemoryFunctions(CheckedMalloc, CheckedCalloc, CheckedRealloc, CheckedFree));
}

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12");
    if (!device) {
        SKIP(SDL_GetError());
    }
    test_renderer = (D3D12Renderer *)device->driverData;
    return device;
}

static void DestroyDevice(SDL_GPUDevice *device)
{
    SDL_DestroyGPUDevice(device);
    test_renderer = NULL;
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

static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const char *source, Uint32 uniform_buffers, Uint32 samplers)
{
    ID3DBlob *code = CompileShader(source, (stage == SDL_GPU_SHADERSTAGE_VERTEX) ? "vs_5_1" : "ps_5_1");
    SDL_GPUShaderCreateInfo info;
    SDL_GPUShader *shader;

    SDL_zero(info);
    info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(code);
    info.code_size = ID3D10Blob_GetBufferSize(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.stage = stage;
    info.num_uniform_buffers = uniform_buffers;
    info.num_samplers = samplers;
    shader = SDL_CreateGPUShader(device, &info);
    REQUIRE(shader != NULL);
    ID3D10Blob_Release(code);
    return shader;
}

/* The pipeline draws triangles to an R8G8B8A8_UNORM texture. Both shaders have the same number of uniform buffers,
   but only the fragment shader has samplers. */
static SDL_GPUGraphicsPipeline *CreateGraphicsPipeline(SDL_GPUDevice *device, const char *vertex_source, const char *fragment_source, const SDL_GPUVertexInputState *vertex_input, Uint32 uniform_buffers, Uint32 samplers)
{
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    SDL_zero(info);
    info.vertex_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertex_source, uniform_buffers, 0);
    info.fragment_shader = CreateShader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragment_source, uniform_buffers, samplers);
    if (vertex_input) {
        info.vertex_input_state = *vertex_input;
    }
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    return pipeline;
}

/* The shader's main function has to have numthreads(1, 1, 1). */
static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const char *source, Uint32 write_textures, Uint32 write_buffers, Uint32 uniform_buffers)
{
    ID3DBlob *code = CompileShader(source, "cs_5_1");
    SDL_GPUComputePipelineCreateInfo info;
    SDL_GPUComputePipeline *pipeline;

    SDL_zero(info);
    info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(code);
    info.code_size = ID3D10Blob_GetBufferSize(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.num_readwrite_storage_textures = write_textures;
    info.num_readwrite_storage_buffers = write_buffers;
    info.num_uniform_buffers = uniform_buffers;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipeline != NULL);
    ID3D10Blob_Release(code);
    return pipeline;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, Uint32 size, Uint32 levels)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = size;
    info.height = size;
    info.layer_count_or_depth = 1;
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

static SDL_GPUCommandBuffer *AcquireCommandBuffer(SDL_GPUDevice *device)
{
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);

    REQUIRE(commands != NULL);
    return commands;
}

static void ReadTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *transfer, void *data, Uint32 size)
{
    const void *mapped = SDL_MapGPUTransferBuffer(device, transfer, false);

    REQUIRE(mapped != NULL);
    SDL_memcpy(data, mapped, size);
    SDL_UnmapGPUTransferBuffer(device, transfer);
}

static void UploadToBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, const void *data, Uint32 size)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size);
    void *mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation source;
    SDL_GPUBufferRegion region;

    REQUIRE(mapped != NULL);
    SDL_memcpy(mapped, data, size);
    SDL_UnmapGPUTransferBuffer(device, transfer);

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

static void ReadBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer, void *data, Uint32 size)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation destination;
    SDL_GPUBufferRegion region;

    region.buffer = buffer;
    region.offset = 0;
    region.size = size;
    destination.transfer_buffer = transfer;
    destination.offset = 0;
    SDL_DownloadFromGPUBuffer(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));
    ReadTransferBuffer(device, transfer, data, size);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

static void UploadToTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 size, const void *data, Uint32 data_size)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, data_size);
    void *mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion region;

    REQUIRE(mapped != NULL);
    SDL_memcpy(mapped, data, data_size);
    SDL_UnmapGPUTransferBuffer(device, transfer);

    SDL_zero(source);
    source.transfer_buffer = transfer;
    SDL_zero(region);
    region.texture = texture;
    region.mip_level = level;
    region.w = size;
    region.h = size;
    region.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &region, false);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

static void ReadTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 size, void *data, Uint32 data_size)
{
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, data_size);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo destination;
    SDL_GPUTextureRegion region;

    SDL_zero(region);
    region.texture = texture;
    region.mip_level = level;
    region.w = size;
    region.h = size;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    REQUIRE(SDL_SubmitGPUCommandBuffer(commands));
    REQUIRE(SDL_WaitForGPUIdle(device));
    ReadTransferBuffer(device, transfer, data, data_size);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

static SDL_GPUFence *SubmitAndAcquireFence(SDL_GPUDevice *device)
{
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(AcquireCommandBuffer(device));

    REQUIRE(fence != NULL);
    return fence;
}

/* The GPU doesn't start with anything that is submitted after this until the gate is opened. */
static ID3D12Fence *CloseGate(void)
{
    ID3D12Fence *gate = NULL;

    REQUIRE(SUCCEEDED(ID3D12Device_CreateFence(test_renderer->device, 0, D3D12_FENCE_FLAG_NONE, D3D_GUID(D3D_IID_ID3D12Fence), (void **)&gate)));
    REQUIRE(SUCCEEDED(ID3D12CommandQueue_Wait(test_renderer->commandQueue, gate, 1)));
    return gate;
}

static void OpenGate(ID3D12Fence *gate)
{
    REQUIRE(SUCCEEDED(ID3D12Fence_Signal(gate, 1)));
}

/* Fills the stack below the caller, so that a function which reads one of its variables too early gets a bad value. */
static void DirtyStack(void)
{
    volatile Uint8 data[32 * 1024];
    size_t i;

    for (i = 0; i < sizeof(data); ++i) {
        data[i] = 0xCD;
    }
}

/* A pipeline may use fewer read-write resources than its compute pass has. The two pipelines write to different
   places, because the order of the writes in a pass isn't defined. */
static void compute_pass_with_extra_bindings(void)
{
    static const char all_source[] =
        "RWTexture2D<unorm float4> textures[8] : register(u0, space1);\n"
        "RWByteAddressBuffer buffers[8] : register(u8, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    [unroll] for (uint i = 0; i < 8; ++i) {\n"
        "        textures[i][uint2(0, 0)] = float4((10 + i) / 255.0, 0.0, 0.0, 0.0);\n"
        "        buffers[i].Store(0, 20 + i);\n"
        "    }\n"
        "}\n";
    static const char one_source[] =
        "RWTexture2D<unorm float4> image : register(u0, space1);\n"
        "RWByteAddressBuffer buffer : register(u1, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    image[uint2(1, 0)] = float4(30.0 / 255.0, 0.0, 0.0, 0.0);\n"
        "    buffer.Store(4, 40);\n"
        "}\n";
    void (*volatile dirty_stack)(void) = DirtyStack;
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *all = CreateComputePipeline(device, all_source, 8, 8, 0);
    SDL_GPUComputePipeline *one = CreateComputePipeline(device, one_source, 1, 1, 0);
    SDL_GPUStorageTextureReadWriteBinding textures[8];
    SDL_GPUStorageBufferReadWriteBinding buffers[8];
    SDL_GPUCommandBuffer *commands;
    SDL_GPUComputePass *pass;
    Uint32 pixels[4];
    Uint32 values[2];
    int i;

    SDL_zeroa(textures);
    SDL_zeroa(buffers);
    for (i = 0; i < 8; ++i) {
        textures[i].texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE, 2, 1);
        buffers[i].buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(values));
    }

    commands = AcquireCommandBuffer(device);
    pass = SDL_BeginGPUComputePass(commands, textures, 8, buffers, 8);
    SDL_BindGPUComputePipeline(pass, all);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    CHECK_INT(invalid_descriptor_copies, 0);
    dirty_stack();
    SDL_BindGPUComputePipeline(pass, one);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    CHECK_INT(invalid_descriptor_copies, 0);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    for (i = 0; i < 8; ++i) {
        ReadTexture(device, textures[i].texture, 0, 2, pixels, sizeof(pixels));
        CHECK_INT(pixels[0] & 0xFF, 10 + i);
        ReadBuffer(device, buffers[i].buffer, values, sizeof(values));
        CHECK_INT(values[0], 20 + i);
        if (i == 0) {
            CHECK_INT(pixels[1] & 0xFF, 30);
            CHECK_INT(values[1], 40);
        }
        SDL_ReleaseGPUTexture(device, textures[i].texture);
        SDL_ReleaseGPUBuffer(device, buffers[i].buffer);
    }
    SDL_ReleaseGPUComputePipeline(device, all);
    SDL_ReleaseGPUComputePipeline(device, one);
    DestroyDevice(device);
}

typedef struct OtherThread
{
    SDL_GPUDevice *device;
    SDL_Semaphore *done;
    bool result;
} OtherThread;

static int SDLCALL SubmitOnOtherThread(void *userdata)
{
    OtherThread *data = (OtherThread *)userdata;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(data->device);

    data->result = commands && SDL_SubmitGPUCommandBuffer(commands) && SDL_WaitForGPUIdle(data->device);
    SDL_SignalSemaphore(data->done);
    return 0;
}

static void CheckDeviceOnOtherThread(SDL_GPUDevice *device)
{
    OtherThread data;
    SDL_Thread *thread;

    data.device = device;
    data.done = SDL_CreateSemaphore(0);
    data.result = false;
    thread = SDL_CreateThread(SubmitOnOtherThread, "submit", &data);
    REQUIRE(data.done != NULL && thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(data.done, 10000)); /* a thread that hangs still uses the device, so don't go on */
    SDL_WaitThread(thread, NULL);
    CHECK(data.result);
    SDL_DestroySemaphore(data.done);
}

/* Copies past the end of a buffer. D3D12 only reports such a mistake when the command buffer is submitted. */
static void AddBadCommand(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands)
{
    SDL_GPUBuffer *source = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUBuffer *destination = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUBufferLocation from;
    SDL_GPUBufferLocation to;

    from.buffer = source;
    from.offset = 0;
    to.buffer = destination;
    to.offset = 0;
    SDL_CopyGPUBufferToBuffer(pass, &from, &to, 1024 * 1024, false);
    SDL_EndGPUCopyPass(pass);
    SDL_ReleaseGPUBuffer(device, source);
    SDL_ReleaseGPUBuffer(device, destination);
}

static void other_thread_after_failed_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);

    AddBadCommand(device, commands);
    CHECK(!SDL_SubmitGPUCommandBuffer(commands));
    CheckDeviceOnOtherThread(device);
    DestroyDevice(device);
}

/* A command buffer and everything that it uses can be used again after an error, instead of new ones each time. */
static void memory_after_failed_submission(void)
{
    SDL_GPUDevice *device;
    int cancel;

    CheckFreedMemory();
    device = CreateDevice();
    for (cancel = 0; cancel < 2; ++cancel) {
        int expected_blocks = 0;
        int i;

        for (i = 0; i < 6; ++i) {
            SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);

            AddBadCommand(device, commands);
            if (cancel) {
                CHECK(SDL_CancelGPUCommandBuffer(commands));
            } else {
                SDL_ClearError();
                CHECK(!SDL_SubmitGPUCommandBuffer(commands));
                CHECK(*SDL_GetError() != '\0');
            }
            CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
            CHECK(SDL_WaitForGPUIdle(device));
            if (i == 2) {
                expected_blocks = used_blocks;
            }
        }
        CHECK_INT(used_blocks, expected_blocks);
    }
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static void other_thread_after_failed_wait(void)
{
    SDL_GPUDevice *device = CreateDevice();
    ID3D12Fence *gate = CloseGate();
    SDL_GPUFence *fence = SubmitAndAcquireFence(device);

    fence_event_error = E_OUTOFMEMORY;
    CHECK(!SDL_WaitForGPUFences(device, true, &fence, 1));
    fence_event_error = S_OK;
    OpenGate(gate);
    CheckDeviceOnOtherThread(device);

    SDL_ReleaseGPUFence(device, fence);
    ID3D12Fence_Release(gate);
    DestroyDevice(device);
}

static void other_thread_after_failed_wait_for_idle(void)
{
    SDL_GPUDevice *device = CreateDevice();
    ID3D12Fence *gate = CloseGate();
    SDL_GPUFence *fence = SubmitAndAcquireFence(device);

    fence_event_error = E_OUTOFMEMORY;
    CHECK(!SDL_WaitForGPUIdle(device));
    fence_event_error = S_OK;
    OpenGate(gate);
    CheckDeviceOnOtherThread(device);

    SDL_ReleaseGPUFence(device, fence);
    ID3D12Fence_Release(gate);
    DestroyDevice(device);
}

static int SDLCALL OpenGateLater(void *userdata)
{
    SDL_Delay(100);
    OpenGate((ID3D12Fence *)userdata);
    return 0;
}

/* Waits with a gate that is opened while the caller waits. Without fences, this waits until the GPU is idle. */
static void WaitForGate(SDL_GPUDevice *device, ID3D12Fence *gate, bool wait_all, SDL_GPUFence *const *fences, Uint32 num_fences)
{
    SDL_Thread *thread = SDL_CreateThread(OpenGateLater, "gate", gate);

    REQUIRE(thread != NULL);
    if (fences) {
        CHECK(SDL_WaitForGPUFences(device, wait_all, fences, num_fences));
    } else {
        CHECK(SDL_WaitForGPUIdle(device));
    }
    CHECK_INT(ID3D12Fence_GetCompletedValue(gate), 1);
    SDL_WaitThread(thread, NULL);
}

#define NUM_RECYCLED_FENCES 3

/* All of these fences get signaled, but the program only waits until one of them is. Then the driver can use them again. */
static void RecycleFences(SDL_GPUDevice *device)
{
    ID3D12Fence *gate = CloseGate();
    SDL_GPUFence *fences[NUM_RECYCLED_FENCES];
    int i;

    for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
        fences[i] = SubmitAndAcquireFence(device);
    }
    WaitForGate(device, gate, false, fences, NUM_RECYCLED_FENCES);
    for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
        while (!SDL_QueryGPUFence(device, fences[i])) {
            SDL_Delay(1);
        }
    }
    CHECK(SDL_WaitForGPUFences(device, false, fences, NUM_RECYCLED_FENCES));
    for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
        SDL_ReleaseGPUFence(device, fences[i]);
    }
    ID3D12Fence_Release(gate);
}

static void wait_for_recycled_fence(void)
{
    SDL_GPUDevice *device = CreateDevice();
    int wait_all;
    int i;

    for (wait_all = 0; wait_all < 2; ++wait_all) {
        SDL_GPUFence *fences[NUM_RECYCLED_FENCES];

        RecycleFences(device);
        for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
            ID3D12Fence *gate = CloseGate();

            fences[i] = SubmitAndAcquireFence(device);
            WaitForGate(device, gate, (wait_all == 1), &fences[i], 1);
            CHECK(SDL_QueryGPUFence(device, fences[i]));
            ID3D12Fence_Release(gate);
        }
        for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
            SDL_ReleaseGPUFence(device, fences[i]);
        }
    }
    DestroyDevice(device);
}

/* The driver takes another fence to wait until the GPU is idle. */
static void wait_for_idle_with_recycled_fence(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUFence *fences[NUM_RECYCLED_FENCES];
    int i;

    RecycleFences(device);
    for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
        ID3D12Fence *gate = CloseGate();

        fences[i] = SubmitAndAcquireFence(device);
        WaitForGate(device, gate, true, NULL, 0);
        CHECK(SDL_QueryGPUFence(device, fences[i]));
        ID3D12Fence_Release(gate);
    }
    for (i = 0; i < NUM_RECYCLED_FENCES; ++i) {
        SDL_ReleaseGPUFence(device, fences[i]);
    }
    DestroyDevice(device);
}

/* Windows can only wait for 64 objects at once. */
static void wait_for_many_fences(void)
{
    SDL_GPUDevice *device = CreateDevice();
    ID3D12Fence *gates[3];
    SDL_GPUFence *fences[65];
    const int last = SDL_arraysize(fences) - 1;
    int i;

    /* The first gate is for the last fence in the array, and the other two are for one half of the rest each. */
    gates[0] = CloseGate();
    fences[last] = SubmitAndAcquireFence(device);
    gates[1] = CloseGate();
    for (i = 0; i < last / 2; ++i) {
        fences[i] = SubmitAndAcquireFence(device);
    }
    gates[2] = CloseGate();
    for (; i < last; ++i) {
        fences[i] = SubmitAndAcquireFence(device);
    }

    WaitForGate(device, gates[0], false, fences, SDL_arraysize(fences));
    CHECK(SDL_QueryGPUFence(device, fences[last]));
    CHECK(!SDL_QueryGPUFence(device, fences[0]));

    OpenGate(gates[1]);
    WaitForGate(device, gates[2], true, fences, SDL_arraysize(fences));
    for (i = 0; i <= last; ++i) {
        CHECK(SDL_QueryGPUFence(device, fences[i]));
        SDL_ReleaseGPUFence(device, fences[i]);
    }
    for (i = 0; i < SDL_arraysize(gates); ++i) {
        ID3D12Fence_Release(gates[i]);
    }
    DestroyDevice(device);
}

#define NUM_QUERY_RESULTS 200
#define NO_RESULT         0x0123456789ABCDEFull

typedef struct QueryTest
{
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUTexture *target;
    SDL_GPUBuffer *buffer;
    Uint64 results[NUM_QUERY_RESULTS];
} QueryTest;

static void SetUpQueryTest(QueryTest *test)
{
    static const char vertex_source[] =
        "float4 main(uint id : SV_VertexID) : SV_Position\n"
        "{\n"
        "    return float4((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0, 0.0, 1.0);\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return float4(1.0, 1.0, 1.0, 1.0);\n"
        "}\n";
    int i;

    test->device = CreateDevice();
    test->pipeline = CreateGraphicsPipeline(test->device, vertex_source, fragment_source, NULL, 0, 0);
    test->target = CreateTexture(test->device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1);
    test->buffer = CreateBuffer(test->device, SDL_GPU_BUFFERUSAGE_QUERY, sizeof(test->results));
    for (i = 0; i < NUM_QUERY_RESULTS; ++i) {
        test->results[i] = NO_RESULT;
    }
    UploadToBuffer(test->device, test->buffer, test->results, sizeof(test->results));
}

static void CleanUpQueryTest(QueryTest *test)
{
    SDL_ReleaseGPUBuffer(test->device, test->buffer);
    SDL_ReleaseGPUTexture(test->device, test->target);
    SDL_ReleaseGPUGraphicsPipeline(test->device, test->pipeline);
    DestroyDevice(test->device);
}

static SDL_GPURenderPass *BeginQueryPass(QueryTest *test, SDL_GPUCommandBuffer *commands, SDL_GPUBuffer *buffer)
{
    SDL_GPUColorTargetInfo target_info;
    SDL_GPURenderPassInfo pass_info;
    SDL_GPURenderPass *pass;

    SDL_zero(target_info);
    target_info.texture = test->target;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(pass_info);
    pass_info.color_target_infos = &target_info;
    pass_info.num_color_targets = 1;
    pass_info.occlusion_buffer = buffer;
    pass = SDL_BeginGPURenderPass2(commands, &pass_info);
    REQUIRE(pass != NULL);
    SDL_BindGPUGraphicsPipeline(pass, test->pipeline);
    return pass;
}

/* The triangle covers all of the 4x4 pixels. */
static void DrawWithQuery(SDL_GPURenderPass *pass, Uint32 offset)
{
    SDL_BeginGPUOcclusionQuery(pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, offset);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPUOcclusionQuery(pass, offset);
}

static void too_many_occlusion_queries(void)
{
    QueryTest test;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    Uint32 i;

    SetUpQueryTest(&test);
    commands = AcquireCommandBuffer(test.device);
    pass = BeginQueryPass(&test, commands, test.buffer);
    SDL_ClearError();
    for (i = 0; i < NUM_QUERY_RESULTS; ++i) {
        DrawWithQuery(pass, i * sizeof(Uint64));
        CHECK((*SDL_GetError() != '\0') == (i >= MAX_OCCLUSION_QUERIES_PER_PASS));
    }
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadBuffer(test.device, test.buffer, test.results, sizeof(test.results));
    for (i = 0; i < NUM_QUERY_RESULTS; ++i) {
        CHECK_INT(test.results[i], (i < MAX_OCCLUSION_QUERIES_PER_PASS) ? 16 : NO_RESULT);
    }
    CleanUpQueryTest(&test);
}

/* A pass can use an offset more than once, and then the last result counts. */
static void repeated_occlusion_queries(void)
{
    QueryTest test;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    Uint32 i;

    SetUpQueryTest(&test);
    commands = AcquireCommandBuffer(test.device);
    pass = BeginQueryPass(&test, commands, test.buffer);
    for (i = 0; i < 100; ++i) {
        DrawWithQuery(pass, i * sizeof(Uint64));
    }
    for (i = 0; i < 99; ++i) {
        DrawWithQuery(pass, 1 * sizeof(Uint64));
    }
    SDL_BeginGPUOcclusionQuery(pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, 1 * sizeof(Uint64));
    SDL_EndGPUOcclusionQuery(pass, 1 * sizeof(Uint64));
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadBuffer(test.device, test.buffer, test.results, sizeof(test.results));
    for (i = 0; i < NUM_QUERY_RESULTS; ++i) {
        CHECK_INT(test.results[i], (i == 1) ? 0 : (i < 100) ? 16 : NO_RESULT);
    }
    CleanUpQueryTest(&test);
}

/* There is no place for the result of a query if the pass has no buffer for it. */
static void occlusion_query_without_buffer(void)
{
    QueryTest test;
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    Uint32 i;

    SetUpQueryTest(&test);
    commands = AcquireCommandBuffer(test.device);
    pass = BeginQueryPass(&test, commands, NULL);
    DrawWithQuery(pass, 1 * sizeof(Uint64));
    SDL_EndGPURenderPass(pass);
    pass = BeginQueryPass(&test, commands, test.buffer);
    DrawWithQuery(pass, 2 * sizeof(Uint64));
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadBuffer(test.device, test.buffer, test.results, sizeof(test.results));
    for (i = 0; i < NUM_QUERY_RESULTS; ++i) {
        CHECK_INT(test.results[i], (i == 2) ? 16 : NO_RESULT);
    }
    CleanUpQueryTest(&test);
}

static void vertex_buffers_with_empty_slots(void)
{
    static const char vertex_source[] =
        "struct Vertex { float2 position : TEXCOORD0; float4 color : TEXCOORD1; };\n"
        "struct Output { float4 color : COLOR; float4 position : SV_Position; };\n"
        "Output main(Vertex vertex)\n"
        "{\n"
        "    Output result;\n"
        "    result.color = vertex.color;\n"
        "    result.position = float4(vertex.position, 0.0, 1.0);\n"
        "    return result;\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main(float4 color : COLOR) : SV_Target0\n"
        "{\n"
        "    return color;\n"
        "}\n";
    static const float positions[3][2] = { { -1.0f, 1.0f }, { 3.0f, 1.0f }, { -1.0f, -3.0f } };
    static const Uint8 colors[3][4] = { { 10, 20, 30, 40 }, { 10, 20, 30, 40 }, { 10, 20, 30, 40 } };
    static const Uint32 slots[][2] = { { 0, 1 }, { 1, 2 }, { 0, 2 }, { 3, 7 } };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, 1);
    SDL_GPUBufferBinding bindings[2];
    int i;

    SDL_zeroa(bindings);
    bindings[0].buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(positions));
    UploadToBuffer(device, bindings[0].buffer, positions, sizeof(positions));
    bindings[1].buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(colors));
    UploadToBuffer(device, bindings[1].buffer, colors, sizeof(colors));

    for (i = 0; i < SDL_arraysize(slots); ++i) {
        SDL_GPUVertexBufferDescription buffers[8];
        SDL_GPUVertexAttribute attributes[2];
        SDL_GPUVertexInputState vertex_input;
        SDL_GPUGraphicsPipeline *pipeline;
        SDL_GPUColorTargetInfo target_info;
        SDL_GPUCommandBuffer *commands;
        SDL_GPURenderPass *pass;
        Uint8 color[4];

        SDL_zeroa(buffers);
        buffers[0].slot = slots[i][0];
        buffers[0].pitch = sizeof(positions[0]);
        buffers[1].slot = slots[i][1];
        buffers[1].pitch = sizeof(colors[0]);
        SDL_zeroa(attributes);
        attributes[0].location = 0;
        attributes[0].buffer_slot = slots[i][0];
        attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        attributes[1].location = 1;
        attributes[1].buffer_slot = slots[i][1];
        attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
        SDL_zero(vertex_input);
        vertex_input.vertex_buffer_descriptions = buffers;
        vertex_input.num_vertex_buffers = 2;
        vertex_input.vertex_attributes = attributes;
        vertex_input.num_vertex_attributes = 2;
        pipeline = CreateGraphicsPipeline(device, vertex_source, fragment_source, &vertex_input, 0, 0);

        SDL_zero(target_info);
        target_info.texture = target;
        target_info.load_op = SDL_GPU_LOADOP_CLEAR;
        target_info.store_op = SDL_GPU_STOREOP_STORE;
        commands = AcquireCommandBuffer(device);
        pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_BindGPUVertexBuffers(pass, slots[i][0], &bindings[0], 1);
        SDL_BindGPUVertexBuffers(pass, slots[i][1], &bindings[1], 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        CHECK(SDL_SubmitGPUCommandBuffer(commands));

        ReadTexture(device, target, 0, 1, color, sizeof(color));
        CHECK(SDL_memcmp(color, colors[0], sizeof(color)) == 0);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    }

    SDL_ReleaseGPUBuffer(device, bindings[0].buffer);
    SDL_ReleaseGPUBuffer(device, bindings[1].buffer);
    SDL_ReleaseGPUTexture(device, target);
    DestroyDevice(device);
}

static void CheckCopyToBuffer(SDL_GPUDevice *device, SDL_GPUTexture *texture, Uint32 level, Uint32 offset, Uint32 size, const Uint8 *expected, Uint32 expected_size)
{
    SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 256);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureRegion source;
    SDL_GPUTextureCopyInfo destination;
    Uint8 data[256];

    SDL_zero(source);
    source.texture = texture;
    source.mip_level = level;
    source.x = offset;
    source.y = offset;
    source.w = size;
    source.h = size;
    source.d = 1;
    SDL_zero(destination);
    destination.buffer = buffer;
    SDL_CopyGPUTextureToBuffer(pass, &source, &destination, false);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadBuffer(device, buffer, data, sizeof(data));
    if (SDL_memcmp(data, expected, expected_size) != 0) {
        printf("%u pixels at %u in level %u are wrong\n", (unsigned int)size, (unsigned int)offset, (unsigned int)level);
        CHECK(!"the buffer has the pixels of the texture");
    }
    SDL_ReleaseGPUBuffer(device, buffer);
}

/* The size of the smaller mip levels isn't a multiple of the 4 pixels in a block. */
static void copy_compressed_mips_to_buffer(void)
{
    static const SDL_GPUTextureFormat formats[] = { SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM };
    SDL_GPUDevice *device = CreateDevice();
    Uint8 data[256];
    int pass;
    int i;

    for (i = 0; i < (int)sizeof(data); ++i) {
        data[i] = (Uint8)(i * 7 + 3);
    }

    for (pass = 0; pass < 2; ++pass) {
        for (i = 0; i < SDL_arraysize(formats); ++i) {
            const Uint32 block_size = SDL_GPUTextureFormatTexelBlockSize(formats[i]);
            SDL_GPUTexture *texture = CreateTexture(device, formats[i], SDL_GPU_TEXTUREUSAGE_SAMPLER, 12, 4);
            Uint32 level;

            for (level = 0; level < 4; ++level) {
                const Uint32 size = 12 >> level;
                const Uint32 blocks = (size + 3) / 4;
                const Uint32 data_size = blocks * blocks * block_size;

                UploadToTexture(device, texture, level, size, data, data_size);
                CheckCopyToBuffer(device, texture, level, 0, size, data, data_size);
            }
            /* The last block of the level with 6x6 pixels */
            CheckCopyToBuffer(device, texture, 1, 4, 2, data + 3 * block_size, block_size);
            SDL_ReleaseGPUTexture(device, texture);
        }

        /* Without this feature, the driver copies through a buffer with aligned rows. */
        test_renderer->UnrestrictedBufferTextureCopyPitchSupported = false;
    }
    DestroyDevice(device);
}

static void formats_for_simultaneous_read_write(void)
{
    static const struct
    {
        SDL_GPUTextureFormat format;
        bool basic;
    } formats[] = {
        { SDL_GPU_TEXTUREFORMAT_R32_FLOAT, true },
        { SDL_GPU_TEXTUREFORMAT_R32_UINT, true },
        { SDL_GPU_TEXTUREFORMAT_R32_INT, true },
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, false },
        { SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, false },
        { SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, false }
    };
    SDL_GPUDevice *device = CreateDevice();
    int i;

    only_basic_typed_loads = true;
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_GPUTextureFormat format = formats[i].format;

        CHECK(SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE));
        CHECK(SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE) == formats[i].basic);
        CHECK(SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE) == formats[i].basic);
    }
    only_basic_typed_loads = false;
    DestroyDevice(device);
}

/* D3D12 needs a native window, but the tests use the dummy video driver. So this gives it one that is never shown. */
static SDL_Window *CreateClaimedWindow(SDL_GPUDevice *device, int width, int height)
{
    HWND native_window = CreateWindow(TEXT("STATIC"), TEXT("SDL regression test"), WS_POPUP, 0, 0, width, height, NULL, NULL, GetModuleHandle(NULL), NULL);
    SDL_Window *window = SDL_CreateWindow("SDL regression test", width, height, SDL_WINDOW_HIDDEN);

    REQUIRE(native_window != NULL && window != NULL);
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, native_window));
    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
        SKIP(SDL_GetError());
    }
    return window;
}

static HWND GetNativeWindow(SDL_Window *window)
{
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
}

static void DestroyClaimedWindow(SDL_GPUDevice *device, SDL_Window *window)
{
    HWND native_window = GetNativeWindow(window);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyWindow(window);
    DestroyWindow(native_window);
}

static void ClearTexture(SDL_GPUCommandBuffer *commands, SDL_GPUTexture *texture)
{
    SDL_GPUColorTargetInfo target_info;

    SDL_zero(target_info);
    target_info.texture = texture;
    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
    target_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target_info, 1, NULL));
}

/* The texture is presented when the command buffer is submitted. */
static SDL_GPUTexture *DrawToWindow(SDL_GPUCommandBuffer *commands, SDL_Window *window, Uint32 expected_width, Uint32 expected_height)
{
    SDL_GPUTexture *texture = NULL;
    Uint32 width, height;

    REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &texture, &width, &height));
    REQUIRE(texture != NULL);
    CHECK_INT(width, expected_width);
    CHECK_INT(height, expected_height);
    ClearTexture(commands, texture);
    return texture;
}

static SDL_GPUCommandBuffer *DrawFrame(SDL_GPUDevice *device, SDL_Window *window, Uint32 expected_width, Uint32 expected_height)
{
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);

    DrawToWindow(commands, window, expected_width, expected_height);
    return commands;
}

static void CheckFailedFrame(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUTexture *texture = NULL;

    SDL_ClearError();
    CHECK(!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &texture, NULL, NULL));
    CHECK(texture == NULL);
    CHECK(*SDL_GetError() != '\0');
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
}

/* DXGI can't resize a swapchain while one of its textures is used. */
static void resize_window_with_unfinished_frame(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *unfinished;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

    unfinished = DrawFrame(device, window, 64, 48);
    REQUIRE(SDL_SetWindowSize(window, 80, 60));
    CheckFailedFrame(device, window);
    CheckFailedFrame(device, window);
    CHECK(SDL_SubmitGPUCommandBuffer(unfinished));

    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static void resize_window_with_swapchain_error(void)
{
    static HRESULT *const errors[] = { &resize_buffers_error, &second_buffer_error };
    SDL_GPUDevice *device;
    SDL_Window *window;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    for (i = 0; i < SDL_arraysize(errors); ++i) {
        window = CreateClaimedWindow(device, 64, 48);
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

        *errors[i] = E_OUTOFMEMORY;
        REQUIRE(SDL_SetWindowSize(window, 80, 60));
        CheckFailedFrame(device, window);
        CheckFailedFrame(device, window);
        *errors[i] = S_OK;
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));

        /* The window can also be released after an error. */
        *errors[i] = E_OUTOFMEMORY;
        REQUIRE(SDL_SetWindowSize(window, 64, 48));
        CheckFailedFrame(device, window);
        *errors[i] = S_OK;
        DestroyClaimedWindow(device, window);
    }
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* The swapchain can't be replaced while one of its textures is used. */
static void change_swapchain_with_unfinished_frame(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *unfinished;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);

    unfinished = DrawFrame(device, window, 64, 48);
    SDL_ClearError();
    CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    CHECK(*SDL_GetError() != '\0');
    CHECK(SDL_SubmitGPUCommandBuffer(unfinished));
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));

    unfinished = DrawFrame(device, window, 64, 48);
    SDL_ClearError();
    CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 3));
    CHECK(*SDL_GetError() != '\0');
    CHECK(SDL_SubmitGPUCommandBuffer(unfinished));
    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 3));

    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* The swapchain texture of a command buffer that couldn't be submitted isn't used anymore. */
static void window_after_failed_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device, 64, 48);
    SDL_GPUCommandBuffer *commands = DrawFrame(device, window, 64, 48);

    AddBadCommand(device, commands);
    CHECK(!SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    REQUIRE(SDL_SetWindowSize(window, 80, 60));
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));

    commands = DrawFrame(device, window, 80, 60);
    AddBadCommand(device, commands);
    CHECK(!SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
}

static bool SetVSync(SDL_GPUDevice *device, SDL_Window *window, bool enabled)
{
    return SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, enabled ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE);
}

/* A window has only one texture at a time, and it has to be submitted before the next one can be acquired. */
static void acquire_second_texture(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_Window *other_window;
    int frames_in_flight, i, attempt;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    other_window = CreateClaimedWindow(device, 80, 60);
    for (frames_in_flight = 1; frames_in_flight <= 3; ++frames_in_flight) {
        CHECK(SDL_SetGPUAllowedFramesInFlight(device, frames_in_flight));
        for (i = 0; i < 8; ++i) {
            SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
            SDL_GPUCommandBuffer *second_commands = (i & 1) ? AcquireCommandBuffer(device) : commands;
            SDL_GPUTexture *texture = DrawToWindow(commands, window, 64, 48);
            bool acquired;

            if ((i & 1) && (i & 4)) {
                /* Submitting the texture of another window makes no difference. */
                CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, other_window, 80, 60)));
            }
            for (attempt = 0; attempt < 2; ++attempt) {
                SDL_GPUTexture *second_texture = texture;
                Uint32 width = 1, height = 1;

                SDL_ClearError();
                if (i & 2) {
                    acquired = SDL_AcquireGPUSwapchainTexture(second_commands, window, &second_texture, &width, &height);
                } else {
                    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(second_commands, window, &second_texture, &width, &height);
                }
                CHECK(!acquired);
                CHECK(*SDL_GetError() != '\0');
                CHECK(second_texture == NULL);
                CHECK_INT(width, 0);
                CHECK_INT(height, 0);
            }

            /* Other windows don't have to wait, and the first texture can still be used. */
            DrawToWindow(second_commands, other_window, 80, 60);
            ClearTexture(commands, texture);
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
            if (second_commands != commands) {
                /* The command buffer that had to wait can go on now. */
                DrawToWindow(second_commands, window, 64, 48);
                CHECK(SDL_SubmitGPUCommandBuffer(second_commands));
            }
        }
    }
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(SUCCEEDED(ID3D12Device_GetDeviceRemovedReason(test_renderer->device)));
    DestroyClaimedWindow(device, other_window);
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* An app isn't allowed to cancel a command buffer with a swapchain texture, but if it does that, the window still works. */
static void window_after_cancelled_frame(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    for (i = 0; i < 4; ++i) {
        CHECK(SDL_CancelGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
        CHECK_INT(D3D12_INTERNAL_FetchWindowData(window)->acquiredTextureCount, 0);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

    CHECK(SDL_CancelGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    CHECK(SetVSync(device, window, false));
    CHECK(SDL_CancelGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 3));
    CHECK(SDL_CancelGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    REQUIRE(SDL_SetWindowSize(window, 80, 60));
    for (i = 0; i < 4; ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 80, 60)));
    }
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static void change_swapchain_with_error(void)
{
    static HRESULT *const errors[] = { &create_swapchain_error, &second_buffer_error };
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUTextureFormat format;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    for (i = 0; i < SDL_arraysize(errors); ++i) {
        window = CreateClaimedWindow(device, 64, 48);
        create_swapchain_error_window = GetNativeWindow(window);
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
        format = SDL_GetGPUSwapchainTextureFormat(device, window);

        *errors[i] = E_OUTOFMEMORY;
        CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR, SDL_GPU_PRESENTMODE_VSYNC));
        CheckFailedFrame(device, window);
        CHECK(!SDL_WindowSupportsGPUSwapchainComposition(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084));
        *errors[i] = S_OK;
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
        CHECK_INT(SDL_GetGPUSwapchainTextureFormat(device, window), format);
        CHECK(SetVSync(device, window, false));
        CHECK(SetVSync(device, window, true));
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

        /* The window can also be released after an error. */
        *errors[i] = E_OUTOFMEMORY;
        CHECK(!SetVSync(device, window, false));
        *errors[i] = S_OK;
        DestroyClaimedWindow(device, window);
    }
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static void change_frames_in_flight_with_error(void)
{
    SDL_GPUDevice *device;
    SDL_Window *windows[3];
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    for (i = 0; i < SDL_arraysize(windows); ++i) {
        windows[i] = CreateClaimedWindow(device, 64, 48);
    }

    create_swapchain_error_window = GetNativeWindow(windows[1]);
    create_swapchain_error = E_OUTOFMEMORY;
    CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 3));
    CHECK(D3D12_INTERNAL_FetchWindowData(windows[0])->swapchain != NULL);
    CHECK(D3D12_INTERNAL_FetchWindowData(windows[2])->swapchain != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, windows[0], 64, 48)));
    CheckFailedFrame(device, windows[1]);
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, windows[2], 64, 48)));
    create_swapchain_error = S_OK;
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, windows[1], 64, 48)));

    for (i = 0; i < SDL_arraysize(windows); ++i) {
        DestroyClaimedWindow(device, windows[i]);
    }
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* The parent is only needed to turn off the Alt+Enter shortcut of DXGI, so the window can be used without it. */
static void claim_window_without_swapchain_parent(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device, 64, 48);

    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    SDL_ReleaseWindowFromGPUDevice(device, window);

    swapchain_parent_error = E_NOINTERFACE;
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    swapchain_parent_error = S_OK;
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
}

/* Data that doesn't fit into a uniform buffer is an error, and doesn't change the data of any slot. */
static void large_uniform_data(void)
{
    static const char source[] =
        "cbuffer First : register(b0, space2) { uint4 first[2048]; };\n"
        "cbuffer Second : register(b1, space2) { uint4 second[2048]; };\n"
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store4(0, uint4(first[0].x, first[2047].w, second[0].x, second[2047].w));\n"
        "}\n";
    static const Uint32 bad_lengths[] = { UNIFORM_BUFFER_SIZE + 1, 4 * UNIFORM_BUFFER_SIZE, SDL_MAX_UINT32 };
    static Uint32 data[2][UNIFORM_BUFFER_SIZE / sizeof(Uint32)];
    static Uint8 large_data[4 * UNIFORM_BUFFER_SIZE];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipeline *pipeline = CreateComputePipeline(device, source, 0, 1, 2);
    SDL_GPUStorageBufferReadWriteBinding binding;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUComputePass *pass;
    Uint32 results[4];
    Uint32 i, slot;

    /* The whole buffer can be used */
    for (i = 0; i < SDL_arraysize(data[0]); ++i) {
        data[0][i] = 0x10000 + i;
        data[1][i] = 0x20000 + i;
    }
    commands = AcquireCommandBuffer(device);
    SDL_ClearError();
    for (slot = 0; slot < 2; ++slot) {
        SDL_PushGPUVertexUniformData(commands, slot, data[slot], sizeof(data[slot]));
        SDL_PushGPUFragmentUniformData(commands, slot, data[slot], sizeof(data[slot]));
        SDL_PushGPUComputeUniformData(commands, slot, data[slot], sizeof(data[slot]));
    }
    CHECK(*SDL_GetError() == '\0');

    SDL_memset(large_data, 0xDD, sizeof(large_data));
    for (i = 0; i < SDL_arraysize(bad_lengths); ++i) {
        SDL_ClearError();
        SDL_PushGPUVertexUniformData(commands, 0, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUFragmentUniformData(commands, 0, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUComputeUniformData(commands, 0, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
    }

    SDL_zero(binding);
    binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(results));
    pass = SDL_BeginGPUComputePass(commands, NULL, 0, &binding, 1);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    ReadBuffer(device, binding.buffer, results, sizeof(results));
    CHECK_INT(results[0], 0x10000);
    CHECK_INT(results[1], 0x10000 + 8191);
    CHECK_INT(results[2], 0x20000);
    CHECK_INT(results[3], 0x20000 + 8191);
    SDL_ReleaseGPUBuffer(device, binding.buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* This is what happens if the GPU hangs, or if its driver is updated. */
static void RemoveDevice(void)
{
    static const GUID iid_device5 = { 0x8b4f173b, 0x2fea, 0x4b80, { 0x8f, 0x58, 0x43, 0x07, 0x19, 0x1a, 0xb9, 0x5d } };
    ID3D12Device5 *device = NULL;

    if (FAILED(ID3D12Device_QueryInterface(test_renderer->device, &iid_device5, (void **)&device))) {
        SKIP("this version of Windows can't remove a device");
    }
    ID3D12Device5_RemoveDevice(device);
    ID3D12Device5_Release(device);
    REQUIRE(FAILED(ID3D12Device_GetDeviceRemovedReason(test_renderer->device)));
}

/* Nothing is running anymore on a device that was removed, so an app that waits for a fence must not do that forever. */
static void removed_device_fence(void)
{
    SDL_GPUDevice *device = CreateDevice();
    ID3D12Fence *gate = CloseGate();
    SDL_GPUFence *fence = SubmitAndAcquireFence(device);
    int i;

    CHECK(!SDL_QueryGPUFence(device, fence));
    RemoveDevice();
    CHECK(SDL_QueryGPUFence(device, fence));
    CHECK(SDL_WaitForGPUFences(device, true, &fence, 1));
    SDL_ReleaseGPUFence(device, fence);

    /* The command buffers can be used again, too. */
    CHECK_INT(test_renderer->submittedCommandBufferCount, 0);
    for (i = 0; i < 3; ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
        CHECK_INT(test_renderer->submittedCommandBufferCount, 0);
    }
    ID3D12Fence_Release(gate);
    DestroyDevice(device);
}

/* Such a device can't create new descriptor heaps, so there are only the ones that weren't used yet. */
static void removed_device_descriptors(void)
{
    static const char vertex_source[] =
        "float4 main(uint id : SV_VertexID) : SV_Position\n"
        "{\n"
        "    return float4((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0, 0.0, 1.0);\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return float4(1.0, 1.0, 1.0, 1.0);\n"
        "}\n";
    static const char compute_source[] =
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, 1);\n"
        "}\n";
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *graphics_pipeline;
    SDL_GPUComputePipeline *compute_pipeline;
    SDL_GPUBuffer *indirect_buffer;
    SDL_GPUBufferBinding index_binding;
    SDL_GPUColorTargetInfo target_info;
    SDL_GPUStorageBufferReadWriteBinding write_binding;
    SDL_GPUCommandBuffer *commands[6];
    Uint32 num_heaps, i;

    CheckFreedMemory();
    device = CreateDevice();
    graphics_pipeline = CreateGraphicsPipeline(device, vertex_source, fragment_source, NULL, 0, 0);
    compute_pipeline = CreateComputePipeline(device, compute_source, 0, 1, 0);
    indirect_buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDIRECT, 64);
    SDL_zero(index_binding);
    index_binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDEX, 64);
    SDL_zero(target_info);
    target_info.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1);
    SDL_zero(write_binding);
    write_binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 64);
    for (i = 0; i < SDL_arraysize(commands); ++i) {
        commands[i] = AcquireCommandBuffer(device);
    }
    num_heaps = test_renderer->gpuDescriptorHeapPools[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV].count;
    REQUIRE(num_heaps < SDL_arraysize(commands));

    RemoveDevice();
    for (i = 0; i < SDL_arraysize(commands); ++i) {
        SDL_GPURenderPass *render_pass;
        SDL_GPUComputePass *compute_pass;

        SDL_ClearError();
        render_pass = SDL_BeginGPURenderPass(commands[i], &target_info, 1, NULL);
        SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
        SDL_BindGPUIndexBuffer(render_pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
        SDL_DrawGPUIndexedPrimitives(render_pass, 3, 1, 0, 0, 0);
        SDL_DrawGPUPrimitivesIndirect(render_pass, indirect_buffer, 0, 1);
        SDL_DrawGPUIndexedPrimitivesIndirect(render_pass, indirect_buffer, 0, 1);
        SDL_EndGPURenderPass(render_pass);
        CHECK((*SDL_GetError() != '\0') == (i >= num_heaps));

        SDL_ClearError();
        compute_pass = SDL_BeginGPUComputePass(commands[i], NULL, 0, &write_binding, 1);
        SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        SDL_DispatchGPUComputeIndirect(compute_pass, indirect_buffer, 0);
        SDL_EndGPUComputePass(compute_pass);
        CHECK((*SDL_GetError() != '\0') == (i >= num_heaps));
    }
    for (i = 0; i < SDL_arraysize(commands); ++i) {
        SDL_SubmitGPUCommandBuffer(commands[i]);
    }

    SDL_ReleaseGPUBuffer(device, write_binding.buffer);
    SDL_ReleaseGPUTexture(device, target_info.texture);
    SDL_ReleaseGPUBuffer(device, index_binding.buffer);
    SDL_ReleaseGPUBuffer(device, indirect_buffer);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* There is no fence that was used before, and such a device can't create a new one. */
static void removed_device_submission(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *frame;
    Uint32 available;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    frame = DrawFrame(device, window, 64, 48);
    available = test_renderer->availableCommandBufferCount;
    REQUIRE(test_renderer->availableFenceCount == 0);
    RemoveDevice();

    SDL_ClearError();
    CHECK(!SDL_SubmitGPUCommandBuffer(frame));
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(test_renderer->availableCommandBufferCount, available + 1);
    CHECK_INT(D3D12_INTERNAL_FetchWindowData(window)->acquiredTextureCount, 0);
    CHECK(SDL_SubmitGPUCommandBufferAndAcquireFence(AcquireCommandBuffer(device)) == NULL);
    CHECK_INT(test_renderer->availableCommandBufferCount, available + 1);

    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* The memory of everything that was still used can be freed, although there is no fence to wait for. */
static void removed_device_wait_for_idle(void)
{
    static const Uint8 data[64];
    int expected_blocks = 0;
    int removed;

    CheckFreedMemory();
    for (removed = 0; removed < 2; ++removed) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(data));
        ID3D12Fence *gate = CloseGate();

        UploadToBuffer(device, buffer, data, sizeof(data));
        SDL_ReleaseGPUBuffer(device, buffer);
        CHECK_INT(test_renderer->submittedCommandBufferCount, 1);
        REQUIRE(test_renderer->availableFenceCount == 0);
        if (removed) {
            RemoveDevice();
        } else {
            OpenGate(gate);
        }
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(test_renderer->submittedCommandBufferCount, 0);
        ID3D12Fence_Release(gate);
        DestroyDevice(device);
        if (!removed) {
            expected_blocks = used_blocks;
        }
    }
    CHECK_INT(used_blocks, expected_blocks);
    CHECK_INT(double_frees, 0);
}

static void PushUniformData(SDL_GPUCommandBuffer *commands, const void *data, Uint32 size)
{
    SDL_PushGPUVertexUniformData(commands, 0, data, size);
    SDL_PushGPUFragmentUniformData(commands, 0, data, size);
    SDL_PushGPUComputeUniformData(commands, 0, data, size);
}

/* Such a device can't create new uniform buffers either, and those that were created before can't be mapped. */
static void removed_device_uniform_data(void)
{
    static const char vertex_source[] =
        "cbuffer Data : register(b0, space1) { float4 position; };\n"
        "float4 main(uint id : SV_VertexID) : SV_Position\n"
        "{\n"
        "    return position * id;\n"
        "}\n";
    static const char fragment_source[] =
        "cbuffer Data : register(b0, space3) { float4 color; };\n"
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return color;\n"
        "}\n";
    static const char compute_source[] =
        "cbuffer Data : register(b0, space2) { uint value; };\n"
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, value);\n"
        "}\n";
    static const Uint8 data[1024];
    enum { NO_BUFFERS, UNUSED_BUFFERS, FULL_BUFFERS, NUM_STATES } state;
    int expected_blocks = 0;

    CheckFreedMemory();
    for (state = NO_BUFFERS; state < NUM_STATES; ++state) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUGraphicsPipeline *graphics_pipeline = CreateGraphicsPipeline(device, vertex_source, fragment_source, NULL, 1, 0);
        SDL_GPUComputePipeline *compute_pipeline = CreateComputePipeline(device, compute_source, 0, 1, 1);
        SDL_GPUStorageBufferReadWriteBinding write_binding;
        SDL_GPUColorTargetInfo target_info;
        SDL_GPUCommandBuffer *commands;
        SDL_GPURenderPass *render_pass;
        SDL_GPUComputePass *compute_pass;
        Uint32 i;

        SDL_zero(target_info);
        target_info.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1);
        SDL_zero(write_binding);
        write_binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 64);

        commands = AcquireCommandBuffer(device);
        if (state == UNUSED_BUFFERS) {
            SDL_PushGPUVertexUniformData(commands, 0, data, sizeof(data));
            SDL_PushGPUFragmentUniformData(commands, 0, data, sizeof(data));
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
            CHECK(SDL_WaitForGPUIdle(device));
            CHECK(test_renderer->uniformBufferPoolCount > 0);
            commands = AcquireCommandBuffer(device);
        } else if (state == FULL_BUFFERS) {
            for (i = 0; i < UNIFORM_BUFFER_SIZE / sizeof(data) - 1; ++i) {
                PushUniformData(commands, data, sizeof(data));
            }
        }

        RemoveDevice();
        SDL_ClearError();
        SDL_PushGPUVertexUniformData(commands, 0, data, sizeof(data));
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUFragmentUniformData(commands, 0, data, sizeof(data));
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUComputeUniformData(commands, 0, data, sizeof(data));
        CHECK(*SDL_GetError() != '\0');

        render_pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
        SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(render_pass);
        compute_pass = SDL_BeginGPUComputePass(commands, NULL, 0, &write_binding, 1);
        SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        SDL_EndGPUComputePass(compute_pass);
        SDL_SubmitGPUCommandBuffer(commands);

        SDL_ReleaseGPUBuffer(device, write_binding.buffer);
        SDL_ReleaseGPUTexture(device, target_info.texture);
        SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
        SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
        DestroyDevice(device);
        if (state == NO_BUFFERS) {
            expected_blocks = used_blocks;
        }
        CHECK_INT(used_blocks, expected_blocks);
    }
    CHECK_INT(double_frees, 0);
}

/* These are often the first functions that fail on such a device. */
static void removed_device_error(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device, 64, 48);
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 64);
    SDL_GPUCommandBuffer *frame;

    CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
    CHECK(SDL_WaitForGPUIdle(device));
    frame = DrawFrame(device, window, 64, 48);
    REQUIRE(test_renderer->availableFenceCount > 0);
    RemoveDevice();

    SDL_ClearError();
    CHECK(SDL_MapGPUTransferBuffer(device, transfer, false) == NULL);
    CHECK(*SDL_GetError() != '\0');
    SDL_ClearError();
    CHECK(!SDL_SubmitGPUCommandBuffer(frame));
    CHECK(*SDL_GetError() != '\0');

    SDL_ReleaseGPUTransferBuffer(device, transfer);
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
}

static void create_device_with_error(void)
{
    static const HRESULT errors[] = { E_OUTOFMEMORY, DXGI_ERROR_DEVICE_REMOVED };
    int i;

    CheckFreedMemory();
    DestroyDevice(CreateDevice());
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    for (i = 0; i < SDL_arraysize(errors); ++i) {
        create_command_queue_error = errors[i];
        SDL_ClearError();
        CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12") == NULL);
        CHECK(SDL_strstr(SDL_GetError(), "D3D12CommandQueue") != NULL);
    }
    create_command_queue_error = S_OK;
    DestroyDevice(CreateDevice());
    CHECK_INT(double_frees, 0);
}

/* Uses the parts of a device that are created together with it. */
static void CheckNewDevice(SDL_GPUDevice *device, SDL_Window *window)
{
    static const char vertex_source[] =
        "float4 main(float4 position : TEXCOORD0) : SV_Position\n"
        "{\n"
        "    return position;\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return float4(1.0, 1.0, 1.0, 1.0);\n"
        "}\n";
    static const Uint8 pixel[] = { 12, 34, 56, 78 };
    SDL_GPUVertexBufferDescription description;
    SDL_GPUVertexAttribute attribute;
    SDL_GPUVertexInputState vertex_input;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUBlitInfo blit;
    Uint8 result[sizeof(pixel)];

    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

    SDL_zero(description);
    description.pitch = 4 * sizeof(float);
    SDL_zero(attribute);
    attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    SDL_zero(vertex_input);
    vertex_input.vertex_buffer_descriptions = &description;
    vertex_input.num_vertex_buffers = 1;
    vertex_input.vertex_attributes = &attribute;
    vertex_input.num_vertex_attributes = 1;
    SDL_ReleaseGPUGraphicsPipeline(device, CreateGraphicsPipeline(device, vertex_source, fragment_source, &vertex_input, 0, 0));

    SDL_zero(blit);
    blit.source.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1);
    blit.source.w = 1;
    blit.source.h = 1;
    blit.destination = blit.source;
    blit.destination.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, 1);
    UploadToTexture(device, blit.source.texture, 0, 1, pixel, sizeof(pixel));
    for (blit.filter = SDL_GPU_FILTER_NEAREST; blit.filter <= SDL_GPU_FILTER_LINEAR; ++blit.filter) {
        commands = AcquireCommandBuffer(device);
        SDL_BlitGPUTexture(commands, &blit);
        CHECK(SDL_SubmitGPUCommandBuffer(commands));
        SDL_zeroa(result);
        ReadTexture(device, blit.destination.texture, 0, 1, result, sizeof(result));
        CHECK(SDL_memcmp(result, pixel, sizeof(pixel)) == 0);
    }
    SDL_ReleaseGPUTexture(device, blit.source.texture);
    SDL_ReleaseGPUTexture(device, blit.destination.texture);
}

/* If a part of the new device has no memory, then the device isn't created, or it works without that part. */
static void create_device_out_of_memory(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    HWND native_window;
    bool failed;
    int num_failures = 0;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    native_window = GetNativeWindow(window);
    CheckNewDevice(device, window);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);

    props = SDL_CreateProperties();
    CHECK(SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12"));
    CHECK(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false));
    CHECK(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN, true));
    /* This is quicker, because SDL doesn't need to create another device to look at its features. */
    CHECK(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_D3D12_ALLOW_FEWER_RESOURCE_SLOTS_BOOLEAN, true));
    do {
        const int expected_blocks = used_blocks;

        SDL_ClearError();
        allocations_until_failure = ++i;
        device = SDL_CreateGPUDeviceWithProperties(props);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        if (device) {
            test_renderer = (D3D12Renderer *)device->driverData;
            CheckNewDevice(device, window);
            SDL_DestroyGPUDevice(device);
        } else {
            CHECK(failed);
            CHECK(*SDL_GetError() != '\0');
            ++num_failures;
        }
        CHECK_INT(used_blocks, expected_blocks);
    } while (failed);
    CHECK(num_failures > 40);

    SDL_DestroyProperties(props);
    SDL_DestroyWindow(window);
    DestroyWindow(native_window);
    SDL_Quit();
    CHECK_INT(double_frees, 0);
}

/* Fails each of the allocations for a new command buffer. */
static void command_buffer_out_of_memory(void)
{
    static const char vertex_source[] =
        "float4 main(uint id : SV_VertexID) : SV_Position\n"
        "{\n"
        "    return float4((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0, 0.0, 1.0);\n"
        "}\n";
    static const char fragment_source[] =
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return float4(1.0, 1.0, 1.0, 1.0);\n"
        "}\n";
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUColorTargetInfo target_info;
    bool failed;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    pipeline = CreateGraphicsPipeline(device, vertex_source, fragment_source, NULL, 0, 0);
    SDL_zero(target_info);
    target_info.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 4, 1);
    REQUIRE(test_renderer->availableCommandBufferCount == 0);
    do {
        SDL_GPUCommandBuffer *commands;

        allocations_until_failure = ++i;
        commands = SDL_AcquireGPUCommandBuffer(device);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK((commands == NULL) == failed);
        if (commands) {
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(pass);
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
        }
    } while (failed);
    CHECK(i > 10);

    SDL_ReleaseGPUTexture(device, target_info.texture);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Fails each of the allocations for a new texture. */
static void texture_out_of_memory(void)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUDevice *device;
    SDL_Window *window;
    bool failed;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 3;
    SDL_ReleaseGPUTexture(device, SDL_CreateGPUTexture(device, &info));
    do {
        const Uint32 free_views = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV]->freeDescriptorCount;
        const Uint32 free_targets = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount;
        const int expected_blocks = used_blocks;
        SDL_GPUTexture *texture;

        allocations_until_failure = ++i;
        texture = SDL_CreateGPUTexture(device, &info);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        if (texture) {
            SDL_ReleaseGPUTexture(device, texture);
        } else {
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV]->freeDescriptorCount, free_views);
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount, free_targets);
            CHECK_INT(used_blocks, expected_blocks);
        }
        CHECK(texture || failed);
    } while (failed);
    CHECK(i > 5);

    /* The same for a window: one allocation for its data, and 4 for each of the 2 textures of its swapchain. */
    window = CreateClaimedWindow(device, 64, 48);
    REQUIRE(D3D12_INTERNAL_FetchWindowData(window)->swapchainTextureCount == 2);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    for (i = 1; i <= 1 + 2 * 4; ++i) {
        const Uint32 free_targets = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount;
        const int expected_blocks = used_blocks;

        allocations_until_failure = i;
        CHECK(!SDL_ClaimWindowForGPUDevice(device, window));
        CHECK_INT(allocations_until_failure, 0);
        allocations_until_failure = 0;
        CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount, free_targets);
        CHECK_INT(used_blocks, expected_blocks);
    }
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static bool ClaimWindowWithoutDescriptors(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_ClearError();
    return !SDL_ClaimWindowForGPUDevice(device, window) && SDL_strstr(SDL_GetError(), "descriptor heap") != NULL;
}

/* Everything that needs a descriptor fails if all of them are used, and there is no memory for more. */
static void no_descriptors(void)
{
    static const SDL_GPUTextureUsageFlags texture_usages[] = {
        SDL_GPU_TEXTUREUSAGE_SAMPLER,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE
    };
    static const SDL_GPUBufferUsageFlags buffer_usages[] = {
        SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
        SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE
    };
    D3D12StagingDescriptor used;
    SDL_GPUTextureCreateInfo texture_info;
    SDL_GPUBufferCreateInfo buffer_info;
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUDevice *device;
    SDL_Window *window;
    Uint32 free_views;
    int type, i, failing;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    SDL_ReleaseWindowFromGPUDevice(device, window);

    /* There is one left for the render targets, but a texture with two levels needs two of them. */
    for (type = 0; type < D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES; ++type) {
        const Uint32 left = (type == D3D12_DESCRIPTOR_HEAP_TYPE_RTV || type == D3D12_DESCRIPTOR_HEAP_TYPE_DSV) ? 1 : 0;

        while (test_renderer->stagingDescriptorPools[type]->freeDescriptorCount > left) {
            REQUIRE(D3D12_INTERNAL_AssignStagingDescriptorHandle(test_renderer, (D3D12_DESCRIPTOR_HEAP_TYPE)type, &used));
        }
    }
    SDL_zero(texture_info);
    texture_info.type = SDL_GPU_TEXTURETYPE_2D;
    texture_info.width = 4;
    texture_info.height = 4;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 2;
    SDL_zero(buffer_info);
    buffer_info.size = 64;
    SDL_zero(sampler_info);

    for (failing = 1; failing >= 0; --failing) {
        create_descriptor_heap_error = failing ? E_OUTOFMEMORY : S_OK;
        for (i = 0; i < SDL_arraysize(texture_usages); ++i) {
            SDL_GPUTexture *texture;

            texture_info.usage = texture_usages[i];
            texture_info.format = (i == 2) ? SDL_GPU_TEXTUREFORMAT_D16_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            SDL_ClearError();
            texture = SDL_CreateGPUTexture(device, &texture_info);
            CHECK((texture == NULL) == failing);
            CHECK((*SDL_GetError() != '\0') == failing);
            SDL_ReleaseGPUTexture(device, texture);
        }
        for (i = 0; i < SDL_arraysize(buffer_usages); ++i) {
            SDL_GPUBuffer *buffer;

            buffer_info.usage = buffer_usages[i];
            buffer = SDL_CreateGPUBuffer(device, &buffer_info);
            CHECK((buffer == NULL) == failing);
            SDL_ReleaseGPUBuffer(device, buffer);
        }
        if (failing) {
            CHECK(SDL_CreateGPUSampler(device, &sampler_info) == NULL);
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount, 1);
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_DSV]->freeDescriptorCount, 1);
            CHECK(ClaimWindowWithoutDescriptors(device, window));

            /* Now there are enough for the views, but not for the render targets of the window. */
            create_descriptor_heap_error = S_OK;
            REQUIRE(D3D12_INTERNAL_AssignStagingDescriptorHandle(test_renderer, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, &used));
            create_descriptor_heap_error = E_OUTOFMEMORY;
            free_views = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV]->freeDescriptorCount;
            CHECK(ClaimWindowWithoutDescriptors(device, window));
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV]->freeDescriptorCount, free_views);
            CHECK_INT(test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV]->freeDescriptorCount, 1);
        } else {
            SDL_GPUSampler *sampler = SDL_CreateGPUSampler(device, &sampler_info);

            CHECK(sampler != NULL);
            SDL_ReleaseGPUSampler(device, sampler);
            CHECK(SDL_ClaimWindowForGPUDevice(device, window));
            CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
        }
    }
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* A command buffer keeps lists of what it uses. This is more than a new one has room for. */
#define NUM_USED 6

/* The rows of the textures are aligned like D3D12 wants it, so that copying them needs no other buffer. */
#define TEXTURE_SIZE 64
#define TEXTURE_BYTES (TEXTURE_SIZE * TEXTURE_SIZE * 4)

/* Everything that a command buffer can use */
typedef struct UsedResources
{
    SDL_GPUTexture *targets[NUM_USED];
    SDL_GPUTexture *textures[NUM_USED];
    SDL_GPUSampler *samplers[NUM_USED];
    SDL_GPUBuffer *vertex_buffers[NUM_USED];
    SDL_GPUBuffer *storage_buffers[NUM_USED];
    SDL_GPUGraphicsPipeline *graphics_pipelines[NUM_USED];
    SDL_GPUComputePipeline *compute_pipelines[NUM_USED];

    /* The objects of D3D12 for all of these, except the samplers that don't have any */
    IUnknown *objects[6 * NUM_USED];
    int num_objects;
} UsedResources;

static void HoldObject(UsedResources *used, void *object)
{
    IUnknown *unknown = (IUnknown *)object;

    IUnknown_AddRef(unknown);
    used->objects[used->num_objects++] = unknown;
}

/* Counts the objects that weren't released by SDL yet */
static int CountUsedObjects(const UsedResources *used)
{
    int count = 0;
    int i;

    for (i = 0; i < used->num_objects; ++i) {
        IUnknown_AddRef(used->objects[i]);
        if (IUnknown_Release(used->objects[i]) > 1) {
            ++count;
        }
    }
    return count;
}

static void CreateUsedResources(SDL_GPUDevice *device, UsedResources *used)
{
    static const char vertex_source[] =
        "float4 main(float2 position : TEXCOORD0) : SV_Position\n"
        "{\n"
        "    return float4(position, 0.0, 1.0);\n"
        "}\n";
    static const char fragment_source[] =
        "Texture2D<float4> image : register(t0, space2);\n"
        "SamplerState image_sampler : register(s0, space2);\n"
        "float4 main() : SV_Target0\n"
        "{\n"
        "    return image.Sample(image_sampler, float2(0.5, 0.5));\n"
        "}\n";
    static const char compute_source[] =
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, %d);\n"
        "}\n";
    static const float positions[3][2] = { { -1.0f, 1.0f }, { 3.0f, 1.0f }, { -1.0f, -3.0f } };
    SDL_GPUVertexBufferDescription vertex_buffer;
    SDL_GPUVertexAttribute attribute;
    SDL_GPUVertexInputState vertex_input;
    SDL_GPUSamplerCreateInfo sampler_info;
    char source[256];
    int i;

    SDL_zero(vertex_buffer);
    vertex_buffer.pitch = sizeof(positions[0]);
    SDL_zero(attribute);
    attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    SDL_zero(vertex_input);
    vertex_input.vertex_buffer_descriptions = &vertex_buffer;
    vertex_input.num_vertex_buffers = 1;
    vertex_input.vertex_attributes = &attribute;
    vertex_input.num_vertex_attributes = 1;
    SDL_zero(sampler_info);

    SDL_zerop(used);
    for (i = 0; i < NUM_USED; ++i) {
        const Uint8 color[4] = { (Uint8)(10 + i), 20, 30, 40 };

        used->targets[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, TEXTURE_SIZE, 1);
        used->textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1);
        UploadToTexture(device, used->textures[i], 0, 1, color, sizeof(color));
        used->samplers[i] = SDL_CreateGPUSampler(device, &sampler_info);
        REQUIRE(used->samplers[i] != NULL);
        used->vertex_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(positions));
        UploadToBuffer(device, used->vertex_buffers[i], positions, sizeof(positions));
        used->storage_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(Uint32));
        used->graphics_pipelines[i] = CreateGraphicsPipeline(device, vertex_source, fragment_source, &vertex_input, 0, 1);
        SDL_snprintf(source, sizeof(source), compute_source, 50 + i);
        used->compute_pipelines[i] = CreateComputePipeline(device, source, 0, 1, 0);

        HoldObject(used, ((D3D12TextureContainer *)used->targets[i])->activeTexture->resource);
        HoldObject(used, ((D3D12TextureContainer *)used->textures[i])->activeTexture->resource);
        HoldObject(used, ((D3D12BufferContainer *)used->vertex_buffers[i])->activeBuffer->handle);
        HoldObject(used, ((D3D12BufferContainer *)used->storage_buffers[i])->activeBuffer->handle);
        HoldObject(used, ((D3D12GraphicsPipeline *)used->graphics_pipelines[i])->pipelineState);
        HoldObject(used, ((D3D12ComputePipeline *)used->compute_pipelines[i])->pipelineState);
    }
}

static void ReleaseUsedResources(SDL_GPUDevice *device, UsedResources *used)
{
    int i;

    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUTexture(device, used->targets[i]);
        SDL_ReleaseGPUTexture(device, used->textures[i]);
        SDL_ReleaseGPUSampler(device, used->samplers[i]);
        SDL_ReleaseGPUBuffer(device, used->vertex_buffers[i]);
        SDL_ReleaseGPUBuffer(device, used->storage_buffers[i]);
        SDL_ReleaseGPUGraphicsPipeline(device, used->graphics_pipelines[i]);
        SDL_ReleaseGPUComputePipeline(device, used->compute_pipelines[i]);
    }
}

static void WriteStorageBuffer(SDL_GPUCommandBuffer *commands, SDL_GPUBuffer *buffer, SDL_GPUComputePipeline *pipeline)
{
    SDL_GPUStorageBufferReadWriteBinding binding;
    SDL_GPUComputePass *pass;

    SDL_zero(binding);
    binding.buffer = buffer;
    pass = SDL_BeginGPUComputePass(commands, NULL, 0, &binding, 1);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
}

static void DownloadTexture(SDL_GPUCopyPass *pass, SDL_GPUTexture *texture, SDL_GPUTransferBuffer *transfer, Uint32 offset)
{
    SDL_GPUTextureRegion region;
    SDL_GPUTextureTransferInfo destination;

    SDL_zero(region);
    region.texture = texture;
    region.w = TEXTURE_SIZE;
    region.h = TEXTURE_SIZE;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = transfer;
    destination.offset = offset;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
}

static void DownloadBuffer(SDL_GPUCopyPass *pass, SDL_GPUBuffer *buffer, Uint32 size, SDL_GPUTransferBuffer *transfer, Uint32 offset)
{
    SDL_GPUBufferRegion region;
    SDL_GPUTransferBufferLocation destination;

    region.buffer = buffer;
    region.offset = 0;
    region.size = size;
    destination.transfer_buffer = transfer;
    destination.offset = offset;
    SDL_DownloadFromGPUBuffer(pass, &region, &destination);
}

/* Uses all of the resources, and copies the results to the transfer buffer: first the targets, then the buffers. */
static void UseResources(SDL_GPUCommandBuffer *commands, const UsedResources *used, SDL_GPUTransferBuffer *results)
{
    SDL_GPUCopyPass *copy_pass;
    int i;

    for (i = 0; i < NUM_USED; ++i) {
        SDL_GPUColorTargetInfo target_info;
        SDL_GPUTextureSamplerBinding sampler_binding;
        SDL_GPUBufferBinding buffer_binding;
        SDL_GPURenderPass *pass;

        SDL_zero(target_info);
        target_info.texture = used->targets[i];
        target_info.load_op = SDL_GPU_LOADOP_CLEAR;
        target_info.store_op = SDL_GPU_STOREOP_STORE;
        sampler_binding.texture = used->textures[i];
        sampler_binding.sampler = used->samplers[i];
        SDL_zero(buffer_binding);
        buffer_binding.buffer = used->vertex_buffers[i];
        pass = SDL_BeginGPURenderPass(commands, &target_info, 1, NULL);
        SDL_BindGPUGraphicsPipeline(pass, used->graphics_pipelines[i]);
        SDL_BindGPUFragmentSamplers(pass, 0, &sampler_binding, 1);
        SDL_BindGPUVertexBuffers(pass, 0, &buffer_binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        WriteStorageBuffer(commands, used->storage_buffers[i], used->compute_pipelines[i]);
    }
    copy_pass = SDL_BeginGPUCopyPass(commands);
    for (i = 0; i < NUM_USED; ++i) {
        DownloadTexture(copy_pass, used->targets[i], results, i * TEXTURE_BYTES);
        DownloadBuffer(copy_pass, used->storage_buffers[i], sizeof(Uint32), results, NUM_USED * TEXTURE_BYTES + i * sizeof(Uint32));
    }
    SDL_EndGPUCopyPass(copy_pass);
}

/* What was released must exist until the command buffer that uses it is done, even if there is no memory
   to remember that it is used. */
static void released_resources_without_memory(void)
{
    static Uint32 data[NUM_USED * (TEXTURE_BYTES / 4 + 1)];
    SDL_GPUDevice *device;
    SDL_GPUTransferBuffer *results;
    int cancel, i;

    CheckFreedMemory();
    device = CreateDevice();
    results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(data));
    for (cancel = 0; cancel < 2; ++cancel) {
        const D3D12StagingDescriptorPool *samplers = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER];
        SDL_GPUCommandBuffer *commands;
        UsedResources used;
        Uint32 free_samplers;

        CreateUsedResources(device, &used);
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(CountUsedObjects(&used), used.num_objects);
        free_samplers = samplers->freeDescriptorCount;

        commands = AcquireCommandBuffer(device);
        out_of_memory = true;
        UseResources(commands, &used, results);
        out_of_memory = false;
        ReleaseUsedResources(device, &used);
        CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(CountUsedObjects(&used), used.num_objects);
        CHECK_INT(samplers->freeDescriptorCount, free_samplers);

        if (cancel) {
            CHECK(SDL_CancelGPUCommandBuffer(commands));
        } else {
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
        }
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(CountUsedObjects(&used), 0);
        CHECK_INT(samplers->freeDescriptorCount, free_samplers + NUM_USED);

        if (!cancel) {
            ReadTransferBuffer(device, results, data, sizeof(data));
            for (i = 0; i < NUM_USED; ++i) {
                CHECK_INT(SDL_Swap32LE(data[(i + 1) * TEXTURE_BYTES / 4 - 1]), 0x281E140A + i);
                CHECK_INT(data[NUM_USED * TEXTURE_BYTES / 4 + i], 50 + i);
            }
        }
        for (i = 0; i < used.num_objects; ++i) {
            IUnknown_Release(used.objects[i]);
        }
    }
    SDL_ReleaseGPUTransferBuffer(device, results);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Writes the data to both, and doesn't wait for anything that still uses them. */
static void UploadWithCycling(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, SDL_GPUTransferBuffer *transfer, SDL_GPUBuffer *buffer, SDL_GPUTexture *texture, int value)
{
    void *mapped = SDL_MapGPUTransferBuffer(device, transfer, true);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation buffer_source;
    SDL_GPUBufferRegion buffer_region;
    SDL_GPUTextureTransferInfo texture_source;
    SDL_GPUTextureRegion texture_region;

    REQUIRE(mapped != NULL);
    SDL_memset(mapped, value, TEXTURE_BYTES);
    SDL_UnmapGPUTransferBuffer(device, transfer);

    buffer_source.transfer_buffer = transfer;
    buffer_source.offset = 0;
    buffer_region.buffer = buffer;
    buffer_region.offset = 0;
    buffer_region.size = TEXTURE_BYTES;
    SDL_UploadToGPUBuffer(pass, &buffer_source, &buffer_region, true);
    SDL_zero(texture_source);
    texture_source.transfer_buffer = transfer;
    SDL_zero(texture_region);
    texture_region.texture = texture;
    texture_region.w = TEXTURE_SIZE;
    texture_region.h = TEXTURE_SIZE;
    texture_region.d = 1;
    SDL_UploadToGPUTexture(pass, &texture_source, &texture_region, true);
    SDL_EndGPUCopyPass(pass);
}

static bool HasOnly(const Uint8 *data, Uint32 size, int value)
{
    Uint32 i;

    for (i = 0; i < size; ++i) {
        if (data[i] != value) {
            printf("byte %u is %d instead of %d\n", (unsigned int)i, data[i], value);
            return false;
        }
    }
    return true;
}

/* Cycling must not hand out what a command buffer still uses. */
static void cycled_resources_without_memory(void)
{
    static Uint8 data[3 * TEXTURE_BYTES];
    SDL_GPUDevice *device;
    SDL_GPUBuffer *other_buffers[NUM_USED];
    SDL_GPUTexture *other_textures[NUM_USED];
    SDL_GPUBuffer *buffer, *copy;
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *transfer, *results;
    SDL_GPUTransferBufferLocation upload_source;
    SDL_GPUBufferRegion upload_region;
    SDL_GPUCommandBuffer *commands[2];
    SDL_GPUCopyPass *pass;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    for (i = 0; i < NUM_USED; ++i) {
        other_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
        other_textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1);
    }
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, TEXTURE_BYTES);
    copy = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, TEXTURE_BYTES);
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, TEXTURE_SIZE, 1);
    transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, TEXTURE_BYTES);
    results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(data));
    commands[0] = AcquireCommandBuffer(device);
    UploadWithCycling(device, commands[0], transfer, buffer, texture, 11);
    CHECK(SDL_SubmitGPUCommandBuffer(commands[0]));
    CHECK(SDL_WaitForGPUIdle(device));

    for (i = 0; i < SDL_arraysize(commands); ++i) {
        commands[i] = AcquireCommandBuffer(device);
    }
    out_of_memory = true;
    pass = SDL_BeginGPUCopyPass(commands[0]);
    for (i = 1; i < NUM_USED; ++i) {
        SDL_GPUBufferLocation buffers[2];
        SDL_GPUTextureLocation textures[2];

        SDL_zeroa(buffers);
        buffers[0].buffer = other_buffers[i - 1];
        buffers[1].buffer = other_buffers[i];
        SDL_CopyGPUBufferToBuffer(pass, &buffers[0], &buffers[1], 16, false);
        SDL_zeroa(textures);
        textures[0].texture = other_textures[i - 1];
        textures[1].texture = other_textures[i];
        SDL_CopyGPUTextureToTexture(pass, &textures[0], &textures[1], 1, 1, 1, false);
    }
    DownloadBuffer(pass, buffer, TEXTURE_BYTES, results, 0);
    DownloadTexture(pass, texture, results, TEXTURE_BYTES);
    upload_source.transfer_buffer = transfer;
    upload_source.offset = 0;
    upload_region.buffer = copy;
    upload_region.offset = 0;
    upload_region.size = TEXTURE_BYTES;
    SDL_UploadToGPUBuffer(pass, &upload_source, &upload_region, false);
    DownloadBuffer(pass, copy, TEXTURE_BYTES, results, 2 * TEXTURE_BYTES);
    SDL_EndGPUCopyPass(pass);
    out_of_memory = false;

    /* The GPU gets to this first, but it doesn't change what the other command buffer sees. */
    UploadWithCycling(device, commands[1], transfer, buffer, texture, 22);
    CHECK(SDL_SubmitGPUCommandBuffer(commands[1]));
    CHECK(SDL_SubmitGPUCommandBuffer(commands[0]));
    CHECK(SDL_WaitForGPUIdle(device));
    ReadTransferBuffer(device, results, data, sizeof(data));
    CHECK(HasOnly(data, TEXTURE_BYTES, 11));
    CHECK(HasOnly(data + TEXTURE_BYTES, TEXTURE_BYTES, 11));
    CHECK(HasOnly(data + 2 * TEXTURE_BYTES, TEXTURE_BYTES, 11));
    ReadBuffer(device, buffer, data, TEXTURE_BYTES);
    CHECK(HasOnly(data, TEXTURE_BYTES, 22));
    ReadTexture(device, texture, 0, TEXTURE_SIZE, data, TEXTURE_BYTES);
    CHECK(HasOnly(data, TEXTURE_BYTES, 22));

    /* They can be used again when the command buffers are done, so there are never more than two of them. */
    for (i = 0; i < 4; ++i) {
        commands[0] = AcquireCommandBuffer(device);
        UploadWithCycling(device, commands[0], transfer, buffer, texture, 33);
        CHECK(SDL_SubmitGPUCommandBuffer(commands[0]));
        CHECK(SDL_WaitForGPUIdle(device));
    }
    CHECK_INT(((D3D12BufferContainer *)buffer)->bufferCount, 2);
    CHECK_INT(((D3D12BufferContainer *)transfer)->bufferCount, 2);
    CHECK_INT(((D3D12TextureContainer *)texture)->textureCount, 2);

    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUBuffer(device, other_buffers[i]);
        SDL_ReleaseGPUTexture(device, other_textures[i]);
    }
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUBuffer(device, copy);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, results);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Creates fences that can be used again later, when there is no memory for new ones. */
static void CreateFences(SDL_GPUDevice *device)
{
    CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
    CHECK(SDL_WaitForGPUIdle(device));
    REQUIRE(test_renderer->availableFenceCount > 0);
}

static void WaitWithoutMemory(SDL_GPUDevice *device)
{
    out_of_memory = true;
    CHECK(SDL_WaitForGPUIdle(device));
    out_of_memory = false;
}

static void CheckUniformBufferPool(Uint32 count)
{
    CHECK_INT(test_renderer->uniformBufferPoolCount, count);
    CHECK(count <= test_renderer->uniformBufferPoolCapacity);
}

/* These have to be returned to the pool, so the command buffer can't use one that it has no memory to remember. */
static void uniform_buffers_without_memory(void)
{
    static const char source[] =
        "cbuffer Data : register(b0, space2) { uint value; };\n"
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, value);\n"
        "}\n";
    const Uint32 value = 1234;
    SDL_GPUDevice *device;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUBuffer *buffer;
    SDL_GPUCommandBuffer *commands[2];
    Uint32 result;
    Uint32 i;

    CheckFreedMemory();
    device = CreateDevice();
    pipeline = CreateComputePipeline(device, source, 0, 1, 1);
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(value));
    CreateFences(device);
    for (i = 0; i < SDL_arraysize(commands); ++i) {
        commands[i] = AcquireCommandBuffer(device);
    }

    /* Returning all of them doesn't need memory. */
    for (i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; ++i) {
        SDL_PushGPUVertexUniformData(commands[0], i, &value, sizeof(value));
        SDL_PushGPUFragmentUniformData(commands[0], i, &value, sizeof(value));
        SDL_PushGPUComputeUniformData(commands[0], i, &value, sizeof(value));
    }
    CHECK(SDL_SubmitGPUCommandBuffer(commands[0]));
    WaitWithoutMemory(device);
    CheckUniformBufferPool(3 * MAX_UNIFORM_BUFFERS_PER_STAGE);

    /* A new command buffer can remember four of them. */
    out_of_memory = true;
    for (i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; ++i) {
        SDL_ClearError();
        SDL_PushGPUComputeUniformData(commands[1], i, &value, sizeof(value));
        CHECK(*SDL_GetError() == '\0');
    }
    for (i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; ++i) {
        SDL_ClearError();
        SDL_PushGPUVertexUniformData(commands[1], i, &value, sizeof(value));
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUFragmentUniformData(commands[1], i, &value, sizeof(value));
        CHECK(*SDL_GetError() != '\0');
    }
    WriteStorageBuffer(commands[1], buffer, pipeline);
    out_of_memory = false;
    CheckUniformBufferPool(2 * MAX_UNIFORM_BUFFERS_PER_STAGE);
    SDL_ClearError();
    SDL_PushGPUVertexUniformData(commands[1], 0, &value, sizeof(value));
    CHECK(*SDL_GetError() == '\0');
    CHECK(SDL_SubmitGPUCommandBuffer(commands[1]));
    WaitWithoutMemory(device);
    CheckUniformBufferPool(3 * MAX_UNIFORM_BUFFERS_PER_STAGE);
    ReadBuffer(device, buffer, &result, sizeof(result));
    CHECK_INT(result, value);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* This is also what happens after many draws or dispatches with different bindings. Returns true if there was no error. */
static bool DispatchWithNewDescriptorHeaps(SDL_GPUCommandBuffer *commands, SDL_GPUBuffer *buffer, SDL_GPUComputePipeline *pipeline)
{
    D3D12DescriptorHeap *heap = ((D3D12CommandBuffer *)commands)->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV];

    if (heap) {
        heap->currentDescriptorIndex = heap->maxDescriptors;
    }
    SDL_ClearError();
    WriteStorageBuffer(commands, buffer, pipeline);
    return *SDL_GetError() == '\0';
}

static void CheckDescriptorHeapPools(Uint32 count)
{
    int i;

    for (i = 0; i < SDL_arraysize(test_renderer->gpuDescriptorHeapPools); ++i) {
        CHECK_INT(test_renderer->gpuDescriptorHeapPools[i].count, count);
        CHECK(count <= test_renderer->gpuDescriptorHeapPools[i].capacity);
    }
}

/* The same for the heaps with the descriptors that the shaders use. */
static void descriptor_heaps_without_memory(void)
{
    static const char source[] =
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.InterlockedAdd(0, 1);\n"
        "}\n";
    const Uint32 zero = 0;
    SDL_GPUDevice *device;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUBuffer *buffer;
    SDL_GPUCommandBuffer *commands[2];
    Uint32 num_dispatches;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    pipeline = CreateComputePipeline(device, source, 0, 1, 0);
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(zero));
    UploadToBuffer(device, buffer, &zero, sizeof(zero));
    CreateFences(device);
    for (i = 0; i < SDL_arraysize(commands); ++i) {
        commands[i] = AcquireCommandBuffer(device);
    }

    /* Returning all of them doesn't need memory, although there are more than a new device has. */
    CheckDescriptorHeapPools(4);
    for (i = 0; i < 5; ++i) {
        CHECK(DispatchWithNewDescriptorHeaps(commands[0], buffer, pipeline));
    }
    CheckDescriptorHeapPools(0);
    CHECK(SDL_SubmitGPUCommandBuffer(commands[0]));
    WaitWithoutMemory(device);
    CheckDescriptorHeapPools(5);

    /* A new command buffer can remember two of each. After that, there is first no memory for a third one of both.
       Then only one of them fails once, when the pipeline is bound, and the dispatch can try it again. */
    out_of_memory = true;
    CHECK(DispatchWithNewDescriptorHeaps(commands[1], buffer, pipeline));
    CHECK(DispatchWithNewDescriptorHeaps(commands[1], buffer, pipeline));
    CHECK(!DispatchWithNewDescriptorHeaps(commands[1], buffer, pipeline));
    out_of_memory = false;
    CheckDescriptorHeapPools(3);
    allocations_until_failure = 2;
    CHECK(!DispatchWithNewDescriptorHeaps(commands[1], buffer, pipeline));
    CHECK_INT(allocations_until_failure, 0);
    CHECK(DispatchWithNewDescriptorHeaps(commands[1], buffer, pipeline));
    CHECK(SDL_SubmitGPUCommandBuffer(commands[1]));
    WaitWithoutMemory(device);
    CheckDescriptorHeapPools(5);
    ReadBuffer(device, buffer, &num_dispatches, sizeof(num_dispatches));
    CHECK_INT(num_dispatches, 5 + 4);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Releasing can't fail, and what a command buffer still uses must exist until it is done. */
static void releasing_without_memory(void)
{
    static Uint32 data[NUM_USED * (TEXTURE_BYTES / 4 + 1)];
    SDL_GPUDevice *device;
    SDL_GPUTransferBuffer *results;
    SDL_GPUCommandBuffer *commands;
    const D3D12StagingDescriptorPool *samplers;
    UsedResources used;
    UsedResources unused;
    Uint32 free_samplers;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(data));
    CreateUsedResources(device, &used);
    CreateUsedResources(device, &unused);
    CreateFences(device);
    samplers = test_renderer->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER];
    free_samplers = samplers->freeDescriptorCount;

    commands = AcquireCommandBuffer(device);
    UseResources(commands, &used, results);
    out_of_memory = true;
    ReleaseUsedResources(device, &unused);
    ReleaseUsedResources(device, &used);
    out_of_memory = false;
    WaitWithoutMemory(device);
    CHECK_INT(CountUsedObjects(&used), used.num_objects);
    CHECK_INT(CountUsedObjects(&unused), 0);
    CHECK_INT(samplers->freeDescriptorCount, free_samplers + NUM_USED);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    WaitWithoutMemory(device);
    CHECK_INT(CountUsedObjects(&used), 0);
    CHECK_INT(samplers->freeDescriptorCount, free_samplers + 2 * NUM_USED);

    ReadTransferBuffer(device, results, data, sizeof(data));
    for (i = 0; i < NUM_USED; ++i) {
        CHECK_INT(SDL_Swap32LE(data[(i + 1) * TEXTURE_BYTES / 4 - 1]), 0x281E140A + i);
        CHECK_INT(data[NUM_USED * TEXTURE_BYTES / 4 + i], 50 + i);
    }
    for (i = 0; i < used.num_objects; ++i) {
        IUnknown_Release(used.objects[i]);
        IUnknown_Release(unused.objects[i]);
    }
    SDL_ReleaseGPUTransferBuffer(device, results);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static void releasing_fences_without_memory(void)
{
    SDL_GPUDevice *device;
    SDL_GPUFence *fences[NUM_USED];
    int round, i;

    CheckFreedMemory();
    device = CreateDevice();
    for (round = 0; round < 2; ++round) {
        for (i = 0; i < NUM_USED; ++i) {
            fences[i] = SubmitAndAcquireFence(device);
        }
        /* This uses another fence. */
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(test_renderer->availableFenceCount, 1);
        out_of_memory = true;
        for (i = 0; i < NUM_USED; ++i) {
            SDL_ReleaseGPUFence(device, fences[i]);
        }
        out_of_memory = false;
        CHECK_INT(test_renderer->availableFenceCount, 1 + NUM_USED);
        CHECK(test_renderer->availableFenceCount <= test_renderer->availableFenceCapacity);
    }
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Something that can't be cycled is written in place, and it can be cycled the next time. */
static void cycling_out_of_memory(void)
{
    static Uint8 data[TEXTURE_BYTES];
    SDL_GPUDevice *device;
    int expected_blocks = 0;
    bool failed;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();

    /* Three uploads and a readback can still be in flight when the idle
       wait needs its own fence. Acquire all four command buffers and retain
       their fences through the wait to size both pools before counting blocks. */
    {
        SDL_GPUCommandBuffer *commands[4];
        SDL_GPUFence *fences[SDL_arraysize(commands)];
        for (int j = 0; j < SDL_arraysize(commands); ++j) {
            commands[j] = AcquireCommandBuffer(device);
        }
        for (int j = 0; j < SDL_arraysize(commands); ++j) {
            fences[j] = SDL_SubmitGPUCommandBufferAndAcquireFence(commands[j]);
            REQUIRE(fences[j] != NULL);
        }
        REQUIRE(SDL_WaitForGPUIdle(device));
        for (int j = 0; j < SDL_arraysize(fences); ++j) {
            SDL_ReleaseGPUFence(device, fences[j]);
        }
        CHECK_INT(test_renderer->availableCommandBufferCount, SDL_arraysize(commands));
        CHECK_INT(test_renderer->availableFenceCount, SDL_arraysize(fences) + 1);
    }

    do {
        SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, TEXTURE_BYTES);
        SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, TEXTURE_SIZE, 1);
        SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, TEXTURE_BYTES);
        SDL_GPUCommandBuffer *commands[3];
        int j;

        for (j = 0; j < SDL_arraysize(commands); ++j) {
            commands[j] = AcquireCommandBuffer(device);
        }
        UploadWithCycling(device, commands[0], transfer, buffer, texture, 11);
        allocations_until_failure = ++i;
        UploadWithCycling(device, commands[1], transfer, buffer, texture, 22);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK_INT(((D3D12BufferContainer *)transfer)->bufferCount +
                      ((D3D12BufferContainer *)buffer)->bufferCount +
                      ((D3D12TextureContainer *)texture)->textureCount,
                  failed ? 5 : 6);
        UploadWithCycling(device, commands[2], transfer, buffer, texture, 33);
        CHECK(((D3D12BufferContainer *)transfer)->bufferCount <= ((D3D12BufferContainer *)transfer)->bufferCapacity);
        CHECK(((D3D12BufferContainer *)buffer)->bufferCount <= ((D3D12BufferContainer *)buffer)->bufferCapacity);
        CHECK(((D3D12TextureContainer *)texture)->textureCount <= ((D3D12TextureContainer *)texture)->textureCapacity);
        for (j = 0; j < SDL_arraysize(commands); ++j) {
            CHECK(SDL_SubmitGPUCommandBuffer(commands[j]));
        }

        ReadBuffer(device, buffer, data, sizeof(data));
        CHECK(HasOnly(data, sizeof(data), 33));
        ReadTexture(device, texture, 0, TEXTURE_SIZE, data, sizeof(data));
        CHECK(HasOnly(data, sizeof(data), 33));
        SDL_ReleaseGPUBuffer(device, buffer);
        SDL_ReleaseGPUTexture(device, texture);
        SDL_ReleaseGPUTransferBuffer(device, transfer);
        CHECK(SDL_WaitForGPUIdle(device));
        if (i == 1) {
            expected_blocks = used_blocks;
        }
        CHECK_INT(used_blocks, expected_blocks);
    } while (failed);
    CHECK(i > 6);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Command buffers keep their lists, so this is needed to see how these grow. The device must be idle. */
static void DestroyUnusedCommandBuffers(void)
{
    while (test_renderer->availableCommandBufferCount > 0) {
        test_renderer->availableCommandBufferCount -= 1;
        D3D12_INTERNAL_DestroyCommandBuffer(test_renderer->availableCommandBuffers[test_renderer->availableCommandBufferCount]);
    }
}

/* The rows of a texture like this aren't aligned like D3D12 wants it, so they are copied to another buffer first. */
#define SMALL_TEXTURE_SIZE 8
#define SMALL_TEXTURE_BYTES (SMALL_TEXTURE_SIZE * SMALL_TEXTURE_SIZE * 4)

static void DownloadSmallTexture(SDL_GPUCopyPass *pass, SDL_GPUTexture *texture, SDL_GPUTransferBuffer *transfer, Uint32 offset)
{
    SDL_GPUTextureRegion region;
    SDL_GPUTextureTransferInfo destination;

    SDL_zero(region);
    region.texture = texture;
    region.w = SMALL_TEXTURE_SIZE;
    region.h = SMALL_TEXTURE_SIZE;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = transfer;
    destination.offset = offset;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
}

/* Only the download that has no memory is missing. */
static void texture_downloads_out_of_memory(void)
{
    static Uint8 data[NUM_USED * SMALL_TEXTURE_BYTES];
    SDL_GPUDevice *device;
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *results;
    int expected_blocks = 0;
    bool failed;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    test_renderer->UnrestrictedBufferTextureCopyPitchSupported = false;
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, SMALL_TEXTURE_SIZE, 1);
    SDL_memset(data, 11, sizeof(data));
    UploadToTexture(device, texture, 0, SMALL_TEXTURE_SIZE, data, SMALL_TEXTURE_BYTES);
    results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(data));
    CHECK(SDL_WaitForGPUIdle(device));
    do {
        SDL_GPUCommandBuffer *commands;
        SDL_GPUCopyPass *pass;
        void *mapped = SDL_MapGPUTransferBuffer(device, results, false);
        int missing = 0;
        int j;

        REQUIRE(mapped != NULL);
        SDL_memset(mapped, 0, sizeof(data));
        SDL_UnmapGPUTransferBuffer(device, results);

        DestroyUnusedCommandBuffers();
        commands = AcquireCommandBuffer(device);
        allocations_until_failure = ++i;
        pass = SDL_BeginGPUCopyPass(commands);
        for (j = 0; j < NUM_USED; ++j) {
            DownloadSmallTexture(pass, texture, results, j * SMALL_TEXTURE_BYTES);
        }
        SDL_EndGPUCopyPass(pass);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK(((D3D12CommandBuffer *)commands)->textureDownloadCount <= ((D3D12CommandBuffer *)commands)->textureDownloadCapacity);
        CHECK(SDL_SubmitGPUCommandBuffer(commands));
        CHECK(SDL_WaitForGPUIdle(device));

        ReadTransferBuffer(device, results, data, sizeof(data));
        for (j = 0; j < NUM_USED; ++j) {
            const Uint8 *download = data + j * SMALL_TEXTURE_BYTES;

            CHECK(HasOnly(download, SMALL_TEXTURE_BYTES, download[0]));
            if (download[0] != 11) {
                ++missing;
            }
        }
        CHECK(missing <= (failed ? 1 : 0));
        if (i == 1) {
            expected_blocks = used_blocks;
        }
        CHECK_INT(used_blocks, expected_blocks);
    } while (failed);
    CHECK(i > 2 * NUM_USED + 1);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTransferBuffer(device, results);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* An upload that has no memory does nothing, and the texture can still be used. */
static void texture_uploads_out_of_memory(void)
{
    static Uint8 data[256 + TEXTURE_BYTES];
    int misplaced;

    CheckFreedMemory();
    for (misplaced = 0; misplaced < 2; ++misplaced) {
        /* The rows of the small texture aren't aligned like D3D12 wants it, and for the other one it is the offset. */
        const Uint32 size = misplaced ? TEXTURE_SIZE : SMALL_TEXTURE_SIZE;
        const Uint32 bytes = size * size * 4;
        const Uint32 offset = misplaced ? 256 : 0;
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, size, 1);
        SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, offset + bytes);
        SDL_GPUTextureTransferInfo source;
        SDL_GPUTextureRegion region;
        SDL_GPUCommandBuffer *commands;
        SDL_GPUCopyPass *pass;
        void *mapped;
        bool failed;
        int i = 0;

        test_renderer->UnrestrictedBufferTextureCopyPitchSupported = false;
        SDL_memset(data, 11, sizeof(data));
        UploadToTexture(device, texture, 0, size, data, bytes);
        checked_texture = ((D3D12TextureContainer *)texture)->activeTexture->resource;
        checked_barriers = 0;
        wrong_barriers = 0;
        mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
        REQUIRE(mapped != NULL);
        SDL_memset(mapped, 22, offset + bytes);
        SDL_UnmapGPUTransferBuffer(device, transfer);

        SDL_zero(source);
        source.transfer_buffer = transfer;
        source.offset = offset;
        SDL_zero(region);
        region.texture = texture;
        region.w = size;
        region.h = size;
        region.d = 1;
        do {
            commands = AcquireCommandBuffer(device);
            pass = SDL_BeginGPUCopyPass(commands);
            allocations_until_failure = ++i;
            SDL_UploadToGPUTexture(pass, &source, &region, false);
            failed = (allocations_until_failure == 0);
            allocations_until_failure = 0;
            SDL_EndGPUCopyPass(pass);
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
            ReadTexture(device, texture, 0, size, data, bytes);
            CHECK(HasOnly(data, bytes, failed ? 11 : 22));
        } while (failed);
        CHECK(i > 1);
        CHECK(checked_barriers > 0);
        CHECK_INT(wrong_barriers, 0);

        /* The commands don't use the texture either, so it can be destroyed before they are submitted. */
        commands = AcquireCommandBuffer(device);
        pass = SDL_BeginGPUCopyPass(commands);
        checked_barriers = 0;
        allocations_until_failure = 1;
        SDL_UploadToGPUTexture(pass, &source, &region, false);
        CHECK_INT(allocations_until_failure, 0);
        SDL_EndGPUCopyPass(pass);
        CHECK_INT(checked_barriers, 0);
        checked_texture = NULL;
        SDL_ReleaseGPUTexture(device, texture);
        CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK(SDL_SubmitGPUCommandBuffer(commands));
        CHECK(SDL_WaitForGPUIdle(device));

        SDL_ReleaseGPUTransferBuffer(device, transfer);
        DestroyDevice(device);
    }
    CHECK_INT(double_frees, 0);
}

/* A device has some descriptors for each kind of view. The next ones need memory, and they fail without it. */
static void descriptors_out_of_memory(void)
{
    static D3D12StagingDescriptor used[2 * STAGING_HEAP_DESCRIPTOR_COUNT];
    SDL_GPUDevice *device;
    D3D12StagingDescriptorPool *pool;
    int expected_blocks;
    int type, i;
    bool failed;

    CheckFreedMemory();
    device = CreateDevice();
    for (type = 0; type < D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES; ++type) {
        int num_used = 0;
        int num_free;

        pool = test_renderer->stagingDescriptorPools[type];
        num_free = pool->freeDescriptorCount;
        while (pool->freeDescriptorCount > 0) {
            REQUIRE(D3D12_INTERNAL_AssignStagingDescriptorHandle(test_renderer, (D3D12_DESCRIPTOR_HEAP_TYPE)type, &used[num_used++]));
        }
        CHECK_INT(num_used, num_free);

        i = 0;
        expected_blocks = used_blocks;
        do {
            bool assigned;

            SDL_ClearError();
            allocations_until_failure = ++i;
            assigned = D3D12_INTERNAL_AssignStagingDescriptorHandle(test_renderer, (D3D12_DESCRIPTOR_HEAP_TYPE)type, &used[num_used]);
            failed = (allocations_until_failure == 0);
            allocations_until_failure = 0;
            CHECK(assigned == !failed);
            if (failed) {
                CHECK(*SDL_GetError() != '\0');
                CHECK_INT(pool->freeDescriptorCount, 0);
                CHECK_INT(pool->heapCount, 1);
                CHECK_INT(used_blocks, expected_blocks);
            }
        } while (failed);
        CHECK_INT(i, 3 + 1);
        ++num_used;
        while (pool->freeDescriptorCount > 0) {
            REQUIRE(D3D12_INTERNAL_AssignStagingDescriptorHandle(test_renderer, (D3D12_DESCRIPTOR_HEAP_TYPE)type, &used[num_used++]));
        }
        CHECK_INT(num_used, num_free + STAGING_HEAP_DESCRIPTOR_COUNT);
        while (num_used > 0) {
            D3D12_INTERNAL_ReleaseStagingDescriptorHandle(&used[--num_used]);
        }
        CHECK_INT(pool->freeDescriptorCount, num_free + STAGING_HEAP_DESCRIPTOR_COUNT);
        CHECK(pool->freeDescriptorCount <= pool->freeDescriptorCapacity);
    }

    /* The first ones are created with the device. */
    expected_blocks = used_blocks;
    for (i = 1; i <= 4; ++i) {
        allocations_until_failure = i;
        pool = D3D12_INTERNAL_CreateStagingDescriptorPool(test_renderer, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        CHECK_INT(allocations_until_failure, 0);
        allocations_until_failure = 0;
        CHECK(pool == NULL);
        CHECK_INT(used_blocks, expected_blocks);
    }
    pool = D3D12_INTERNAL_CreateStagingDescriptorPool(test_renderer, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    CHECK(pool != NULL);
    if (pool) {
        CHECK_INT(pool->freeDescriptorCount, STAGING_HEAP_DESCRIPTOR_COUNT);
        D3D12_INTERNAL_DestroyStagingDescriptorPool(pool);
    }
    CHECK_INT(used_blocks, expected_blocks);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* What the frames of recording_out_of_memory() use */
typedef struct FrameResources
{
    UsedResources used;
    SDL_GPUTransferBuffer *used_results;
    SDL_GPUComputePipeline *uniform_pipeline;
    SDL_GPUBuffer *uniform_result;
    SDL_GPUTransferBuffer *upload;
    SDL_GPUBuffer *buffers[2];
    SDL_GPUTexture *textures[2];
    SDL_GPUTransferBuffer *results;
    SDL_Window *windows[2];
} FrameResources;

#define FRAME_RESULT_BYTES (NUM_USED * SMALL_TEXTURE_BYTES + SMALL_TEXTURE_BYTES + sizeof(Uint32))

static void ClearTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *transfer, int value, Uint32 size)
{
    void *mapped = SDL_MapGPUTransferBuffer(device, transfer, false);

    REQUIRE(mapped != NULL);
    SDL_memset(mapped, value, size);
    SDL_UnmapGPUTransferBuffer(device, transfer);
}

static void CheckListCapacities(SDL_GPUCommandBuffer *command_buffer)
{
    const D3D12CommandBuffer *commands = (const D3D12CommandBuffer *)command_buffer;

    CHECK(commands->usedTextureCount <= commands->usedTextureCapacity);
    CHECK(commands->usedBufferCount <= commands->usedBufferCapacity);
    CHECK(commands->usedSamplerCount <= commands->usedSamplerCapacity);
    CHECK(commands->usedGraphicsPipelineCount <= commands->usedGraphicsPipelineCapacity);
    CHECK(commands->usedComputePipelineCount <= commands->usedComputePipelineCapacity);
    CHECK(commands->usedDescriptorHeapCount <= commands->usedDescriptorHeapCapacity);
    CHECK(commands->usedUniformBufferCount <= commands->usedUniformBufferCapacity);
    CHECK(commands->textureDownloadCount <= commands->textureDownloadCapacity);
    CHECK(commands->presentDataCount <= commands->presentDataCapacity);
}

/* Uploads the value, copies it, draws, computes, downloads everything and presents to two windows.
   Returns the number of windows that it could draw to. */
static int RecordFrame(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const FrameResources *frame, Uint32 value)
{
    SDL_GPUTransferBufferLocation buffer_source;
    SDL_GPUBufferRegion buffer_region;
    SDL_GPUBufferLocation buffers[2];
    SDL_GPUTextureTransferInfo texture_source;
    SDL_GPUTextureRegion texture_region;
    SDL_GPUTextureLocation textures[2];
    SDL_GPUCopyPass *pass;
    int num_windows = 0;
    int i;

    pass = SDL_BeginGPUCopyPass(commands);
    buffer_source.transfer_buffer = frame->upload;
    buffer_source.offset = 0;
    buffer_region.buffer = frame->buffers[0];
    buffer_region.offset = 0;
    buffer_region.size = SMALL_TEXTURE_BYTES;
    SDL_UploadToGPUBuffer(pass, &buffer_source, &buffer_region, false);
    SDL_zero(texture_source);
    texture_source.transfer_buffer = frame->upload;
    SDL_zero(texture_region);
    texture_region.texture = frame->textures[0];
    texture_region.w = SMALL_TEXTURE_SIZE;
    texture_region.h = SMALL_TEXTURE_SIZE;
    texture_region.d = 1;
    SDL_UploadToGPUTexture(pass, &texture_source, &texture_region, false);
    SDL_zeroa(buffers);
    SDL_zeroa(textures);
    for (i = 0; i < 2; ++i) {
        buffers[i].buffer = frame->buffers[i];
        textures[i].texture = frame->textures[i];
    }
    SDL_CopyGPUBufferToBuffer(pass, &buffers[0], &buffers[1], SMALL_TEXTURE_BYTES, false);
    SDL_CopyGPUTextureToTexture(pass, &textures[0], &textures[1], SMALL_TEXTURE_SIZE, SMALL_TEXTURE_SIZE, 1, false);
    SDL_EndGPUCopyPass(pass);

    for (i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; ++i) {
        SDL_PushGPUVertexUniformData(commands, i, &value, sizeof(value));
    }
    SDL_PushGPUComputeUniformData(commands, 0, &value, sizeof(value));
    WriteStorageBuffer(commands, frame->uniform_result, frame->uniform_pipeline);
    UseResources(commands, &frame->used, frame->used_results);

    pass = SDL_BeginGPUCopyPass(commands);
    for (i = 0; i < NUM_USED; ++i) {
        DownloadSmallTexture(pass, frame->textures[1], frame->results, i * SMALL_TEXTURE_BYTES);
    }
    DownloadBuffer(pass, frame->buffers[1], SMALL_TEXTURE_BYTES, frame->results, i * SMALL_TEXTURE_BYTES);
    DownloadBuffer(pass, frame->uniform_result, sizeof(value), frame->results, (i + 1) * SMALL_TEXTURE_BYTES);
    SDL_EndGPUCopyPass(pass);

    for (i = 0; i < SDL_arraysize(frame->windows); ++i) {
        SDL_GPUColorTargetInfo target_info;

        SDL_zero(target_info);
        target_info.load_op = SDL_GPU_LOADOP_CLEAR;
        target_info.store_op = SDL_GPU_STOREOP_STORE;
        if (SDL_WaitAndAcquireGPUSwapchainTexture(commands, frame->windows[i], &target_info.texture, NULL, NULL)) {
            REQUIRE(target_info.texture != NULL);
            SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target_info, 1, NULL));
            ++num_windows;
        } else {
            CHECK(target_info.texture == NULL);
        }
    }
    CheckListCapacities(commands);
    return num_windows;
}

/* Fails each allocation of a frame in turn. The next frame must be complete. */
static void recording_out_of_memory(void)
{
    static const char source[] =
        "cbuffer Data : register(b0, space2) { uint value; };\n"
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, value);\n"
        "}\n";
    static Uint32 used_data[NUM_USED * (TEXTURE_BYTES / 4 + 1)];
    static Uint8 data[FRAME_RESULT_BYTES];
    SDL_GPUDevice *device;
    FrameResources frame;
    int expected_blocks = 0;
    bool failed;
    int i, j;

    CheckFreedMemory();
    device = CreateDevice();
    test_renderer->UnrestrictedBufferTextureCopyPitchSupported = false;
    CreateUsedResources(device, &frame.used);
    frame.used_results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(used_data));
    frame.uniform_pipeline = CreateComputePipeline(device, source, 0, 1, 1);
    frame.uniform_result = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(Uint32));
    frame.upload = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, SMALL_TEXTURE_BYTES);
    for (i = 0; i < 2; ++i) {
        frame.buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, SMALL_TEXTURE_BYTES);
        frame.textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, SMALL_TEXTURE_SIZE, 1);
        frame.windows[i] = CreateClaimedWindow(device, 64, 48);
    }
    frame.results = CreateTransferBuffer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, FRAME_RESULT_BYTES);
    CHECK(SDL_WaitForGPUIdle(device));

    i = 0;
    do {
        const Uint8 value = (Uint8)(1 + i % 200);
        SDL_GPUCommandBuffer *commands;
        Uint32 uniform_result;
        int blocks;

        DestroyUnusedCommandBuffers();
        commands = AcquireCommandBuffer(device);
        allocations_until_failure = ++i;
        RecordFrame(device, commands, &frame, value);
        SDL_SubmitGPUCommandBuffer(commands);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK(SDL_WaitForGPUIdle(device));

        ClearTransferBuffer(device, frame.upload, value + 1, SMALL_TEXTURE_BYTES);
        ClearTransferBuffer(device, frame.results, 0, sizeof(data));
        ClearTransferBuffer(device, frame.used_results, 0, sizeof(used_data));
        for (j = 0; j < 2; ++j) {
            D3D12WindowData *window_data = D3D12_INTERNAL_FetchWindowData(frame.windows[j]);

            /* This can't be done if something still uses the textures of the window. */
            CHECK_INT(window_data->acquiredTextureCount, 0);
            window_data->needsSwapchainRecreate = true;
        }
        commands = AcquireCommandBuffer(device);
        CHECK_INT(RecordFrame(device, commands, &frame, value + 1), 2);
        CHECK(SDL_SubmitGPUCommandBuffer(commands));
        CHECK(SDL_WaitForGPUIdle(device));
        ReadTransferBuffer(device, frame.results, data, sizeof(data));
        CHECK(HasOnly(data, sizeof(data) - sizeof(uniform_result), value + 1));
        SDL_memcpy(&uniform_result, data + sizeof(data) - sizeof(uniform_result), sizeof(uniform_result));
        CHECK_INT(uniform_result, value + 1);
        ReadTransferBuffer(device, frame.used_results, used_data, sizeof(used_data));
        for (j = 0; j < NUM_USED; ++j) {
            CHECK_INT(SDL_Swap32LE(used_data[(j + 1) * TEXTURE_BYTES / 4 - 1]), 0x281E140A + j);
            CHECK_INT(used_data[NUM_USED * TEXTURE_BYTES / 4 + j], 50 + j);
        }

        /* Without the fences, because more of them are needed after a frame with only one of the windows */
        blocks = used_blocks - (int)test_renderer->availableFenceCapacity;
        if (i == 1) {
            expected_blocks = blocks;
        }
        CHECK_INT(blocks, expected_blocks);
    } while (failed);
    CHECK(i > 30);

    ReleaseUsedResources(device, &frame.used);
    for (i = 0; i < frame.used.num_objects; ++i) {
        IUnknown_Release(frame.used.objects[i]);
    }
    SDL_ReleaseGPUTransferBuffer(device, frame.used_results);
    SDL_ReleaseGPUComputePipeline(device, frame.uniform_pipeline);
    SDL_ReleaseGPUBuffer(device, frame.uniform_result);
    SDL_ReleaseGPUTransferBuffer(device, frame.upload);
    for (i = 0; i < 2; ++i) {
        SDL_ReleaseGPUBuffer(device, frame.buffers[i]);
        SDL_ReleaseGPUTexture(device, frame.textures[i]);
        DestroyClaimedWindow(device, frame.windows[i]);
    }
    SDL_ReleaseGPUTransferBuffer(device, frame.results);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Without memory, the commands aren't executed and the texture of the window is given back. */
static void submission_out_of_memory(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    ID3D12Fence *gate;
    bool failed;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    gate = CloseGate();
    while (test_renderer->submittedCommandBufferCount < test_renderer->submittedCommandBufferCapacity) {
        CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
    }
    do {
        const Uint32 num_submitted = test_renderer->submittedCommandBufferCount;
        SDL_GPUCommandBuffer *commands = DrawFrame(device, window, 64, 48);
        bool submitted;

        SDL_ClearError();
        allocations_until_failure = ++i;
        submitted = SDL_SubmitGPUCommandBuffer(commands);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK(submitted == !failed);
        CHECK((*SDL_GetError() != '\0') == failed);
        CHECK_INT(test_renderer->submittedCommandBufferCount, num_submitted + (failed ? 0 : 1));
        CHECK(test_renderer->submittedCommandBufferCount <= test_renderer->submittedCommandBufferCapacity);
        CHECK_INT(D3D12_INTERNAL_FetchWindowData(window)->acquiredTextureCount, 0);
    } while (failed);
    CHECK(i > 2);
    OpenGate(gate);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(test_renderer->submittedCommandBufferCount, 0);
    CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));

    ID3D12Fence_Release(gate);
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

static int SDLCALL TryLock(void *mutex)
{
    if (!SDL_TryLockMutex((SDL_Mutex *)mutex)) {
        return 0;
    }
    SDL_UnlockMutex((SDL_Mutex *)mutex);
    return 1;
}

/* The thread that has locked a mutex can lock it again, so this has to be checked on another one. */
static bool IsUnlocked(SDL_Mutex *mutex)
{
    SDL_Thread *thread = SDL_CreateThread(TryLock, "lock", mutex);
    int result = 0;

    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, &result);
    return result == 1;
}

/* A window that has no memory isn't claimed, and nothing is left of its swapchain, so it can be claimed later. */
static void claim_window_out_of_memory(void)
{
    SDL_GPUDevice *device;
    SDL_Window *other_windows[4];
    SDL_Window *window;
    bool failed;
    int expected_blocks;
    int num_failures = 0;
    int i;

    CheckFreedMemory();
    device = CreateDevice();
    window = CreateClaimedWindow(device, 64, 48);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    for (i = 0; i < SDL_arraysize(other_windows); ++i) {
        other_windows[i] = CreateClaimedWindow(device, 64, 48);
    }
    REQUIRE(test_renderer->claimedWindowCount == test_renderer->claimedWindowCapacity);

    i = 0;
    expected_blocks = used_blocks;
    do {
        bool claimed;

        SDL_ClearError();
        allocations_until_failure = ++i;
        claimed = SDL_ClaimWindowForGPUDevice(device, window);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK((D3D12_INTERNAL_FetchWindowData(window) != NULL) == claimed);
        CHECK(IsUnlocked(test_renderer->windowLock));
        if (claimed) {
            CHECK_INT(test_renderer->claimedWindowCount, SDL_arraysize(other_windows) + 1);
            CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, window, 64, 48)));
            SDL_ReleaseWindowFromGPUDevice(device, window);
        } else {
            CHECK(failed);
            CHECK(*SDL_GetError() != '\0');
            CHECK_INT(used_blocks, expected_blocks);
            ++num_failures;
        }
        CHECK_INT(test_renderer->claimedWindowCount, SDL_arraysize(other_windows));
    } while (failed);
    CHECK(num_failures > 3);

    for (i = 0; i < SDL_arraysize(other_windows); ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(DrawFrame(device, other_windows[i], 64, 48)));
        DestroyClaimedWindow(device, other_windows[i]);
    }
    DestroyClaimedWindow(device, window);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Returns true if this is the name of the object, and false if it has none. */
static bool HasName(ID3D12Object *object, const WCHAR *expected)
{
    static const GUID debug_name = { 0x4cca5fd8, 0x921f, 0x42c8, { 0x85, 0x66, 0x70, 0xca, 0xf2, 0xa9, 0xb7, 0x41 } }; /* WKPDID_D3DDebugObjectNameW */
    WCHAR name[32];
    UINT size = sizeof(name) - sizeof(name[0]);

    SDL_zeroa(name);
    if (FAILED(ID3D12Object_GetPrivateData(object, &debug_name, &size, name))) {
        return false;
    }
    CHECK(SDL_wcscmp(name, expected) == 0);
    return true;
}

/* The names are only for debuggers, so everything works without them. */
static void names_out_of_memory(void)
{
    static const char source[] =
        "RWByteAddressBuffer result : register(u0, space1);\n"
        "[numthreads(1, 1, 1)] void main()\n"
        "{\n"
        "    result.Store(0, 1234);\n"
        "}\n";
    SDL_GPUDevice *device;
    SDL_GPUComputePipelineCreateInfo info;
    ID3DBlob *code;
    bool failed;
    int expected_blocks = 0;
    int i = 0;

    CheckFreedMemory();
    device = CreateDevice();
    code = CompileShader(source, "cs_5_1");
    SDL_zero(info);
    info.code = (const Uint8 *)ID3D10Blob_GetBufferPointer(code);
    info.code_size = ID3D10Blob_GetBufferSize(code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.num_readwrite_storage_buffers = 1;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    info.props = SDL_CreateProperties();
    CHECK(SDL_SetStringProperty(info.props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_NAME_STRING, "pipeline name"));

    do {
        SDL_GPUBuffer *buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, sizeof(Uint32));
        SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1);
        SDL_GPUComputePipeline *pipeline;
        int num_names = 0;

        allocations_until_failure = ++i;
        SDL_SetGPUBufferName(device, buffer, "buffer name");
        SDL_SetGPUTextureName(device, texture, "texture name");
        pipeline = SDL_CreateGPUComputePipeline(device, &info);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;

        num_names += HasName((ID3D12Object *)((D3D12BufferContainer *)buffer)->activeBuffer->handle, L"buffer name");
        num_names += HasName((ID3D12Object *)((D3D12TextureContainer *)texture)->activeTexture->resource, L"texture name");
        if (pipeline) {
            SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
            Uint32 result = 0;

            num_names += HasName((ID3D12Object *)((D3D12ComputePipeline *)pipeline)->pipelineState, L"pipeline name");
            WriteStorageBuffer(commands, buffer, pipeline);
            CHECK(SDL_SubmitGPUCommandBuffer(commands));
            ReadBuffer(device, buffer, &result, sizeof(result));
            CHECK_INT(result, 1234);
            SDL_ReleaseGPUComputePipeline(device, pipeline);
        } else {
            CHECK(failed);
            ++num_names;
        }
        /* The other ones are not affected. */
        CHECK(num_names >= (failed ? 2 : 3));
        SDL_ReleaseGPUBuffer(device, buffer);
        SDL_ReleaseGPUTexture(device, texture);
        CHECK(SDL_WaitForGPUIdle(device));
        if (i == 1) {
            expected_blocks = used_blocks;
        }
        CHECK_INT(used_blocks, expected_blocks);
    } while (failed);
    CHECK(i > 3 * 2);

    SDL_DestroyProperties(info.props);
    ID3D10Blob_Release(code);
    DestroyDevice(device);
    CHECK_INT(double_frees, 0);
}

/* Binding multiple depth slices of the same 3D texture mip level as color targets
   must transition and cycle the shared subresource only once per render pass. */
static void render_pass_3d_texture_slices(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo tex_info;
    SDL_GPUTexture *texture;
    D3D12TextureContainer *container;
    D3D12Texture *initial_texture;
    SDL_GPUColorTargetInfo targets[2];
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;

    SDL_zero(tex_info);
    tex_info.type = SDL_GPU_TEXTURETYPE_3D;
    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tex_info.width = 16;
    tex_info.height = 16;
    tex_info.layer_count_or_depth = 2;
    tex_info.num_levels = 1;
    texture = SDL_CreateGPUTexture(device, &tex_info);
    REQUIRE(texture != NULL);

    container = (D3D12TextureContainer *)texture;
    initial_texture = container->activeTexture;

    SDL_zeroa(targets);
    targets[0].texture = texture;
    targets[0].layer_or_depth_plane = 0;
    targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = SDL_GPU_STOREOP_STORE;
    targets[1].texture = texture;
    targets[1].layer_or_depth_plane = 1;
    targets[1].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[1].store_op = SDL_GPU_STOREOP_STORE;

    checked_texture = initial_texture->resource;
    checked_barriers = 0;
    wrong_barriers = 0;

    commands = AcquireCommandBuffer(device);
    pass = SDL_BeginGPURenderPass(commands, targets, SDL_arraysize(targets), NULL);
    REQUIRE(pass != NULL);
    SDL_EndGPURenderPass(pass);
    CHECK_INT(wrong_barriers, 0);
    CHECK_INT(checked_barriers, 2);

    /* Cycling both depth slices in a second pass while the first texture is still in use
       must cycle the 3D texture container once (not twice) and emit one enter/exit barrier pair. */
    targets[0].cycle = true;
    targets[1].cycle = true;
    pass = SDL_BeginGPURenderPass(commands, targets, SDL_arraysize(targets), NULL);
    REQUIRE(pass != NULL);
    CHECK(container->activeTexture != initial_texture);
    CHECK_INT(container->textureCount, 2);
    checked_texture = container->activeTexture->resource;
    checked_barriers = 0;
    SDL_EndGPURenderPass(pass);
    CHECK_INT(wrong_barriers, 0);
    CHECK_INT(checked_barriers, 1);

    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_WaitForGPUIdle(device));

    checked_texture = NULL;
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "compute_pass_with_extra_bindings", compute_pass_with_extra_bindings },
    { "render_pass_3d_texture_slices", render_pass_3d_texture_slices },
    { "other_thread_after_failed_submission", other_thread_after_failed_submission },
    { "other_thread_after_failed_wait", other_thread_after_failed_wait },
    { "other_thread_after_failed_wait_for_idle", other_thread_after_failed_wait_for_idle },
    { "wait_for_recycled_fence", wait_for_recycled_fence },
    { "wait_for_idle_with_recycled_fence", wait_for_idle_with_recycled_fence },
    { "wait_for_many_fences", wait_for_many_fences },
    { "too_many_occlusion_queries", too_many_occlusion_queries },
    { "repeated_occlusion_queries", repeated_occlusion_queries },
    { "occlusion_query_without_buffer", occlusion_query_without_buffer },
    { "vertex_buffers_with_empty_slots", vertex_buffers_with_empty_slots },
    { "copy_compressed_mips_to_buffer", copy_compressed_mips_to_buffer },
    { "formats_for_simultaneous_read_write", formats_for_simultaneous_read_write },
    { "resize_window_with_unfinished_frame", resize_window_with_unfinished_frame },
    { "resize_window_with_swapchain_error", resize_window_with_swapchain_error },
    { "change_swapchain_with_unfinished_frame", change_swapchain_with_unfinished_frame },
    { "change_swapchain_with_error", change_swapchain_with_error },
    { "change_frames_in_flight_with_error", change_frames_in_flight_with_error },
    { "claim_window_without_swapchain_parent", claim_window_without_swapchain_parent },
    { "memory_after_failed_submission", memory_after_failed_submission },
    { "window_after_failed_submission", window_after_failed_submission },
    { "window_after_cancelled_frame", window_after_cancelled_frame },
    { "acquire_second_texture", acquire_second_texture },
    { "large_uniform_data", large_uniform_data },
    { "removed_device_fence", removed_device_fence },
    { "removed_device_descriptors", removed_device_descriptors },
    { "removed_device_submission", removed_device_submission },
    { "removed_device_wait_for_idle", removed_device_wait_for_idle },
    { "removed_device_uniform_data", removed_device_uniform_data },
    { "removed_device_error", removed_device_error },
    { "create_device_with_error", create_device_with_error },
    { "create_device_out_of_memory", create_device_out_of_memory },
    { "command_buffer_out_of_memory", command_buffer_out_of_memory },
    { "texture_out_of_memory", texture_out_of_memory },
    { "no_descriptors", no_descriptors },
    { "released_resources_without_memory", released_resources_without_memory },
    { "cycled_resources_without_memory", cycled_resources_without_memory },
    { "uniform_buffers_without_memory", uniform_buffers_without_memory },
    { "descriptor_heaps_without_memory", descriptor_heaps_without_memory },
    { "releasing_without_memory", releasing_without_memory },
    { "releasing_fences_without_memory", releasing_fences_without_memory },
    { "cycling_out_of_memory", cycling_out_of_memory },
    { "texture_downloads_out_of_memory", texture_downloads_out_of_memory },
    { "texture_uploads_out_of_memory", texture_uploads_out_of_memory },
    { "descriptors_out_of_memory", descriptors_out_of_memory },
    { "recording_out_of_memory", recording_out_of_memory },
    { "submission_out_of_memory", submission_out_of_memory },
    { "claim_window_out_of_memory", claim_window_out_of_memory },
    { "names_out_of_memory", names_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
