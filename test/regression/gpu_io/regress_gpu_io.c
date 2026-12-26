/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

/*
 * Comprehensive regression, security, fuzz, mock-backend, and real-GPU E2E +
 * throughput benchmark suite for SDL_GPUIOQueue (#286).
 */

#include "SDL_internal.h"
#include "gpu/SDL_sysgpu.h"
#include "regression.h"

/* ============================================================================
 * Deterministic PRNG & Temp File Helpers
 * ============================================================================ */

static Uint32 RngNext(Uint32 *state)
{
    Uint32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void FillPattern(Uint8 *dst, size_t size, Uint32 seed, bool compressible)
{
    Uint32 rng = seed ? seed : 0x12345678u;
    if (compressible) {
        static const Uint8 motif[16] = {
            0xDE, 0xAD, 0xBE, 0xEF, 0x10, 0x20, 0x30, 0x40,
            0x55, 0xAA, 0x11, 0x22, 0x33, 0x44, 0x77, 0x99
        };
        for (size_t i = 0; i < size; ++i) {
            if ((i & 63u) < 48u) {
                dst[i] = motif[(i + (i >> 8)) & 15u];
            } else {
                dst[i] = (Uint8)(RngNext(&rng) & 0xFFu);
            }
        }
    } else {
        for (size_t i = 0; i < size; ++i) {
            dst[i] = (Uint8)(RngNext(&rng) & 0xFFu);
        }
    }
}

static void MakeTempPath(char *out, size_t out_cap, const char *name)
{
    const char *base = SDL_GetCurrentDirectory();
    if (base) {
        SDL_snprintf(out, out_cap, "%s%s", base, name);
        SDL_free((void *)base);
    } else {
        SDL_strlcpy(out, name, out_cap);
    }
}

static bool WriteFileBytes(const char *path, const void *data, size_t size)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (!io) {
        return false;
    }
    bool ok = (size == 0) || (SDL_WriteIO(io, data, size) == size);
    if (!SDL_CloseIO(io)) {
        ok = false;
    }
    return ok;
}

/* ============================================================================
 * In-Memory Mock SDL_GPUDevice (Cross-Platform Deterministic VRAM + Hooks)
 * ============================================================================ */

typedef struct MockBuffer
{
    BufferCommonHeader header;
    Uint8 *data;
    bool mapped;
} MockBuffer;

typedef struct MockTexture
{
    TextureCommonHeader header;
    Uint8 *data;
    Uint32 total_bytes;
} MockTexture;

typedef struct MockFence
{
    SDL_AtomicInt signaled;
    SDL_AtomicInt refcount;
} MockFence;

typedef struct MockCmdBuf
{
    CommandBufferCommonHeader common;
    MockFence *fence;
} MockCmdBuf;

typedef struct MockGPUDriver
{
    SDL_Mutex *lock;
    bool fail_map;
    bool fail_acquire_cmd;
    bool enable_native;
    SDL_GPUIOBackendType native_backend;
    SDL_GPUNativeIOResult native_forced_result;
    Uint32 map_calls;
    Uint32 upload_buffer_calls;
    Uint32 upload_texture_calls;
    Uint32 submit_calls;
    Uint32 native_buffer_calls;
    Uint32 native_texture_calls;
} MockGPUDriver;

static MockBuffer *Mock_CreateBufCommon(Uint32 usage, Uint32 size)
{
    MockBuffer *b = (MockBuffer *)SDL_calloc(1, sizeof(MockBuffer));
    if (!b) {
        return NULL;
    }
    b->header.usage = usage;
    b->header.size = size;
    b->data = (Uint8 *)SDL_calloc(1, size ? size : 1u);
    if (!b->data) {
        SDL_free(b);
        return NULL;
    }
    return b;
}

static SDL_GPUBuffer *Mock_CreateBuffer(SDL_GPURenderer *driverData, SDL_GPUBufferUsageFlags usage, Uint32 size, const char *debugName, SDL_PropertiesID props)
{
    (void)driverData;
    (void)debugName;
    (void)props;
    return (SDL_GPUBuffer *)Mock_CreateBufCommon(usage, size);
}

static SDL_GPUTransferBuffer *Mock_CreateTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBufferUsage usage, Uint32 size, const char *debugName)
{
    (void)driverData;
    (void)debugName;
    return (SDL_GPUTransferBuffer *)Mock_CreateBufCommon((Uint32)usage, size);
}

static void Mock_ReleaseBuffer(SDL_GPURenderer *driverData, SDL_GPUBuffer *buffer)
{
    (void)driverData;
    MockBuffer *b = (MockBuffer *)buffer;
    if (b) {
        SDL_free(b->data);
        SDL_free(b);
    }
}

static void Mock_ReleaseTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *tb)
{
    Mock_ReleaseBuffer(driverData, (SDL_GPUBuffer *)tb);
}

static SDL_GPUTexture *Mock_CreateTexture(SDL_GPURenderer *driverData, const SDL_GPUTextureCreateInfo *createinfo)
{
    (void)driverData;
    MockTexture *t = (MockTexture *)SDL_calloc(1, sizeof(MockTexture));
    if (!t) {
        return NULL;
    }
    t->header.info = *createinfo;

    /* Allocate flat backing for mip 0..N layers (simple RGBA/texel layout) */
    Uint32 bs = SDL_GPUTextureFormatTexelBlockSize(createinfo->format);
    Uint32 bw = (Uint32)SDL_max(1, Texture_GetBlockWidth(createinfo->format));
    Uint32 bh = (Uint32)SDL_max(1, Texture_GetBlockHeight(createinfo->format));
    Uint64 total = 0;
    for (Uint32 mip = 0; mip < createinfo->num_levels; ++mip) {
        Uint32 mw = SDL_max(1u, createinfo->width >> mip);
        Uint32 mh = SDL_max(1u, createinfo->height >> mip);
        Uint32 md = (createinfo->type == SDL_GPU_TEXTURETYPE_3D)
                        ? SDL_max(1u, createinfo->layer_count_or_depth >> mip)
                        : createinfo->layer_count_or_depth;
        Uint64 row = ((Uint64)mw + bw - 1u) / bw * bs;
        Uint64 rows = ((Uint64)mh + bh - 1u) / bh;
        total += row * rows * md;
    }
    if (total == 0) {
        total = 16;
    }
    t->total_bytes = (Uint32)total;
    t->data = (Uint8 *)SDL_calloc(1, t->total_bytes);
    if (!t->data) {
        SDL_free(t);
        return NULL;
    }
    return (SDL_GPUTexture *)t;
}

static void Mock_ReleaseTexture(SDL_GPURenderer *driverData, SDL_GPUTexture *texture)
{
    (void)driverData;
    MockTexture *t = (MockTexture *)texture;
    if (t) {
        SDL_free(t->data);
        SDL_free(t);
    }
}

static void *Mock_MapTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *tb, bool cycle)
{
    (void)cycle;
    MockGPUDriver *drv = (MockGPUDriver *)driverData;
    MockBuffer *b = (MockBuffer *)tb;
    SDL_LockMutex(drv->lock);
    drv->map_calls++;
    bool fail = drv->fail_map;
    SDL_UnlockMutex(drv->lock);
    if (fail) {
        SDL_SetError("Mock MapTransferBuffer injected failure");
        return NULL;
    }
    b->mapped = true;
    return b->data;
}

static void Mock_UnmapTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *tb)
{
    (void)driverData;
    MockBuffer *b = (MockBuffer *)tb;
    b->mapped = false;
}

static SDL_GPUCommandBuffer *Mock_AcquireCommandBuffer(SDL_GPURenderer *driverData)
{
    MockGPUDriver *drv = (MockGPUDriver *)driverData;
    SDL_LockMutex(drv->lock);
    bool fail = drv->fail_acquire_cmd;
    SDL_UnlockMutex(drv->lock);
    if (fail) {
        SDL_SetError("Mock AcquireCommandBuffer injected failure");
        return NULL;
    }
    MockCmdBuf *cmd = (MockCmdBuf *)SDL_calloc(1, sizeof(MockCmdBuf));
    return (SDL_GPUCommandBuffer *)cmd;
}

static void Mock_BeginCopyPass(SDL_GPUCommandBuffer *cmd, const SDL_GPUCopyPassInfo *info)
{
    (void)cmd;
    (void)info;
}

static void Mock_EndCopyPass(SDL_GPUCommandBuffer *cmd)
{
    (void)cmd;
}

static void Mock_UploadToBuffer(
    SDL_GPUCommandBuffer *commandBuffer,
    const SDL_GPUTransferBufferLocation *source,
    const SDL_GPUBufferRegion *destination,
    bool cycle)
{
    (void)cycle;
    MockCmdBuf *cmd = (MockCmdBuf *)commandBuffer;
    MockGPUDriver *drv = (MockGPUDriver *)cmd->common.device->driverData;
    MockBuffer *src = (MockBuffer *)source->transfer_buffer;
    MockBuffer *dst = (MockBuffer *)destination->buffer;

    SDL_LockMutex(drv->lock);
    drv->upload_buffer_calls++;
    SDL_memcpy(dst->data + destination->offset, src->data + source->offset, destination->size);
    SDL_UnlockMutex(drv->lock);
}

static Uint32 Mock_TextureMipOffset(const MockTexture *t, Uint32 mip, Uint32 layer)
{
    const SDL_GPUTextureCreateInfo *ti = &t->header.info;
    Uint32 bs = SDL_GPUTextureFormatTexelBlockSize(ti->format);
    Uint32 bw = (Uint32)SDL_max(1, Texture_GetBlockWidth(ti->format));
    Uint32 bh = (Uint32)SDL_max(1, Texture_GetBlockHeight(ti->format));
    Uint32 off = 0;
    for (Uint32 m = 0; m < mip; ++m) {
        Uint32 mw = SDL_max(1u, ti->width >> m);
        Uint32 mh = SDL_max(1u, ti->height >> m);
        Uint32 md = (ti->type == SDL_GPU_TEXTURETYPE_3D)
                        ? SDL_max(1u, ti->layer_count_or_depth >> m)
                        : ti->layer_count_or_depth;
        off += ((mw + bw - 1u) / bw) * bs * ((mh + bh - 1u) / bh) * md;
    }
    Uint32 mw = SDL_max(1u, ti->width >> mip);
    Uint32 mh = SDL_max(1u, ti->height >> mip);
    Uint32 slice_bytes = ((mw + bw - 1u) / bw) * bs * ((mh + bh - 1u) / bh);
    return off + layer * slice_bytes;
}

static void Mock_UploadToTexture(
    SDL_GPUCommandBuffer *commandBuffer,
    const SDL_GPUTextureTransferInfo *source,
    const SDL_GPUTextureRegion *destination,
    bool cycle)
{
    (void)cycle;
    MockCmdBuf *cmd = (MockCmdBuf *)commandBuffer;
    MockGPUDriver *drv = (MockGPUDriver *)cmd->common.device->driverData;
    MockBuffer *src = (MockBuffer *)source->transfer_buffer;
    MockTexture *dst = (MockTexture *)destination->texture;
    const SDL_GPUTextureCreateInfo *ti = &dst->header.info;
    Uint32 bs = SDL_GPUTextureFormatTexelBlockSize(ti->format);
    Uint32 bw = (Uint32)SDL_max(1, Texture_GetBlockWidth(ti->format));
    Uint32 bh = (Uint32)SDL_max(1, Texture_GetBlockHeight(ti->format));

    Uint32 mip_w = SDL_max(1u, ti->width >> destination->mip_level);
    Uint32 dst_row_pitch = ((mip_w + bw - 1u) / bw) * bs;
    Uint32 eff_ppr = source->pixels_per_row ? source->pixels_per_row : destination->w;
    Uint32 eff_rpl = source->rows_per_layer ? source->rows_per_layer : destination->h;
    Uint32 src_row_pitch = ((eff_ppr + bw - 1u) / bw) * bs;
    Uint32 copy_row_bytes = ((destination->w + bw - 1u) / bw) * bs;
    Uint32 copy_block_rows = (destination->h + bh - 1u) / bh;
    Uint32 src_slice_pitch = src_row_pitch * ((eff_rpl + bh - 1u) / bh);
    Uint32 mip_h = SDL_max(1u, ti->height >> destination->mip_level);
    Uint32 dst_slice_pitch = dst_row_pitch * ((mip_h + bh - 1u) / bh);

    SDL_LockMutex(drv->lock);
    drv->upload_texture_calls++;
    Uint32 base_off = Mock_TextureMipOffset(dst, destination->mip_level, destination->layer);
    for (Uint32 slice = 0; slice < destination->d; ++slice) {
        Uint32 dst_z = destination->z + slice;
        for (Uint32 row = 0; row < copy_block_rows; ++row) {
            Uint32 src_off = source->offset + slice * src_slice_pitch + row * src_row_pitch;
            Uint32 dst_off = base_off + dst_z * dst_slice_pitch +
                             ((destination->y / bh) + row) * dst_row_pitch +
                             (destination->x / bw) * bs;
            SDL_memcpy(dst->data + dst_off, src->data + src_off, copy_row_bytes);
        }
    }
    SDL_UnlockMutex(drv->lock);
}

static SDL_GPUFence *Mock_SubmitAndAcquireFence(SDL_GPUCommandBuffer *commandBuffer)
{
    MockCmdBuf *cmd = (MockCmdBuf *)commandBuffer;
    MockGPUDriver *drv = (MockGPUDriver *)cmd->common.device->driverData;
    MockFence *f = (MockFence *)SDL_calloc(1, sizeof(MockFence));
    if (!f) {
        SDL_free(cmd);
        return NULL;
    }
    SDL_SetAtomicInt(&f->signaled, 1);
    SDL_SetAtomicInt(&f->refcount, 1);
    SDL_LockMutex(drv->lock);
    drv->submit_calls++;
    SDL_UnlockMutex(drv->lock);
    SDL_free(cmd);
    return (SDL_GPUFence *)f;
}

static bool Mock_Cancel(SDL_GPUCommandBuffer *commandBuffer)
{
    SDL_free(commandBuffer);
    return true;
}

static bool Mock_QueryFence(SDL_GPURenderer *driverData, SDL_GPUFence *fence)
{
    (void)driverData;
    MockFence *f = (MockFence *)fence;
    return f ? (SDL_GetAtomicInt(&f->signaled) != 0) : true;
}

static bool Mock_WaitForFences(SDL_GPURenderer *driverData, bool waitAll, SDL_GPUFence *const *fences, Uint32 numFences)
{
    (void)driverData;
    (void)waitAll;
    (void)fences;
    (void)numFences;
    return true;
}

static void Mock_ReleaseFence(SDL_GPURenderer *driverData, SDL_GPUFence *fence)
{
    (void)driverData;
    SDL_free(fence);
}

static bool Mock_SupportsTextureFormat(
    SDL_GPURenderer *driverData,
    SDL_GPUTextureFormat format,
    SDL_GPUTextureType type,
    SDL_GPUTextureUsageFlags usage)
{
    (void)driverData;
    (void)format;
    (void)type;
    (void)usage;
    return true;
}

static bool Mock_SupportsSampleCount(
    SDL_GPURenderer *driverData,
    SDL_GPUTextureFormat format,
    SDL_GPUSampleCount desiredSampleCount)
{
    (void)driverData;
    (void)format;
    (void)desiredSampleCount;
    return true;
}

static void *Mock_CreateNativeGPUIOQueue(
    SDL_GPURenderer *driverData,
    const SDL_GPUIOQueueCreateInfo *createinfo,
    SDL_GPUIOBackendType *out_backend)
{
    (void)createinfo;
    MockGPUDriver *drv = (MockGPUDriver *)driverData;
    if (!drv->enable_native) {
        return NULL;
    }
    if (out_backend) {
        *out_backend = drv->native_backend;
    }
    return drv;
}

static void Mock_DestroyNativeGPUIOQueue(SDL_GPURenderer *driverData, void *native_io)
{
    (void)driverData;
    (void)native_io;
}

static bool Mock_NativeGPUIOSupportsCodec(SDL_GPURenderer *driverData, void *native_io, SDL_GPUCompressionCodec codec)
{
    (void)driverData;
    return (native_io != NULL && codec == SDL_GPU_COMPRESSION_NONE);
}

static SDL_GPUNativeIOResult Mock_NativeGPUIOLoadBuffer(
    SDL_GPURenderer *driverData,
    void *native_io,
    const SDL_GPUBufferLoadInfo *info,
    Uint64 effective_src_size,
    char *errbuf,
    size_t errbuf_size)
{
    (void)native_io;
    MockGPUDriver *drv = (MockGPUDriver *)driverData;
    SDL_LockMutex(drv->lock);
    drv->native_buffer_calls++;
    SDL_GPUNativeIOResult forced = drv->native_forced_result;
    SDL_UnlockMutex(drv->lock);

    if (forced == SDL_GPU_NATIVE_IO_FALLBACK) {
        return SDL_GPU_NATIVE_IO_FALLBACK;
    }
    if (forced == SDL_GPU_NATIVE_IO_ERROR) {
        SDL_strlcpy(errbuf, "Mock native GPU I/O injected error", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }

    SDL_IOStream *io = SDL_IOFromFile(info->file_path, "rb");
    if (!io) {
        SDL_strlcpy(errbuf, "Mock native file open failed", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }
    MockBuffer *dst = (MockBuffer *)info->dst_buffer;
    bool ok = (SDL_SeekIO(io, (Sint64)info->src_offset, SDL_IO_SEEK_SET) >= 0) &&
              (SDL_ReadIO(io, dst->data + info->dst_offset, (size_t)effective_src_size) == (size_t)effective_src_size);
    SDL_CloseIO(io);
    if (!ok) {
        SDL_strlcpy(errbuf, "Mock native read short/failed", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }
    return SDL_GPU_NATIVE_IO_OK;
}

static SDL_GPUNativeIOResult Mock_NativeGPUIOLoadTexture(
    SDL_GPURenderer *driverData,
    void *native_io,
    const SDL_GPUTextureLoadInfo *info,
    Uint64 effective_src_size,
    Uint32 expected_uncompressed_size,
    char *errbuf,
    size_t errbuf_size)
{
    (void)native_io;
    (void)expected_uncompressed_size;
    MockGPUDriver *drv = (MockGPUDriver *)driverData;
    SDL_LockMutex(drv->lock);
    drv->native_texture_calls++;
    SDL_GPUNativeIOResult forced = drv->native_forced_result;
    SDL_UnlockMutex(drv->lock);

    if (forced == SDL_GPU_NATIVE_IO_FALLBACK) {
        return SDL_GPU_NATIVE_IO_FALLBACK;
    }
    if (forced == SDL_GPU_NATIVE_IO_ERROR) {
        SDL_strlcpy(errbuf, "Mock native texture I/O injected error", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }

    SDL_IOStream *io = SDL_IOFromFile(info->file_path, "rb");
    if (!io) {
        SDL_strlcpy(errbuf, "Mock native texture file open failed", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }
    MockTexture *dst = (MockTexture *)info->dst_region.texture;
    Uint32 off = Mock_TextureMipOffset(dst, info->dst_region.mip_level, info->dst_region.layer);
    bool ok = (SDL_SeekIO(io, (Sint64)info->src_offset, SDL_IO_SEEK_SET) >= 0) &&
              (SDL_ReadIO(io, dst->data + off, (size_t)effective_src_size) == (size_t)effective_src_size);
    SDL_CloseIO(io);
    if (!ok) {
        SDL_strlcpy(errbuf, "Mock native texture read failed", errbuf_size);
        return SDL_GPU_NATIVE_IO_ERROR;
    }
    return SDL_GPU_NATIVE_IO_OK;
}

static SDL_GPUDevice *CreateMockDevice(MockGPUDriver **out_drv)
{
    MockGPUDriver *drv = (MockGPUDriver *)SDL_calloc(1, sizeof(MockGPUDriver));
    REQUIRE(drv != NULL);
    drv->lock = SDL_CreateMutex();
    REQUIRE(drv->lock != NULL);

    SDL_GPUDevice *dev = (SDL_GPUDevice *)SDL_calloc(1, sizeof(SDL_GPUDevice));
    REQUIRE(dev != NULL);

    dev->driverData = (SDL_GPURenderer *)drv;
    dev->backend = "mock_gpuio";
    dev->debug_mode = true;
    dev->CreateBuffer = Mock_CreateBuffer;
    dev->CreateTransferBuffer = Mock_CreateTransferBuffer;
    dev->CreateTexture = Mock_CreateTexture;
    dev->ReleaseBuffer = Mock_ReleaseBuffer;
    dev->ReleaseTransferBuffer = Mock_ReleaseTransferBuffer;
    dev->ReleaseTexture = Mock_ReleaseTexture;
    dev->MapTransferBuffer = Mock_MapTransferBuffer;
    dev->UnmapTransferBuffer = Mock_UnmapTransferBuffer;
    dev->AcquireCommandBuffer = Mock_AcquireCommandBuffer;
    dev->BeginCopyPass = Mock_BeginCopyPass;
    dev->EndCopyPass = Mock_EndCopyPass;
    dev->UploadToBuffer = Mock_UploadToBuffer;
    dev->UploadToTexture = Mock_UploadToTexture;
    dev->SubmitAndAcquireFence = Mock_SubmitAndAcquireFence;
    dev->Cancel = Mock_Cancel;
    dev->QueryFence = Mock_QueryFence;
    dev->WaitForFences = Mock_WaitForFences;
    dev->ReleaseFence = Mock_ReleaseFence;
    dev->SupportsTextureFormat = Mock_SupportsTextureFormat;
    dev->SupportsSampleCount = Mock_SupportsSampleCount;
    dev->CreateNativeGPUIOQueue = Mock_CreateNativeGPUIOQueue;
    dev->DestroyNativeGPUIOQueue = Mock_DestroyNativeGPUIOQueue;
    dev->NativeGPUIOSupportsCodec = Mock_NativeGPUIOSupportsCodec;
    dev->NativeGPUIOLoadBuffer = Mock_NativeGPUIOLoadBuffer;
    dev->NativeGPUIOLoadTexture = Mock_NativeGPUIOLoadTexture;

    if (out_drv) {
        *out_drv = drv;
    }
    return dev;
}

static void DestroyMockDevice(SDL_GPUDevice *dev)
{
    if (!dev) {
        return;
    }
    MockGPUDriver *drv = (MockGPUDriver *)dev->driverData;
    if (drv) {
        SDL_DestroyMutex(drv->lock);
        SDL_free(drv);
    }
    SDL_free(dev);
}

/* ============================================================================
 * Case 1: LZ4 Codec Round-Trip & Adversarial Security Fuzzing
 * ============================================================================ */

static void codec_lz4_roundtrip_and_fuzz(void)
{
    static const size_t test_sizes[] = { 0, 1, 7, 12, 13, 64, 4096, 65536, 196608 };
    for (size_t s = 0; s < SDL_arraysize(test_sizes); ++s) {
        size_t sz = test_sizes[s];
        for (int mode = 0; mode < 3; ++mode) {
            Uint8 *raw = (Uint8 *)SDL_malloc(sz ? sz : 1u);
            size_t comp_cap = sz + (sz / 255u) + 64u;
            Uint8 *comp = (Uint8 *)SDL_malloc(comp_cap);
            Uint8 *dec = (Uint8 *)SDL_malloc(sz ? sz : 1u);
            REQUIRE(raw && comp && dec);

            if (mode == 0 && sz > 0) {
                /* Highly repetitive RLE */
                SDL_memset(raw, 0xA5, sz);
            } else {
                FillPattern(raw, sz, (Uint32)(1000u + s * 17u + (size_t)mode), mode == 1);
            }

            size_t comp_sz = 0;
            CHECK(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, raw, sz, comp, comp_cap, &comp_sz));
            if (mode == 0 && sz >= 4096u) {
                CHECK(comp_sz < sz / 8u);
            }

            size_t dec_sz = 0;
            CHECK(SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, comp, comp_sz, dec, sz, &dec_sz));
            CHECK_INT(dec_sz, sz);
            if (sz > 0) {
                CHECK(SDL_memcmp(raw, dec, sz) == 0);
            }

            /* Insufficient compress buffer must cleanly fail */
            if (comp_sz > 1u) {
                size_t dummy = 0;
                CHECK(!SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, raw, sz, comp, comp_sz - 1u, &dummy));
            }

            SDL_free(raw);
            SDL_free(comp);
            SDL_free(dec);
        }
    }

    /* Targeted malformed LZ4 security vectors */
    Uint8 out_buf[256];
    {
        /* Zero offset (underflow/infinite copy) */
        const Uint8 bad_zero_off[] = { 0x10, 0x41, 0x00, 0x00 };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, bad_zero_off, sizeof(bad_zero_off), out_buf, 16, NULL));

        /* OOB offset > current output position */
        const Uint8 bad_oob_off[] = { 0x10, 0x41, 0x05, 0x00 };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, bad_oob_off, sizeof(bad_oob_off), out_buf, 16, NULL));

        /* Truncated literal length continuation */
        const Uint8 bad_trunc_lit[] = { 0xF0, 0xFF, 0xFF };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, bad_trunc_lit, sizeof(bad_trunc_lit), out_buf, 64, NULL));

        /* Truncated match length continuation */
        const Uint8 bad_trunc_ml[] = { 0x1F, 0x41, 0x01, 0x00, 0xFF };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, bad_trunc_ml, sizeof(bad_trunc_ml), out_buf, 256, NULL));

        /* Output size mismatch (too small / too big) */
        const Uint8 valid_small[] = { 0x40, 'A', 'B', 'C', 'D' };
        CHECK(SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, valid_small, sizeof(valid_small), out_buf, 4, NULL));
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, valid_small, sizeof(valid_small), out_buf, 3, NULL));
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, valid_small, sizeof(valid_small), out_buf, 5, NULL));

        /* Trailing bytes for empty output */
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, valid_small, 1, out_buf, 0, NULL));
    }

    /* 512 deterministic fuzz mutations on LZ4 decoder */
    Uint8 seed_raw[256];
    Uint8 seed_comp[512];
    size_t seed_comp_sz = 0;
    FillPattern(seed_raw, sizeof(seed_raw), 0xCAFEBABEu, true);
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, seed_raw, sizeof(seed_raw), seed_comp, sizeof(seed_comp), &seed_comp_sz));

    Uint32 rng = 0x51A7F00Du;
    for (int iter = 0; iter < 512; ++iter) {
        Uint8 mut[512];
        size_t mut_sz = seed_comp_sz;
        SDL_memcpy(mut, seed_comp, mut_sz);

        Uint32 kind = RngNext(&rng) % 4u;
        if (kind == 0 && mut_sz > 0) {
            mut[RngNext(&rng) % mut_sz] ^= (Uint8)(1u + (RngNext(&rng) % 255u));
        } else if (kind == 1 && mut_sz > 1u) {
            mut_sz = RngNext(&rng) % mut_sz; /* Truncate */
        } else if (kind == 2) {
            size_t n = 1u + (RngNext(&rng) % 128u);
            for (size_t k = 0; k < n; ++k) {
                mut[k] = (Uint8)(RngNext(&rng) & 0xFFu);
            }
            mut_sz = n;
        } else if (mut_sz < sizeof(mut) - 4u) {
            mut[mut_sz++] = 0xFFu;
            mut[mut_sz++] = 0x00u;
        }
        size_t target_sz = (RngNext(&rng) % 2u == 0) ? sizeof(seed_raw) : (RngNext(&rng) % 300u);
        Uint8 fuzz_out[320];
        (void)SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, mut, mut_sz, fuzz_out, target_sz, NULL);
    }
}

/* ============================================================================
 * Case 2: GDeflate v1 Tiled RFC 1951 Round-Trip, Dynamic Huffman & Fuzzing
 * ============================================================================ */

static void codec_gdeflate_roundtrip_and_fuzz(void)
{
    /* Includes exact 64 KiB boundary (last_tile_size == 0) and multi-tile > 192 KiB */
    static const size_t test_sizes[] = { 0, 1, 17, 4096, 65535, 65536, 65537, 131072, 200000 };
    for (size_t s = 0; s < SDL_arraysize(test_sizes); ++s) {
        size_t sz = test_sizes[s];
        for (int mode = 0; mode < 2; ++mode) {
            Uint8 *raw = (Uint8 *)SDL_malloc(sz ? sz : 1u);
            size_t comp_cap = sz + 4096u;
            Uint8 *comp = (Uint8 *)SDL_malloc(comp_cap);
            Uint8 *dec = (Uint8 *)SDL_malloc(sz ? sz : 1u);
            REQUIRE(raw && comp && dec);

            FillPattern(raw, sz, (Uint32)(7777u + s * 31u + (size_t)mode), mode == 0);

            size_t comp_sz = 0;
            CHECK(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, raw, sz, comp, comp_cap, &comp_sz));
            CHECK(comp_sz >= 8u);
            CHECK_INT(comp[0], 0x04);
            CHECK_INT(comp[1], 0xFB);
            if (mode == 0 && sz >= 65536u) {
                CHECK(comp_sz < sz / 2u);
            }

            size_t dec_sz = 0;
            CHECK(SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, comp, comp_sz, dec, sz, &dec_sz));
            CHECK_INT(dec_sz, sz);
            if (sz > 0) {
                CHECK(SDL_memcmp(raw, dec, sz) == 0);
            }

            SDL_free(raw);
            SDL_free(comp);
            SDL_free(dec);
        }
    }

    /* Targeted corrupt GDeflate security vectors */
    Uint8 out_buf[256];
    {
        /* Truncated header */
        const Uint8 short_hdr[4] = { 0x04, 0xFB, 0x01, 0x00 };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, short_hdr, sizeof(short_hdr), out_buf, 4, NULL));

        /* Bad magic */
        Uint8 bad_magic[12] = { 0x04, 0xFA, 0x00, 0x00, 0x01, 0x00, 0x10, 0x00 };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, bad_magic, 8, out_buf, 0, NULL));

        /* Bad stored block checksum (len ^ nlen != 0xFFFF) */
        Uint8 bad_stored[8 + 4 + 9] = {
            0x04, 0xFB, 0x01, 0x00,
            0x11, 0x00, 0x10, 0x00, /* tile_size_idx=1, last_tile_size=4, flags=1 */
            0x09, 0x00, 0x00, 0x00, /* tile_end = 9 */
            0x01, 0x04, 0x00, 0x00, 0x00, 'A', 'B', 'C', 'D' /* corrupt nlen */
        };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, bad_stored, sizeof(bad_stored), out_buf, 4, NULL));

        /* Invalid deflate block type 3 */
        Uint8 bad_btype[8 + 4 + 2] = {
            0x04, 0xFB, 0x01, 0x00,
            0x11, 0x00, 0x10, 0x00,
            0x02, 0x00, 0x00, 0x00,
            0x07, 0x00 /* bfinal=1, btype=3 */
        };
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, bad_btype, sizeof(bad_btype), out_buf, 4, NULL));

        /* Non-monotonic tile offset table */
        Uint8 bad_mono[8 + 8 + 4] = {
            0x04, 0xFB, 0x02, 0x00,
            0x11, 0x00, 0x10, 0x00,
            0x04, 0x00, 0x00, 0x00,
            0x02, 0x00, 0x00, 0x00, /* end[1] < end[0] */
            0, 0, 0, 0
        };
        Uint8 *big_out = (Uint8 *)SDL_malloc(65540u);
        REQUIRE(big_out != NULL);
        CHECK(!SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, bad_mono, sizeof(bad_mono), big_out, 65540u, NULL));
        SDL_free(big_out);
    }

    /* 512 deterministic fuzz mutations on GDeflate/RFC1951 decoder */
    Uint8 seed_raw[1024];
    Uint8 seed_comp[2048];
    size_t seed_comp_sz = 0;
    FillPattern(seed_raw, sizeof(seed_raw), 0xBADC0FFEu, true);
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, seed_raw, sizeof(seed_raw), seed_comp, sizeof(seed_comp), &seed_comp_sz));

    Uint32 rng = 0xDEADC0DEu;
    for (int iter = 0; iter < 512; ++iter) {
        Uint8 mut[2048];
        size_t mut_sz = seed_comp_sz;
        SDL_memcpy(mut, seed_comp, mut_sz);

        Uint32 kind = RngNext(&rng) % 4u;
        if (kind == 0 && mut_sz > 0) {
            mut[RngNext(&rng) % mut_sz] ^= (Uint8)(1u + (RngNext(&rng) % 255u));
        } else if (kind == 1 && mut_sz > 1u) {
            mut_sz = RngNext(&rng) % mut_sz;
        } else if (kind == 2 && mut_sz > 12u) {
            /* Corrupt specifically inside RFC 1951 bitstream */
            size_t pos = 12u + (RngNext(&rng) % (mut_sz - 12u));
            mut[pos] ^= (Uint8)(1u + (RngNext(&rng) % 255u));
        } else {
            /* Inject random dynamic Huffman header bytes inside valid container */
            mut[12] = 0x05u; /* bfinal=1, btype=2 (dynamic) */
            for (size_t k = 13u; k < SDL_min(mut_sz, (size_t)48u); ++k) {
                mut[k] = (Uint8)(RngNext(&rng) & 0xFFu);
            }
        }
        Uint8 fuzz_out[1024];
        (void)SDL_DecompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, mut, mut_sz, fuzz_out, sizeof(fuzz_out), NULL);
    }
}

/* ============================================================================
 * Case 3: Strict Validation, Integer Overflows & Capacity Limits
 * ============================================================================ */

static void validation_bounds_and_overflow(void)
{
    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    CHECK(SDL_CreateGPUIOQueue(NULL, NULL) == NULL);

    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP;
    qcfg.staging_slot_count = 2;
    qcfg.staging_slot_size = 4096;
    qcfg.max_inflight_requests = 2;

    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    CHECK(SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_NONE));
    CHECK(SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_LZ4));
    CHECK(SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_GDEFLATE));
    CHECK(!SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_ZSTD));
    CHECK(!SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_CUSTOM));
    CHECK(!SDL_GPUIOQueueSupportsCodec(q, (SDL_GPUCompressionCodec)99));

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = 1024;
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf != NULL);

    Uint8 mem[1024];
    SDL_zeroa(mem);

    /* Invalid buffer load infos */
    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    CHECK(!SDL_LoadFileToGPUBufferAsync(NULL, &bi));
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, NULL));
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* NULL dst_buffer */

    bi.dst_buffer = buf;
    bi.uncompressed_size = 64;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Neither file_path nor memory_src */

    bi.file_path = "a.bin";
    bi.memory_src = mem;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Both set */

    bi.file_path = "";
    bi.memory_src = NULL;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Empty file_path */

    bi.file_path = NULL;
    bi.memory_src = mem;
    bi.uncompressed_size = 0;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Zero uncompressed_size */

    bi.uncompressed_size = 2048;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Exceeds buffer size */

    bi.dst_offset = 0xFFFFF000u;
    bi.uncompressed_size = 0x2000u;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Uint32 dst_offset + size overflow */

    bi.dst_offset = 0;
    bi.uncompressed_size = 64;
    bi.src_offset = SDL_MAX_UINT64 - 16u;
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* Uint64 src_offset + size overflow */

    bi.src_offset = 0;
    bi.src_size = 32; /* Mismatch with uncompressed_size for NONE */
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.codec = SDL_GPU_COMPRESSION_LZ4;
    bi.src_size = 0; /* Compressed requires non-zero src_size */
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.codec = SDL_GPU_COMPRESSION_ZSTD;
    bi.src_size = 32; /* Unsupported without callback */
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi));

    /* Texture bounds & block-compressed alignment validation */
    SDL_GPUTextureCreateInfo tci;
    SDL_zero(tci);
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM;
    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = 16;
    tci.height = 16;
    tci.layer_count_or_depth = 1;
    tci.num_levels = 2;
    SDL_GPUTexture *bc7_tex = SDL_CreateGPUTexture(dev, &tci);
    REQUIRE(bc7_tex != NULL);

    SDL_GPUTextureLoadInfo ti;
    SDL_zero(ti);
    ti.memory_src = mem;
    ti.dst_region.texture = bc7_tex;
    ti.dst_region.w = 8;
    ti.dst_region.h = 8;
    ti.dst_region.d = 1;

    ti.dst_region.mip_level = 2; /* OOB mip */
    CHECK(!SDL_LoadFileToGPUTextureAsync(q, &ti));

    ti.dst_region.mip_level = 0;
    ti.dst_region.x = 2; /* Unaligned for 4x4 BC7 */
    CHECK(!SDL_LoadFileToGPUTextureAsync(q, &ti));

    ti.dst_region.x = 0;
    ti.dst_region.z = 1; /* Non-zero z for 2D */
    CHECK(!SDL_LoadFileToGPUTextureAsync(q, &ti));

    ti.dst_region.z = 0;
    ti.pixels_per_row = 4; /* < w */
    CHECK(!SDL_LoadFileToGPUTextureAsync(q, &ti));

    ti.pixels_per_row = 0;
    ti.uncompressed_size = 999; /* Wrong byte size for 8x8 BC7 (should be 2*2*16 = 64) */
    CHECK(!SDL_LoadFileToGPUTextureAsync(q, &ti));

    /* Capacity check (max_inflight_requests == 2) */
    bi.codec = SDL_GPU_COMPRESSION_NONE;
    bi.src_size = 0;
    bi.uncompressed_size = 64;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(!SDL_LoadFileToGPUBufferAsync(q, &bi)); /* 3rd request rejected */

    SDL_CancelGPUIOQueue(q);
    SDL_GPUIOOutcome out;
    int canceled = 0;
    while (SDL_GetGPUIOOutcome(q, &out)) {
        CHECK_INT(out.result, SDL_GPU_IO_CANCELED);
        canceled++;
    }
    CHECK_INT(canceled, 2);

    SDL_ReleaseGPUTexture(dev, bc7_tex);
    SDL_ReleaseGPUBuffer(dev, buf);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);
}

/* ============================================================================
 * Case 4: Zero-Copy OS File -> Buffer & Texture (Worker + Manual Pump)
 * ============================================================================ */

static void zero_copy_file_to_buffer_and_texture(void)
{
    char buf_file[512];
    char tex_file[512];
    MakeTempPath(buf_file, sizeof(buf_file), "gpuio_test_buf.bin");
    MakeTempPath(tex_file, sizeof(tex_file), "gpuio_test_tex.bin");

    const Uint32 buf_sz = 12288u;
    const Uint32 tex_w = 32u, tex_h = 32u;
    const Uint32 tex_sz = tex_w * tex_h * 4u;
    const Uint32 mip1_sz = 16u * 16u * 4u;

    Uint8 *buf_expected = (Uint8 *)SDL_malloc(buf_sz);
    Uint8 *tex_expected = (Uint8 *)SDL_malloc(tex_sz + mip1_sz);
    REQUIRE(buf_expected && tex_expected);
    FillPattern(buf_expected, buf_sz, 0x11223344u, false);
    FillPattern(tex_expected, tex_sz + mip1_sz, 0x55667788u, false);

    REQUIRE(WriteFileBytes(buf_file, buf_expected, buf_sz));
    REQUIRE(WriteFileBytes(tex_file, tex_expected, tex_sz + mip1_sz));

    for (int pump_mode = 0; pump_mode < 2; ++pump_mode) {
        MockGPUDriver *drv = NULL;
        SDL_GPUDevice *dev = CreateMockDevice(&drv);

        SDL_GPUIOQueueCreateInfo qcfg;
        SDL_zero(qcfg);
        qcfg.flags = (pump_mode == 0) ? SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING
                                      : (SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING | SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP);
        qcfg.staging_slot_count = 4;
        qcfg.staging_slot_size = 65536;

        SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
        REQUIRE(q != NULL);

        SDL_GPUBufferCreateInfo bci;
        SDL_zero(bci);
        bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        bci.size = buf_sz;
        SDL_GPUBuffer *gpu_buf = SDL_CreateGPUBuffer(dev, &bci);
        REQUIRE(gpu_buf != NULL);

        SDL_GPUTextureCreateInfo tci;
        SDL_zero(tci);
        tci.type = SDL_GPU_TEXTURETYPE_2D;
        tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tci.width = tex_w;
        tci.height = tex_h;
        tci.layer_count_or_depth = 1;
        tci.num_levels = 2;
        SDL_GPUTexture *gpu_tex = SDL_CreateGPUTexture(dev, &tci);
        REQUIRE(gpu_tex != NULL);

        /* Enqueue buffer slice + mip0 texture + mip1 texture */
        SDL_GPUBufferLoadInfo bi;
        SDL_zero(bi);
        bi.file_path = buf_file;
        bi.src_offset = 1024;
        bi.dst_buffer = gpu_buf;
        bi.dst_offset = 512;
        bi.uncompressed_size = buf_sz - 1024u;
        bi.userdata = (void *)(uintptr_t)101;
        CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

        SDL_GPUTextureLoadInfo ti0;
        SDL_zero(ti0);
        ti0.file_path = tex_file;
        ti0.dst_region.texture = gpu_tex;
        ti0.dst_region.mip_level = 0;
        ti0.dst_region.w = tex_w;
        ti0.dst_region.h = tex_h;
        ti0.dst_region.d = 1;
        ti0.userdata = (void *)(uintptr_t)202;
        CHECK(SDL_LoadFileToGPUTextureAsync(q, &ti0));

        SDL_GPUTextureLoadInfo ti1;
        SDL_zero(ti1);
        ti1.file_path = tex_file;
        ti1.src_offset = tex_sz;
        ti1.dst_region.texture = gpu_tex;
        ti1.dst_region.mip_level = 1;
        ti1.dst_region.w = 16;
        ti1.dst_region.h = 16;
        ti1.dst_region.d = 1;
        ti1.userdata = (void *)(uintptr_t)303;
        CHECK(SDL_LoadFileToGPUTextureAsync(q, &ti1));

        CHECK(SDL_SubmitGPUIOQueue(q));

        int completed = 0;
        for (int i = 0; i < 3; ++i) {
            SDL_GPUIOOutcome out;
            CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
            CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
            CHECK_INT(out.backend_used, SDL_GPU_IO_BACKEND_STAGING_RING);
            completed++;
        }
        CHECK_INT(completed, 3);

        MockBuffer *mb = (MockBuffer *)gpu_buf;
        CHECK(SDL_memcmp(mb->data + 512, buf_expected + 1024, buf_sz - 1024u) == 0);

        MockTexture *mt = (MockTexture *)gpu_tex;
        CHECK(SDL_memcmp(mt->data, tex_expected, tex_sz + mip1_sz) == 0);

        SDL_GPUIOQueueStats stats;
        CHECK(SDL_GetGPUIOQueueStats(q, &stats));
        CHECK_INT(stats.total_requests_completed, 3);
        CHECK_INT(stats.zero_copy_direct_reads, 3);
        CHECK(stats.total_gpu_submits >= 1u);

        SDL_ReleaseGPUTexture(dev, gpu_tex);
        SDL_ReleaseGPUBuffer(dev, gpu_buf);
        SDL_DestroyGPUIOQueue(q);
        DestroyMockDevice(dev);
    }

    SDL_RemovePath(buf_file);
    SDL_RemovePath(tex_file);
    SDL_free(buf_expected);
    SDL_free(tex_expected);
}

/* ============================================================================
 * Case 5: Chunked Large Buffer Streaming Through Tiny Staging Ring
 * ============================================================================ */

static void chunked_large_buffer_streaming(void)
{
    char big_file[512];
    MakeTempPath(big_file, sizeof(big_file), "gpuio_test_chunked.bin");

    const Uint32 big_sz = 196608u; /* 192 KiB */
    Uint8 *expected = (Uint8 *)SDL_malloc(big_sz);
    REQUIRE(expected != NULL);
    FillPattern(expected, big_sz, 0x99887766u, false);
    REQUIRE(WriteFileBytes(big_file, expected, big_sz));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    /* Tiny 2 x 16 KiB staging ring -> forces 12 sequential/pipelined chunks! */
    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
    qcfg.staging_slot_count = 2;
    qcfg.staging_slot_size = 16384;

    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = big_sz;
    SDL_GPUBuffer *buf_file_dst = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *buf_mem_dst = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf_file_dst && buf_mem_dst);

    SDL_GPUBufferLoadInfo bi1;
    SDL_zero(bi1);
    bi1.file_path = big_file;
    bi1.dst_buffer = buf_file_dst;
    bi1.uncompressed_size = big_sz;
    bi1.cycle = true;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi1));

    SDL_GPUBufferLoadInfo bi2;
    SDL_zero(bi2);
    bi2.memory_src = expected;
    bi2.dst_buffer = buf_mem_dst;
    bi2.uncompressed_size = big_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi2));

    CHECK(SDL_SubmitGPUIOQueue(q));

    for (int i = 0; i < 2; ++i) {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 10000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        CHECK_INT(out.bytes_read, big_sz);
        CHECK_INT(out.bytes_uploaded, big_sz);
    }

    CHECK(SDL_memcmp(((MockBuffer *)buf_file_dst)->data, expected, big_sz) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)buf_mem_dst)->data, expected, big_sz) == 0);
    CHECK(drv->upload_buffer_calls >= 24u); /* 12 chunks x 2 buffers */

    SDL_ReleaseGPUBuffer(dev, buf_file_dst);
    SDL_ReleaseGPUBuffer(dev, buf_mem_dst);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);
    SDL_RemovePath(big_file);
    SDL_free(expected);
}

/* ============================================================================
 * Case 6: Compressed LZ4, Multi-Tile GDeflate, & Custom/ZSTD Callbacks
 * ============================================================================ */

typedef struct XorCodecCtx
{
    Uint8 key;
    bool force_fail;
    bool wrong_size;
} XorCodecCtx;

static bool SDLCALL CustomXorDecompress(
    void *userdata,
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_size,
    size_t *out_decompressed_size)
{
    XorCodecCtx *ctx = (XorCodecCtx *)userdata;
    (void)codec;
    if (ctx->force_fail) {
        SDL_SetError("Custom codec forced failure");
        return false;
    }
    if (src_size != dst_size) {
        return false;
    }
    const Uint8 *s = (const Uint8 *)src;
    Uint8 *d = (Uint8 *)dst;
    for (size_t i = 0; i < src_size; ++i) {
        d[i] = (Uint8)(s[i] ^ ctx->key);
    }
    *out_decompressed_size = ctx->wrong_size ? (dst_size - 1u) : dst_size;
    return true;
}

static void compressed_lz4_gdeflate_and_custom_codecs(void)
{
    char lz4_file[512];
    char gd_file[512];
    char custom_file[512];
    MakeTempPath(lz4_file, sizeof(lz4_file), "gpuio_test_payload.lz4");
    MakeTempPath(gd_file, sizeof(gd_file), "gpuio_test_payload.gd");
    MakeTempPath(custom_file, sizeof(custom_file), "gpuio_test_payload.xor");

    const Uint32 raw_sz = 140000u; /* > 2 GDeflate 64 KiB tiles! */
    Uint8 *raw = (Uint8 *)SDL_malloc(raw_sz);
    Uint8 *lz4_buf = (Uint8 *)SDL_malloc(raw_sz + 4096u);
    Uint8 *gd_buf = (Uint8 *)SDL_malloc(raw_sz + 4096u);
    Uint8 *xor_buf = (Uint8 *)SDL_malloc(raw_sz);
    REQUIRE(raw && lz4_buf && gd_buf && xor_buf);

    FillPattern(raw, raw_sz, 0x31415926u, true);

    size_t lz4_sz = 0, gd_sz = 0;
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, raw, raw_sz, lz4_buf, raw_sz + 4096u, &lz4_sz));
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, raw, raw_sz, gd_buf, raw_sz + 4096u, &gd_sz));
    for (Uint32 i = 0; i < raw_sz; ++i) {
        xor_buf[i] = (Uint8)(raw[i] ^ 0x5Au);
    }

    REQUIRE(WriteFileBytes(lz4_file, lz4_buf, lz4_sz));
    REQUIRE(WriteFileBytes(gd_file, gd_buf, gd_sz));
    REQUIRE(WriteFileBytes(custom_file, xor_buf, raw_sz));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    XorCodecCtx xctx = { 0x5Au, false, false };
    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
    qcfg.staging_slot_count = 2;
    qcfg.staging_slot_size = 65536; /* Smaller than 140000 -> exercises temp transfer buffer path too! */
    qcfg.decompress_callback = CustomXorDecompress;
    qcfg.decompress_userdata = &xctx;

    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);
    CHECK(SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_ZSTD));
    CHECK(SDL_GPUIOQueueSupportsCodec(q, SDL_GPU_COMPRESSION_CUSTOM));

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = raw_sz;
    SDL_GPUBuffer *b_lz4 = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_gd = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_custom = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_mem_gd = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(b_lz4 && b_gd && b_custom && b_mem_gd);

    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    bi.file_path = lz4_file;
    bi.src_size = lz4_sz;
    bi.codec = SDL_GPU_COMPRESSION_LZ4;
    bi.dst_buffer = b_lz4;
    bi.uncompressed_size = raw_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.file_path = gd_file;
    bi.src_size = gd_sz;
    bi.codec = SDL_GPU_COMPRESSION_GDEFLATE;
    bi.dst_buffer = b_gd;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.file_path = custom_file;
    bi.src_size = raw_sz;
    bi.codec = SDL_GPU_COMPRESSION_CUSTOM;
    bi.dst_buffer = b_custom;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    SDL_zero(bi);
    bi.memory_src = gd_buf;
    bi.src_size = gd_sz;
    bi.codec = SDL_GPU_COMPRESSION_GDEFLATE;
    bi.dst_buffer = b_mem_gd;
    bi.uncompressed_size = raw_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    CHECK(SDL_SubmitGPUIOQueue(q));
    for (int i = 0; i < 4; ++i) {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 10000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        CHECK_INT(out.bytes_uploaded, raw_sz);
    }

    CHECK(SDL_memcmp(((MockBuffer *)b_lz4)->data, raw, raw_sz) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)b_gd)->data, raw, raw_sz) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)b_custom)->data, raw, raw_sz) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)b_mem_gd)->data, raw, raw_sz) == 0);

    /* Test custom decompressor error & wrong output size rejection */
    xctx.wrong_size = true;
    SDL_zero(bi);
    bi.memory_src = xor_buf;
    bi.src_size = raw_sz;
    bi.codec = SDL_GPU_COMPRESSION_ZSTD;
    bi.dst_buffer = b_custom;
    bi.uncompressed_size = raw_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_FAILURE);
        CHECK(out.error[0] != '\0');
    }

    SDL_ReleaseGPUBuffer(dev, b_lz4);
    SDL_ReleaseGPUBuffer(dev, b_gd);
    SDL_ReleaseGPUBuffer(dev, b_custom);
    SDL_ReleaseGPUBuffer(dev, b_mem_gd);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);

    SDL_RemovePath(lz4_file);
    SDL_RemovePath(gd_file);
    SDL_RemovePath(custom_file);
    SDL_free(raw);
    SDL_free(lz4_buf);
    SDL_free(gd_buf);
    SDL_free(xor_buf);
}

/* ============================================================================
 * Case 7: SDL_Storage Container Streaming (Zero-Copy, Sliced & Compressed)
 * ============================================================================ */

static void storage_container_streaming(void)
{
    char dir_path[512];
    MakeTempPath(dir_path, sizeof(dir_path), "gpuio_storage_dir");
    SDL_CreateDirectory(dir_path);

    SDL_Storage *storage = SDL_OpenFileStorage(dir_path);
    REQUIRE(storage != NULL);

    const Uint32 raw_sz = 8192u;
    Uint8 raw[8192];
    Uint8 gd[10240];
    size_t gd_sz = 0;
    FillPattern(raw, raw_sz, 0x2468ACE0u, true);
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, raw, raw_sz, gd, sizeof(gd), &gd_sz));

    REQUIRE(SDL_WriteStorageFile(storage, "raw.bin", raw, raw_sz));
    REQUIRE(SDL_WriteStorageFile(storage, "packed.gd", gd, gd_sz));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
    qcfg.staging_slot_count = 2;
    qcfg.staging_slot_size = 16384;
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = raw_sz;
    SDL_GPUBuffer *b_whole = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_slice = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_comp = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(b_whole && b_slice && b_comp);

    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    bi.storage = storage;
    bi.file_path = "raw.bin";
    bi.dst_buffer = b_whole;
    bi.uncompressed_size = raw_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.src_offset = 1024;
    bi.dst_buffer = b_slice;
    bi.dst_offset = 256;
    bi.uncompressed_size = 2048;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    SDL_zero(bi);
    bi.storage = storage;
    bi.file_path = "packed.gd";
    bi.src_size = gd_sz;
    bi.codec = SDL_GPU_COMPRESSION_GDEFLATE;
    bi.dst_buffer = b_comp;
    bi.uncompressed_size = raw_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    /* OOB storage range should fail cleanly */
    SDL_zero(bi);
    bi.storage = storage;
    bi.file_path = "raw.bin";
    bi.src_offset = raw_sz - 16u;
    bi.dst_buffer = b_whole;
    bi.uncompressed_size = 64u;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    CHECK(SDL_SubmitGPUIOQueue(q));

    int ok_cnt = 0, fail_cnt = 0;
    for (int i = 0; i < 4; ++i) {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        if (out.result == SDL_GPU_IO_COMPLETE) {
            ok_cnt++;
        } else if (out.result == SDL_GPU_IO_FAILURE) {
            fail_cnt++;
        }
    }
    CHECK_INT(ok_cnt, 3);
    CHECK_INT(fail_cnt, 1);

    CHECK(SDL_memcmp(((MockBuffer *)b_whole)->data, raw, raw_sz) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)b_slice)->data + 256, raw + 1024, 2048) == 0);
    CHECK(SDL_memcmp(((MockBuffer *)b_comp)->data, raw, raw_sz) == 0);

    SDL_GPUIOQueueStats stats;
    CHECK(SDL_GetGPUIOQueueStats(q, &stats));
    CHECK(stats.zero_copy_direct_reads >= 1u);

    SDL_ReleaseGPUBuffer(dev, b_whole);
    SDL_ReleaseGPUBuffer(dev, b_slice);
    SDL_ReleaseGPUBuffer(dev, b_comp);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);

    SDL_RemoveStoragePath(storage, "raw.bin");
    SDL_RemoveStoragePath(storage, "packed.gd");
    SDL_CloseStorage(storage);
    SDL_RemovePath(dir_path);
}

/* ============================================================================
 * Case 8: Untrusted Files & GPU Allocation/Map Fault Injection
 * ============================================================================ */

static void untrusted_files_and_error_handling(void)
{
    char short_file[512];
    char bad_lz4_file[512];
    char good_file[512];
    MakeTempPath(short_file, sizeof(short_file), "gpuio_short.bin");
    MakeTempPath(bad_lz4_file, sizeof(bad_lz4_file), "gpuio_corrupt.lz4");
    MakeTempPath(good_file, sizeof(good_file), "gpuio_good.bin");

    const Uint8 short_data[32] = { 1, 2, 3, 4 };
    const Uint8 corrupt_lz4[8] = { 0xF0, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00 };
    Uint8 good_data[512];
    FillPattern(good_data, sizeof(good_data), 0x13579BDFu, false);

    REQUIRE(WriteFileBytes(short_file, short_data, sizeof(short_data)));
    REQUIRE(WriteFileBytes(bad_lz4_file, corrupt_lz4, sizeof(corrupt_lz4)));
    REQUIRE(WriteFileBytes(good_file, good_data, sizeof(good_data)));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING | SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP;
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = 512;
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf != NULL);

    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    bi.dst_buffer = buf;
    bi.uncompressed_size = 512;

    /* 1. Missing file */
    bi.file_path = "this_file_does_not_exist_gpuio_test_404.bin";
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    /* 2. Truncated file */
    bi.file_path = short_file;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    /* 3. Corrupt LZ4 file */
    bi.file_path = bad_lz4_file;
    bi.src_size = sizeof(corrupt_lz4);
    bi.codec = SDL_GPU_COMPRESSION_LZ4;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    CHECK(SDL_SubmitGPUIOQueue(q));
    for (int i = 0; i < 3; ++i) {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_FAILURE);
        CHECK(out.error[0] != '\0');
    }

    /* 4. GPU MapTransferBuffer failure injection */
    drv->fail_map = true;
    SDL_zero(bi);
    bi.file_path = good_file;
    bi.dst_buffer = buf;
    bi.uncompressed_size = 512;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_FAILURE);
    }
    drv->fail_map = false;

    /* 5. GPU AcquireCommandBuffer failure injection */
    drv->fail_acquire_cmd = true;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_FAILURE);
    }
    drv->fail_acquire_cmd = false;

    /* 6. Queue must still be completely healthy after all faults */
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        CHECK(SDL_memcmp(((MockBuffer *)buf)->data, good_data, sizeof(good_data)) == 0);
    }

    SDL_ReleaseGPUBuffer(dev, buf);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);

    SDL_RemovePath(short_file);
    SDL_RemovePath(bad_lz4_file);
    SDL_RemovePath(good_file);
}

/* ============================================================================
 * Case 9: Cancellation & Mid-Flight Teardown Safety
 * ============================================================================ */

static void cancellation_and_teardown_safety(void)
{
    char big_file[512];
    MakeTempPath(big_file, sizeof(big_file), "gpuio_cancel.bin");

    const Uint32 sz = 65536u;
    Uint8 *data = (Uint8 *)SDL_malloc(sz);
    REQUIRE(data != NULL);
    FillPattern(data, sz, 0xFACEB00Cu, false);
    REQUIRE(WriteFileBytes(big_file, data, sz));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
    qcfg.staging_slot_count = 1;
    qcfg.staging_slot_size = 4096;
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = sz;
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf != NULL);

    /* Cancel before submit */
    for (Uint32 i = 0; i < 8u; ++i) {
        SDL_GPUBufferLoadInfo bi;
        SDL_zero(bi);
        bi.file_path = big_file;
        bi.dst_buffer = buf;
        bi.uncompressed_size = sz;
        bi.userdata = (void *)(uintptr_t)(i + 1u);
        CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    }
    SDL_CancelGPUIOQueue(q);

    int canceled_cnt = 0;
    SDL_GPUIOOutcome out;
    while (SDL_GetGPUIOOutcome(q, &out)) {
        CHECK_INT(out.result, SDL_GPU_IO_CANCELED);
        CHECK((uintptr_t)out.userdata >= 1u && (uintptr_t)out.userdata <= 8u);
        canceled_cnt++;
    }
    CHECK_INT(canceled_cnt, 8);

    /* Enqueue & submit many chunked loads, then immediately destroy queue while active (ASan test!) */
    for (Uint32 i = 0; i < 16u; ++i) {
        SDL_GPUBufferLoadInfo bi;
        SDL_zero(bi);
        bi.file_path = big_file;
        bi.dst_buffer = buf;
        bi.uncompressed_size = sz;
        CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    }
    CHECK(SDL_SubmitGPUIOQueue(q));
    SDL_DestroyGPUIOQueue(q); /* Must cleanly drain AsyncIO + join worker + free zero leaks! */

    SDL_ReleaseGPUBuffer(dev, buf);
    DestroyMockDevice(dev);
    SDL_RemovePath(big_file);
    SDL_free(data);
}

/* ============================================================================
 * Case 10: Native Backend Fast Path (DirectStorage / Metal IO) & Fallback
 * ============================================================================ */

static void native_backend_fastpath_and_fallback(void)
{
    char raw_file[512];
    MakeTempPath(raw_file, sizeof(raw_file), "gpuio_native.bin");
    Uint8 payload[4096];
    FillPattern(payload, sizeof(payload), 0x88442211u, false);
    REQUIRE(WriteFileBytes(raw_file, payload, sizeof(payload)));

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);
    drv->enable_native = true;
    drv->native_backend = SDL_GPU_IO_BACKEND_DIRECTSTORAGE;
    drv->native_forced_result = SDL_GPU_NATIVE_IO_OK;

    /* 1. FORCE_STAGING must ignore native hook */
    {
        SDL_GPUIOQueueCreateInfo qcfg;
        SDL_zero(qcfg);
        qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
        SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
        REQUIRE(q != NULL);
        CHECK_INT(SDL_GetGPUIOQueueBackend(q), SDL_GPU_IO_BACKEND_STAGING_RING);
        SDL_DestroyGPUIOQueue(q);
    }

    /* 2. Default (PREFER_NATIVE) must activate DirectStorage mock hook */
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, NULL);
    REQUIRE(q != NULL);
    CHECK_INT(SDL_GetGPUIOQueueBackend(q), SDL_GPU_IO_BACKEND_DIRECTSTORAGE);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = sizeof(payload);
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf != NULL);

    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    bi.file_path = raw_file;
    bi.dst_buffer = buf;
    bi.uncompressed_size = sizeof(payload);

    /* 2a. Native OK */
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        CHECK_INT(out.backend_used, SDL_GPU_IO_BACKEND_DIRECTSTORAGE);
        CHECK(SDL_memcmp(((MockBuffer *)buf)->data, payload, sizeof(payload)) == 0);
        CHECK_INT(drv->native_buffer_calls, 1);
    }

    /* 2b. Native FALLBACK -> transparently succeeds via staging ring! */
    SDL_memset(((MockBuffer *)buf)->data, 0, sizeof(payload));
    drv->native_forced_result = SDL_GPU_NATIVE_IO_FALLBACK;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        CHECK_INT(out.backend_used, SDL_GPU_IO_BACKEND_STAGING_RING);
        CHECK(SDL_memcmp(((MockBuffer *)buf)->data, payload, sizeof(payload)) == 0);
        CHECK_INT(drv->native_buffer_calls, 2);
    }

    /* 2c. Native ERROR -> reports SDL_GPU_IO_FAILURE cleanly */
    drv->native_forced_result = SDL_GPU_NATIVE_IO_ERROR;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));
    CHECK(SDL_SubmitGPUIOQueue(q));
    {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 5000));
        CHECK_INT(out.result, SDL_GPU_IO_FAILURE);
        CHECK(out.error[0] != '\0');
    }

    SDL_ReleaseGPUBuffer(dev, buf);
    SDL_DestroyGPUIOQueue(q);
    DestroyMockDevice(dev);
    SDL_RemovePath(raw_file);
}

/* ============================================================================
 * Case 11: Shared External SDL_AsyncIOQueue & Multi-Threaded Producers
 * ============================================================================ */

typedef struct ProducerArgs
{
    SDL_GPUIOQueue *queue;
    SDL_GPUBuffer *buf;
    const char *file_path;
    Uint32 count;
} ProducerArgs;

static int SDLCALL ProducerThreadFn(void *userdata)
{
    ProducerArgs *a = (ProducerArgs *)userdata;
    for (Uint32 i = 0; i < a->count; ++i) {
        SDL_GPUBufferLoadInfo bi;
        SDL_zero(bi);
        bi.file_path = a->file_path;
        bi.dst_buffer = a->buf;
        bi.uncompressed_size = 4096;
        if (SDL_LoadFileToGPUBufferAsync(a->queue, &bi)) {
            SDL_SubmitGPUIOQueue(a->queue);
        }
    }
    return 0;
}

static void shared_asyncio_queue_and_multithread_enqueue(void)
{
    char fpath[512];
    MakeTempPath(fpath, sizeof(fpath), "gpuio_mt.bin");
    Uint8 payload[4096];
    FillPattern(payload, sizeof(payload), 0x77771111u, false);
    REQUIRE(WriteFileBytes(fpath, payload, sizeof(payload)));

    SDL_AsyncIOQueue *ext_aio = SDL_CreateAsyncIOQueue();
    REQUIRE(ext_aio != NULL);

    MockGPUDriver *drv = NULL;
    SDL_GPUDevice *dev = CreateMockDevice(&drv);

    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.flags = SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING;
    qcfg.asyncio_queue = ext_aio;
    qcfg.staging_slot_count = 4;
    qcfg.staging_slot_size = 8192;
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = 4096;
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(buf != NULL);

    SDL_Thread *threads[4];
    ProducerArgs args[4];
    for (int t = 0; t < 4; ++t) {
        args[t].queue = q;
        args[t].buf = buf;
        args[t].file_path = fpath;
        args[t].count = 8;
        threads[t] = SDL_CreateThread(ProducerThreadFn, "GPUIOProd", &args[t]);
        REQUIRE(threads[t] != NULL);
    }

    int done = 0;
    while (done < 32) {
        SDL_GPUIOOutcome out;
        if (SDL_WaitGPUIOOutcome(q, &out, 10000)) {
            CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
            done++;
        } else {
            break;
        }
    }
    CHECK_INT(done, 32);

    for (int t = 0; t < 4; ++t) {
        SDL_WaitThread(threads[t], NULL);
    }

    CHECK(SDL_memcmp(((MockBuffer *)buf)->data, payload, sizeof(payload)) == 0);

    SDL_ReleaseGPUBuffer(dev, buf);
    SDL_DestroyGPUIOQueue(q);
    /* External queue must still be alive & safely destroyable by caller */
    SDL_DestroyAsyncIOQueue(ext_aio);
    DestroyMockDevice(dev);
    SDL_RemovePath(fpath);
}

/* ============================================================================
 * Case 12: Real GPU End-to-End VRAM Readback Verification + Microbenchmark
 * ============================================================================ */

static void real_gpu_e2e_and_benchmark(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("SDL_Init(SDL_INIT_VIDEO) unavailable in this environment");
    }

    SDL_GPUDevice *dev = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL,
        false,
        NULL);
    if (!dev) {
        SDL_Quit();
        SKIP("No real GPU driver available in this environment");
    }

    printf("  [GPU_IO E2E] Real SDL_GPUDevice driver: %s\n", SDL_GetGPUDeviceDriver(dev));

    char raw_path[512];
    char lz4_path[512];
    char gd_path[512];
    char tex_path[512];
    MakeTempPath(raw_path, sizeof(raw_path), "gpuio_e2e_raw.bin");
    MakeTempPath(lz4_path, sizeof(lz4_path), "gpuio_e2e.lz4");
    MakeTempPath(gd_path, sizeof(gd_path), "gpuio_e2e.gd");
    MakeTempPath(tex_path, sizeof(tex_path), "gpuio_e2e_tex.bin");

    const Uint32 payload_sz = 196608u; /* 192 KiB */
    const Uint32 tex_w = 64u, tex_h = 64u;
    const Uint32 tex_sz = tex_w * tex_h * 4u;

    Uint8 *raw = (Uint8 *)SDL_malloc(payload_sz);
    Uint8 *lz4 = (Uint8 *)SDL_malloc(payload_sz + 4096u);
    Uint8 *gd = (Uint8 *)SDL_malloc(payload_sz + 4096u);
    Uint8 *tex_src = (Uint8 *)SDL_malloc(tex_sz);
    REQUIRE(raw && lz4 && gd && tex_src);

    FillPattern(raw, payload_sz, 0x0A1B2C3Du, true);
    FillPattern(tex_src, tex_sz, 0x4E5F6071u, false);

    size_t lz4_sz = 0, gd_sz = 0;
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_LZ4, raw, payload_sz, lz4, payload_sz + 4096u, &lz4_sz));
    REQUIRE(SDL_CompressGPUIOData(SDL_GPU_COMPRESSION_GDEFLATE, raw, payload_sz, gd, payload_sz + 4096u, &gd_sz));
    REQUIRE(WriteFileBytes(raw_path, raw, payload_sz));
    REQUIRE(WriteFileBytes(lz4_path, lz4, lz4_sz));
    REQUIRE(WriteFileBytes(gd_path, gd, gd_sz));
    REQUIRE(WriteFileBytes(tex_path, tex_src, tex_sz));

    /* Use 64 KiB staging slots to verify real GPU chunked buffer + compressed + texture upload! */
    SDL_GPUIOQueueCreateInfo qcfg;
    SDL_zero(qcfg);
    qcfg.staging_slot_count = 4;
    qcfg.staging_slot_size = 65536;
    SDL_GPUIOQueue *q = SDL_CreateGPUIOQueue(dev, &qcfg);
    REQUIRE(q != NULL);

    SDL_GPUBufferCreateInfo bci;
    SDL_zero(bci);
    bci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bci.size = payload_sz;
    SDL_GPUBuffer *b_raw = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_lz4 = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUBuffer *b_gd = SDL_CreateGPUBuffer(dev, &bci);
    REQUIRE(b_raw && b_lz4 && b_gd);

    SDL_GPUTextureCreateInfo tci;
    SDL_zero(tci);
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = tex_w;
    tci.height = tex_h;
    tci.layer_count_or_depth = 1;
    tci.num_levels = 1;
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &tci);
    REQUIRE(tex != NULL);

    SDL_GPUBufferLoadInfo bi;
    SDL_zero(bi);
    bi.file_path = raw_path;
    bi.dst_buffer = b_raw;
    bi.uncompressed_size = payload_sz;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.file_path = lz4_path;
    bi.src_size = lz4_sz;
    bi.codec = SDL_GPU_COMPRESSION_LZ4;
    bi.dst_buffer = b_lz4;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    bi.file_path = gd_path;
    bi.src_size = gd_sz;
    bi.codec = SDL_GPU_COMPRESSION_GDEFLATE;
    bi.dst_buffer = b_gd;
    CHECK(SDL_LoadFileToGPUBufferAsync(q, &bi));

    SDL_GPUTextureLoadInfo ti;
    SDL_zero(ti);
    ti.file_path = tex_path;
    ti.dst_region.texture = tex;
    ti.dst_region.w = tex_w;
    ti.dst_region.h = tex_h;
    ti.dst_region.d = 1;
    CHECK(SDL_LoadFileToGPUTextureAsync(q, &ti));

    CHECK(SDL_SubmitGPUIOQueue(q));
    for (int i = 0; i < 4; ++i) {
        SDL_GPUIOOutcome out;
        CHECK(SDL_WaitGPUIOOutcome(q, &out, 15000));
        CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
    }

    /* Read back ALL 3 buffers + 1 texture from REAL VRAM and assert byte-for-byte match! */
    SDL_GPUTransferBufferCreateInfo dl_ci;
    SDL_zero(dl_ci);
    dl_ci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    dl_ci.size = payload_sz;
    SDL_GPUTransferBuffer *dl_raw = SDL_CreateGPUTransferBuffer(dev, &dl_ci);
    SDL_GPUTransferBuffer *dl_lz4 = SDL_CreateGPUTransferBuffer(dev, &dl_ci);
    SDL_GPUTransferBuffer *dl_gd = SDL_CreateGPUTransferBuffer(dev, &dl_ci);
    dl_ci.size = tex_sz;
    SDL_GPUTransferBuffer *dl_tex = SDL_CreateGPUTransferBuffer(dev, &dl_ci);
    REQUIRE(dl_raw && dl_lz4 && dl_gd && dl_tex);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    REQUIRE(cmd != NULL);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    REQUIRE(cp != NULL);

    SDL_GPUBufferRegion sreg;
    SDL_GPUTransferBufferLocation dloc;
    SDL_zero(sreg);
    SDL_zero(dloc);
    sreg.size = payload_sz;

    sreg.buffer = b_raw;
    dloc.transfer_buffer = dl_raw;
    SDL_DownloadFromGPUBuffer(cp, &sreg, &dloc);

    sreg.buffer = b_lz4;
    dloc.transfer_buffer = dl_lz4;
    SDL_DownloadFromGPUBuffer(cp, &sreg, &dloc);

    sreg.buffer = b_gd;
    dloc.transfer_buffer = dl_gd;
    SDL_DownloadFromGPUBuffer(cp, &sreg, &dloc);

    SDL_GPUTextureRegion treg;
    SDL_GPUTextureTransferInfo tdst;
    SDL_zero(treg);
    SDL_zero(tdst);
    treg.texture = tex;
    treg.w = tex_w;
    treg.h = tex_h;
    treg.d = 1;
    tdst.transfer_buffer = dl_tex;
    SDL_DownloadFromGPUTexture(cp, &treg, &tdst);

    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    REQUIRE(fence != NULL);
    CHECK(SDL_WaitForGPUFences(dev, true, &fence, 1));
    SDL_ReleaseGPUFence(dev, fence);

    void *p_raw = SDL_MapGPUTransferBuffer(dev, dl_raw, false);
    void *p_lz4 = SDL_MapGPUTransferBuffer(dev, dl_lz4, false);
    void *p_gd = SDL_MapGPUTransferBuffer(dev, dl_gd, false);
    void *p_tex = SDL_MapGPUTransferBuffer(dev, dl_tex, false);
    REQUIRE(p_raw && p_lz4 && p_gd && p_tex);

    CHECK(SDL_memcmp(p_raw, raw, payload_sz) == 0);
    CHECK(SDL_memcmp(p_lz4, raw, payload_sz) == 0);
    CHECK(SDL_memcmp(p_gd, raw, payload_sz) == 0);
    CHECK(SDL_memcmp(p_tex, tex_src, tex_sz) == 0);

    SDL_UnmapGPUTransferBuffer(dev, dl_raw);
    SDL_UnmapGPUTransferBuffer(dev, dl_lz4);
    SDL_UnmapGPUTransferBuffer(dev, dl_gd);
    SDL_UnmapGPUTransferBuffer(dev, dl_tex);

    SDL_ReleaseGPUTransferBuffer(dev, dl_raw);
    SDL_ReleaseGPUTransferBuffer(dev, dl_lz4);
    SDL_ReleaseGPUTransferBuffer(dev, dl_gd);
    SDL_ReleaseGPUTransferBuffer(dev, dl_tex);
    SDL_ReleaseGPUTexture(dev, tex);
    SDL_ReleaseGPUBuffer(dev, b_raw);
    SDL_ReleaseGPUBuffer(dev, b_lz4);
    SDL_ReleaseGPUBuffer(dev, b_gd);
    SDL_DestroyGPUIOQueue(q);

    /* Microbenchmark: 4 x 4 MiB = 16 MiB streaming vs synchronous SDL_LoadFile + UploadToGPUBuffer */
    {
        char bench_path[512];
        MakeTempPath(bench_path, sizeof(bench_path), "gpuio_bench_4mb.bin");
        const Uint32 bench_sz = 4u * 1024u * 1024u;
        const int bench_iters = 4;

        Uint8 *bench_data = (Uint8 *)SDL_malloc(bench_sz);
        REQUIRE(bench_data != NULL);
        FillPattern(bench_data, bench_sz, 0xBEEF1234u, true);
        REQUIRE(WriteFileBytes(bench_path, bench_data, bench_sz));
        SDL_free(bench_data);

        SDL_GPUBufferCreateInfo bbci;
        SDL_zero(bbci);
        bbci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        bbci.size = bench_sz;
        SDL_GPUBuffer *bench_bufs[4];
        for (int i = 0; i < bench_iters; ++i) {
            bench_bufs[i] = SDL_CreateGPUBuffer(dev, &bbci);
            REQUIRE(bench_bufs[i] != NULL);
        }

        /* 1. Classic synchronous SDL_LoadFile -> MapTransferBuffer -> memcpy -> UploadToGPUBuffer */
        SDL_GPUTransferBufferCreateInfo tbci;
        SDL_zero(tbci);
        tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbci.size = bench_sz;
        SDL_GPUTransferBuffer *sync_tb = SDL_CreateGPUTransferBuffer(dev, &tbci);
        REQUIRE(sync_tb != NULL);

        Uint64 sync_start = SDL_GetTicksNS();
        for (int i = 0; i < bench_iters; ++i) {
            size_t fsz = 0;
            void *fdata = SDL_LoadFile(bench_path, &fsz);
            REQUIRE(fdata != NULL && fsz == bench_sz);
            void *mp = SDL_MapGPUTransferBuffer(dev, sync_tb, true);
            REQUIRE(mp != NULL);
            SDL_memcpy(mp, fdata, bench_sz);
            SDL_UnmapGPUTransferBuffer(dev, sync_tb);
            SDL_free(fdata);

            SDL_GPUCommandBuffer *scmd = SDL_AcquireGPUCommandBuffer(dev);
            SDL_GPUCopyPass *scp = SDL_BeginGPUCopyPass(scmd);
            SDL_GPUTransferBufferLocation sloc = { sync_tb, 0 };
            SDL_GPUBufferRegion dreg = { bench_bufs[i], 0, bench_sz };
            SDL_UploadToGPUBuffer(scp, &sloc, &dreg, false);
            SDL_EndGPUCopyPass(scp);
            SDL_GPUFence *sf = SDL_SubmitGPUCommandBufferAndAcquireFence(scmd);
            SDL_WaitForGPUFences(dev, true, &sf, 1);
            SDL_ReleaseGPUFence(dev, sf);
        }
        Uint64 sync_ns = SDL_GetTicksNS() - sync_start;
        SDL_ReleaseGPUTransferBuffer(dev, sync_tb);

        /* 2. SDL_GPUIOQueue zero-copy streaming */
        SDL_GPUIOQueueCreateInfo bqcfg;
        SDL_zero(bqcfg);
        bqcfg.staging_slot_count = 4;
        bqcfg.staging_slot_size = bench_sz;
        SDL_GPUIOQueue *bq = SDL_CreateGPUIOQueue(dev, &bqcfg);
        REQUIRE(bq != NULL);

        Uint64 async_start = SDL_GetTicksNS();
        for (int i = 0; i < bench_iters; ++i) {
            SDL_GPUBufferLoadInfo bli;
            SDL_zero(bli);
            bli.file_path = bench_path;
            bli.dst_buffer = bench_bufs[i];
            bli.uncompressed_size = bench_sz;
            CHECK(SDL_LoadFileToGPUBufferAsync(bq, &bli));
        }
        CHECK(SDL_SubmitGPUIOQueue(bq));
        Uint64 main_submit_ns = SDL_GetTicksNS() - async_start;

        for (int i = 0; i < bench_iters; ++i) {
            SDL_GPUIOOutcome out;
            CHECK(SDL_WaitGPUIOOutcome(bq, &out, 15000));
            CHECK_INT(out.result, SDL_GPU_IO_COMPLETE);
        }
        Uint64 async_total_ns = SDL_GetTicksNS() - async_start;

        SDL_GPUIOQueueStats bstats;
        CHECK(SDL_GetGPUIOQueueStats(bq, &bstats));
        double mb = (double)((Uint64)bench_sz * (Uint64)bench_iters) / (1024.0 * 1024.0);
        double sync_ms = (double)sync_ns / 1e6;
        double async_ms = (double)async_total_ns / 1e6;
        double submit_ms = (double)main_submit_ns / 1e6;
        printf("  [GPU_IO BENCH] 16 MiB (%d x 4 MiB) on %s (backend=%d, zero_copy=%llu):\n",
               bench_iters, SDL_GetGPUDeviceDriver(dev), (int)bstats.active_backend, (unsigned long long)bstats.zero_copy_direct_reads);
        printf("    Sync SDL_LoadFile+Upload : %.2f ms (%.1f MB/s, main-thread blocked %.2f ms)\n",
               sync_ms, (sync_ms > 0.0) ? (mb * 1000.0 / sync_ms) : 0.0, sync_ms);
        printf("    SDL_GPUIOQueue Zero-Copy : %.2f ms (%.1f MB/s, main-thread submit %.3f ms)\n",
               async_ms, (async_ms > 0.0) ? (mb * 1000.0 / async_ms) : 0.0, submit_ms);

        SDL_DestroyGPUIOQueue(bq);
        for (int i = 0; i < bench_iters; ++i) {
            SDL_ReleaseGPUBuffer(dev, bench_bufs[i]);
        }
        SDL_RemovePath(bench_path);
    }

    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    SDL_RemovePath(raw_path);
    SDL_RemovePath(lz4_path);
    SDL_RemovePath(gd_path);
    SDL_RemovePath(tex_path);
    SDL_free(raw);
    SDL_free(lz4);
    SDL_free(gd);
    SDL_free(tex_src);
}

/* ============================================================================
 * Test Entry Point
 * ============================================================================ */

int main(int argc, char *argv[])
{
    static const RegressionCase cases[] = {
        { "codec_lz4_roundtrip_and_fuzz", codec_lz4_roundtrip_and_fuzz },
        { "codec_gdeflate_roundtrip_and_fuzz", codec_gdeflate_roundtrip_and_fuzz },
        { "validation_bounds_and_overflow", validation_bounds_and_overflow },
        { "zero_copy_file_to_buffer_and_texture", zero_copy_file_to_buffer_and_texture },
        { "chunked_large_buffer_streaming", chunked_large_buffer_streaming },
        { "compressed_lz4_gdeflate_and_custom_codecs", compressed_lz4_gdeflate_and_custom_codecs },
        { "storage_container_streaming", storage_container_streaming },
        { "untrusted_files_and_error_handling", untrusted_files_and_error_handling },
        { "cancellation_and_teardown_safety", cancellation_and_teardown_safety },
        { "native_backend_fastpath_and_fallback", native_backend_fastpath_and_fallback },
        { "shared_asyncio_queue_and_multithread_enqueue", shared_asyncio_queue_and_multithread_enqueue },
        { "real_gpu_e2e_and_benchmark", real_gpu_e2e_and_benchmark },
        { NULL, NULL }
    };

    return RunRegressionCases(argc, argv, cases);
}
