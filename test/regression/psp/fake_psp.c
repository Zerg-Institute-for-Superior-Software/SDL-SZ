/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The video memory and the graphics engine (GE) of the PSP.
 *
 * The GE runs each command at once, so sceGuSync() has nothing to wait for. It draws points, triangles and sprites
 * in screen coordinates. Textures are always sampled with the nearest filter. The depth, stencil and alpha tests
 * aren't implemented, and the alpha channel of the draw buffer only changes when it is cleared.
 */
#include "SDL_internal.h"

#include "fake_psp.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#define VRAM_SIZE 0x200000

/* Addresses in the video memory are recognized by their value */
#define VRAM ((Uint8 *)(uintptr_t)0x04000000)

#define MAX_COORD 1024

typedef struct
{
    float u, v;
    u32 color;
    float x, y;
} Vertex;

static struct
{
    size_t offset;
    size_t size;
} blocks[64]; /* sorted by offset */
static int num_blocks;

static struct
{
    bool enabled[GU_STATES];
    u32 color;
    u32 clear_color;
    u32 clear_stencil;
    int shade_model;

    int draw_format;
    int draw_stride;
    Uint8 *draw_buffer;
    Uint8 *disp_buffer;
    int width, height;

    int scissor_start[2];
    int scissor_end[2];

    int blend_src, blend_dst;
    u32 blend_src_fix, blend_dst_fix;

    int tex_format;
    int tex_width, tex_height, tex_stride;
    int tex_func;
    int tex_wrap[2];
    bool tex_swizzled;
    const Uint8 *tex_data;
} ge;

int fake_psp_gu_contexts;

/* Kernel and display */

int sceKernelRegisterSubIntrHandler(int intno, int no, void *handler, void *arg)
{
    return 0;
}

int sceKernelReleaseSubIntrHandler(int intno, int no)
{
    return 0;
}

int sceKernelEnableSubIntr(int intno, int no)
{
    return 0;
}

int sceKernelDisableSubIntr(int intno, int no)
{
    return 0;
}

void sceKernelDcacheWritebackAll(void)
{
}

void sceKernelDcacheWritebackRange(const void *p, unsigned int size)
{
}

int sceDisplayWaitVblankStart(void)
{
    return 0;
}

int sceDisplayWaitVblankStartCB(void)
{
    return 0;
}

/* Video memory */

bool FakePSP_Init(void)
{
    static bool initialized;

    if (!initialized) {
        void *memory = mmap(VRAM, VRAM_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        void *heap = malloc(1);
        /* The heap has to be above the video memory, as on the PSP */
        initialized = (memory == VRAM) && ((uintptr_t)heap > (uintptr_t)VRAM);
        free(heap);
    }
    return initialized;
}

void *vrelptr(void *ptr)
{
    return (void *)((uintptr_t)ptr - (uintptr_t)VRAM);
}

void *vabsptr(void *ptr)
{
    return (void *)((uintptr_t)ptr + (uintptr_t)VRAM);
}

/* The size of the free space in front of a block, or behind the last one */
static size_t GetGap(int index, size_t *offset)
{
    const size_t end = (index < num_blocks) ? blocks[index].offset : VRAM_SIZE;

    *offset = (index > 0) ? (blocks[index - 1].offset + blocks[index - 1].size) : 0;
    return end - *offset;
}

void *vramalloc(size_t size)
{
    size_t offset;
    int i;

    size = (size + 15) & ~(size_t)15;
    for (i = 0; i <= num_blocks; ++i) {
        if (GetGap(i, &offset) >= size && num_blocks < (int)SDL_arraysize(blocks)) {
            memmove(&blocks[i + 1], &blocks[i], (num_blocks - i) * sizeof(blocks[0]));
            blocks[i].offset = offset;
            blocks[i].size = size;
            ++num_blocks;
            memset(VRAM + offset, 0xCD, size);
            return VRAM + offset;
        }
    }
    return NULL;
}

void vfree(void *ptr)
{
    int i;

    for (i = 0; i < num_blocks; ++i) {
        if (VRAM + blocks[i].offset == ptr) {
            memset(ptr, 0xDD, blocks[i].size);
            --num_blocks;
            memmove(&blocks[i], &blocks[i + 1], (num_blocks - i) * sizeof(blocks[0]));
            break;
        }
    }
}

size_t vmemavail(void)
{
    size_t offset;
    size_t total = 0;
    int i;

    for (i = 0; i <= num_blocks; ++i) {
        total += GetGap(i, &offset);
    }
    return total;
}

size_t vlargestblock(void)
{
    size_t offset;
    size_t largest = 0;
    int i;

    for (i = 0; i <= num_blocks; ++i) {
        const size_t gap = GetGap(i, &offset);
        largest = SDL_max(largest, gap);
    }
    return largest;
}

/* Colors. Everything is GU_RGBA() inside of the GE. */

static int GetChannel(u32 color, int channel)
{
    return (color >> (channel * 8)) & 0xFF;
}

static int GetPixelSize(int format)
{
    return (format == GU_PSM_8888) ? 4 : 2;
}

static const int channel_bits[3][4] = {
    { 5, 6, 5, 0 }, /* GU_PSM_5650 */
    { 5, 5, 5, 1 }, /* GU_PSM_5551 */
    { 4, 4, 4, 4 }  /* GU_PSM_4444 */
};

static u32 ReadPixel(int format, const Uint8 *src)
{
    u32 color = 0;
    Uint16 pixel;
    int shift = 0;
    int i;

    if (format == GU_PSM_8888) {
        memcpy(&color, src, sizeof(color));
        return color;
    }

    memcpy(&pixel, src, sizeof(pixel));
    for (i = 0; i < 4; ++i) {
        const int bits = channel_bits[format][i];
        const u32 max = (1u << bits) - 1;
        const u32 value = bits ? (((pixel >> shift) & max) * 255 + max / 2) / max : 255;
        color |= value << (i * 8);
        shift += bits;
    }
    return color;
}

static void WritePixel(int format, Uint8 *dst, u32 color)
{
    Uint16 pixel = 0;
    int shift = 0;
    int i;

    if (format == GU_PSM_8888) {
        memcpy(dst, &color, sizeof(color));
        return;
    }

    for (i = 0; i < 4; ++i) {
        const int bits = channel_bits[format][i];
        pixel |= (Uint16)((GetChannel(color, i) >> (8 - bits)) << shift);
        shift += bits;
    }
    memcpy(dst, &pixel, sizeof(pixel));
}

/* Drawing */

static Uint8 *GetDrawPixel(int x, int y)
{
    const size_t offset = ((size_t)y * ge.draw_stride + x) * GetPixelSize(ge.draw_format);
    Uint8 *pixel = ge.draw_buffer + offset;

    if (pixel + sizeof(u32) > VRAM + VRAM_SIZE) {
        printf("pixel %d,%d isn't in the video memory\n", x, y);
        fflush(stdout);
        exit(1);
    }
    return pixel;
}

u32 FakePSP_ReadPixel(int x, int y)
{
    return ReadPixel(ge.draw_format, GetDrawPixel(x, y));
}

static int WrapTexCoord(float coord, int size, int mode)
{
    const int value = (int)SDL_floorf(coord);

    if (mode == GU_REPEAT) {
        return value & (size - 1); /* the size is a power of two */
    }
    return SDL_clamp(value, 0, size - 1);
}

static u32 SampleTexture(float u, float v)
{
    const int size = GetPixelSize(ge.tex_format);
    const size_t pitch = (size_t)ge.tex_stride * size;
    const size_t x = (size_t)WrapTexCoord(u, ge.tex_width, ge.tex_wrap[0]) * size;
    const size_t y = (size_t)WrapTexCoord(v, ge.tex_height, ge.tex_wrap[1]);
    size_t offset;

    if (ge.tex_swizzled) {
        /* Blocks of 16 bytes and 8 rows, one after the other */
        offset = (y / 8) * pitch * 8 + (x / 16) * 128 + (y % 8) * 16 + (x % 16);
    } else {
        offset = y * pitch + x;
    }
    return ReadPixel(ge.tex_format, ge.tex_data + offset);
}

static int GetBlendFactor(int factor, u32 fix, u32 src, u32 dst, int channel)
{
    switch (factor) {
    case GU_SRC_COLOR:
        return GetChannel(src, channel);
    case GU_DST_COLOR:
        return GetChannel(dst, channel);
    case GU_SRC_ALPHA:
        return GetChannel(src, 3);
    case GU_ONE_MINUS_SRC_ALPHA:
        return 255 - GetChannel(src, 3);
    default:
        return GetChannel(fix, channel);
    }
}

static void DrawPixel(int x, int y, const Vertex *vertex)
{
    u32 src = vertex->color;
    u32 dst, result;
    Uint8 *pixel;
    int i;

    if (ge.enabled[GU_SCISSOR_TEST] &&
        (x < ge.scissor_start[0] || x > ge.scissor_end[0] || y < ge.scissor_start[1] || y > ge.scissor_end[1])) {
        return;
    }

    if (ge.enabled[GU_TEXTURE_2D]) {
        const u32 texel = SampleTexture(vertex->u, vertex->v);
        if (ge.tex_func == GU_TFX_MODULATE) {
            result = 0;
            for (i = 0; i < 4; ++i) {
                result |= (u32)((GetChannel(src, i) * GetChannel(texel, i) + 127) / 255) << (i * 8);
            }
            src = result;
        } else {
            src = texel;
        }
    }

    pixel = GetDrawPixel(x, y);
    dst = ReadPixel(ge.draw_format, pixel);
    result = dst & 0xFF000000;
    for (i = 0; i < 3; ++i) {
        int value = GetChannel(src, i);
        if (ge.enabled[GU_BLEND]) {
            value = (value * GetBlendFactor(ge.blend_src, ge.blend_src_fix, src, dst, i) +
                     GetChannel(dst, i) * GetBlendFactor(ge.blend_dst, ge.blend_dst_fix, src, dst, i) + 127) / 255;
            value = SDL_min(value, 255);
        }
        result |= (u32)value << (i * 8);
    }
    WritePixel(ge.draw_format, pixel, result);
}

/* The first pixel with a center that isn't left of this position */
static int GetFirstPixel(float position)
{
    return (int)SDL_ceilf(SDL_clamp(position, 0.0f, (float)MAX_COORD) - 0.5f);
}

static void DrawSprite(const Vertex *a, const Vertex *b)
{
    const int right = GetFirstPixel(SDL_max(a->x, b->x));
    const int bottom = GetFirstPixel(SDL_max(a->y, b->y));
    int x, y;

    for (y = GetFirstPixel(SDL_min(a->y, b->y)); y < bottom; ++y) {
        for (x = GetFirstPixel(SDL_min(a->x, b->x)); x < right; ++x) {
            Vertex pixel = *b;
            pixel.u = a->u + (b->u - a->u) * ((float)x + 0.5f - a->x) / (b->x - a->x);
            pixel.v = a->v + (b->v - a->v) * ((float)y + 0.5f - a->y) / (b->y - a->y);
            DrawPixel(x, y, &pixel);
        }
    }
}

/* Twice the area of a triangle, positive if the points are in clockwise order on the screen */
static float GetArea(const Vertex *a, const Vertex *b, float x, float y)
{
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

/* Pixels on a shared edge belong to only one of the triangles */
static bool IsInside(float area, const Vertex *a, const Vertex *b)
{
    return area > 0.0f || (area == 0.0f && (b->y < a->y || (b->y == a->y && b->x > a->x)));
}

static void DrawTriangle(const Vertex *a, const Vertex *b, const Vertex *c)
{
    const u32 flat_color = c->color;
    float area = GetArea(a, b, c->x, c->y);
    int right, bottom;
    int x, y, i;

    if (area == 0.0f) {
        return;
    }
    if (area < 0.0f) {
        const Vertex *swap = b;
        b = c;
        c = swap;
        area = -area;
    }

    right = GetFirstPixel(SDL_max(a->x, SDL_max(b->x, c->x)));
    bottom = GetFirstPixel(SDL_max(a->y, SDL_max(b->y, c->y)));
    for (y = GetFirstPixel(SDL_min(a->y, SDL_min(b->y, c->y))); y < bottom; ++y) {
        for (x = GetFirstPixel(SDL_min(a->x, SDL_min(b->x, c->x))); x < right; ++x) {
            const float center_x = (float)x + 0.5f;
            const float center_y = (float)y + 0.5f;
            const float area_a = GetArea(b, c, center_x, center_y);
            const float area_b = GetArea(c, a, center_x, center_y);
            const float area_c = GetArea(a, b, center_x, center_y);
            Vertex pixel;

            if (!IsInside(area_a, b, c) || !IsInside(area_b, c, a) || !IsInside(area_c, a, b)) {
                continue;
            }

            pixel.x = center_x;
            pixel.y = center_y;
            pixel.u = (a->u * area_a + b->u * area_b + c->u * area_c) / area;
            pixel.v = (a->v * area_a + b->v * area_b + c->v * area_c) / area;
            pixel.color = flat_color;
            if (ge.shade_model == GU_SMOOTH) {
                pixel.color = 0;
                for (i = 0; i < 4; ++i) {
                    const float value = ((float)GetChannel(a->color, i) * area_a + (float)GetChannel(b->color, i) * area_b + (float)GetChannel(c->color, i) * area_c) / area;
                    pixel.color |= (u32)(value + 0.5f) << (i * 8);
                }
            }
            DrawPixel(x, y, &pixel);
        }
    }
}

static Vertex ReadVertex(int vtype, const void *vertices, int index)
{
    const bool has_texture = (vtype & GU_TEXTURE_32BITF) != 0;
    const bool has_color = (vtype & GU_COLOR_8888) != 0;
    const size_t size = (has_texture ? 2 * sizeof(float) : 0) + (has_color ? sizeof(u32) : 0) + 3 * sizeof(float);
    const Uint8 *src = (const Uint8 *)vertices + index * size;
    Vertex vertex;

    SDL_zero(vertex);
    vertex.color = ge.color;
    if (has_texture) {
        memcpy(&vertex.u, src, 2 * sizeof(float));
        src += 2 * sizeof(float);
    }
    if (has_color) {
        memcpy(&vertex.color, src, sizeof(u32));
        src += sizeof(u32);
    }
    memcpy(&vertex.x, src, 2 * sizeof(float));
    return vertex;
}

void sceGuDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices)
{
    Vertex v[3];
    int i;

    switch (prim) {
    case GU_POINTS:
        for (i = 0; i < count; ++i) {
            v[0] = ReadVertex(vtype, vertices, i);
            DrawPixel((int)SDL_floorf(v[0].x), (int)SDL_floorf(v[0].y), &v[0]);
        }
        break;
    case GU_SPRITES:
        for (i = 0; i + 1 < count; i += 2) {
            v[0] = ReadVertex(vtype, vertices, i);
            v[1] = ReadVertex(vtype, vertices, i + 1);
            DrawSprite(&v[0], &v[1]);
        }
        break;
    case GU_TRIANGLES:
        for (i = 0; i + 2 < count; i += 3) {
            v[0] = ReadVertex(vtype, vertices, i);
            v[1] = ReadVertex(vtype, vertices, i + 1);
            v[2] = ReadVertex(vtype, vertices, i + 2);
            DrawTriangle(&v[0], &v[1], &v[2]);
        }
        break;
    case GU_TRIANGLE_FAN:
        for (i = 1; i + 1 < count; ++i) {
            v[0] = ReadVertex(vtype, vertices, 0);
            v[1] = ReadVertex(vtype, vertices, i);
            v[2] = ReadVertex(vtype, vertices, i + 1);
            DrawTriangle(&v[0], &v[1], &v[2]);
        }
        break;
    default:
        printf("this primitive isn't implemented: %d\n", prim);
        fflush(stdout);
        exit(1);
    }
}

void sceGuClear(int flags)
{
    int x, y;
    int i;

    /* A render target can be smaller than the screen */
    int height = ge.height;
    for (i = 0; i < num_blocks; ++i) {
        const Uint8 *end = VRAM + blocks[i].offset + blocks[i].size;
        if (ge.draw_buffer >= VRAM + blocks[i].offset && ge.draw_buffer < end) {
            height = SDL_min(height, (int)((end - ge.draw_buffer) / (ge.draw_stride * GetPixelSize(ge.draw_format))));
        }
    }

    for (y = 0; y < height; ++y) {
        for (x = 0; x < SDL_min(ge.width, ge.draw_stride); ++x) {
            Uint8 *pixel = GetDrawPixel(x, y);
            u32 color = ReadPixel(ge.draw_format, pixel);
            if (flags & GU_COLOR_BUFFER_BIT) {
                color = (color & 0xFF000000) | (ge.clear_color & 0x00FFFFFF);
            }
            if (flags & GU_STENCIL_BUFFER_BIT) {
                color = (color & 0x00FFFFFF) | (ge.clear_stencil << 24);
            }
            WritePixel(ge.draw_format, pixel, color);
        }
    }
}

/* State */

void sceGuInit(void)
{
    SDL_zero(ge);
    ++fake_psp_gu_contexts;
}

void sceGuTerm(void)
{
    --fake_psp_gu_contexts;
}

void sceGuStart(int cid, void *list)
{
}

int sceGuFinish(void)
{
    return 0;
}

int sceGuSync(int mode, int what)
{
    return 0;
}

void *sceGuGetMemory(int size)
{
    /* The GE is done with the last one */
    static float memory[64 * 1024];
    return (size <= (int)sizeof(memory)) ? memory : NULL;
}

void *sceGuSwapBuffers(void)
{
    Uint8 *swap = ge.draw_buffer;
    ge.draw_buffer = ge.disp_buffer;
    ge.disp_buffer = swap;
    return vrelptr(ge.draw_buffer);
}

int sceGuDisplay(int state)
{
    return 0;
}

void sceGuDrawBuffer(int psm, void *fbp, int fbw)
{
    ge.draw_format = psm;
    ge.draw_buffer = vabsptr(fbp);
    ge.draw_stride = fbw;
}

void sceGuDrawBufferList(int psm, void *fbp, int fbw)
{
    sceGuDrawBuffer(psm, fbp, fbw);
}

void sceGuDispBuffer(int width, int height, void *dispbp, int dispbw)
{
    ge.width = width;
    ge.height = height;
    ge.disp_buffer = vabsptr(dispbp);
}

void sceGuOffset(unsigned int x, unsigned int y)
{
}

void sceGuViewport(int cx, int cy, int width, int height)
{
}

void sceGuScissor(int x, int y, int w, int h)
{
    /* The registers have 10 bits for each coordinate, and the end is included in the region */
    ge.scissor_start[0] = x & 0x3FF;
    ge.scissor_start[1] = y & 0x3FF;
    ge.scissor_end[0] = (x + w - 1) & 0x3FF;
    ge.scissor_end[1] = (y + h - 1) & 0x3FF;
}

void sceGuEnable(int state)
{
    ge.enabled[state] = true;
}

void sceGuDisable(int state)
{
    ge.enabled[state] = false;
}

int sceGuGetStatus(int state)
{
    return ge.enabled[state] ? GU_TRUE : GU_FALSE;
}

void sceGuShadeModel(int mode)
{
    ge.shade_model = mode;
}

void sceGuColor(unsigned int color)
{
    ge.color = color;
}

void sceGuBlendFunc(int op, int src, int dest, unsigned int srcfix, unsigned int destfix)
{
    ge.blend_src = src;
    ge.blend_dst = dest;
    ge.blend_src_fix = srcfix;
    ge.blend_dst_fix = destfix;
}

void sceGuAlphaFunc(int func, int value, int mask)
{
}

void sceGuStencilFunc(int func, int ref, int mask)
{
}

void sceGuStencilOp(int fail, int zfail, int zpass)
{
}

void sceGuClearColor(unsigned int color)
{
    ge.clear_color = color;
}

void sceGuClearDepth(unsigned int depth)
{
}

void sceGuClearStencil(unsigned int stencil)
{
    ge.clear_stencil = stencil;
}

void sceGuTexMode(int tpsm, int maxmips, int mc, int swizzle)
{
    ge.tex_format = tpsm;
    ge.tex_swizzled = (swizzle != 0);
}

void sceGuTexImage(int mipmap, int width, int height, int tbw, const void *tbp)
{
    ge.tex_width = width;
    ge.tex_height = height;
    ge.tex_stride = tbw;
    ge.tex_data = tbp;
}

void sceGuTexFunc(int tfx, int tcc)
{
    ge.tex_func = tfx;
}

void sceGuTexFilter(int min, int mag)
{
}

void sceGuTexWrap(int u, int v)
{
    ge.tex_wrap[0] = u;
    ge.tex_wrap[1] = v;
}
