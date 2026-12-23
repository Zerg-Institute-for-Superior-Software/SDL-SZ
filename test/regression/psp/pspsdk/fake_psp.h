/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the PSP SDK that SDL's renderer and video driver need, see fake_psp.c. */
#ifndef fake_psp_h_
#define fake_psp_h_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t u32;

/* pspkernel.h */
#define PSP_VBLANK_INT 30

int sceKernelRegisterSubIntrHandler(int intno, int no, void *handler, void *arg);
int sceKernelReleaseSubIntrHandler(int intno, int no);
int sceKernelEnableSubIntr(int intno, int no);
int sceKernelDisableSubIntr(int intno, int no);
void sceKernelDcacheWritebackAll(void);
void sceKernelDcacheWritebackRange(const void *p, unsigned int size);

/* pspdisplay.h */
int sceDisplayWaitVblankStart(void);
int sceDisplayWaitVblankStartCB(void);

/* vram.h */
void *vrelptr(void *ptr);
void *vabsptr(void *ptr);
void *vramalloc(size_t size);
void vfree(void *ptr);
size_t vmemavail(void);
size_t vlargestblock(void);

/* pspgu.h */
#define GU_FALSE 0
#define GU_TRUE  1

/* Primitives */
enum { GU_POINTS, GU_LINES, GU_LINE_STRIP, GU_TRIANGLES, GU_TRIANGLE_STRIP, GU_TRIANGLE_FAN, GU_SPRITES };

/* States */
enum { GU_ALPHA_TEST, GU_DEPTH_TEST, GU_SCISSOR_TEST, GU_STENCIL_TEST, GU_BLEND, GU_CULL_FACE, GU_TEXTURE_2D, GU_STATES };

/* Pixel formats */
enum { GU_PSM_5650, GU_PSM_5551, GU_PSM_4444, GU_PSM_8888 };

/* Vertex formats */
#define GU_TEXTURE_32BITF 0x0003
#define GU_COLOR_8888     0x001C
#define GU_VERTEX_32BITF  0x0180
#define GU_TRANSFORM_2D   0x800000

/* Other values, they don't have the numbers that they have in the SDK */
enum
{
    GU_FLAT = 100,
    GU_SMOOTH,
    GU_NEAREST,
    GU_LINEAR,
    GU_REPEAT,
    GU_CLAMP,
    GU_TFX_MODULATE,
    GU_TFX_REPLACE,
    GU_TCC_RGBA,
    GU_ADD,
    GU_SRC_COLOR,
    GU_DST_COLOR,
    GU_SRC_ALPHA,
    GU_ONE_MINUS_SRC_ALPHA,
    GU_FIX,
    GU_REPLACE,
    GU_GREATER,
    GU_GEQUAL,
    GU_DIRECT
};

#define GU_COLOR_BUFFER_BIT   1
#define GU_STENCIL_BUFFER_BIT 2
#define GU_DEPTH_BUFFER_BIT   4

#define GU_RGBA(r, g, b, a) (((u32)(a) << 24) | ((u32)(b) << 16) | ((u32)(g) << 8) | (u32)(r))

void sceGuInit(void);
void sceGuTerm(void);
void sceGuStart(int cid, void *list);
int sceGuFinish(void);
int sceGuSync(int mode, int what);
void *sceGuGetMemory(int size);
void *sceGuSwapBuffers(void);
int sceGuDisplay(int state);
void sceGuDrawBuffer(int psm, void *fbp, int fbw);
void sceGuDrawBufferList(int psm, void *fbp, int fbw);
void sceGuDispBuffer(int width, int height, void *dispbp, int dispbw);
void sceGuOffset(unsigned int x, unsigned int y);
void sceGuViewport(int cx, int cy, int width, int height);
void sceGuScissor(int x, int y, int w, int h);
void sceGuEnable(int state);
void sceGuDisable(int state);
int sceGuGetStatus(int state);
void sceGuShadeModel(int mode);
void sceGuColor(unsigned int color);
void sceGuBlendFunc(int op, int src, int dest, unsigned int srcfix, unsigned int destfix);
void sceGuAlphaFunc(int func, int value, int mask);
void sceGuStencilFunc(int func, int ref, int mask);
void sceGuStencilOp(int fail, int zfail, int zpass);
void sceGuClearColor(unsigned int color);
void sceGuClearDepth(unsigned int depth);
void sceGuClearStencil(unsigned int stencil);
void sceGuClear(int flags);
void sceGuTexMode(int tpsm, int maxmips, int mc, int swizzle);
void sceGuTexImage(int mipmap, int width, int height, int tbw, const void *tbp);
void sceGuTexFunc(int tfx, int tcc);
void sceGuTexFilter(int min, int mag);
void sceGuTexWrap(int u, int v);
void sceGuDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices);

/* For the tests */

/* Has to be called first. Returns false if this process can't have memory at the address of the video memory. */
extern bool FakePSP_Init(void);

/* A pixel of the current draw buffer, as GU_RGBA() */
extern u32 FakePSP_ReadPixel(int x, int y);

/* The number of sceGuInit() calls without a sceGuTerm() */
extern int fake_psp_gu_contexts;

#endif /* fake_psp_h_ */
