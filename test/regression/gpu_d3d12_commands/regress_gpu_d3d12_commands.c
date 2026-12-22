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

/* The shader's main function has to have numthreads(1, 1, 1). */
static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const char *source, Uint32 write_textures, Uint32 write_buffers)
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
    SDL_GPUComputePipeline *all = CreateComputePipeline(device, all_source, 8, 8);
    SDL_GPUComputePipeline *one = CreateComputePipeline(device, one_source, 1, 1);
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

/* D3D12 only reports a bad command when the command buffer is submitted. */
static void other_thread_after_failed_submission(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *source = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUBuffer *destination = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, 16);
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUBufferLocation from;
    SDL_GPUBufferLocation to;

    from.buffer = source;
    from.offset = 0;
    to.buffer = destination;
    to.offset = 0;
    SDL_CopyGPUBufferToBuffer(pass, &from, &to, 1024 * 1024, false);
    SDL_EndGPUCopyPass(pass);
    CHECK(!SDL_SubmitGPUCommandBuffer(commands));
    CheckDeviceOnOtherThread(device);

    SDL_ReleaseGPUBuffer(device, source);
    SDL_ReleaseGPUBuffer(device, destination);
    DestroyDevice(device);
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

static const RegressionCase cases[] = {
    { "compute_pass_with_extra_bindings", compute_pass_with_extra_bindings },
    { "other_thread_after_failed_submission", other_thread_after_failed_submission },
    { "other_thread_after_failed_wait", other_thread_after_failed_wait },
    { "other_thread_after_failed_wait_for_idle", other_thread_after_failed_wait_for_idle },
    { "wait_for_recycled_fence", wait_for_recycled_fence },
    { "wait_for_idle_with_recycled_fence", wait_for_idle_with_recycled_fence },
    { "wait_for_many_fences", wait_for_many_fences },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
