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

static const RegressionCase cases[] = {
    { "recreation_during_cleanup", recreation_during_cleanup },
    { "released_fence_in_use", released_fence_in_use },
    { "minimized_window", minimized_window },
    { "failed_swapchain_recreation", failed_swapchain_recreation },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
