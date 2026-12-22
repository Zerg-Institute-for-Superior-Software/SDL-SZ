/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests SDL_render.c with a software renderer on the dummy video driver. Some functions of the
 * renderer or video driver are replaced to get results that they don't have on their own.
 */
#include "SDL_internal.h"
#include "render/SDL_sysrender.h"
#include "video/SDL_sysvideo.h"

#include "regression.h"

#define OUTPUT_SIZE 32

static SDL_Renderer *CreateRenderer(void)
{
    SDL_Window *window;
    SDL_Renderer *renderer;

    if (!SDL_Init(SDL_INIT_VIDEO) || SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") != 0) {
        SKIP("the dummy video driver is not available");
    }
    window = SDL_CreateWindow("regress_render_core", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
    if (!renderer) {
        SKIP("the software renderer is not available");
    }
    return renderer;
}

static void DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_Window *window = SDL_GetRenderWindow(renderer);

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static bool window_surface_supports_vsync;
static int window_surface_vsync;

static bool FakeSetWindowFramebufferVSync(SDL_VideoDevice *_this, SDL_Window *window, int vsync)
{
    if (!window_surface_supports_vsync) {
        return SDL_Unsupported();
    }
    window_surface_vsync = vsync;
    return true;
}

static void CheckVSync(SDL_Renderer *renderer, int vsync, bool simulated)
{
    int actual = -1;

    REQUIRE(SDL_SetRenderVSync(renderer, vsync));
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, vsync);
    CHECK_INT(SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_VSYNC_NUMBER, -1), vsync);
    CHECK(renderer->simulate_vsync == simulated);
}

/* The renderer didn't remember the vsync that it had set for the window surface */
static void vsync_of_window_surface(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Surface *surface;
    SDL_Window *window, *other_window;
    int actual = -1;

    SDL_GetVideoDevice()->SetWindowFramebufferVSync = FakeSetWindowFramebufferVSync;

    /* Without support in the video driver, vsync is simulated */
    window_surface_supports_vsync = false;
    CheckVSync(renderer, 1, true);
    CheckVSync(renderer, 0, false);
    CHECK(!SDL_SetRenderVSync(renderer, 2));
    CheckVSync(renderer, 1, true);

    window_surface_supports_vsync = true;
    CheckVSync(renderer, 1, false);
    CHECK_INT(window_surface_vsync, 1);
    CheckVSync(renderer, 2, false);
    CHECK_INT(window_surface_vsync, 2);
    CheckVSync(renderer, 0, false);
    CHECK_INT(window_surface_vsync, 0);
    CheckVSync(renderer, SDL_RENDERER_VSYNC_ADAPTIVE, false);
    CHECK_INT(window_surface_vsync, SDL_RENDERER_VSYNC_ADAPTIVE);

    /* Another window gets the same vsync */
    CheckVSync(renderer, 1, false);
    window_surface_vsync = 0;
    window = SDL_GetRenderWindow(renderer);
    other_window = SDL_CreateWindow("regress_render_core", OUTPUT_SIZE, OUTPUT_SIZE, 0);
    REQUIRE(other_window != NULL);
    REQUIRE(SDL_SetSoftwareRendererWindow(renderer, other_window));
    CHECK_INT(window_surface_vsync, 1);
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, 1);
    SDL_DestroyWindow(window);

    DestroyRenderer(renderer);

    /* A surface has no vsync, so it can only be turned off */
    surface = SDL_CreateSurface(OUTPUT_SIZE, OUTPUT_SIZE, SDL_PIXELFORMAT_XRGB8888);
    REQUIRE(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    REQUIRE(renderer != NULL);
    CheckVSync(renderer, 0, false);
    CHECK(!SDL_SetRenderVSync(renderer, 1));
    CHECK(SDL_GetRenderVSync(renderer, &actual));
    CHECK_INT(actual, 0);
    DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
}

/* An allocator that overwrites freed memory and keeps it, always moves memory in realloc(), and can fail */
typedef union MemoryBlock
{
    struct
    {
        union MemoryBlock *next;
        size_t size;
        bool freed;
    } info;
    double alignment[4];
} MemoryBlock;

static MemoryBlock *memory_blocks;
static int num_bad_frees;
static int fail_allocation = -1; /* The number of allocations until one fails, or negative */

static void *SDLCALL TestMalloc(size_t size)
{
    MemoryBlock *block;

    if (fail_allocation >= 0 && fail_allocation-- == 0) {
        return NULL;
    }
    block = (MemoryBlock *)malloc(sizeof(*block) + size);
    if (!block) {
        return NULL;
    }
    block->info.next = memory_blocks;
    block->info.size = size;
    block->info.freed = false;
    memory_blocks = block;
    memset(block + 1, 0xCD, size);
    return block + 1;
}

static void *SDLCALL TestCalloc(size_t count, size_t size)
{
    void *memory = TestMalloc(count * size);
    if (memory) {
        memset(memory, 0, count * size);
    }
    return memory;
}

static bool IsAllocated(const void *memory)
{
    const MemoryBlock *block;

    for (block = memory_blocks; block; block = block->info.next) {
        if (memory == block + 1) {
            return !block->info.freed;
        }
    }
    return false;
}

static void SDLCALL TestFree(void *memory)
{
    if (!memory) {
        return;
    }
    if (!IsAllocated(memory)) {
        ++num_bad_frees;
        return;
    }
    memset(memory, 0xDD, ((MemoryBlock *)memory - 1)->info.size);
    ((MemoryBlock *)memory - 1)->info.freed = true;
}

static void *SDLCALL TestRealloc(void *memory, size_t size)
{
    void *new_memory;

    if (memory && !IsAllocated(memory)) {
        ++num_bad_frees;
        return NULL;
    }
    new_memory = TestMalloc(size);
    if (memory && new_memory) {
        memcpy(new_memory, memory, SDL_min(size, ((MemoryBlock *)memory - 1)->info.size));
        TestFree(memory);
    }
    return new_memory;
}

static int CountAllocatedBlocks(void)
{
    const MemoryBlock *block;
    int count = 0;

    for (block = memory_blocks; block; block = block->info.next) {
        if (!block->info.freed) {
            ++count;
        }
    }
    return count;
}

static void CheckUniform(const SDL_GPURenderState *state, int index, Uint32 slot, const Uint8 *data, Uint32 length)
{
    REQUIRE(index < state->num_uniform_buffers);
    CHECK_INT(state->uniform_buffers[index].slot_index, slot);
    CHECK_INT(state->uniform_buffers[index].length, length);
    REQUIRE(IsAllocated(state->uniform_buffers[index].data));
    CHECK(memcmp(state->uniform_buffers[index].data, data, length) == 0);
}

/* The array of uniforms was freed if there was no memory for the data of another one, but it was still used */
static void uniforms_without_memory(void)
{
    static const Uint8 first[4] = { 1, 2, 3, 4 };
    static const Uint8 second[8] = { 5, 6, 7, 8, 9, 10, 11, 12 };
    SDL_GPURenderStateCreateInfo info;
    SDL_Renderer *renderer;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    renderer = CreateRenderer();
    SDL_SetError("This allocates the buffer for errors");

    /* The renderer only checks that there is a device, and doesn't use it or the shader for this */
    REQUIRE(SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, renderer));
    SDL_zero(info);
    info.fragment_shader = (SDL_GPUShader *)renderer;

    for (i = 0; i < 8; ++i) {
        const int num_uniforms = (i & 1);         /* The number of uniforms before the failure */
        const int failure = (i & 2) ? 1 : 0;      /* The first allocation is for the array, the second one is for the data */
        const bool use_again = (i & 4) ? true : false;
        const int before = CountAllocatedBlocks();
        SDL_GPURenderState *state = SDL_CreateGPURenderState(renderer, &info);

        printf("%d uniforms, allocation %d fails, %s\n", num_uniforms, failure, use_again ? "used again" : "destroyed");
        REQUIRE(state != NULL);
        if (num_uniforms > 0) {
            REQUIRE(SDL_SetGPURenderStateFragmentUniforms(state, 0, first, sizeof(first)));
        }

        fail_allocation = failure;
        CHECK(!SDL_SetGPURenderStateFragmentUniforms(state, 1, second, sizeof(second)));
        CHECK_INT(fail_allocation, -1);
        fail_allocation = -1;
        CHECK_INT(state->num_uniform_buffers, num_uniforms);
        CHECK(!state->uniform_buffers || IsAllocated(state->uniform_buffers));
        if (regression_failures > 0) {
            break; /* It would crash */
        }

        if (use_again) {
            REQUIRE(SDL_SetGPURenderStateFragmentUniforms(state, 1, second, sizeof(second)));
            CHECK_INT(state->num_uniform_buffers, num_uniforms + 1);
            CheckUniform(state, num_uniforms, 1, second, sizeof(second));
        }
        if (num_uniforms > 0) {
            CheckUniform(state, 0, 0, first, sizeof(first));
        }
        SDL_DestroyGPURenderState(state);
        CHECK_INT(num_bad_frees, 0);
        CHECK_INT(CountAllocatedBlocks(), before);
    }

    DestroyRenderer(renderer);
}

/* The renderer still used a GPU render state after it was destroyed */
static void destroy_current_gpu_state(void)
{
    static const Uint8 data[4] = { 1, 2, 3, 4 };
    SDL_GPURenderStateCreateInfo info;
    SDL_Renderer *renderer;
    SDL_GPURenderState *state, *other_state;

    /* Freed memory is overwritten by this */
    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    renderer = CreateRenderer();
    REQUIRE(SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, renderer));
    SDL_zero(info);
    info.fragment_shader = (SDL_GPUShader *)renderer;

    state = SDL_CreateGPURenderState(renderer, &info);
    other_state = SDL_CreateGPURenderState(renderer, &info);
    REQUIRE(state != NULL && other_state != NULL);

    /* Destroying another state doesn't change the current one */
    REQUIRE(SDL_SetGPURenderState(renderer, other_state));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
    REQUIRE(SDL_SetGPURenderState(renderer, state));
    SDL_DestroyGPURenderState(other_state);
    CHECK(renderer->gpu_render_state == state);
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
    CHECK(renderer->render_commands_tail->data.draw.gpu_render_state == state);

    /* The state is destroyed while there is a draw command that needs it */
    REQUIRE(SDL_SetGPURenderStateFragmentUniforms(state, 0, data, sizeof(data)));
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
    SDL_DestroyGPURenderState(state);
    CHECK(renderer->render_commands == NULL);
    CHECK(renderer->gpu_render_state == NULL);
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
    CHECK(renderer->render_commands_tail->data.draw.gpu_render_state == NULL);
    REQUIRE(SDL_RenderPresent(renderer));

    CHECK_INT(num_bad_frees, 0);
    DestroyRenderer(renderer);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "vsync_of_window_surface", vsync_of_window_surface },
        { "uniforms_without_memory", uniforms_without_memory },
        { "destroy_current_gpu_state", destroy_current_gpu_state },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
