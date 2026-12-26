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
#include "render/SDL_sysrender.h"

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

/* Commands can only use an image of a swapchain while it is acquired. This returns the swapchain, or NULL if the image
 * is another one.
 */
static FakeSwapchain *FakeUseImage(VkImage image, Uint32 *image_bit)
{
    const FakeObject *image_object = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image));
    const FakeObject *object;
    FakeSwapchain *data;

    if (!image_object || !image_object->owner) {
        return NULL;
    }
    *image_bit = 1;
    for (object = fake.objects; object != image_object; object = object->next) {
        if (object->type == VK_OBJECT_TYPE_IMAGE && object->owner == image_object->owner) {
            *image_bit <<= 1;
        }
    }
    data = (FakeSwapchain *)image_object->owner->memory;
    if (!(data->acquired_images & *image_bit)) {
        FakeError("a command uses a swapchain image that isn't acquired");
    }
    return data;
}

static VKAPI_ATTR void VKAPI_CALL fake_render_vkCmdPipelineBarrier(VkCommandBuffer command_buffer, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages, VkDependencyFlags flags, uint32_t num_memory_barriers, const VkMemoryBarrier *memory_barriers, uint32_t num_buffer_barriers, const VkBufferMemoryBarrier *buffer_barriers, uint32_t num_image_barriers, const VkImageMemoryBarrier *image_barriers)
{
    Uint32 i, image_bit;
    for (i = 0; i < num_image_barriers; ++i) {
        FakeSwapchain *swapchain = FakeUseImage(image_barriers[i].image, &image_bit);
        if (swapchain) {
            swapchain->target_images &= ~image_bit;
            if (image_barriers[i].newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
                swapchain->target_images |= image_bit;
            }
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_render_vkCmdBeginRenderPass(VkCommandBuffer command_buffer, const VkRenderPassBeginInfo *info, VkSubpassContents contents)
{
    Uint32 i, image_bit;

    fake_vkCmdBeginRenderPass(command_buffer, info, contents);
    for (i = 0; fake.framebuffer && i < fake.framebuffer->num_attachments; ++i) {
        const FakeObject *view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(fake.framebuffer->attachments[i]));
        const FakeSwapchain *swapchain = view ? FakeUseImage(view->image, &image_bit) : NULL;
        if (swapchain && !(swapchain->target_images & image_bit)) {
            FakeError("a render pass draws to a swapchain image with the wrong layout");
        }
    }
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

static Uint32 FakeFormatBytesPerTexel(VkFormat format)
{
    switch (format) {
    case VK_FORMAT_R8_UNORM:
    case VK_FORMAT_R8_SNORM:
    case VK_FORMAT_R8_UINT:
    case VK_FORMAT_R8_SINT:
        return 1;
    case VK_FORMAT_R16_UNORM:
    case VK_FORMAT_R16_SNORM:
    case VK_FORMAT_R16_UINT:
    case VK_FORMAT_R16_SINT:
    case VK_FORMAT_R16_SFLOAT:
    case VK_FORMAT_R8G8_UNORM:
    case VK_FORMAT_R8G8_SNORM:
    case VK_FORMAT_R5G6B5_UNORM_PACK16:
    case VK_FORMAT_B5G6R5_UNORM_PACK16:
    case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
    case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
    case VK_FORMAT_R4G4B4A4_UNORM_PACK16:
        return 2;
    case VK_FORMAT_R16G16B16A16_UNORM:
    case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R32G32_SFLOAT:
        return 8;
    case VK_FORMAT_R32G32B32A32_SFLOAT:
        return 16;
    default:
        return 4;
    }
}

static const FakeObject *FakeFindMappedMemory(const void *ptr)
{
    const FakeObject *object;
    const Uint8 *addr = (const Uint8 *)ptr;
    for (object = fake.objects; object; object = object->next) {
        if (object->type == VK_OBJECT_TYPE_DEVICE_MEMORY && object->memory) {
            const Uint8 *base = (const Uint8 *)object->memory;
            if (addr >= base && addr < base + object->size) {
                return object;
            }
        }
    }
    return NULL;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdCopyBufferToImage(VkCommandBuffer command_buffer, VkBuffer source, VkImage destination, VkImageLayout layout, uint32_t count, const VkBufferImageCopy *regions)
{
    const FakeObject *buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(source));
    const FakeObject *image = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(destination));

    if (image) {
        const Uint32 bpp = FakeFormatBytesPerTexel(image->format);
        if (regions[0].bufferOffset % bpp != 0) {
            FakeError("vkCmdCopyBufferToImage bufferOffset is not aligned to texel block size");
        }
    }

    if (fake_render.num_uploads < SDL_arraysize(fake_render.uploads)) {
        FakeUpload *upload = &fake_render.uploads[fake_render.num_uploads];
        SDL_zerop(upload);
        upload->image = image;
        upload->offset = regions[0].imageOffset;
        upload->extent = regions[0].imageExtent;
        if (buffer && buffer->bound_memory && buffer->bound_memory->memory) {
            const Uint32 bpp = image ? FakeFormatBytesPerTexel(image->format) : 1;
            const VkDeviceSize start = buffer->memory_offset + regions[0].bufferOffset;
            const Uint8 *src_bytes = (const Uint8 *)buffer->bound_memory->memory + start;
            const VkDeviceSize avail = (buffer->size >= regions[0].bufferOffset) ? (buffer->size - regions[0].bufferOffset) : 0;
            const Uint32 row_texels = regions[0].bufferRowLength ? regions[0].bufferRowLength : regions[0].imageExtent.width;
            const size_t row_bytes = (size_t)regions[0].imageExtent.width * bpp;
            const size_t row_stride = (size_t)row_texels * bpp;
            if (row_stride > row_bytes && regions[0].imageExtent.height > 0 && regions[0].imageExtent.depth <= 1) {
                Uint32 y;
                size_t copied = 0;
                for (y = 0; y < regions[0].imageExtent.height && copied < sizeof(upload->pixels); ++y) {
                    const size_t src_off = (size_t)y * row_stride;
                    const size_t n = SDL_min(row_bytes, sizeof(upload->pixels) - copied);
                    if (src_off + n > (size_t)avail) {
                        FakeError("vkCmdCopyBufferToImage reads past the end of the source buffer");
                        break;
                    }
                    SDL_memcpy(upload->pixels + copied, src_bytes + src_off, n);
                    copied += n;
                }
                upload->size = copied;
            } else {
                upload->size = (size_t)SDL_min(avail, sizeof(upload->pixels));
                SDL_memcpy(upload->pixels, src_bytes, upload->size);
            }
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
    FakeObject *fence_object = fence ? FakeFind(VK_OBJECT_TYPE_FENCE, FAKE_HANDLE(fence)) : NULL;
    if (fake_queue.busy) {
        if (fake_queue.num_submissions == FAKE_MAX_SUBMISSIONS) {
            abort();
        }
        fake_queue.submissions[fake_queue.num_submissions++] = fence;
    } else {
        if (fence_object) {
            fence_object->signaled = true;
        }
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
    { "vkCmdBeginRenderPass", (PFN_vkVoidFunction)fake_render_vkCmdBeginRenderPass },
    { "vkCmdBindVertexBuffers", (PFN_vkVoidFunction)fake_vkCmdBindVertexBuffers },
    { "vkCmdBlitImage", (PFN_vkVoidFunction)fake_vkCmdBlitImage },
    { "vkCmdClearColorImage", (PFN_vkVoidFunction)fake_vkCmdClearColorImage },
    { "vkCmdCopyBufferToImage", (PFN_vkVoidFunction)fake_vkCmdCopyBufferToImage },
    { "vkCmdCopyImageToBuffer", (PFN_vkVoidFunction)fake_vkCmdCopyImageToBuffer },
    { "vkCmdDraw", (PFN_vkVoidFunction)fake_render_vkCmdDraw },
    { "vkCmdPipelineBarrier", (PFN_vkVoidFunction)fake_render_vkCmdPipelineBarrier },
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

/* YUV textures */

/* Gives each byte of the three planes a value that depends on its place */
static Uint8 GetPlaneByte(int plane, int byte, int y)
{
    return (Uint8)(plane * 80 + y * 13 + byte * 3 + 1);
}

static SDL_Texture *CreatePlanarTexture(SDL_Renderer *renderer, SDL_PixelFormat format, int w, int h)
{
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Colorspace colorspace = SDL_COLORSPACE_BT709_LIMITED;
    SDL_Texture *texture;

    if (format == SDL_PIXELFORMAT_I0FL || format == SDL_PIXELFORMAT_I4FL) {
        colorspace = SDL_COLORSPACE_BT2020_FULL;
    } else if (format == SDL_PIXELFORMAT_P010) {
        colorspace = SDL_COLORSPACE_BT2020_LIMITED;
    }
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, colorspace);
    texture = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    if (!texture) {
        printf("SDL_CreateTextureWithProperties: %s\n", SDL_GetError());
    }
    REQUIRE(texture != NULL);
    /* Otherwise SDL would convert the planes itself */
    REQUIRE(texture->native == NULL && texture->internal != NULL);
    return texture;
}

typedef struct FakePlane
{
    int row_size;
    int num_rows;
    int pitch;
} FakePlane;

/* The planes in the order that they have in memory, returns the number of them */
static int GetPlanes(SDL_PixelFormat format, int w, int h, int pitch, FakePlane planes[3])
{
    const int bpp = SDL_BYTESPERPIXEL(format);

    planes[0].row_size = w * bpp;
    planes[0].num_rows = h;
    planes[0].pitch = pitch;
    planes[1] = planes[0];
    if (format != SDL_PIXELFORMAT_I444 && format != SDL_PIXELFORMAT_I4FL) {
        planes[1].row_size = ((w + 1) / 2) * bpp;
        planes[1].num_rows = (h + 1) / 2;
        planes[1].pitch = ((pitch / bpp + 1) / 2) * bpp;
    }
    if (format == SDL_PIXELFORMAT_NV12 || format == SDL_PIXELFORMAT_NV21 || format == SDL_PIXELFORMAT_P010) {
        planes[1].row_size *= 2;
        planes[1].pitch *= 2;
        return 2;
    }
    planes[2] = planes[1];
    return 3;
}

/* Locks a part of a YUV texture and fills it, then checks what the driver copies to the images. The renderers use the
 * same buffer each time, which starts at buffer and has the given size.
 */
static void CheckLockedPart(SDL_Texture *texture, const SDL_Rect *rect, const Uint8 *buffer, int buffer_size)
{
    FakePlane planes[3];
    void *pixels = NULL;
    Uint8 *row;
    int num_planes, size = 0, pitch = 0;
    int i, j, k, x, y;

    REQUIRE(SDL_LockTexture(texture, rect, &pixels, &pitch));
    num_planes = GetPlanes(texture->format, rect->w, rect->h, pitch, planes);
    for (i = 0; i < num_planes; ++i) {
        size += (planes[i].num_rows - 1) * planes[i].pitch + ((i < num_planes - 1) ? planes[i].pitch : planes[i].row_size);
    }
    if (FakeFindMappedMemory(pixels)) {
        const FakeObject *mem = FakeFindMappedMemory(pixels);
        const Uint8 *mem_base = (const Uint8 *)mem->memory;
        if ((size_t)size > (size_t)(mem_base + mem->size - (const Uint8 *)pixels)) {
            printf("%s: %d,%d %dx%d ends behind the mapped GPU buffer\n", SDL_GetPixelFormatName(texture->format), rect->x, rect->y, rect->w, rect->h);
        }
        REQUIRE((const Uint8 *)pixels >= mem_base && (size_t)size <= (size_t)(mem_base + mem->size - (const Uint8 *)pixels));
    } else {
        if (size > (int)(buffer + buffer_size - (const Uint8 *)pixels)) {
            printf("%s: %d,%d %dx%d ends behind the buffer\n", SDL_GetPixelFormatName(texture->format), rect->x, rect->y, rect->w, rect->h);
        }
        REQUIRE((const Uint8 *)pixels >= buffer && size <= (int)(buffer + buffer_size - (const Uint8 *)pixels));
    }

    row = (Uint8 *)pixels;
    for (i = 0; i < num_planes; ++i) {
        for (y = 0; y < planes[i].num_rows; ++y) {
            for (x = 0; x < planes[i].row_size; ++x) {
                row[x] = GetPlaneByte(i, x, y);
            }
            row += planes[i].pitch;
        }
    }
    fake_render.num_uploads = 0;
    SDL_UnlockTexture(texture);

    CHECK_INT(fake_render.num_uploads, num_planes);
    for (i = 0; i < num_planes; ++i) {
        const int divisor = (planes[i].num_rows == rect->h) ? 1 : 2;
        int num_found = 0;
        for (j = 0; j < num_planes; ++j) {
            const FakeUpload *upload = &fake_render.uploads[j];
            const int size_of_plane = planes[i].row_size * planes[i].num_rows;
            for (k = 0; k < size_of_plane; ++k) {
                if (upload->pixels[k] != GetPlaneByte(i, k % planes[i].row_size, k / planes[i].row_size)) {
                    break;
                }
            }
            if (k == size_of_plane &&
                upload->offset.x == rect->x / divisor && upload->offset.y == rect->y / divisor &&
                (int)upload->extent.width == (rect->w + divisor - 1) / divisor && (int)upload->extent.height == planes[i].num_rows) {
                ++num_found;
            }
        }
        if (num_found != 1) {
            printf("%s: %d,%d %dx%d, plane %d\n", SDL_GetPixelFormatName(texture->format), rect->x, rect->y, rect->w, rect->h, i);
        }
        CHECK_INT(num_found, 1);
    }
}

/* All planes of a locked part of a YUV texture must fit into its buffer, and must reach their images */
static void CheckLockedPartsOfYUVTextures(SDL_Renderer *renderer)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_NV12,
        SDL_PIXELFORMAT_NV21, SDL_PIXELFORMAT_P010, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I4FL
    };
    static const SDL_Rect rects[] = {
        { 0, 0, 64, 32 }, { 32, 0, 32, 32 }, { 0, 16, 64, 16 }, { 62, 30, 2, 2 }, { 10, 6, 31, 17 }, { 0, 0, 64, 32 }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = CreatePlanarTexture(renderer, formats[i], 64, 32);
        FakePlane planes[3];
        void *buffer = NULL;
        int num_planes, size = 0, pitch = 0;

        REQUIRE(SDL_LockTexture(texture, NULL, &buffer, &pitch));
        num_planes = GetPlanes(formats[i], 64, 32, pitch, planes);
        for (j = 0; j < num_planes; ++j) {
            size += planes[j].num_rows * planes[j].pitch;
        }
        SDL_memset(buffer, 0, size);
        SDL_UnlockTexture(texture);

        for (j = 0; j < SDL_arraysize(rects); ++j) {
            CheckLockedPart(texture, &rects[j], (const Uint8 *)buffer, size);
        }
        SDL_DestroyTexture(texture);
    }
}

#endif /* fake_render_vulkan_h_ */
