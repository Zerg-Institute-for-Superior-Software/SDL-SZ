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

/* Clears a window */
static FrameResult PresentFrame(SDL_GPUDevice *device, SDL_Window *window)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    const int num_presents = fake_queue.num_presents;
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;
    bool acquired;

    REQUIRE(command_buffer != NULL);
    SDL_zero(target);
    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, &target.texture, NULL, NULL);
    if (target.texture) {
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        render_pass = SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL);
        REQUIRE(render_pass != NULL);
        SDL_EndGPURenderPass(render_pass);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK_INT(fake_queue.num_presents - num_presents, target.texture ? 1 : 0);
    if (!acquired) {
        CHECK(target.texture == NULL);
        return FRAME_FAILED;
    }
    return target.texture ? FRAME_PRESENTED : FRAME_SKIPPED;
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
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
