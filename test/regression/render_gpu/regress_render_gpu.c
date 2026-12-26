/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The GPU renderer with SDL_GPU's Vulkan backend, on a Vulkan driver that draws nothing */
#include "SDL_internal.h"

#include "regression.h"

#include "../render_vulkan/fake_render_vulkan.h"
#include "gpu/SDL_sysgpu.h"

static SDL_Renderer *CreateRenderer(void)
{
    /* On Windows, SDL_GPU would choose Direct3D 12 */
    SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan");
    return CreateRendererWithDriver("gpu");
}

/* The vertices need a buffer for the GPU and one for the upload, this lets one of them fail */
static void FailToDrawLargeGeometry(SDL_Renderer *renderer, int num_created_buffers)
{
    DrawLargeGeometry(renderer, 1.0f, 2.0f);
    fake.failing_function = "vkCreateBuffer";
    fake.failing_after = num_created_buffers;
    CHECK(!SDL_FlushRenderer(renderer));
    fake.failing_function = NULL;
}

/* If there is no memory for the vertices, the draws fail, and later ones work again */
static void out_of_memory_vertices(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);

        FailToDrawLargeGeometry(renderer, i);
        fake.num_draws = 0;
        DrawRect(renderer, texture, 3.0f, 4.0f);
        CHECK(SDL_FlushRenderer(renderer));
        DrawLargeGeometry(renderer, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake.num_draws, 2);
        CHECK(SDL_RenderPresent(renderer));
        SDL_DestroyRenderer(renderer);

        renderer = SDL_CreateRenderer(window, "gpu");
        REQUIRE(renderer != NULL);
        FailToDrawLargeGeometry(renderer, i);
        SDL_DestroyRenderer(renderer);

        renderer = SDL_CreateRenderer(window, "gpu");
        REQUIRE(renderer != NULL);
    }

    DestroyRenderer(renderer);
}

/* The Direct3D 12 and Metal backends free a shader as soon as it is released, so the next one can get its address. The
 * Vulkan backend keeps it for the pipelines. To behave like the others, this gives the same address to all shaders, and
 * counts them to tell them apart.
 */
static struct
{
    ShaderCommonHeader header;
    SDL_GPUShader *shader; /* what the Vulkan backend has created */
    int shader_number;
    SDL_GPUGraphicsPipeline *pipelines[64];
    int pipeline_shader_numbers[64];
    int num_pipelines;
    int bound_shader_number;
} same_address;

static SDL_GPUDevice vulkan_backend;

static SDL_GPUShader *SameAddress_CreateShader(SDL_GPURenderer *driver_data, const SDL_GPUShaderCreateInfo2 *info)
{
    REQUIRE(same_address.shader == NULL);
    same_address.shader = vulkan_backend.CreateShader(driver_data, info);
    if (same_address.shader) {
        same_address.header = *(const ShaderCommonHeader *)same_address.shader;
    }
    ++same_address.shader_number;
    return same_address.shader ? (SDL_GPUShader *)&same_address : NULL;
}

static void SameAddress_ReleaseShader(SDL_GPURenderer *driver_data, SDL_GPUShader *shader)
{
    if (shader == (SDL_GPUShader *)&same_address) {
        shader = same_address.shader;
        same_address.shader = NULL;
    }
    vulkan_backend.ReleaseShader(driver_data, shader);
}

static SDL_GPUGraphicsPipeline *SameAddress_CreateGraphicsPipeline(SDL_GPURenderer *driver_data, const SDL_GPUGraphicsPipelineCreateInfo *info)
{
    SDL_GPUGraphicsPipelineCreateInfo real_info = *info;
    SDL_GPUGraphicsPipeline *pipeline;
    int number = 0;

    if (info->fragment_shader == (SDL_GPUShader *)&same_address) {
        real_info.fragment_shader = same_address.shader;
        number = same_address.shader_number;
    }
    pipeline = vulkan_backend.CreateGraphicsPipeline(driver_data, &real_info);
    REQUIRE(same_address.num_pipelines < SDL_arraysize(same_address.pipelines));
    same_address.pipelines[same_address.num_pipelines] = pipeline;
    same_address.pipeline_shader_numbers[same_address.num_pipelines] = number;
    ++same_address.num_pipelines;
    return pipeline;
}

static void SameAddress_BindGraphicsPipeline(SDL_GPUCommandBuffer *command_buffer, SDL_GPUGraphicsPipeline *pipeline)
{
    int i;

    /* The last one, because pipelines can have the address of an earlier one too */
    same_address.bound_shader_number = -1;
    for (i = 0; i < same_address.num_pipelines; ++i) {
        if (same_address.pipelines[i] == pipeline) {
            same_address.bound_shader_number = same_address.pipeline_shader_numbers[i];
        }
    }
    vulkan_backend.BindGraphicsPipeline(command_buffer, pipeline);
}

static SDL_GPURenderState *CreateRenderState(SDL_Renderer *renderer, SDL_GPUDevice *device, SDL_GPUShader **shader)
{
    static const Uint32 code[] = { 0x07230203 };
    SDL_GPUShaderCreateInfo shader_info;
    SDL_GPURenderStateCreateInfo state_info;
    SDL_GPURenderState *state;

    SDL_zero(shader_info);
    shader_info.code = (const Uint8 *)code;
    shader_info.code_size = sizeof(code);
    shader_info.entrypoint = "main";
    shader_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    *shader = SDL_CreateGPUShader(device, &shader_info);
    REQUIRE(*shader != NULL);

    SDL_zero(state_info);
    state_info.fragment_shader = *shader;
    state = SDL_CreateGPURenderState(renderer, &state_info);
    REQUIRE(state != NULL);
    return state;
}

/* A new custom shader must be used even if it has the address of a shader that was released before */
static void custom_shader_address_reused(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_GPUDevice *device = (SDL_GPUDevice *)SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, NULL);
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 4, 4);
    SDL_GPURenderState *state;
    SDL_GPUShader *shader;
    int num_vulkan_pipelines = 0;
    int i, num_pipelines;

    REQUIRE(device != NULL);
    vulkan_backend = *device;
    device->CreateShader = SameAddress_CreateShader;
    device->ReleaseShader = SameAddress_ReleaseShader;
    device->CreateGraphicsPipeline = SameAddress_CreateGraphicsPipeline;
    device->BindGraphicsPipeline = SameAddress_BindGraphicsPipeline;

    for (i = 1; i <= 10; ++i) {
        state = CreateRenderState(renderer, device, &shader);
        CHECK(SDL_SetGPURenderState(renderer, state));
        DrawRect(renderer, texture, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(same_address.bound_shader_number, i);
        DrawRect(renderer, NULL, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(same_address.bound_shader_number, i);

        /* The same state doesn't need another pipeline */
        same_address.bound_shader_number = 0;
        num_pipelines = same_address.num_pipelines;
        DrawRect(renderer, texture, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(same_address.bound_shader_number, i);
        CHECK_INT(same_address.num_pipelines, num_pipelines);

        CHECK(SDL_SetGPURenderState(renderer, NULL));
        DrawRect(renderer, texture, 1.0f, 2.0f);
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(same_address.bound_shader_number, 0);

        SDL_DestroyGPURenderState(state);
        SDL_ReleaseGPUShader(device, shader);
        CHECK(SDL_RenderPresent(renderer));

        /* The pipelines of old states must not pile up */
        if (i == 5) {
            num_vulkan_pipelines = FakeCountObjects(VK_OBJECT_TYPE_PIPELINE);
        }
    }
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_PIPELINE), num_vulkan_pipelines);

    /* The window destroys most of the renderer, a state can still be destroyed after that */
    state = CreateRenderState(renderer, device, &shader);
    SDL_ReleaseGPUShader(device, shader);
    SDL_DestroyWindow(window);
    window = NULL;
    SDL_DestroyGPURenderState(state);
    DestroyRenderer(renderer);
}

/* The properties of a YUV texture must give the application the three planes */
static void planar_texture_properties(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_I0FL, SDL_PIXELFORMAT_I4FL
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_Texture *texture = CreatePlanarTexture(renderer, formats[i], 16, 8);
        const SDL_PropertiesID props = SDL_GetTextureProperties(texture);
        const void *y = SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL);
        const void *u = SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_GPU_TEXTURE_U_POINTER, NULL);
        const void *v = SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_GPU_TEXTURE_V_POINTER, NULL);
        if (!y || !u || !v || u == y || v == y || u == v) {
            printf("%s: Y %p, U %p, V %p\n", SDL_GetPixelFormatName(formats[i]), y, u, v);
        }
        CHECK(y != NULL && u != NULL && v != NULL);
        CHECK(u != y && v != y && u != v);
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

/* Vulkan can't render to every format that it can sample */
static void render_target_formats(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ABGR2101010,
        SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ARGB4444
    };
    static const Uint8 pixels[4 * 4 * 8];
    SDL_Renderer *renderer = CreateRenderer();
    int i, j;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < 2; ++j) {
            const int errors = fake.num_errors;
            SDL_Texture *texture = CreateTexture(renderer, formats[i], j ? SDL_TEXTUREACCESS_TARGET : SDL_TEXTUREACCESS_STATIC, 4, 4);
            CHECK_INT(texture->format, formats[i]);
            CHECK(SDL_UpdateTexture(texture, NULL, pixels, 4 * SDL_BYTESPERPIXEL(formats[i])));
            if (j) {
                CHECK(SDL_SetRenderTarget(renderer, texture));
                CHECK(SDL_RenderClear(renderer));
                DrawRect(renderer, NULL, 1.0f, 2.0f);
                CHECK(SDL_SetRenderTarget(renderer, NULL));
            }
            DrawRect(renderer, texture, 1.0f, 2.0f);
            CHECK(SDL_RenderPresent(renderer));
            SDL_DestroyTexture(texture);
            if (fake.num_errors != errors) {
                printf("%s\n", SDL_GetPixelFormatName(formats[i]));
            }
            CHECK_INT(fake.num_errors, errors);
        }
    }

    DestroyRenderer(renderer);
}

/* A texture of the application was replaced by another one if its format can only be sampled */
static void wrap_existing_texture(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB4444 };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer);
    int i;

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_GPUTextureCreateInfo info;
        SDL_GPUTexture *gpu_texture;
        SDL_Texture *texture;

        printf("%s\n", SDL_GetPixelFormatName(formats[i]));
        SDL_zero(info);
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GetGPUTextureFormatFromPixelFormat(formats[i]);
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = 4;
        info.height = 4;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        gpu_texture = SDL_CreateGPUTexture(device, &info);
        REQUIRE(gpu_texture != NULL);

        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, formats[i]);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 4);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 4);
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, gpu_texture);
        texture = SDL_CreateTextureWithProperties(renderer, props);
        REQUIRE(texture != NULL);
        CHECK(SDL_GetPointerProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL) == gpu_texture);
        DrawRect(renderer, texture, 1.0f, 2.0f);
        CHECK(SDL_RenderPresent(renderer));
        SDL_DestroyTexture(texture);

        if (formats[i] == SDL_PIXELFORMAT_ARGB4444) {
            /* It can't be a render target */
            SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
            CHECK(SDL_CreateTextureWithProperties(renderer, props) == NULL);
        }
        SDL_DestroyProperties(props);
        SDL_ReleaseGPUTexture(device, gpu_texture);
    }
    CHECK_INT(fake.num_errors, 0);

    DestroyRenderer(renderer);
}

/* Textures with an alpha channel must not be drawn with the shader for those without one */
static void texture_alpha(void)
{
    static const SDL_PixelFormat formats[] = {
        SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ARGB4444,
        SDL_PIXELFORMAT_ABGR2101010, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_PIXELFORMAT_BGRX32, SDL_PIXELFORMAT_RGBX32
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    fake_render.num_draws = 0;
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_Texture *texture;

        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, formats[i]);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 4);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 4);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB);
        texture = SDL_CreateTextureWithProperties(renderer, props);
        SDL_DestroyProperties(props);
        REQUIRE(texture != NULL);
        CHECK(SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND));
        DrawRect(renderer, texture, 1.0f, 2.0f);
    }
    CHECK(SDL_RenderPresent(renderer));

    /* Only the shader can be different, so the same pipeline means the same shader */
    REQUIRE(fake_render.num_draws == SDL_arraysize(formats));
    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const bool uses_alpha = (fake_render.draws[i].pipeline == fake_render.draws[0].pipeline);
        if (uses_alpha != SDL_ISPIXELFORMAT_ALPHA(formats[i])) {
            printf("%s\n", SDL_GetPixelFormatName(formats[i]));
        }
        CHECK(uses_alpha == SDL_ISPIXELFORMAT_ALPHA(formats[i]));
    }

    DestroyRenderer(renderer);
}

static void SetViewport(SDL_Renderer *renderer, int x, int y, int w, int h)
{
    const SDL_Rect rect = { x, y, w, h };
    CHECK(SDL_SetRenderViewport(renderer, &rect));
}

static void SetClipRect(SDL_Renderer *renderer, int x, int y, int w, int h)
{
    const SDL_Rect rect = { x, y, w, h };
    CHECK(SDL_SetRenderClipRect(renderer, &rect));
}

/* The clip rectangle is relative to the viewport, whichever is set first */
static void clip_rect_in_viewport(void)
{
    static const SDL_Rect expected[] = {
        { 4, 5, 10, 11 },   /* a clip rectangle, */
        { 36, 5, 10, 11 },  /* then a viewport, */
        { 4, 37, 10, 11 },  /* then another one */
        { 5, 38, 7, 8 },    /* a clip rectangle in this viewport, */
        { 5, 6, 7, 8 },     /* and without one */
        { 38, 40, 9, 9 },   /* both at once */
        { 32, 32, 32, 32 }, /* no clip rectangle, so at least the viewport, */
        { 34, 40, 9, 9 }    /* and with one again */
    };
    SDL_Renderer *renderer = CreateRenderer();
    int flush, i;

    /* It must not matter how much is drawn at once */
    for (flush = 0; flush < 2; ++flush) {
        fake_render.num_draws = 0;
        for (i = 0; i < SDL_arraysize(expected); ++i) {
            switch (i) {
            case 0:
                SetClipRect(renderer, 4, 5, 10, 11);
                break;
            case 1:
                SetViewport(renderer, 32, 0, 32, 64);
                break;
            case 2:
                SetViewport(renderer, 0, 32, 64, 32);
                break;
            case 3:
                SetClipRect(renderer, 5, 6, 7, 8);
                break;
            case 4:
                CHECK(SDL_SetRenderViewport(renderer, NULL));
                break;
            case 5:
                SetClipRect(renderer, 6, 8, 9, 9);
                SetViewport(renderer, 32, 32, 32, 32);
                break;
            case 6:
                CHECK(SDL_SetRenderClipRect(renderer, NULL));
                break;
            default:
                SetViewport(renderer, 28, 32, 30, 32);
                SetClipRect(renderer, 6, 8, 9, 9);
                break;
            }
            DrawRect(renderer, NULL, 1.0f, 2.0f);
            if (flush) {
                CHECK(SDL_FlushRenderer(renderer));
            }
        }
        CHECK(SDL_SetRenderViewport(renderer, NULL));
        CHECK(SDL_SetRenderClipRect(renderer, NULL));
        CHECK(SDL_RenderPresent(renderer));

        CHECK_INT(fake_render.num_draws, SDL_arraysize(expected));
        for (i = 0; i < SDL_arraysize(expected); ++i) {
            const VkRect2D *scissor = &fake_render.draws[i].scissor;
            const SDL_Rect rect = { scissor->offset.x, scissor->offset.y, (int)scissor->extent.width, (int)scissor->extent.height };
            if (i == 6) {
                SDL_Rect visible;
                CHECK(SDL_GetRectIntersection(&rect, &expected[i], &visible));
                CHECK(SDL_RectsEqual(&visible, &expected[i]));
            } else {
                CHECK_INT(rect.x, expected[i].x);
                CHECK_INT(rect.y, expected[i].y);
                CHECK_INT(rect.w, expected[i].w);
                CHECK_INT(rect.h, expected[i].h);
            }
        }
    }

    DestroyRenderer(renderer);
}

/* Without a clip rectangle, everything in the viewport must be drawn, also if there was one before */
static void viewport_after_clip_rect(void)
{
    static const SDL_Rect viewports[] = {
        { 32, 32, 32, 32 }, { 0, 0, 32, 32 }, { 0, 0, 64, 64 }
    };
    SDL_Renderer *renderer = CreateRenderer();
    int i;

    fake_render.num_draws = 0;
    SetClipRect(renderer, 4, 5, 10, 11);
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_SetRenderClipRect(renderer, NULL));
    for (i = 0; i < SDL_arraysize(viewports); ++i) {
        SetViewport(renderer, viewports[i].x, viewports[i].y, viewports[i].w, viewports[i].h);
        DrawRect(renderer, NULL, 1.0f, 2.0f);
    }
    CHECK(SDL_RenderPresent(renderer));

    CHECK_INT(fake_render.num_draws, 1 + SDL_arraysize(viewports));
    for (i = 0; i < SDL_arraysize(viewports); ++i) {
        const VkRect2D *scissor = &fake_render.draws[1 + i].scissor;
        const SDL_Rect rect = { scissor->offset.x, scissor->offset.y, (int)scissor->extent.width, (int)scissor->extent.height };
        SDL_Rect visible;
        SDL_GetRectIntersection(&rect, &viewports[i], &visible);
        CHECK(SDL_RectsEqual(&visible, &viewports[i]));
    }

    DestroyRenderer(renderer);
}

static void fragment_uniform_validation(void)
{
    static const Uint32 code[] = { 0x07230203 };
    const float uniform_data[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
    const float uniform_data2[4] = { 5.0f, 6.0f, 7.0f, 8.0f };
    SDL_Renderer *renderer = CreateRenderer();
    SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer);
    SDL_GPUShaderCreateInfo shader_info;
    SDL_GPURenderStateCreateInfo state_info;
    SDL_GPUShader *shader0, *shader1;
    SDL_GPURenderState *state0, *state1;

    REQUIRE(device != NULL);

    /* Shader with 0 uniform buffers: every slot_index must fail */
    SDL_zero(shader_info);
    shader_info.code = (const Uint8 *)code;
    shader_info.code_size = sizeof(code);
    shader_info.entrypoint = "main";
    shader_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader_info.num_uniform_buffers = 0;
    shader0 = SDL_CreateGPUShader(device, &shader_info);
    REQUIRE(shader0 != NULL);

    SDL_zero(state_info);
    state_info.fragment_shader = shader0;
    state0 = SDL_CreateGPURenderState(renderer, &state_info);
    REQUIRE(state0 != NULL);

    CHECK(!SDL_SetGPURenderStateFragmentUniforms(state0, 0, uniform_data, sizeof(uniform_data)));
    CHECK(!SDL_SetGPURenderStateFragmentUniforms(state0, MAX_UNIFORM_BUFFERS_PER_STAGE, uniform_data, sizeof(uniform_data)));

    /* Shader with 1 uniform buffer: slot 0 succeeds, slot 1+ and NULL data fail */
    shader_info.num_uniform_buffers = 1;
    shader1 = SDL_CreateGPUShader(device, &shader_info);
    REQUIRE(shader1 != NULL);

    state_info.fragment_shader = shader1;
    state1 = SDL_CreateGPURenderState(renderer, &state_info);
    REQUIRE(state1 != NULL);

    CHECK(!SDL_SetGPURenderStateFragmentUniforms(state1, 1, uniform_data, sizeof(uniform_data)));
    CHECK(!SDL_SetGPURenderStateFragmentUniforms(state1, MAX_UNIFORM_BUFFERS_PER_STAGE, uniform_data, sizeof(uniform_data)));
    CHECK(!SDL_SetGPURenderStateFragmentUniforms(state1, 0, NULL, sizeof(uniform_data)));
    CHECK(SDL_SetGPURenderStateFragmentUniforms(state1, 0, uniform_data, sizeof(uniform_data)));
    CHECK(SDL_SetGPURenderStateFragmentUniforms(state1, 0, uniform_data2, sizeof(uniform_data2)));

    /* Zero-length clears the uniform slot cleanly without crashing */
    CHECK(SDL_SetGPURenderStateFragmentUniforms(state1, 0, NULL, 0));
    CHECK(SDL_SetGPURenderStateFragmentUniforms(state1, 0, uniform_data, sizeof(uniform_data)));

    /* Invalid / zero counts on sampler and storage bindings */
    CHECK(!SDL_SetGPURenderStateSamplerBindings(state1, -1, NULL));
    CHECK(!SDL_SetGPURenderStateSamplerBindings(state1, 1, NULL));
    CHECK(SDL_SetGPURenderStateSamplerBindings(state1, 0, NULL));
    CHECK(!SDL_SetGPURenderStateStorageTextures(state1, -1, NULL));
    CHECK(!SDL_SetGPURenderStateStorageTextures(state1, 1, NULL));
    CHECK(SDL_SetGPURenderStateStorageTextures(state1, 0, NULL));
    CHECK(!SDL_SetGPURenderStateStorageBuffers(state1, -1, NULL));
    CHECK(!SDL_SetGPURenderStateStorageBuffers(state1, 1, NULL));
    CHECK(SDL_SetGPURenderStateStorageBuffers(state1, 0, NULL));

    /* Active draw with valid uniform succeeds */
    CHECK(SDL_SetGPURenderState(renderer, state1));
    DrawRect(renderer, NULL, 1.0f, 2.0f);
    CHECK(SDL_RenderPresent(renderer));
    CHECK(SDL_SetGPURenderState(renderer, NULL));

    SDL_DestroyGPURenderState(state1);
    SDL_DestroyGPURenderState(state0);
    SDL_ReleaseGPUShader(device, shader1);
    SDL_ReleaseGPUShader(device, shader0);
    DestroyRenderer(renderer);
}

/* Streaming textures lock directly into mapped GPU transfer buffers (zero-copy)
 * without keeping a CPU pixel shadow buffer, reuse their transfer buffer across
 * frames, and clean up cleanly if destroyed while locked or if mapping fails. */
static void streaming_texture_zero_copy(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *texture = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 32, 16);
    void *pixels = NULL;
    int pitch = 0;
    int buffers_after_first = 0;
    int i, y, x;

    /* Full lock must return memory inside a mapped Vulkan transfer buffer with 256-byte row alignment */
    REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
    CHECK(FakeFindMappedMemory(pixels) != NULL);
    CHECK_INT(pitch, 256);
    for (y = 0; y < 16; ++y) {
        Uint8 *row = (Uint8 *)pixels + y * pitch;
        for (x = 0; x < 32 * 4; ++x) {
            row[x] = (Uint8)((y * 37 + x * 5) & 0xFF);
        }
    }
    fake_render.num_uploads = 0;
    SDL_UnlockTexture(texture);
    CHECK_INT(fake_render.num_uploads, 1);
    CHECK_INT(fake_render.uploads[0].offset.x, 0);
    CHECK_INT(fake_render.uploads[0].offset.y, 0);
    CHECK_INT((int)fake_render.uploads[0].extent.width, 32);
    CHECK_INT((int)fake_render.uploads[0].extent.height, 16);
    CHECK_INT((int)fake_render.uploads[0].size, 32 * 16 * 4);
    for (y = 0; y < 16; ++y) {
        for (x = 0; x < 32 * 4; ++x) {
            CHECK_INT(fake_render.uploads[0].pixels[y * 32 * 4 + x], (Uint8)((y * 37 + x * 5) & 0xFF));
        }
    }
    CHECK(SDL_RenderPresent(renderer));

    /* Warm up the double-buffered ring, then verify repeated full-frame locks reuse buffers */
    for (i = 0; i < 8; ++i) {
        REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
        CHECK(FakeFindMappedMemory(pixels) != NULL);
        SDL_memset(pixels, (i + 1) * 17, (size_t)pitch * 16);
        SDL_UnlockTexture(texture);
        CHECK(SDL_RenderPresent(renderer));
        if (i == 1) {
            buffers_after_first = FakeCountObjects(VK_OBJECT_TYPE_BUFFER);
        }
    }
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_BUFFER), buffers_after_first);

    /* Partial sub-rect lock uploads exact bytes to the requested sub-region with 256-byte row alignment */
    {
        const SDL_Rect sub = { 5, 3, 7, 4 };
        REQUIRE(SDL_LockTexture(texture, &sub, &pixels, &pitch));
        CHECK(FakeFindMappedMemory(pixels) != NULL);
        CHECK_INT(pitch, 256);
        for (y = 0; y < 4; ++y) {
            Uint8 *row = (Uint8 *)pixels + y * pitch;
            for (x = 0; x < 7 * 4; ++x) {
                row[x] = (Uint8)(0xA0 + y * 7 + x);
            }
        }
        fake_render.num_uploads = 0;
        SDL_UnlockTexture(texture);
        CHECK_INT(fake_render.num_uploads, 1);
        CHECK_INT(fake_render.uploads[0].offset.x, 5);
        CHECK_INT(fake_render.uploads[0].offset.y, 3);
        CHECK_INT((int)fake_render.uploads[0].extent.width, 7);
        CHECK_INT((int)fake_render.uploads[0].extent.height, 4);
        for (y = 0; y < 4; ++y) {
            for (x = 0; x < 7 * 4; ++x) {
                CHECK_INT(fake_render.uploads[0].pixels[y * 7 * 4 + x], (Uint8)(0xA0 + y * 7 + x));
            }
        }
    }

    /* Map failure during SDL_UpdateTexture must not leak the temporary transfer buffer */
    {
        static const Uint8 patch[4 * 2 * 4] = { 0 };
        const SDL_Rect sub = { 0, 0, 4, 2 };
        int before_buffers;

        /* Drain pending deferred destroys from the sub-rect transfer buffer first */
        CHECK(SDL_RenderPresent(renderer));
        CHECK(SDL_RenderPresent(renderer));
        before_buffers = FakeCountObjects(VK_OBJECT_TYPE_BUFFER);
        fake.failing_function = "vkMapMemory";
        fake.failing_after = 0;
        CHECK(!SDL_UpdateTexture(texture, &sub, patch, 4 * 4));
        fake.failing_function = NULL;
        CHECK(SDL_RenderPresent(renderer));
        CHECK(SDL_RenderPresent(renderer));
        CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_BUFFER), before_buffers);
    }

    /* Destroying a texture while locked must unmap and release its transfer buffer cleanly */
    REQUIRE(SDL_LockTexture(texture, NULL, &pixels, &pitch));
    SDL_DestroyTexture(texture);
    CHECK(SDL_RenderPresent(renderer));
    CHECK_INT(fake.num_errors, 0);

    DestroyRenderer(renderer);
}

/* SDL_FlushRenderer() must submit the active GPU command buffer so offscreen
 * render-target loops do not accumulate unbounded cycled buffers or deferred destroys. */
static void flush_submits_command_buffer(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 64, 64);
    SDL_Texture *sprite = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 16, 16);
    int initial_submissions;
    int buffers_after_warmup = 0;
    int cmdbufs_after_warmup = 0;
    int images_after_warmup = 0;
    int submissions_after_loop;
    int i;

    /* Flush any initial upload command buffer from CreateTexture before measuring */
    CHECK(SDL_FlushRenderer(renderer));
    initial_submissions = fake_render.num_submissions;

    /* Flushing with no queued GPU work must not submit redundant empty command buffers */
    CHECK(SDL_FlushRenderer(renderer));
    CHECK_INT(fake_render.num_submissions, initial_submissions);

    REQUIRE(SDL_SetRenderTarget(renderer, target));

    for (i = 0; i < 32; ++i) {
        SDL_Texture *temp_target = CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 16, 16);
        int before_flush;
        REQUIRE(SDL_SetRenderTarget(renderer, temp_target));
        DrawRect(renderer, sprite, (float)(i % 8), (float)(i / 8));
        REQUIRE(SDL_SetRenderTarget(renderer, target));
        DrawRect(renderer, temp_target, (float)(i % 8), (float)(i / 8));
        before_flush = fake_render.num_submissions;
        CHECK(SDL_FlushRenderer(renderer));
        CHECK_INT(fake_render.num_submissions, before_flush + 1);
        SDL_DestroyTexture(temp_target);
        if (i == 2) {
            buffers_after_warmup = FakeCountObjects(VK_OBJECT_TYPE_BUFFER);
            cmdbufs_after_warmup = FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER);
            images_after_warmup = FakeCountObjects(VK_OBJECT_TYPE_IMAGE);
        }
    }

    submissions_after_loop = fake_render.num_submissions;
    CHECK(submissions_after_loop >= initial_submissions + 32);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_BUFFER), buffers_after_warmup);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_COMMAND_BUFFER), cmdbufs_after_warmup);
    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_IMAGE), images_after_warmup);

    /* Another idle flush must remain a no-op */
    CHECK(SDL_FlushRenderer(renderer));
    CHECK_INT(fake_render.num_submissions, submissions_after_loop);
    CHECK_INT(fake.num_errors, 0);

    CHECK(SDL_SetRenderTarget(renderer, NULL));
    SDL_DestroyTexture(sprite);
    SDL_DestroyTexture(target);
    DestroyRenderer(renderer);
}

/* Streaming SDL_UpdateTexture / SDL_UpdateYUVTexture / SDL_UpdateNVTexture must
 * reuse a single cached transfer buffer per texture instead of allocating and
 * destroying new transfer buffers on every frame. */
static void streaming_update_reuses_transfer_buffer(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_Texture *rgba_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 16, 16);
    SDL_Texture *iyuv_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, 16, 16);
    SDL_Texture *nv12_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_NV12, SDL_TEXTUREACCESS_STREAMING, 16, 16);
    Uint8 rgba_pixels[16 * 16 * 4];
    Uint8 y_plane[16 * 16];
    Uint8 u_plane[8 * 8];
    Uint8 v_plane[8 * 8];
    Uint8 uv_plane[8 * 16];
    int buffers_after_warmup = 0;
    int i;

    REQUIRE(rgba_tex != NULL);
    REQUIRE(iyuv_tex != NULL);
    REQUIRE(nv12_tex != NULL);

    for (i = 0; i < 16; ++i) {
        SDL_memset(rgba_pixels, (Uint8)(0x10 + i), sizeof(rgba_pixels));
        SDL_memset(y_plane, (Uint8)(0x20 + i), sizeof(y_plane));
        SDL_memset(u_plane, (Uint8)(0x40 + i), sizeof(u_plane));
        SDL_memset(v_plane, (Uint8)(0x60 + i), sizeof(v_plane));
        SDL_memset(uv_plane, (Uint8)(0x80 + i), sizeof(uv_plane));

        fake_render.num_uploads = 0;
        CHECK(SDL_UpdateTexture(rgba_tex, NULL, rgba_pixels, 16 * 4));
        CHECK_INT(fake_render.num_uploads, 1);
        CHECK_INT(fake_render.uploads[0].pixels[0], (Uint8)(0x10 + i));

        fake_render.num_uploads = 0;
        CHECK(SDL_UpdateYUVTexture(iyuv_tex, NULL, y_plane, 16, u_plane, 8, v_plane, 8));
        CHECK_INT(fake_render.num_uploads, 3);
        CHECK_INT(fake_render.uploads[0].pixels[0], (Uint8)(0x20 + i));
        CHECK_INT(fake_render.uploads[1].pixels[0], (Uint8)(0x40 + i));
        CHECK_INT(fake_render.uploads[2].pixels[0], (Uint8)(0x60 + i));

        fake_render.num_uploads = 0;
        CHECK(SDL_UpdateNVTexture(nv12_tex, NULL, y_plane, 16, uv_plane, 16));
        CHECK_INT(fake_render.num_uploads, 2);
        CHECK_INT(fake_render.uploads[0].pixels[0], (Uint8)(0x20 + i));
        CHECK_INT(fake_render.uploads[1].pixels[0], (Uint8)(0x80 + i));

        CHECK(SDL_RenderPresent(renderer));
        if (i == 2) {
            buffers_after_warmup = FakeCountObjects(VK_OBJECT_TYPE_BUFFER);
        }
    }

    CHECK_INT(FakeCountObjects(VK_OBJECT_TYPE_BUFFER), buffers_after_warmup);
    CHECK_INT(fake.num_errors, 0);

    SDL_DestroyTexture(nv12_tex);
    SDL_DestroyTexture(iyuv_tex);
    SDL_DestroyTexture(rgba_tex);
    DestroyRenderer(renderer);
}

static void dual_source_blend_mode(void)
{
    const SDL_BlendMode dual_mode = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE_MINUS_SRC1_COLOR,
        SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE_MINUS_SRC1_ALPHA,
        SDL_BLENDOPERATION_ADD);
    SDL_Renderer *renderer;
    SDL_PropertiesID props;

    /* Default GPU renderer leaves dual-source blending disabled, so SRC1 custom blend modes are rejected */
    renderer = CreateRenderer();
    CHECK(!SDL_SetRenderDrawBlendMode(renderer, dual_mode));
    DestroyRenderer(renderer);

    /* Enabling FEATURE_DUAL_SOURCE_BLENDING on the GPU renderer allows SRC1 custom blend modes */
    SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan");
    FakeRender_Init();
    window = SDL_CreateWindow("dual_source", 64, 64, 0);
    REQUIRE(window != NULL);
    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DUAL_SOURCE_BLENDING_BOOLEAN, true);
    renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(renderer != NULL);
    CHECK(SDL_SetRenderDrawBlendMode(renderer, dual_mode));
    DestroyRenderer(renderer);
}

/* SDL_CreateGPURenderer() borrows an external SDL_GPUDevice without double-destroying it on SDL_DestroyRenderer(). */
static void borrow_external_gpu_device(void)
{
    SDL_GPUDevice *device;
    SDL_Renderer *renderer;
    SDL_Texture *target;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUBufferCreateInfo buf_info;
    SDL_GPUBuffer *buf;
    SDL_FRect rect = { 2.0f, 2.0f, 12.0f, 12.0f };

    SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan");
    FakeRender_Init();

    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, "vulkan");
    REQUIRE(device != NULL);

    /* 1. Offscreen GPU renderer borrowing external device (NULL window) */
    renderer = SDL_CreateGPURenderer(device, NULL);
    REQUIRE(renderer != NULL);
    CHECK(SDL_GetGPURendererDevice(renderer) == device);

    target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 32, 32);
    REQUIRE(target != NULL);
    CHECK(SDL_SetRenderTarget(renderer, target));
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_RenderFillRect(renderer, &rect));
    CHECK(SDL_FlushRenderer(renderer));
    SDL_DestroyTexture(target);
    SDL_DestroyRenderer(renderer);

    /* External device must remain alive and usable after renderer destruction */
    SDL_zero(buf_info);
    buf_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buf_info.size = 64;
    buf = SDL_CreateGPUBuffer(device, &buf_info);
    REQUIRE(buf != NULL);
    SDL_ReleaseGPUBuffer(device, buf);

    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    /* 2. Windowed GPU renderer borrowing external device */
    window = SDL_CreateWindow("external_gpu", 64, 64, 0);
    REQUIRE(window != NULL);
    renderer = SDL_CreateGPURenderer(device, window);
    REQUIRE(renderer != NULL);
    CHECK(SDL_GetGPURendererDevice(renderer) == device);
    CHECK(SDL_RenderClear(renderer));
    CHECK(SDL_RenderPresent(renderer));
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    window = NULL;

    /* Device still alive and cleanly destroyed by owner */
    cmd = SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd != NULL);
    CHECK(SDL_SubmitGPUCommandBuffer(cmd));

    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake.num_errors, 0);
    CHECK(fake.objects == NULL);
    SDL_Quit();
}

/* During live window resize, an application event watch registered before the
 * renderer must still draw into a backbuffer and swapchain matching the new window size,
 * without stretching or redundant swapchain rebuilds. */
typedef struct GPULiveResizeCtx
{
    SDL_Renderer *renderer;
    int callback_draws;
    int mismatched_extents;
} GPULiveResizeCtx;

static bool SDLCALL GPULiveResizeWatch(void *userdata, SDL_Event *event)
{
    GPULiveResizeCtx *ctx = (GPULiveResizeCtx *)userdata;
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

static void live_resize_syncs_backbuffer_and_swapchain(void)
{
    static const int sizes[][2] = { { 120, 80 }, { 200, 150 }, { 90, 70 }, { 160, 110 } };
    GPULiveResizeCtx ctx;
    SDL_Renderer *renderer;
    int initial_swapchains;
    int i;

    SDL_zero(ctx);
    SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan");
    FakeRender_Init();
    window = SDL_CreateWindow("live_resize_gpu", 64, 64, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);

    /* Register watch BEFORE creating renderer to match apps that hook resize events first */
    REQUIRE(SDL_AddEventWatch(GPULiveResizeWatch, &ctx));

    renderer = SDL_CreateRenderer(window, "gpu");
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
    /* Each distinct size change should recreate the swapchain once, not twice per resize */
    CHECK_INT(fake_queue.num_new_swapchains - initial_swapchains, (int)SDL_arraysize(sizes));

    SDL_RemoveEventWatch(GPULiveResizeWatch, &ctx);
    DestroyRenderer(renderer);
}

static struct
{
    SDL_GPUDevice orig;
    int generate_mipmaps_calls;
    float linear_max_lod;
    float nearest_max_lod;
    float pixelart_max_lod;
    int sampler_calls;
} mipmap_hooks;

static SDL_GPUSampler *MipmapHook_CreateSampler(SDL_GPURenderer *driver_data, const SDL_GPUSamplerCreateInfo *createinfo)
{
    ++mipmap_hooks.sampler_calls;
    if (createinfo->min_filter == SDL_GPU_FILTER_NEAREST) {
        mipmap_hooks.nearest_max_lod = createinfo->max_lod;
    } else if (createinfo->mipmap_mode == SDL_GPU_SAMPLERMIPMAPMODE_LINEAR) {
        mipmap_hooks.linear_max_lod = createinfo->max_lod;
    } else {
        mipmap_hooks.pixelart_max_lod = createinfo->max_lod;
    }
    return mipmap_hooks.orig.CreateSampler(driver_data, createinfo);
}

static void MipmapHook_GenerateMipmaps(SDL_GPUCommandBuffer *command_buffer, SDL_GPUTexture *texture)
{
    ++mipmap_hooks.generate_mipmaps_calls;
    mipmap_hooks.orig.GenerateMipmaps(command_buffer, texture);
}

static void generate_texture_mipmap(void)
{
    SDL_Renderer *renderer = CreateRenderer();
    SDL_GPUDevice *gpu_device = SDL_GetGPURendererDevice(renderer);
    SDL_PropertiesID props;
    SDL_Texture *plain;
    SDL_Texture *mip_tex;
    SDL_Texture *one_by_one;
    SDL_Texture *stream_mip;
    Uint32 pixels[16 * 16];
    void *locked_pixels = NULL;
    int locked_pitch = 0;

    REQUIRE(gpu_device != NULL);
    SDL_zero(mipmap_hooks);
    mipmap_hooks.linear_max_lod = -1.0f;
    mipmap_hooks.nearest_max_lod = -1.0f;
    mipmap_hooks.pixelart_max_lod = -1.0f;
    mipmap_hooks.orig = *gpu_device;
    gpu_device->CreateSampler = MipmapHook_CreateSampler;
    gpu_device->GenerateMipmaps = MipmapHook_GenerateMipmaps;

    CHECK(!SDL_GenerateTextureMipmap(NULL));

    plain = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 16, 16);
    REQUIRE(plain != NULL);
    CHECK(!SDL_GenerateTextureMipmap(plain));
    SDL_DestroyTexture(plain);

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 16);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 16);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTURE_CREATE_MIPMAPS_BOOLEAN, true);
    mip_tex = SDL_CreateTextureWithProperties(renderer, props);
    REQUIRE(mip_tex != NULL);

    SDL_memset(pixels, 0x80, sizeof(pixels));
    REQUIRE(SDL_UpdateTexture(mip_tex, NULL, pixels, 16 * 4));
    CHECK(SDL_GenerateTextureMipmap(mip_tex));
    CHECK_INT(mipmap_hooks.generate_mipmaps_calls, 1);

    /* Verify sampler max_lod enables mipmap sampling for LINEAR/NEAREST and disables it for PIXELART */
    REQUIRE(SDL_SetTextureScaleMode(mip_tex, SDL_SCALEMODE_LINEAR));
    CHECK(SDL_RenderTexture(renderer, mip_tex, NULL, NULL));
    REQUIRE(SDL_SetTextureScaleMode(mip_tex, SDL_SCALEMODE_NEAREST));
    CHECK(SDL_RenderTexture(renderer, mip_tex, NULL, NULL));
    REQUIRE(SDL_SetTextureScaleMode(mip_tex, SDL_SCALEMODE_PIXELART));
    CHECK(SDL_RenderTexture(renderer, mip_tex, NULL, NULL));
    CHECK(SDL_RenderPresent(renderer));
    CHECK(mipmap_hooks.linear_max_lod >= 1000.0f);
    CHECK(mipmap_hooks.nearest_max_lod >= 1000.0f);
    CHECK(mipmap_hooks.pixelart_max_lod == 0.0f);

    /* 1x1 mipmapped texture succeeds cleanly without generating mipmaps */
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 1);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 1);
    one_by_one = SDL_CreateTextureWithProperties(renderer, props);
    REQUIRE(one_by_one != NULL);
    CHECK(SDL_GenerateTextureMipmap(one_by_one));
    CHECK_INT(mipmap_hooks.generate_mipmaps_calls, 1);

    /* Locked streaming mipmapped texture must fail cleanly, then succeed after unlock */
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, 8);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, 8);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
    stream_mip = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    REQUIRE(stream_mip != NULL);
    REQUIRE(SDL_LockTexture(stream_mip, NULL, &locked_pixels, &locked_pitch));
    CHECK(!SDL_GenerateTextureMipmap(stream_mip));
    SDL_memset(locked_pixels, 0xFF, (size_t)locked_pitch * 8);
    SDL_UnlockTexture(stream_mip);
    CHECK(SDL_GenerateTextureMipmap(stream_mip));
    CHECK_INT(mipmap_hooks.generate_mipmaps_calls, 2);

    *gpu_device = mipmap_hooks.orig;
    SDL_DestroyTexture(stream_mip);
    SDL_DestroyTexture(one_by_one);
    SDL_DestroyTexture(mip_tex);
    DestroyRenderer(renderer);
}

static const RegressionCase cases[] = {
    { "out_of_memory_vertices", out_of_memory_vertices },
    { "custom_shader_address_reused", custom_shader_address_reused },
    { "planar_texture_properties", planar_texture_properties },
    { "lock_part_of_yuv_texture", lock_part_of_yuv_texture },
    { "render_target_formats", render_target_formats },
    { "wrap_existing_texture", wrap_existing_texture },
    { "texture_alpha", texture_alpha },
    { "clip_rect_in_viewport", clip_rect_in_viewport },
    { "viewport_after_clip_rect", viewport_after_clip_rect },
    { "fragment_uniform_validation", fragment_uniform_validation },
    { "streaming_texture_zero_copy", streaming_texture_zero_copy },
    { "flush_submits_command_buffer", flush_submits_command_buffer },
    { "streaming_update_reuses_transfer_buffer", streaming_update_reuses_transfer_buffer },
    { "dual_source_blend_mode", dual_source_blend_mode },
    { "borrow_external_gpu_device", borrow_external_gpu_device },
    { "live_resize_syncs_backbuffer_and_swapchain", live_resize_syncs_backbuffer_and_swapchain },
    { "generate_texture_mipmap", generate_texture_mipmap },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
