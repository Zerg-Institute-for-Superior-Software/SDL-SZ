/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* An OpenXR runtime without a headset, on top of the fake Vulkan driver. SDL_openxrdyn.c is built into the test, and
 * loads this one instead of the OpenXR loader.
 */
#ifndef fake_openxr_h_
#define fake_openxr_h_

#include "fake_vulkan.h"

#ifdef HAVE_GPU_OPENXR

#define XR_USE_GRAPHICS_API_VULKAN 1
#include "gpu/xr/SDL_openxr_internal.h"

static struct
{
    /* Set these to change the behavior of the runtime */
    const char *missing_function; /* one that the library doesn't have */
    const char *layers[4];        /* the API layers that are installed */
    Uint32 num_layers;
    int64_t swapchain_formats[4];
    Uint32 num_swapchain_formats;

    /* What the runtime has seen */
    int libraries_loaded;
    char enabled_layers[4][XR_MAX_API_LAYER_NAME_SIZE]; /* for the last instance */
    Uint32 num_enabled_layers;
    FakeObject *swapchain_images[3];
} fake_xr;

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateApiLayerProperties(uint32_t capacity, uint32_t *count, XrApiLayerProperties *properties)
{
    Uint32 i;

    *count = fake_xr.num_layers;
    if (capacity == 0) {
        return XR_SUCCESS;
    }
    if (capacity < fake_xr.num_layers) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    for (i = 0; i < capacity; ++i) {
        if (properties[i].type != XR_TYPE_API_LAYER_PROPERTIES || properties[i].next != NULL) {
            return XR_ERROR_VALIDATION_FAILURE;
        }
    }
    for (i = 0; i < fake_xr.num_layers; ++i) {
        SDL_strlcpy(properties[i].layerName, fake_xr.layers[i], sizeof(properties[i].layerName));
    }
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateInstanceExtensionProperties(const char *layer, uint32_t capacity, uint32_t *count, XrExtensionProperties *properties)
{
    if (capacity > 0) {
        SDL_strlcpy(properties[0].extensionName, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME, sizeof(properties[0].extensionName));
    }
    *count = 1;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance)
{
    Uint32 i;

    fake_xr.num_enabled_layers = info->enabledApiLayerCount;
    for (i = 0; i < info->enabledApiLayerCount && i < SDL_arraysize(fake_xr.enabled_layers); ++i) {
        SDL_strlcpy(fake_xr.enabled_layers[i], info->enabledApiLayerNames[i], sizeof(fake_xr.enabled_layers[i]));
    }
    *instance = (XrInstance)(uintptr_t)&fake_xr;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrDestroyInstance(XrInstance instance)
{
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetSystem(XrInstance instance, const XrSystemGetInfo *info, XrSystemId *system)
{
    *system = 1;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateSwapchainFormats(XrSession session, uint32_t capacity, uint32_t *count, int64_t *formats)
{
    if (capacity > 0) {
        if (FakeFails("xrEnumerateSwapchainFormats")) {
            return XR_ERROR_RUNTIME_FAILURE;
        }
        SDL_memcpy(formats, fake_xr.swapchain_formats, fake_xr.num_swapchain_formats * sizeof(*formats));
    }
    *count = fake_xr.num_swapchain_formats;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateSwapchain(XrSession session, const XrSwapchainCreateInfo *info, XrSwapchain *swapchain)
{
    size_t i;
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        fake_xr.swapchain_images[i] = FakeCreate(VK_OBJECT_TYPE_IMAGE);
    }
    *swapchain = (XrSwapchain)(uintptr_t)&fake_xr;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrEnumerateSwapchainImages(XrSwapchain swapchain, uint32_t capacity, uint32_t *count, XrSwapchainImageBaseHeader *base_headers)
{
    XrSwapchainImageVulkan2KHR *images = (XrSwapchainImageVulkan2KHR *)base_headers;
    Uint32 i;
    if (FakeFails("xrEnumerateSwapchainImages")) {
        return XR_ERROR_RUNTIME_FAILURE;
    }
    for (i = 0; i < capacity; ++i) {
        images[i].image = (VkImage)(uintptr_t)fake_xr.swapchain_images[i];
    }
    *count = SDL_arraysize(fake_xr.swapchain_images);
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrDestroySwapchain(XrSwapchain swapchain)
{
    size_t i;
    for (i = 0; i < SDL_arraysize(fake_xr.swapchain_images); ++i) {
        FakeDestroy(VK_OBJECT_TYPE_IMAGE, (uintptr_t)fake_xr.swapchain_images[i]);
        fake_xr.swapchain_images[i] = NULL;
    }
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetVulkanGraphicsRequirements2KHR(XrInstance instance, XrSystemId system, XrGraphicsRequirementsVulkan2KHR *requirements)
{
    requirements->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
    requirements->maxApiVersionSupported = XR_MAKE_VERSION(1, 3, 0);
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateVulkanInstanceKHR(XrInstance instance, const XrVulkanInstanceCreateInfoKHR *info, VkInstance *vulkan_instance, VkResult *result)
{
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)info->pfnGetInstanceProcAddr(NULL, "vkCreateInstance");
    *result = create(info->vulkanCreateInfo, info->vulkanAllocator, vulkan_instance);
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrGetVulkanGraphicsDevice2KHR(XrInstance instance, const XrVulkanGraphicsDeviceGetInfoKHR *info, VkPhysicalDevice *device)
{
    *device = (VkPhysicalDevice)&fake.device_memory[0];
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL fake_xrCreateVulkanDeviceKHR(XrInstance instance, const XrVulkanDeviceCreateInfoKHR *info, VkDevice *device, VkResult *result)
{
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)info->pfnGetInstanceProcAddr(NULL, "vkCreateDevice");
    *result = create(info->vulkanPhysicalDevice, info->vulkanCreateInfo, info->vulkanAllocator, device);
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
        FAKE_FUNCTION(xrCreateVulkanDeviceKHR),
        FAKE_FUNCTION(xrCreateVulkanInstanceKHR),
        FAKE_FUNCTION(xrDestroyInstance),
        FAKE_FUNCTION(xrDestroySwapchain),
        FAKE_FUNCTION(xrEnumerateApiLayerProperties),
        FAKE_FUNCTION(xrEnumerateInstanceExtensionProperties),
        FAKE_FUNCTION(xrEnumerateSwapchainFormats),
        FAKE_FUNCTION(xrEnumerateSwapchainImages),
        FAKE_FUNCTION(xrGetInstanceProcAddr),
        FAKE_FUNCTION(xrGetSystem),
        FAKE_FUNCTION(xrGetVulkanGraphicsDevice2KHR),
        FAKE_FUNCTION(xrGetVulkanGraphicsRequirements2KHR),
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
    PFN_xrVoidFunction function = NULL;
    if (!fake_xr.missing_function || SDL_strcmp(fake_xr.missing_function, name) != 0) {
        fake_xrGetInstanceProcAddr(XR_NULL_HANDLE, name, &function);
    }
    if (!function) {
        SDL_SetError("Failed loading %s", name);
    }
    return (SDL_FunctionPointer)function;
}

#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction
#define SDL_LoadObject   FakeLoadObject
#define SDL_UnloadObject FakeUnloadObject
#define SDL_LoadFunction FakeLoadFunction
#include "../../../src/gpu/xr/SDL_openxrdyn.c"
#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction

#endif /* HAVE_GPU_OPENXR */

#endif /* fake_openxr_h_ */
