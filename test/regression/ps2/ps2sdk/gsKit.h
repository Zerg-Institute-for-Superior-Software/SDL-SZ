/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of gsKit and dmaKit that SDL's renderer needs, see fake_gskit.c. */
#ifndef fake_gskit_h_
#define fake_gskit_h_

#include <stdint.h>

/* These don't have the numbers that they have in the SDK */
enum { GS_SETTING_OFF, GS_SETTING_ON };
enum { GS_NONINTERLACED, GS_INTERLACED };
enum { GS_MODE_NTSC, GS_MODE_PAL };
enum { GS_PSM_CT32, GS_PSM_CT24, GS_PSM_CT16, GS_PSMZ_16S };
enum { GS_FILTER_NEAREST, GS_FILTER_LINEAR };
enum { GS_CMODE_REPEAT };
enum { GS_ONESHOT };
enum { D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, DMA_CHANNEL_GIF };

#define GS_SETREG_RGBA(r, g, b, a) \
    ((uint64_t)(r) | ((uint64_t)(g) << 8) | ((uint64_t)(b) << 16) | ((uint64_t)(a) << 24))
#define GS_SETREG_RGBAQ(r, g, b, a, q) \
    (GS_SETREG_RGBA(r, g, b, a) | ((uint64_t)(q) << 32))
#define GS_SETREG_ALPHA(a, b, c, d, fix) \
    ((uint64_t)(a) | ((uint64_t)(b) << 2) | ((uint64_t)(c) << 4) | ((uint64_t)(d) << 6) | ((uint64_t)(fix) << 32))
#define GS_SETREG_SCISSOR(x0, x1, y0, y1) \
    ((uint64_t)(x0) | ((uint64_t)(x1) << 16) | ((uint64_t)(y0) << 32) | ((uint64_t)(y1) << 48))
#define GS_SCISSOR_RESET 0
#define GS_SET_DISPFB2(fbp, fbw, psm, dbx, dby) ((void)0)

typedef struct
{
    int Width, Height;
    int OffsetX, OffsetY; /* 12.4 fixed point */
    int Mode, Interlace;
    int PSM, PSMZ;
    int ZBuffering, DoubleBuffering, Dithering;
    int PrimAlphaEnable;
    int FirstFrame;
    unsigned int ActiveBuffer;
    unsigned int ScreenBuffer[2];
    uint64_t FakeAlpha;
    uint64_t FakeScissor;
} GSGLOBAL;

typedef struct
{
    unsigned int Width, Height;
    unsigned int PSM;
    void *Mem;
    unsigned int Filter;
    void *FakeVram; /* a copy of the pixels, or NULL if they have to be uploaded */
} GSTEXTURE;

typedef struct
{
    uint8_t r, g, b, a;
    float q;
} gs_rgbaq;

typedef struct
{
    int x, y; /* 12.4 fixed point */
    int z;
} gs_xyz2;

typedef struct
{
    int u, v; /* 10.4 fixed point */
} gs_uv;

typedef struct
{
    gs_rgbaq rgbaq;
    gs_xyz2 xyz2;
} GSPRIMPOINT;

typedef struct
{
    gs_rgbaq rgbaq;
    gs_uv uv;
    gs_xyz2 xyz2;
} GSPRIMUVPOINT;

gs_rgbaq color_to_RGBAQ(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float q);
gs_xyz2 vertex_to_XYZ2(const GSGLOBAL *gsGlobal, float fx, float fy, int iz);
gs_uv vertex_to_UV(const GSTEXTURE *Texture, float fu, float fv);

GSGLOBAL *gsKit_init_global_custom(int Os_AllocSize, int Per_AllocSize);
void gsKit_deinit_global(GSGLOBAL *gsGlobal);
void gsKit_init_screen(GSGLOBAL *gsGlobal);
void gsKit_mode_switch(GSGLOBAL *gsGlobal, int mode);
void gsKit_vram_clear(GSGLOBAL *gsGlobal);
void gsKit_setactive(GSGLOBAL *gsGlobal);
void gsKit_queue_exec(GSGLOBAL *gsGlobal);
void gsKit_finish(void);
void gsKit_vsync_wait(void);
int gsKit_add_vsync_handler(int (*vsync_callback)(int));
void gsKit_remove_vsync_handler(int callback_id);

void gsKit_set_clamp(GSGLOBAL *gsGlobal, int mode);
void gsKit_set_primalpha(GSGLOBAL *gsGlobal, uint64_t AlphaMode, int PerPixel);
void gsKit_set_scissor(GSGLOBAL *gsGlobal, uint64_t ScissorBounds);
void gsKit_clear(GSGLOBAL *gsGlobal, uint64_t color);

int gsKit_texture_size_ee(int width, int height, int psm);
void gsKit_TexManager_init(GSGLOBAL *gsGlobal);
unsigned int gsKit_TexManager_bind(GSGLOBAL *gsGlobal, GSTEXTURE *tex);
void gsKit_TexManager_invalidate(GSGLOBAL *gsGlobal, GSTEXTURE *tex);
void gsKit_TexManager_free(GSGLOBAL *gsGlobal, GSTEXTURE *tex);
void gsKit_TexManager_nextFrame(GSGLOBAL *gsGlobal);

void gsKit_prim_list_points(GSGLOBAL *gsGlobal, int count, const void *vertices);
void gsKit_prim_list_line_goraud_3d(GSGLOBAL *gsGlobal, int count, const void *vertices);
void gsKit_prim_list_triangle_gouraud_3d(GSGLOBAL *gsGlobal, int count, const void *vertices);
void gsKit_prim_list_triangle_goraud_texture_uv_3d(GSGLOBAL *gsGlobal, GSTEXTURE *Texture, int count, const void *vertices);

#define dmaKit_init(rele, mfd, sts, std, rcyc, fastwaitchannels) ((void)0)
#define dmaKit_chan_init(channel)                                ((void)0)

/* For the tests: a pixel on the screen, with red in the lowest byte. There is only one buffer. */
extern uint32_t FakeGS_ReadPixel(int x, int y);

#endif /* fake_gskit_h_ */
