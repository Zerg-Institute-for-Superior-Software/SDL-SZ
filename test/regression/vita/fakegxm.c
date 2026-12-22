/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small software version of GXM. It draws right away when it is told to, can only do what SDL's renderer needs, and
 * reports any access to memory that isn't mapped for the GPU.
 *
 * The shaders are recognized by their attributes. The one for textures shows the planes of YUV textures as they are:
 * Y is red, the chroma that comes first in memory is green, and the other one is blue.
 */

#include "SDL_internal.h"

#include "fakegxm.h"

#include <math.h>
#include <stdio.h>
#include <sys/mman.h>

int gxm_faults = 0;
bool gxm_no_low_memory = false;

static void fault(const char *message)
{
    ++gxm_faults;
    printf("GXM: %s\n", message);
    fflush(stdout);
}

/* Memory blocks. The renderer calculates with 32-bit addresses. */

#define MAX_BLOCKS 256

static struct
{
    uint8_t *base;
    size_t size;
    size_t mapped_size;
} blocks[MAX_BLOCKS];

static void *allocate_low_memory(size_t size)
{
    static uintptr_t address = 0x20000000;

    while (address < 0x70000000) {
        void *memory = mmap((void *)address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

        address += (size + 0x1ffff) & ~(uintptr_t)0xffff; /* leaves a gap behind the block */
        if (memory == MAP_FAILED) {
            break;
        }
        if ((uintptr_t)memory + size <= SDL_MAX_UINT32) {
            return memory;
        }
        munmap(memory, size);
    }
    gxm_no_low_memory = true;
    return NULL;
}

SceUID sceKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceUInt32 size, void *options)
{
    int i;

    for (i = 0; i < MAX_BLOCKS; ++i) {
        if (!blocks[i].base) {
            blocks[i].base = (uint8_t *)allocate_low_memory(size);
            blocks[i].size = size;
            blocks[i].mapped_size = 0;
            return blocks[i].base ? (i + 1) : -1;
        }
    }
    return -1;
}

int sceKernelGetMemBlockBase(SceUID id, void **base)
{
    if (id < 1 || id > MAX_BLOCKS || !blocks[id - 1].base) {
        return -1;
    }
    *base = blocks[id - 1].base;
    return 0;
}

int sceKernelFreeMemBlock(SceUID id)
{
    if (id < 1 || id > MAX_BLOCKS || !blocks[id - 1].base) {
        return -1;
    }
    munmap(blocks[id - 1].base, blocks[id - 1].size);
    blocks[id - 1].base = NULL;
    return 0;
}

int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo *info)
{
    info->size_user = 64 * 1024 * 1024;
    info->size_cdram = 16 * 1024 * 1024;
    info->size_phycont = 16 * 1024 * 1024;
    return 0;
}

/* A heap that never uses memory again */

static struct
{
    uint8_t *next;
    uint8_t *end;
} heap;

SceClibMspace sceClibMspaceCreate(void *memory, SceUInt32 size)
{
    heap.next = (uint8_t *)memory;
    heap.end = heap.next + size;
    return &heap;
}

void *sceClibMspaceMemalign(SceClibMspace space, SceUInt32 alignment, SceUInt32 size)
{
    uint8_t *memory = (uint8_t *)(((uintptr_t)heap.next + alignment - 1) & ~(uintptr_t)(alignment - 1));

    if (memory > heap.end || size > (size_t)(heap.end - memory)) {
        return NULL;
    }
    heap.next = memory + size;
    return memory;
}

void sceClibMspaceFree(SceClibMspace space, void *memory)
{
}

void sceClibMspaceDestroy(SceClibMspace space)
{
}

static int set_mapped_size(void *base, size_t size)
{
    int i;

    for (i = 0; i < MAX_BLOCKS; ++i) {
        if (base && blocks[i].base == base) {
            blocks[i].mapped_size = size;
            return 0;
        }
    }
    fault("mapping something that isn't a memory block");
    return -1;
}

int sceGxmMapMemory(void *base, SceUInt32 size, SceGxmMemoryAttribFlags attributes)
{
    return set_mapped_size(base, size);
}

int sceGxmUnmapMemory(void *base)
{
    return set_mapped_size(base, 0);
}

int sceGxmMapVertexUsseMemory(void *base, SceUInt32 size, unsigned int *offset)
{
    *offset = 0;
    return 0;
}

int sceGxmUnmapVertexUsseMemory(void *base)
{
    return 0;
}

int sceGxmMapFragmentUsseMemory(void *base, SceUInt32 size, unsigned int *offset)
{
    *offset = 0;
    return 0;
}

int sceGxmUnmapFragmentUsseMemory(void *base)
{
    return 0;
}

static bool is_mapped(const void *memory, size_t size)
{
    const uint8_t *data = (const uint8_t *)memory;
    int i;

    for (i = 0; i < MAX_BLOCKS; ++i) {
        if (blocks[i].base && data >= blocks[i].base && data + size <= blocks[i].base + blocks[i].mapped_size) {
            return true;
        }
    }
    return false;
}

/* The display */

static SceDisplayFrameBuf displayed;

int sceDisplaySetFrameBuf(const SceDisplayFrameBuf *framebuffer, SceDisplaySetBufSync sync)
{
    displayed = *framebuffer;
    return 0;
}

int sceDisplayGetFrameBuf(SceDisplayFrameBuf *framebuffer, SceDisplaySetBufSync sync)
{
    *framebuffer = displayed;
    return 0;
}

int sceDisplayWaitVblankStart(void)
{
    return 0;
}

int sceCommonDialogUpdate(const SceCommonDialogUpdateParam *param)
{
    return 0;
}

/* The library and its context */

struct SceGxmVertexProgram
{
    SceGxmVertexAttribute attributes[4];
    unsigned int num_attributes;
    unsigned int stride;
};

struct SceGxmFragmentProgram
{
    bool blended;
    SceGxmBlendInfo blend_info;
};

struct SceGxmContext
{
    bool in_scene;
    SceGxmColorSurface color_surface;
    SceGxmDepthStencilSurface stencil_surface;

    float x_offset, x_scale, y_offset, y_scale;
    unsigned int stencil_ref;
    SceGxmStencilFunc stencil_func;
    SceGxmStencilOp stencil_fail;
    SceGxmStencilOp stencil_pass;

    const SceGxmVertexProgram *vertex_program;
    const SceGxmFragmentProgram *fragment_program;
    float vertex_uniforms[16];
    float fragment_uniforms[4];
    SceGxmTexture texture;
    const uint8_t *stream;
};

static SceGxmContext the_context;
static SceGxmInitializeParams library;

int sceGxmInitialize(const SceGxmInitializeParams *params)
{
    library = *params;
    return 0;
}

int sceGxmTerminate(void)
{
    return 0;
}

int sceGxmCreateContext(const SceGxmContextParams *params, SceGxmContext **context)
{
    SDL_zero(the_context);
    the_context.stencil_func = SCE_GXM_STENCIL_FUNC_ALWAYS;
    *context = &the_context;
    return 0;
}

int sceGxmDestroyContext(SceGxmContext *context)
{
    return 0;
}

void sceGxmFinish(SceGxmContext *context)
{
}

int sceGxmSyncObjectCreate(SceGxmSyncObject **sync)
{
    static int object;

    *sync = (SceGxmSyncObject *)&object;
    return 0;
}

int sceGxmSyncObjectDestroy(SceGxmSyncObject *sync)
{
    return 0;
}

int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *old_buffer, SceGxmSyncObject *new_buffer, const void *data)
{
    library.displayQueueCallback(data);
    return 0;
}

int sceGxmDisplayQueueFinish(void)
{
    return 0;
}

/* Surfaces and textures */

int sceGxmColorSurfaceInit(SceGxmColorSurface *surface, SceGxmColorFormat format, int type, int scale_mode, int register_size, unsigned int width, unsigned int height, unsigned int stride, void *data)
{
    surface->data = (uint8_t *)data;
    surface->format = format;
    surface->w = (int)width;
    surface->h = (int)height;
    surface->stride = (int)stride;
    return 0;
}

int sceGxmDepthStencilSurfaceInit(SceGxmDepthStencilSurface *surface, int format, int type, unsigned int stride, void *depth_data, void *stencil_data)
{
    surface->stencil = (uint8_t *)(stencil_data ? stencil_data : depth_data);
    surface->stride = (int)stride;
    return 0;
}

int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *params, SceGxmRenderTarget **target)
{
    *target = (SceGxmRenderTarget *)SDL_malloc(sizeof(**target));
    if (!*target) {
        return -1;
    }
    **target = *params;
    return 0;
}

int sceGxmDestroyRenderTarget(SceGxmRenderTarget *target)
{
    SDL_free(target);
    return 0;
}

int sceGxmTextureInitLinear(SceGxmTexture *texture, const void *data, SceGxmTextureFormat format, unsigned int width, unsigned int height, unsigned int num_mips)
{
    SDL_zerop(texture);
    texture->data = (void *)data;
    texture->format = format;
    texture->w = (int)width;
    texture->h = (int)height;
    return 0;
}

void *sceGxmTextureGetData(const SceGxmTexture *texture)
{
    return texture->data;
}

SceGxmTextureFormat sceGxmTextureGetFormat(const SceGxmTexture *texture)
{
    return texture->format;
}

int sceGxmTextureSetUAddrMode(SceGxmTexture *texture, SceGxmTextureAddrMode mode)
{
    texture->u_mode = mode;
    return 0;
}

int sceGxmTextureSetVAddrMode(SceGxmTexture *texture, SceGxmTextureAddrMode mode)
{
    texture->v_mode = mode;
    return 0;
}

int sceGxmTextureSetMinFilter(SceGxmTexture *texture, SceGxmTextureFilter filter)
{
    texture->min_filter = filter;
    return 0;
}

int sceGxmTextureSetMagFilter(SceGxmTexture *texture, SceGxmTextureFilter filter)
{
    texture->mag_filter = filter;
    return 0;
}

/* Shaders */

enum
{
    PARAMETER_POSITION,
    PARAMETER_TEXCOORD,
    PARAMETER_COLOR,
    PARAMETER_CLEAR_COLOR,
    PARAMETER_MATRIX,
    NUM_PARAMETERS
};

static const SceGxmProgramParameter parameters[NUM_PARAMETERS] = {
    { "aPosition", PARAMETER_POSITION },
    { "aTexcoord", PARAMETER_TEXCOORD },
    { "aColor", PARAMETER_COLOR },
    { "uClearColor", PARAMETER_CLEAR_COLOR },
    { "wvp", PARAMETER_MATRIX }
};

int sceGxmProgramCheck(const SceGxmProgram *program)
{
    return 0;
}

const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *program, const char *name)
{
    int i;

    for (i = 0; i < NUM_PARAMETERS; ++i) {
        if (SDL_strcmp(parameters[i].name, name) == 0) {
            return &parameters[i];
        }
    }
    return NULL;
}

unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *parameter)
{
    return parameter->index;
}

int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *params, SceGxmShaderPatcher **patcher)
{
    static int object;

    *patcher = (SceGxmShaderPatcher *)&object;
    return 0;
}

int sceGxmShaderPatcherDestroy(SceGxmShaderPatcher *patcher)
{
    return 0;
}

int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *patcher, const SceGxmProgram *program, SceGxmShaderPatcherId *id)
{
    *id = program;
    return 0;
}

int sceGxmShaderPatcherUnregisterProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id)
{
    return 0;
}

int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *attributes, unsigned int num_attributes, const SceGxmVertexStream *streams, unsigned int num_streams, SceGxmVertexProgram **program)
{
    SceGxmVertexProgram *result = (SceGxmVertexProgram *)SDL_calloc(1, sizeof(*result));

    if (!result) {
        return -1;
    }
    SDL_memcpy(result->attributes, attributes, num_attributes * sizeof(*attributes));
    result->num_attributes = num_attributes;
    result->stride = streams[0].stride;
    *program = result;
    return 0;
}

int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id, int output_format, int multisample_mode, const SceGxmBlendInfo *blend_info, const SceGxmProgram *vertex_program, SceGxmFragmentProgram **program)
{
    SceGxmFragmentProgram *result = (SceGxmFragmentProgram *)SDL_calloc(1, sizeof(*result));

    if (!result) {
        return -1;
    }
    if (blend_info) {
        result->blended = true;
        result->blend_info = *blend_info;
    }
    *program = result;
    return 0;
}

int sceGxmShaderPatcherReleaseVertexProgram(SceGxmShaderPatcher *patcher, SceGxmVertexProgram *program)
{
    SDL_free(program);
    return 0;
}

int sceGxmShaderPatcherReleaseFragmentProgram(SceGxmShaderPatcher *patcher, SceGxmFragmentProgram *program)
{
    SDL_free(program);
    return 0;
}

/* The state for drawing */

int sceGxmBeginScene(SceGxmContext *context, unsigned int flags, const SceGxmRenderTarget *target, const void *valid_region, SceGxmSyncObject *vertex_sync, SceGxmSyncObject *fragment_sync, const SceGxmColorSurface *color_surface, const SceGxmDepthStencilSurface *depth_stencil_surface)
{
    if (context->in_scene) {
        fault("beginning a scene in a scene");
    }
    context->in_scene = true;
    context->color_surface = *color_surface;
    context->stencil_surface = *depth_stencil_surface;
    context->x_scale = context->x_offset = color_surface->w * 0.5f;
    context->y_offset = color_surface->h * 0.5f;
    context->y_scale = -context->y_offset;
    return 0;
}

int sceGxmEndScene(SceGxmContext *context, const void *vertex_notification, const void *fragment_notification)
{
    if (!context->in_scene) {
        fault("ending no scene");
    }
    context->in_scene = false;
    return 0;
}

void sceGxmSetViewport(SceGxmContext *context, float x_offset, float x_scale, float y_offset, float y_scale, float z_offset, float z_scale)
{
    context->x_offset = x_offset;
    context->x_scale = x_scale;
    context->y_offset = y_offset;
    context->y_scale = y_scale;
}

void sceGxmSetFrontStencilRef(SceGxmContext *context, unsigned int ref)
{
    context->stencil_ref = ref;
}

void sceGxmSetFrontStencilFunc(SceGxmContext *context, SceGxmStencilFunc func, SceGxmStencilOp stencil_fail, SceGxmStencilOp depth_fail, SceGxmStencilOp depth_pass, unsigned char compare_mask, unsigned char write_mask)
{
    if (compare_mask != 0xff || write_mask != 0xff) {
        fault("masks of the stencil aren't implemented");
    }
    context->stencil_func = func;
    context->stencil_fail = stencil_fail;
    context->stencil_pass = depth_pass;
}

void sceGxmSetFrontPolygonMode(SceGxmContext *context, SceGxmPolygonMode mode)
{
}

int sceGxmSetYuvProfile(SceGxmContext *context, unsigned int index, SceGxmYuvProfile profile)
{
    return 0;
}

void sceGxmSetVertexProgram(SceGxmContext *context, const SceGxmVertexProgram *program)
{
    context->vertex_program = program;
}

void sceGxmSetFragmentProgram(SceGxmContext *context, const SceGxmFragmentProgram *program)
{
    context->fragment_program = program;
}

int sceGxmSetFragmentTexture(SceGxmContext *context, unsigned int index, const SceGxmTexture *texture)
{
    context->texture = *texture;
    return 0;
}

int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *context, void **buffer)
{
    *buffer = context->vertex_uniforms;
    return 0;
}

int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *context, void **buffer)
{
    *buffer = context->fragment_uniforms;
    return 0;
}

int sceGxmSetUniformDataF(void *buffer, const SceGxmProgramParameter *parameter, unsigned int offset, unsigned int count, const float *data)
{
    SDL_memcpy((float *)buffer + offset, data, count * sizeof(*data));
    return 0;
}

int sceGxmSetVertexStream(SceGxmContext *context, unsigned int index, const void *data)
{
    context->stream = (const uint8_t *)data;
    return 0;
}

/* Drawing */

typedef struct
{
    float x, y;
    float u, v;
    float color[4];
} Vertex;

static int wrap(int position, int size, SceGxmTextureAddrMode mode)
{
    if (mode == SCE_GXM_TEXTURE_ADDR_CLAMP) {
        return SDL_clamp(position, 0, size - 1);
    }
    return ((position % size) + size) % size;
}

static void get_texel(const SceGxmTexture *texture, int x, int y, float color[4])
{
    const uint8_t *data = (const uint8_t *)texture->data;
    const uint8_t *chroma = data + texture->w * texture->h;
    const int chroma_w = texture->w / 2;
    const int chroma_h = (texture->h + 1) / 2;
    const uint8_t *texel;

    x = wrap(x, texture->w, texture->u_mode);
    y = wrap(y, texture->h, texture->v_mode);
    color[3] = 1.0f;
    switch (texture->format) {
    case SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR:
    case SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB:
        texel = data + (y * ((texture->w + 7) & ~7) + x) * 4;
        color[0] = texel[(texture->format == SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR) ? 0 : 2] / 255.0f;
        color[1] = texel[1] / 255.0f;
        color[2] = texel[(texture->format == SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR) ? 2 : 0] / 255.0f;
        color[3] = texel[3] / 255.0f;
        break;
    case SCE_GXM_TEXTURE_FORMAT_YUV420P2_CSC0:
    case SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC0:
        texel = chroma + (y / 2 * chroma_w + x / 2) * 2;
        color[0] = data[y * texture->w + x] / 255.0f;
        color[1] = texel[0] / 255.0f;
        color[2] = texel[1] / 255.0f;
        break;
    case SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC0:
    case SCE_GXM_TEXTURE_FORMAT_YVU420P3_CSC0:
        texel = chroma + y / 2 * chroma_w + x / 2;
        color[0] = data[y * texture->w + x] / 255.0f;
        color[1] = texel[0] / 255.0f;
        color[2] = texel[chroma_w * chroma_h] / 255.0f;
        break;
    default:
        fault("the format of the texture isn't implemented");
        break;
    }
}

static void sample_texture(const SceGxmTexture *texture, float u, float v, float color[4])
{
    if (texture->mag_filter == SCE_GXM_TEXTURE_FILTER_LINEAR) {
        const float x = u * texture->w - 0.5f;
        const float y = v * texture->h - 0.5f;
        const int x0 = (int)floorf(x);
        const int y0 = (int)floorf(y);
        const float fx = x - x0;
        const float fy = y - y0;
        float texels[4][4];
        int i;

        for (i = 0; i < 4; ++i) {
            get_texel(texture, x0 + (i & 1), y0 + (i >> 1), texels[i]);
        }
        for (i = 0; i < 4; ++i) {
            color[i] = (texels[0][i] * (1.0f - fx) + texels[1][i] * fx) * (1.0f - fy) +
                       (texels[2][i] * (1.0f - fx) + texels[3][i] * fx) * fy;
        }
    } else {
        get_texel(texture, (int)floorf(u * texture->w), (int)floorf(v * texture->h), color);
    }
}

static float get_blend_factor(int factor, const float *src, const float *dst, int channel)
{
    switch (factor) {
    case SCE_GXM_BLEND_FACTOR_ONE:
        return 1.0f;
    case SCE_GXM_BLEND_FACTOR_SRC_COLOR:
        return src[channel];
    case SCE_GXM_BLEND_FACTOR_SRC_ALPHA:
        return src[3];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:
        return 1.0f - src[3];
    case SCE_GXM_BLEND_FACTOR_DST_COLOR:
        return dst[channel];
    case SCE_GXM_BLEND_FACTOR_DST_ALPHA:
        return dst[3];
    default:
        return 0.0f;
    }
}

static const SceGxmVertexAttribute *find_attribute(const SceGxmVertexProgram *program, unsigned int index)
{
    unsigned int i;

    for (i = 0; i < program->num_attributes; ++i) {
        if (program->attributes[i].regIndex == index) {
            return &program->attributes[i];
        }
    }
    return NULL;
}

static uint8_t *get_pixel_address(const SceGxmColorSurface *surface, int x, int y)
{
    return surface->data + (y * surface->stride + x) * 4;
}

static void draw_pixel(SceGxmContext *context, int x, int y, const Vertex *vertex)
{
    const SceGxmColorSurface *surface = &context->color_surface;
    uint8_t *stencil = &context->stencil_surface.stencil[y * context->stencil_surface.stride + x];
    const bool visible = (context->stencil_func == SCE_GXM_STENCIL_FUNC_ALWAYS) ||
                         (context->stencil_func == SCE_GXM_STENCIL_FUNC_EQUAL && *stencil == context->stencil_ref);
    const SceGxmStencilOp op = visible ? context->stencil_pass : context->stencil_fail;
    const SceGxmBlendInfo *blend_info = &context->fragment_program->blend_info;
    uint8_t *pixel;
    float src[4], dst[4];
    int i;

    if (op != SCE_GXM_STENCIL_OP_KEEP) {
        *stencil = (op == SCE_GXM_STENCIL_OP_REPLACE) ? (uint8_t)context->stencil_ref : 0;
    }
    if (!visible) {
        return;
    }

    if (!find_attribute(context->vertex_program, PARAMETER_COLOR)) {
        SDL_memcpy(src, context->fragment_uniforms, sizeof(src));
    } else if (!find_attribute(context->vertex_program, PARAMETER_TEXCOORD)) {
        SDL_memcpy(src, vertex->color, sizeof(src));
    } else {
        sample_texture(&context->texture, vertex->u, vertex->v, src);
        for (i = 0; i < 4; ++i) {
            src[i] *= vertex->color[i];
        }
    }

    pixel = get_pixel_address(surface, x, y);
    for (i = 0; i < 4; ++i) {
        dst[i] = pixel[i] / 255.0f;
        src[i] = SDL_clamp(src[i], 0.0f, 1.0f);
    }
    for (i = 0; i < 4; ++i) {
        const int func = (i < 3) ? blend_info->colorFunc : blend_info->alphaFunc;
        float result = src[i];

        if (context->fragment_program->blended && func == SCE_GXM_BLEND_FUNC_ADD) {
            result = src[i] * get_blend_factor((i < 3) ? blend_info->colorSrc : blend_info->alphaSrc, src, dst, i) +
                     dst[i] * get_blend_factor((i < 3) ? blend_info->colorDst : blend_info->alphaDst, src, dst, i);
        }
        pixel[i] = (uint8_t)(SDL_min(result, 1.0f) * 255.0f + 0.5f);
    }
}

/* This has no rounding errors, so triangles that share an edge have no gap */
static double get_edge(const Vertex *a, const Vertex *b, double x, double y)
{
    return ((double)b->x - a->x) * (y - a->y) - ((double)b->y - a->y) * (x - a->x);
}

/* Pixels on an edge belong to the triangle if it's a left or a top edge */
static bool is_inside(double edge, const Vertex *a, const Vertex *b)
{
    return edge > 0.0 || (edge == 0.0 && (b->y < a->y || (b->y == a->y && b->x > a->x)));
}

static void draw_triangle(SceGxmContext *context, const Vertex *a, const Vertex *b, const Vertex *c)
{
    double area = get_edge(a, b, c->x, c->y);
    int x_min, x_max, y_min, y_max, x, y, i;

    if (area == 0.0) {
        return;
    }
    if (area < 0.0) {
        const Vertex *swap = b;
        b = c;
        c = swap;
        area = -area;
    }

    x_min = (int)SDL_max(floorf(SDL_min(a->x, SDL_min(b->x, c->x))), 0.0f);
    y_min = (int)SDL_max(floorf(SDL_min(a->y, SDL_min(b->y, c->y))), 0.0f);
    x_max = (int)SDL_min(ceilf(SDL_max(a->x, SDL_max(b->x, c->x))), (float)context->color_surface.w);
    y_max = (int)SDL_min(ceilf(SDL_max(a->y, SDL_max(b->y, c->y))), (float)context->color_surface.h);

    for (y = y_min; y < y_max; ++y) {
        for (x = x_min; x < x_max; ++x) {
            const double edge_a = get_edge(b, c, x + 0.5, y + 0.5);
            const double edge_b = get_edge(c, a, x + 0.5, y + 0.5);
            const double edge_c = get_edge(a, b, x + 0.5, y + 0.5);
            Vertex vertex;

            if (!is_inside(edge_a, b, c) || !is_inside(edge_b, c, a) || !is_inside(edge_c, a, b)) {
                continue;
            }
            vertex.x = x + 0.5f;
            vertex.y = y + 0.5f;
            vertex.u = (float)((a->u * edge_a + b->u * edge_b + c->u * edge_c) / area);
            vertex.v = (float)((a->v * edge_a + b->v * edge_b + c->v * edge_c) / area);
            for (i = 0; i < 4; ++i) {
                vertex.color[i] = (float)((a->color[i] * edge_a + b->color[i] * edge_b + c->color[i] * edge_c) / area);
            }
            draw_pixel(context, x, y, &vertex);
        }
    }
}

static void draw_point(SceGxmContext *context, const Vertex *vertex)
{
    const int x = (int)floorf(vertex->x);
    const int y = (int)floorf(vertex->y);

    if (x >= 0 && y >= 0 && x < context->color_surface.w && y < context->color_surface.h) {
        draw_pixel(context, x, y, vertex);
    }
}

static void draw_line(SceGxmContext *context, const Vertex *a, const Vertex *b)
{
    const int num_steps = (int)ceilf(SDL_max(fabsf(b->x - a->x), fabsf(b->y - a->y)));
    int i;

    for (i = 0; i <= num_steps; ++i) {
        const float position = num_steps ? ((float)i / num_steps) : 0.0f;
        Vertex vertex = *a;

        vertex.x += (b->x - a->x) * position;
        vertex.y += (b->y - a->y) * position;
        draw_point(context, &vertex);
    }
}

/* Runs the vertex shader */
static bool get_vertex(const SceGxmContext *context, const uint16_t *indices, unsigned int index, Vertex *vertex)
{
    const SceGxmVertexProgram *program = context->vertex_program;
    const float *m = context->vertex_uniforms;
    const uint8_t *data;
    float values[NUM_PARAMETERS][4];
    float x, y;
    unsigned int i;

    if (!is_mapped(&indices[index], sizeof(*indices))) {
        fault("an index is read from memory that isn't mapped");
        return false;
    }
    data = context->stream + indices[index] * program->stride;
    if (!is_mapped(data, program->stride)) {
        fault("a vertex is read from memory that isn't mapped");
        return false;
    }

    SDL_zeroa(values);
    for (i = 0; i < program->num_attributes; ++i) {
        const SceGxmVertexAttribute *attribute = &program->attributes[i];

        SDL_memcpy(values[attribute->regIndex], data + attribute->offset, attribute->componentCount * sizeof(float));
    }

    x = values[PARAMETER_POSITION][0];
    y = values[PARAMETER_POSITION][1];
    if (find_attribute(program, PARAMETER_COLOR)) {
        const float x_in = x;

        x = m[0] * x_in + m[4] * y + m[12];
        y = m[1] * x_in + m[5] * y + m[13];
    }
    vertex->x = SDL_roundf((context->x_offset + context->x_scale * x) * 256.0f) / 256.0f;
    vertex->y = SDL_roundf((context->y_offset + context->y_scale * y) * 256.0f) / 256.0f;
    vertex->u = values[PARAMETER_TEXCOORD][0];
    vertex->v = values[PARAMETER_TEXCOORD][1];
    SDL_memcpy(vertex->color, values[PARAMETER_COLOR], sizeof(vertex->color));
    return true;
}

int sceGxmDraw(SceGxmContext *context, SceGxmPrimitiveType primitive, SceGxmIndexFormat format, const void *indices, unsigned int count)
{
    unsigned int num_vertices = 3; /* of each primitive */
    unsigned int step = 3;
    unsigned int i, j;

    if (!context->in_scene) {
        fault("drawing without a scene");
        return -1;
    }
    if (context->color_surface.format != SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR) {
        fault("the format of the surface isn't implemented");
        return -1;
    }

    if (primitive == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP) {
        step = 1;
    } else if (primitive == SCE_GXM_PRIMITIVE_LINES) {
        num_vertices = step = 2;
    } else if (primitive == SCE_GXM_PRIMITIVE_POINTS) {
        num_vertices = step = 1;
    }

    for (i = 0; i + num_vertices <= count; i += step) {
        Vertex vertices[3];

        for (j = 0; j < num_vertices; ++j) {
            if (!get_vertex(context, (const uint16_t *)indices, i + j, &vertices[j])) {
                return -1;
            }
        }
        if (num_vertices == 3) {
            draw_triangle(context, &vertices[0], &vertices[1], &vertices[2]);
        } else if (num_vertices == 2) {
            draw_line(context, &vertices[0], &vertices[1]);
        } else {
            draw_point(context, &vertices[0]);
        }
    }
    return 0;
}

bool gxm_get_pixel(int x, int y, uint8_t rgba[4])
{
    const SceGxmColorSurface *surface = &the_context.color_surface;

    if (x < 0 || y < 0 || x >= surface->w || y >= surface->h) {
        return false;
    }
    SDL_memcpy(rgba, get_pixel_address(surface, x, y), 4);
    return true;
}
