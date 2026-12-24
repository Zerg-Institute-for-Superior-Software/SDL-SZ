/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Memory, copies and barriers in the Vulkan GPU driver */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_vulkan.h"
#include "tracked_vulkan.h"

#include "gpu/SDL_sysgpu.h"

#define MEBIBYTE (1024 * 1024)

#define TRANSFER_BUFFER_SIZE 256

/* An empty SPIR-V module */
static const Uint32 spirv_code[] = { 0x07230203, 0x00010000, 0, 1, 0 };

/* A thread that creates a resource stops at one place, until the main thread lets it go on */
static struct
{
    SDL_ThreadID thread;
    const char *where; /* a function of the driver, or one of the allocator after the resource has got its memory */
    int skip;          /* the number of calls of this function that don't stop it */
    FakeObject *object; /* the resource */
    SDL_Semaphore *stopped;
    SDL_Semaphore *go_on;
} loader;

static void StopLoader(const char *where)
{
    if (!loader.where || SDL_GetCurrentThreadID() != loader.thread || SDL_strcmp(where, loader.where) != 0) {
        return;
    }
    if (loader.skip > 0) {
        --loader.skip;
        return;
    }
    loader.where = NULL;
    SDL_SignalSemaphore(loader.stopped);
    SDL_WaitSemaphore(loader.go_on);
}

static void StopLoaderAfterBinding(const char *where, VkObjectType type, Uint64 handle)
{
    if (loader.where && SDL_GetCurrentThreadID() == loader.thread) {
        loader.object = FakeFind(type, handle);
    }
    StopLoader(where);
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkBindBufferMemory(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset)
{
    const VkResult result = fake_vkBindBufferMemory(device, buffer, memory, offset);
    StopLoaderAfterBinding("vkBindBufferMemory", VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(buffer));
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkBindImageMemory(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize offset)
{
    const VkResult result = fake_vkBindImageMemory(device, image, memory, offset);
    StopLoaderAfterBinding("vkBindImageMemory", VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(image));
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkCreateBuffer(VkDevice device, const VkBufferCreateInfo *info, const VkAllocationCallbacks *allocator, VkBuffer *buffer)
{
    const VkResult result = fake_vkCreateBuffer(device, info, allocator, buffer);
    if (result == VK_SUCCESS) {
        TrackNewBuffer(*buffer);
    }
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkCreateImage(VkDevice device, const VkImageCreateInfo *info, const VkAllocationCallbacks *allocator, VkImage *image)
{
    const VkResult result = fake_vkCreateImage(device, info, allocator, image);
    if (result == VK_SUCCESS) {
        TrackNewImage(*image, info);
    }
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkCreateImageView(VkDevice device, const VkImageViewCreateInfo *info, const VkAllocationCallbacks *allocator, VkImageView *view)
{
    VkResult result;

    StopLoader("vkCreateImageView");
    result = fake_vkCreateImageView(device, info, allocator, view);
    if (result == VK_SUCCESS) {
        TrackNewImageView(*view, info);
    }
    return result;
}

static const FakeObject *recorded_barrier_buffer;
static VkPipelineStageFlags recorded_barrier_src_stages;
static VkPipelineStageFlags recorded_barrier_dst_stages;
static VkAccessFlags recorded_barrier_src_access;
static VkAccessFlags recorded_barrier_dst_access;
static const FakeObject *recorded_barrier_image;
static VkPipelineStageFlags recorded_image_dst_stages;
static int recorded_image_barriers;

static VKAPI_ATTR void VKAPI_CALL test_vkCmdPipelineBarrier(VkCommandBuffer command_buffer, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages, VkDependencyFlags flags, uint32_t num_memory_barriers, const VkMemoryBarrier *memory_barriers, uint32_t num_buffer_barriers, const VkBufferMemoryBarrier *buffer_barriers, uint32_t num_image_barriers, const VkImageMemoryBarrier *image_barriers)
{
    Uint32 i;

    if (num_image_barriers == 1 && image_barriers[0].oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        StopLoader("vkCmdPipelineBarrier");
    } else if (loader.object) {
        StopLoader("first use");
    }
    for (i = 0; i < num_buffer_barriers; ++i) {
        if (recorded_barrier_buffer && FAKE_HANDLE(buffer_barriers[i].buffer) == FAKE_HANDLE(recorded_barrier_buffer)) {
            recorded_barrier_src_stages = src_stages;
            recorded_barrier_dst_stages = dst_stages;
            recorded_barrier_src_access = buffer_barriers[i].srcAccessMask;
            recorded_barrier_dst_access = buffer_barriers[i].dstAccessMask;
        }
        TrackBufferBarrier(command_buffer, &buffer_barriers[i], src_stages, dst_stages);
    }
    for (i = 0; i < num_image_barriers; ++i) {
        if (recorded_barrier_image && FAKE_HANDLE(image_barriers[i].image) == FAKE_HANDLE(recorded_barrier_image)) {
            ++recorded_image_barriers;
            recorded_image_dst_stages = dst_stages;
        }
        TrackImageBarrier(command_buffer, &image_barriers[i], src_stages, dst_stages);
    }
}

/* Copies between images and buffers */
static int num_copies;

/* The source of the last copy between buffers */
static const FakeObject *copied_buffer;

/* The buffer or image that the last copy from a buffer has written to */
static const FakeObject *copy_destination;

static VKAPI_ATTR void VKAPI_CALL test_vkCmdCopyBuffer(VkCommandBuffer command_buffer, VkBuffer source, VkBuffer destination, uint32_t count, const VkBufferCopy *regions)
{
    StopLoader("vkCmdCopyBuffer");
    copied_buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(source));
    copy_destination = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(destination));
    TrackBufferUse(command_buffer, source, VK_PIPELINE_STAGE_TRANSFER_BIT, false, "vkCmdCopyBuffer");
    TrackBufferUse(command_buffer, destination, VK_PIPELINE_STAGE_TRANSFER_BIT, true, "vkCmdCopyBuffer");
}

/* Called once, before the driver copies an image to move it */
static void (*before_copying_image)(void);

static VKAPI_ATTR void VKAPI_CALL test_vkCmdCopyImage(VkCommandBuffer command_buffer, VkImage source, VkImageLayout source_layout, VkImage destination, VkImageLayout destination_layout, uint32_t count, const VkImageCopy *regions)
{
    Uint32 i;

    if (before_copying_image) {
        void (*callback)(void) = before_copying_image;
        before_copying_image = NULL;
        callback();
    }
    for (i = 0; i < count; ++i) {
        TrackImageCopy(command_buffer, source, &regions[i].srcSubresource, source_layout, false, "vkCmdCopyImage");
        TrackImageCopy(command_buffer, destination, &regions[i].dstSubresource, destination_layout, true, "vkCmdCopyImage");
    }
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdCopyImageToBuffer(VkCommandBuffer command_buffer, VkImage source, VkImageLayout source_layout, VkBuffer destination, uint32_t count, const VkBufferImageCopy *regions)
{
    Uint32 i;

    for (i = 0; i < count; ++i) {
        TrackImageCopy(command_buffer, source, &regions[i].imageSubresource, source_layout, false, "vkCmdCopyImageToBuffer");
    }
    TrackBufferUse(command_buffer, destination, VK_PIPELINE_STAGE_TRANSFER_BIT, true, "vkCmdCopyImageToBuffer");
    ++num_copies;
}

static VkBufferImageCopy last_buffer_image_copy;

static VKAPI_ATTR void VKAPI_CALL test_vkCmdCopyBufferToImage(VkCommandBuffer command_buffer, VkBuffer source, VkImage destination, VkImageLayout destination_layout, uint32_t count, const VkBufferImageCopy *regions)
{
    Uint32 i;

    StopLoader("vkCmdCopyBufferToImage");
    copy_destination = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(destination));
    TrackBufferUse(command_buffer, source, VK_PIPELINE_STAGE_TRANSFER_BIT, false, "vkCmdCopyBufferToImage");
    for (i = 0; i < count; ++i) {
        last_buffer_image_copy = regions[i];
        TrackImageCopy(command_buffer, destination, &regions[i].imageSubresource, destination_layout, true, "vkCmdCopyBufferToImage");
    }
    ++num_copies;
}

typedef struct Blit
{
    const FakeObject *source;
    const FakeObject *destination;
    VkImageBlit region;
    VkFilter filter;
} Blit;

static Blit blits[32];
static int num_blits;

static VKAPI_ATTR void VKAPI_CALL test_vkCmdBlitImage(VkCommandBuffer command_buffer, VkImage source, VkImageLayout source_layout, VkImage destination, VkImageLayout destination_layout, uint32_t count, const VkImageBlit *regions, VkFilter filter)
{
    Uint32 i;

    for (i = 0; i < count; ++i) {
        TrackImageCopy(command_buffer, source, &regions[i].srcSubresource, source_layout, false, "vkCmdBlitImage");
        TrackImageCopy(command_buffer, destination, &regions[i].dstSubresource, destination_layout, true, "vkCmdBlitImage");
        REQUIRE(num_blits < SDL_arraysize(blits));
        blits[num_blits].source = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(source));
        blits[num_blits].destination = FakeFind(VK_OBJECT_TYPE_IMAGE, FAKE_HANDLE(destination));
        blits[num_blits].region = regions[i];
        blits[num_blits].filter = filter;
        ++num_blits;
    }
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdBeginRenderPass(VkCommandBuffer command_buffer, const VkRenderPassBeginInfo *info, VkSubpassContents contents)
{
    Uint32 i;

    fake_vkCmdBeginRenderPass(command_buffer, info, contents);
    for (i = 0; fake.framebuffer && i < fake.framebuffer->num_attachments; ++i) {
        TrackImageViewUse(command_buffer, fake.framebuffer->attachments[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, true, "vkCmdBeginRenderPass");
    }
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdDraw(VkCommandBuffer command_buffer, uint32_t num_vertices, uint32_t num_instances, uint32_t first_vertex, uint32_t first_instance)
{
    fake_vkCmdDraw(command_buffer, num_vertices, num_instances, first_vertex, first_instance);
    TrackDescriptorSet(command_buffer, fake.bound_sets[0], VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, false, "vkCmdDraw");
    TrackDescriptorSet(command_buffer, fake.bound_sets[2], VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, false, "vkCmdDraw");
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdDispatch(VkCommandBuffer command_buffer, uint32_t x, uint32_t y, uint32_t z)
{
    fake_vkCmdDispatch(command_buffer, x, y, z);
    TrackDescriptorSet(command_buffer, fake.bound_sets[0], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, false, "vkCmdDispatch");
    TrackDescriptorSet(command_buffer, fake.bound_sets[1], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, true, "vkCmdDispatch");
    TrackDescriptorSet(command_buffer, fake.bound_sets[2], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, false, "vkCmdDispatch");
}

/* The offsets of the uniform buffers that are bound, for each descriptor set */
static Uint32 dynamic_offsets[4][4];

static VKAPI_ATTR void VKAPI_CALL test_vkCmdBindDescriptorSets(VkCommandBuffer command_buffer, VkPipelineBindPoint bind_point, VkPipelineLayout layout, uint32_t first, uint32_t count, const VkDescriptorSet *sets, uint32_t num_offsets, const uint32_t *offsets)
{
    Uint32 i, j, num_used = 0;

    fake_vkCmdBindDescriptorSets(command_buffer, bind_point, layout, first, count, sets, num_offsets, offsets);
    REQUIRE(first + count <= SDL_arraysize(dynamic_offsets));
    for (i = first; i < first + count; ++i) {
        const FakeObject *set = fake.bound_sets[i];
        for (j = 0; set && j < set->num_bindings; ++j) {
            if (set->bindings[j].descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) {
                REQUIRE(j < SDL_arraysize(dynamic_offsets[i]) && num_used < num_offsets);
                dynamic_offsets[i][j] = offsets[num_used++];
            }
        }
    }
    CHECK_INT(num_used, num_offsets);
}

static Uint32 num_begun_queries;
static Uint32 num_ended_queries;

static void CheckQueries(uint32_t first, uint32_t count)
{
    if (first + count > 128) { /* the driver makes room for this many occlusion queries */
        FakeError("a query is not in its pool");
    }
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdBeginQuery(VkCommandBuffer command_buffer, VkQueryPool pool, uint32_t query, VkQueryControlFlags flags)
{
    CheckQueries(query, 1);
    ++num_begun_queries;
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdEndQuery(VkCommandBuffer command_buffer, VkQueryPool pool, uint32_t query)
{
    CheckQueries(query, 1);
    ++num_ended_queries;
}

static VKAPI_ATTR void VKAPI_CALL test_vkCmdWriteTimestamp(VkCommandBuffer command_buffer, VkPipelineStageFlagBits stage, VkQueryPool pool, uint32_t query)
{
}

/* Where the results of queries go */
static struct
{
    const FakeObject *buffer;
    VkDeviceSize offset;
} query_results[4];
static int num_query_results;

static VKAPI_ATTR void VKAPI_CALL test_vkCmdCopyQueryPoolResults(VkCommandBuffer command_buffer, VkQueryPool pool, uint32_t first, uint32_t count, VkBuffer destination, VkDeviceSize offset, VkDeviceSize stride, VkQueryResultFlags flags)
{
    CheckQueries(first, count);
    REQUIRE(num_query_results < SDL_arraysize(query_results));
    query_results[num_query_results].buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(destination));
    query_results[num_query_results].offset = offset;
    ++num_query_results;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkResetFences(VkDevice device, uint32_t count, const VkFence *fences)
{
    if (FakeFails("vkResetFences")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return fake_vkResetFences(device, count, fences);
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkEndCommandBuffer(VkCommandBuffer command_buffer)
{
    return FakeFails("vkEndCommandBuffer") ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL test_vkResetCommandBuffer(VkCommandBuffer command_buffer, VkCommandBufferResetFlags flags)
{
    StopLoader("vkResetCommandBuffer");
    TrackEndOfCommandBuffer(command_buffer, false);
    return fake_vkResetCommandBuffer(command_buffer, flags);
}

static int num_submits;

static VKAPI_ATTR VkResult VKAPI_CALL test_vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    if (FakeFails("vkQueueSubmit")) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    REQUIRE(count == 1 && submits[0].commandBufferCount == 1);
    TrackEndOfCommandBuffer(submits[0].pCommandBuffers[0], true);
    ++num_submits;
    return VK_SUCCESS;
}

static PFN_vkVoidFunction GetFunction(const char *name)
{
    static const struct
    {
        const char *name;
        PFN_vkVoidFunction function;
    } functions[] = {
#define TEST_FUNCTION(name) { #name, (PFN_vkVoidFunction)test_##name }
        TEST_FUNCTION(vkBindBufferMemory),
        TEST_FUNCTION(vkBindImageMemory),
        TEST_FUNCTION(vkCmdBeginQuery),
        TEST_FUNCTION(vkCmdBeginRenderPass),
        TEST_FUNCTION(vkCmdBindDescriptorSets),
        TEST_FUNCTION(vkCmdBlitImage),
        TEST_FUNCTION(vkCmdCopyBuffer),
        TEST_FUNCTION(vkCmdCopyBufferToImage),
        TEST_FUNCTION(vkCmdCopyImage),
        TEST_FUNCTION(vkCmdCopyImageToBuffer),
        TEST_FUNCTION(vkCmdCopyQueryPoolResults),
        TEST_FUNCTION(vkCmdDispatch),
        TEST_FUNCTION(vkCmdDraw),
        TEST_FUNCTION(vkCmdEndQuery),
        TEST_FUNCTION(vkCmdPipelineBarrier),
        TEST_FUNCTION(vkCmdWriteTimestamp),
        TEST_FUNCTION(vkCreateBuffer),
        TEST_FUNCTION(vkCreateImage),
        TEST_FUNCTION(vkCreateImageView),
        TEST_FUNCTION(vkEndCommandBuffer),
        TEST_FUNCTION(vkQueueSubmit),
        TEST_FUNCTION(vkResetCommandBuffer),
        TEST_FUNCTION(vkResetFences),
#undef TEST_FUNCTION
    };
    size_t i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        if (SDL_strcmp(functions[i].name, name) == 0) {
            return functions[i].function;
        }
    }
    return NULL;
}

/* An allocator that counts, and whose memory isn't zero by chance */
static SDL_AtomicInt num_allocations;
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

static void *SDLCALL FillingMalloc(size_t size)
{
    void *memory = original_malloc(size);
    if (memory) {
        SDL_memset(memory, 0xBE, size);
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    if (loader.object) {
        StopLoader("malloc");
    }
    return memory;
}

static void *SDLCALL StoppingCalloc(size_t count, size_t size)
{
    if (loader.object) {
        StopLoader("calloc");
    }
    SDL_AddAtomicInt(&num_allocations, 1);
    return original_calloc(count, size);
}

static void *SDLCALL StoppingRealloc(void *memory, size_t size)
{
    if (loader.object) {
        StopLoader("realloc");
    }
    if (!memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return original_realloc(memory, size);
}

static void SDLCALL CountingFree(void *memory)
{
    SDL_AddAtomicInt(&num_allocations, -1);
    original_free(memory);
}

static void InstallAllocator(void)
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(FillingMalloc, StoppingCalloc, StoppingRealloc, CountingFree));
}

static void UninstallAllocator(void)
{
    REQUIRE(SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free));
}

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    FakeVulkan_Init();
    fake.get_function = GetFunction;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    return device;
}

/* The driver must have used the API correctly, and must have destroyed everything */
static void DestroyDevice(SDL_GPUDevice *device)
{
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static int CountObjects(VkObjectType type)
{
    const FakeObject *object;
    int count = 0;
    for (object = fake.objects; object; object = object->next) {
        if (object->type == type) {
            ++count;
        }
    }
    return count;
}

static bool ObjectExists(VkObjectType type, const FakeObject *wanted)
{
    const FakeObject *object;
    for (object = fake.objects; object; object = object->next) {
        if (object == wanted && object->type == type) {
            return true;
        }
    }
    return false;
}

static SDL_GPUBuffer *CreateBuffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, Uint32 size)
{
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffer;

    SDL_zero(info);
    info.usage = usage;
    info.size = size;
    buffer = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffer != NULL);
    return buffer;
}

static SDL_GPUTexture *CreateTextureOfType(SDL_GPUDevice *device, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage, Uint32 width, Uint32 height, Uint32 layer_count_or_depth, Uint32 num_levels)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = type;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = usage;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = layer_count_or_depth;
    info.num_levels = num_levels;
    texture = SDL_CreateGPUTexture(device, &info);
    REQUIRE(texture != NULL);
    return texture;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureUsageFlags usage)
{
    return CreateTextureOfType(device, SDL_GPU_TEXTURETYPE_2D, usage, 4, 4, 1, 1);
}

/* Creates a pipeline. Only the numbers of bindings are taken from the description. */
static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const SDL_GPUComputePipelineCreateInfo *bindings)
{
    SDL_GPUComputePipelineCreateInfo info = *bindings;
    SDL_GPUComputePipeline *pipeline;

    info.code = (const Uint8 *)spirv_code;
    info.code_size = sizeof(spirv_code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &info);
    REQUIRE(pipeline != NULL);
    return pipeline;
}

static SDL_GPUCommandBuffer *AcquireCommandBuffer(SDL_GPUDevice *device)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    return command_buffer;
}

static void SubmitEmptyCommandBuffer(SDL_GPUDevice *device)
{
    CHECK(SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
}

/* Memory for small resources comes in blocks. When the driver has to add a block, it marks the ones that have gaps, and
 * the next submit moves the resources out of them. The first block is a special case, because it has uniform buffers. */
typedef struct SmallBuffers
{
    SDL_GPUBuffer *kept[4];
    SDL_GPUBuffer *filler[64];
    int num_fillers;
    const FakeObject *block; /* the last one that was added */
} SmallBuffers;

/* Returns what the driver made for the buffer */
static const FakeObject *AddFiller(SDL_GPUDevice *device, SmallBuffers *buffers, Uint32 size)
{
    REQUIRE(buffers->num_fillers < SDL_arraysize(buffers->filler));
    buffers->filler[buffers->num_fillers] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, size);
    ++buffers->num_fillers;
    return FakeLast(VK_OBJECT_TYPE_BUFFER);
}

static void AddBlock(SDL_GPUDevice *device, SmallBuffers *buffers, Uint32 size)
{
    const int blocks = CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY);

    do {
        buffers->block = AddFiller(device, buffers, size)->bound_memory;
    } while (CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY) == blocks);
}

/* Fills the last block, apart from some gaps that are too small for a buffer of 2 MiB */
static void LeaveGapsInBlock(SDL_GPUDevice *device, SmallBuffers *buffers)
{
    SDL_GPUBuffer *released[SDL_arraysize(buffers->kept)];
    const FakeObject *buffer;
    int i;

    for (i = 0; i < SDL_arraysize(buffers->kept); ++i) {
        released[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, MEBIBYTE);
        buffers->kept[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, MEBIBYTE);
    }
    do {
        buffer = AddFiller(device, buffers, 2 * MEBIBYTE);
        REQUIRE(buffer->bound_memory == buffers->block);
    } while (buffer->memory_offset + 2 * buffer->size <= buffers->block->size);
    for (i = 0; i < SDL_arraysize(released); ++i) {
        SDL_ReleaseGPUBuffer(device, released[i]);
    }
    SubmitEmptyCommandBuffer(device);
}

static void ReleaseSmallBuffers(SDL_GPUDevice *device, SmallBuffers *buffers)
{
    int i;

    for (i = 0; i < SDL_arraysize(buffers->kept); ++i) {
        SDL_ReleaseGPUBuffer(device, buffers->kept[i]);
    }
    for (i = 0; i < buffers->num_fillers; ++i) {
        SDL_ReleaseGPUBuffer(device, buffers->filler[i]);
    }
}

#define STORAGE_BUFFER_USAGE  (SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)
#define STORAGE_TEXTURE_USAGE (SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)

/* A buffer or a texture */
typedef struct Resource
{
    SDL_GPUBuffer *buffer;
    SDL_GPUTexture *texture;
} Resource;

static void CreateResource(SDL_GPUDevice *device, VkObjectType type, Resource *resource)
{
    if (type == VK_OBJECT_TYPE_BUFFER) {
        resource->buffer = CreateBuffer(device, STORAGE_BUFFER_USAGE, 256);
    } else {
        resource->texture = CreateTexture(device, STORAGE_TEXTURE_USAGE);
    }
}

static void ReadResource(SDL_GPUCommandBuffer *command_buffer, const Resource *resource)
{
    SDL_GPUComputePass *compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    if (resource->buffer) {
        SDL_BindGPUComputeStorageBuffers(compute_pass, 0, &resource->buffer, 1);
    } else {
        SDL_BindGPUComputeStorageTextures(compute_pass, 0, &resource->texture, 1);
    }
    SDL_EndGPUComputePass(compute_pass);
}

static void WriteResource(SDL_GPUCommandBuffer *command_buffer, const Resource *resource, bool cycle)
{
    SDL_GPUStorageBufferReadWriteBinding buffer_binding;
    SDL_GPUStorageTextureReadWriteBinding texture_binding;
    SDL_GPUComputePass *compute_pass;

    SDL_zero(buffer_binding);
    buffer_binding.buffer = resource->buffer;
    buffer_binding.cycle = cycle;
    SDL_zero(texture_binding);
    texture_binding.texture = resource->texture;
    texture_binding.cycle = cycle;
    compute_pass = SDL_BeginGPUComputePass(command_buffer, &texture_binding, resource->texture ? 1 : 0, &buffer_binding, resource->buffer ? 1 : 0);
    REQUIRE(compute_pass != NULL);
    SDL_EndGPUComputePass(compute_pass);
}

typedef struct LoaderTask
{
    SDL_GPUDevice *device;
    VkObjectType type;
    bool cycle;
    bool cancel;
    Resource resource;
} LoaderTask;

static int SDLCALL RunLoader(void *userdata)
{
    LoaderTask *task = (LoaderTask *)userdata;
    SDL_GPUCommandBuffer *command_buffer = NULL;

    loader.thread = SDL_GetCurrentThreadID();
    if (task->cycle) {
        command_buffer = AcquireCommandBuffer(task->device);
        ReadResource(command_buffer, &task->resource);
        WriteResource(command_buffer, &task->resource, true);
    } else {
        CreateResource(task->device, task->type, &task->resource);
    }
    CHECK(loader.where == NULL);
    loader.where = "end";
    StopLoader("end");
    if (command_buffer) {
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    }
    return 0;
}

/* Creates or cycles a resource in another thread, and defragments its block of memory when it has only come to a certain place */
static void CreateDuringDefragmentation(VkObjectType type, bool cycle, const char *where, int skip)
{
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_Thread *thread;
    SmallBuffers small_buffers;
    LoaderTask task;

    printf("%s %s, stop in %s\n", cycle ? "cycle" : "create", (type == VK_OBJECT_TYPE_BUFFER) ? "buffer" : "texture", where);
    fflush(stdout);
    InstallAllocator();
    device = CreateDevice();
    SDL_zero(task);
    task.device = device;
    task.type = type;
    task.cycle = cycle;
    SDL_zero(small_buffers);
    AddBlock(device, &small_buffers, MEBIBYTE);
    if (cycle) {
        CreateResource(device, type, &task.resource);
    }
    LeaveGapsInBlock(device, &small_buffers);
    command_buffer = AcquireCommandBuffer(device);

    SDL_zero(loader);
    loader.where = where;
    loader.skip = skip;
    loader.stopped = SDL_CreateSemaphore(0);
    loader.go_on = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(RunLoader, "loader", &task);
    REQUIRE(loader.stopped != NULL && loader.go_on != NULL && thread != NULL);
    SDL_WaitSemaphore(loader.stopped);
    REQUIRE(loader.object != NULL && loader.object->type == type && loader.object->bound_memory == small_buffers.block);

    /* It can't be moved while it is incomplete */
    AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(ObjectExists(type, loader.object));

    /* Then it can, unless a command buffer that isn't submitted yet writes to it */
    SDL_SignalSemaphore(loader.go_on);
    SDL_WaitSemaphore(loader.stopped);
    AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK_INT(ObjectExists(type, loader.object), cycle);
    SDL_SignalSemaphore(loader.go_on);
    SDL_WaitThread(thread, NULL);
    CHECK(SDL_WaitForGPUIdle(device));
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(type, loader.object));

    command_buffer = AcquireCommandBuffer(device);
    WriteResource(command_buffer, &task.resource, false);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

    SDL_DestroySemaphore(loader.stopped);
    SDL_DestroySemaphore(loader.go_on);
    SDL_zero(loader);
    SDL_ReleaseGPUBuffer(device, task.resource.buffer);
    SDL_ReleaseGPUTexture(device, task.resource.texture);
    ReleaseSmallBuffers(device, &small_buffers);
    DestroyDevice(device);
    UninstallAllocator();
}

static void buffers_created_during_defragmentation(void)
{
    CreateDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, false, "vkBindBufferMemory", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, false, "calloc", 0); /* the container */
    CreateDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, false, "calloc", 1); /* the array in it */
    CreateDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, true, "vkBindBufferMemory", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, true, "realloc", 0); /* the array */
}

static void textures_created_during_defragmentation(void)
{
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, false, "vkBindImageMemory", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, false, "vkCreateImageView", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, false, "malloc", 0); /* the container */
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, false, "vkCmdPipelineBarrier", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, true, "vkBindImageMemory", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, true, "vkCreateImageView", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, true, "vkCmdPipelineBarrier", 0);
    CreateDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, true, "first use", 0);
}

/* Fills a resource with the contents of a transfer buffer */
static void UploadToResource(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTransferBuffer *transfer_buffer, const Resource *resource)
{
    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);
    REQUIRE(copy_pass != NULL);
    if (resource->buffer) {
        SDL_GPUTransferBufferLocation source;
        SDL_GPUBufferRegion destination;
        SDL_zero(source);
        source.transfer_buffer = transfer_buffer;
        SDL_zero(destination);
        destination.buffer = resource->buffer;
        destination.size = TRANSFER_BUFFER_SIZE;
        SDL_UploadToGPUBuffer(copy_pass, &source, &destination, false);
    } else {
        SDL_GPUTextureTransferInfo source;
        SDL_GPUTextureRegion destination;
        SDL_zero(source);
        source.transfer_buffer = transfer_buffer;
        SDL_zero(destination);
        destination.texture = resource->texture;
        destination.w = 4;
        destination.h = 4;
        destination.d = 1;
        SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy_pass);
}

static SDL_GPUTransferBuffer *CreateTransferBuffer(SDL_GPUDevice *device)
{
    SDL_GPUTransferBufferCreateInfo info;
    SDL_GPUTransferBuffer *transfer_buffer;

    SDL_zero(info);
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = TRANSFER_BUFFER_SIZE;
    transfer_buffer = SDL_CreateGPUTransferBuffer(device, &info);
    REQUIRE(transfer_buffer != NULL);
    return transfer_buffer;
}

/* Stops while the driver records an upload, and again before it submits it or cancels it */
static int SDLCALL RunUploader(void *userdata)
{
    LoaderTask *task = (LoaderTask *)userdata;
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(task->device);
    SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(task->device);

    loader.thread = SDL_GetCurrentThreadID();
    UploadToResource(command_buffer, transfer_buffer, &task->resource);
    CHECK(loader.where == NULL);
    loader.where = "end";
    StopLoader("end");
    if (task->cancel) {
        CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
    } else {
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    }
    SDL_ReleaseGPUTransferBuffer(task->device, transfer_buffer);
    return 0;
}

/* A thread records commands with a resource, while the main thread wants to defragment its memory */
static void RecordDuringDefragmentation(VkObjectType type, bool cancel)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer;
    SDL_Thread *thread;
    SmallBuffers small_buffers;
    LoaderTask task;
    const FakeObject *object;

    printf("%s, %s\n", (type == VK_OBJECT_TYPE_BUFFER) ? "buffer" : "texture", cancel ? "cancel" : "submit");
    fflush(stdout);
    SDL_zero(task);
    task.device = device;
    task.cancel = cancel;
    SDL_zero(small_buffers);
    AddBlock(device, &small_buffers, MEBIBYTE);
    CreateResource(device, type, &task.resource);
    object = FakeLast(type);
    REQUIRE(object->bound_memory == small_buffers.block);
    LeaveGapsInBlock(device, &small_buffers);
    command_buffer = AcquireCommandBuffer(device);
    AddBlock(device, &small_buffers, 2 * MEBIBYTE);

    SDL_zero(loader);
    loader.where = (type == VK_OBJECT_TYPE_BUFFER) ? "vkCmdCopyBuffer" : "vkCmdCopyBufferToImage";
    loader.stopped = SDL_CreateSemaphore(0);
    loader.go_on = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(RunUploader, "uploader", &task);
    REQUIRE(loader.stopped != NULL && loader.go_on != NULL && thread != NULL);
    SDL_WaitSemaphore(loader.stopped);

    /* The other thread is in the middle of a function that uses the resource */
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(ObjectExists(type, object));

    /* The command buffer isn't submitted yet */
    SDL_SignalSemaphore(loader.go_on);
    SDL_WaitSemaphore(loader.stopped);
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(ObjectExists(type, object));
    CHECK(copy_destination == object);

    /* Now the resource can be moved */
    SDL_SignalSemaphore(loader.go_on);
    SDL_WaitThread(thread, NULL);
    CHECK(SDL_WaitForGPUIdle(device));
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(type, object));

    SDL_DestroySemaphore(loader.stopped);
    SDL_DestroySemaphore(loader.go_on);
    SDL_zero(loader);
    SDL_ReleaseGPUBuffer(device, task.resource.buffer);
    SDL_ReleaseGPUTexture(device, task.resource.texture);
    ReleaseSmallBuffers(device, &small_buffers);
    DestroyDevice(device);
}

static void recording_during_defragmentation(void)
{
    RecordDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, false);
    RecordDuringDefragmentation(VK_OBJECT_TYPE_BUFFER, true);
    RecordDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, false);
    RecordDuringDefragmentation(VK_OBJECT_TYPE_IMAGE, true);
}

/* Records an upload in a command buffer that it acquires while the main thread moves the texture */
static int SDLCALL RunLateUploader(void *userdata)
{
    LoaderTask *task = (LoaderTask *)userdata;
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(task->device);
    SDL_GPUCommandBuffer *command_buffer;

    /* This makes a command buffer that can be acquired again without a call of the driver before vkResetCommandBuffer() */
    CHECK(SDL_CancelGPUCommandBuffer(AcquireCommandBuffer(task->device)));

    loader.thread = SDL_GetCurrentThreadID();
    loader.where = "start";
    StopLoader("start");
    command_buffer = AcquireCommandBuffer(task->device);
    UploadToResource(command_buffer, transfer_buffer, &task->resource);
    CHECK(loader.where == NULL);
    loader.where = "end";
    StopLoader("end");
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTransferBuffer(task->device, transfer_buffer);
    return 0;
}

static bool upload_recorded;

/* Waits until the uploader has got its command buffer, and lets it record the upload */
static void LetUploaderRecord(Sint32 timeout)
{
    if (SDL_WaitSemaphoreTimeout(loader.stopped, timeout)) {
        SDL_SignalSemaphore(loader.go_on);
        SDL_WaitSemaphore(loader.stopped);
        upload_recorded = true;
    }
}

static void StartUploaderDuringMove(void)
{
    loader.where = "vkResetCommandBuffer";
    SDL_SignalSemaphore(loader.go_on);
    LetUploaderRecord(100); /* the uploader may have to wait for the end of the move */
}

/* A thread that begins to record commands while a texture is moved must use the new one */
static void acquiring_during_defragmentation(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUCommandBuffer *command_buffer;
    SDL_Thread *thread;
    SmallBuffers small_buffers;
    LoaderTask task;
    const FakeObject *object;

    SDL_zero(task);
    task.device = device;
    SDL_zero(small_buffers);
    AddBlock(device, &small_buffers, MEBIBYTE);
    CreateResource(device, VK_OBJECT_TYPE_IMAGE, &task.resource);
    object = FakeLast(VK_OBJECT_TYPE_IMAGE);
    REQUIRE(object->bound_memory == small_buffers.block);
    LeaveGapsInBlock(device, &small_buffers);

    SDL_zero(loader);
    loader.stopped = SDL_CreateSemaphore(0);
    loader.go_on = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(RunLateUploader, "uploader", &task);
    REQUIRE(loader.stopped != NULL && loader.go_on != NULL && thread != NULL);
    SDL_WaitSemaphore(loader.stopped);

    command_buffer = AcquireCommandBuffer(device);
    AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    before_copying_image = StartUploaderDuringMove;
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    REQUIRE(before_copying_image == NULL);
    if (!upload_recorded) {
        LetUploaderRecord(-1);
    }
    CHECK(copy_destination != object);
    SDL_SignalSemaphore(loader.go_on);
    SDL_WaitThread(thread, NULL);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(VK_OBJECT_TYPE_IMAGE, object));
    CHECK(ObjectExists(VK_OBJECT_TYPE_IMAGE, copy_destination));

    SDL_DestroySemaphore(loader.stopped);
    SDL_DestroySemaphore(loader.go_on);
    SDL_zero(loader);
    SDL_ReleaseGPUTexture(device, task.resource.texture);
    ReleaseSmallBuffers(device, &small_buffers);
    DestroyDevice(device);
}

/* A command buffer reads what those that are submitted before it have written, even if they were recorded after it */
static void ReadDuringDefragmentation(VkObjectType type)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUTransferBuffer *transfer_buffer = CreateTransferBuffer(device);
    SDL_GPUCommandBuffer *reader, *writer, *unrelated;
    SDL_GPUComputePass *compute_pass;
    SmallBuffers small_buffers;
    Resource resource;
    const FakeObject *object, *set;

    printf("%s\n", (type == VK_OBJECT_TYPE_BUFFER) ? "buffer" : "texture");
    fflush(stdout);
    SDL_zero(bindings);
    if (type == VK_OBJECT_TYPE_BUFFER) {
        bindings.num_readonly_storage_buffers = 1;
    } else {
        bindings.num_readonly_storage_textures = 1;
    }
    pipeline = CreateComputePipeline(device, &bindings);
    SDL_zero(small_buffers);
    AddBlock(device, &small_buffers, MEBIBYTE);
    SDL_zero(resource);
    CreateResource(device, type, &resource);
    object = FakeLast(type);
    REQUIRE(object->bound_memory == small_buffers.block);
    LeaveGapsInBlock(device, &small_buffers);

    reader = AcquireCommandBuffer(device);
    compute_pass = SDL_BeginGPUComputePass(reader, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, pipeline);
    if (resource.buffer) {
        SDL_BindGPUComputeStorageBuffers(compute_pass, 0, &resource.buffer, 1);
    } else {
        SDL_BindGPUComputeStorageTextures(compute_pass, 0, &resource.texture, 1);
    }
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);
    set = fake.bound_sets[0];
    REQUIRE(set != NULL && set->num_bindings == 1);
    if (resource.buffer) {
        CHECK(FAKE_HANDLE(set->buffer_infos[0].buffer) == FAKE_HANDLE(object));
    } else {
        const FakeObject *view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(set->image_infos[0].imageView));
        CHECK(view != NULL && FAKE_HANDLE(view->image) == FAKE_HANDLE(object));
    }

    /* Another submission wants to defragment the memory, before the resource is written */
    AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    SubmitEmptyCommandBuffer(device);
    writer = AcquireCommandBuffer(device);
    UploadToResource(writer, transfer_buffer, &resource);
    CHECK(copy_destination == object);
    CHECK(SDL_SubmitGPUCommandBuffer(writer));
    CHECK(SDL_SubmitGPUCommandBuffer(reader));
    CHECK(SDL_WaitForGPUIdle(device));

    /* A command buffer that doesn't use the resource doesn't keep it from being moved */
    unrelated = AcquireCommandBuffer(device);
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(type, object));
    CHECK(SDL_SubmitGPUCommandBuffer(unrelated));

    SDL_ReleaseGPUBuffer(device, resource.buffer);
    SDL_ReleaseGPUTexture(device, resource.texture);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    ReleaseSmallBuffers(device, &small_buffers);
    DestroyDevice(device);
}

static void reading_during_defragmentation(void)
{
    ReadDuringDefragmentation(VK_OBJECT_TYPE_BUFFER);
    ReadDuringDefragmentation(VK_OBJECT_TYPE_IMAGE);
}

/* The descriptor sets of the uniform buffers */
#define VERTEX_UNIFORM_SET 1
#define FRAGMENT_UNIFORM_SET 3
#define COMPUTE_UNIFORM_SET 2

/* What a shader reads from a uniform buffer of the last draw or dispatch */
static const Uint8 *GetUniformMemory(Uint32 set_index, Uint32 slot, VkDeviceSize size)
{
    const FakeObject *set = fake.bound_sets[set_index];
    const FakeObject *buffer;
    VkDeviceSize offset;

    REQUIRE(set != NULL && slot < set->num_bindings);
    buffer = FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(set->buffer_infos[slot].buffer));
    REQUIRE(buffer != NULL && buffer->bound_memory != NULL && buffer->bound_memory->memory != NULL);
    offset = set->buffer_infos[slot].offset + dynamic_offsets[set_index][slot];
    REQUIRE(offset + set->buffer_infos[slot].range <= buffer->size);
    REQUIRE(size <= set->buffer_infos[slot].range);
    return (const Uint8 *)buffer->bound_memory->memory + buffer->memory_offset + offset;
}

static Uint32 GetUniformData(Uint32 slot)
{
    return *(const Uint32 *)GetUniformMemory(COMPUTE_UNIFORM_SET, slot, sizeof(Uint32));
}

/* Data that was pushed to a command buffer stays there, whatever happens until the command buffer is submitted */
static void uniform_data_during_defragmentation(void)
{
    int variant;

    for (variant = 0; variant < 3; ++variant) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUComputePipelineCreateInfo bindings;
        SDL_GPUComputePipeline *pipeline;
        SDL_GPUCommandBuffer *command_buffer;
        SDL_GPUComputePass *compute_pass;
        SDL_GPUTexture *texture = NULL;
        SmallBuffers small_buffers;
        const FakeObject *uniform_block, *block;
        const Uint32 data[] = { 0x11111111, 0x22222222, 0x33333333 };
        int blocks;

        SDL_zero(bindings);
        bindings.num_uniform_buffers = 2;
        pipeline = CreateComputePipeline(device, &bindings);
        SDL_zero(small_buffers);
        small_buffers.block = FakeLast(VK_OBJECT_TYPE_DEVICE_MEMORY);
        REQUIRE(FakeLast(VK_OBJECT_TYPE_BUFFER)->bound_memory == small_buffers.block);
        LeaveGapsInBlock(device, &small_buffers);

        command_buffer = AcquireCommandBuffer(device);
        SDL_PushGPUComputeUniformData(command_buffer, 0, &data[0], sizeof(data[0]));
        SDL_PushGPUComputeUniformData(command_buffer, 1, &data[1], sizeof(data[1]));
        uniform_block = small_buffers.block;
        AddBlock(device, &small_buffers, 2 * MEBIBYTE);
        if (variant == 1) {
            SubmitEmptyCommandBuffer(device);
        } else if (variant == 2) {
            texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER); /* this submits a command buffer, too */
        }

        compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
        SDL_BindGPUComputePipeline(compute_pass, pipeline);
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        CHECK_INT(fake.num_dispatches, 1);
        CHECK_INT(GetUniformData(0), data[0]);
        CHECK_INT(GetUniformData(1), data[1]);

        SDL_PushGPUComputeUniformData(command_buffer, 1, &data[2], sizeof(data[2]));
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        CHECK_INT(fake.num_dispatches, 2);
        CHECK_INT(GetUniformData(0), data[0]);
        CHECK_INT(GetUniformData(1), data[2]);
        SDL_EndGPUComputePass(compute_pass);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        CHECK(SDL_WaitForGPUIdle(device));

        /* New buffers still go into the gaps, before another block is added */
        SubmitEmptyCommandBuffer(device);
        blocks = CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY);
        do {
            block = AddFiller(device, &small_buffers, MEBIBYTE)->bound_memory;
        } while (block != uniform_block && CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY) == blocks);
        CHECK(block == uniform_block);

        SDL_ReleaseGPUTexture(device, texture);
        ReleaseSmallBuffers(device, &small_buffers);
        SDL_ReleaseGPUComputePipeline(device, pipeline);
        DestroyDevice(device);
        fake.num_dispatches = 0;
    }
}

/* Data that doesn't fit into a uniform buffer is an error, and doesn't change the data of any slot */
static void large_uniform_data(void)
{
    static const Uint32 bad_lengths[] = { UNIFORM_BUFFER_SIZE + 1, UNIFORM_BUFFER_SIZE + 8192, SDL_MAX_UINT32 };
    static Uint8 large_data[UNIFORM_BUFFER_SIZE + 8192];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUComputePass *compute_pass;
    const Uint32 data[] = { 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
    Uint32 i, slot;

    SDL_memset(large_data, 0xDD, sizeof(large_data));
    SDL_zero(bindings);
    bindings.num_uniform_buffers = SDL_arraysize(data);
    pipeline = CreateComputePipeline(device, &bindings);
    command_buffer = AcquireCommandBuffer(device);
    for (slot = 0; slot < SDL_arraysize(data); ++slot) {
        SDL_PushGPUComputeUniformData(command_buffer, slot, &data[slot], sizeof(data[slot]));
    }
    compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    SDL_BindGPUComputePipeline(compute_pass, pipeline);

    for (i = 0; i < SDL_arraysize(bad_lengths); ++i) {
        SDL_ClearError();
        SDL_PushGPUComputeUniformData(command_buffer, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUVertexUniformData(command_buffer, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');
        SDL_ClearError();
        SDL_PushGPUFragmentUniformData(command_buffer, 1, large_data, bad_lengths[i]);
        CHECK(*SDL_GetError() != '\0');

        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        for (slot = 0; slot < SDL_arraysize(data); ++slot) {
            CHECK_INT(GetUniformData(slot), data[slot]);
        }
    }

    /* The whole buffer can be used */
    SDL_ClearError();
    SDL_PushGPUComputeUniformData(command_buffer, 1, large_data, UNIFORM_BUFFER_SIZE);
    CHECK(*SDL_GetError() == '\0');
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    CHECK(SDL_memcmp(GetUniformMemory(COMPUTE_UNIFORM_SET, 1, UNIFORM_BUFFER_SIZE), large_data, UNIFORM_BUFFER_SIZE) == 0);
    for (slot = 0; slot < SDL_arraysize(data); ++slot) {
        if (slot != 1) {
            CHECK_INT(GetUniformData(slot), data[slot]);
        }
    }
    CHECK_INT(fake.num_dispatches, SDL_arraysize(bad_lengths) + 1);

    SDL_EndGPUComputePass(compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* A texture can be bound to several slots, and to other slots than before */
static void compute_storage_textures_bound_again(void)
{
    static const char *const bindings_of_dispatches[][3] = {
        { "ABC" },
        { "ABC", "ABC" },
        { "ABC", "DEF" },
        { "ABC", "BAC" },
        { "ABC", "BCA", "CAB" },
        { "ABC", "CDA", "ABC" },
        { "AAA" },
        { "ABB", "ABA", "BBB" },
        { "AAA", "AAB", "CAB" },
        { "AAA", "BAA", "BBB" }
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUTexture *textures[6];
    int i, j, k;

    SDL_zero(bindings);
    bindings.num_readonly_storage_textures = 3;
    pipeline = CreateComputePipeline(device, &bindings);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
        if (i % 2) {
            usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER; /* the layout is another one outside of the pass */
        }
        textures[i] = CreateTexture(device, usage);
    }

    for (i = 0; i < SDL_arraysize(bindings_of_dispatches); ++i) {
        SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
        const int num_errors = fake.num_errors;
        int pass;

        /* The second pass finds the textures as the first one has left them */
        for (pass = 0; pass < 2; ++pass) {
            SDL_GPUComputePass *compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
            SDL_BindGPUComputePipeline(compute_pass, pipeline);
            for (j = 0; j < 3 && bindings_of_dispatches[i][j]; ++j) {
                SDL_GPUTexture *bound[3];
                for (k = 0; k < SDL_arraysize(bound); ++k) {
                    bound[k] = textures[bindings_of_dispatches[i][j][k] - 'A'];
                }
                SDL_BindGPUComputeStorageTextures(compute_pass, 0, bound, SDL_arraysize(bound));
                SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
            }
            SDL_EndGPUComputePass(compute_pass);
        }
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        if (fake.num_errors != num_errors) {
            printf("with bindings %s %s\n", bindings_of_dispatches[i][0], bindings_of_dispatches[i][1] ? bindings_of_dispatches[i][1] : "");
        }
        CHECK_INT(fake.num_errors, num_errors);
    }

    for (i = 0; i < SDL_arraysize(textures); ++i) {
        SDL_ReleaseGPUTexture(device, textures[i]);
    }
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

/* Creates a pipeline whose shaders both have the same bindings */
static SDL_GPUGraphicsPipeline *CreateGraphicsPipeline(SDL_GPUDevice *device, Uint32 num_samplers, Uint32 num_uniform_buffers)
{
    SDL_GPUShader *shaders[2];
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;
    int i;

    for (i = 0; i < SDL_arraysize(shaders); ++i) {
        SDL_GPUShaderCreateInfo shader_info;
        SDL_zero(shader_info);
        shader_info.code = (const Uint8 *)spirv_code;
        shader_info.code_size = sizeof(spirv_code);
        shader_info.entrypoint = "main";
        shader_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        shader_info.stage = i ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
        shader_info.num_samplers = num_samplers;
        shader_info.num_uniform_buffers = num_uniform_buffers;
        shaders[i] = SDL_CreateGPUShader(device, &shader_info);
        REQUIRE(shaders[i] != NULL);
    }
    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(info);
    info.vertex_shader = shaders[0];
    info.fragment_shader = shaders[1];
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    REQUIRE(pipeline != NULL);
    for (i = 0; i < SDL_arraysize(shaders); ++i) {
        SDL_ReleaseGPUShader(device, shaders[i]);
    }
    return pipeline;
}

static SDL_GPURenderPass *BeginRenderPass(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture)
{
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;

    SDL_zero(target);
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    render_pass = SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL);
    REQUIRE(render_pass != NULL);
    return render_pass;
}

static void FillUniformData(Uint8 *data, Uint32 length, Uint32 seed)
{
    Uint32 i;
    for (i = 0; i < length; ++i) {
        data[i] = (Uint8)((i >> 8) + i * 7 + seed * 31 + 1);
    }
}

/* Pushes 16 KiB in small pieces and returns how many buffers they needed */
static int CountUniformBuffers(SDL_GPUCommandBuffer *command_buffer, SDL_GPUComputePipeline *pipeline)
{
    SDL_GPUComputePass *compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    Uint64 buffer, last_buffer = 0;
    Uint32 i;
    int num_buffers = 0;

    SDL_BindGPUComputePipeline(compute_pass, pipeline);
    SDL_PushGPUComputeUniformData(command_buffer, 0, &num_buffers, sizeof(num_buffers));
    for (i = 0; i < 64; ++i) {
        SDL_PushGPUComputeUniformData(command_buffer, 1, &i, sizeof(i));
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
        CHECK_INT(GetUniformData(1), i);
        buffer = FAKE_HANDLE(fake.bound_sets[COMPUTE_UNIFORM_SET]->buffer_infos[1].buffer);
        if (buffer != last_buffer) {
            last_buffer = buffer;
            ++num_buffers;
        }
    }
    SDL_EndGPUComputePass(compute_pass);
    fake.num_dispatches = 0;
    return num_buffers;
}

/* Shaders can read all data that was pushed, as far as the device allows it */
static void uniform_data_range(void)
{
    static const Uint32 limits[] = { SDL_MAX_UINT32, 65536, UNIFORM_BUFFER_SIZE, 16384 }; /* 16384 is the smallest one that Vulkan allows */
    static const Uint32 lengths[] = { 4, 4096, 4097, UNIFORM_BUFFER_SIZE, 16, 16384, UNIFORM_BUFFER_SIZE, UNIFORM_BUFFER_SIZE - 1, 20000, 256, 8192 };
    static const Uint32 sets[] = { VERTEX_UNIFORM_SET, FRAGMENT_UNIFORM_SET, COMPUTE_UNIFORM_SET };
    static Uint8 data[UNIFORM_BUFFER_SIZE];
    Uint32 pushed_lengths[SDL_arraysize(sets)][2], seeds[SDL_arraysize(sets)][2];
    Uint32 i, j, stage, slot, seed = 0;

    for (i = 0; i < SDL_arraysize(limits); ++i) {
        SDL_GPUDevice *device;
        SDL_GPUComputePipelineCreateInfo bindings;
        SDL_GPUComputePipeline *compute_pipeline;
        SDL_GPUGraphicsPipeline *graphics_pipeline;
        SDL_GPUCommandBuffer *command_buffer;
        SDL_GPUTexture *texture;
        SDL_GPURenderPass *render_pass;
        SDL_GPUComputePass *compute_pass;

        fake.max_uniform_buffer_range = limits[i];
        device = CreateDevice();
        SDL_zero(bindings);
        bindings.num_uniform_buffers = 2;
        compute_pipeline = CreateComputePipeline(device, &bindings);
        graphics_pipeline = CreateGraphicsPipeline(device, 0, 2);
        texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        command_buffer = AcquireCommandBuffer(device);
        CHECK_INT(CountUniformBuffers(command_buffer, compute_pipeline), 1);

        for (j = 0; j < 100; ++j) {
            for (stage = 0; stage < SDL_arraysize(sets); ++stage) {
                /* The first slot changes less often */
                for (slot = (j % 4) ? 1 : 0; slot < 2; ++slot) {
                    const Uint32 length = lengths[(j + stage + slot * 2) % SDL_arraysize(lengths)];

                    FillUniformData(data, length, ++seed);
                    if (sets[stage] == VERTEX_UNIFORM_SET) {
                        SDL_PushGPUVertexUniformData(command_buffer, slot, data, length);
                    } else if (sets[stage] == FRAGMENT_UNIFORM_SET) {
                        SDL_PushGPUFragmentUniformData(command_buffer, slot, data, length);
                    } else {
                        SDL_PushGPUComputeUniformData(command_buffer, slot, data, length);
                    }
                    pushed_lengths[stage][slot] = length;
                    seeds[stage][slot] = seed;
                }
            }

            for (stage = 0; stage < SDL_arraysize(sets); ++stage) {
                if (stage == 0) {
                    render_pass = BeginRenderPass(command_buffer, texture);
                    SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
                    SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(render_pass);
                } else if (sets[stage] == COMPUTE_UNIFORM_SET) {
                    compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
                    SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
                    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
                    SDL_EndGPUComputePass(compute_pass);
                }
                for (slot = 0; slot < 2; ++slot) {
                    const Uint32 length = SDL_min(pushed_lengths[stage][slot], limits[i]);

                    FillUniformData(data, length, seeds[stage][slot]);
                    CHECK(SDL_memcmp(GetUniformMemory(sets[stage], slot, length), data, length) == 0);
                }
            }
        }
        CHECK_INT(fake.num_draws, 100);
        CHECK_INT(fake.num_dispatches, 100);
        fake.num_draws = 0;
        CHECK(CountUniformBuffers(command_buffer, compute_pipeline) <= 2); /* the first one can be almost full */

        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        SDL_ReleaseGPUTexture(device, texture);
        SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
        SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
        DestroyDevice(device);
    }
}

/* A compute shader can sample a texture that was just written, and the next write waits for it */
static void sampled_textures_in_compute_pass(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *compute_pipeline;
    SDL_GPUGraphicsPipeline *graphics_pipeline = CreateGraphicsPipeline(device, 1, 0);
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUTextureSamplerBinding sampled;
    SDL_GPUTexture *source = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SDL_GPUTexture *target = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    int written_by, sampled_by;

    SDL_zero(bindings);
    bindings.num_samplers = 1;
    compute_pipeline = CreateComputePipeline(device, &bindings);
    SDL_zero(sampler_info);
    SDL_zero(sampled);
    sampled.sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(sampled.sampler != NULL);

    for (written_by = 0; written_by < 3; ++written_by) {
        for (sampled_by = 0; sampled_by < 3; ++sampled_by) {
            SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
            const int num_errors = fake.num_errors;
            int i;

            sampled.texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
            for (i = 0; i < 2; ++i) {
                if (written_by == 1) {
                    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);
                    SDL_GPUTextureLocation from, to;
                    SDL_zero(from);
                    from.texture = source;
                    SDL_zero(to);
                    to.texture = sampled.texture;
                    SDL_CopyGPUTextureToTexture(copy_pass, &from, &to, 4, 4, 1, false);
                    SDL_EndGPUCopyPass(copy_pass);
                } else if (written_by == 2) {
                    SDL_EndGPURenderPass(BeginRenderPass(command_buffer, sampled.texture));
                }

                if (sampled_by != 1) {
                    SDL_GPUComputePass *compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
                    SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
                    SDL_BindGPUComputeSamplers(compute_pass, 0, &sampled, 1);
                    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
                    SDL_EndGPUComputePass(compute_pass);
                }
                if (sampled_by != 0) {
                    SDL_GPURenderPass *render_pass = BeginRenderPass(command_buffer, target);
                    SDL_BindGPUGraphicsPipeline(render_pass, graphics_pipeline);
                    SDL_BindGPUVertexSamplers(render_pass, 0, &sampled, 1);
                    SDL_BindGPUFragmentSamplers(render_pass, 0, &sampled, 1);
                    SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(render_pass);
                }
            }
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
            SDL_ReleaseGPUTexture(device, sampled.texture);
            if (fake.num_errors != num_errors) {
                printf("when it is %s, and then sampled by %s\n",
                       written_by == 0 ? "created" : (written_by == 1 ? "copied" : "rendered"),
                       sampled_by == 0 ? "a compute shader" : (sampled_by == 1 ? "a draw" : "both"));
            }
        }
    }
    CHECK_INT(fake.num_dispatches, 3 * 2 * 2);
    CHECK_INT(fake.num_draws, 3 * 2 * 2);

    SDL_ReleaseGPUTexture(device, source);
    SDL_ReleaseGPUTexture(device, target);
    SDL_ReleaseGPUSampler(device, sampled.sampler);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
    DestroyDevice(device);
}

/* Uses all of a texture and a buffer in a compute shader. If a copy hasn't left them ready for that, it is an error. */
static void ReadTextureAndBuffer(SDL_GPUCommandBuffer *command_buffer, SDL_GPUComputePipeline *pipeline, SDL_GPUTexture *texture, SDL_GPUBuffer *buffer)
{
    SDL_GPUComputePass *compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, pipeline);
    SDL_BindGPUComputeStorageTextures(compute_pass, 0, &texture, 1);
    SDL_BindGPUComputeStorageBuffers(compute_pass, 0, &buffer, 1);
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);
}

typedef void (*CopyFunction)(SDL_GPUCopyPass *copy_pass, const SDL_GPUTextureRegion *region, const SDL_GPUTextureCopyInfo *data);

/* Copies between a buffer and one mip level of a layer. The others have to be left alone. */
static void CopyTextures(CopyFunction copy)
{
    static const struct
    {
        SDL_GPUTextureType type;
        Uint32 layer_count_or_depth;
        Uint32 num_levels;
    } types[] = {
        { SDL_GPU_TEXTURETYPE_2D, 1, 1 },
        { SDL_GPU_TEXTURETYPE_2D, 1, 4 },
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, 3, 1 },
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, 3, 4 },
        { SDL_GPU_TEXTURETYPE_3D, 8, 4 }
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *pipeline;
    int i, j;

    SDL_zero(bindings);
    bindings.num_readonly_storage_textures = 1;
    bindings.num_readonly_storage_buffers = 1;
    pipeline = CreateComputePipeline(device, &bindings);
    num_copies = 0;

    for (i = 0; i < SDL_arraysize(types); ++i) {
        SDL_GPUTexture *texture = CreateTextureOfType(device, types[i].type, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ, 8, 8, types[i].layer_count_or_depth, types[i].num_levels);
        SDL_GPUBuffer *buffer = CreateBuffer(device, STORAGE_BUFFER_USAGE, 1024);
        SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
        const int num_errors = fake.num_errors;
        SDL_GPUTextureRegion region;
        SDL_GPUTextureCopyInfo data;

        SDL_zero(region);
        region.texture = texture;
        region.mip_level = types[i].num_levels / 2;
        region.layer = (types[i].type == SDL_GPU_TEXTURETYPE_3D) ? 0 : types[i].layer_count_or_depth / 2;
        region.w = 2;
        region.h = 2;
        region.d = 1;
        SDL_zero(data);
        data.buffer = buffer;

        for (j = 0; j < 2; ++j) {
            SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);
            copy(copy_pass, &region, &data);
            SDL_EndGPUCopyPass(copy_pass);
            ReadTextureAndBuffer(command_buffer, pipeline, texture, buffer);
        }
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        if (fake.num_errors != num_errors) {
            printf("with type %d, %d layers and %d mip levels\n", (int)types[i].type, (int)types[i].layer_count_or_depth, (int)types[i].num_levels);
        }

        SDL_ReleaseGPUTexture(device, texture);
        SDL_ReleaseGPUBuffer(device, buffer);
    }
    CHECK_INT(num_copies, 2 * SDL_arraysize(types));
    CHECK_INT(fake.num_dispatches, 2 * SDL_arraysize(types));

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    DestroyDevice(device);
}

static void CopyTextureToBuffer(SDL_GPUCopyPass *copy_pass, const SDL_GPUTextureRegion *region, const SDL_GPUTextureCopyInfo *data)
{
    SDL_CopyGPUTextureToBuffer(copy_pass, region, data, false);
}

static void copy_texture_to_buffer(void)
{
    CopyTextures(CopyTextureToBuffer);
}

static void CopyBufferToTexture(SDL_GPUCopyPass *copy_pass, const SDL_GPUTextureRegion *region, const SDL_GPUTextureCopyInfo *data)
{
    SDL_CopyGPUBufferToTexture(copy_pass, data, region, false);
}

static void copy_buffer_to_texture(void)
{
    CopyTextures(CopyBufferToTexture);
}

/* Checks that all of a mip level is used, which gets smaller in the first dimensions only */
static void CheckMipLevel(const VkOffset3D offsets[2], const Uint32 size[3], int num_dimensions, Uint32 level)
{
    Uint32 expected[3];
    int i;

    for (i = 0; i < 3; ++i) {
        expected[i] = (i < num_dimensions) ? SDL_max(size[i] >> level, 1) : 1;
    }
    CHECK_INT(offsets[0].x, 0);
    CHECK_INT(offsets[0].y, 0);
    CHECK_INT(offsets[0].z, 0);
    CHECK_INT(offsets[1].x, expected[0]);
    CHECK_INT(offsets[1].y, expected[1]);
    CHECK_INT(offsets[1].z, expected[2]);
}

/* Each mip level is a smaller version of the one above it */
static void mipmaps(void)
{
    static const struct
    {
        SDL_GPUTextureType type;
        Uint32 size[3]; /* the last one is the depth, or the number of layers */
        Uint32 num_levels;
    } types[] = {
        { SDL_GPU_TEXTURETYPE_2D, { 8, 8, 1 }, 4 },
        { SDL_GPU_TEXTURETYPE_2D, { 8, 2, 1 }, 4 },
        { SDL_GPU_TEXTURETYPE_2D_ARRAY, { 8, 8, 3 }, 4 },
        { SDL_GPU_TEXTURETYPE_CUBE, { 4, 4, 6 }, 3 },
        { SDL_GPU_TEXTURETYPE_CUBE_ARRAY, { 4, 4, 12 }, 2 },
        { SDL_GPU_TEXTURETYPE_3D, { 8, 8, 8 }, 4 },
        { SDL_GPU_TEXTURETYPE_3D, { 8, 4, 5 }, 3 },
        { SDL_GPU_TEXTURETYPE_3D, { 8, 8, 1 }, 2 },
        { SDL_GPU_TEXTURETYPE_3D, { 2, 2, 16 }, 2 }
    };
    SDL_GPUDevice *device = CreateDevice();
    int i, j;

    for (i = 0; i < SDL_arraysize(types); ++i) {
        const bool is_3d = (types[i].type == SDL_GPU_TEXTURETYPE_3D);
        const Uint32 num_layers = is_3d ? 1 : types[i].size[2];
        SDL_GPUTexture *texture = CreateTextureOfType(device, types[i].type, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, types[i].size[0], types[i].size[1], types[i].size[2], types[i].num_levels);
        const FakeObject *image = FakeLast(VK_OBJECT_TYPE_IMAGE);
        SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
        Uint32 layer, level;

        printf("texture %d\n", i);
        num_blits = 0;
        SDL_GenerateMipmapsForGPUTexture(command_buffer, texture);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

        CHECK_INT(num_blits, num_layers * (types[i].num_levels - 1));
        for (layer = 0; layer < num_layers; ++layer) {
            for (level = 1; level < types[i].num_levels; ++level) {
                int found = 0;
                for (j = 0; j < num_blits; ++j) {
                    const VkImageBlit *region = &blits[j].region;
                    if (region->dstSubresource.baseArrayLayer != layer || region->dstSubresource.mipLevel != level) {
                        continue;
                    }
                    ++found;
                    CHECK(blits[j].source == image && blits[j].destination == image);
                    CHECK_INT(blits[j].filter, VK_FILTER_LINEAR);
                    CHECK_INT(region->dstSubresource.layerCount, 1);
                    CHECK_INT(region->srcSubresource.baseArrayLayer, layer);
                    CHECK_INT(region->srcSubresource.layerCount, 1);
                    CHECK_INT(region->srcSubresource.mipLevel, level - 1);
                    CheckMipLevel(region->srcOffsets, types[i].size, is_3d ? 3 : 2, level - 1);
                    CheckMipLevel(region->dstOffsets, types[i].size, is_3d ? 3 : 2, level);
                }
                CHECK_INT(found, 1);
            }
        }
        SDL_ReleaseGPUTexture(device, texture);
    }
    DestroyDevice(device);
}

static void BlitTexture(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *source, SDL_GPUTexture *destination, SDL_GPULoadOp load_op, bool cycle)
{
    SDL_GPUBlitInfo info;

    SDL_zero(info);
    info.source.texture = source;
    info.source.w = 4;
    info.source.h = 4;
    info.destination.texture = destination;
    info.destination.w = 2;
    info.destination.h = 2;
    info.load_op = load_op;
    info.cycle = cycle;
    SDL_BlitGPUTexture(command_buffer, &info);
}

/* A blit that cycles its destination uses one new texture, and clears the one that it draws to */
static void cycled_blit(void)
{
    static const SDL_GPULoadOp load_ops[] = { SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *source = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const FakeObject *source_image = FakeLast(VK_OBJECT_TYPE_IMAGE);
    int i, cycle;

    num_blits = 0;
    for (i = 0; i < SDL_arraysize(load_ops); ++i) {
        for (cycle = 0; cycle < 2; ++cycle) {
            SDL_GPUTexture *destination = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
            const FakeObject *image = FakeLast(VK_OBJECT_TYPE_IMAGE);
            const int num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);
            SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
            const int blit = num_blits;

            SDL_EndGPURenderPass(BeginRenderPass(command_buffer, destination));
            BlitTexture(command_buffer, source, destination, load_ops[i], cycle != 0);
            CHECK_INT(num_blits, blit + 1);
            CHECK(blits[blit].source == source_image);
            CHECK((blits[blit].destination != image) == (cycle != 0));
            CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images + cycle);
            if (load_ops[i] == SDL_GPU_LOADOP_CLEAR) {
                const FakeObject *cleared = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(fake.framebuffer->attachments[0]));
                CHECK(cleared && FAKE_HANDLE(cleared->image) == FAKE_HANDLE(blits[blit].destination));
            }

            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
            SDL_ReleaseGPUTexture(device, destination);
        }
    }
    SDL_ReleaseGPUTexture(device, source);
    DestroyDevice(device);
}

/* The commands that write to a texture and can cycle it */
typedef enum TextureWrite
{
    WRITE_BY_UPLOAD,
    WRITE_BY_COPY,
    WRITE_BY_COMPUTE_PASS,
    WRITE_BY_RENDER_PASS,
    WRITE_BY_BLIT,
    NUM_TEXTURE_WRITES
} TextureWrite;

static void WriteTexture(SDL_GPUCommandBuffer *command_buffer, TextureWrite write, SDL_GPUTexture *texture, SDL_GPUTexture *other, SDL_GPUTransferBuffer *data, bool cycle)
{
    if (write == WRITE_BY_UPLOAD || write == WRITE_BY_COPY) {
        SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);
        SDL_GPUTextureTransferInfo info;
        SDL_GPUTextureRegion region;
        SDL_GPUTextureLocation from, to;

        if (write == WRITE_BY_UPLOAD) {
            SDL_zero(info);
            info.transfer_buffer = data;
            SDL_zero(region);
            region.texture = texture;
            region.w = 4;
            region.h = 4;
            region.d = 1;
            SDL_UploadToGPUTexture(copy_pass, &info, &region, cycle);
        } else {
            SDL_zero(from);
            from.texture = other;
            SDL_zero(to);
            to.texture = texture;
            SDL_CopyGPUTextureToTexture(copy_pass, &from, &to, 4, 4, 1, cycle);
        }
        SDL_EndGPUCopyPass(copy_pass);
    } else if (write == WRITE_BY_COMPUTE_PASS) {
        Resource resource;
        SDL_zero(resource);
        resource.texture = texture;
        WriteResource(command_buffer, &resource, cycle);
    } else if (write == WRITE_BY_RENDER_PASS) {
        SDL_GPUColorTargetInfo target;
        SDL_zero(target);
        target.texture = texture;
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        target.cycle = cycle;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(command_buffer, &target, 1, NULL));
    } else {
        num_blits = 0;
        BlitTexture(command_buffer, other, texture, SDL_GPU_LOADOP_DONT_CARE, cycle);
    }
}

/* Reads both mip levels of both layers */
static void ReadTexture(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture, SDL_GPUTexture *other)
{
    SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass(command_buffer);
    int i;

    for (i = 0; i < 4; ++i) {
        SDL_GPUTextureLocation from, to;
        SDL_zero(from);
        from.texture = texture;
        from.layer = i / 2;
        from.mip_level = i % 2;
        SDL_zero(to);
        to.texture = other;
        SDL_CopyGPUTextureToTexture(copy_pass, &from, &to, 2, 2, 1, false);
    }
    SDL_EndGPUCopyPass(copy_pass);
}

typedef enum CycleEvent
{
    CYCLE_CANCELLED,              /* the command buffer with the write is cancelled */
    CYCLE_SUBMITTED_LATER,        /* another command buffer that uses the texture is submitted first */
    CYCLE_BEFORE_DEFRAGMENTATION, /* the next submit moves the resources in a block of memory */
    CYCLE_FAILS_TO_END,           /* nothing can be submitted while the texture is cycled */
    CYCLE_FAILS_TO_SUBMIT,
    NUM_CYCLE_EVENTS
} CycleEvent;

static void CycleTexture(TextureWrite write, SDL_GPUTextureUsageFlags usage, CycleEvent event)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTransferBufferCreateInfo data_info;
    SDL_GPUTransferBuffer *data;
    SDL_GPUTexture *texture, *other;
    SDL_GPUCommandBuffer *command_buffers[3];
    SmallBuffers small_buffers;
    const FakeObject *movable_buffer = NULL;
    const bool works = (event != CYCLE_FAILS_TO_END && event != CYCLE_FAILS_TO_SUBMIT);
    int num_images, expected_submits;

    SDL_zero(small_buffers);
    SDL_zero(data_info);
    data_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    data_info.size = 64;
    data = SDL_CreateGPUTransferBuffer(device, &data_info);
    REQUIRE(data != NULL);
    texture = CreateTextureOfType(device, SDL_GPU_TEXTURETYPE_2D_ARRAY, usage, 4, 4, 2, 2);
    other = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (event == CYCLE_BEFORE_DEFRAGMENTATION) {
        AddBlock(device, &small_buffers, MEBIBYTE);
        LeaveGapsInBlock(device, &small_buffers);
        movable_buffer = fake.objects;
        while (movable_buffer->type != VK_OBJECT_TYPE_BUFFER || movable_buffer->size != MEBIBYTE || movable_buffer->bound_memory != small_buffers.block) {
            movable_buffer = movable_buffer->next;
            REQUIRE(movable_buffer != NULL);
        }
    }
    CHECK(SDL_WaitForGPUIdle(device));

    command_buffers[0] = AcquireCommandBuffer(device);
    WriteTexture(command_buffers[0], write, texture, other, data, false);
    command_buffers[1] = AcquireCommandBuffer(device);
    if (event == CYCLE_BEFORE_DEFRAGMENTATION) {
        AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    }
    num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);
    if (!works) {
        fake.failing_function = (event == CYCLE_FAILS_TO_END) ? "vkEndCommandBuffer" : "vkQueueSubmit";
    }
    WriteTexture(command_buffers[1], write, texture, other, data, true);
    fake.failing_function = NULL;
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images + (works ? 1 : 0));

    if (event == CYCLE_BEFORE_DEFRAGMENTATION) {
        CHECK(ObjectExists(VK_OBJECT_TYPE_BUFFER, movable_buffer));
    }
    if (event != CYCLE_SUBMITTED_LATER) {
        CHECK(SDL_CancelGPUCommandBuffer(command_buffers[1]));
    }
    command_buffers[2] = AcquireCommandBuffer(device);
    ReadTexture(command_buffers[2], texture, other);
    WriteTexture(command_buffers[2], write, texture, other, data, false);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[2]));
    if (event == CYCLE_SUBMITTED_LATER) {
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[1]));
    }
    if (event == CYCLE_BEFORE_DEFRAGMENTATION) {
        CHECK(!ObjectExists(VK_OBJECT_TYPE_BUFFER, movable_buffer));
    }
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[0]));
    CHECK(SDL_WaitForGPUIdle(device));

    /* There are two images now, and one of them can always be used */
    if (works) {
        command_buffers[0] = AcquireCommandBuffer(device);
        WriteTexture(command_buffers[0], write, texture, other, data, true);
        command_buffers[1] = AcquireCommandBuffer(device);
        expected_submits = num_submits;
        WriteTexture(command_buffers[1], write, texture, other, data, true);
        CHECK_INT(num_submits, expected_submits);
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images + 1);
        ReadTexture(command_buffers[1], texture, other);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[1]));
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[0]));
    }

    ReleaseSmallBuffers(device, &small_buffers);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, other);
    SDL_ReleaseGPUTransferBuffer(device, data);
    DestroyDevice(device);
}

/* The new image isn't destroyed as long as the GPU can still use it */
static void ReleaseCycledTexture(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
    const FakeObject *image;
    const int num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);

    fake.busy = true;
    WriteTexture(command_buffer, WRITE_BY_RENDER_PASS, texture, NULL, NULL, false);
    WriteTexture(command_buffer, WRITE_BY_RENDER_PASS, texture, NULL, NULL, true);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), num_images + 1);
    image = FakeLast(VK_OBJECT_TYPE_IMAGE);
    CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, texture);
    SubmitEmptyCommandBuffer(device);
    CHECK(ObjectExists(VK_OBJECT_TYPE_IMAGE, image));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(VK_OBJECT_TYPE_IMAGE, image));
    fake.busy = false;
    DestroyDevice(device);
}

/* A program that cancels all of its command buffers for a while doesn't need more and more images */
static void CancelManyCycles(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    const int num_images = CountObjects(VK_OBJECT_TYPE_IMAGE);
    int i;

    for (i = 0; i < 20; ++i) {
        SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
        WriteTexture(command_buffer, WRITE_BY_RENDER_PASS, texture, NULL, NULL, true);
        CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
    }
    CHECK(CountObjects(VK_OBJECT_TYPE_IMAGE) <= num_images + 2);
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

/* An image that was made by cycling a texture has the right layout, whatever happens to the command buffer that did it */
static void cancelled_cycled_texture(void)
{
    static const SDL_GPUTextureUsageFlags usages[] = {
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET
    };
    int write, i, event;

    for (event = 0; event < NUM_CYCLE_EVENTS; ++event) {
        for (write = 0; write < NUM_TEXTURE_WRITES; ++write) {
            for (i = 0; i < SDL_arraysize(usages); ++i) {
                printf("event %d, write %d, usage %d\n", event, write, i);
                fflush(stdout);
                CycleTexture((TextureWrite)write, usages[i], (CycleEvent)event);
            }
        }
    }
    ReleaseCycledTexture();
    CancelManyCycles();
}

/* A blit doesn't get lost if its textures would be moved before the command buffer with the blit is submitted */
static void blit_during_defragmentation(void)
{
    static const SDL_GPULoadOp load_ops[] = { SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE };
    int i;

    for (i = 0; i < SDL_arraysize(load_ops); ++i) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUTexture *source, *destination, *other;
        const FakeObject *source_image, *destination_image;
        SDL_GPUCommandBuffer *command_buffer;
        SmallBuffers small_buffers;

        SDL_zero(small_buffers);
        AddBlock(device, &small_buffers, MEBIBYTE);
        source = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        source_image = FakeLast(VK_OBJECT_TYPE_IMAGE);
        destination = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        destination_image = FakeLast(VK_OBJECT_TYPE_IMAGE);
        other = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        REQUIRE(source_image->bound_memory == small_buffers.block && destination_image->bound_memory == small_buffers.block);
        LeaveGapsInBlock(device, &small_buffers);

        num_blits = 0;
        command_buffer = AcquireCommandBuffer(device);
        BlitTexture(command_buffer, source, destination, load_ops[i], false);
        CHECK_INT(num_blits, 1);
        CHECK(blits[0].source == source_image && blits[0].destination == destination_image);

        /* Another command buffer is submitted first */
        AddBlock(device, &small_buffers, 2 * MEBIBYTE);
        SubmitEmptyCommandBuffer(device);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

        /* The textures are still the ones that the blit has used */
        command_buffer = AcquireCommandBuffer(device);
        BlitTexture(command_buffer, source, other, SDL_GPU_LOADOP_DONT_CARE, false);
        BlitTexture(command_buffer, destination, other, SDL_GPU_LOADOP_DONT_CARE, false);
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        CHECK_INT(num_blits, 3);
        CHECK(blits[1].source == source_image);
        CHECK(blits[2].source == destination_image);

        /* Now they can be moved */
        CHECK(SDL_WaitForGPUIdle(device));
        SubmitEmptyCommandBuffer(device);
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK(!ObjectExists(VK_OBJECT_TYPE_IMAGE, source_image));
        CHECK(!ObjectExists(VK_OBJECT_TYPE_IMAGE, destination_image));

        SDL_ReleaseGPUTexture(device, source);
        SDL_ReleaseGPUTexture(device, destination);
        SDL_ReleaseGPUTexture(device, other);
        ReleaseSmallBuffers(device, &small_buffers);
        DestroyDevice(device);
    }
}

/* When there is no memory for a buffer, everything that was made for it is freed */
static void FailToAllocate(const char *function)
{
    SDL_GPUDevice *device;
    SDL_GPUBufferCreateInfo info;
    int i, expected_allocations = 0, num_blocks = 0;

    InstallAllocator();
    device = CreateDevice();
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    info.size = 3 * MEBIBYTE; /* too large for the block that exists */
    fake.failing_function = function;
    for (i = 0; i < 5; ++i) {
        CHECK(SDL_CreateGPUBuffer(device, &info) == NULL);
        if (i == 0) {
            expected_allocations = SDL_GetAtomicInt(&num_allocations);
            num_blocks = CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY);
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected_allocations);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY), num_blocks);

    fake.failing_function = NULL;
    SDL_ReleaseGPUBuffer(device, CreateBuffer(device, info.usage, info.size));
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_DEVICE_MEMORY), num_blocks + 1);
    DestroyDevice(device);
    UninstallAllocator();
}

static void failed_memory_allocation(void)
{
    FailToAllocate("vkAllocateMemory");
}

static void failed_memory_mapping(void)
{
    FailToAllocate("vkMapMemory");
}

/* A fence that can't be used again now is still destroyed with the device */
static void failed_fence_reset(void)
{
    SDL_GPUDevice *device = CreateDevice();
    int i, num_fences;

    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));
    num_fences = CountObjects(VK_OBJECT_TYPE_FENCE);
    CHECK(num_fences > 0);

    fake.failing_function = "vkResetFences";
    for (i = 0; i < 5; ++i) {
        CHECK(!SDL_SubmitGPUCommandBuffer(AcquireCommandBuffer(device)));
    }
    fake.failing_function = NULL;

    SubmitEmptyCommandBuffer(device);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_FENCE), num_fences);
    DestroyDevice(device);
}

/* Uses resources that are released right after that */
static void SubmitTemporaryResources(SDL_GPUDevice *device, bool should_work)
{
    SDL_GPUCommandBuffer *command_buffer = AcquireCommandBuffer(device);
    Resource buffer, texture;

    SDL_zero(buffer);
    SDL_zero(texture);
    CreateResource(device, VK_OBJECT_TYPE_BUFFER, &buffer);
    CreateResource(device, VK_OBJECT_TYPE_IMAGE, &texture);
    WriteResource(command_buffer, &buffer, false);
    WriteResource(command_buffer, &texture, false);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer) == should_work);
    SDL_ReleaseGPUBuffer(device, buffer.buffer);
    SDL_ReleaseGPUTexture(device, texture.texture);
}

/* Everything that a command buffer used can be used again or destroyed if it couldn't be submitted */
static void failed_submission(void)
{
    static const char * const functions[] = { "vkEndCommandBuffer", "vkQueueSubmit" };
    static const VkObjectType types[] = { VK_OBJECT_TYPE_BUFFER, VK_OBJECT_TYPE_IMAGE, VK_OBJECT_TYPE_FENCE, VK_OBJECT_TYPE_COMMAND_BUFFER };
    int counts[SDL_arraysize(types)];
    int i, j;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        SDL_GPUDevice *device = CreateDevice();

        printf("%s\n", functions[i]);
        fflush(stdout);
        SubmitTemporaryResources(device, true);
        SubmitTemporaryResources(device, true);
        CHECK(SDL_WaitForGPUIdle(device));
        for (j = 0; j < SDL_arraysize(types); ++j) {
            counts[j] = CountObjects(types[j]);
        }

        for (j = 0; j < 5; ++j) {
            fake.failing_function = functions[i];
            fake.failing_after = 1; /* creating the texture submits something as well */
            SubmitTemporaryResources(device, false);
            fake.failing_function = NULL;
        }

        SubmitTemporaryResources(device, true);
        CHECK(SDL_WaitForGPUIdle(device));
        for (j = 0; j < SDL_arraysize(types); ++j) {
            CHECK_INT(CountObjects(types[j]), counts[j]);
        }
        DestroyDevice(device);
    }
}

typedef enum PassType
{
    RENDER_PASS_WITH_TIMESTAMPS,
    RENDER_PASS_WITH_OCCLUSION_QUERY,
    COMPUTE_PASS,
    COPY_PASS,
    NUM_PASS_TYPES
} PassType;

typedef enum PassEvent
{
    NO_EVENT,
    RELEASE_BUFFER,
    DEFRAGMENT_MEMORY,
    NUM_PASS_EVENTS
} PassEvent;

/* Something happens during a pass, and at its end the results of the queries are still written to the right buffer */
static void RunPassWithQueries(SDL_GPUDevice *device, PassType type, PassEvent event)
{
    static const Uint32 offsets[] = { 16, 40 };
    SDL_GPUTexture *target_texture;
    SDL_GPUBuffer *buffer;
    const FakeObject *vk_buffer;
    SmallBuffers small_buffers;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUTimestampInfo timestamps;
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPassInfo render_pass_info;
    SDL_GPUComputePassInfo compute_pass_info;
    SDL_GPUCopyPassInfo copy_pass_info;
    SDL_GPURenderPass *render_pass = NULL;
    SDL_GPUComputePass *compute_pass = NULL;
    SDL_GPUCopyPass *copy_pass = NULL;
    int i;

    SDL_zero(small_buffers);
    AddBlock(device, &small_buffers, MEBIBYTE);
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, 64);
    vk_buffer = FakeLast(VK_OBJECT_TYPE_BUFFER);
    REQUIRE(vk_buffer->bound_memory == small_buffers.block);
    LeaveGapsInBlock(device, &small_buffers);
    target_texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);

    command_buffer = AcquireCommandBuffer(device);
    SDL_zero(timestamps);
    timestamps.timestamp_buffer = buffer;
    timestamps.pass_start_timestamp_offset = offsets[0];
    timestamps.pass_end_timestamp_offset = offsets[1];
    if (type == COMPUTE_PASS) {
        SDL_zero(compute_pass_info);
        compute_pass_info.timestamp_info = &timestamps;
        compute_pass = SDL_BeginGPUComputePass2(command_buffer, &compute_pass_info);
    } else if (type == COPY_PASS) {
        SDL_zero(copy_pass_info);
        copy_pass_info.timestamp_info = &timestamps;
        copy_pass = SDL_BeginGPUCopyPass2(command_buffer, &copy_pass_info);
    } else {
        SDL_zero(target);
        target.texture = target_texture;
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_zero(render_pass_info);
        render_pass_info.color_target_infos = &target;
        render_pass_info.num_color_targets = 1;
        if (type == RENDER_PASS_WITH_TIMESTAMPS) {
            render_pass_info.timestamp_info = &timestamps;
        } else {
            render_pass_info.occlusion_buffer = buffer;
        }
        render_pass = SDL_BeginGPURenderPass2(command_buffer, &render_pass_info);
    }
    REQUIRE(render_pass || compute_pass || copy_pass);

    if (type == RENDER_PASS_WITH_OCCLUSION_QUERY) {
        for (i = 0; i < SDL_arraysize(offsets); ++i) {
            SDL_BeginGPUOcclusionQuery(render_pass, SDL_GPU_OCCLUSION_QUERY_BINARY, offsets[i]);
            SDL_EndGPUOcclusionQuery(render_pass, offsets[i]);
        }
    }
    if (event == RELEASE_BUFFER) {
        SDL_ReleaseGPUBuffer(device, buffer);
    } else if (event == DEFRAGMENT_MEMORY) {
        AddBlock(device, &small_buffers, 2 * MEBIBYTE);
    }
    SubmitEmptyCommandBuffer(device); /* this destroys what isn't needed anymore, and moves resources */

    num_query_results = 0;
    if (render_pass) {
        SDL_EndGPURenderPass(render_pass);
    } else if (compute_pass) {
        SDL_EndGPUComputePass(compute_pass);
    } else {
        SDL_EndGPUCopyPass(copy_pass);
    }
    CHECK_INT(num_query_results, SDL_arraysize(offsets));
    for (i = 0; i < num_query_results; ++i) {
        CHECK(query_results[i].buffer == query_results[0].buffer);
        CHECK_INT(query_results[i].offset, offsets[i]);
    }
    if (event == RELEASE_BUFFER) {
        CHECK(query_results[0].buffer == vk_buffer);
    } else {
        SDL_GPUBufferLocation source, destination;
        SDL_zero(source);
        source.buffer = buffer;
        SDL_zero(destination);
        destination.buffer = small_buffers.kept[0];
        copy_pass = SDL_BeginGPUCopyPass(command_buffer);
        SDL_CopyGPUBufferToBuffer(copy_pass, &source, &destination, 64, false);
        SDL_EndGPUCopyPass(copy_pass);
        CHECK(query_results[0].buffer == copied_buffer);
        SDL_ReleaseGPUBuffer(device, buffer);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK(SDL_WaitForGPUIdle(device));
    CHECK(!ObjectExists(VK_OBJECT_TYPE_BUFFER, vk_buffer));
    SDL_ReleaseGPUTexture(device, target_texture);
    ReleaseSmallBuffers(device, &small_buffers);
}

static void query_buffers(void)
{
    int type, event;

    for (type = 0; type < NUM_PASS_TYPES; ++type) {
        for (event = 0; event < NUM_PASS_EVENTS; ++event) {
            SDL_GPUDevice *device = CreateDevice();
            printf("pass type %d, event %d\n", type, event);
            fflush(stdout);
            RunPassWithQueries(device, (PassType)type, (PassEvent)event);
            DestroyDevice(device);
        }
    }
}

/* The buffer can be larger than the number of queries that the driver supports in a pass */
static void occlusion_query_offsets(void)
{
    static const Uint32 offsets[] = { 0, 1016, 1024, 65528 };
    SDL_GPUDevice *device;
    SDL_GPUTexture *target_texture;
    SDL_GPUBuffer *buffer;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPURenderPassInfo info;
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *render_pass;
    int i;

    FakeVulkan_Init();
    fake.get_function = GetFunction;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan"); /* the debug mode has its own check */
    REQUIRE(device != NULL);
    target_texture = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_QUERY, 65536);

    command_buffer = AcquireCommandBuffer(device);
    SDL_zero(target);
    target.texture = target_texture;
    SDL_zero(info);
    info.color_target_infos = &target;
    info.num_color_targets = 1;
    info.occlusion_buffer = buffer;
    render_pass = SDL_BeginGPURenderPass2(command_buffer, &info);
    REQUIRE(render_pass != NULL);
    for (i = 0; i < SDL_arraysize(offsets); ++i) {
        const bool valid = (offsets[i] < 1024);

        SDL_ClearError();
        SDL_BeginGPUOcclusionQuery(render_pass, SDL_GPU_OCCLUSION_QUERY_PRECISE, offsets[i]);
        CHECK((*SDL_GetError() == '\0') == valid);
        SDL_EndGPUOcclusionQuery(render_pass, offsets[i]);
        CHECK_INT(num_begun_queries, valid ? i + 1 : 2);
        CHECK_INT(num_ended_queries, valid ? i + 1 : 2);
    }
    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

    CHECK_INT(num_query_results, 2);
    CHECK_INT(query_results[0].offset, 0);
    CHECK_INT(query_results[1].offset, 1016);

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, target_texture);
    DestroyDevice(device);
}

/* A buffer and an image with optimal tiling alias each other if they have a part of the same page, even if they have no
 * byte in common. The Vulkan specification has this in the chapter "Resource Memory Association". */
static void CheckGranularity(void)
{
    const VkDeviceSize page = fake.buffer_image_granularity;
    const FakeObject *buffer, *image;
    int num_aliases = 0;

    for (buffer = fake.objects; buffer; buffer = buffer->next) {
        if (buffer->type != VK_OBJECT_TYPE_BUFFER || !buffer->bound_memory) {
            continue;
        }
        for (image = fake.objects; image; image = image->next) {
            if (image->type != VK_OBJECT_TYPE_IMAGE || image->bound_memory != buffer->bound_memory) {
                continue;
            }
            if (buffer->memory_offset / page <= (image->memory_offset + image->size - 1) / page &&
                image->memory_offset / page <= (buffer->memory_offset + buffer->size - 1) / page) {
                ++num_aliases;
            }
        }
    }
    CHECK_INT(num_aliases, 0);
}

static void buffer_image_granularity(void)
{
    /* The last one is the highest that the specification allows */
    static const VkDeviceSize granularities[] = { 1, 1024, 65536, 131072 };
    int i, j;

    for (i = 0; i < SDL_arraysize(granularities); ++i) {
        SDL_GPUDevice *device;
        SDL_GPUBuffer *buffers[12];
        SDL_GPUTexture *textures[12];

        printf("granularity %d\n", (int)granularities[i]);
        fflush(stdout);
        FakeVulkan_Init();
        fake.get_function = GetFunction;
        fake.buffer_image_granularity = granularities[i];
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
        REQUIRE(device != NULL);

        /* The larger ones are in other blocks of memory */
        for (j = 0; j < SDL_arraysize(buffers); ++j) {
            const Uint32 size = (j % 3 == 2) ? 300 : 20;

            textures[j] = CreateTextureOfType(device, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER, size, size, 1, 1);
            buffers[j] = CreateBuffer(device, STORAGE_BUFFER_USAGE, size * size * 32);
        }
        CheckGranularity();

        /* Buffers take the place of textures, and textures that of buffers */
        for (j = 0; j < SDL_arraysize(buffers); j += 2) {
            SDL_ReleaseGPUTexture(device, textures[j]);
            SDL_ReleaseGPUBuffer(device, buffers[j + 1]);
        }
        SubmitEmptyCommandBuffer(device);
        for (j = 0; j < SDL_arraysize(buffers); j += 2) {
            buffers[j + 1] = CreateBuffer(device, STORAGE_BUFFER_USAGE, 256);
            textures[j] = CreateTexture(device, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        }
        CheckGranularity();

        for (j = 0; j < SDL_arraysize(buffers); ++j) {
            SDL_ReleaseGPUTexture(device, textures[j]);
            SDL_ReleaseGPUBuffer(device, buffers[j]);
        }
        DestroyDevice(device);
    }
}

/* Binding multiple depth slices of a 3D texture mip level as color targets must only
   transition and cycle the shared 3D subresource once per render pass. */
static void render_pass_3d_texture_slices(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture = CreateTextureOfType(device, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, 4, 4, 2, 1);
    const FakeObject *initial_image = FakeLast(VK_OBJECT_TYPE_IMAGE);
    SDL_GPUColorTargetInfo targets[2];
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    int images_before_cycle;

    /* Flush any initial layout transition before counting render pass barriers */
    SubmitEmptyCommandBuffer(device);
    CHECK(SDL_WaitForGPUIdle(device));

    SDL_zeroa(targets);
    targets[0].texture = texture;
    targets[0].layer_or_depth_plane = 0;
    targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = SDL_GPU_STOREOP_STORE;
    targets[1].texture = texture;
    targets[1].layer_or_depth_plane = 1;
    targets[1].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[1].store_op = SDL_GPU_STOREOP_STORE;

    recorded_barrier_image = initial_image;
    recorded_image_barriers = 0;

    commands = AcquireCommandBuffer(device);
    pass = SDL_BeginGPURenderPass(commands, targets, SDL_arraysize(targets), NULL);
    REQUIRE(pass != NULL);
    SDL_EndGPURenderPass(pass);
    CHECK_INT(recorded_image_barriers, 2);

    /* Second pass cycling both slices while the first pass still references the image
       must cycle the 3D texture only once (1 new VkImage, not 2). */
    images_before_cycle = CountObjects(VK_OBJECT_TYPE_IMAGE);
    targets[0].cycle = true;
    targets[1].cycle = true;
    pass = SDL_BeginGPURenderPass(commands, targets, SDL_arraysize(targets), NULL);
    REQUIRE(pass != NULL);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), images_before_cycle + 1);
    recorded_barrier_image = FakeLast(VK_OBJECT_TYPE_IMAGE);
    recorded_image_barriers = 0;
    SDL_EndGPURenderPass(pass);
    CHECK_INT(recorded_image_barriers, 1);

    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_WaitForGPUIdle(device));

    recorded_barrier_image = NULL;
    SDL_ReleaseGPUTexture(device, texture);
    DestroyDevice(device);
}

/* A buffer with both GRAPHICS_STORAGE_WRITE and COMPUTE_STORAGE_WRITE (and no read flags)
   must include both graphics and compute shader stages in its default usage barriers. */
static void buffer_write_only_default_usage(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *write_both = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE, 256);
    const FakeObject *write_both_obj = FakeLast(VK_OBJECT_TYPE_BUFFER);
    SDL_GPUBuffer *indirect_buf = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 256);
    const FakeObject *indirect_obj = FakeLast(VK_OBJECT_TYPE_BUFFER);
    SDL_GPUBuffer *template_buf = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 256);
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device);
    SDL_GPUComputePipelineCreateInfo cp_info;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCopyPass *copy_pass;
    SDL_GPUComputePass *compute_pass;
    SDL_GPUTransferBufferLocation src_transfer;
    SDL_GPUBufferRegion dst_region;
    SDL_GPUBufferLocation src_loc, dst_loc;
    SDL_GPUStorageBufferReadWriteBinding rw_binding;

    SDL_zero(cp_info);
    cp_info.num_readwrite_storage_buffers = 1;
    pipeline = CreateComputePipeline(device, &cp_info);

    /* Upload into write_both and verify the post-copy transition to default usage
       covers both graphics (vertex+fragment) and compute stages with read+write access. */
    recorded_barrier_buffer = write_both_obj;
    recorded_barrier_dst_stages = 0;
    recorded_barrier_dst_access = 0;

    commands = AcquireCommandBuffer(device);
    copy_pass = SDL_BeginGPUCopyPass(commands);
    REQUIRE(copy_pass != NULL);
    SDL_zero(src_transfer);
    src_transfer.transfer_buffer = transfer;
    SDL_zero(dst_region);
    dst_region.buffer = write_both;
    dst_region.size = 64;
    SDL_UploadToGPUBuffer(copy_pass, &src_transfer, &dst_region, false);
    SDL_EndGPUCopyPass(copy_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_VERTEX_SHADER_BIT) != 0);
    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT) != 0);
    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) != 0);
    CHECK((recorded_barrier_dst_access & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)) ==
          (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));

    /* Copy template -> indirect_buf then mutate in compute pass; post-compute barrier
       must synchronize DRAW_INDIRECT_BIT / INDIRECT_COMMAND_READ_BIT with zero sync errors. */
    recorded_barrier_buffer = indirect_obj;
    recorded_barrier_dst_stages = 0;
    recorded_barrier_dst_access = 0;

    commands = AcquireCommandBuffer(device);
    copy_pass = SDL_BeginGPUCopyPass(commands);
    REQUIRE(copy_pass != NULL);
    SDL_zero(src_loc);
    src_loc.buffer = template_buf;
    SDL_zero(dst_loc);
    dst_loc.buffer = indirect_buf;
    SDL_CopyGPUBufferToBuffer(copy_pass, &src_loc, &dst_loc, 64, false);
    SDL_EndGPUCopyPass(copy_pass);

    SDL_zero(rw_binding);
    rw_binding.buffer = indirect_buf;
    compute_pass = SDL_BeginGPUComputePass(commands, NULL, 0, &rw_binding, 1);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, pipeline);
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_WaitForGPUIdle(device));

    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT) != 0);
    CHECK((recorded_barrier_dst_access & VK_ACCESS_INDIRECT_COMMAND_READ_BIT) != 0);

    recorded_barrier_buffer = NULL;
    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUBuffer(device, template_buf);
    SDL_ReleaseGPUBuffer(device, indirect_buf);
    SDL_ReleaseGPUBuffer(device, write_both);
    DestroyDevice(device);
}

/* Verify TRANSFER_WRITE -> COMPUTE_WRITE WAW barrier on an indirect buffer,
   COMPUTE_WRITE -> COMPUTE_READ cross-pass storage texture barrier (even with GRAPHICS_STORAGE_READ),
   and mixed RW+RO compute binding across distinct mip levels of the same texture. */
static void compute_barrier_waw_and_storage_textures(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUBuffer *template_buf = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 256);
    SDL_GPUBuffer *indirect_buf = CreateBuffer(
        device,
        SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
            SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
        256);
    const FakeObject *indirect_obj = FakeLast(VK_OBJECT_TYPE_BUFFER);
    SDL_GPUTexture *storage_tex = CreateTextureOfType(
        device,
        SDL_GPU_TEXTURETYPE_2D,
        SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        16, 16, 1, 1);
    const FakeObject *storage_tex_obj = FakeLast(VK_OBJECT_TYPE_IMAGE);
    SDL_GPUTexture *mip_tex = CreateTextureOfType(
        device,
        SDL_GPU_TEXTURETYPE_2D,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
            SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE,
        16, 16, 1, 2);
    SDL_GPUComputePipelineCreateInfo cp_info;
    SDL_GPUComputePipeline *write_tex_pipe, *read_tex_pipe;
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCopyPass *copy_pass;
    SDL_GPUComputePass *compute_pass;
    SDL_GPUBufferLocation src_loc, dst_loc;
    SDL_GPUStorageTextureReadWriteBinding tex_rw;

    SDL_zero(cp_info);
    cp_info.num_readwrite_storage_textures = 1;
    write_tex_pipe = CreateComputePipeline(device, &cp_info);

    SDL_zero(cp_info);
    cp_info.num_readonly_storage_textures = 1;
    read_tex_pipe = CreateComputePipeline(device, &cp_info);

    /* 1. CopyBufferToBuffer into indirect_buf must make TRANSFER_WRITE visible to COMPUTE SHADER_WRITE */
    recorded_barrier_buffer = indirect_obj;
    recorded_barrier_src_stages = 0;
    recorded_barrier_dst_stages = 0;
    recorded_barrier_src_access = 0;
    recorded_barrier_dst_access = 0;

    commands = AcquireCommandBuffer(device);
    copy_pass = SDL_BeginGPUCopyPass(commands);
    REQUIRE(copy_pass != NULL);
    SDL_zero(src_loc);
    src_loc.buffer = template_buf;
    SDL_zero(dst_loc);
    dst_loc.buffer = indirect_buf;
    SDL_CopyGPUBufferToBuffer(copy_pass, &src_loc, &dst_loc, 64, false);
    SDL_EndGPUCopyPass(copy_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    CHECK((recorded_barrier_src_stages & VK_PIPELINE_STAGE_TRANSFER_BIT) != 0);
    CHECK((recorded_barrier_src_access & VK_ACCESS_TRANSFER_WRITE_BIT) != 0);
    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) != 0);
    CHECK((recorded_barrier_dst_access & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)) ==
          (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT));
    CHECK((recorded_barrier_dst_stages & VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT) != 0);
    CHECK((recorded_barrier_dst_access & VK_ACCESS_INDIRECT_COMMAND_READ_BIT) != 0);
    recorded_barrier_buffer = NULL;

    /* 2. ComputePass A writes storage_tex -> ComputePass B reads storage_tex */
    recorded_barrier_image = storage_tex_obj;
    recorded_image_dst_stages = 0;
    recorded_image_barriers = 0;

    commands = AcquireCommandBuffer(device);
    SDL_zero(tex_rw);
    tex_rw.texture = storage_tex;
    compute_pass = SDL_BeginGPUComputePass(commands, &tex_rw, 1, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, write_tex_pipe);
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);

    /* EndComputePass barrier must directly include COMPUTE_SHADER_BIT for subsequent compute read */
    CHECK((recorded_image_dst_stages & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) != 0);

    compute_pass = SDL_BeginGPUComputePass(commands, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, read_tex_pipe);
    SDL_BindGPUComputeStorageTextures(compute_pass, 0, &storage_tex, 1);
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    recorded_barrier_image = NULL;

    /* 3. Same-pass mixed RW (mip 1) + RO (mip 0) on mip_tex with COLOR_TARGET default mode:
          must not collide with mip 1's GENERAL layout during BindComputeStorageTextures / EndComputePass. */
    commands = AcquireCommandBuffer(device);
    SDL_zero(tex_rw);
    tex_rw.texture = mip_tex;
    tex_rw.mip_level = 1;
    compute_pass = SDL_BeginGPUComputePass(commands, &tex_rw, 1, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputeStorageTextures(compute_pass, 0, &mip_tex, 1);
    SDL_EndGPUComputePass(compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_WaitForGPUIdle(device));

    SDL_ReleaseGPUComputePipeline(device, read_tex_pipe);
    SDL_ReleaseGPUComputePipeline(device, write_tex_pipe);
    SDL_ReleaseGPUTexture(device, mip_tex);
    SDL_ReleaseGPUTexture(device, storage_tex);
    SDL_ReleaseGPUBuffer(device, indirect_buf);
    SDL_ReleaseGPUBuffer(device, template_buf);
    DestroyDevice(device);
}

/* Cubemap uploads must always set Vulkan imageExtent.depth = 1 and imageOffset.z = 0,
   mapping region.d > 1 on non-3D textures to imageSubresource.layerCount with all layers transitioned. */
static void cubemap_upload_single_and_all_faces(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *cubemap = CreateTextureOfType(device, SDL_GPU_TEXTURETYPE_CUBE, SDL_GPU_TEXTUREUSAGE_SAMPLER, 8, 8, 6, 1);
    SDL_GPUTransferBuffer *transfer = CreateTransferBuffer(device);
    SDL_GPUCommandBuffer *commands;
    SDL_GPUCopyPass *copy_pass;
    SDL_GPUTextureTransferInfo src;
    SDL_GPUTextureRegion dst;
    Uint32 face;

    SDL_zero(src);
    src.transfer_buffer = transfer;

    /* 1. Single-face upload (d = 1) for each cubemap face */
    commands = AcquireCommandBuffer(device);
    copy_pass = SDL_BeginGPUCopyPass(commands);
    REQUIRE(copy_pass != NULL);
    for (face = 0; face < 6; ++face) {
        SDL_zero(dst);
        dst.texture = cubemap;
        dst.layer = face;
        dst.w = 8;
        dst.h = 8;
        dst.d = 1;
        SDL_zero(last_buffer_image_copy);
        SDL_UploadToGPUTexture(copy_pass, &src, &dst, false);
        CHECK_INT((int)last_buffer_image_copy.imageExtent.depth, 1);
        CHECK_INT((int)last_buffer_image_copy.imageOffset.z, 0);
        CHECK_INT((int)last_buffer_image_copy.imageSubresource.baseArrayLayer, (int)face);
        CHECK_INT((int)last_buffer_image_copy.imageSubresource.layerCount, 1);
    }
    SDL_EndGPUCopyPass(copy_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));

    /* 2. All-6-faces cubemap upload in one call (layer = 0, d = 6, cycle = true) */
    commands = AcquireCommandBuffer(device);
    copy_pass = SDL_BeginGPUCopyPass(commands);
    REQUIRE(copy_pass != NULL);
    SDL_zero(dst);
    dst.texture = cubemap;
    dst.layer = 0;
    dst.w = 8;
    dst.h = 8;
    dst.d = 6;
    SDL_zero(last_buffer_image_copy);
    SDL_UploadToGPUTexture(copy_pass, &src, &dst, true);
    CHECK_INT((int)last_buffer_image_copy.imageExtent.depth, 1);
    CHECK_INT((int)last_buffer_image_copy.imageOffset.z, 0);
    CHECK_INT((int)last_buffer_image_copy.imageSubresource.baseArrayLayer, 0);
    CHECK_INT((int)last_buffer_image_copy.imageSubresource.layerCount, 6);
    SDL_EndGPUCopyPass(copy_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    CHECK(SDL_WaitForGPUIdle(device));

    SDL_ReleaseGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTexture(device, cubemap);
    DestroyDevice(device);
}

static const RegressionCase cases[] = {
    { "buffers_created_during_defragmentation", buffers_created_during_defragmentation },
    { "render_pass_3d_texture_slices", render_pass_3d_texture_slices },
    { "buffer_write_only_default_usage", buffer_write_only_default_usage },
    { "compute_barrier_waw_and_storage_textures", compute_barrier_waw_and_storage_textures },
    { "cubemap_upload_single_and_all_faces", cubemap_upload_single_and_all_faces },
    { "textures_created_during_defragmentation", textures_created_during_defragmentation },
    { "recording_during_defragmentation", recording_during_defragmentation },
    { "acquiring_during_defragmentation", acquiring_during_defragmentation },
    { "reading_during_defragmentation", reading_during_defragmentation },
    { "uniform_data_during_defragmentation", uniform_data_during_defragmentation },
    { "large_uniform_data", large_uniform_data },
    { "uniform_data_range", uniform_data_range },
    { "compute_storage_textures_bound_again", compute_storage_textures_bound_again },
    { "sampled_textures_in_compute_pass", sampled_textures_in_compute_pass },
    { "copy_texture_to_buffer", copy_texture_to_buffer },
    { "copy_buffer_to_texture", copy_buffer_to_texture },
    { "mipmaps", mipmaps },
    { "cycled_blit", cycled_blit },
    { "cancelled_cycled_texture", cancelled_cycled_texture },
    { "blit_during_defragmentation", blit_during_defragmentation },
    { "failed_memory_allocation", failed_memory_allocation },
    { "failed_memory_mapping", failed_memory_mapping },
    { "failed_fence_reset", failed_fence_reset },
    { "failed_submission", failed_submission },
    { "query_buffers", query_buffers },
    { "occlusion_query_offsets", occlusion_query_offsets },
    { "buffer_image_granularity", buffer_image_granularity },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
