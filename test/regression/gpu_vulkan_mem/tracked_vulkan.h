/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Follows what the commands do with the images and buffers of the fake Vulkan driver. Like synchronization validation,
 * it reports a wrong image layout, and the use of memory that doesn't wait for an earlier use.
 *
 * It looks at the pipeline stages of a barrier, but not at the kinds of access that become possible. The commands wait
 * in their command buffer, and nothing happens if that is reset instead of submitted.
 */
#ifndef tracked_vulkan_h_
#define tracked_vulkan_h_

#include "fake_vulkan.h"

#define TRACKED_WRITE_ACCESS (VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT)

/* A buffer, or one mip level in one layer of an image */
typedef struct TrackedMemory
{
    VkImageLayout layout;
    VkPipelineStageFlags written;    /* the stage that wrote it last, */
    bool available;                  /* if there was a barrier for that write, */
    VkPipelineStageFlags visible;    /* and the stages that can see what was written */
    VkPipelineStageFlags read;       /* the stages that have read it since the last write, */
    VkPipelineStageFlags after_read; /* and those that wait for them */
} TrackedMemory;

typedef struct TrackedObject
{
    VkImageSubresourceRange range; /* image views */
    Uint32 levels;                 /* images */
    Uint32 layers;
    TrackedMemory memory[64]; /* images and buffers */
} TrackedObject;

/* A barrier, or the use of an image or a buffer by another command */
typedef struct TrackedCommand
{
    VkCommandBuffer command_buffer;
    const char *name; /* NULL for a barrier */
    VkImage image;    /* there is either an image or a buffer */
    VkBuffer buffer;
    VkImageSubresourceRange range;
    VkImageLayout layout; /* the old one for a barrier */
    VkPipelineStageFlags stages;
    bool write;
    VkImageLayout new_layout; /* only for a barrier, like the rest */
    VkPipelineStageFlags dst_stages;
    VkAccessFlags src_access;
} TrackedCommand;

/* What was recorded in all command buffers and wasn't submitted yet */
static TrackedCommand tracked_commands[1024];
static int num_tracked_commands;

static TrackedCommand *TrackNewCommand(VkCommandBuffer command_buffer, const char *name)
{
    TrackedCommand *command;

    if (num_tracked_commands == SDL_arraysize(tracked_commands)) {
        abort();
    }
    command = &tracked_commands[num_tracked_commands++];
    SDL_zerop(command);
    command->command_buffer = command_buffer;
    command->name = name;
    return command;
}

static TrackedObject *TrackNewObject(VkObjectType type, Uint64 handle)
{
    FakeObject *object = FakeFind(type, handle);
    TrackedObject *tracked = (TrackedObject *)calloc(1, sizeof(*tracked));
    Uint32 i;

    if (!object || !tracked) {
        abort();
    }
    for (i = 0; i < SDL_arraysize(tracked->memory); ++i) {
        tracked->memory[i].layout = VK_IMAGE_LAYOUT_UNDEFINED;
        tracked->memory[i].available = true;
        tracked->memory[i].visible = ~(VkPipelineStageFlags)0;
    }
    object->user_data = tracked;
    return tracked;
}

static void TrackNewBuffer(VkBuffer buffer)
{
    TrackNewObject(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(buffer));
}

static void TrackNewImage(VkImage image, const VkImageCreateInfo *info)
{
    TrackedObject *tracked = TrackNewObject(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image));
    tracked->levels = info->mipLevels;
    tracked->layers = (info->imageType == VK_IMAGE_TYPE_3D) ? info->extent.depth : info->arrayLayers;
    if (tracked->levels * tracked->layers > SDL_arraysize(tracked->memory)) {
        abort();
    }
}

static void TrackNewImageView(VkImageView view, const VkImageViewCreateInfo *info)
{
    TrackNewObject(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(view))->range = info->subresourceRange;
}

static TrackedObject *FindTrackedObject(VkObjectType type, Uint64 handle)
{
    const FakeObject *object = FakeFind(type, handle);
    return object ? (TrackedObject *)object->user_data : NULL;
}

/* Returns one mip level of one layer after the other, and then NULL */
static TrackedMemory *GetTrackedMemory(TrackedObject *image, const VkImageSubresourceRange *range, Uint32 index)
{
    Uint32 levels, layers;

    if (range->baseMipLevel >= image->levels || range->baseArrayLayer >= image->layers) {
        FakeError("a mip level or a layer doesn't exist");
        return NULL;
    }
    levels = image->levels - range->baseMipLevel;
    layers = image->layers - range->baseArrayLayer;
    if ((range->levelCount != VK_REMAINING_MIP_LEVELS && range->levelCount > levels) ||
        (range->layerCount != VK_REMAINING_ARRAY_LAYERS && range->layerCount > layers)) {
        FakeError("a mip level or a layer doesn't exist");
        return NULL;
    }
    levels = SDL_min(levels, range->levelCount);
    layers = SDL_min(layers, range->layerCount);
    if (index >= levels * layers) {
        return NULL;
    }
    return &image->memory[(range->baseArrayLayer + index / levels) * image->levels + range->baseMipLevel + index % levels];
}

static void TrackError(const char *command, const char *problem)
{
    char message[128];
    SDL_snprintf(message, sizeof(message), "%s %s", command, problem);
    FakeError(message);
}

/* Barriers */

static void TrackBarrier(TrackedMemory *memory, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages, VkAccessFlags src_access)
{
    /* Barriers can be chained, so a stage that already waits for something counts, too */
    if ((src_stages & (memory->written | memory->visible)) != 0) {
        if (src_access & TRACKED_WRITE_ACCESS) {
            memory->available = true;
        }
        if (memory->available) {
            memory->visible |= dst_stages;
        }
    }
    if ((memory->read & ~src_stages) == 0 || (memory->after_read & src_stages) != 0) {
        memory->after_read |= dst_stages;
    }
}

static void TrackBufferBarrier(VkCommandBuffer command_buffer, const VkBufferMemoryBarrier *barrier, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages)
{
    TrackedCommand *command = TrackNewCommand(command_buffer, NULL);
    command->buffer = barrier->buffer;
    command->stages = src_stages;
    command->dst_stages = dst_stages;
    command->src_access = barrier->srcAccessMask;
}

static void TrackImageBarrier(VkCommandBuffer command_buffer, const VkImageMemoryBarrier *barrier, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages)
{
    TrackedCommand *command = TrackNewCommand(command_buffer, NULL);
    command->image = barrier->image;
    command->range = barrier->subresourceRange;
    command->layout = barrier->oldLayout;
    command->new_layout = barrier->newLayout;
    command->stages = src_stages;
    command->dst_stages = dst_stages;
    command->src_access = barrier->srcAccessMask;
}

static void RunBufferBarrier(const TrackedCommand *barrier)
{
    TrackedObject *buffer = FindTrackedObject(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(barrier->buffer));
    if (buffer) {
        TrackBarrier(&buffer->memory[0], barrier->stages, barrier->dst_stages, barrier->src_access);
    }
}

static void RunImageBarrier(const TrackedCommand *barrier)
{
    TrackedObject *image = FindTrackedObject(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(barrier->image));
    TrackedMemory *memory;
    Uint32 i;

    for (i = 0; image && (memory = GetTrackedMemory(image, &barrier->range, i)) != NULL; ++i) {
        if (barrier->layout != VK_IMAGE_LAYOUT_UNDEFINED && barrier->layout != memory->layout) {
            TrackError("a barrier", "has the wrong old layout");
        }
        if (barrier->layout == barrier->new_layout) {
            TrackBarrier(memory, barrier->stages, barrier->dst_stages, barrier->src_access);
            continue;
        }

        /* The transition is a write before the destination stages */
        TrackBarrier(memory, barrier->stages, VK_PIPELINE_STAGE_HOST_BIT, barrier->src_access);
        if (!memory->available || !(memory->visible & VK_PIPELINE_STAGE_HOST_BIT)) {
            TrackError("a layout transition", "doesn't wait for the last write");
        }
        if (!(memory->after_read & VK_PIPELINE_STAGE_HOST_BIT)) {
            TrackError("a layout transition", "doesn't wait for the last read");
        }
        SDL_zerop(memory);
        memory->layout = barrier->new_layout;
        memory->available = true;
        memory->visible = barrier->dst_stages;
    }
}

/* Commands that use the memory */

static void TrackUse(TrackedMemory *memory, VkPipelineStageFlags stage, bool write, const char *command)
{
    if (!memory->available || (memory->visible & stage) != stage) {
        TrackError(command, "doesn't wait for the last write or layout transition");
    }
    if (write) {
        if (memory->read && (memory->after_read & stage) != stage) {
            TrackError(command, "writes, but doesn't wait for the last read");
        }
        memory->written = stage;
        memory->available = false;
        memory->visible = 0;
        memory->read = 0;
    } else {
        if (memory->after_read & stage) {
            memory->read = 0; /* what waits for this read waits for the earlier ones, too */
        }
        memory->read |= stage;
    }
    memory->after_read = 0;
}

static void TrackBufferUse(VkCommandBuffer command_buffer, VkBuffer buffer, VkPipelineStageFlags stage, bool write, const char *name)
{
    TrackedCommand *command = TrackNewCommand(command_buffer, name);
    command->buffer = buffer;
    command->stages = stage;
    command->write = write;
}

static void TrackImageUse(VkCommandBuffer command_buffer, VkImage image, const VkImageSubresourceRange *range, VkImageLayout layout, VkPipelineStageFlags stage, bool write, const char *name)
{
    TrackedCommand *command = TrackNewCommand(command_buffer, name);
    command->image = image;
    command->range = *range;
    command->layout = layout;
    command->stages = stage;
    command->write = write;
}

static void RunBufferUse(const TrackedCommand *command)
{
    TrackedObject *buffer = FindTrackedObject(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(command->buffer));
    if (buffer) {
        TrackUse(&buffer->memory[0], command->stages, command->write, command->name);
    }
}

static void RunImageUse(const TrackedCommand *command)
{
    TrackedObject *image = FindTrackedObject(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(command->image));
    TrackedMemory *memory;
    Uint32 i;

    for (i = 0; image && (memory = GetTrackedMemory(image, &command->range, i)) != NULL; ++i) {
        if (memory->layout != command->layout) {
            TrackError(command->name, "uses an image in the wrong layout");
        }
        TrackUse(memory, command->stages, command->write, command->name);
    }
}

static void TrackImageCopy(VkCommandBuffer command_buffer, VkImage image, const VkImageSubresourceLayers *layers, VkImageLayout layout, bool write, const char *command)
{
    VkImageSubresourceRange range;

    range.aspectMask = layers->aspectMask;
    range.baseMipLevel = layers->mipLevel;
    range.levelCount = 1;
    range.baseArrayLayer = layers->baseArrayLayer;
    range.layerCount = layers->layerCount;
    TrackImageUse(command_buffer, image, &range, layout, VK_PIPELINE_STAGE_TRANSFER_BIT, write, command);
}

static void TrackImageViewUse(VkCommandBuffer command_buffer, VkImageView view, VkImageLayout layout, VkPipelineStageFlags stage, bool write, const char *command)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(view));
    if (object && object->user_data) {
        TrackImageUse(command_buffer, object->image, &((const TrackedObject *)object->user_data)->range, layout, stage, write, command);
    }
}

/* The descriptors that are bound to a shader. Storage buffers can only be written if they are in a set for that. */
static void TrackDescriptorSet(VkCommandBuffer command_buffer, const FakeObject *set, VkPipelineStageFlags stage, bool write, const char *command)
{
    Uint32 i;

    for (i = 0; set && i < set->num_bindings; ++i) {
        if (set->image_infos[i].imageView) {
            TrackImageViewUse(command_buffer, set->image_infos[i].imageView, set->image_infos[i].imageLayout, stage, write, command);
        } else if (set->buffer_infos[i].buffer) {
            TrackBufferUse(command_buffer, set->buffer_infos[i].buffer, stage, write, command);
        }
    }
}

/* The queue */

/* Removes the commands of a command buffer, and executes them first if it is submitted */
static void TrackEndOfCommandBuffer(VkCommandBuffer command_buffer, bool submitted)
{
    int i, num_left = 0;

    for (i = 0; i < num_tracked_commands; ++i) {
        const TrackedCommand *command = &tracked_commands[i];
        if (command->command_buffer != command_buffer) {
            tracked_commands[num_left++] = *command;
        } else if (!submitted) {
            continue;
        } else if (command->name) {
            if (command->image) {
                RunImageUse(command);
            } else {
                RunBufferUse(command);
            }
        } else if (command->image) {
            RunImageBarrier(command);
        } else {
            RunBufferBarrier(command);
        }
    }
    num_tracked_commands = num_left;
}

#endif /* tracked_vulkan_h_ */
