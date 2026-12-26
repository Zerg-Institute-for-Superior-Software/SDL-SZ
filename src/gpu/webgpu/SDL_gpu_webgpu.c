// TODO:
// - Clean up this code base.
//  - This code base is miserable to read through. I've placed functions in random places without care in the world.
//    Searching for functions manually in this is a pain I wouldn't wish upon my worst enemy.
// - Documentation, documentation.
//  - I have documented practically NOTHING, simply because documenting something means that I expect other people
//    to use it, and I am afraid of commitment.
// - Allow pipelines to recreate themselves if bind layouts are invalid.

// FIXME: I'm pretty sure 2D array mipmap generation is broken?
// FIXME: We should seperate the swapchain fences from the submitted command buffer fences!
// FIXME: Frame pacing is screwed up on Firefox. Don't really know why, probably has to do with their stupid 100ms polling

#include "SDL_internal.h"

#ifdef SDL_GPU_WEBGPU

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "../SDL_sysgpu.h"
#include "webgpu.h"

#include <SDL3/SDL_wgpu.h>

#define WINDOW_PROPERTY_DATA                           "SDL.internal.gpu.webgpu.data"
#define FORCIBLY_DESTROY_QUEUED_DESTROY_AFTER_N_FAILED 10000
#define DEFAULT_BINDGROUP_EXPIRY                       10000
#define DEFAULT_PSEUDOMAP_SIZE_THRESHOLD               (1 << 25) // 32MiB
#define DEFAULT_UNIFORM_BUFFER_SIZE                    (1 << 20) // 1MiB

// previously public properties that were moved to be internal
#define SDL_PROP_GPU_DEVICE_CREATE_WEBGPU_BINDGROUP_EXPIRE_AFTER_N_SUBMITS "SDL.internal.gpu.device.create.webgpu.bindgroupexpiry"
#define SDL_PROP_GPU_DEVICE_CREATE_WEBGPU_PSEUDOMAP_BUFFERS_SMALLER_THAN   "SDL.internal.gpu.device.create.webgpu.pseudomapsizethreshold"

// I hate manual memory management so much I'm just reinventing the dynamic array but worse
#define WEBGPU_INTERNAL_InsertElementIntoArray(array, arrayCapacity, arrayElementCount, elementType, element)                                \
    do {                                                                                                                                     \
        EXPAND_ARRAY_IF_NEEDED(array, elementType, arrayElementCount + 1, arrayCapacity, SDL_max(arrayElementCount + 1, arrayCapacity * 2)); \
        ((elementType *)array)[arrayElementCount++] = element;                                                                               \
    } while (0)

#define UNALIGNED_COPY_ERROR "WebGPU can't copy buffer data from or to an offset that isn't a multiple of 4!"

// Convert a regular char* to a WGPUStringView
#define WEBGPU_INTERNAL_CharPtrToWebGPUStringView(str) (str ? (WGPUStringView){ str, SDL_strlen(str) } : (WGPUStringView){ NULL, 0 })

/**
 * This checks if a feature's enabled for this WebGPURenderer*.
 * This also does some bounds checking, so you should use this instead of directly reading the features array.
 */
#define WEBGPU_INTERNAL_IsFeatureEnabled(renderer, feature) (wgpuDeviceHasFeature(renderer->device, feature))
/**
 * Spin for 5000 nanoseconds.
 * This allows Emscripten to catch up with browser events.
 *
 * Duration is fully arbitrary.
 */
#define WEBGPU_INTERNAL_Spin() SDL_DelayNS(5000)

// WebGPU is bad and stinky
#define ALIGN_VALUE(value, alignment) (value % alignment != 0 ? value + (alignment - (value % alignment)) : value)

#define SET_STRING_ERROR_AND_RETURN(msg, ret)              \
    do {                                                   \
        if (renderer->debugMode) {                         \
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "%s", msg); \
        }                                                  \
        SDL_SetError("%s", msg);                           \
        return ret;                                        \
    } while (0)

#define TRACK_RESOURCE(resource, type, array, count, capacity, refcountvar)                                                                       \
    for (Sint32 totallyUniqueVariableName = commandBuffer->submitted.count - 1; totallyUniqueVariableName >= 0; totallyUniqueVariableName -= 1) { \
        if (commandBuffer->submitted.array[totallyUniqueVariableName] == resource) {                                                              \
            return;                                                                                                                               \
        }                                                                                                                                         \
    }                                                                                                                                             \
                                                                                                                                                  \
    WEBGPU_INTERNAL_InsertElementIntoArray(commandBuffer->submitted.array,                                                                        \
                                           commandBuffer->submitted.capacity,                                                                     \
                                           commandBuffer->submitted.count,                                                                        \
                                           type, resource);                                                                                       \
    SDL_AtomicIncRef(&refcountvar)

// Bltting shaders kindly borrowed (stolen) from klukaszek's SDLGPU WebGPU implementation.
// Thank you very much, I hate writing shaders. -- TheStickmahn
// https://github.com/klukaszek/SDL/blob/main/src/gpu/webgpu/SDL_gpu_webgpu.c

const char *blitVert = "\n\
struct VertexOutput {\n\
    @builtin(position) pos: vec4<f32>,\n\
    @location(0) tex: vec2<f32>\n\
};\n\
@vertex\n\
fn main(@builtin(vertex_index) vertexIndex: u32) -> VertexOutput {\n\
    var output: VertexOutput;\n\
    let tex = vec2<f32>(\n\
        f32((vertexIndex << 1u) & 2u),\n\
        f32(vertexIndex & 2u)\n\
    );\n\
    output.tex = tex;\n\
    output.pos = vec4<f32>(\n\
        tex * vec2<f32>(2.0, -2.0) + vec2<f32>(-1.0, 1.0),\n\
        0.0,\n\
        1.0\n\
    );\n\
    return output;\n\
}";

const char *blit2DShader = "\n\
struct SourceRegionBuffer {\n\
    uvLeftTop: vec2<f32>,\n\
    uvDimensions: vec2<f32>,\n\
    mipLevel: u32,\n\
    layerOrDepth: f32\n\
}\n\
@group(2) @binding(0) var sourceTexture2D: texture_2d<f32>;\n\
@group(2) @binding(1) var sourceSampler: sampler;\n\
@group(3) @binding(0) var<uniform> sourceRegion: SourceRegionBuffer;\n\
@fragment\n\
fn main(@location(0) tex: vec2<f32>) -> @location(0) vec4<f32> {\n\
    let newCoord = sourceRegion.uvLeftTop + sourceRegion.uvDimensions * tex;\n\
    return textureSampleLevel(sourceTexture2D, sourceSampler, newCoord, f32(sourceRegion.mipLevel));\n\
}";

const char *blit2DArrayShader = "\n\
struct SourceRegionBuffer {\n\
    uvLeftTop: vec2<f32>,\n\
    uvDimensions: vec2<f32>,\n\
    mipLevel: u32,\n\
    layerOrDepth: f32\n\
}\n\
@group(2) @binding(0) var sourceTexture2DArray: texture_2d_array<f32>;\n\
@group(2) @binding(1) var sourceSampler: sampler;\n\
@group(3) @binding(0) var<uniform> sourceRegion: SourceRegionBuffer;\n\
@fragment\n\
fn main(@location(0) tex: vec2<f32>) -> @location(0) vec4<f32> {\n\
    let newCoord = vec2<f32>(\n\
        sourceRegion.uvLeftTop + sourceRegion.uvDimensions * tex\n\
    );\n\
    return textureSampleLevel(sourceTexture2DArray, sourceSampler, newCoord, u32(sourceRegion.layerOrDepth), f32(sourceRegion.mipLevel));\n\
}";

const char *blit3DShader = "\n\
struct SourceRegionBuffer {\n\
    uvLeftTop: vec2<f32>,\n\
    uvDimensions: vec2<f32>,\n\
    mipLevel: u32,\n\
    layerOrDepth: f32\n\
}\n\
@group(2) @binding(0) var sourceTexture3D: texture_3d<f32>;\n\
@group(2) @binding(1) var sourceSampler: sampler;\n\
@group(3) @binding(0) var<uniform> sourceRegion: SourceRegionBuffer;\n\
@fragment\n\
fn main(@location(0) tex: vec2<f32>) -> @location(0) vec4<f32> {\n\
    let newCoord = vec3<f32>(\n\
        sourceRegion.uvLeftTop + sourceRegion.uvDimensions * tex,\n\
        sourceRegion.layerOrDepth\n\
    );\n\
    return textureSampleLevel(sourceTexture3D, sourceSampler, newCoord, f32(sourceRegion.mipLevel));\n\
}";

const char *blitCubeShader = "\n\
struct SourceRegionBuffer {\n\
    uvLeftTop: vec2<f32>,\n\
    uvDimensions: vec2<f32>,\n\
    mipLevel: u32,\n\
    layerOrDepth: f32\n\
}\n\
@group(2) @binding(0) var sourceTextureCube: texture_cube<f32>;\n\
@group(2) @binding(1) var sourceSampler: sampler;\n\
@group(3) @binding(0) var<uniform> sourceRegion: SourceRegionBuffer;\n\
@fragment\n\
fn main(@location(0) tex: vec2<f32>) -> @location(0) vec4<f32> {\n\
    let scaledUV = sourceRegion.uvLeftTop + sourceRegion.uvDimensions * tex;\n\
    let u = 2.0 * scaledUV.x - 1.0;\n\
    let v = 2.0 * scaledUV.y - 1.0;\n\
    var newCoord: vec3<f32>;\n\
    switch(u32(sourceRegion.layerOrDepth)) {\n\
        case 0u: { newCoord = vec3<f32>(1.0, -v, -u); }\n\
        case 1u: { newCoord = vec3<f32>(-1.0, -v, u); }\n\
        case 2u: { newCoord = vec3<f32>(u, 1.0, v); }\n\
        case 3u: { newCoord = vec3<f32>(u, -1.0, -v); }\n\
        case 4u: { newCoord = vec3<f32>(u, -v, 1.0); }\n\
        case 5u: { newCoord = vec3<f32>(-u, -v, -1.0); }\n\
        default: { newCoord = vec3<f32>(0.0, 0.0, 0.0); }\n\
    }\n\
\n\
    return textureSampleLevel(sourceTextureCube, sourceSampler, newCoord, f32(sourceRegion.mipLevel));\n\
}";

const char *blitCubeArrayShader = "\n\
struct SourceRegionBuffer {\n\
    uvLeftTop: vec2<f32>,\n\
    uvDimensions: vec2<f32>,\n\
    mipLevel: u32,\n\
    layerOrDepth: f32\n\
}\n\
@group(2) @binding(0) var sourceTextureCubeArray: texture_cube_array<f32>;\n\
@group(2) @binding(1) var sourceSampler: sampler;\n\
@group(3) @binding(0) var<uniform> sourceRegion: SourceRegionBuffer;\n\
@fragment\n\
fn main(@location(0) tex: vec2<f32>) -> @location(0) vec4<f32> {\n\
    let scaledUV = sourceRegion.uvLeftTop + sourceRegion.uvDimensions * tex;\n\
    let u = 2.0 * scaledUV.x - 1.0;\n\
    let v = 2.0 * scaledUV.y - 1.0;\n\
    let arrayIndex = u32(sourceRegion.layerOrDepth) / 6u;\n\
    var newCoord: vec3<f32>;\n\
    \n\
    switch(u32(sourceRegion.layerOrDepth) % 6u) {\n\
        case 0u: { newCoord = vec3<f32>(1.0, -v, -u); }\n\
        case 1u: { newCoord = vec3<f32>(-1.0, -v, u); }\n\
        case 2u: { newCoord = vec3<f32>(u, 1.0, v); }\n\
        case 3u: { newCoord = vec3<f32>(u, -1.0, -v); }\n\
        case 4u: { newCoord = vec3<f32>(u, -v, 1.0); }\n\
        case 5u: { newCoord = vec3<f32>(-u, -v, -1.0); }\n\
        default: { newCoord = vec3<f32>(0.0, 0.0, 0.0); }\n\
    }\n\
    \n\
    return textureSampleLevel(sourceTextureCubeArray, sourceSampler, newCoord, arrayIndex, f32(sourceRegion.mipLevel));\n\
}";

// NOTE: All of these required features are subject to change as we test it on different browsers and operating systems.
// Also, note that while Firefox's documentation *claims* that a lot of features are unsupported,
// I've been able to use a lot of them just fine (on Linux nonetheless), so I'm not sure what's up with that.

const WGPUFeatureName WEBGPU_INTERNAL_RequiredFeatures[] = {
    // These three all have 99.98% coverage on WebGPU devices.
    WGPUFeatureName_Depth32FloatStencil8,
    WGPUFeatureName_RG11B10UfloatRenderable,
    WGPUFeatureName_IndirectFirstInstance,
    // This one has 99.02%.
    WGPUFeatureName_CoreFeaturesAndLimits,
    // This one has 98%, and only because of Samsung's weird browser.
    WGPUFeatureName_DepthClipControl,
};

// These are features which we don't *need*, but they'd be really nice to have.
const WGPUFeatureName WEBGPU_INTERNAL_OptionalFeatures[] = {
    // This one has 95% (allegedly).
    WGPUFeatureName_BGRA8UnormStorage,

    // This one has 90%.
    WGPUFeatureName_Float32Filterable,
    // This one has 85%.
    WGPUFeatureName_Float32Blendable,

    // ASTC has 44%, while BC has 86%.
    WGPUFeatureName_TextureCompressionASTC,
    WGPUFeatureName_TextureCompressionASTCSliced3D,
    WGPUFeatureName_TextureCompressionBC,
    WGPUFeatureName_TextureCompressionBCSliced3D,

    // I have no idea what the support for these looks like.
    WGPUFeatureName_TextureFormatsTier1,
    WGPUFeatureName_TextureFormatsTier2,

    WGPUFeatureName_TimestampQuery,
};

static WGPUPresentMode SDLToWebGPU_PresentMode[] = {
    [SDL_GPU_PRESENTMODE_VSYNC] = WGPUPresentMode_Fifo,
    [SDL_GPU_PRESENTMODE_IMMEDIATE] = WGPUPresentMode_Immediate,
    [SDL_GPU_PRESENTMODE_MAILBOX] = WGPUPresentMode_Mailbox,
};

static WGPUTextureFormat SDLToWebGPU_TextureFormat[] = {
    [SDL_GPU_TEXTUREFORMAT_INVALID] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_A8_UNORM] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_R8_UNORM] = WGPUTextureFormat_R8Unorm,
    [SDL_GPU_TEXTUREFORMAT_R8G8_UNORM] = WGPUTextureFormat_RG8Unorm,
    [SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM] = WGPUTextureFormat_RGBA8Unorm,
    [SDL_GPU_TEXTUREFORMAT_R16_UNORM] = WGPUTextureFormat_R16Unorm,
    [SDL_GPU_TEXTUREFORMAT_R16G16_UNORM] = WGPUTextureFormat_RG16Unorm,
    [SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM] = WGPUTextureFormat_RGBA16Unorm,
    [SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM] = WGPUTextureFormat_RGB10A2Unorm,
    [SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM] = WGPUTextureFormat_BGRA8Unorm,
    [SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM] = WGPUTextureFormat_BC1RGBAUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM] = WGPUTextureFormat_BC2RGBAUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM] = WGPUTextureFormat_BC3RGBAUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM] = WGPUTextureFormat_BC4RUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM] = WGPUTextureFormat_BC5RGUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM] = WGPUTextureFormat_BC7RGBAUnorm,
    [SDL_GPU_TEXTUREFORMAT_BC6H_RGB_FLOAT] = WGPUTextureFormat_BC6HRGBFloat,
    [SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT] = WGPUTextureFormat_BC6HRGBUfloat,
    [SDL_GPU_TEXTUREFORMAT_R8_SNORM] = WGPUTextureFormat_R8Snorm,
    [SDL_GPU_TEXTUREFORMAT_R8G8_SNORM] = WGPUTextureFormat_RG8Snorm,
    [SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM] = WGPUTextureFormat_RGBA8Snorm,
    [SDL_GPU_TEXTUREFORMAT_R16_SNORM] = WGPUTextureFormat_R16Snorm,
    [SDL_GPU_TEXTUREFORMAT_R16G16_SNORM] = WGPUTextureFormat_RG16Snorm,
    [SDL_GPU_TEXTUREFORMAT_R16G16B16A16_SNORM] = WGPUTextureFormat_RGBA16Snorm,
    [SDL_GPU_TEXTUREFORMAT_R16_FLOAT] = WGPUTextureFormat_R16Float,
    [SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT] = WGPUTextureFormat_RG16Float,
    [SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT] = WGPUTextureFormat_RGBA16Float,
    [SDL_GPU_TEXTUREFORMAT_R32_FLOAT] = WGPUTextureFormat_R32Float,
    [SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT] = WGPUTextureFormat_RG32Float,
    [SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT] = WGPUTextureFormat_RGBA32Float,
    [SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT] = WGPUTextureFormat_RG11B10Ufloat,
    [SDL_GPU_TEXTUREFORMAT_R8_UINT] = WGPUTextureFormat_R8Uint,
    [SDL_GPU_TEXTUREFORMAT_R8G8_UINT] = WGPUTextureFormat_RG8Uint,
    [SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT] = WGPUTextureFormat_RGBA8Uint,
    [SDL_GPU_TEXTUREFORMAT_R16_UINT] = WGPUTextureFormat_R16Uint,
    [SDL_GPU_TEXTUREFORMAT_R16G16_UINT] = WGPUTextureFormat_RG16Uint,
    [SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT] = WGPUTextureFormat_RGBA16Uint,
    [SDL_GPU_TEXTUREFORMAT_R32_UINT] = WGPUTextureFormat_R32Uint,
    [SDL_GPU_TEXTUREFORMAT_R32G32_UINT] = WGPUTextureFormat_RG32Uint,
    [SDL_GPU_TEXTUREFORMAT_R32G32B32A32_UINT] = WGPUTextureFormat_RGBA32Uint,
    [SDL_GPU_TEXTUREFORMAT_R8_INT] = WGPUTextureFormat_R8Sint,
    [SDL_GPU_TEXTUREFORMAT_R8G8_INT] = WGPUTextureFormat_RG8Sint,
    [SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT] = WGPUTextureFormat_RGBA8Sint,
    [SDL_GPU_TEXTUREFORMAT_R16_INT] = WGPUTextureFormat_R16Sint,
    [SDL_GPU_TEXTUREFORMAT_R16G16_INT] = WGPUTextureFormat_RG16Sint,
    [SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT] = WGPUTextureFormat_RGBA16Sint,
    [SDL_GPU_TEXTUREFORMAT_R32_INT] = WGPUTextureFormat_R32Sint,
    [SDL_GPU_TEXTUREFORMAT_R32G32_INT] = WGPUTextureFormat_RG32Sint,
    [SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT] = WGPUTextureFormat_RGBA32Sint,
    [SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB] = WGPUTextureFormat_RGBA8UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB] = WGPUTextureFormat_BGRA8UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB] = WGPUTextureFormat_BC1RGBAUnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB] = WGPUTextureFormat_BC2RGBAUnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB] = WGPUTextureFormat_BC3RGBAUnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB] = WGPUTextureFormat_BC7RGBAUnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_D16_UNORM] = WGPUTextureFormat_Depth16Unorm,
    [SDL_GPU_TEXTUREFORMAT_D24_UNORM] = WGPUTextureFormat_Depth24Plus,
    [SDL_GPU_TEXTUREFORMAT_D32_FLOAT] = WGPUTextureFormat_Depth32Float,
    [SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT] = WGPUTextureFormat_Depth24PlusStencil8,
    [SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT] = WGPUTextureFormat_Depth32FloatStencil8,
    [SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM] = WGPUTextureFormat_ASTC4x4Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM] = WGPUTextureFormat_ASTC5x4Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM] = WGPUTextureFormat_ASTC5x5Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM] = WGPUTextureFormat_ASTC6x5Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM] = WGPUTextureFormat_ASTC6x6Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM] = WGPUTextureFormat_ASTC8x5Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM] = WGPUTextureFormat_ASTC8x6Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM] = WGPUTextureFormat_ASTC8x8Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM] = WGPUTextureFormat_ASTC10x5Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM] = WGPUTextureFormat_ASTC10x6Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM] = WGPUTextureFormat_ASTC10x8Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM] = WGPUTextureFormat_ASTC10x10Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM] = WGPUTextureFormat_ASTC12x10Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM] = WGPUTextureFormat_ASTC12x12Unorm,
    [SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM_SRGB] = WGPUTextureFormat_ASTC4x4UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM_SRGB] = WGPUTextureFormat_ASTC5x4UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM_SRGB] = WGPUTextureFormat_ASTC5x5UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM_SRGB] = WGPUTextureFormat_ASTC6x5UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM_SRGB] = WGPUTextureFormat_ASTC6x6UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM_SRGB] = WGPUTextureFormat_ASTC8x5UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM_SRGB] = WGPUTextureFormat_ASTC8x6UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM_SRGB] = WGPUTextureFormat_ASTC8x8UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM_SRGB] = WGPUTextureFormat_ASTC10x5UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM_SRGB] = WGPUTextureFormat_ASTC10x6UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM_SRGB] = WGPUTextureFormat_ASTC10x8UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM_SRGB] = WGPUTextureFormat_ASTC10x10UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM_SRGB] = WGPUTextureFormat_ASTC12x10UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM_SRGB] = WGPUTextureFormat_ASTC12x12UnormSrgb,
    [SDL_GPU_TEXTUREFORMAT_ASTC_4x4_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x4_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_5x5_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x5_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_6x6_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x5_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x6_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_8x8_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x5_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x6_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x8_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_10x10_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x10_FLOAT] = WGPUTextureFormat_Undefined,
    [SDL_GPU_TEXTUREFORMAT_ASTC_12x12_FLOAT] = WGPUTextureFormat_Undefined,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_TextureFormat, SDL_arraysize(SDLToWebGPU_TextureFormat) == SDL_GPU_TEXTUREFORMAT_MAX_ENUM_VALUE);

static WGPUTextureFormat SwapchainCompositionToFormat[] = {
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR] = WGPUTextureFormat_RGBA8Unorm,
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR] = WGPUTextureFormat_RGBA8UnormSrgb,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR] = WGPUTextureFormat_RGBA16Float,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084] = WGPUTextureFormat_RGB10A2Unorm
};

static WGPUTextureFormat SwapchainCompositionToFallbackFormat[] = {
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR] = WGPUTextureFormat_BGRA8Unorm,
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR] = WGPUTextureFormat_BGRA8UnormSrgb,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR] = WGPUTextureFormat_RGBA16Float,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084] = WGPUTextureFormat_RGB10A2Unorm
};

static SDL_GPUTextureFormat SwapchainCompositionToSDLFormat[] = {
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR] = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR] = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR] = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084] = SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM,
};

static SDL_GPUTextureFormat SwapchainCompositionToFallbackSDLFormat[] = {
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR] = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
    [SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR] = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR] = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
    [SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084] = SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM,
};

static WGPUVertexFormat SDLToWebGPU_VertexFormat[] = {
    [SDL_GPU_VERTEXELEMENTFORMAT_INVALID] = 0,
    [SDL_GPU_VERTEXELEMENTFORMAT_INT] = WGPUVertexFormat_Sint32,
    [SDL_GPU_VERTEXELEMENTFORMAT_INT2] = WGPUVertexFormat_Sint32x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_INT3] = WGPUVertexFormat_Sint32x3,
    [SDL_GPU_VERTEXELEMENTFORMAT_INT4] = WGPUVertexFormat_Sint32x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_UINT] = WGPUVertexFormat_Uint32,
    [SDL_GPU_VERTEXELEMENTFORMAT_UINT2] = WGPUVertexFormat_Uint32x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_UINT3] = WGPUVertexFormat_Uint32x3,
    [SDL_GPU_VERTEXELEMENTFORMAT_UINT4] = WGPUVertexFormat_Uint32x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_FLOAT] = WGPUVertexFormat_Float32,
    [SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2] = WGPUVertexFormat_Float32x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3] = WGPUVertexFormat_Float32x3,
    [SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4] = WGPUVertexFormat_Float32x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_BYTE2] = WGPUVertexFormat_Sint8x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_BYTE4] = WGPUVertexFormat_Sint8x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2] = WGPUVertexFormat_Uint8x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4] = WGPUVertexFormat_Uint8x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_BYTE2_NORM] = WGPUVertexFormat_Snorm8x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM] = WGPUVertexFormat_Snorm8x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2_NORM] = WGPUVertexFormat_Unorm8x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM] = WGPUVertexFormat_Unorm8x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_SHORT2] = WGPUVertexFormat_Sint16x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_SHORT4] = WGPUVertexFormat_Sint16x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_USHORT2] = WGPUVertexFormat_Uint16x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_USHORT4] = WGPUVertexFormat_Uint16x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM] = WGPUVertexFormat_Snorm16x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM] = WGPUVertexFormat_Snorm16x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM] = WGPUVertexFormat_Unorm16x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM] = WGPUVertexFormat_Unorm16x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_HALF2] = WGPUVertexFormat_Float16x2,
    [SDL_GPU_VERTEXELEMENTFORMAT_HALF4] = WGPUVertexFormat_Float16x4,
    [SDL_GPU_VERTEXELEMENTFORMAT_R10G10B10A2_UNORM] = WGPUVertexFormat_Unorm10_10_10_2,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_VertexFormat, SDL_arraysize(SDLToWebGPU_VertexFormat) == SDL_GPU_VERTEXELEMENTFORMAT_MAX_ENUM_VALUE);

static WGPUIndexFormat SDLToWebGPU_IndexFormat[] = {
    [SDL_GPU_INDEXELEMENTSIZE_16BIT] = WGPUIndexFormat_Uint16,
    [SDL_GPU_INDEXELEMENTSIZE_32BIT] = WGPUIndexFormat_Uint32,
};

static WGPUVertexStepMode SDLToWebGPU_VertexInputRate[] = {
    [SDL_GPU_VERTEXINPUTRATE_VERTEX] = WGPUVertexStepMode_Vertex,
    [SDL_GPU_VERTEXINPUTRATE_INSTANCE] = WGPUVertexStepMode_Instance,
};

static WGPUPrimitiveTopology SDLToWebGPU_PrimitiveType[] = {
    [SDL_GPU_PRIMITIVETYPE_TRIANGLELIST] = WGPUPrimitiveTopology_TriangleList,
    [SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP] = WGPUPrimitiveTopology_TriangleStrip,
    [SDL_GPU_PRIMITIVETYPE_LINELIST] = WGPUPrimitiveTopology_LineList,
    [SDL_GPU_PRIMITIVETYPE_LINESTRIP] = WGPUPrimitiveTopology_LineStrip,
    [SDL_GPU_PRIMITIVETYPE_POINTLIST] = WGPUPrimitiveTopology_PointList,
};

static WGPUCullMode SDLToWebGPU_CullMode[] = {
    [SDL_GPU_CULLMODE_NONE] = WGPUCullMode_None,
    [SDL_GPU_CULLMODE_FRONT] = WGPUCullMode_Front,
    [SDL_GPU_CULLMODE_BACK] = WGPUCullMode_Back,
};

static WGPUFrontFace SDLToWebGPU_FrontFace[] = {
    [SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE] = WGPUFrontFace_CCW,
    [SDL_GPU_FRONTFACE_CLOCKWISE] = WGPUFrontFace_CW
};

static WGPUBlendFactor SDLToWebGPU_BlendFactor[] = {
    [SDL_GPU_BLENDFACTOR_INVALID] = WGPUBlendFactor_Undefined,
    [SDL_GPU_BLENDFACTOR_ZERO] = WGPUBlendFactor_Zero,
    [SDL_GPU_BLENDFACTOR_ONE] = WGPUBlendFactor_One,
    [SDL_GPU_BLENDFACTOR_SRC_COLOR] = WGPUBlendFactor_Src,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR] = WGPUBlendFactor_OneMinusSrc,
    [SDL_GPU_BLENDFACTOR_DST_COLOR] = WGPUBlendFactor_Dst,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR] = WGPUBlendFactor_OneMinusDst,
    [SDL_GPU_BLENDFACTOR_SRC_ALPHA] = WGPUBlendFactor_SrcAlpha,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA] = WGPUBlendFactor_OneMinusSrcAlpha,
    [SDL_GPU_BLENDFACTOR_DST_ALPHA] = WGPUBlendFactor_DstAlpha,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA] = WGPUBlendFactor_OneMinusDstAlpha,
    [SDL_GPU_BLENDFACTOR_CONSTANT_COLOR] = WGPUBlendFactor_Constant,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR] = WGPUBlendFactor_OneMinusConstant,
    [SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE] = WGPUBlendFactor_SrcAlphaSaturated,
    [SDL_GPU_BLENDFACTOR_SRC1_COLOR] = WGPUBlendFactor_Src1,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_COLOR] = WGPUBlendFactor_OneMinusSrc1,
    [SDL_GPU_BLENDFACTOR_SRC1_ALPHA] = WGPUBlendFactor_Src1Alpha,
    [SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA] = WGPUBlendFactor_OneMinusSrc1Alpha,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_BlendFactor, SDL_arraysize(SDLToWebGPU_BlendFactor) == SDL_GPU_BLENDFACTOR_MAX_ENUM_VALUE);

static WGPUBlendOperation SDLToWebGPU_BlendOp[] = {
    [SDL_GPU_BLENDOP_INVALID] = WGPUBlendOperation_Undefined,
    [SDL_GPU_BLENDOP_ADD] = WGPUBlendOperation_Add,
    [SDL_GPU_BLENDOP_SUBTRACT] = WGPUBlendOperation_Subtract,
    [SDL_GPU_BLENDOP_REVERSE_SUBTRACT] = WGPUBlendOperation_ReverseSubtract,
    [SDL_GPU_BLENDOP_MIN] = WGPUBlendOperation_Min,
    [SDL_GPU_BLENDOP_MAX] = WGPUBlendOperation_Max,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_BlendOp, SDL_arraysize(SDLToWebGPU_BlendOp) == SDL_GPU_BLENDOP_MAX_ENUM_VALUE);

static WGPUCompareFunction SDLToWebGPU_CompareFunc[] = {
    [SDL_GPU_COMPAREOP_INVALID] = WGPUCompareFunction_Undefined,
    [SDL_GPU_COMPAREOP_NEVER] = WGPUCompareFunction_Never,
    [SDL_GPU_COMPAREOP_LESS] = WGPUCompareFunction_Less,
    [SDL_GPU_COMPAREOP_EQUAL] = WGPUCompareFunction_Equal,
    [SDL_GPU_COMPAREOP_LESS_OR_EQUAL] = WGPUCompareFunction_LessEqual,
    [SDL_GPU_COMPAREOP_GREATER] = WGPUCompareFunction_Greater,
    [SDL_GPU_COMPAREOP_NOT_EQUAL] = WGPUCompareFunction_NotEqual,
    [SDL_GPU_COMPAREOP_GREATER_OR_EQUAL] = WGPUCompareFunction_GreaterEqual,
    [SDL_GPU_COMPAREOP_ALWAYS] = WGPUCompareFunction_Always,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_CompareFunc, SDL_arraysize(SDLToWebGPU_CompareFunc) == SDL_GPU_COMPAREOP_MAX_ENUM_VALUE);

static WGPUStencilOperation SDLToWebGPU_StencilOp[] = {
    [SDL_GPU_STENCILOP_INVALID] = WGPUStencilOperation_Undefined, // INVALID
    [SDL_GPU_STENCILOP_KEEP] = WGPUStencilOperation_Keep,
    [SDL_GPU_STENCILOP_ZERO] = WGPUStencilOperation_Zero,
    [SDL_GPU_STENCILOP_REPLACE] = WGPUStencilOperation_Replace,
    [SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP] = WGPUStencilOperation_IncrementClamp,
    [SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP] = WGPUStencilOperation_DecrementClamp,
    [SDL_GPU_STENCILOP_INVERT] = WGPUStencilOperation_Invert,
    [SDL_GPU_STENCILOP_INCREMENT_AND_WRAP] = WGPUStencilOperation_IncrementWrap,
    [SDL_GPU_STENCILOP_DECREMENT_AND_WRAP] = WGPUStencilOperation_DecrementWrap,
};
SDL_COMPILE_TIME_ASSERT(SDLToWebGPU_StencilOp, SDL_arraysize(SDLToWebGPU_StencilOp) == SDL_GPU_STENCILOP_MAX_ENUM_VALUE);

static WGPULoadOp SDLToWebGPU_LoadOp[] = {
    [SDL_GPU_LOADOP_LOAD] = WGPULoadOp_Load,
    [SDL_GPU_LOADOP_CLEAR] = WGPULoadOp_Clear,
    [SDL_GPU_LOADOP_DONT_CARE] = WGPULoadOp_Clear,
};

static WGPUStoreOp SDLToWebGPU_StoreOp[] = {
    [SDL_GPU_STOREOP_STORE] = WGPUStoreOp_Store,
    [SDL_GPU_STOREOP_DONT_CARE] = WGPUStoreOp_Discard,
    [SDL_GPU_STOREOP_RESOLVE] = WGPUStoreOp_Discard,
    [SDL_GPU_STOREOP_RESOLVE_AND_STORE] = WGPUStoreOp_Store,
};

static WGPUFilterMode SDLToWebGPU_FilterMode[] = {
    [SDL_GPU_FILTER_NEAREST] = WGPUFilterMode_Nearest,
    [SDL_GPU_FILTER_LINEAR] = WGPUFilterMode_Linear
};

static WGPUMipmapFilterMode SDLToWebGPU_MipmapFilterMode[] = {
    [SDL_GPU_SAMPLERMIPMAPMODE_NEAREST] = WGPUMipmapFilterMode_Nearest,
    [SDL_GPU_SAMPLERMIPMAPMODE_LINEAR] = WGPUMipmapFilterMode_Linear,
};

static WGPUAddressMode SDLToWebGPU_AddressMode[] = {
    [SDL_GPU_SAMPLERADDRESSMODE_REPEAT] = WGPUAddressMode_Repeat,
    [SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT] = WGPUAddressMode_MirrorRepeat,
    [SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE] = WGPUAddressMode_ClampToEdge,
};

static WGPUTextureViewDimension SDLToWebGPU_TextureTypeToViewDimension[] = {
    [SDL_GPU_TEXTURETYPE_2D] = WGPUTextureViewDimension_2D,
    [SDL_GPU_TEXTURETYPE_2D_ARRAY] = WGPUTextureViewDimension_2DArray,
    [SDL_GPU_TEXTURETYPE_3D] = WGPUTextureViewDimension_3D,
    [SDL_GPU_TEXTURETYPE_CUBE] = WGPUTextureViewDimension_Cube,
    [SDL_GPU_TEXTURETYPE_CUBE_ARRAY] = WGPUTextureViewDimension_CubeArray,
};

static const char *WEBGPU_FeatureNameToString(WGPUFeatureName name)
{
    switch (name) {
    case WGPUFeatureName_CoreFeaturesAndLimits:
        return "WGPUFeatureName_CoreFeaturesAndLimits";
    case WGPUFeatureName_DepthClipControl:
        return "WGPUFeatureName_DepthClipControl";
    case WGPUFeatureName_Depth32FloatStencil8:
        return "WGPUFeatureName_Depth32FloatStencil8";
    case WGPUFeatureName_TextureCompressionBC:
        return "WGPUFeatureName_TextureCompressionBC";
    case WGPUFeatureName_TextureCompressionBCSliced3D:
        return "WGPUFeatureName_TextureCompressionBCSliced3D";
    case WGPUFeatureName_TextureCompressionETC2:
        return "WGPUFeatureName_TextureCompressionETC2";
    case WGPUFeatureName_TextureCompressionASTC:
        return "WGPUFeatureName_TextureCompressionASTC";
    case WGPUFeatureName_TextureCompressionASTCSliced3D:
        return "WGPUFeatureName_TextureCompressionASTCSliced3D";
    case WGPUFeatureName_TimestampQuery:
        return "WGPUFeatureName_TimestampQuery";
    case WGPUFeatureName_IndirectFirstInstance:
        return "WGPUFeatureName_IndirectFirstInstance";
    case WGPUFeatureName_ShaderF16:
        return "WGPUFeatureName_ShaderF16";
    case WGPUFeatureName_RG11B10UfloatRenderable:
        return "WGPUFeatureName_RG11B10UfloatRenderable";
    case WGPUFeatureName_BGRA8UnormStorage:
        return "WGPUFeatureName_BGRA8UnormStorage";
    case WGPUFeatureName_Float32Filterable:
        return "WGPUFeatureName_Float32Filterable";
    case WGPUFeatureName_Float32Blendable:
        return "WGPUFeatureName_Float32Blendable";
    case WGPUFeatureName_ClipDistances:
        return "WGPUFeatureName_ClipDistances";
    case WGPUFeatureName_DualSourceBlending:
        return "WGPUFeatureName_DualSourceBlending";
    case WGPUFeatureName_Subgroups:
        return "WGPUFeatureName_Subgroups";
    case WGPUFeatureName_TextureFormatsTier1:
        return "WGPUFeatureName_TextureFormatsTier1";
    case WGPUFeatureName_TextureFormatsTier2:
        return "WGPUFeatureName_TextureFormatsTier2";
    case WGPUFeatureName_PrimitiveIndex:
        return "WGPUFeatureName_PrimitiveIndex";
    case WGPUFeatureName_TextureComponentSwizzle:
        return "WGPUFeatureName_TextureComponentSwizzle";
    case WGPUFeatureName_SubgroupSizeControl:
        return "WGPUFeatureName_SubgroupSizeControl";
    case WGPUFeatureName_Force32:
        return "WGPUFeatureName_Force32";
    default:
        SDL_assert(!"Unsupported WGPUFeatureName");
        return "Unknown WGPUFeatureName";
    }
}

static WGPUTextureSampleType WebGPUTextureFormatToSampleType(WGPUTextureFormat format, bool supportsFloat32Unfilterable)
{
    switch (format) {
    case WGPUTextureFormat_R8Uint:
    case WGPUTextureFormat_RG8Uint:
    case WGPUTextureFormat_RGBA8Uint:
    case WGPUTextureFormat_R16Uint:
    case WGPUTextureFormat_RG16Uint:
    case WGPUTextureFormat_RGBA16Uint:
    case WGPUTextureFormat_R32Uint:
    case WGPUTextureFormat_RG32Uint:
    case WGPUTextureFormat_RGBA32Uint:
        return WGPUTextureSampleType_Uint;

    case WGPUTextureFormat_R8Sint:
    case WGPUTextureFormat_RG8Sint:
    case WGPUTextureFormat_RGBA8Sint:
    case WGPUTextureFormat_R16Sint:
    case WGPUTextureFormat_RG16Sint:
    case WGPUTextureFormat_RGBA16Sint:
    case WGPUTextureFormat_R32Sint:
    case WGPUTextureFormat_RG32Sint:
    case WGPUTextureFormat_RGBA32Sint:
        return WGPUTextureSampleType_Sint;

    // While there *is* a depth sampling type, we don't use it at all since it kinda sucks.
    // Unfilterable float's just better 99% of the time.
    case WGPUTextureFormat_Depth16Unorm:
    case WGPUTextureFormat_Depth24Plus:
    case WGPUTextureFormat_Depth32Float:
    // Only the depth of these is sampled.
    case WGPUTextureFormat_Depth24PlusStencil8:
    case WGPUTextureFormat_Depth32FloatStencil8:
        // Note that since we moved Float32Filterable to the needed features array, we'll always assume that float32 is filterable.
        return WGPUTextureSampleType_UnfilterableFloat;
    case WGPUTextureFormat_R32Float:
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RGBA32Float:
        return supportsFloat32Unfilterable ? WGPUTextureSampleType_Float : WGPUTextureSampleType_UnfilterableFloat;
    default:
        return WGPUTextureSampleType_Float;
    }
}

typedef struct WebGPUTexture WebGPUTexture;
typedef struct WebGPUTextureContainer WebGPUTextureContainer;
typedef struct WebGPUBuffer WebGPUBuffer;
typedef struct WebGPUBufferContainer WebGPUBufferContainer;
typedef struct WebGPUWindowData WebGPUWindowData;
typedef struct WebGPUFence WebGPUFence;
typedef struct WebGPUSubmittedCommandBuffer WebGPUSubmittedCommandBuffer;
typedef struct WebGPUQueuedDestroy WebGPUQueuedDestroy;

typedef struct WebGPURenderer
{
    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;

    // 0-3: Vertex
    // 4-7: Fragment
    // 8-11: Compute
    // Every command buffer starts with the active buffers, and uses the other ones when these are full.
    WebGPUBufferContainer *uniformBuffers[MAX_UNIFORM_BUFFERS_PER_STAGE * 3];
    // Pre-made bind groups for the active uniform buffers.
    // 0: Vertex, 1: Fragment, 2: Compute
    WGPUBindGroup uniformBufferBindGroups[3];
    // Pre-made bind group layouts for the uniforms.
    // 0: Vertex, 1: Fragment, 2: Compute
    WGPUBindGroupLayout uniformBufferBindGroupLayouts[3];

    WebGPUSubmittedCommandBuffer **submittedCommandBuffers;
    Uint32 submittedCommandBufferCapacity;
    Uint32 submittedCommandBufferCount;

    WebGPUQueuedDestroy **queuedDestroys;
    Uint32 queuedDestroyCount;
    Uint32 queuedDestroyCapacity;

    BlitPipelineCacheEntry *blitPipelines;

    WGPUQuerySet timestampQuerySet;
    WGPUQuerySet occlusionQuerySet;

    // A few texels of one byte, see WEBGPU_INTERNAL_CopyBufferToBuffer().
    WGPUTexture byteTexture;

    struct blitResources
    {
        SDL_GPUShader *blitVertexShader;
        SDL_GPUShader *blit2DShader;
        SDL_GPUShader *blit2DArrayShader;
        SDL_GPUShader *blit3DShader;
        SDL_GPUShader *blitCubeShader;
        SDL_GPUShader *blitCubeArrayShader;

        SDL_GPUSampler *blitNearestSampler;
        SDL_GPUSampler *blitLinearSampler;
    } blitResources;

    SDL_PropertiesID props;
    SDL_HashTable *bindGroupHashTable; // A cache of the renderer's bind groups.

    SDL_Mutex *destroyingSelfLock;
    SDL_Mutex *submittingCommandBufferLock;

    Uint32 maxFramesInFlight;
    Uint32 blitPipelineCount;
    Uint32 blitPipelineCapacity;

    SDL_AtomicInt numSubmissions;
    SDL_AtomicInt nextBindableResourceID;

    /**
     * How big can a buffer get until pseudo-mapping is disallowed due to memory usage concerns?
     */
    Uint64 pseudoMapBufferSizeThreshold;

    // For how many submissions can a bind group be unused until it's automatically freed?
    // Set to -1 to disable pruning, and 0 to instantly free it.
    int bindGroupsExpireAfter;

    bool debugMode;
    bool destroyingSelf;
    bool preferLowPower;
    bool clipDistance;
    bool dualSourceBlending;
} WebGPURenderer;

// TODO: Ooooh, I hate the windowing stuff in this backend.
struct WebGPUWindowData
{
    SDL_Window *window;
    WGPUSurface surface;

    SDL_GPUSwapchainComposition swapchainComposition;
    SDL_GPUPresentMode presentMode;

    // The currently configured surface width
    Uint32 surfaceWidth;
    // The currently configured surface height
    Uint32 surfaceHeight;

    bool surfaceDirty;
    bool shouldUseFallbackFormat;
};

typedef enum WebGPUBindGroupType
{
    // Vertex stage, sampler, sampled textures, and storage textures / buffers
    // Corresponds to group 0 in WGSL.
    WEBGPU_BINDGROUP_VERTEXSAMPLERSTORAGE,
    // Vertex stage, uniform buffers.
    // Corresponds to group 1 in WGSL.
    WEBGPU_BINDGROUP_VERTEXUNIFORMS,
    // Fragment stage, samplers & storage textures / buffers
    // Corresponds to group 2 in WGSL.
    WEBGPU_BINDGROUP_FRAGMENTSAMPLERSTORAGE,
    // Fragment stage, uniform buffers.
    // Corresponds to group 3 in WGSL.
    WEBGPU_BINDGROUP_FRAGMENTUNIFORMS,
    // Compute stage, samplers, sampled textures, and readonly storage textures / buffers
    // Corresponds to group 0 in WGSL.
    WEBGPU_BINDGROUP_COMPUTESAMPLERSTORAGE,
    // Compute stage, readwrite storage textures and buffers.
    // Corresponds to group 1 in WGSL.
    WEBGPU_BINDGROUP_COMPUTEREADWRITESTORAGE,
    // Compute stage, uniform buffers.
    // Corresponds to group 2 in WGSL.
    WEBGPU_BINDGROUP_COMPUTEUNIFORMS,
} WebGPUBindGroupType;

typedef enum WebGPUQueuedDestroyType
{
    WEBGPU_QUEUED_DESTROY_INVALID,
    WEBGPU_QUEUED_DESTROY_TEXTURE_CONTAINER,
    WEBGPU_QUEUED_DESTROY_TEXTURE,
    WEBGPU_QUEUED_DESTROY_SAMPLER,
    WEBGPU_QUEUED_DESTROY_BUFFER_CONTAINER,
    WEBGPU_QUEUED_DESTROY_BUFFER,
    WEBGPU_QUEUED_DESTROY_FENCE,
    WEBGPU_QUEUED_DESTROY_BIND_GROUP,
} WebGPUQueuedDestroyType;

typedef struct WebGPUBindGroupCacheKey
{
    WGPUShaderStage stage;

    Uint64 boundSamplersIDs[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    Uint64 boundTexturesIDs[MAX_TEXTURE_SAMPLERS_PER_STAGE];

    Uint64 boundReadWriteStorageTexturesIDs[MAX_STORAGE_TEXTURES_PER_STAGE];
    Uint64 boundReadOnlyStorageTexturesIDs[MAX_STORAGE_TEXTURES_PER_STAGE];

    Uint64 boundReadWriteStorageBuffersIDs[MAX_STORAGE_BUFFERS_PER_STAGE];
    Uint64 boundReadOnlyStorageBuffersIDs[MAX_STORAGE_BUFFERS_PER_STAGE];
} WebGPUBindGroupCacheKey;

typedef enum WebGPUBindGroupEntryType
{
    WEBGPU_BIND_GROUP_ENTRY_TYPE_UNKNOWN,
    WEBGPU_BIND_GROUP_ENTRY_TYPE_SAMPLER,
    WEBGPU_BIND_GROUP_ENTRY_TYPE_TEXTURE,
    WEBGPU_BIND_GROUP_ENTRY_TYPE_STORAGE_BUFFER,
    WEBGPU_BIND_GROUP_ENTRY_TYPE_STORAGE_TEXTURE,
} WebGPUBindGroupEntryType;

/**
 * This is pretty much an extended version of WebGPUBindGroupEntryType which includes
 * extra values for different variations of the same type.
 */
typedef enum WebGPUBindGroupLayoutEntryType
{
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_UNKNOWN,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER_NONFILTERING,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE_UNFILTERABLE,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER_READWRITE,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE,
    WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE_READWRITE,
} WebGPUBindGroupLayoutEntryType;

typedef struct WebGPUInferredBindGroupLayoutEntry
{
    union
    {
        struct sampler
        {
            WGPUSamplerBindingType bindType;
        } sampler;

        struct texture
        {
            WGPUTextureFormat format;
            WGPUTextureViewDimension dimension;

            bool isDepth;                // Is the texture a depth type? (E.g: texture_depth_2d)
            bool isMultisampled;         // Is the texture a multisampled type? (E.g: texture_multisampled_2d)
            bool isForciblyUnfilterable; // Is this texture unfilterable?
        } texture;

        struct storageTexture
        {
            WGPUTextureFormat format;
            WGPUTextureViewDimension dimension;
            WGPUStorageTextureAccess access;
        } storageTexture;

        struct storageBuffer
        {
            bool canRead;
            bool canWrite;
        } storageBuffer;
    };

    WebGPUBindGroupEntryType type;

    Uint32 group;   // The group this binding belongs to.
    Uint32 binding; // The binding slot this binding.... binds to. (Take a shot each time I say "bind", and you'll be dead in a minute.)
} WebGPUInferredBindGroupLayoutEntry;

typedef struct WebGPUBindGroup
{
    WGPUBindGroup bindGroup;

    WebGPUBindGroupCacheKey key;

    // The renderer's numSubmissions when this bind groups was last bound.
    // This is used to automatically send old, redunant bind groups to the shadow realm.
    SDL_AtomicInt lastUsedAtSubmission;

    // if this is true, nuke this bind group from orbit ASAP
    bool invalid;
} WebGPUBindGroup;

typedef enum WebGPUBufferType
{
    WEBGPU_BUFFER_TYPE_GPU,
    WEBGPU_BUFFER_TYPE_UNIFORM,
    WEBGPU_BUFFER_TYPE_TRANSFER_UPLOAD,
    WEBGPU_BUFFER_TYPE_TRANSFER_DOWNLOAD,
    // A transfer buffer which can only be accessed on the GPU.
    // This is used for texture copies where the user has not properly padded the data.
    // The GPUOnly transfer buffer acts as an intermediate.
    WEBGPU_BUFFER_TYPE_TRANSFER_GPUONLY,
} WebGPUBufferType;

struct WebGPUBuffer
{
    WebGPUBufferContainer *container;
    WGPUBuffer buffer;

    WebGPUBufferType type;
    SDL_GPUBufferUsageFlags usage;

    Uint64 size;

    // The resource's identifier. (Excellent documentation by yours truly, give me that pulitzer now)
    Uint64 identifier;
    SDL_AtomicInt referenceCount;
};

typedef enum WebGPUBufferMapState
{
    // Buffer is unmapped.
    MAP_STATE_UNMAPPED,
    // Buffer is mapped from GPU.
    MAP_STATE_MAPPED_GPU,
    // Buffer is pseudo-mapped.
    MAP_STATE_MAPPED_CPU,
} WebGPUBufferMapState;

struct WebGPUBufferContainer
{
    BufferCommonHeader header;

    WebGPUBuffer *activeBuffer;

    WebGPUBuffer **buffers;
    Uint32 bufferCapacity;
    Uint32 bufferCount;

    SDL_GPUBufferUsageFlags usageFlags;
    WebGPUBufferType bufferType;

    // Actually mapping stuff in WebGPU's really slow. So, we don't. Instead we allocate some memory,
    // say that's the mapped buffer, and then when you use it to copy something we call wgpuQueueWriteBuffer.
    // Now, this is only a thing for upload buffers. We obviously can't do this trick with download buffers.
    // However, this does increase performance SIGNIFIGANTLY if you're uploading data regularly.
    void *pseudoMappedRange;

    Uint32 size;

    // The map state of this buffer.
    // 0 = Not mapped.
    // 1 = Mapped from GPU (Accessing GPU memory directly)
    // 2 = Mapped on CPU (Pseudo-mapping, see above)
    Uint16 mapState;

    /**
     * Should this buffer be pseudo-mapped?
     */
    bool shouldPseudomap;
};

typedef struct WebGPUTextureView
{
    WGPUTextureView view;
    WGPUTextureViewDimension dimension; // A single face of a cube is a 2D texture.
    WebGPUTexture *parent;

    Uint64 identifier;
} WebGPUTextureView;

struct WebGPUTexture
{
    WebGPUTextureContainer *container;

    WGPUTexture texture;
    WGPUTextureAspect aspect;
    WebGPUTextureView *fullTextureView;
    WebGPUTextureView *storageTextureView; // For read-only storage. NULL if the texture can't be used for that.
    WebGPUTextureView **textureViews;

    SDL_GPUTextureType type;
    SDL_GPUTextureFormat format;
    SDL_GPUSampleCount sampleCount;
    SDL_AtomicInt referenceCount;

    Uint32 textureViewCount;
    Uint32 textureViewCapacity;
};

struct WebGPUTextureContainer
{
    TextureCommonHeader header;

    WebGPUTexture *activeTexture;
    bool isSwapchainTexture;

    Uint32 textureCapacity;
    Uint32 textureCount;
    WebGPUTexture **textures;
};

typedef struct WebGPUSampler
{
    WGPUSampler sampler;

    // This is a fallback sampler for non-filterable texture formats.
    // This sampler always defaults to NEAREST, and does not support anisotropy.
    WGPUSampler fallbackSampler;
    Uint64 identifier;

    SDL_AtomicInt referenceCount;
} WebGPUSampler;

typedef struct WebGPUFence
{
    WGPUFutureWaitInfo future;
    bool signaled;
} WebGPUFence;

typedef struct WebGPUQueuedResourceBindSampler
{
    WGPUShaderStage visibleTo;
    WebGPUSampler *sampler;
    WebGPUTextureView *textureView;

    Uint64 samplerIdentifier;
    Uint64 textureIdentifier;

    Uint16 slot;
} WebGPUQueuedResourceBindSampler;

typedef struct WebGPUQueuedResourceBindStorageTexture
{
    WGPUShaderStage visibleTo;
    WebGPUTextureView *storageTextureView;

    Uint64 identifier;
    Uint16 slot;
    // if false, storage texture is read-only
    bool canWrite;
} WebGPUQueuedResourceBindStorageTexture;

typedef struct WebGPUQueuedResourceBindStorageBuffer
{
    WGPUShaderStage visibleTo;
    WebGPUBuffer *storageBuffer;

    Uint64 identifier;
    Uint16 slot;
    // if false, storage buffer is read-only
    bool canWrite;
} WebGPUQueuedResourceBindStorageBuffer;

typedef struct WebGPUQueuedResourceBindUniformBuffer
{
    Uint32 length;
    // Stage-relative
    // (they're cousins)
    Uint32 slot;
} WebGPUQueuedResourceBindUniformBuffer;

typedef struct WebGPUQueuedResourceBindVertexBuffer
{
    WebGPUBuffer *buffer;
    Uint32 offset;

    const char *identifier;
    Uint16 slot;
} WebGPUQueuedResourceBindVertexBuffer;

typedef struct WebGPUQueuedResourceBindIndexBuffer
{
    WebGPUBuffer *buffer;

    const char *identifier;
    Uint32 offset;
} WebGPUQueuedResourceBindIndexBuffer;

typedef struct WebGPUQueuedUniformDataUpload
{
    void *data;

    WebGPUBuffer *buffer;
    Uint64 offset;
    Uint32 length;
} WebGPUQueuedUniformDataUpload;

typedef struct WebGPUQueuedDestroy
{
    WebGPUQueuedDestroyType type;
    union
    {
        WebGPUTextureContainer *textureContainer;
        WebGPUTexture *texture;
        WebGPUSampler *sampler;

        WebGPUBufferContainer *bufferContainer;
        WebGPUBuffer *buffer;

        WebGPUFence *fence;
        WebGPUBindGroup *bindGroup;
    } resource;

    // Just used for debugging. If this is above 100 it'll log to the console that this resource is very stubborn.
    Uint32 destroysAttempted;
} WebGPUQueuedDestroy;

typedef struct WebGPUShaderBindGroupLayouts
{
    WGPUBindGroupLayout samplerStorageBindGroupLayout;
    WGPUBindGroupLayout uniformBindGroupLayout;
} WebGPUShaderBindGroupLayouts;

typedef struct WebGPUComputeShaderBindGroupLayouts
{
    WGPUBindGroupLayout samplerStorageBindGroupLayout;
    WGPUBindGroupLayout readWriteStorageBindGroupLayout;
    WGPUBindGroupLayout uniformBindGroupLayout;
} WebGPUComputeShaderBindGroupLayouts;

typedef struct WebGPUShader
{
    ShaderCommonHeader header;

    WGPUShaderModule shader;

    char *entrypoint;
    SDL_GPUShaderStage stage;

    // More resources than these can be bound.
    Uint32 numSamplers;
    Uint32 numReadOnlyStorageTextures;
    Uint32 numReadOnlyStorageBuffers;
    Uint32 numReadWriteStorageTextures;
    Uint32 numReadWriteStorageBuffers;

    SDL_AtomicInt referenceCount;
    bool shouldFree;
} WebGPUShader;

typedef struct WebGPUGraphicsPipeline
{
    // FIXME: This is never filled in.
    GraphicsPipelineCommonHeader header;

    WGPURenderPipeline pipeline;
    WebGPUShaderBindGroupLayouts vertexBindGroupLayouts;
    WebGPUShaderBindGroupLayouts fragmentBindGroupLayouts;

    SDL_GPUGraphicsPipelineCreateInfo createInfo;

    // Strips can only be drawn with this type of indices. Undefined for other primitives.
    WGPUIndexFormat stripIndexFormat;

    // The kinds of bindings that the pipeline was created for. It is created again if they change.
    Uint32 currentPipelineHash;
    bool hasBeenCreated;
} WebGPUGraphicsPipeline;

typedef struct WebGPUComputePipeline
{
    // FIXME: This is also never filled in.
    ComputePipelineCommonHeader header;

    WGPUComputePipeline pipeline;
    WebGPUComputeShaderBindGroupLayouts bindGroupLayouts;

    SDL_GPUComputePipelineCreateInfo createInfo;

    // Same thing here.
    Uint32 currentPipelineHash;
    bool hasBeenCreated;
} WebGPUComputePipeline;

typedef struct WebGPUOffsetBufferBinding
{
    WebGPUBuffer *buffer;
    Uint32 offset;
} WebGPUOffsetBufferBinding;

struct WebGPUSubmittedCommandBuffer
{
    WebGPUFence *fence;

    WebGPUBuffer **usedBuffers;
    Uint32 usedBufferCount;
    Uint32 usedBufferCapacity;

    WebGPUTexture **usedTextures;
    Uint32 usedTextureCount;
    Uint32 usedTextureCapacity;

    WebGPUSampler **usedSamplers;
    Uint32 usedSamplerCount;
    Uint32 usedSamplerCapacity;
};

typedef struct WebGPUCommandBuffer
{
    CommandBufferCommonHeader common;

    WebGPURenderer *renderer;

    WGPUCommandEncoder encoder;
    WGPUQueue queue;
    WGPUDevice device;
    WGPUInstance instance;

    WGPURenderPassEncoder renderPassEncoder;
    WGPUComputePassEncoder computePassEncoder;

    WebGPUGraphicsPipeline *boundGraphicsPipeline;
    WebGPUComputePipeline *boundComputePipeline;

    WebGPUSubmittedCommandBuffer submitted;

    // These'll run right before the command buffer is submitted.
    WebGPUQueuedUniformDataUpload *queuedUniformUploads;

    // The buffers that uniform data is pushed to, and their indices in the renderer's uniform buffers.
    WebGPUBuffer *uniformBuffers[MAX_UNIFORM_BUFFERS_PER_STAGE * 3];
    Uint32 uniformBufferIndices[MAX_UNIFORM_BUFFERS_PER_STAGE * 3];
    // The bind groups for them. A stage that only uses the active buffers has the one of the renderer, and this is NULL.
    WGPUBindGroup uniformBindGroups[3];

    WebGPUBuffer *timestampQueryBuffer;
    Uint32 timestampQueryOffsets[2];

    WebGPUBuffer *occlusionQueryBuffer;
    Uint32 occlusionQueryOffsets[MAX_OCCLUSION_QUERIES_PER_PASS];
    Uint32 occlusionQueryCount;

    Uint32 numQueuedUniformUploads;
    Uint32 queuedUniformUploadCapacity;

    size_t totalUniformDataLen;

    bool hasBoundGraphicsPipeline;
    bool hasBoundComputePipeline;

    struct vertexStageBinds
    {
        WebGPUSampler *boundSamplers[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundTextures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundReadOnlyStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUTextureView *boundReadWriteStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUBuffer *boundReadOnlyStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];
        WebGPUBuffer *boundReadWriteStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];
        WebGPUOffsetBufferBinding boundVertexBuffers[MAX_VERTEX_BUFFERS];
        WebGPUOffsetBufferBinding boundIndexBuffer;

        WGPUIndexFormat indexFormat;

        Uint32 currentUniformWriteOffsets[4];
        Uint32 currentUniformReadOffsets[4];

        bool shouldBindVertexBuffers;
        bool shouldBindIndexBuffer;
        bool samplerStorageBindGroupOutdated;
        bool uniformBindGroupOutdated; // The bind group itself can never become outdated, but the read offsets can.
    } vertexStageBinds;

    struct fragmentStageBinds
    {
        WebGPUSampler *boundSamplers[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundTextures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundReadOnlyStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUTextureView *boundReadWriteStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUBuffer *boundReadOnlyStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];
        WebGPUBuffer *boundReadWriteStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];

        Uint32 currentUniformWriteOffsets[4];
        Uint32 currentUniformReadOffsets[4];

        bool samplerStorageBindGroupOutdated;
        bool uniformBindGroupOutdated; // The bind group itself can never become outdated, but the read offsets can.
    } fragmentStageBinds;

    struct computeStageBinds
    {
        WebGPUSampler *boundSamplers[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundTextures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
        WebGPUTextureView *boundReadOnlyStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUTextureView *boundReadWriteStorageTextures[MAX_STORAGE_TEXTURES_PER_STAGE];
        WebGPUBuffer *boundReadOnlyStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];
        WebGPUBuffer *boundReadWriteStorageBuffers[MAX_STORAGE_BUFFERS_PER_STAGE];

        Uint32 currentUniformWriteOffsets[4];
        Uint32 currentUniformReadOffsets[4];

        bool samplerStorageBindGroupOutdated;
        bool readWriteStorageBindGroupOutdated;
        bool uniformBindGroupOutdated;
    } computeStageBinds;

    Uint32 surfaceCount;
    Uint32 surfaceCapacity;
    WGPUSurface *surfaces;

    Uint32 swapchainTextureCount;
    Uint32 swapchainTextureCapacity;
    WebGPUTextureContainer **acquiredSwapchainTextures;

    // These are used to ensure that the end-user doesn't use a scissor
    // that's larger than the smallest color target's, since WebGPU disallows
    // that and will die a horrible, painful death from even considering it
    Uint32 smallestColorTargetW;
    Uint32 smallestColorTargetH;
} WebGPUCommandBuffer;

static void
WEBGPU_INTERNAL_FenceCallback(WGPUQueueWorkDoneStatus status, WGPUStringView message, void *fence, void *unused)
{
    if (fence != NULL) {
        // We're just gonna presume this never fails since that's easier
        ((WebGPUFence *)fence)->signaled = true;
    }
}

static void
WEBGPU_INTERNAL_UncapturedErrorCallback(WGPUDevice const *device, WGPUErrorType type, WGPUStringView message, void *renderer, void *unused)
{
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "WebGPU uncaptured error!\n%s", message.data);

    if (((WebGPURenderer *)renderer)->debugMode) {
        SDL_assert_release(!"Uncaptured WebGPU error, message has been logged to SDL_LOG_CATEGORY_GPU");
    }
}

// A 3D texture has no layers, so all of its slices are in the same view.
static inline WebGPUTextureView *WEBGPU_INTERNAL_GetTextureView(WebGPUTexture *texture, Uint32 layerOrDepthPlane, Uint32 level)
{
    if (texture->container && texture->container->isSwapchainTexture) {
        return texture->fullTextureView;
    }

    Uint32 layer = texture->type == SDL_GPU_TEXTURETYPE_3D ? 0 : layerOrDepthPlane;

    return texture->textureViews[(layer * wgpuTextureGetMipLevelCount(texture->texture)) + level];
}

// oh my god these functions were so annoying to write out
static bool WEBGPU_INTERNAL_TextureFormatSupportsBlending(WGPUTextureFormat format, WebGPURenderer *renderer)
{
    switch (format) {
    // always blendable
    case WGPUTextureFormat_R8Unorm:
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    case WGPUTextureFormat_R16Float:
    case WGPUTextureFormat_RG8Unorm:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RG16Float:
    case WGPUTextureFormat_RGBA8Unorm:
    case WGPUTextureFormat_BGRA8Unorm:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
    case WGPUTextureFormat_RGBA16Float:
    case WGPUTextureFormat_RGBA8UnormSrgb:
    case WGPUTextureFormat_BGRA8UnormSrgb:
    case WGPUTextureFormat_RGB10A2Unorm:
        return true;

    // requires tier 1
    case WGPUTextureFormat_R8Snorm:
    case WGPUTextureFormat_RG8Snorm:
    case WGPUTextureFormat_RGBA8Snorm:
        return WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1);

    // these require float32-blendable
    case WGPUTextureFormat_R32Float:
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RGBA32Float:
        return WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_Float32Blendable);

    // rg11b10ufloat is a special princess and requires its own feature
    case WGPUTextureFormat_RG11B10Ufloat:
        return WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_RG11B10UfloatRenderable);

    // never blendable
    // NOTE: i struggled a bit wondering if I should explicitly define the unsupported ones,
    // but I decided against it since it'd be a giant block of code (80 formats!)
    // if the pros think it'd be better to have them explicit though, i'll add them back
    default:
        return false;
    }
}

// there might be some inaccuracies here i've just been copying directly from the spec with my meaty, flawed eyes
static bool WEBGPU_INTERNAL_TextureFormatSupportsStorageAccess(WebGPURenderer *renderer, WGPUTextureFormat format, WGPUStorageTextureAccess access)
{
    // Shortened names for convience
    const bool t1 = WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1);
    const bool t2 = WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier2);

    switch (format) {
    // always supports all accesses
    case WGPUTextureFormat_R32Uint:
    case WGPUTextureFormat_R32Sint:
    case WGPUTextureFormat_R32Float:
        return true;

    // always supports write-only & read-only, read-write is supported with tier 2
    case WGPUTextureFormat_RGBA8Uint:
    case WGPUTextureFormat_RGBA8Sint:
    case WGPUTextureFormat_RGBA8Unorm:
    case WGPUTextureFormat_RGBA16Uint:
    case WGPUTextureFormat_RGBA16Sint:
    case WGPUTextureFormat_RGBA32Uint:
    case WGPUTextureFormat_RGBA32Sint:
    case WGPUTextureFormat_RGBA16Float:
    case WGPUTextureFormat_RGBA32Float:
        return access != WGPUStorageTextureAccess_ReadWrite || t2;

    // always supports write-only & read-only, read-write is not supported
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_R16Snorm:
    // RG32 technically requires the "core-features-and-limits" feature so we could check for it,
    // but since it's required for the WebGPU backend, we'll pretty safely assume that it's enabled.
    case WGPUTextureFormat_RG32Uint:
    case WGPUTextureFormat_RG32Sint:
    case WGPUTextureFormat_RG32Float:
    case WGPUTextureFormat_RG16Unorm:
    case WGPUTextureFormat_RG16Snorm:
    case WGPUTextureFormat_RGBA8Snorm:
    case WGPUTextureFormat_RGBA16Unorm:
    case WGPUTextureFormat_RGBA16Snorm:
        return access != WGPUStorageTextureAccess_ReadWrite;

    // supports write-only & read-only with t1, read-write with t2
    case WGPUTextureFormat_R8Uint:
    case WGPUTextureFormat_R8Sint:
    case WGPUTextureFormat_R8Unorm:
    case WGPUTextureFormat_R16Uint:
    case WGPUTextureFormat_R16Sint:
    case WGPUTextureFormat_R16Float:
        return (access != WGPUStorageTextureAccess_ReadWrite && t1) || t2;

    // supports write-only & read-only wtih t1, read-write is not supported
    case WGPUTextureFormat_R8Snorm:
    case WGPUTextureFormat_RG8Uint:
    case WGPUTextureFormat_RG8Sint:
    case WGPUTextureFormat_RG8Snorm:
    case WGPUTextureFormat_RG8Unorm:
    case WGPUTextureFormat_RG16Uint:
    case WGPUTextureFormat_RG16Sint:
    case WGPUTextureFormat_RG16Float:
    case WGPUTextureFormat_RGB10A2Uint:
    case WGPUTextureFormat_RGB10A2Unorm:
    case WGPUTextureFormat_RG11B10Ufloat:
        return access != WGPUStorageTextureAccess_ReadWrite && t1;

    // supports write-only with bgra8unorm-storage feature
    case WGPUTextureFormat_BGRA8Unorm:
        return access == WGPUStorageTextureAccess_WriteOnly && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_BGRA8UnormStorage);

    // if not explicitly said to be fine, a texture format will be treated as unsupported
    // see WEBGPU_INTERNAL_TextureFormatSupportsBlending for my reasoning behind this
    default:
        return false;
    }
};

static void WEBGPU_INTERNAL_SetStringViewProperty(SDL_PropertiesID props, const char *name, WGPUStringView value)
{
    char *string;

    if (!value.data || value.length == 0 || *value.data == '\0') {
        return;
    }

    if (value.length == WGPU_STRLEN) {
        SDL_SetStringProperty(props, name, value.data);
    } else {
        string = SDL_strndup(value.data, value.length);
        if (string) {
            SDL_SetStringProperty(props, name, string);
            SDL_free(string);
        }
    }
}

static void WEBGPU_INTERNAL_InitDeviceProperties(WebGPURenderer *renderer)
{
    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;

    renderer->props = SDL_CreateProperties();

    if (wgpuAdapterGetInfo(renderer->adapter, &info) == WGPUStatus_Success) {
        WEBGPU_INTERNAL_SetStringViewProperty(renderer->props, SDL_PROP_GPU_DEVICE_NAME_STRING, info.device);
        WEBGPU_INTERNAL_SetStringViewProperty(renderer->props, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, info.description);
        wgpuAdapterInfoFreeMembers(info);
    }
}

static SDL_PropertiesID WEBGPU_GetDeviceProperties(
    SDL_GPUDevice *device)
{
    WebGPURenderer *renderer = (WebGPURenderer *)device->driverData;
    return renderer->props;
}

static void WEBGPU_INTERNAL_DeviceLostCallback(WGPUDevice const *device, WGPUDeviceLostReason reason, WGPUStringView message, void *renderer, void *unused)
{
    if (!((WebGPURenderer *)renderer)->destroyingSelf && ((WebGPURenderer *)renderer)->debugMode) {
        // TODO: I couldn't really figure out how to write a good error message here?
        SDL_assert_release(!"WebGPU device has been lost.");
    }
}

static void WEBGPU_INTERNAL_RequestAdapterCallback(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void *_adapter, void *unused)
{
    if (status == WGPURequestAdapterStatus_Success) {
        *((WGPUAdapter *)_adapter) = adapter;
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Requesting WebGPU adapter failed!\n'%s'", message.data);
    }
}

static void
WEBGPU_INTERNAL_RequestDeviceCallback(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void *_device, void *unused)
{
    if (status == WGPURequestDeviceStatus_Success) {
        *((WGPUDevice *)_device) = device;
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Requesting WebGPU device failed!\n'%s'", message.data);
    }
}

// Generate an FNV-1a hash for this data.
//
// This hash function is based on Landon Curt Noll's hash_32a.c FNV-1a implementation.
// https://github.com/lcn2/fnv/blob/master/hash_32a.c
static Uint32 WEBGPU_INTERNAL_GenFNV1aHash(Uint32 initialHash, const void *data, Uint32 size)
{
    Uint32 hash = initialHash;

    const unsigned char *slice = (const unsigned char *)data;
    const unsigned char *endOfData = slice + size;

    while (slice < endOfData) {
        hash ^= (Uint32)*slice++;
        hash *= 0x01000193;
    }

    return hash;
}

static Uint32 WEBGPU_INTERNAL_HashBindGroupKey(void *unused, const void *key)
{
    Uint32 bufferSize = sizeof(WebGPUBindGroupCacheKey);

    return WEBGPU_INTERNAL_GenFNV1aHash(0, key, bufferSize);
}

static void WEBGPU_INTERNAL_DestroyCachedBindGroupAndKey(void *unused, const void *key, const void *value)
{
    WebGPUBindGroup *bindGroup = (WebGPUBindGroup *)value; // "Bu-bu-but that's a const pointe-" shh my child, segmentation faults don't happen if you're pure of heart
    if (bindGroup == NULL) {
        return;
    }

    wgpuBindGroupRelease(bindGroup->bindGroup);
    SDL_free(bindGroup);
}

static bool WEBGPU_INTERNAL_MatchHashedBindGroupKey(void *unused, const void *a, const void *b)
{
    return SDL_memcmp(a, b, sizeof(WebGPUBindGroupCacheKey)) == 0;
}

static inline void WEBGPU_INTERNAL_RegisterQueuedDestroy(WebGPURenderer *renderer, WebGPUQueuedDestroy *destroy)
{
    SDL_LockMutex(renderer->submittingCommandBufferLock);
    WEBGPU_INTERNAL_InsertElementIntoArray(renderer->queuedDestroys, renderer->queuedDestroyCapacity,
                                           renderer->queuedDestroyCount, WebGPUQueuedDestroy *, destroy);
    SDL_UnlockMutex(renderer->submittingCommandBufferLock);
}

static void WEBGPU_INTERNAL_TrackBuffer(WebGPUCommandBuffer *commandBuffer, WebGPUBuffer *buffer)
{
    TRACK_RESOURCE(buffer, WebGPUBuffer *, usedBuffers, usedBufferCount, usedBufferCapacity, buffer->referenceCount);
}

static void WEBGPU_INTERNAL_TrackTexture(WebGPUCommandBuffer *commandBuffer, WebGPUTexture *texture)
{
    TRACK_RESOURCE(texture, WebGPUTexture *, usedTextures, usedTextureCount, usedTextureCapacity, texture->referenceCount);
}

static void WEBGPU_INTERNAL_TrackSampler(WebGPUCommandBuffer *commandBuffer, WebGPUSampler *sampler)
{
    TRACK_RESOURCE(sampler, WebGPUSampler *, usedSamplers, usedSamplerCount, usedSamplerCapacity, sampler->referenceCount);
}

static void WEBGPU_INTERNAL_QueueTextureContainerForRelease(WebGPURenderer *renderer, WebGPUTextureContainer *container)
{
    WebGPUQueuedDestroy *destroy = NULL;
    if (container == NULL) {
        return;
    }

    destroy = SDL_calloc(1, sizeof(*destroy));
    destroy->type = WEBGPU_QUEUED_DESTROY_TEXTURE_CONTAINER;
    destroy->resource.textureContainer = container;

    WEBGPU_INTERNAL_RegisterQueuedDestroy(renderer, destroy);
}

static void WEBGPU_INTERNAL_QueueSamplerForRelease(WebGPURenderer *renderer, WebGPUSampler *sampler)
{
    WebGPUQueuedDestroy *destroy = NULL;
    if (sampler == NULL) {
        return;
    }

    destroy = SDL_calloc(1, sizeof(*destroy));
    destroy->type = WEBGPU_QUEUED_DESTROY_SAMPLER;
    destroy->resource.sampler = sampler;

    WEBGPU_INTERNAL_RegisterQueuedDestroy(renderer, destroy);
}

static void WEBGPU_INTERNAL_QueueBufferContainerForRelease(WebGPURenderer *renderer, WebGPUBufferContainer *container)
{
    WebGPUQueuedDestroy *destroy = NULL;
    if (container == NULL) {
        return;
    }

    destroy = SDL_calloc(1, sizeof(*destroy));
    destroy->type = WEBGPU_QUEUED_DESTROY_BUFFER_CONTAINER;
    destroy->resource.bufferContainer = container;

    WEBGPU_INTERNAL_RegisterQueuedDestroy(renderer, destroy);
}

static void WEBGPU_INTERNAL_QueueFenceForRelease(WebGPURenderer *renderer, WebGPUFence *fence)
{
    WebGPUQueuedDestroy *destroy = NULL;
    if (fence == NULL) {
        return;
    }

    destroy = SDL_calloc(1, sizeof(*destroy));
    destroy->type = WEBGPU_QUEUED_DESTROY_FENCE;
    destroy->resource.fence = fence;

    WEBGPU_INTERNAL_RegisterQueuedDestroy(renderer, destroy);
}

static void WEBGPU_INTERNAL_QueueBindGroupForRelease(WebGPURenderer *renderer, WebGPUBindGroup *bindGroup)
{
    WebGPUQueuedDestroy *destroy = NULL;
    if (bindGroup == NULL) {
        return;
    }

    destroy = SDL_calloc(1, sizeof(*destroy));
    destroy->type = WEBGPU_QUEUED_DESTROY_BIND_GROUP;
    destroy->resource.bindGroup = bindGroup;

    WEBGPU_INTERNAL_RegisterQueuedDestroy(renderer, destroy);
}

// This returns false if any of the required features are unsupported.
static bool WEBGPU_INTERNAL_GetSupportedFeatures(WGPUAdapter adapter, WGPUFeatureName **_features, Uint32 *_numFeatures, bool clipDistances, bool dualSourceBlending, bool debugMode)
{
    WGPUFeatureName *features = NULL;

    Uint32 featureCapacity = SDL_arraysize(WEBGPU_INTERNAL_RequiredFeatures) + SDL_arraysize(WEBGPU_INTERNAL_OptionalFeatures) + 2;
    Uint32 numFeatures = 0;

    // We won't bother allocating a features array if _features is NULL
    if (_features) {
        features = SDL_calloc(featureCapacity, sizeof(*features));
    }

    if (clipDistances) {
        if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_ClipDistances)) {
            if (features) {
                features[numFeatures++] = WGPUFeatureName_ClipDistances;
            }
        } else {
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "WebGPU adapter does not support required feature \"%s\"!", WEBGPU_FeatureNameToString(WGPUFeatureName_ClipDistances));
            goto unsupported;
        }
    }

    if (dualSourceBlending) {
        if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_DualSourceBlending)) {
            if (features) {
                features[numFeatures++] = WGPUFeatureName_DualSourceBlending;
            }
        } else {
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "WebGPU adapter does not support required feature \"%s\"!", WEBGPU_FeatureNameToString(WGPUFeatureName_DualSourceBlending));
            goto unsupported;
        }
    }

    for (int i = 0; i < SDL_arraysize(WEBGPU_INTERNAL_RequiredFeatures); i++) {
        if (wgpuAdapterHasFeature(adapter, WEBGPU_INTERNAL_RequiredFeatures[i])) {
            if (features) {
                features[numFeatures++] = WEBGPU_INTERNAL_RequiredFeatures[i];
            }
        } else {
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "WebGPU adapter does not support required feature \"%s\"!", WEBGPU_FeatureNameToString(WEBGPU_INTERNAL_RequiredFeatures[i]));
            goto unsupported;
        }
    }

    for (int i = 0; i < SDL_arraysize(WEBGPU_INTERNAL_OptionalFeatures); i++) {
        if (wgpuAdapterHasFeature(adapter, WEBGPU_INTERNAL_OptionalFeatures[i])) {
            if (features) {
                features[numFeatures++] = WEBGPU_INTERNAL_OptionalFeatures[i];
            }
        } else if (debugMode) {
            SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "WebGPU adapter does not support optional feature \"%s\".", WEBGPU_FeatureNameToString(WEBGPU_INTERNAL_OptionalFeatures[i]));
        }
    };

    if (_features) {
        *_features = features;
    }
    if (_numFeatures) {
        *_numFeatures = numFeatures;
    }

    return true;

unsupported:
    SDL_free(features);

    if (_features) {
        *_features = NULL;
    }
    if (_numFeatures) {
        *_numFeatures = 0;
    }

    return false;
}

static void WEBGPU_INTERNAL_RequestAdapter(WGPUInstance instance, WGPUAdapter *adapter, bool preferLowPower)
{
    WGPURequestAdapterOptions adapterReqOptions = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;

    adapterReqOptions.powerPreference = preferLowPower ? WGPUPowerPreference_LowPower : WGPUPowerPreference_HighPerformance;

    WGPUFuture future = wgpuInstanceRequestAdapter(instance, &adapterReqOptions, (WGPURequestAdapterCallbackInfo){
                                                                                     .callback = WEBGPU_INTERNAL_RequestAdapterCallback,
                                                                                     .mode = WGPUCallbackMode_WaitAnyOnly,
                                                                                     .nextInChain = NULL,
                                                                                     .userdata1 = adapter,
                                                                                     .userdata2 = NULL,
                                                                                 });

    WGPUFutureWaitInfo waitInfo = {
        future,
        false,
    };

    while (!waitInfo.completed) {
        wgpuInstanceWaitAny(instance, 1, &waitInfo, 0);
        WEBGPU_INTERNAL_Spin();
    }
}

static void WEBGPU_INTERNAL_RequestDevice(WebGPURenderer *renderer)
{
    WGPUDeviceDescriptor deviceDesc = WGPU_DEVICE_DESCRIPTOR_INIT;
    WGPUFeatureName *features = NULL;
    Uint32 numFeatures = 0;

    if (!WEBGPU_INTERNAL_GetSupportedFeatures(renderer->adapter, &features, &numFeatures, renderer->clipDistance, renderer->dualSourceBlending, renderer->debugMode)) {
        SDL_assert_release(!"WebGPU adapter does not support all required features!");
        return;
    }

    deviceDesc.deviceLostCallbackInfo = (WGPUDeviceLostCallbackInfo){
        .callback = WEBGPU_INTERNAL_DeviceLostCallback,
        .mode = WGPUCallbackMode_AllowSpontaneous,
        .nextInChain = NULL,
        .userdata1 = renderer,
        .userdata2 = NULL,
    };

    deviceDesc.uncapturedErrorCallbackInfo = (WGPUUncapturedErrorCallbackInfo){
        .callback = WEBGPU_INTERNAL_UncapturedErrorCallback,
        .nextInChain = NULL,
        .userdata1 = renderer,
        .userdata2 = NULL,
    };

    deviceDesc.requiredFeatureCount = numFeatures;
    deviceDesc.requiredFeatures = features;

    WGPUFuture future = wgpuAdapterRequestDevice(renderer->adapter, &deviceDesc, (WGPURequestDeviceCallbackInfo){
                                                                                     .callback = WEBGPU_INTERNAL_RequestDeviceCallback,
                                                                                     .mode = WGPUCallbackMode_WaitAnyOnly,
                                                                                     .nextInChain = NULL,
                                                                                     .userdata1 = &renderer->device,
                                                                                     .userdata2 = NULL,
                                                                                 });

    WGPUFutureWaitInfo waitInfo = {
        future,
        false,
    };

    while (!waitInfo.completed) {
        wgpuInstanceWaitAny(renderer->instance, 1, &waitInfo, 0);
        WEBGPU_INTERNAL_Spin();
    }

    SDL_free(features);
}

// This function is maybe named a bit badly, but this clears the 8 bytes of GPU memory for the start and end timestamp offsets.
// Call this when timestamps are unsupported, but the user might still try to download timestamp data.
static void WEBGPU_INTERNAL_ClearTimestampOffsets(WebGPUCommandBuffer *cmdBuf, const SDL_GPUTimestampInfo *timestampInfo)
{
    WebGPUBufferContainer *container = (WebGPUBufferContainer *)timestampInfo->timestamp_buffer;

    wgpuCommandEncoderClearBuffer(cmdBuf->encoder, container->activeBuffer->buffer, timestampInfo->pass_start_timestamp_offset, 8);
    wgpuCommandEncoderClearBuffer(cmdBuf->encoder, container->activeBuffer->buffer, timestampInfo->pass_end_timestamp_offset, 8);

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, container->activeBuffer);
}

static void WEBGPU_BeginCopyPass(
    SDL_GPUCommandBuffer *commandBuffer,
    const SDL_GPUCopyPassInfo *copyPassInfo)
{
    // HACK: Turns out, you can't timestamp copy passes in WebGPU since there are no copy passes!
    // (This API is annoying.) So, we'll just clear the timestamps and PRAY nothing bad happens.
    if (copyPassInfo->timestamp_info) {
        WEBGPU_INTERNAL_ClearTimestampOffsets((WebGPUCommandBuffer *)commandBuffer, copyPassInfo->timestamp_info);
    }

    // Copypasses are otherwise a no-op.
}

static void WEBGPU_EndCopyPass(SDL_GPUCommandBuffer *copyPass)
{
    // Unfortunately, this function will never be implemented.
    //
    // We simply do not, as a human race, have enough compute on this Earth
    // to do the incredibly computationally expensive task, called "doing nothing"
}

static SDL_GPUCommandBuffer *WEBGPU_AcquireCommandBuffer(SDL_GPURenderer *device)
{
    WebGPUCommandBuffer *wrapper;
    wrapper = (WebGPUCommandBuffer *)SDL_calloc(1, sizeof(*wrapper));

    wrapper->renderer = (WebGPURenderer *)device;

    wrapper->encoder = wgpuDeviceCreateCommandEncoder(((WebGPURenderer *)device)->device, NULL);
    wrapper->queue = ((WebGPURenderer *)device)->queue;
    wrapper->device = ((WebGPURenderer *)device)->device;
    wrapper->instance = ((WebGPURenderer *)device)->instance;

    for (int i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE * 3; i++) {
        wrapper->uniformBuffers[i] = wrapper->renderer->uniformBuffers[i]->activeBuffer;
    }

    WGPUSurface *surfaces;
    WebGPUTextureContainer **acquiredSwapchainTextures;
    surfaces = SDL_calloc(2, sizeof(WGPUSurface));
    acquiredSwapchainTextures = SDL_calloc(2, sizeof(*acquiredSwapchainTextures));

    // Allocating enough space for two since XR and stuff
    // It'll automatically resize if needed but that's slow so eeeh
    wrapper->surfaces = surfaces;
    wrapper->surfaceCount = 0;
    wrapper->surfaceCapacity = 2;

    wrapper->acquiredSwapchainTextures = acquiredSwapchainTextures;
    wrapper->swapchainTextureCount = 0;
    wrapper->swapchainTextureCapacity = 2;

    return (SDL_GPUCommandBuffer *)wrapper;
}

/**
 * Set all of the render pass's bound resources to NULL.
 */
static void WEBGPU_INTERNAL_ClearRenderPassBindings(WebGPUCommandBuffer *cmdBuf)
{
    for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i++) {
        cmdBuf->vertexStageBinds.boundTextures[i] = NULL;
        cmdBuf->vertexStageBinds.boundSamplers[i] = NULL;
        cmdBuf->fragmentStageBinds.boundTextures[i] = NULL;
        cmdBuf->fragmentStageBinds.boundSamplers[i] = NULL;
    }

    for (int i = 0; i < MAX_STORAGE_TEXTURES_PER_STAGE; i++) {
        cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i] = NULL;
        cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i] = NULL;
    }

    for (int i = 0; i < MAX_STORAGE_BUFFERS_PER_STAGE; i++) {
        cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i] = NULL;
        cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers[i] = NULL;
        cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i] = NULL;
        cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers[i] = NULL;
    }

    SDL_zeroa(cmdBuf->vertexStageBinds.boundVertexBuffers);
    SDL_zero(cmdBuf->vertexStageBinds.boundIndexBuffer);

    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->vertexStageBinds.uniformBindGroupOutdated = true;

    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->fragmentStageBinds.uniformBindGroupOutdated = true;

    cmdBuf->vertexStageBinds.shouldBindVertexBuffers = true;
    cmdBuf->vertexStageBinds.shouldBindIndexBuffer = true;
}

/**
 * Set all of the compute pass's bound resources to NULL.
 */
static void WEBGPU_INTERNAL_ClearComputePassBindings(WebGPUCommandBuffer *cmdBuf)
{
    for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i++) {
        cmdBuf->computeStageBinds.boundSamplers[i] = NULL;
        cmdBuf->computeStageBinds.boundTextures[i] = NULL;
    }

    for (int i = 0; i < MAX_STORAGE_TEXTURES_PER_STAGE; i++) {
        cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i] = NULL;
        cmdBuf->computeStageBinds.boundReadWriteStorageTextures[i] = NULL;
    }

    for (int i = 0; i < MAX_STORAGE_BUFFERS_PER_STAGE; i++) {
        cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i] = NULL;
        cmdBuf->computeStageBinds.boundReadWriteStorageBuffers[i] = NULL;
    }

    cmdBuf->computeStageBinds.uniformBindGroupOutdated = true;
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated = true;
}

// Drop the references that keep the resources of a command buffer from being released.
static void WEBGPU_INTERNAL_UntrackResources(WebGPUSubmittedCommandBuffer *commandBuffer)
{
    for (int i = 0; i < commandBuffer->usedBufferCount; i++) {
        (void)SDL_AtomicDecRef(&commandBuffer->usedBuffers[i]->referenceCount);
    }

    for (int i = 0; i < commandBuffer->usedTextureCount; i++) {
        (void)SDL_AtomicDecRef(&commandBuffer->usedTextures[i]->referenceCount);
    }

    for (int i = 0; i < commandBuffer->usedSamplerCount; i++) {
        (void)SDL_AtomicDecRef(&commandBuffer->usedSamplers[i]->referenceCount);
    }

    SDL_free(commandBuffer->usedSamplers);
    SDL_free(commandBuffer->usedTextures);
    SDL_free(commandBuffer->usedBuffers);
}

static void WEBGPU_INTERNAL_FreeCommandBuffer(WebGPUCommandBuffer *cmdBuf)
{
    for (int i = 0; i < SDL_arraysize(cmdBuf->uniformBindGroups); i++) {
        if (cmdBuf->uniformBindGroups[i] != NULL) {
            wgpuBindGroupRelease(cmdBuf->uniformBindGroups[i]);
        }
    }

    SDL_free(cmdBuf->surfaces);
    SDL_free(cmdBuf->acquiredSwapchainTextures);
    SDL_free(cmdBuf->queuedUniformUploads);
    SDL_free(cmdBuf);
}

// Create a new fence which will be called by wgpuQueueOnSubmittedWorkDone
static WebGPUFence *WEBGPU_INTERNAL_CreateFence(WGPUQueue queue)
{
    WebGPUFence *fence = SDL_calloc(1, sizeof(*fence));

    fence->future.future = wgpuQueueOnSubmittedWorkDone(queue, (WGPUQueueWorkDoneCallbackInfo){
                                                                   .callback = WEBGPU_INTERNAL_FenceCallback,
                                                                   .mode = WGPUCallbackMode_WaitAnyOnly,
                                                                   .nextInChain = NULL,
                                                                   .userdata1 = fence,
                                                                   .userdata2 = NULL,
                                                               });

    return fence;
}

static WebGPUFence *WEBGPU_INTERNAL_CreateFenceFromFuture(WGPUFuture future)
{
    WebGPUFence *fence = SDL_calloc(1, sizeof(*fence));

    fence->future.future = future;

    return fence;
}

static bool WEBGPU_INTERNAL_QueryFence(WebGPURenderer *renderer, WebGPUFence *fence)
{
    if (fence != NULL) {
        if (!fence->signaled) {
            // Despite its name, WaitAny isn't actually blocking unless the TimedWaitAny instance feature is enabled,
            // and you give a value to the timeoutNS argument.
            wgpuInstanceWaitAny(renderer->instance, 1, &fence->future, 0);

            fence->signaled = fence->future.completed;
        }
        return fence->signaled;
    } else {
        return true;
    }
}

static bool WEBGPU_QueryFence(SDL_GPURenderer *device, SDL_GPUFence *fence)
{
    return WEBGPU_INTERNAL_QueryFence((WebGPURenderer *)device, (WebGPUFence *)fence);
}

static bool WEBGPU_INTERNAL_WaitForFencesTimeout(WebGPURenderer *renderer, bool waitAll, WebGPUFence *const *fences, Uint32 num_fences, Sint32 timeoutMS)
{
    Uint32 triggeredFenceCount = 0;
    Uint32 triggeredFenceThreshold = waitAll ? num_fences : 1;
    const Uint64 deadlineNS = (timeoutMS > 0) ? (SDL_GetTicksNS() + SDL_MS_TO_NS((Uint64)timeoutMS)) : 0;

    while (triggeredFenceCount < triggeredFenceThreshold) {
        triggeredFenceCount = 0;

        for (Uint32 i = 0; i < num_fences; i++) {
            if (WEBGPU_INTERNAL_QueryFence(renderer, fences[i])) {
                triggeredFenceCount++;
            }
        }

        if (triggeredFenceCount >= triggeredFenceThreshold) {
            break;
        }

        if (timeoutMS == 0 || (timeoutMS > 0 && SDL_GetTicksNS() >= deadlineNS)) {
            SDL_ClearError();
            return false;
        }

        // Spin to appease Emscripten.
        WEBGPU_INTERNAL_Spin();
    }

    return true;
}

static bool WEBGPU_INTERNAL_WaitForFences(WebGPURenderer *renderer, bool waitAll, WebGPUFence *const *fences, Uint32 num_fences)
{
    return WEBGPU_INTERNAL_WaitForFencesTimeout(renderer, waitAll, fences, num_fences, -1);
}

static void WEBGPU_INTERNAL_HandlePendingDestroys(WebGPURenderer *renderer);

static bool WEBGPU_WaitForFencesTimeout(SDL_GPURenderer *device, bool waitAll, SDL_GPUFence *const *fences, Uint32 num_fences, Sint32 timeoutMS)
{
    bool result = WEBGPU_INTERNAL_WaitForFencesTimeout((WebGPURenderer *)device, waitAll, (WebGPUFence *const *)fences, num_fences, timeoutMS);

    if (result) {
        WEBGPU_INTERNAL_HandlePendingDestroys((WebGPURenderer *)device);
    }

    return result;
}

static bool WEBGPU_WaitForFences(SDL_GPURenderer *device, bool waitAll, SDL_GPUFence *const *fences, Uint32 num_fences)
{
    return WEBGPU_WaitForFencesTimeout(device, waitAll, fences, num_fences, -1);
}

static bool WEBGPU_Wait(SDL_GPURenderer *driverData)
{
    WebGPURenderer *renderer = (WebGPURenderer *)driverData;
    // We'll wait until all the submitted command buffer fences have been called.
    WebGPUFence **fences = NULL;

    Uint32 fenceCapacity = 0;
    Uint32 fenceCount = 0;

    SDL_LockMutex(renderer->submittingCommandBufferLock);

    for (int i = 0; i < renderer->submittedCommandBufferCount; i++) {
        WEBGPU_INTERNAL_InsertElementIntoArray(fences, fenceCapacity, fenceCount, WebGPUFence *, renderer->submittedCommandBuffers[i]->fence);
    }

    if (fenceCount > 0) {
        WEBGPU_INTERNAL_WaitForFences(renderer, true, fences, fenceCount);
    }

    if (fences) {
        SDL_free(fences);
    }

    WEBGPU_INTERNAL_HandlePendingDestroys(renderer);

    SDL_UnlockMutex(renderer->submittingCommandBufferLock);

    // I can't really think of a scenario in which this'd fail?
    return true;
}

static void WEBGPU_INTERNAL_GenerateBindGroupLayoutsForCurrentGraphicsBinds(WebGPUCommandBuffer *cmdBuf)
{
    const WebGPUShader *vertexShader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.vertex_shader;
    const WebGPUShader *fragmentShader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.fragment_shader;

    WGPUBindGroupLayoutEntry *samplerEntriesVert = NULL;
    WGPUBindGroupLayoutEntry *samplerEntriesFrag = NULL;
    WGPUBindGroupLayoutDescriptor samplerLayoutVertDesc = { 0 };
    WGPUBindGroupLayoutDescriptor samplerLayoutFragDesc = { 0 };

    Uint32 samplerEntryCountVertex = 0;
    Uint32 samplerEntryCountFragment = 0;
    Uint32 samplerEntryVertCapacity = 0;
    Uint32 samplerEntryFragCapacity = 0;

    Uint32 offsetVert = 0;
    Uint32 offsetFrag = 0;

    // 64 is enough to store all textures (16), samplers (16), storage textures (8 + 8), and storage buffers (8 + 8)
    WebGPUBindGroupLayoutEntryType entriesVert[64] = { 0 };
    WebGPUBindGroupLayoutEntryType entriesFrag[64] = { 0 };
    Uint32 entriesVertOffset = 0;
    Uint32 entriesFragOffset = 0;

    Uint32 hash = 0xAAAA1BEE;

    for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i++) {
        // We don't actually care about the sampler.
        WebGPUTextureView *textureViewVert = i < vertexShader->numSamplers ? cmdBuf->vertexStageBinds.boundTextures[i] : NULL;
        WebGPUTextureView *textureViewFrag = (fragmentShader != NULL && i < fragmentShader->numSamplers) ? cmdBuf->fragmentStageBinds.boundTextures[i] : NULL;

        if (textureViewVert) {
            WGPUBindGroupLayoutEntry textureEntry = {
                .binding = offsetVert++,
                .texture = {
                    .multisampled = textureViewVert->parent->sampleCount != SDL_GPU_SAMPLECOUNT_1,
                    .nextInChain = NULL,
                    .sampleType = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureViewVert->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)),
                    .viewDimension = SDLToWebGPU_TextureTypeToViewDimension[textureViewVert->parent->type],
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            WGPUBindGroupLayoutEntry samplerEntry = {
                .binding = offsetVert++,
                .sampler = {
                    .type = textureEntry.texture.sampleType ==
                                    WGPUTextureSampleType_UnfilterableFloat
                                ? WGPUSamplerBindingType_NonFiltering
                                : WGPUSamplerBindingType_Filtering,
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            entriesVert[entriesVertOffset++] = textureEntry.texture.sampleType ==
                                                       WGPUTextureSampleType_UnfilterableFloat
                                                   ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE_UNFILTERABLE
                                                   : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE;
            entriesVert[entriesVertOffset++] = textureEntry.texture.sampleType ==
                                                       WGPUTextureSampleType_UnfilterableFloat
                                                   ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER_NONFILTERING
                                                   : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, textureEntry);
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, samplerEntry);
        }

        if (textureViewFrag) {
            WGPUBindGroupLayoutEntry textureEntry = {
                .binding = offsetFrag++,
                .texture = {
                    .multisampled = textureViewFrag->parent->sampleCount != SDL_GPU_SAMPLECOUNT_1,
                    .nextInChain = NULL,
                    .sampleType = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureViewFrag->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)),
                    .viewDimension = SDLToWebGPU_TextureTypeToViewDimension[textureViewFrag->parent->type],
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            WGPUBindGroupLayoutEntry samplerEntry = {
                .binding = offsetFrag++,
                .sampler = {
                    .type = textureEntry.texture.sampleType ==
                                    WGPUTextureSampleType_UnfilterableFloat
                                ? WGPUSamplerBindingType_NonFiltering
                                : WGPUSamplerBindingType_Filtering,
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            entriesFrag[entriesFragOffset++] = textureEntry.texture.sampleType ==
                                                       WGPUTextureSampleType_UnfilterableFloat
                                                   ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE_UNFILTERABLE
                                                   : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE;
            entriesFrag[entriesFragOffset++] = textureEntry.texture.sampleType ==
                                                       WGPUTextureSampleType_UnfilterableFloat
                                                   ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER_NONFILTERING
                                                   : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, textureEntry);
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, samplerEntry);
        }
    }

    for (int i = 0; i < MAX_STORAGE_TEXTURES_PER_STAGE; i++) {
        WebGPUTextureView *textureViewVert = i < vertexShader->numReadOnlyStorageTextures ? cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i] : NULL;
        WebGPUTextureView *textureViewFrag = (fragmentShader != NULL && i < fragmentShader->numReadOnlyStorageTextures) ? cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i] : NULL;

        if (textureViewVert) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offsetVert++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_ReadOnly,
                    .format = SDLToWebGPU_TextureFormat[textureViewVert->parent->format],
                    .viewDimension = textureViewVert->dimension,
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            entriesVert[entriesVertOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, storageTextureEntry);
        }

        if (textureViewFrag) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offsetFrag++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_ReadOnly,
                    .format = SDLToWebGPU_TextureFormat[textureViewFrag->parent->format],
                    .viewDimension = textureViewFrag->dimension,
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            entriesFrag[entriesFragOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, storageTextureEntry);
        }
    }

    for (int i = 0; i < MAX_STORAGE_BUFFERS_PER_STAGE; i++) {
        WebGPUBuffer *storageBufferVert = i < vertexShader->numReadOnlyStorageBuffers ? cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i] : NULL;
        WebGPUBuffer *storageBufferFrag = (fragmentShader != NULL && i < fragmentShader->numReadOnlyStorageBuffers) ? cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i] : NULL;

        if (storageBufferVert) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offsetVert++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_ReadOnlyStorage,
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            entriesVert[entriesVertOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, storageBufferEntry);
        }

        if (storageBufferFrag) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offsetFrag++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_ReadOnlyStorage,
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            entriesFrag[entriesFragOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, storageBufferEntry);
        }
    }

    for (int i = 0; i < MAX_STORAGE_TEXTURES_PER_STAGE; i++) {
        WebGPUTextureView *textureViewVert = i < vertexShader->numReadWriteStorageTextures ? cmdBuf->vertexStageBinds.boundReadWriteStorageTextures[i] : NULL;
        WebGPUTextureView *textureViewFrag = (fragmentShader != NULL && i < fragmentShader->numReadWriteStorageTextures) ? cmdBuf->fragmentStageBinds.boundReadWriteStorageTextures[i] : NULL;

        if (textureViewVert) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offsetVert++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_ReadOnly, // FIXME: WebGPU doesn't allow storage writes in the vertex stage.
                    .format = SDLToWebGPU_TextureFormat[textureViewVert->parent->format],
                    .viewDimension = textureViewVert->dimension,
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            entriesVert[entriesVertOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE_READWRITE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, storageTextureEntry);
        }

        if (textureViewFrag) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offsetFrag++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_Undefined,
                    .format = SDLToWebGPU_TextureFormat[textureViewFrag->parent->format],
                    .viewDimension = textureViewFrag->dimension,
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            // if the texture format doesn't support simu read-write, we'll fall back to write-only
            storageTextureEntry.storageTexture.access =
                WEBGPU_INTERNAL_TextureFormatSupportsStorageAccess(
                    cmdBuf->renderer, storageTextureEntry.storageTexture.format, WGPUStorageTextureAccess_ReadWrite)
                    ? WGPUStorageTextureAccess_ReadWrite
                    : WGPUStorageTextureAccess_WriteOnly;

            entriesFrag[entriesFragOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE_READWRITE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, storageTextureEntry);
        }
    }

    for (int i = 0; i < MAX_STORAGE_BUFFERS_PER_STAGE; i++) {
        WebGPUBuffer *storageBufferVert = i < vertexShader->numReadWriteStorageBuffers ? cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers[i] : NULL;
        WebGPUBuffer *storageBufferFrag = (fragmentShader != NULL && i < fragmentShader->numReadWriteStorageBuffers) ? cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers[i] : NULL;

        if (storageBufferVert) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offsetVert++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_ReadOnlyStorage, // FIXME: WebGPU doesn't allow storage writes in the vertex stage.
                },
                .visibility = WGPUShaderStage_Vertex,
            };

            entriesVert[entriesVertOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER_READWRITE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesVert, samplerEntryVertCapacity, samplerEntryCountVertex, WGPUBindGroupLayoutEntry, storageBufferEntry);
        }

        if (storageBufferFrag) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offsetFrag++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_Storage,
                },
                .visibility = WGPUShaderStage_Fragment,
            };

            entriesFrag[entriesFragOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER_READWRITE;
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntriesFrag, samplerEntryFragCapacity, samplerEntryCountFragment, WGPUBindGroupLayoutEntry, storageBufferEntry);
        }
    }

    hash = WEBGPU_INTERNAL_GenFNV1aHash(hash, (void *)&entriesVert, sizeof(WebGPUBindGroupLayoutEntryType) * 64);
    hash = WEBGPU_INTERNAL_GenFNV1aHash(hash, (void *)&entriesFrag, sizeof(WebGPUBindGroupLayoutEntryType) * 64);

    // Any pipeline works if there are no indices.
    WGPUIndexFormat stripIndexFormat = cmdBuf->boundGraphicsPipeline->stripIndexFormat;
    if (cmdBuf->vertexStageBinds.boundIndexBuffer.buffer &&
        (cmdBuf->boundGraphicsPipeline->createInfo.primitive_type == SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP ||
         cmdBuf->boundGraphicsPipeline->createInfo.primitive_type == SDL_GPU_PRIMITIVETYPE_LINESTRIP)) {
        stripIndexFormat = cmdBuf->vertexStageBinds.indexFormat;
    }
    hash = WEBGPU_INTERNAL_GenFNV1aHash(hash, (void *)&stripIndexFormat, sizeof(stripIndexFormat));

    if (cmdBuf->boundGraphicsPipeline->currentPipelineHash == hash && hash != 0xAAAA1BEE) {
        goto finish;
    }

    samplerLayoutVertDesc.entries = samplerEntriesVert;
    samplerLayoutVertDesc.entryCount = samplerEntryCountVertex;
    samplerLayoutVertDesc.label = (WGPUStringView){ NULL, 0 };
    samplerLayoutVertDesc.nextInChain = NULL;

    samplerLayoutFragDesc.entries = samplerEntriesFrag;
    samplerLayoutFragDesc.entryCount = samplerEntryCountFragment;
    samplerLayoutFragDesc.label = (WGPUStringView){ NULL, 0 };
    samplerLayoutFragDesc.nextInChain = NULL;

    if (cmdBuf->boundGraphicsPipeline->hasBeenCreated) {
        // We'll need to free the previous layouts, and the pipeline that was created with them.
        wgpuRenderPipelineRelease(cmdBuf->boundGraphicsPipeline->pipeline);
        wgpuBindGroupLayoutRelease(cmdBuf->boundGraphicsPipeline->vertexBindGroupLayouts.samplerStorageBindGroupLayout);
        wgpuBindGroupLayoutRelease(cmdBuf->boundGraphicsPipeline->fragmentBindGroupLayouts.samplerStorageBindGroupLayout);
        cmdBuf->boundGraphicsPipeline->hasBeenCreated = false;
    }

    cmdBuf->boundGraphicsPipeline->vertexBindGroupLayouts.samplerStorageBindGroupLayout = wgpuDeviceCreateBindGroupLayout(cmdBuf->device, &samplerLayoutVertDesc);
    cmdBuf->boundGraphicsPipeline->vertexBindGroupLayouts.uniformBindGroupLayout = cmdBuf->renderer->uniformBufferBindGroupLayouts[0]; // vtx

    cmdBuf->boundGraphicsPipeline->fragmentBindGroupLayouts.samplerStorageBindGroupLayout = wgpuDeviceCreateBindGroupLayout(cmdBuf->device, &samplerLayoutFragDesc);
    cmdBuf->boundGraphicsPipeline->fragmentBindGroupLayouts.uniformBindGroupLayout = cmdBuf->renderer->uniformBufferBindGroupLayouts[1]; // frg

    cmdBuf->boundGraphicsPipeline->stripIndexFormat = stripIndexFormat;
    cmdBuf->boundGraphicsPipeline->currentPipelineHash = hash;

    goto finish;
finish:
    SDL_free(samplerEntriesVert);
    SDL_free(samplerEntriesFrag);
}

static void WEBGPU_INTERNAL_GenerateBindGroupLayoutsForCurrentComputeBinds(WebGPUCommandBuffer *cmdBuf)
{
    const SDL_GPUComputePipelineCreateInfo *createInfo = &cmdBuf->boundComputePipeline->createInfo;

    WGPUBindGroupLayoutEntry *samplerEntries = NULL;
    WGPUBindGroupLayoutEntry *readWriteEntries = NULL;

    WGPUBindGroupLayoutDescriptor samplerLayoutDesc = { 0 };
    WGPUBindGroupLayoutDescriptor readWriteLayoutDesc = { 0 };

    Uint32 samplerEntryCount = 0;
    Uint32 samplerEntryCapacity = 0;

    Uint32 readWriteEntryCount = 0;
    Uint32 readWriteEntryCapacity = 0;

    Uint32 offset = 0;
    Uint32 offsetRW = 0;
    Uint32 hash = 0xAAAA1BEE;

    // 64 is enough to fit all of them (probably)
    WebGPUBindGroupLayoutEntryType entriesHashStuff[64] = { 0 };
    Uint32 entriesOffset = 0;

    for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i++) {
        WebGPUTextureView *textureView = i < createInfo->num_samplers ? cmdBuf->computeStageBinds.boundTextures[i] : NULL;

        if (textureView) {
            WGPUBindGroupLayoutEntry textureEntry = {
                .binding = offset++,
                .texture = {
                    .multisampled = textureView->parent->sampleCount != SDL_GPU_SAMPLECOUNT_1,
                    .nextInChain = NULL,
                    .sampleType = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureView->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)),
                    .viewDimension = SDLToWebGPU_TextureTypeToViewDimension[textureView->parent->type],
                },
                .visibility = WGPUShaderStage_Compute,
            };

            WGPUBindGroupLayoutEntry samplerEntry = {
                .binding = offset++,
                .sampler = {
                    .nextInChain = NULL,
                    .type = textureEntry.texture.sampleType ==
                                    WGPUTextureSampleType_UnfilterableFloat
                                ? WGPUSamplerBindingType_NonFiltering
                                : WGPUSamplerBindingType_Filtering,
                },
                .visibility = WGPUShaderStage_Compute,
            };

            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntries, samplerEntryCapacity, samplerEntryCount, WGPUBindGroupLayoutEntry, textureEntry);
            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntries, samplerEntryCapacity, samplerEntryCount, WGPUBindGroupLayoutEntry, samplerEntry);

            entriesHashStuff[entriesOffset++] = textureEntry.texture.sampleType ==
                                                        WGPUTextureSampleType_UnfilterableFloat
                                                    ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE_UNFILTERABLE
                                                    : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_TEXTURE;
            entriesHashStuff[entriesOffset++] = textureEntry.texture.sampleType ==
                                                        WGPUTextureSampleType_UnfilterableFloat
                                                    ? WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER_NONFILTERING
                                                    : WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_SAMPLER;
        };
    }

    for (int i = 0; i < MAX_STORAGE_TEXTURES_PER_STAGE; i++) {
        WebGPUTextureView *textureViewRO = i < createInfo->num_readonly_storage_textures ? cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i] : NULL;
        WebGPUTextureView *textureViewRW = i < createInfo->num_readwrite_storage_textures ? cmdBuf->computeStageBinds.boundReadWriteStorageTextures[i] : NULL;

        if (textureViewRW) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offsetRW++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_Undefined,
                    .format = SDLToWebGPU_TextureFormat[textureViewRW->parent->format],
                    .viewDimension = textureViewRW->dimension,
                },
                .visibility = WGPUShaderStage_Compute,
            };

            // if the texture format doesn't support simu read-write, we'll fall back to write-only
            storageTextureEntry.storageTexture.access =
                WEBGPU_INTERNAL_TextureFormatSupportsStorageAccess(
                    cmdBuf->renderer, storageTextureEntry.storageTexture.format, WGPUStorageTextureAccess_ReadWrite)
                    ? WGPUStorageTextureAccess_ReadWrite
                    : WGPUStorageTextureAccess_WriteOnly;

            WEBGPU_INTERNAL_InsertElementIntoArray(readWriteEntries, readWriteEntryCapacity, readWriteEntryCount, WGPUBindGroupLayoutEntry, storageTextureEntry);
            entriesHashStuff[entriesOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE_READWRITE;
        }

        if (textureViewRO) {
            WGPUBindGroupLayoutEntry storageTextureEntry = {
                .binding = offset++,
                .storageTexture = {
                    .access = WGPUStorageTextureAccess_ReadOnly,
                    .format = SDLToWebGPU_TextureFormat[textureViewRO->parent->format],
                    .viewDimension = textureViewRO->dimension,
                },
                .visibility = WGPUShaderStage_Compute,
            };

            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntries, samplerEntryCapacity, samplerEntryCount, WGPUBindGroupLayoutEntry, storageTextureEntry);
            entriesHashStuff[entriesOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_TEXTURE;
        }
    }

    for (int i = 0; i < MAX_STORAGE_BUFFERS_PER_STAGE; i++) {
        WebGPUBuffer *storageBufferRO = i < createInfo->num_readonly_storage_buffers ? cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i] : NULL;
        WebGPUBuffer *storageBufferRW = i < createInfo->num_readwrite_storage_buffers ? cmdBuf->computeStageBinds.boundReadWriteStorageBuffers[i] : NULL;

        if (storageBufferRW) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offsetRW++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_Storage,
                },
                .visibility = WGPUShaderStage_Compute,
            };

            WEBGPU_INTERNAL_InsertElementIntoArray(readWriteEntries, readWriteEntryCapacity, readWriteEntryCount, WGPUBindGroupLayoutEntry, storageBufferEntry);
            entriesHashStuff[entriesOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER;
        }

        if (storageBufferRO) {
            WGPUBindGroupLayoutEntry storageBufferEntry = {
                .binding = offset++,
                .buffer = {
                    .hasDynamicOffset = false,
                    .minBindingSize = 0,
                    .nextInChain = 0,
                    .type = WGPUBufferBindingType_ReadOnlyStorage,
                },
                .visibility = WGPUShaderStage_Compute,
            };

            WEBGPU_INTERNAL_InsertElementIntoArray(samplerEntries, samplerEntryCapacity, samplerEntryCount, WGPUBindGroupLayoutEntry, storageBufferEntry);
            entriesHashStuff[entriesOffset++] = WEBGPU_BIND_GROUP_LAYOUT_ENTRY_TYPE_STORAGE_BUFFER;
        }
    }

    hash = WEBGPU_INTERNAL_GenFNV1aHash(hash, (void *)&entriesHashStuff, sizeof(WebGPUBindGroupLayoutEntryType) * 64);

    if (cmdBuf->boundComputePipeline->currentPipelineHash == hash && hash != 0xAAA1ABEE) {
        goto finish;
    }

    samplerLayoutDesc.entries = samplerEntries;
    samplerLayoutDesc.entryCount = samplerEntryCount;
    samplerLayoutDesc.label = (WGPUStringView){ NULL, 0 };
    samplerLayoutDesc.nextInChain = NULL;

    readWriteLayoutDesc.entries = readWriteEntries;
    readWriteLayoutDesc.entryCount = readWriteEntryCount;
    readWriteLayoutDesc.label = (WGPUStringView){ NULL, 0 };
    readWriteLayoutDesc.nextInChain = NULL;

    if (cmdBuf->boundComputePipeline->hasBeenCreated) {
        // We'll need to free the previous layouts, and the pipeline that was created with them.
        wgpuComputePipelineRelease(cmdBuf->boundComputePipeline->pipeline);
        wgpuBindGroupLayoutRelease(cmdBuf->boundComputePipeline->bindGroupLayouts.samplerStorageBindGroupLayout);
        wgpuBindGroupLayoutRelease(cmdBuf->boundComputePipeline->bindGroupLayouts.readWriteStorageBindGroupLayout);
        cmdBuf->boundComputePipeline->hasBeenCreated = false;
    }

    cmdBuf->boundComputePipeline->bindGroupLayouts.samplerStorageBindGroupLayout = wgpuDeviceCreateBindGroupLayout(cmdBuf->device, &samplerLayoutDesc);
    cmdBuf->boundComputePipeline->bindGroupLayouts.readWriteStorageBindGroupLayout = wgpuDeviceCreateBindGroupLayout(cmdBuf->device, &readWriteLayoutDesc);
    cmdBuf->boundComputePipeline->bindGroupLayouts.uniformBindGroupLayout = cmdBuf->renderer->uniformBufferBindGroupLayouts[2];

    cmdBuf->boundComputePipeline->currentPipelineHash = hash;

    goto finish;
finish:
    SDL_free(samplerEntries);
    SDL_free(readWriteEntries);
}

static WebGPUBindGroup *WEBGPU_INTERNAL_GetBindGroupFromIdentifier(WebGPURenderer *renderer, WebGPUBindGroupCacheKey key)
{
    WebGPUBindGroup *result = NULL;
    SDL_FindInHashTable(renderer->bindGroupHashTable, &key, (const void **)&result);

    return result;
}

static bool WEBGPU_INTERNAL_BindGroupCacheIteratorCallback(void *userdata, const SDL_HashTable *table, const void *key, const void *value)
{
    WebGPURenderer *renderer = userdata;
    WebGPUBindGroup *bindGroup = (WebGPUBindGroup *)value;

    if (bindGroup) {
        if (SDL_GetAtomicInt(&renderer->numSubmissions) - SDL_GetAtomicInt(&bindGroup->lastUsedAtSubmission) > renderer->bindGroupsExpireAfter) {
            WEBGPU_INTERNAL_QueueBindGroupForRelease(renderer, bindGroup);
            bindGroup->invalid = true;
        }
    }

    return true;
}

// This function checks all of the bind groups and releases any that haven't been used in a while.
static void WEBGPU_INTERNAL_TrimBindGroupCache(WebGPURenderer *renderer)
{
    SDL_IterateHashTable(renderer->bindGroupHashTable, WEBGPU_INTERNAL_BindGroupCacheIteratorCallback, renderer);
}

static void WEBGPU_INTERNAL_CheckSubmittedCommandBuffers(WebGPURenderer *renderer)
{
    // We create a new buffer to store the non-completed command buffers.
    // Unoptimized? Yes.
    // Do I care? No.
    WebGPUSubmittedCommandBuffer **notCompleted = NULL;
    Uint32 notCompletedCapacity = 0;
    Uint32 notCompletedCount = 0;

    if (renderer->submittedCommandBufferCount == 0) {
        return;
    }

    for (int i = renderer->submittedCommandBufferCount; i-- > 0;) {
        WebGPUSubmittedCommandBuffer *current = renderer->submittedCommandBuffers[i];

        if (current == NULL) {
            SDL_LogError(SDL_LOG_CATEGORY_GPU, "Submitted command buffer is NULL!");
            continue;
        }

        if (!WEBGPU_INTERNAL_QueryFence(renderer, current->fence)) {
            // Still not done, let's shove it into notCompleted.
            WEBGPU_INTERNAL_InsertElementIntoArray(notCompleted, notCompletedCapacity, notCompletedCount, WebGPUSubmittedCommandBuffer *, current);
        } else {
            WEBGPU_INTERNAL_UntrackResources(current);
            SDL_free(current->fence);
            SDL_free(current);
        }
    }

    // By now, all of the entries within submittedCommandBuffers should either have been
    // released, or moved to notCompleted. We'll free submittedCommandBuffers and replace it with notCompleted.
    SDL_free(renderer->submittedCommandBuffers);
    renderer->submittedCommandBufferCapacity = notCompletedCapacity;
    renderer->submittedCommandBufferCount = notCompletedCount;
    renderer->submittedCommandBuffers = notCompleted;
}

static void WEBGPU_INTERNAL_ReleaseTextureContainer(WebGPURenderer *renderer, WebGPUTextureContainer *container);
static void WEBGPU_INTERNAL_ReleaseTexture(WebGPURenderer *renderer, WebGPUTexture *texture);
static void WEBGPU_INTERNAL_ReleaseSampler(WebGPURenderer *renderer, WebGPUSampler *sampler);
static void WEBGPU_INTERNAL_ReleaseBuffer(WebGPURenderer *renderer, WebGPUBuffer *buffer);
static void WEBGPU_INTERNAL_ReleaseBufferContainer(WebGPURenderer *renderer, WebGPUBufferContainer *container);

static void WEBGPU_INTERNAL_HandlePendingDestroys(WebGPURenderer *renderer)
{
    WebGPUQueuedDestroy **newQueuedDestroys = NULL;
    Uint32 newQueuedDestroysCapacity = 0;
    Uint32 newQueuedDestroysCount = 0;

    SDL_LockMutex(renderer->submittingCommandBufferLock);

    // This needs to be run before the destruction loop since this function
    // is what drops the references of the finished command buffers.
    WEBGPU_INTERNAL_CheckSubmittedCommandBuffers(renderer);
    WEBGPU_INTERNAL_TrimBindGroupCache(renderer);

    if (renderer->queuedDestroys != NULL && renderer->queuedDestroyCount > 0) {
        for (int i = 0; i < renderer->queuedDestroyCount; i++) {
            WebGPUQueuedDestroy *current = renderer->queuedDestroys[i];

            int currentRefCount = 0;
            bool forciblyDestroy = false;
            bool wasReleased = false;

            if (current == NULL) {
                continue;
            }

            if (current->destroysAttempted >= FORCIBLY_DESTROY_QUEUED_DESTROY_AFTER_N_FAILED && renderer->debugMode) {
                SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "Queued destroy has been attempted %i times! Forcibly destroying.", current->destroysAttempted);
                forciblyDestroy = true;
            }

            switch (current->type) {
            case WEBGPU_QUEUED_DESTROY_INVALID:
                break;
            case WEBGPU_QUEUED_DESTROY_TEXTURE_CONTAINER:
                // Texture containers don't have any direct references,
                // so we'll loop over all of the textures and add up their counts.
                for (int j = 0; j < current->resource.textureContainer->textureCount; j++) {
                    int refCount = SDL_GetAtomicInt(&current->resource.textureContainer->textures[j]->referenceCount);
                    currentRefCount += refCount;

                    if (currentRefCount > 0) {
                        break;
                    }
                }

                if (currentRefCount == 0 || forciblyDestroy) {
                    WEBGPU_INTERNAL_ReleaseTextureContainer(renderer, current->resource.textureContainer);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_TEXTURE:
                currentRefCount = SDL_GetAtomicInt(&current->resource.texture->referenceCount);
                if (currentRefCount == 0 || forciblyDestroy) {
                    WEBGPU_INTERNAL_ReleaseTexture(renderer, current->resource.texture);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_SAMPLER:
                currentRefCount = SDL_GetAtomicInt(&current->resource.sampler->referenceCount);
                if (currentRefCount == 0 || forciblyDestroy) {
                    WEBGPU_INTERNAL_ReleaseSampler(renderer, current->resource.sampler);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_BUFFER_CONTAINER:
                // Like with texture containers, the buffer container doesn't have any direct references.
                for (int j = 0; j < current->resource.bufferContainer->bufferCount; j++) {
                    int refCount = SDL_GetAtomicInt(&current->resource.bufferContainer->buffers[j]->referenceCount);
                    currentRefCount += refCount;

                    if (currentRefCount > 0) {
                        break;
                    }
                }
                if (currentRefCount == 0 || forciblyDestroy) {
                    WEBGPU_INTERNAL_ReleaseBufferContainer(renderer, current->resource.bufferContainer);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_BUFFER:
                currentRefCount = SDL_GetAtomicInt(&current->resource.buffer->referenceCount);
                if (currentRefCount == 0 || forciblyDestroy) {
                    WEBGPU_INTERNAL_ReleaseBuffer(renderer, current->resource.buffer);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_FENCE:
                if (WEBGPU_INTERNAL_QueryFence(renderer, current->resource.fence)) {
                    SDL_free(current->resource.fence);
                    wasReleased = true;
                }
                break;
            case WEBGPU_QUEUED_DESTROY_BIND_GROUP:
                // FIXME: Bind groups don't have any reference counts, so there might be some issues with in-flight usages?
                SDL_RemoveFromHashTable(renderer->bindGroupHashTable, &current->resource.bindGroup->key); // The key value destruction function also releases the bind group.
                wasReleased = true;

                break;
            }

            if (wasReleased) {
                SDL_free(current);
            } else {
                WEBGPU_INTERNAL_InsertElementIntoArray(newQueuedDestroys, newQueuedDestroysCapacity,
                                                       newQueuedDestroysCount, WebGPUQueuedDestroy *, current);
                current->destroysAttempted++;
            }
        }

        SDL_free(renderer->queuedDestroys);

        renderer->queuedDestroyCapacity = newQueuedDestroysCapacity;
        renderer->queuedDestroyCount = newQueuedDestroysCount;
        renderer->queuedDestroys = newQueuedDestroys;
    }

    SDL_UnlockMutex(renderer->submittingCommandBufferLock);
}

static WebGPUBindGroupCacheKey WEBGPU_INTERNAL_GenerateKeyForCurrentBinds(WebGPUCommandBuffer *cmdBuf, WebGPUBindGroupType desiredGroup)
{
    WebGPUBindGroupCacheKey result = { 0 };

    switch (desiredGroup) {
    case WEBGPU_BINDGROUP_VERTEXSAMPLERSTORAGE:
    {
        const WebGPUShader *shader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.vertex_shader;

        for (int i = 0; i < shader->numSamplers; i++) {
            result.boundTexturesIDs[i] = cmdBuf->vertexStageBinds.boundTextures[i] ? cmdBuf->vertexStageBinds.boundTextures[i]->identifier : 0;
            result.boundSamplersIDs[i] = cmdBuf->vertexStageBinds.boundSamplers[i] ? cmdBuf->vertexStageBinds.boundSamplers[i]->identifier : 0;
        }

        for (int i = 0; i < shader->numReadOnlyStorageTextures; i++) {
            result.boundReadOnlyStorageTexturesIDs[i] = cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i] ? cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i]->identifier : 0;
        }

        for (int i = 0; i < shader->numReadWriteStorageTextures; i++) {
            result.boundReadWriteStorageTexturesIDs[i] = cmdBuf->vertexStageBinds.boundReadWriteStorageTextures[i] ? cmdBuf->vertexStageBinds.boundReadWriteStorageTextures[i]->identifier : 0;
        }

        for (int i = 0; i < shader->numReadOnlyStorageBuffers; i++) {
            result.boundReadOnlyStorageBuffersIDs[i] = cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i] ? cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i]->identifier : 0;
        }

        for (int i = 0; i < shader->numReadWriteStorageBuffers; i++) {
            result.boundReadWriteStorageBuffersIDs[i] = cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers[i] ? cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers[i]->identifier : 0;
        }

        result.stage = WGPUShaderStage_Vertex;
        break;
    }
    case WEBGPU_BINDGROUP_VERTEXUNIFORMS:
    {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Attempting to get hash of vertex uniform bind group! The uniform bind groups are currently pregenerated!");
        break;
    }
    case WEBGPU_BINDGROUP_FRAGMENTSAMPLERSTORAGE:
    {
        const WebGPUShader *shader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.fragment_shader;

        if (shader != NULL) {
            for (int i = 0; i < shader->numSamplers; i++) {
                result.boundTexturesIDs[i] = cmdBuf->fragmentStageBinds.boundTextures[i] ? cmdBuf->fragmentStageBinds.boundTextures[i]->identifier : 0;
                result.boundSamplersIDs[i] = cmdBuf->fragmentStageBinds.boundSamplers[i] ? cmdBuf->fragmentStageBinds.boundSamplers[i]->identifier : 0;
            }

            for (int i = 0; i < shader->numReadOnlyStorageTextures; i++) {
                result.boundReadOnlyStorageTexturesIDs[i] = cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i] ? cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i]->identifier : 0;
            }

            for (int i = 0; i < shader->numReadWriteStorageTextures; i++) {
                result.boundReadWriteStorageTexturesIDs[i] = cmdBuf->fragmentStageBinds.boundReadWriteStorageTextures[i] ? cmdBuf->fragmentStageBinds.boundReadWriteStorageTextures[i]->identifier : 0;
            }

            for (int i = 0; i < shader->numReadOnlyStorageBuffers; i++) {
                result.boundReadOnlyStorageBuffersIDs[i] = cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i] ? cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i]->identifier : 0;
            }

            for (int i = 0; i < shader->numReadWriteStorageBuffers; i++) {
                result.boundReadWriteStorageBuffersIDs[i] = cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers[i] ? cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers[i]->identifier : 0;
            }
        }

        result.stage = WGPUShaderStage_Fragment;
        break;
    }
    case WEBGPU_BINDGROUP_FRAGMENTUNIFORMS:
    {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Attempting to get hash of fragment uniform bind group! The uniform bind groups are currently pregenerated!");
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTESAMPLERSTORAGE:
    {
        const SDL_GPUComputePipelineCreateInfo *createInfo = &cmdBuf->boundComputePipeline->createInfo;

        for (int i = 0; i < createInfo->num_samplers; i++) {
            result.boundTexturesIDs[i] = cmdBuf->computeStageBinds.boundTextures[i] ? cmdBuf->computeStageBinds.boundTextures[i]->identifier : 0;
            result.boundSamplersIDs[i] = cmdBuf->computeStageBinds.boundSamplers[i] ? cmdBuf->computeStageBinds.boundSamplers[i]->identifier : 0;
        }

        for (int i = 0; i < createInfo->num_readonly_storage_textures; i++) {
            result.boundReadOnlyStorageTexturesIDs[i] = cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i] ? cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i]->identifier : 0;
        }

        for (int i = 0; i < createInfo->num_readonly_storage_buffers; i++) {
            result.boundReadOnlyStorageBuffersIDs[i] = cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i] ? cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i]->identifier : 0;
        }

        result.stage = WGPUShaderStage_Compute;
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTEREADWRITESTORAGE:
    {
        const SDL_GPUComputePipelineCreateInfo *createInfo = &cmdBuf->boundComputePipeline->createInfo;

        for (int i = 0; i < createInfo->num_readwrite_storage_textures; i++) {
            result.boundReadWriteStorageTexturesIDs[i] = cmdBuf->computeStageBinds.boundReadWriteStorageTextures[i] ? cmdBuf->computeStageBinds.boundReadWriteStorageTextures[i]->identifier : 0;
        }

        for (int i = 0; i < createInfo->num_readwrite_storage_buffers; i++) {
            result.boundReadWriteStorageBuffersIDs[i] = cmdBuf->computeStageBinds.boundReadWriteStorageBuffers[i] ? cmdBuf->computeStageBinds.boundReadWriteStorageBuffers[i]->identifier : 0;
        }

        result.stage = WGPUShaderStage_Compute;
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTEUNIFORMS:
    {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Attempting to get hash of compute uniform bind group! The uniform bind groups are currently pregenerated!");
        break;
    }
    }

    return result;
}

static WebGPUBindGroup *WEBGPU_INTERNAL_CreateBindGroup(WebGPUCommandBuffer *cmdBuf, WebGPUBindGroupType type, WebGPUBindGroupCacheKey key)
{
    WebGPUBindGroup *result = NULL;

    // Textures with samplers, and both read-only and read-write storage textures and buffers
    WGPUBindGroupEntry entries[(MAX_TEXTURE_SAMPLERS_PER_STAGE * 2) + (MAX_STORAGE_TEXTURES_PER_STAGE * 2) + (MAX_STORAGE_BUFFERS_PER_STAGE * 2)] = { 0 };
    WGPUBindGroupDescriptor desc = { 0 };
    WGPUBindGroup bindGroup = NULL;

    Uint32 offset = 0;

    switch (type) {
    case WEBGPU_BINDGROUP_VERTEXSAMPLERSTORAGE:
    {
        const WebGPUShader *shader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.vertex_shader;

        for (int i = 0; i < shader->numSamplers; i++) {
            WebGPUSampler *samplerBind = cmdBuf->vertexStageBinds.boundSamplers[i];
            WebGPUTextureView *textureBind = cmdBuf->vertexStageBinds.boundTextures[i];

            if (samplerBind == NULL && textureBind != NULL) {
                SDL_assert_release(!"(VSS) Texture binding without corresponding sampler binding!");
            } else if (samplerBind != NULL && textureBind == NULL) {
                SDL_assert_release(!"(VSS) Sampler binding without corresponding texture binding!");
            } else if (samplerBind == NULL && textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;

            entries[offset].sampler = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureBind->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)) == WGPUTextureSampleType_Float ? samplerBind->sampler : samplerBind->fallbackSampler;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < shader->numReadOnlyStorageTextures; i++) {
            WebGPUTextureView *textureBind = cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i];
            if (textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < shader->numReadOnlyStorageBuffers; i++) {
            WebGPUBuffer *bufferBind = cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i];
            if (bufferBind == NULL) {
                continue;
            }

            entries[offset].buffer = bufferBind->buffer;
            entries[offset].size = WGPU_WHOLE_SIZE;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < shader->numReadWriteStorageTextures; i++) {
            WebGPUTextureView *textureBind = cmdBuf->vertexStageBinds.boundReadWriteStorageTextures[i];
            if (textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < shader->numReadWriteStorageBuffers; i++) {
            WebGPUBuffer *bufferBind = cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers[i];
            if (bufferBind == NULL) {
                continue;
            }

            entries[offset].buffer = bufferBind->buffer;
            entries[offset].size = WGPU_WHOLE_SIZE;
            entries[offset].binding = offset;
            offset++;
        }

        desc.entryCount = offset;
        desc.layout = cmdBuf->boundGraphicsPipeline->vertexBindGroupLayouts.samplerStorageBindGroupLayout;
        break;
    }
    case WEBGPU_BINDGROUP_VERTEXUNIFORMS:
    {
        SDL_assert_release(!"Attempting to create vertex uniform bind group! They're currently only pre-generated!");
        break;
    }
    case WEBGPU_BINDGROUP_FRAGMENTSAMPLERSTORAGE:
    {
        const WebGPUShader *shader = (WebGPUShader *)cmdBuf->boundGraphicsPipeline->createInfo.fragment_shader;

        if (shader != NULL) {
            for (int i = 0; i < shader->numSamplers; i++) {
                WebGPUSampler *samplerBind = cmdBuf->fragmentStageBinds.boundSamplers[i];
                WebGPUTextureView *textureBind = cmdBuf->fragmentStageBinds.boundTextures[i];

                if (samplerBind == NULL && textureBind != NULL) {
                    SDL_assert_release(!"(VSS) Texture binding without corresponding sampler binding!");
                } else if (samplerBind != NULL && textureBind == NULL) {
                    SDL_assert_release(!"(VSS) Sampler binding without corresponding texture binding!");
                } else if (samplerBind == NULL && textureBind == NULL) {
                    continue;
                }

                entries[offset].textureView = textureBind->view;
                entries[offset].binding = offset;
                offset++;

                entries[offset].sampler = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureBind->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)) == WGPUTextureSampleType_Float ? samplerBind->sampler : samplerBind->fallbackSampler;
                entries[offset].binding = offset;
                offset++;
            }

            for (int i = 0; i < shader->numReadOnlyStorageTextures; i++) {
                WebGPUTextureView *textureBind = cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i];
                if (textureBind == NULL) {
                    continue;
                }

                entries[offset].textureView = textureBind->view;
                entries[offset].binding = offset;
                offset++;
            }

            for (int i = 0; i < shader->numReadOnlyStorageBuffers; i++) {
                WebGPUBuffer *bufferBind = cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i];
                if (bufferBind == NULL) {
                    continue;
                }

                entries[offset].buffer = bufferBind->buffer;
                entries[offset].size = WGPU_WHOLE_SIZE;
                entries[offset].binding = offset;
                offset++;
            }
            for (int i = 0; i < shader->numReadWriteStorageTextures; i++) {
                WebGPUTextureView *textureBind = cmdBuf->fragmentStageBinds.boundReadWriteStorageTextures[i];
                if (textureBind == NULL) {
                    continue;
                }

                entries[offset].textureView = textureBind->view;
                entries[offset].binding = offset;
                offset++;
            }

            for (int i = 0; i < shader->numReadWriteStorageBuffers; i++) {
                WebGPUBuffer *bufferBind = cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers[i];
                if (bufferBind == NULL) {
                    continue;
                }

                entries[offset].buffer = bufferBind->buffer;
                entries[offset].size = WGPU_WHOLE_SIZE;
                entries[offset].binding = offset;
                offset++;
            }
        }
        desc.entryCount = offset;
        desc.layout = cmdBuf->boundGraphicsPipeline->fragmentBindGroupLayouts.samplerStorageBindGroupLayout;

        break;
    }
    case WEBGPU_BINDGROUP_FRAGMENTUNIFORMS:
    {
        SDL_assert_release(!"Attempting to create fragment uniform bind group! They're currently only pre-generated!");
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTESAMPLERSTORAGE:
    {
        const SDL_GPUComputePipelineCreateInfo *createInfo = &cmdBuf->boundComputePipeline->createInfo;

        for (int i = 0; i < createInfo->num_samplers; i++) {
            WebGPUSampler *samplerBind = cmdBuf->computeStageBinds.boundSamplers[i];
            WebGPUTextureView *textureBind = cmdBuf->computeStageBinds.boundTextures[i];

            if (samplerBind == NULL && textureBind != NULL) {
                SDL_assert_release(!"(CSS) Texture binding without corresponding sampler binding!");
            } else if (samplerBind != NULL && textureBind == NULL) {
                SDL_assert_release(!"(CSS) Sampler binding without corresponding texture binding!");
            } else if (samplerBind == NULL && textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;

            entries[offset].sampler = WebGPUTextureFormatToSampleType(SDLToWebGPU_TextureFormat[textureBind->parent->format], WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_Float32Filterable)) == WGPUTextureSampleType_Float ? samplerBind->sampler : samplerBind->fallbackSampler;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < createInfo->num_readonly_storage_textures; i++) {
            WebGPUTextureView *textureBind = cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i];
            if (textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < createInfo->num_readonly_storage_buffers; i++) {
            WebGPUBuffer *bufferBind = cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i];
            if (bufferBind == NULL) {
                continue;
            }

            entries[offset].buffer = bufferBind->buffer;
            entries[offset].size = WGPU_WHOLE_SIZE;
            entries[offset].binding = offset;
            offset++;
        }

        desc.entryCount = offset;
        desc.layout = cmdBuf->boundComputePipeline->bindGroupLayouts.samplerStorageBindGroupLayout;
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTEREADWRITESTORAGE:
    {
        const SDL_GPUComputePipelineCreateInfo *createInfo = &cmdBuf->boundComputePipeline->createInfo;

        for (int i = 0; i < createInfo->num_readwrite_storage_textures; i++) {
            WebGPUTextureView *textureBind = cmdBuf->computeStageBinds.boundReadWriteStorageTextures[i];
            if (textureBind == NULL) {
                continue;
            }

            entries[offset].textureView = textureBind->view;
            entries[offset].binding = offset;
            offset++;
        }

        for (int i = 0; i < createInfo->num_readwrite_storage_buffers; i++) {
            WebGPUBuffer *bufferBind = cmdBuf->computeStageBinds.boundReadWriteStorageBuffers[i];
            if (bufferBind == NULL) {
                continue;
            }

            entries[offset].buffer = bufferBind->buffer;
            entries[offset].size = WGPU_WHOLE_SIZE;
            entries[offset].binding = offset;
            offset++;
        }

        desc.entryCount = offset;
        desc.layout = cmdBuf->boundComputePipeline->bindGroupLayouts.readWriteStorageBindGroupLayout;
        break;
    }
    case WEBGPU_BINDGROUP_COMPUTEUNIFORMS:
        SDL_assert_release(!"Attempting to create compute uniform bind group! They're currently only pre-generated!");
        break;
    }

    desc.entries = entries;
    desc.label = (WGPUStringView){ NULL, 0 };
    desc.nextInChain = NULL;

    bindGroup = wgpuDeviceCreateBindGroup(cmdBuf->device, &desc);

    if (bindGroup == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to create bind group!");
    }

    result = SDL_calloc(1, sizeof(*result));

    result->bindGroup = bindGroup;
    result->key = key;
    result->invalid = false;

    SDL_InsertIntoHashTable(cmdBuf->renderer->bindGroupHashTable, &result->key, result, true);

    return result;
}

// Get a bind group for the currently queued bind resources.
// Will create one if no bind group already exists.
static WGPUBindGroup WEBGPU_INTERNAL_GetBindGroup(WebGPUCommandBuffer *cmdBuf, WebGPUBindGroupType type)
{
    if (type == WEBGPU_BINDGROUP_VERTEXUNIFORMS) {
        return cmdBuf->uniformBindGroups[0] ? cmdBuf->uniformBindGroups[0] : cmdBuf->renderer->uniformBufferBindGroups[0];
    } else if (type == WEBGPU_BINDGROUP_FRAGMENTUNIFORMS) {
        return cmdBuf->uniformBindGroups[1] ? cmdBuf->uniformBindGroups[1] : cmdBuf->renderer->uniformBufferBindGroups[1];
    } else if (type == WEBGPU_BINDGROUP_COMPUTEUNIFORMS) {
        return cmdBuf->uniformBindGroups[2] ? cmdBuf->uniformBindGroups[2] : cmdBuf->renderer->uniformBufferBindGroups[2];
    }

    WebGPUBindGroupCacheKey key = WEBGPU_INTERNAL_GenerateKeyForCurrentBinds(cmdBuf, type);
    WebGPUBindGroup *result = WEBGPU_INTERNAL_GetBindGroupFromIdentifier(cmdBuf->renderer, key);

    if (result == NULL) {
        result = WEBGPU_INTERNAL_CreateBindGroup(cmdBuf, type, key);
    }

    SDL_SetAtomicInt(&result->lastUsedAtSubmission, SDL_GetAtomicInt(&cmdBuf->renderer->numSubmissions) + 1);

    return result->bindGroup;
}

static WebGPUTextureView *WEBGPU_INTERNAL_CreateTextureView(WebGPURenderer *renderer, WebGPUTexture *texture, int depth, int mipLevel)
{
    WebGPUTextureView *result = NULL;

    WGPUTextureFormat format = wgpuTextureGetFormat(texture->texture);
    WGPUTextureUsage usages = wgpuTextureGetUsage(texture->texture);
    WGPUTextureViewDimension dimension = WGPUTextureViewDimension_Undefined;

    Uint32 mipLevelCount = wgpuTextureGetMipLevelCount(texture->texture);
    Uint32 arrayLayerCount = wgpuTextureGetDepthOrArrayLayers(texture->texture);

    switch (texture->type) {
    case SDL_GPU_TEXTURETYPE_2D:
        dimension = WGPUTextureViewDimension_2D;
        break;
    case SDL_GPU_TEXTURETYPE_2D_ARRAY:
        dimension = WGPUTextureViewDimension_2DArray;
        break;
    case SDL_GPU_TEXTURETYPE_3D:
        dimension = WGPUTextureViewDimension_3D;
        break;
    case SDL_GPU_TEXTURETYPE_CUBE:
        // if we're only making a texture view slice, we can't use the cube argument
        dimension = depth < 0 ? WGPUTextureViewDimension_Cube : WGPUTextureViewDimension_2D;
        break;
    case SDL_GPU_TEXTURETYPE_CUBE_ARRAY:
        dimension = depth < 0 ? WGPUTextureViewDimension_CubeArray : WGPUTextureViewDimension_2D;
        break;
    }

    WGPUTextureViewDescriptor desc = {
        .aspect = texture->aspect,
        .dimension = dimension,
        .format = format,
        .label = { 0 },
        .usage = usages,
    };

    if (depth < 0) {
        // create whole texture view
        desc.arrayLayerCount = dimension == WGPUTextureViewDimension_2D || dimension == WGPUTextureViewDimension_3D ? 1 : arrayLayerCount;
        desc.baseArrayLayer = 0;
        desc.mipLevelCount = mipLevelCount;
        desc.baseMipLevel = 0;

        // This is the view for sampling, which can't have both depth and stencil.
        if (format == WGPUTextureFormat_Depth24PlusStencil8) {
            desc.aspect = WGPUTextureAspect_DepthOnly;
            desc.format = WGPUTextureFormat_Depth24Plus;
        } else if (format == WGPUTextureFormat_Depth32FloatStencil8) {
            desc.aspect = WGPUTextureAspect_DepthOnly;
            desc.format = WGPUTextureFormat_Depth32Float;
        }

        if (mipLevel >= 0) {
            // A storage texture has only one mip level, and a cube is an array for it.
            if (dimension == WGPUTextureViewDimension_Cube || dimension == WGPUTextureViewDimension_CubeArray) {
                dimension = WGPUTextureViewDimension_2DArray;
                desc.dimension = dimension;
            }
            desc.mipLevelCount = 1;
            desc.baseMipLevel = mipLevel;
        }
    } else {
        desc.arrayLayerCount = 1;
        desc.baseArrayLayer = depth;
        desc.mipLevelCount = 1;
        desc.baseMipLevel = mipLevel;
    }

    result = SDL_calloc(1, sizeof(*result));

    result->identifier = SDL_AtomicIncRef(&renderer->nextBindableResourceID);
    result->view = wgpuTextureCreateView(texture->texture, &desc);
    result->dimension = dimension;
    result->parent = texture;

    return result;
}

static WebGPUTextureView *WEBGPU_INTERNAL_CreateSwapchainTextureView(WebGPURenderer *renderer, WebGPUTexture *texture)
{
    WebGPUTextureView *result = SDL_calloc(1, sizeof(*result));
    if (!result) {
        return NULL;
    }

    result->identifier = SDL_AtomicIncRef(&renderer->nextBindableResourceID);
    result->view = wgpuTextureCreateView(texture->texture, NULL);
    result->dimension = WGPUTextureViewDimension_2D;
    result->parent = texture;

    return result;
}

// Forward decl
static bool WEBGPU_SupportsTextureFormat(SDL_GPURenderer *driverData, SDL_GPUTextureFormat format, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage);
static WebGPUTexture *WEBGPU_INTERNAL_CreateTexture(WebGPURenderer *renderer, const SDL_GPUTextureCreateInfo *createInfo)
{
    WebGPUTexture *texture;

    texture = (WebGPUTexture *)SDL_calloc(1, sizeof(*texture));
    WGPUTextureDescriptor desc = { 0 };

    if (renderer->debugMode) {
        if (!WEBGPU_SupportsTextureFormat((SDL_GPURenderer *)renderer, createInfo->format, createInfo->type, createInfo->usage)) {
            SDL_assert_release(!"Texture format is not supported!");
        }
    }

    switch (createInfo->type) {
    case SDL_GPU_TEXTURETYPE_2D:
    case SDL_GPU_TEXTURETYPE_2D_ARRAY:
    case SDL_GPU_TEXTURETYPE_CUBE:
    case SDL_GPU_TEXTURETYPE_CUBE_ARRAY:
        desc.dimension = WGPUTextureDimension_2D;
        break;

    case SDL_GPU_TEXTURETYPE_3D:
        desc.dimension = WGPUTextureDimension_3D;
        break;
    }

    if (createInfo->usage & SDL_GPU_TEXTUREUSAGE_SAMPLER) {
        desc.usage |= WGPUTextureUsage_TextureBinding;
    }
    if (createInfo->usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) {
        desc.usage |= WGPUTextureUsage_RenderAttachment;
    }
    if (createInfo->usage & SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) {
        desc.usage |= WGPUTextureUsage_RenderAttachment;
    }

    if (createInfo->usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ |
                             SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
                             SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE |
                             SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE)) {
        desc.usage |= WGPUTextureUsage_StorageBinding;
        desc.usage |= WGPUTextureUsage_TextureBinding;
    }

    if (createInfo->usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE)) {
        // FIXME: Writable graphics storage textures can't have any other usages in WebGPU.
        // We'll need to find a way around this.
        desc.usage |= WGPUTextureUsage_StorageBinding;
    }

    desc.usage |= WGPUTextureUsage_CopyDst;
    desc.usage |= WGPUTextureUsage_CopySrc;

    const char *debugName = SDL_GetStringProperty(createInfo->props, SDL_PROP_GPU_TEXTURE_CREATE_NAME_STRING, NULL);

    Uint32 blockWidth = Texture_GetBlockWidth(createInfo->format);
    Uint32 blockHeight = Texture_GetBlockHeight(createInfo->format);

    desc.label = WEBGPU_INTERNAL_CharPtrToWebGPUStringView(debugName);
    desc.format = SDLToWebGPU_TextureFormat[createInfo->format];
    desc.mipLevelCount = createInfo->num_levels;
    desc.size = (WGPUExtent3D){
        .width = ALIGN_VALUE(createInfo->width, blockWidth),
        .height = ALIGN_VALUE(createInfo->height, blockHeight),
        .depthOrArrayLayers = createInfo->type == SDL_GPU_TEXTURETYPE_2D ? 1 : createInfo->layer_count_or_depth
    };

    switch (createInfo->sample_count) {
    case SDL_GPU_SAMPLECOUNT_1:
        desc.sampleCount = 1;
        break;
    case SDL_GPU_SAMPLECOUNT_2:
    case SDL_GPU_SAMPLECOUNT_8:
    case SDL_GPU_SAMPLECOUNT_4:
        desc.sampleCount = 4;
        break;
    }

    texture->type = createInfo->type;
    texture->format = createInfo->format;
    texture->sampleCount = createInfo->sample_count;
    texture->texture = wgpuDeviceCreateTexture(renderer->device, &desc);

    if (!texture->texture) {
        SDL_SetError("Failed to create texture!");
        SDL_free(texture);

        return NULL;
    }

    // -1 signals that we want a texture view for all of the layers or mip levels
    texture->fullTextureView = WEBGPU_INTERNAL_CreateTextureView(renderer, texture, -1, -1);
    if (desc.usage & WGPUTextureUsage_StorageBinding) {
        texture->storageTextureView = WEBGPU_INTERNAL_CreateTextureView(renderer, texture, -1, 0);
    }

    Uint32 layerCount = createInfo->type == SDL_GPU_TEXTURETYPE_3D ? 1 : desc.size.depthOrArrayLayers;

    for (int i = 0; i < layerCount; i++) {
        for (int j = 0; j < desc.mipLevelCount; j++) {
            WebGPUTextureView *textureView = WEBGPU_INTERNAL_CreateTextureView(renderer, texture, i, j);

            WEBGPU_INTERNAL_InsertElementIntoArray(texture->textureViews, texture->textureViewCapacity,
                                                   texture->textureViewCount, WebGPUTextureView *, textureView);
        }
    }

    return texture;
}

static SDL_GPUTexture *WEBGPU_CreateTexture(
    SDL_GPURenderer *driverData,
    const SDL_GPUTextureCreateInfo *createInfo)
{
    WebGPURenderer *renderer = (WebGPURenderer *)driverData;
    WebGPUTexture *texture;
    WebGPUTextureContainer *container;

    texture = WEBGPU_INTERNAL_CreateTexture(
        renderer,
        createInfo);

    if (texture == NULL) {
        return NULL;
    }

    container = SDL_malloc(sizeof(WebGPUTextureContainer));

    container->header.info = *createInfo;
    container->header.info.props = SDL_CreateProperties();
    if (createInfo->props) {
        SDL_CopyProperties(createInfo->props, container->header.info.props);
    }

    container->activeTexture = texture;
    container->isSwapchainTexture = false;
    container->textureCapacity = 1;
    container->textureCount = 1;
    container->textures = SDL_malloc(
        container->textureCapacity * sizeof(WebGPUTexture *));
    container->textures[0] = container->activeTexture;

    texture->container = container;

    return (SDL_GPUTexture *)container;
}

static WebGPUSampler *WEBGPU_INTERNAL_CreateSampler(WebGPURenderer *renderer, const SDL_GPUSamplerCreateInfo *createInfo)
{
    WebGPUSampler *sampler;
    sampler = SDL_calloc(1, sizeof(*sampler));

    WGPUSamplerDescriptor desc = { 0 };
    WGPUSamplerDescriptor descFallback = { 0 };
    const char *debugName = SDL_GetStringProperty(createInfo->props, SDL_PROP_GPU_SAMPLER_CREATE_NAME_STRING, NULL);

    desc = (WGPUSamplerDescriptor){
        .addressModeU = SDLToWebGPU_AddressMode[createInfo->address_mode_u],
        .addressModeV = SDLToWebGPU_AddressMode[createInfo->address_mode_v],
        .addressModeW = SDLToWebGPU_AddressMode[createInfo->address_mode_w],
        .compare = createInfo->enable_compare ? SDLToWebGPU_CompareFunc[createInfo->compare_op] : WGPUCompareFunction_Undefined,
        .label = WEBGPU_INTERNAL_CharPtrToWebGPUStringView(debugName),
        .lodMaxClamp = createInfo->max_lod,
        .lodMinClamp = createInfo->min_lod < 0 ? 0 : createInfo->min_lod,
        .magFilter = SDLToWebGPU_FilterMode[createInfo->mag_filter],
        .minFilter = SDLToWebGPU_FilterMode[createInfo->min_filter],
        .mipmapFilter = SDLToWebGPU_MipmapFilterMode[createInfo->mipmap_mode],
        // Again, gross float -> int cast, blame WebGPU.
        .maxAnisotropy = (createInfo->enable_anisotropy && (createInfo->max_anisotropy >= 1)) ? (Uint16)createInfo->max_anisotropy : 1,
    };

    // HACK:: WebGPU doesn't support filtering on some texture formats. (looking at you, depth textures)
    // As a workaround for this, the backend automatically disables filtering on unsupported textures.
    //
    // This works great, unless you try to filter an unfilterable texture!
    // (note: you really shouldn't, it has very lackluster support even on Vulkan but alas)
    // As you could probably guess, using a filtering sampler with an unfilterable texture... doesn't go well.
    //
    // Therefore, we have to create a second "fallback" sampler for those cases.
    // This sampler always uses nearest-neighbor sampling and doesn't support any form of anisotropy.
    // It looks like hot garbage, but it works™. Screw this API, it sucks.
    descFallback = desc;
    descFallback.maxAnisotropy = 1;
    descFallback.magFilter = WGPUFilterMode_Nearest; // you'll get your filtering back once you learn to behave
    descFallback.minFilter = WGPUFilterMode_Nearest;
    descFallback.mipmapFilter = WGPUMipmapFilterMode_Nearest;

    sampler->sampler = wgpuDeviceCreateSampler(renderer->device, &desc);
    sampler->fallbackSampler = wgpuDeviceCreateSampler(renderer->device, &descFallback);
    sampler->identifier = SDL_GetAtomicInt(&renderer->nextBindableResourceID);

    SDL_AtomicIncRef(&renderer->nextBindableResourceID);

    return sampler;
}

static SDL_GPUSampler *WEBGPU_CreateSampler(SDL_GPURenderer *device, const SDL_GPUSamplerCreateInfo *createInfo)
{
    return (SDL_GPUSampler *)WEBGPU_INTERNAL_CreateSampler((WebGPURenderer *)device, createInfo);
}

static void WEBGPU_INTERNAL_ReleaseSampler(WebGPURenderer *renderer, WebGPUSampler *sampler)
{
    wgpuSamplerRelease(sampler->sampler);
    wgpuSamplerRelease(sampler->fallbackSampler);
    SDL_free(sampler);
}

static void WEBGPU_ReleaseSampler(SDL_GPURenderer *device, SDL_GPUSampler *sampler)
{
    WEBGPU_INTERNAL_QueueSamplerForRelease((WebGPURenderer *)device, (WebGPUSampler *)sampler);
}

// forward decl
static bool WEBGPU_SupportsSwapchainComposition(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUSwapchainComposition swapchainComposition);
static SDL_GPUTextureFormat WEBGPU_GetSwapchainTextureFormat(SDL_GPURenderer *device, SDL_Window *window);

static WGPUSurfaceConfiguration WEBGPU_INTERNAL_GetSurfaceConfigurationForWindow(WebGPURenderer *renderer, WebGPUWindowData *windowData)
{
    int windowWidth = 0;
    int windowHeight = 0;

    SDL_GetWindowSizeInPixels(windowData->window, &windowWidth, &windowHeight);

    WGPUSurfaceConfiguration config = (WGPUSurfaceConfiguration){
        .alphaMode = WGPUCompositeAlphaMode_Opaque, // SDLGPU does not support transparent windows. (Yet.)
        .presentMode = SDLToWebGPU_PresentMode[windowData->presentMode],
        .format = windowData->shouldUseFallbackFormat ? SwapchainCompositionToFallbackFormat[windowData->swapchainComposition]
                                                      : SwapchainCompositionToFormat[windowData->swapchainComposition],
        .width = windowWidth,
        .height = windowHeight,
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst,
        .device = renderer->device,
        .nextInChain = NULL,
    };

    if (windowWidth != windowData->surfaceWidth || windowHeight != windowData->surfaceHeight) {
        // NOTE:
        // I thought this made the WebGPU surface suboptimal, but turns out no it doesn't!
        // I assume that we'd want to have the swapchain texture's size be the same as the window's size,
        // so I made this mark the surface as "dirty" if the window dimensions don't match.
        windowData->surfaceDirty = true;
    }

    return config;
}

static void WEBGPU_INTERNAL_ConfigureSurfaceIfNeeded(WebGPURenderer *renderer, WebGPUWindowData *windowData)
{
    WGPUSurfaceConfiguration config = WEBGPU_INTERNAL_GetSurfaceConfigurationForWindow(renderer, windowData);

    if (!windowData->surfaceDirty) {
        return;
    }

    wgpuSurfaceConfigure(windowData->surface, &config);
    windowData->surfaceWidth = config.width;
    windowData->surfaceHeight = config.height;
    windowData->surfaceDirty = false;
}

static bool WEBGPU_ClaimWindow(SDL_GPURenderer *renderer, SDL_Window *window)
{
    SDL_PropertiesID props = SDL_GetWindowProperties(window);
    WebGPUWindowData *windowData = NULL;

    if (!props) {
        SDL_SetError("Could not get window properties!");
        return false;
    }

    windowData = SDL_calloc(1, sizeof(*windowData));

    windowData->window = window;
    windowData->presentMode = SDL_GPU_PRESENTMODE_VSYNC;                 // default
    windowData->swapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR; // default
    windowData->surfaceDirty = true;

    if (!SDL_WGPU_CreateSurface(window, ((WebGPURenderer *)renderer)->instance, &windowData->surface)) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Could not create WebGPU surface: %s", SDL_GetError());
        SDL_free(windowData);

        return false;
    }

    SDL_SetPointerProperty(props, WINDOW_PROPERTY_DATA, windowData);

    // We'll verify that the surface supports SDR surface composition.
    // This is also the only function that checks to see if a fallback format is needed.
    // Bit jank since the function expects the window data to be assigned to the window but meh
    if (!WEBGPU_SupportsSwapchainComposition(renderer, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR)) {
        SDL_SetError("Failed to configure surface for SDR!");

        wgpuSurfaceRelease(windowData->surface);

        SDL_SetPointerProperty(props, WINDOW_PROPERTY_DATA, NULL);
        SDL_free(windowData);

        return false;
    }

    // We'll configure the surface right away since creating a surface doesn't
    // automatically configure it in WebGPU. (I think. Don't quote me on that.)
    WEBGPU_INTERNAL_ConfigureSurfaceIfNeeded((WebGPURenderer *)renderer, windowData);
    return true;
}

static bool WEBGPU_AcquireSwapchainTexture(SDL_GPUCommandBuffer *commandBuffer, SDL_Window *window, SDL_GPUTexture **swapchainTexture, Uint32 *width, Uint32 *height)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUWindowData *windowData = SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, NULL);

    WebGPUTexture *texture = NULL;
    WebGPUTextureContainer *container = NULL;

    WGPUSurfaceTexture surfaceTexture = { 0 };

    // HACK:
    // We have to handle pending destroys here since it's also the function
    // responsible for querying submitted command buffers.
    // I should really remake the "fence" system. It sucks so much.
    WEBGPU_INTERNAL_HandlePendingDestroys(cmdBuf->renderer);

    if (!windowData) {
        SDL_SetError("WindowData is NULL! Did you call SDL_ClaimWindowForGPUDevice?");
        goto fail;
    }

    if (cmdBuf->renderer->submittedCommandBufferCount >= cmdBuf->renderer->maxFramesInFlight) {
        if (width) {
            *width = 0;
        }
        if (height) {
            *height = 0;
        }
        *swapchainTexture = NULL;

        return true;
    }

    WEBGPU_INTERNAL_ConfigureSurfaceIfNeeded(cmdBuf->renderer, windowData);
    wgpuSurfaceGetCurrentTexture(windowData->surface, &surfaceTexture);

    switch (surfaceTexture.status) {
    case WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal:
        break;
    case WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal:
        // We'll reconfigure the surface the next time AcquireSwapchainTexture is called.
        windowData->surfaceDirty = true;
        break;
    case WGPUSurfaceGetCurrentTextureStatus_Timeout:
    case WGPUSurfaceGetCurrentTextureStatus_Outdated:
    case WGPUSurfaceGetCurrentTextureStatus_Lost:
    case WGPUSurfaceGetCurrentTextureStatus_Error:
    case WGPUSurfaceGetCurrentTextureStatus_Force32:
        SDL_SetError("Failed to acquire swapchain texture!");
        goto fail;
    }

    texture = SDL_calloc(1, sizeof(WebGPUTexture));
    container = SDL_calloc(1, sizeof(*container));
    if (!texture || !container) {
        SDL_free(texture);
        SDL_free(container);
        wgpuTextureRelease(surfaceTexture.texture);
        goto fail;
    }

    const SDL_GPUTextureFormat swapchainFormat = windowData->shouldUseFallbackFormat
                                                     ? SwapchainCompositionToFallbackSDLFormat[windowData->swapchainComposition]
                                                     : SwapchainCompositionToSDLFormat[windowData->swapchainComposition];
    const Uint32 swapchainWidth = wgpuTextureGetWidth(surfaceTexture.texture);
    const Uint32 swapchainHeight = wgpuTextureGetHeight(surfaceTexture.texture);

    texture->container = container;
    texture->texture = surfaceTexture.texture;
    texture->aspect = WGPUTextureAspect_All;
    texture->format = swapchainFormat;
    texture->type = SDL_GPU_TEXTURETYPE_2D;
    texture->fullTextureView = WEBGPU_INTERNAL_CreateSwapchainTextureView(cmdBuf->renderer, texture);
    if (!texture->fullTextureView) {
        SDL_free(texture);
        SDL_free(container);
        wgpuTextureRelease(surfaceTexture.texture);
        goto fail;
    }

    SDL_SetAtomicInt(&texture->referenceCount, 0);

    WEBGPU_INTERNAL_InsertElementIntoArray(container->textures, container->textureCapacity, container->textureCount, WebGPUTexture *, texture);

    container->activeTexture = texture;
    container->isSwapchainTexture = true;
    container->header.info.width = swapchainWidth;
    container->header.info.height = swapchainHeight;
    container->header.info.format = swapchainFormat;
    container->header.info.layer_count_or_depth = 1;
    container->header.info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    container->header.info.num_levels = 1;
    container->header.info.props = 0;

    WEBGPU_INTERNAL_InsertElementIntoArray(cmdBuf->surfaces, cmdBuf->surfaceCapacity, cmdBuf->surfaceCount, WGPUSurface, windowData->surface);
    WEBGPU_INTERNAL_InsertElementIntoArray(cmdBuf->acquiredSwapchainTextures, cmdBuf->swapchainTextureCapacity,
                                           cmdBuf->swapchainTextureCount, WebGPUTextureContainer *, container);

    *swapchainTexture = (SDL_GPUTexture *)container;

    if (width) {
        *width = swapchainWidth;
    }
    if (height) {
        *height = swapchainHeight;
    }

    return true;
fail:
    if (width) {
        *width = 0;
    }
    if (height) {
        *height = 0;
    }
    *swapchainTexture = NULL;

    return false;
}

static SDL_GPUShader *WEBGPU_CreateShader(
    SDL_GPURenderer *driverData,
    const SDL_GPUShaderCreateInfo2 *createinfo)
{
    WGPUShaderModuleDescriptor desc;

    WebGPUShader *shader;
    shader = SDL_calloc(1, sizeof(*shader));

    const char *debugName = SDL_GetStringProperty(createinfo->props, SDL_PROP_GPU_SHADER_CREATE_NAME_STRING, NULL);
    desc.label = WEBGPU_INTERNAL_CharPtrToWebGPUStringView(debugName);

    WGPUShaderSourceWGSL source;

    source.code = (WGPUStringView){ .data = (char *)createinfo->code, .length = createinfo->code_size };
    source.chain.next = NULL;
    source.chain.sType = WGPUSType_ShaderSourceWGSL;

    desc.nextInChain = &source.chain;
    shader->shader = wgpuDeviceCreateShaderModule(((WebGPURenderer *)driverData)->device, &desc);

    shader->header.num_samplers = createinfo->num_samplers;
    shader->header.num_readonly_storage_textures = createinfo->num_readonly_storage_textures;
    shader->header.num_readonly_storage_buffers = createinfo->num_readonly_storage_buffers;
    shader->header.num_readwrite_storage_textures = createinfo->num_readwrite_storage_textures;
    shader->header.num_readwrite_storage_buffers = createinfo->num_readwrite_storage_buffers;
    shader->header.num_uniform_buffers = createinfo->num_uniform_buffers;

    shader->entrypoint = SDL_strdup(createinfo->entrypoint);
    shader->numSamplers = createinfo->num_samplers;
    shader->numReadOnlyStorageTextures = createinfo->num_readonly_storage_textures;
    shader->numReadOnlyStorageBuffers = createinfo->num_readonly_storage_buffers;
    shader->numReadWriteStorageTextures = createinfo->num_readwrite_storage_textures;
    shader->numReadWriteStorageBuffers = createinfo->num_readwrite_storage_buffers;

    return (SDL_GPUShader *)shader;
}

static void WEBGPU_INTERNAL_ReleaseShader(WebGPUShader *shader)
{
    if (SDL_GetAtomicInt(&shader->referenceCount) == 0) {
        wgpuShaderModuleRelease(shader->shader);

        SDL_free(shader->entrypoint);
        SDL_free(shader);
    } else {
        shader->shouldFree = true;
    }
}

static void WEBGPU_ReleaseShader(SDL_GPURenderer *driverData, SDL_GPUShader *shader)
{
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)shader);
}

static void WEBGPU_INTERNAL_EnsureGraphicsPipelineExists(WebGPURenderer *renderer, WebGPUGraphicsPipeline *pipeline)
{
    if (pipeline->hasBeenCreated) {
        return;
    }

    WGPURenderPipelineDescriptor pipelineDesc;

    WebGPUShader *vertexShader = (WebGPUShader *)pipeline->createInfo.vertex_shader;
    WebGPUShader *fragmentShader = (WebGPUShader *)pipeline->createInfo.fragment_shader;

    // Vulkan and D3D12 don't use the bias for lines and points, and WebGPU doesn't accept it for them.
    bool enableDepthBias = pipeline->createInfo.rasterizer_state.enable_depth_bias &&
                           (pipeline->createInfo.primitive_type == SDL_GPU_PRIMITIVETYPE_TRIANGLELIST ||
                            pipeline->createInfo.primitive_type == SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP);

    WGPUDepthStencilState depthStencilState = {
        .depthBias = enableDepthBias ? (Sint32)pipeline->createInfo.rasterizer_state.depth_bias_constant_factor : 0,
        .depthBiasClamp = enableDepthBias ? pipeline->createInfo.rasterizer_state.depth_bias_clamp : 0.0f,
        .depthBiasSlopeScale = enableDepthBias ? pipeline->createInfo.rasterizer_state.depth_bias_slope_factor : 0.0f,
        .depthCompare = pipeline->createInfo.depth_stencil_state.enable_depth_test ? SDLToWebGPU_CompareFunc[pipeline->createInfo.depth_stencil_state.compare_op] : WGPUCompareFunction_Always,
        .depthWriteEnabled = pipeline->createInfo.depth_stencil_state.enable_depth_test && pipeline->createInfo.depth_stencil_state.enable_depth_write,
        .stencilBack = pipeline->createInfo.depth_stencil_state.enable_stencil_test ? (WGPUStencilFaceState){
                                                                                          .compare = SDLToWebGPU_CompareFunc[pipeline->createInfo.depth_stencil_state.back_stencil_state.compare_op],
                                                                                          .depthFailOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.back_stencil_state.depth_fail_op],
                                                                                          .failOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.back_stencil_state.fail_op],
                                                                                          .passOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.back_stencil_state.pass_op],
                                                                                      }
                                                                                    : (WGPUStencilFaceState){ 0 },
        .stencilFront = pipeline->createInfo.depth_stencil_state.enable_stencil_test ? (WGPUStencilFaceState){
                                                                                           .compare = SDLToWebGPU_CompareFunc[pipeline->createInfo.depth_stencil_state.front_stencil_state.compare_op],
                                                                                           .depthFailOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.front_stencil_state.depth_fail_op],
                                                                                           .failOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.front_stencil_state.fail_op],
                                                                                           .passOp = SDLToWebGPU_StencilOp[pipeline->createInfo.depth_stencil_state.front_stencil_state.pass_op],
                                                                                       }
                                                                                     : (WGPUStencilFaceState){ 0 },
        .stencilReadMask = pipeline->createInfo.depth_stencil_state.enable_stencil_test ? pipeline->createInfo.depth_stencil_state.compare_mask : 0,
        .stencilWriteMask = pipeline->createInfo.depth_stencil_state.enable_stencil_test ? pipeline->createInfo.depth_stencil_state.write_mask : 0,
        .format = SDLToWebGPU_TextureFormat[pipeline->createInfo.target_info.depth_stencil_format],
        .nextInChain = NULL,
    };

    WGPUColorTargetState *colorTargets = SDL_calloc(pipeline->createInfo.target_info.num_color_targets, sizeof(WGPUColorTargetState));
    WGPUBlendState *colorTargetBlendStates = SDL_calloc(pipeline->createInfo.target_info.num_color_targets, sizeof(WGPUBlendState));
    for (int i = 0; i < pipeline->createInfo.target_info.num_color_targets; i++) {
        const SDL_GPUColorTargetDescription *targetDesc = &pipeline->createInfo.target_info.color_target_descriptions[i];

        if (WEBGPU_INTERNAL_TextureFormatSupportsBlending(SDLToWebGPU_TextureFormat[targetDesc->format], renderer) && targetDesc->blend_state.enable_blend) {
            colorTargetBlendStates[i].color = (WGPUBlendComponent){
                .dstFactor = SDLToWebGPU_BlendFactor[targetDesc->blend_state.dst_color_blendfactor],
                .srcFactor = SDLToWebGPU_BlendFactor[targetDesc->blend_state.src_color_blendfactor],
                .operation = SDLToWebGPU_BlendOp[targetDesc->blend_state.color_blend_op],
            };

            colorTargetBlendStates[i].alpha = (WGPUBlendComponent){
                .dstFactor = SDLToWebGPU_BlendFactor[targetDesc->blend_state.dst_alpha_blendfactor],
                .srcFactor = SDLToWebGPU_BlendFactor[targetDesc->blend_state.src_alpha_blendfactor],
                .operation = SDLToWebGPU_BlendOp[targetDesc->blend_state.alpha_blend_op],
            };

            // WebGPU's strict about not allowing factors less than 1 for min & max so we'll set them here
            if (colorTargetBlendStates[i].color.operation == WGPUBlendOperation_Min || colorTargetBlendStates[i].color.operation == WGPUBlendOperation_Max) {
                colorTargetBlendStates[i].color.dstFactor = WGPUBlendFactor_One;
                colorTargetBlendStates[i].color.srcFactor = WGPUBlendFactor_One;
            }

            if (colorTargetBlendStates[i].alpha.operation == WGPUBlendOperation_Min || colorTargetBlendStates[i].alpha.operation == WGPUBlendOperation_Max) {
                colorTargetBlendStates[i].alpha.dstFactor = WGPUBlendFactor_One;
                colorTargetBlendStates[i].alpha.srcFactor = WGPUBlendFactor_One;
            }

            colorTargets[i].blend = &colorTargetBlendStates[i];
        } else {
            colorTargets[i].blend = NULL;
        }
        colorTargets[i].format = SDLToWebGPU_TextureFormat[targetDesc->format];
        colorTargets[i].nextInChain = NULL;

        if (targetDesc->blend_state.enable_color_write_mask) {
            if (targetDesc->blend_state.color_write_mask & SDL_GPU_COLORCOMPONENT_A) {
                colorTargets[i].writeMask |= WGPUColorWriteMask_Alpha;
            }
            if (targetDesc->blend_state.color_write_mask & SDL_GPU_COLORCOMPONENT_R) {
                colorTargets[i].writeMask |= WGPUColorWriteMask_Red;
            }
            if (targetDesc->blend_state.color_write_mask & SDL_GPU_COLORCOMPONENT_G) {
                colorTargets[i].writeMask |= WGPUColorWriteMask_Green;
            }
            if (targetDesc->blend_state.color_write_mask & SDL_GPU_COLORCOMPONENT_B) {
                colorTargets[i].writeMask |= WGPUColorWriteMask_Blue;
            }
        } else {
            colorTargets[i].writeMask = WGPUColorWriteMask_All;
        }
    }

    WGPUFragmentState fragmentState = { 0 };
    if (fragmentShader != NULL) {
        fragmentState.constantCount = 0;
        fragmentState.constants = NULL;
        fragmentState.targets = colorTargets;
        fragmentState.targetCount = pipeline->createInfo.target_info.num_color_targets;
        fragmentState.entryPoint = (WGPUStringView){ fragmentShader->entrypoint, SDL_strlen(fragmentShader->entrypoint) };
        fragmentState.module = fragmentShader->shader;
    }

    WGPUVertexBufferLayout *vertexBufferLayouts = SDL_calloc(pipeline->createInfo.vertex_input_state.num_vertex_buffers, sizeof(WGPUVertexBufferLayout));

    for (int i = 0; i < pipeline->createInfo.vertex_input_state.num_vertex_buffers; i++) {
        vertexBufferLayouts[i].stepMode = SDLToWebGPU_VertexInputRate[pipeline->createInfo.vertex_input_state.vertex_buffer_descriptions[i].input_rate];
        vertexBufferLayouts[i].arrayStride = pipeline->createInfo.vertex_input_state.vertex_buffer_descriptions[i].pitch;
        vertexBufferLayouts[i].nextInChain = NULL;

        WGPUVertexAttribute *attributes = SDL_calloc(MAX_VERTEX_ATTRIBUTES, sizeof(WGPUVertexAttribute));
        Uint32 attributeCount = 0;
        Uint32 currentOffset = 0;

        for (int j = 0; j < pipeline->createInfo.vertex_input_state.num_vertex_attributes; j++) {
            const SDL_GPUVertexAttribute *attr = &pipeline->createInfo.vertex_input_state.vertex_attributes[j];

            if (pipeline->createInfo.vertex_input_state.vertex_attributes[j].buffer_slot == i) {
                attributes[currentOffset].offset = attr->offset;
                attributes[currentOffset].format = SDLToWebGPU_VertexFormat[attr->format];
                attributes[currentOffset].nextInChain = NULL;
                attributes[currentOffset].shaderLocation = attr->location;
                attributeCount++;
                currentOffset++;
            }
        }

        vertexBufferLayouts[i].attributeCount = attributeCount;
        vertexBufferLayouts[i].attributes = attributes;
    }

    WGPUVertexState vertexState = {
        .bufferCount = pipeline->createInfo.vertex_input_state.num_vertex_buffers,
        .buffers = vertexBufferLayouts,
        .constantCount = 0,
        .constants = NULL,
        .entryPoint = { vertexShader->entrypoint, SDL_strlen(vertexShader->entrypoint) },
        .module = vertexShader->shader,
        .nextInChain = NULL,
    };

    WGPUMultisampleState multisampleState = {
        .alphaToCoverageEnabled = pipeline->createInfo.multisample_state.enable_alpha_to_coverage,
        .mask = 0xFFFFFFFF, // Unimplemented in SDL_GPU
        .nextInChain = NULL,
    };

    switch (pipeline->createInfo.multisample_state.sample_count) {
    case SDL_GPU_SAMPLECOUNT_1:
        multisampleState.count = 1;
        break;
    case SDL_GPU_SAMPLECOUNT_2:
    case SDL_GPU_SAMPLECOUNT_8:
        if (renderer->debugMode) {
            SDL_LogDebug(SDL_LOG_CATEGORY_GPU, "WebGPU only supports 1x or 4x multisampling! Falling back to 4x.");
        }
        multisampleState.count = 4;
        break;
    case SDL_GPU_SAMPLECOUNT_4:
        multisampleState.count = 4;
        break;
    }

    WGPUPrimitiveState primitiveState = {
        .cullMode = SDLToWebGPU_CullMode[pipeline->createInfo.rasterizer_state.cull_mode],
        .frontFace = SDLToWebGPU_FrontFace[pipeline->createInfo.rasterizer_state.front_face],
        .stripIndexFormat = pipeline->stripIndexFormat,
        .topology = SDLToWebGPU_PrimitiveType[pipeline->createInfo.primitive_type],
        .unclippedDepth = !pipeline->createInfo.rasterizer_state.enable_depth_clip,
        .nextInChain = NULL,
    };

    WGPUBindGroupLayout *bindGroupLayouts = SDL_calloc(4, sizeof(WGPUBindGroupLayout));
    bindGroupLayouts[0] = pipeline->vertexBindGroupLayouts.samplerStorageBindGroupLayout;
    bindGroupLayouts[1] = pipeline->vertexBindGroupLayouts.uniformBindGroupLayout;
    bindGroupLayouts[2] = pipeline->fragmentBindGroupLayouts.samplerStorageBindGroupLayout;
    bindGroupLayouts[3] = pipeline->fragmentBindGroupLayouts.uniformBindGroupLayout;

    WGPUPipelineLayoutDescriptor pipelineLayoutDesc = {
        .bindGroupLayoutCount = 4,
        .bindGroupLayouts = bindGroupLayouts,
        .immediateSize = 0,
        .label = WGPU_STRING_VIEW_INIT,
        .nextInChain = NULL,
    };

    WGPUPipelineLayout pipelineLayout = wgpuDeviceCreatePipelineLayout(renderer->device, &pipelineLayoutDesc);
    const char *debugName = SDL_GetStringProperty(pipeline->createInfo.props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_NAME_STRING, NULL);

    pipelineDesc.label = WEBGPU_INTERNAL_CharPtrToWebGPUStringView(debugName);
    pipelineDesc.vertex = vertexState;
    pipelineDesc.fragment = fragmentShader ? &fragmentState : NULL;
    pipelineDesc.multisample = multisampleState;
    pipelineDesc.depthStencil = pipeline->createInfo.target_info.has_depth_stencil_target ? &depthStencilState : NULL;
    pipelineDesc.primitive = primitiveState;
    pipelineDesc.layout = pipelineLayout;
    pipelineDesc.nextInChain = NULL;

    pipeline->pipeline = wgpuDeviceCreateRenderPipeline(renderer->device, &pipelineDesc);
    wgpuPipelineLayoutRelease(pipelineLayout);

    for (int i = 0; i < pipeline->createInfo.vertex_input_state.num_vertex_buffers; i++) {
        SDL_free((void *)vertexBufferLayouts[i].attributes);
    }

    SDL_free(colorTargetBlendStates);

    SDL_free(vertexBufferLayouts);
    SDL_free(colorTargets);

    SDL_free(bindGroupLayouts);

    pipeline->hasBeenCreated = true;
}

static SDL_GPUGraphicsPipeline *WEBGPU_CreateGraphicsPipeline(SDL_GPURenderer *driverData, const SDL_GPUGraphicsPipelineCreateInfo *createInfo)
{
    WebGPUGraphicsPipeline *pipeline;
    pipeline = SDL_calloc(1, sizeof(*pipeline));

    // Most of the time these pointers are given to memory in the stack,
    // so we'll have to allocate heap memory and copy it over or else shit'll blow up
    SDL_GPUColorTargetDescription *targets = NULL;
    SDL_GPUVertexAttribute *vertexAttributes = NULL;
    SDL_GPUVertexBufferDescription *vertexBufferDescriptions = NULL;
    SDL_PropertiesID props = SDL_CreateProperties();

    SDL_CopyProperties(createInfo->props, props);

    targets = SDL_calloc(createInfo->target_info.num_color_targets, sizeof(*targets));
    vertexAttributes = SDL_calloc(createInfo->vertex_input_state.num_vertex_attributes, sizeof(*vertexAttributes));
    vertexBufferDescriptions = SDL_calloc(createInfo->vertex_input_state.num_vertex_buffers, sizeof(*vertexBufferDescriptions));

    for (int i = 0; i < createInfo->vertex_input_state.num_vertex_attributes; i++) {
        vertexAttributes[i] = createInfo->vertex_input_state.vertex_attributes[i];
    }

    for (int i = 0; i < createInfo->vertex_input_state.num_vertex_buffers; i++) {
        vertexBufferDescriptions[i] = createInfo->vertex_input_state.vertex_buffer_descriptions[i];
    }

    for (int i = 0; i < createInfo->target_info.num_color_targets; i++) {
        targets[i] = createInfo->target_info.color_target_descriptions[i];
    }

    pipeline->createInfo = (SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = createInfo->vertex_shader,
        .fragment_shader = createInfo->fragment_shader,
        .vertex_input_state = {
            .vertex_attributes = vertexAttributes,
            .vertex_buffer_descriptions = vertexBufferDescriptions,
            .num_vertex_buffers = createInfo->vertex_input_state.num_vertex_buffers,
            .num_vertex_attributes = createInfo->vertex_input_state.num_vertex_attributes,
        },
        .primitive_type = createInfo->primitive_type,
        .rasterizer_state = createInfo->rasterizer_state,
        .multisample_state = createInfo->multisample_state,
        .depth_stencil_state = createInfo->depth_stencil_state,
        .target_info = {
            .color_target_descriptions = targets,
            .num_color_targets = createInfo->target_info.num_color_targets,
            .has_depth_stencil_target = createInfo->target_info.has_depth_stencil_target,
            .depth_stencil_format = createInfo->target_info.depth_stencil_format,
        },
        .props = props,
    };

    SDL_AtomicIncRef(&((WebGPUShader *)pipeline->createInfo.vertex_shader)->referenceCount);
    if (pipeline->createInfo.fragment_shader != NULL) {
        SDL_AtomicIncRef(&((WebGPUShader *)pipeline->createInfo.fragment_shader)->referenceCount);
    }

    return (SDL_GPUGraphicsPipeline *)pipeline;
}

static void WEBGPU_ReleaseGraphicsPipeline(SDL_GPURenderer *device, SDL_GPUGraphicsPipeline *_pipeline)
{
    WebGPUGraphicsPipeline *pipeline = (WebGPUGraphicsPipeline *)_pipeline;

    if (pipeline->hasBeenCreated) {
        wgpuRenderPipelineRelease(pipeline->pipeline);

        wgpuBindGroupLayoutRelease(pipeline->vertexBindGroupLayouts.samplerStorageBindGroupLayout);
        wgpuBindGroupLayoutRelease(pipeline->fragmentBindGroupLayouts.samplerStorageBindGroupLayout);
    }

    // We only free these when the pipeline's released, since it might be recreated.

    (void)SDL_AtomicDecRef(&((WebGPUShader *)pipeline->createInfo.vertex_shader)->referenceCount);
    if (pipeline->createInfo.fragment_shader != NULL) {
        (void)SDL_AtomicDecRef(&((WebGPUShader *)pipeline->createInfo.fragment_shader)->referenceCount);
    }

    if (((WebGPUShader *)pipeline->createInfo.vertex_shader)->shouldFree) {
        WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)pipeline->createInfo.vertex_shader);
    }
    if (pipeline->createInfo.fragment_shader != NULL && ((WebGPUShader *)pipeline->createInfo.fragment_shader)->shouldFree) {
        WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)pipeline->createInfo.fragment_shader);
    }

    SDL_free((SDL_GPUColorTargetDescription *)pipeline->createInfo.target_info.color_target_descriptions);
    SDL_free((SDL_GPUVertexAttribute *)pipeline->createInfo.vertex_input_state.vertex_attributes);
    SDL_free((SDL_GPUVertexBufferDescription *)pipeline->createInfo.vertex_input_state.vertex_buffer_descriptions);
    SDL_DestroyProperties(pipeline->createInfo.props);

    SDL_free(pipeline);
}

typedef struct WebGPUPipelineCache
{
    Uint8 fingerprint[32];
} WebGPUPipelineCache;

static SDL_GPUPipelineCache *WEBGPU_CreatePipelineCache(
    SDL_GPURenderer *driverData,
    const SDL_GPUPipelineCacheCreateInfo *createinfo)
{
    WebGPUPipelineCache *cache = (WebGPUPipelineCache *)SDL_calloc(1, sizeof(WebGPUPipelineCache));
    (void)driverData;
    (void)createinfo;
    return (SDL_GPUPipelineCache *)cache;
}

static void *WEBGPU_GetPipelineCacheData(
    SDL_GPURenderer *driverData,
    SDL_GPUPipelineCache *pipelineCache,
    size_t *dataSize)
{
    WebGPUPipelineCache *cache = (WebGPUPipelineCache *)pipelineCache;
    (void)driverData;
    return SDL_GPU_PackPipelineCacheBlob(
        SDL_GPU_PIPELINECACHE_BACKEND_WGPU,
        cache->fingerprint,
        NULL,
        0,
        dataSize);
}

static void WEBGPU_ReleasePipelineCache(
    SDL_GPURenderer *driverData,
    SDL_GPUPipelineCache *pipelineCache)
{
    (void)driverData;
    SDL_free(pipelineCache);
}

static void WEBGPU_INTERNAL_EnsureComputePipelineExists(WebGPURenderer *renderer, WebGPUComputePipeline *pipeline)
{
    if (pipeline->hasBeenCreated) {
        return;
    }

    WGPUComputePipelineDescriptor pipelineDesc;

    WGPUPipelineLayout pipelineLayout;
    WGPUPipelineLayoutDescriptor pipelineLayoutDesc;
    WGPUBindGroupLayout *pipelineLayoutEntries = NULL;

    WGPUShaderModuleDescriptor shaderDesc;
    WGPUShaderSourceWGSL shaderSource;
    WGPUShaderModule shader;

    const char *pipelineDebugName = SDL_GetStringProperty(pipeline->createInfo.props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_NAME_STRING, NULL);

    shaderSource.chain.next = NULL;
    shaderSource.chain.sType = WGPUSType_ShaderSourceWGSL;
    shaderSource.code = (WGPUStringView){ (char *)pipeline->createInfo.code, pipeline->createInfo.code_size };

    shaderDesc.label = (WGPUStringView){ NULL, 0 };
    shaderDesc.nextInChain = &shaderSource.chain;

    shader = wgpuDeviceCreateShaderModule(renderer->device, &shaderDesc);

    if (!shader) {
        SDL_assert_release(!"Failed to create shader module for compute pipeline!");
        return;
    }

    pipelineLayoutEntries = SDL_calloc(3, sizeof(*pipelineLayoutEntries));
    pipelineLayoutEntries[0] = pipeline->bindGroupLayouts.samplerStorageBindGroupLayout;
    pipelineLayoutEntries[1] = pipeline->bindGroupLayouts.readWriteStorageBindGroupLayout;
    pipelineLayoutEntries[2] = pipeline->bindGroupLayouts.uniformBindGroupLayout;

    pipelineLayoutDesc.bindGroupLayoutCount = 3;
    pipelineLayoutDesc.immediateSize = 0;
    pipelineLayoutDesc.label = (WGPUStringView){ NULL, 0 };
    pipelineLayoutDesc.nextInChain = NULL;
    pipelineLayoutDesc.bindGroupLayouts = pipelineLayoutEntries;

    pipelineLayout = wgpuDeviceCreatePipelineLayout(renderer->device, &pipelineLayoutDesc);

    if (!pipelineLayout) {
        SDL_assert_release(!"Failed to create pipeline layout for compute pipeline!");
    }

    pipelineDesc.compute = (WGPUComputeState){
        .constantCount = 0,
        .constants = NULL,
        .entryPoint = (WGPUStringView){ pipeline->createInfo.entrypoint, SDL_strlen(pipeline->createInfo.entrypoint) },
        .module = shader,
        .nextInChain = NULL,
    };
    pipelineDesc.label = pipelineDebugName != NULL ? (WGPUStringView){ pipelineDebugName, SDL_strlen(pipelineDebugName) } : (WGPUStringView){ NULL, 0 };
    pipelineDesc.layout = pipelineLayout;
    pipelineDesc.nextInChain = NULL;

    pipeline->pipeline = wgpuDeviceCreateComputePipeline(renderer->device, &pipelineDesc);

    SDL_free(pipelineLayoutEntries);

    wgpuShaderModuleRelease(shader);
    wgpuPipelineLayoutRelease(pipelineLayout);

    if (pipeline->pipeline == NULL) {
        SDL_assert_release(!"Failed to create compute pipeline!");
    }

    pipeline->hasBeenCreated = true;
}

static SDL_GPUComputePipeline *WEBGPU_CreateComputePipeline(SDL_GPURenderer *device, const SDL_GPUComputePipelineCreateInfo *createInfo)
{
    WebGPUComputePipeline *pipeline = NULL;
    pipeline = SDL_calloc(1, sizeof(*pipeline));

    // Like with the render pipeline, we can't be sure that the pointers we've been given in createInfo won't be freed before pipeline creation.
    // So, we'll copy their data and hopefully remember to free them when we're done :P

    Uint8 *code = NULL;
    char *entrypoint = NULL;
    SDL_PropertiesID props = SDL_CreateProperties();

    code = SDL_malloc(createInfo->code_size);
    if (code != NULL) {
        SDL_memcpy(code, createInfo->code, createInfo->code_size);
    }
    entrypoint = SDL_strdup((char *)createInfo->entrypoint);

    SDL_CopyProperties(createInfo->props, props);

    pipeline->createInfo = *createInfo;
    pipeline->createInfo.code = code;
    pipeline->createInfo.entrypoint = entrypoint;
    pipeline->createInfo.props = props;

    return (SDL_GPUComputePipeline *)pipeline;
}

static void WEBGPU_ReleaseComputePipeline(SDL_GPURenderer *driverData, SDL_GPUComputePipeline *computePipeline)
{
    WebGPUComputePipeline *pipeline = (WebGPUComputePipeline *)computePipeline;

    if (pipeline->hasBeenCreated) {
        wgpuComputePipelineRelease(pipeline->pipeline);

        wgpuBindGroupLayoutRelease(pipeline->bindGroupLayouts.readWriteStorageBindGroupLayout);
        wgpuBindGroupLayoutRelease(pipeline->bindGroupLayouts.samplerStorageBindGroupLayout);
    }

    // const pointers aren't real wake up sheeple
    SDL_free((char *)pipeline->createInfo.code);
    SDL_free((char *)pipeline->createInfo.entrypoint);
    SDL_DestroyProperties(pipeline->createInfo.props);

    SDL_free(computePipeline);
}

static void WEBGPU_ReleaseFence(SDL_GPURenderer *device, SDL_GPUFence *fence)
{
    WEBGPU_INTERNAL_QueueFenceForRelease((WebGPURenderer *)device, (WebGPUFence *)fence);
}

// Should out to klukaszek for writing the blit code because wow I hate blitting
static void WEBGPU_INTERNAL_InitBlitResources(
    WebGPURenderer *renderer)
{
    SDL_GPUShaderCreateInfo2 shaderCreateInfo;

    renderer->blitPipelineCapacity = 2;
    renderer->blitPipelineCount = 0;
    renderer->blitPipelines = (BlitPipelineCacheEntry *)SDL_calloc(
        renderer->blitPipelineCapacity, sizeof(BlitPipelineCacheEntry));

    // Fullscreen vertex shader
    SDL_zero(shaderCreateInfo);
    shaderCreateInfo.code = (Uint8 *)blitVert;
    shaderCreateInfo.code_size = SDL_strlen(blitVert);
    shaderCreateInfo.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    shaderCreateInfo.format = SDL_GPU_SHADERFORMAT_WGSL;
    shaderCreateInfo.entrypoint = "main";

    renderer->blitResources.blitVertexShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blitVertexShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile vertex shader for blit!");
    }

    shaderCreateInfo.code = (Uint8 *)blit2DShader;
    shaderCreateInfo.code_size = SDL_strlen(blit2DShader);
    shaderCreateInfo.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shaderCreateInfo.num_samplers = 1;
    shaderCreateInfo.num_uniform_buffers = 1;
    renderer->blitResources.blit2DShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blit2DShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile Blit2D pixel shader!");
    }

    shaderCreateInfo.code = (Uint8 *)blit2DArrayShader;
    shaderCreateInfo.code_size = SDL_strlen(blit2DArrayShader);
    shaderCreateInfo.entrypoint = "main";
    renderer->blitResources.blit2DArrayShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blit2DArrayShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile Blit2DArray pixel shader!");
    }

    shaderCreateInfo.code = (Uint8 *)blit3DShader;
    shaderCreateInfo.code_size = SDL_strlen(blit3DShader);
    renderer->blitResources.blit3DShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blit3DShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile Blit3D pixel shader!");
    }

    shaderCreateInfo.code = (Uint8 *)blitCubeShader;
    shaderCreateInfo.code_size = SDL_strlen(blitCubeShader);
    renderer->blitResources.blitCubeShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blitCubeShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile BlitCube pixel shader!");
    }

    shaderCreateInfo.code = (Uint8 *)blitCubeArrayShader;
    shaderCreateInfo.code_size = SDL_strlen(blitCubeArrayShader);
    renderer->blitResources.blitCubeArrayShader = WEBGPU_CreateShader(
        (SDL_GPURenderer *)renderer,
        &shaderCreateInfo);
    if (renderer->blitResources.blitCubeArrayShader == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to compile BlitCubeArray pixel shader!");
    }

    SDL_GPUSamplerCreateInfo nearestCreateInfo = (SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_NEAREST,
        .mag_filter = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .min_lod = 0,
        .max_lod = 1000,
    };

    renderer->blitResources.blitNearestSampler = WEBGPU_CreateSampler(
        (SDL_GPURenderer *)renderer,
        &nearestCreateInfo);

    if (renderer->blitResources.blitNearestSampler == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to create blit nearest sampler!");
    }

    SDL_GPUSamplerCreateInfo linearCreateInfo = (SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR,
        .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .min_lod = 0,
        .max_lod = 1000,
    };

    renderer->blitResources.blitLinearSampler = WEBGPU_CreateSampler(
        (SDL_GPURenderer *)renderer,
        &linearCreateInfo);

    if (renderer->blitResources.blitLinearSampler == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to create blit linear sampler!");
    }
}

static void WEBGPU_INTERNAL_ReleaseUniformResources(WebGPURenderer *renderer)
{
    for (int i = 0; i < 12; i++) {
        WEBGPU_INTERNAL_ReleaseBufferContainer(renderer, renderer->uniformBuffers[i]);
    }
    for (int i = 0; i < 3; i++) {
        wgpuBindGroupRelease(renderer->uniformBufferBindGroups[i]);
        wgpuBindGroupLayoutRelease(renderer->uniformBufferBindGroupLayouts[i]);
    }
}

static void WEBGPU_INTERNAL_ReleaseQuerySets(WebGPURenderer *renderer)
{
    if (WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TimestampQuery)) {
        wgpuQuerySetRelease(renderer->timestampQuerySet);
    }

    wgpuQuerySetRelease(renderer->occlusionQuerySet);
}

static void WEBGPU_INTERNAL_ReleaseBlitResources(WebGPURenderer *renderer)
{
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blit2DArrayShader);
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blit2DShader);
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blit3DShader);
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blitCubeShader);
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blitCubeArrayShader);
    WEBGPU_INTERNAL_ReleaseShader((WebGPUShader *)renderer->blitResources.blitVertexShader);
    WEBGPU_INTERNAL_ReleaseSampler(renderer, (WebGPUSampler *)renderer->blitResources.blitLinearSampler);
    WEBGPU_INTERNAL_ReleaseSampler(renderer, (WebGPUSampler *)renderer->blitResources.blitNearestSampler);

    for (int i = 0; i < renderer->blitPipelineCount; i++) {
        WEBGPU_ReleaseGraphicsPipeline((SDL_GPURenderer *)renderer, renderer->blitPipelines[i].pipeline);
    }
}

static WebGPUBuffer *WEBGPU_INTERNAL_CreateBuffer(WebGPURenderer *renderer, Uint64 size, SDL_GPUBufferUsageFlags usageFlags, WebGPUBufferType bufferType, const char *debugName)
{
    WGPUBufferUsage usages = 0;

    if (bufferType == WEBGPU_BUFFER_TYPE_GPU) {
        if (usageFlags & SDL_GPU_BUFFERUSAGE_VERTEX) {
            usages |= WGPUBufferUsage_Vertex;
            usages |= WGPUBufferUsage_CopyDst;
            usages |= WGPUBufferUsage_CopySrc;
        }

        if (usageFlags & SDL_GPU_BUFFERUSAGE_INDEX) {
            usages |= WGPUBufferUsage_Index;
            usages |= WGPUBufferUsage_CopyDst;
            usages |= WGPUBufferUsage_CopySrc;
        }

        if (usageFlags & (SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ |
                          SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE |
                          SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                          SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) {
            usages |= WGPUBufferUsage_Storage;
            usages |= WGPUBufferUsage_CopyDst;
            usages |= WGPUBufferUsage_CopySrc;
        }

        if (usageFlags & SDL_GPU_BUFFERUSAGE_INDIRECT) {
            usages |= WGPUBufferUsage_Indirect;
            usages |= WGPUBufferUsage_CopyDst;
            usages |= WGPUBufferUsage_CopySrc;
        }

        if (usageFlags & SDL_GPU_BUFFERUSAGE_QUERY) {
            usages |= WGPUBufferUsage_QueryResolve;
            usages |= WGPUBufferUsage_CopySrc;
            usages |= WGPUBufferUsage_CopyDst;
        }
    } else if (bufferType == WEBGPU_BUFFER_TYPE_TRANSFER_UPLOAD) {
        // HACK:
        // Anything with a MapWrite usage can't be copied to. This has the issue of making
        // it impossible to upload pseudo-mapped data to a buffer which can also be mapped.
        // God I hate this. Why do you do these things to me Firefox?
        if (size <= renderer->pseudoMapBufferSizeThreshold) {
            usages |= WGPUBufferUsage_CopyDst;
        } else {
            usages |= WGPUBufferUsage_MapWrite;
        }
        usages |= WGPUBufferUsage_CopySrc;
    } else if (bufferType == WEBGPU_BUFFER_TYPE_TRANSFER_DOWNLOAD) {
        usages |= WGPUBufferUsage_MapRead;
        usages |= WGPUBufferUsage_CopyDst;
    } else if (bufferType == WEBGPU_BUFFER_TYPE_TRANSFER_GPUONLY) {
        usages |= WGPUBufferUsage_CopyDst;
        usages |= WGPUBufferUsage_CopySrc;
    } else if (bufferType == WEBGPU_BUFFER_TYPE_UNIFORM) {
        usages |= WGPUBufferUsage_Uniform;
        usages |= WGPUBufferUsage_CopyDst;
        usages |= WGPUBufferUsage_CopySrc;
    }

    WebGPUBuffer *buf = SDL_calloc(1, sizeof(*buf));

    buf->size = ALIGN_VALUE(size, 4);
    buf->usage = usages;
    buf->type = bufferType;
    buf->identifier = SDL_GetAtomicInt(&renderer->nextBindableResourceID);

    SDL_AtomicIncRef(&renderer->nextBindableResourceID);

    WGPUBufferDescriptor desc = {
        .label = debugName != NULL ? (WGPUStringView){ debugName, SDL_strlen(debugName) } : (WGPUStringView){ NULL, 0 },
        .size = ALIGN_VALUE(size, 4),
        .usage = usages,
        .mappedAtCreation = false,
        .nextInChain = NULL,
    };

    buf->buffer = wgpuDeviceCreateBuffer(renderer->device, &desc);
    SDL_SetAtomicInt(&buf->referenceCount, 0);

    return buf;
}

static WebGPUBufferContainer *WEBGPU_INTERNAL_CreateBufferContainer(
    WebGPURenderer *renderer,
    Uint64 size,
    SDL_GPUBufferUsageFlags usageFlags,
    WebGPUBufferType bufferType,
    bool dedicated,
    const char *debugName)
{
    WebGPUBufferContainer *bufferContainer;
    WebGPUBuffer *buffer;

    buffer = WEBGPU_INTERNAL_CreateBuffer(
        renderer,
        size,
        usageFlags,
        bufferType,
        debugName);

    if (buffer == NULL) {
        return NULL;
    }

    bufferContainer = SDL_calloc(1, sizeof(WebGPUBufferContainer));

    bufferContainer->activeBuffer = buffer;
    buffer->container = bufferContainer;

    bufferContainer->bufferCapacity = 1;
    bufferContainer->bufferCount = 1;
    bufferContainer->buffers = SDL_calloc(bufferContainer->bufferCapacity, sizeof(WebGPUBuffer *));
    bufferContainer->buffers[0] = bufferContainer->activeBuffer;
    bufferContainer->bufferType = bufferType;
    bufferContainer->usageFlags = usageFlags;
    bufferContainer->size = ALIGN_VALUE(size, 4);

    // The memory is allocated when the transfer buffer's first mapped.
    bufferContainer->pseudoMappedRange = NULL;
    bufferContainer->shouldPseudomap = size <= renderer->pseudoMapBufferSizeThreshold && bufferType == WEBGPU_BUFFER_TYPE_TRANSFER_UPLOAD;

    return bufferContainer;
}

static void WEBGPU_INTERNAL_ReleaseBuffer(WebGPURenderer *renderer, WebGPUBuffer *buffer)
{
    wgpuBufferRelease(buffer->buffer);
    SDL_free(buffer);
    buffer = NULL;
}

static void WEBGPU_INTERNAL_ReleaseTextureView(WebGPURenderer *renderer, WebGPUTextureView *view)
{
    wgpuTextureViewRelease(view->view);
    SDL_free(view);
    view = NULL;
}

static void WEBGPU_INTERNAL_ReleaseTexture(WebGPURenderer *renderer, WebGPUTexture *texture)
{
    for (int i = 0; i < texture->textureViewCount; i++) {
        WEBGPU_INTERNAL_ReleaseTextureView(renderer, texture->textureViews[i]);
    }

    WEBGPU_INTERNAL_ReleaseTextureView(renderer, texture->fullTextureView);
    if (texture->storageTextureView) {
        WEBGPU_INTERNAL_ReleaseTextureView(renderer, texture->storageTextureView);
    }

    wgpuTextureRelease(texture->texture);
    SDL_free(texture->textureViews);
    SDL_free(texture);
    texture = NULL;
}

static void WEBGPU_INTERNAL_ReleaseTextureContainer(WebGPURenderer *renderer, WebGPUTextureContainer *container)
{
    for (int i = 0; i < container->textureCount; i++) {
        WEBGPU_INTERNAL_ReleaseTexture(renderer, container->textures[i]);
    }
    SDL_DestroyProperties(container->header.info.props);
    SDL_free(container->textures);
    SDL_free(container);
    container = NULL;
}

static void WEBGPU_INTERNAL_ReleaseBufferContainer(WebGPURenderer *renderer, WebGPUBufferContainer *container)
{
    if (container == NULL) {
        return;
    }

    for (int i = 0; i < container->bufferCount; i++) {
        WEBGPU_INTERNAL_ReleaseBuffer(renderer, container->buffers[i]);
    }

    SDL_free(container->pseudoMappedRange);
    SDL_free(container->buffers);
    SDL_free(container);
    container = NULL;
}

static void WEBGPU_INTERNAL_CycleBufferContainer(WebGPURenderer *renderer, WebGPUBufferContainer *container)
{
    if (SDL_GetAtomicInt(&container->activeBuffer->referenceCount) == 0) {
        // The active buffer isn't being used by any command buffers, no need to cycle anything.
        goto finish;
    }

    if (container->bufferCount > 1) {
        for (int i = 0; i < container->bufferCount; i++) {
            WebGPUBuffer *current = container->buffers[i];
            SDL_assert_release(current != NULL);

            if (SDL_GetAtomicInt(&current->referenceCount) != 0) {
                continue;
            } else {
                container->activeBuffer = current;
                goto finish;
            }
        }
    }

    WebGPUBuffer *newBuf =
        WEBGPU_INTERNAL_CreateBuffer(renderer, container->size, container->usageFlags, container->bufferType, NULL);

    WEBGPU_INTERNAL_InsertElementIntoArray(container->buffers, container->bufferCapacity, container->bufferCount, WebGPUBuffer *, newBuf);
    container->activeBuffer = newBuf;

finish:
    return;
}

static void WEBGPU_INTERNAL_CycleTextureContainer(WebGPURenderer *renderer, WebGPUTextureContainer *container)
{
    // Only the swapchain texture that was acquired will be presented, so it can't be replaced.
    if (container->isSwapchainTexture || SDL_GetAtomicInt(&container->activeTexture->referenceCount) == 0) {
        goto finish;
    }

    if (container->textureCount > 1) {
        for (int i = 0; i < container->textureCount; i++) {
            WebGPUTexture *current = container->textures[i];
            SDL_assert_release(current != NULL);

            if (SDL_GetAtomicInt(&current->referenceCount) != 0) {
                continue;
            } else {
                container->activeTexture = current;
                goto finish;
            }
        }
    }

    WebGPUTexture *newTex = WEBGPU_INTERNAL_CreateTexture(renderer, &container->header.info);
    WEBGPU_INTERNAL_InsertElementIntoArray(container->textures, container->textureCapacity, container->textureCount, WebGPUTexture *, newTex);
    container->activeTexture = newTex;

finish:
    return;
}
static void WEBGPU_Blit(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBlitInfo *info);
static void WEBGPU_CopyTextureToTexture(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTextureLocation *source, const SDL_GPUTextureLocation *destination, Uint32 w, Uint32 h, Uint32 d, bool cycle);
static void WEBGPU_GenerateMipmaps(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUTexture *_texture)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUTexture *texture = ((WebGPUTextureContainer *)_texture)->activeTexture;

    if (texture->type != SDL_GPU_TEXTURETYPE_2D) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "GenerateMipmaps currently only supports non-array 2D textures!");
        return;
    }

    SDL_GPUTexture *renderTexture = WEBGPU_CreateTexture((SDL_GPURenderer *)cmdBuf->renderer, &(SDL_GPUTextureCreateInfo){
                                                                                                  .format = texture->format,
                                                                                                  .height = wgpuTextureGetHeight(texture->texture),
                                                                                                  .width = wgpuTextureGetWidth(texture->texture),
                                                                                                  .layer_count_or_depth = wgpuTextureGetDepthOrArrayLayers(texture->texture),
                                                                                                  .type = texture->type,
                                                                                                  .num_levels = wgpuTextureGetMipLevelCount(texture->texture),
                                                                                                  .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                                                                              });
    Uint32 width = wgpuTextureGetWidth(texture->texture);
    Uint32 height = wgpuTextureGetHeight(texture->texture);
    for (int i = 0; i < wgpuTextureGetDepthOrArrayLayers(texture->texture); i++) {
        for (int j = 1; j < wgpuTextureGetMipLevelCount(texture->texture); j++) {
            SDL_GPUBlitRegion source = {
                .texture = _texture,
                .layer_or_depth_plane = i,
                .mip_level = j - 1,
                .w = SDL_max(width >> (j - 1), 1),
                .h = SDL_max(height >> (j - 1), 1),
            };

            SDL_GPUBlitRegion destination = {
                .texture = renderTexture,
                .layer_or_depth_plane = i,
                .mip_level = j,
                .w = SDL_max(width >> j, 1),
                .h = SDL_max(height >> j, 1),
            };

            WEBGPU_Blit(commandBuffer, &(SDL_GPUBlitInfo){
                                           .filter = SDL_GPU_FILTER_LINEAR,
                                           .load_op = SDL_GPU_LOADOP_DONT_CARE,
                                           .source = source,
                                           .destination = destination,
                                       });

            WEBGPU_BeginCopyPass(commandBuffer, &(SDL_GPUCopyPassInfo){ .timestamp_info = NULL, .props = 0 });
            WEBGPU_CopyTextureToTexture(
                commandBuffer,
                &(SDL_GPUTextureLocation){
                    .texture = renderTexture,
                    .layer = i,
                    .mip_level = j,
                },
                &(SDL_GPUTextureLocation){
                    .texture = _texture,
                    .layer = i,
                    .mip_level = j,
                },
                SDL_max(width >> j, 1), SDL_max(height >> j, 1), 1, false);
            WEBGPU_EndCopyPass(commandBuffer);
        }
    }

    WEBGPU_INTERNAL_QueueTextureContainerForRelease(cmdBuf->renderer, (WebGPUTextureContainer *)renderTexture);
}

static SDL_GPUBuffer *WEBGPU_CreateBuffer(
    SDL_GPURenderer *driverData,
    SDL_GPUBufferUsageFlags usageFlags,
    Uint32 size,
    const char *debugName,
    SDL_PropertiesID props)
{
    (void)props;
    // #15981
    if ((usageFlags & SDL_GPU_BUFFERUSAGE_VERTEX) && (usageFlags & SDL_GPU_BUFFERUSAGE_INDEX) && ((WebGPURenderer *)driverData)->debugMode) {
        SDL_assert_release(!"Buffer cannot be created with both VERTEX and INDEX flags!");
        return NULL;
    }

    return (SDL_GPUBuffer *)WEBGPU_INTERNAL_CreateBufferContainer(
        (WebGPURenderer *)driverData,
        size,
        usageFlags,
        WEBGPU_BUFFER_TYPE_GPU,
        false,
        debugName);
}

static SDL_GPUTransferBuffer *WEBGPU_CreateTransferBuffer(SDL_GPURenderer *device, SDL_GPUTransferBufferUsage usage, Uint32 size, const char *debugName)
{
    return (SDL_GPUTransferBuffer *)WEBGPU_INTERNAL_CreateBufferContainer(
        (WebGPURenderer *)device,
        size,
        usage,
        usage == SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD ? WEBGPU_BUFFER_TYPE_TRANSFER_UPLOAD : WEBGPU_BUFFER_TYPE_TRANSFER_DOWNLOAD,
        false,
        debugName);
}

static void WEBGPU_ReleaseBuffer(SDL_GPURenderer *device, SDL_GPUBuffer *buffer)
{
    if (device != NULL && buffer != NULL) {
        WEBGPU_INTERNAL_QueueBufferContainerForRelease((WebGPURenderer *)device, (WebGPUBufferContainer *)buffer);
    }
}

static void WEBGPU_ReleaseTransferBuffer(SDL_GPURenderer *device, SDL_GPUTransferBuffer *buffer)
{
    if (device != NULL && buffer != NULL) {
        WEBGPU_INTERNAL_QueueBufferContainerForRelease((WebGPURenderer *)device, (WebGPUBufferContainer *)buffer);
    }
}

static void WEBGPU_INTERNAL_MapBufferCallback(WGPUMapAsyncStatus status, WGPUStringView message, void *unused0, void *unused1)
{
    // If the callback's NULL it'll segfault since the PC jumps to 0x0 so we need to have something here.
}

static bool WEBGPU_INTERNAL_MapBuffer(WebGPURenderer *renderer, WebGPUBufferContainer *buffer)
{
    WGPUMapMode mapMode = WGPUMapMode_None;

    if (buffer->activeBuffer->type == WEBGPU_BUFFER_TYPE_TRANSFER_DOWNLOAD) {
        mapMode = WGPUMapMode_Read;
    } else if (buffer->activeBuffer->type == WEBGPU_BUFFER_TYPE_TRANSFER_UPLOAD) {
        mapMode = WGPUMapMode_Write;
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Attempting to map non-transfer buffer!");
        return false;
    }

    WebGPUFence *bufferMapFence =
        WEBGPU_INTERNAL_CreateFenceFromFuture(wgpuBufferMapAsync(buffer->activeBuffer->buffer,
                                                                 mapMode, 0,
                                                                 buffer->activeBuffer->size,
                                                                 (WGPUBufferMapCallbackInfo){
                                                                     .callback = WEBGPU_INTERNAL_MapBufferCallback,
                                                                     .mode = WGPUCallbackMode_WaitAnyOnly,
                                                                     .nextInChain = NULL,
                                                                     .userdata1 = NULL,
                                                                     .userdata2 = NULL,
                                                                 }));

    WEBGPU_INTERNAL_WaitForFences(renderer, true, &bufferMapFence, 1);

    SDL_free(bufferMapFence);
    return true;
}

static void *WEBGPU_INTERNAL_MapBufferRange(WebGPURenderer *renderer, WebGPUBufferContainer *buffer, size_t offset, size_t size)
{
    // If "size" is -1, then bind the entire buffer.
    size_t bindSize = (size == -1) ? buffer->activeBuffer->size : size;

    if (!WEBGPU_INTERNAL_MapBuffer(renderer, buffer)) {
        SDL_SetError("Failed to map buffer!");
        return NULL;
    }

    if (buffer->activeBuffer->type == WEBGPU_BUFFER_TYPE_TRANSFER_DOWNLOAD) {
        return (void *)wgpuBufferGetConstMappedRange(buffer->activeBuffer->buffer, offset, bindSize);
    } else {
        return wgpuBufferGetMappedRange(buffer->activeBuffer->buffer, offset, bindSize);
    }
}

static void *WEBGPU_MapTransferBuffer(SDL_GPURenderer *device, SDL_GPUTransferBuffer *transferBuffer, bool cycle)
{
    if (cycle) {
        WEBGPU_INTERNAL_CycleBufferContainer((WebGPURenderer *)device, (WebGPUBufferContainer *)transferBuffer);
    }

    if (((WebGPUBufferContainer *)transferBuffer)->shouldPseudomap) {
        // Time to do our magic tricks.
        if (((WebGPUBufferContainer *)transferBuffer)->pseudoMappedRange == NULL) {
            // The size of an upload is rounded up to a multiple of 4, so up to 3 more bytes can be read.
            ((WebGPUBufferContainer *)transferBuffer)->pseudoMappedRange = SDL_calloc((size_t)((WebGPUBufferContainer *)transferBuffer)->size + 3, 1);
        }

        // Mapped on CPU.
        ((WebGPUBufferContainer *)transferBuffer)->mapState = MAP_STATE_MAPPED_CPU;

        return ((WebGPUBufferContainer *)transferBuffer)->pseudoMappedRange;
    } else {
        // Mapped on GPU.
        ((WebGPUBufferContainer *)transferBuffer)->mapState = MAP_STATE_MAPPED_GPU;

        return WEBGPU_INTERNAL_MapBufferRange((WebGPURenderer *)device, (WebGPUBufferContainer *)transferBuffer, 0, -1);
    }
}

static void WEBGPU_UnmapTransferBuffer(SDL_GPURenderer *device, SDL_GPUTransferBuffer *transferBuffer)
{
    if (((WebGPUBufferContainer *)transferBuffer)->mapState == MAP_STATE_MAPPED_GPU) {
        wgpuBufferUnmap(((WebGPUBufferContainer *)transferBuffer)->activeBuffer->buffer);
    }

    ((WebGPUBufferContainer *)transferBuffer)->mapState = MAP_STATE_UNMAPPED;
}

// The offsets have to be multiples of 4, but the size can be anything.
static void WEBGPU_INTERNAL_CopyBufferToBuffer(WebGPUCommandBuffer *cmdBuf, WebGPUBufferContainer *sourceBuf,
                                               Uint64 sourceBufOffset, WebGPUBufferContainer *destBuf,
                                               Uint64 destBufOffset, Uint32 size)
{
    Uint32 alignedSize = size / 4 * 4;

    if (alignedSize > 0) {
        wgpuCommandEncoderCopyBufferToBuffer(cmdBuf->encoder, sourceBuf->activeBuffer->buffer, sourceBufOffset, destBuf->activeBuffer->buffer, destBufOffset, alignedSize);
    }

    if (size > alignedSize) {
        // Only multiples of 4 bytes can be copied between buffers, and rounding up would overwrite what is behind the data.
        // Texels can be smaller than that, so the last bytes are copied to a texture and from there to the other buffer.
        WGPUTexelCopyTextureInfo textureInfo = {
            .aspect = WGPUTextureAspect_All,
            .texture = cmdBuf->renderer->byteTexture,
        };
        WGPUTexelCopyBufferInfo bufferInfo = {
            .buffer = sourceBuf->activeBuffer->buffer,
            .layout = (WGPUTexelCopyBufferLayout){
                .offset = sourceBufOffset + alignedSize,
                .bytesPerRow = WGPU_COPY_STRIDE_UNDEFINED,
                .rowsPerImage = WGPU_COPY_STRIDE_UNDEFINED,
            },
        };
        WGPUExtent3D extent = { size - alignedSize, 1, 1 };

        wgpuCommandEncoderCopyBufferToTexture(cmdBuf->encoder, &bufferInfo, &textureInfo, &extent);
        bufferInfo.buffer = destBuf->activeBuffer->buffer;
        bufferInfo.layout.offset = destBufOffset + alignedSize;
        wgpuCommandEncoderCopyTextureToBuffer(cmdBuf->encoder, &textureInfo, &bufferInfo, &extent);
    }
}

static void WEBGPU_CopyBufferToBuffer(SDL_GPUCommandBuffer *copyPass, const SDL_GPUBufferLocation *source, const SDL_GPUBufferLocation *destination, Uint32 size, bool cycle)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)copyPass;
    WebGPURenderer *renderer = cmdBuf->renderer;

    if (source->offset % 4 != 0 || destination->offset % 4 != 0) {
        SET_STRING_ERROR_AND_RETURN(UNALIGNED_COPY_ERROR, );
    }

    if (cycle) {
        WEBGPU_INTERNAL_CycleBufferContainer(((WebGPUCommandBuffer *)copyPass)->renderer, (WebGPUBufferContainer *)destination->buffer);
    }

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)source->buffer)->activeBuffer);
    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)destination->buffer)->activeBuffer);

    WEBGPU_INTERNAL_CopyBufferToBuffer(cmdBuf, (WebGPUBufferContainer *)source->buffer, source->offset, (WebGPUBufferContainer *)destination->buffer, destination->offset, size);
}

static void WEBGPU_CopyTextureToTexture(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTextureLocation *source, const SDL_GPUTextureLocation *destination, Uint32 w, Uint32 h, Uint32 d, bool cycle)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)copyPass;
    WGPUTexelCopyTextureInfo sourceInfo, destInfo;

    if (cycle) {
        WEBGPU_INTERNAL_CycleTextureContainer(cmdBuf->renderer, (WebGPUTextureContainer *)destination->texture);
    }

    // ASTC support. We only care about the destination texture being aligned though.
    Uint32 blockWidthDest = Texture_GetBlockWidth(((WebGPUTextureContainer *)destination->texture)->activeTexture->format);
    Uint32 blockHeightDest = Texture_GetBlockHeight(((WebGPUTextureContainer *)destination->texture)->activeTexture->format);

    sourceInfo.texture = ((WebGPUTextureContainer *)source->texture)->activeTexture->texture;
    sourceInfo.aspect = ((WebGPUTextureContainer *)source->texture)->activeTexture->aspect;
    sourceInfo.origin = (WGPUOrigin3D){ .x = source->x, .y = source->y, .z = source->z + source->layer };
    sourceInfo.mipLevel = source->mip_level;

    destInfo.texture = ((WebGPUTextureContainer *)destination->texture)->activeTexture->texture;
    destInfo.aspect = ((WebGPUTextureContainer *)destination->texture)->activeTexture->aspect;
    destInfo.origin = (WGPUOrigin3D){ .x = destination->x, .y = destination->y, .z = destination->z + destination->layer };
    destInfo.mipLevel = destination->mip_level;

    WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)source->texture)->activeTexture);
    WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)destination->texture)->activeTexture);

    wgpuCommandEncoderCopyTextureToTexture(cmdBuf->encoder, &sourceInfo, &destInfo, &(WGPUExtent3D){ ALIGN_VALUE(w, blockWidthDest), ALIGN_VALUE(h, blockHeightDest), d });
}

// Bring a part of a pseudo-mapped transfer buffer to the GPU, for the commands that are recorded next.
// Queue writes happen before everything in this command buffer, so only the transfer buffer itself may be written this way.
static void WEBGPU_INTERNAL_WriteTransferBuffer(WebGPUCommandBuffer *cmdBuf, WebGPUBufferContainer *transferBuffer, Uint64 offset, Uint64 size)
{
    if (!transferBuffer->shouldPseudomap || transferBuffer->pseudoMappedRange == NULL) {
        return;
    }

    Uint64 start = offset / 4 * 4;
    Uint64 end = SDL_min(ALIGN_VALUE((offset + size), 4), transferBuffer->size);

    // FIXME: This function is not thread-safe!
    if (start < end) {
        wgpuQueueWriteBuffer(cmdBuf->queue, transferBuffer->activeBuffer->buffer, start,
                             (Uint8 *)transferBuffer->pseudoMappedRange + start, (size_t)(end - start));
    }
}

static void WEBGPU_UploadToBuffer(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTransferBufferLocation *source, const SDL_GPUBufferRegion *destination, bool cycle)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)copyPass;
    WebGPURenderer *renderer = cmdBuf->renderer;
    WebGPUBufferContainer *transferBuffer = (WebGPUBufferContainer *)source->transfer_buffer;

    // The offset in the transfer buffer doesn't matter if its data is still in SDL's memory, see below.
    if (destination->offset % 4 != 0 || (source->offset % 4 != 0 && transferBuffer->pseudoMappedRange == NULL)) {
        SET_STRING_ERROR_AND_RETURN(UNALIGNED_COPY_ERROR, );
    }

    if (cycle) {
        WEBGPU_INTERNAL_CycleBufferContainer(((WebGPUCommandBuffer *)copyPass)->renderer, (WebGPUBufferContainer *)destination->buffer);
    }

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, transferBuffer->activeBuffer);
    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)destination->buffer)->activeBuffer);

    if (source->offset % 4 != 0 && transferBuffer->pseudoMappedRange != NULL) {
        // A buffer can only be copied from a multiple of 4, so let the data start at the beginning of another buffer.
        WebGPUBufferContainer *interimBuffer = WEBGPU_INTERNAL_CreateBufferContainer(cmdBuf->renderer, destination->size, 0, WEBGPU_BUFFER_TYPE_TRANSFER_GPUONLY,
                                                                                     false, "SDLGPU Unaligned Upload Buffer");

        wgpuQueueWriteBuffer(cmdBuf->queue, interimBuffer->activeBuffer->buffer, 0,
                             (Uint8 *)transferBuffer->pseudoMappedRange + source->offset, ALIGN_VALUE(destination->size, 4));
        WEBGPU_INTERNAL_CopyBufferToBuffer(cmdBuf, interimBuffer, 0,
                                           (WebGPUBufferContainer *)destination->buffer, destination->offset, destination->size);

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, interimBuffer->activeBuffer);
        WEBGPU_INTERNAL_QueueBufferContainerForRelease(cmdBuf->renderer, interimBuffer);
    } else {
        WEBGPU_INTERNAL_WriteTransferBuffer(cmdBuf, transferBuffer, source->offset, destination->size);
        WEBGPU_INTERNAL_CopyBufferToBuffer(cmdBuf, transferBuffer, source->offset,
                                           (WebGPUBufferContainer *)destination->buffer, destination->offset, destination->size);
    }
}

static void WEBGPU_INTERNAL_RecordTexelCopy(WGPUCommandEncoder encoder, const WGPUTexelCopyBufferInfo *buffer, const WGPUTexelCopyTextureInfo *texture, const WGPUExtent3D *extent, bool toTexture)
{
    if (toTexture) {
        wgpuCommandEncoderCopyBufferToTexture(encoder, buffer, texture, extent);
    } else {
        wgpuCommandEncoderCopyTextureToBuffer(encoder, texture, buffer, extent);
    }
}

static void WEBGPU_INTERNAL_CopyTexels(WebGPUCommandBuffer *cmdBuf, const SDL_GPUTextureCopyInfo *image, const SDL_GPUTextureRegion *region, bool toTexture)
{
    WebGPUBufferContainer *container = (WebGPUBufferContainer *)image->buffer;
    WebGPUBuffer *buffer = container->activeBuffer;
    WebGPUTexture *texture = ((WebGPUTextureContainer *)region->texture)->activeTexture;

    // Compressed formats are stored as rows of blocks.
    Uint32 blockWidth = Texture_GetBlockWidth(texture->format);
    Uint32 blockHeight = Texture_GetBlockHeight(texture->format);
    Uint32 rowSize = BytesPerRow(region->w, texture->format);
    Uint32 rowCount = (region->h + blockHeight - 1) / blockHeight;
    Uint32 rowPitch = image->pixels_per_row ? BytesPerRow(image->pixels_per_row, texture->format) : rowSize;
    Uint32 rowsPerLayer = image->rows_per_layer ? (image->rows_per_layer + blockHeight - 1) / blockHeight : rowCount;
    Uint64 layerPitch = (Uint64)rowPitch * rowsPerLayer;
    bool singleRow = rowCount <= 1 && region->d <= 1;

    WGPUTexelCopyTextureInfo textureInfo = {
        .aspect = WGPUTextureAspect_All,
        .texture = texture->texture,
        .mipLevel = region->mip_level,
        .origin = (WGPUOrigin3D){ region->x, region->y, region->z + region->layer },
    };
    WGPUTexelCopyBufferInfo bufferInfo = {
        .buffer = buffer->buffer,
        .layout = (WGPUTexelCopyBufferLayout){
            .offset = image->offset,
            .bytesPerRow = singleRow ? WGPU_COPY_STRIDE_UNDEFINED : rowPitch,
            .rowsPerImage = region->d <= 1 ? WGPU_COPY_STRIDE_UNDEFINED : rowsPerLayer,
        },
    };
    WGPUExtent3D extent = { ALIGN_VALUE(region->w, blockWidth), rowCount * blockHeight, region->d };

    if (toTexture) {
        WEBGPU_INTERNAL_WriteTransferBuffer(cmdBuf, container, image->offset, layerPitch * (region->d - 1) + (Uint64)rowPitch * (rowCount - 1) + rowSize);
    }

    if (singleRow || rowPitch % 256 == 0) {
        WEBGPU_INTERNAL_RecordTexelCopy(cmdBuf->encoder, &bufferInfo, &textureInfo, &extent, toTexture);
    } else if (!IsDepthFormat(texture->format)) {
        // WebGPU inherits D3D12's requirement that the distance between rows is a multiple of 256 bytes.
        // There's no such distance if each row is a copy of its own.
        bufferInfo.layout.bytesPerRow = WGPU_COPY_STRIDE_UNDEFINED;
        bufferInfo.layout.rowsPerImage = WGPU_COPY_STRIDE_UNDEFINED;
        extent.height = blockHeight;
        extent.depthOrArrayLayers = 1;

        for (Uint32 z = 0; z < region->d; z++) {
            for (Uint32 row = 0; row < rowCount; row++) {
                bufferInfo.layout.offset = image->offset + z * layerPitch + (Uint64)row * rowPitch;
                textureInfo.origin.y = region->y + row * blockHeight;
                textureInfo.origin.z = region->z + region->layer + z;
                WEBGPU_INTERNAL_RecordTexelCopy(cmdBuf->encoder, &bufferInfo, &textureInfo, &extent, toTexture);
            }
        }
    } else if (image->offset % 4 == 0 && rowPitch % 4 == 0) {
        // A depth texture can only be copied as a whole, so its rows have to be moved in a buffer.
        Uint32 paddedPitch = ALIGN_VALUE(rowSize, 256);
        WebGPUBufferContainer *interimBuffer = WEBGPU_INTERNAL_CreateBufferContainer(cmdBuf->renderer, (Uint64)paddedPitch * rowCount * region->d, 0,
                                                                                     WEBGPU_BUFFER_TYPE_TRANSFER_GPUONLY, false, "SDLGPU Automatic Texture Padding Buffer");

        bufferInfo.buffer = interimBuffer->activeBuffer->buffer;
        bufferInfo.layout = (WGPUTexelCopyBufferLayout){ .offset = 0, .bytesPerRow = paddedPitch, .rowsPerImage = rowCount };

        if (!toTexture) {
            WEBGPU_INTERNAL_RecordTexelCopy(cmdBuf->encoder, &bufferInfo, &textureInfo, &extent, toTexture);
        }

        for (Uint32 z = 0; z < region->d; z++) {
            for (Uint32 row = 0; row < rowCount; row++) {
                Uint64 offset = image->offset + z * layerPitch + (Uint64)row * rowPitch;
                Uint64 paddedOffset = ((Uint64)z * rowCount + row) * paddedPitch;

                if (toTexture) {
                    wgpuCommandEncoderCopyBufferToBuffer(cmdBuf->encoder, buffer->buffer, offset, bufferInfo.buffer, paddedOffset, ALIGN_VALUE(rowSize, 4));
                } else {
                    WEBGPU_INTERNAL_CopyBufferToBuffer(cmdBuf, interimBuffer, paddedOffset, container, offset, rowSize);
                }
            }
        }

        if (toTexture) {
            WEBGPU_INTERNAL_RecordTexelCopy(cmdBuf->encoder, &bufferInfo, &textureInfo, &extent, toTexture);
        }

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, interimBuffer->activeBuffer);
        WEBGPU_INTERNAL_QueueBufferContainerForRelease(cmdBuf->renderer, interimBuffer);
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "The offset and the rows of a depth image must be aligned to 4 bytes!");
        return;
    }

    WEBGPU_INTERNAL_TrackTexture(cmdBuf, texture);
    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, buffer);
}

static void WEBGPU_CopyBufferToTexture(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTextureCopyInfo *source, const SDL_GPUTextureRegion *destination, bool cycle)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)copyPass;

    if (cycle) {
        WEBGPU_INTERNAL_CycleTextureContainer(cmdBuf->renderer, (WebGPUTextureContainer *)destination->texture);
    }

    WEBGPU_INTERNAL_CopyTexels(cmdBuf, source, destination, true);
}

static void WEBGPU_CopyTextureToBuffer(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTextureRegion *source, const SDL_GPUTextureCopyInfo *destination, bool cycle)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)copyPass;

    if (cycle) {
        WEBGPU_INTERNAL_CycleBufferContainer(cmdBuf->renderer, (WebGPUBufferContainer *)destination->buffer);
    }

    WEBGPU_INTERNAL_CopyTexels(cmdBuf, destination, source, false);
}

static void WEBGPU_UploadToTexture(SDL_GPUCommandBuffer *copyPass, const SDL_GPUTextureTransferInfo *source, const SDL_GPUTextureRegion *destination, bool cycle)
{
    // Since a transfer buffer in the WebGPU backend is actually just a normal buffer in a trenchcoat we can just use CopyBufferToTexture.
    WEBGPU_CopyBufferToTexture(copyPass,
                               &(SDL_GPUTextureCopyInfo){
                                   .buffer = (SDL_GPUBuffer *)source->transfer_buffer,
                                   .pixels_per_row = source->pixels_per_row,
                                   .rows_per_layer = source->rows_per_layer,
                                   .offset = source->offset,
                               },
                               destination, cycle);
}

static void WEBGPU_PushDebugGroup(SDL_GPUCommandBuffer *commandBuffer, const char *name)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    if (cmdBuf->renderPassEncoder != NULL) {
        wgpuRenderPassEncoderPushDebugGroup(cmdBuf->renderPassEncoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(name));
    } else if (cmdBuf->computePassEncoder != NULL) {
        wgpuComputePassEncoderPushDebugGroup(cmdBuf->computePassEncoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(name));
    } else {
        // segfaults are lies made up by the woke left to distract you from the fact
        // that memory access restrictions don't apply to the pure of heart
        wgpuCommandEncoderPushDebugGroup(cmdBuf->encoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(name));
    }
}

static void WEBGPU_PopDebugGroup(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    if (cmdBuf->renderPassEncoder != NULL) {
        wgpuRenderPassEncoderPopDebugGroup(cmdBuf->renderPassEncoder);
    } else if (cmdBuf->computePassEncoder != NULL) {
        wgpuComputePassEncoderPopDebugGroup(cmdBuf->computePassEncoder);
    } else {
        wgpuCommandEncoderPopDebugGroup(cmdBuf->encoder);
    }
}

static void WEBGPU_InsertDebugLabel(SDL_GPUCommandBuffer *commandBuffer, const char *text)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    // Each type of encoder has its own debug group functions for some reason
    if (cmdBuf->renderPassEncoder != NULL) {
        wgpuRenderPassEncoderInsertDebugMarker(cmdBuf->renderPassEncoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(text));
    } else if (cmdBuf->computePassEncoder != NULL) {
        wgpuComputePassEncoderInsertDebugMarker(cmdBuf->computePassEncoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(text));
    } else {
        wgpuCommandEncoderInsertDebugMarker(cmdBuf->encoder, WEBGPU_INTERNAL_CharPtrToWebGPUStringView(text));
    }
}

static void WEBGPU_SetViewport(SDL_GPUCommandBuffer *renderPass, const SDL_GPUViewport *viewport)
{
    wgpuRenderPassEncoderSetViewport(((WebGPUCommandBuffer *)renderPass)->renderPassEncoder, viewport->x, viewport->y, viewport->w, viewport->h, viewport->min_depth, viewport->max_depth);
}

// Create a bind group for the uniform buffers of a stage. The array has the buffers of all stages.
static WGPUBindGroup WEBGPU_INTERNAL_CreateUniformBindGroup(WebGPURenderer *renderer, Uint32 stage, WebGPUBuffer *const *buffers)
{
    WGPUBindGroupEntry entries[MAX_UNIFORM_BUFFERS_PER_STAGE];
    WGPUBindGroupDescriptor desc = { 0 };

    for (int i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; i++) {
        entries[i] = (WGPUBindGroupEntry){
            .buffer = buffers[i + (stage * MAX_UNIFORM_BUFFERS_PER_STAGE)]->buffer,
            .size = UNIFORM_BUFFER_SIZE,
            .nextInChain = NULL,
            .binding = i,
            .offset = 0,
        };
    }

    desc.layout = renderer->uniformBufferBindGroupLayouts[stage];
    desc.entries = entries;
    desc.entryCount = MAX_UNIFORM_BUFFERS_PER_STAGE;

    return wgpuDeviceCreateBindGroup(renderer->device, &desc);
}

// Continue with another uniform buffer, because the current one is full.
// All command buffers can use the same ones, since their data is only written right before they are submitted.
static void WEBGPU_INTERNAL_UseNextUniformBuffer(WebGPUCommandBuffer *cmdBuf, Uint32 bufferSlot)
{
    WebGPURenderer *renderer = cmdBuf->renderer;
    WebGPUBufferContainer *container = renderer->uniformBuffers[bufferSlot];
    Uint32 stage = bufferSlot / MAX_UNIFORM_BUFFERS_PER_STAGE;
    Uint32 index = ++cmdBuf->uniformBufferIndices[bufferSlot];

    SDL_LockMutex(renderer->submittingCommandBufferLock);
    if (index == container->bufferCount) {
        WebGPUBuffer *newBuf = WEBGPU_INTERNAL_CreateBuffer(renderer, container->size, container->usageFlags, container->bufferType, NULL);

        WEBGPU_INTERNAL_InsertElementIntoArray(container->buffers, container->bufferCapacity, container->bufferCount, WebGPUBuffer *, newBuf);
    }
    cmdBuf->uniformBuffers[bufferSlot] = container->buffers[index];
    SDL_UnlockMutex(renderer->submittingCommandBufferLock);

    if (cmdBuf->uniformBindGroups[stage] != NULL) {
        wgpuBindGroupRelease(cmdBuf->uniformBindGroups[stage]);
    }
    cmdBuf->uniformBindGroups[stage] = WEBGPU_INTERNAL_CreateUniformBindGroup(renderer, stage, cmdBuf->uniformBuffers);
}

// bufferSlot is the index in the renderer's uniform buffers, and the offsets are the ones of this slot.
static void WEBGPU_INTERNAL_PushUniformData(WebGPUCommandBuffer *cmdBuf, Uint32 bufferSlot, Uint32 *readOffset, Uint32 *writeOffset, const void *data, Uint32 length)
{
    WebGPURenderer *renderer = cmdBuf->renderer;

    if (length > UNIFORM_BUFFER_SIZE) {
        SET_STRING_ERROR_AND_RETURN("Uniform data is too large!", );
    }

    // Get all of the memory first, so that the slot keeps its old data on failure.
    if (cmdBuf->numQueuedUniformUploads == cmdBuf->queuedUniformUploadCapacity) {
        Uint32 capacity = SDL_max(cmdBuf->queuedUniformUploadCapacity * 2, 1);
        WebGPUQueuedUniformDataUpload *uploads = SDL_realloc(cmdBuf->queuedUniformUploads, capacity * sizeof(*uploads));
        if (!uploads) {
            return;
        }
        cmdBuf->queuedUniformUploads = uploads;
        cmdBuf->queuedUniformUploadCapacity = capacity;
    }
    void *uploadData = SDL_calloc(1, ALIGN_VALUE(length, 4));
    if (!uploadData) {
        return;
    }
    SDL_memcpy(uploadData, data, length);

    // A shader can access this much behind the offset, even if there's less data.
    if (*writeOffset + UNIFORM_BUFFER_SIZE > DEFAULT_UNIFORM_BUFFER_SIZE) {
        WEBGPU_INTERNAL_UseNextUniformBuffer(cmdBuf, bufferSlot);
        *writeOffset = 0;
    }

    WebGPUQueuedUniformDataUpload upload = {
        .data = uploadData,
        .buffer = cmdBuf->uniformBuffers[bufferSlot],
        .offset = *writeOffset,
        .length = ALIGN_VALUE(length, 4), // Only multiples of 4 bytes can be written.
    };
    cmdBuf->queuedUniformUploads[cmdBuf->numQueuedUniformUploads++] = upload;

    *readOffset = *writeOffset;
    *writeOffset += ALIGN_VALUE(length, 256);
}

static void WEBGPU_PushVertexUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WEBGPU_INTERNAL_PushUniformData(cmdBuf, slotIndex,
                                    &cmdBuf->vertexStageBinds.currentUniformReadOffsets[slotIndex],
                                    &cmdBuf->vertexStageBinds.currentUniformWriteOffsets[slotIndex], data, length);
    cmdBuf->vertexStageBinds.uniformBindGroupOutdated = true;
}

static void WEBGPU_PushFragmentUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WEBGPU_INTERNAL_PushUniformData(cmdBuf, MAX_UNIFORM_BUFFERS_PER_STAGE + slotIndex,
                                    &cmdBuf->fragmentStageBinds.currentUniformReadOffsets[slotIndex],
                                    &cmdBuf->fragmentStageBinds.currentUniformWriteOffsets[slotIndex], data, length);
    cmdBuf->fragmentStageBinds.uniformBindGroupOutdated = true;
}

static void WEBGPU_PushComputeUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WEBGPU_INTERNAL_PushUniformData(cmdBuf, (MAX_UNIFORM_BUFFERS_PER_STAGE * 2) + slotIndex,
                                    &cmdBuf->computeStageBinds.currentUniformReadOffsets[slotIndex],
                                    &cmdBuf->computeStageBinds.currentUniformWriteOffsets[slotIndex], data, length);
    cmdBuf->computeStageBinds.uniformBindGroupOutdated = true;
}

static void WEBGPU_SetBlendConstants(SDL_GPUCommandBuffer *commandBuffer, SDL_FColor blendConstants)
{
    wgpuRenderPassEncoderSetBlendConstant(((WebGPUCommandBuffer *)commandBuffer)->renderPassEncoder, &(WGPUColor){ blendConstants.r, blendConstants.g, blendConstants.b, blendConstants.a });
}

static void WEBGPU_SetScissor(SDL_GPUCommandBuffer *commandBuffer, const SDL_Rect *scissor)
{
    if ((scissor->w <= ((WebGPUCommandBuffer *)commandBuffer)->smallestColorTargetW) &&
        (scissor->h <= ((WebGPUCommandBuffer *)commandBuffer)->smallestColorTargetH)) {
        wgpuRenderPassEncoderSetScissorRect(((WebGPUCommandBuffer *)commandBuffer)->renderPassEncoder, scissor->x, scissor->y, scissor->w, scissor->h);
    } else if (((WebGPUCommandBuffer *)commandBuffer)->renderer->debugMode) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Attempting to use a scissor of size (%u, %u) with a "
                                           "smaller render target of size (%u, %u)! This is disallowed by the WebGPU spec.",
                     scissor->w, scissor->h, ((WebGPUCommandBuffer *)commandBuffer)->smallestColorTargetW, ((WebGPUCommandBuffer *)commandBuffer)->smallestColorTargetH);
    }
}

static bool WEBGPU_WaitAndAcquireSwapchainTextureTimeout(SDL_GPUCommandBuffer *command_buffer, SDL_Window *window, SDL_GPUTexture **swapchain_texture, Uint32 *swapchain_texture_width, Uint32 *swapchain_texture_height, Sint32 timeoutMS)
{
    const Uint64 deadlineNS = (timeoutMS > 0) ? (SDL_GetTicksNS() + SDL_MS_TO_NS((Uint64)timeoutMS)) : 0;
    bool result = WEBGPU_AcquireSwapchainTexture(command_buffer, window, swapchain_texture, swapchain_texture_width, swapchain_texture_height);

    if (timeoutMS == 0) {
        return result;
    }

    while (result && *swapchain_texture == NULL) {
        if (timeoutMS > 0 && SDL_GetTicksNS() >= deadlineNS) {
            break;
        }

        WEBGPU_INTERNAL_Spin();

        result = WEBGPU_AcquireSwapchainTexture(command_buffer, window, swapchain_texture, swapchain_texture_width, swapchain_texture_height);
    }

    return result;
}

static bool WEBGPU_WaitAndAcquireSwapchainTexture(SDL_GPUCommandBuffer *command_buffer, SDL_Window *window, SDL_GPUTexture **swapchain_texture, Uint32 *swapchain_texture_width, Uint32 *swapchain_texture_height)
{
    return WEBGPU_WaitAndAcquireSwapchainTextureTimeout(command_buffer, window, swapchain_texture, swapchain_texture_width, swapchain_texture_height, -1);
}

static void WEBGPU_ReleaseTexture(SDL_GPURenderer *renderer, SDL_GPUTexture *texture)
{
    WEBGPU_INTERNAL_QueueTextureContainerForRelease((WebGPURenderer *)renderer, (WebGPUTextureContainer *)texture);
}

// Will bind a deferred graphics pipeline if it hasn't already been bound, or if its bindings
// changed, because it can need another layout for them.
static void WEBGPU_INTERNAL_EnsureGraphicsPipelineIsBound(WebGPUCommandBuffer *cmdBuf)
{
    if ((cmdBuf->hasBoundGraphicsPipeline == false ||
         cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated ||
         cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated) &&
        cmdBuf->boundGraphicsPipeline) {
        WEBGPU_INTERNAL_GenerateBindGroupLayoutsForCurrentGraphicsBinds(cmdBuf);
        WEBGPU_INTERNAL_EnsureGraphicsPipelineExists(cmdBuf->renderer, cmdBuf->boundGraphicsPipeline);

        wgpuRenderPassEncoderSetPipeline(cmdBuf->renderPassEncoder, cmdBuf->boundGraphicsPipeline->pipeline);

        cmdBuf->hasBoundGraphicsPipeline = true;
    }
}

// Will bind a deferred compute pipeline if it hasn't already been bound, or if its bindings
// changed, because it can need another layout for them.
static void WEBGPU_INTERNAL_EnsureComputePipelineIsBound(WebGPUCommandBuffer *cmdBuf)
{
    if ((cmdBuf->hasBoundComputePipeline == false ||
         cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated ||
         cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated) &&
        cmdBuf->boundComputePipeline) {
        WEBGPU_INTERNAL_GenerateBindGroupLayoutsForCurrentComputeBinds(cmdBuf);
        WEBGPU_INTERNAL_EnsureComputePipelineExists(cmdBuf->renderer, cmdBuf->boundComputePipeline);

        wgpuComputePassEncoderSetPipeline(cmdBuf->computePassEncoder, cmdBuf->boundComputePipeline->pipeline);

        cmdBuf->hasBoundComputePipeline = true;
    }
}

static void WEBGPU_BindGraphicsPipeline(SDL_GPUCommandBuffer *renderPass, SDL_GPUGraphicsPipeline *graphicsPipeline)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    cmdBuf->boundGraphicsPipeline = (WebGPUGraphicsPipeline *)graphicsPipeline;
    cmdBuf->hasBoundGraphicsPipeline = false;

    // Everything stays bound, but another pipeline can use other parts of it.
    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->vertexStageBinds.uniformBindGroupOutdated = true;

    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->fragmentStageBinds.uniformBindGroupOutdated = true;
}

static void WEBGPU_BindComputePipeline(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUComputePipeline *computePipeline)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    cmdBuf->boundComputePipeline = (WebGPUComputePipeline *)computePipeline;
    cmdBuf->hasBoundComputePipeline = false;

    // Everything stays bound, but another pipeline can use other parts of it.
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = true;
    cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated = true;
    cmdBuf->computeStageBinds.uniformBindGroupOutdated = true;
}

static void WEBGPU_BindVertexBuffers(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, const SDL_GPUBufferBinding *binding, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->vertexStageBinds.boundVertexBuffers[i + firstSlot].buffer = ((WebGPUBufferContainer *)binding[i].buffer)->activeBuffer;
        cmdBuf->vertexStageBinds.boundVertexBuffers[i + firstSlot].offset = binding[i].offset;

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)binding[i].buffer)->activeBuffer);
    }

    cmdBuf->vertexStageBinds.shouldBindVertexBuffers = true;
}

static void WEBGPU_BindIndexBuffer(SDL_GPUCommandBuffer *renderPass, const SDL_GPUBufferBinding *binding, SDL_GPUIndexElementSize elementSize)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;
    WGPUIndexFormat indexFormat = SDLToWebGPU_IndexFormat[elementSize];

    if (!cmdBuf->vertexStageBinds.boundIndexBuffer.buffer || cmdBuf->vertexStageBinds.indexFormat != indexFormat) {
        cmdBuf->hasBoundGraphicsPipeline = false; // It can depend on the type of the indices.
    }

    cmdBuf->vertexStageBinds.boundIndexBuffer.buffer = ((WebGPUBufferContainer *)binding->buffer)->activeBuffer;
    cmdBuf->vertexStageBinds.boundIndexBuffer.offset = binding->offset;

    cmdBuf->vertexStageBinds.indexFormat = indexFormat;
    cmdBuf->vertexStageBinds.shouldBindIndexBuffer = true;

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)binding->buffer)->activeBuffer);
}

static void WEBGPU_BindVertexSamplers(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *textureSamplerBindings, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->vertexStageBinds.boundSamplers[i + firstSlot] = (WebGPUSampler *)textureSamplerBindings[i].sampler;
        cmdBuf->vertexStageBinds.boundTextures[i + firstSlot] = ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture->fullTextureView;

        WEBGPU_INTERNAL_TrackSampler(cmdBuf, (WebGPUSampler *)textureSamplerBindings[i].sampler);
        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture);
    }
    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindVertexStorageBuffers(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->vertexStageBinds.boundReadOnlyStorageBuffers[i + firstSlot] = ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer;

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer);
    }
    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindVertexStorageTextures(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->vertexStageBinds.boundReadOnlyStorageTextures[i + firstSlot] = ((WebGPUTextureContainer *)storageTextures[i])->activeTexture->storageTextureView;

        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)storageTextures[i])->activeTexture);
    }
    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindFragmentSamplers(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *textureSamplerBindings, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        // Bounds-checking is for cowards too afraid to accept the inherent randomness of the universe, and the innate beauty that it creates.
        cmdBuf->fragmentStageBinds.boundSamplers[i + firstSlot] = (WebGPUSampler *)textureSamplerBindings[i].sampler;
        cmdBuf->fragmentStageBinds.boundTextures[i + firstSlot] = ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture->fullTextureView;

        WEBGPU_INTERNAL_TrackSampler(cmdBuf, (WebGPUSampler *)textureSamplerBindings[i].sampler);
        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture);
    }
    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindFragmentStorageBuffers(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->fragmentStageBinds.boundReadOnlyStorageBuffers[i + firstSlot] = ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer;

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer);
    }
    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindFragmentStorageTextures(SDL_GPUCommandBuffer *renderPass, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, uint32_t numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)renderPass;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->fragmentStageBinds.boundReadOnlyStorageTextures[i + firstSlot] = ((WebGPUTextureContainer *)storageTextures[i])->activeTexture->storageTextureView;

        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)storageTextures[i])->activeTexture);
    }
    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindComputeSamplers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *textureSamplerBindings, Uint32 numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->computeStageBinds.boundSamplers[i + firstSlot] = (WebGPUSampler *)textureSamplerBindings[i].sampler;
        cmdBuf->computeStageBinds.boundTextures[i + firstSlot] = ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture->fullTextureView;

        WEBGPU_INTERNAL_TrackSampler(cmdBuf, (WebGPUSampler *)textureSamplerBindings[i].sampler);
        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)textureSamplerBindings[i].texture)->activeTexture);
    }
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindComputeStorageBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, Uint32 numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->computeStageBinds.boundReadOnlyStorageBuffers[i + firstSlot] = ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer;

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)storageBuffers[i])->activeBuffer);
    }
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_BindComputeStorageTextures(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, Uint32 numBindings)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    for (int i = 0; i < numBindings; i++) {
        cmdBuf->computeStageBinds.boundReadOnlyStorageTextures[i + firstSlot] = ((WebGPUTextureContainer *)storageTextures[i])->activeTexture->storageTextureView;

        WEBGPU_INTERNAL_TrackTexture(cmdBuf, ((WebGPUTextureContainer *)storageTextures[i])->activeTexture);
    }
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = true;
}

static void WEBGPU_INTERNAL_BindStageReadWriteStorageTextures(WebGPUCommandBuffer *cmdBuf,
                                                              const SDL_GPUStorageTextureReadWriteBinding *bindings, Uint32 numBindings, WGPUShaderStage stage)
{
    WebGPUTextureView *(*views)[MAX_STORAGE_TEXTURES_PER_STAGE] = NULL;

    if (numBindings == 0) {
        return;
    }

    if (stage == WGPUShaderStage_Vertex) {
        views = &cmdBuf->vertexStageBinds.boundReadWriteStorageTextures;
        cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
    } else if (stage == WGPUShaderStage_Fragment) {
        views = &cmdBuf->fragmentStageBinds.boundReadWriteStorageTextures;
        cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
    } else if (stage == WGPUShaderStage_Compute) {
        views = &cmdBuf->computeStageBinds.boundReadWriteStorageTextures;
        cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated = true;
    } else {
        return;
    }

    for (int i = 0; i < numBindings; i++) {
        if (bindings[i].cycle) {
            WEBGPU_INTERNAL_CycleTextureContainer(cmdBuf->renderer, (WebGPUTextureContainer *)bindings[i].texture);
        }

        WebGPUTextureContainer *texture = (WebGPUTextureContainer *)bindings[i].texture;

        (*views)[i] = WEBGPU_INTERNAL_GetTextureView(texture->activeTexture, bindings[i].layer, bindings[i].mip_level);

        WEBGPU_INTERNAL_TrackTexture(cmdBuf, texture->activeTexture);
    }
}

static void WEBGPU_INTERNAL_BindStageReadWriteStorageBuffers(WebGPUCommandBuffer *cmdBuf,
                                                             const SDL_GPUStorageBufferReadWriteBinding *bindings, Uint32 numBindings, WGPUShaderStage stage)
{
    WebGPUBuffer *(*buffers)[MAX_STORAGE_BUFFERS_PER_STAGE] = NULL;

    if (numBindings == 0) {
        return;
    }

    if (stage == WGPUShaderStage_Vertex) {
        buffers = &cmdBuf->vertexStageBinds.boundReadWriteStorageBuffers;
        cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = true;
    } else if (stage == WGPUShaderStage_Fragment) {
        buffers = &cmdBuf->fragmentStageBinds.boundReadWriteStorageBuffers;
        cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = true;
    } else if (stage == WGPUShaderStage_Compute) {
        buffers = &cmdBuf->computeStageBinds.boundReadWriteStorageBuffers;
        cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated = true;
    } else {
        return;
    }
    for (int i = 0; i < numBindings; i++) {
        if (bindings[i].cycle) {
            WEBGPU_INTERNAL_CycleBufferContainer(cmdBuf->renderer, (WebGPUBufferContainer *)bindings[i].buffer);
        }

        (*buffers)[i] = ((WebGPUBufferContainer *)bindings[i].buffer)->activeBuffer;

        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)bindings[i].buffer)->activeBuffer);
    }
}

static void WEBGPU_INTERNAL_BindQueuedGraphicsResources(WebGPUCommandBuffer *cmdBuf)
{
    WGPUBindGroup bindGroups[4] = {
        cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_VERTEXSAMPLERSTORAGE) : NULL,
        cmdBuf->vertexStageBinds.uniformBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_VERTEXUNIFORMS) : NULL,
        cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_FRAGMENTSAMPLERSTORAGE) : NULL,
        cmdBuf->fragmentStageBinds.uniformBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_FRAGMENTUNIFORMS) : NULL,
    };

    for (int i = 0; i < 4; i++) {
        if (bindGroups[i] != NULL) {
            if (i == 1) {
                // vert uniform
                wgpuRenderPassEncoderSetBindGroup(cmdBuf->renderPassEncoder, i, bindGroups[i], 4,
                                                  cmdBuf->vertexStageBinds.currentUniformReadOffsets);
            } else if (i == 3) {
                // frag uniform
                wgpuRenderPassEncoderSetBindGroup(cmdBuf->renderPassEncoder, i, bindGroups[i], 4,
                                                  cmdBuf->fragmentStageBinds.currentUniformReadOffsets);
            } else {
                wgpuRenderPassEncoderSetBindGroup(cmdBuf->renderPassEncoder, i, bindGroups[i], 0, NULL);
            }
        }
    }

    if (cmdBuf->vertexStageBinds.shouldBindVertexBuffers) {
        for (int i = 0; i < MAX_VERTEX_BUFFERS; i++) {
            if (cmdBuf->vertexStageBinds.boundVertexBuffers[i].buffer == NULL) {
                continue;
            }

            wgpuRenderPassEncoderSetVertexBuffer(cmdBuf->renderPassEncoder,
                                                 i, cmdBuf->vertexStageBinds.boundVertexBuffers[i].buffer->buffer,
                                                 cmdBuf->vertexStageBinds.boundVertexBuffers[i].offset, WGPU_WHOLE_SIZE);
        }
    }

    if (cmdBuf->vertexStageBinds.shouldBindIndexBuffer) {
        if (cmdBuf->vertexStageBinds.boundIndexBuffer.buffer) {
            wgpuRenderPassEncoderSetIndexBuffer(cmdBuf->renderPassEncoder,
                                                cmdBuf->vertexStageBinds.boundIndexBuffer.buffer->buffer,
                                                cmdBuf->vertexStageBinds.indexFormat,
                                                cmdBuf->vertexStageBinds.boundIndexBuffer.offset, WGPU_WHOLE_SIZE);
        }
    }

    cmdBuf->vertexStageBinds.shouldBindIndexBuffer = false;
    cmdBuf->vertexStageBinds.shouldBindVertexBuffers = false;
    cmdBuf->vertexStageBinds.uniformBindGroupOutdated = false;
    cmdBuf->fragmentStageBinds.uniformBindGroupOutdated = false;
    cmdBuf->vertexStageBinds.samplerStorageBindGroupOutdated = false;
    cmdBuf->fragmentStageBinds.samplerStorageBindGroupOutdated = false;
}

static void WEBGPU_INTERNAL_BindQueuedComputeResources(WebGPUCommandBuffer *cmdBuf)
{
    WGPUBindGroup bindGroups[3] = {
        cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_COMPUTESAMPLERSTORAGE) : NULL,
        cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_COMPUTEREADWRITESTORAGE) : NULL,
        cmdBuf->computeStageBinds.uniformBindGroupOutdated ? WEBGPU_INTERNAL_GetBindGroup(cmdBuf, WEBGPU_BINDGROUP_COMPUTEUNIFORMS) : NULL,
    };

    for (int i = 0; i < 3; i++) {
        if (bindGroups[i] != NULL) {
            if (i == 2) {
                wgpuComputePassEncoderSetBindGroup(cmdBuf->computePassEncoder, i, bindGroups[i],
                                                   4, cmdBuf->computeStageBinds.currentUniformReadOffsets);
            } else {
                wgpuComputePassEncoderSetBindGroup(cmdBuf->computePassEncoder, i, bindGroups[i], 0, NULL);
            }
        }
    }

    cmdBuf->computeStageBinds.uniformBindGroupOutdated = false;
    cmdBuf->computeStageBinds.samplerStorageBindGroupOutdated = false;
    cmdBuf->computeStageBinds.readWriteStorageBindGroupOutdated = false;
}

// Write the results of the first queries in a query set to their offsets in the buffer.
static void WEBGPU_INTERNAL_ResolveQueries(WebGPUCommandBuffer *cmdBuf, WGPUQuerySet querySet, WebGPUBuffer *buffer, const Uint32 *offsets, Uint32 count)
{
    if (count == 0) {
        return;
    }

    // Results can only be written next to each other, and only to a multiple of 256, so they have to be moved afterwards.
    WebGPUBufferContainer *interimBuffer = WEBGPU_INTERNAL_CreateBufferContainer(cmdBuf->renderer, count * sizeof(Uint64), SDL_GPU_BUFFERUSAGE_QUERY,
                                                                                 WEBGPU_BUFFER_TYPE_GPU, false, "SDLGPU Query Buffer");

    wgpuCommandEncoderResolveQuerySet(cmdBuf->encoder, querySet, 0, count, interimBuffer->activeBuffer->buffer, 0);
    for (Uint32 i = 0; i < count; i++) {
        wgpuCommandEncoderCopyBufferToBuffer(cmdBuf->encoder, interimBuffer->activeBuffer->buffer, i * sizeof(Uint64), buffer->buffer, offsets[i], sizeof(Uint64));
    }

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, interimBuffer->activeBuffer);
    WEBGPU_INTERNAL_QueueBufferContainerForRelease(cmdBuf->renderer, interimBuffer);
}

// Get the texture to render to, and keep others from changing it until the command buffer is done.
static WebGPUTexture *WEBGPU_INTERNAL_PrepareRenderTarget(WebGPUCommandBuffer *cmdBuf, SDL_GPUTexture *texture, bool cycle)
{
    WebGPUTextureContainer *container = (WebGPUTextureContainer *)texture;

    if (cycle) {
        WEBGPU_INTERNAL_CycleTextureContainer(cmdBuf->renderer, container);
    }

    // Swapchain textures are only used by the command buffer that acquired them.
    if (!container->isSwapchainTexture) {
        WEBGPU_INTERNAL_TrackTexture(cmdBuf, container->activeTexture);
    }

    return container->activeTexture;
}

static void WEBGPU_BeginRenderPass(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPURenderPassInfo *renderPassInfo)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WGPURenderPassDescriptor desc = { 0 };

    WGPURenderPassColorAttachment *colorAttachments;
    WGPURenderPassDepthStencilAttachment *depthStencilAttachment = NULL;

    WGPUPassTimestampWrites timestampStuff = { 0 };

    if (renderPassInfo->timestamp_info != NULL) {
        if (!WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_TimestampQuery)) {
            // Timestamps are unsupported. We'll clear the memory just in case.
            WEBGPU_INTERNAL_ClearTimestampOffsets(cmdBuf, renderPassInfo->timestamp_info);
        } else {
            cmdBuf->timestampQueryBuffer = ((WebGPUBufferContainer *)renderPassInfo->timestamp_info->timestamp_buffer)->activeBuffer;
            WEBGPU_INTERNAL_TrackBuffer(cmdBuf, cmdBuf->timestampQueryBuffer);

            timestampStuff.querySet = cmdBuf->renderer->timestampQuerySet;
            timestampStuff.beginningOfPassWriteIndex = 0;
            timestampStuff.endOfPassWriteIndex = 1;

            cmdBuf->timestampQueryOffsets[0] = renderPassInfo->timestamp_info->pass_start_timestamp_offset;
            cmdBuf->timestampQueryOffsets[1] = renderPassInfo->timestamp_info->pass_end_timestamp_offset;
        }
    }

    if (renderPassInfo->occlusion_buffer != NULL) {
        cmdBuf->occlusionQueryBuffer = ((WebGPUBufferContainer *)renderPassInfo->occlusion_buffer)->activeBuffer;
        WEBGPU_INTERNAL_TrackBuffer(cmdBuf, cmdBuf->occlusionQueryBuffer);
    }

    WEBGPU_INTERNAL_ClearRenderPassBindings(cmdBuf);

    if (renderPassInfo->num_readwrite_vertex_storage_texture_bindings != 0) {
        WEBGPU_INTERNAL_BindStageReadWriteStorageTextures(cmdBuf, renderPassInfo->readwrite_vertex_storage_texture_bindings,
                                                          renderPassInfo->num_readwrite_vertex_storage_texture_bindings, WGPUShaderStage_Vertex);
    }

    if (renderPassInfo->num_readwrite_vertex_storage_buffer_bindings != 0) {
        WEBGPU_INTERNAL_BindStageReadWriteStorageBuffers(cmdBuf, renderPassInfo->readwrite_vertex_storage_buffer_bindings,
                                                         renderPassInfo->num_readwrite_vertex_storage_buffer_bindings, WGPUShaderStage_Vertex);
    }

    if (renderPassInfo->num_readwrite_fragment_storage_texture_bindings != 0) {
        WEBGPU_INTERNAL_BindStageReadWriteStorageTextures(cmdBuf, renderPassInfo->readwrite_fragment_storage_texture_bindings,
                                                          renderPassInfo->num_readwrite_fragment_storage_texture_bindings, WGPUShaderStage_Fragment);
    }

    if (renderPassInfo->num_readwrite_fragment_storage_buffer_bindings != 0) {
        WEBGPU_INTERNAL_BindStageReadWriteStorageBuffers(cmdBuf, renderPassInfo->readwrite_fragment_storage_buffer_bindings,
                                                         renderPassInfo->num_readwrite_fragment_storage_buffer_bindings, WGPUShaderStage_Fragment);
    }

    colorAttachments = (WGPURenderPassColorAttachment *)SDL_calloc(renderPassInfo->num_color_targets, sizeof(*colorAttachments));

    // these are by default 0, so SDL_min would always favour
    // them over the texture's dimensions if we didn't do this
    cmdBuf->smallestColorTargetW = SDL_MAX_UINT32;
    cmdBuf->smallestColorTargetH = SDL_MAX_UINT32;

    for (int i = 0; i < renderPassInfo->num_color_targets; i++) {
        WebGPUTexture *texture = WEBGPU_INTERNAL_PrepareRenderTarget(cmdBuf, renderPassInfo->color_target_infos[i].texture,
                                                                     renderPassInfo->color_target_infos[i].cycle && renderPassInfo->color_target_infos[i].load_op != SDL_GPU_LOADOP_LOAD);
        colorAttachments[i].clearValue.a = renderPassInfo->color_target_infos[i].clear_color.a;
        colorAttachments[i].clearValue.r = renderPassInfo->color_target_infos[i].clear_color.r;
        colorAttachments[i].clearValue.g = renderPassInfo->color_target_infos[i].clear_color.g;
        colorAttachments[i].clearValue.b = renderPassInfo->color_target_infos[i].clear_color.b;
        colorAttachments[i].loadOp = SDLToWebGPU_LoadOp[renderPassInfo->color_target_infos[i].load_op];
        colorAttachments[i].storeOp = SDLToWebGPU_StoreOp[renderPassInfo->color_target_infos[i].store_op];
        colorAttachments[i].depthSlice = texture->type == SDL_GPU_TEXTURETYPE_3D ? renderPassInfo->color_target_infos[i].layer_or_depth_plane : WGPU_DEPTH_SLICE_UNDEFINED;

        cmdBuf->smallestColorTargetW = SDL_min(cmdBuf->smallestColorTargetW, wgpuTextureGetWidth(((WebGPUTextureContainer *)renderPassInfo->color_target_infos[i].texture)->activeTexture->texture));
        cmdBuf->smallestColorTargetH = SDL_min(cmdBuf->smallestColorTargetH, wgpuTextureGetHeight(((WebGPUTextureContainer *)renderPassInfo->color_target_infos[i].texture)->activeTexture->texture));

        colorAttachments[i].view = WEBGPU_INTERNAL_GetTextureView(texture,
                                                                  renderPassInfo->color_target_infos[i].layer_or_depth_plane,
                                                                  renderPassInfo->color_target_infos[i].mip_level)
                                       ->view;

        if (renderPassInfo->color_target_infos[i].store_op == SDL_GPU_STOREOP_RESOLVE || renderPassInfo->color_target_infos[i].store_op == SDL_GPU_STOREOP_RESOLVE_AND_STORE) {
            WebGPUTexture *resolveTexture = WEBGPU_INTERNAL_PrepareRenderTarget(cmdBuf, renderPassInfo->color_target_infos[i].resolve_texture,
                                                                                renderPassInfo->color_target_infos[i].cycle_resolve_texture);

            colorAttachments[i].resolveTarget = WEBGPU_INTERNAL_GetTextureView(resolveTexture,
                                                                               renderPassInfo->color_target_infos[i].resolve_layer,
                                                                               renderPassInfo->color_target_infos[i].resolve_mip_level)
                                                    ->view;
        }
    }

    if (renderPassInfo->depth_stencil_target_info != NULL) {
        SDL_GPUTextureFormat textureFormat = ((WebGPUTextureContainer *)renderPassInfo->depth_stencil_target_info->texture)->header.info.format;
        bool load = renderPassInfo->depth_stencil_target_info->load_op == SDL_GPU_LOADOP_LOAD ||
                    (IsStencilFormat(textureFormat) && renderPassInfo->depth_stencil_target_info->stencil_load_op == SDL_GPU_LOADOP_LOAD);
        WebGPUTexture *texture = WEBGPU_INTERNAL_PrepareRenderTarget(cmdBuf, renderPassInfo->depth_stencil_target_info->texture,
                                                                     renderPassInfo->depth_stencil_target_info->cycle && !load);
        depthStencilAttachment = (WGPURenderPassDepthStencilAttachment *)SDL_calloc(1, sizeof(*depthStencilAttachment));

        depthStencilAttachment->depthClearValue = renderPassInfo->depth_stencil_target_info->clear_depth;
        depthStencilAttachment->depthLoadOp = SDLToWebGPU_LoadOp[renderPassInfo->depth_stencil_target_info->load_op];
        depthStencilAttachment->depthStoreOp = SDLToWebGPU_StoreOp[renderPassInfo->depth_stencil_target_info->store_op];
        depthStencilAttachment->stencilClearValue = IsStencilFormat(textureFormat) ? renderPassInfo->depth_stencil_target_info->clear_stencil : 0;
        depthStencilAttachment->stencilLoadOp = IsStencilFormat(textureFormat) ? SDLToWebGPU_LoadOp[renderPassInfo->depth_stencil_target_info->stencil_load_op] : WGPULoadOp_Undefined;
        depthStencilAttachment->stencilStoreOp = IsStencilFormat(textureFormat) ? SDLToWebGPU_StoreOp[renderPassInfo->depth_stencil_target_info->stencil_store_op] : WGPUStoreOp_Undefined;
        depthStencilAttachment->view = WEBGPU_INTERNAL_GetTextureView(texture,
                                                                      renderPassInfo->depth_stencil_target_info->layer,
                                                                      renderPassInfo->depth_stencil_target_info->mip_level)
                                           ->view;
    }

    desc.colorAttachments = colorAttachments;
    desc.colorAttachmentCount = renderPassInfo->num_color_targets;
    desc.depthStencilAttachment = renderPassInfo->depth_stencil_target_info != NULL ? depthStencilAttachment : NULL;
    desc.occlusionQuerySet = renderPassInfo->occlusion_buffer != NULL ? cmdBuf->renderer->occlusionQuerySet : NULL;
    desc.timestampWrites = timestampStuff.querySet != NULL ? &timestampStuff : NULL;
    desc.label = (WGPUStringView){ NULL, 0 };

    cmdBuf->renderPassEncoder = wgpuCommandEncoderBeginRenderPass(cmdBuf->encoder, &desc);
    cmdBuf->boundGraphicsPipeline = NULL;
    cmdBuf->hasBoundGraphicsPipeline = false;

    SDL_free(colorAttachments);
    SDL_free(depthStencilAttachment);
}

static void WEBGPU_EndRenderPass(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    wgpuRenderPassEncoderEnd(cmdBuf->renderPassEncoder);

    if (cmdBuf->timestampQueryBuffer != NULL) {
        WEBGPU_INTERNAL_ResolveQueries(cmdBuf, cmdBuf->renderer->timestampQuerySet, cmdBuf->timestampQueryBuffer, cmdBuf->timestampQueryOffsets, 2);

        cmdBuf->timestampQueryBuffer = NULL;
    }

    // resolve occlusion queries god i hate webgpu
    if (cmdBuf->occlusionQueryBuffer != NULL) {
        WEBGPU_INTERNAL_ResolveQueries(cmdBuf, cmdBuf->renderer->occlusionQuerySet, cmdBuf->occlusionQueryBuffer, cmdBuf->occlusionQueryOffsets,
                                       SDL_min(cmdBuf->occlusionQueryCount, MAX_OCCLUSION_QUERIES_PER_PASS));

        cmdBuf->occlusionQueryBuffer = NULL;
        cmdBuf->occlusionQueryCount = 0;
    }

    wgpuRenderPassEncoderRelease(cmdBuf->renderPassEncoder);
    cmdBuf->renderPassEncoder = NULL;
}

static void WEBGPU_BeginOcclusionQuery(
    SDL_GPUCommandBuffer *commandBuffer,
    SDL_GPUOcclusionQueryType type,
    Uint32 offset)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    if (cmdBuf->occlusionQueryBuffer == NULL) {
        return;
    }

    if (cmdBuf->occlusionQueryCount < MAX_OCCLUSION_QUERIES_PER_PASS) {
        wgpuRenderPassEncoderBeginOcclusionQuery(cmdBuf->renderPassEncoder, cmdBuf->occlusionQueryCount);
        cmdBuf->occlusionQueryOffsets[cmdBuf->occlusionQueryCount] = offset;
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Too many occlusion queries in a render pass!");
    }

    cmdBuf->occlusionQueryCount++;
}

static void WEBGPU_EndOcclusionQuery(
    SDL_GPUCommandBuffer *commandBuffer,
    Uint32 offset)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    if (cmdBuf->occlusionQueryBuffer != NULL && cmdBuf->occlusionQueryCount <= MAX_OCCLUSION_QUERIES_PER_PASS) {
        wgpuRenderPassEncoderEndOcclusionQuery(cmdBuf->renderPassEncoder);
    }
}

static void WEBGPU_DrawPrimitives(SDL_GPUCommandBuffer *renderPass, Uint32 numVertices, uint32_t numInstances, uint32_t firstVertex, uint32_t firstInstance)
{
    WEBGPU_INTERNAL_EnsureGraphicsPipelineIsBound((WebGPUCommandBuffer *)renderPass);

    WEBGPU_INTERNAL_BindQueuedGraphicsResources((WebGPUCommandBuffer *)renderPass);
    wgpuRenderPassEncoderDraw(((WebGPUCommandBuffer *)renderPass)->renderPassEncoder, numVertices, numInstances, firstVertex, firstInstance);
}

static void WEBGPU_DrawPrimitivesIndirect(SDL_GPUCommandBuffer *renderPass, SDL_GPUBuffer *buffer, Uint32 offset, uint32_t drawCount)
{
    WEBGPU_INTERNAL_EnsureGraphicsPipelineIsBound((WebGPUCommandBuffer *)renderPass);

    WEBGPU_INTERNAL_BindQueuedGraphicsResources((WebGPUCommandBuffer *)renderPass);
    WEBGPU_INTERNAL_TrackBuffer((WebGPUCommandBuffer *)renderPass, ((WebGPUBufferContainer *)buffer)->activeBuffer);

    for (int i = 0; i < drawCount; i++) {
        // ZEUS!
        // WebGPU, unlike other (cough cough good) API's, doesn't support multi-draw indirect rendering.
        // So, we have to do this.
        // NOTE: Dawn actually supports multi-draw indirect. Maybe we should add conditional support for it?
        wgpuRenderPassEncoderDrawIndirect(((WebGPUCommandBuffer *)renderPass)->renderPassEncoder,
                                          ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer,
                                          (size_t)offset + (i * 16));
    }
}

static void WEBGPU_DrawIndexedPrimitives(SDL_GPUCommandBuffer *renderPass, Uint32 numIndices, uint32_t numInstances, uint32_t firstIndex, Sint32 vertexOffset, uint32_t firstInstance)
{
    WEBGPU_INTERNAL_EnsureGraphicsPipelineIsBound((WebGPUCommandBuffer *)renderPass);

    WEBGPU_INTERNAL_BindQueuedGraphicsResources((WebGPUCommandBuffer *)renderPass);
    wgpuRenderPassEncoderDrawIndexed(((WebGPUCommandBuffer *)renderPass)->renderPassEncoder, numIndices, numInstances, firstIndex, vertexOffset, firstInstance);
}

static void WEBGPU_DrawIndexedPrimitivesIndirect(SDL_GPUCommandBuffer *renderPass, SDL_GPUBuffer *buffer, Uint32 offset, uint32_t drawCount)
{
    WEBGPU_INTERNAL_EnsureGraphicsPipelineIsBound((WebGPUCommandBuffer *)renderPass);

    WEBGPU_INTERNAL_BindQueuedGraphicsResources((WebGPUCommandBuffer *)renderPass);
    WEBGPU_INTERNAL_TrackBuffer((WebGPUCommandBuffer *)renderPass, ((WebGPUBufferContainer *)buffer)->activeBuffer);

    for (int i = 0; i < drawCount; i++) {
        wgpuRenderPassEncoderDrawIndexedIndirect(((WebGPUCommandBuffer *)renderPass)->renderPassEncoder,
                                                 ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer,
                                                 (size_t)offset + (i * 20));
    }
}

static void WEBGPU_SetStencilReference(SDL_GPUCommandBuffer *commandBuffer, Uint8 reference)
{
    wgpuRenderPassEncoderSetStencilReference(((WebGPUCommandBuffer *)commandBuffer)->renderPassEncoder, reference);
}

static void WEBGPU_BeginComputePass(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUComputePassInfo *computePassInfo)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WGPUComputePassDescriptor passDesc = { 0 };
    WGPUPassTimestampWrites timestampStuff = { 0 };

    if (computePassInfo->timestamp_info != NULL) {
        if (!WEBGPU_INTERNAL_IsFeatureEnabled(cmdBuf->renderer, WGPUFeatureName_TimestampQuery)) {
            // Timestamps are unsupported. We'll clear the memory just in case.
            WEBGPU_INTERNAL_ClearTimestampOffsets(cmdBuf, computePassInfo->timestamp_info);
        } else {
            cmdBuf->timestampQueryBuffer = ((WebGPUBufferContainer *)computePassInfo->timestamp_info->timestamp_buffer)->activeBuffer;
            WEBGPU_INTERNAL_TrackBuffer(cmdBuf, cmdBuf->timestampQueryBuffer);

            timestampStuff.querySet = cmdBuf->renderer->timestampQuerySet;
            timestampStuff.beginningOfPassWriteIndex = 0;
            timestampStuff.endOfPassWriteIndex = 1;

            cmdBuf->timestampQueryOffsets[0] = computePassInfo->timestamp_info->pass_start_timestamp_offset;
            cmdBuf->timestampQueryOffsets[1] = computePassInfo->timestamp_info->pass_end_timestamp_offset;
        }
    }

    passDesc.label = (WGPUStringView){ NULL, 0 };
    passDesc.nextInChain = NULL;
    passDesc.timestampWrites = timestampStuff.querySet != NULL ? &timestampStuff : NULL;

    cmdBuf->computePassEncoder = wgpuCommandEncoderBeginComputePass(cmdBuf->encoder, &passDesc);
    if (cmdBuf->computePassEncoder == NULL) {
        SDL_SetError("Could not begin compute pass!");
        return;
    }

    WEBGPU_INTERNAL_ClearComputePassBindings(cmdBuf);

    WEBGPU_INTERNAL_BindStageReadWriteStorageTextures(cmdBuf, computePassInfo->readwrite_storage_texture_bindings, computePassInfo->num_readwrite_storage_texture_bindings, WGPUShaderStage_Compute);
    WEBGPU_INTERNAL_BindStageReadWriteStorageBuffers(cmdBuf, computePassInfo->readwrite_storage_buffer_bindings, computePassInfo->num_readwrite_storage_buffer_bindings, WGPUShaderStage_Compute);
    cmdBuf->hasBoundComputePipeline = false;
}

static void WEBGPU_EndComputePass(SDL_GPUCommandBuffer *computePass)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)computePass;

    wgpuComputePassEncoderEnd(cmdBuf->computePassEncoder);

    if (cmdBuf->timestampQueryBuffer != NULL) {
        WEBGPU_INTERNAL_ResolveQueries(cmdBuf, cmdBuf->renderer->timestampQuerySet, cmdBuf->timestampQueryBuffer, cmdBuf->timestampQueryOffsets, 2);
        cmdBuf->timestampQueryBuffer = NULL;
    }

    wgpuComputePassEncoderRelease(cmdBuf->computePassEncoder);
    cmdBuf->computePassEncoder = NULL;
}

static void WEBGPU_DispatchCompute(SDL_GPUCommandBuffer *commandBuffer, Uint32 groupcountX, Uint32 groupcountY, Uint32 groupcountZ)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WEBGPU_INTERNAL_EnsureComputePipelineIsBound(cmdBuf);

    WEBGPU_INTERNAL_BindQueuedComputeResources(cmdBuf);
    wgpuComputePassEncoderDispatchWorkgroups(cmdBuf->computePassEncoder, groupcountX, groupcountY, groupcountZ);
}

static void WEBGPU_DispatchComputeIndirect(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUBuffer *buffer, Uint32 offset)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;

    WEBGPU_INTERNAL_EnsureComputePipelineIsBound(cmdBuf);

    WEBGPU_INTERNAL_BindQueuedComputeResources(cmdBuf);
    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)buffer)->activeBuffer);
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(cmdBuf->computePassEncoder, ((WebGPUBufferContainer *)buffer)->activeBuffer->buffer, offset);
}

static void WEBGPU_INTERNAL_UploadQueuedUniformData(WebGPUCommandBuffer *cmdBuf)
{
    for (int i = 0; i < cmdBuf->numQueuedUniformUploads; i++) {
        WebGPUQueuedUniformDataUpload upload = cmdBuf->queuedUniformUploads[i];

        wgpuQueueWriteBuffer(cmdBuf->queue, upload.buffer->buffer, upload.offset, upload.data, upload.length);
        SDL_free(upload.data);
    }
}

static bool WEBGPU_Submit(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *wrapper = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUSubmittedCommandBuffer *submitted = NULL;
    WebGPURenderer *renderer = wrapper->renderer;

    SDL_LockMutex(renderer->submittingCommandBufferLock);

    WEBGPU_INTERNAL_UploadQueuedUniformData(wrapper);

    const WGPUCommandBufferDescriptor cmdBufDesc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
    WGPUCommandBuffer cmdBuf = wgpuCommandEncoderFinish((((WebGPUCommandBuffer *)commandBuffer)->encoder), &cmdBufDesc);

    if (!cmdBuf) {
        for (int i = 0; i < wrapper->swapchainTextureCount; i++) {
            WEBGPU_INTERNAL_QueueTextureContainerForRelease(renderer, wrapper->acquiredSwapchainTextures[i]);
        }
        wgpuCommandEncoderRelease(wrapper->encoder);
        WEBGPU_INTERNAL_UntrackResources(&wrapper->submitted);
        WEBGPU_INTERNAL_FreeCommandBuffer(wrapper);
        SDL_UnlockMutex(renderer->submittingCommandBufferLock);
        return SDL_SetError("Failed to finish command encoder!");
    }

    wgpuQueueSubmit(wrapper->queue, 1, &cmdBuf);

    wrapper->submitted.fence = WEBGPU_INTERNAL_CreateFence(wrapper->queue);

    submitted = SDL_calloc(1, sizeof(*submitted));
    *submitted = wrapper->submitted;

    WEBGPU_INTERNAL_InsertElementIntoArray(wrapper->renderer->submittedCommandBuffers, wrapper->renderer->submittedCommandBufferCapacity,
                                           wrapper->renderer->submittedCommandBufferCount, WebGPUSubmittedCommandBuffer *, submitted);

#ifndef __EMSCRIPTEN__
    for (int i = 0; i < wrapper->surfaceCount; i++) {
        wgpuSurfacePresent(wrapper->surfaces[i]);
    }
#endif
    for (int i = 0; i < wrapper->swapchainTextureCount; i++) {
        WebGPUTextureContainer *container = wrapper->acquiredSwapchainTextures[i];

        WEBGPU_INTERNAL_QueueTextureContainerForRelease(renderer, container);
    }
    wgpuCommandEncoderRelease(wrapper->encoder);
    wgpuCommandBufferRelease(cmdBuf);

    SDL_AtomicIncRef(&renderer->numSubmissions);

    // We'll be freeing the "command buffer", so any usage of it will be undefined behaviour.
    // Don't. The docs tell you not to.

    WEBGPU_INTERNAL_FreeCommandBuffer(wrapper);

    WEBGPU_INTERNAL_HandlePendingDestroys(renderer);

    SDL_UnlockMutex(renderer->submittingCommandBufferLock);

    return true;
}

static SDL_GPUFence *WEBGPU_SubmitAndAcquireFence(SDL_GPUCommandBuffer *commandBuffer)
{
    WGPUQueue queue = ((WebGPUCommandBuffer *)commandBuffer)->queue;
    if (!WEBGPU_Submit(commandBuffer)) {
        return NULL;
    }

    // I hate this. I'm not sure why I do, but I do. -- TheStickmahn
    return (SDL_GPUFence *)WEBGPU_INTERNAL_CreateFence(queue);
}

static void WEBGPU_DestroyDevice(SDL_GPUDevice *device)

{
    WebGPURenderer *renderer = (WebGPURenderer *)device->driverData;
    WEBGPU_Wait(device->driverData);

    renderer->destroyingSelf = true;

    SDL_LockMutex(renderer->destroyingSelfLock);

    WEBGPU_INTERNAL_ReleaseUniformResources(renderer);
    WEBGPU_INTERNAL_ReleaseBlitResources(renderer);
    WEBGPU_INTERNAL_ReleaseQuerySets(renderer);
    wgpuTextureRelease(renderer->byteTexture);

    while (renderer->queuedDestroyCount > 0 || renderer->submittedCommandBufferCount > 0) {
        WEBGPU_INTERNAL_HandlePendingDestroys(renderer);
        WEBGPU_INTERNAL_Spin();
    }

    SDL_DestroyHashTable(renderer->bindGroupHashTable);

    // Destroying mutexes
    SDL_DestroyMutex(renderer->submittingCommandBufferLock);

    wgpuQueueRelease(renderer->queue);
    // FIXME: Releasing the device here causes memory leaks (according to ASan).
    // Those memory leaks are also entirely illegible. I have NO idea why they happen since
    // ASan straight up just blames them on random BS. We're releasing the device here since
    // Emscripten doesn't like it if we don't, but I have NO way of knowing what's wrong here.
    wgpuDeviceRelease(renderer->device);
    wgpuAdapterRelease(renderer->adapter);
    wgpuInstanceRelease(renderer->instance);

    SDL_DestroyProperties(renderer->props);
    SDL_UnlockMutex(renderer->destroyingSelfLock);
    SDL_DestroyMutex(renderer->destroyingSelfLock);
    SDL_free(renderer->blitPipelines);
    SDL_free(renderer->submittedCommandBuffers);
    SDL_free(renderer);
    SDL_free(device);
}

static void WEBGPU_ReleaseWindow(SDL_GPURenderer *driverData, SDL_Window *window)
{
    WebGPUWindowData *windowData = SDL_GetPointerProperty(window->props, WINDOW_PROPERTY_DATA, NULL);
    if (windowData == NULL) {
        return;
    }

    SDL_WGPU_DestroySurface(windowData->surface);
    SDL_ClearProperty(window->props, WINDOW_PROPERTY_DATA);

    SDL_free(windowData);
}

static void WEBGPU_DownloadFromTexture(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUTextureRegion *source, const SDL_GPUTextureTransferInfo *destination)
{
    WEBGPU_CopyTextureToBuffer(commandBuffer, source,
                               &(SDL_GPUTextureCopyInfo){
                                   .buffer = (SDL_GPUBuffer *)destination->transfer_buffer,
                                   .offset = destination->offset,
                                   .pixels_per_row = destination->pixels_per_row,
                                   .rows_per_layer = destination->rows_per_layer,
                               },
                               false);
}

static void WEBGPU_Blit(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBlitInfo *info)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WebGPURenderer *renderer = cmdBuf->renderer;
    const Uint32 fragSlot0 = MAX_UNIFORM_BUFFERS_PER_STAGE;
    const Uint32 savedReadOffset = cmdBuf->fragmentStageBinds.currentUniformReadOffsets[0];
    WebGPUBuffer *savedBuffer = cmdBuf->uniformBuffers[fragSlot0];
    const Uint32 savedUploadCount = cmdBuf->numQueuedUniformUploads;

    SDL_GPU_BlitCommon(
        commandBuffer,
        info,
        renderer->blitResources.blitLinearSampler,
        renderer->blitResources.blitNearestSampler,
        renderer->blitResources.blitVertexShader,
        renderer->blitResources.blit2DShader,
        renderer->blitResources.blit2DArrayShader,
        renderer->blitResources.blit3DShader,
        renderer->blitResources.blitCubeShader,
        renderer->blitResources.blitCubeArrayShader,
        &renderer->blitPipelines,
        &renderer->blitPipelineCount,
        &renderer->blitPipelineCapacity);

    // Restore fragment uniform slot 0 so SDL_BlitGPUTexture does not overwrite user uniforms.
    if (cmdBuf->uniformBuffers[fragSlot0] == savedBuffer) {
        cmdBuf->fragmentStageBinds.currentUniformReadOffsets[0] = savedReadOffset;
        cmdBuf->fragmentStageBinds.uniformBindGroupOutdated = true;
    } else {
        for (Uint32 i = savedUploadCount; i > 0; i--) {
            const WebGPUQueuedUniformDataUpload *upload = &cmdBuf->queuedUniformUploads[i - 1];
            if (upload->buffer == savedBuffer && upload->offset == savedReadOffset) {
                const void *savedData = upload->data;
                const Uint32 savedLength = upload->length;
                WEBGPU_PushFragmentUniformData(commandBuffer, 0, savedData, savedLength);
                break;
            }
        }
    }
}

static SDL_GPUTextureFormat WEBGPU_GetSwapchainTextureFormat(SDL_GPURenderer *device, SDL_Window *window)
{
    WebGPUWindowData *windowData = SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, NULL);

    if (windowData != NULL) {
        return windowData->shouldUseFallbackFormat ? SwapchainCompositionToFallbackSDLFormat[windowData->swapchainComposition] : SwapchainCompositionToSDLFormat[windowData->swapchainComposition];
    } else {
        SDL_SetError("Window pointer is NULL!");
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    }
}

static bool WEBGPU_SupportsSwapchainComposition(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUSwapchainComposition swapchainComposition)
{
    WebGPUWindowData *windowData = SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, NULL);
    WGPUSurfaceCapabilities caps = { 0 };
    bool supportsComposition = false;

    if (windowData == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "WindowData pointer is NULL!");
        SDL_SetError("WindowData pointer is NULL! Did you call SDL_ClaimWindowForGPUDevice?");
        return false;
    }

    WGPUStatus getCapsStatus = wgpuSurfaceGetCapabilities(windowData->surface, ((WebGPURenderer *)driverData)->adapter, &caps);

    if (getCapsStatus == WGPUStatus_Error) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to get surface capabilities!");
        SDL_SetError("Failed to get surface capabilities!");
        return false;
    }

    for (int i = 0; i < caps.formatCount; i++) {
        if (caps.formats[i] == SwapchainCompositionToFormat[swapchainComposition]) {
            supportsComposition = true;
            windowData->shouldUseFallbackFormat = false;

            break;
        } else if (caps.formats[i] == SwapchainCompositionToFallbackFormat[swapchainComposition]) {
            supportsComposition = true;
            windowData->shouldUseFallbackFormat = true;

            break;
        }
    }

    wgpuSurfaceCapabilitiesFreeMembers(caps);
    return supportsComposition;
}

static bool WEBGPU_SupportsPresentMode(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUPresentMode presentMode)
{
    WebGPUWindowData *windowData = SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, NULL);
    WGPUSurfaceCapabilities caps = { 0 };
    bool supportsPresentMode = false;

    if (windowData == NULL) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "WindowData pointer is NULL!");
        SDL_SetError("WindowData pointer is NULL! Did you call SDL_ClaimWindowForGPUDevice?");
        return false;
    }

    WGPUStatus getCapsStatus = wgpuSurfaceGetCapabilities(windowData->surface, ((WebGPURenderer *)driverData)->adapter, &caps);

    if (getCapsStatus == WGPUStatus_Error) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to get surface capabilities!");
        SDL_SetError("Failed to get surface capabilities!");
        return false;
    }

    for (int i = 0; i < caps.presentModeCount; i++) {
        if (caps.presentModes[i] == SDLToWebGPU_PresentMode[presentMode]) {
            supportsPresentMode = true;
            goto finish;
        }
    }

    goto finish;

finish:
    wgpuSurfaceCapabilitiesFreeMembers(caps);
    return supportsPresentMode;
}

static bool WEBGPU_SetSwapchainParameters(SDL_GPURenderer *driverData, SDL_Window *window,
                                          SDL_GPUSwapchainComposition swapchainComposition, SDL_GPUPresentMode presentMode)
{
    WebGPUWindowData *windowData = SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY_DATA, NULL);

    if (!WEBGPU_SupportsSwapchainComposition(driverData, window, swapchainComposition)) {
        SDL_SetError("Window does not support swapchainComposition!");
        return false;
    }

    if (!WEBGPU_SupportsPresentMode(driverData, window, presentMode)) {
        SDL_SetError("Window does not support presentMode!");
        return false;
    }

    windowData->presentMode = presentMode;
    windowData->swapchainComposition = swapchainComposition;
    windowData->surfaceDirty = true;

    return true;
}

static bool WEBGPU_SupportsSampleCount(SDL_GPURenderer *driverData, SDL_GPUTextureFormat format, SDL_GPUSampleCount sampleCount)
{
    // TODO: Check format. I really don't wanna write another one of those damn functions 🥀
    if (sampleCount == SDL_GPU_SAMPLECOUNT_2 || sampleCount == SDL_GPU_SAMPLECOUNT_8) {
        SDL_SetError("WebGPU only supports sample counts 1 and 4.");
        return false;
    }

    return true;
}

static void WEBGPU_DownloadFromBuffer(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBufferRegion *source, const SDL_GPUTransferBufferLocation *destination)
{
    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WebGPURenderer *renderer = cmdBuf->renderer;

    if (source->offset % 4 != 0 || destination->offset % 4 != 0) {
        SET_STRING_ERROR_AND_RETURN(UNALIGNED_COPY_ERROR, );
    }

    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)source->buffer)->activeBuffer);
    WEBGPU_INTERNAL_TrackBuffer(cmdBuf, ((WebGPUBufferContainer *)destination->transfer_buffer)->activeBuffer);

    WEBGPU_INTERNAL_CopyBufferToBuffer(cmdBuf, (WebGPUBufferContainer *)source->buffer, source->offset,
                                       (WebGPUBufferContainer *)destination->transfer_buffer, destination->offset, source->size);
}

static bool WEBGPU_SetAllowedFramesInFlight(SDL_GPURenderer *driverData, Uint32 allowedFramesInFlight)
{
    // NOTE: Not entirely sure this is correct? Should we do something if
    // allowedFramesInFlight < renderer->maxFramesInFlight & swapchain texture has been acquired?

    if (allowedFramesInFlight < 1 || allowedFramesInFlight > 3) {
        SDL_SetError(allowedFramesInFlight < 1 ? "allowedFramesInFlight must be >= 1!" : "allowedFramesInFlight must be <= 3!");
        return false;
    }

    ((WebGPURenderer *)driverData)->maxFramesInFlight = allowedFramesInFlight;
    return true;
};

static void WEBGPU_INTERNAL_InitUniformResources(WebGPURenderer *renderer)
{
    WebGPUBuffer *buffers[MAX_UNIFORM_BUFFERS_PER_STAGE * 3];

    for (int i = 0; i < (MAX_UNIFORM_BUFFERS_PER_STAGE * 3); i++) {
        // 1048576 == 1MiB == 2²⁰
        renderer->uniformBuffers[i] = WEBGPU_INTERNAL_CreateBufferContainer(renderer, DEFAULT_UNIFORM_BUFFER_SIZE, 0, WEBGPU_BUFFER_TYPE_UNIFORM, false, NULL);
        buffers[i] = renderer->uniformBuffers[i]->activeBuffer;
    }

    for (int i = 0; i < 3; i++) {
        WGPUBindGroupLayoutEntry *layoutEntries;

        WGPUBindGroupLayoutDescriptor layoutDesc = { 0 };

        layoutEntries = SDL_calloc(MAX_UNIFORM_BUFFERS_PER_STAGE, sizeof(*layoutEntries));

        for (int j = 0; j < MAX_UNIFORM_BUFFERS_PER_STAGE; j++) {
            layoutEntries[j] = (WGPUBindGroupLayoutEntry){ 0 };
            layoutEntries[j].nextInChain = NULL;
            layoutEntries[j].binding = j;
            layoutEntries[j].buffer = (WGPUBufferBindingLayout){
                .minBindingSize = 0,
                .nextInChain = NULL,
                .hasDynamicOffset = true,
                .type = WGPUBufferBindingType_Uniform,
            };

            if (i == 0) {
                layoutEntries[j].visibility = WGPUShaderStage_Vertex;
            } else if (i == 1) {
                layoutEntries[j].visibility = WGPUShaderStage_Fragment;
            } else if (i == 2) {
                layoutEntries[j].visibility = WGPUShaderStage_Compute;
            }
        }

        layoutDesc.entries = layoutEntries;
        layoutDesc.entryCount = MAX_UNIFORM_BUFFERS_PER_STAGE;

        renderer->uniformBufferBindGroupLayouts[i] = wgpuDeviceCreateBindGroupLayout(renderer->device, &layoutDesc);
        renderer->uniformBufferBindGroups[i] = WEBGPU_INTERNAL_CreateUniformBindGroup(renderer, i, buffers);

        SDL_free(layoutEntries);
    }
}

static void WEBGPU_INTERNAL_InitQuerySets(WebGPURenderer *renderer)
{
    if (WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TimestampQuery)) {
        // 512 is a totally arbitrary number
        renderer->timestampQuerySet = wgpuDeviceCreateQuerySet(renderer->device, &(WGPUQuerySetDescriptor){ .count = 512, .type = WGPUQueryType_Timestamp });
    }

    renderer->occlusionQuerySet = wgpuDeviceCreateQuerySet(renderer->device, &(WGPUQuerySetDescriptor){ .count = MAX_OCCLUSION_QUERIES_PER_PASS, .type = WGPUQueryType_Occlusion });
}

static void WEBGPU_INTERNAL_InitByteTexture(WebGPURenderer *renderer)
{
    renderer->byteTexture = wgpuDeviceCreateTexture(renderer->device, &(WGPUTextureDescriptor){
                                                                          .usage = WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst,
                                                                          .dimension = WGPUTextureDimension_2D,
                                                                          .size = (WGPUExtent3D){ 4, 1, 1 },
                                                                          .format = WGPUTextureFormat_R8Uint,
                                                                          .mipLevelCount = 1,
                                                                          .sampleCount = 1,
                                                                      });
}

static bool WEBGPU_Cancel(SDL_GPUCommandBuffer *commandBuffer)
{
    // this function sucks but it's better than nothing

    WebGPUCommandBuffer *cmdBuf = (WebGPUCommandBuffer *)commandBuffer;
    WGPUCommandBuffer finishedCmdBuf = NULL;

    if (cmdBuf->common.render_pass.in_progress) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Unresolved render pass, cannot cancel!");
        return false;
    } else if (cmdBuf->common.compute_pass.in_progress) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Unresolved compute pass, cannot cancel!");
        return false;
    } else if (cmdBuf->common.copy_pass.in_progress) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Unresolved copy pass, cannot cancel!");
        return false;
    }

    // Since WebGPU sucks, we can't just "cancel" a command encoder.
    // We'll have to finish the command encoder and then just drop it.
    finishedCmdBuf = wgpuCommandEncoderFinish(cmdBuf->encoder, NULL);

    if (!finishedCmdBuf) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "Failed to finish command encoder, cannot cancel!");
        return false;
    }

    wgpuCommandBufferRelease(finishedCmdBuf);
    wgpuCommandEncoderRelease(cmdBuf->encoder);

    for (int i = 0; i < cmdBuf->numQueuedUniformUploads; i++) {
        WebGPUQueuedUniformDataUpload upload = cmdBuf->queuedUniformUploads[i];
        SDL_free(upload.data);
    }

    WEBGPU_INTERNAL_UntrackResources(&cmdBuf->submitted);
    WEBGPU_INTERNAL_FreeCommandBuffer(cmdBuf);

    return true;
}

// -- UNIMPLEMENTED FUNCTIONS --
static bool WEBGPU_WaitForSwapchainTimeout(SDL_GPURenderer *driverData, SDL_Window *window, Sint32 timeoutMS)
{
    (void)driverData;
    (void)window;
    (void)timeoutMS;
    // WEBGPU_WaitForSwapchain is unimplemented since WebGPU abstracts away the swapchain from the user.
    return true;
}

static bool WEBGPU_WaitForSwapchain(SDL_GPURenderer *driverData, SDL_Window *window)
{
    return WEBGPU_WaitForSwapchainTimeout(driverData, window, -1);
}

static float WEBGPU_GetTimestampFrequency(SDL_GPURenderer *driverData)
{
    // NOTE: WebGPU doesn't expose this information.
    // WebGPU *really* doesn't like exposing information that can be used for fingerprinting, and timestamps are no exception.
    // See WebGPU spec § 2.1.7.2 "Device/queue-timeline" for some extra info.
    // (note note: there's actually nothing in the spec that says why the frequency is unreported but i'd assume it's due to this)

    return WEBGPU_INTERNAL_IsFeatureEnabled(((WebGPURenderer *)driverData), WGPUFeatureName_TimestampQuery) ? 1.0f : 0; // NOTE: fully arbitrary number.
}

// NOTE: A lot of this is guesswork at best. WebGPU really has no proper documentation.
static bool WEBGPU_SupportsTextureFormat(SDL_GPURenderer *driverData, SDL_GPUTextureFormat format, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage)
{
    // this is horrible garbage code and I hate it so much

    bool hasReadWriteStorageUsage = usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_SIMULTANEOUS_READ_WRITE | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE);
    bool hasStorageUsage = hasReadWriteStorageUsage || usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE |
                                                                SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    bool hasDepthUsage = usage & SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    bool hasColorTargetUsage = usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    bool hasRenderUsage = usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    bool hasSamplerUsage = usage & SDL_GPU_TEXTUREUSAGE_SAMPLER;
    bool is3D = type == SDL_GPU_TEXTURETYPE_3D;

    WebGPURenderer *renderer = (WebGPURenderer *)driverData;

    if (SDLToWebGPU_TextureFormat[format] == WGPUTextureFormat_Undefined) {
        return false;
    }

    if ((usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ)) &&
        !WEBGPU_INTERNAL_TextureFormatSupportsStorageAccess(renderer, SDLToWebGPU_TextureFormat[format], WGPUStorageTextureAccess_ReadOnly)) {
        return false;
    }
    if ((usage & (SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) &&
        !WEBGPU_INTERNAL_TextureFormatSupportsStorageAccess(renderer, SDLToWebGPU_TextureFormat[format], WGPUStorageTextureAccess_WriteOnly)) {
        return false;
    }

    switch (format) {
    case SDL_GPU_TEXTUREFORMAT_INVALID:
    case SDL_GPU_TEXTUREFORMAT_A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_FLOAT:
        return false;
    case SDL_GPU_TEXTUREFORMAT_R16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM:
        return !hasDepthUsage && !hasReadWriteStorageUsage && !hasSamplerUsage && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1);
    case SDL_GPU_TEXTUREFORMAT_R16_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_SNORM:
        return !hasDepthUsage && !hasReadWriteStorageUsage && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1);
    case SDL_GPU_TEXTUREFORMAT_R8_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM:
        return !hasDepthUsage && !hasReadWriteStorageUsage && (!hasColorTargetUsage || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1));
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM:
        return !hasDepthUsage && !hasReadWriteStorageUsage && (!hasStorageUsage || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1));
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8G8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16G16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8_INT:
    case SDL_GPU_TEXTUREFORMAT_R8G8_INT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT:
    case SDL_GPU_TEXTUREFORMAT_R16_INT:
    case SDL_GPU_TEXTUREFORMAT_R16G16_INT:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R32G32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32G32_INT:
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT:
        return !hasDepthUsage && !hasReadWriteStorageUsage;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
        return !hasDepthUsage && !hasReadWriteStorageUsage;
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB:
        return !hasRenderUsage && !hasDepthUsage && !hasStorageUsage && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureCompressionBC) &&
               (!is3D || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureCompressionBCSliced3D));
    case SDL_GPU_TEXTUREFORMAT_R32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32_INT:
        return !hasDepthUsage;
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT:
        return !hasDepthUsage && !hasReadWriteStorageUsage;
    case SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT:
        return !hasDepthUsage && !hasReadWriteStorageUsage &&
               (!hasColorTargetUsage || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_RG11B10UfloatRenderable)) &&
               (!hasStorageUsage || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureFormatsTier1));
    case SDL_GPU_TEXTUREFORMAT_D16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM:
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        return !hasColorTargetUsage && !hasStorageUsage && !is3D;
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT:
        return hasDepthUsage && !hasColorTargetUsage && !hasStorageUsage && !is3D;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT:
        return hasDepthUsage && !hasColorTargetUsage && !hasStorageUsage && !is3D && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_Depth32FloatStencil8);
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM_SRGB:
        return !hasRenderUsage && !hasDepthUsage && !hasStorageUsage && WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureCompressionASTC) &&
               (!is3D || WEBGPU_INTERNAL_IsFeatureEnabled(renderer, WGPUFeatureName_TextureCompressionASTCSliced3D));
    default:
        SDL_assert(!"Unsupported SDL_GPUTextureFormat");
        return false;
    }
}

// -- UNSUPPORTED FUNCTIONS --
static void WEBGPU_SetBufferName(SDL_GPURenderer *device, SDL_GPUBuffer *buffer, const char *text)
{
    // No-op.
}

static void WEBGPU_SetTextureName(SDL_GPURenderer *device, SDL_GPUTexture *texture, const char *text)
{
    // No-op.
}

static XrResult WEBGPU_DestroyXRSwapchain(
    SDL_GPURenderer *driverData,
    XrSwapchain swapchain,
    SDL_GPUTexture **swapchainImages)
{
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

static SDL_GPUTextureFormat *WEBGPU_GetXRSwapchainFormats(
    SDL_GPURenderer *driverData,
    XrSession session,
    int *num_formats)
{
    return NULL;
}

static XrResult WEBGPU_CreateXRSwapchain(
    SDL_GPURenderer *driverData,
    XrSession session,
    const XrSwapchainCreateInfo *oldCreateInfo,
    SDL_GPUTextureFormat format,
    XrSwapchain *swapchain,
    SDL_GPUTexture ***textures)
{
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

static XrResult WEBGPU_CreateXRSession(
    SDL_GPURenderer *driverData,
    const XrSessionCreateInfo *createinfo,
    XrSession *session)
{
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

static bool WEBGPU_PrepareDriver(SDL_VideoDevice *this, SDL_PropertiesID props)
{
    WGPUInstance instance = NULL;
    WGPUAdapter adapter = NULL;

    bool clipDistances = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
    bool dualSourceBlending = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, false);
    bool debugMode = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    bool preferLowPower = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, false);

    bool success = true;

#ifdef __EMSCRIPTEN__
    if (!emscripten_has_asyncify()) {
        if (debugMode) {
            SDL_assert_release(!"SDL was not linked with Asyncify! The SDLGPU WebGPU backend requires Asyncify.");
        }

        SDL_SetError("SDL was not linked with Asyncify! The SDLGPU WebGPU backend requires Asyncify.");
        goto fail;
    }
#endif

    instance = wgpuCreateInstance(NULL);
    if (!instance) {
        goto fail;
    }

    WEBGPU_INTERNAL_RequestAdapter(instance, &adapter, preferLowPower);
    if (!adapter) {
        goto fail;
    }

    if (!WEBGPU_INTERNAL_GetSupportedFeatures(adapter, NULL, NULL, clipDistances, dualSourceBlending, debugMode)) {
        goto fail;
    }

finish:
    if (adapter) {
        wgpuAdapterRelease(adapter);
    }
    if (instance) {
        wgpuInstanceRelease(instance);
    }

    return success;
fail:
    success = false;
    goto finish;
}

static SDL_GPUDevice *WEBGPU_CreateDevice(bool debugMode, bool preferLowPower, SDL_PropertiesID props)
{
    WebGPURenderer *renderer;
    SDL_GPUDevice *result;

    Sint64 bindGroupsExpireAfter = SDL_GetNumberProperty(props, SDL_PROP_GPU_DEVICE_CREATE_WEBGPU_BINDGROUP_EXPIRE_AFTER_N_SUBMITS, DEFAULT_BINDGROUP_EXPIRY);
    Sint64 pseudoMapThreshold = SDL_GetNumberProperty(props, SDL_PROP_GPU_DEVICE_CREATE_WEBGPU_PSEUDOMAP_BUFFERS_SMALLER_THAN, DEFAULT_PSEUDOMAP_SIZE_THRESHOLD);

    renderer = SDL_calloc(1, sizeof(*renderer));

    if (renderer == NULL) {
        return NULL;
    }

    renderer->debugMode = debugMode;
    renderer->preferLowPower = preferLowPower;
    renderer->clipDistance = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
    renderer->dualSourceBlending = SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, false);
    renderer->bindGroupsExpireAfter = bindGroupsExpireAfter;
    renderer->pseudoMapBufferSizeThreshold = pseudoMapThreshold;
    renderer->maxFramesInFlight = 2; // Default

    renderer->instance = wgpuCreateInstance(NULL);

    if (!renderer->instance) {
        SDL_free(renderer);
        return NULL;
    }

    WEBGPU_INTERNAL_RequestAdapter(renderer->instance, &renderer->adapter, renderer->preferLowPower);

    if (!renderer->adapter) {
        wgpuInstanceRelease(renderer->instance);

        SDL_free(renderer);
        return NULL;
    }

    WEBGPU_INTERNAL_RequestDevice(renderer);

    if (!renderer->device) {
        wgpuAdapterRelease(renderer->adapter);
        wgpuInstanceRelease(renderer->instance);

        SDL_free(renderer);
        return NULL;
    }

    renderer->queue = wgpuDeviceGetQueue(renderer->device);

    renderer->bindGroupHashTable = SDL_CreateHashTable(512, true, WEBGPU_INTERNAL_HashBindGroupKey, WEBGPU_INTERNAL_MatchHashedBindGroupKey, WEBGPU_INTERNAL_DestroyCachedBindGroupAndKey, NULL);

    renderer->destroyingSelfLock = SDL_CreateMutex();
    renderer->submittingCommandBufferLock = SDL_CreateMutex();

    WEBGPU_INTERNAL_InitDeviceProperties(renderer);
    WEBGPU_INTERNAL_InitUniformResources(renderer);
    WEBGPU_INTERNAL_InitBlitResources(renderer);
    WEBGPU_INTERNAL_InitQuerySets(renderer);
    WEBGPU_INTERNAL_InitByteTexture(renderer);

    result = SDL_calloc(1, sizeof(SDL_GPUDevice));

    result->driverData = (SDL_GPURenderer *)renderer;
    result->shader_formats = SDL_GPU_SHADERFORMAT_WGSL;

    ASSIGN_DRIVER(WEBGPU)

    return result;
}

SDL_GPUBootstrap WebGPUDriver = {
    "webgpu",
    WEBGPU_PrepareDriver,
    WEBGPU_CreateDevice
};

#endif
