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
#include "gpu/SDL_sysgpu.h"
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

    /* Provide a minimal ShaderCommonHeader so SDL_CreateGPURenderState sees uniform slots */
    ShaderCommonHeader fake_shader;
    SDL_zero(fake_shader);
    fake_shader.num_uniform_buffers = MAX_UNIFORM_BUFFERS_PER_STAGE;
    REQUIRE(SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, renderer));
    SDL_zero(info);
    info.fragment_shader = (SDL_GPUShader *)&fake_shader;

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
    ShaderCommonHeader fake_shader;
    SDL_zero(fake_shader);
    fake_shader.num_uniform_buffers = MAX_UNIFORM_BUFFERS_PER_STAGE;
    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    renderer = CreateRenderer();
    REQUIRE(SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, renderer));
    SDL_zero(info);
    info.fragment_shader = (SDL_GPUShader *)&fake_shader;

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

static bool (*RealSetRenderTarget)(SDL_Renderer *renderer, SDL_Texture *texture);
static const SDL_Texture *unavailable_textures[2];
static bool unavailable_window;

/* This fails like the direct3d renderer, which doesn't have any target after a failure */
static bool FakeSetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture)
{
    if (texture ? (texture == unavailable_textures[0] || texture == unavailable_textures[1]) : unavailable_window) {
        RealSetRenderTarget(renderer, NULL);
        return SDL_SetError("Texture is not currently available");
    }
    return RealSetRenderTarget(renderer, texture);
}

static SDL_Texture *CreateTarget(SDL_Renderer *renderer, int size)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, size, size);

    REQUIRE(texture != NULL);
    REQUIRE(!texture->native);
    return texture;
}

/* Checks that drawing is done to the target, or to the window if it's NULL */
static void CheckRenderTarget(SDL_Renderer *renderer, SDL_Texture *target, Uint8 red)
{
    const int size = target ? target->w : OUTPUT_SIZE;
    SDL_Rect viewport = { 0, 0, 0, 0 };
    SDL_Surface *pixels;
    Uint8 r = 0, g = 0, b = 0;

    CHECK(SDL_GetRenderTarget(renderer) == target);
    CHECK(renderer->view == (target ? &target->view : &renderer->main_view));
    CHECK_INT(renderer->current_colorspace, target ? target->colorspace : renderer->output_colorspace);
    CHECK(renderer->color_scale == 1.0f);
    CHECK(SDL_GetRenderViewport(renderer, &viewport));
    CHECK_INT(viewport.w, size);

    REQUIRE(SDL_SetRenderDrawColor(renderer, red, 0, 0, 255));
    CHECK(SDL_RenderFillRect(renderer, NULL));
    pixels = SDL_RenderReadPixels(renderer, NULL);
    REQUIRE(pixels != NULL);
    CHECK_INT(pixels->w, size);
    CHECK(SDL_ReadSurfacePixel(pixels, pixels->w - 1, pixels->h - 1, &r, &g, &b, NULL));
    CHECK_INT(r, red);
    SDL_DestroySurface(pixels);
    CHECK(SDL_RenderPresent(renderer) == !target);
}

/* The texture was the render target although the renderer couldn't set it */
static void failed_render_target(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *lost = CreateTarget(renderer, 8);
    SDL_Texture *target = CreateTarget(renderer, 16);

    RealSetRenderTarget = renderer->SetRenderTarget;
    renderer->SetRenderTarget = FakeSetRenderTarget;
    unavailable_textures[0] = lost;
    lost->colorspace = SDL_COLORSPACE_SRGB_LINEAR;
    lost->SDR_white_point = 2.0f;

    /* The window is still the target, and the texture isn't accepted the second time */
    CheckRenderTarget(renderer, NULL, 10);
    CHECK(!SDL_SetRenderTarget(renderer, lost));
    CheckRenderTarget(renderer, NULL, 20);
    CHECK(!SDL_SetRenderTarget(renderer, lost));
    CHECK(!SDL_SetRenderTarget(renderer, lost));
    CheckRenderTarget(renderer, NULL, 30);

    /* The same with another texture as the target, and a draw command that has to be done before */
    CHECK(SDL_SetRenderTarget(renderer, target));
    CheckRenderTarget(renderer, target, 40);
    REQUIRE(SDL_RenderFillRect(renderer, NULL));
    CHECK(!SDL_SetRenderTarget(renderer, lost));
    CheckRenderTarget(renderer, target, 50);

    /* The window is the target if the other texture isn't available anymore */
    unavailable_textures[1] = target;
    CHECK(!SDL_SetRenderTarget(renderer, lost));
    CheckRenderTarget(renderer, NULL, 60);
    unavailable_textures[1] = NULL;

    /* A destroyed texture is never the target */
    CHECK(SDL_SetRenderTarget(renderer, target));
    CheckRenderTarget(renderer, target, 70);
    unavailable_window = true;
    SDL_DestroyTexture(target);
    unavailable_window = false;
    CheckRenderTarget(renderer, NULL, 80);

    /* It can be used once it is available */
    unavailable_textures[0] = NULL;
    lost->colorspace = SDL_COLORSPACE_SRGB;
    lost->SDR_white_point = 1.0f;
    CHECK(SDL_SetRenderTarget(renderer, lost));
    CheckRenderTarget(renderer, lost, 90);
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    CheckRenderTarget(renderer, NULL, 100);

    DestroyRenderer(renderer);
}

/* This fails like a renderer that has lost its device */
static bool FailToUpdateTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch)
{
    return SDL_SetError("Texture is not currently available");
}

/* The renderer didn't update the texture, but the functions returned success if the pixels had to be converted for it */
static void failed_texture_update(void)
{
    static const Uint8 pixels[8 * 8 * 4];
    /* The renderer only supports the first format */
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12 };
    static const SDL_PixelFormat surface_formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB24 };
    SDL_Renderer *renderer = CreateRenderer();
    bool (*RealUpdateTexture)(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch) = renderer->UpdateTexture;
    int i, pass;

    for (pass = 0; pass < 2; ++pass) {
        const bool success = (pass == 0);

        for (i = 0; i < SDL_arraysize(formats); ++i) {
            SDL_Texture *texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_STATIC, 8, 8);

            if (!texture && SDL_ISPIXELFORMAT_FOURCC(formats[i])) {
                continue; /* SDL was built without support for YUV */
            }
            REQUIRE(texture != NULL);
            CHECK((texture->native != NULL) == (i > 0));

            printf("%s, %s\n", SDL_GetPixelFormatName(formats[i]), success ? "success" : "failure");
            renderer->UpdateTexture = success ? RealUpdateTexture : FailToUpdateTexture;
            CHECK(SDL_UpdateTexture(texture, NULL, pixels, 8 * (SDL_ISPIXELFORMAT_FOURCC(formats[i]) ? 1 : SDL_BYTESPERPIXEL(formats[i]))) == success);
            if (formats[i] == SDL_PIXELFORMAT_IYUV) {
                CHECK(SDL_UpdateYUVTexture(texture, NULL, pixels, 8, pixels, 4, pixels, 4) == success);
            } else if (formats[i] == SDL_PIXELFORMAT_NV12) {
                CHECK(SDL_UpdateNVTexture(texture, NULL, pixels, 8, pixels, 8) == success);
            }
            renderer->UpdateTexture = RealUpdateTexture;
            SDL_DestroyTexture(texture);
        }

        /* A texture without the pixels of the surface isn't returned */
        for (i = 0; i < SDL_arraysize(surface_formats); ++i) {
            SDL_Surface *surface = SDL_CreateSurface(8, 8, surface_formats[i]);
            SDL_Texture *texture;
            int rle;

            REQUIRE(surface != NULL);
            for (rle = 0; rle < 2; ++rle) {
                printf("%s surface, RLE %d, %s\n", SDL_GetPixelFormatName(surface_formats[i]), rle, success ? "success" : "failure");
                REQUIRE(SDL_SetSurfaceRLE(surface, rle != 0));
                renderer->UpdateTexture = success ? RealUpdateTexture : FailToUpdateTexture;
                texture = SDL_CreateTextureFromSurface(renderer, surface);
                renderer->UpdateTexture = RealUpdateTexture;
                CHECK((texture != NULL) == success);
                CHECK(!surface->pixels || !(surface->flags & SDL_SURFACE_LOCKED));
                if (texture) {
                    SDL_DestroyTexture(texture);
                }
            }
            SDL_DestroySurface(surface);
        }
    }

    DestroyRenderer(renderer);
}

static bool (*RealLockTexture)(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch);
static void (*RealUnlockTexture)(SDL_Renderer *renderer, SDL_Texture *texture);
static int num_locks, num_unlocks;

static bool CountLockTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch)
{
    ++num_locks;
    return RealLockTexture(renderer, texture, rect, pixels, pitch);
}

static void CountUnlockTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
    ++num_unlocks;
    RealUnlockTexture(renderer, texture);
}

/* Locking a rectangle without pixels of the texture reached the renderer. Some failed, and others ended the program. */
static void empty_texture_locks(void)
{
    /* The renderer is limited to the first format, so the others use all kinds of textures in SDL_render.c */
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_I444
    };
    static const SDL_Rect empty[] = { { 2, 2, 0, 4 }, { 2, 2, 4, 0 }, { 2, 2, 0, 0 }, { 0, 0, 0, 8 }, { 8, 8, 0, 0 }, { 20, 20, 0, 0 } };
    static const SDL_Rect outside[] = { { 8, 0, 40, 30 }, { 0, 8, 2, 2 }, { -2, 0, 2, 2 }, { 0, -2, 2, 2 }, { 20, 20, 3, 5 }, { -20, 4, 2, 2 } };
    static const SDL_Rect huge = { 20, 20, SDL_MAX_SINT32, SDL_MAX_SINT32 };
    static const SDL_Rect corners[] = { { 7, 7, 1, 1 }, { 0, 0, 1, 1 } };
    SDL_Renderer *renderer = CreateRenderer();
    int i, j;

    REQUIRE(renderer->texture_formats[0] == formats[0]);
    renderer->num_texture_formats = 1;

    RealLockTexture = renderer->LockTexture;
    RealUnlockTexture = renderer->UnlockTexture;
    renderer->LockTexture = CountLockTexture;
    renderer->UnlockTexture = CountUnlockTexture;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_STREAMING, 8, 8);
        SDL_Surface *surface;
        void *pixels;
        int pitch;

        if (!texture && SDL_ISPIXELFORMAT_FOURCC(formats[i])) {
            continue; /* SDL was built without support for YUV */
        }
        REQUIRE(texture != NULL);

        num_locks = num_unlocks = 0;
        for (j = 0; j < SDL_arraysize(empty); ++j) {
            printf("%s, %d,%d %dx%d\n", SDL_GetPixelFormatName(formats[i]), empty[j].x, empty[j].y, empty[j].w, empty[j].h);
            pixels = NULL;
            pitch = -1;
            CHECK(SDL_LockTexture(texture, &empty[j], &pixels, &pitch));
            REQUIRE(pixels != NULL);
            CHECK(pitch > 0);
            SDL_memset(pixels, 0xFF, (size_t)pitch * empty[j].h);
            SDL_UnlockTexture(texture);
        }
        for (j = 0; j < 3; ++j) {
            surface = NULL;
            CHECK(SDL_LockTextureToSurface(texture, &empty[j], &surface));
            REQUIRE(surface != NULL);
            CHECK_INT(surface->w, empty[j].w);
            CHECK_INT(surface->h, empty[j].h);
            SDL_UnlockTexture(texture);
            CHECK(texture->locked_surface == NULL);
        }
        for (j = 0; j < SDL_arraysize(outside); ++j) {
            /* The application may write all pixels that it has locked */
            pixels = NULL;
            pitch = -1;
            CHECK(SDL_LockTexture(texture, &outside[j], &pixels, &pitch));
            REQUIRE(pixels != NULL);
            CHECK(pitch >= outside[j].w * SDL_BYTESPERPIXEL(formats[i]));
            SDL_memset(pixels, 0xFF, (size_t)pitch * outside[j].h);
            if (j > 0) {
                /* Another lock or SDL_DestroyTexture() can follow without this */
                SDL_UnlockTexture(texture);
            }
        }
        if (i == 0) {
            CHECK(!SDL_LockTexture(texture, &huge, &pixels, &pitch));
        }
        CHECK_INT(num_locks, 0);
        CHECK_INT(num_unlocks, 0);

        /* These have a pixel of the texture */
        for (j = 0; j < SDL_arraysize(corners) && !SDL_ISPIXELFORMAT_FOURCC(formats[i]); ++j) {
            REQUIRE(SDL_LockTexture(texture, &corners[j], &pixels, &pitch));
            *(Uint8 *)pixels = 0;
            SDL_UnlockTexture(texture);
        }
        CHECK_INT(num_locks, i < 2 ? 2 : 0);
        CHECK_INT(num_unlocks, num_locks);
        num_locks = num_unlocks = 0;

        /* The next lock is complete again */
        REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
        SDL_memset(pixels, 0, (size_t)pitch * 8);
        SDL_UnlockTexture(texture);
        CHECK_INT(num_locks, texture->palette_surface ? 0 : 1);
        CHECK_INT(num_unlocks, num_locks);

        CHECK(SDL_LockTexture(texture, &outside[0], &pixels, &pitch));
        SDL_DestroyTexture(texture);
    }

    DestroyRenderer(renderer);
}

static bool (*RealUpdateTexture)(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch);
static int bad_rect_calls;

static bool CheckInsideLockTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch)
{
    ++num_locks;
    if (rect->x < 0 || rect->y < 0 || rect->w <= 0 || rect->h <= 0 ||
        rect->x > texture->w - rect->w || rect->y > texture->h - rect->h) {
        ++bad_rect_calls;
    }
    return RealLockTexture(renderer, texture, rect, pixels, pitch);
}

static bool CheckInsideUpdateTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect *rect, const void *pixels, int pitch)
{
    if (rect->x < 0 || rect->y < 0 || rect->w <= 0 || rect->h <= 0 ||
        rect->x > texture->w - rect->w || rect->y > texture->h - rect->h) {
        ++bad_rect_calls;
    }
    return RealUpdateTexture(renderer, texture, rect, pixels, pitch);
}

static void FillLockedPixels(SDL_PixelFormat format, int w, int h, void *pixels, int pitch,
                             int dx, int dy, int cw, int ch, bool bg)
{
    Uint8 *base = (Uint8 *)pixels;
    int x, y;

    switch (format) {
    case SDL_PIXELFORMAT_XRGB8888:
        for (y = 0; y < h; ++y) {
            Uint32 *row = (Uint32 *)(base + (size_t)y * pitch);
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                row[x] = bg ? 0xFF1428DCu : (inside ? 0xFFDC281Eu : 0xFF1EE01Eu);
            }
        }
        break;
    case SDL_PIXELFORMAT_RGB565:
        for (y = 0; y < h; ++y) {
            Uint16 *row = (Uint16 *)(base + (size_t)y * pitch);
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                /* Blue: (0x14,0x28,0xDC)->0x115B, Red: (0xDC,0x28,0x1E)->0xD943, Green: (0x1E,0xE0,0x1E)->0x1F03 */
                row[x] = bg ? 0x115Bu : (inside ? 0xD943u : 0x1F03u);
            }
        }
        break;
    case SDL_PIXELFORMAT_INDEX8:
        for (y = 0; y < h; ++y) {
            Uint8 *row = base + (size_t)y * pitch;
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                row[x] = bg ? 0 : (inside ? 1 : 2);
            }
        }
        break;
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    {
        const int luma = (format == SDL_PIXELFORMAT_UYVY) ? 1 : 0;
        const int chroma = 1 - luma;
        const Uint8 u = bg ? 220 : 80;
        const Uint8 v = bg ? 90 : 230;
        for (y = 0; y < h; ++y) {
            Uint8 *row = base + (size_t)y * pitch;
            for (x = 0; x < ((w + 1) / 2) * 2; x += 2) {
                const bool in0 = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                const bool in1 = !bg && (x + 1 >= dx && x + 1 < dx + cw && y >= dy && y < dy + ch);
                row[x * 2 + luma] = bg ? 70 : (in0 ? 90 : 235);
                row[x * 2 + chroma] = u;
                row[(x + 1) * 2 + luma] = bg ? 70 : (in1 ? 90 : 235);
                row[(x + 1) * 2 + chroma] = v;
            }
        }
    } break;
    case SDL_PIXELFORMAT_IYUV:
    case SDL_PIXELFORMAT_YV12:
    {
        const int cpitch = (w + 1) / 2;
        const int ch_rows = (h + 1) / 2;
        Uint8 *plane1 = base + (size_t)h * pitch;
        Uint8 *plane2 = plane1 + (size_t)ch_rows * cpitch;
        const Uint8 u = bg ? 220 : 80;
        const Uint8 v = bg ? 90 : 230;
        for (y = 0; y < h; ++y) {
            Uint8 *row = base + (size_t)y * pitch;
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                row[x] = bg ? 70 : (inside ? 90 : 235);
            }
        }
        SDL_memset(plane1, format == SDL_PIXELFORMAT_YV12 ? v : u, (size_t)ch_rows * cpitch);
        SDL_memset(plane2, format == SDL_PIXELFORMAT_YV12 ? u : v, (size_t)ch_rows * cpitch);
    } break;
    case SDL_PIXELFORMAT_NV12:
    {
        const int uvpitch = 2 * ((w + 1) / 2);
        const int ch_rows = (h + 1) / 2;
        Uint8 *uv = base + (size_t)h * pitch;
        const Uint8 u = bg ? 220 : 80;
        const Uint8 v = bg ? 90 : 230;
        for (y = 0; y < h; ++y) {
            Uint8 *row = base + (size_t)y * pitch;
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                row[x] = bg ? 70 : (inside ? 90 : 235);
            }
        }
        for (y = 0; y < ch_rows; ++y) {
            Uint8 *row = uv + (size_t)y * uvpitch;
            for (x = 0; x < uvpitch; x += 2) {
                row[x] = u;
                row[x + 1] = v;
            }
        }
    } break;
    case SDL_PIXELFORMAT_I444:
    {
        Uint8 *uplane = base + (size_t)h * pitch;
        Uint8 *vplane = uplane + (size_t)h * pitch;
        for (y = 0; y < h; ++y) {
            Uint8 *yrow = base + (size_t)y * pitch;
            Uint8 *urow = uplane + (size_t)y * pitch;
            Uint8 *vrow = vplane + (size_t)y * pitch;
            for (x = 0; x < w; ++x) {
                const bool inside = !bg && (x >= dx && x < dx + cw && y >= dy && y < dy + ch);
                yrow[x] = bg ? 70 : (inside ? 90 : 235);
                urow[x] = bg ? 220 : (inside ? 80 : 60);
                vrow[x] = bg ? 90 : (inside ? 230 : 60);
            }
        }
    } break;
    default:
        REQUIRE(false);
        break;
    }
}

/* Locking a rectangle that lies partly outside the texture wrote outside of its memory or failed. */
static void partly_outside_texture_locks(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY,
        SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_I444
    };
    static const SDL_Rect rects[] = {
        { -5, 0, 10, 8 },
        { 3, 0, 10, 8 },
        { 0, -5, 8, 10 },
        { 0, 3, 8, 10 },
        { -4, -4, 16, 16 },
        { -3, -3, 8, 8 },
        { 4, 4, 6, 6 }
    };
    static const SDL_Color colors[3] = {
        { 0x14, 0x28, 0xDC, 0xFF },
        { 0xDC, 0x28, 0x1E, 0xFF },
        { 0x1E, 0xE0, 0x1E, 0xFF }
    };
    const SDL_Rect full = { 0, 0, 8, 8 };
    const SDL_FRect dst = { 0.0f, 0.0f, 8.0f, 8.0f };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Palette *palette = SDL_CreatePalette(3);
    int i, j;

    REQUIRE(palette != NULL);
    REQUIRE(SDL_SetPaletteColors(palette, colors, 0, 3));
    REQUIRE(renderer->texture_formats[0] == formats[0]);
    renderer->num_texture_formats = 1;

    RealLockTexture = renderer->LockTexture;
    RealUnlockTexture = renderer->UnlockTexture;
    RealUpdateTexture = renderer->UpdateTexture;
    renderer->LockTexture = CheckInsideLockTexture;
    renderer->UnlockTexture = CountUnlockTexture;
    renderer->UpdateTexture = CheckInsideUpdateTexture;

    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = SDL_CreateTexture(renderer, formats[i], SDL_TEXTUREACCESS_STREAMING, 8, 8);
        const bool is_subsampled_yuv = (formats[i] == SDL_PIXELFORMAT_YUY2 || formats[i] == SDL_PIXELFORMAT_UYVY ||
                                        formats[i] == SDL_PIXELFORMAT_IYUV || formats[i] == SDL_PIXELFORMAT_YV12 ||
                                        formats[i] == SDL_PIXELFORMAT_NV12);
        void *pixels;
        int pitch;

        if (!texture && SDL_ISPIXELFORMAT_FOURCC(formats[i])) {
            continue; /* SDL was built without support for YUV */
        }
        REQUIRE(texture != NULL);
        if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
            REQUIRE(SDL_SetTexturePalette(texture, palette));
        }
        REQUIRE(SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST));

        bad_rect_calls = 0;
        for (j = 0; j < (int)SDL_arraysize(rects); ++j) {
            SDL_Rect clipped;
            SDL_Surface *picture;
            int x, y;

            REQUIRE(SDL_ClipRect(&rects[j], &full, &clipped));

            /* Reset texture to background blue */
            REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
            FillLockedPixels(formats[i], 8, 8, pixels, pitch, 0, 0, 8, 8, true);
            SDL_UnlockTexture(texture);

            /* Lock partly outside and write the whole requested area */
            pixels = NULL;
            pitch = -1;
            REQUIRE(SDL_LockTexture(texture, &rects[j], &pixels, &pitch));
            REQUIRE(pixels != NULL);
            CHECK(pitch >= rects[j].w * SDL_BYTESPERPIXEL(formats[i]));
            FillLockedPixels(formats[i], rects[j].w, rects[j].h, pixels, pitch,
                             clipped.x - rects[j].x, clipped.y - rects[j].y, clipped.w, clipped.h, false);
            SDL_UnlockTexture(texture);
            CHECK_INT(bad_rect_calls, 0);

            /* Render and verify visible pixels were updated and untouched pixels kept background */
            REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
            REQUIRE(SDL_RenderClear(renderer));
            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, &dst));
            picture = SDL_RenderReadPixels(renderer, &full);
            REQUIRE(picture != NULL);

            for (y = 0; y < 8; ++y) {
                for (x = 0; x < 8; ++x) {
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    const bool in_clipped = (x >= clipped.x && x < clipped.x + clipped.w &&
                                             y >= clipped.y && y < clipped.y + clipped.h);
                    REQUIRE(SDL_ReadSurfacePixel(picture, x, y, &r, &g, &b, &a));
                    if (in_clipped) {
                        if (!(r > 150 && g < 100 && b < 80)) {
                            printf("%s rect %d,%d %dx%d at (%d,%d): got rgb(%u,%u,%u), expected red\n",
                                   SDL_GetPixelFormatName(formats[i]), rects[j].x, rects[j].y, rects[j].w, rects[j].h,
                                   x, y, r, g, b);
                        }
                        CHECK(r > 150 && g < 100 && b < 80);
                    } else if (!is_subsampled_yuv || ((x & ~1) != (clipped.x & ~1) && (x & ~1) != ((clipped.x + clipped.w - 1) & ~1) &&
                                                      (y & ~1) != (clipped.y & ~1) && (y & ~1) != ((clipped.y + clipped.h - 1) & ~1))) {
                        if (!(b > 150 && r < 80 && g < 100)) {
                            printf("%s rect %d,%d %dx%d at (%d,%d): got rgb(%u,%u,%u), expected blue\n",
                                   SDL_GetPixelFormatName(formats[i]), rects[j].x, rects[j].y, rects[j].w, rects[j].h,
                                   x, y, r, g, b);
                        }
                        CHECK(b > 150 && r < 80 && g < 100);
                    }
                }
            }
            SDL_DestroySurface(picture);
        }

        /* SDL_LockTextureToSurface() clips by itself and stays correct */
        if (!SDL_ISPIXELFORMAT_FOURCC(formats[i])) {
            SDL_Surface *surface = NULL;
            SDL_Rect clipped;
            SDL_Surface *picture;
            Uint8 r = 0, g = 0, b = 0, a = 0;

            REQUIRE(SDL_ClipRect(&rects[0], &full, &clipped));
            REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
            FillLockedPixels(formats[i], 8, 8, pixels, pitch, 0, 0, 8, 8, true);
            SDL_UnlockTexture(texture);

            REQUIRE(SDL_LockTextureToSurface(texture, &rects[0], &surface));
            REQUIRE(surface != NULL);
            CHECK_INT(surface->w, clipped.w);
            CHECK_INT(surface->h, clipped.h);
            CHECK(texture->locked_outside == NULL);
            FillLockedPixels(formats[i], surface->w, surface->h, surface->pixels, surface->pitch, 0, 0, surface->w, surface->h, false);
            SDL_UnlockTexture(texture);
            CHECK(texture->locked_surface == NULL);

            REQUIRE(SDL_RenderTexture(renderer, texture, NULL, &dst));
            picture = SDL_RenderReadPixels(renderer, &full);
            REQUIRE(picture != NULL);
            REQUIRE(SDL_ReadSurfacePixel(picture, 0, 0, &r, &g, &b, &a));
            CHECK(r > 150 && g < 100 && b < 80);
            REQUIRE(SDL_ReadSurfacePixel(picture, 7, 7, &r, &g, &b, &a));
            CHECK(b > 150 && r < 80 && g < 100);
            SDL_DestroySurface(picture);
        }

        /* An inside rect still takes the direct path without locked_outside */
        if (!SDL_ISPIXELFORMAT_FOURCC(formats[i])) {
            const SDL_Rect inside = { 2, 2, 4, 4 };
            num_locks = num_unlocks = 0;
            REQUIRE(SDL_LockTexture(texture, &inside, &pixels, &pitch));
            CHECK(texture->locked_outside == NULL);
            SDL_UnlockTexture(texture);
            CHECK_INT(num_locks, i < 2 ? 1 : 0);
            CHECK_INT(num_unlocks, num_locks);
        }

        SDL_DestroyTexture(texture);
    }

    SDL_DestroyPalette(palette);
    DestroyRenderer(renderer);
}

static bool (*RealRunCommandQueue)(SDL_Renderer *renderer, SDL_RenderCommand *cmd, void *vertices, size_t vertsize);
static int num_shape_draws, num_other_draws;

/* Checks that only the draw commands of the application use its GPU render state */
static bool CheckGPUStateOfCommands(SDL_Renderer *renderer, SDL_RenderCommand *cmd, void *vertices, size_t vertsize)
{
    const SDL_RenderCommand *command;

    for (command = cmd; command; command = command->next) {
        if (command->command == SDL_RENDERCMD_COPY || command->command == SDL_RENDERCMD_FILL_RECTS) {
            if (command->data.draw.texture == renderer->shape_texture) {
                CHECK(command->data.draw.gpu_render_state == NULL);
                ++num_shape_draws;
            } else {
                CHECK(command->data.draw.gpu_render_state != NULL);
                ++num_other_draws;
            }
        }
    }
    return RealRunCommandQueue(renderer, cmd, vertices, vertsize);
}

/* The window shape was drawn with the shader of the application */
static void window_shape_with_gpu_state(void)
{
    SDL_GPURenderStateCreateInfo info;
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Window *window = SDL_GetRenderWindow(renderer);
    SDL_Surface *shape = SDL_CreateSurface(OUTPUT_SIZE, OUTPUT_SIZE, SDL_PIXELFORMAT_ARGB32);
    SDL_GPURenderState *state;
    int i;

    /* The dummy driver has no transparent windows */
    REQUIRE(shape != NULL);
    renderer->transparent_window = true;
    REQUIRE(SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_SHAPE_POINTER, shape));

    /* Provide a minimal ShaderCommonHeader so SDL_CreateGPURenderState sees uniform slots */
    ShaderCommonHeader fake_shader;
    SDL_zero(fake_shader);
    fake_shader.num_uniform_buffers = MAX_UNIFORM_BUFFERS_PER_STAGE;
    REQUIRE(SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, renderer));
    SDL_zero(info);
    info.fragment_shader = (SDL_GPUShader *)&fake_shader;
    state = SDL_CreateGPURenderState(renderer, &info);
    REQUIRE(state != NULL);
    REQUIRE(SDL_SetGPURenderState(renderer, state));

    RealRunCommandQueue = renderer->RunCommandQueue;
    renderer->RunCommandQueue = CheckGPUStateOfCommands;
    for (i = 1; i <= 2; ++i) {
        REQUIRE(SDL_RenderFillRect(renderer, NULL));
        REQUIRE(SDL_RenderPresent(renderer));
        CHECK_INT(num_shape_draws, i);
        CHECK_INT(num_other_draws, i);
        CHECK(renderer->gpu_render_state == state);
    }
    renderer->RunCommandQueue = RealRunCommandQueue;

    SDL_DestroyGPURenderState(state);
    DestroyRenderer(renderer);
    SDL_DestroySurface(shape);
}

static SDL_Surface *DrawRotated(SDL_Renderer *renderer, SDL_Texture *texture, double angle, SDL_FlipMode flip)
{
    const SDL_FRect dstrect = { 3.0f, 9.0f, 24.0f, 12.0f };
    const SDL_FPoint center = { 10.0f, 7.0f };
    SDL_Surface *picture;

    REQUIRE(SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE));
    REQUIRE(SDL_RenderClear(renderer));
    REQUIRE(SDL_RenderTextureRotated(renderer, texture, NULL, &dstrect, angle, &center, flip));
    picture = SDL_RenderReadPixels(renderer, NULL);
    REQUIRE(picture != NULL);
    return picture;
}

static int CountDifferentPixels(const SDL_Surface *a, const SDL_Surface *b)
{
    int count = 0;
    int x, y;

    REQUIRE(a->w == b->w && a->h == b->h && a->format == b->format);
    REQUIRE(SDL_BYTESPERPIXEL(a->format) == 4);
    for (y = 0; y < a->h; ++y) {
        const Uint32 *row_a = (const Uint32 *)((const Uint8 *)a->pixels + y * a->pitch);
        const Uint32 *row_b = (const Uint32 *)((const Uint8 *)b->pixels + y * b->pitch);
        for (x = 0; x < a->w; ++x) {
            if (row_a[x] != row_b[x]) {
                ++count;
            }
        }
    }
    return count;
}

static bool (*RealQueueGeometry)(SDL_Renderer *renderer, SDL_RenderCommand *cmd, SDL_Texture *texture,
                                 const float *xy, int xy_stride, const SDL_FColor *color, int color_stride, const float *uv, int uv_stride,
                                 int num_vertices, const void *indices, int num_indices, int size_indices,
                                 float scale_x, float scale_y);
static float last_geom_xy[8];
static float last_geom_scale[2];
static int last_geom_dst[12];
static bool last_geom_valid;

static bool CaptureQueueGeometry(SDL_Renderer *renderer, SDL_RenderCommand *cmd, SDL_Texture *texture,
                                 const float *xy, int xy_stride, const SDL_FColor *color, int color_stride, const float *uv, int uv_stride,
                                 int num_vertices, const void *indices, int num_indices, int size_indices,
                                 float scale_x, float scale_y)
{
    int v;
    bool ok;

    last_geom_valid = (num_vertices == 4);
    last_geom_scale[0] = scale_x;
    last_geom_scale[1] = scale_y;
    for (v = 0; v < 4 && v < num_vertices; ++v) {
        const float *p = (const float *)((const char *)xy + v * xy_stride);
        last_geom_xy[v * 2] = p[0];
        last_geom_xy[v * 2 + 1] = p[1];
    }
    ok = RealQueueGeometry(renderer, cmd, texture, xy, xy_stride, color, color_stride, uv, uv_stride,
                           num_vertices, indices, num_indices, size_indices, scale_x, scale_y);
    if (ok && renderer->vertex_data && cmd->data.draw.count == 6) {
        const Uint8 *base = (const Uint8 *)renderer->vertex_data + cmd->data.draw.first;
        for (v = 0; v < 6; ++v) {
            /* GeometryCopyData: SDL_Point src (8B), SDL_Point dst (8B), SDL_Color (4B) = 20B */
            const SDL_Point *dst = (const SDL_Point *)(base + v * 20 + 8);
            last_geom_dst[v * 2] = dst->x;
            last_geom_dst[v * 2 + 1] = dst->y;
        }
    }
    return ok;
}

static void DumpSurfaceStats(const char *label, const SDL_Surface *s)
{
    int non_black = 0;
    int minx = s->w, miny = s->h, maxx = -1, maxy = -1;
    Uint32 first_pixel = 0;
    int first_x = -1, first_y = -1;
    Uint32 hash = 2166136261u;
    int x, y;

    for (y = 0; y < s->h; ++y) {
        const Uint32 *row = (const Uint32 *)((const Uint8 *)s->pixels + y * s->pitch);
        for (x = 0; x < s->w; ++x) {
            const Uint32 px = row[x] & 0x00FFFFFFu;
            hash = (hash ^ row[x]) * 16777619u;
            if (px != 0) {
                if (non_black == 0) {
                    first_pixel = px;
                    first_x = x;
                    first_y = y;
                }
                ++non_black;
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
    }
    printf("  %s: non_black=%d bbox=(%d..%d,%d..%d) first=(%d,%d)=0x%06X hash=0x%08X\n",
           label, non_black, minx, maxx, miny, maxy, first_x, first_y, (unsigned)first_pixel, (unsigned)hash);
}

/* The angle of a texture was converted to float with all of its full turns */
static void rotation_by_many_turns(void)
{
    static const double directions[] = { 0.0, 30.0, 90.0, 135.5, 270.0, 359.75 };
    static const double turns[] = { 1.0, -1.0, 100000.0, -100000.0, 10000000.0, 4294967296.0, -4294967296.0 };
    static const SDL_FlipMode flips[] = { SDL_FLIP_NONE, SDL_FLIP_HORIZONTAL };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Surface *surface = SDL_CreateSurface(24, 12, SDL_PIXELFORMAT_XRGB8888);
    SDL_Texture *texture;
    int i, j, k, x, y;

    REQUIRE(surface != NULL);
    for (y = 0; y < surface->h; ++y) {
        for (x = 0; x < surface->w; ++x) {
            REQUIRE(SDL_WriteSurfacePixel(surface, x, y, (Uint8)(50 + x * 8), (Uint8)(50 + y * 16), 100, SDL_ALPHA_OPAQUE));
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    REQUIRE(texture != NULL);

    /* Renderers without QueueCopyEx() get a rotated texture as triangles */
    for (i = 0; i < 2; ++i) {
        SDL_Surface *last = NULL;

        printf("%s\n", i == 0 ? "with QueueCopyEx()" : "without QueueCopyEx()");
        if (i == 1) {
            renderer->QueueCopyEx = NULL;
            RealQueueGeometry = renderer->QueueGeometry;
            renderer->QueueGeometry = CaptureQueueGeometry;
        }
        for (j = 0; j < (int)(SDL_arraysize(directions) * SDL_arraysize(flips)); ++j) {
            const double direction = directions[j / SDL_arraysize(flips)];
            const SDL_FlipMode flip = flips[j % SDL_arraysize(flips)];
            SDL_Surface *expected;

            last_geom_valid = false;
            expected = DrawRotated(renderer, texture, direction, flip);

            if (last) {
                const int diff = CountDifferentPixels(expected, last);
                if (diff == 0) {
                    printf("j=%d direction=%g flip=%d had 0 different pixels from previous\n", j, direction, (int)flip);
                    DumpSurfaceStats("expected", expected);
                    DumpSurfaceStats("last", last);
                    if (last_geom_valid) {
                        printf("  scale=(%g,%g) xy=(%g,%g) (%g,%g) (%g,%g) (%g,%g)\n",
                               last_geom_scale[0], last_geom_scale[1],
                               last_geom_xy[0], last_geom_xy[1], last_geom_xy[2], last_geom_xy[3],
                               last_geom_xy[4], last_geom_xy[5], last_geom_xy[6], last_geom_xy[7]);
                        printf("  sw_dst=(%d,%d) (%d,%d) (%d,%d) | (%d,%d) (%d,%d) (%d,%d)\n",
                               last_geom_dst[0], last_geom_dst[1], last_geom_dst[2], last_geom_dst[3],
                               last_geom_dst[4], last_geom_dst[5], last_geom_dst[6], last_geom_dst[7],
                               last_geom_dst[8], last_geom_dst[9], last_geom_dst[10], last_geom_dst[11]);
                    }
                }
                CHECK(diff > 0);
            }
            for (k = 0; k < (int)SDL_arraysize(turns); ++k) {
                SDL_Surface *picture = DrawRotated(renderer, texture, direction + 360.0 * turns[k], flip);
                const int different = CountDifferentPixels(picture, expected);

                if (different != 0) {
                    printf("%g degrees and %.0f turns with flip %d:\n", direction, turns[k], (int)flip);
                }
                CHECK_INT(different, 0);
                SDL_DestroySurface(picture);
            }
            SDL_DestroySurface(last);
            last = expected;
        }
        SDL_DestroySurface(last);
        if (i == 1) {
            renderer->QueueGeometry = RealQueueGeometry;
        }
    }

    SDL_DestroyTexture(texture);
    SDL_DestroySurface(surface);
    DestroyRenderer(renderer);
}

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "vsync_of_window_surface", vsync_of_window_surface },
        { "uniforms_without_memory", uniforms_without_memory },
        { "destroy_current_gpu_state", destroy_current_gpu_state },
        { "failed_render_target", failed_render_target },
        { "failed_texture_update", failed_texture_update },
        { "empty_texture_locks", empty_texture_locks },
        { "partly_outside_texture_locks", partly_outside_texture_locks },
        { "window_shape_with_gpu_state", window_shape_with_gpu_state },
        { "rotation_by_many_turns", rotation_by_many_turns },
        { NULL, NULL }
    };
    return RunRegressionCases(argc, argv, cases);
}
