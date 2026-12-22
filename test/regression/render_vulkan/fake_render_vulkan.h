/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Adds what SDL's renderers need to the fake Vulkan driver, for tests of the Vulkan renderer and of the GPU renderer.
 * It keeps a list of the draws and of the uploads.
 *
 * A test calls CreateRendererWithDriver() first and DestroyRenderer() last.
 */
#ifndef fake_render_vulkan_h_
#define fake_render_vulkan_h_

#include "../gpu_vulkan_swapchain/fake_swapchain.h"

typedef struct FakeDraw
{
    VkCommandBuffer command_buffer;
    int submission; /* counts from 1, and is 0 until the command buffer is submitted, or -1 if that never happens */
    const FakeObject *pipeline;
    const FakeObject *vertex_buffer;
    VkDeviceSize vertex_offset;
    VkRect2D scissor;
    float position[2]; /* the start of the first vertex, at the time when the queue works on the draw */
} FakeDraw;

typedef struct FakeUpload
{
    const FakeObject *image;
    VkOffset3D offset;
    VkExtent3D extent;
    size_t size;
    Uint8 pixels[16 * 1024];
} FakeUpload;

static struct
{
    /* Set this to change the behavior of the driver */
    bool lose_device; /* the next vkQueueSubmit() returns VK_ERROR_DEVICE_LOST */
    int max_descriptor_sets; /* the number of sets that fit into a descriptor pool, or 0 to use the limits of the pool */

    /* What the driver has seen */
    FakeDraw draws[64]; /* the first ones */
    int num_draws;
    FakeUpload uploads[8]; /* the first ones */
    int num_uploads;
    int num_submissions;
    int num_finished_submissions;
    Uint32 num_wait_semaphores; /* of the last submission */
    Uint32 num_signal_semaphores;

    /* The state of the command buffer */
    const FakeObject *vertex_buffer;
    VkDeviceSize vertex_offset;
    VkRect2D scissor;
} fake_render;

static int FakeNumRecordedDraws(void)
{
    return SDL_min(fake_render.num_draws, (int)SDL_arraysize(fake_render.draws));
}

/* Command buffers */

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *command_buffers)
{
    VkCommandBufferAllocateInfo one = *info;
    Uint32 i;

    one.commandBufferCount = 1;
    for (i = 0; i < info->commandBufferCount; ++i) {
        const VkResult result = fake_vkAllocateCommandBuffers(device, &one, &command_buffers[i]);
        if (result != VK_SUCCESS) {
            return result;
        }
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkResetCommandBuffer(VkCommandBuffer command_buffer, VkCommandBufferResetFlags flags)
{
    int i;

    for (i = 0; i < FakeNumRecordedDraws(); ++i) {
        FakeDraw *draw = &fake_render.draws[i];
        if (draw->command_buffer == command_buffer) {
            if (draw->submission == 0) {
                draw->submission = -1;
            } else if (draw->submission > fake_render.num_finished_submissions) {
                FakeError("a command buffer is reset before the queue has finished it");
            }
        }
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkResetCommandPool(VkDevice device, VkCommandPool pool, VkCommandPoolResetFlags flags)
{
    FakeFind(VK_OBJECT_TYPE_COMMAND_POOL, FAKE_HANDLE(pool));
    return VK_SUCCESS;
}

/* Draws */

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBindVertexBuffers(VkCommandBuffer command_buffer, uint32_t first, uint32_t count, const VkBuffer *buffers, const VkDeviceSize *offsets)
{
    Uint32 i;
    for (i = 0; i < count; ++i) {
        const FakeObject *buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(buffers[i]));
        if (first + i == 0) {
            fake_render.vertex_buffer = buffer;
            fake_render.vertex_offset = offsets[i];
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdPushConstants(VkCommandBuffer command_buffer, VkPipelineLayout layout, VkShaderStageFlags stages, uint32_t offset, uint32_t size, const void *values)
{
    FakeFind(VK_OBJECT_TYPE_PIPELINE_LAYOUT, FAKE_HANDLE(layout));
}

static VKAPI_ATTR void VKAPI_CALL fake_render_vkCmdSetScissor(VkCommandBuffer command_buffer, uint32_t first, uint32_t count, const VkRect2D *scissors)
{
    fake_render.scissor = scissors[0];
}

static VKAPI_ATTR void VKAPI_CALL fake_render_vkCmdDraw(VkCommandBuffer command_buffer, uint32_t num_vertices, uint32_t num_instances, uint32_t first_vertex, uint32_t first_instance)
{
    Uint32 i, j;

    if (!fake.in_render_pass) {
        FakeError("a draw is outside of a render pass");
    }
    if (!fake.pipeline) {
        FakeError("a draw has no pipeline");
        return;
    }
    for (i = 0; i < fake.pipeline->num_sets; ++i) {
        const FakeObject *set = fake.bound_sets[i];
        if (!set) {
            FakeError("a descriptor set is missing");
            continue;
        }
        for (j = 0; j < set->num_bindings; ++j) {
            const VkDescriptorBufferInfo *info = &set->buffer_infos[j];
            if (set->bindings[j].descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && info->buffer) {
                const FakeObject *buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(info->buffer));
                if (buffer && info->offset + info->range > buffer->size) {
                    FakeError("a draw reads shader constants behind the end of their buffer");
                }
            }
        }
    }
    ++fake.num_draws;

    if (fake_render.num_draws < SDL_arraysize(fake_render.draws)) {
        FakeDraw *draw = &fake_render.draws[fake_render.num_draws];
        SDL_zerop(draw);
        draw->command_buffer = command_buffer;
        draw->pipeline = fake.pipeline;
        draw->vertex_buffer = fake_render.vertex_buffer;
        draw->vertex_offset = fake_render.vertex_offset + first_vertex * 32; /* the size of a vertex in the Vulkan renderer */
        draw->scissor = fake_render.scissor;
    }
    ++fake_render.num_draws;
}

static VKAPI_ATTR void VKAPI_CALL fake_render_vkDestroyBuffer(VkDevice device, VkBuffer buffer, const VkAllocationCallbacks *allocator)
{
    int i;

    for (i = 0; i < FakeNumRecordedDraws(); ++i) {
        FakeDraw *draw = &fake_render.draws[i];
        if (draw->vertex_buffer && FAKE_HANDLE(draw->vertex_buffer) == FAKE_HANDLE(buffer)) {
            if (draw->submission == 0 || draw->submission > fake_render.num_finished_submissions) {
                FakeError("a vertex buffer is destroyed before the queue has used it");
            }
            draw->vertex_buffer = NULL;
        }
    }
    fake_vkDestroyBuffer(device, buffer, allocator);
}

/* Copies */

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdClearColorImage(VkCommandBuffer command_buffer, VkImage image, VkImageLayout layout, const VkClearColorValue *color, uint32_t count, const VkImageSubresourceRange *ranges)
{
    FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBlitImage(VkCommandBuffer command_buffer, VkImage source, VkImageLayout source_layout, VkImage destination, VkImageLayout destination_layout, uint32_t count, const VkImageBlit *regions, VkFilter filter)
{
    FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(source));
    FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(destination));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdCopyBufferToImage(VkCommandBuffer command_buffer, VkBuffer source, VkImage destination, VkImageLayout layout, uint32_t count, const VkBufferImageCopy *regions)
{
    const FakeObject *buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(source));
    const FakeObject *image = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(destination));

    if (fake_render.num_uploads < SDL_arraysize(fake_render.uploads)) {
        FakeUpload *upload = &fake_render.uploads[fake_render.num_uploads];
        SDL_zerop(upload);
        upload->image = image;
        upload->offset = regions[0].imageOffset;
        upload->extent = regions[0].imageExtent;
        if (buffer && buffer->bound_memory && buffer->bound_memory->memory) {
            const VkDeviceSize start = buffer->memory_offset + regions[0].bufferOffset;
            upload->size = (size_t)SDL_min(buffer->size - regions[0].bufferOffset, sizeof(upload->pixels));
            SDL_memcpy(upload->pixels, (const Uint8 *)buffer->bound_memory->memory + start, upload->size);
        }
    }
    ++fake_render.num_uploads;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdCopyImageToBuffer(VkCommandBuffer command_buffer, VkImage source, VkImageLayout layout, VkBuffer destination, uint32_t count, const VkBufferImageCopy *regions)
{
    FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(source));
    FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(destination));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkUnmapMemory(VkDevice device, VkDeviceMemory memory)
{
    FakeFind(VK_OBJECT_TYPE_DEVICE_MEMORY, FAKE_HANDLE(memory));
}

/* Descriptor pools */

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkCreateDescriptorPool(VkDevice device, const VkDescriptorPoolCreateInfo *info, const VkAllocationCallbacks *allocator, VkDescriptorPool *pool)
{
    const VkResult result = fake_vkCreateDescriptorPool(device, info, allocator, pool);
    if (result == VK_SUCCESS) {
        /* Remember what a reset gives back */
        FakeObject *object = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_POOL, FAKE_HANDLE(*pool));
        object->user_data = malloc(sizeof(object->num_descriptors));
        if (!object->user_data) {
            abort();
        }
        SDL_memcpy(object->user_data, object->num_descriptors, sizeof(object->num_descriptors));
    }
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkAllocateDescriptorSets(VkDevice device, const VkDescriptorSetAllocateInfo *info, VkDescriptorSet *sets)
{
    if (fake_render.max_descriptor_sets > 0) {
        const FakeObject *object;
        int num_sets = (int)info->descriptorSetCount;
        for (object = fake.objects; object; object = object->next) {
            if (object->owner && FAKE_HANDLE(object->owner) == FAKE_HANDLE(info->descriptorPool)) {
                ++num_sets;
            }
        }
        if (num_sets > fake_render.max_descriptor_sets) {
            return VK_ERROR_OUT_OF_POOL_MEMORY;
        }
    }
    return fake_vkAllocateDescriptorSets(device, info, sets);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkResetDescriptorPool(VkDevice device, VkDescriptorPool pool, VkDescriptorPoolResetFlags flags)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_POOL, FAKE_HANDLE(pool));
    FakeObject **link = &fake.objects;

    if (!object) {
        return VK_SUCCESS;
    }
    while (*link) {
        FakeObject *candidate = *link;
        if (candidate->owner == object) {
            *link = candidate->next;
            free(candidate);
        } else {
            link = &candidate->next;
        }
    }
    SDL_memcpy(object->num_descriptors, object->user_data, sizeof(object->num_descriptors));
    SDL_zeroa(fake.bound_sets);
    return VK_SUCCESS;
}

/* The queue */

/* The queue reads the vertices only now */
static void FakeRender_FinishSubmission(void)
{
    int i;

    ++fake_render.num_finished_submissions;
    for (i = 0; i < FakeNumRecordedDraws(); ++i) {
        FakeDraw *draw = &fake_render.draws[i];
        if (draw->submission == fake_render.num_finished_submissions && draw->vertex_buffer) {
            const FakeObject *memory = draw->vertex_buffer->bound_memory;
            const VkDeviceSize start = draw->vertex_buffer->memory_offset + draw->vertex_offset;
            if (memory && memory->memory && start + sizeof(draw->position) <= memory->size) {
                SDL_memcpy(draw->position, (const Uint8 *)memory->memory + start, sizeof(draw->position));
            }
        }
    }
    if (fake_queue.num_submissions > 0) {
        FakeFinishSubmission();
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    Uint32 i, j;
    int k;

    if (fake_render.lose_device) {
        fake_render.lose_device = false;
        for (k = 0; k < FakeNumRecordedDraws(); ++k) {
            if (fake_render.draws[k].submission == 0 || fake_render.draws[k].submission > fake_render.num_finished_submissions) {
                fake_render.draws[k].submission = -1;
            }
        }
        fake_render.num_finished_submissions = fake_render.num_submissions;
        fake_queue.num_submissions = 0;
        return VK_ERROR_DEVICE_LOST;
    }

    ++fake_render.num_submissions;
    for (i = 0; i < count; ++i) {
        fake_render.num_wait_semaphores = submits[i].waitSemaphoreCount;
        fake_render.num_signal_semaphores = submits[i].signalSemaphoreCount;
        for (j = 0; j < submits[i].waitSemaphoreCount; ++j) {
            FakeSignalSemaphore(submits[i].pWaitSemaphores[j], false);
            /* The image must not be written before it was acquired */
            if (submits[i].pWaitDstStageMask[j] != VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT &&
                submits[i].pWaitDstStageMask[j] != VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) {
                FakeError("a submission waits for a semaphore in the wrong stage");
            }
        }
        for (j = 0; j < submits[i].signalSemaphoreCount; ++j) {
            FakeSignalSemaphore(submits[i].pSignalSemaphores[j], true);
        }
        for (j = 0; j < submits[i].commandBufferCount; ++j) {
            for (k = 0; k < FakeNumRecordedDraws(); ++k) {
                FakeDraw *draw = &fake_render.draws[k];
                if (draw->submission == 0 && draw->command_buffer == submits[i].pCommandBuffers[j]) {
                    draw->submission = fake_render.num_submissions;
                }
            }
        }
    }
    if (fence) {
        FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fence));
    }
    if (fake_queue.busy) {
        if (fake_queue.num_submissions == FAKE_MAX_SUBMISSIONS) {
            abort();
        }
        fake_queue.submissions[fake_queue.num_submissions++] = fence;
    } else {
        FakeRender_FinishSubmission();
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkQueueWaitIdle(VkQueue queue)
{
    while (fake_queue.num_submissions > 0) {
        FakeRender_FinishSubmission();
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkDeviceWaitIdle(VkDevice device)
{
    return fake_vkQueueWaitIdle(VK_NULL_HANDLE);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_render_vkWaitForFences(VkDevice device, uint32_t count, const VkFence *fences, VkBool32 wait_all, uint64_t timeout)
{
    Uint32 i;
    for (i = 0; i < count; ++i) {
        FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fences[i]));
        while (FakeIsPending(fences[i])) {
            FakeRender_FinishSubmission();
        }
    }
    return VK_SUCCESS;
}

static const struct
{
    const char *name;
    PFN_vkVoidFunction function;
} fake_render_functions[] = {
    { "vkAllocateCommandBuffers", (PFN_vkVoidFunction)fake_render_vkAllocateCommandBuffers },
    { "vkAllocateDescriptorSets", (PFN_vkVoidFunction)fake_render_vkAllocateDescriptorSets },
    { "vkCmdBindVertexBuffers", (PFN_vkVoidFunction)fake_vkCmdBindVertexBuffers },
    { "vkCmdBlitImage", (PFN_vkVoidFunction)fake_vkCmdBlitImage },
    { "vkCmdClearColorImage", (PFN_vkVoidFunction)fake_vkCmdClearColorImage },
    { "vkCmdCopyBufferToImage", (PFN_vkVoidFunction)fake_vkCmdCopyBufferToImage },
    { "vkCmdCopyImageToBuffer", (PFN_vkVoidFunction)fake_vkCmdCopyImageToBuffer },
    { "vkCmdDraw", (PFN_vkVoidFunction)fake_render_vkCmdDraw },
    { "vkCmdPushConstants", (PFN_vkVoidFunction)fake_vkCmdPushConstants },
    { "vkCmdSetScissor", (PFN_vkVoidFunction)fake_render_vkCmdSetScissor },
    { "vkCreateDescriptorPool", (PFN_vkVoidFunction)fake_render_vkCreateDescriptorPool },
    { "vkDestroyBuffer", (PFN_vkVoidFunction)fake_render_vkDestroyBuffer },
    { "vkDeviceWaitIdle", (PFN_vkVoidFunction)fake_render_vkDeviceWaitIdle },
    { "vkQueueSubmit", (PFN_vkVoidFunction)fake_render_vkQueueSubmit },
    { "vkQueueWaitIdle", (PFN_vkVoidFunction)fake_vkQueueWaitIdle },
    { "vkResetCommandBuffer", (PFN_vkVoidFunction)fake_render_vkResetCommandBuffer },
    { "vkResetCommandPool", (PFN_vkVoidFunction)fake_vkResetCommandPool },
    { "vkResetDescriptorPool", (PFN_vkVoidFunction)fake_vkResetDescriptorPool },
    { "vkUnmapMemory", (PFN_vkVoidFunction)fake_vkUnmapMemory },
    { "vkWaitForFences", (PFN_vkVoidFunction)fake_render_vkWaitForFences }
};

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_render_vkGetDeviceProcAddr(VkDevice device, const char *name)
{
    size_t i;
    for (i = 0; i < SDL_arraysize(fake_render_functions); ++i) {
        if (SDL_strcmp(fake_render_functions[i].name, name) == 0) {
            return fake_render_functions[i].function;
        }
    }
    return fake_swapchain_vkGetDeviceProcAddr(device, name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_render_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (SDL_strcmp(name, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)fake_render_vkGetDeviceProcAddr;
    }
    return fake_render_vkGetDeviceProcAddr(VK_NULL_HANDLE, name);
}

static bool FakeRender_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    FakeVideo_LoadLibrary(_this, path);
    _this->vulkan_config.vkGetInstanceProcAddr = (void *)fake_render_vkGetInstanceProcAddr;
    return true;
}

static void FakeRender_Init(void)
{
    FakeSwapchain_Init();
    SDL_GetVideoDevice()->Vulkan_LoadLibrary = FakeRender_LoadLibrary;
}

/* Renderers */

static SDL_Window *window;

static SDL_Renderer *CreateRendererWithDriver(const char *driver)
{
    SDL_Renderer *renderer;
    bool found = false;
    int i;

    for (i = 0; i < SDL_GetNumRenderDrivers(); ++i) {
        if (SDL_strcmp(SDL_GetRenderDriver(i), driver) == 0) {
            found = true;
        }
    }
    if (!found) {
        SKIP("SDL was built without this renderer");
    }

    FakeRender_Init();
    window = SDL_CreateWindow("regression", 64, 64, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) {
        printf("SDL_CreateRenderer: %s\n", SDL_GetError());
    }
    REQUIRE(renderer != NULL);
    REQUIRE(FakeCountObjects(VK_OBJECT_TYPE_SWAPCHAIN_KHR) == 1);
    return renderer;
}

/* The renderer must have used the API correctly, and must have destroyed everything */
static void DestroyRenderer(SDL_Renderer *renderer)
{
    SDL_DestroyRenderer(renderer);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static SDL_Texture *CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h)
{
    SDL_Texture *texture = SDL_CreateTexture(renderer, format, access, w, h);
    if (!texture) {
        printf("SDL_CreateTexture: %s\n", SDL_GetError());
    }
    REQUIRE(texture != NULL);
    return texture;
}

static void DrawRect(SDL_Renderer *renderer, SDL_Texture *texture, float x, float y)
{
    SDL_FRect rect;
    rect.x = x;
    rect.y = y;
    rect.w = 4.0f;
    rect.h = 4.0f;
    if (texture) {
        CHECK(SDL_RenderTexture(renderer, texture, NULL, &rect));
    } else {
        CHECK(SDL_RenderFillRect(renderer, &rect));
    }
}

/* Draws triangles that don't fit into the vertex buffers the renderer starts with */
static void DrawLargeGeometry(SDL_Renderer *renderer, float x, float y)
{
    static SDL_Vertex vertices[3000];
    int i;

    for (i = 0; i < SDL_arraysize(vertices); ++i) {
        vertices[i].position.x = x;
        vertices[i].position.y = y;
        vertices[i].color.a = 1.0f;
    }
    CHECK(SDL_RenderGeometry(renderer, NULL, vertices, SDL_arraysize(vertices), NULL, 0));
}

#endif /* fake_render_vulkan_h_ */
