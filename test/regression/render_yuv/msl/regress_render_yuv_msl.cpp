/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Metal version of the GPU renderer's shader for YUV textures. The Metal shading language is C++, so with a small
 * fake of its library the shader can run on the CPU. That proves the logic, not that Metal accepts the shader.
 */
#include "SDL_internal.h"

#include <metal_stdlib>

#define constant const
#define fragment static
#include "texture_advanced.frag.msl"
#undef constant
#undef fragment

#include "regression.h"

/* These mirror the definitions in SDL_render_gpu.c */
typedef struct ShaderConstants
{
    float output_type;
    float texture_type;
    float input_type;
    float color_scale;

    float texel_width;
    float texel_height;
    float texture_width;
    float texture_height;

    float tonemap_method;
    float tonemap_factor1;
    float tonemap_factor2;
    float sdr_white_point;

    float YCbCr_matrix[16];
} ShaderConstants;

static const float TEXTURETYPE_NV12 = 8;
static const float TEXTURETYPE_NV21 = 9;
static const float TEXTURETYPE_YUV = 10;
static const float INPUTTYPE_SRGB = 1;
static const float OUTPUTTYPE_SRGB = 1;

typedef struct Size
{
    int w, h;
} Size;

/* The shader gets its data by position. The names depend on the compiler that made it. */
template <typename Output, typename Input, typename Constants>
static float4 RunShader(Output (*shader)(Input, const Constants &, texture2d<float>, texture2d<float>, texture2d<float>, sampler, sampler),
                        const ShaderConstants &data, const texture2d<float> *planes, const sampler &samp, const float2 &uv)
{
    Input input = { float4(1.0f), uv };
    Constants constants;
    float4 color;

    SDL_COMPILE_TIME_ASSERT(constants, sizeof(constants) == sizeof(data));
    SDL_COMPILE_TIME_ASSERT(output, sizeof(Output) == sizeof(color));
    SDL_memcpy((void *)&constants, &data, sizeof(data));

    const Output output = shader(input, constants, planes[0], planes[1], planes[2], samp, samp);
    SDL_memcpy((void *)&color, &output, sizeof(color));
    return color;
}

/* The samples of U and V are their column and row, so that a color tells which samples it was made of */
static texture2d<float> CreatePlane(int w, int h, char plane)
{
    float4 *texels = (float4 *)SDL_malloc(w * h * sizeof(*texels));
    const texture2d<float> texture = { texels, w, h };
    int x, y;

    REQUIRE(texels != NULL);
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            const float column = (float)x;
            const float row = (float)y;

            switch (plane) {
            case 'Y':
                texels[y * w + x] = float4(column * 2.0f + row, 0.0f, 0.0f, 1.0f);
                break;
            case 'U':
                texels[y * w + x] = float4(column, 0.0f, 0.0f, 1.0f);
                break;
            case 'V':
                texels[y * w + x] = float4(row, 0.0f, 0.0f, 1.0f);
                break;
            case '2': /* NV12 */
                texels[y * w + x] = float4(column, row, 0.0f, 1.0f);
                break;
            default: /* NV21 */
                texels[y * w + x] = float4(row, column, 0.0f, 1.0f);
                break;
            }
        }
    }
    return texture;
}

/* The sample for a pixel, or a position between two samples if the texture is filtered */
static float GetChromaSample(int pixel, int num_samples, int divisor, bool linear)
{
    if (linear) {
        return SDL_clamp((pixel + 0.5f) / divisor - 0.5f, 0.0f, num_samples - 1.0f);
    }
    return (float)(pixel / divisor);
}

static void CheckTexture(float texture_type, Size size, int divisor, bool linear)
{
    const int chroma_w = (size.w + divisor - 1) / divisor;
    const int chroma_h = (size.h + divisor - 1) / divisor;
    const sampler samp = { linear, !linear };
    /* If the texture is repeated, start with a part of it before its origin */
    const int first = linear ? 0 : -1;
    const int last = linear ? 1 : 2;
    ShaderConstants constants;
    texture2d<float> planes[3];
    int num_wrong = 0;
    int x, y;

    SDL_zero(constants);
    constants.output_type = OUTPUTTYPE_SRGB;
    constants.texture_type = texture_type;
    constants.input_type = INPUTTYPE_SRGB;
    constants.color_scale = 1.0f;
    if (divisor == 2) {
        constants.texel_width = 1.0f / size.w;
        constants.texel_height = 1.0f / size.h;
        constants.texture_width = (float)size.w;
        constants.texture_height = (float)size.h;
    }
    /* Red, green and blue are Y, U and V */
    constants.YCbCr_matrix[4] = 1.0f;
    constants.YCbCr_matrix[9] = 1.0f;
    constants.YCbCr_matrix[14] = 1.0f;

    planes[0] = CreatePlane(size.w, size.h, 'Y');
    planes[1] = CreatePlane(chroma_w, chroma_h, (texture_type == TEXTURETYPE_YUV) ? 'U' : (texture_type == TEXTURETYPE_NV12) ? '2' : '1');
    planes[2] = CreatePlane(chroma_w, chroma_h, 'V');

    for (y = first * size.h; y < last * size.h; ++y) {
        for (x = first * size.w; x < last * size.w; ++x) {
            const int column = (x + size.w) % size.w;
            const int row = (y + size.h) % size.h;
            const float luma = column * 2.0f + row;
            const float u = GetChromaSample(column, chroma_w, divisor, linear);
            const float v = GetChromaSample(row, chroma_h, divisor, linear);
            const float4 color = RunShader(main0, constants, planes, samp, float2((x + 0.5f) / size.w, (y + 0.5f) / size.h));

            if (SDL_fabsf(color.x - luma) > 0.01f || SDL_fabsf(color.y - u) > 0.01f || SDL_fabsf(color.z - v) > 0.01f) {
                if (num_wrong == 0) {
                    printf("type %g, %dx%d%s: pixel %d,%d is %g,%g,%g, expected %g,%g,%g\n", texture_type, size.w, size.h, linear ? ", linear" : "",
                           x, y, color.x, color.y, color.z, luma, u, v);
                }
                ++num_wrong;
            }
        }
    }
    CHECK_INT(num_wrong, 0);

    for (x = 0; x < 3; ++x) {
        SDL_free((void *)planes[x].texels);
    }
}

/* The chroma planes of 4:2:0 textures have (size + 1) / 2 samples, so with an odd size a part of them is not in the texture */
static void chroma_position(void)
{
    static const Size sizes[] = { { 1, 1 }, { 3, 3 }, { 17, 8 }, { 16, 9 }, { 16, 8 }, { 101, 51 }, { 1919, 2 }, { 2, 1079 } };
    int i, linear;

    for (i = 0; i < (int)SDL_arraysize(sizes); ++i) {
        for (linear = 0; linear < 2; ++linear) {
            CheckTexture(TEXTURETYPE_YUV, sizes[i], 2, linear != 0);
            CheckTexture(TEXTURETYPE_NV12, sizes[i], 2, linear != 0);
            CheckTexture(TEXTURETYPE_NV21, sizes[i], 2, linear != 0);
            CheckTexture(TEXTURETYPE_YUV, sizes[i], 1, linear != 0); /* 4:4:4 */
        }
    }
}

static const RegressionCase cases[] = {
    { "chroma_position", chroma_position },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
