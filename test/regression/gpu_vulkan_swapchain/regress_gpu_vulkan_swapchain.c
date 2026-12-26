/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Windows, swapchains and the submission of command buffers in the Vulkan GPU driver */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_swapchain.h"
#include "../checkedmemory.h"
#include "../../testautomation_memory.h"

typedef enum FrameResult
{
    FRAME_FAILED,  /* no swapchain texture because of an error */
    FRAME_SKIPPED, /* no swapchain texture, but that isn't an error */
    FRAME_PRESENTED
} FrameResult;

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    FakeSwapchain_Init();
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    return device;
}

static SDL_Window *CreateClaimedWindow(SDL_GPUDevice *device)
{
    SDL_Window *window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
    return window;
}

static void ClearTexture(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture)
{
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;

    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    render_pass = SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL);
    REQUIRE(render_pass != NULL);
    SDL_EndGPURenderPass(render_pass);
}

/* Clears a window */
static FrameResult PresentFrame(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    const int num_presents = fake_queue.num_presents;
    SDL_GPUTexture *texture = NULL;
    bool acquired;

    REQUIRE(command_buffer != NULL);
    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, &texture, NULL, NULL);
    if (texture) {
        ClearTexture(command_buffer, texture);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK_INT(fake_queue.num_presents - num_presents, texture ? 1 : 0);
    if (!acquired) {
        CHECK(texture == NULL);
        return FRAME_FAILED;
    }
    return texture ? FRAME_PRESENTED : FRAME_SKIPPED;
}

static struct
{
    SDL_ThreadID window_thread;
    SDL_Semaphore *cleanup_can_start;
    SDL_Semaphore *cleanup_has_started;
    SDL_Semaphore *finished;
    SDL_GPUDevice *device;
    SDL_GPUTexture *textures[2];
    int num_cleanups;
    int num_recreations;
} threads;

/* Lets the cleanup start when one of two swapchain images is gone, and then lets the window thread go on
   when one of two textures is gone */
static void InterleaveThreads(void)
{
    if (SDL_GetCurrentThreadID() == threads.window_thread) {
        if (threads.num_recreations++ == 0) {
            SDL_SignalSemaphore(threads.cleanup_can_start);
            SDL_WaitSemaphore(threads.cleanup_has_started);
        }
    } else {
        if (threads.num_cleanups++ == 0) {
            SDL_SignalSemaphore(threads.cleanup_has_started);
            SDL_Delay(200);
        }
    }
}

static int SDLCALL CleanupThread(void *data)
{
    SDL_WaitSemaphore(threads.cleanup_can_start);
    SDL_ReleaseGPUTexture(threads.device, threads.textures[0]);
    SDL_ReleaseGPUTexture(threads.device, threads.textures[1]);
    CHECK(SDL_WaitForGPUIdle(threads.device));
    return 0;
}

static int SDLCALL WatchdogThread(void *data)
{
    const bool threads_finished = SDL_WaitSemaphoreTimeout(threads.finished, 10000);
    REQUIRE(threads_finished);
    return 0;
}

/* A window can get a new swapchain while another thread waits for its command buffers */
static void recreation_during_cleanup(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUTextureCreateInfo info;
    SDL_Thread *cleanup, *watchdog;
    int i;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    for (i = 0; i < SDL_arraysize(threads.textures); ++i) {
        threads.textures[i] = SDL_CreateGPUTexture(device, &info);
        REQUIRE(threads.textures[i] != NULL);
    }

    /* Every image of the swapchain gets a framebuffer */
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_FRAMEBUFFER), 2);

    threads.device = device;
    threads.window_thread = SDL_GetCurrentThreadID();
    threads.cleanup_can_start = SDL_CreateSemaphore(0);
    threads.cleanup_has_started = SDL_CreateSemaphore(0);
    threads.finished = SDL_CreateSemaphore(0);
    cleanup = SDL_CreateThread(CleanupThread, "cleanup", NULL);
    watchdog = SDL_CreateThread(WatchdogThread, "watchdog", NULL);
    REQUIRE(cleanup != NULL && watchdog != NULL);

    fake_queue.after_view_is_destroyed = InterleaveThreads;
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
    SDL_WaitThread(cleanup, NULL);
    fake_queue.after_view_is_destroyed = NULL;
    SDL_SignalSemaphore(threads.finished);
    SDL_WaitThread(watchdog, NULL);
    CHECK_INT(threads.num_recreations, 2);
    CHECK_INT(threads.num_cleanups, 2);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);

    SDL_DestroySemaphore(threads.cleanup_can_start);
    SDL_DestroySemaphore(threads.cleanup_has_started);
    SDL_DestroySemaphore(threads.finished);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static SDL_GPUFence *SubmitEmptyCommandBuffer(SDL_GPUDevice *device)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUFence *fence;

    REQUIRE(command_buffer != NULL);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command_buffer);
    REQUIRE(fence != NULL);
    return fence;
}

/* An application can release a fence that it doesn't need anymore before the command buffer is done */
static void released_fence_in_use(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUFence *fences[3], *fence;
    int i, num_fences;

    fake_queue.busy = true;
    SDL_ReleaseGPUFence(device, SubmitEmptyCommandBuffer(device));
    fences[0] = SubmitEmptyCommandBuffer(device);
    CHECK_INT(fake_queue.num_submissions, 2);
    CHECK(!SDL_QueryGPUFence(device, fences[0]));
    FakeFinishSubmission();
    CHECK(!SDL_QueryGPUFence(device, fences[0]));
    CHECK(SDL_WaitForGPUFences(device, true, fences, 1));
    CHECK_INT(fake_queue.num_submissions, 0);
    CHECK(SDL_QueryGPUFence(device, fences[0]));
    SDL_ReleaseGPUFence(device, fences[0]);
    num_fences = FakeCountObjects(VK_OBJECT_TYPE_FENCE);

    /* The fences are used again, no matter whether the application or the queue needs them longer */
    for (i = 0; i < 4; ++i) {
        fences[0] = SubmitEmptyCommandBuffer(device);
        if (i % 2) {
            SDL_ReleaseGPUFence(device, fences[0]);
        }
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(fake_queue.num_submissions, 0);
        if (!(i % 2)) {
            CHECK(SDL_QueryGPUFence(device, fences[0]));
            SDL_ReleaseGPUFence(device, fences[0]);
        }
    }
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_FENCE), num_fences);

    /* A command buffer that is canceled has no fence to give back */
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
    for (i = 0; i < SDL_arraysize(fences); ++i) {
        fences[i] = SubmitEmptyCommandBuffer(device);
    }
    CHECK(fences[0] != fences[1] && fences[0] != fences[2] && fences[1] != fences[2]);
    CHECK(SDL_WaitForGPUFences(device, true, fences, SDL_arraysize(fences)));

    /* The queue is done with these fences, but the application isn't */
    fence = SubmitEmptyCommandBuffer(device);
    for (i = 0; i < SDL_arraysize(fences); ++i) {
        CHECK(fence != fences[i]);
        CHECK(SDL_QueryGPUFence(device, fences[i]));
        SDL_ReleaseGPUFence(device, fences[i]);
    }
    CHECK(!SDL_QueryGPUFence(device, fence));
    SDL_ReleaseGPUFence(device, fence);

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A window that has no size gets a new swapchain when it has one again */
static void minimized_window(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);

    fake_queue.minimized = true;
    fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
    CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
    CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
    fake_queue.minimized = false;
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(fake.num_errors, 0);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Everything that creates a new swapchain can fail, and then the next frame tries it again */
static void failed_swapchain_recreation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    int cause;

    for (cause = 0; cause < 3; ++cause) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        fake.failing_function = "vkCreateSwapchainKHR";
        switch (cause) {
        case 0:
            fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
            CHECK_INT(PresentFrame(device, window), FRAME_FAILED);
            break;
        case 1:
            CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
            break;
        default:
            CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 3));
            break;
        }
        CHECK_INT(PresentFrame(device, window), FRAME_FAILED);
        fake.failing_function = NULL;
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK_INT(fake.num_errors, 0);
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static SDL_AtomicInt num_allocations; /* SDL_GetNumAllocations() is disabled in normal builds */

static void *SDLCALL TrackingMalloc(size_t size)
{
    void *memory = original_malloc(size);
    if (memory) {
        memset(memory, 0xCD, size);
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL TrackingCalloc(size_t count, size_t size)
{
    void *memory = original_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL TrackingRealloc(void *memory, size_t size)
{
    void *result = original_realloc(memory, size);
    if (result && !memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL TrackingFree(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    original_free(memory);
}

/* Counts the allocations, and makes sure that memory isn't zero by accident */
static void TrackAllocations(void)
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(TrackingMalloc, TrackingCalloc, TrackingRealloc, TrackingFree));
}

static void CheckNoWindowObjects(void)
{
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 0);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 0);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_IMAGE_VIEW), 0);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SEMAPHORE), 0);
}

/* Creating a swapchain takes many steps. Whichever one fails, nothing of it must be left. */
static void incomplete_swapchain(void)
{
    static const char *const functions[] = {
        "vkCreateSwapchainKHR",
        "vkGetSwapchainImagesKHR",
        "vkCreateImageView",
        "vkCreateSemaphore"
    };
    SDL_GPUDevice *device;
    SDL_Window *window;
    int function, calls, allocations, release;
    bool success;

    TrackAllocations();
    device = CreateDevice();
    window = CreateClaimedWindow(device);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC)); /* allocates the error message */
    CheckNoWindowObjects();
    CHECK(SDL_WaitForGPUIdle(device)); /* destroys the framebuffer */
    allocations = SDL_GetAtomicInt(&num_allocations);

    for (function = 0; function < SDL_arraysize(functions); ++function) {
        for (calls = 0, success = false; calls < 100 && !success; ++calls) {
            fake.failing_function = functions[function];
            fake.failing_after = calls;
            success = SDL_ClaimWindowForGPUDevice(device, window);
            fake.failing_function = NULL;
            if (success) {
                SDL_ReleaseWindowFromGPUDevice(device, window);
            }
            CheckNoWindowObjects();
            CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
        }
        CHECK(success && calls > 1);
        CHECK_INT(fake.num_errors, 0);
    }

    /* If the window had a swapchain before, it is still claimed */
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    for (release = 0; release < 2; ++release) {
        for (function = 0; function < SDL_arraysize(functions); ++function) {
            for (calls = 0, success = false; calls < 100 && !success; ++calls) {
                CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
                fake.failing_function = functions[function];
                fake.failing_after = calls;
                success = SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
                fake.failing_function = NULL;
                if (release) {
                    SDL_ReleaseWindowFromGPUDevice(device, window);
                    CheckNoWindowObjects();
                    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
                }
            }
            CHECK(success && calls > 1);
            CHECK_INT(fake.num_errors, 0);
        }
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* The name of a swapchain texture is freed with the swapchain */
static void swapchain_texture_names(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    int i, allocations[2];

    TrackAllocations();
    device = CreateDevice();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);

    /* Some of the memory for the first frame is used again for the second one */
    for (i = 0; i < SDL_arraysize(allocations); ++i) {
        SDL_GPUCommandBuffer *command_buffer;
        SDL_GPUTexture *texture = NULL;

        REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));
        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        REQUIRE(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, &texture, NULL, NULL));
        REQUIRE(texture != NULL);
        SDL_SetGPUTextureName(device, texture, "Swapchain texture");
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        SDL_ReleaseWindowFromGPUDevice(device, window);
        CheckNoWindowObjects();
        CHECK(SDL_WaitForGPUIdle(device));
        allocations[i] = SDL_GetAtomicInt(&num_allocations);
    }
    CHECK_INT(allocations[1], allocations[0]);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void out_of_memory_swapchain(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    int index, allocations = 0;
    bool success, failed = true;

    TrackAllocations();
    device = CreateDevice();
    window = CreateClaimedWindow(device);
    for (index = 0; index < 100 && failed; ++index) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        FailAllocation(index);
        success = SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
        failed = RestoreAllocations();
        CHECK(success == !failed);
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);

        /* A swapchain that nobody has used yet always takes the same memory. The first failure doesn't even reach the swapchain. */
        CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
        CHECK(SDL_WaitForGPUIdle(device));
        if (index == 0) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    }
    CHECK(!failed && index > 1);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A window whose surface is lost gets a new surface and a new swapchain. This happens to an Android
   application whenever it goes to the background. */
static void lost_surface(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    int i;

    fake_queue.busy = true;
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    for (i = 0; i < 6; ++i) {
        if (i < 2) {
            fake_queue.present_result = VK_ERROR_SURFACE_LOST_KHR;
            CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        } else {
            fake_queue.acquire_result = VK_ERROR_SURFACE_LOST_KHR;
            CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
        }
        if (i >= 4) {
            /* The window still has the surface that is lost */
            CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
        }
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 1);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 1);
        CHECK_INT(fake.num_errors, 0);
    }

    SDL_ReleaseWindowFromGPUDevice(device, window);
    CheckNoWindowObjects();
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* While an application is in the background, its window can't get a new surface */
static void window_without_surface(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    int i;

    for (i = 0; i < 2; ++i) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        fake_queue.acquire_result = VK_ERROR_SURFACE_LOST_KHR;
        CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
        fake.failing_function = "Vulkan_CreateSurface";
        CHECK_INT(PresentFrame(device, window), FRAME_FAILED);
        CHECK_INT(PresentFrame(device, window), FRAME_FAILED);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 0);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 0);

        CHECK(!SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_VSYNC));
        CHECK(!SDL_WindowSupportsGPUSwapchainComposition(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR));
        CHECK(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC));
        /* This is for the device, and the window uses it later */
        CHECK(SDL_SetGPUAllowedFramesInFlight(device, 1 + i));
        CHECK_INT(PresentFrame(device, window), FRAME_FAILED);
        CHECK_INT(fake.num_errors, 0);

        fake.failing_function = NULL;
        if (i == 0) {
            CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 1);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 1);
        }
    }

    SDL_ReleaseWindowFromGPUDevice(device, window);
    CheckNoWindowObjects();
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A window can be claimed more than once, but it doesn't outlive the device that way */
static void window_claimed_twice(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_Window *other_window = CreateClaimedWindow(device);

    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    SDL_ReleaseWindowFromGPUDevice(device, window);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(PresentFrame(device, other_window), FRAME_PRESENTED);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 2);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CHECK(SDL_ClaimWindowForGPUDevice(device, other_window));
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 2);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 2);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(PresentFrame(device, other_window), FRAME_PRESENTED);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_DestroyWindow(other_window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* There is no limit for the number of windows that a command buffer can present to */
static void present_to_many_windows(void)
{
    static const int counts[] = { 1, 16, 17, 40 };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    SDL_Window *windows[40];
    int i, j, frame;

    for (i = 0; i < SDL_arraysize(windows); ++i) {
        windows[i] = CreateClaimedWindow(device);
    }
    for (i = 0; i < SDL_arraysize(counts); ++i) {
        for (frame = 0; frame < 3; ++frame) {
            fake_queue.num_presents = 0;
            command_buffer = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(command_buffer != NULL);
            for (j = 0; j < counts[i]; ++j) {
                texture = NULL;
                CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, windows[j], &texture, NULL, NULL));
                CHECK(texture != NULL);
            }
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
            CHECK_INT(fake_queue.num_presents, counts[i]);
            CHECK_INT(fake.num_errors, 0);
        }
    }

    SDL_DestroyGPUDevice(device);
    for (i = 0; i < SDL_arraysize(windows); ++i) {
        SDL_DestroyWindow(windows[i]);
    }
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void out_of_memory_claim(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window, *other_window;
    int index;
    bool claimed, failed = true;

    for (index = 0; index < 100 && failed; ++index) {
        if (index > 0) {
            device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
            REQUIRE(device != NULL);
        }
        other_window = CreateClaimedWindow(device);
        window = SDL_CreateWindow("regression", 64, 64, 0);
        REQUIRE(window != NULL);

        FailAllocation(index);
        claimed = SDL_ClaimWindowForGPUDevice(device, window);
        failed = RestoreAllocations();
        CHECK(claimed || failed);
        if (!claimed) {
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 1);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 1);
            CHECK(SDL_ClaimWindowForGPUDevice(device, window));
        }
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK_INT(PresentFrame(device, other_window), FRAME_PRESENTED);

        SDL_DestroyGPUDevice(device);
        SDL_DestroyWindow(window);
        SDL_DestroyWindow(other_window);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);
    }
    CHECK(!failed && index > 1);
    SDL_Quit();
}

/* The first window is still presented if there is no memory for the second one */
static void out_of_memory_acquire(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *textures[2];
    SDL_Window *windows[2];
    int index;
    bool acquired, failed = true;

    for (index = 0; index < 100 && failed; ++index) {
        if (index > 0) {
            device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
            REQUIRE(device != NULL);
        }
        windows[0] = CreateClaimedWindow(device);
        windows[1] = CreateClaimedWindow(device);
        SDL_zeroa(textures);
        fake_queue.num_presents = 0;

        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, windows[0], &textures[0], NULL, NULL));
        CHECK(textures[0] != NULL);
        FailAllocation(index);
        acquired = SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, windows[1], &textures[1], NULL, NULL);
        failed = RestoreAllocations();
        CHECK(acquired == !failed);
        CHECK((textures[1] != NULL) == acquired);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        CHECK_INT(fake_queue.num_presents, acquired ? 2 : 1);

        CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
        CHECK_INT(PresentFrame(device, windows[1]), FRAME_PRESENTED);

        SDL_DestroyGPUDevice(device);
        SDL_DestroyWindow(windows[0]);
        SDL_DestroyWindow(windows[1]);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);
    }
    CHECK(!failed && index > 1);
    SDL_Quit();
}

/* It can be any function that reports the lost surface while the window gets a new swapchain */
static void surface_lost_during_recreation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    FrameResult result;
    int calls, frame;
    bool success = false;

    for (calls = 1; calls < 100 && !success; ++calls) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        fake_queue.surface_calls = calls;
        success = SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
        CHECK(success || fake_queue.surface_calls == 1);
        if (success) {
            CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
        }
        for (frame = 0, result = FRAME_SKIPPED; frame < 3 && result != FRAME_PRESENTED; ++frame) {
            result = PresentFrame(device, window);
            CHECK(result != FRAME_FAILED);
        }
        CHECK_INT(result, FRAME_PRESENTED);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 1);
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 1);
        CHECK_INT(fake.num_errors, 0);
    }
    CHECK(success && calls > 2);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Frames that can't be submitted or presented are lost, but the next ones are presented again */
static void failed_submission(void)
{
    static const char *const functions[] = { "vkEndCommandBuffer", "vkResetFences", "vkQueueSubmit", "vkQueuePresentKHR" };
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *windows[2];
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    int i, j, frame, num_presents, num_command_buffers;

    windows[0] = CreateClaimedWindow(device);
    windows[1] = CreateClaimedWindow(device);
    for (i = 0; i < SDL_arraysize(functions); ++i) {
        printf("%s\n", functions[i]);
        CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
        CHECK_INT(PresentFrame(device, windows[1]), FRAME_PRESENTED);
        CHECK(SDL_WaitForGPUIdle(device));
        num_command_buffers = FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER);
        num_presents = fake_queue.num_presents;

        for (frame = 0; frame < 4; ++frame) {
            command_buffer = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(command_buffer != NULL);
            for (j = 0; j < SDL_arraysize(windows); ++j) {
                texture = NULL;
                CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, windows[j], &texture, NULL, NULL));
                CHECK(texture != NULL);
            }
            fake.failing_function = functions[i];
            CHECK(!SDL_SubmitGPUCommandBuffer(command_buffer));
            fake.failing_function = NULL;
        }
        CHECK_INT(fake_queue.num_presents, num_presents);

        CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
        CHECK_INT(PresentFrame(device, windows[1]), FRAME_PRESENTED);
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER), num_command_buffers);
        CHECK_INT(fake.num_errors, 0);
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(windows[0]);
    SDL_DestroyWindow(windows[1]);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Starts a frame that has to be submitted */
static SDL_GPUCommandBuffer *StartFrame(SDL_GPUDevice *device, SDL_Window *window, SDL_GPUTexture **texture)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);

    REQUIRE(command_buffer != NULL);
    *texture = NULL;
    CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, texture, NULL, NULL));
    REQUIRE(*texture != NULL);
    return command_buffer;
}

static bool SetVSync(SDL_GPUDevice *device, SDL_Window *window, bool enabled)
{
    return SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, enabled ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE);
}

/* What the driver knows about the swapchain that was created last */
static const FakeSwapchain *LastSwapchain(void)
{
    const FakeObject *object = FakeLast(VK_OBJECT_TYPE_SWAPCHAIN_KHR);
    REQUIRE(object != NULL);
    return (const FakeSwapchain *)object->memory;
}

/* The swapchain of a window can't be replaced while a command buffer that wasn't submitted yet uses one of its textures */
static void change_swapchain_with_unfinished_frame(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *other_window = CreateClaimedWindow(device);
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    const FakeSwapchain *swapchain;
    int i;

    for (i = 0; i < 3; ++i) {
        swapchain = LastSwapchain();
        CHECK_INT(swapchain->present_mode, VK_PRESENT_MODE_FIFO_KHR);

        /* The application notices that a setting has changed at the start of the frame or at its end */
        command_buffer = StartFrame(device, window, &texture);
        if (i == 1) {
            ClearTexture(command_buffer, texture);
        }
        SDL_ClearError();
        CHECK(!SetVSync(device, window, false));
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 3));
        CHECK(*SDL_GetError() != '\0');
        CHECK(SetVSync(device, window, true)); /* This changes nothing */
        CHECK(LastSwapchain() == swapchain);
        if (i != 1) {
            ClearTexture(command_buffer, texture);
        }

        /* Other windows don't have to wait */
        CHECK(SetVSync(device, other_window, false));
        CHECK(SetVSync(device, other_window, true));
        CHECK_INT(PresentFrame(device, other_window), FRAME_PRESENTED);

        fake_queue.num_presents = 0;
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        CHECK_INT(fake_queue.num_presents, 1);
        CHECK_INT(fake.num_errors, 0);

        /* After the frame, everything can change */
        CHECK(SetVSync(device, window, false));
        CHECK_INT(LastSwapchain()->present_mode, VK_PRESENT_MODE_IMMEDIATE_KHR);
        CHECK_INT(LastSwapchain()->num_images, 2);
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK(SDL_SetGPUAllowedFramesInFlight(device, 3));
        CHECK_INT(LastSwapchain()->present_mode, VK_PRESENT_MODE_IMMEDIATE_KHR);
        CHECK_INT(LastSwapchain()->num_images, 3);
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
        CHECK(SDL_SetGPUAllowedFramesInFlight(device, 2));
        CHECK(SetVSync(device, window, true));
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 2);
        CHECK_INT(fake.num_errors, 0);
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_DestroyWindow(other_window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* No texture of the window is in use, but during another frame there is one */
static void CheckUnusedWindow(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    int i;

    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 2));
    CHECK(SetVSync(device, window, false));
    CHECK(SetVSync(device, window, true));
    CHECK_INT(LastSwapchain()->present_mode, VK_PRESENT_MODE_FIFO_KHR);
    for (i = 0; i < 2; ++i) {
        command_buffer = StartFrame(device, window, &texture);
        CHECK(!SetVSync(device, window, false));
        CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 2));
        ClearTexture(command_buffer, texture);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    }
    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 2));
    CHECK(SetVSync(device, window, false));
    CHECK(SetVSync(device, window, true));
    CHECK_INT(fake.num_errors, 0);
}

/* However a frame ends, the swapchain can be replaced again */
static void change_swapchain_after_frame(void)
{
    static const char *const functions[] = { "vkEndCommandBuffer", "vkResetFences", "vkQueueSubmit", "vkQueuePresentKHR" };
    static const VkResult results[] = { VK_SUBOPTIMAL_KHR, VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_SURFACE_LOST_KHR };
    SDL_GPUDevice *device;
    SDL_Window *windows[2];
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    SDL_GPUFence *fence;
    int i, j, calls;

    FakeSwapchain_Init();
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan"); /* The debug mode doesn't let the driver cancel a frame */
    REQUIRE(device != NULL);
    windows[0] = CreateClaimedWindow(device);
    windows[1] = CreateClaimedWindow(device);

    printf("submitted frames\n");
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
    CheckUnusedWindow(device, windows[0]);
    fake_queue.busy = true;
    command_buffer = StartFrame(device, windows[0], &texture);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command_buffer);
    REQUIRE(fence != NULL);
    CheckUnusedWindow(device, windows[0]);
    SDL_ReleaseGPUFence(device, fence);
    fake_queue.busy = false;

    printf("failed submissions\n");
    for (i = 0; i < SDL_arraysize(functions); ++i) {
        for (calls = 0; calls < 2; ++calls) {
            CHECK(SDL_WaitForGPUIdle(device));
            command_buffer = StartFrame(device, windows[0], &texture);
            for (j = 1; j < SDL_arraysize(windows); ++j) {
                CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, windows[j], &texture, NULL, NULL));
                CHECK(texture != NULL);
            }
            fake.failing_function = functions[i];
            fake.failing_after = calls;
            /* Only the images are presented one after the other */
            CHECK_INT(SDL_SubmitGPUCommandBuffer(command_buffer), calls > 0 && i < 3);
            fake.failing_function = NULL;
            CheckUnusedWindow(device, windows[0]);
            CheckUnusedWindow(device, windows[1]);
        }
    }

    printf("windows that changed before the frame was presented\n");
    for (i = 0; i < SDL_arraysize(results); ++i) {
        fake_queue.present_result = results[i];
        CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
        CheckUnusedWindow(device, windows[0]);
    }

    printf("frames without a texture\n");
    fake.failing_function = "vkCreateSwapchainKHR";
    fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_FAILED);
    fake.failing_function = NULL;
    CheckUnusedWindow(device, windows[0]);
    fake_queue.acquire_result = VK_ERROR_SURFACE_LOST_KHR;
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_SKIPPED);
    CheckUnusedWindow(device, windows[0]);

    printf("minimized window\n");
    fake_queue.minimized = true;
    fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_SKIPPED);
    CHECK(SetVSync(device, windows[0], false));
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_SKIPPED);
    fake_queue.minimized = false;
    CheckUnusedWindow(device, windows[0]);

    printf("hidden window\n");
    CHECK(SDL_HideWindow(windows[0]));
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_SKIPPED);
    CHECK(SetVSync(device, windows[0], false));
    CHECK(SDL_ShowWindow(windows[0]));
    CheckUnusedWindow(device, windows[0]);

    printf("released window\n");
    CHECK_INT(PresentFrame(device, windows[0]), FRAME_PRESENTED);
    SDL_ReleaseWindowFromGPUDevice(device, windows[0]);
    CHECK(SetVSync(device, windows[1], false));
    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 1));
    CHECK(SDL_ClaimWindowForGPUDevice(device, windows[0]));
    CheckUnusedWindow(device, windows[0]);

    /* This isn't allowed, but then the window should still be usable */
    printf("canceled frame\n");
    for (i = 0; i < 4; ++i) {
        command_buffer = StartFrame(device, windows[0], &texture);
        CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
        if (i % 2) {
            CheckUnusedWindow(device, windows[0]);
        }
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(windows[0]);
    SDL_DestroyWindow(windows[1]);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* If the device is lost, that is the error, and the window can be used with another device */
static void change_swapchain_after_lost_device(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;

    command_buffer = StartFrame(device, window, &texture);
    CHECK(!SetVSync(device, window, false));
    fake_queue.device_lost = true;
    CHECK(!SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ClearError();
    CHECK(!SetVSync(device, window, false));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);
    SDL_ClearError();
    CHECK(!SDL_SetGPUAllowedFramesInFlight(device, 1));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);

    fake_queue.device_lost = false;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    CheckUnusedWindow(device, window);

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* If the window needs another swapchain, it has to wait for the frame that uses the old one */
static void acquire_with_unfinished_frame(void)
{
    /* The window was resized, or the driver says that its swapchain or its surface can't be used anymore */
    static const VkResult results[] = { VK_SUCCESS, VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_SURFACE_LOST_KHR };
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUCommandBuffer *command_buffer, *other_command_buffer;
    SDL_GPUTexture *texture, *other_texture;
    Uint32 width, height;
    int i, j, attempt, size = 64;
    bool acquired;

    for (i = 0; i < SDL_arraysize(results); ++i) {
        for (j = 0; j < 4; ++j) {
            command_buffer = StartFrame(device, window, &texture);
            if (results[i] == VK_SUCCESS) {
                size += 10;
                CHECK(SDL_SetWindowSize(window, size, size + 1));
            }
            fake_queue.acquire_result = results[i];
            fake_queue.num_new_swapchains = 0;
            fake_queue.num_new_surfaces = 0;
            fake_queue.num_presents = 0;

            other_command_buffer = (j & 1) ? SDL_AcquireGPUCommandBuffer(device) : command_buffer;
            REQUIRE(other_command_buffer != NULL);
            for (attempt = 0; attempt < 3; ++attempt) {
                other_texture = texture;
                SDL_ClearError();
                if (j & 2) {
                    acquired = SDL_AcquireGPUSwapchainTexture(other_command_buffer, window, &other_texture, NULL, NULL);
                } else {
                    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(other_command_buffer, window, &other_texture, NULL, NULL);
                }
                CHECK(!acquired);
                CHECK(*SDL_GetError() != '\0');
                CHECK(other_texture == NULL);
            }
            CHECK_INT(fake_queue.num_new_swapchains, 0);
            CHECK_INT(fake_queue.num_new_surfaces, 0);

            ClearTexture(command_buffer, texture);
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
            CHECK_INT(fake_queue.num_presents, 1);
            if (other_command_buffer != command_buffer) {
                CHECK(SDL_SubmitGPUCommandBuffer(other_command_buffer));
            }
            CHECK_INT(fake_queue.num_presents, 1);
            CHECK_INT(fake.num_errors, 0);

            /* The next frame gets what the window needs. When the surface gets lost, there is no texture, but that isn't an error. */
            if (results[i] == VK_ERROR_SURFACE_LOST_KHR) {
                CHECK_INT(PresentFrame(device, window), FRAME_SKIPPED);
            }
            command_buffer = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(command_buffer != NULL);
            texture = NULL;
            CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, &texture, &width, &height));
            REQUIRE(texture != NULL);
            CHECK_INT(width, size);
            CHECK_INT(height, (size == 64) ? 64 : size + 1);
            CHECK_INT(fake_queue.num_new_swapchains, 1);
            CHECK_INT(fake_queue.num_new_surfaces, results[i] == VK_ERROR_SURFACE_LOST_KHR);
            ClearTexture(command_buffer, texture);
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
            CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
            CHECK_INT(fake_queue.num_new_swapchains, 1);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SURFACE_KHR), 1);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR), 1);
            CHECK_INT(fake.num_errors, 0);
        }
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A window has only one texture at a time, and it has to be submitted before the next one can be acquired */
static void acquire_second_texture(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_Window *other_window = CreateClaimedWindow(device);
    SDL_GPUCommandBuffer *command_buffer, *second_command_buffer;
    SDL_GPUTexture *texture, *second_texture;
    Uint32 width, height;
    bool acquired;
    int frames_in_flight, i, attempt;

    for (frames_in_flight = 1; frames_in_flight <= 3; ++frames_in_flight) {
        CHECK(SDL_SetGPUAllowedFramesInFlight(device, frames_in_flight));
        for (i = 0; i < 8; ++i) {
            fake_queue.busy = (i >= 4);
            fake_queue.num_presents = 0;
            command_buffer = StartFrame(device, window, &texture);
            second_command_buffer = (i & 1) ? SDL_AcquireGPUCommandBuffer(device) : command_buffer;
            REQUIRE(second_command_buffer != NULL);
            for (attempt = 0; attempt < 2; ++attempt) {
                second_texture = texture;
                width = height = 1;
                SDL_ClearError();
                if (i & 2) {
                    acquired = SDL_AcquireGPUSwapchainTexture(second_command_buffer, window, &second_texture, &width, &height);
                } else {
                    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(second_command_buffer, window, &second_texture, &width, &height);
                }
                CHECK(!acquired);
                CHECK(*SDL_GetError() != '\0');
                CHECK(second_texture == NULL);
                CHECK_INT(width, 0);
                CHECK_INT(height, 0);
            }

            /* Other windows don't have to wait */
            CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(second_command_buffer, other_window, &second_texture, NULL, NULL));
            REQUIRE(second_texture != NULL);
            ClearTexture(second_command_buffer, second_texture);
            ClearTexture(command_buffer, texture);
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

            /* The command buffer that had to wait can go on now */
            if (second_command_buffer != command_buffer) {
                CHECK_INT(fake_queue.num_presents, 1);
                CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(second_command_buffer, window, &second_texture, NULL, NULL));
                REQUIRE(second_texture != NULL);
                ClearTexture(second_command_buffer, second_texture);
                CHECK(SDL_SubmitGPUCommandBuffer(second_command_buffer));
                CHECK_INT(fake_queue.num_presents, 3);
            } else {
                CHECK_INT(fake_queue.num_presents, 2);
            }

            /* The driver would say here that a submission waits for a semaphore that nothing signals */
            CHECK_INT(fake.num_errors, 0);
        }
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    }

    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_DestroyWindow(other_window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* If the device is lost, nothing is in use anymore, but everything still has to be destroyed */
static void destroy_lost_device(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUTextureCreateInfo info;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTexture *texture;
    SDL_GPUFence *fence;
    int i, frame, num_blocks;

    InstallCheckedMemory();
    FakeSwapchain_Init();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;

    /* The first device isn't lost */
    for (i = 0; i <= 4; ++i) {
        SDL_ClearError();
        num_blocks = checked_memory.num_used;
        fake_queue.device_lost = false;
        fake_queue.busy = (i & 1) != 0;
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
        REQUIRE(device != NULL);
        REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));

        for (frame = 0; frame < 3; ++frame) {
            command_buffer = StartFrame(device, window, &texture);
            ClearTexture(command_buffer, texture);
            texture = SDL_CreateGPUTexture(device, &info);
            REQUIRE(texture != NULL);
            ClearTexture(command_buffer, texture);
            SDL_ReleaseGPUTexture(device, texture);
            fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command_buffer);
            REQUIRE(fence != NULL);
            if (frame == 2) {
                fake_queue.device_lost = (i > 0);
            }
            SDL_ReleaseGPUFence(device, fence);
        }

        if (i > 2) {
            /* The application notices it */
            CHECK(!SDL_WaitForGPUIdle(device));
            CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);
            command_buffer = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(command_buffer != NULL);
            CHECK(!SDL_SubmitGPUCommandBuffer(command_buffer));
            CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);
            CHECK(!SDL_WaitForGPUIdle(device));
        }

        SDL_DestroyGPUDevice(device);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);
        if (i > 0) {
            CHECK_INT(checked_memory.num_used, num_blocks);
        }
    }

    CHECK_INT(checked_memory.num_double_frees, 0);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* The same if the driver also has no memory to remember the last command buffer */
static void destroy_lost_device_out_of_memory(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *command_buffer;
    int i, index, num_blocks = 0;
    bool failed = true;

    InstallCheckedMemory();
    FakeSwapchain_Init();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);

    for (index = 0; index < 100 && failed; ++index) {
        SDL_ClearError();
        num_blocks = checked_memory.num_used;
        fake_queue.device_lost = false;
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
        REQUIRE(device != NULL);
        REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));

        /* Keep submitted command buffers in flight so the 17th submit grows submittedCommandBuffers */
        fake_queue.busy = true;
        for (i = 0; i < 16; ++i) {
            command_buffer = SDL_AcquireGPUCommandBuffer(device);
            REQUIRE(command_buffer != NULL);
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        }
        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        fake_queue.lost_after_submit = true;
        FailAllocation(index);
        SDL_SubmitGPUCommandBuffer(command_buffer);
        failed = RestoreAllocations();
        fake_queue.lost_after_submit = false;
        fake_queue.busy = false;

        SDL_DestroyGPUDevice(device);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);
        if (index > 0) {
            CHECK_INT(checked_memory.num_used, num_blocks);
        }
    }
    CHECK(!failed && index > 3);

    CHECK_INT(checked_memory.num_double_frees, 0);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Cancels a command buffer that uses a texture */
static bool CancelCommandBuffer(SDL_GPUDevice *device, const char *failing_function)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;
    SDL_GPUCommandBuffer *command_buffer;
    bool result;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    ClearTexture(command_buffer, texture);
    SDL_ReleaseGPUTexture(device, texture);

    fake.failing_function = failing_function;
    result = SDL_CancelGPUCommandBuffer(command_buffer);
    fake.failing_function = NULL;
    return result;
}

/* If Vulkan can't reset or begin a command buffer, nothing of it stays in use, and it can be acquired again later */
static void failed_reset(void)
{
    static const struct
    {
        const char *function;
        bool cancel;
    } tests[] = {
        { "vkResetCommandBuffer", false },
        { "vkBeginCommandBuffer", false },
        { "vkResetCommandBuffer", true }
    };
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *command_buffer;
    int num_command_buffers, num_blocks = 0;
    int i, j;

    TrackAllocations();
    device = CreateDevice();
    CHECK(CancelCommandBuffer(device, NULL));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_IMAGE), 0);
    num_command_buffers = FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER);

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        printf("%s in %s\n", tests[i].function, tests[i].cancel ? "SDL_CancelGPUCommandBuffer" : "SDL_AcquireGPUCommandBuffer");
        for (j = 0; j < 5; ++j) {
            SDL_ClearError();
            if (tests[i].cancel) {
                CHECK(!CancelCommandBuffer(device, tests[i].function));
            } else {
                fake.failing_function = tests[i].function;
                CHECK(SDL_AcquireGPUCommandBuffer(device) == NULL);
                fake.failing_function = NULL;
            }
            CHECK(SDL_strstr(SDL_GetError(), tests[i].function) != NULL);

            CHECK(SDL_WaitForGPUIdle(device));
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_IMAGE), 0);
            CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER), num_command_buffers);
            if (j == 1) {
                num_blocks = SDL_GetAtomicInt(&num_allocations);
            }
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), num_blocks);

        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        CHECK(CancelCommandBuffer(device, NULL));
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER), num_command_buffers);
    }

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Non-swapchain submits while a window is claimed must still reclaim finished command buffers,
 * cycled buffers, and pending destroys so offscreen rendering does not leak resources. */
static void non_swapchain_submit_cleanup(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUBufferCreateInfo buf_info;
    SDL_GPUTransferBufferCreateInfo tbuf_info;
    SDL_GPUTextureCreateInfo tex_info;
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *transfer_buffer;
    int baseline_cmdbufs = 0;
    int baseline_fences = 0;
    int baseline_buffers = 0;
    int baseline_images = 0;
    int i;

    FakeSwapchain_Init();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    REQUIRE(SDL_ClaimWindowForGPUDevice(device, window));

    SDL_zero(buf_info);
    buf_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buf_info.size = 256;
    buffer = SDL_CreateGPUBuffer(device, &buf_info);
    REQUIRE(buffer != NULL);

    SDL_zero(tbuf_info);
    tbuf_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbuf_info.size = 256;
    transfer_buffer = SDL_CreateGPUTransferBuffer(device, &tbuf_info);
    REQUIRE(transfer_buffer != NULL);

    SDL_zero(tex_info);
    tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    tex_info.width = 16;
    tex_info.height = 16;
    tex_info.layer_count_or_depth = 1;
    tex_info.num_levels = 1;

    for (i = 0; i < 32; ++i) {
        SDL_GPUCommandBuffer *cmd;
        SDL_GPUCopyPass *copy_pass;
        SDL_GPUTexture *temp_texture;
        SDL_GPUTransferBufferLocation src;
        SDL_GPUBufferRegion dst;
        void *mapped;

        mapped = SDL_MapGPUTransferBuffer(device, transfer_buffer, true);
        REQUIRE(mapped != NULL);
        SDL_memset(mapped, i, 256);
        SDL_UnmapGPUTransferBuffer(device, transfer_buffer);

        temp_texture = SDL_CreateGPUTexture(device, &tex_info);
        REQUIRE(temp_texture != NULL);

        cmd = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd != NULL);

        copy_pass = SDL_BeginGPUCopyPass(cmd);
        REQUIRE(copy_pass != NULL);
        SDL_zero(src);
        src.transfer_buffer = transfer_buffer;
        SDL_zero(dst);
        dst.buffer = buffer;
        dst.size = 256;
        SDL_UploadToGPUBuffer(copy_pass, &src, &dst, true);
        SDL_EndGPUCopyPass(copy_pass);

        ClearTexture(cmd, temp_texture);
        SDL_ReleaseGPUTexture(device, temp_texture);

        CHECK(SDL_SubmitGPUCommandBuffer(cmd));

        if (i == 2) {
            baseline_cmdbufs = FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER);
            baseline_fences = FakeCountObjects(VK_OBJECT_TYPE_FENCE);
            baseline_buffers = FakeCountObjects(VK_OBJECT_TYPE_BUFFER);
            baseline_images = FakeCountObjects(VK_OBJECT_TYPE_IMAGE);
        }
    }

    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER), baseline_cmdbufs);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_FENCE), baseline_fences);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_BUFFER), baseline_buffers);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_IMAGE), baseline_images);

    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Bounded waits on fences and swapchain acquisition return cleanly on timeout without recreating the swapchain */
static void wait_timeout_fence_and_swapchain(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_Window *window = CreateClaimedWindow(device);
    SDL_GPUFence *fences[2];
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *texture = NULL;
    Uint32 w = 0, h = 0;
    int swapchains_before;

    /* 1. Fence wait timeout: pending submissions return false with cleared error */
    fake_queue.busy = true;
    fences[0] = SubmitEmptyCommandBuffer(device);
    fences[1] = SubmitEmptyCommandBuffer(device);
    CHECK_INT(fake_queue.num_submissions, 2);

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 0));
    CHECK(*SDL_GetError() == '\0');
    CHECK(fake_queue.last_wait_timeout == 0);
    CHECK_INT(fake_queue.num_submissions, 2);

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, false, fences, 2, 10));
    CHECK(*SDL_GetError() == '\0');
    CHECK(fake_queue.last_wait_timeout == SDL_MS_TO_NS(10ULL));

    /* Finish only the first submission: wait_all=true still times out, wait_all=false succeeds */
    FakeFinishSubmission();
    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, fences, 2, 5));
    CHECK(*SDL_GetError() == '\0');
    CHECK(SDL_WaitForGPUFencesTimeout(device, false, fences, 2, 0));
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, &fences[0], 1, 0));

    /* Infinite timeout (-1) drains the remaining submission */
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, fences, 2, -1));
    CHECK(fake_queue.last_wait_timeout == UINT64_MAX);
    CHECK_INT(fake_queue.num_submissions, 0);
    SDL_ReleaseGPUFence(device, fences[0]);
    SDL_ReleaseGPUFence(device, fences[1]);

    /* 2. Swapchain wait timeout with 1 allowed frame in flight */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 1));
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(fake_queue.num_submissions, 1);

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));
    CHECK(*SDL_GetError() == '\0');

    SDL_SetError("stale");
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 15));
    CHECK(*SDL_GetError() == '\0');

    /* WaitAndAcquire with positive timeout while in-flight fence is busy returns true with NULL texture */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &texture, &w, &h, 15));
    CHECK(texture == NULL);
    CHECK_INT(w, 0);
    CHECK_INT(h, 0);
    CHECK(SDL_CancelGPUCommandBuffer(cmd));

    /* Drain the in-flight frame, then verify WaitForGPUSwapchainTimeout succeeds immediately */
    FakeFinishSubmission();
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 0));

    /* 3. vkAcquireNextImageKHR returning VK_TIMEOUT yields NULL texture without recreating swapchain */
    swapchains_before = fake_queue.num_new_swapchains;
    fake_queue.acquire_result = VK_TIMEOUT;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &texture, &w, &h, 25));
    CHECK(texture == NULL);
    CHECK_INT(fake_queue.num_new_swapchains, swapchains_before);
    CHECK(fake_queue.last_acquire_timeout > 0 && fake_queue.last_acquire_timeout <= SDL_MS_TO_NS(25ULL));
    CHECK(SDL_CancelGPUCommandBuffer(cmd));

    /* Next acquire succeeds cleanly */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_WaitAndAcquireGPUSwapchainTextureTimeout(cmd, window, &texture, &w, &h, 25));
    CHECK(texture != NULL);
    CHECK_INT(w, 64);
    CHECK_INT(h, 64);
    ClearTexture(cmd, texture);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, -1));

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* VK_KHR_present_wait paces WaitForGPUSwapchain and WaitAndAcquire to allowedFramesInFlight under VSYNC */
static void present_wait_paces_allowed_frames_in_flight(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *texture = NULL;

    FakeSwapchain_Init();
    fake.enable_present_wait = true;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    /* With allowedFramesInFlight = 1, every presented frame must be waited on before starting the next */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 1));
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 1);
    CHECK_INT(fake_queue.num_present_waits, 0);

    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 1);
    CHECK_INT((int)fake_queue.last_waited_present_id, 1);

    /* Acquire after WaitForGPUSwapchain must not double-wait on the same present ID */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_AcquireGPUSwapchainTexture(cmd, window, &texture, NULL, NULL));
    REQUIRE(texture != NULL);
    CHECK_INT(fake_queue.num_present_waits, 1);
    ClearTexture(cmd, texture);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT((int)fake_queue.last_present_id, 2);

    /* With allowedFramesInFlight = 2, frame 1 does not block; frame 2 waits for present ID 1 */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 2));
    fake_queue.num_present_waits = 0;
    fake_queue.last_waited_present_id = 0;
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 1);
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 0);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 2);
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 1);
    CHECK_INT((int)fake_queue.last_waited_present_id, 1);

    /* IMMEDIATE mode must not pace with vkWaitForPresentKHR */
    REQUIRE(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    fake_queue.num_present_waits = 0;
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 0);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN pins VK_KHR_present_wait latency to 1 even with allowedFramesInFlight=2,
 * and falls back cleanly when VK_KHR_present_wait is unsupported. */
static void low_latency_property_pins_present_wait_and_falls_back(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;

    /* Case 1: VK_KHR_present_wait available — paces after frame 0 even with allowedFramesInFlight = 2 */
    FakeSwapchain_Init();
    fake.enable_present_wait = true;
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 1);
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 1);
    CHECK_INT((int)fake_queue.last_waited_present_id, 1);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_DestroyProperties(props);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();

    /* Case 2: VK_KHR_present_wait NOT available — gracefully falls back with zero errors */
    FakeSwapchain_Init();
    fake.enable_present_wait = false;
    fake_queue.num_present_waits = 0;
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_present_waits, 0);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static SDL_Semaphore *g_async_present_entered = NULL;
static SDL_Semaphore *g_async_present_release = NULL;
static SDL_AtomicInt g_async_present_calls;
static SDL_ThreadID g_async_present_main_thread_id = 0;
static SDL_AtomicInt g_async_present_on_worker;

static void AsyncPresentBlockingHook(void)
{
    if (SDL_AddAtomicInt(&g_async_present_calls, 1) == 0) {
        const SDL_ThreadID tid = SDL_GetCurrentThreadID();
        SDL_SetAtomicInt(&g_async_present_on_worker, (tid != 0 && tid != g_async_present_main_thread_id) ? 1 : 0);
        SDL_SignalSemaphore(g_async_present_entered);
        SDL_WaitSemaphoreTimeout(g_async_present_release, 5000);
    }
}

/* SDL_PROP_GPU_DEVICE_CREATE_VULKAN_ASYNC_PRESENT_BOOLEAN offloads vkQueueSubmit/vkQueuePresentKHR
 * to a dedicated thread so a stalled driver present does not block the main thread, and propagates
 * VK_ERROR_OUT_OF_DATE_KHR cleanly to swapchain recreation. */
static void async_present_thread_unblocks_submit_and_propagates_out_of_date(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd0, *cmd1;
    SDL_GPUTexture *tex0 = NULL, *tex1 = NULL;
    SDL_GPUFence *fence1 = NULL;
    int prev_swapchains;

    FakeSwapchain_Init();
    fake_queue.num_presents = 0;
    fake_queue.num_new_swapchains = 0;
    g_async_present_entered = SDL_CreateSemaphore(0);
    g_async_present_release = SDL_CreateSemaphore(0);
    REQUIRE(g_async_present_entered != NULL);
    REQUIRE(g_async_present_release != NULL);
    SDL_SetAtomicInt(&g_async_present_calls, 0);
    g_async_present_main_thread_id = SDL_GetCurrentThreadID();
    SDL_SetAtomicInt(&g_async_present_on_worker, 0);
    fake_queue.present_hook = AsyncPresentBlockingHook;

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_ASYNC_PRESENT_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    /* Frame 0: submit returns immediately even while vkQueuePresentKHR blocks on the async thread */
    cmd0 = StartFrame(device, window, &tex0);
    ClearTexture(cmd0, tex0);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd0));
    CHECK(SDL_WaitSemaphoreTimeout(g_async_present_entered, 2000));
    CHECK_INT(SDL_GetAtomicInt(&g_async_present_on_worker), 1);

    /* Frame 1: acquire & submit while Frame 0's vkQueuePresentKHR is still blocked */
    cmd1 = StartFrame(device, window, &tex1);
    ClearTexture(cmd1, tex1);
    fence1 = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd1);
    REQUIRE(fence1 != NULL);
    CHECK(!SDL_QueryGPUFence(device, fence1));

    /* Unblock Frame 0's present; Frame 1 now submits and presents cleanly */
    SDL_SignalSemaphore(g_async_present_release);
    CHECK(SDL_WaitForGPUFences(device, true, &fence1, 1));
    SDL_ReleaseGPUFence(device, fence1);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(fake_queue.num_presents, 2);

    /* Verify WaitForGPUSwapchainTimeout honors in-flight async present on the slot,
     * and WaitForGPUFencesTimeout(wait_all=false) returns immediately for an already-submitted
     * fence without calling vkWaitForFences on an unsubmitted second fence (#19). */
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 1));
    SDL_SetAtomicInt(&g_async_present_calls, 0);
    fake_queue.present_hook = AsyncPresentBlockingHook;
    {
        SDL_GPUFence *fence0 = NULL;
        SDL_GPUFence *both[2];
        int wait_fences_before;

        cmd0 = StartFrame(device, window, &tex0);
        ClearTexture(cmd0, tex0);
        fence0 = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd0);
        REQUIRE(fence0 != NULL);
        CHECK(SDL_WaitSemaphoreTimeout(g_async_present_entered, 2000));

        /* Frame 0's vkQueueSubmit is complete (fence0 is signaled), but its vkQueuePresentKHR is still blocked:
         * WaitForGPUSwapchainTimeout(0) must report busy/timeout instead of succeeding prematurely. */
        CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));

        /* Enqueue a second non-swapchain command buffer behind the blocked present */
        cmd1 = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(cmd1 != NULL);
        fence1 = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd1);
        REQUIRE(fence1 != NULL);

        both[0] = fence0;
        both[1] = fence1;
        wait_fences_before = fake_queue.num_wait_fences;
        CHECK(SDL_WaitForGPUFencesTimeout(device, false, both, 2, 0));
        CHECK_INT(fake_queue.num_wait_fences, wait_fences_before);

        SDL_SignalSemaphore(g_async_present_release);
        CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 2000));
        CHECK(SDL_WaitForGPUFences(device, true, both, 2));
        SDL_ReleaseGPUFence(device, fence0);
        SDL_ReleaseGPUFence(device, fence1);
        CHECK(SDL_WaitForGPUIdle(device));
    }
    REQUIRE(SDL_SetGPUAllowedFramesInFlight(device, 2));

    /* Inject VK_ERROR_OUT_OF_DATE_KHR from async present and verify next acquire recreates swapchain */
    fake_queue.present_hook = NULL;
    prev_swapchains = fake_queue.num_new_swapchains;
    fake_queue.present_result = VK_ERROR_OUT_OF_DATE_KHR;
    cmd0 = StartFrame(device, window, &tex0);
    ClearTexture(cmd0, tex0);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd0));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(fake_queue.num_presents, 4);

    cmd1 = StartFrame(device, window, &tex1);
    ClearTexture(cmd1, tex1);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd1));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(fake_queue.num_presents, 5);
    CHECK_INT(fake_queue.num_new_swapchains, prev_swapchains + 1);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_DestroySemaphore(g_async_present_entered);
    SDL_DestroySemaphore(g_async_present_release);
    g_async_present_entered = NULL;
    g_async_present_release = NULL;
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Async present combined with VK_KHR_present_wait + low latency must NOT call vkWaitForPresentKHR
 * when vkQueuePresentKHR fails with VK_ERROR_OUT_OF_DATE_KHR, and clamped surface extents must NOT
 * trigger per-frame swapchain recreation storms (#12 / #19 / #36). */
static void async_present_wait_out_of_date_and_clamped_extent(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;
    int prev_swapchains;

    FakeSwapchain_Init();
    fake.enable_present_wait = true;
    fake_queue.max_extent_clamp = 48;

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_LOW_LATENCY_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_ASYNC_PRESENT_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    /* Window is 64x64 while surface maxImageExtent is clamped to 48x48: presenting multiple
     * frames without resizing must NOT recreate the swapchain every frame. */
    prev_swapchains = fake_queue.num_new_swapchains;
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    CHECK_INT(fake_queue.num_new_swapchains, prev_swapchains);
    CHECK_INT(fake_queue.num_presents, 2);

    /* Fail async present with OUT_OF_DATE: WaitForGPUSwapchain must NOT call vkWaitForPresentKHR
     * on the failed presentId (fake_vkWaitForPresentKHR flags FakeError if it does). */
    fake_queue.present_result = VK_ERROR_OUT_OF_DATE_KHR;
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUSwapchain(device, window));
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(fake_queue.num_new_swapchains, prev_swapchains + 1);
    CHECK_INT(fake_queue.num_presents, 4);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A transient async vkQueueSubmit error (VK_ERROR_OUT_OF_DEVICE_MEMORY) must report an error
 * promptly on SDL_WaitForGPUFencesTimeout without hanging on the unsignaled VkFence, and must
 * NOT permanently brick the device once the transient error clears, while fatal
 * VK_ERROR_DEVICE_LOST remains latched (#19). */
static void async_present_transient_submit_error_recovers(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;
    SDL_Window *window;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUTexture *tex = NULL;
    SDL_GPUFence *failed_fence = NULL;
    SDL_GPUFence *good_fence = NULL;
    SDL_GPUFence *pair[2];
    int wait_fences_before;

    FakeSwapchain_Init();

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_ASYNC_PRESENT_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    /* Case 1: Transient VK_ERROR_OUT_OF_DEVICE_MEMORY on an async submit with fence wait */
    fake.failing_function = "vkQueueSubmit";
    fake.failing_after = 0;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    failed_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(failed_fence != NULL);

    wait_fences_before = fake_queue.num_wait_fences;
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, &failed_fence, 1, 2000));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_OUT_OF_DEVICE_MEMORY") != NULL);
    /* Must NOT call vkWaitForFences on the failed unsignaled fence */
    CHECK_INT(fake_queue.num_wait_fences, wait_fences_before);

    /* Waiting a second time (even infinite timeout) on the same failed fence must still fail promptly */
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, &failed_fence, 1, -1));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_OUT_OF_DEVICE_MEMORY") != NULL);
    CHECK_INT(fake_queue.num_wait_fences, wait_fences_before);
    CHECK(!SDL_QueryGPUFence(device, failed_fence));

    /* Clear transient error: subsequent submit + fence wait must succeed cleanly */
    fake.failing_function = NULL;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    good_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(good_fence != NULL);
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, &good_fence, 1, 2000));

    /* Case 2: wait_all=false with [failed_fence, good_fence] succeeds using good_fence without hanging */
    pair[0] = failed_fence;
    pair[1] = good_fence;
    CHECK(SDL_WaitForGPUFencesTimeout(device, false, pair, 2, 2000));

    SDL_ReleaseGPUFence(device, failed_fence);
    SDL_ReleaseGPUFence(device, good_fence);

    /* Case 3: Fire-and-forget swapchain submit fails transiently -> next submit consumes and reports
     * the error once, then the retry swapchain frame recovers cleanly. */
    fake.failing_function = "vkQueueSubmit";
    fake.failing_after = 0;
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_WaitForGPUIdle(device));

    fake.failing_function = NULL;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    SDL_ClearError();
    CHECK(!SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_OUT_OF_DEVICE_MEMORY") != NULL);

    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    good_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(good_fence != NULL);
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, &good_fence, 1, 2000));
    SDL_ReleaseGPUFence(device, good_fence);
    CHECK(SDL_WaitForGPUIdle(device));

    /* Case 3b: Transient async swapchain submit error with allowedFramesInFlight == 1 (slot wraps
     * directly back to the failed inFlightFences[0]). SDL_WaitForGPUSwapchain() must report the
     * transient error once and release the dead slot fence so a subsequent SDL_WaitForGPUSwapchain()
     * + frame submission recovers cleanly instead of failing forever. */
    CHECK(SDL_SetGPUAllowedFramesInFlight(device, 1));
    fake.failing_function = "vkQueueSubmit";
    fake.failing_after = 0;
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_ClearError();
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 2000));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_OUT_OF_DEVICE_MEMORY") != NULL);

    /* Clear transient error: retry WaitForGPUSwapchain must succeed and allow normal frame recovery */
    fake.failing_function = NULL;
    SDL_ClearError();
    CHECK(SDL_WaitForGPUSwapchainTimeout(device, window, 2000));
    cmd = StartFrame(device, window, &tex);
    ClearTexture(cmd, tex);
    good_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(good_fence != NULL);
    CHECK(SDL_WaitForGPUFencesTimeout(device, true, &good_fence, 1, 2000));
    SDL_ReleaseGPUFence(device, good_fence);
    CHECK(SDL_WaitForGPUIdle(device));

    /* Case 4: Fatal VK_ERROR_DEVICE_LOST remains permanently latched across subsequent submits */
    fake_queue.device_lost = true;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    failed_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(failed_fence != NULL);
    SDL_ClearError();
    CHECK(!SDL_WaitForGPUFencesTimeout(device, true, &failed_fence, 1, 2000));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);
    SDL_ReleaseGPUFence(device, failed_fence);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    SDL_ClearError();
    CHECK(!SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(SDL_strstr(SDL_GetError(), "VK_ERROR_DEVICE_LOST") != NULL);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* VK_KHR_present_id2 + VK_KHR_present_wait2 is preferred over v1 when available, sets the
 * required swapchain create flags, attaches VkPresentId2KHR, and waits via vkWaitForPresent2KHR (#32). */
static void present_wait2_preferred_and_paces_frames(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;

    FakeSwapchain_Init();
    fake.enable_present_wait = true;
    fake.enable_present_wait2 = true;

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    CHECK((fake_queue.last_swapchain_flags & VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR) != 0);
    CHECK((fake_queue.last_swapchain_flags & VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR) != 0);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 1);
    CHECK_INT(fake_queue.num_present_wait2s, 0);
    CHECK_INT(fake_queue.num_present_waits, 0);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 2);
    CHECK_INT(fake_queue.num_present_wait2s, 0);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 3);
    CHECK_INT(fake_queue.num_present_wait2s, 1);
    CHECK_INT((int)fake_queue.last_waited_present_id, 1);
    CHECK_INT(fake_queue.num_present_waits, 0);

    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT((int)fake_queue.last_present_id, 4);
    CHECK_INT(fake_queue.num_present_wait2s, 2);
    CHECK_INT((int)fake_queue.last_waited_present_id, 2);
    CHECK_INT(fake_queue.num_present_waits, 0);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* When neither VK_KHR_present_wait2 nor VK_KHR_present_wait is supported, VK_GOOGLE_display_timing
 * provides the refresh cycle duration for monotonic anti-burst VSync pacing, preventing WSI FIFO
 * overflow stutters while respecting IMMEDIATE mode, timeouts, and opt-out hint (#32). */
static void display_timing_fallback_paces_vsync_frames(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;
    Uint64 startNS, elapsedNS;
    int i;

    FakeSwapchain_Init();
    fake.enable_present_wait = false;
    fake.enable_present_wait2 = false;
    fake.enable_display_timing = true;
    fake_queue.refresh_duration_ns = SDL_MS_TO_NS(12);

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);
    CHECK(fake_queue.num_refresh_queries >= 1);

    /* Prime allowedFramesInFlight=2 + first pacing anchor, then measure 4 paced frames */
    for (i = 0; i < 3; ++i) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    }

    /* Non-blocking timeout=0 during the paced interval must report timeout cleanly */
    CHECK(!SDL_WaitForGPUSwapchainTimeout(device, window, 0));

    startNS = SDL_GetTicksNS();
    for (i = 0; i < 4; ++i) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    }
    elapsedNS = SDL_GetTicksNS() - startNS;
    /* 4 paced intervals of 12ms should take at least ~36ms (avoiding 0ms bursts) */
    CHECK(elapsedNS >= SDL_MS_TO_NS(36));

    /* IMMEDIATE mode must NOT be artificially paced */
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE));
    startNS = SDL_GetTicksNS();
    for (i = 0; i < 6; ++i) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    }
    elapsedNS = SDL_GetTicksNS() - startNS;
    CHECK(elapsedNS < SDL_MS_TO_NS(30));

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);

    /* Hint SDL_GPU_VULKAN_VSYNC_PACE_FALLBACK=0 disables fallback pacing cleanly */
    SDL_SetHint("SDL_GPU_VULKAN_VSYNC_PACE_FALLBACK", "0");
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);
    startNS = SDL_GetTicksNS();
    for (i = 0; i < 6; ++i) {
        CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    }
    elapsedNS = SDL_GetTicksNS() - startNS;
    CHECK(elapsedNS < SDL_MS_TO_NS(30));
    SDL_ResetHint("SDL_GPU_VULKAN_VSYNC_PACE_FALLBACK");

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* MAILBOX prefers 3 swapchain images when allowed, but must clamp to surface maxImageCount (libsdl-org/SDL#12539) */
static void mailbox_respects_max_image_count(void)
{
    SDL_GPUDevice *device;
    SDL_Window *window;

    FakeSwapchain_Init();
    fake_queue.enable_mailbox = true;
    fake_queue.max_image_count = 2;

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    window = CreateClaimedWindow(device);

    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_MAILBOX));
    CHECK_INT((int)fake_queue.last_swapchain_image_count, 2);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(fake.num_errors, 0);

    fake_queue.max_image_count = 0; /* unlimited */
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_MAILBOX));
    CHECK_INT((int)fake_queue.last_swapchain_image_count, 3);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(fake.num_errors, 0);

    fake_queue.max_image_count = 4;
    CHECK(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_MAILBOX));
    CHECK_INT((int)fake_queue.last_swapchain_image_count, 3);
    CHECK_INT(PresentFrame(device, window), FRAME_PRESENTED);
    CHECK_INT(fake.num_errors, 0);

    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "recreation_during_cleanup", recreation_during_cleanup },
    { "released_fence_in_use", released_fence_in_use },
    { "minimized_window", minimized_window },
    { "failed_swapchain_recreation", failed_swapchain_recreation },
    { "incomplete_swapchain", incomplete_swapchain },
    { "out_of_memory_swapchain", out_of_memory_swapchain },
    { "lost_surface", lost_surface },
    { "window_without_surface", window_without_surface },
    { "window_claimed_twice", window_claimed_twice },
    { "present_to_many_windows", present_to_many_windows },
    { "out_of_memory_claim", out_of_memory_claim },
    { "out_of_memory_acquire", out_of_memory_acquire },
    { "surface_lost_during_recreation", surface_lost_during_recreation },
    { "swapchain_texture_names", swapchain_texture_names },
    { "failed_submission", failed_submission },
    { "change_swapchain_with_unfinished_frame", change_swapchain_with_unfinished_frame },
    { "change_swapchain_after_frame", change_swapchain_after_frame },
    { "change_swapchain_after_lost_device", change_swapchain_after_lost_device },
    { "acquire_with_unfinished_frame", acquire_with_unfinished_frame },
    { "acquire_second_texture", acquire_second_texture },
    { "destroy_lost_device", destroy_lost_device },
    { "destroy_lost_device_out_of_memory", destroy_lost_device_out_of_memory },
    { "failed_reset", failed_reset },
    { "non_swapchain_submit_cleanup", non_swapchain_submit_cleanup },
    { "wait_timeout_fence_and_swapchain", wait_timeout_fence_and_swapchain },
    { "present_wait_paces_allowed_frames_in_flight", present_wait_paces_allowed_frames_in_flight },
    { "low_latency_property_pins_present_wait_and_falls_back", low_latency_property_pins_present_wait_and_falls_back },
    { "async_present_thread_unblocks_submit_and_propagates_out_of_date", async_present_thread_unblocks_submit_and_propagates_out_of_date },
    { "async_present_wait_out_of_date_and_clamped_extent", async_present_wait_out_of_date_and_clamped_extent },
    { "async_present_transient_submit_error_recovers", async_present_transient_submit_error_recovers },
    { "present_wait2_preferred_and_paces_frames", present_wait2_preferred_and_paces_frames },
    { "display_timing_fallback_paces_vsync_frames", display_timing_fallback_paces_vsync_frames },
    { "mailbox_respects_max_image_count", mailbox_respects_max_image_count },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
