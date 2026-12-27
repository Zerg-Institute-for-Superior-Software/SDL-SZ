/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Pipelines, descriptors and the creation of resources in the Vulkan GPU driver */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_vulkan.h"

/* The largest number of bindings that a shader can have */
#define MAX_SAMPLERS          16
#define MAX_READONLY_TEXTURES 8
#define MAX_READONLY_BUFFERS  8
#define MAX_WRITE_TEXTURES    8
#define MAX_WRITE_BUFFERS     8
#define MAX_UNIFORM_BUFFERS   4

/* A resource for each binding of a vertex shader, and then for each binding of a fragment shader */
#define NUM_TEXTURES (MAX_SAMPLERS + MAX_READONLY_TEXTURES + MAX_WRITE_TEXTURES)
#define NUM_BUFFERS  (MAX_READONLY_BUFFERS + MAX_WRITE_BUFFERS)

typedef struct Resources
{
    SDL_GPUTexture *target;
    SDL_GPUSampler *sampler;
    SDL_GPUTexture *textures[2 * NUM_TEXTURES];
    SDL_GPUBuffer *buffers[2 * NUM_BUFFERS];
    const FakeObject *images[2 * NUM_TEXTURES]; /* what the driver made for each texture and buffer */
    const FakeObject *vk_buffers[2 * NUM_BUFFERS];
} Resources;

/* An empty SPIR-V module */
static const Uint32 spirv_code[] = { 0x07230203, 0x00010000, 0, 1, 0 };

static SDL_GPUDevice *CreateDevice(void)
{
    SDL_GPUDevice *device;

    FakeVulkan_Init();
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    return device;
}

static SDL_GPUTexture *CreateTexture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTextureCreateInfo info;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    return SDL_CreateGPUTexture(device, &info);
}

static SDL_GPUBuffer *CreateBuffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage)
{
    SDL_GPUBufferCreateInfo info;

    SDL_zero(info);
    info.usage = usage;
    info.size = 256;
    return SDL_CreateGPUBuffer(device, &info);
}

/* Creates a shader. Only the numbers of bindings and the stage are taken from the description. */
static SDL_GPUShader *CreateShader(SDL_GPUDevice *device, const SDL_GPUShaderCreateInfo2 *bindings)
{
    SDL_GPUShaderCreateInfo2 info = *bindings;

    info.code = (const Uint8 *)spirv_code;
    info.code_size = sizeof(spirv_code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    return SDL_CreateGPUShader2(device, &info);
}

static SDL_GPUGraphicsPipeline *CreatePipelineWithShaders(SDL_GPUDevice *device, SDL_GPUShader *vertex_shader, SDL_GPUShader *fragment_shader)
{
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(info);
    info.vertex_shader = vertex_shader;
    info.fragment_shader = fragment_shader;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    return SDL_CreateGPUGraphicsPipeline(device, &info);
}

static SDL_GPUGraphicsPipeline *CreatePipeline(SDL_GPUDevice *device, const SDL_GPUShaderCreateInfo2 *vertex_bindings, const SDL_GPUShaderCreateInfo2 *fragment_bindings)
{
    SDL_GPUShader *vertex_shader = CreateShader(device, vertex_bindings);
    SDL_GPUShader *fragment_shader = CreateShader(device, fragment_bindings);
    SDL_GPUGraphicsPipeline *pipeline;

    REQUIRE(vertex_shader != NULL && fragment_shader != NULL);
    pipeline = CreatePipelineWithShaders(device, vertex_shader, fragment_shader);
    REQUIRE(pipeline != NULL);
    SDL_ReleaseGPUShader(device, vertex_shader);
    SDL_ReleaseGPUShader(device, fragment_shader);
    return pipeline;
}

static void CreateResources(SDL_GPUDevice *device, Resources *resources)
{
    SDL_GPUSamplerCreateInfo sampler_info;
    int i;

    SDL_zero(sampler_info);
    resources->sampler = SDL_CreateGPUSampler(device, &sampler_info);
    REQUIRE(resources->sampler != NULL);
    resources->target = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    REQUIRE(resources->target != NULL);
    for (i = 0; i < SDL_arraysize(resources->textures); ++i) {
        const int binding = i % NUM_TEXTURES;
        SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_WRITE;
        if (binding < MAX_SAMPLERS) {
            usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        } else if (binding < MAX_SAMPLERS + MAX_READONLY_TEXTURES) {
            usage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ;
        }
        resources->textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, usage);
        REQUIRE(resources->textures[i] != NULL);
        resources->images[i] = FakeLast(VK_OBJECT_TYPE_IMAGE);
    }
    for (i = 0; i < SDL_arraysize(resources->buffers); ++i) {
        const bool readonly = (i % NUM_BUFFERS) < MAX_READONLY_BUFFERS;
        resources->buffers[i] = CreateBuffer(device, readonly ? SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ : SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_WRITE);
        REQUIRE(resources->buffers[i] != NULL);
        resources->vk_buffers[i] = FakeLast(VK_OBJECT_TYPE_BUFFER);
    }
}

static void ReleaseResources(SDL_GPUDevice *device, Resources *resources)
{
    int i;

    for (i = 0; i < SDL_arraysize(resources->buffers); ++i) {
        SDL_ReleaseGPUBuffer(device, resources->buffers[i]);
    }
    for (i = 0; i < SDL_arraysize(resources->textures); ++i) {
        SDL_ReleaseGPUTexture(device, resources->textures[i]);
    }
    SDL_ReleaseGPUTexture(device, resources->target);
    SDL_ReleaseGPUSampler(device, resources->sampler);
}

/* Draws once with every resource bound that a shader can have. The sets that were used are in fake.bound_sets. */
static void Draw(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline, const Resources *resources)
{
    SDL_GPUTextureSamplerBinding samplers[2 * MAX_SAMPLERS];
    SDL_GPUStorageTextureReadWriteBinding textures[2 * MAX_WRITE_TEXTURES];
    SDL_GPUStorageBufferReadWriteBinding buffers[2 * MAX_WRITE_BUFFERS];
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPassInfo info;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPURenderPass *render_pass;
    int i;

    SDL_zeroa(samplers);
    for (i = 0; i < SDL_arraysize(samplers); ++i) {
        samplers[i].texture = resources->textures[(i / MAX_SAMPLERS) * NUM_TEXTURES + (i % MAX_SAMPLERS)];
        samplers[i].sampler = resources->sampler;
    }
    SDL_zeroa(textures);
    for (i = 0; i < SDL_arraysize(textures); ++i) {
        textures[i].texture = resources->textures[(i / MAX_WRITE_TEXTURES) * NUM_TEXTURES + MAX_SAMPLERS + MAX_READONLY_TEXTURES + (i % MAX_WRITE_TEXTURES)];
    }
    SDL_zeroa(buffers);
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        buffers[i].buffer = resources->buffers[(i / MAX_WRITE_BUFFERS) * NUM_BUFFERS + MAX_READONLY_BUFFERS + (i % MAX_WRITE_BUFFERS)];
    }

    SDL_zero(target);
    target.texture = resources->target;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_zero(info);
    info.color_target_infos = &target;
    info.num_color_targets = 1;
    info.readwrite_vertex_storage_texture_bindings = textures;
    info.num_readwrite_vertex_storage_texture_bindings = MAX_WRITE_TEXTURES;
    info.readwrite_vertex_storage_buffer_bindings = buffers;
    info.num_readwrite_vertex_storage_buffer_bindings = MAX_WRITE_BUFFERS;
    info.readwrite_fragment_storage_texture_bindings = textures + MAX_WRITE_TEXTURES;
    info.num_readwrite_fragment_storage_texture_bindings = MAX_WRITE_TEXTURES;
    info.readwrite_fragment_storage_buffer_bindings = buffers + MAX_WRITE_BUFFERS;
    info.num_readwrite_fragment_storage_buffer_bindings = MAX_WRITE_BUFFERS;

    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    render_pass = SDL_BeginGPURenderPass2(command_buffer, &info);
    REQUIRE(render_pass != NULL);
    SDL_BindGPUGraphicsPipeline(render_pass, pipeline);
    SDL_BindGPUVertexSamplers(render_pass, 0, samplers, MAX_SAMPLERS);
    SDL_BindGPUVertexStorageTextures(render_pass, 0, resources->textures + MAX_SAMPLERS, MAX_READONLY_TEXTURES);
    SDL_BindGPUVertexStorageBuffers(render_pass, 0, resources->buffers, MAX_READONLY_BUFFERS);
    SDL_BindGPUFragmentSamplers(render_pass, 0, samplers + MAX_SAMPLERS, MAX_SAMPLERS);
    SDL_BindGPUFragmentStorageTextures(render_pass, 0, resources->textures + NUM_TEXTURES + MAX_SAMPLERS, MAX_READONLY_TEXTURES);
    SDL_BindGPUFragmentStorageBuffers(render_pass, 0, resources->buffers + NUM_BUFFERS, MAX_READONLY_BUFFERS);
    SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
}

/* Checks that a set has these types of descriptors, starting with binding 0 */
static void CheckBindings(const FakeObject *set, const VkDescriptorType *types, Uint32 num_types)
{
    Uint32 i, j;

    REQUIRE(set != NULL);
    CHECK_INT(set->num_bindings, num_types);
    for (i = 0; i < num_types; ++i) {
        for (j = 0; j < set->num_bindings; ++j) {
            if (set->bindings[j].binding == i) {
                CHECK_INT(set->bindings[j].descriptorType, types[i]);
                break;
            }
        }
        CHECK(j < set->num_bindings);
    }
}

/* The order of the bindings in a set is documented for SDL_CreateGPUShader2() and SDL_CreateGPUComputePipeline() */
static void shader_binding_order(void)
{
    static const VkDescriptorType all_types[] = {
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
    };
    static const VkDescriptorType write_types[] = {
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
    };
    static const VkDescriptorType uniform_types[] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
    };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 vertex_bindings, fragment_bindings;
    SDL_GPUGraphicsPipeline *pipeline;
    const FakeObject *created;
    Resources resources;

    SDL_zero(vertex_bindings);
    vertex_bindings.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    vertex_bindings.num_readwrite_storage_textures = 1;
    vertex_bindings.num_readwrite_storage_buffers = 2;
    SDL_zero(fragment_bindings);
    fragment_bindings.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    fragment_bindings.num_samplers = 2;
    fragment_bindings.num_readonly_storage_textures = 1;
    fragment_bindings.num_readonly_storage_buffers = 2;
    fragment_bindings.num_readwrite_storage_textures = 1;
    fragment_bindings.num_readwrite_storage_buffers = 1;
    fragment_bindings.num_uniform_buffers = 1;
    pipeline = CreatePipeline(device, &vertex_bindings, &fragment_bindings);

    created = FakeLast(VK_OBJECT_TYPE_PIPELINE);
    CHECK_INT(created->num_sets, 4);
    CheckBindings(created->set_layouts[0], write_types, SDL_arraysize(write_types));
    CheckBindings(created->set_layouts[1], NULL, 0);
    CheckBindings(created->set_layouts[2], all_types, SDL_arraysize(all_types));
    CheckBindings(created->set_layouts[3], uniform_types, SDL_arraysize(uniform_types));

    /* The driver reports descriptors that don't fit the sets, and pools that are too small for them */
    CreateResources(device, &resources);
    Draw(device, pipeline, &resources);
    CHECK_INT(fake.num_draws, 1);
    CHECK_INT(fake.num_errors, 0);

    ReleaseResources(device, &resources);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Pipelines share a layout, but only if their shaders have the same bindings */
static void pipelines_with_different_write_bindings(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */
    SDL_GPUGraphicsPipeline *pipeline;
    const FakeObject *created;
    Uint32 kind, count;

    for (kind = 0; kind < 4; ++kind) {
        const Uint32 shader = kind / 2;
        for (count = 1; count <= 3; ++count) {
            SDL_zeroa(bindings);
            bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
            bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            if (kind % 2) {
                bindings[shader].num_readwrite_storage_textures = count;
            } else {
                bindings[shader].num_readwrite_storage_buffers = count;
            }
            pipeline = CreatePipeline(device, &bindings[0], &bindings[1]);
            created = FakeLast(VK_OBJECT_TYPE_PIPELINE);
            CHECK_INT(created->num_sets, 4);
            CHECK_INT(created->set_layouts[0]->num_bindings, (shader == 0) ? count : 0);
            CHECK_INT(created->set_layouts[2]->num_bindings, (shader == 1) ? count : 0);
            SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        }
    }

    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Every descriptor must arrive at the driver when both shaders use all the bindings that they can have */
static void draw_with_all_bindings(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */
    SDL_GPUGraphicsPipeline *pipeline;
    Resources resources;
    Uint32 shader, i;

    SDL_zeroa(bindings);
    bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
    bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    for (shader = 0; shader < 2; ++shader) {
        bindings[shader].num_samplers = MAX_SAMPLERS;
        bindings[shader].num_readonly_storage_textures = MAX_READONLY_TEXTURES;
        bindings[shader].num_readonly_storage_buffers = MAX_READONLY_BUFFERS;
        bindings[shader].num_readwrite_storage_textures = MAX_WRITE_TEXTURES;
        bindings[shader].num_readwrite_storage_buffers = MAX_WRITE_BUFFERS;
        bindings[shader].num_uniform_buffers = MAX_UNIFORM_BUFFERS;
    }
    pipeline = CreatePipeline(device, &bindings[0], &bindings[1]);
    CreateResources(device, &resources);
    Draw(device, pipeline, &resources);
    CHECK_INT(fake.num_draws, 1);

    for (shader = 0; shader < 2; ++shader) {
        const FakeObject *set = fake.bound_sets[shader * 2];
        const FakeObject *uniforms = fake.bound_sets[shader * 2 + 1];
        Uint32 texture = shader * NUM_TEXTURES;
        Uint32 buffer = shader * NUM_BUFFERS;

        REQUIRE(set != NULL && uniforms != NULL);
        CHECK_INT(set->num_bindings, NUM_TEXTURES + NUM_BUFFERS);
        for (i = 0; i < set->num_bindings; ++i) {
            if (set->bindings[i].descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
                CHECK(FAKE_HANDLE(set->buffer_infos[i].buffer) == FAKE_HANDLE(resources.vk_buffers[buffer]));
                ++buffer;
            } else {
                const FakeObject *view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(set->image_infos[i].imageView));
                CHECK(view && FAKE_HANDLE(view->image) == FAKE_HANDLE(resources.images[texture]));
                ++texture;
            }
        }
        CHECK_INT(uniforms->num_bindings, MAX_UNIFORM_BUFFERS);
        for (i = 0; i < uniforms->num_bindings; ++i) {
            CHECK(uniforms->buffer_infos[i].buffer != VK_NULL_HANDLE);
        }
    }
    CHECK_INT(fake.num_errors, 0);

    ReleaseResources(device, &resources);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

static SDL_GPUTexture *CreateMultisampledTexture(SDL_GPUDevice *device)
{
    SDL_GPUTextureCreateInfo info;

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_4;
    return SDL_CreateGPUTexture(device, &info);
}

/* Checks which images the last render pass had as its attachments */
static void CheckAttachments(const FakeObject *const *images, Uint32 num_images)
{
    Uint32 i;

    REQUIRE(fake.framebuffer != NULL);
    CHECK_INT(fake.framebuffer->num_attachments, num_images);
    for (i = 0; i < num_images && i < fake.framebuffer->num_attachments; ++i) {
        const FakeObject *view = FakeFind(VK_OBJECT_TYPE_IMAGE_VIEW, FAKE_HANDLE(fake.framebuffer->attachments[i]));
        CHECK(view && FAKE_HANDLE(view->image) == FAKE_HANDLE(images[i]));
    }
}

static void RenderToTargets(SDL_GPUDevice *device, const SDL_GPUColorTargetInfo *targets, Uint32 num_targets)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *render_pass;

    REQUIRE(command_buffer != NULL);
    fake.framebuffer = NULL;
    render_pass = SDL_BeginGPURenderPass(command_buffer, targets, num_targets, NULL);
    REQUIRE(render_pass != NULL);
    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
}

/* The resolve texture is documented to be ignored if the store op doesn't resolve */
static void unused_resolve_texture(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *texture, *resolve_texture, *sampled_texture;
    const FakeObject *images[2];
    SDL_GPUColorTargetInfo target;

    texture = CreateMultisampledTexture(device);
    images[0] = FakeLast(VK_OBJECT_TYPE_IMAGE);
    resolve_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    images[1] = FakeLast(VK_OBJECT_TYPE_IMAGE);
    sampled_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    REQUIRE(texture != NULL && resolve_texture != NULL && sampled_texture != NULL);

    SDL_zero(target);
    target.texture = texture;
    target.resolve_texture = resolve_texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    RenderToTargets(device, &target, 1);
    CheckAttachments(images, 1);

    target.load_op = SDL_GPU_LOADOP_LOAD;
    target.store_op = SDL_GPU_STOREOP_RESOLVE;
    RenderToTargets(device, &target, 1);
    CheckAttachments(images, 2);

    target.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    RenderToTargets(device, &target, 1);
    CheckAttachments(images, 2);

    /* This one could not be resolved to */
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.resolve_texture = sampled_texture;
    RenderToTargets(device, &target, 1);
    CheckAttachments(images, 1);

    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTexture(device, resolve_texture);
    SDL_ReleaseGPUTexture(device, sampled_texture);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Two render passes with the same textures, of which the second one resolves the other color target */
static void resolve_another_color_target(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTexture *textures[2], *resolve_texture;
    const FakeObject *images[3];
    const FakeObject *first, *second, *resolved;
    SDL_GPUColorTargetInfo targets[2];

    textures[0] = CreateMultisampledTexture(device);
    first = FakeLast(VK_OBJECT_TYPE_IMAGE);
    textures[1] = CreateMultisampledTexture(device);
    second = FakeLast(VK_OBJECT_TYPE_IMAGE);
    resolve_texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    resolved = FakeLast(VK_OBJECT_TYPE_IMAGE);
    REQUIRE(textures[0] != NULL && textures[1] != NULL && resolve_texture != NULL);

    SDL_zeroa(targets);
    targets[0].texture = textures[0];
    targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    targets[0].resolve_texture = resolve_texture;
    targets[1].texture = textures[1];
    targets[1].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[1].store_op = SDL_GPU_STOREOP_STORE;
    RenderToTargets(device, targets, 2);
    images[0] = first;
    images[1] = resolved;
    images[2] = second;
    CheckAttachments(images, 3);

    targets[0].store_op = SDL_GPU_STOREOP_STORE;
    targets[0].resolve_texture = NULL;
    targets[1].store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    targets[1].resolve_texture = resolve_texture;
    RenderToTargets(device, targets, 2);
    images[0] = first;
    images[1] = second;
    images[2] = resolved;
    CheckAttachments(images, 3);

    SDL_ReleaseGPUTexture(device, textures[0]);
    SDL_ReleaseGPUTexture(device, textures[1]);
    SDL_ReleaseGPUTexture(device, resolve_texture);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* SDL emulates some formats by reordering the channels when they are sampled. Vulkan can't do that
   for a color target, so such a format must not be reported as one. */
static void formats_reported_as_color_targets(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUColorTargetInfo target;
    int format;

    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_A8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET));
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET));

    for (format = SDL_GPU_TEXTUREFORMAT_INVALID + 1; format <= SDL_GPU_TEXTUREFORMAT_ASTC_12x12_FLOAT; ++format) {
        const int errors = fake.num_errors;

        if (!SDL_GPUTextureSupportsFormat(device, (SDL_GPUTextureFormat)format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)) {
            continue;
        }
        SDL_zero(target);
        target.texture = CreateTexture(device, (SDL_GPUTextureFormat)format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        REQUIRE(target.texture != NULL);
        RenderToTargets(device, &target, 1);
        if (fake.num_errors != errors) {
            printf("SDL_GPUTextureFormat %d can't be a color target\n", format);
            CHECK_INT(fake.num_errors, errors);
        }
        SDL_ReleaseGPUTexture(device, target.texture);
    }

    SDL_DestroyGPUDevice(device);
    SDL_Quit();
}

/* Returns the number of the GPU that SDL chooses */
static int ChooseGPU(VkPhysicalDeviceType type0, int gigabytes0, VkPhysicalDeviceType type1, int gigabytes1, bool low_power)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;
    const char *name;
    int number;

    fake.num_devices = 2;
    fake.device_types[0] = type0;
    fake.device_types[1] = type1;
    fake.device_memory[0] = (VkDeviceSize)gigabytes0 << 30;
    fake.device_memory[1] = (VkDeviceSize)gigabytes1 << 30;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, low_power);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(device != NULL);
    name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device), SDL_PROP_GPU_DEVICE_NAME_STRING, "");
    REQUIRE(SDL_strncmp(name, "Fake GPU ", 9) == 0);
    number = SDL_atoi(name + 9);
    SDL_DestroyGPUDevice(device);
    return number;
}

static void choose_between_two_gpus(void)
{
    const VkPhysicalDeviceType discrete = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    const VkPhysicalDeviceType integrated = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;

    FakeVulkan_Init();

    /* The one with more memory, in any order. Two of the same: the one that the system lists first. */
    CHECK_INT(ChooseGPU(discrete, 8, discrete, 24, false), 1);
    CHECK_INT(ChooseGPU(discrete, 24, discrete, 8, false), 0);
    CHECK_INT(ChooseGPU(discrete, 8, discrete, 8, false), 0);

    /* The type is more important than the memory */
    CHECK_INT(ChooseGPU(discrete, 8, integrated, 24, false), 0);
    CHECK_INT(ChooseGPU(integrated, 24, discrete, 8, false), 1);
    CHECK_INT(ChooseGPU(discrete, 24, integrated, 8, true), 1);
    CHECK_INT(ChooseGPU(integrated, 8, discrete, 24, true), 0);

    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A pipeline that can't be created must not keep anything alive */
static void failed_graphics_pipeline(void)
{
    static const char *const functions[] = {
        "vkCreateRenderPass",
        "vkCreatePipelineLayout",
        "vkCreateGraphicsPipelines"
    };
    int i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        SDL_GPUDevice *device = CreateDevice();
        SDL_GPUShaderCreateInfo2 bindings[2];
        SDL_GPUShader *vertex_shader, *fragment_shader;
        SDL_GPUGraphicsPipeline *pipeline;

        SDL_zeroa(bindings);
        bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
        bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        vertex_shader = CreateShader(device, &bindings[0]);
        fragment_shader = CreateShader(device, &bindings[1]);
        REQUIRE(vertex_shader != NULL && fragment_shader != NULL);

        printf("%s fails\n", functions[i]);
        fake.failing_function = functions[i];
        CHECK(CreatePipelineWithShaders(device, vertex_shader, fragment_shader) == NULL);
        fake.failing_function = NULL;

        /* The shaders can still be used */
        pipeline = CreatePipelineWithShaders(device, vertex_shader, fragment_shader);
        CHECK(pipeline != NULL);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);

        SDL_ReleaseGPUShader(device, vertex_shader);
        SDL_ReleaseGPUShader(device, fragment_shader);
        SDL_DestroyGPUDevice(device);
        CHECK(FakeLast(VK_OBJECT_TYPE_SHADER_MODULE) == NULL);
        CHECK(FakeLast(VK_OBJECT_TYPE_RENDER_PASS) == NULL);
        CHECK_INT(fake.num_errors, 0);
    }
    SDL_Quit();
}

static SDL_GPUComputePipeline *CreateComputePipeline(SDL_GPUDevice *device, const SDL_GPUComputePipelineCreateInfo *bindings)
{
    SDL_GPUComputePipelineCreateInfo info = *bindings;

    info.code = (const Uint8 *)spirv_code;
    info.code_size = sizeof(spirv_code);
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.threadcount_x = 1;
    info.threadcount_y = 1;
    info.threadcount_z = 1;
    return SDL_CreateGPUComputePipeline(device, &info);
}

/* Each set of a pipeline fails in turn, while the ones before it have been created */
static void failed_descriptor_set_layout(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */
    SDL_GPUComputePipelineCreateInfo compute_bindings;
    SDL_GPUShader *vertex_shader, *fragment_shader;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUComputePipeline *compute_pipeline;
    int i;

    SDL_zeroa(bindings);
    bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
    bindings[0].num_samplers = 1;
    bindings[0].num_uniform_buffers = 1;
    bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    bindings[1].num_samplers = 1;
    bindings[1].num_uniform_buffers = 1;
    vertex_shader = CreateShader(device, &bindings[0]);
    fragment_shader = CreateShader(device, &bindings[1]);
    REQUIRE(vertex_shader != NULL && fragment_shader != NULL);

    SDL_zero(compute_bindings);
    compute_bindings.num_samplers = 1;
    compute_bindings.num_readwrite_storage_buffers = 1;
    compute_bindings.num_uniform_buffers = 1;

    /* A layout that has been created is used again, so that one more can be created each time */
    fake.failing_function = "vkCreateDescriptorSetLayout";
    for (i = 0; i < 4; ++i) {
        fake.failing_after = (i > 0) ? 1 : 0;
        SDL_ClearError();
        CHECK(CreatePipelineWithShaders(device, vertex_shader, fragment_shader) == NULL);
        CHECK(*SDL_GetError() != '\0');
        CHECK_INT(fake.failing_after, 0);
    }
    for (i = 0; i < 3; ++i) {
        fake.failing_after = (i > 0) ? 1 : 0;
        SDL_ClearError();
        CHECK(CreateComputePipeline(device, &compute_bindings) == NULL);
        CHECK(*SDL_GetError() != '\0');
        CHECK_INT(fake.failing_after, 0);
    }
    fake.failing_function = NULL;

    pipeline = CreatePipelineWithShaders(device, vertex_shader, fragment_shader);
    CHECK(pipeline != NULL);
    compute_pipeline = CreateComputePipeline(device, &compute_bindings);
    CHECK(compute_pipeline != NULL);

    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_ReleaseGPUShader(device, vertex_shader);
    SDL_ReleaseGPUShader(device, fragment_shader);
    SDL_DestroyGPUDevice(device);
    CHECK(FakeLast(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT) == NULL);
    CHECK(FakeLast(VK_OBJECT_TYPE_SHADER_MODULE) == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;

/* Memory from malloc() can have any contents, and often looks like valid pointers */
static void *SDLCALL FilledMalloc(size_t size)
{
    void *memory = original_malloc(size);
    if (memory) {
        SDL_memset(memory, 0xa5, size);
    }
    return memory;
}

/* The views of the depth slices are created one after another. If one fails, only the ones before it exist. */
static void failed_3d_color_target(void)
{
    SDL_GPUDevice *device;
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;
    int i;

    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(FilledMalloc, original_calloc, original_realloc, original_free));
    device = CreateDevice();

    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 4;
    info.num_levels = 1;

    fake.failing_function = "vkCreateImageView";
    for (i = 0; i < 4; ++i) {
        fake.failing_after = i;
        CHECK(SDL_CreateGPUTexture(device, &info) == NULL);
        CHECK_INT(fake.num_errors, 0);
        CHECK(FakeLast(VK_OBJECT_TYPE_IMAGE_VIEW) == NULL);
        CHECK(FakeLast(VK_OBJECT_TYPE_IMAGE) == NULL);
    }
    fake.failing_function = NULL;

    texture = SDL_CreateGPUTexture(device, &info);
    CHECK(texture != NULL);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(FakeLast(VK_OBJECT_TYPE_IMAGE_VIEW) == NULL);
    SDL_Quit();
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
}

/* Tries to create a device that needs real hardware */
static SDL_GPUDevice *CreateHardwareDevice(void)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_REQUIRE_HARDWARE_ACCELERATION_BOOLEAN, true);
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}

static void missing_global_function(void)
{
    static const char * const functions[] = {
        "vkCreateInstance",
        "vkEnumerateInstanceExtensionProperties",
        "vkEnumerateInstanceLayerProperties"
    };
    SDL_GPUDevice *device;
    int i, j;

    FakeVulkan_Init();
    for (i = 0; i < 2; ++i) {
        /* The functions that were loaded for another device can't be used either */
        for (j = 0; j < SDL_arraysize(functions); ++j) {
            fake.missing_function = functions[j];
            CHECK(!SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_SPIRV, "vulkan"));
            CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan") == NULL);
            CHECK_INT(fake.libraries_loaded, 0);
        }
        fake.missing_function = NULL;
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
        CHECK(device != NULL);
        SDL_DestroyGPUDevice(device);
        CHECK_INT(fake.libraries_loaded, 0);
    }
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void failed_device_creation(void)
{
    SDL_GPUDevice *device;

    FakeVulkan_Init();

    fake.device_types[0] = VK_PHYSICAL_DEVICE_TYPE_CPU;
    CHECK(CreateHardwareDevice() == NULL);
    CHECK(fake.objects == NULL);
    fake.device_types[0] = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;

    fake.failing_function = "vkCreateDevice";
    CHECK(CreateHardwareDevice() == NULL);
    CHECK(fake.objects == NULL);

    fake.failing_function = "vkCreateInstance";
    CHECK(CreateHardwareDevice() == NULL);
    CHECK(fake.objects == NULL);
    fake.failing_function = NULL;

    device = CreateHardwareDevice();
    CHECK(device != NULL);
    CHECK(FakeLast(VK_OBJECT_TYPE_INSTANCE) != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);

    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A device keeps the Vulkan library loaded for as long as it exists, so that another one can be chosen afterwards */
static void vulkan_library_unloaded(void)
{
    SDL_GPUDevice *device = CreateDevice();

    CHECK_INT(fake.libraries_loaded, 1);
    CHECK(!SDL_Vulkan_LoadLibrary("another-vulkan-library"));
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.libraries_loaded, 0);

    /* The same if there is no device */
    fake.failing_function = "vkCreateDevice";
    CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan") == NULL);
    CHECK_INT(fake.libraries_loaded, 0);
    fake.failing_function = "vkCreateInstance";
    CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan") == NULL);
    CHECK_INT(fake.libraries_loaded, 0);
    fake.failing_function = NULL;

    CHECK(SDL_Vulkan_LoadLibrary("another-vulkan-library"));
    CHECK_INT(fake.libraries_loaded, 1);

    /* The library of the app is the one that a device uses, and it stays loaded */
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    CHECK(device != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.libraries_loaded, 1);
    SDL_Vulkan_UnloadLibrary();
    CHECK_INT(fake.libraries_loaded, 0);

    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* A device creates some uniform buffers in advance */
static void failed_uniform_buffers_of_device(void)
{
    static const int successful_buffers[] = { 0, 1, 7 };
    SDL_GPUDevice *device;
    int i;

    FakeVulkan_Init();
    for (i = 0; i < SDL_arraysize(successful_buffers); ++i) {
        fake.failing_function = "vkCreateBuffer";
        fake.failing_after = successful_buffers[i];
        SDL_ClearError();
        CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan") == NULL);
        CHECK(*SDL_GetError() != '\0');
        CHECK(fake.objects == NULL);
        CHECK_INT(fake.libraries_loaded, 0);
    }
    fake.failing_function = "vkBindBufferMemory";
    fake.failing_after = 0;
    CHECK(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan") == NULL);
    CHECK(fake.objects == NULL);
    fake.failing_function = NULL;

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    CHECK(device != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Pushes uniform data until the uniform buffers that the device has created in advance are used up */
static void UseUpUniformBuffers(SDL_GPUCommandBuffer *command_buffer)
{
    static const Uint8 data[4096];
    const FakeObject *last = FakeLast(VK_OBJECT_TYPE_BUFFER);
    int i;

    for (i = 0; i < 10000 && FakeLast(VK_OBJECT_TYPE_BUFFER) == last; ++i) {
        SDL_PushGPUVertexUniformData(command_buffer, 0, data, sizeof(data));
    }
    REQUIRE(FakeLast(VK_OBJECT_TYPE_BUFFER) != last);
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

static SDL_GPUGraphicsPipeline *CreatePipelineWithUniforms(SDL_GPUDevice *device)
{
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */

    SDL_zeroa(bindings);
    bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
    bindings[0].num_uniform_buffers = 1;
    bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    bindings[1].num_uniform_buffers = 1;
    return CreatePipeline(device, &bindings[0], &bindings[1]);
}

/* There is no way to return an error for uniform data. It must still be possible to go on. */
static void no_uniform_buffer_for_data(void)
{
    static const Uint8 data[4096];
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipeline *pipeline = CreatePipelineWithUniforms(device);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *render_pass;
    int i, draws;

    REQUIRE(texture != NULL && command_buffer != NULL);
    render_pass = BeginRenderPass(command_buffer, texture);
    SDL_BindGPUGraphicsPipeline(render_pass, pipeline);
    UseUpUniformBuffers(command_buffer);

    /* The new buffer has room for some more data, and then the next one can't be created */
    fake.failing_function = "vkCreateBuffer";
    SDL_ClearError();
    for (i = 0; i < 20; ++i) {
        SDL_PushGPUVertexUniformData(command_buffer, 0, data, sizeof(data));
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    }
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(fake.num_errors, 0);

    /* The same for buffers that have never been used in this command buffer */
    SDL_PushGPUVertexUniformData(command_buffer, 3, data, sizeof(data));
    SDL_PushGPUFragmentUniformData(command_buffer, 3, data, sizeof(data));
    SDL_PushGPUComputeUniformData(command_buffer, 3, data, sizeof(data));
    fake.failing_function = NULL;

    draws = fake.num_draws;
    SDL_PushGPUVertexUniformData(command_buffer, 0, data, sizeof(data));
    SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    CHECK_INT(fake.num_draws, draws + 1);
    REQUIRE(fake.bound_sets[1] != NULL && fake.bound_sets[3] != NULL);
    CHECK(FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(fake.bound_sets[1]->buffer_infos[0].buffer)) != NULL);
    CHECK(FakeFind(VK_OBJECT_TYPE_BUFFER, FAKE_HANDLE(fake.bound_sets[3]->buffer_infos[0].buffer)) != NULL);

    SDL_EndGPURenderPass(render_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Draws and dispatches once with pipelines that have uniform buffers */
static void DrawAndDispatch(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline, SDL_GPUComputePipeline *compute_pipeline, SDL_GPUTexture *texture)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPURenderPass *render_pass;
    SDL_GPUComputePass *compute_pass;

    REQUIRE(command_buffer != NULL);
    render_pass = BeginRenderPass(command_buffer, texture);
    SDL_BindGPUGraphicsPipeline(render_pass, pipeline);
    SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(render_pass);

    compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
    SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    SDL_EndGPUComputePass(compute_pass);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
}

/* A pipeline takes the uniform buffers that no data was pushed for */
static void no_uniform_buffer_for_pipeline(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUGraphicsPipeline *pipeline = CreatePipelineWithUniforms(device);
    SDL_GPUTexture *texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUComputePipeline *compute_pipeline;
    int draws, dispatches;

    SDL_zero(bindings);
    bindings.num_uniform_buffers = 1;
    compute_pipeline = CreateComputePipeline(device, &bindings);
    REQUIRE(texture != NULL && command_buffer != NULL && compute_pipeline != NULL);
    UseUpUniformBuffers(command_buffer);

    fake.failing_function = "vkCreateBuffer";
    SDL_ClearError();
    DrawAndDispatch(device, pipeline, compute_pipeline, texture);
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(fake.num_errors, 0);
    fake.failing_function = NULL;

    draws = fake.num_draws;
    dispatches = fake.num_dispatches;
    DrawAndDispatch(device, pipeline, compute_pipeline, texture);
    CHECK_INT(fake.num_draws, draws + 1);
    CHECK_INT(fake.num_dispatches, dispatches + 1);

    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static int allocations_left; /* until allocations fail, or a negative number if they don't */
static bool allocations_recover; /* only one of them fails */
static bool allocation_failed;
static int num_allocations; /* that weren't freed yet */

static bool AllocationFails(void)
{
    if (allocations_left > 0) {
        --allocations_left;
    } else if (allocations_left == 0) {
        if (allocations_recover) {
            allocations_left = -1;
        }
        allocation_failed = true;
        return true;
    }
    return false;
}

static void *SDLCALL FailingMalloc(size_t size)
{
    void *memory = AllocationFails() ? NULL : FilledMalloc(size);
    if (memory) {
        ++num_allocations;
    }
    return memory;
}

static void *SDLCALL FailingCalloc(size_t count, size_t size)
{
    void *memory = AllocationFails() ? NULL : original_calloc(count, size);
    if (memory) {
        ++num_allocations;
    }
    return memory;
}

static void *SDLCALL FailingRealloc(void *memory, size_t size)
{
    void *new_memory = AllocationFails() ? NULL : original_realloc(memory, size);
    if (new_memory && !memory) {
        ++num_allocations;
    }
    return new_memory;
}

static void SDLCALL CountingFree(void *memory)
{
    if (memory) {
        --num_allocations;
    }
    original_free(memory);
}

static void InstallFailingAllocator(void)
{
    allocations_left = -1;
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(FailingMalloc, FailingCalloc, FailingRealloc, CountingFree));
}

static void UninstallFailingAllocator(void)
{
    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
}

/* Calls a function with one more successful allocation each time, until it doesn't run out of memory
   anymore. First only one allocation fails, and then all the ones after it do too. */
static void RunOutOfMemory(void (*function)(SDL_GPUDevice *device), SDL_GPUDevice *device)
{
    int recover, count;

    for (recover = 1; recover >= 0; --recover) {
        for (count = 0; count < 10000; ++count) {
            allocation_failed = false;
            allocations_recover = (recover != 0);
            allocations_left = count;
            function(device);
            allocations_left = -1;
            CHECK_INT(fake.num_errors, 0);
            if (!allocation_failed) {
                break;
            }
        }
        CHECK(count > 0);
        CHECK(!allocation_failed);
    }
}

static void CreateBuffers(SDL_GPUDevice *device)
{
    SDL_GPUBufferCreateInfo info;
    SDL_GPUTransferBufferCreateInfo transfer_info;
    SDL_GPUBuffer *buffer, *large_buffer;
    SDL_GPUTransferBuffer *transfer_buffer;
    void *data = NULL;

    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    info.size = 256;
    buffer = SDL_CreateGPUBuffer(device, &info);
    CHECK(buffer != NULL || allocation_failed);
    info.size = 3 * 1024 * 1024; /* gets memory of its own */
    large_buffer = SDL_CreateGPUBuffer(device, &info);
    CHECK(large_buffer != NULL || allocation_failed);

    SDL_zero(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = 256;
    transfer_buffer = SDL_CreateGPUTransferBuffer(device, &transfer_info);
    CHECK(transfer_buffer != NULL || allocation_failed);
    if (transfer_buffer) {
        data = SDL_MapGPUTransferBuffer(device, transfer_buffer, false);
        REQUIRE(data != NULL);
        SDL_memset(data, 0, transfer_info.size);
        SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    }

    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUBuffer(device, large_buffer);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    CHECK(SDL_WaitForGPUIdle(device)); /* destroys them */
}

/* The allocations that fail can also be the ones for the memory that becomes free */
static void DestroyBuffers(SDL_GPUDevice *device)
{
    const int count = allocations_left;
    SDL_GPUBuffer *buffers[8];
    int i;

    allocations_left = -1;
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX);
        REQUIRE(buffers[i] != NULL);
    }
    for (i = 0; i < SDL_arraysize(buffers); i += 2) {
        SDL_ReleaseGPUBuffer(device, buffers[i]);
    }
    allocations_left = count;
    CHECK(SDL_WaitForGPUIdle(device));

    allocations_left = -1;
    for (i = 1; i < SDL_arraysize(buffers); i += 2) {
        SDL_ReleaseGPUBuffer(device, buffers[i]);
    }
    CHECK(SDL_WaitForGPUIdle(device));
}

static void out_of_memory_buffers(void)
{
    SDL_GPUDevice *device;

    InstallFailingAllocator();
    device = CreateDevice();
    RunOutOfMemory(CreateBuffers, device);
    RunOutOfMemory(DestroyBuffers, device);
    CreateBuffers(device);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

static void CreateAndDestroyDevice(SDL_GPUDevice *unused)
{
    SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");

    (void)unused;
    allocations_left = -1;
    CHECK(device != NULL || allocation_failed);
    if (device) {
        CreateBuffers(device);
        SDL_DestroyGPUDevice(device);
    }
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.libraries_loaded, 0);
}

static void out_of_memory_device(void)
{
    InstallFailingAllocator();
    FakeVulkan_Init();
    RunOutOfMemory(CreateAndDestroyDevice, NULL);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* Uses more command buffers at once than the device has prepared anything for */
static void UseCommandBuffers(SDL_GPUDevice *unused)
{
    static const Uint8 data[16];
    const int count = allocations_left;
    SDL_GPUCommandBuffer *command_buffers[20];
    SDL_GPUDevice *device;
    Uint32 slot;
    int i;

    (void)unused;
    allocations_left = -1;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    allocations_left = count;

    for (i = 0; i < SDL_arraysize(command_buffers); ++i) {
        command_buffers[i] = SDL_AcquireGPUCommandBuffer(device);
        CHECK(command_buffers[i] != NULL || allocation_failed);
        for (slot = 0; command_buffers[i] && slot < 2; ++slot) {
            SDL_PushGPUVertexUniformData(command_buffers[i], slot, data, sizeof(data));
        }
    }
    fake.busy = true;
    for (i = 0; i < SDL_arraysize(command_buffers); ++i) {
        if (command_buffers[i]) {
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[i]) || allocation_failed);
        }
    }
    CHECK(SDL_WaitForGPUIdle(device));
    fake.busy = false;

    allocations_left = -1;
    for (i = 0; i < 2; ++i) {
        command_buffers[i] = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffers[i] != NULL);
        SDL_PushGPUVertexUniformData(command_buffers[i], 0, data, sizeof(data));
    }
    for (i = 0; i < 2; ++i) {
        CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[i]));
    }
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
}

static void out_of_memory_command_buffers(void)
{
    InstallFailingAllocator();
    FakeVulkan_Init();
    RunOutOfMemory(UseCommandBuffers, NULL);
    SDL_Quit();
    UninstallFailingAllocator();
}

static void CreateTextures(SDL_GPUDevice *device)
{
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *textures[3];
    int i;

    /* An array with mipmaps, a volume of which every slice is a color target, and a depth texture */
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 4;
    info.height = 4;
    info.layer_count_or_depth = 2;
    info.num_levels = 2;
    textures[0] = SDL_CreateGPUTexture(device, &info);
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.layer_count_or_depth = 4;
    info.num_levels = 1;
    textures[1] = SDL_CreateGPUTexture(device, &info);
    textures[2] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);

    for (i = 0; i < SDL_arraysize(textures); ++i) {
        CHECK(textures[i] != NULL || allocation_failed);
        SDL_ReleaseGPUTexture(device, textures[i]);
    }
    allocations_left = -1;
    CHECK(SDL_WaitForGPUIdle(device)); /* destroys them */
}

/* Writes to a texture and a buffer again and again, and each time to a new one */
static void CycleResources(SDL_GPUDevice *device)
{
    const int count = allocations_left;
    SDL_GPUStorageTextureReadWriteBinding texture_binding;
    SDL_GPUStorageBufferReadWriteBinding buffer_binding;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPUComputePass *compute_pass;
    int i;

    allocations_left = -1;
    SDL_zero(texture_binding);
    texture_binding.texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    texture_binding.cycle = true;
    SDL_zero(buffer_binding);
    buffer_binding.buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
    buffer_binding.cycle = true;
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(texture_binding.texture != NULL && buffer_binding.buffer != NULL && command_buffer != NULL);
    allocations_left = count;

    for (i = 0; i < 4; ++i) {
        compute_pass = SDL_BeginGPUComputePass(command_buffer, &texture_binding, 1, &buffer_binding, 1);
        REQUIRE(compute_pass != NULL);
        SDL_EndGPUComputePass(compute_pass);
    }

    allocations_left = -1;
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    SDL_ReleaseGPUTexture(device, texture_binding.texture);
    SDL_ReleaseGPUBuffer(device, buffer_binding.buffer);
    CHECK(SDL_WaitForGPUIdle(device));
}

static void out_of_memory_textures(void)
{
    SDL_GPUDevice *device;

    InstallFailingAllocator();
    device = CreateDevice();
    RunOutOfMemory(CreateTextures, device);
    RunOutOfMemory(CycleResources, device);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);

    /* The first texture also needs the first command buffer */
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    fake.failing_function = "vkCreateCommandPool";
    CHECK(CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER) == NULL);
    fake.failing_function = NULL;
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);

    SDL_Quit();
    UninstallFailingAllocator();
}

/* Uses a new device each time, because it keeps the layouts of its pipelines */
static void CreatePipelines(SDL_GPUDevice *unused)
{
    const int count = allocations_left;
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */
    SDL_GPUComputePipelineCreateInfo compute_bindings;
    SDL_GPUDevice *device;
    SDL_GPUSampler *sampler;
    SDL_GPUShader *shaders[2];
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUComputePipeline *compute_pipeline;
    int i;

    (void)unused;
    allocations_left = -1;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    allocations_left = count;

    SDL_zero(sampler_info);
    sampler = SDL_CreateGPUSampler(device, &sampler_info);
    CHECK(sampler != NULL || allocation_failed);
    SDL_ReleaseGPUSampler(device, sampler);

    SDL_zeroa(bindings);
    bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
    bindings[0].num_uniform_buffers = 1;
    bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    bindings[1].num_samplers = 1;
    for (i = 0; i < SDL_arraysize(shaders); ++i) {
        shaders[i] = CreateShader(device, &bindings[i]);
        CHECK(shaders[i] != NULL || allocation_failed);
    }
    if (shaders[0] && shaders[1]) {
        pipeline = CreatePipelineWithShaders(device, shaders[0], shaders[1]);
        CHECK(pipeline != NULL || allocation_failed);
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    }
    for (i = 0; i < SDL_arraysize(shaders); ++i) {
        SDL_ReleaseGPUShader(device, shaders[i]);
    }

    SDL_zero(compute_bindings);
    compute_bindings.num_readwrite_storage_buffers = 1;
    compute_pipeline = CreateComputePipeline(device, &compute_bindings);
    CHECK(compute_pipeline != NULL || allocation_failed);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);

    allocations_left = -1;
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
}

static void out_of_memory_pipelines(void)
{
    InstallFailingAllocator();
    FakeVulkan_Init();
    RunOutOfMemory(CreatePipelines, NULL);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* Draws and dispatches in a new device, which has no render pass, framebuffer and descriptor sets yet */
static void DrawInNewDevice(SDL_GPUDevice *unused)
{
    const int count = allocations_left;
    const char *failing_function = fake.failing_function;
    SDL_GPUComputePipelineCreateInfo bindings;
    SDL_GPUDevice *device;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUComputePipeline *compute_pipeline;
    SDL_GPUTexture *texture;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPURenderPass *render_pass;
    SDL_GPUComputePass *compute_pass;
    int i, draws, dispatches;

    (void)unused;
    allocations_left = -1;
    fake.failing_function = NULL;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    pipeline = CreatePipelineWithUniforms(device);
    SDL_zero(bindings);
    bindings.num_uniform_buffers = 1;
    compute_pipeline = CreateComputePipeline(device, &bindings);
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(pipeline != NULL && compute_pipeline != NULL && texture != NULL && command_buffer != NULL);

    draws = fake.num_draws;
    dispatches = fake.num_dispatches;
    SDL_ClearError();
    allocations_left = count;
    fake.failing_function = failing_function;

    render_pass = BeginRenderPass(command_buffer, texture);
    SDL_BindGPUGraphicsPipeline(render_pass, pipeline);
    for (i = 0; i < 3; ++i) {
        SDL_DrawGPUPrimitives(render_pass, 3, 1, 0, 0);
    }
    SDL_EndGPURenderPass(render_pass);

    compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_BindGPUComputePipeline(compute_pass, compute_pipeline);
    for (i = 0; i < 3; ++i) {
        SDL_DispatchGPUCompute(compute_pass, 1, 1, 1);
    }
    SDL_EndGPUComputePass(compute_pass);

    allocations_left = -1;
    fake.failing_function = NULL;
    if (*SDL_GetError() == '\0') {
        CHECK_INT(fake.num_draws, draws + 3);
        CHECK_INT(fake.num_dispatches, dispatches + 3);
    }
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));

    /* The next frame is complete */
    draws = fake.num_draws;
    dispatches = fake.num_dispatches;
    DrawAndDispatch(device, pipeline, compute_pipeline, texture);
    CHECK_INT(fake.num_draws, draws + 1);
    CHECK_INT(fake.num_dispatches, dispatches + 1);

    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
}

static void out_of_memory_draw(void)
{
    InstallFailingAllocator();
    FakeVulkan_Init();
    RunOutOfMemory(DrawInNewDevice, NULL);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* The same if it is not SDL but the driver that has no memory */
static void vulkan_errors_during_draw(void)
{
    static const char *functions[] = { "vkCreateRenderPass", "vkCreateFramebuffer", "vkCreateDescriptorPool", "vkAllocateDescriptorSets" };
    int i, after;

    allocations_left = -1;
    FakeVulkan_Init();
    for (i = 0; i < SDL_arraysize(functions); ++i) {
        for (after = 0; after < 7; ++after) { /* there are 7 descriptor sets */
            fake.failing_function = functions[i];
            fake.failing_after = after;
            DrawInNewDevice(NULL);
            if (after == 0) {
                CHECK(SDL_strstr(SDL_GetError(), functions[i]) != NULL);
            }
        }
    }
    SDL_Quit();
}

/* Puts three buffers into a block of memory and releases the one in the middle first. If there is no
   memory at that time, its space can't be used again, and the free space around it stays separate. */
static void UseMemoryBlock(bool no_memory)
{
    SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *buffers[3];
    SDL_GPUBuffer *buffer;
    const FakeObject *block = NULL;
    int i;

    REQUIRE(device != NULL);
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    info.size = 4 * 1024 * 1024; /* too large for the block that has the uniform buffers */
    for (i = 0; i < SDL_arraysize(buffers); ++i) {
        buffers[i] = SDL_CreateGPUBuffer(device, &info);
        REQUIRE(buffers[i] != NULL);
        if (i == 0) {
            block = FakeLast(VK_OBJECT_TYPE_DEVICE_MEMORY);
        }
        CHECK(FakeLast(VK_OBJECT_TYPE_DEVICE_MEMORY) == block);
    }

    allocations_recover = false;
    allocations_left = no_memory ? 0 : -1;
    SDL_ReleaseGPUBuffer(device, buffers[1]);
    CHECK(SDL_WaitForGPUIdle(device));
    allocations_left = -1;
    SDL_ReleaseGPUBuffer(device, buffers[0]);
    SDL_ReleaseGPUBuffer(device, buffers[2]);
    CHECK(SDL_WaitForGPUIdle(device));

    /* The block is empty now and this frees it */
    CHECK(SDL_SubmitGPUCommandBuffer(SDL_AcquireGPUCommandBuffer(device)));
    CHECK(FakeLast(VK_OBJECT_TYPE_DEVICE_MEMORY) != block);

    buffer = SDL_CreateGPUBuffer(device, &info);
    CHECK(buffer != NULL);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
}

static void memory_block_with_gap(void)
{
    int allocations;

    InstallFailingAllocator();
    FakeVulkan_Init();
    UseMemoryBlock(false); /* this also allocates what SDL keeps, like the error message */
    UseMemoryBlock(true);
    allocations = num_allocations;
    UseMemoryBlock(false);
    CHECK_INT(num_allocations, allocations);
    UseMemoryBlock(true);
    CHECK_INT(num_allocations, allocations);
    SDL_Quit();
    UninstallFailingAllocator();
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

/* A framebuffer must not stay in the cache when one of its views is destroyed, because a new view can
   get the same handle. There is no need for memory to remove it. */
static void framebuffers_of_released_texture(void)
{
    SDL_GPUDevice *device;
    SDL_GPUTexture *textures[12];
    SDL_GPUColorTargetInfo targets[2];
    int i, no_memory;

    InstallFailingAllocator();
    device = CreateDevice();
    SDL_zeroa(targets);
    for (i = 0; i < SDL_arraysize(targets); ++i) {
        targets[i].load_op = SDL_GPU_LOADOP_CLEAR;
        targets[i].store_op = SDL_GPU_STOREOP_STORE;
    }

    for (no_memory = 0; no_memory < 2; ++no_memory) {
        for (i = 0; i < SDL_arraysize(textures); ++i) {
            textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
            REQUIRE(textures[i] != NULL);
        }

        /* The first texture is in all of the framebuffers but one */
        targets[0].texture = textures[1];
        RenderToTargets(device, targets, 1);
        targets[0].texture = textures[0];
        for (i = 1; i < SDL_arraysize(textures); ++i) {
            targets[1].texture = textures[i];
            RenderToTargets(device, targets, 2);
        }
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_FRAMEBUFFER), SDL_arraysize(textures));

        allocations_recover = false;
        allocations_left = no_memory ? 0 : -1;
        SDL_ReleaseGPUTexture(device, textures[0]);
        CHECK(SDL_WaitForGPUIdle(device));
        allocations_left = -1;
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_FRAMEBUFFER), 1);

        for (i = 1; i < SDL_arraysize(textures); ++i) {
            SDL_ReleaseGPUTexture(device, textures[i]);
        }
        CHECK(SDL_WaitForGPUIdle(device));
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_FRAMEBUFFER), 0);
    }

    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* A command buffer keeps lists of what it uses. This is more than a new one has room for. */
#define NUM_USED 6

/* Everything that a command buffer can use */
typedef struct UsedResources
{
    SDL_GPUTexture *targets[NUM_USED];
    SDL_GPUTexture *textures[NUM_USED];
    SDL_GPUSampler *samplers[NUM_USED];
    SDL_GPUBuffer *vertex_buffers[NUM_USED];
    SDL_GPUBuffer *storage_buffers[NUM_USED];
    SDL_GPUGraphicsPipeline *pipelines[NUM_USED];
    SDL_GPUComputePipeline *compute_pipelines[NUM_USED];
} UsedResources;

static const struct
{
    VkObjectType type;
    int count; /* in UsedResources */
} used_objects[] = {
    { VK_OBJECT_TYPE_IMAGE, 2 * NUM_USED },
    { VK_OBJECT_TYPE_SAMPLER, NUM_USED },
    { VK_OBJECT_TYPE_BUFFER, 2 * NUM_USED },
    { VK_OBJECT_TYPE_PIPELINE, 2 * NUM_USED },
    { VK_OBJECT_TYPE_FRAMEBUFFER, NUM_USED },
};

static void CreateUsedResources(SDL_GPUDevice *device, UsedResources *used)
{
    SDL_GPUShaderCreateInfo2 bindings[2]; /* vertex shader, fragment shader */
    SDL_GPUComputePipelineCreateInfo compute_bindings;
    SDL_GPUSamplerCreateInfo sampler_info;
    SDL_GPUColorTargetInfo target;
    int i;

    SDL_zeroa(bindings);
    bindings[0].stage = SDL_GPU_SHADERSTAGE_VERTEX;
    bindings[1].stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    bindings[1].num_samplers = 1;
    SDL_zero(compute_bindings);
    compute_bindings.num_readwrite_storage_buffers = 1;
    SDL_zero(sampler_info);
    SDL_zero(target);
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    for (i = 0; i < NUM_USED; ++i) {
        used->targets[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        used->textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        used->samplers[i] = SDL_CreateGPUSampler(device, &sampler_info);
        used->vertex_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX);
        used->storage_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
        used->pipelines[i] = CreatePipeline(device, &bindings[0], &bindings[1]);
        used->compute_pipelines[i] = CreateComputePipeline(device, &compute_bindings);
        REQUIRE(used->targets[i] && used->textures[i] && used->samplers[i] && used->vertex_buffers[i] && used->storage_buffers[i] && used->compute_pipelines[i]);

        /* This creates the framebuffer */
        target.texture = used->targets[i];
        RenderToTargets(device, &target, 1);
    }
}

static void ReleaseUsedResources(SDL_GPUDevice *device, UsedResources *used)
{
    int i;
    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUTexture(device, used->targets[i]);
        SDL_ReleaseGPUTexture(device, used->textures[i]);
        SDL_ReleaseGPUSampler(device, used->samplers[i]);
        SDL_ReleaseGPUBuffer(device, used->vertex_buffers[i]);
        SDL_ReleaseGPUBuffer(device, used->storage_buffers[i]);
        SDL_ReleaseGPUGraphicsPipeline(device, used->pipelines[i]);
        SDL_ReleaseGPUComputePipeline(device, used->compute_pipelines[i]);
    }
}

/* Writes to a buffer in a compute pass */
static void WriteBuffer(SDL_GPUCommandBuffer *command_buffer, SDL_GPUBuffer *buffer, bool cycle, SDL_GPUComputePipeline *pipeline)
{
    SDL_GPUStorageBufferReadWriteBinding binding;
    SDL_GPUComputePass *compute_pass;

    SDL_zero(binding);
    binding.buffer = buffer;
    binding.cycle = cycle;
    compute_pass = SDL_BeginGPUComputePass(command_buffer, NULL, 0, &binding, 1);
    REQUIRE(compute_pass != NULL);
    if (pipeline) {
        SDL_BindGPUComputePipeline(compute_pass, pipeline);
    }
    SDL_EndGPUComputePass(compute_pass);
}

static void WriteTexture(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture, bool cycle)
{
    SDL_GPUStorageTextureReadWriteBinding binding;
    SDL_GPUComputePass *compute_pass;

    SDL_zero(binding);
    binding.texture = texture;
    binding.cycle = cycle;
    compute_pass = SDL_BeginGPUComputePass(command_buffer, &binding, 1, NULL, 0);
    REQUIRE(compute_pass != NULL);
    SDL_EndGPUComputePass(compute_pass);
}

static void SubmitEmptyCommandBuffer(SDL_GPUDevice *device)
{
    SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
}

static void FailAllAllocations(bool fail)
{
    allocations_recover = false;
    allocations_left = fail ? 0 : -1;
}

static void UseResources(SDL_GPUCommandBuffer *command_buffer, const UsedResources *used)
{
    SDL_GPURenderPass *render_pass;
    SDL_GPUTextureSamplerBinding sampler_binding;
    SDL_GPUBufferBinding buffer_binding;
    int i;

    for (i = 0; i < NUM_USED; ++i) {
        SDL_zero(sampler_binding);
        sampler_binding.texture = used->textures[i];
        sampler_binding.sampler = used->samplers[i];
        SDL_zero(buffer_binding);
        buffer_binding.buffer = used->vertex_buffers[i];
        render_pass = BeginRenderPass(command_buffer, used->targets[i]);
        SDL_BindGPUGraphicsPipeline(render_pass, used->pipelines[i]);
        SDL_BindGPUFragmentSamplers(render_pass, 0, &sampler_binding, 1);
        SDL_BindGPUVertexBuffers(render_pass, 0, &buffer_binding, 1);
        SDL_EndGPURenderPass(render_pass);
        WriteBuffer(command_buffer, used->storage_buffers[i], false, used->compute_pipelines[i]);
    }
}

/* What was released must exist until the command buffer that uses it is done, even if there is no memory
   to remember that it is used */
static void released_resources_without_memory(void)
{
    static const Uint8 data[16];
    UsedResources used;
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *command_buffer;
    int counts[SDL_arraysize(used_objects)];
    int i, cancel;

    InstallFailingAllocator();
    device = CreateDevice();
    for (cancel = 0; cancel < 2; ++cancel) {
        CreateUsedResources(device, &used);
        CHECK(SDL_WaitForGPUIdle(device));
        for (i = 0; i < SDL_arraysize(used_objects); ++i) {
            counts[i] = CountObjects(used_objects[i].type);
        }

        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        FailAllAllocations(true);
        UseResources(command_buffer, &used);
        /* The command buffer couldn't give back the last of these uniform buffers */
        for (i = 0; i < 4; ++i) {
            SDL_PushGPUVertexUniformData(command_buffer, i, data, sizeof(data));
            SDL_PushGPUFragmentUniformData(command_buffer, i, data, sizeof(data));
        }
        FailAllAllocations(false);

        ReleaseUsedResources(device, &used);
        SubmitEmptyCommandBuffer(device);
        CHECK(SDL_WaitForGPUIdle(device));
        for (i = 0; i < SDL_arraysize(used_objects); ++i) {
            CHECK_INT(CountObjects(used_objects[i].type), counts[i]);
        }

        if (cancel) {
            CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
        } else {
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        }
        CHECK(SDL_WaitForGPUIdle(device));
        for (i = 0; i < SDL_arraysize(used_objects); ++i) {
            CHECK_INT(CountObjects(used_objects[i].type), counts[i] - used_objects[i].count);
        }
    }

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* The application can't see a failure of the release functions, so they have to work without memory */
static void release_without_memory(void)
{
    UsedResources resources[8];
    const int in_use = 3; /* the resources that a command buffer uses */
    SDL_GPUShader *shaders[8 * NUM_USED];
    SDL_GPUShaderCreateInfo2 shader_info;
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *command_buffer;
    SDL_GPURenderPass *render_pass;
    int counts[SDL_arraysize(used_objects)];
    int i, cancel, num_modules;

    InstallFailingAllocator();
    device = CreateDevice();
    CHECK(SDL_WaitForGPUIdle(device));
    for (i = 0; i < SDL_arraysize(used_objects); ++i) {
        counts[i] = CountObjects(used_objects[i].type);
    }
    num_modules = CountObjects(VK_OBJECT_TYPE_SHADER_MODULE);

    for (cancel = 0; cancel < 2; ++cancel) {
        for (i = 0; i < SDL_arraysize(resources); ++i) {
            CreateUsedResources(device, &resources[i]);
        }
        SDL_zero(shader_info);
        for (i = 0; i < SDL_arraysize(shaders); ++i) {
            shader_info.stage = (i % 2) ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
            shaders[i] = CreateShader(device, &shader_info);
            REQUIRE(shaders[i] != NULL);
        }
        pipeline = CreatePipelineWithShaders(device, shaders[20], shaders[21]);
        REQUIRE(pipeline != NULL);
        CHECK(SDL_WaitForGPUIdle(device));

        command_buffer = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffer != NULL);
        UseResources(command_buffer, &resources[in_use]);
        render_pass = BeginRenderPass(command_buffer, resources[in_use].targets[0]);
        SDL_BindGPUGraphicsPipeline(render_pass, pipeline);
        SDL_EndGPURenderPass(render_pass);

        FailAllAllocations(true);
        for (i = 0; i < SDL_arraysize(resources); ++i) {
            ReleaseUsedResources(device, &resources[i]);
        }
        for (i = 0; i < SDL_arraysize(shaders); ++i) {
            SDL_ReleaseGPUShader(device, shaders[i]);
        }
        SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        CHECK(SDL_WaitForGPUIdle(device)); /* this also releases the framebuffers */
        for (i = 0; i < SDL_arraysize(used_objects); ++i) {
            const int num_pipelines = (used_objects[i].type == VK_OBJECT_TYPE_PIPELINE) ? 1 : 0;
            CHECK_INT(CountObjects(used_objects[i].type), counts[i] + used_objects[i].count + num_pipelines);
        }
        /* A graphics pipeline keeps two shaders, and a compute pipeline has one */
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_SHADER_MODULE), num_modules + 3 * NUM_USED + 2);

        if (cancel) {
            CHECK(SDL_CancelGPUCommandBuffer(command_buffer));
        } else {
            CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
        }
        CHECK(SDL_WaitForGPUIdle(device));
        FailAllAllocations(false);
        for (i = 0; i < SDL_arraysize(used_objects); ++i) {
            CHECK_INT(CountObjects(used_objects[i].type), counts[i]);
        }
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_SHADER_MODULE), num_modules);
    }

    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* Cycling must not hand out what a command buffer still uses */
static void cycled_resources_without_memory(void)
{
    SDL_GPUDevice *device;
    SDL_GPUBuffer *other_buffers[NUM_USED], *buffer;
    SDL_GPUTexture *other_textures[NUM_USED], *texture;
    SDL_GPUTransferBuffer *transfer_buffer;
    SDL_GPUTransferBufferCreateInfo transfer_info;
    SDL_GPUTransferBufferLocation source;
    SDL_GPUBufferRegion destination;
    SDL_GPUCommandBuffer *command_buffers[3];
    SDL_GPUCopyPass *copy_pass;
    void *data;
    int i, buffers, images;

    InstallFailingAllocator();
    device = CreateDevice();
    for (i = 0; i < NUM_USED; ++i) {
        other_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
        other_textures[i] = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
        REQUIRE(other_buffers[i] != NULL && other_textures[i] != NULL);
    }
    buffer = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
    texture = CreateTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
    SDL_zero(transfer_info);
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = 256;
    transfer_buffer = SDL_CreateGPUTransferBuffer(device, &transfer_info);
    REQUIRE(buffer != NULL && texture != NULL && transfer_buffer != NULL);
    data = SDL_MapGPUTransferBuffer(device, transfer_buffer, false);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    CHECK(SDL_WaitForGPUIdle(device)); /* creating a texture uses it */
    for (i = 0; i < SDL_arraysize(command_buffers); ++i) {
        command_buffers[i] = SDL_AcquireGPUCommandBuffer(device);
        REQUIRE(command_buffers[i] != NULL);
    }

    FailAllAllocations(true);
    for (i = 0; i < NUM_USED; ++i) {
        WriteBuffer(command_buffers[0], other_buffers[i], false, NULL);
        WriteTexture(command_buffers[0], other_textures[i], false);
    }
    WriteBuffer(command_buffers[0], buffer, false, NULL);
    WriteTexture(command_buffers[0], texture, false);
    copy_pass = SDL_BeginGPUCopyPass(command_buffers[0]);
    SDL_zero(source);
    source.transfer_buffer = transfer_buffer;
    SDL_zero(destination);
    destination.buffer = buffer;
    destination.size = 256;
    SDL_UploadToGPUBuffer(copy_pass, &source, &destination, false);
    SDL_EndGPUCopyPass(copy_pass);
    FailAllAllocations(false);

    /* The first one is used by the first command buffer, and then the second one is by this one */
    buffers = CountObjects(VK_OBJECT_TYPE_BUFFER);
    images = CountObjects(VK_OBJECT_TYPE_IMAGE);
    for (i = 1; i <= 2; ++i) {
        WriteBuffer(command_buffers[1], buffer, true, NULL);
        WriteTexture(command_buffers[1], texture, true);
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_BUFFER), buffers + i);
        CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), images + i);
    }
    CHECK(SDL_MapGPUTransferBuffer(device, transfer_buffer, true) != data);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    buffers = CountObjects(VK_OBJECT_TYPE_BUFFER);
    images = CountObjects(VK_OBJECT_TYPE_IMAGE);

    /* They can all be used again when the command buffers are done */
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[0]));
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[1]));
    CHECK(SDL_WaitForGPUIdle(device));
    for (i = 0; i < 3; ++i) {
        WriteBuffer(command_buffers[2], buffer, true, NULL);
        WriteTexture(command_buffers[2], texture, true);
    }
    SDL_MapGPUTransferBuffer(device, transfer_buffer, true);
    SDL_UnmapGPUTransferBuffer(device, transfer_buffer);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_BUFFER), buffers);
    CHECK_INT(CountObjects(VK_OBJECT_TYPE_IMAGE), images);
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffers[2]));

    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUBuffer(device, other_buffers[i]);
        SDL_ReleaseGPUTexture(device, other_textures[i]);
    }
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_ReleaseGPUTexture(device, texture);
    SDL_ReleaseGPUTransferBuffer(device, transfer_buffer);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* A buffer must not be moved while a command buffer that isn't submitted yet writes to it */
static void defragmentation_without_memory(void)
{
    SDL_GPUDevice *device;
    SDL_GPUBufferCreateInfo info;
    SDL_GPUBuffer *other_buffers[NUM_USED], *buffers[4];
    SDL_GPUCommandBuffer *command_buffer;
    const FakeObject *last;
    int i;

    InstallFailingAllocator();
    device = CreateDevice();
    for (i = 0; i < NUM_USED; ++i) {
        other_buffers[i] = CreateBuffer(device, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
        REQUIRE(other_buffers[i] != NULL);
    }

    /* Leave gaps in a block of memory, and then create a buffer that doesn't fit into any of them */
    SDL_zero(info);
    info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
    info.size = 4 * 1024 * 1024;
    for (i = 0; i < 3; ++i) {
        buffers[i] = SDL_CreateGPUBuffer(device, &info);
        REQUIRE(buffers[i] != NULL);
    }
    SDL_ReleaseGPUBuffer(device, buffers[1]);
    CHECK(SDL_WaitForGPUIdle(device));
    command_buffer = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(command_buffer != NULL);
    info.size = 60 * 1024 * 1024;
    buffers[3] = SDL_CreateGPUBuffer(device, &info);
    REQUIRE(buffers[3] != NULL);

    FailAllAllocations(true);
    for (i = 0; i < NUM_USED; ++i) {
        WriteBuffer(command_buffer, other_buffers[i], false, NULL);
    }
    WriteBuffer(command_buffer, buffers[0], false, NULL);
    FailAllAllocations(false);

    last = FakeLast(VK_OBJECT_TYPE_BUFFER);
    SubmitEmptyCommandBuffer(device);
    CHECK(FakeLast(VK_OBJECT_TYPE_BUFFER) == last);

    /* Now it is moved */
    CHECK(SDL_SubmitGPUCommandBuffer(command_buffer));
    CHECK(SDL_WaitForGPUIdle(device));
    SubmitEmptyCommandBuffer(device);
    CHECK(FakeLast(VK_OBJECT_TYPE_BUFFER) != last);

    for (i = 0; i < NUM_USED; ++i) {
        SDL_ReleaseGPUBuffer(device, other_buffers[i]);
    }
    SDL_ReleaseGPUBuffer(device, buffers[0]);
    SDL_ReleaseGPUBuffer(device, buffers[2]);
    SDL_ReleaseGPUBuffer(device, buffers[3]);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
    UninstallFailingAllocator();
}

/* The descriptors that some GLSL code needs, for each set and binding */
typedef struct GLSLBindings
{
    Uint32 num_bindings[4];
    VkDescriptorType types[4][16];
} GLSLBindings;

/* Which descriptor a declaration needs, see the table "Shader resource and descriptor type correspondence" in the Vulkan
 * specification, and the GLSL extension GL_KHR_vulkan_glsl.
 */
static VkDescriptorType GetGLSLDescriptorType(const char *declaration)
{
    static const struct
    {
        const char *keyword;
        VkDescriptorType type;
    } types[] = {
        { " sampler2D ", VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER },
        { " texture2D ", VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE },
        { " image2D ", VK_DESCRIPTOR_TYPE_STORAGE_IMAGE },
        { " buffer ", VK_DESCRIPTOR_TYPE_STORAGE_BUFFER },
        { " uniform ", VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC } /* a block */
    };
    int i;

    for (i = 0; i < SDL_arraysize(types); ++i) {
        if (SDL_strstr(declaration, types[i].keyword)) {
            return types[i].type;
        }
    }
    printf("unknown declaration: %s\n", declaration);
    REQUIRE(!"the type is known");
    return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

/* Reads the last GLSL example in the documentation of a function */
static void ReadDocumentedBindings(const char *function, GLSLBindings *bindings)
{
    char *header = (char *)SDL_LoadFile(SDL_GPU_HEADER, NULL);
    char declaration[128];
    char *line, *end, *next, *example = NULL;

    REQUIRE(header != NULL);
    SDL_snprintf(declaration, sizeof(declaration), "SDLCALL %s(", function);
    end = SDL_strstr(header, declaration);
    REQUIRE(end != NULL);
    *end = '\0';
    for (next = header; (next = SDL_strstr(next, "```glsl")) != NULL; ++next) {
        example = next;
    }
    REQUIRE(example != NULL);
    end = SDL_strstr(example + 3, "```");
    REQUIRE(end != NULL);
    *end = '\0';

    SDL_zerop(bindings);
    for (line = SDL_strtok_r(example, "\r\n", &next); line; line = SDL_strtok_r(NULL, "\r\n", &next)) {
        unsigned int set, binding;
        const char *layout = SDL_strstr(line, "layout(");
        if (layout) {
            REQUIRE(SDL_sscanf(layout, "layout(set = %u, binding = %u)", &set, &binding) == 2);
            REQUIRE(set < SDL_arraysize(bindings->num_bindings) && binding < SDL_arraysize(bindings->types[set]));
            REQUIRE(binding == bindings->num_bindings[set]); /* "leaving no gaps" */
            bindings->types[set][binding] = GetGLSLDescriptorType(layout);
            ++bindings->num_bindings[set];
        }
    }
    SDL_free(header);
}

/* Shaders can be written like in the documentation. The examples have 2 of each resource. */
static void documented_glsl_declarations(void)
{
    static const char *functions[] = { "SDL_CreateGPUComputePipeline", "SDL_CreateGPUShader", "SDL_CreateGPUShader2" };
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 no_bindings;
    SDL_GPUShader *fragment_shader;
    int i;

    SDL_zero(no_bindings);
    no_bindings.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    fragment_shader = CreateShader(device, &no_bindings);
    REQUIRE(fragment_shader != NULL);

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        SDL_GPUComputePipeline *compute_pipeline = NULL;
        SDL_GPUGraphicsPipeline *graphics_pipeline = NULL;
        SDL_GPUShader *vertex_shader = NULL;
        const FakeObject *created;
        GLSLBindings documented;
        Uint32 set, num_documented = 0;

        printf("%s\n", functions[i]);
        if (i == 0) {
            SDL_GPUComputePipelineCreateInfo info;
            SDL_zero(info);
            info.num_samplers = 2;
            info.num_readonly_storage_textures = 2;
            info.num_readonly_storage_buffers = 2;
            info.num_readwrite_storage_textures = 2;
            info.num_readwrite_storage_buffers = 2;
            info.num_uniform_buffers = 2;
            compute_pipeline = CreateComputePipeline(device, &info);
            REQUIRE(compute_pipeline != NULL);
        } else if (i == 1) {
            SDL_GPUShaderCreateInfo info;
            SDL_zero(info);
            info.code = (const Uint8 *)spirv_code;
            info.code_size = sizeof(spirv_code);
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
            info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            info.num_samplers = 2;
            info.num_storage_textures = 2;
            info.num_storage_buffers = 2;
            info.num_uniform_buffers = 2;
            vertex_shader = SDL_CreateGPUShader(device, &info);
        } else {
            SDL_GPUShaderCreateInfo2 info;
            SDL_zero(info);
            info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
            info.num_samplers = 2;
            info.num_readonly_storage_textures = 2;
            info.num_readonly_storage_buffers = 2;
            info.num_readwrite_storage_textures = 2;
            info.num_readwrite_storage_buffers = 2;
            info.num_uniform_buffers = 2;
            vertex_shader = CreateShader(device, &info);
        }
        if (i > 0) {
            REQUIRE(vertex_shader != NULL);
            graphics_pipeline = CreatePipelineWithShaders(device, vertex_shader, fragment_shader);
            REQUIRE(graphics_pipeline != NULL);
        }

        created = FakeLast(VK_OBJECT_TYPE_PIPELINE);
        ReadDocumentedBindings(functions[i], &documented);
        for (set = 0; set < created->num_sets; ++set) {
            CheckBindings(created->set_layouts[set], documented.types[set], documented.num_bindings[set]);
            num_documented += documented.num_bindings[set];
        }
        CHECK_INT(num_documented, (i == 1) ? 8 : 12);

        SDL_ReleaseGPUComputePipeline(device, compute_pipeline);
        SDL_ReleaseGPUGraphicsPipeline(device, graphics_pipeline);
        SDL_ReleaseGPUShader(device, vertex_shader);
    }

    SDL_ReleaseGPUShader(device, fragment_shader);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void single_instance_creation(void)
{
    SDL_GPUDevice *device;

    FakeVulkan_Init();
    fake.num_instances_created = 0;

    /* Named Vulkan device creation must create only one VkInstance */
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    REQUIRE(device != NULL);
    CHECK_INT(fake.num_instances_created, 1);
    CHECK_INT(fake.libraries_loaded, 1);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.libraries_loaded, 0);

    /* Auto-selected SPIR-V device creation (without explicit name) must also create only one VkInstance */
    fake.num_instances_created = 0;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, NULL);
    REQUIRE(device != NULL);
    CHECK_INT(fake.num_instances_created, 1);
    CHECK_INT(fake.libraries_loaded, 1);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.libraries_loaded, 0);

    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void integer_color_target_clears(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo tex_info;
    SDL_GPUTexture *uint_tex, *sint_tex, *float_tex;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUColorTargetInfo targets[3];
    SDL_GPURenderPass *pass;
    const float nan_val = SDL_sqrtf(-1.0f);

    SDL_zero(tex_info);
    tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    tex_info.width = 16;
    tex_info.height = 16;
    tex_info.layer_count_or_depth = 1;
    tex_info.num_levels = 1;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;

    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT;
    uint_tex = SDL_CreateGPUTexture(device, &tex_info);
    REQUIRE(uint_tex != NULL);

    tex_info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT;
    sint_tex = SDL_CreateGPUTexture(device, &tex_info);
    REQUIRE(sint_tex != NULL);

    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    float_tex = SDL_CreateGPUTexture(device, &tex_info);
    REQUIRE(float_tex != NULL);

    SDL_zero(targets);
    targets[0].texture = uint_tex;
    targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = SDL_GPU_STOREOP_STORE;
    targets[0].clear_color.r = 255.0f;
    targets[0].clear_color.g = -10.0f;
    targets[0].clear_color.b = nan_val;
    targets[0].clear_color.a = 1.0e20f;

    targets[1].texture = sint_tex;
    targets[1].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[1].store_op = SDL_GPU_STOREOP_STORE;
    targets[1].clear_color.r = -42.0f;
    targets[1].clear_color.g = 12345.0f;
    targets[1].clear_color.b = nan_val;
    targets[1].clear_color.a = -1.0e20f;

    targets[2].texture = float_tex;
    targets[2].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[2].store_op = SDL_GPU_STOREOP_STORE;
    targets[2].clear_color.r = 0.25f;
    targets[2].clear_color.g = 0.5f;
    targets[2].clear_color.b = 0.75f;
    targets[2].clear_color.a = 1.0f;

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    pass = SDL_BeginGPURenderPass(cmd, targets, 3, NULL);
    REQUIRE(pass != NULL);
    SDL_EndGPURenderPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    REQUIRE(fake.last_clear_value_count == 3);
    CHECK(fake.last_clear_values[0].color.uint32[0] == 255U);
    CHECK(fake.last_clear_values[0].color.uint32[1] == 0U);
    CHECK(fake.last_clear_values[0].color.uint32[2] == 0U);
    CHECK(fake.last_clear_values[0].color.uint32[3] == SDL_MAX_UINT32);

    CHECK_INT(fake.last_clear_values[1].color.int32[0], -42);
    CHECK_INT(fake.last_clear_values[1].color.int32[1], 12345);
    CHECK_INT(fake.last_clear_values[1].color.int32[2], 0);
    CHECK(fake.last_clear_values[1].color.int32[3] == SDL_MIN_SINT32);

    CHECK(fake.last_clear_values[2].color.float32[0] == 0.25f);
    CHECK(fake.last_clear_values[2].color.float32[1] == 0.5f);
    CHECK(fake.last_clear_values[2].color.float32[2] == 0.75f);
    CHECK(fake.last_clear_values[2].color.float32[3] == 1.0f);

    SDL_ReleaseGPUTexture(device, float_tex);
    SDL_ReleaseGPUTexture(device, sint_tex);
    SDL_ReleaseGPUTexture(device, uint_tex);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void storage_read_format_and_layout(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUTextureCreateInfo tex_info;
    SDL_GPUTexture *ro_tex;
    SDL_GPUComputePipelineCreateInfo cp_info;
    SDL_GPUComputePipeline *pipeline;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUComputePass *pass;

    /* Integer formats must not be reported as supporting SAMPLER (matches SDL_CreateGPUTexture) */
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R16_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER));
    CHECK(!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R32_INT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER));

    /* Read-only storage texture queries must check SAMPLED_BIT (not STORAGE_BIT), matching CreateTexture */
    fake.last_format_query_usage = 0;
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R16_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ));
    CHECK((fake.last_format_query_usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0);
    CHECK((fake.last_format_query_usage & VK_IMAGE_USAGE_STORAGE_BIT) == 0);

    fake.last_format_query_usage = 0;
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R16_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ));
    CHECK((fake.last_format_query_usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0);
    CHECK((fake.last_format_query_usage & VK_IMAGE_USAGE_STORAGE_BIT) == 0);

    /* Write storage queries must still check STORAGE_BIT */
    fake.last_format_query_usage = 0;
    CHECK(SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R16_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE));
    CHECK((fake.last_format_query_usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0);

    /* Binding a readonly compute storage texture must use SHADER_READ_ONLY_OPTIMAL, not GENERAL */
    SDL_zero(tex_info);
    tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    tex_info.format = SDL_GPU_TEXTUREFORMAT_R16_UINT;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
    tex_info.width = 16;
    tex_info.height = 16;
    tex_info.layer_count_or_depth = 1;
    tex_info.num_levels = 1;
    ro_tex = SDL_CreateGPUTexture(device, &tex_info);
    REQUIRE(ro_tex != NULL);

    static const Uint32 dummy_spirv[5] = { 0x07230203U, 0x00010000U, 0, 1, 0 };
    SDL_zero(cp_info);
    cp_info.code = (const Uint8 *)dummy_spirv;
    cp_info.code_size = sizeof(dummy_spirv);
    cp_info.entrypoint = "main";
    cp_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    cp_info.num_readonly_storage_textures = 1;
    cp_info.threadcount_x = 1;
    cp_info.threadcount_y = 1;
    cp_info.threadcount_z = 1;
    pipeline = SDL_CreateGPUComputePipeline(device, &cp_info);
    REQUIRE(pipeline != NULL);

    fake.last_sampled_image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    pass = SDL_BeginGPUComputePass(cmd, NULL, 0, NULL, 0);
    REQUIRE(pass != NULL);
    SDL_BindGPUComputePipeline(pass, pipeline);
    SDL_BindGPUComputeStorageTextures(pass, 0, &ro_tex, 1);
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT((int)fake.last_sampled_image_layout, (int)VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUTexture(device, ro_tex);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

/* Command pools and command buffers should receive VK_EXT_debug_utils object names
   when debugMode and VK_EXT_debug_utils are enabled, and stay silent otherwise. */
static void command_pool_and_buffer_debug_names(void)
{
    SDL_GPUDevice *device;
    SDL_GPUCommandBuffer *cmd;

    FakeVulkan_Init();

    /* 1. Debug mode enabled + VK_EXT_debug_utils available -> names assigned. */
    fake.enable_debug_utils = true;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK(fake.num_named_command_pools >= 1);
    CHECK(fake.num_named_command_buffers >= 1);
    CHECK(SDL_strstr(fake.last_command_pool_name, "Command pool") != NULL);
    CHECK(SDL_strstr(fake.last_command_buffer_name, "Command buffer") != NULL);
    SDL_DestroyGPUDevice(device);

    /* 2. Debug mode disabled + VK_EXT_debug_utils available -> no automatic pool/cmd names. */
    fake.num_named_command_pools = 0;
    fake.num_named_command_buffers = 0;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    REQUIRE(device != NULL);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(fake.num_named_command_pools, 0);
    CHECK_INT(fake.num_named_command_buffers, 0);
    SDL_DestroyGPUDevice(device);

    /* 3. Debug mode enabled + VK_EXT_debug_utils unavailable -> must not crash. */
    fake.enable_debug_utils = false;
    fake.num_named_command_pools = 0;
    fake.num_named_command_buffers = 0;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd));
    CHECK_INT(fake.num_named_command_pools, 0);
    CHECK_INT(fake.num_named_command_buffers, 0);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);
}

static void pipeline_cache_roundtrip(void)
{
    SDL_GPUDevice *device;
    SDL_GPUPipelineCache *cache;
    SDL_GPUPipelineCache *reloaded;
    SDL_GPUPipelineCacheCreateInfo cache_info;
    SDL_GPUShaderCreateInfo2 v_bindings, f_bindings;
    SDL_GPUShader *v_shader, *f_shader;
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo gfx_info;
    SDL_GPUGraphicsPipeline *gfx_pipe;
    SDL_GPUComputePipelineCreateInfo cmp_info;
    SDL_GPUComputePipeline *cmp_pipe;
    SDL_PropertiesID props;
    void *blob;
    size_t blob_size = 0;

    FakeVulkan_Init();
    SDL_memset(fake.pipeline_cache_uuid, 0x3C, sizeof(fake.pipeline_cache_uuid));

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);

    /* 1. Empty cache passes valid VkPipelineCache to BOTH graphics and compute pipelines */
    cache = SDL_CreateGPUPipelineCache(device, NULL);
    REQUIRE(cache != NULL);
    CHECK_INT((int)fake.last_pipeline_cache_initial_size, 0);

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache));
    REQUIRE(SDL_SetPointerProperty(props, SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_PIPELINE_CACHE_POINTER, cache));

    SDL_zero(v_bindings);
    v_bindings.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    SDL_zero(f_bindings);
    f_bindings.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    v_shader = CreateShader(device, &v_bindings);
    f_shader = CreateShader(device, &f_bindings);
    REQUIRE(v_shader != NULL && f_shader != NULL);

    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_zero(gfx_info);
    gfx_info.vertex_shader = v_shader;
    gfx_info.fragment_shader = f_shader;
    gfx_info.target_info.color_target_descriptions = &target;
    gfx_info.target_info.num_color_targets = 1;
    gfx_info.props = props;

    fake.last_graphics_pipeline_cache = VK_NULL_HANDLE;
    gfx_pipe = SDL_CreateGPUGraphicsPipeline(device, &gfx_info);
    REQUIRE(gfx_pipe != NULL);
    CHECK(fake.last_graphics_pipeline_cache != VK_NULL_HANDLE);

    SDL_zero(cmp_info);
    cmp_info.code = (const Uint8 *)spirv_code;
    cmp_info.code_size = sizeof(spirv_code);
    cmp_info.entrypoint = "main";
    cmp_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    cmp_info.threadcount_x = cmp_info.threadcount_y = cmp_info.threadcount_z = 1;
    cmp_info.props = props;

    fake.last_compute_pipeline_cache = VK_NULL_HANDLE;
    cmp_pipe = SDL_CreateGPUComputePipeline(device, &cmp_info);
    REQUIRE(cmp_pipe != NULL);
    CHECK(fake.last_compute_pipeline_cache != VK_NULL_HANDLE);
    CHECK(fake.last_compute_pipeline_cache == fake.last_graphics_pipeline_cache);

    /* 2. Serialize with VK_INCOMPLETE retry path exercised */
    fake.pipeline_cache_incomplete_once = true;
    blob = SDL_GetGPUPipelineCacheData(device, cache, &blob_size);
    REQUIRE(blob != NULL);
    CHECK(blob_size > 64);

    /* 3. Valid blob reloads initial payload into vkCreatePipelineCache */
    SDL_zero(cache_info);
    cache_info.initial_data = blob;
    cache_info.initial_data_size = blob_size;
    reloaded = SDL_CreateGPUPipelineCache(device, &cache_info);
    REQUIRE(reloaded != NULL);
    CHECK_INT((int)fake.last_pipeline_cache_initial_size, (int)(blob_size - 64));
    SDL_ReleaseGPUPipelineCache(device, reloaded);

    /* 4. Corrupted blob is safely rejected (passes 0 initialDataSize to Vulkan, never OOBs) */
    ((Uint8 *)blob)[blob_size - 1] ^= 0xFF;
    reloaded = SDL_CreateGPUPipelineCache(device, &cache_info);
    REQUIRE(reloaded != NULL);
    CHECK_INT((int)fake.last_pipeline_cache_initial_size, 0);
    SDL_ReleaseGPUPipelineCache(device, reloaded);
    ((Uint8 *)blob)[blob_size - 1] ^= 0xFF;

    /* 5. UUID mismatch (driver upgrade) safely falls back to empty cache */
    fake.pipeline_cache_uuid[0] ^= 0x01;
    reloaded = SDL_CreateGPUPipelineCache(device, &cache_info);
    REQUIRE(reloaded != NULL);
    CHECK_INT((int)fake.last_pipeline_cache_initial_size, 0);
    SDL_ReleaseGPUPipelineCache(device, reloaded);

    SDL_free(blob);
    SDL_DestroyProperties(props);
    SDL_ReleaseGPUComputePipeline(device, cmp_pipe);
    SDL_ReleaseGPUGraphicsPipeline(device, gfx_pipe);
    SDL_ReleaseGPUShader(device, v_shader);
    SDL_ReleaseGPUShader(device, f_shader);
    SDL_ReleaseGPUPipelineCache(device, cache);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);
    SDL_Quit();
}

/* Transient GPU textures use VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT and prefer lazily-allocated memory (#16203). */
static void transient_texture_usage_and_memory(void)
{
    SDL_GPUDevice *device;
    SDL_PropertiesID props;
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *normal_tex;
    SDL_GPUTexture *transient_tex;

    FakeVulkan_Init();
    fake.enable_lazily_allocated_memory = true;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);

    /* Non-transient color target keeps transfer flags and selects memory type 0 */
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = 16;
    info.height = 16;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    normal_tex = SDL_CreateGPUTexture(device, &info);
    REQUIRE(normal_tex != NULL);
    CHECK((fake.last_image_usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) == 0);
    CHECK((fake.last_image_usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0);
    CHECK_INT((int)fake.last_allocated_memory_type, 0);

    /* Transient color target sets TRANSIENT_ATTACHMENT_BIT, omits transfer flags, and picks LAZILY_ALLOCATED type 1 */
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_TEXTURE_CREATE_TRANSIENT_BOOLEAN, true));
    info.props = props;
    transient_tex = SDL_CreateGPUTexture(device, &info);
    REQUIRE(transient_tex != NULL);
    CHECK((fake.last_image_usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) != 0);
    CHECK((fake.last_image_usage & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) == 0);
    CHECK_INT((int)fake.last_allocated_memory_type, 1);

    SDL_ReleaseGPUTexture(device, transient_tex);
    SDL_ReleaseGPUTexture(device, normal_tex);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);

    /* Fallback when GPU does not expose LAZILY_ALLOCATED memory type */
    FakeVulkan_Init();
    fake.enable_lazily_allocated_memory = false;
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);
    transient_tex = SDL_CreateGPUTexture(device, &info);
    REQUIRE(transient_tex != NULL);
    CHECK((fake.last_image_usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) != 0);
    CHECK_INT((int)fake.last_allocated_memory_type, 0);

    SDL_DestroyProperties(props);
    SDL_ReleaseGPUTexture(device, transient_tex);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);
    SDL_Quit();
}

/* Opt-in GPU-based validation chains VkValidationFeaturesEXT with GPU_ASSISTED_EXT (#12028). */
static void strip_restart(void)
{
    SDL_GPUDevice *device = CreateDevice();
    SDL_GPUShaderCreateInfo2 shader;
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_PropertiesID props = SDL_CreateProperties();
    int mode, primitive;

    REQUIRE(props != 0);
    SDL_zero(info);
    SDL_zero(shader);
    shader.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    info.vertex_shader = CreateShader(device, &shader);
    shader.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.fragment_shader = CreateShader(device, &shader);
    REQUIRE(info.vertex_shader && info.fragment_shader);
    SDL_zero(target);
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;

    for (mode = 0; mode < 3; ++mode) {
        if (mode) {
            info.props = props;
            REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_GRAPHICSPIPELINE_CREATE_VULKAN_PRIMITIVE_RESTART_BOOLEAN, mode == 1));
        }
        for (primitive = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST; primitive <= SDL_GPU_PRIMITIVETYPE_POINTLIST; ++primitive) {
            SDL_GPUGraphicsPipeline *pipeline;
            const bool strip = primitive == SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP || primitive == SDL_GPU_PRIMITIVETYPE_LINESTRIP;
            info.primitive_type = (SDL_GPUPrimitiveType)primitive;
            pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
            REQUIRE(pipeline != NULL);
            CHECK_INT(fake.primitive_restart, (mode == 1 && strip) ? VK_TRUE : VK_FALSE);
            SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        }
    }
    SDL_DestroyProperties(props);
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void gpu_based_validation_instance_feature(void)
{
    SDL_PropertiesID props;
    SDL_GPUDevice *device;

    /* Case 1: debug + gpu_based_validation with validation layer & VK_EXT_validation_features enabled */
    FakeVulkan_Init();
    fake.enable_validation_layer = true;
    fake.enable_validation_features = true;
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true));
    REQUIRE(SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan"));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true));
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_GPU_BASED_VALIDATION_BOOLEAN, true));
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    CHECK(fake.last_instance_had_validation_features_ext);
    CHECK(fake.last_instance_gpu_validation_enabled);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);

    /* Case 2: debug enabled, gpu_based_validation false -> no VkValidationFeaturesEXT chained */
    FakeVulkan_Init();
    fake.enable_validation_layer = true;
    fake.enable_validation_features = true;
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_GPU_BASED_VALIDATION_BOOLEAN, false));
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    CHECK(!fake.last_instance_had_validation_features_ext);
    CHECK(!fake.last_instance_gpu_validation_enabled);
    SDL_DestroyGPUDevice(device);

    /* Case 3: VK_EXT_validation_features absent -> device creation still succeeds cleanly */
    FakeVulkan_Init();
    fake.enable_validation_layer = true;
    fake.enable_validation_features = false;
    REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_GPU_BASED_VALIDATION_BOOLEAN, true));
    device = SDL_CreateGPUDeviceWithProperties(props);
    REQUIRE(device != NULL);
    CHECK(!fake.last_instance_had_validation_features_ext);
    CHECK(!fake.last_instance_gpu_validation_enabled);
    SDL_DestroyGPUDevice(device);

    SDL_DestroyProperties(props);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "shader_binding_order", shader_binding_order },
    { "pipelines_with_different_write_bindings", pipelines_with_different_write_bindings },
    { "draw_with_all_bindings", draw_with_all_bindings },
    { "unused_resolve_texture", unused_resolve_texture },
    { "resolve_another_color_target", resolve_another_color_target },
    { "formats_reported_as_color_targets", formats_reported_as_color_targets },
    { "choose_between_two_gpus", choose_between_two_gpus },
    { "failed_graphics_pipeline", failed_graphics_pipeline },
    { "failed_descriptor_set_layout", failed_descriptor_set_layout },
    { "failed_3d_color_target", failed_3d_color_target },
    { "failed_device_creation", failed_device_creation },
    { "missing_global_function", missing_global_function },
    { "vulkan_library_unloaded", vulkan_library_unloaded },
    { "failed_uniform_buffers_of_device", failed_uniform_buffers_of_device },
    { "no_uniform_buffer_for_data", no_uniform_buffer_for_data },
    { "no_uniform_buffer_for_pipeline", no_uniform_buffer_for_pipeline },
    { "out_of_memory_buffers", out_of_memory_buffers },
    { "out_of_memory_device", out_of_memory_device },
    { "out_of_memory_command_buffers", out_of_memory_command_buffers },
    { "out_of_memory_textures", out_of_memory_textures },
    { "out_of_memory_pipelines", out_of_memory_pipelines },
    { "out_of_memory_draw", out_of_memory_draw },
    { "vulkan_errors_during_draw", vulkan_errors_during_draw },
    { "memory_block_with_gap", memory_block_with_gap },
    { "framebuffers_of_released_texture", framebuffers_of_released_texture },
    { "released_resources_without_memory", released_resources_without_memory },
    { "release_without_memory", release_without_memory },
    { "cycled_resources_without_memory", cycled_resources_without_memory },
    { "defragmentation_without_memory", defragmentation_without_memory },
    { "documented_glsl_declarations", documented_glsl_declarations },
    { "single_instance_creation", single_instance_creation },
    { "integer_color_target_clears", integer_color_target_clears },
    { "storage_read_format_and_layout", storage_read_format_and_layout },
    { "command_pool_and_buffer_debug_names", command_pool_and_buffer_debug_names },
    { "pipeline_cache_roundtrip", pipeline_cache_roundtrip },
    { "transient_texture_usage_and_memory", transient_texture_usage_and_memory },
    { "strip_restart", strip_restart },
    { "gpu_based_validation_instance_feature", gpu_based_validation_instance_feature },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
