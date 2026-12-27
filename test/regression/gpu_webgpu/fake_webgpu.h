/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A WebGPU implementation that draws nothing. Buffers and textures have
 * contents, and copies, clears, query results and the writes of a shader reach
 * them when their command buffer is submitted, like on a real device. It counts
 * the objects that exist, and it reports what WebGPU's validation would
 * complain about.
 *
 * An object is never freed before FakeWebGPU_Quit(), so that using one that was
 * released is an error and not a crash.
 */
#ifndef fake_webgpu_h_
#define fake_webgpu_h_

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FAKE_MAX_FEATURES 32
#define FAKE_MAX_MIPS     16
#define FAKE_MAX_GROUPS   4
#define FAKE_MAX_COLORS   8
#define FAKE_MAX_VERTEX_BUFFERS 16
#define FAKE_MAX_DRAWS    64
#define FAKE_MAX_UNIFORMS 4

/* what a shader writes to every byte of its writable resources */
#define FAKE_SHADER_BYTE 0x5A

typedef enum FakeType
{
    FAKE_INSTANCE,
    FAKE_ADAPTER,
    FAKE_DEVICE,
    FAKE_QUEUE,
    FAKE_BUFFER,
    FAKE_TEXTURE,
    FAKE_TEXTURE_VIEW,
    FAKE_SAMPLER,
    FAKE_SHADER_MODULE,
    FAKE_BIND_GROUP_LAYOUT,
    FAKE_BIND_GROUP,
    FAKE_PIPELINE_LAYOUT,
    FAKE_RENDER_PIPELINE,
    FAKE_COMPUTE_PIPELINE,
    FAKE_QUERY_SET,
    FAKE_COMMAND_ENCODER,
    FAKE_COMMAND_BUFFER,
    FAKE_PASS_ENCODER,
    FAKE_NUM_TYPES
} FakeType;

static const char *const fake_type_names[FAKE_NUM_TYPES] = {
    "instance",
    "adapter",
    "device",
    "queue",
    "buffer",
    "texture",
    "texture view",
    "sampler",
    "shader module",
    "bind group layout",
    "bind group",
    "pipeline layout",
    "render pipeline",
    "compute pipeline",
    "query set",
    "command encoder",
    "command buffer",
    "pass encoder"
};

typedef struct FakeObject
{
    FakeType type;
    int refs;

    struct FakeObject **children; /* what this object keeps alive */
    int num_children;
    int max_children;
} FakeObject;

typedef enum FakeCommandType
{
    FAKE_COMMAND_COPY_BUFFER_TO_BUFFER,
    FAKE_COMMAND_CLEAR_BUFFER,
    FAKE_COMMAND_COPY_BUFFER_TO_TEXTURE,
    FAKE_COMMAND_COPY_TEXTURE_TO_BUFFER,
    FAKE_COMMAND_COPY_TEXTURE_TO_TEXTURE,
    FAKE_COMMAND_CLEAR_ATTACHMENT,
    FAKE_COMMAND_RUN_SHADER,
    FAKE_COMMAND_WRITE_OCCLUSION,
    FAKE_COMMAND_WRITE_TIMESTAMP,
    FAKE_COMMAND_RESOLVE_QUERIES
} FakeCommandType;

typedef struct FakeCommand
{
    FakeCommandType type;

    WGPUBuffer src_buffer;
    WGPUBuffer dst_buffer;
    uint64_t src_offset;
    uint64_t dst_offset;
    uint64_t size;

    WGPUTexelCopyTextureInfo src_texture;
    WGPUTexelCopyTextureInfo dst_texture;
    WGPUTexelCopyBufferLayout layout;
    WGPUExtent3D extent;
    WGPUColor color;

    WGPUBindGroup group;
    uint32_t group_offsets[FAKE_MAX_UNIFORMS];

    WGPUQuerySet query_set;
    uint32_t query;
    uint32_t num_queries;
    uint64_t value;
} FakeCommand;

/* The state at the time of a draw or dispatch */
typedef struct FakeDraw
{
    WGPURenderPipeline render_pipeline;
    WGPUComputePipeline compute_pipeline;
    WGPUBindGroup groups[FAKE_MAX_GROUPS];
    uint32_t group_offsets[FAKE_MAX_GROUPS][FAKE_MAX_UNIFORMS];

    WGPUBuffer vertex_buffers[FAKE_MAX_VERTEX_BUFFERS];
    uint64_t vertex_offsets[FAKE_MAX_VERTEX_BUFFERS];
    WGPUBuffer index_buffer;
    WGPUIndexFormat index_format;
    uint64_t index_offset;
    uint64_t index_size;
    WGPUBuffer indirect_buffer;  /* only for indirect draws and dispatches */

    WGPUColor blend_constant;
} FakeDraw;

struct WGPUInstanceImpl
{
    FakeObject object;
};

struct WGPUAdapterImpl
{
    FakeObject object;
    WGPUPowerPreference power_preference;
};

struct WGPUDeviceImpl
{
    FakeObject object;
    WGPUFeatureName features[FAKE_MAX_FEATURES];
    size_t num_features;
};

struct WGPUQueueImpl
{
    FakeObject object;
};

struct WGPUBufferImpl
{
    FakeObject object;
    uint64_t size;
    WGPUBufferUsage usage;
    Uint8 *data;
    WGPUBufferMapState map_state;
    uint64_t last_submission;
};

struct WGPUTextureImpl
{
    FakeObject object;
    WGPUTextureDescriptor desc;
    Uint8 *data[FAKE_MAX_MIPS];
};

struct WGPUTextureViewImpl
{
    FakeObject object;
    WGPUTexture texture;
    WGPUTextureViewDescriptor desc;
};

struct WGPUSamplerImpl
{
    FakeObject object;
    bool filtering;
};

struct WGPUShaderModuleImpl
{
    FakeObject object;
    char *code;
    size_t code_size;
};

struct WGPUBindGroupLayoutImpl
{
    FakeObject object;
    WGPUBindGroupLayoutEntry *entries;
    size_t num_entries;
};

struct WGPUBindGroupImpl
{
    FakeObject object;
    WGPUBindGroupLayout layout;
    WGPUBindGroupEntry *entries;
    size_t num_entries;
};

struct WGPUPipelineLayoutImpl
{
    FakeObject object;
    WGPUBindGroupLayout groups[FAKE_MAX_GROUPS];
    size_t num_groups;
};

struct WGPURenderPipelineImpl
{
    FakeObject object;
    WGPUPipelineLayout layout;
    WGPUPrimitiveState primitive;
    WGPUDepthStencilState depth_stencil; /* the format is undefined without a depth-stencil state */
    WGPUTextureFormat color_formats[FAKE_MAX_COLORS];
    size_t num_colors;
    uint32_t sample_count;
    size_t num_vertex_buffers;
};

struct WGPUComputePipelineImpl
{
    FakeObject object;
    WGPUPipelineLayout layout;
    WGPUShaderModule module;
};

struct WGPUQuerySetImpl
{
    FakeObject object;
    WGPUQueryType type;
    uint32_t count;
    uint64_t *values;
};

struct WGPUCommandEncoderImpl
{
    FakeObject object;
    FakeCommand *commands;
    int num_commands;
    int max_commands;
    bool in_pass;
    bool finished;
};

struct WGPUCommandBufferImpl
{
    FakeObject object;
    WGPUCommandEncoder encoder;
    bool submitted;
};

/* Both kinds of pass encoders */
typedef struct FakePass
{
    FakeObject object;
    WGPUCommandEncoder encoder;
    bool compute;
    bool ended;

    FakeDraw state;

    WGPUTextureFormat color_formats[FAKE_MAX_COLORS];
    size_t num_colors;
    WGPUTextureFormat depth_stencil_format;
    uint32_t sample_count;
    uint32_t width;
    uint32_t height;

    WGPUQuerySet timestamps;
    uint32_t end_timestamp;

    WGPUQuerySet occlusion;
    bool in_query;
    uint32_t query;
    uint32_t num_query_draws;
    bool query_used[256];
} FakePass;

struct WGPURenderPassEncoderImpl
{
    FakePass pass;
};

struct WGPUComputePassEncoderImpl
{
    FakePass pass;
};

typedef struct FakeFuture
{
    uint64_t submission; /* what the queue has to finish first */
    bool done;

    WGPUBuffer map_buffer;
    WGPUBufferMapCallbackInfo map;
    WGPUQueueWorkDoneCallbackInfo work_done;
    WGPUAdapter adapter;
    WGPURequestAdapterCallbackInfo request_adapter;
    WGPUDevice device;
    WGPURequestDeviceCallbackInfo request_device;
} FakeFuture;

static struct
{
    /* Set these to change the behavior of the implementation */
    WGPUFeatureName missing_features[FAKE_MAX_FEATURES]; /* what the adapter doesn't have */
    size_t num_missing_features;
    WGPUPowerPreference weak_adapter; /* if this is set, then only the adapter for this preference misses them */
    const char *failing_function; /* "wgpuCreateInstance", "wgpuInstanceRequestAdapter" or "wgpuAdapterRequestDevice" */
    bool fail_finish;   /* command encoders can't be finished */
    int hold_queue;     /* the queue finishes its work after this many waits, or never if this is negative */
    bool no_storage_limits; /* a shader stage can have any number of storage buffers and textures */

    /* Read these */
    int num_errors;
    int num_objects[FAKE_NUM_TYPES]; /* how many of each type exist */
    FakeDraw draws[FAKE_MAX_DRAWS];  /* all draws and dispatches */
    int num_draws;
    Uint32 *uniforms;                /* what the executed draws and dispatches see at the start of each uniform buffer */
    int num_uniforms;
    int max_uniforms;
    uint64_t num_submissions;

    void **allocations;
    int num_allocations;
    int max_allocations;

    FakeFuture *futures;
    int num_futures;
    int max_futures;

    uint64_t finished_submission;
    uint64_t clock;
} fake;

/* Reports an error if the condition is false, and returns the condition */
static bool FakeCheck(bool condition, const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);
static bool FakeCheck(bool condition, const char *format, ...)
{
    if (!condition) {
        va_list args;

        ++fake.num_errors;
        printf("WebGPU error: ");
        va_start(args, format);
        vprintf(format, args);
        va_end(args);
        printf("\n");
        fflush(stdout);
    }
    return condition;
}

static void *FakeAlloc(size_t size)
{
    void *result = calloc(1, size ? size : 1);

    if (fake.num_allocations == fake.max_allocations) {
        fake.max_allocations = fake.max_allocations ? fake.max_allocations * 2 : 256;
        fake.allocations = (void **)realloc(fake.allocations, fake.max_allocations * sizeof(void *));
    }
    if (!result || !fake.allocations) {
        printf("out of memory\n");
        exit(1);
    }
    fake.allocations[fake.num_allocations++] = result;
    return result;
}

static void *FakeCopy(const void *data, size_t size)
{
    void *result = FakeAlloc(size);
    if (size) {
        memcpy(result, data, size);
    }
    return result;
}

/* Makes room for one more element */
static void *FakeGrow(void *array, int num, int *max, size_t element_size)
{
    void *result = array;

    if (num == *max) {
        *max = *max ? *max * 2 : 16;
        result = FakeAlloc(*max * element_size);
        if (num) {
            memcpy(result, array, num * element_size);
        }
    }
    return result;
}

static void *FakeCreate(FakeType type, size_t size)
{
    FakeObject *object = (FakeObject *)FakeAlloc(size);

    object->type = type;
    object->refs = 1;
    ++fake.num_objects[type];
    return object;
}

static void FakeUse(const void *handle, FakeType type)
{
    const FakeObject *object = (const FakeObject *)handle;

    if (!object) {
        FakeCheck(false, "the %s is NULL", fake_type_names[type]);
        exit(1);
    } else if (object->type != type) {
        FakeCheck(false, "not a %s but a %s", fake_type_names[type], fake_type_names[object->type]);
        exit(1);
    } else if (object->refs <= 0) {
        FakeCheck(false, "the %s was released already", fake_type_names[type]);
    }
}

/* The parent keeps the child alive */
static void FakeKeep(void *parent_handle, void *child_handle)
{
    FakeObject *parent = (FakeObject *)parent_handle;
    FakeObject *child = (FakeObject *)child_handle;

    parent->children = (FakeObject **)FakeGrow(parent->children, parent->num_children, &parent->max_children, sizeof(*parent->children));
    parent->children[parent->num_children++] = child;
    ++child->refs;
}

static void FakeRelease(void *handle, FakeType type)
{
    FakeObject *object = (FakeObject *)handle;
    int i;

    FakeUse(handle, type);
    if (object->refs > 0 && --object->refs == 0) {
        --fake.num_objects[type];
        for (i = 0; i < object->num_children; ++i) {
            FakeRelease(object->children[i], object->children[i]->type);
        }
        object->num_children = 0;
    }
}

static int FakeWebGPU_CountObjects(void)
{
    int i, result = 0;

    for (i = 0; i < FAKE_NUM_TYPES; ++i) {
        if (fake.num_objects[i]) {
            printf("%d x %s\n", fake.num_objects[i], fake_type_names[i]);
        }
        result += fake.num_objects[i];
    }
    fflush(stdout);
    return result;
}


static void FakeWebGPU_Quit(void)
{
    int i;

    for (i = 0; i < fake.num_allocations; ++i) {
        free(fake.allocations[i]);
    }
    free(fake.allocations);
    memset(&fake, 0, sizeof(fake));
}

static void FakeWebGPU_RemoveFeature(WGPUFeatureName feature)
{
    fake.missing_features[fake.num_missing_features++] = feature;
}

/* Formats */

typedef struct FakeFormat
{
    uint32_t block_width;
    uint32_t block_height;
    uint32_t bytes; /* of a block */
    bool depth;
    bool stencil;
} FakeFormat;

static bool FakeFormatIsASTC(WGPUTextureFormat format)
{
    return format >= WGPUTextureFormat_ASTC4x4Unorm && format <= WGPUTextureFormat_ASTC12x12UnormSrgb;
}

static bool FakeFormatIsBC(WGPUTextureFormat format)
{
    return format >= WGPUTextureFormat_BC1RGBAUnorm && format <= WGPUTextureFormat_BC7RGBAUnormSrgb;
}

static FakeFormat FakeGetFormat(WGPUTextureFormat format)
{
    /* Each of them is followed by its sRGB format */
    static const Uint8 astc_blocks[][2] = {
        { 4, 4 }, { 5, 4 }, { 5, 5 }, { 6, 5 }, { 6, 6 }, { 8, 5 }, { 8, 6 }, { 8, 8 }, { 10, 5 }, { 10, 6 }, { 10, 8 }, { 10, 10 }, { 12, 10 }, { 12, 12 }
    };
    FakeFormat result = { 1, 1, 4, false, false };

    if (FakeFormatIsASTC(format)) {
        const int i = ((int)format - (int)WGPUTextureFormat_ASTC4x4Unorm) / 2;
        result.block_width = astc_blocks[i][0];
        result.block_height = astc_blocks[i][1];
        result.bytes = 16;
        return result;
    }

    switch (format) {
    case WGPUTextureFormat_R8Unorm:
    case WGPUTextureFormat_R8Snorm:
    case WGPUTextureFormat_R8Uint:
    case WGPUTextureFormat_R8Sint:
        result.bytes = 1;
        break;
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    case WGPUTextureFormat_R16Uint:
    case WGPUTextureFormat_R16Sint:
    case WGPUTextureFormat_R16Float:
    case WGPUTextureFormat_RG8Unorm:
    case WGPUTextureFormat_RG8Snorm:
    case WGPUTextureFormat_RG8Uint:
    case WGPUTextureFormat_RG8Sint:
        result.bytes = 2;
        break;
    case WGPUTextureFormat_RGBA8Unorm:
    case WGPUTextureFormat_RGBA8UnormSrgb:
    case WGPUTextureFormat_RGBA8Snorm:
    case WGPUTextureFormat_RGBA8Uint:
    case WGPUTextureFormat_RGBA8Sint:
    case WGPUTextureFormat_BGRA8Unorm:
    case WGPUTextureFormat_BGRA8UnormSrgb:
    case WGPUTextureFormat_RGB10A2Unorm:
    case WGPUTextureFormat_RG11B10Ufloat:
    case WGPUTextureFormat_R32Float:
    case WGPUTextureFormat_R32Uint:
    case WGPUTextureFormat_R32Sint:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RG16Uint:
    case WGPUTextureFormat_RG16Sint:
    case WGPUTextureFormat_RG16Float:
        break;
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RG32Uint:
    case WGPUTextureFormat_RG32Sint:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
    case WGPUTextureFormat_RGBA16Uint:
    case WGPUTextureFormat_RGBA16Sint:
    case WGPUTextureFormat_RGBA16Float:
        result.bytes = 8;
        break;
    case WGPUTextureFormat_RGBA32Float:
    case WGPUTextureFormat_RGBA32Uint:
    case WGPUTextureFormat_RGBA32Sint:
        result.bytes = 16;
        break;
    case WGPUTextureFormat_Depth16Unorm:
        result.bytes = 2;
        result.depth = true;
        break;
    case WGPUTextureFormat_Depth24Plus:
    case WGPUTextureFormat_Depth32Float:
        result.depth = true;
        break;
    case WGPUTextureFormat_Depth24PlusStencil8:
    case WGPUTextureFormat_Depth32FloatStencil8:
        result.depth = true;
        result.stencil = true;
        break;
    case WGPUTextureFormat_BC1RGBAUnorm:
    case WGPUTextureFormat_BC1RGBAUnormSrgb:
    case WGPUTextureFormat_BC4RUnorm:
        result.block_width = 4;
        result.block_height = 4;
        result.bytes = 8;
        break;
    case WGPUTextureFormat_BC2RGBAUnorm:
    case WGPUTextureFormat_BC2RGBAUnormSrgb:
    case WGPUTextureFormat_BC3RGBAUnorm:
    case WGPUTextureFormat_BC3RGBAUnormSrgb:
    case WGPUTextureFormat_BC5RGUnorm:
    case WGPUTextureFormat_BC6HRGBFloat:
    case WGPUTextureFormat_BC6HRGBUfloat:
    case WGPUTextureFormat_BC7RGBAUnorm:
    case WGPUTextureFormat_BC7RGBAUnormSrgb:
        result.block_width = 4;
        result.block_height = 4;
        result.bytes = 16;
        break;
    default:
        FakeCheck(false, "unknown texture format 0x%x", (unsigned int)format);
        exit(1);
    }
    return result;
}

static bool FakeDeviceHasFeature(WGPUDevice device, WGPUFeatureName feature)
{
    size_t i;

    for (i = 0; i < device->num_features; ++i) {
        if (device->features[i] == feature) {
            return true;
        }
    }
    return false;
}

/* Some formats don't exist without an optional feature */
static bool FakeFormatIsAvailable(WGPUDevice device, WGPUTextureFormat format, WGPUTextureDimension dimension)
{
    const bool is_3d = dimension == WGPUTextureDimension_3D;

    if (FakeFormatIsBC(format)) {
        return FakeDeviceHasFeature(device, WGPUFeatureName_TextureCompressionBC) && (!is_3d || FakeDeviceHasFeature(device, WGPUFeatureName_TextureCompressionBCSliced3D));
    } else if (FakeFormatIsASTC(format)) {
        return FakeDeviceHasFeature(device, WGPUFeatureName_TextureCompressionASTC) && (!is_3d || FakeDeviceHasFeature(device, WGPUFeatureName_TextureCompressionASTCSliced3D));
    }
    switch (format) {
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
        return FakeDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier1);
    case WGPUTextureFormat_Depth32FloatStencil8:
        return FakeDeviceHasFeature(device, WGPUFeatureName_Depth32FloatStencil8);
    default:
        return true;
    }
}

static bool FakeFormatIsRenderable(WGPUDevice device, WGPUTextureFormat format)
{
    switch (format) {
    case WGPUTextureFormat_R8Snorm:
    case WGPUTextureFormat_RG8Snorm:
    case WGPUTextureFormat_RGBA8Snorm:
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
        return FakeDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier1);
    case WGPUTextureFormat_RG11B10Ufloat:
        return FakeDeviceHasFeature(device, WGPUFeatureName_RG11B10UfloatRenderable);
    default:
        return FakeGetFormat(format).block_width == 1;
    }
}

static bool FakeFormatSupportsStorage(WGPUDevice device, WGPUTextureFormat format, WGPUStorageTextureAccess access)
{
    const bool tier1 = FakeDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier1);
    const bool tier2 = FakeDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier2);

    switch (format) {
    case WGPUTextureFormat_R32Float:
    case WGPUTextureFormat_R32Uint:
    case WGPUTextureFormat_R32Sint:
        return true;
    case WGPUTextureFormat_RGBA8Unorm:
    case WGPUTextureFormat_RGBA8Uint:
    case WGPUTextureFormat_RGBA8Sint:
    case WGPUTextureFormat_RGBA16Uint:
    case WGPUTextureFormat_RGBA16Sint:
    case WGPUTextureFormat_RGBA16Float:
    case WGPUTextureFormat_RGBA32Uint:
    case WGPUTextureFormat_RGBA32Sint:
    case WGPUTextureFormat_RGBA32Float:
        return access != WGPUStorageTextureAccess_ReadWrite || tier2;
    case WGPUTextureFormat_RGBA8Snorm:
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RG32Uint:
    case WGPUTextureFormat_RG32Sint:
        return access != WGPUStorageTextureAccess_ReadWrite;
    case WGPUTextureFormat_BGRA8Unorm:
        return access == WGPUStorageTextureAccess_WriteOnly && FakeDeviceHasFeature(device, WGPUFeatureName_BGRA8UnormStorage);
    case WGPUTextureFormat_R8Unorm:
    case WGPUTextureFormat_R8Uint:
    case WGPUTextureFormat_R8Sint:
    case WGPUTextureFormat_R16Uint:
    case WGPUTextureFormat_R16Sint:
    case WGPUTextureFormat_R16Float:
        return access != WGPUStorageTextureAccess_ReadWrite ? tier1 : tier2;
    case WGPUTextureFormat_R8Snorm:
    case WGPUTextureFormat_RG8Unorm:
    case WGPUTextureFormat_RG8Snorm:
    case WGPUTextureFormat_RG8Uint:
    case WGPUTextureFormat_RG8Sint:
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RG16Uint:
    case WGPUTextureFormat_RG16Sint:
    case WGPUTextureFormat_RG16Float:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
    case WGPUTextureFormat_RGB10A2Unorm:
    case WGPUTextureFormat_RG11B10Ufloat:
        return access != WGPUStorageTextureAccess_ReadWrite && tier1;
    default:
        return false;
    }
}

/* Textures */

static WGPUExtent3D FakeMipSize(WGPUTexture texture, uint32_t mip)
{
    WGPUExtent3D result = texture->desc.size;

    result.width = SDL_max(result.width >> mip, 1);
    result.height = SDL_max(result.height >> mip, 1);
    if (texture->desc.dimension == WGPUTextureDimension_3D) {
        result.depthOrArrayLayers = SDL_max(result.depthOrArrayLayers >> mip, 1);
    }
    return result;
}

/* In blocks, including those that are only partly inside */
static WGPUExtent3D FakeMipBlocks(WGPUTexture texture, uint32_t mip)
{
    const FakeFormat format = FakeGetFormat(texture->desc.format);
    WGPUExtent3D result = FakeMipSize(texture, mip);

    result.width = (result.width + format.block_width - 1) / format.block_width;
    result.height = (result.height + format.block_height - 1) / format.block_height;
    return result;
}

/* x and y are in blocks */
static Uint8 *FakeTexel(WGPUTexture texture, uint32_t mip, uint32_t x, uint32_t y, uint32_t z)
{
    const WGPUExtent3D blocks = FakeMipBlocks(texture, mip);

    return texture->data[mip] + (((size_t)z * blocks.height + y) * blocks.width + x) * FakeGetFormat(texture->desc.format).bytes;
}

WGPUTexture wgpuDeviceCreateTexture(WGPUDevice device, const WGPUTextureDescriptor *descriptor)
{
    const FakeFormat format = FakeGetFormat(descriptor->format);
    const uint32_t max_size = SDL_max(SDL_max(descriptor->size.width, descriptor->size.height), descriptor->dimension == WGPUTextureDimension_3D ? descriptor->size.depthOrArrayLayers : 1);
    WGPUTexture texture = (WGPUTexture)FakeCreate(FAKE_TEXTURE, sizeof(*texture));
    uint32_t mip;

    FakeUse(device, FAKE_DEVICE);
    texture->desc = *descriptor;
    texture->desc.label.data = NULL;

    if (!FakeCheck(descriptor->size.width && descriptor->size.height && descriptor->size.depthOrArrayLayers, "the texture is empty") ||
        !FakeCheck(descriptor->mipLevelCount >= 1 && descriptor->mipLevelCount <= FAKE_MAX_MIPS && (max_size >> (descriptor->mipLevelCount - 1)) > 0, "%u mip levels are too many", (unsigned int)descriptor->mipLevelCount)) {
        exit(1);
    }
    FakeCheck(descriptor->size.width % format.block_width == 0 && descriptor->size.height % format.block_height == 0, "the texture size is not a multiple of the block size");
    FakeCheck(descriptor->sampleCount == 1 || (descriptor->sampleCount == 4 && descriptor->mipLevelCount == 1), "the sample count is %u", (unsigned int)descriptor->sampleCount);
    FakeCheck(descriptor->usage != 0, "the texture has no usage");
    FakeCheck(FakeFormatIsAvailable(device, descriptor->format, descriptor->dimension), "format 0x%x needs a feature that the device doesn't have", (unsigned int)descriptor->format);
    FakeCheck(!format.depth || descriptor->dimension == WGPUTextureDimension_2D, "a depth texture must be 2D");
    if (descriptor->usage & WGPUTextureUsage_RenderAttachment) {
        FakeCheck(FakeFormatIsRenderable(device, descriptor->format), "format 0x%x is not renderable", (unsigned int)descriptor->format);
    }
    if (descriptor->usage & WGPUTextureUsage_StorageBinding) {
        FakeCheck(FakeFormatSupportsStorage(device, descriptor->format, WGPUStorageTextureAccess_WriteOnly), "format 0x%x has no storage usage", (unsigned int)descriptor->format);
        FakeCheck(descriptor->sampleCount == 1, "a multisample texture has no storage usage");
    }

    for (mip = 0; mip < descriptor->mipLevelCount; ++mip) {
        const WGPUExtent3D blocks = FakeMipBlocks(texture, mip);
        texture->data[mip] = (Uint8 *)FakeAlloc((size_t)blocks.width * blocks.height * blocks.depthOrArrayLayers * format.bytes);
    }
    return texture;
}

uint32_t wgpuTextureGetWidth(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.size.width;
}

uint32_t wgpuTextureGetHeight(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.size.height;
}

uint32_t wgpuTextureGetDepthOrArrayLayers(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.size.depthOrArrayLayers;
}

uint32_t wgpuTextureGetMipLevelCount(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.mipLevelCount;
}

WGPUTextureFormat wgpuTextureGetFormat(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.format;
}

WGPUTextureUsage wgpuTextureGetUsage(WGPUTexture texture)
{
    FakeUse(texture, FAKE_TEXTURE);
    return texture->desc.usage;
}

void wgpuTextureRelease(WGPUTexture texture)
{
    FakeRelease(texture, FAKE_TEXTURE);
}

/* The format of a view that has only one aspect of a texture */
static WGPUTextureFormat FakeAspectFormat(WGPUTextureFormat format, WGPUTextureAspect aspect)
{
    if (aspect == WGPUTextureAspect_DepthOnly && format == WGPUTextureFormat_Depth24PlusStencil8) {
        return WGPUTextureFormat_Depth24Plus;
    } else if (aspect == WGPUTextureAspect_DepthOnly && format == WGPUTextureFormat_Depth32FloatStencil8) {
        return WGPUTextureFormat_Depth32Float;
    } else if (aspect == WGPUTextureAspect_StencilOnly && FakeGetFormat(format).stencil) {
        return WGPUTextureFormat_Stencil8;
    }
    return format;
}

WGPUTextureView wgpuTextureCreateView(WGPUTexture texture, const WGPUTextureViewDescriptor *descriptor)
{
    WGPUTextureView view = (WGPUTextureView)FakeCreate(FAKE_TEXTURE_VIEW, sizeof(*view));
    const uint32_t num_layers = texture->desc.dimension == WGPUTextureDimension_3D ? 1 : texture->desc.size.depthOrArrayLayers;
    WGPUTextureViewDescriptor default_desc;
    bool valid;

    FakeUse(texture, FAKE_TEXTURE);
    FakeKeep(view, texture);
    view->texture = texture;
    if (!descriptor) {
        SDL_zero(default_desc);
        default_desc.format = texture->desc.format;
        if (texture->desc.dimension == WGPUTextureDimension_3D) {
            default_desc.dimension = WGPUTextureViewDimension_3D;
        } else if (num_layers > 1) {
            default_desc.dimension = WGPUTextureViewDimension_2DArray;
        } else {
            default_desc.dimension = WGPUTextureViewDimension_2D;
        }
        default_desc.baseMipLevel = 0;
        default_desc.mipLevelCount = texture->desc.mipLevelCount;
        default_desc.baseArrayLayer = 0;
        default_desc.arrayLayerCount = num_layers;
        default_desc.aspect = WGPUTextureAspect_All;
        default_desc.usage = texture->desc.usage;
        descriptor = &default_desc;
    }
    view->desc = *descriptor;

    FakeCheck(descriptor->format == FakeAspectFormat(texture->desc.format, descriptor->aspect), "the view has another format than its texture");
    FakeCheck(descriptor->aspect != WGPUTextureAspect_DepthOnly || FakeGetFormat(texture->desc.format).depth, "the texture has no depth");
    FakeCheck(descriptor->aspect != WGPUTextureAspect_StencilOnly || FakeGetFormat(texture->desc.format).stencil, "the texture has no stencil");
    FakeCheck((descriptor->usage & ~texture->desc.usage) == 0, "the view has a usage that its texture doesn't have");
    FakeCheck(descriptor->mipLevelCount >= 1 && (uint64_t)descriptor->baseMipLevel + descriptor->mipLevelCount <= texture->desc.mipLevelCount,
               "a view of mip levels %u + %u, but the texture has %u", (unsigned int)descriptor->baseMipLevel, (unsigned int)descriptor->mipLevelCount, (unsigned int)texture->desc.mipLevelCount);
    FakeCheck(descriptor->arrayLayerCount >= 1 && (uint64_t)descriptor->baseArrayLayer + descriptor->arrayLayerCount <= num_layers,
               "a view of layers %u + %u, but the texture has %u", (unsigned int)descriptor->baseArrayLayer, (unsigned int)descriptor->arrayLayerCount, (unsigned int)num_layers);

    switch (descriptor->dimension) {
    case WGPUTextureViewDimension_2D:
        valid = texture->desc.dimension == WGPUTextureDimension_2D && descriptor->arrayLayerCount == 1;
        break;
    case WGPUTextureViewDimension_2DArray:
        valid = texture->desc.dimension == WGPUTextureDimension_2D;
        break;
    case WGPUTextureViewDimension_Cube:
        valid = texture->desc.dimension == WGPUTextureDimension_2D && descriptor->arrayLayerCount == 6;
        break;
    case WGPUTextureViewDimension_CubeArray:
        valid = texture->desc.dimension == WGPUTextureDimension_2D && descriptor->arrayLayerCount % 6 == 0;
        break;
    case WGPUTextureViewDimension_3D:
        valid = texture->desc.dimension == WGPUTextureDimension_3D && descriptor->arrayLayerCount == 1;
        break;
    default:
        valid = false;
        break;
    }
    FakeCheck(valid, "view dimension %d doesn't match the texture", (int)descriptor->dimension);
    return view;
}

void wgpuTextureViewRelease(WGPUTextureView view)
{
    FakeRelease(view, FAKE_TEXTURE_VIEW);
}

/* Instance, adapter and device */

static WGPUFuture FakeAddFuture(const FakeFuture *future)
{
    WGPUFuture result;

    fake.futures = (FakeFuture *)FakeGrow(fake.futures, fake.num_futures, &fake.max_futures, sizeof(*fake.futures));
    fake.futures[fake.num_futures] = *future;
    result.id = (uint64_t)++fake.num_futures;
    return result;
}

static bool FakeFails(const char *function)
{
    return fake.failing_function && strcmp(fake.failing_function, function) == 0;
}

WGPUInstance wgpuCreateInstance(const WGPUInstanceDescriptor *descriptor)
{
    (void)descriptor;
    if (FakeFails("wgpuCreateInstance")) {
        return NULL;
    }
    return (WGPUInstance)FakeCreate(FAKE_INSTANCE, sizeof(struct WGPUInstanceImpl));
}

void wgpuInstanceRelease(WGPUInstance instance)
{
    FakeRelease(instance, FAKE_INSTANCE);
}

WGPUFuture wgpuInstanceRequestAdapter(WGPUInstance instance, const WGPURequestAdapterOptions *options, WGPURequestAdapterCallbackInfo callback)
{
    FakeFuture future;

    FakeUse(instance, FAKE_INSTANCE);
    memset(&future, 0, sizeof(future));
    if (!FakeFails("wgpuInstanceRequestAdapter")) {
        future.adapter = (WGPUAdapter)FakeCreate(FAKE_ADAPTER, sizeof(struct WGPUAdapterImpl));
        future.adapter->power_preference = options->powerPreference;
    }
    future.request_adapter = callback;
    return FakeAddFuture(&future);
}

WGPUBool wgpuAdapterHasFeature(WGPUAdapter adapter, WGPUFeatureName feature)
{
    size_t i;

    FakeUse(adapter, FAKE_ADAPTER);
    if (fake.weak_adapter != WGPUPowerPreference_Undefined && fake.weak_adapter != adapter->power_preference) {
        return true;
    }
    for (i = 0; i < fake.num_missing_features; ++i) {
        if (fake.missing_features[i] == feature) {
            return false;
        }
    }
    return true;
}

WGPUStatus wgpuAdapterGetInfo(WGPUAdapter adapter, WGPUAdapterInfo *info)
{
    FakeUse(adapter, FAKE_ADAPTER);
    info->device.data = "Fake device";
    info->device.length = WGPU_STRLEN;
    return WGPUStatus_Success;
}

void wgpuAdapterInfoFreeMembers(WGPUAdapterInfo info)
{
    (void)info;
}

WGPUFuture wgpuAdapterRequestDevice(WGPUAdapter adapter, const WGPUDeviceDescriptor *descriptor, WGPURequestDeviceCallbackInfo callback)
{
    WGPUDevice device = NULL;
    FakeFuture future;
    size_t i;

    FakeUse(adapter, FAKE_ADAPTER);
    if (!FakeFails("wgpuAdapterRequestDevice")) {
        device = (WGPUDevice)FakeCreate(FAKE_DEVICE, sizeof(*device));
        for (i = 0; i < descriptor->requiredFeatureCount; ++i) {
            FakeCheck(wgpuAdapterHasFeature(adapter, descriptor->requiredFeatures[i]), "the adapter has no feature 0x%x", (unsigned int)descriptor->requiredFeatures[i]);
            device->features[device->num_features++] = descriptor->requiredFeatures[i];
        }
    }

    memset(&future, 0, sizeof(future));
    future.device = device;
    future.request_device = callback;
    return FakeAddFuture(&future);
}

void wgpuAdapterRelease(WGPUAdapter adapter)
{
    FakeRelease(adapter, FAKE_ADAPTER);
}

WGPUBool wgpuDeviceHasFeature(WGPUDevice device, WGPUFeatureName feature)
{
    FakeUse(device, FAKE_DEVICE);
    return FakeDeviceHasFeature(device, feature);
}

WGPUQueue wgpuDeviceGetQueue(WGPUDevice device)
{
    FakeUse(device, FAKE_DEVICE);
    return (WGPUQueue)FakeCreate(FAKE_QUEUE, sizeof(struct WGPUQueueImpl));
}

void wgpuDeviceRelease(WGPUDevice device)
{
    FakeRelease(device, FAKE_DEVICE);
}

void wgpuQueueRelease(WGPUQueue queue)
{
    FakeRelease(queue, FAKE_QUEUE);
}

WGPUWaitStatus wgpuInstanceWaitAny(WGPUInstance instance, size_t count, WGPUFutureWaitInfo *infos, uint64_t timeout)
{
    const WGPUStringView message = { "", 0 };
    bool any = false;
    size_t i;

    FakeUse(instance, FAKE_INSTANCE);
    FakeCheck(timeout == 0, "timed waits need a feature");
    if (fake.hold_queue > 0) {
        --fake.hold_queue;
    }
    if (fake.hold_queue == 0) {
        fake.finished_submission = fake.num_submissions;
    }

    for (i = 0; i < count; ++i) {
        FakeFuture *future;

        if (!FakeCheck(infos[i].future.id >= 1 && infos[i].future.id <= (uint64_t)fake.num_futures, "not a future")) {
            continue;
        }
        future = &fake.futures[infos[i].future.id - 1];
        if (!future->done && future->submission <= fake.finished_submission) {
            const FakeFuture copy = *future;

            future->done = true;
            if (copy.map_buffer) {
                copy.map_buffer->map_state = WGPUBufferMapState_Mapped;
                copy.map.callback(WGPUMapAsyncStatus_Success, message, copy.map.userdata1, copy.map.userdata2);
            } else if (copy.request_adapter.callback) {
                copy.request_adapter.callback(copy.adapter ? WGPURequestAdapterStatus_Success : WGPURequestAdapterStatus_Unavailable, copy.adapter, message, copy.request_adapter.userdata1, copy.request_adapter.userdata2);
            } else if (copy.request_device.callback) {
                copy.request_device.callback(copy.device ? WGPURequestDeviceStatus_Success : WGPURequestDeviceStatus_Error, copy.device, message, copy.request_device.userdata1, copy.request_device.userdata2);
            } else {
                copy.work_done.callback(WGPUQueueWorkDoneStatus_Success, message, copy.work_done.userdata1, copy.work_done.userdata2);
            }
        }
        infos[i].completed = fake.futures[infos[i].future.id - 1].done;
        any = any || infos[i].completed;
    }
    return any ? WGPUWaitStatus_Success : WGPUWaitStatus_TimedOut;
}

/* Buffers */

WGPUBuffer wgpuDeviceCreateBuffer(WGPUDevice device, const WGPUBufferDescriptor *descriptor)
{
    WGPUBuffer buffer = (WGPUBuffer)FakeCreate(FAKE_BUFFER, sizeof(*buffer));

    FakeUse(device, FAKE_DEVICE);
    buffer->size = descriptor->size;
    buffer->usage = descriptor->usage;
    buffer->data = (Uint8 *)FakeAlloc((size_t)descriptor->size);
    buffer->map_state = WGPUBufferMapState_Unmapped;
    FakeCheck(descriptor->usage != 0, "the buffer has no usage");
    if (descriptor->usage & WGPUBufferUsage_MapRead) {
        FakeCheck((descriptor->usage & ~(WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst)) == 0, "MapRead with another usage than CopyDst");
    }
    if (descriptor->usage & WGPUBufferUsage_MapWrite) {
        FakeCheck((descriptor->usage & ~(WGPUBufferUsage_MapWrite | WGPUBufferUsage_CopySrc)) == 0, "MapWrite with another usage than CopySrc");
    }
    return buffer;
}

void wgpuBufferRelease(WGPUBuffer buffer)
{
    FakeRelease(buffer, FAKE_BUFFER);
}

WGPUFuture wgpuBufferMapAsync(WGPUBuffer buffer, WGPUMapMode mode, size_t offset, size_t size, WGPUBufferMapCallbackInfo callback)
{
    FakeFuture future;

    FakeUse(buffer, FAKE_BUFFER);
    FakeCheck((buffer->usage & (mode == WGPUMapMode_Read ? WGPUBufferUsage_MapRead : WGPUBufferUsage_MapWrite)) != 0, "the buffer can't be mapped for that");
    FakeCheck(buffer->map_state == WGPUBufferMapState_Unmapped, "the buffer is mapped already");
    FakeCheck(offset % 8 == 0 && size % 4 == 0 && (uint64_t)offset + size <= buffer->size, "can't map this range");

    buffer->map_state = WGPUBufferMapState_Pending;
    memset(&future, 0, sizeof(future));
    future.submission = buffer->last_submission;
    future.map_buffer = buffer;
    future.map = callback;
    return FakeAddFuture(&future);
}

void *wgpuBufferGetMappedRange(WGPUBuffer buffer, size_t offset, size_t size)
{
    FakeUse(buffer, FAKE_BUFFER);
    if (!FakeCheck(buffer->map_state == WGPUBufferMapState_Mapped, "the buffer is not mapped") ||
        !FakeCheck(offset % 8 == 0 && size % 4 == 0 && (uint64_t)offset + size <= buffer->size, "this range is not mapped")) {
        return NULL;
    }
    return buffer->data + offset;
}

const void *wgpuBufferGetConstMappedRange(WGPUBuffer buffer, size_t offset, size_t size)
{
    return wgpuBufferGetMappedRange(buffer, offset, size);
}

void wgpuBufferUnmap(WGPUBuffer buffer)
{
    FakeUse(buffer, FAKE_BUFFER);
    buffer->map_state = WGPUBufferMapState_Unmapped;
}

static bool FakeCheckBufferRange(WGPUBuffer buffer, WGPUBufferUsage usage, uint64_t offset, uint64_t size)
{
    FakeUse(buffer, FAKE_BUFFER);
    FakeCheck((buffer->usage & usage) == usage, "the buffer has usage 0x%x, not 0x%x", (unsigned int)buffer->usage, (unsigned int)usage);
    return FakeCheck(offset <= buffer->size && size <= buffer->size - offset, "range %u + %u is outside of a buffer of %u bytes",
                      (unsigned int)offset, (unsigned int)size, (unsigned int)buffer->size);
}

void wgpuQueueWriteBuffer(WGPUQueue queue, WGPUBuffer buffer, uint64_t offset, const void *data, size_t size)
{
    FakeUse(queue, FAKE_QUEUE);
    if (FakeCheck(offset % 4 == 0 && size % 4 == 0, "write of range %u + %u, which are no multiples of 4", (unsigned int)offset, (unsigned int)size) &&
        FakeCheckBufferRange(buffer, WGPUBufferUsage_CopyDst, offset, size) &&
        FakeCheck(buffer->map_state == WGPUBufferMapState_Unmapped, "write to a mapped buffer") && size) {
        memcpy(buffer->data + offset, data, size);
    }
}

/* Samplers and shaders */

WGPUSampler wgpuDeviceCreateSampler(WGPUDevice device, const WGPUSamplerDescriptor *descriptor)
{
    WGPUSampler sampler = (WGPUSampler)FakeCreate(FAKE_SAMPLER, sizeof(*sampler));

    FakeUse(device, FAKE_DEVICE);
    sampler->filtering = descriptor->magFilter == WGPUFilterMode_Linear || descriptor->minFilter == WGPUFilterMode_Linear || descriptor->mipmapFilter == WGPUMipmapFilterMode_Linear;
    return sampler;
}

void wgpuSamplerRelease(WGPUSampler sampler)
{
    FakeRelease(sampler, FAKE_SAMPLER);
}

WGPUShaderModule wgpuDeviceCreateShaderModule(WGPUDevice device, const WGPUShaderModuleDescriptor *descriptor)
{
    WGPUShaderModule module = (WGPUShaderModule)FakeCreate(FAKE_SHADER_MODULE, sizeof(*module));
    const WGPUShaderSourceWGSL *source = (const WGPUShaderSourceWGSL *)descriptor->nextInChain;

    FakeUse(device, FAKE_DEVICE);
    if (FakeCheck(source && source->chain.sType == WGPUSType_ShaderSourceWGSL, "the shader module has no source")) {
        module->code_size = source->code.length;
        module->code = (char *)FakeCopy(source->code.data, source->code.length);
    }
    return module;
}

void wgpuShaderModuleRelease(WGPUShaderModule module)
{
    FakeRelease(module, FAKE_SHADER_MODULE);
}

/* Bind groups */

static bool FakeIsBuffer(const WGPUBindGroupLayoutEntry *entry)
{
    return entry->buffer.type != WGPUBufferBindingType_BindingNotUsed;
}

static bool FakeIsSampler(const WGPUBindGroupLayoutEntry *entry)
{
    return entry->sampler.type != WGPUSamplerBindingType_BindingNotUsed;
}

static bool FakeIsTexture(const WGPUBindGroupLayoutEntry *entry)
{
    return entry->texture.sampleType != WGPUTextureSampleType_BindingNotUsed;
}

static bool FakeIsStorageTexture(const WGPUBindGroupLayoutEntry *entry)
{
    return entry->storageTexture.access != WGPUStorageTextureAccess_BindingNotUsed;
}

static bool FakeIsWritable(const WGPUBindGroupLayoutEntry *entry)
{
    return (FakeIsBuffer(entry) && entry->buffer.type == WGPUBufferBindingType_Storage) ||
           (FakeIsStorageTexture(entry) && entry->storageTexture.access != WGPUStorageTextureAccess_ReadOnly);
}

WGPUBindGroupLayout wgpuDeviceCreateBindGroupLayout(WGPUDevice device, const WGPUBindGroupLayoutDescriptor *descriptor)
{
    WGPUBindGroupLayout layout = (WGPUBindGroupLayout)FakeCreate(FAKE_BIND_GROUP_LAYOUT, sizeof(*layout));
    int num_storage_buffers = 0;
    int num_storage_textures = 0;
    size_t i, j;

    FakeUse(device, FAKE_DEVICE);
    layout->num_entries = descriptor->entryCount;
    layout->entries = (WGPUBindGroupLayoutEntry *)FakeCopy(descriptor->entries, descriptor->entryCount * sizeof(*descriptor->entries));

    for (i = 0; i < layout->num_entries; ++i) {
        const WGPUBindGroupLayoutEntry *entry = &layout->entries[i];

        for (j = 0; j < i; ++j) {
            FakeCheck(layout->entries[j].binding != entry->binding, "binding %u is in the layout twice", (unsigned int)entry->binding);
        }
        FakeCheck(FakeIsBuffer(entry) + FakeIsSampler(entry) + FakeIsTexture(entry) + FakeIsStorageTexture(entry) == 1, "binding %u has not exactly one type", (unsigned int)entry->binding);
        FakeCheck(!FakeIsWritable(entry) || !(entry->visibility & WGPUShaderStage_Vertex), "binding %u is writable storage in a vertex shader", (unsigned int)entry->binding);
        if (FakeIsBuffer(entry) && entry->buffer.type != WGPUBufferBindingType_Uniform) {
            ++num_storage_buffers;
        }
        if (FakeIsStorageTexture(entry)) {
            ++num_storage_textures;
            FakeCheck(entry->storageTexture.viewDimension != WGPUTextureViewDimension_Cube && entry->storageTexture.viewDimension != WGPUTextureViewDimension_CubeArray, "binding %u is a cube, which can't be a storage texture", (unsigned int)entry->binding);
            FakeCheck(FakeFormatSupportsStorage(device, entry->storageTexture.format, entry->storageTexture.access),
                       "format 0x%x doesn't support storage access %d", (unsigned int)entry->storageTexture.format, (int)entry->storageTexture.access);
        }
    }
    if (!fake.no_storage_limits) {
        FakeCheck(num_storage_buffers <= 8 && num_storage_textures <= 4, "%d storage buffers and %d storage textures are too many", num_storage_buffers, num_storage_textures);
    }
    return layout;
}

void wgpuBindGroupLayoutRelease(WGPUBindGroupLayout layout)
{
    FakeRelease(layout, FAKE_BIND_GROUP_LAYOUT);
}

static bool FakeLayoutsAreEqual(WGPUBindGroupLayout a, WGPUBindGroupLayout b)
{
    size_t i;

    if (a->num_entries != b->num_entries) {
        return false;
    }
    for (i = 0; i < a->num_entries; ++i) {
        const WGPUBindGroupLayoutEntry *x = &a->entries[i];
        const WGPUBindGroupLayoutEntry *y = &b->entries[i];

        if (x->binding != y->binding || x->visibility != y->visibility ||
            x->buffer.type != y->buffer.type || x->buffer.hasDynamicOffset != y->buffer.hasDynamicOffset ||
            x->sampler.type != y->sampler.type ||
            x->texture.sampleType != y->texture.sampleType || x->texture.viewDimension != y->texture.viewDimension || x->texture.multisampled != y->texture.multisampled ||
            x->storageTexture.access != y->storageTexture.access || x->storageTexture.format != y->storageTexture.format || x->storageTexture.viewDimension != y->storageTexture.viewDimension) {
            return false;
        }
    }
    return true;
}

static bool FakeFormatIsFilterable(WGPUDevice device, WGPUTextureFormat format)
{
    switch (format) {
    case WGPUTextureFormat_R32Float:
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RGBA32Float:
        return FakeDeviceHasFeature(device, WGPUFeatureName_Float32Filterable);
    default:
        return !FakeGetFormat(format).depth;
    }
}

static void FakeCheckBinding(WGPUDevice device, const WGPUBindGroupLayoutEntry *layout, const WGPUBindGroupEntry *entry)
{
    const unsigned int binding = (unsigned int)entry->binding;

    if (FakeIsBuffer(layout)) {
        if (FakeCheck(entry->buffer != NULL, "binding %u needs a buffer", binding)) {
            const uint64_t size = entry->size == WGPU_WHOLE_SIZE ? entry->buffer->size - entry->offset : entry->size;
            FakeCheckBufferRange(entry->buffer, layout->buffer.type == WGPUBufferBindingType_Uniform ? WGPUBufferUsage_Uniform : WGPUBufferUsage_Storage, entry->offset, size);
        }
    } else if (FakeIsSampler(layout)) {
        if (FakeCheck(entry->sampler != NULL, "binding %u needs a sampler", binding)) {
            FakeUse(entry->sampler, FAKE_SAMPLER);
            FakeCheck(!entry->sampler->filtering || layout->sampler.type == WGPUSamplerBindingType_Filtering, "binding %u needs a sampler that doesn't filter", binding);
        }
    } else if (FakeCheck(entry->textureView != NULL, "binding %u needs a texture view", binding)) {
        const WGPUTextureViewDescriptor *view = &entry->textureView->desc;
        const WGPUTextureDescriptor *texture = &entry->textureView->texture->desc;

        FakeUse(entry->textureView, FAKE_TEXTURE_VIEW);
        if (FakeIsTexture(layout)) {
            FakeCheck((view->usage & WGPUTextureUsage_TextureBinding) != 0, "the texture of binding %u can't be sampled", binding);
            FakeCheck(view->dimension == layout->texture.viewDimension, "the view of binding %u has the wrong dimension", binding);
            FakeCheck((texture->sampleCount > 1) == (layout->texture.multisampled != 0), "the texture of binding %u has the wrong sample count", binding);
            FakeCheck(!FakeGetFormat(view->format).stencil, "the view of binding %u has both depth and stencil", binding);
            FakeCheck(layout->texture.sampleType != WGPUTextureSampleType_Float || FakeFormatIsFilterable(device, texture->format), "the texture of binding %u can't be filtered", binding);
        } else {
            FakeCheck((view->usage & WGPUTextureUsage_StorageBinding) != 0, "the texture of binding %u is no storage texture", binding);
            FakeCheck(view->dimension == layout->storageTexture.viewDimension, "the view of binding %u has the wrong dimension", binding);
            FakeCheck(view->format == layout->storageTexture.format, "the view of binding %u has the wrong format", binding);
            FakeCheck(view->mipLevelCount == 1, "the view of binding %u has %u mip levels", binding, (unsigned int)view->mipLevelCount);
        }
    }
}

WGPUBindGroup wgpuDeviceCreateBindGroup(WGPUDevice device, const WGPUBindGroupDescriptor *descriptor)
{
    WGPUBindGroup group = (WGPUBindGroup)FakeCreate(FAKE_BIND_GROUP, sizeof(*group));
    size_t i, j;

    FakeUse(device, FAKE_DEVICE);
    FakeUse(descriptor->layout, FAKE_BIND_GROUP_LAYOUT);
    FakeKeep(group, descriptor->layout);
    group->layout = descriptor->layout;
    group->num_entries = descriptor->entryCount;
    group->entries = (WGPUBindGroupEntry *)FakeCopy(descriptor->entries, descriptor->entryCount * sizeof(*descriptor->entries));

    FakeCheck(group->num_entries == group->layout->num_entries, "%u entries for a layout with %u", (unsigned int)group->num_entries, (unsigned int)group->layout->num_entries);
    for (i = 0; i < group->num_entries; ++i) {
        const WGPUBindGroupEntry *entry = &group->entries[i];
        const WGPUBindGroupLayoutEntry *layout = NULL;

        for (j = 0; j < group->layout->num_entries; ++j) {
            if (group->layout->entries[j].binding == entry->binding) {
                layout = &group->layout->entries[j];
            }
        }
        if (FakeCheck(layout != NULL, "binding %u is not in the layout", (unsigned int)entry->binding)) {
            FakeCheckBinding(device, layout, entry);
        }
        if (entry->buffer) {
            FakeKeep(group, entry->buffer);
        }
        if (entry->sampler) {
            FakeKeep(group, entry->sampler);
        }
        if (entry->textureView) {
            FakeKeep(group, entry->textureView);
        }
    }
    return group;
}

void wgpuBindGroupRelease(WGPUBindGroup group)
{
    FakeRelease(group, FAKE_BIND_GROUP);
}

/* Pipelines */

WGPUPipelineLayout wgpuDeviceCreatePipelineLayout(WGPUDevice device, const WGPUPipelineLayoutDescriptor *descriptor)
{
    WGPUPipelineLayout layout = (WGPUPipelineLayout)FakeCreate(FAKE_PIPELINE_LAYOUT, sizeof(*layout));
    size_t i;

    FakeUse(device, FAKE_DEVICE);
    if (FakeCheck(descriptor->bindGroupLayoutCount <= FAKE_MAX_GROUPS, "too many bind groups")) {
        layout->num_groups = descriptor->bindGroupLayoutCount;
        for (i = 0; i < layout->num_groups; ++i) {
            FakeUse(descriptor->bindGroupLayouts[i], FAKE_BIND_GROUP_LAYOUT);
            layout->groups[i] = descriptor->bindGroupLayouts[i];
            FakeKeep(layout, layout->groups[i]);
        }
    }
    return layout;
}

void wgpuPipelineLayoutRelease(WGPUPipelineLayout layout)
{
    FakeRelease(layout, FAKE_PIPELINE_LAYOUT);
}

static bool FakeIsStrip(WGPURenderPipeline pipeline)
{
    return pipeline->primitive.topology == WGPUPrimitiveTopology_TriangleStrip || pipeline->primitive.topology == WGPUPrimitiveTopology_LineStrip;
}

WGPURenderPipeline wgpuDeviceCreateRenderPipeline(WGPUDevice device, const WGPURenderPipelineDescriptor *descriptor)
{
    WGPURenderPipeline pipeline = (WGPURenderPipeline)FakeCreate(FAKE_RENDER_PIPELINE, sizeof(*pipeline));
    size_t i;

    FakeUse(device, FAKE_DEVICE);
    FakeUse(descriptor->layout, FAKE_PIPELINE_LAYOUT);
    FakeUse(descriptor->vertex.module, FAKE_SHADER_MODULE);
    FakeKeep(pipeline, descriptor->layout);
    FakeKeep(pipeline, descriptor->vertex.module);
    pipeline->layout = descriptor->layout;
    pipeline->primitive = descriptor->primitive;
    FakeCheck(FakeIsStrip(pipeline) || descriptor->primitive.stripIndexFormat == WGPUIndexFormat_Undefined, "only strips have an index format");
    pipeline->sample_count = descriptor->multisample.count;
    pipeline->num_vertex_buffers = descriptor->vertex.bufferCount;
    if (descriptor->depthStencil) {
        pipeline->depth_stencil = *descriptor->depthStencil;
        FakeCheck(FakeGetFormat(pipeline->depth_stencil.format).depth, "format 0x%x has no depth", (unsigned int)pipeline->depth_stencil.format);
        FakeCheck(pipeline->depth_stencil.depthWriteEnabled != WGPUOptionalBool_Undefined && pipeline->depth_stencil.depthCompare != WGPUCompareFunction_Undefined, "the depth state is incomplete");
        if (descriptor->primitive.topology != WGPUPrimitiveTopology_TriangleList && descriptor->primitive.topology != WGPUPrimitiveTopology_TriangleStrip) {
            FakeCheck(pipeline->depth_stencil.depthBias == 0 && pipeline->depth_stencil.depthBiasSlopeScale == 0.0f && pipeline->depth_stencil.depthBiasClamp == 0.0f, "lines and points can't have a depth bias");
        }
    }
    if (descriptor->fragment) {
        FakeUse(descriptor->fragment->module, FAKE_SHADER_MODULE);
        FakeKeep(pipeline, descriptor->fragment->module);
        if (FakeCheck(descriptor->fragment->targetCount <= FAKE_MAX_COLORS, "too many color targets")) {
            pipeline->num_colors = descriptor->fragment->targetCount;
            for (i = 0; i < pipeline->num_colors; ++i) {
                pipeline->color_formats[i] = descriptor->fragment->targets[i].format;
            }
        }
    }
    return pipeline;
}

void wgpuRenderPipelineRelease(WGPURenderPipeline pipeline)
{
    FakeRelease(pipeline, FAKE_RENDER_PIPELINE);
}

WGPUComputePipeline wgpuDeviceCreateComputePipeline(WGPUDevice device, const WGPUComputePipelineDescriptor *descriptor)
{
    WGPUComputePipeline pipeline = (WGPUComputePipeline)FakeCreate(FAKE_COMPUTE_PIPELINE, sizeof(*pipeline));

    FakeUse(device, FAKE_DEVICE);
    FakeUse(descriptor->layout, FAKE_PIPELINE_LAYOUT);
    FakeUse(descriptor->compute.module, FAKE_SHADER_MODULE);
    FakeKeep(pipeline, descriptor->layout);
    FakeKeep(pipeline, descriptor->compute.module);
    pipeline->layout = descriptor->layout;
    pipeline->module = descriptor->compute.module;
    return pipeline;
}

void wgpuComputePipelineRelease(WGPUComputePipeline pipeline)
{
    FakeRelease(pipeline, FAKE_COMPUTE_PIPELINE);
}

WGPUQuerySet wgpuDeviceCreateQuerySet(WGPUDevice device, const WGPUQuerySetDescriptor *descriptor)
{
    WGPUQuerySet query_set = (WGPUQuerySet)FakeCreate(FAKE_QUERY_SET, sizeof(*query_set));

    FakeUse(device, FAKE_DEVICE);
    FakeCheck(descriptor->type == WGPUQueryType_Occlusion || FakeDeviceHasFeature(device, WGPUFeatureName_TimestampQuery), "the device has no timestamps");
    query_set->type = descriptor->type;
    query_set->count = descriptor->count;
    query_set->values = (uint64_t *)FakeAlloc(descriptor->count * sizeof(*query_set->values));
    return query_set;
}

void wgpuQuerySetRelease(WGPUQuerySet query_set)
{
    FakeRelease(query_set, FAKE_QUERY_SET);
}

/* Command encoders */

WGPUCommandEncoder wgpuDeviceCreateCommandEncoder(WGPUDevice device, const WGPUCommandEncoderDescriptor *descriptor)
{
    (void)descriptor;
    FakeUse(device, FAKE_DEVICE);
    return (WGPUCommandEncoder)FakeCreate(FAKE_COMMAND_ENCODER, sizeof(struct WGPUCommandEncoderImpl));
}

static FakeCommand *FakeAddCommand(WGPUCommandEncoder encoder, FakeCommandType type)
{
    FakeCommand *command;

    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->finished, "the command encoder is finished");
    encoder->commands = (FakeCommand *)FakeGrow(encoder->commands, encoder->num_commands, &encoder->max_commands, sizeof(*encoder->commands));
    command = &encoder->commands[encoder->num_commands++];
    memset(command, 0, sizeof(*command));
    command->type = type;
    return command;
}

/* For the commands that are not part of a pass */
static FakeCommand *FakeAddEncoderCommand(WGPUCommandEncoder encoder, FakeCommandType type)
{
    FakeCommand *command = FakeAddCommand(encoder, type);
    FakeCheck(!encoder->in_pass, "the command encoder is in a pass");
    return command;
}

void wgpuCommandEncoderClearBuffer(WGPUCommandEncoder encoder, WGPUBuffer buffer, uint64_t offset, uint64_t size)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_CLEAR_BUFFER);

    FakeCheck(offset % 4 == 0 && size % 4 == 0, "clear of range %u + %u, which are no multiples of 4", (unsigned int)offset, (unsigned int)size);
    if (!FakeCheckBufferRange(buffer, WGPUBufferUsage_CopyDst, offset, size)) {
        size = 0;
    }
    FakeKeep(encoder, buffer);
    command->dst_buffer = buffer;
    command->dst_offset = offset;
    command->size = size;
}

void wgpuCommandEncoderCopyBufferToBuffer(WGPUCommandEncoder encoder, WGPUBuffer source, uint64_t source_offset, WGPUBuffer destination, uint64_t destination_offset, uint64_t size)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_COPY_BUFFER_TO_BUFFER);

    FakeCheck(source != destination, "copy within a buffer");
    FakeCheck(source_offset % 4 == 0 && destination_offset % 4 == 0 && size % 4 == 0, "copy from %u to %u of %u bytes, which are no multiples of 4", (unsigned int)source_offset, (unsigned int)destination_offset, (unsigned int)size);
    if (!FakeCheckBufferRange(source, WGPUBufferUsage_CopySrc, source_offset, size) ||
        !FakeCheckBufferRange(destination, WGPUBufferUsage_CopyDst, destination_offset, size)) {
        size = 0;
    }
    FakeKeep(encoder, source);
    FakeKeep(encoder, destination);
    command->src_buffer = source;
    command->src_offset = source_offset;
    command->dst_buffer = destination;
    command->dst_offset = destination_offset;
    command->size = size;
}

static bool FakeCheckTextureRange(const WGPUTexelCopyTextureInfo *info, WGPUTextureUsage usage, const WGPUExtent3D *extent)
{
    WGPUTexture texture = info->texture;
    FakeFormat format;
    WGPUExtent3D blocks;

    FakeUse(texture, FAKE_TEXTURE);
    FakeCheck((texture->desc.usage & usage) == usage, "the texture has usage 0x%x, not 0x%x", (unsigned int)texture->desc.usage, (unsigned int)usage);
    if (!FakeCheck(info->mipLevel < texture->desc.mipLevelCount, "copy of mip level %u, but the texture has %u", (unsigned int)info->mipLevel, (unsigned int)texture->desc.mipLevelCount)) {
        return false;
    }

    format = FakeGetFormat(texture->desc.format);
    blocks = FakeMipBlocks(texture, info->mipLevel);
    if (!FakeCheck(info->origin.x % format.block_width == 0 && info->origin.y % format.block_height == 0 && extent->width % format.block_width == 0 && extent->height % format.block_height == 0,
                    "the copied region doesn't consist of blocks") ||
        !FakeCheck((uint64_t)info->origin.x + extent->width <= (uint64_t)blocks.width * format.block_width &&
                        (uint64_t)info->origin.y + extent->height <= (uint64_t)blocks.height * format.block_height &&
                        (uint64_t)info->origin.z + extent->depthOrArrayLayers <= blocks.depthOrArrayLayers,
                    "region %u,%u,%u + %ux%ux%u is outside of mip level %u",
                    (unsigned int)info->origin.x, (unsigned int)info->origin.y, (unsigned int)info->origin.z,
                    (unsigned int)extent->width, (unsigned int)extent->height, (unsigned int)extent->depthOrArrayLayers, (unsigned int)info->mipLevel)) {
        return false;
    }
    if (format.depth || texture->desc.sampleCount > 1) {
        FakeCheck(extent->width == blocks.width && extent->height == blocks.height, "only the whole of a depth or multisample texture can be copied");
    }
    return true;
}

static bool FakeCheckTexelCopy(const WGPUTexelCopyBufferInfo *info, WGPUBufferUsage buffer_usage, const WGPUTexelCopyTextureInfo *texture_info, WGPUTextureUsage texture_usage, const WGPUExtent3D *extent)
{
    const uint32_t bytes_per_row = info->layout.bytesPerRow;
    const uint32_t rows_per_image = info->layout.rowsPerImage;
    FakeFormat format;
    uint64_t row_size, num_rows, size;

    if (!FakeCheckTextureRange(texture_info, texture_usage, extent)) {
        return false;
    }

    format = FakeGetFormat(texture_info->texture->desc.format);
    FakeCheck(texture_info->texture->desc.sampleCount == 1, "copy between a buffer and a multisample texture");
    FakeCheck(texture_info->texture->desc.format != WGPUTextureFormat_Depth24Plus && !format.stencil, "format 0x%x can't be copied", (unsigned int)texture_info->texture->desc.format);
    FakeCheck(texture_info->texture->desc.format != WGPUTextureFormat_Depth32Float || (buffer_usage & WGPUBufferUsage_CopyDst), "format 0x%x can't be written", (unsigned int)texture_info->texture->desc.format);
    FakeCheck(info->layout.offset % (format.depth ? 4 : format.bytes) == 0, "buffer offset %u is no multiple of the block size", (unsigned int)info->layout.offset);

    row_size = (uint64_t)(extent->width / format.block_width) * format.bytes;
    num_rows = extent->height / format.block_height;
    if (bytes_per_row != WGPU_COPY_STRIDE_UNDEFINED) {
        FakeCheck(bytes_per_row % 256 == 0, "%u bytes per row are no multiple of 256", (unsigned int)bytes_per_row);
        if (!FakeCheck(bytes_per_row >= row_size, "%u bytes per row are not enough for %u", (unsigned int)bytes_per_row, (unsigned int)row_size)) {
            return false;
        }
    } else if (!FakeCheck(num_rows <= 1 && extent->depthOrArrayLayers <= 1, "the bytes per row are missing")) {
        return false;
    }
    if (rows_per_image != WGPU_COPY_STRIDE_UNDEFINED) {
        if (!FakeCheck(rows_per_image >= num_rows, "%u rows per image are not enough for %u", (unsigned int)rows_per_image, (unsigned int)num_rows)) {
            return false;
        }
    } else if (!FakeCheck(extent->depthOrArrayLayers <= 1, "the rows per image are missing")) {
        return false;
    }

    size = 0;
    if (extent->depthOrArrayLayers > 1) {
        size += (uint64_t)bytes_per_row * rows_per_image * (extent->depthOrArrayLayers - 1);
    }
    if (extent->depthOrArrayLayers > 0 && num_rows > 0) {
        if (num_rows > 1) {
            size += (uint64_t)bytes_per_row * (num_rows - 1);
        }
        size += row_size;
    }
    return FakeCheckBufferRange(info->buffer, buffer_usage, info->layout.offset, size);
}

void wgpuCommandEncoderCopyBufferToTexture(WGPUCommandEncoder encoder, const WGPUTexelCopyBufferInfo *source, const WGPUTexelCopyTextureInfo *destination, const WGPUExtent3D *size)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_COPY_BUFFER_TO_TEXTURE);

    if (FakeCheckTexelCopy(source, WGPUBufferUsage_CopySrc, destination, WGPUTextureUsage_CopyDst, size)) {
        command->extent = *size;
    }
    FakeKeep(encoder, source->buffer);
    FakeKeep(encoder, destination->texture);
    command->src_buffer = source->buffer;
    command->layout = source->layout;
    command->dst_texture = *destination;
}

void wgpuCommandEncoderCopyTextureToBuffer(WGPUCommandEncoder encoder, const WGPUTexelCopyTextureInfo *source, const WGPUTexelCopyBufferInfo *destination, const WGPUExtent3D *size)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_COPY_TEXTURE_TO_BUFFER);

    if (FakeCheckTexelCopy(destination, WGPUBufferUsage_CopyDst, source, WGPUTextureUsage_CopySrc, size)) {
        command->extent = *size;
    }
    FakeKeep(encoder, source->texture);
    FakeKeep(encoder, destination->buffer);
    command->src_texture = *source;
    command->dst_buffer = destination->buffer;
    command->layout = destination->layout;
}

void wgpuCommandEncoderCopyTextureToTexture(WGPUCommandEncoder encoder, const WGPUTexelCopyTextureInfo *source, const WGPUTexelCopyTextureInfo *destination, const WGPUExtent3D *size)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_COPY_TEXTURE_TO_TEXTURE);

    if (FakeCheckTextureRange(source, WGPUTextureUsage_CopySrc, size) &&
        FakeCheckTextureRange(destination, WGPUTextureUsage_CopyDst, size) &&
        FakeCheck(source->texture->desc.format == destination->texture->desc.format, "copy to another format") &&
        FakeCheck(source->texture != destination->texture || source->mipLevel != destination->mipLevel || source->origin.z != destination->origin.z, "copy within a subresource")) {
        command->extent = *size;
    }
    FakeKeep(encoder, source->texture);
    FakeKeep(encoder, destination->texture);
    command->src_texture = *source;
    command->dst_texture = *destination;
}

void wgpuCommandEncoderResolveQuerySet(WGPUCommandEncoder encoder, WGPUQuerySet query_set, uint32_t first, uint32_t count, WGPUBuffer destination, uint64_t offset)
{
    FakeCommand *command = FakeAddEncoderCommand(encoder, FAKE_COMMAND_RESOLVE_QUERIES);

    FakeUse(query_set, FAKE_QUERY_SET);
    FakeCheck(offset % 256 == 0, "query buffer offset %u is no multiple of 256", (unsigned int)offset);
    if (FakeCheck((uint64_t)first + count <= query_set->count, "queries %u + %u are outside of a query set of %u", (unsigned int)first, (unsigned int)count, (unsigned int)query_set->count) &&
        FakeCheckBufferRange(destination, WGPUBufferUsage_QueryResolve, offset, (uint64_t)count * 8)) {
        command->num_queries = count;
    }
    FakeKeep(encoder, query_set);
    FakeKeep(encoder, destination);
    command->query_set = query_set;
    command->query = first;
    command->dst_buffer = destination;
    command->dst_offset = offset;
}

void wgpuCommandEncoderInsertDebugMarker(WGPUCommandEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->in_pass, "the command encoder is in a pass");
}

void wgpuCommandEncoderPushDebugGroup(WGPUCommandEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->in_pass, "the command encoder is in a pass");
}

void wgpuCommandEncoderPopDebugGroup(WGPUCommandEncoder encoder)
{
    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->in_pass, "the command encoder is in a pass");
}

WGPUCommandBuffer wgpuCommandEncoderFinish(WGPUCommandEncoder encoder, const WGPUCommandBufferDescriptor *descriptor)
{
    WGPUCommandBuffer command_buffer;

    (void)descriptor;
    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->finished, "the command encoder is finished already");
    FakeCheck(!encoder->in_pass, "the command encoder is in a pass");
    if (fake.fail_finish) {
        return NULL;
    }
    encoder->finished = true;
    command_buffer = (WGPUCommandBuffer)FakeCreate(FAKE_COMMAND_BUFFER, sizeof(*command_buffer));
    command_buffer->encoder = encoder;
    FakeKeep(command_buffer, encoder);
    return command_buffer;
}

void wgpuCommandEncoderRelease(WGPUCommandEncoder encoder)
{
    FakeRelease(encoder, FAKE_COMMAND_ENCODER);
}

void wgpuCommandBufferRelease(WGPUCommandBuffer command_buffer)
{
    FakeRelease(command_buffer, FAKE_COMMAND_BUFFER);
}

/* Passes */

static void FakeWriteTimestamp(WGPUCommandEncoder encoder, WGPUQuerySet query_set, uint32_t query)
{
    if (query != WGPU_QUERY_SET_INDEX_UNDEFINED && FakeCheck(query < query_set->count, "there is no timestamp %u", (unsigned int)query)) {
        FakeCommand *command = FakeAddCommand(encoder, FAKE_COMMAND_WRITE_TIMESTAMP);
        FakeKeep(encoder, query_set);
        command->query_set = query_set;
        command->query = query;
    }
}

static void FakeBeginPass(FakePass *pass, WGPUCommandEncoder encoder, const WGPUPassTimestampWrites *timestamps)
{
    FakeUse(encoder, FAKE_COMMAND_ENCODER);
    FakeCheck(!encoder->in_pass && !encoder->finished, "the command encoder can't begin a pass");
    encoder->in_pass = true;
    pass->encoder = encoder;
    if (timestamps && FakeCheck(timestamps->querySet != NULL, "the timestamps have no query set")) {
        FakeUse(timestamps->querySet, FAKE_QUERY_SET);
        FakeCheck(timestamps->querySet->type == WGPUQueryType_Timestamp, "the query set is not for timestamps");
        FakeCheck(timestamps->beginningOfPassWriteIndex != timestamps->endOfPassWriteIndex, "both timestamps are the same");
        FakeWriteTimestamp(encoder, timestamps->querySet, timestamps->beginningOfPassWriteIndex);
        pass->timestamps = timestamps->querySet;
        pass->end_timestamp = timestamps->endOfPassWriteIndex;
    }
}

static void FakeEndPass(FakePass *pass)
{
    FakeUse(pass, FAKE_PASS_ENCODER);
    if (FakeCheck(!pass->ended, "the pass ended already")) {
        pass->ended = true;
        FakeCheck(!pass->in_query, "the pass ends in an occlusion query");
        if (pass->timestamps) {
            FakeWriteTimestamp(pass->encoder, pass->timestamps, pass->end_timestamp);
        }
        pass->encoder->in_pass = false;
    }
}

static void FakeUsePass(FakePass *pass)
{
    FakeUse(pass, FAKE_PASS_ENCODER);
    FakeCheck(!pass->ended, "the pass ended already");
}

static void FakeSetBindGroup(FakePass *pass, uint32_t index, WGPUBindGroup group, size_t num_offsets, const uint32_t *offsets)
{
    size_t num_dynamic = 0;
    size_t i;

    FakeUsePass(pass);
    FakeUse(group, FAKE_BIND_GROUP);
    if (!FakeCheck(index < FAKE_MAX_GROUPS, "there is no bind group %u", (unsigned int)index)) {
        return;
    }
    for (i = 0; i < SDL_min(group->num_entries, group->layout->num_entries); ++i) {
        if (group->layout->entries[i].buffer.hasDynamicOffset) {
            if (num_dynamic < num_offsets) {
                FakeCheck(offsets[num_dynamic] % 256 == 0, "dynamic offset %u is no multiple of 256", (unsigned int)offsets[num_dynamic]);
                FakeCheckBufferRange(group->entries[i].buffer, WGPUBufferUsage_None, group->entries[i].offset + offsets[num_dynamic], group->entries[i].size);
            }
            ++num_dynamic;
        }
    }
    FakeCheck(num_dynamic == num_offsets, "%u dynamic offsets for %u buffers", (unsigned int)num_offsets, (unsigned int)num_dynamic);
    FakeKeep(pass->encoder, group);
    pass->state.groups[index] = group;
    for (i = 0; i < SDL_min(num_offsets, FAKE_MAX_UNIFORMS); ++i) {
        pass->state.group_offsets[index][i] = offsets[i];
    }
}

/* The common part of draws and dispatches */
static void FakeRunShader(FakePass *pass, WGPUPipelineLayout layout)
{
    size_t i;

    for (i = 0; i < layout->num_groups; ++i) {
        WGPUBindGroup group = pass->state.groups[i];

        if (FakeCheck(group != NULL, "bind group %u is missing", (unsigned int)i) &&
            FakeCheck(FakeLayoutsAreEqual(group->layout, layout->groups[i]), "bind group %u has another layout than the pipeline", (unsigned int)i)) {
            FakeCommand *command = FakeAddCommand(pass->encoder, FAKE_COMMAND_RUN_SHADER);
            command->group = group;
            memcpy(command->group_offsets, pass->state.group_offsets[i], sizeof(command->group_offsets));
        }
    }
    if (fake.num_draws < FAKE_MAX_DRAWS) {
        fake.draws[fake.num_draws++] = pass->state;
    }
    pass->state.indirect_buffer = NULL;
}

static WGPUTextureView FakeCheckAttachment(FakePass *pass, WGPUTextureView view, bool resolve)
{
    const WGPUTextureViewDescriptor *desc;
    WGPUExtent3D size;

    FakeUse(view, FAKE_TEXTURE_VIEW);
    desc = &view->desc;
    size = FakeMipSize(view->texture, desc->baseMipLevel);
    FakeCheck((desc->usage & WGPUTextureUsage_RenderAttachment) != 0, "the texture is no render attachment");
    FakeCheck(desc->format == view->texture->desc.format, "an attachment without all aspects of its texture");
    FakeCheck(desc->mipLevelCount == 1 && desc->arrayLayerCount == 1, "an attachment with %u mip levels and %u layers", (unsigned int)desc->mipLevelCount, (unsigned int)desc->arrayLayerCount);
    if (pass->width == 0) {
        pass->width = size.width;
        pass->height = size.height;
    }
    FakeCheck(pass->width == size.width && pass->height == size.height, "attachments of %ux%u and %ux%u", (unsigned int)pass->width, (unsigned int)pass->height, (unsigned int)size.width, (unsigned int)size.height);
    if (resolve) {
        FakeCheck(view->texture->desc.sampleCount == 1 && pass->sample_count > 1, "can't resolve from %u to %u samples", (unsigned int)pass->sample_count, (unsigned int)view->texture->desc.sampleCount);
    } else {
        if (pass->sample_count == 0) {
            pass->sample_count = view->texture->desc.sampleCount;
        }
        FakeCheck(pass->sample_count == view->texture->desc.sampleCount, "attachments with different sample counts");
    }
    FakeKeep(pass->encoder, view);
    return view;
}

static void FakeClearAttachment(FakePass *pass, WGPUTextureView view, uint32_t depth_slice, const WGPUColor *color)
{
    FakeCommand *command = FakeAddCommand(pass->encoder, FAKE_COMMAND_CLEAR_ATTACHMENT);

    command->dst_texture.texture = view->texture;
    command->dst_texture.mipLevel = view->desc.baseMipLevel;
    command->dst_texture.origin.z = view->desc.baseArrayLayer + depth_slice;
    command->color = *color;
}

WGPURenderPassEncoder wgpuCommandEncoderBeginRenderPass(WGPUCommandEncoder encoder, const WGPURenderPassDescriptor *descriptor)
{
    WGPURenderPassEncoder result = (WGPURenderPassEncoder)FakeCreate(FAKE_PASS_ENCODER, sizeof(*result));
    FakePass *pass = &result->pass;
    size_t i;

    FakeBeginPass(pass, encoder, descriptor->timestampWrites);
    FakeCheck(descriptor->colorAttachmentCount > 0 || descriptor->depthStencilAttachment, "the pass has no attachments");
    pass->num_colors = SDL_min(descriptor->colorAttachmentCount, FAKE_MAX_COLORS);
    for (i = 0; i < pass->num_colors; ++i) {
        const WGPURenderPassColorAttachment *color = &descriptor->colorAttachments[i];
        WGPUTextureView view = FakeCheckAttachment(pass, color->view, false);
        uint32_t depth_slice = 0;

        pass->color_formats[i] = view->desc.format;
        FakeCheck(!FakeGetFormat(view->desc.format).depth, "a color attachment with a depth format");
        FakeCheck(color->loadOp != WGPULoadOp_Undefined && color->storeOp != WGPUStoreOp_Undefined, "color attachment %u has no load or store operation", (unsigned int)i);
        if (view->desc.dimension == WGPUTextureViewDimension_3D) {
            const uint32_t depth = FakeMipSize(view->texture, view->desc.baseMipLevel).depthOrArrayLayers;
            depth_slice = color->depthSlice;
            if (!FakeCheck(depth_slice < depth, "color attachment %u is slice %u of %u", (unsigned int)i, (unsigned int)depth_slice, (unsigned int)depth)) {
                continue;
            }
        } else {
            FakeCheck(color->depthSlice == WGPU_DEPTH_SLICE_UNDEFINED, "color attachment %u is not 3D but has a slice", (unsigned int)i);
        }
        if (color->resolveTarget) {
            FakeCheckAttachment(pass, color->resolveTarget, true);
        }
        if (color->loadOp == WGPULoadOp_Clear) {
            FakeClearAttachment(pass, view, depth_slice, &color->clearValue);
        }
    }
    if (descriptor->depthStencilAttachment) {
        const WGPURenderPassDepthStencilAttachment *attachment = descriptor->depthStencilAttachment;
        WGPUTextureView view = FakeCheckAttachment(pass, attachment->view, false);
        const FakeFormat format = FakeGetFormat(view->desc.format);

        pass->depth_stencil_format = view->desc.format;
        FakeCheck(format.depth, "the depth-stencil attachment has a color format");
        FakeCheck(attachment->depthLoadOp != WGPULoadOp_Undefined && attachment->depthStoreOp != WGPUStoreOp_Undefined, "the depth has no load or store operation");
        FakeCheck(format.stencil == (attachment->stencilLoadOp != WGPULoadOp_Undefined) && format.stencil == (attachment->stencilStoreOp != WGPUStoreOp_Undefined), "the stencil operations don't match the format");
    }
    if (descriptor->occlusionQuerySet) {
        FakeUse(descriptor->occlusionQuerySet, FAKE_QUERY_SET);
        FakeCheck(descriptor->occlusionQuerySet->type == WGPUQueryType_Occlusion, "the query set is not for occlusion queries");
        pass->occlusion = descriptor->occlusionQuerySet;
    }
    return result;
}

void wgpuRenderPassEncoderSetPipeline(WGPURenderPassEncoder encoder, WGPURenderPipeline pipeline)
{
    FakePass *pass = &encoder->pass;
    size_t i;

    FakeUsePass(pass);
    FakeUse(pipeline, FAKE_RENDER_PIPELINE);
    FakeKeep(pass->encoder, pipeline);
    pass->state.render_pipeline = pipeline;

    FakeCheck(pipeline->sample_count == pass->sample_count, "the pipeline has another sample count than the pass");
    FakeCheck(pipeline->depth_stencil.format == pass->depth_stencil_format, "the pipeline has another depth-stencil format than the pass");
    if (FakeCheck(pipeline->num_colors == pass->num_colors, "the pipeline has another number of color targets than the pass")) {
        for (i = 0; i < pass->num_colors; ++i) {
            FakeCheck(pipeline->color_formats[i] == pass->color_formats[i], "color target %u has another format in the pipeline than in the pass", (unsigned int)i);
        }
    }
}

void wgpuRenderPassEncoderSetBindGroup(WGPURenderPassEncoder encoder, uint32_t index, WGPUBindGroup group, size_t num_offsets, const uint32_t *offsets)
{
    FakeSetBindGroup(&encoder->pass, index, group, num_offsets, offsets);
}

void wgpuRenderPassEncoderSetVertexBuffer(WGPURenderPassEncoder encoder, uint32_t slot, WGPUBuffer buffer, uint64_t offset, uint64_t size)
{
    FakePass *pass = &encoder->pass;

    FakeUsePass(pass);
    FakeCheck(offset % 4 == 0, "vertex buffer offset %u is no multiple of 4", (unsigned int)offset);
    FakeCheckBufferRange(buffer, WGPUBufferUsage_Vertex, offset, size == WGPU_WHOLE_SIZE ? 0 : size);
    if (FakeCheck(slot < FAKE_MAX_VERTEX_BUFFERS, "there is no vertex buffer slot %u", (unsigned int)slot)) {
        FakeKeep(pass->encoder, buffer);
        pass->state.vertex_buffers[slot] = buffer;
        pass->state.vertex_offsets[slot] = offset;
    }
}

void wgpuRenderPassEncoderSetIndexBuffer(WGPURenderPassEncoder encoder, WGPUBuffer buffer, WGPUIndexFormat format, uint64_t offset, uint64_t size)
{
    FakePass *pass = &encoder->pass;

    FakeUsePass(pass);
    FakeUse(buffer, FAKE_BUFFER);
    if (size == WGPU_WHOLE_SIZE) {
        size = buffer->size - SDL_min(offset, buffer->size);
    }
    FakeCheck(offset % (format == WGPUIndexFormat_Uint16 ? 2 : 4) == 0, "index buffer offset %u is no multiple of the index size", (unsigned int)offset);
    if (FakeCheckBufferRange(buffer, WGPUBufferUsage_Index, offset, size)) {
        FakeKeep(pass->encoder, buffer);
        pass->state.index_buffer = buffer;
        pass->state.index_format = format;
        pass->state.index_offset = offset;
        pass->state.index_size = size;
    }
}

void wgpuRenderPassEncoderSetBlendConstant(WGPURenderPassEncoder encoder, const WGPUColor *color)
{
    FakeUsePass(&encoder->pass);
    encoder->pass.state.blend_constant = *color;
}

void wgpuRenderPassEncoderSetStencilReference(WGPURenderPassEncoder encoder, uint32_t reference)
{
    (void)reference;
    FakeUsePass(&encoder->pass);
}

void wgpuRenderPassEncoderSetViewport(WGPURenderPassEncoder encoder, float x, float y, float width, float height, float min_depth, float max_depth)
{
    FakeUsePass(&encoder->pass);
    FakeCheck(width >= 0.0f && height >= 0.0f && min_depth >= 0.0f && min_depth <= max_depth && max_depth <= 1.0f, "viewport %f,%f + %fx%f is invalid", x, y, width, height);
}

void wgpuRenderPassEncoderSetScissorRect(WGPURenderPassEncoder encoder, uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    FakePass *pass = &encoder->pass;

    FakeUsePass(pass);
    FakeCheck((uint64_t)x + width <= pass->width && (uint64_t)y + height <= pass->height, "the scissor is larger than the attachments");
}

static bool FakeDrawCommon(WGPURenderPassEncoder encoder)
{
    FakePass *pass = &encoder->pass;
    WGPURenderPipeline pipeline = pass->state.render_pipeline;
    size_t i;

    FakeUsePass(pass);
    if (!FakeCheck(pipeline != NULL, "draw without a pipeline")) {
        return false;
    }
    for (i = 0; i < pipeline->num_vertex_buffers; ++i) {
        FakeCheck(pass->state.vertex_buffers[i] != NULL, "vertex buffer %u is missing", (unsigned int)i);
    }
    FakeRunShader(pass, pipeline->layout);
    if (pass->in_query) {
        ++pass->num_query_draws;
    }
    return true;
}

static void FakeUseIndirect(FakePass *pass, WGPUBuffer buffer, uint64_t offset, uint64_t size)
{
    FakeCheck(offset % 4 == 0, "indirect buffer offset %u is no multiple of 4", (unsigned int)offset);
    FakeCheckBufferRange(buffer, WGPUBufferUsage_Indirect, offset, size);
    FakeKeep(pass->encoder, buffer);
    pass->state.indirect_buffer = buffer;
}

/* The common part of indexed draws */
static void FakeCheckIndices(const FakeDraw *state)
{
    WGPURenderPipeline pipeline = state->render_pipeline;

    FakeCheck(state->index_buffer != NULL, "indexed draw without an index buffer");
    FakeCheck(!pipeline || !FakeIsStrip(pipeline) || pipeline->primitive.stripIndexFormat == state->index_format, "the pipeline is for strips with another index format");
}

void wgpuRenderPassEncoderDraw(WGPURenderPassEncoder encoder, uint32_t num_vertices, uint32_t num_instances, uint32_t first_vertex, uint32_t first_instance)
{
    (void)num_vertices;
    (void)num_instances;
    (void)first_vertex;
    (void)first_instance;
    FakeDrawCommon(encoder);
}

void wgpuRenderPassEncoderDrawIndirect(WGPURenderPassEncoder encoder, WGPUBuffer buffer, uint64_t offset)
{
    FakeUseIndirect(&encoder->pass, buffer, offset, 16);
    FakeDrawCommon(encoder);
}

void wgpuRenderPassEncoderDrawIndexed(WGPURenderPassEncoder encoder, uint32_t num_indices, uint32_t num_instances, uint32_t first_index, int32_t base_vertex, uint32_t first_instance)
{
    const FakeDraw *state = &encoder->pass.state;

    (void)num_instances;
    (void)base_vertex;
    (void)first_instance;
    FakeCheckIndices(state);
    if (state->index_buffer) {
        const uint64_t max_indices = state->index_size / (state->index_format == WGPUIndexFormat_Uint16 ? 2 : 4);
        FakeCheck((uint64_t)first_index + num_indices <= max_indices, "indices %u + %u are outside of an index buffer with %u", (unsigned int)first_index, (unsigned int)num_indices, (unsigned int)max_indices);
    }
    FakeDrawCommon(encoder);
}

void wgpuRenderPassEncoderDrawIndexedIndirect(WGPURenderPassEncoder encoder, WGPUBuffer buffer, uint64_t offset)
{
    FakeCheckIndices(&encoder->pass.state);
    FakeUseIndirect(&encoder->pass, buffer, offset, 20);
    FakeDrawCommon(encoder);
}

void wgpuRenderPassEncoderBeginOcclusionQuery(WGPURenderPassEncoder encoder, uint32_t query)
{
    FakePass *pass = &encoder->pass;

    FakeUsePass(pass);
    if (FakeCheck(pass->occlusion != NULL, "the pass has no occlusion queries") &&
        FakeCheck(!pass->in_query, "the pass is in an occlusion query already") &&
        FakeCheck(query < pass->occlusion->count && query < SDL_arraysize(pass->query_used), "there is no occlusion query %u", (unsigned int)query) &&
        FakeCheck(!pass->query_used[query], "occlusion query %u was used in this pass already", (unsigned int)query)) {
        pass->query_used[query] = true;
        pass->in_query = true;
        pass->query = query;
        pass->num_query_draws = 0;
    }
}

void wgpuRenderPassEncoderEndOcclusionQuery(WGPURenderPassEncoder encoder)
{
    FakePass *pass = &encoder->pass;

    FakeUsePass(pass);
    if (FakeCheck(pass->in_query, "the pass is not in an occlusion query")) {
        FakeCommand *command = FakeAddCommand(pass->encoder, FAKE_COMMAND_WRITE_OCCLUSION);
        FakeKeep(pass->encoder, pass->occlusion);
        command->query_set = pass->occlusion;
        command->query = pass->query;
        command->value = pass->num_query_draws;
        pass->in_query = false;
    }
}

void wgpuRenderPassEncoderInsertDebugMarker(WGPURenderPassEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUsePass(&encoder->pass);
}

void wgpuRenderPassEncoderPushDebugGroup(WGPURenderPassEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUsePass(&encoder->pass);
}

void wgpuRenderPassEncoderPopDebugGroup(WGPURenderPassEncoder encoder)
{
    FakeUsePass(&encoder->pass);
}

void wgpuRenderPassEncoderEnd(WGPURenderPassEncoder encoder)
{
    FakeEndPass(&encoder->pass);
}

void wgpuRenderPassEncoderRelease(WGPURenderPassEncoder encoder)
{
    FakeRelease(encoder, FAKE_PASS_ENCODER);
}

WGPUComputePassEncoder wgpuCommandEncoderBeginComputePass(WGPUCommandEncoder encoder, const WGPUComputePassDescriptor *descriptor)
{
    WGPUComputePassEncoder result = (WGPUComputePassEncoder)FakeCreate(FAKE_PASS_ENCODER, sizeof(*result));

    result->pass.compute = true;
    FakeBeginPass(&result->pass, encoder, descriptor ? descriptor->timestampWrites : NULL);
    return result;
}

void wgpuComputePassEncoderSetPipeline(WGPUComputePassEncoder encoder, WGPUComputePipeline pipeline)
{
    FakeUsePass(&encoder->pass);
    FakeUse(pipeline, FAKE_COMPUTE_PIPELINE);
    FakeKeep(encoder->pass.encoder, pipeline);
    encoder->pass.state.compute_pipeline = pipeline;
}

void wgpuComputePassEncoderSetBindGroup(WGPUComputePassEncoder encoder, uint32_t index, WGPUBindGroup group, size_t num_offsets, const uint32_t *offsets)
{
    FakeSetBindGroup(&encoder->pass, index, group, num_offsets, offsets);
}

void wgpuComputePassEncoderDispatchWorkgroups(WGPUComputePassEncoder encoder, uint32_t x, uint32_t y, uint32_t z)
{
    (void)x;
    (void)y;
    (void)z;
    FakeUsePass(&encoder->pass);
    if (FakeCheck(encoder->pass.state.compute_pipeline != NULL, "dispatch without a pipeline")) {
        FakeRunShader(&encoder->pass, encoder->pass.state.compute_pipeline->layout);
    }
}

void wgpuComputePassEncoderDispatchWorkgroupsIndirect(WGPUComputePassEncoder encoder, WGPUBuffer buffer, uint64_t offset)
{
    FakeUseIndirect(&encoder->pass, buffer, offset, 12);
    wgpuComputePassEncoderDispatchWorkgroups(encoder, 1, 1, 1);
}

void wgpuComputePassEncoderInsertDebugMarker(WGPUComputePassEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUsePass(&encoder->pass);
}

void wgpuComputePassEncoderPushDebugGroup(WGPUComputePassEncoder encoder, WGPUStringView label)
{
    (void)label;
    FakeUsePass(&encoder->pass);
}

void wgpuComputePassEncoderPopDebugGroup(WGPUComputePassEncoder encoder)
{
    FakeUsePass(&encoder->pass);
}

void wgpuComputePassEncoderEnd(WGPUComputePassEncoder encoder)
{
    FakeEndPass(&encoder->pass);
}

void wgpuComputePassEncoderRelease(WGPUComputePassEncoder encoder)
{
    FakeRelease(encoder, FAKE_PASS_ENCODER);
}

/* Execution */

static void FakeFillTexture(WGPUTexture texture, uint32_t mip, uint32_t first_layer, uint32_t num_layers, const Uint8 *pattern, uint32_t pattern_size)
{
    const WGPUExtent3D blocks = FakeMipBlocks(texture, mip);
    const size_t size = (size_t)blocks.width * blocks.height * num_layers * FakeGetFormat(texture->desc.format).bytes;
    Uint8 *data = FakeTexel(texture, mip, 0, 0, first_layer);
    size_t i;

    for (i = 0; i < size; ++i) {
        data[i] = pattern[i % pattern_size];
    }
}

static void FakeExecuteTexelCopy(const FakeCommand *command, const WGPUTexelCopyTextureInfo *info, WGPUBuffer buffer, bool to_texture)
{
    const FakeFormat format = FakeGetFormat(info->texture->desc.format);
    const uint32_t num_rows = command->extent.height / format.block_height;
    const size_t row_size = (size_t)(command->extent.width / format.block_width) * format.bytes;
    uint32_t y, z;

    for (z = 0; z < command->extent.depthOrArrayLayers; ++z) {
        for (y = 0; y < num_rows; ++y) {
            Uint8 *texels = FakeTexel(info->texture, info->mipLevel, info->origin.x / format.block_width, info->origin.y / format.block_height + y, info->origin.z + z);
            size_t offset = (size_t)command->layout.offset;

            if (z > 0) {
                offset += (size_t)z * command->layout.bytesPerRow * command->layout.rowsPerImage;
            }
            if (y > 0) {
                offset += (size_t)y * command->layout.bytesPerRow;
            }
            if (to_texture) {
                memcpy(texels, buffer->data + offset, row_size);
            } else {
                memcpy(buffer->data + offset, texels, row_size);
            }
        }
    }
}

static void FakeExecuteShader(WGPUBindGroup group, const uint32_t *offsets)
{
    const Uint8 value = FAKE_SHADER_BYTE;
    size_t num_uniforms = 0;
    size_t i;

    for (i = 0; i < SDL_min(group->num_entries, group->layout->num_entries); ++i) {
        const WGPUBindGroupEntry *entry = &group->entries[i];

        if (group->layout->entries[i].buffer.type == WGPUBufferBindingType_Uniform && entry->buffer && num_uniforms < FAKE_MAX_UNIFORMS) {
            const uint64_t offset = entry->offset + offsets[num_uniforms++];

            fake.uniforms = (Uint32 *)FakeGrow(fake.uniforms, fake.num_uniforms, &fake.max_uniforms, sizeof(*fake.uniforms));
            memcpy(&fake.uniforms[fake.num_uniforms++], entry->buffer->data + SDL_min(offset, entry->buffer->size - 4), 4);
        } else if (FakeIsWritable(&group->layout->entries[i])) {
            if (entry->buffer) {
                memset(entry->buffer->data, value, (size_t)entry->buffer->size);
            } else if (entry->textureView) {
                WGPUTexture texture = entry->textureView->texture;
                const WGPUTextureViewDescriptor *view = &entry->textureView->desc;
                const uint32_t depth = view->dimension == WGPUTextureViewDimension_3D ? FakeMipSize(texture, view->baseMipLevel).depthOrArrayLayers : view->arrayLayerCount;
                FakeFillTexture(texture, view->baseMipLevel, view->baseArrayLayer, depth, &value, 1);
            }
        }
    }
}

static void FakeExecute(const FakeCommand *command)
{
    uint32_t i, y, z;

    switch (command->type) {
    case FAKE_COMMAND_COPY_BUFFER_TO_BUFFER:
        memmove(command->dst_buffer->data + command->dst_offset, command->src_buffer->data + command->src_offset, (size_t)command->size);
        break;
    case FAKE_COMMAND_CLEAR_BUFFER:
        memset(command->dst_buffer->data + command->dst_offset, 0, (size_t)command->size);
        break;
    case FAKE_COMMAND_COPY_BUFFER_TO_TEXTURE:
        FakeExecuteTexelCopy(command, &command->dst_texture, command->src_buffer, true);
        break;
    case FAKE_COMMAND_COPY_TEXTURE_TO_BUFFER:
        FakeExecuteTexelCopy(command, &command->src_texture, command->dst_buffer, false);
        break;
    case FAKE_COMMAND_COPY_TEXTURE_TO_TEXTURE:
    {
        const WGPUTexelCopyTextureInfo *src = &command->src_texture;
        const WGPUTexelCopyTextureInfo *dst = &command->dst_texture;
        const FakeFormat format = FakeGetFormat(src->texture->desc.format);

        for (z = 0; z < command->extent.depthOrArrayLayers; ++z) {
            for (y = 0; y < command->extent.height / format.block_height; ++y) {
                memcpy(FakeTexel(dst->texture, dst->mipLevel, dst->origin.x / format.block_width, dst->origin.y / format.block_height + y, dst->origin.z + z),
                       FakeTexel(src->texture, src->mipLevel, src->origin.x / format.block_width, src->origin.y / format.block_height + y, src->origin.z + z),
                       (size_t)(command->extent.width / format.block_width) * format.bytes);
            }
        }
        break;
    }
    case FAKE_COMMAND_CLEAR_ATTACHMENT:
    {
        const Uint8 pattern[4] = {
            (Uint8)(command->color.r * 255.0), (Uint8)(command->color.g * 255.0),
            (Uint8)(command->color.b * 255.0), (Uint8)(command->color.a * 255.0)
        };
        FakeFillTexture(command->dst_texture.texture, command->dst_texture.mipLevel, command->dst_texture.origin.z, 1, pattern, sizeof(pattern));
        break;
    }
    case FAKE_COMMAND_RUN_SHADER:
        FakeExecuteShader(command->group, command->group_offsets);
        break;
    case FAKE_COMMAND_WRITE_OCCLUSION:
        command->query_set->values[command->query] = command->value;
        break;
    case FAKE_COMMAND_WRITE_TIMESTAMP:
        command->query_set->values[command->query] = ++fake.clock;
        break;
    case FAKE_COMMAND_RESOLVE_QUERIES:
        for (i = 0; i < command->num_queries; ++i) {
            memcpy(command->dst_buffer->data + command->dst_offset + i * 8, &command->query_set->values[command->query + i], 8);
        }
        break;
    }
}

/* Everything that a command uses must be usable by the queue */
static void FakePrepareForQueue(FakeObject *object)
{
    int i;

    if (object->type == FAKE_BUFFER) {
        WGPUBuffer buffer = (WGPUBuffer)object;
        FakeCheck(buffer->map_state == WGPUBufferMapState_Unmapped, "a mapped buffer is used by a submitted command buffer");
        buffer->last_submission = fake.num_submissions;
    }
    for (i = 0; i < object->num_children; ++i) {
        FakePrepareForQueue(object->children[i]);
    }
}

void wgpuQueueSubmit(WGPUQueue queue, size_t count, const WGPUCommandBuffer *command_buffers)
{
    size_t i;
    int j;

    FakeUse(queue, FAKE_QUEUE);
    ++fake.num_submissions;
    for (i = 0; i < count; ++i) {
        FakeUse(command_buffers[i], FAKE_COMMAND_BUFFER);
        FakeCheck(!command_buffers[i]->submitted, "the command buffer was submitted already");
        command_buffers[i]->submitted = true;
        FakePrepareForQueue(&command_buffers[i]->object);
        for (j = 0; j < command_buffers[i]->encoder->num_commands; ++j) {
            FakeExecute(&command_buffers[i]->encoder->commands[j]);
        }
    }
}

WGPUFuture wgpuQueueOnSubmittedWorkDone(WGPUQueue queue, WGPUQueueWorkDoneCallbackInfo callback)
{
    FakeFuture future;

    FakeUse(queue, FAKE_QUEUE);
    memset(&future, 0, sizeof(future));
    future.submission = fake.num_submissions;
    future.work_done = callback;
    return FakeAddFuture(&future);
}

/* Each surface comes from the test, and every texture of it is new */

struct WGPUSurfaceImpl
{
    WGPUDevice device;
    uint32_t width;
    uint32_t height;
};

/* The platform backends also reference this entry point in a Dawn build.
 * Tests supply their own surfaces, so the fake cannot create a native one. */
WGPUSurface wgpuInstanceCreateSurface(WGPUInstance instance, const WGPUSurfaceDescriptor *descriptor)
{
    (void)instance;
    (void)descriptor;
    return NULL;
}

void wgpuSurfaceConfigure(WGPUSurface surface, const WGPUSurfaceConfiguration *config)
{
    (void)surface;
    (void)config;
}

WGPUStatus wgpuSurfaceGetCapabilities(WGPUSurface surface, WGPUAdapter adapter, WGPUSurfaceCapabilities *capabilities)
{
    (void)surface;
    (void)adapter;
    (void)capabilities;
    return WGPUStatus_Error;
}

void wgpuSurfaceCapabilitiesFreeMembers(WGPUSurfaceCapabilities capabilities)
{
    (void)capabilities;
}

void wgpuSurfaceGetCurrentTexture(WGPUSurface surface, WGPUSurfaceTexture *surface_texture)
{
    WGPUTextureDescriptor desc;

    memset(&desc, 0, sizeof(desc));
    desc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst;
    desc.dimension = WGPUTextureDimension_2D;
    desc.size.width = surface->width;
    desc.size.height = surface->height;
    desc.size.depthOrArrayLayers = 1;
    desc.format = WGPUTextureFormat_RGBA8Unorm;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    surface_texture->texture = wgpuDeviceCreateTexture(surface->device, &desc);
    surface_texture->status = WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal;
}

WGPUStatus wgpuSurfacePresent(WGPUSurface surface)
{
    (void)surface;
    return WGPUStatus_Error;
}

void wgpuSurfaceRelease(WGPUSurface surface)
{
    (void)surface;
}

#endif /* fake_webgpu_h_ */
