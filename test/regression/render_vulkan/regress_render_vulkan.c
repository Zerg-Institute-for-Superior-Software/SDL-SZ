/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vulkan renderer on a Vulkan driver that draws nothing */
#include "SDL_internal.h"

#include "regression.h"

#include "../../testautomation_memory.h"
#include "fake_render_vulkan.h"

static SDL_Renderer *CreateRenderer(void)
{
    return CreateRendererWithDriver("vulkan");
}

/* Draws in the same frame must keep their vertices if a texture update flushes the first one */
static void draws_around_texture_update(void)
{
    static const Uint32 pixels[4 * 4];
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
    int frame, i;

    /* The number of updates changes between the frames */
    for (frame = 0; frame < 4; ++frame) {
        fake_render.num_draws = 0;
        for (i = 0; i <= frame; ++i) {
            DrawRect(renderer, texture, 10.0f * frame, 1.0f + i);
            CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
        }
        DrawRect(renderer, texture, 10.0f * frame, 1.0f + i);
        CHECK(SDL_RenderPresent(renderer));

        CHECK_INT(fake_render.num_draws, frame + 2);
        for (i = 0; i < fake_render.num_draws; ++i) {
            CHECK_INT(fake_render.draws[i].position[0], 10 * frame);
            CHECK_INT(fake_render.draws[i].position[1], 1 + i);
        }
    }

    DestroyRenderer(renderer);
}

/* Frames that the queue hasn't finished yet must keep their vertices when the next one is drawn */
static void draws_of_unfinished_frames(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int frame, run;

    for (run = 0; run < 2; ++run) {
        fake_queue.busy = (run == 1);
        fake_render.num_draws = 0;
        for (frame = 0; frame < 12; ++frame) {
            /* Some frames replace a vertex buffer with a larger one */
            if (frame == 2 || frame == 9) {
                DrawLargeGeometry(renderer, 1.0f + frame, 2.0f);
            } else {
                DrawRect(renderer, NULL, 1.0f + frame, 2.0f);
            }
            CHECK(SDL_RenderPresent(renderer));
        }
        CHECK(fake_queue.busy == (fake_queue.num_submissions > 1));
        fake_vkQueueWaitIdle(VK_NULL_HANDLE);

        CHECK_INT(fake_render.num_draws, 12);
        for (frame = 0; frame < 12; ++frame) {
            CHECK_INT(fake_render.draws[frame].position[0], 1 + frame);
        }
    }

    DestroyRenderer(renderer);
}

/* If a frame can't be presented, the queue still works on it, and the next frame must not touch what it uses */
static void failed_present(void)
{
    static const Uint32 pixels[4 * 4];
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
    const int num_images = (int)SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_VULKAN_SWAPCHAIN_IMAGE_COUNT_NUMBER, 0);
    int run, frame;

    for (run = 0; run < 2; ++run) {
        int num_failures = 0;

        fake_queue.busy = (run == 1);
        fake_queue.num_presents = 0;
        fake_render.num_draws = 0;
        for (frame = 0; frame < 16; ++frame) {
            const bool fails = (frame == 2 || (frame >= 5 && frame < 9) || frame == 11 || frame == 13);

            /* What comes first after a failed frame isn't always a draw */
            if (frame == 6) {
                CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
            } else if (frame == 12) {
                SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
                CHECK(surface != NULL);
                SDL_DestroySurface(surface);
            } else if (frame == 14) {
                CHECK(SDL_SetRenderVSync(renderer, run == 0)); /* this needs a new swapchain */
            }
            DrawRect(renderer, texture, 1.0f + frame, 2.0f);
            if (frame == 7) {
                CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
            }

            SDL_ClearError();
            fake.failing_function = fails ? "vkQueuePresentKHR" : NULL;
            SDL_RenderPresent(renderer);
            fake.failing_function = NULL;
            CHECK((SDL_strstr(SDL_GetError(), "vkQueuePresentKHR") != NULL) == fails);
            if (fails) {
                ++num_failures;
            }
            CHECK_INT(fake_queue.num_presents, frame + 1 - num_failures);
            CHECK(fake_queue.num_submissions < num_images);
        }
        fake_vkQueueWaitIdle(VK_NULL_HANDLE);

        CHECK_INT(fake_render.num_draws, 16);
        for (frame = 0; frame < 16; ++frame) {
            CHECK_INT(fake_render.draws[frame].position[0], 1 + frame);
        }
    }
    fake_queue.busy = false;

    DestroyRenderer(renderer);
}

static void FillStackWithGarbage(void)
{
    volatile Uint8 garbage[32 * 1024];
    size_t i;
    for (i = 0; i < sizeof(garbage); ++i) {
        garbage[i] = 0xA5;
    }
}

/* A volatile pointer, so that this isn't inlined */
static void (*volatile fill_stack_with_garbage)(void) = FillStackWithGarbage;

/* Every draw needs its own shader constants, and all of them don't fit into the first buffer for them */
static void DrawWithManyConstants(SDL_Renderer *renderer)
{
    int i;
    for (i = 0; i < 400; ++i) {
        CHECK(SDL_SetRenderColorScale(renderer, 1.0f + i % 2));
        DrawRect(renderer, NULL, 1.0f, 2.0f);
    }
}

/* If there is no memory for more shader constants, only memory that was allocated may be freed */
static void out_of_memory_constants(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i;
    bool failed = true;

    for (i = 0; i < 20 && failed; ++i) {
        DrawWithManyConstants(renderer);
        fake.failing_function = "vkAllocateMemory";
        fake.failing_after = i;
        fill_stack_with_garbage();
        SDL_ClearError();
        SDL_FlushRenderer(renderer);
        failed = (SDL_strstr(SDL_GetError(), "vkAllocateMemory") != NULL);
        fake.failing_function = NULL;
        CHECK_INT(fake.num_errors, 0);

        fake.num_draws = 0;
        DrawWithManyConstants(renderer);
        CHECK(SDL_RenderPresent(renderer));
        CHECK_INT(fake.num_draws, 400);

        /* Start again with one buffer for the constants */
        SDL_DestroyRenderer(renderer);
        renderer = SDL_CreateRenderer(window, "vulkan");
        REQUIRE(renderer != NULL);
    }
    CHECK(!failed && i > 1);

    DestroyRenderer(renderer);
}

static void out_of_memory_read_pixels(void)
{
    static const char *const functions[] = { "vkCreateBuffer", "vkAllocateMemory", "vkBindBufferMemory", "vkMapMemory" };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Surface *surface;
    int i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        CHECK(SDL_RenderClear(renderer));
        CHECK(SDL_FlushRenderer(renderer));
        fake.failing_function = functions[i];
        fill_stack_with_garbage();
        surface = SDL_RenderReadPixels(renderer, NULL);
        fake.failing_function = NULL;
        CHECK(surface == NULL);
        CHECK_INT(fake.num_errors, 0);

        surface = SDL_RenderReadPixels(renderer, NULL);
        CHECK(surface != NULL);
        SDL_DestroySurface(surface);
    }

    DestroyRenderer(renderer);
}

/* Fills an area of a planar YUV texture, and checks what the driver copies to the images. With a pitch of 0, this
 * locks the texture.
 */
static void CheckPlanarUpload(SDL_Renderer *renderer, SDL_Texture *texture, int x, int y, int w, int h, int pitch)
{
    static const char *const image_properties[] = {
        SDL_PROP_TEXTURE_VULKAN_TEXTURE_NUMBER,
        SDL_PROP_TEXTURE_VULKAN_TEXTURE_U_NUMBER,
        SDL_PROP_TEXTURE_VULKAN_TEXTURE_V_NUMBER
    };
    const SDL_PropertiesID props = SDL_GetTextureProperties(texture);
    const int bpp = SDL_BYTESPERPIXEL(texture->format);
    const bool subsampled = (texture->format != SDL_PIXELFORMAT_I444 && texture->format != SDL_PIXELFORMAT_I4FL);
    const bool lock = (pitch == 0);
    const SDL_Rect rect = { x, y, w, h };
    void *pixels = NULL;
    Uint8 *row;
    int i, j, k;

    if (lock) {
        CHECK(SDL_LockTexture(texture, &rect, &pixels, &pitch));
    } else {
        /* A larger area than the planes need would hide reads behind them */
        const int chroma_size = subsampled ? ((pitch / bpp + 1) / 2) * bpp * ((h + 1) / 2) : pitch * h;
        pixels = SDL_malloc(pitch * h + 2 * chroma_size);
    }
    REQUIRE(pixels != NULL);

    /* The planes follow each other, YV12 has V before U */
    row = (Uint8 *)pixels;
    for (i = 0; i < 3; ++i) {
        const int plane = (i > 0 && texture->format == SDL_PIXELFORMAT_YV12) ? 3 - i : i;
        const bool chroma = (i > 0 && subsampled);
        const int plane_w = chroma ? (w + 1) / 2 : w;
        const int plane_h = chroma ? (h + 1) / 2 : h;
        const int plane_pitch = chroma ? ((pitch / bpp + 1) / 2) * bpp : pitch;
        for (j = 0; j < plane_h; ++j) {
            for (k = 0; k < plane_w * bpp; ++k) {
                row[k] = GetPlaneByte(plane, k, j);
            }
            row += plane_pitch;
        }
    }

    fake_render.num_uploads = 0;
    if (lock) {
        SDL_UnlockTexture(texture);
    } else {
        CHECK(SDL_UpdateTexture(texture, &rect, pixels, pitch));
        SDL_free(pixels);
    }

    CHECK_INT(fake_render.num_uploads, 3);
    for (i = 0; i < 3; ++i) {
        const Uint64 image = (Uint64)SDL_GetNumberProperty(props, image_properties[i], 0);
        const bool chroma = (i > 0 && subsampled);
        const int divisor = chroma ? 2 : 1;
        const FakeUpload *upload = NULL;
        int wrong = 0;

        for (j = 0; j < 3; ++j) {
            if (fake_render.uploads[j].image && FAKE_HANDLE(fake_render.uploads[j].image) == image) {
                upload = &fake_render.uploads[j];
            }
        }
        REQUIRE(upload != NULL);
        CHECK_INT(upload->offset.x, x / divisor);
        CHECK_INT(upload->offset.y, y / divisor);
        CHECK_INT(upload->extent.width, (w + divisor - 1) / divisor);
        CHECK_INT(upload->extent.height, (h + divisor - 1) / divisor);
        for (j = 0; j < (int)upload->extent.height; ++j) {
            for (k = 0; k < (int)upload->extent.width * bpp; ++k) {
                if (upload->pixels[j * upload->extent.width * bpp + k] != GetPlaneByte(i, k, j)) {
                    ++wrong;
                }
            }
        }
        if (wrong) {
            printf("%s, %dx%d, plane %d:\n", SDL_GetPixelFormatName(texture->format), w, h, i);
        }
        CHECK_INT(wrong, 0);
    }
}

/* All planes of a YUV texture must reach their images */
static void update_planar_texture(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I4FL
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const int bpp = SDL_BYTESPERPIXEL(formats[i]);
        SDL_Texture *texture = CreatePlanarTexture(renderer, formats[i], 16, 10);
        CheckPlanarUpload(renderer, texture, 0, 0, 16, 10, 16 * bpp);
        CheckPlanarUpload(renderer, texture, 0, 0, 16, 10, 19 * bpp);
        CheckPlanarUpload(renderer, texture, 2, 4, 7, 5, 7 * bpp);
        CheckPlanarUpload(renderer, texture, 0, 0, 16, 10, 0);
        SDL_DestroyTexture(texture);

        texture = CreatePlanarTexture(renderer, formats[i], 13, 9);
        CheckPlanarUpload(renderer, texture, 0, 0, 13, 9, 13 * bpp);
        CheckPlanarUpload(renderer, texture, 0, 0, 13, 9, 0);
        SDL_DestroyTexture(texture);
    }

    DestroyRenderer(renderer);
}

static void lock_part_of_yuv_texture(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    CheckLockedPartsOfYUVTextures(renderer);
    DestroyRenderer(renderer);
}

/* If there is no memory for the vertices, the draws fail, and later ones work again */
static void out_of_memory_vertices(void)
{
    static const char *const functions[] = { "vkCreateBuffer", "vkAllocateMemory", "vkBindBufferMemory", "vkMapMemory" };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));

        DrawLargeGeometry(renderer, 3.0f, 4.0f);
        fake.failing_function = functions[i];
        SDL_ClearError();
        CHECK(!SDL_FlushRenderer(renderer));
        CHECK(SDL_strstr(SDL_GetError(), functions[i]) != NULL);
        fake.failing_function = NULL;

        fake_render.num_draws = 0;
        DrawRect(renderer, NULL, 5.0f, 6.0f);
        CHECK(SDL_FlushRenderer(renderer));
        DrawLargeGeometry(renderer, 7.0f, 8.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake_render.num_draws, 2);
        CHECK_INT(fake_render.draws[0].position[0], 5);
        CHECK_INT(fake_render.draws[1].position[0], 7);
        CHECK(SDL_RenderPresent(renderer));

        /* Start again with small vertex buffers */
        SDL_DestroyRenderer(renderer);
        renderer = SDL_CreateRenderer(window, "vulkan");
        REQUIRE(renderer != NULL);
    }

    DestroyRenderer(renderer);
}

/* Returns the image of the last render pass */
static Uint64 GetTargetImage(void)
{
    const FakeObject *view = NULL;
    if (fake.framebuffer) {
        view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(fake.framebuffer->attachments[0]));
    }
    REQUIRE(view != NULL);
    return FAKE_HANDLE(view->image);
}

/* As long as the window is minimized, a new swapchain can't be created */
static void LoseSwapchain(SDL_Renderer *renderer, int vsync)
{
    fake_queue.minimized = true;
    CHECK(SDL_SetRenderVSync(renderer, vsync));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(!SDL_FlushRenderer(renderer));
}

/* An old render target must not be used any more, also if it's replaced or destroyed while there is no swapchain */
static void render_target_without_swapchain(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < 3; ++i) {
        SDL_Texture *target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
        const Uint64 image = (Uint64)SDL_GetNumberProperty(SDL_GetTextureProperties(target), SDL_PROP_TEXTURE_VULKAN_TEXTURE_NUMBER, 0);

        CHECK(SDL_SetRenderTarget(renderer, target));
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK(GetTargetImage() == image);

        LoseSwapchain(renderer, (i + 1) % 2);
        if (i != 1) {
            CHECK(!SDL_SetRenderTarget(renderer, NULL));
        }
        if (i != 0) {
            SDL_DestroyTexture(target);
        }
        fake_queue.minimized = false;

        fake.num_draws = 0;
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake.num_draws, 1);
        CHECK_INT(fake.num_errors, 0);
        {
            const Uint64 drawn_image = GetTargetImage();
            const FakeObject *drawn_obj = FakeFind(VK_OBJECT_TYPE_IMAGE, drawn_image);
            CHECK(drawn_obj != NULL && drawn_obj->owner != NULL && drawn_obj->owner->type == VK_OBJECT_TYPE_SWAPCHAIN_KHR);
            if (i == 0) {
                CHECK(drawn_image != image);
            }
        }
        if (i == 0) {
            DrawRect(renderer, target, 1.0f, 2.0f);
            CHECK(SDL_FlushRenderer(renderer));
            SDL_DestroyTexture(target);
        }
        CHECK(SDL_RenderPresent(renderer));
    }

    DestroyRenderer(renderer);
}

static int GetNumEvents(SDL_EventType type)
{
    SDL_Event event;
    int count = 0;
    while (SDL_PollEvent(&event)) {
        if (event.type == type) {
            ++count;
        }
    }
    return count;
}

/* Presents a frame, and lets the driver report a lost device */
static void LoseDevice(SDL_Renderer *renderer)
{
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    fake_render.lose_device = true;
    SDL_RenderPresent(renderer);
    CHECK(!fake_render.lose_device);
    CHECK_INT(GetNumEvents(SDL_EVENT_RENDER_DEVICE_RESET), 1);
}

/* If no image can be acquired for the next frame, SDL must not draw to the old one, but try it again */
static void failed_acquire(void)
{
    static const Uint32 pixels[4 * 4];
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
    SDL_Texture *target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
    SDL_Surface *surface;
    int positions[32];
    int run, frame, i;

    for (run = 0; run < 2; ++run) {
        int num_expected = 0;
        int num_lost = 0;

        fake_queue.busy = (run == 1);
        fake_queue.num_presents = 0;
        fake_render.num_draws = 0;
        for (frame = 0; frame < 20; ++frame) {
            /* In these frames, it doesn't work the second time either */
            const bool lost = (frame == 11 || frame == 12 || frame == 15);

            if (lost) {
                fake_queue.acquire_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
            }

            /* What comes first after the failure isn't always a draw to the window */
            if (frame == 3 || frame == 12) {
                CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * sizeof(*pixels)));
            } else if (frame == 5 || frame == 11) {
                surface = SDL_RenderReadPixels(renderer, NULL);
                CHECK((surface != NULL) == !lost);
                SDL_DestroySurface(surface);
                if (lost) {
                    fake_queue.acquire_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
                }
            } else if (frame == 7 || frame == 15) {
                CHECK(SDL_SetRenderTarget(renderer, target));
                DrawRect(renderer, NULL, 1.0f, 100.0f + frame);
                positions[num_expected++] = 100 + frame;
                CHECK(SDL_SetRenderTarget(renderer, NULL));
            } else if (frame == 9) {
                CHECK(SDL_SetRenderVSync(renderer, run == 0)); /* this needs a new swapchain */
            } else if (frame == 10) {
                CHECK(SDL_SetRenderVSync(renderer, run != 0));
                fake_queue.acquire_result = VK_ERROR_OUT_OF_DEVICE_MEMORY; /* the first image of the swapchain */
            }
            DrawRect(renderer, texture, 1.0f, 1.0f + frame);

            SDL_ClearError();
            CHECK(SDL_FlushRenderer(renderer) == !lost);
            if (lost) {
                CHECK(SDL_strstr(SDL_GetError(), "vkAcquireNextImageKHR") != NULL);
                CHECK(!renderer->RenderPresent(renderer)); /* SDL_RenderPresent() has to know this to simulate vsync */
                ++num_lost;
            } else {
                positions[num_expected++] = 1 + frame;
            }

            if (frame == 1) {
                fake_queue.acquire_result = VK_SUBOPTIMAL_KHR; /* this isn't a failure */
            } else if (frame == 16) {
                window->flags |= SDL_WINDOW_MINIMIZED;
                fake_queue.acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
            } else if (frame % 2 == 0) {
                fake_queue.acquire_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
            }
            CHECK(SDL_RenderPresent(renderer));
            fake_queue.acquire_result = VK_SUCCESS;
            window->flags &= ~SDL_WINDOW_MINIMIZED;
            CHECK_INT(fake_queue.num_presents, frame + 1 - num_lost);
            CHECK_INT(fake.num_errors, 0);
        }
        fake_vkQueueWaitIdle(VK_NULL_HANDLE);

        CHECK_INT(fake_render.num_draws, num_expected);
        for (i = 0; i < num_expected; ++i) {
            CHECK_INT(fake_render.draws[i].position[1], positions[i]);
        }
    }
    fake_queue.busy = false;

    /* A lost device is noticed here too */
    fake_queue.acquire_result = VK_ERROR_DEVICE_LOST;
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    fake_queue.acquire_result = VK_ERROR_DEVICE_LOST;
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(!SDL_FlushRenderer(renderer));
    CHECK_INT(GetNumEvents(SDL_EVENT_RENDER_DEVICE_RESET), 1);
    for (i = 0; i < 3; ++i) {
        fake_queue.num_presents = 0;
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_RenderPresent(renderer));
        CHECK_INT(fake_queue.num_presents, 1);
    }

    DestroyRenderer(renderer);
}

/* An application must be able to add semaphores to the frames of the new device */
static void semaphores_after_device_lost(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i, j;

    for (i = 0; i < 3; ++i) {
        const int num_semaphores = 3 - i;
        VkSemaphore semaphores[6];
        const VkDevice device = (VkDevice)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_VULKAN_DEVICE_POINTER, NULL);

        for (j = 0; j < 2 * num_semaphores; ++j) {
            CHECK_INT(fake_vkCreateSemaphore(device, NULL, NULL, &semaphores[j]), VK_SUCCESS);
        }
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        for (j = 0; j < num_semaphores; ++j) {
            FakeSignalSemaphore(semaphores[2 * j], true);
            CHECK(SDL_AddVulkanRenderSemaphores(renderer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, (Sint64)FAKE_HANDLE(semaphores[2 * j]), (Sint64)FAKE_HANDLE(semaphores[2 * j + 1])));
        }
        CHECK(SDL_RenderPresent(renderer));

        /* The renderer adds its own two semaphores */
        CHECK_INT(fake_render.num_wait_semaphores, num_semaphores + 1);
        CHECK_INT(fake_render.num_signal_semaphores, num_semaphores + 1);
        for (j = 0; j < 2 * num_semaphores; ++j) {
            fake_vkDestroySemaphore(device, semaphores[j], NULL);
        }
        LoseDevice(renderer);
    }

    DestroyRenderer(renderer);
}

/* A texture from before the reset has no image any more */
static void render_target_after_device_lost(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *old_target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
    SDL_Texture *target;

    CHECK(SDL_SetRenderTarget(renderer, old_target));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    LoseDevice(renderer);

    SDL_ClearError();
    CHECK(!SDL_SetRenderTarget(renderer, old_target));
    CHECK(SDL_strcmp(SDL_GetError(), "Texture is not currently available") == 0);
    CHECK(SDL_SetRenderTarget(renderer, NULL));

    /* A new texture works */
    target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
    fake.num_draws = 0;
    CHECK(SDL_SetRenderTarget(renderer, target));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_FlushRenderer(renderer));
    CHECK(GetTargetImage() == (Uint64)SDL_GetNumberProperty(SDL_GetTextureProperties(target), SDL_PROP_TEXTURE_VULKAN_TEXTURE_NUMBER, 0));
    CHECK(SDL_SetRenderTarget(renderer, NULL));
    DrawRect(renderer, target, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    CHECK_INT(fake.num_draws, 2);

    DestroyRenderer(renderer);
}

/* If the device is lost for good, nothing may be created on it any more */
static void palette_without_device(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, 4, 4);
    SDL_Palette *palettes[2];
    int i;

    for (i = 0; i < SDL_arraysize(palettes); ++i) {
        palettes[i] = SDL_CreatePalette(256);
        REQUIRE(palettes[i] != NULL);
    }
    CHECK(SDL_SetTexturePalette(texture, palettes[0]));
    DrawRect(renderer, texture, 1.0f, 2.0f);
    fake_render.lose_device = true;
    fake.failing_function = "vkCreateDevice";
    SDL_RenderPresent(renderer);
    fake.failing_function = NULL;
    CHECK_INT(GetNumEvents(SDL_EVENT_RENDER_DEVICE_LOST), 1);
    CHECK(fake.objects == NULL);

    SDL_ClearError();
    CHECK(!SDL_SetTexturePalette(texture, palettes[1]));
    CHECK(SDL_strcmp(SDL_GetError(), "Device lost and couldn't be recovered") == 0);
    CHECK(fake.objects == NULL);

    for (i = 0; i < SDL_arraysize(palettes); ++i) {
        SDL_DestroyPalette(palettes[i]);
    }
    DestroyRenderer(renderer);
}

/* Memory functions that count the blocks that aren't freed */
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static SDL_AtomicInt num_allocations;

static void *CountAllocation(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingMalloc(size_t size)
{
    return CountAllocation(original_malloc(size));
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    return CountAllocation(original_calloc(nmemb, size));
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    return mem ? original_realloc(mem, size) : CountAllocation(original_realloc(NULL, size));
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    original_free(mem);
}

/* A renderer must free all of its memory */
static void renderer_memory(void)
{
    SDL_Renderer *renderer;
    int i, j, num_kept_allocations = 0;

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
    renderer = CreateRenderer();
    SDL_DestroyRenderer(renderer);
    for (i = 0; i < 5; ++i) {
        for (j = 0; j < 3; ++j) {
            if (j == 1) {
                fake.failing_function = "vkCreateDevice";
            }
            renderer = SDL_CreateRenderer(window, "vulkan");
            fake.failing_function = NULL;
            CHECK((renderer != NULL) == (j != 1));
            if (j == 2) {
                /* The device is lost, and there is no new one */
                DrawRect(renderer, NULL, 1.0f, 2.0f);
                fake_render.lose_device = true;
                fake.failing_function = "vkCreateDevice";
                SDL_RenderPresent(renderer);
                fake.failing_function = NULL;
                CHECK_INT(GetNumEvents(SDL_EVENT_RENDER_DEVICE_LOST), 1);
            }
            SDL_DestroyRenderer(renderer);
            CHECK(fake.objects == NULL);
        }
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        /* Other parts of SDL can keep memory that they need only once */
        if (i == 1) {
            num_kept_allocations = SDL_GetAtomicInt(&num_allocations);
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), num_kept_allocations);

    renderer = SDL_CreateRenderer(window, "vulkan");
    REQUIRE(renderer != NULL);
    DestroyRenderer(renderer);
}

/* A renderer that can't be created must free everything, without a crash */
static void out_of_memory_create(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    const SDL_PropertiesID props = SDL_CreateProperties();
    bool failed = true;
    int i;

    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "vulkan");

    SDL_DestroyRenderer(renderer);
    fake.failing_function = "vkCreateDescriptorPool";
    CHECK(SDL_CreateRenderer(window, "vulkan") == NULL);
    fake.failing_function = NULL;
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree);
    for (i = 0; failed; ++i) {
        const int num_kept_allocations = SDL_GetAtomicInt(&num_allocations);

        FailAllocation(i);
        renderer = SDL_CreateRendererWithProperties(props);
        failed = RestoreAllocations();
        CHECK(renderer != NULL || failed);
        if (renderer) {
            DrawRect(renderer, NULL, 1.0f, 2.0f);
            CHECK(SDL_RenderPresent(renderer));
            SDL_DestroyRenderer(renderer);
        }
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);
        CHECK(SDL_GetAtomicInt(&num_allocations) <= num_kept_allocations);
    }
    SDL_DestroyProperties(props);

    renderer = SDL_CreateRenderer(window, "vulkan");
    REQUIRE(renderer != NULL);
    DestroyRenderer(renderer);
}

/* The renderer can't draw if the swapchain can't be recreated, but it must not crash */
static void out_of_memory_swapchain(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    bool failed = true;
    int i;

    for (i = 0; failed; ++i) {
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_RenderPresent(renderer));

        CHECK(SDL_SetRenderVSync(renderer, 1));
        CHECK(SDL_SetRenderVSync(renderer, 0));
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        FailAllocation(i);
        SDL_FlushRenderer(renderer);
        failed = RestoreAllocations();
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer) || failed);
        CHECK(SDL_RenderPresent(renderer) || failed);
        SDL_DestroyRenderer(renderer);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);

        renderer = SDL_CreateRenderer(window, "vulkan");
        REQUIRE(renderer != NULL);
    }
    CHECK(i > 10);

    DestroyRenderer(renderer);
}

/* If the arrays of buffers and descriptor pools can't grow, only some draws are missing */
static void out_of_memory_draws(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    bool failed = true;
    int i;

    for (i = 0; failed; ++i) {
        fake_render.max_descriptor_sets = 50;
        DrawWithManyConstants(renderer);
        FailAllocation(i);
        SDL_FlushRenderer(renderer);
        failed = RestoreAllocations();
        CHECK_INT(fake.num_errors, 0);

        fake.num_draws = 0;
        DrawWithManyConstants(renderer);
        CHECK(SDL_RenderPresent(renderer));
        CHECK_INT(fake.num_draws, 400);
        SDL_DestroyRenderer(renderer);
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.num_errors, 0);

        renderer = SDL_CreateRenderer(window, "vulkan");
        REQUIRE(renderer != NULL);
    }
    CHECK(i > 8);

    DestroyRenderer(renderer);
}

/* With VSync enabled, vkAcquireNextImageKHR must not spin-wait with UINT64_MAX when
 * an image isn't ready yet, and must pace via VK_KHR_present_wait when available. */
static void vsync_acquire_avoids_busy_spin(void)
{
    SDL_Renderer *renderer;
    Uint64 start_ns, elapsed_ns;
    int frame;

    /* Path 1: Driver without VK_KHR_present_wait returning VK_NOT_READY under VSync */
    fake.enable_present_wait = false;
    renderer = CreateRenderer();
    CHECK(SDL_SetRenderVSync(renderer, 1));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));

    fake_queue.num_acquire_calls = 0;
    fake_queue.last_acquire_timeout = UINT64_MAX;
    fake_queue.acquire_not_ready_count = 3;
    start_ns = SDL_GetTicksNS();
    DrawRect(renderer, NULL, 2.0f, 3.0f);
    CHECK(SDL_RenderPresent(renderer));
    elapsed_ns = SDL_GetTicksNS() - start_ns;

    CHECK_INT(fake_queue.acquire_not_ready_count, 0);
    CHECK_INT(fake_queue.num_acquire_calls, 4);
    CHECK(fake_queue.last_acquire_timeout == 0);
    CHECK(elapsed_ns >= 1000000); /* slept during backoff instead of busy-spinning */
    CHECK_INT(fake.num_errors, 0);
    DestroyRenderer(renderer);

    /* Path 2: Driver exposing VK_KHR_present_id + VK_KHR_present_wait */
    SDL_zero(fake);
    SDL_zero(fake_queue);
    SDL_zero(fake_render);
    fake.enable_present_wait = true;
    renderer = CreateRenderer();
    CHECK(SDL_SetRenderVSync(renderer, 1));
    for (frame = 0; frame < 4; ++frame) {
        DrawRect(renderer, NULL, (float)frame, 1.0f);
        CHECK(SDL_RenderPresent(renderer));
    }
    CHECK_INT((int)fake_queue.last_present_id, 4);
    CHECK(fake_queue.num_present_waits >= 3);
    CHECK_INT((int)fake_queue.last_waited_present_id, 3);
    CHECK(fake_queue.last_acquire_timeout == 0);
    CHECK_INT(fake.num_errors, 0);
    DestroyRenderer(renderer);
}

/* During live window resize, the Vulkan renderer must recreate its swapchain to the
 * current window pixel dimensions before drawing even when the app's event watch runs
 * before SDL_RendererEventWatch, and without redundant double recreation. */
typedef struct VulkanLiveResizeCtx
{
    SDL_Renderer *renderer;
    int callback_draws;
    int mismatched_extents;
} VulkanLiveResizeCtx;

static bool SDLCALL VulkanLiveResizeWatch(void *userdata, SDL_Event *event)
{
    VulkanLiveResizeCtx *ctx = (VulkanLiveResizeCtx *)userdata;
    if ((event->type == SDL_EVENT_WINDOW_RESIZED || event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) &&
        ctx->renderer && event->window.windowID == SDL_GetWindowID(window)) {
        int cur_w = 0, cur_h = 0;
        SDL_GetWindowSizeInPixels(window, &cur_w, &cur_h);
        DrawRect(ctx->renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_RenderPresent(ctx->renderer));
        if (fake_queue.last_swapchain_extent.width != (uint32_t)cur_w ||
            fake_queue.last_swapchain_extent.height != (uint32_t)cur_h) {
            ++ctx->mismatched_extents;
        }
        ++ctx->callback_draws;
    }
    return true;
}

static void live_resize_recreates_swapchain_before_draw(void)
{
    static const int sizes[][2] = { { 120, 80 }, { 200, 150 }, { 90, 70 }, { 160, 110 } };
    VulkanLiveResizeCtx ctx;
    SDL_Renderer *renderer;
    int initial_swapchains;
    int i;

    SDL_zero(ctx);
    FakeRender_Init();
    window = SDL_CreateWindow("live_resize_vulkan", 64, 64, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    REQUIRE(SDL_AddEventWatch(VulkanLiveResizeWatch, &ctx));

    renderer = SDL_CreateRenderer(window, "vulkan");
    REQUIRE(renderer != NULL);
    ctx.renderer = renderer;
    initial_swapchains = fake_queue.num_new_swapchains;

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        REQUIRE(SDL_SetWindowSize(window, sizes[i][0], sizes[i][1]));
        CHECK_INT((int)fake_queue.last_swapchain_extent.width, sizes[i][0]);
        CHECK_INT((int)fake_queue.last_swapchain_extent.height, sizes[i][1]);
    }
    CHECK(ctx.callback_draws >= (int)SDL_arraysize(sizes));
    CHECK_INT(ctx.mismatched_extents, 0);
    CHECK_INT(fake_queue.num_new_swapchains - initial_swapchains, (int)SDL_arraysize(sizes));

    SDL_RemoveEventWatch(VulkanLiveResizeWatch, &ctx);
    DestroyRenderer(renderer);
}

/* Clamped surface maxImageExtent and failed presents under VK_KHR_present_wait must neither
 * cause infinite swapchain recreation loops nor call vkWaitForPresentKHR on failed IDs (#12/#44). */
static void clamped_extent_and_failed_present_wait(void)
{
    SDL_Renderer *renderer;
    int initial_swapchains;

    FakeRender_Init();
    fake.enable_present_wait = true;
    fake_queue.max_extent_clamp = 48;
    window = SDL_CreateWindow("clamped_vulkan", 64, 64, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, "vulkan");
    REQUIRE(renderer != NULL);
    CHECK(SDL_SetRenderVSync(renderer, 1));

    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    initial_swapchains = fake_queue.num_new_swapchains;

    /* Repeated presents with clamped 48x48 swapchain on a 64x64 window must not recreate swapchain */
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    CHECK_INT(fake_queue.num_new_swapchains, initial_swapchains);

    /* Failed present (OUT_OF_DATE) must not record lastPresentedId or call vkWaitForPresentKHR on it */
    fake_queue.present_result = VK_ERROR_OUT_OF_DATE_KHR;
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    CHECK_INT(fake_queue.num_new_swapchains, initial_swapchains + 1);
    CHECK_INT(fake.num_errors, 0);

    DestroyRenderer(renderer);
}

static const RegressionCase cases[] = {
    { "draws_around_texture_update", draws_around_texture_update },
    { "out_of_memory_vertices", out_of_memory_vertices },
    { "draws_of_unfinished_frames", draws_of_unfinished_frames },
    { "failed_present", failed_present },
    { "failed_acquire", failed_acquire },
    { "out_of_memory_constants", out_of_memory_constants },
    { "out_of_memory_read_pixels", out_of_memory_read_pixels },
    { "update_planar_texture", update_planar_texture },
    { "lock_part_of_yuv_texture", lock_part_of_yuv_texture },
    { "render_target_without_swapchain", render_target_without_swapchain },
    { "semaphores_after_device_lost", semaphores_after_device_lost },
    { "render_target_after_device_lost", render_target_after_device_lost },
    { "palette_without_device", palette_without_device },
    { "renderer_memory", renderer_memory },
    { "out_of_memory_create", out_of_memory_create },
    { "out_of_memory_swapchain", out_of_memory_swapchain },
    { "out_of_memory_draws", out_of_memory_draws },
    { "vsync_acquire_avoids_busy_spin", vsync_acquire_avoids_busy_spin },
    { "live_resize_recreates_swapchain_before_draw", live_resize_recreates_swapchain_before_draw },
    { "clamped_extent_and_failed_present_wait", clamped_extent_and_failed_present_wait },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
