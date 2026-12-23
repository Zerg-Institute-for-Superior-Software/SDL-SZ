/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The OpenXR support of the D3D12 GPU driver, with an OpenXR runtime that has no headset. The driver runs on WARP, the
 * software adapter that is part of Windows. SDL_DISABLE_ALLOCA is defined, so SDL_stack_alloc() uses the heap.
 */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include "video/directx/SDL_d3d12.h"

static IDXGIAdapter1 *warp_adapter;

static HRESULT FindWarpAdapter(UINT index, void **adapter)
{
    if (index > 0) {
        return DXGI_ERROR_NOT_FOUND;
    }
    IDXGIAdapter1_AddRef(warp_adapter);
    *adapter = warp_adapter;
    return S_OK;
}

#undef IDXGIFactory6_EnumAdapterByGpuPreference
#define IDXGIFactory6_EnumAdapterByGpuPreference(factory, index, preference, riid, adapter) FindWarpAdapter(index, adapter)
#undef IDXGIFactory1_EnumAdapters1
#define IDXGIFactory1_EnumAdapters1(factory, index, adapter) FindWarpAdapter(index, (void **)(adapter))

/* Returned instead of creating the command queue of a device */
static HRESULT create_command_queue_error = S_OK;

static HRESULT CreateCommandQueue(ID3D12Device *device, const D3D12_COMMAND_QUEUE_DESC *desc, REFIID riid, void **queue)
{
    return FAILED(create_command_queue_error) ? create_command_queue_error : ID3D12Device_CreateCommandQueue(device, desc, riid, queue);
}

/* Returned instead of creating a descriptor heap */
static HRESULT create_descriptor_heap_error = S_OK;

static HRESULT CreateDescriptorHeap(ID3D12Device *device, const D3D12_DESCRIPTOR_HEAP_DESC *desc, REFIID riid, void **heap)
{
    return FAILED(create_descriptor_heap_error) ? create_descriptor_heap_error : ID3D12Device_CreateDescriptorHeap(device, desc, riid, heap);
}

#undef ID3D12Device_CreateDescriptorHeap
#define ID3D12Device_CreateDescriptorHeap(device, desc, riid, heap) CreateDescriptorHeap(device, desc, riid, heap)
#undef ID3D12Device_CreateCommandQueue
#define ID3D12Device_CreateCommandQueue(device, desc, riid, queue) CreateCommandQueue(device, desc, riid, queue)

#include "gpu/d3d12/SDL_gpu_d3d12.c"

#include "regression.h"

#ifdef HAVE_GPU_OPENXR

static struct
{
    /* Set these to change the behavior of the runtime */
    int64_t swapchain_formats[4];
    Uint32 num_swapchain_formats;
    const char *failing_function;
    int calls_until_image_failure; /* 1 for the next call of xrEnumerateSwapchainImages(), 0 for none */

    /* What the runtime has seen */
    int instances;
    int swapchains;
    int libraries_loaded;
    ID3D12Resource *swapchain_images[3];
} fake_xr;

static ID3D12Device *test_device;

#define FAKE_RESULT(name) \
    ((fake_xr.failing_function && SDL_strcmp(fake_xr.failing_function, name) == 0) ? XR_ERROR_RUNTIME_FAILURE : XR_SUCCESS)

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateApiLayerProperties(uint32_t capacity, uint32_t *count, XrApiLayerProperties *properties)
{
    *count = 0;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateInstanceExtensionProperties(const char *layer, uint32_t capacity, uint32_t *count, XrExtensionProperties *properties)
{
    if (capacity > 0) {
        SDL_strlcpy(properties[0].extensionName, XR_KHR_D3D12_ENABLE_EXTENSION_NAME, sizeof(properties[0].extensionName));
    }
    *count = 1;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance)
{
    ++fake_xr.instances;
    *instance = (XrInstance)(uintptr_t)&fake_xr;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrDestroyInstance(XrInstance instance)
{
    CHECK(fake_xr.libraries_loaded > 0);
    --fake_xr.instances;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetSystem(XrInstance instance, const XrSystemGetInfo *info, XrSystemId *system)
{
    *system = 1;
    return FAKE_RESULT("xrGetSystem");
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetD3D12GraphicsRequirementsKHR(XrInstance instance, XrSystemId system, XrGraphicsRequirementsD3D12KHR *requirements)
{
    DXGI_ADAPTER_DESC1 desc;

    REQUIRE(SUCCEEDED(IDXGIAdapter1_GetDesc1(warp_adapter, &desc)));
    requirements->adapterLuid = desc.AdapterLuid;
    requirements->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    return FAKE_RESULT("xrGetD3D12GraphicsRequirementsKHR");
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateSwapchainFormats(XrSession session, uint32_t capacity, uint32_t *count, int64_t *formats)
{
    if (capacity > 0) {
        SDL_memcpy(formats, fake_xr.swapchain_formats, fake_xr.num_swapchain_formats * sizeof(*formats));
    }
    *count = fake_xr.num_swapchain_formats;
    return (capacity > 0) ? FAKE_RESULT("xrEnumerateSwapchainFormats") : XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateSwapchain(XrSession session, const XrSwapchainCreateInfo *info, XrSwapchain *swapchain)
{
    D3D12_HEAP_PROPERTIES heap;
    D3D12_RESOURCE_DESC desc;
    size_t i;

    SDL_zero(heap);
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    SDL_zero(desc);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = info->width;
    desc.Height = info->height;
    desc.DepthOrArraySize = (UINT16)info->arraySize;
    desc.MipLevels = (UINT16)info->mipCount;
    desc.Format = (DXGI_FORMAT)info->format;
    desc.SampleDesc.Count = info->sampleCount;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        REQUIRE(SUCCEEDED(ID3D12Device_CreateCommittedResource(
            test_device,
            &heap,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            NULL,
            D3D_GUID(D3D_IID_ID3D12Resource),
            (void **)&fake_xr.swapchain_images[i])));
    }
    ++fake_xr.swapchains;
    *swapchain = (XrSwapchain)(uintptr_t)&fake_xr;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateSwapchainImages(XrSwapchain swapchain, uint32_t capacity, uint32_t *count, XrSwapchainImageBaseHeader *base_headers)
{
    XrSwapchainImageD3D12KHR *images = (XrSwapchainImageD3D12KHR *)base_headers;
    Uint32 i;

    if (fake_xr.calls_until_image_failure > 0 && --fake_xr.calls_until_image_failure == 0) {
        return XR_ERROR_RUNTIME_FAILURE;
    }
    for (i = 0; i < capacity; ++i) {
        images[i].texture = fake_xr.swapchain_images[i];
    }
    *count = SDL_arraysize(fake_xr.swapchain_images);
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrDestroySwapchain(XrSwapchain swapchain)
{
    size_t i;

    /* The images still belong to the runtime */
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        CHECK_INT(ID3D12Resource_Release(fake_xr.swapchain_images[i]), 0);
        fake_xr.swapchain_images[i] = NULL;
    }
    --fake_xr.swapchains;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrUnsupported(void)
{
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetInstanceProcAddr(XrInstance instance, const char *name, PFN_xrVoidFunction *function)
{
    static const struct
    {
        const char *name;
        PFN_xrVoidFunction function;
    } functions[] = {
#define FAKE_FUNCTION(name) { #name, (PFN_xrVoidFunction)fake_##name }
        FAKE_FUNCTION(xrCreateInstance),
        FAKE_FUNCTION(xrCreateSwapchain),
        FAKE_FUNCTION(xrDestroyInstance),
        FAKE_FUNCTION(xrDestroySwapchain),
        FAKE_FUNCTION(xrEnumerateApiLayerProperties),
        FAKE_FUNCTION(xrEnumerateInstanceExtensionProperties),
        FAKE_FUNCTION(xrEnumerateSwapchainFormats),
        FAKE_FUNCTION(xrEnumerateSwapchainImages),
        FAKE_FUNCTION(xrGetD3D12GraphicsRequirementsKHR),
        FAKE_FUNCTION(xrGetInstanceProcAddr),
        FAKE_FUNCTION(xrGetSystem),
#undef FAKE_FUNCTION
        { "xrCreateSession", (PFN_xrVoidFunction)fake_xrUnsupported },
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        if (SDL_strcmp(functions[i].name, name) == 0) {
            *function = functions[i].function;
            return XR_SUCCESS;
        }
    }
    *function = NULL;
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

static SDL_SharedObject *FakeLoadObject(const char *path)
{
    ++fake_xr.libraries_loaded;
    return (SDL_SharedObject *)&fake_xr;
}

static void FakeUnloadObject(SDL_SharedObject *object)
{
    --fake_xr.libraries_loaded;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *object, const char *name)
{
    PFN_xrVoidFunction function;

    fake_xrGetInstanceProcAddr(XR_NULL_HANDLE, name, &function);
    return (SDL_FunctionPointer)function;
}

/* This is built into the test, and loads the runtime above instead of the OpenXR loader. */
#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction
#define SDL_LoadObject   FakeLoadObject
#define SDL_UnloadObject FakeUnloadObject
#define SDL_LoadFunction FakeLoadFunction
#include "gpu/xr/SDL_openxrdyn.c"
#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction

/* An allocator that remembers what was freed. This memory is never used again. */
typedef struct MemoryBlock
{
    size_t size;
    size_t used;
} MemoryBlock;

static SDL_malloc_func original_malloc;
static int used_blocks;
static int double_frees;

static void *SDLCALL CheckedMalloc(size_t size)
{
    MemoryBlock *block = (MemoryBlock *)original_malloc(sizeof(*block) + size);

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

static XrInstance xr_instance;
static XrSystemId xr_system;

static SDL_GPUDevice *CreateDevice(bool xr)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
    if (xr) {
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
        SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &xr_instance);
        SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &xr_system);
    }
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}

/* Skips the test if there is no WARP that supports D3D12. */
static void Init(void)
{
    HMODULE dxgi = LoadLibrary(TEXT("dxgi.dll"));
    pfnCreateDXGIFactory1 create_factory = dxgi ? (pfnCreateDXGIFactory1)(void *)GetProcAddress(dxgi, "CreateDXGIFactory1") : NULL;
    IDXGIFactory4 *factory;
    SDL_GPUDevice *device;

    if (!create_factory || FAILED(create_factory(&D3D_IID_IDXGIFactory4, (void **)&factory))) {
        SKIP("DXGI 1.4 isn't available");
    }
    if (FAILED(IDXGIFactory4_EnumWarpAdapter(factory, &D3D_IID_IDXGIAdapter1, (void **)&warp_adapter))) {
        SKIP("there is no software adapter");
    }
    IDXGIFactory4_Release(factory);

    SDL_GetOriginalMemoryFunctions(&original_malloc, NULL, NULL, NULL);
    REQUIRE(SDL_SetMemoryFunctions(CheckedMalloc, CheckedCalloc, CheckedRealloc, CheckedFree));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    device = CreateDevice(false);
    if (!device) {
        SKIP(SDL_GetError());
    }
    SDL_DestroyGPUDevice(device);
}

static void Quit(void)
{
    SDL_Quit();
    IDXGIAdapter1_Release(warp_adapter);
    CHECK_INT(double_frees, 0);
}

static SDL_GPUDevice *CreateXRDevice(void)
{
    SDL_GPUDevice *device = CreateDevice(true);

    REQUIRE(device != NULL);
    test_device = ((D3D12Renderer *)device->driverData)->device;
    return device;
}

static void swapchain_formats(void)
{
    static const int64_t runtime_formats[] = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_YUY2, DXGI_FORMAT_R8G8B8A8_UNORM };
    static const SDL_GPUTextureFormat expected[] = { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    const XrSession session = (XrSession)(uintptr_t)&fake_xr;
    SDL_GPUDevice *device;
    SDL_GPUTextureFormat *formats;
    int i, expected_blocks, count = 0;

    Init();
    device = CreateXRDevice();
    SDL_memcpy(fake_xr.swapchain_formats, runtime_formats, sizeof(runtime_formats));
    fake_xr.num_swapchain_formats = SDL_arraysize(runtime_formats);

    expected_blocks = used_blocks;
    formats = SDL_GetGPUXRSwapchainFormats(device, session, &count);
    REQUIRE(formats != NULL);
    CHECK_INT(count, SDL_arraysize(expected));
    for (i = 0; i < SDL_arraysize(expected); ++i) {
        CHECK_INT(formats[i], expected[i]);
    }
    CHECK_INT(formats[i], SDL_GPU_TEXTUREFORMAT_INVALID);
    SDL_free(formats);
    CHECK_INT(used_blocks, expected_blocks);

    /* None that SDL supports */
    fake_xr.swapchain_formats[0] = DXGI_FORMAT_YUY2;
    fake_xr.num_swapchain_formats = 1;
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL);
    expected_blocks = used_blocks; /* the memory for the error message stays */
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL);
    CHECK_INT(used_blocks, expected_blocks);

    fake_xr.failing_function = "xrEnumerateSwapchainFormats";
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL);
    CHECK_INT(used_blocks, expected_blocks);
    SDL_DestroyGPUDevice(device);
    Quit();
}

/* It has 3 images with 2 layers. */
static XrResult CreateSwapchain(SDL_GPUDevice *device, XrSwapchain *swapchain, SDL_GPUTexture ***textures)
{
    XrSwapchainCreateInfo info;

    SDL_zero(info);
    info.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    info.sampleCount = 1;
    info.width = 16;
    info.height = 16;
    info.faceCount = 1;
    info.arraySize = 2;
    info.mipCount = 1;
    return SDL_CreateGPUXRSwapchain(device, (XrSession)(uintptr_t)&fake_xr, &info, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, swapchain, textures);
}

static void CreateAndDestroySwapchain(SDL_GPUDevice *device)
{
    XrSwapchain swapchain;
    SDL_GPUTexture **textures = NULL;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    int i;

    REQUIRE(commands != NULL);
    REQUIRE(CreateSwapchain(device, &swapchain, &textures) == XR_SUCCESS);
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        SDL_GPUColorTargetInfo target_info;

        SDL_SetGPUTextureName(device, textures[i], "Image of the swapchain");
        SDL_zero(target_info);
        target_info.texture = textures[i];
        target_info.layer_or_depth_plane = 1;
        target_info.load_op = SDL_GPU_LOADOP_CLEAR;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target_info, 1, NULL));
    }
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_DestroyGPUXRSwapchain(device, swapchain, textures) == XR_SUCCESS);
}

static void swapchain_memory(void)
{
    SDL_GPUDevice *device;
    int expected_blocks;

    Init();
    device = CreateXRDevice();
    CreateAndDestroySwapchain(device); /* the command buffer stays */
    expected_blocks = used_blocks;
    CreateAndDestroySwapchain(device);
    CHECK_INT(used_blocks, expected_blocks);
    SDL_DestroyGPUDevice(device);
    Quit();
}

/* Nothing is left of a swapchain that couldn't be created, because the app has nothing that it could destroy. */
static void swapchain_failure(void)
{
    SDL_GPUDevice *device;
    D3D12StagingDescriptorPool *pool;
    D3D12StagingDescriptor used;
    XrSwapchain swapchain;
    SDL_GPUTexture **textures = NULL;
    int i, expected_blocks;

    Init();
    device = CreateXRDevice();
    CreateAndDestroySwapchain(device);
    SDL_SetError("The memory for the message stays"); /* also if another one is set later */
    expected_blocks = used_blocks;

    for (i = 1; i <= 2; ++i) {
        fake_xr.calls_until_image_failure = i;
        CHECK_INT(CreateSwapchain(device, &swapchain, &textures), XR_ERROR_RUNTIME_FAILURE);
        CHECK_INT(fake_xr.calls_until_image_failure, 0);
        CHECK(textures == NULL);
        CHECK_INT(fake_xr.swapchains, 0);
        CHECK_INT(used_blocks, expected_blocks);
    }

    /* There are descriptors for some of the 6 layers, and there is no memory for more. */
    pool = ((D3D12Renderer *)device->driverData)->stagingDescriptorPools[D3D12_DESCRIPTOR_HEAP_TYPE_RTV];
    create_descriptor_heap_error = E_OUTOFMEMORY;
    for (i = 5; i >= 0; --i) {
        while (pool->freeDescriptorCount > (Uint32)i) {
            REQUIRE(D3D12_INTERNAL_AssignStagingDescriptorHandle((D3D12Renderer *)device->driverData, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, &used));
        }
        CHECK(CreateSwapchain(device, &swapchain, &textures) != XR_SUCCESS);
        CHECK(textures == NULL);
        CHECK_INT(fake_xr.swapchains, 0);
        CHECK_INT(pool->freeDescriptorCount, i);
        CHECK_INT(used_blocks, expected_blocks);
    }
    create_descriptor_heap_error = S_OK;
    CreateAndDestroySwapchain(device);
    CHECK_INT(fake_xr.swapchains, 0);

    SDL_DestroyGPUDevice(device);
    Quit();
}

static void device_memory(void)
{
    int expected_blocks;

    Init();
    SDL_DestroyGPUDevice(CreateXRDevice()); /* some memory stays for the next device */
    expected_blocks = used_blocks;
    SDL_DestroyGPUDevice(CreateXRDevice());
    CHECK_INT(used_blocks, expected_blocks);

    /* There is no headset */
    fake_xr.failing_function = "xrGetSystem";
    CHECK(CreateDevice(true) == NULL);
    CHECK_INT(used_blocks, expected_blocks);
    Quit();
}

/* The app doesn't get an OpenXR instance that it could destroy. */
static void create_device_with_error(void)
{
    Init();
    CHECK_INT(fake_xr.libraries_loaded, 0);

    fake_xr.failing_function = "xrGetSystem";
    CHECK(CreateDevice(true) == NULL);
    CHECK_INT(fake_xr.instances, 0);
    CHECK_INT(fake_xr.libraries_loaded, 0);

    fake_xr.failing_function = "xrGetD3D12GraphicsRequirementsKHR";
    CHECK(CreateDevice(true) == NULL);
    CHECK_INT(fake_xr.instances, 0);
    CHECK_INT(fake_xr.libraries_loaded, 0);

    fake_xr.failing_function = NULL;
    create_command_queue_error = E_OUTOFMEMORY;
    CHECK(CreateDevice(true) == NULL);
    CHECK_INT(fake_xr.instances, 0);
    CHECK_INT(fake_xr.libraries_loaded, 0);

    create_command_queue_error = S_OK;
    SDL_DestroyGPUDevice(CreateXRDevice());
    CHECK_INT(fake_xr.instances, 1);
    Quit();
}

#else

static void Skip(void)
{
    SKIP("SDL was built without OpenXR");
}

#define swapchain_formats Skip
#define swapchain_memory Skip
#define swapchain_failure Skip
#define device_memory Skip
#define create_device_with_error Skip

#endif /* HAVE_GPU_OPENXR */

static const RegressionCase cases[] = {
    { "swapchain_formats", swapchain_formats },
    { "swapchain_memory", swapchain_memory },
    { "swapchain_failure", swapchain_failure },
    { "device_memory", device_memory },
    { "create_device_with_error", create_device_with_error },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
