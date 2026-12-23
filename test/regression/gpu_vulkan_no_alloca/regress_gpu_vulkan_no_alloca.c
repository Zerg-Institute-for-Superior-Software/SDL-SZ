/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vulkan GPU driver on platforms without alloca(), where SDL_stack_alloc() uses the heap */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_openxr.h"
#include "fake_vulkan.h"

/* An allocator that remembers what was allocated and freed */
static struct
{
    void *memory;
    bool freed;
} blocks[4096];
static int num_blocks;
static int num_double_frees;

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static int FindBlock(void *memory)
{
    int i;
    for (i = 0; i < num_blocks; ++i) {
        if (blocks[i].memory == memory) {
            return i;
        }
    }
    return -1;
}

static void *AddBlock(void *memory)
{
    if (memory) {
        REQUIRE(num_blocks < SDL_arraysize(blocks));
        blocks[num_blocks].memory = memory;
        blocks[num_blocks].freed = false;
        ++num_blocks;
    }
    return memory;
}

static void *SDLCALL TrackingMalloc(size_t size)
{
    return AddBlock(original_malloc(size));
}

static void *SDLCALL TrackingCalloc(size_t count, size_t size)
{
    return AddBlock(original_calloc(count, size));
}

static void *SDLCALL TrackingRealloc(void *memory, size_t size)
{
    const int i = memory ? FindBlock(memory) : -1;
    void *result = original_realloc(memory, size);
    if (i < 0) {
        return memory ? result : AddBlock(result);
    }
    if (result) {
        blocks[i].memory = result;
    }
    return result;
}

static void SDLCALL TrackingFree(void *memory)
{
    const int i = FindBlock(memory);
    if (i < 0) {
        original_free(memory);
    } else if (blocks[i].freed) {
        ++num_double_frees;
    } else {
        blocks[i].freed = true; /* the memory isn't reused until StopTracking() */
    }
}

static void StartTracking(void)
{
    num_blocks = 0;
    num_double_frees = 0;
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(TrackingMalloc, TrackingCalloc, TrackingRealloc, TrackingFree));
}

/* Returns the number of blocks that weren't freed */
static int StopTracking(void)
{
    int i, num_left = 0;

    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
    for (i = 0; i < num_blocks; ++i) {
        if (blocks[i].freed) {
            original_free(blocks[i].memory);
        } else {
            ++num_left;
        }
    }
    CHECK_INT(num_double_frees, 0);
    return num_left;
}

static const FakeObject *waited_fence;

static VKAPI_ATTR VkResult VKAPI_CALL test_vkWaitForFences(VkDevice device, uint32_t count, const VkFence *fences, VkBool32 wait_all, uint64_t timeout)
{
    REQUIRE(count == 1);
    waited_fence = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fences[0]));
    return FakeFails("vkWaitForFences") ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

static PFN_vkVoidFunction GetFunction(const char *name)
{
    return SDL_strcmp(name, "vkWaitForFences") == 0 ? (PFN_vkVoidFunction)test_vkWaitForFences : NULL;
}

static void failed_wait_for_fences(void)
{
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUFence *fence;

    FakeVulkan_Init();
    fake.get_function = GetFunction;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command_buffer);
    REQUIRE(fence != NULL);

    fake.failing_function = "vkWaitForFences";
    CHECK(!SDL_WaitForGPUFences(device, true, &fence, 1)); /* the memory for the error message stays */
    StartTracking();
    CHECK(!SDL_WaitForGPUFences(device, true, &fence, 1));
    CHECK_INT(StopTracking(), 0);

    fake.failing_function = NULL;
    StartTracking();
    CHECK(SDL_WaitForGPUFences(device, true, &fence, 1));
    CHECK_INT(StopTracking(), 0);
    CHECK(waited_fence && waited_fence == FakeLast(VK_OBJECT_TYPE_FENCE));

    SDL_ReleaseGPUFence(device, fence);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

#ifdef HAVE_GPU_OPENXR

static XrInstance xr_instance;
static XrSystemId xr_system;

static SDL_GPUDevice *CreateXRDevice(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &xr_instance);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &xr_system);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}

static void xr_swapchain_formats(void)
{
    static const int64_t runtime_formats[] = { VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R4G4_UNORM_PACK8, VK_FORMAT_R8G8B8A8_UNORM };
    static const SDL_GPUTextureFormat expected[] = { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    const XrSession session = (XrSession)(uintptr_t)&fake_xr;
    SDL_GPUDevice *device;
    SDL_GPUTextureFormat *formats;
    int i, count = 0;

    FakeVulkan_Init();
    SDL_memcpy(fake_xr.swapchain_formats, runtime_formats, sizeof(runtime_formats));
    fake_xr.num_swapchain_formats = SDL_arraysize(runtime_formats);
    device = CreateXRDevice();
    REQUIRE(device != NULL);

    StartTracking();
    formats = SDL_GetGPUXRSwapchainFormats(device, session, &count);
    CHECK_INT(StopTracking(), 1); /* the result */
    REQUIRE(formats != NULL);
    CHECK_INT(count, SDL_arraysize(expected));
    for (i = 0; i < SDL_arraysize(expected); ++i) {
        CHECK_INT(formats[i], expected[i]);
    }
    CHECK_INT(formats[i], SDL_GPU_TEXTUREFORMAT_INVALID);
    SDL_free(formats);

    /* None that SDL supports */
    fake_xr.swapchain_formats[0] = VK_FORMAT_R4G4_UNORM_PACK8;
    fake_xr.num_swapchain_formats = 1;
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL); /* the memory for the error message stays */
    StartTracking();
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL);
    CHECK_INT(StopTracking(), 0);

    fake.failing_function = "xrEnumerateSwapchainFormats";
    StartTracking();
    CHECK(SDL_GetGPUXRSwapchainFormats(device, session, &count) == NULL);
    CHECK_INT(StopTracking(), 0);

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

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

static void CreateAndDestroySwapchain(SDL_GPUDevice *device, const char *name_of_images)
{
    XrSwapchain swapchain;
    SDL_GPUTexture **textures = NULL;
    int i;

    REQUIRE(CreateSwapchain(device, &swapchain, &textures) == XR_SUCCESS);
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        CHECK(textures[i] != NULL);
        if (name_of_images) {
            SDL_SetGPUTextureName(device, textures[i], name_of_images);
        }
    }
    CHECK(SDL_DestroyGPUXRSwapchain(device, swapchain, textures) == XR_SUCCESS);
}

static void CheckSwapchainMemory(const char *name_of_images)
{
    SDL_GPUDevice *device;

    FakeVulkan_Init();
    device = CreateXRDevice();
    REQUIRE(device != NULL);

    CreateAndDestroySwapchain(device, name_of_images); /* the command buffers stay */
    StartTracking();
    CreateAndDestroySwapchain(device, name_of_images);
    CHECK_INT(StopTracking(), 0);

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void xr_swapchain_memory(void)
{
    CheckSwapchainMemory(NULL);
}

static void xr_swapchain_names(void)
{
    CheckSwapchainMemory("Image of the swapchain");
}

static int CountObjects(VkObjectType type)
{
    const FakeObject *object;
    int count = 0;

    for (object = fake.objects; object; object = object->next) {
        if (object->type == type) {
            ++count;
        }
    }
    return count;
}

/* Nothing is left of a swapchain that couldn't be created. It has 3 images with 2 layers. */
static void xr_swapchain_failure(void)
{
    static const struct
    {
        const char *function;
        int after;
    } failures[] = {
        { "xrEnumerateSwapchainImages", 0 },
        { "xrEnumerateSwapchainImages", 1 },
        { "vkCreateImageView", 0 },
        { "vkCreateImageView", 1 },
        { "vkCreateImageView", 2 },
        { "vkCreateImageView", 5 }
    };
    SDL_GPUDevice *device;
    int i, j, num_images, num_views;

    FakeVulkan_Init();
    device = CreateXRDevice();
    REQUIRE(device != NULL);
    CreateAndDestroySwapchain(device, NULL); /* the command buffers stay */
    num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);
    num_views = CountObjects(VK_OBJECT_TYPE_IMAGE_VIEW);

    fake.busy = true;
    for (i = 0; i < SDL_arraysize(failures); ++i) {
        /* The memory for the error message stays after the first time */
        for (j = 0; j < 2; ++j) {
            XrSwapchain swapchain;
            SDL_GPUTexture **textures = NULL;

            fake.failing_function = failures[i].function;
            fake.failing_after = failures[i].after;
            StartTracking();
            CHECK(CreateSwapchain(device, &swapchain, &textures) == XR_ERROR_RUNTIME_FAILURE);
            CHECK(textures == NULL);
            fake.failing_function = NULL;
            if (j == 0) {
                StopTracking();
            } else {
                printf("%s fails after %d calls\n", failures[i].function, failures[i].after);
                CHECK_INT(StopTracking(), 0);
                CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images);
                CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE_VIEW), num_views);
            }
            CHECK(SDL_WaitForGPUIdle(device)); /* nothing uses the memory that StopTracking() freed */
        }
    }
    CreateAndDestroySwapchain(device, NULL);

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* The first layout transition of an image can fail too, and nothing is left of the swapchain then */
static void xr_swapchain_commands(void)
{
    static const char *const functions[] = { "vkAllocateCommandBuffers", "vkQueueSubmit" };
    int i, j;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        for (j = 0; j < SDL_arraysize(fake_xr.swapchain_images); ++j) {
            SDL_GPUDevice *device;
            XrSwapchain swapchain;
            SDL_GPUTexture **textures = NULL;
            int num_images, num_views;

            printf("%s fails after %d calls\n", functions[i], j);
            fflush(stdout);
            FakeVulkan_Init();
            device = CreateXRDevice();
            REQUIRE(device != NULL);
            num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);
            num_views = CountObjects(VK_OBJECT_TYPE_IMAGE_VIEW);

            fake.busy = true; /* so every image needs another command buffer */
            fake.failing_function = functions[i];
            fake.failing_after = j;
            CHECK(CreateSwapchain(device, &swapchain, &textures) == XR_ERROR_RUNTIME_FAILURE);
            CHECK(textures == NULL);
            CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images);
            CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE_VIEW), num_views);
            fake.failing_function = NULL;
            CreateAndDestroySwapchain(device, NULL);

            SDL_DestroyGPUDevice(device);
            CHECK(fake.objects == NULL);
            CHECK_INT(fake.num_errors, 0);
            SDL_Quit();
        }
    }
}

/* Returns the number of blocks that are left after a device was created and destroyed */
static int CreateAndDestroyDevice(bool xr, bool should_work)
{
    SDL_GPUDevice *device;

    StartTracking();
    device = xr ? CreateXRDevice() : SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    CHECK((device != NULL) == should_work);
    SDL_DestroyGPUDevice(device);
    return StopTracking();
}

static void xr_device_memory(void)
{
    int expected;

    FakeVulkan_Init();

    /* Some memory stays for the next device, and an environment variable is replaced every time */
    CreateAndDestroyDevice(false, true);
    expected = CreateAndDestroyDevice(false, true);
    CHECK_INT(CreateAndDestroyDevice(true, true), expected);

    fake.failing_function = "vkCreateBuffer"; /* the last step of creating a device */
    CreateAndDestroyDevice(false, false);
    expected = CreateAndDestroyDevice(false, false);
    CHECK_INT(CreateAndDestroyDevice(true, false), expected);

    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

#else

static void xr_swapchain_formats(void)
{
    SKIP("SDL was built without OpenXR");
}

static void xr_swapchain_memory(void)
{
    SKIP("SDL was built without OpenXR");
}

static void xr_swapchain_names(void)
{
    SKIP("SDL was built without OpenXR");
}

static void xr_swapchain_failure(void)
{
    SKIP("SDL was built without OpenXR");
}

static void xr_swapchain_commands(void)
{
    SKIP("SDL was built without OpenXR");
}

static void xr_device_memory(void)
{
    SKIP("SDL was built without OpenXR");
}

#endif /* HAVE_GPU_OPENXR */

static const RegressionCase cases[] = {
    { "failed_wait_for_fences", failed_wait_for_fences },
    { "xr_swapchain_formats", xr_swapchain_formats },
    { "xr_device_memory", xr_device_memory },
    { "xr_swapchain_memory", xr_swapchain_memory },
    { "xr_swapchain_names", xr_swapchain_names },
    { "xr_swapchain_failure", xr_swapchain_failure },
    { "xr_swapchain_commands", xr_swapchain_commands },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
