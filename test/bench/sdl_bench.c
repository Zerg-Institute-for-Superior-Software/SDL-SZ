/*
  Simple DirectMedia Layer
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

/* SDL-SZ Permanent Microbenchmark Harness (#293)
 *
 * Measures latency (min/p50/p95/mean ns), throughput (MB/s or Mops/s), and
 * per-iteration heap allocation count across core SDL-SZ hot paths.
 */

#include <SDL3/SDL.h>
#include <stdio.h>

/* ------------------------------------------------------------------------- */
/* Allocation Counting Hook                                                  */
/* ------------------------------------------------------------------------- */

static SDL_malloc_func g_orig_malloc = NULL;
static SDL_calloc_func g_orig_calloc = NULL;
static SDL_realloc_func g_orig_realloc = NULL;
static SDL_free_func g_orig_free = NULL;

static SDL_AtomicInt g_counting_active;
static SDL_AtomicInt g_alloc_calls;

static void *SDLCALL bench_malloc(size_t size)
{
    if (SDL_GetAtomicInt(&g_counting_active)) {
        (void)SDL_AddAtomicInt(&g_alloc_calls, 1);
    }
    return g_orig_malloc(size);
}

static void *SDLCALL bench_calloc(size_t nmemb, size_t size)
{
    if (SDL_GetAtomicInt(&g_counting_active)) {
        (void)SDL_AddAtomicInt(&g_alloc_calls, 1);
    }
    return g_orig_calloc(nmemb, size);
}

static void *SDLCALL bench_realloc(void *mem, size_t size)
{
    if (SDL_GetAtomicInt(&g_counting_active)) {
        (void)SDL_AddAtomicInt(&g_alloc_calls, 1);
    }
    return g_orig_realloc(mem, size);
}

static void SDLCALL bench_free(void *mem)
{
    g_orig_free(mem);
}

/* ------------------------------------------------------------------------- */
/* Benchmark Framework                                                       */
/* ------------------------------------------------------------------------- */

typedef struct BenchContext
{
    void *state;
    Uint64 bytes_per_iter;
    Uint64 ops_per_iter;
    volatile Uint64 sink;
    bool failed;
} BenchContext;

typedef bool (*BenchSetupFn)(BenchContext *ctx);
typedef void (*BenchRunFn)(BenchContext *ctx);
typedef void (*BenchTeardownFn)(BenchContext *ctx);

typedef struct BenchCase
{
    const char *name;
    const char *category;
    BenchSetupFn setup;
    BenchRunFn run;
    BenchTeardownFn teardown;
    int default_iters;
} BenchCase;

typedef struct BenchResult
{
    const char *name;
    const char *category;
    int iterations;
    double min_ns;
    double p50_ns;
    double p95_ns;
    double mean_ns;
    double throughput_mbs;
    double ops_per_sec;
    int total_allocs;
} BenchResult;

static int SDLCALL cmp_u64(const void *a, const void *b)
{
    const Uint64 va = *(const Uint64 *)a;
    const Uint64 vb = *(const Uint64 *)b;
    return (va < vb) ? -1 : ((va > vb) ? 1 : 0);
}

static int SDLCALL cmp_i32(const void *a, const void *b)
{
    const Sint32 va = *(const Sint32 *)a;
    const Sint32 vb = *(const Sint32 *)b;
    return (va < vb) ? -1 : ((va > vb) ? 1 : 0);
}

static void print_json_string(FILE *fp, const char *s)
{
    fputc('"', fp);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
            if (*p == '"' || *p == '\\') {
                fputc('\\', fp);
                fputc((int)*p, fp);
            } else if (*p == '\n') {
                fputs("\\n", fp);
            } else if (*p == '\r') {
                fputs("\\r", fp);
            } else if (*p == '\t') {
                fputs("\\t", fp);
            } else if (*p >= 0x20) {
                fputc((int)*p, fp);
            }
        }
    }
    fputc('"', fp);
}

/* ------------------------------------------------------------------------- */
/* 1. Memory / Stdlib Kernels                                                */
/* ------------------------------------------------------------------------- */

typedef struct MemBenchState
{
    Uint8 *src;
    Uint8 *dst;
    size_t size;
} MemBenchState;

static bool setup_mem_sized(BenchContext *ctx, size_t size)
{
    MemBenchState *st = (MemBenchState *)SDL_calloc(1, sizeof(MemBenchState));
    if (!st) {
        return false;
    }
    st->size = size;
    st->src = (Uint8 *)SDL_aligned_alloc(64u, st->size);
    st->dst = (Uint8 *)SDL_aligned_alloc(64u, st->size);
    if (!st->src || !st->dst) {
        SDL_aligned_free(st->src);
        SDL_aligned_free(st->dst);
        SDL_free(st);
        return false;
    }
    SDL_memset(st->src, 0x5A, st->size);
    SDL_memset(st->dst, 0xA5, st->size);
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->size;
    ctx->ops_per_iter = 1;
    return true;
}

static bool setup_mem_64k(BenchContext *ctx)
{
    return setup_mem_sized(ctx, 65536u);
}

static bool setup_mem_1m(BenchContext *ctx)
{
    return setup_mem_sized(ctx, 1024u * 1024u);
}

static bool setup_mem_4m(BenchContext *ctx)
{
    return setup_mem_sized(ctx, 4u * 1024u * 1024u);
}

static void teardown_mem(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    if (st) {
        SDL_aligned_free(st->src);
        SDL_aligned_free(st->dst);
        SDL_free(st);
        ctx->state = NULL;
    }
}

static void run_memset_64k(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    SDL_memset(st->dst, 0x33, st->size);
    ctx->sink ^= st->dst[st->size - 1u];
}

static void run_memset4_64k(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    SDL_memset4(st->dst, 0xDEADBEEFu, st->size / 4u);
    ctx->sink ^= st->dst[st->size - 1u];
}

static void run_memcpy_64k(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    SDL_memcpy(st->dst, st->src, st->size);
    ctx->sink ^= st->dst[st->size - 1u];
}

static void run_crc32_64k(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    const Uint32 crc = SDL_crc32(0u, st->src, st->size);
    ctx->sink ^= (Uint64)crc;
}

static void run_crc16_64k(BenchContext *ctx)
{
    MemBenchState *st = (MemBenchState *)ctx->state;
    const Uint16 crc = SDL_crc16(0u, st->src, st->size);
    ctx->sink ^= (Uint64)crc;
}

typedef struct QSortBenchState
{
    Sint32 *src;
    Sint32 *work;
    size_t count;
} QSortBenchState;

static bool setup_qsort_4096(BenchContext *ctx)
{
    QSortBenchState *st = (QSortBenchState *)SDL_calloc(1, sizeof(QSortBenchState));
    if (!st) {
        return false;
    }
    st->count = 4096u;
    st->src = (Sint32 *)SDL_malloc(st->count * sizeof(Sint32));
    st->work = (Sint32 *)SDL_malloc(st->count * sizeof(Sint32));
    if (!st->src || !st->work) {
        SDL_free(st->src);
        SDL_free(st->work);
        SDL_free(st);
        return false;
    }
    Uint32 rng = 0x13579BDFu;
    for (size_t i = 0; i < st->count; ++i) {
        rng = rng * 1664525u + 1013904223u;
        st->src[i] = (Sint32)rng;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)(st->count * sizeof(Sint32));
    ctx->ops_per_iter = (Uint64)st->count;
    return true;
}

static void run_qsort_4096(BenchContext *ctx)
{
    QSortBenchState *st = (QSortBenchState *)ctx->state;
    SDL_memcpy(st->work, st->src, st->count * sizeof(Sint32));
    SDL_qsort(st->work, st->count, sizeof(Sint32), cmp_i32);
    ctx->sink ^= (Uint64)(Uint32)st->work[0] ^ (Uint64)(Uint32)st->work[st->count - 1u];
}

static void teardown_qsort(BenchContext *ctx)
{
    QSortBenchState *st = (QSortBenchState *)ctx->state;
    if (st) {
        SDL_free(st->src);
        SDL_free(st->work);
        SDL_free(st);
        ctx->state = NULL;
    }
}

static bool setup_snprintf_256(BenchContext *ctx)
{
    ctx->state = NULL;
    ctx->bytes_per_iter = 0;
    ctx->ops_per_iter = 256u;
    return true;
}

static void run_snprintf_256(BenchContext *ctx)
{
    char buf[128];
    Uint64 acc = 0;
    for (int i = 0; i < 256; ++i) {
        const int n = SDL_snprintf(buf, sizeof(buf),
                                   "frame=%d dt=%.3fms tag=%s id=0x%08x",
                                   i * 37, (double)i * 0.0625, "sdl_sz", (unsigned)(i * 2654435761u));
        acc += (Uint64)(n > 0 ? n : 0) + (Uint64)(unsigned char)buf[0];
    }
    ctx->sink ^= acc;
}

static void teardown_noop(BenchContext *ctx)
{
    (void)ctx;
}

/* Model a producer that can only return a short packet per read. */
static Sint64 SDLCALL packet_size(void *userdata)
{
    (void)userdata;
    return -1;
}

static size_t SDLCALL packet_read(void *userdata, void *ptr, size_t size, SDL_IOStatus *status)
{
    size_t *remaining = (size_t *)userdata;
    const size_t count = SDL_min(SDL_min(size, 128u), *remaining);
    if (count) {
        SDL_memset(ptr, 0x5a, count);
        *remaining -= count;
    } else {
        *status = SDL_IO_STATUS_EOF;
    }
    return count;
}

static bool setup_load_packets(BenchContext *ctx)
{
    ctx->bytes_per_iter = 256u * 1024u;
    ctx->ops_per_iter = 1;
    return true;
}

static void run_load_packets(BenchContext *ctx)
{
    SDL_IOStreamInterface iface;
    size_t remaining = (size_t)ctx->bytes_per_iter, size = 0;
    SDL_INIT_INTERFACE(&iface);
    iface.size = packet_size;
    iface.read = packet_read;
    SDL_IOStream *stream = SDL_OpenIO(&iface, &remaining);
    Uint8 *data = stream ? (Uint8 *)SDL_LoadFile_IO(stream, &size, true) : NULL;
    if (data && size == ctx->bytes_per_iter) {
        ctx->sink ^= data[size - 1];
    } else {
        ctx->failed = true;
    }
    SDL_free(data);
}

/* ------------------------------------------------------------------------- */
/* 2. Surface Blits, Scaling & YUV->RGB                                      */
/* ------------------------------------------------------------------------- */

typedef struct SurfaceBenchState
{
    SDL_Surface *src;
    SDL_Surface *dst;
    Uint8 *yuv_buf;
    Uint8 *yuv_dst;
    int w;
    int h;
} SurfaceBenchState;

static bool setup_surface_pair(BenchContext *ctx, SDL_PixelFormat sfmt, SDL_PixelFormat dfmt, SDL_BlendMode blend, int sw, int sh, int dw, int dh)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = dw;
    st->h = dh;
    st->src = SDL_CreateSurface(sw, sh, sfmt);
    st->dst = SDL_CreateSurface(dw, dh, dfmt);
    if (!st->src || !st->dst) {
        SDL_DestroySurface(st->src);
        SDL_DestroySurface(st->dst);
        SDL_free(st);
        return false;
    }
    SDL_memset(st->src->pixels, 0x77, (size_t)st->src->pitch * (size_t)sh);
    SDL_memset(st->dst->pixels, 0x22, (size_t)st->dst->pitch * (size_t)dh);
    (void)SDL_SetSurfaceBlendMode(st->src, blend);
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)dw * (Uint64)dh * 4u;
    ctx->ops_per_iter = (Uint64)dw * (Uint64)dh;
    return true;
}

static void teardown_surface(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    if (st) {
        SDL_DestroySurface(st->src);
        SDL_DestroySurface(st->dst);
        SDL_free(st->yuv_buf);
        SDL_free(st->yuv_dst);
        SDL_free(st);
        ctx->state = NULL;
    }
}

static bool setup_fill_rgb565_256(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 256;
    st->h = 256;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_RGB565);
    if (!st->dst) {
        SDL_free(st);
        return false;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 2u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static void run_surface_fill_rgb565(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_FillSurfaceRect(st->dst, NULL, 0xBEEFu);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_fill_rgb24_256(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 256;
    st->h = 256;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_RGB24);
    if (!st->dst) {
        SDL_free(st);
        return false;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 3u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static void run_surface_fill_rgb24(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_FillSurfaceRect(st->dst, NULL, 0x00123456u);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_blit_copy(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 256, 256, 256, 256);
}

static bool setup_blit_swizzle(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_BGRA8888, SDL_BLENDMODE_NONE, 256, 256, 256, 256);
}

static bool setup_blit_alpha(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_BLEND, 256, 256, 256, 256);
}

static bool setup_scale_nearest(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 128, 128, 256, 256);
}

static bool setup_blit_copy_1080p(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 1920, 1080, 1920, 1080);
}

static bool setup_scale_linear_512(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 256, 256, 512, 512);
}

static void run_surface_blit(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_BlitSurface(st->src, NULL, st->dst, NULL);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static void run_surface_scale(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_BlitSurfaceScaled(st->src, NULL, st->dst, NULL, SDL_SCALEMODE_NEAREST);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static void run_surface_scale_linear(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_BlitSurfaceScaled(st->src, NULL, st->dst, NULL, SDL_SCALEMODE_LINEAR);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_yuv_sized(BenchContext *ctx, int w, int h)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = w;
    st->h = h;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_ARGB8888);
    const size_t yuv_bytes = (size_t)st->w * (size_t)st->h * 3u / 2u;
    st->yuv_buf = (Uint8 *)SDL_malloc(yuv_bytes);
    if (!st->dst || !st->yuv_buf) {
        SDL_DestroySurface(st->dst);
        SDL_free(st->yuv_buf);
        SDL_free(st);
        return false;
    }
    SDL_memset(st->yuv_buf, 0x80, yuv_bytes);
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 4u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static bool setup_yuv_to_rgb(BenchContext *ctx)
{
    return setup_yuv_sized(ctx, 256, 256);
}

static bool setup_nv12_to_rgb_720p(BenchContext *ctx)
{
    return setup_yuv_sized(ctx, 1280, 720);
}

static void run_yuv_to_rgb(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ConvertPixels(st->w, st->h, SDL_PIXELFORMAT_IYUV, st->yuv_buf, st->w,
                            SDL_PIXELFORMAT_ARGB8888, st->dst->pixels, st->dst->pitch);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static void run_nv12_to_rgb(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ConvertPixels(st->w, st->h, SDL_PIXELFORMAT_NV12, st->yuv_buf, st->w,
                            SDL_PIXELFORMAT_ARGB8888, st->dst->pixels, st->dst->pitch);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_rgb_to_yuv_720p(BenchContext *ctx)
{
    return setup_yuv_sized(ctx, 1280, 720);
}

static void run_rgb_to_yuv_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ConvertPixels(st->w, st->h, SDL_PIXELFORMAT_ARGB8888, st->dst->pixels, st->dst->pitch,
                            SDL_PIXELFORMAT_NV12, st->yuv_buf, st->w);
    ctx->sink ^= st->yuv_buf[0];
}

static bool setup_yuy2_to_rgb_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 1280;
    st->h = 720;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_ARGB8888);
    const size_t yuy2_bytes = (size_t)st->w * (size_t)st->h * 2u;
    st->yuv_buf = (Uint8 *)SDL_malloc(yuy2_bytes);
    if (!st->dst || !st->yuv_buf) {
        SDL_DestroySurface(st->dst);
        SDL_free(st->yuv_buf);
        SDL_free(st);
        return false;
    }
    SDL_memset(st->yuv_buf, 0x80, yuy2_bytes);
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 4u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static void run_yuy2_to_rgb_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ConvertPixels(st->w, st->h, SDL_PIXELFORMAT_YUY2, st->yuv_buf, st->w * 2,
                            SDL_PIXELFORMAT_ARGB8888, st->dst->pixels, st->dst->pitch);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_nv12_to_iyuv_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 1280;
    st->h = 720;
    const size_t yuv_bytes = (size_t)st->w * (size_t)st->h * 3u / 2u;
    st->yuv_buf = (Uint8 *)SDL_malloc(yuv_bytes);
    st->yuv_dst = (Uint8 *)SDL_malloc(yuv_bytes);
    if (!st->yuv_buf || !st->yuv_dst) {
        SDL_free(st->yuv_buf);
        SDL_free(st->yuv_dst);
        SDL_free(st);
        return false;
    }
    SDL_memset(st->yuv_buf, 0x80, yuv_bytes);
    SDL_memset(st->yuv_dst, 0x00, yuv_bytes);
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)yuv_bytes;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static void run_nv12_to_iyuv_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ConvertPixels(st->w, st->h, SDL_PIXELFORMAT_NV12, st->yuv_buf, st->w,
                            SDL_PIXELFORMAT_IYUV, st->yuv_dst, st->w);
    ctx->sink ^= st->yuv_dst[0];
}

static bool setup_surface_512_pair(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 512, 512, 512, 512);
}

static void run_surface_premultiply_512(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_PremultiplyAlpha(st->w, st->h, SDL_PIXELFORMAT_ARGB8888, st->src->pixels, st->src->pitch,
                               SDL_PIXELFORMAT_ARGB8888, st->dst->pixels, st->dst->pitch, true);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static void run_surface_flip_h_512(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_FlipSurface(st->dst, SDL_FLIP_HORIZONTAL);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_rotate_rgba64_256(BenchContext *ctx)
{
    if (!setup_surface_pair(ctx, SDL_PIXELFORMAT_RGBA64, SDL_PIXELFORMAT_RGBA64, SDL_BLENDMODE_NONE, 256, 256, 256, 256)) {
        return false;
    }
    ctx->bytes_per_iter = ctx->ops_per_iter * 8u;
    return true;
}

static void run_surface_rotate_90(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    SDL_Surface *rot = SDL_RotateSurface(st->src, 90.0f);
    if (rot) {
        ctx->sink ^= ((const Uint8 *)rot->pixels)[0];
        SDL_DestroySurface(rot);
    } else {
        ctx->failed = true;
    }
}

static bool setup_clear_yuv_720p(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 1280;
    st->h = 720;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_NV12);
    if (!st->dst) {
        SDL_free(st);
        return false;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 3u / 2u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static bool setup_clear_rgba128f_256(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)SDL_calloc(1, sizeof(SurfaceBenchState));
    if (!st) {
        return false;
    }
    st->w = 256;
    st->h = 256;
    st->dst = SDL_CreateSurface(st->w, st->h, SDL_PIXELFORMAT_RGBA128_FLOAT);
    if (!st->dst) {
        SDL_free(st);
        return false;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->w * (Uint64)st->h * 16u;
    ctx->ops_per_iter = (Uint64)st->w * (Uint64)st->h;
    return true;
}

static void run_surface_clear(BenchContext *ctx)
{
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    (void)SDL_ClearSurface(st->dst, 0.25f, 0.5f, 0.75f, 1.0f);
    ctx->sink ^= ((const Uint8 *)st->dst->pixels)[0];
}

static bool setup_blit_colorkey_256(BenchContext *ctx)
{
    if (!setup_surface_pair(ctx, SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 256, 256, 256, 256)) {
        return false;
    }
    SurfaceBenchState *st = (SurfaceBenchState *)ctx->state;
    Uint32 *px = (Uint32 *)st->src->pixels;
    const Uint32 key = 0x00123456u;
    for (int i = 0; i < 256 * 256; i += 4) {
        px[i] = key;
    }
    (void)SDL_SetSurfaceColorKey(st->src, true, key);
    return true;
}

static bool setup_blit_premul_256(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_BLEND_PREMULTIPLIED, 256, 256, 256, 256);
}

static bool setup_scale_linear_wide(BenchContext *ctx)
{
    return setup_surface_pair(ctx, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_NONE, 2560, 128, 3072, 128);
}

/* ------------------------------------------------------------------------- */
/* 3. Hash Table / Properties Lookup                                         */
/* ------------------------------------------------------------------------- */

#define PROP_BENCH_KEYS 256

typedef struct PropBenchState
{
    SDL_PropertiesID props;
    char keys[PROP_BENCH_KEYS][24];
} PropBenchState;

static bool setup_properties_lookup(BenchContext *ctx)
{
    PropBenchState *st = (PropBenchState *)SDL_calloc(1, sizeof(PropBenchState));
    if (!st) {
        return false;
    }
    st->props = SDL_CreateProperties();
    if (!st->props) {
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < PROP_BENCH_KEYS; ++i) {
        SDL_snprintf(st->keys[i], sizeof(st->keys[i]), "sdl.sz.bench.k%03d", i);
        (void)SDL_SetNumberProperty(st->props, st->keys[i], (Sint64)(i * 17 + 3));
    }
    ctx->state = st;
    ctx->bytes_per_iter = 0;
    ctx->ops_per_iter = PROP_BENCH_KEYS * 4u;
    return true;
}

static void run_properties_lookup(BenchContext *ctx)
{
    PropBenchState *st = (PropBenchState *)ctx->state;
    Sint64 acc = 0;
    for (int r = 0; r < 4; ++r) {
        for (int i = 0; i < PROP_BENCH_KEYS; ++i) {
            acc += SDL_GetNumberProperty(st->props, st->keys[i], 0);
        }
    }
    ctx->sink ^= (Uint64)acc;
}

static void teardown_properties_lookup(BenchContext *ctx)
{
    PropBenchState *st = (PropBenchState *)ctx->state;
    if (st) {
        SDL_DestroyProperties(st->props);
        SDL_free(st);
        ctx->state = NULL;
    }
}

/* ------------------------------------------------------------------------- */
/* 4. Event Queue Push/Poll Throughput                                       */
/* ------------------------------------------------------------------------- */

static bool setup_events(BenchContext *ctx)
{
    if (!SDL_InitSubSystem(SDL_INIT_EVENTS)) {
        return false;
    }
    /* Prime internal event pool */
    for (int i = 0; i < 64; ++i) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_USER;
        ev.user.code = i;
        (void)SDL_PushEvent(&ev);
    }
    SDL_Event drain;
    while (SDL_PollEvent(&drain)) {
    }
    ctx->bytes_per_iter = 0;
    ctx->ops_per_iter = 512;
    return true;
}

static void run_events(BenchContext *ctx)
{
    Uint64 sum = 0;
    for (int batch = 0; batch < 16; ++batch) {
        for (int i = 0; i < 32; ++i) {
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = SDL_EVENT_USER;
            ev.user.code = i;
            (void)SDL_PushEvent(&ev);
        }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            sum += (Uint64)ev.user.code;
        }
    }
    ctx->sink ^= sum;
}

static void teardown_events(BenchContext *ctx)
{
    (void)ctx;
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

/* ------------------------------------------------------------------------- */
/* 5. Audio Mixing, Conversion & Resampling                                  */
/* ------------------------------------------------------------------------- */

typedef struct AudioBenchState
{
    float *src_f32;
    float *dst_f32;
    Sint16 *src_s16;
    Sint16 *dst_s16;
    SDL_AudioStream *stream;
    int samples;
} AudioBenchState;

static bool setup_audio_mix(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)SDL_calloc(1, sizeof(AudioBenchState));
    if (!st) {
        return false;
    }
    st->samples = 4096;
    st->src_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(float));
    st->dst_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(float));
    if (!st->src_f32 || !st->dst_f32) {
        SDL_aligned_free(st->src_f32);
        SDL_aligned_free(st->dst_f32);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < st->samples; ++i) {
        st->src_f32[i] = 0.25f;
        st->dst_f32[i] = 0.125f;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->samples * sizeof(float);
    ctx->ops_per_iter = (Uint64)st->samples;
    return true;
}

static void run_audio_mix(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    (void)SDL_MixAudio((Uint8 *)st->dst_f32, (const Uint8 *)st->src_f32,
                       SDL_AUDIO_F32, (Uint32)((size_t)st->samples * sizeof(float)), 0.5f);
    ctx->sink ^= (Uint64)(st->dst_f32[0] * 1000.0f);
}

static bool setup_audio_resample(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)SDL_calloc(1, sizeof(AudioBenchState));
    if (!st) {
        return false;
    }
    st->samples = 2048; /* 1024 stereo frames */
    st->src_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(float));
    st->dst_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * 2u * sizeof(float));
    SDL_AudioSpec src_spec = { SDL_AUDIO_F32, 2, 44100 };
    SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, 2, 48000 };
    st->stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    if (!st->src_f32 || !st->dst_f32 || !st->stream) {
        SDL_DestroyAudioStream(st->stream);
        SDL_aligned_free(st->src_f32);
        SDL_aligned_free(st->dst_f32);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < st->samples; ++i) {
        st->src_f32[i] = SDL_sinf((float)i * 0.05f) * 0.5f;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->samples * sizeof(float);
    ctx->ops_per_iter = (Uint64)st->samples / 2u;
    return true;
}

static void run_audio_resample(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    const int in_bytes = (int)((size_t)st->samples * sizeof(float));
    (void)SDL_PutAudioStreamData(st->stream, st->src_f32, in_bytes);
    const int got = SDL_GetAudioStreamData(st->stream, st->dst_f32, in_bytes * 2);
    ctx->sink ^= (Uint64)got;
}

static bool setup_audio_convert_s16_to_f32(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)SDL_calloc(1, sizeof(AudioBenchState));
    if (!st) {
        return false;
    }
    st->samples = 4096; /* 2048 stereo frames */
    st->src_s16 = (Sint16 *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(Sint16));
    st->dst_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(float));
    SDL_AudioSpec src_spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, 2, 48000 };
    st->stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    if (!st->src_s16 || !st->dst_f32 || !st->stream) {
        SDL_DestroyAudioStream(st->stream);
        SDL_aligned_free(st->src_s16);
        SDL_aligned_free(st->dst_f32);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < st->samples; ++i) {
        st->src_s16[i] = (Sint16)((i * 137) - 16384);
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->samples * sizeof(float);
    ctx->ops_per_iter = (Uint64)st->samples;
    return true;
}

static void run_audio_convert_s16_to_f32(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    const int in_bytes = (int)((size_t)st->samples * sizeof(Sint16));
    const int out_bytes = (int)((size_t)st->samples * sizeof(float));
    (void)SDL_PutAudioStreamData(st->stream, st->src_s16, in_bytes);
    const int got = SDL_GetAudioStreamData(st->stream, st->dst_f32, out_bytes);
    ctx->sink ^= (Uint64)got;
}

static bool setup_audio_mix_s16(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)SDL_calloc(1, sizeof(AudioBenchState));
    if (!st) {
        return false;
    }
    st->samples = 4096;
    st->src_s16 = (Sint16 *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(Sint16));
    st->dst_s16 = (Sint16 *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(Sint16));
    if (!st->src_s16 || !st->dst_s16) {
        SDL_aligned_free(st->src_s16);
        SDL_aligned_free(st->dst_s16);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < st->samples; ++i) {
        st->src_s16[i] = (Sint16)((i * 173) - 16384);
        st->dst_s16[i] = (Sint16)((i * 97) - 8192);
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->samples * sizeof(Sint16);
    ctx->ops_per_iter = (Uint64)st->samples;
    return true;
}

static void run_audio_mix_s16(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    (void)SDL_MixAudio((Uint8 *)st->dst_s16, (const Uint8 *)st->src_s16,
                       SDL_AUDIO_S16, (Uint32)((size_t)st->samples * sizeof(Sint16)), 0.5f);
    ctx->sink ^= (Uint64)(Uint16)st->dst_s16[0];
}

static bool setup_audio_convert_f32_to_s16(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)SDL_calloc(1, sizeof(AudioBenchState));
    if (!st) {
        return false;
    }
    st->samples = 4096; /* 2048 stereo frames */
    st->src_f32 = (float *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(float));
    st->dst_s16 = (Sint16 *)SDL_aligned_alloc(64u, (size_t)st->samples * sizeof(Sint16));
    SDL_AudioSpec src_spec = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 2, 48000 };
    st->stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    if (!st->src_f32 || !st->dst_s16 || !st->stream) {
        SDL_DestroyAudioStream(st->stream);
        SDL_aligned_free(st->src_f32);
        SDL_aligned_free(st->dst_s16);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < st->samples; ++i) {
        st->src_f32[i] = SDL_sinf((float)i * 0.03f) * 0.85f;
    }
    ctx->state = st;
    ctx->bytes_per_iter = (Uint64)st->samples * sizeof(float);
    ctx->ops_per_iter = (Uint64)st->samples;
    return true;
}

static void run_audio_convert_f32_to_s16(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    const int in_bytes = (int)((size_t)st->samples * sizeof(float));
    const int out_bytes = (int)((size_t)st->samples * sizeof(Sint16));
    (void)SDL_PutAudioStreamData(st->stream, st->src_f32, in_bytes);
    const int got = SDL_GetAudioStreamData(st->stream, st->dst_s16, out_bytes);
    ctx->sink ^= (Uint64)got;
}

static void teardown_audio(BenchContext *ctx)
{
    AudioBenchState *st = (AudioBenchState *)ctx->state;
    if (st) {
        SDL_DestroyAudioStream(st->stream);
        SDL_aligned_free(st->src_f32);
        SDL_aligned_free(st->dst_f32);
        SDL_aligned_free(st->src_s16);
        SDL_aligned_free(st->dst_s16);
        SDL_free(st);
        ctx->state = NULL;
    }
}

/* ------------------------------------------------------------------------- */
/* 6. Software Renderer Draw Batch                                           */
/* ------------------------------------------------------------------------- */

typedef struct RenderBenchState
{
    SDL_Surface *target;
    SDL_Renderer *renderer;
    SDL_FRect rects[64];
    SDL_Vertex verts[64 * 3];
} RenderBenchState;

static bool setup_render_batch(BenchContext *ctx)
{
    RenderBenchState *st = (RenderBenchState *)SDL_calloc(1, sizeof(RenderBenchState));
    if (!st) {
        return false;
    }
    st->target = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_ARGB8888);
    if (!st->target) {
        SDL_free(st);
        return false;
    }
    st->renderer = SDL_CreateSoftwareRenderer(st->target);
    if (!st->renderer) {
        SDL_DestroySurface(st->target);
        SDL_free(st);
        return false;
    }
    for (int i = 0; i < 64; ++i) {
        const float bx = (float)((i * 19) % 210);
        const float by = (float)((i * 31) % 210);
        st->rects[i].x = bx;
        st->rects[i].y = by;
        st->rects[i].w = 24.0f;
        st->rects[i].h = 24.0f;

        SDL_FColor c = { 0.85f, 0.31f, 0.16f, 1.0f };
        st->verts[i * 3 + 0].position.x = bx;
        st->verts[i * 3 + 0].position.y = by;
        st->verts[i * 3 + 0].color = c;
        st->verts[i * 3 + 1].position.x = bx + 36.0f;
        st->verts[i * 3 + 1].position.y = by + 10.0f;
        st->verts[i * 3 + 1].color = c;
        st->verts[i * 3 + 2].position.x = bx + 12.0f;
        st->verts[i * 3 + 2].position.y = by + 36.0f;
        st->verts[i * 3 + 2].color = c;
    }
    ctx->state = st;
    ctx->bytes_per_iter = 256u * 256u * 4u;
    ctx->ops_per_iter = 64u;
    return true;
}

static void run_render_batch(BenchContext *ctx)
{
    RenderBenchState *st = (RenderBenchState *)ctx->state;
    (void)SDL_SetRenderDrawColor(st->renderer, 16, 24, 32, 255);
    (void)SDL_RenderClear(st->renderer);
    (void)SDL_SetRenderDrawColor(st->renderer, 220, 80, 40, 255);
    (void)SDL_RenderFillRects(st->renderer, st->rects, 64);
    (void)SDL_RenderPresent(st->renderer);
    ctx->sink ^= ((const Uint8 *)st->target->pixels)[0];
}

static void run_render_triangles(BenchContext *ctx)
{
    RenderBenchState *st = (RenderBenchState *)ctx->state;
    (void)SDL_SetRenderDrawColor(st->renderer, 16, 24, 32, 255);
    (void)SDL_RenderClear(st->renderer);
    (void)SDL_RenderGeometry(st->renderer, NULL, st->verts, 64 * 3, NULL, 0);
    (void)SDL_RenderPresent(st->renderer);
    ctx->sink ^= ((const Uint8 *)st->target->pixels)[0];
}

static void teardown_render_batch(BenchContext *ctx)
{
    RenderBenchState *st = (RenderBenchState *)ctx->state;
    if (st) {
        SDL_DestroyRenderer(st->renderer);
        SDL_DestroySurface(st->target);
        SDL_free(st);
        ctx->state = NULL;
    }
}

/* ------------------------------------------------------------------------- */
/* Benchmark Registry & Runner                                               */
/* ------------------------------------------------------------------------- */

static const BenchCase g_cases[] = {
    { "memset_64k", "memory", setup_mem_64k, run_memset_64k, teardown_mem, 200 },
    { "memset4_64k", "memory", setup_mem_64k, run_memset4_64k, teardown_mem, 200 },
    { "memcpy_64k", "memory", setup_mem_64k, run_memcpy_64k, teardown_mem, 200 },
    { "memset4_1m", "memory", setup_mem_1m, run_memset4_64k, teardown_mem, 100 },
    { "memcpy_1m", "memory", setup_mem_1m, run_memcpy_64k, teardown_mem, 100 },
    { "memset4_4m", "memory", setup_mem_4m, run_memset4_64k, teardown_mem, 60 },
    { "memcpy_4m", "memory", setup_mem_4m, run_memcpy_64k, teardown_mem, 60 },
    { "crc32_64k", "stdlib", setup_mem_64k, run_crc32_64k, teardown_mem, 200 },
    { "crc16_64k", "stdlib", setup_mem_64k, run_crc16_64k, teardown_mem, 200 },
    { "surface_fill_rgb565_256", "surface", setup_fill_rgb565_256, run_surface_fill_rgb565, teardown_surface, 200 },
    { "surface_fill_rgb24_256", "surface", setup_fill_rgb24_256, run_surface_fill_rgb24, teardown_surface, 200 },
    { "surface_blit_copy_256", "surface", setup_blit_copy, run_surface_blit, teardown_surface, 100 },
    { "surface_blit_copy_1080p", "surface", setup_blit_copy_1080p, run_surface_blit, teardown_surface, 40 },
    { "surface_blit_swizzle_256", "surface", setup_blit_swizzle, run_surface_blit, teardown_surface, 100 },
    { "surface_blit_alpha_256", "surface", setup_blit_alpha, run_surface_blit, teardown_surface, 100 },
    { "surface_blit_premul_256", "surface", setup_blit_premul_256, run_surface_blit, teardown_surface, 100 },
    { "surface_blit_colorkey_256", "surface", setup_blit_colorkey_256, run_surface_blit, teardown_surface, 100 },
    { "surface_premultiply_512", "surface", setup_surface_512_pair, run_surface_premultiply_512, teardown_surface, 80 },
    { "surface_flip_h_512", "surface", setup_surface_512_pair, run_surface_flip_h_512, teardown_surface, 100 },
    { "surface_rotate_90_512", "surface", setup_surface_512_pair, run_surface_rotate_90, teardown_surface, 60 },
    { "surface_rotate_rgba64_256", "surface", setup_rotate_rgba64_256, run_surface_rotate_90, teardown_surface, 40 },
    { "io_load_packets_256k", "io", setup_load_packets, run_load_packets, teardown_noop, 60 },
    { "surface_clear_yuv_720p", "surface", setup_clear_yuv_720p, run_surface_clear, teardown_surface, 80 },
    { "surface_clear_rgba128f_256", "surface", setup_clear_rgba128f_256, run_surface_clear, teardown_surface, 100 },
    { "surface_scale_nearest_256", "surface", setup_scale_nearest, run_surface_scale, teardown_surface, 100 },
    { "surface_scale_linear_512", "surface", setup_scale_linear_512, run_surface_scale_linear, teardown_surface, 60 },
    { "surface_scale_linear_wide", "surface", setup_scale_linear_wide, run_surface_scale_linear, teardown_surface, 40 },
    { "surface_yuv_to_rgb_256", "surface", setup_yuv_to_rgb, run_yuv_to_rgb, teardown_surface, 100 },
    { "surface_nv12_to_rgb_720p", "surface", setup_nv12_to_rgb_720p, run_nv12_to_rgb, teardown_surface, 50 },
    { "surface_yuy2_to_rgb_720p", "surface", setup_yuy2_to_rgb_720p, run_yuy2_to_rgb_720p, teardown_surface, 50 },
    { "surface_rgb_to_yuv_720p", "surface", setup_rgb_to_yuv_720p, run_rgb_to_yuv_720p, teardown_surface, 50 },
    { "surface_nv12_to_iyuv_720p", "surface", setup_nv12_to_iyuv_720p, run_nv12_to_iyuv_720p, teardown_surface, 60 },
    { "render_software_batch_64", "render", setup_render_batch, run_render_batch, teardown_render_batch, 80 },
    { "render_software_triangles_64", "render", setup_render_batch, run_render_triangles, teardown_render_batch, 80 },
    { "audio_mix_f32_4096", "audio", setup_audio_mix, run_audio_mix, teardown_audio, 200 },
    { "audio_mix_s16_4096", "audio", setup_audio_mix_s16, run_audio_mix_s16, teardown_audio, 200 },
    { "audio_convert_s16_f32_4096", "audio", setup_audio_convert_s16_to_f32, run_audio_convert_s16_to_f32, teardown_audio, 150 },
    { "audio_convert_f32_s16_4096", "audio", setup_audio_convert_f32_to_s16, run_audio_convert_f32_to_s16, teardown_audio, 150 },
    { "audio_resample_44k_to_48k", "audio", setup_audio_resample, run_audio_resample, teardown_audio, 100 },
    { "events_push_poll_512", "events", setup_events, run_events, teardown_events, 100 },
    { "properties_hash_lookup_1024", "hashtable", setup_properties_lookup, run_properties_lookup, teardown_properties_lookup, 100 },
    { "qsort_4096_i32", "stdlib", setup_qsort_4096, run_qsort_4096, teardown_qsort, 60 },
    { "snprintf_format_256", "stdlib", setup_snprintf_256, run_snprintf_256, teardown_noop, 100 }
};

static bool execute_bench(const BenchCase *bc, int iters_override, int warmup, bool quick, BenchResult *out)
{
    BenchContext ctx;
    SDL_zero(ctx);
    SDL_zerop(out);

    if (!bc->setup(&ctx)) {
        fprintf(stderr, "sdl_bench: setup failed for '%s': %s\n", bc->name, SDL_GetError());
        return false;
    }

    int iters = (iters_override > 0) ? iters_override : (quick ? 10 : bc->default_iters);
    if (iters < 1) {
        iters = 1;
    }
    const int warm = quick ? 2 : warmup;

    for (int i = 0; i < warm; ++i) {
        bc->run(&ctx);
    }

    Uint64 *samples = (Uint64 *)SDL_malloc((size_t)iters * sizeof(Uint64));
    if (!samples) {
        bc->teardown(&ctx);
        return false;
    }

    /* Prime clock subsystem before enabling allocation counting */
    (void)SDL_GetTicksNS();

    SDL_SetAtomicInt(&g_alloc_calls, 0);
    SDL_SetAtomicInt(&g_counting_active, 1);

    Uint64 sum_ns = 0;
    for (int i = 0; i < iters; ++i) {
        const Uint64 t0 = SDL_GetTicksNS();
        bc->run(&ctx);
        const Uint64 dt = SDL_GetTicksNS() - t0;
        samples[i] = dt;
        sum_ns += dt;
    }

    SDL_SetAtomicInt(&g_counting_active, 0);
    const int allocs = SDL_GetAtomicInt(&g_alloc_calls);
    if (ctx.failed) {
        fprintf(stderr, "sdl_bench: run failed for '%s': %s\n", bc->name, SDL_GetError());
        SDL_free(samples);
        bc->teardown(&ctx);
        return false;
    }

    SDL_qsort(samples, (size_t)iters, sizeof(Uint64), cmp_u64);

    out->name = bc->name;
    out->category = bc->category;
    out->iterations = iters;
    out->min_ns = (double)samples[0];
    out->p50_ns = (double)samples[iters / 2];
    out->p95_ns = (double)samples[(iters * 95) / 100];
    out->mean_ns = (double)sum_ns / (double)iters;
    out->total_allocs = allocs;

    const double denom_s = (out->p50_ns > 0.0) ? (out->p50_ns * 1e-9) : 1e-9;
    if (ctx.bytes_per_iter > 0) {
        out->throughput_mbs = ((double)ctx.bytes_per_iter / (1024.0 * 1024.0)) / denom_s;
    }
    if (ctx.ops_per_iter > 0) {
        out->ops_per_sec = (double)ctx.ops_per_iter / denom_s;
    }

    SDL_free(samples);
    bc->teardown(&ctx);
    return true;
}

int main(int argc, char **argv)
{
    bool quick = false;
    bool json = false;
    bool list_only = false;
    const char *filter = NULL;
    int iters_override = 0;
    int warmup = 8;

    for (int i = 1; i < argc; ++i) {
        if (SDL_strcmp(argv[i], "--quick") == 0) {
            quick = true;
        } else if (SDL_strcmp(argv[i], "--json") == 0) {
            json = true;
        } else if (SDL_strcmp(argv[i], "--list") == 0) {
            list_only = true;
        } else if (SDL_strcmp(argv[i], "--filter") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (SDL_strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) {
            iters_override = (int)SDL_strtol(argv[++i], NULL, 10);
        } else if (SDL_strcmp(argv[i], "--warmup") == 0 && i + 1 < argc) {
            warmup = (int)SDL_strtol(argv[++i], NULL, 10);
        } else if (SDL_strcmp(argv[i], "--help") == 0 || SDL_strcmp(argv[i], "-h") == 0) {
            fprintf(stdout, "Usage: sdl_bench [--quick] [--json] [--list] [--filter substr] [--iterations N] [--warmup N]\n");
            return 0;
        }
    }

    if (list_only) {
        for (size_t i = 0; i < SDL_arraysize(g_cases); ++i) {
            fprintf(stdout, "%s (%s)\n", g_cases[i].name, g_cases[i].category);
        }
        return 0;
    }

    SDL_GetMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetMemoryFunctions(bench_malloc, bench_calloc, bench_realloc, bench_free);

    BenchResult results[SDL_arraysize(g_cases)];
    size_t ran = 0;

    if (!json) {
        fprintf(stdout, "%-28s %-10s %10s %10s %10s %10s %8s\n",
                "Benchmark", "Category", "min(ns)", "p50(ns)", "p95(ns)", "MB/s", "allocs");
        fprintf(stdout, "-----------------------------------------------------------------------------------------------\n");
    }

    for (size_t i = 0; i < SDL_arraysize(g_cases); ++i) {
        if (filter && !SDL_strstr(g_cases[i].name, filter) && !SDL_strstr(g_cases[i].category, filter)) {
            continue;
        }
        if (!execute_bench(&g_cases[i], iters_override, warmup, quick, &results[ran])) {
            SDL_Quit();
            return 1;
        }
        if (!json) {
            fprintf(stdout, "%-28s %-10s %10.0f %10.0f %10.0f %10.1f %8d\n",
                    results[ran].name,
                    results[ran].category,
                    results[ran].min_ns,
                    results[ran].p50_ns,
                    results[ran].p95_ns,
                    results[ran].throughput_mbs,
                    results[ran].total_allocs);
        }
        ran++;
    }

    if (json) {
        const int ver = SDL_GetVersion();
        fprintf(stdout, "{\n  \"meta\": {\n");
        fprintf(stdout, "    \"sdl_version\": \"%d.%d.%d\",\n",
                SDL_VERSIONNUM_MAJOR(ver), SDL_VERSIONNUM_MINOR(ver), SDL_VERSIONNUM_MICRO(ver));
        fprintf(stdout, "    \"sdl_revision\": ");
        print_json_string(stdout, SDL_GetRevision());
        fprintf(stdout, ",\n    \"platform\": ");
        print_json_string(stdout, SDL_GetPlatform());
        fprintf(stdout, ",\n    \"cpu_cores\": %d,\n", SDL_GetNumLogicalCPUCores());
        fprintf(stdout, "    \"simd\": {\"sse2\": %s, \"avx2\": %s, \"avx512f\": %s, \"neon\": %s}\n",
                SDL_HasSSE2() ? "true" : "false",
                SDL_HasAVX2() ? "true" : "false",
                SDL_HasAVX512F() ? "true" : "false",
                SDL_HasNEON() ? "true" : "false");
        fprintf(stdout, "  },\n  \"benchmarks\": [\n");
        for (size_t i = 0; i < ran; ++i) {
            const BenchResult *r = &results[i];
            fprintf(stdout,
                    "    {\"name\":\"%s\",\"category\":\"%s\",\"iterations\":%d,\"min_ns\":%.1f,\"p50_ns\":%.1f,\"p95_ns\":%.1f,\"mean_ns\":%.1f,\"throughput_mbs\":%.2f,\"ops_per_sec\":%.1f,\"allocs\":%d}%s\n",
                    r->name, r->category, r->iterations, r->min_ns, r->p50_ns, r->p95_ns,
                    r->mean_ns, r->throughput_mbs, r->ops_per_sec, r->total_allocs,
                    (i + 1u < ran) ? "," : "");
        }
        fprintf(stdout, "  ]\n}\n");
    }

    SDL_Quit();
    return (ran > 0) ? 0 : 1;
}
