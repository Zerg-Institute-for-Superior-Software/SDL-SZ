/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* gsKit and the graphics synthesizer (GS) of the PS2.
 *
 * Commands take effect at once instead of when the queue is executed, but in the same order. There is only one frame
 * buffer. Textures are always sampled with the nearest filter.
 */
#include "SDL_internal.h"

#include "gsKit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_WIDTH  1024
#define MAX_HEIGHT 1024

/* The position of the pixel 0,0 */
#define ORIGIN (2048 * 16)

typedef struct
{
    int x, y;
    int u, v;
    int color[4];
} Vertex;

static uint32_t frame_buffer[MAX_HEIGHT][MAX_WIDTH];

uint32_t FakeGS_ReadPixel(int x, int y)
{
    return frame_buffer[y][x];
}

/* Vertices */

static int FloatToFixed(float value, int offset)
{
    const int result = (int)(value * 16.0f) + offset;
    return SDL_clamp(result, 0, 0xFFFF);
}

gs_rgbaq color_to_RGBAQ(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float q)
{
    const gs_rgbaq result = { r, g, b, a, q };
    return result;
}

gs_xyz2 vertex_to_XYZ2(const GSGLOBAL *gsGlobal, float fx, float fy, int iz)
{
    gs_xyz2 result;

    result.x = FloatToFixed(fx, gsGlobal->OffsetX);
    result.y = FloatToFixed(fy, gsGlobal->OffsetY);
    result.z = iz;
    return result;
}

gs_uv vertex_to_UV(const GSTEXTURE *Texture, float fu, float fv)
{
    gs_uv result;

    result.u = FloatToFixed(fu, 0);
    result.v = FloatToFixed(fv, 0);
    return result;
}

/* Drawing */

static void SampleTexture(const GSTEXTURE *texture, int u, int v, int *color)
{
    const int x = (u >> 4) % (int)texture->Width;
    const int y = (v >> 4) % (int)texture->Height;
    int i;

    if (texture->PSM == GS_PSM_CT16) {
        const Uint16 texel = ((const Uint16 *)texture->FakeVram)[y * texture->Width + x];
        for (i = 0; i < 3; ++i) {
            color[i] = ((texel >> (i * 5)) & 0x1F) << 3;
        }
        color[3] = (texel & 0x8000) ? 0x80 : 0;
    } else {
        const Uint8 *texel = (const Uint8 *)texture->FakeVram + (y * texture->Width + x) * 4;
        for (i = 0; i < 4; ++i) {
            color[i] = texel[i];
        }
    }
}

static void DrawPixel(const GSGLOBAL *gsGlobal, const GSTEXTURE *texture, int x, int y, const Vertex *vertex)
{
    const uint64_t scissor = gsGlobal->FakeScissor;
    const uint64_t alpha = gsGlobal->FakeAlpha;
    int color[3][4]; /* source, destination and zero */
    uint32_t result = 0;
    int i;

    /* The registers have 11 bits for each coordinate, and the end is included in the region */
    if (x < (int)(scissor & 0x7FF) || x > (int)((scissor >> 16) & 0x7FF) ||
        y < (int)((scissor >> 32) & 0x7FF) || y > (int)((scissor >> 48) & 0x7FF)) {
        return;
    }
    if (x >= MAX_WIDTH || y >= MAX_HEIGHT) {
        return;
    }

    SDL_zeroa(color);
    for (i = 0; i < 4; ++i) {
        color[0][i] = vertex->color[i];
        color[1][i] = (frame_buffer[y][x] >> (i * 8)) & 0xFF;
    }
    if (texture) {
        int texel[4];
        SampleTexture(texture, vertex->u, vertex->v, texel);
        for (i = 0; i < 4; ++i) {
            color[0][i] = SDL_min((texel[i] * color[0][i]) >> 7, 255);
        }
    }

    for (i = 0; i < 3; ++i) {
        int value = color[0][i];
        if (gsGlobal->PrimAlphaEnable) {
            const int a = color[alpha & 3][i];
            const int b = color[(alpha >> 2) & 3][i];
            const int c = ((alpha >> 4) & 3) == 2 ? (int)((alpha >> 32) & 0xFF) : color[(alpha >> 4) & 3][3];
            const int d = color[(alpha >> 6) & 3][i];
            value = (((a - b) * c) >> 7) + d;
            value = SDL_clamp(value, 0, 255);
        }
        result |= (uint32_t)value << (i * 8);
    }
    result |= (uint32_t)color[0][3] << 24;
    frame_buffer[y][x] = result;
}

/* Twice the area of a triangle, positive if the points are in clockwise order on the screen */
static Sint64 GetArea(const Vertex *a, const Vertex *b, int x, int y)
{
    return (Sint64)(b->x - a->x) * (y - a->y) - (Sint64)(b->y - a->y) * (x - a->x);
}

/* Pixels on a shared edge belong to only one of the triangles */
static bool IsInside(Sint64 area, const Vertex *a, const Vertex *b)
{
    return area > 0 || (area == 0 && (b->y < a->y || (b->y == a->y && b->x > a->x)));
}

static int Interpolate(int a, int b, int c, Sint64 area_a, Sint64 area_b, Sint64 area_c, Sint64 area)
{
    return (int)((a * area_a + b * area_b + c * area_c) / area);
}

static void DrawTriangle(const GSGLOBAL *gsGlobal, const GSTEXTURE *texture, const Vertex *a, const Vertex *b, const Vertex *c)
{
    Sint64 area = GetArea(a, b, c->x, c->y);
    int left, right, top, bottom;
    int x, y, i;

    if (area == 0) {
        return;
    }
    if (area < 0) {
        const Vertex *swap = b;
        b = c;
        c = swap;
        area = -area;
    }

    left = (SDL_min(a->x, SDL_min(b->x, c->x)) - ORIGIN) / 16;
    right = (SDL_max(a->x, SDL_max(b->x, c->x)) - ORIGIN) / 16 + 1;
    top = (SDL_min(a->y, SDL_min(b->y, c->y)) - ORIGIN) / 16;
    bottom = (SDL_max(a->y, SDL_max(b->y, c->y)) - ORIGIN) / 16 + 1;
    for (y = SDL_max(top, 0); y < SDL_min(bottom, MAX_HEIGHT); ++y) {
        for (x = SDL_max(left, 0); x < SDL_min(right, MAX_WIDTH); ++x) {
            /* The center of a pixel is at an integer position */
            const int center_x = x * 16 + ORIGIN;
            const int center_y = y * 16 + ORIGIN;
            const Sint64 area_a = GetArea(b, c, center_x, center_y);
            const Sint64 area_b = GetArea(c, a, center_x, center_y);
            const Sint64 area_c = GetArea(a, b, center_x, center_y);
            Vertex pixel;

            if (!IsInside(area_a, b, c) || !IsInside(area_b, c, a) || !IsInside(area_c, a, b)) {
                continue;
            }
            SDL_zero(pixel);
            pixel.u = Interpolate(a->u, b->u, c->u, area_a, area_b, area_c, area);
            pixel.v = Interpolate(a->v, b->v, c->v, area_a, area_b, area_c, area);
            for (i = 0; i < 4; ++i) {
                pixel.color[i] = Interpolate(a->color[i], b->color[i], c->color[i], area_a, area_b, area_c, area);
            }
            DrawPixel(gsGlobal, texture, x, y, &pixel);
        }
    }
}

static Vertex GetVertex(const gs_rgbaq *rgbaq, const gs_uv *uv, const gs_xyz2 *xyz2)
{
    Vertex result;

    result.x = xyz2->x;
    result.y = xyz2->y;
    result.u = uv ? uv->u : 0;
    result.v = uv ? uv->v : 0;
    result.color[0] = rgbaq->r;
    result.color[1] = rgbaq->g;
    result.color[2] = rgbaq->b;
    result.color[3] = rgbaq->a;
    return result;
}

void gsKit_prim_list_points(GSGLOBAL *gsGlobal, int count, const void *vertices)
{
    const GSPRIMPOINT *points = (const GSPRIMPOINT *)vertices;
    int i;

    for (i = 0; i < count; ++i) {
        const Vertex vertex = GetVertex(&points[i].rgbaq, NULL, &points[i].xyz2);
        if (vertex.x >= ORIGIN && vertex.y >= ORIGIN) {
            DrawPixel(gsGlobal, NULL, (vertex.x - ORIGIN) / 16, (vertex.y - ORIGIN) / 16, &vertex);
        }
    }
}

void gsKit_prim_list_line_goraud_3d(GSGLOBAL *gsGlobal, int count, const void *vertices)
{
    printf("lines aren't implemented\n");
    fflush(stdout);
    exit(1);
}

void gsKit_prim_list_triangle_gouraud_3d(GSGLOBAL *gsGlobal, int count, const void *vertices)
{
    const GSPRIMPOINT *points = (const GSPRIMPOINT *)vertices;
    int i, j;

    for (i = 0; i + 2 < count; i += 3) {
        Vertex v[3];
        for (j = 0; j < 3; ++j) {
            v[j] = GetVertex(&points[i + j].rgbaq, NULL, &points[i + j].xyz2);
        }
        DrawTriangle(gsGlobal, NULL, &v[0], &v[1], &v[2]);
    }
}

void gsKit_prim_list_triangle_goraud_texture_uv_3d(GSGLOBAL *gsGlobal, GSTEXTURE *Texture, int count, const void *vertices)
{
    const GSPRIMUVPOINT *points = (const GSPRIMUVPOINT *)vertices;
    int i, j;

    for (i = 0; i + 2 < count; i += 3) {
        Vertex v[3];
        for (j = 0; j < 3; ++j) {
            v[j] = GetVertex(&points[i + j].rgbaq, &points[i + j].uv, &points[i + j].xyz2);
        }
        DrawTriangle(gsGlobal, Texture, &v[0], &v[1], &v[2]);
    }
}

void gsKit_clear(GSGLOBAL *gsGlobal, uint64_t color)
{
    const int left = (gsGlobal->OffsetX - ORIGIN) / 16;
    const int top = (gsGlobal->OffsetY - ORIGIN) / 16;
    const int alpha_enabled = gsGlobal->PrimAlphaEnable;
    Vertex vertex;
    int x, y, i;

    SDL_zero(vertex);
    for (i = 0; i < 4; ++i) {
        vertex.color[i] = (int)((color >> (i * 8)) & 0xFF);
    }
    gsGlobal->PrimAlphaEnable = GS_SETTING_OFF;
    for (y = SDL_max(top, 0); y < top + gsGlobal->Height; ++y) {
        for (x = SDL_max(left, 0); x < left + gsGlobal->Width; ++x) {
            DrawPixel(gsGlobal, NULL, x, y, &vertex);
        }
    }
    gsGlobal->PrimAlphaEnable = alpha_enabled;
}

/* State */

GSGLOBAL *gsKit_init_global_custom(int Os_AllocSize, int Per_AllocSize)
{
    GSGLOBAL *gsGlobal = (GSGLOBAL *)calloc(1, sizeof(*gsGlobal));
    if (!gsGlobal) {
        abort();
    }
    gsGlobal->OffsetX = ORIGIN;
    gsGlobal->OffsetY = ORIGIN;
    gsGlobal->FirstFrame = GS_SETTING_ON;
    return gsGlobal;
}

void gsKit_deinit_global(GSGLOBAL *gsGlobal)
{
    free(gsGlobal);
}

void gsKit_init_screen(GSGLOBAL *gsGlobal)
{
    gsKit_set_scissor(gsGlobal, GS_SCISSOR_RESET);
}

void gsKit_mode_switch(GSGLOBAL *gsGlobal, int mode)
{
}

void gsKit_vram_clear(GSGLOBAL *gsGlobal)
{
}

void gsKit_setactive(GSGLOBAL *gsGlobal)
{
    gsGlobal->FirstFrame = GS_SETTING_OFF;
}

void gsKit_queue_exec(GSGLOBAL *gsGlobal)
{
}

void gsKit_finish(void)
{
}

void gsKit_vsync_wait(void)
{
}

int gsKit_add_vsync_handler(int (*vsync_callback)(int))
{
    return 1;
}

void gsKit_remove_vsync_handler(int callback_id)
{
}

void gsKit_set_clamp(GSGLOBAL *gsGlobal, int mode)
{
}

void gsKit_set_primalpha(GSGLOBAL *gsGlobal, uint64_t AlphaMode, int PerPixel)
{
    gsGlobal->FakeAlpha = AlphaMode;
}

void gsKit_set_scissor(GSGLOBAL *gsGlobal, uint64_t ScissorBounds)
{
    if (ScissorBounds == GS_SCISSOR_RESET) {
        ScissorBounds = GS_SETREG_SCISSOR(0, gsGlobal->Width - 1, 0, gsGlobal->Height - 1);
    }
    gsGlobal->FakeScissor = ScissorBounds;
}

/* Textures */

int gsKit_texture_size_ee(int width, int height, int psm)
{
    return width * height * ((psm == GS_PSM_CT16) ? 2 : 4);
}

void gsKit_TexManager_init(GSGLOBAL *gsGlobal)
{
}

unsigned int gsKit_TexManager_bind(GSGLOBAL *gsGlobal, GSTEXTURE *tex)
{
    if (!tex->FakeVram) {
        const size_t size = gsKit_texture_size_ee(tex->Width, tex->Height, tex->PSM);
        tex->FakeVram = malloc(size);
        if (!tex->FakeVram) {
            abort();
        }
        memcpy(tex->FakeVram, tex->Mem, size);
        return 1;
    }
    return 0;
}

void gsKit_TexManager_invalidate(GSGLOBAL *gsGlobal, GSTEXTURE *tex)
{
    free(tex->FakeVram);
    tex->FakeVram = NULL;
}

void gsKit_TexManager_free(GSGLOBAL *gsGlobal, GSTEXTURE *tex)
{
    gsKit_TexManager_invalidate(gsGlobal, tex);
}

void gsKit_TexManager_nextFrame(GSGLOBAL *gsGlobal)
{
}
