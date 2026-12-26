/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Adds surfaces, swapchains, semaphores and a queue that takes its time to the fake Vulkan driver.
 *
 * FakeSwapchain_Init() replaces FakeVulkan_Init().
 */
#ifndef fake_swapchain_h_
#define fake_swapchain_h_

#include "../gpu_vulkan_desc/fake_vulkan.h"

#define FAKE_MAX_SUBMISSIONS 32

/* FakeObject.memory of a surface */
typedef struct FakeSurface
{
    SDL_WindowID window_id;
} FakeSurface;

/* FakeObject.memory of a swapchain */
typedef struct FakeSwapchain
{
    Uint64 surface;
    VkPresentModeKHR present_mode;
    Uint32 num_images;
    Uint32 next_image;
    Uint32 acquired_images; /* a bit for each image that has to be presented */
    Uint32 target_images;   /* a bit for each image with the layout of a color attachment, if commands are tracked */
    Uint64 max_succeeded_present_id;
} FakeSwapchain;

static struct
{
    /* Set these to change the behavior of the driver */
    VkResult acquire_result; /* what the next vkAcquireNextImageKHR() returns */
    int acquire_not_ready_count; /* number of consecutive VK_NOT_READY results before succeeding */
    VkResult present_result; /* what the next vkQueuePresentKHR() returns */
    int surface_calls;       /* if this isn't 0, a surface is lost when it is used this many times */
    bool minimized;          /* the surfaces have no size, like those of a minimized window with some drivers */
    bool busy;               /* submissions don't finish on their own */
    bool device_lost;        /* the queue doesn't work anymore */
    bool lost_after_submit;  /* the device gets lost by the next submission that succeeds */
    uint32_t max_extent_clamp; /* if non-zero, clamps capabilities maxImageExtent & currentExtent */
    uint32_t max_image_count;  /* capabilities maxImageCount (0 = unlimited) */
    bool enable_mailbox;       /* advertise VK_PRESENT_MODE_MAILBOX_KHR */
    Uint64 refresh_duration_ns; /* returned by vkGetRefreshCycleDurationGOOGLE */
    void (*after_view_is_destroyed)(void);
    void (*present_hook)(void);

    /* What the driver has seen */
    SDL_SpinLock lock;
    VkFence submissions[FAKE_MAX_SUBMISSIONS]; /* the fences of the unfinished submissions, oldest first */
    int num_submissions;
    int num_presents;
    int num_new_swapchains;
    int num_new_surfaces;
    int num_acquire_calls;
    int num_present_waits;
    int num_present_wait2s;
    int num_refresh_queries;
    int num_wait_fences;
    Uint64 last_present_id;
    Uint64 last_waited_present_id;
    VkSwapchainCreateFlagsKHR last_swapchain_flags;
    VkExtent2D last_swapchain_extent;
    uint32_t last_swapchain_image_count;
    Uint64 last_wait_timeout;
    Uint64 last_acquire_timeout;
} fake_queue;

static int FakeCountObjects(VkObjectType type)
{
    const FakeObject *object;
    int count = 0;
    for (object = FakeLast(type); object; object = object->next) {
        if (object->type == type) {
            ++count;
        }
    }
    return count;
}

/* A semaphore is signaled and waited for in turns */
static void FakeSignalSemaphore(VkSemaphore semaphore, bool signal)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_SEMAPHORE, FAKE_HANDLE(semaphore));
    if (object) {
        if (object->signaled == signal) {
            FakeError(signal ? "a semaphore is signaled twice" : "nothing signals a semaphore");
        }
        object->signaled = signal;
    }
}

/* Surfaces */

/* A surface that is lost stays lost, and the window needs a new one */
static bool FakeSurfaceIsLost(void)
{
    if (fake_queue.surface_calls > 1) {
        --fake_queue.surface_calls;
        return false;
    }
    return fake_queue.surface_calls == 1;
}

static bool FakeWindow_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance, const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    FakeObject *object;
    FakeSurface *data;

    /* Like most video drivers, this doesn't write to the surface if it fails */
    if (FakeFails("Vulkan_CreateSurface")) {
        return SDL_SetError("The window has no surface");
    }
    data = (FakeSurface *)calloc(1, sizeof(*data));
    if (!data) {
        abort();
    }
    data->window_id = SDL_GetWindowID(window);
    object = FakeCreate(VK_OBJECT_TYPE_SURFACE_KHR);
    object->memory = data;
    *surface = (VkSurfaceKHR)(uintptr_t)object;
    fake_queue.surface_calls = 0;
    ++fake_queue.num_new_surfaces;
    return true;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks *allocator)
{
    const FakeObject *object;
    for (object = fake.objects; surface && object; object = object->next) {
        if (object->type == VK_OBJECT_TYPE_SWAPCHAIN_KHR && ((const FakeSwapchain *)object->memory)->surface == FAKE_HANDLE(surface)) {
            FakeError("a surface is destroyed before its swapchain");
        }
    }
    FakeDestroy(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(surface));
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice device, uint32_t family, VkSurfaceKHR surface, VkBool32 *supported)
{
    *supported = (FakeFind(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(surface)) != NULL);
    if (FakeSurfaceIsLost()) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice device, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR *capabilities)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(surface));
    if (FakeSurfaceIsLost()) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }
    SDL_zerop(capabilities);
    capabilities->minImageCount = 2;
    capabilities->maxImageCount = fake_queue.max_image_count;
    if (!fake_queue.minimized) {
        int w = 64;
        int h = 64;
        if (object && object->memory) {
            SDL_Window *window = SDL_GetWindowFromID(((const FakeSurface *)object->memory)->window_id);
            if (window) {
                SDL_GetWindowSizeInPixels(window, &w, &h);
            }
        }
        capabilities->minImageExtent.width = 1;
        capabilities->minImageExtent.height = 1;
        capabilities->maxImageExtent.width = fake_queue.max_extent_clamp ? fake_queue.max_extent_clamp : 4096;
        capabilities->maxImageExtent.height = fake_queue.max_extent_clamp ? fake_queue.max_extent_clamp : 4096;
        capabilities->currentExtent.width = SDL_min((uint32_t)((w > 0) ? w : 64), capabilities->maxImageExtent.width);
        capabilities->currentExtent.height = SDL_min((uint32_t)((h > 0) ? h : 64), capabilities->maxImageExtent.height);
    }
    capabilities->maxImageArrayLayers = 1;
    capabilities->supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    capabilities->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    capabilities->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    capabilities->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice device, VkSurfaceKHR surface, uint32_t *count, VkSurfaceFormatKHR *formats)
{
    FakeFind(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(surface));
    if (FakeSurfaceIsLost()) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }
    if (formats) {
        formats[0].format = VK_FORMAT_B8G8R8A8_UNORM;
        formats[0].colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    }
    *count = 1;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice device, VkSurfaceKHR surface, uint32_t *count, VkPresentModeKHR *modes)
{
    FakeFind(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(surface));
    if (FakeSurfaceIsLost()) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }
    if (modes) {
        modes[0] = VK_PRESENT_MODE_FIFO_KHR;
        modes[1] = VK_PRESENT_MODE_IMMEDIATE_KHR;
        if (fake_queue.enable_mailbox) {
            modes[2] = VK_PRESENT_MODE_MAILBOX_KHR;
        }
    }
    *count = fake_queue.enable_mailbox ? 3 : 2;
    return VK_SUCCESS;
}

/* Swapchains */

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR *info, const VkAllocationCallbacks *allocator, VkSwapchainKHR *swapchain)
{
    FakeObject *object;
    FakeSwapchain *data;
    Uint32 i;

    FakeFind(VK_OBJECT_TYPE_SURFACE_KHR, FAKE_HANDLE(info->surface));
    if (info->oldSwapchain) {
        FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(info->oldSwapchain));
    }
    for (object = fake.objects; object; object = object->next) {
        if (object->type == VK_OBJECT_TYPE_SWAPCHAIN_KHR && FAKE_HANDLE(object) != FAKE_HANDLE(info->oldSwapchain) &&
            ((const FakeSwapchain *)object->memory)->surface == FAKE_HANDLE(info->surface)) {
            FakeError("a surface gets a second swapchain");
        }
    }
    if (FakeFails("vkCreateSwapchainKHR")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    if (FakeSurfaceIsLost()) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }

    if (fake_queue.max_image_count > 0 && info->minImageCount > fake_queue.max_image_count) {
        FakeError("vkCreateSwapchainKHR minImageCount exceeds surface maxImageCount");
    }
    data = (FakeSwapchain *)calloc(1, sizeof(*data));
    if (!data) {
        abort();
    }
    data->surface = FAKE_HANDLE(info->surface);
    data->present_mode = info->presentMode;
    data->num_images = info->minImageCount;
    object = FakeCreate(VK_OBJECT_TYPE_SWAPCHAIN_KHR);
    object->memory = data;
    for (i = 0; i < data->num_images; ++i) {
        FakeCreate(VK_OBJECT_TYPE_IMAGE)->owner = object;
    }
    *swapchain = (VkSwapchainKHR)(uintptr_t)object;
    fake_queue.last_swapchain_flags = info->flags;
    fake_queue.last_swapchain_extent = info->imageExtent;
    fake_queue.last_swapchain_image_count = info->minImageCount;
    ++fake_queue.num_new_swapchains;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks *allocator)
{
    if (fake_queue.num_submissions > 0) {
        FakeError("a swapchain is destroyed while a submission can use its images");
    }
    FakeDestroy(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetSwapchainImagesKHR(VkDevice device, VkSwapchainKHR swapchain, uint32_t *count, VkImage *images)
{
    const FakeObject *swapchain_object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
    const FakeObject *object;
    Uint32 i = 0;

    if (!swapchain_object || FakeFails("vkGetSwapchainImagesKHR")) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    for (object = fake.objects; object; object = object->next) {
        if (object->type == VK_OBJECT_TYPE_IMAGE && object->owner == swapchain_object) {
            if (images) {
                images[i] = (VkImage)(uintptr_t)object;
            }
            ++i;
        }
    }
    *count = i;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkAcquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t *index)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
    VkResult result;
    FakeSwapchain *data;
    Uint32 i;

    if (!object) {
        return VK_ERROR_UNKNOWN;
    }
    if (!semaphore && !fence) {
        FakeError("an image is acquired without a semaphore or a fence");
        return VK_ERROR_UNKNOWN;
    }
    FakeFind(VK_OBJECT_TYPE_SEMAPHORE, FAKE_HANDLE(semaphore));
    SDL_LockSpinlock(&fake_queue.lock);
    result = FakeSurfaceIsLost() ? VK_ERROR_SURFACE_LOST_KHR : fake_queue.acquire_result;
    fake_queue.last_acquire_timeout = timeout;
    ++fake_queue.num_acquire_calls;
    if (fake_queue.acquire_not_ready_count > 0) {
        --fake_queue.acquire_not_ready_count;
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_NOT_READY;
    }
    fake_queue.acquire_result = VK_SUCCESS;
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return result;
    }
    data = (FakeSwapchain *)object->memory;
    for (i = 0; i < data->num_images && (data->acquired_images & (1u << data->next_image)); ++i) {
        data->next_image = (data->next_image + 1) % data->num_images;
    }
    if (i == data->num_images) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        FakeError("all images are acquired already, this would wait forever");
        return VK_ERROR_UNKNOWN;
    }
    if (semaphore) {
        FakeSignalSemaphore(semaphore, true);
    }
    *index = data->next_image;
    data->acquired_images |= 1u << data->next_image;
    data->next_image = (data->next_image + 1) % data->num_images;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info)
{
    VkResult result;
    Uint32 i;

    if (fake_queue.present_hook) {
        fake_queue.present_hook();
    }

    SDL_LockSpinlock(&fake_queue.lock);
    result = fake_queue.present_result;

    if (FakeFails("vkQueuePresentKHR")) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_OUT_OF_DEVICE_MEMORY; /* the images and semaphores stay as they are */
    }
    for (i = 0; i < info->waitSemaphoreCount; ++i) {
        FakeSignalSemaphore(info->pWaitSemaphores[i], false);
    }
    for (i = 0; i < info->swapchainCount; ++i) {
        const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(info->pSwapchains[i]));
        if (object) {
            FakeSwapchain *data = (FakeSwapchain *)object->memory;
            if (!(data->acquired_images & (1u << info->pImageIndices[i]))) {
                FakeError("an image is presented that wasn't acquired");
            }
            data->acquired_images &= ~(1u << info->pImageIndices[i]);
        }
        ++fake_queue.num_presents;
    }
    {
        const VkBaseInStructure *ext;
        for (ext = (const VkBaseInStructure *)info->pNext; ext; ext = ext->pNext) {
            if (ext->sType == VK_STRUCTURE_TYPE_PRESENT_ID_KHR) {
                const VkPresentIdKHR *pid = (const VkPresentIdKHR *)ext;
                if (pid->swapchainCount > 0 && pid->pPresentIds) {
                    fake_queue.last_present_id = pid->pPresentIds[0];
                    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
                        for (i = 0; i < info->swapchainCount && i < pid->swapchainCount; ++i) {
                            const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(info->pSwapchains[i]));
                            if (object && object->memory && pid->pPresentIds[i] > 0) {
                                ((FakeSwapchain *)object->memory)->max_succeeded_present_id = pid->pPresentIds[i];
                            }
                        }
                    }
                }
            } else if (ext->sType == VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR) {
                const VkPresentId2KHR *pid2 = (const VkPresentId2KHR *)ext;
                if (pid2->swapchainCount > 0 && pid2->pPresentIds) {
                    fake_queue.last_present_id = pid2->pPresentIds[0];
                    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
                        for (i = 0; i < info->swapchainCount && i < pid2->swapchainCount; ++i) {
                            const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(info->pSwapchains[i]));
                            if (object && object->memory && pid2->pPresentIds[i] > 0) {
                                ((FakeSwapchain *)object->memory)->max_succeeded_present_id = pid2->pPresentIds[i];
                            }
                        }
                    }
                }
            }
        }
    }
    fake_queue.present_result = VK_SUCCESS;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkWaitForPresentKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t presentId, uint64_t timeout)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
    (void)device;
    (void)timeout;
    if (!object) {
        return VK_ERROR_UNKNOWN;
    }
    if (fake_queue.device_lost) {
        return VK_ERROR_DEVICE_LOST;
    }
    SDL_LockSpinlock(&fake_queue.lock);
    if (object->memory && (presentId == 0 || presentId > ((const FakeSwapchain *)object->memory)->max_succeeded_present_id)) {
        FakeError("vkWaitForPresentKHR called for an un-presented presentId");
    }
    ++fake_queue.num_present_waits;
    fake_queue.last_waited_present_id = presentId;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkWaitForPresent2KHR(VkDevice device, VkSwapchainKHR swapchain, const VkPresentWait2InfoKHR *info)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
    (void)device;
    if (!object || !info) {
        return VK_ERROR_UNKNOWN;
    }
    if (fake_queue.device_lost) {
        return VK_ERROR_DEVICE_LOST;
    }
    SDL_LockSpinlock(&fake_queue.lock);
    if (object->memory && (info->presentId == 0 || info->presentId > ((const FakeSwapchain *)object->memory)->max_succeeded_present_id)) {
        FakeError("vkWaitForPresent2KHR called for an un-presented presentId");
    }
    ++fake_queue.num_present_wait2s;
    fake_queue.last_waited_present_id = info->presentId;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetRefreshCycleDurationGOOGLE(VkDevice device, VkSwapchainKHR swapchain, VkRefreshCycleDurationGOOGLE *props)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_SWAPCHAIN_KHR, FAKE_HANDLE(swapchain));
    (void)device;
    if (!object || !props) {
        return VK_ERROR_UNKNOWN;
    }
    SDL_LockSpinlock(&fake_queue.lock);
    ++fake_queue.num_refresh_queries;
    props->refreshDuration = fake_queue.refresh_duration_ns;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_swapchain_vkDestroyImageView(VkDevice device, VkImageView view, const VkAllocationCallbacks *allocator)
{
    fake_vkDestroyImageView(device, view, allocator);
    if (fake_queue.after_view_is_destroyed) {
        fake_queue.after_view_is_destroyed();
    }
}

/* The queue. It works on one submission after the other. */

static bool FakeIsPending(VkFence fence)
{
    int i;
    for (i = 0; i < fake_queue.num_submissions; ++i) {
        if (fake_queue.submissions[i] == fence) {
            return true;
        }
    }
    return false;
}

/* Finishes the oldest submission, and signals its fence */
static void FakeFinishSubmission(void)
{
    const VkFence fence = fake_queue.submissions[0];
    int i;

    --fake_queue.num_submissions;
    for (i = 0; i < fake_queue.num_submissions; ++i) {
        fake_queue.submissions[i] = fake_queue.submissions[i + 1];
        if (fake_queue.submissions[i] == fence) {
            fake_queue.submissions[i] = VK_NULL_HANDLE;
        }
    }
    if (fence != VK_NULL_HANDLE) {
        FakeObject *fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fence));
        if (fence_object) {
            fence_object->signaled = true;
        }
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_swapchain_vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    Uint32 i, j;
    FakeObject *fence_object;

    SDL_LockSpinlock(&fake_queue.lock);
    if (fake_queue.device_lost) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_DEVICE_LOST;
    }
    if (FakeFails("vkQueueSubmit")) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_OUT_OF_DEVICE_MEMORY; /* the semaphores and fences stay as they are */
    }
    for (i = 0; i < count; ++i) {
        for (j = 0; j < submits[i].waitSemaphoreCount; ++j) {
            FakeSignalSemaphore(submits[i].pWaitSemaphores[j], false);
            /* The image must not be written before it was acquired */
            if (submits[i].pWaitDstStageMask[j] != VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT) {
                FakeError("a submission waits for a semaphore in the wrong stage");
            }
        }
        for (j = 0; j < submits[i].signalSemaphoreCount; ++j) {
            FakeSignalSemaphore(submits[i].pSignalSemaphores[j], true);
        }
    }
    fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fence));
    if (fake_queue.busy) {
        if (fake_queue.num_submissions == FAKE_MAX_SUBMISSIONS) {
            abort();
        }
        fake_queue.submissions[fake_queue.num_submissions++] = fence;
    } else if (fence_object) {
        fence_object->signaled = true;
    }
    if (fake_queue.lost_after_submit) {
        fake_queue.lost_after_submit = false;
        fake_queue.device_lost = true;
    }
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_swapchain_vkDeviceWaitIdle(VkDevice device)
{
    SDL_LockSpinlock(&fake_queue.lock);
    if (fake_queue.device_lost) {
        fake_queue.num_submissions = 0; /* nothing is in use after this result */
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_DEVICE_LOST;
    }
    while (fake_queue.num_submissions > 0) {
        FakeFinishSubmission();
    }
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_swapchain_vkGetFenceStatus(VkDevice device, VkFence fence)
{
    VkResult res;
    FakeObject *fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fence));
    SDL_LockSpinlock(&fake_queue.lock);
    if (fake_queue.device_lost) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_DEVICE_LOST;
    }
    res = (!FakeIsPending(fence) && fence_object && fence_object->signaled) ? VK_SUCCESS : VK_NOT_READY;
    SDL_UnlockSpinlock(&fake_queue.lock);
    return res;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkWaitForFences(VkDevice device, uint32_t count, const VkFence *fences, VkBool32 wait_all, uint64_t timeout)
{
    Uint32 i;
    Uint32 ready = 0;

    SDL_LockSpinlock(&fake_queue.lock);
    ++fake_queue.num_wait_fences;
    fake_queue.last_wait_timeout = timeout;
    if (fake_queue.device_lost) {
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_ERROR_DEVICE_LOST;
    }
    for (i = 0; i < count; ++i) {
        FakeObject *fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fences[i]));
        if (!FakeIsPending(fences[i]) && fence_object && fence_object->signaled) {
            ++ready;
        }
    }
    if (timeout != UINT64_MAX && count > 0) {
        if ((wait_all && ready < count) || (!wait_all && ready == 0)) {
            SDL_UnlockSpinlock(&fake_queue.lock);
            return VK_TIMEOUT;
        }
        SDL_UnlockSpinlock(&fake_queue.lock);
        return VK_SUCCESS;
    }
    for (i = 0; i < count; ++i) {
        while (FakeIsPending(fences[i])) {
            FakeFinishSubmission();
        }
    }
    if (timeout == UINT64_MAX && count > 0) {
        Uint32 final_ready = 0;
        for (i = 0; i < count; ++i) {
            FakeObject *fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fences[i]));
            if (fence_object && fence_object->signaled) {
                ++final_ready;
            }
        }
        if ((wait_all && final_ready < count) || (!wait_all && final_ready == 0)) {
            FakeError("vkWaitForFences would hang forever on an unsubmitted/unsignaled fence");
        }
    }
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_swapchain_vkEndCommandBuffer(VkCommandBuffer command_buffer)
{
    return FakeFails("vkEndCommandBuffer") ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_swapchain_vkResetFences(VkDevice device, uint32_t count, const VkFence *fences)
{
    Uint32 i;

    if (FakeFails("vkResetFences")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    SDL_LockSpinlock(&fake_queue.lock);
    for (i = 0; i < count; ++i) {
        FakeObject *fence_object = FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fences[i]));
        if (FakeIsPending(fences[i])) {
            FakeError("a fence is reset while a submission uses it");
        }
        if (fence_object) {
            fence_object->signaled = false;
        }
    }
    SDL_UnlockSpinlock(&fake_queue.lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateSemaphore(VkDevice device, const VkSemaphoreCreateInfo *info, const VkAllocationCallbacks *allocator, VkSemaphore *semaphore)
{
    if (FakeFails("vkCreateSemaphore")) {
        *semaphore = (VkSemaphore)(uintptr_t)0xBAD0; /* the result of a function that fails is undefined */
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    *semaphore = (VkSemaphore)(uintptr_t)FakeCreate(VK_OBJECT_TYPE_SEMAPHORE);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroySemaphore(VkDevice device, VkSemaphore semaphore, const VkAllocationCallbacks *allocator)
{
    FakeDestroy(VK_OBJECT_TYPE_SEMAPHORE, FAKE_HANDLE(semaphore));
}

static const struct
{
    const char *name;
    PFN_vkVoidFunction function;
} fake_swapchain_functions[] = {
    { "vkAcquireNextImageKHR", (PFN_vkVoidFunction)fake_vkAcquireNextImageKHR },
    { "vkCreateSemaphore", (PFN_vkVoidFunction)fake_vkCreateSemaphore },
    { "vkCreateSwapchainKHR", (PFN_vkVoidFunction)fake_vkCreateSwapchainKHR },
    { "vkDestroyImageView", (PFN_vkVoidFunction)fake_swapchain_vkDestroyImageView },
    { "vkDestroySemaphore", (PFN_vkVoidFunction)fake_vkDestroySemaphore },
    { "vkDestroySurfaceKHR", (PFN_vkVoidFunction)fake_vkDestroySurfaceKHR },
    { "vkDestroySwapchainKHR", (PFN_vkVoidFunction)fake_vkDestroySwapchainKHR },
    { "vkDeviceWaitIdle", (PFN_vkVoidFunction)fake_swapchain_vkDeviceWaitIdle },
    { "vkEndCommandBuffer", (PFN_vkVoidFunction)fake_swapchain_vkEndCommandBuffer },
    { "vkGetFenceStatus", (PFN_vkVoidFunction)fake_swapchain_vkGetFenceStatus },
    { "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", (PFN_vkVoidFunction)fake_vkGetPhysicalDeviceSurfaceCapabilitiesKHR },
    { "vkGetPhysicalDeviceSurfaceFormatsKHR", (PFN_vkVoidFunction)fake_vkGetPhysicalDeviceSurfaceFormatsKHR },
    { "vkGetPhysicalDeviceSurfacePresentModesKHR", (PFN_vkVoidFunction)fake_vkGetPhysicalDeviceSurfacePresentModesKHR },
    { "vkGetPhysicalDeviceSurfaceSupportKHR", (PFN_vkVoidFunction)fake_vkGetPhysicalDeviceSurfaceSupportKHR },
    { "vkGetRefreshCycleDurationGOOGLE", (PFN_vkVoidFunction)fake_vkGetRefreshCycleDurationGOOGLE },
    { "vkGetSwapchainImagesKHR", (PFN_vkVoidFunction)fake_vkGetSwapchainImagesKHR },
    { "vkQueuePresentKHR", (PFN_vkVoidFunction)fake_vkQueuePresentKHR },
    { "vkQueueSubmit", (PFN_vkVoidFunction)fake_swapchain_vkQueueSubmit },
    { "vkResetFences", (PFN_vkVoidFunction)fake_swapchain_vkResetFences },
    { "vkWaitForFences", (PFN_vkVoidFunction)fake_vkWaitForFences },
    { "vkWaitForPresent2KHR", (PFN_vkVoidFunction)fake_vkWaitForPresent2KHR },
    { "vkWaitForPresentKHR", (PFN_vkVoidFunction)fake_vkWaitForPresentKHR }
};

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_swapchain_vkGetDeviceProcAddr(VkDevice device, const char *name)
{
    size_t i;
    for (i = 0; i < SDL_arraysize(fake_swapchain_functions); ++i) {
        if (SDL_strcmp(fake_swapchain_functions[i].name, name) == 0) {
            return fake_swapchain_functions[i].function;
        }
    }
    return fake_vkGetDeviceProcAddr(device, name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_swapchain_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (SDL_strcmp(name, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)fake_swapchain_vkGetDeviceProcAddr;
    }
    return fake_swapchain_vkGetDeviceProcAddr(VK_NULL_HANDLE, name);
}

static bool FakeWindow_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    FakeVideo_LoadLibrary(_this, path);
    _this->vulkan_config.vkGetInstanceProcAddr = (void *)fake_swapchain_vkGetInstanceProcAddr;
    return true;
}

static void FakeSwapchain_Init(void)
{
    SDL_VideoDevice *video;

    FakeVulkan_Init();
    video = SDL_GetVideoDevice();
    video->Vulkan_LoadLibrary = FakeWindow_LoadLibrary;
    video->Vulkan_CreateSurface = FakeWindow_CreateSurface;
}

#endif /* fake_swapchain_h_ */
