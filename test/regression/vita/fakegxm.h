/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A small software version of GXM, the graphics library of the Vita, and what goes with it. See fakegxm.c.
 *
 * Most of the constants have other values than in the SDK.
 */
#ifndef fakegxm_h_
#define fakegxm_h_

#include <stdbool.h>
#include <stddef.h>

#include "fakevita.h"

/* Memory blocks */

typedef uint32_t SceKernelMemBlockType;

#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RW                1
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE        2
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW          3
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW 4

typedef struct
{
    int size;
    int size_user;
    int size_cdram;
    int size_phycont;
} SceKernelFreeMemorySizeInfo;

typedef void *SceClibMspace;

extern SceUID sceKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceUInt32 size, void *options);
extern int sceKernelGetMemBlockBase(SceUID id, void **base);
extern int sceKernelFreeMemBlock(SceUID id);
extern int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo *info);

extern SceClibMspace sceClibMspaceCreate(void *memory, SceUInt32 size);
extern void *sceClibMspaceMemalign(SceClibMspace space, SceUInt32 alignment, SceUInt32 size);
extern void sceClibMspaceFree(SceClibMspace space, void *memory);
extern void sceClibMspaceDestroy(SceClibMspace space);

/* The display */

#define SCE_DISPLAY_PIXELFORMAT_A8B8G8R8 0

typedef enum
{
    SCE_DISPLAY_SETBUF_IMMEDIATE,
    SCE_DISPLAY_SETBUF_NEXTFRAME
} SceDisplaySetBufSync;

typedef struct
{
    SceUInt32 size;
    void *base;
    SceUInt32 pitch; /* in pixels */
    SceUInt32 pixelformat;
    SceUInt32 width;
    SceUInt32 height;
} SceDisplayFrameBuf;

extern int sceDisplaySetFrameBuf(const SceDisplayFrameBuf *framebuffer, SceDisplaySetBufSync sync);
extern int sceDisplayGetFrameBuf(SceDisplayFrameBuf *framebuffer, SceDisplaySetBufSync sync);
extern int sceDisplayWaitVblankStart(void);

/* GXM: memory */

typedef uint32_t SceGxmMemoryAttribFlags;

#define SCE_GXM_MEMORY_ATTRIB_READ  1
#define SCE_GXM_MEMORY_ATTRIB_WRITE 2

#define SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE          (16 * 1024 * 1024)
#define SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE           (128 * 1024)
#define SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE        (2 * 1024 * 1024)
#define SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE      (512 * 1024)
#define SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE (16 * 1024)
#define SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE          (2 * 1024)

extern int sceGxmMapMemory(void *base, SceUInt32 size, SceGxmMemoryAttribFlags attributes);
extern int sceGxmUnmapMemory(void *base);
extern int sceGxmMapVertexUsseMemory(void *base, SceUInt32 size, unsigned int *offset);
extern int sceGxmUnmapVertexUsseMemory(void *base);
extern int sceGxmMapFragmentUsseMemory(void *base, SceUInt32 size, unsigned int *offset);
extern int sceGxmUnmapFragmentUsseMemory(void *base);

/* GXM: the library and its context */

typedef struct SceGxmContext SceGxmContext;
typedef struct SceGxmSyncObject SceGxmSyncObject;

typedef struct
{
    unsigned int flags;
    unsigned int displayQueueMaxPendingCount;
    void (*displayQueueCallback)(const void *data);
    unsigned int displayQueueCallbackDataSize;
    SceUInt32 parameterBufferSize;
} SceGxmInitializeParams;

typedef struct
{
    void *hostMem;
    SceUInt32 hostMemSize;
    void *vdmRingBufferMem;
    SceUInt32 vdmRingBufferMemSize;
    void *vertexRingBufferMem;
    SceUInt32 vertexRingBufferMemSize;
    void *fragmentRingBufferMem;
    SceUInt32 fragmentRingBufferMemSize;
    void *fragmentUsseRingBufferMem;
    SceUInt32 fragmentUsseRingBufferMemSize;
    unsigned int fragmentUsseRingBufferOffset;
} SceGxmContextParams;

extern int sceGxmInitialize(const SceGxmInitializeParams *params);
extern int sceGxmTerminate(void);
extern int sceGxmCreateContext(const SceGxmContextParams *params, SceGxmContext **context);
extern int sceGxmDestroyContext(SceGxmContext *context);
extern void sceGxmFinish(SceGxmContext *context);

extern int sceGxmSyncObjectCreate(SceGxmSyncObject **sync);
extern int sceGxmSyncObjectDestroy(SceGxmSyncObject *sync);
extern int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *old_buffer, SceGxmSyncObject *new_buffer, const void *data);
extern int sceGxmDisplayQueueFinish(void);

/* GXM: surfaces. SDL has only one of the formats of the display, so that has the same value as the one of textures. */

#define SCE_GXM_TILE_SIZEX 32
#define SCE_GXM_TILE_SIZEY 32

#define SCE_GXM_COLOR_SURFACE_ALIGNMENT        4
#define SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT 16
#define SCE_GXM_TEXTURE_ALIGNMENT              16

#define SCE_GXM_MULTISAMPLE_NONE 0

typedef uint32_t SceGxmColorFormat;

#define SCE_GXM_COLOR_FORMAT_A8B8G8R8      0
#define SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR 0
#define SCE_GXM_COLOR_FORMAT_U8U8U8U8_ARGB 1
#define SCE_GXM_COLOR_FORMAT_U8U8U8_RGB    2
#define SCE_GXM_COLOR_FORMAT_U8U8U8_BGR    3
#define SCE_GXM_COLOR_FORMAT_U5U6U5_RGB    4
#define SCE_GXM_COLOR_FORMAT_U5U6U5_BGR    5

#define SCE_GXM_COLOR_SURFACE_LINEAR        0
#define SCE_GXM_COLOR_SURFACE_SCALE_NONE    0
#define SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT  0
#define SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24  0
#define SCE_GXM_DEPTH_STENCIL_SURFACE_TILED 0

typedef struct
{
    uint8_t *data;
    SceGxmColorFormat format;
    int w, h;
    int stride; /* in pixels */
} SceGxmColorSurface;

typedef struct
{
    uint8_t *stencil;
    int stride;
} SceGxmDepthStencilSurface;

typedef struct
{
    uint32_t flags;
    uint16_t width;
    uint16_t height;
    uint16_t scenesPerFrame;
    uint16_t multisampleMode;
    uint32_t multisampleLocations;
    SceUID driverMemBlock;
} SceGxmRenderTargetParams;

typedef SceGxmRenderTargetParams SceGxmRenderTarget;

extern int sceGxmColorSurfaceInit(SceGxmColorSurface *surface, SceGxmColorFormat format, int type, int scale_mode, int register_size, unsigned int width, unsigned int height, unsigned int stride, void *data);
extern int sceGxmDepthStencilSurfaceInit(SceGxmDepthStencilSurface *surface, int format, int type, unsigned int stride, void *depth_data, void *stencil_data);
extern int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *params, SceGxmRenderTarget **target);
extern int sceGxmDestroyRenderTarget(SceGxmRenderTarget *target);

/* GXM: textures. The renderer needs base formats that are only in the bits 0x9f000000. */

typedef uint32_t SceGxmTextureFormat;

#define SCE_GXM_TEXTURE_BASE_FORMAT_U8       0x00000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S8       0x01000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4 0x02000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U8U3U3U2 0x03000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5 0x04000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5   0x05000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S5S5U6   0x06000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U8U8     0x07000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S8S8     0x08000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 0x09000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8S8 0x0a000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_F32      0x0b000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U32      0x0c000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S32      0x0d000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P2 0x80000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3 0x81000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_P8       0x82000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8   0x83000000U
#define SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8   0x84000000U

#define SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR (SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 | 0)
#define SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB (SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 | 1)
#define SCE_GXM_TEXTURE_FORMAT_U8U8U8_BGR    (SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8 | 0)
#define SCE_GXM_TEXTURE_FORMAT_U8U8U8_RGB    (SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8 | 1)
#define SCE_GXM_TEXTURE_FORMAT_U5U6U5_BGR    (SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5 | 0)
#define SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB    (SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5 | 1)
#define SCE_GXM_TEXTURE_FORMAT_YUV420P2_CSC0 (SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P2 | 0)
#define SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC0 (SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P2 | 1)
#define SCE_GXM_TEXTURE_FORMAT_YUV420P3_CSC0 (SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3 | 0)
#define SCE_GXM_TEXTURE_FORMAT_YVU420P3_CSC0 (SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3 | 1)

typedef enum
{
    SCE_GXM_TEXTURE_FILTER_POINT,
    SCE_GXM_TEXTURE_FILTER_LINEAR
} SceGxmTextureFilter;

typedef enum
{
    SCE_GXM_TEXTURE_ADDR_REPEAT,
    SCE_GXM_TEXTURE_ADDR_CLAMP
} SceGxmTextureAddrMode;

typedef struct
{
    void *data;
    SceGxmTextureFormat format;
    int w, h;
    SceGxmTextureFilter min_filter, mag_filter;
    SceGxmTextureAddrMode u_mode, v_mode;
} SceGxmTexture;

typedef enum
{
    SCE_GXM_YUV_PROFILE_BT601_STANDARD,
    SCE_GXM_YUV_PROFILE_BT709_STANDARD,
    SCE_GXM_YUV_PROFILE_BT601_FULL_RANGE,
    SCE_GXM_YUV_PROFILE_BT709_FULL_RANGE
} SceGxmYuvProfile;

extern int sceGxmTextureInitLinear(SceGxmTexture *texture, const void *data, SceGxmTextureFormat format, unsigned int width, unsigned int height, unsigned int num_mips);
extern void *sceGxmTextureGetData(const SceGxmTexture *texture);
extern SceGxmTextureFormat sceGxmTextureGetFormat(const SceGxmTexture *texture);
extern int sceGxmTextureSetUAddrMode(SceGxmTexture *texture, SceGxmTextureAddrMode mode);
extern int sceGxmTextureSetVAddrMode(SceGxmTexture *texture, SceGxmTextureAddrMode mode);
extern int sceGxmTextureSetMinFilter(SceGxmTexture *texture, SceGxmTextureFilter filter);
extern int sceGxmTextureSetMagFilter(SceGxmTexture *texture, SceGxmTextureFilter filter);

/* GXM: shaders */

typedef struct SceGxmProgram SceGxmProgram;
typedef struct SceGxmShaderPatcher SceGxmShaderPatcher;
typedef struct SceGxmVertexProgram SceGxmVertexProgram;
typedef struct SceGxmFragmentProgram SceGxmFragmentProgram;
typedef const SceGxmProgram *SceGxmShaderPatcherId;

typedef struct
{
    const char *name;
    unsigned int index;
} SceGxmProgramParameter;

typedef struct
{
    void *userData;
    void *(*hostAllocCallback)(void *data, SceUInt32 size);
    void (*hostFreeCallback)(void *data, void *memory);
    void *bufferAllocCallback;
    void *bufferFreeCallback;
    void *bufferMem;
    SceUInt32 bufferMemSize;
    void *vertexUsseAllocCallback;
    void *vertexUsseFreeCallback;
    void *vertexUsseMem;
    SceUInt32 vertexUsseMemSize;
    unsigned int vertexUsseOffset;
    void *fragmentUsseAllocCallback;
    void *fragmentUsseFreeCallback;
    void *fragmentUsseMem;
    SceUInt32 fragmentUsseMemSize;
    unsigned int fragmentUsseOffset;
} SceGxmShaderPatcherParams;

#define SCE_GXM_ATTRIBUTE_FORMAT_F32          0
#define SCE_GXM_INDEX_SOURCE_INDEX_16BIT      0
#define SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4 0

typedef struct
{
    uint16_t streamIndex;
    uint16_t offset;
    uint8_t format;
    uint8_t componentCount;
    uint16_t regIndex;
} SceGxmVertexAttribute;

typedef struct
{
    uint16_t stride;
    uint16_t indexSource;
} SceGxmVertexStream;

typedef enum
{
    SCE_GXM_BLEND_FUNC_NONE,
    SCE_GXM_BLEND_FUNC_ADD
} SceGxmBlendFunc;

typedef enum
{
    SCE_GXM_BLEND_FACTOR_ZERO,
    SCE_GXM_BLEND_FACTOR_ONE,
    SCE_GXM_BLEND_FACTOR_SRC_COLOR,
    SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
    SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    SCE_GXM_BLEND_FACTOR_DST_COLOR,
    SCE_GXM_BLEND_FACTOR_DST_ALPHA
} SceGxmBlendFactor;

#define SCE_GXM_COLOR_MASK_ALL 0xf

typedef struct
{
    uint8_t colorMask;
    uint8_t colorFunc;
    uint8_t alphaFunc;
    uint8_t colorSrc;
    uint8_t colorDst;
    uint8_t alphaSrc;
    uint8_t alphaDst;
} SceGxmBlendInfo;

extern int sceGxmProgramCheck(const SceGxmProgram *program);
extern const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *program, const char *name);
extern unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *parameter);

extern int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *params, SceGxmShaderPatcher **patcher);
extern int sceGxmShaderPatcherDestroy(SceGxmShaderPatcher *patcher);
extern int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *patcher, const SceGxmProgram *program, SceGxmShaderPatcherId *id);
extern int sceGxmShaderPatcherUnregisterProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id);
extern int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *attributes, unsigned int num_attributes, const SceGxmVertexStream *streams, unsigned int num_streams, SceGxmVertexProgram **program);
extern int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *patcher, SceGxmShaderPatcherId id, int output_format, int multisample_mode, const SceGxmBlendInfo *blend_info, const SceGxmProgram *vertex_program, SceGxmFragmentProgram **program);
extern int sceGxmShaderPatcherReleaseVertexProgram(SceGxmShaderPatcher *patcher, SceGxmVertexProgram *program);
extern int sceGxmShaderPatcherReleaseFragmentProgram(SceGxmShaderPatcher *patcher, SceGxmFragmentProgram *program);

/* GXM: drawing */

typedef enum
{
    SCE_GXM_PRIMITIVE_TRIANGLES,
    SCE_GXM_PRIMITIVE_LINES,
    SCE_GXM_PRIMITIVE_POINTS,
    SCE_GXM_PRIMITIVE_TRIANGLE_STRIP
} SceGxmPrimitiveType;

typedef enum
{
    SCE_GXM_INDEX_FORMAT_U16
} SceGxmIndexFormat;

typedef enum
{
    SCE_GXM_POLYGON_MODE_TRIANGLE_FILL,
    SCE_GXM_POLYGON_MODE_LINE,
    SCE_GXM_POLYGON_MODE_POINT
} SceGxmPolygonMode;

typedef enum
{
    SCE_GXM_STENCIL_FUNC_NEVER,
    SCE_GXM_STENCIL_FUNC_EQUAL,
    SCE_GXM_STENCIL_FUNC_ALWAYS
} SceGxmStencilFunc;

typedef enum
{
    SCE_GXM_STENCIL_OP_KEEP,
    SCE_GXM_STENCIL_OP_ZERO,
    SCE_GXM_STENCIL_OP_REPLACE
} SceGxmStencilOp;

extern int sceGxmBeginScene(SceGxmContext *context, unsigned int flags, const SceGxmRenderTarget *target, const void *valid_region, SceGxmSyncObject *vertex_sync, SceGxmSyncObject *fragment_sync, const SceGxmColorSurface *color_surface, const SceGxmDepthStencilSurface *depth_stencil_surface);
extern int sceGxmEndScene(SceGxmContext *context, const void *vertex_notification, const void *fragment_notification);

extern void sceGxmSetViewport(SceGxmContext *context, float x_offset, float x_scale, float y_offset, float y_scale, float z_offset, float z_scale);
extern void sceGxmSetFrontStencilRef(SceGxmContext *context, unsigned int ref);
extern void sceGxmSetFrontStencilFunc(SceGxmContext *context, SceGxmStencilFunc func, SceGxmStencilOp stencil_fail, SceGxmStencilOp depth_fail, SceGxmStencilOp depth_pass, unsigned char compare_mask, unsigned char write_mask);
extern void sceGxmSetFrontPolygonMode(SceGxmContext *context, SceGxmPolygonMode mode);
extern int sceGxmSetYuvProfile(SceGxmContext *context, unsigned int index, SceGxmYuvProfile profile);
extern void sceGxmSetVertexProgram(SceGxmContext *context, const SceGxmVertexProgram *program);
extern void sceGxmSetFragmentProgram(SceGxmContext *context, const SceGxmFragmentProgram *program);
extern int sceGxmSetFragmentTexture(SceGxmContext *context, unsigned int index, const SceGxmTexture *texture);
extern int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *context, void **buffer);
extern int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *context, void **buffer);
extern int sceGxmSetUniformDataF(void *buffer, const SceGxmProgramParameter *parameter, unsigned int offset, unsigned int count, const float *data);
extern int sceGxmSetVertexStream(SceGxmContext *context, unsigned int index, const void *data);
extern int sceGxmDraw(SceGxmContext *context, SceGxmPrimitiveType primitive, SceGxmIndexFormat format, const void *indices, unsigned int count);

/* The dialogs of the system are drawn on top of the app */

typedef struct
{
    struct
    {
        SceGxmColorFormat colorFormat;
        int surfaceType;
        SceUInt32 width;
        SceUInt32 height;
        SceUInt32 strideInPixels;
        void *colorSurfaceData;
        void *depthSurfaceData;
    } renderTarget;
    SceGxmSyncObject *displaySyncObject;
} SceCommonDialogUpdateParam;

extern int sceCommonDialogUpdate(const SceCommonDialogUpdateParam *param);

/* What the tests can look at */

extern int gxm_faults;                                /* wrong use of the library, each one is printed */
extern bool gxm_no_low_memory;                        /* the renderer needs memory below 4 GB */
extern bool gxm_get_pixel(int x, int y, uint8_t rgba[4]); /* from the last scene that was drawn */

#endif /* fakegxm_h_ */
