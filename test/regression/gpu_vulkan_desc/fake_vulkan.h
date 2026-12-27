/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A Vulkan implementation that draws nothing. It remembers which objects exist
 * and what they were created with, it reports what a validation layer would
 * complain about, and it can be told to fail.
 *
 * FakeVulkan_Init() puts it into SDL's dummy video driver, so that the tests
 * can go through the public GPU API on any machine.
 */
#ifndef fake_vulkan_h_
#define fake_vulkan_h_

#define VK_NO_PROTOTYPES
#include "video/khronos/vulkan/vulkan_core.h"

#include "video/SDL_sysvideo.h" /* must come after the Vulkan types */

#define FAKE_MAX_BINDINGS 64

typedef struct FakeObject
{
    struct FakeObject *next;
    struct FakeObject *owner; /* the pool of a command buffer or descriptor set */
    VkObjectType type;

    VkDeviceSize size; /* buffers, images and memory */
    VkFormat format;   /* images */
    void *memory;

    struct FakeObject *bound_memory; /* buffers and images */
    VkDeviceSize memory_offset;

    Uint32 num_attachments; /* render passes and framebuffers */
    VkImageView attachments[2 * 8 + 1];

    VkImage image; /* image views */
    VkComponentMapping swizzle;

    Uint32 num_bindings; /* descriptor set layouts, and descriptor sets of that layout */
    VkDescriptorSetLayoutBinding bindings[FAKE_MAX_BINDINGS];

    VkDescriptorBufferInfo buffer_infos[FAKE_MAX_BINDINGS]; /* descriptor sets */
    VkDescriptorImageInfo image_infos[FAKE_MAX_BINDINGS];

    Uint64 num_descriptors[VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT + 1]; /* what is left in a descriptor pool */

    Uint32 num_sets; /* pipeline layouts, and pipelines of that layout */
    struct FakeObject *set_layouts[4];

    bool signaled; /* semaphores and fences */

    void *user_data; /* a test can put something here that is freed with the object */
} FakeObject;

static struct
{
    /* Set these to change the behavior of the driver */
    const char *failing_function; /* this function returns an error, */
    int failing_after;            /* after this many calls that work */
    const char *missing_function; /* the library doesn't have this function */
    bool busy; /* nothing that was submitted finishes until SDL waits for it */
    bool enable_debug_utils;
    bool enable_present_wait;
    bool enable_present_wait2;
    bool enable_display_timing;
    Uint32 num_devices;
    VkPhysicalDeviceType device_types[2];
    VkDeviceSize device_memory[2];
    VkDeviceSize buffer_image_granularity;
    Uint32 max_uniform_buffer_range; /* 0 for the default */
    PFN_vkVoidFunction (*get_function)(const char *name); /* returns functions to use instead of those below, or NULL */

    /* What the driver has seen */
    SDL_SpinLock lock;
    FakeObject *objects;
    int num_errors; /* invalid use of the API */
    int num_draws;
    int num_dispatches;
    int num_instances_created;
    int libraries_loaded;
    bool in_render_pass;
    FakeObject *framebuffer;   /* of the last render pass */
    FakeObject *pipeline;      /* bound to the command buffer */
    FakeObject *bound_sets[4]; /* bound to the command buffer */
    VkClearValue last_clear_values[8];
    Uint32 last_clear_value_count;
    VkImageUsageFlags last_format_query_usage;
    VkImageLayout last_sampled_image_layout;
    int num_named_command_pools;
    int num_named_command_buffers;
    char last_command_pool_name[256];
    char last_command_buffer_name[256];
    VkBool32 primitive_restart;
    VkPipelineCache last_graphics_pipeline_cache;
    VkPipelineCache last_compute_pipeline_cache;
    size_t last_pipeline_cache_initial_size;
    bool pipeline_cache_incomplete_once;
    Uint8 pipeline_cache_uuid[16];
    VkImageUsageFlags last_image_usage;
    Uint32 last_allocated_memory_type;
    bool enable_lazily_allocated_memory;
    bool enable_validation_layer;
    bool enable_validation_features;
    bool last_instance_gpu_validation_enabled;
    bool last_instance_had_validation_features_ext;
} fake;

static void FakeError(const char *message)
{
    printf("Vulkan: %s\n", message);
    fflush(stdout);
    SDL_LockSpinlock(&fake.lock);
    ++fake.num_errors;
    SDL_UnlockSpinlock(&fake.lock);
}

static bool FakeFails(const char *function)
{
    if (!fake.failing_function || SDL_strcmp(fake.failing_function, function) != 0) {
        return false;
    }
    if (fake.failing_after > 0) {
        --fake.failing_after;
        return false;
    }
    return true;
}

/* The object list doesn't use SDL's allocator, because the tests replace that one. */
static FakeObject *FakeCreate(VkObjectType type)
{
    FakeObject *object = (FakeObject *)calloc(1, sizeof(*object));
    if (!object) {
        abort();
    }
    object->type = type;
    SDL_LockSpinlock(&fake.lock);
    object->next = fake.objects;
    fake.objects = object;
    SDL_UnlockSpinlock(&fake.lock);
    return object;
}

static FakeObject *FakeFindUnlocked(VkObjectType type, Uint64 handle)
{
    FakeObject *object;
    for (object = fake.objects; object; object = object->next) {
        if (object->type == type && (Uint64)(uintptr_t)object == handle) {
            return object;
        }
    }
    return NULL;
}

static FakeObject *FakeFind(VkObjectType type, Uint64 handle)
{
    FakeObject *object;
    SDL_LockSpinlock(&fake.lock);
    object = FakeFindUnlocked(type, handle);
    SDL_UnlockSpinlock(&fake.lock);
    if (!object) {
        FakeError("a handle is not valid");
    }
    return object;
}

static void FakeDestroy(VkObjectType type, Uint64 handle)
{
    FakeObject **link, *object;

    if (!handle) {
        return;
    }
    SDL_LockSpinlock(&fake.lock);
    object = FakeFindUnlocked(type, handle);
    if (!object) {
        SDL_UnlockSpinlock(&fake.lock);
        FakeError("a handle is not valid");
        return;
    }
    link = &fake.objects;
    while (*link) {
        FakeObject *candidate = *link;
        if (candidate == object || candidate->owner == object) {
            *link = candidate->next;
            if (candidate != object) {
                free(candidate->user_data);
                free(candidate);
            }
        } else {
            link = &candidate->next;
        }
    }
    SDL_UnlockSpinlock(&fake.lock);
    free(object->memory);
    free(object->user_data);
    free(object);
}

/* The object of a type that was created last */
static FakeObject *FakeLast(VkObjectType type)
{
    FakeObject *object;
    SDL_LockSpinlock(&fake.lock);
    object = fake.objects;
    while (object && object->type != type) {
        object = object->next;
    }
    SDL_UnlockSpinlock(&fake.lock);
    return object;
}

/* Handles are pointers or 64-bit integers, depending on the platform */
#define FAKE_HANDLE(handle) ((Uint64)(uintptr_t)(handle))

#define FAKE_CREATE_FUNCTION(Name, TYPE, RECORD)                                                                                          \
    static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreate##Name(VkDevice device, const Vk##Name##CreateInfo *info,                          \
                                                              const VkAllocationCallbacks *allocator, Vk##Name *handle)                   \
    {                                                                                                                                     \
        FakeObject *object;                                                                                                               \
        (void)device;                                                                                                                     \
        (void)info;                                                                                                                       \
        (void)allocator;                                                                                                                  \
        if (FakeFails("vkCreate" #Name)) {                                                                                                \
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;                                                                                         \
        }                                                                                                                                 \
        object = FakeCreate(TYPE);                                                                                                        \
        RECORD;                                                                                                                           \
        *handle = (Vk##Name)(uintptr_t)object;                                                                                            \
        return VK_SUCCESS;                                                                                                                \
    }                                                                                                                                     \
    static VKAPI_ATTR void VKAPI_CALL fake_vkDestroy##Name(VkDevice device, Vk##Name handle, const VkAllocationCallbacks *allocator)      \
    {                                                                                                                                     \
        (void)device;                                                                                                                     \
        (void)allocator;                                                                                                                  \
        FakeDestroy(TYPE, FAKE_HANDLE(handle));                                                                                           \
    }

/* The channels of an image can be reordered for sampling, but not in an attachment */
static bool FakeHasIdentitySwizzle(const FakeObject *view)
{
    return (view->swizzle.r == VK_COMPONENT_SWIZZLE_IDENTITY || view->swizzle.r == VK_COMPONENT_SWIZZLE_R) &&
           (view->swizzle.g == VK_COMPONENT_SWIZZLE_IDENTITY || view->swizzle.g == VK_COMPONENT_SWIZZLE_G) &&
           (view->swizzle.b == VK_COMPONENT_SWIZZLE_IDENTITY || view->swizzle.b == VK_COMPONENT_SWIZZLE_B) &&
           (view->swizzle.a == VK_COMPONENT_SWIZZLE_IDENTITY || view->swizzle.a == VK_COMPONENT_SWIZZLE_A);
}

static void FakeRecordAttachments(FakeObject *object, Uint32 count, const VkImageView *views)
{
    Uint32 i;

    object->num_attachments = count;
    if (views) {
        for (i = 0; i < count && i < SDL_arraysize(object->attachments); ++i) {
            const FakeObject *view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(views[i]));
            if (view && !FakeHasIdentitySwizzle(view)) {
                FakeError("the view of a framebuffer attachment has a swizzle");
            }
            object->attachments[i] = views[i];
        }
    }
}

static void FakeRecordSetLayout(FakeObject *object, const VkDescriptorSetLayoutCreateInfo *info)
{
    Uint32 i, j;

    if (info->bindingCount > FAKE_MAX_BINDINGS) {
        abort();
    }
    object->num_bindings = info->bindingCount;
    for (i = 0; i < info->bindingCount; ++i) {
        object->bindings[i] = info->pBindings[i];
        for (j = 0; j < i; ++j) {
            if (object->bindings[j].binding == object->bindings[i].binding) {
                FakeError("a descriptor set layout has two bindings with the same number");
                break;
            }
        }
    }
}

static void FakeRecordPoolSizes(FakeObject *object, const VkDescriptorPoolCreateInfo *info)
{
    Uint32 i;

    for (i = 0; i < info->poolSizeCount; ++i) {
        if ((Uint32)info->pPoolSizes[i].type >= SDL_arraysize(object->num_descriptors)) {
            FakeError("a descriptor pool has an unknown type of descriptors");
        } else {
            object->num_descriptors[info->pPoolSizes[i].type] += info->pPoolSizes[i].descriptorCount;
        }
    }
}

static void FakeRecordImageView(FakeObject *object, const VkImageViewCreateInfo *info)
{
    object->image = info->image;
    object->swizzle = info->components;
}

static void FakeRecordPipelineLayout(FakeObject *object, const VkPipelineLayoutCreateInfo *info)
{
    Uint32 i;

    object->num_sets = info->setLayoutCount;
    for (i = 0; i < info->setLayoutCount && i < SDL_arraysize(object->set_layouts); ++i) {
        object->set_layouts[i] = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, FAKE_HANDLE(info->pSetLayouts[i]));
    }
}

FAKE_CREATE_FUNCTION(Buffer, VK_OBJECT_TYPE_BUFFER, object->size = info->size)
FAKE_CREATE_FUNCTION(CommandPool, VK_OBJECT_TYPE_COMMAND_POOL, (void)0)
FAKE_CREATE_FUNCTION(DescriptorPool, VK_OBJECT_TYPE_DESCRIPTOR_POOL, FakeRecordPoolSizes(object, info))
FAKE_CREATE_FUNCTION(DescriptorSetLayout, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, FakeRecordSetLayout(object, info))
FAKE_CREATE_FUNCTION(Fence, VK_OBJECT_TYPE_FENCE, object->signaled = ((info->flags & VK_FENCE_CREATE_SIGNALED_BIT) != 0))
FAKE_CREATE_FUNCTION(Framebuffer, VK_OBJECT_TYPE_FRAMEBUFFER, FakeRecordAttachments(object, info->attachmentCount, info->pAttachments))
FAKE_CREATE_FUNCTION(Image, VK_OBJECT_TYPE_IMAGE, (object->format = info->format, object->size = (VkDeviceSize)info->extent.width * info->extent.height * info->extent.depth * info->arrayLayers * 32, fake.last_image_usage = info->usage))
FAKE_CREATE_FUNCTION(ImageView, VK_OBJECT_TYPE_IMAGE_VIEW, FakeRecordImageView(object, info))
FAKE_CREATE_FUNCTION(PipelineLayout, VK_OBJECT_TYPE_PIPELINE_LAYOUT, FakeRecordPipelineLayout(object, info))
FAKE_CREATE_FUNCTION(QueryPool, VK_OBJECT_TYPE_QUERY_POOL, (void)0)
FAKE_CREATE_FUNCTION(RenderPass, VK_OBJECT_TYPE_RENDER_PASS, FakeRecordAttachments(object, info->attachmentCount, NULL))
FAKE_CREATE_FUNCTION(Sampler, VK_OBJECT_TYPE_SAMPLER, (void)0)
FAKE_CREATE_FUNCTION(ShaderModule, VK_OBJECT_TYPE_SHADER_MODULE, (void)0)

static VkResult FakeCreatePipeline(const char *function, VkPipelineLayout layout, VkPipeline *pipeline)
{
    FakeObject *object, *layout_object;

    *pipeline = VK_NULL_HANDLE;
    if (FakeFails(function)) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    object = FakeCreate(VK_OBJECT_TYPE_PIPELINE);
    layout_object = FakeFind(VK_OBJECT_TYPE_PIPELINE_LAYOUT, FAKE_HANDLE(layout));
    if (layout_object) {
        object->num_sets = layout_object->num_sets;
        SDL_memcpy(object->set_layouts, layout_object->set_layouts, sizeof(object->set_layouts));
    }
    *pipeline = (VkPipeline)(uintptr_t)object;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo *infos, const VkAllocationCallbacks *allocator, VkPipeline *pipelines)
{
    FakeFind(VK_OBJECT_TYPE_RENDER_PASS, FAKE_HANDLE(infos->renderPass));
    if (cache != VK_NULL_HANDLE) {
        FakeFind(VK_OBJECT_TYPE_PIPELINE_CACHE, FAKE_HANDLE(cache));
    }
    fake.primitive_restart = infos->pInputAssemblyState->primitiveRestartEnable;
    fake.last_graphics_pipeline_cache = cache;
    return FakeCreatePipeline("vkCreateGraphicsPipelines", infos->layout, pipelines);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateComputePipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkComputePipelineCreateInfo *infos, const VkAllocationCallbacks *allocator, VkPipeline *pipelines)
{
    if (cache != VK_NULL_HANDLE) {
        FakeFind(VK_OBJECT_TYPE_PIPELINE_CACHE, FAKE_HANDLE(cache));
    }
    fake.last_compute_pipeline_cache = cache;
    return FakeCreatePipeline("vkCreateComputePipelines", infos->layout, pipelines);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreatePipelineCache(VkDevice device, const VkPipelineCacheCreateInfo *info, const VkAllocationCallbacks *allocator, VkPipelineCache *cache)
{
    FakeObject *object;
    *cache = VK_NULL_HANDLE;
    fake.last_pipeline_cache_initial_size = info ? info->initialDataSize : 0;
    if (FakeFails("vkCreatePipelineCache")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    object = FakeCreate(VK_OBJECT_TYPE_PIPELINE_CACHE);
    if (info && info->initialDataSize > 0 && info->pInitialData != NULL) {
        object->memory = SDL_malloc(info->initialDataSize);
        if (object->memory) {
            SDL_memcpy(object->memory, info->pInitialData, info->initialDataSize);
            object->size = info->initialDataSize;
        }
    } else {
        static const Uint8 default_data[16] = {
            0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x42, 0x55, 0x46, 0x31, 0xAA, 0xBB, 0xCC, 0xDD
        };
        object->memory = SDL_malloc(sizeof(default_data));
        if (object->memory) {
            SDL_memcpy(object->memory, default_data, sizeof(default_data));
            object->size = sizeof(default_data);
        }
    }
    *cache = (VkPipelineCache)(uintptr_t)object;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPipelineCacheData(VkDevice device, VkPipelineCache cache, size_t *data_size, void *data)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_PIPELINE_CACHE, FAKE_HANDLE(cache));
    if (!object) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    if (FakeFails("vkGetPipelineCacheData")) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    if (data == NULL) {
        *data_size = (size_t)object->size;
        return VK_SUCCESS;
    }
    if (fake.pipeline_cache_incomplete_once) {
        fake.pipeline_cache_incomplete_once = false;
        *data_size = (size_t)(object->size > 4 ? object->size - 4 : object->size);
        return VK_INCOMPLETE;
    }
    if (*data_size < (size_t)object->size) {
        return VK_INCOMPLETE;
    }
    *data_size = (size_t)object->size;
    if (object->size > 0 && object->memory) {
        SDL_memcpy(data, object->memory, (size_t)object->size);
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroyPipelineCache(VkDevice device, VkPipelineCache cache, const VkAllocationCallbacks *allocator)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_PIPELINE_CACHE, FAKE_HANDLE(cache));
    if (object) {
        SDL_free(object->memory);
        object->memory = NULL;
    }
    FakeDestroy(VK_OBJECT_TYPE_PIPELINE_CACHE, FAKE_HANDLE(cache));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks *allocator)
{
    FakeDestroy(VK_OBJECT_TYPE_PIPELINE, FAKE_HANDLE(pipeline));
}

/* Memory */

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkAllocateMemory(VkDevice device, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *allocator, VkDeviceMemory *memory)
{
    FakeObject *object;
    if (FakeFails("vkAllocateMemory")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    object = FakeCreate(VK_OBJECT_TYPE_DEVICE_MEMORY);
    object->size = info->allocationSize;
    fake.last_allocated_memory_type = info->memoryTypeIndex;
    *memory = (VkDeviceMemory)(uintptr_t)object;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks *allocator)
{
    FakeDestroy(VK_OBJECT_TYPE_DEVICE_MEMORY, FAKE_HANDLE(memory));
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkMapMemory(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void **data)
{
    FakeObject *object = FakeFind(VK_OBJECT_TYPE_DEVICE_MEMORY, FAKE_HANDLE(memory));
    if (!object || FakeFails("vkMapMemory")) {
        return VK_ERROR_MEMORY_MAP_FAILED;
    }
    object->memory = calloc(1, (size_t)object->size);
    if (!object->memory) {
        return VK_ERROR_MEMORY_MAP_FAILED;
    }
    *data = object->memory;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetBufferMemoryRequirements(VkDevice device, VkBuffer buffer, VkMemoryRequirements *requirements)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(buffer));
    requirements->size = object ? object->size : 0;
    requirements->alignment = 256;
    requirements->memoryTypeBits = fake.enable_lazily_allocated_memory ? 0x3u : 0x1u;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetImageMemoryRequirements(VkDevice device, VkImage image, VkMemoryRequirements *requirements)
{
    const FakeObject *object = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image));
    requirements->size = object ? object->size : 0;
    requirements->alignment = 256;
    requirements->memoryTypeBits = fake.enable_lazily_allocated_memory ? 0x3u : 0x1u;
}

static VkResult FakeBindMemory(const char *function, VkObjectType type, Uint64 handle, VkDeviceMemory memory, VkDeviceSize offset)
{
    FakeObject *object = FakeFind(type, handle);
    FakeObject *memory_object = FakeFind(VK_OBJECT_TYPE_DEVICE_MEMORY, FAKE_HANDLE(memory));
    if (!object || !memory_object || FakeFails(function)) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    object->bound_memory = memory_object;
    object->memory_offset = offset;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkBindBufferMemory(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset)
{
    return FakeBindMemory("vkBindBufferMemory", VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(buffer), memory, offset);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkBindImageMemory(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize offset)
{
    return FakeBindMemory("vkBindImageMemory", VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image), memory, offset);
}

/* Descriptor sets */

static Uint32 FakeMaxUniformBufferRange(void)
{
    return fake.max_uniform_buffer_range ? fake.max_uniform_buffer_range : 65536;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkAllocateDescriptorSets(VkDevice device, const VkDescriptorSetAllocateInfo *info, VkDescriptorSet *sets)
{
    Uint32 i, j;
    FakeObject *pool = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_POOL, FAKE_HANDLE(info->descriptorPool));

    if (!pool || FakeFails("vkAllocateDescriptorSets")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    for (i = 0; i < info->descriptorSetCount; ++i) {
        const FakeObject *layout = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, FAKE_HANDLE(info->pSetLayouts[i]));
        FakeObject *set = FakeCreate(VK_OBJECT_TYPE_DESCRIPTOR_SET);
        set->owner = pool;
        if (layout) {
            set->num_bindings = layout->num_bindings;
            SDL_memcpy(set->bindings, layout->bindings, sizeof(set->bindings));
            for (j = 0; j < layout->num_bindings; ++j) {
                if (pool->num_descriptors[layout->bindings[j].descriptorType] == 0) {
                    FakeError("a descriptor pool has too few descriptors of a type");
                    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
                }
                --pool->num_descriptors[layout->bindings[j].descriptorType];
            }
        }
        sets[i] = (VkDescriptorSet)(uintptr_t)set;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkUpdateDescriptorSets(VkDevice device, uint32_t num_writes, const VkWriteDescriptorSet *writes, uint32_t num_copies, const VkCopyDescriptorSet *copies)
{
    Uint32 i, j;

    for (i = 0; i < num_writes; ++i) {
        FakeObject *set = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_SET, FAKE_HANDLE(writes[i].dstSet));
        if (!set) {
            continue;
        }
        for (j = 0; j < set->num_bindings; ++j) {
            if (set->bindings[j].binding == writes[i].dstBinding) {
                break;
            }
        }
        if (j == set->num_bindings) {
            FakeError("a descriptor is written to a binding that the set doesn't have");
        } else if (set->bindings[j].descriptorType != writes[i].descriptorType) {
            FakeError("a descriptor is written to a binding of another type");
        } else if (writes[i].pBufferInfo) {
            set->buffer_infos[j] = *writes[i].pBufferInfo;
            if (writes[i].descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC &&
                (set->buffer_infos[j].range == 0 || set->buffer_infos[j].range > FakeMaxUniformBufferRange())) {
                FakeError("the range of a uniform buffer is not valid");
            }
            FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(set->buffer_infos[j].buffer));
        } else if (writes[i].pImageInfo) {
            set->image_infos[j] = *writes[i].pImageInfo;
            if (writes[i].descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) {
                fake.last_sampled_image_layout = writes[i].pImageInfo->imageLayout;
            }
            FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(set->image_infos[j].imageView));
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBindDescriptorSets(VkCommandBuffer command_buffer, VkPipelineBindPoint bind_point, VkPipelineLayout layout, uint32_t first, uint32_t count, const VkDescriptorSet *sets, uint32_t num_offsets, const uint32_t *offsets)
{
    Uint32 i;
    for (i = 0; i < count && first + i < SDL_arraysize(fake.bound_sets); ++i) {
        fake.bound_sets[first + i] = FakeFind(VK_OBJECT_TYPE_DESCRIPTOR_SET, FAKE_HANDLE(sets[i]));
    }
}

/* Command buffers. All commands go to the same imaginary queue, so one set of bindings is enough. */

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *command_buffers)
{
    FakeObject *object;
    if (FakeFails("vkAllocateCommandBuffers")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    object = FakeCreate(VK_OBJECT_TYPE_COMMAND_BUFFER);
    object->owner = FakeFind(VK_OBJECT_TYPE_COMMAND_POOL, FAKE_HANDLE(info->commandPool));
    *command_buffers = (VkCommandBuffer)object;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkFreeCommandBuffers(VkDevice device, VkCommandPool pool, uint32_t count, const VkCommandBuffer *command_buffers)
{
    Uint32 i;
    for (i = 0; i < count; ++i) {
        FakeDestroy(VK_OBJECT_TYPE_COMMAND_BUFFER, FAKE_HANDLE(command_buffers[i]));
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkBeginCommandBuffer(VkCommandBuffer command_buffer, const VkCommandBufferBeginInfo *info)
{
    if (FakeFails("vkBeginCommandBuffer")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEndCommandBuffer(VkCommandBuffer command_buffer)
{
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkResetCommandBuffer(VkCommandBuffer command_buffer, VkCommandBufferResetFlags flags)
{
    if (FakeFails("vkResetCommandBuffer")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return VK_SUCCESS;
}

/* A draw or a dispatch uses all descriptors of the sets that are bound */
static void FakeUseSets(Uint32 num_sets)
{
    Uint32 i, j;
    for (i = 0; i < num_sets; ++i) {
        const FakeObject *set = fake.bound_sets[i];
        if (!set) {
            FakeError("a descriptor set is missing");
            continue;
        }
        for (j = 0; j < set->num_bindings; ++j) {
            if (!set->buffer_infos[j].buffer && !set->image_infos[j].imageView) {
                FakeError("a descriptor has never been written");
            }
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBeginRenderPass(VkCommandBuffer command_buffer, const VkRenderPassBeginInfo *info, VkSubpassContents contents)
{
    const FakeObject *render_pass = FakeFind(VK_OBJECT_TYPE_RENDER_PASS, FAKE_HANDLE(info->renderPass));
    fake.framebuffer = FakeFind(VK_OBJECT_TYPE_FRAMEBUFFER, FAKE_HANDLE(info->framebuffer));
    if (render_pass && fake.framebuffer && render_pass->num_attachments != fake.framebuffer->num_attachments) {
        FakeError("the framebuffer doesn't have the attachments of the render pass");
    }
    fake.last_clear_value_count = SDL_min(info->clearValueCount, (Uint32)SDL_arraysize(fake.last_clear_values));
    if (fake.last_clear_value_count > 0 && info->pClearValues) {
        SDL_memcpy(fake.last_clear_values, info->pClearValues, fake.last_clear_value_count * sizeof(VkClearValue));
    }
    fake.in_render_pass = true;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdEndRenderPass(VkCommandBuffer command_buffer)
{
    if (!fake.in_render_pass) {
        FakeError("a render pass ends that hasn't begun");
    }
    fake.in_render_pass = false;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBindPipeline(VkCommandBuffer command_buffer, VkPipelineBindPoint bind_point, VkPipeline pipeline)
{
    fake.pipeline = FakeFind(VK_OBJECT_TYPE_PIPELINE, FAKE_HANDLE(pipeline));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdDraw(VkCommandBuffer command_buffer, uint32_t num_vertices, uint32_t num_instances, uint32_t first_vertex, uint32_t first_instance)
{
    if (!fake.in_render_pass) {
        FakeError("a draw is outside of a render pass");
    }
    FakeUseSets(4);
    ++fake.num_draws;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdDispatch(VkCommandBuffer command_buffer, uint32_t x, uint32_t y, uint32_t z)
{
    FakeUseSets(3);
    ++fake.num_dispatches;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdCopyBuffer(VkCommandBuffer command_buffer, VkBuffer source, VkBuffer destination, uint32_t count, const VkBufferCopy *regions)
{
    FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(source));
    FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(destination));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdPipelineBarrier(VkCommandBuffer command_buffer, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages, VkDependencyFlags flags, uint32_t num_memory_barriers, const VkMemoryBarrier *memory_barriers, uint32_t num_buffer_barriers, const VkBufferMemoryBarrier *buffer_barriers, uint32_t num_image_barriers, const VkImageMemoryBarrier *image_barriers)
{
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdResetQueryPool(VkCommandBuffer command_buffer, VkQueryPool pool, uint32_t first, uint32_t count)
{
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdSetViewport(VkCommandBuffer command_buffer, uint32_t first, uint32_t count, const VkViewport *viewports)
{
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdSetScissor(VkCommandBuffer command_buffer, uint32_t first, uint32_t count, const VkRect2D *scissors)
{
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdSetBlendConstants(VkCommandBuffer command_buffer, const float constants[4])
{
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdSetStencilReference(VkCommandBuffer command_buffer, VkStencilFaceFlags faces, uint32_t reference)
{
}

/* Synchronization. Everything has finished as soon as it is submitted. */

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    return FakeFails("vkQueueSubmit") ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkDeviceWaitIdle(VkDevice device)
{
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetFenceStatus(VkDevice device, VkFence fence)
{
    return fake.busy ? VK_NOT_READY : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkResetFences(VkDevice device, uint32_t count, const VkFence *fences)
{
    return VK_SUCCESS;
}

/* Instance and device */

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateInstance(const VkInstanceCreateInfo *info, const VkAllocationCallbacks *allocator, VkInstance *instance)
{
    Uint32 i;
    const VkBaseInStructure *node;

    if (FakeFails("vkCreateInstance")) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    fake.last_instance_gpu_validation_enabled = false;
    fake.last_instance_had_validation_features_ext = false;
    if (info) {
        for (i = 0; i < info->enabledExtensionCount; ++i) {
            if (SDL_strcmp(info->ppEnabledExtensionNames[i], VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME) == 0) {
                fake.last_instance_had_validation_features_ext = true;
            }
        }
        for (node = (const VkBaseInStructure *)info->pNext; node; node = node->pNext) {
            if (node->sType == VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT) {
                const VkValidationFeaturesEXT *vf = (const VkValidationFeaturesEXT *)node;
                for (i = 0; i < vf->enabledValidationFeatureCount; ++i) {
                    if (vf->pEnabledValidationFeatures[i] == VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT) {
                        fake.last_instance_gpu_validation_enabled = true;
                    }
                }
            }
        }
    }
    ++fake.num_instances_created;
    *instance = (VkInstance)FakeCreate(VK_OBJECT_TYPE_INSTANCE);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroyInstance(VkInstance instance, const VkAllocationCallbacks *allocator)
{
    FakeDestroy(VK_OBJECT_TYPE_INSTANCE, FAKE_HANDLE(instance));
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateDevice(VkPhysicalDevice physical_device, const VkDeviceCreateInfo *info, const VkAllocationCallbacks *allocator, VkDevice *device)
{
    if (FakeFails("vkCreateDevice")) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    *device = (VkDevice)FakeCreate(VK_OBJECT_TYPE_DEVICE);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroyDevice(VkDevice device, const VkAllocationCallbacks *allocator)
{
    FakeDestroy(VK_OBJECT_TYPE_DEVICE, FAKE_HANDLE(device));
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue *queue)
{
    *queue = (VkQueue)device;
}

static VkResult FakeExtensions(const char *const *names, Uint32 num_names, uint32_t *count, VkExtensionProperties *properties)
{
    Uint32 i;
    if (properties) {
        for (i = 0; i < num_names; ++i) {
            SDL_zero(properties[i]);
            SDL_strlcpy(properties[i].extensionName, names[i], sizeof(properties[i].extensionName));
        }
    }
    *count = num_names;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *properties)
{
    const char *names[5];
    Uint32 n = 0;
    if (layer) {
        if (fake.enable_validation_features && SDL_strcmp(layer, "VK_LAYER_KHRONOS_validation") == 0) {
            names[n++] = VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME;
        }
        return FakeExtensions(names, n, count, properties);
    }
    names[n++] = "VK_KHR_surface";
    if (fake.enable_debug_utils) {
        names[n++] = "VK_EXT_debug_utils";
    }
    if (fake.enable_present_wait || fake.enable_present_wait2) {
        names[n++] = "VK_KHR_get_physical_device_properties2";
    }
    return FakeExtensions(names, n, count, properties);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkSetDebugUtilsObjectNameEXT(VkDevice device, const VkDebugUtilsObjectNameInfoEXT *info)
{
    (void)device;
    if (info && info->pObjectName) {
        if (info->objectType == VK_OBJECT_TYPE_COMMAND_POOL) {
            ++fake.num_named_command_pools;
            SDL_strlcpy(fake.last_command_pool_name, info->pObjectName, sizeof(fake.last_command_pool_name));
        } else if (info->objectType == VK_OBJECT_TYPE_COMMAND_BUFFER) {
            ++fake.num_named_command_buffers;
            SDL_strlcpy(fake.last_command_buffer_name, info->pObjectName, sizeof(fake.last_command_buffer_name));
        }
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdBeginDebugUtilsLabelEXT(VkCommandBuffer commandBuffer, const VkDebugUtilsLabelEXT *labelInfo)
{
    (void)commandBuffer;
    (void)labelInfo;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdEndDebugUtilsLabelEXT(VkCommandBuffer commandBuffer)
{
    (void)commandBuffer;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkCmdInsertDebugUtilsLabelEXT(VkCommandBuffer commandBuffer, const VkDebugUtilsLabelEXT *labelInfo)
{
    (void)commandBuffer;
    (void)labelInfo;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice device, const char *layer, uint32_t *count, VkExtensionProperties *properties)
{
    const char *names[8];
    Uint32 n = 0;
    names[n++] = "VK_KHR_swapchain";
    names[n++] = "VK_KHR_maintenance1";
    if (fake.enable_present_wait) {
        names[n++] = "VK_KHR_present_id";
        names[n++] = "VK_KHR_present_wait";
    }
    if (fake.enable_present_wait2) {
        names[n++] = "VK_KHR_present_id2";
        names[n++] = "VK_KHR_present_wait2";
    }
    if (fake.enable_display_timing) {
        names[n++] = "VK_GOOGLE_display_timing";
    }
    return FakeExtensions(names, n, count, properties);
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumerateInstanceLayerProperties(uint32_t *count, VkLayerProperties *properties)
{
    if (!fake.enable_validation_layer) {
        *count = 0;
        return VK_SUCCESS;
    }
    if (!properties) {
        *count = 1;
        return VK_SUCCESS;
    }
    if (*count >= 1) {
        SDL_zerop(&properties[0]);
        SDL_strlcpy(properties[0].layerName, "VK_LAYER_KHRONOS_validation", sizeof(properties[0].layerName));
        *count = 1;
    }
    return VK_SUCCESS;
}

/* The handle of a physical device is a pointer to its amount of memory */
static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumeratePhysicalDevices(VkInstance instance, uint32_t *count, VkPhysicalDevice *devices)
{
    Uint32 i;
    if (devices) {
        for (i = 0; i < fake.num_devices; ++i) {
            devices[i] = (VkPhysicalDevice)&fake.device_memory[i];
        }
    }
    *count = fake.num_devices;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceFeatures(VkPhysicalDevice device, VkPhysicalDeviceFeatures *features)
{
    VkBool32 *feature = (VkBool32 *)features;
    size_t i;
    for (i = 0; i < sizeof(*features) / sizeof(*feature); ++i) {
        feature[i] = VK_TRUE;
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceFeatures2KHR(VkPhysicalDevice device, VkPhysicalDeviceFeatures2 *features)
{
    VkBaseOutStructure *node;
    fake_vkGetPhysicalDeviceFeatures(device, &features->features);
    for (node = (VkBaseOutStructure *)features->pNext; node; node = node->pNext) {
        if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR) {
            ((VkPhysicalDevicePresentIdFeaturesKHR *)node)->presentId = fake.enable_present_wait ? VK_TRUE : VK_FALSE;
        } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR) {
            ((VkPhysicalDevicePresentWaitFeaturesKHR *)node)->presentWait = fake.enable_present_wait ? VK_TRUE : VK_FALSE;
        } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR) {
            ((VkPhysicalDevicePresentId2FeaturesKHR *)node)->presentId2 = fake.enable_present_wait2 ? VK_TRUE : VK_FALSE;
        } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR) {
            ((VkPhysicalDevicePresentWait2FeaturesKHR *)node)->presentWait2 = fake.enable_present_wait2 ? VK_TRUE : VK_FALSE;
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice device, uint32_t *count, VkQueueFamilyProperties *properties)
{
    if (properties) {
        SDL_zerop(properties);
        properties->queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
        properties->queueCount = 1;
    }
    *count = 1;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceImageFormatProperties(VkPhysicalDevice device, VkFormat format, VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties *properties)
{
    fake.last_format_query_usage = usage;
    SDL_zerop(properties);
    if (format >= VK_FORMAT_D16_UNORM && (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        return VK_ERROR_FORMAT_NOT_SUPPORTED; /* depth and compressed formats */
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice device, VkPhysicalDeviceMemoryProperties *properties)
{
    SDL_zerop(properties);
    properties->memoryHeapCount = 1;
    properties->memoryHeaps[0].size = *(const VkDeviceSize *)device;
    properties->memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    properties->memoryTypeCount = fake.enable_lazily_allocated_memory ? 2 : 1;
    properties->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (fake.enable_lazily_allocated_memory) {
        properties->memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties *properties)
{
    const int index = (int)((const VkDeviceSize *)device - fake.device_memory);

    SDL_zerop(properties);
    properties->apiVersion = VK_API_VERSION_1_0;
    properties->vendorID = 0x1234;
    properties->deviceID = 0x5678;
    properties->driverVersion = 0x00010002;
    SDL_memcpy(properties->pipelineCacheUUID, fake.pipeline_cache_uuid, sizeof(properties->pipelineCacheUUID));
    properties->deviceType = fake.device_types[index];
    properties->limits.bufferImageGranularity = fake.buffer_image_granularity;
    properties->limits.maxUniformBufferRange = FakeMaxUniformBufferRange();
    properties->limits.minUniformBufferOffsetAlignment = 256;
    properties->limits.framebufferColorSampleCounts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;
    SDL_snprintf(properties->deviceName, sizeof(properties->deviceName), "Fake GPU %d", index);
}

static const struct
{
    const char *name;
    PFN_vkVoidFunction function;
} fake_functions[] = {
#define FAKE_FUNCTION(name) { #name, (PFN_vkVoidFunction)fake_##name }
    FAKE_FUNCTION(vkAllocateCommandBuffers),
    FAKE_FUNCTION(vkAllocateDescriptorSets),
    FAKE_FUNCTION(vkAllocateMemory),
    FAKE_FUNCTION(vkBeginCommandBuffer),
    FAKE_FUNCTION(vkBindBufferMemory),
    FAKE_FUNCTION(vkBindImageMemory),
    FAKE_FUNCTION(vkCmdBeginRenderPass),
    FAKE_FUNCTION(vkCmdBindDescriptorSets),
    FAKE_FUNCTION(vkCmdBindPipeline),
    FAKE_FUNCTION(vkCmdCopyBuffer),
    FAKE_FUNCTION(vkCmdDispatch),
    FAKE_FUNCTION(vkCmdBeginDebugUtilsLabelEXT),
    FAKE_FUNCTION(vkCmdDraw),
    FAKE_FUNCTION(vkCmdEndDebugUtilsLabelEXT),
    FAKE_FUNCTION(vkCmdEndRenderPass),
    FAKE_FUNCTION(vkCmdInsertDebugUtilsLabelEXT),
    FAKE_FUNCTION(vkCmdPipelineBarrier),
    FAKE_FUNCTION(vkCmdResetQueryPool),
    FAKE_FUNCTION(vkCmdSetBlendConstants),
    FAKE_FUNCTION(vkCmdSetScissor),
    FAKE_FUNCTION(vkCmdSetStencilReference),
    FAKE_FUNCTION(vkCmdSetViewport),
    FAKE_FUNCTION(vkCreateBuffer),
    FAKE_FUNCTION(vkCreateCommandPool),
    FAKE_FUNCTION(vkCreateComputePipelines),
    FAKE_FUNCTION(vkCreateDescriptorPool),
    FAKE_FUNCTION(vkCreateDescriptorSetLayout),
    FAKE_FUNCTION(vkCreateDevice),
    FAKE_FUNCTION(vkCreateFence),
    FAKE_FUNCTION(vkCreateFramebuffer),
    FAKE_FUNCTION(vkCreateGraphicsPipelines),
    FAKE_FUNCTION(vkCreateImage),
    FAKE_FUNCTION(vkCreateImageView),
    FAKE_FUNCTION(vkCreateInstance),
    FAKE_FUNCTION(vkCreatePipelineCache),
    FAKE_FUNCTION(vkCreatePipelineLayout),
    FAKE_FUNCTION(vkCreateQueryPool),
    FAKE_FUNCTION(vkCreateRenderPass),
    FAKE_FUNCTION(vkCreateSampler),
    FAKE_FUNCTION(vkCreateShaderModule),
    FAKE_FUNCTION(vkDestroyBuffer),
    FAKE_FUNCTION(vkDestroyCommandPool),
    FAKE_FUNCTION(vkDestroyDescriptorPool),
    FAKE_FUNCTION(vkDestroyDescriptorSetLayout),
    FAKE_FUNCTION(vkDestroyDevice),
    FAKE_FUNCTION(vkDestroyFence),
    FAKE_FUNCTION(vkDestroyFramebuffer),
    FAKE_FUNCTION(vkDestroyImage),
    FAKE_FUNCTION(vkDestroyImageView),
    FAKE_FUNCTION(vkDestroyInstance),
    FAKE_FUNCTION(vkDestroyPipeline),
    FAKE_FUNCTION(vkDestroyPipelineCache),
    FAKE_FUNCTION(vkDestroyPipelineLayout),
    FAKE_FUNCTION(vkDestroyQueryPool),
    FAKE_FUNCTION(vkDestroyRenderPass),
    FAKE_FUNCTION(vkDestroySampler),
    FAKE_FUNCTION(vkDestroyShaderModule),
    FAKE_FUNCTION(vkDeviceWaitIdle),
    FAKE_FUNCTION(vkEndCommandBuffer),
    FAKE_FUNCTION(vkEnumerateDeviceExtensionProperties),
    FAKE_FUNCTION(vkEnumerateInstanceExtensionProperties),
    FAKE_FUNCTION(vkEnumerateInstanceLayerProperties),
    FAKE_FUNCTION(vkEnumeratePhysicalDevices),
    FAKE_FUNCTION(vkFreeCommandBuffers),
    FAKE_FUNCTION(vkFreeMemory),
    FAKE_FUNCTION(vkGetBufferMemoryRequirements),
    FAKE_FUNCTION(vkGetDeviceQueue),
    FAKE_FUNCTION(vkGetFenceStatus),
    FAKE_FUNCTION(vkGetImageMemoryRequirements),
    FAKE_FUNCTION(vkGetPhysicalDeviceFeatures),
    FAKE_FUNCTION(vkGetPhysicalDeviceFeatures2KHR),
    FAKE_FUNCTION(vkGetPhysicalDeviceImageFormatProperties),
    FAKE_FUNCTION(vkGetPhysicalDeviceMemoryProperties),
    FAKE_FUNCTION(vkGetPhysicalDeviceProperties),
    FAKE_FUNCTION(vkGetPipelineCacheData),
    FAKE_FUNCTION(vkGetPhysicalDeviceQueueFamilyProperties),
    FAKE_FUNCTION(vkMapMemory),
    FAKE_FUNCTION(vkQueueSubmit),
    FAKE_FUNCTION(vkResetCommandBuffer),
    FAKE_FUNCTION(vkResetFences),
    FAKE_FUNCTION(vkSetDebugUtilsObjectNameEXT),
    FAKE_FUNCTION(vkUpdateDescriptorSets),
#undef FAKE_FUNCTION
};

static PFN_vkVoidFunction FakeGetProcAddr(const char *name)
{
    size_t i;
    if (fake.get_function) {
        PFN_vkVoidFunction function = fake.get_function(name);
        if (function) {
            return function;
        }
    }
    for (i = 0; i < SDL_arraysize(fake_functions); ++i) {
        if (SDL_strcmp(fake_functions[i].name, name) == 0) {
            return fake_functions[i].function;
        }
    }
    return NULL;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_vkGetDeviceProcAddr(VkDevice device, const char *name)
{
    return FakeGetProcAddr(name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (fake.missing_function && SDL_strcmp(name, fake.missing_function) == 0) {
        return NULL;
    }
    if (SDL_strcmp(name, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)fake_vkGetDeviceProcAddr;
    }
    return FakeGetProcAddr(name);
}

/* The Vulkan part of a video driver */

static bool FakeVideo_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    ++fake.libraries_loaded;
    _this->vulkan_config.vkGetInstanceProcAddr = (void *)fake_vkGetInstanceProcAddr;
    return true;
}

static void FakeVideo_UnloadLibrary(SDL_VideoDevice *_this)
{
    --fake.libraries_loaded;
    _this->vulkan_config.vkGetInstanceProcAddr = NULL;
}

static char const *const *FakeVideo_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count)
{
    static const char *const names[] = { "VK_KHR_surface" };
    *count = SDL_arraysize(names);
    return names;
}

static bool FakeVideo_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance, const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    return SDL_Unsupported();
}

static SDL_AssertState SDLCALL FakeAssertionHandler(const SDL_AssertData *data, void *userdata)
{
    printf("%s:%d: assertion failed: %s\n", data->filename, data->linenum, data->condition);
    fflush(stdout);
    return SDL_ASSERTION_ABORT;
}

/* Starts SDL with the fake Vulkan driver, or skips the test if this SDL has no Vulkan GPU backend. */
static void FakeVulkan_Init(void)
{
    SDL_VideoDevice *video;
    bool found = false;
    int i;

    for (i = 0; i < SDL_GetNumGPUDrivers(); ++i) {
        if (SDL_strcmp(SDL_GetGPUDriver(i), "vulkan") == 0) {
            found = true;
        }
    }
    if (!found) {
        SKIP("SDL was built without the Vulkan GPU driver");
    }

    SDL_SetAssertionHandler(FakeAssertionHandler, NULL);
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("there is no dummy video driver");
    }
    video = SDL_GetVideoDevice();
    video->Vulkan_LoadLibrary = FakeVideo_LoadLibrary;
    video->Vulkan_UnloadLibrary = FakeVideo_UnloadLibrary;
    video->Vulkan_GetInstanceExtensions = FakeVideo_GetInstanceExtensions;
    video->Vulkan_CreateSurface = FakeVideo_CreateSurface;

    fake.num_devices = 1;
    fake.device_types[0] = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    fake.device_memory[0] = (VkDeviceSize)4 << 30;
    fake.buffer_image_granularity = 1;
}

#endif /* fake_vulkan_h_ */
