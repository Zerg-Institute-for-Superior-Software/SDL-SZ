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

/* Guard-Page Differential SIMD Verification Suite (#293)
 *
 * Places every source and destination buffer flush against OS-enforced
 * PAGE_NOACCESS / PROT_NONE guard pages (both leading and trailing edges)
 * and verifies SIMD paths bit-for-bit against pure scalar (-all) across
 * alignment offsets 0..63, odd widths/heights/pitches, subnormals, and NaNs.
 */

#include "SDL_internal.h"
#include "cpuinfo/SDL_cpuinfo_c.h"
#include "stdlib/SDL_simd_dispatch_c.h"
#include "video/SDL_surface_c.h"
#include "video/SDL_yuv_c.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#else
#include <errno.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <math.h>
#include "regression.h"

static const char *g_self_exe = NULL;

/* ------------------------------------------------------------------------- */
/* Deterministic PRNG                                                        */
/* ------------------------------------------------------------------------- */

static Uint64 prng_next(Uint64 *s)
{
    Uint64 x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * SDL_UINT64_C(2685821657736338717);
}

static void fill_pattern(Uint8 *dst, size_t n, Uint64 seed)
{
    Uint64 s = seed ? seed : 1;
    for (size_t i = 0; i < n; ++i) {
        dst[i] = (Uint8)(prng_next(&s) & 0xFFu);
    }
}

/* ------------------------------------------------------------------------- */
/* OS Guard-Page Buffer Allocator                                            */
/* ------------------------------------------------------------------------- */

typedef enum GuardEdge
{
    GUARD_EDGE_LEFT = 0,
    GUARD_EDGE_RIGHT = 1
} GuardEdge;

typedef struct GuardBuf
{
    Uint8 *mapping;
    size_t mapping_size;
    size_t page_size;
    Uint8 *usable_base;
    size_t usable_size;
    Uint8 *ptr;
    size_t size;
    Uint8 poison;
} GuardBuf;

static size_t get_page_size(void)
{
    const int ps = SDL_GetSystemPageSize();
    return (ps > 0) ? (size_t)ps : 4096u;
}

static void guard_buf_alloc(GuardBuf *gb, size_t size, GuardEdge edge, size_t align_offset, Uint8 poison)
{
    SDL_zerop(gb);
    const size_t ps = get_page_size();
    const size_t eff_align = (edge == GUARD_EDGE_LEFT) ? (align_offset % 64u) : 0u;
    const size_t needed = size + eff_align;
    const size_t data_pages = (needed + ps - 1u) / ps;
    const size_t actual_data_pages = data_pages ? data_pages : 1u;
    const size_t total_pages = actual_data_pages + 2u; /* 1 leading + N data + 1 trailing */
    const size_t total_bytes = total_pages * ps;
    Uint8 *base = NULL;

#ifdef SDL_PLATFORM_WINDOWS
    base = (Uint8 *)VirtualAlloc(NULL, total_bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(base != NULL);
    DWORD old_prot = 0;
    REQUIRE(VirtualProtect(base, ps, PAGE_NOACCESS, &old_prot) != 0);
    REQUIRE(VirtualProtect(base + (actual_data_pages + 1u) * ps, ps, PAGE_NOACCESS, &old_prot) != 0);
#else
    void *m = mmap(NULL, total_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    REQUIRE(m != MAP_FAILED);
    base = (Uint8 *)m;
    REQUIRE(mprotect(base, ps, PROT_NONE) == 0);
    REQUIRE(mprotect(base + (actual_data_pages + 1u) * ps, ps, PROT_NONE) == 0);
#endif

    gb->mapping = base;
    gb->mapping_size = total_bytes;
    gb->page_size = ps;
    gb->usable_base = base + ps;
    gb->usable_size = actual_data_pages * ps;
    gb->size = size;
    gb->poison = poison;

    SDL_memset(gb->usable_base, poison, gb->usable_size);

    if (edge == GUARD_EDGE_LEFT) {
        gb->ptr = gb->usable_base + eff_align;
    } else {
        gb->ptr = gb->usable_base + gb->usable_size - size;
    }
}

static bool guard_buf_check_poison(const GuardBuf *gb)
{
    const size_t prefix = (size_t)(gb->ptr - gb->usable_base);
    for (size_t i = 0; i < prefix; ++i) {
        if (gb->usable_base[i] != gb->poison) {
            return false;
        }
    }
    const size_t tail_start = prefix + gb->size;
    for (size_t i = tail_start; i < gb->usable_size; ++i) {
        if (gb->usable_base[i] != gb->poison) {
            return false;
        }
    }
    return true;
}

static void guard_buf_free(GuardBuf *gb)
{
    if (!gb->mapping) {
        return;
    }
#ifdef SDL_PLATFORM_WINDOWS
    REQUIRE(VirtualFree(gb->mapping, 0, MEM_RELEASE) != 0);
#else
    REQUIRE(munmap(gb->mapping, gb->mapping_size) == 0);
#endif
    SDL_zerop(gb);
}

/* ------------------------------------------------------------------------- */
/* Active ISA Tier Discovery & Switching                                     */
/* ------------------------------------------------------------------------- */

typedef struct SimdTier
{
    const char *name;
    const char *mask;
} SimdTier;

static void set_simd_mask(const char *mask)
{
    SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, mask ? mask : "");
    SDL_QuitCPUInfo();
}

static size_t discover_simd_tiers(SimdTier *out_tiers, size_t max_tiers)
{
    size_t n = 0;
    set_simd_mask("");
    const bool has_sse2 = SDL_HasSSE2();
    const bool has_sse41 = SDL_HasSSE41();
    const bool has_avx2 = SDL_HasAVX2();
    const bool has_avx512f = SDL_HasAVX512F();
    const bool has_avx512bwvl = has_avx512f && SDL_HasAVX512BW() && SDL_HasAVX512VL();
    const bool has_neon = SDL_HasNEON();
    const bool has_sve2 = SDL_HasSVE2();
    const bool has_rvv = SDL_HasRISCVRVV();

    if (has_sse2 && n < max_tiers) {
        out_tiers[n].name = "SSE2";
        out_tiers[n].mask = "-all,+sse,+sse2";
        n++;
    }
    if (has_sse41 && n < max_tiers) {
        out_tiers[n].name = "SSE4.1";
        out_tiers[n].mask = "-all,+sse,+sse2,+sse3,+sse41";
        n++;
    }
    if (has_avx2 && n < max_tiers) {
        out_tiers[n].name = "AVX2";
        out_tiers[n].mask = "-all,+sse,+sse2,+sse3,+sse41,+sse42,+avx,+avx2";
        n++;
    }
    if (has_avx512f && n < max_tiers) {
        out_tiers[n].name = "AVX-512F";
        out_tiers[n].mask = "-all,+sse,+sse2,+sse3,+sse41,+sse42,+avx,+avx2,+avx512f";
        n++;
    }
    if (has_avx512bwvl && n < max_tiers) {
        out_tiers[n].name = "AVX-512BW+VL";
        out_tiers[n].mask = "-all,+sse,+sse2,+sse3,+sse41,+sse42,+avx,+avx2,+avx512f,+avx512bw,+avx512vl";
        n++;
    }
    if (has_neon && n < max_tiers) {
        out_tiers[n].name = "NEON";
        out_tiers[n].mask = "-all,+neon";
        n++;
    }
    if (has_sve2 && n < max_tiers) {
        out_tiers[n].name = "SVE2";
        out_tiers[n].mask = "-all,+neon,+sve2";
        n++;
    }
    if (has_rvv && n < max_tiers) {
        out_tiers[n].name = "RVV-1.0";
        out_tiers[n].mask = "-all,+rvv";
        n++;
    }
    if (n < max_tiers) {
        out_tiers[n].name = "HOST_DEFAULT";
        out_tiers[n].mask = "";
        n++;
    }
    return n;
}

/* ------------------------------------------------------------------------- */
/* Case 1: Blit Swizzle & Copy (Guard-Paged Differential)                    */
/* ------------------------------------------------------------------------- */

static void blit_swizzle_and_copy_guard_pages(void)
{
    typedef struct FmtPair
    {
        SDL_PixelFormat src;
        SDL_PixelFormat dst;
    } FmtPair;

    static const FmtPair pairs[] = {
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888 },
        { SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_RGBA8888 },
        { SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_BGRA8888 },
        { SDL_PIXELFORMAT_BGRA8888, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XBGR8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888 },
        { SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_RGB24 },
        { SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGRA8888 },
        { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565 },
        { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB8888 }
    };
    static const int widths[] = { 1, 2, 3, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 97 };
    static const int heights[] = { 1, 3 };
    static const size_t left_aligns[] = { 0, 1, 2, 3, 4, 7, 15, 16, 31, 32, 63 };
    static const int pitch_pads[] = { 0, 5 };

    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));
    REQUIRE(num_tiers > 0);

    for (size_t pi = 0; pi < SDL_arraysize(pairs); ++pi) {
        const SDL_PixelFormatDetails *sdet = SDL_GetPixelFormatDetails(pairs[pi].src);
        const SDL_PixelFormatDetails *ddet = SDL_GetPixelFormatDetails(pairs[pi].dst);
        REQUIRE(sdet != NULL && ddet != NULL);

        for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
            for (size_t hi = 0; hi < SDL_arraysize(heights); ++hi) {
                for (size_t ppi = 0; ppi < SDL_arraysize(pitch_pads); ++ppi) {
                    const int w = widths[wi];
                    const int h = heights[hi];
                    const int spitch = w * sdet->bytes_per_pixel + pitch_pads[ppi];
                    const int dpitch = w * ddet->bytes_per_pixel + pitch_pads[ppi];
                    const size_t ssize = (size_t)spitch * (size_t)h;
                    const size_t dsize = (size_t)dpitch * (size_t)h;

                    /* Compute pure scalar reference on right-edge guarded buffers */
                    GuardBuf ref_src, ref_dst;
                    guard_buf_alloc(&ref_src, ssize, GUARD_EDGE_RIGHT, 0, 0xA5);
                    guard_buf_alloc(&ref_dst, dsize, GUARD_EDGE_RIGHT, 0, 0x5A);
                    fill_pattern(ref_src.ptr, ssize, (Uint64)(pi * 977 + wi * 31 + hi * 7 + ppi + 1));
                    SDL_memset(ref_dst.ptr, 0x3C, dsize);

                    set_simd_mask("-all");
                    SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, pairs[pi].src, ref_src.ptr, spitch);
                    SDL_Surface *rd = SDL_CreateSurfaceFrom(w, h, pairs[pi].dst, ref_dst.ptr, dpitch);
                    REQUIRE(rs != NULL && rd != NULL);
                    REQUIRE(SDL_SetSurfaceBlendMode(rs, SDL_BLENDMODE_NONE));
                    REQUIRE(SDL_BlitSurface(rs, NULL, rd, NULL));
                    CHECK(guard_buf_check_poison(&ref_src));
                    CHECK(guard_buf_check_poison(&ref_dst));
                    SDL_DestroySurface(rs);
                    SDL_DestroySurface(rd);

                    /* Test every active SIMD tier against scalar on LEFT (unaligned) and RIGHT guard edges */
                    for (size_t ti = 0; ti < num_tiers; ++ti) {
                        set_simd_mask(tiers[ti].mask);

                        /* Always test RIGHT edge (exact last byte before guard page) plus rotating LEFT alignments */
                        for (int pass = 0; pass < 2; ++pass) {
                            const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                            const size_t align = (pass == 0) ? 0u : left_aligns[(wi + pi + ti) % SDL_arraysize(left_aligns)];

                            GuardBuf sbuf, dbuf;
                            guard_buf_alloc(&sbuf, ssize, edge, align, 0xA5);
                            guard_buf_alloc(&dbuf, dsize, edge, (align + 3u) % 64u, 0x5A);
                            SDL_memcpy(sbuf.ptr, ref_src.ptr, ssize);
                            SDL_memset(dbuf.ptr, 0x3C, dsize);

                            SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, pairs[pi].src, sbuf.ptr, spitch);
                            SDL_Surface *ds = SDL_CreateSurfaceFrom(w, h, pairs[pi].dst, dbuf.ptr, dpitch);
                            REQUIRE(ss != NULL && ds != NULL);
                            REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_NONE));
                            REQUIRE(SDL_BlitSurface(ss, NULL, ds, NULL));
                            CHECK(guard_buf_check_poison(&sbuf));
                            CHECK(guard_buf_check_poison(&dbuf));

                            /* Compare pixel bytes per row (ignoring pitch padding and undefined X padding byte in XRGB/XBGR) */
                            const size_t row_bytes = (size_t)w * (size_t)ddet->bytes_per_pixel;
                            const bool mask_x_padding = (ddet->bytes_per_pixel == 4 && ddet->Amask == 0);
                            const Uint32 defined_mask = ddet->Rmask | ddet->Gmask | ddet->Bmask;
                            for (int y = 0; y < h; ++y) {
                                const Uint8 *got = dbuf.ptr + (size_t)y * (size_t)dpitch;
                                const Uint8 *exp = ref_dst.ptr + (size_t)y * (size_t)dpitch;
                                bool row_ok = true;
                                if (mask_x_padding) {
                                    for (int x = 0; x < w; ++x) {
                                        Uint32 gp = 0, ep = 0;
                                        SDL_memcpy(&gp, got + (size_t)x * 4u, 4u);
                                        SDL_memcpy(&ep, exp + (size_t)x * 4u, 4u);
                                        if ((gp & defined_mask) != (ep & defined_mask)) {
                                            row_ok = false;
                                            break;
                                        }
                                    }
                                } else {
                                    row_ok = (SDL_memcmp(got, exp, row_bytes) == 0);
                                }
                                if (!row_ok) {
                                    CHECK(!"Blit pixel mismatch between SIMD and scalar");
                                    printf("  tier=%s pair=%llu w=%d h=%d pad=%d edge=%d y=%d\n",
                                           tiers[ti].name, (unsigned long long)pi, w, h, pitch_pads[ppi], (int)edge, y);
                                    break;
                                }
                            }

                            SDL_DestroySurface(ss);
                            SDL_DestroySurface(ds);

                            /* Also verify SDL_ConvertPixels directly on the guarded buffers */
                            SDL_memset(dbuf.ptr, 0x3C, dsize);
                            REQUIRE(SDL_ConvertPixels(w, h, pairs[pi].src, sbuf.ptr, spitch, pairs[pi].dst, dbuf.ptr, dpitch));
                            CHECK(guard_buf_check_poison(&sbuf));
                            CHECK(guard_buf_check_poison(&dbuf));

                            guard_buf_free(&sbuf);
                            guard_buf_free(&dbuf);
                        }
                    }

                    guard_buf_free(&ref_src);
                    guard_buf_free(&ref_dst);
                }
            }
        }
    }

    set_simd_mask("");
}

/* ------------------------------------------------------------------------- */
/* Case 2: ColorKey & Alpha Blend Blits (Guard-Paged Differential)           */
/* ------------------------------------------------------------------------- */

static void blit_colorkey_and_alpha_guard_pages(void)
{
    static const SDL_PixelFormat ck_fmts[] = {
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_RGBA8888
    };
    static const int widths[] = { 1, 3, 7, 15, 16, 17, 31, 32, 33, 63, 65 };

    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));

    /* Part A: Color-key blits (2bpp & 4bpp) */
    for (size_t fi = 0; fi < SDL_arraysize(ck_fmts); ++fi) {
        const SDL_PixelFormat fmt = ck_fmts[fi];
        const SDL_PixelFormatDetails *det = SDL_GetPixelFormatDetails(fmt);
        REQUIRE(det != NULL);

        for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
            const int w = widths[wi];
            const int h = 3;
            const int pitch = w * det->bytes_per_pixel;
            const size_t bytes = (size_t)pitch * (size_t)h;

            GuardBuf ref_src, ref_dst;
            guard_buf_alloc(&ref_src, bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_dst, bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
            fill_pattern(ref_src.ptr, bytes, (Uint64)(fi * 101 + wi * 13 + 7));
            fill_pattern(ref_dst.ptr, bytes, (Uint64)(fi * 211 + wi * 19 + 3));

            /* Inject exact key pixel into every 3rd pixel so key branches trigger constantly */
            Uint32 key = 0;
            if (det->bytes_per_pixel == 2) {
                key = 0x5A5Au;
                Uint16 *p16 = (Uint16 *)ref_src.ptr;
                for (int i = 0; i < w * h; i += 3) {
                    p16[i] = (Uint16)key;
                }
            } else {
                key = 0xFF123456u;
                Uint32 *p32 = (Uint32 *)ref_src.ptr;
                for (int i = 0; i < w * h; i += 3) {
                    p32[i] = key;
                }
            }

            Uint8 *dst_init = (Uint8 *)SDL_malloc(bytes);
            REQUIRE(dst_init != NULL);
            SDL_memcpy(dst_init, ref_dst.ptr, bytes);

            set_simd_mask("-all");
            SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, fmt, ref_src.ptr, pitch);
            SDL_Surface *rd = SDL_CreateSurfaceFrom(w, h, fmt, ref_dst.ptr, pitch);
            REQUIRE(rs && rd);
            REQUIRE(SDL_SetSurfaceBlendMode(rs, SDL_BLENDMODE_NONE));
            REQUIRE(SDL_SetSurfaceColorKey(rs, true, key));
            REQUIRE(SDL_BlitSurface(rs, NULL, rd, NULL));
            CHECK(guard_buf_check_poison(&ref_src));
            CHECK(guard_buf_check_poison(&ref_dst));
            SDL_DestroySurface(rs);
            SDL_DestroySurface(rd);

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((wi * 7u + fi * 3u) % 64u);
                    GuardBuf sbuf, dbuf;
                    guard_buf_alloc(&sbuf, bytes, edge, align, 0xA5);
                    guard_buf_alloc(&dbuf, bytes, edge, (align + 11u) % 64u, 0x5A);
                    SDL_memcpy(sbuf.ptr, ref_src.ptr, bytes);
                    SDL_memcpy(dbuf.ptr, dst_init, bytes);

                    SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, fmt, sbuf.ptr, pitch);
                    SDL_Surface *ds = SDL_CreateSurfaceFrom(w, h, fmt, dbuf.ptr, pitch);
                    REQUIRE(ss && ds);
                    REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_NONE));
                    REQUIRE(SDL_SetSurfaceColorKey(ss, true, key));
                    REQUIRE(SDL_BlitSurface(ss, NULL, ds, NULL));
                    CHECK(guard_buf_check_poison(&sbuf));
                    CHECK(guard_buf_check_poison(&dbuf));
                    CHECK(SDL_memcmp(dbuf.ptr, ref_dst.ptr, bytes) == 0);

                    SDL_DestroySurface(ss);
                    SDL_DestroySurface(ds);
                    guard_buf_free(&sbuf);
                    guard_buf_free(&dbuf);
                }
            }

            SDL_free(dst_init);
            guard_buf_free(&ref_src);
            guard_buf_free(&ref_dst);
        }
    }

    /* Part B: Alpha-blend blits (ARGB8888 -> ARGB8888, RGBA8888 -> BGRA8888, alpha mod) */
    for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
        const int w = widths[wi];
        const int h = 3;
        const int pitch = w * 4;
        const size_t bytes = (size_t)pitch * (size_t)h;

        GuardBuf ref_src, ref_dst;
        guard_buf_alloc(&ref_src, bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
        guard_buf_alloc(&ref_dst, bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
        fill_pattern(ref_src.ptr, bytes, (Uint64)(0xABCD + wi * 37));
        fill_pattern(ref_dst.ptr, bytes, (Uint64)(0x1234 + wi * 53));

        Uint8 *dst_init = (Uint8 *)SDL_malloc(bytes);
        REQUIRE(dst_init != NULL);
        SDL_memcpy(dst_init, ref_dst.ptr, bytes);

        set_simd_mask("-all");
        SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, ref_src.ptr, pitch);
        SDL_Surface *rd = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, ref_dst.ptr, pitch);
        REQUIRE(rs && rd);
        REQUIRE(SDL_SetSurfaceBlendMode(rs, SDL_BLENDMODE_BLEND));
        REQUIRE(SDL_BlitSurface(rs, NULL, rd, NULL));
        CHECK(guard_buf_check_poison(&ref_src));
        CHECK(guard_buf_check_poison(&ref_dst));
        SDL_DestroySurface(rs);
        SDL_DestroySurface(rd);

        for (size_t ti = 0; ti < num_tiers; ++ti) {
            set_simd_mask(tiers[ti].mask);
            for (int pass = 0; pass < 2; ++pass) {
                const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                const size_t align = (pass == 0) ? 0u : ((wi * 13u + 5u) % 64u);
                GuardBuf sbuf, dbuf;
                guard_buf_alloc(&sbuf, bytes, edge, align, 0xA5);
                guard_buf_alloc(&dbuf, bytes, edge, (align + 7u) % 64u, 0x5A);
                SDL_memcpy(sbuf.ptr, ref_src.ptr, bytes);
                SDL_memcpy(dbuf.ptr, dst_init, bytes);

                SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, sbuf.ptr, pitch);
                SDL_Surface *ds = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, dbuf.ptr, pitch);
                REQUIRE(ss && ds);
                REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_BLEND));
                REQUIRE(SDL_BlitSurface(ss, NULL, ds, NULL));
                CHECK(guard_buf_check_poison(&sbuf));
                CHECK(guard_buf_check_poison(&dbuf));

                /* Alpha SIMD kernels must match scalar within at most +/-1 rounding per channel */
                int max_diff = 0;
                for (size_t bi = 0; bi < bytes; ++bi) {
                    const int d = SDL_abs((int)dbuf.ptr[bi] - (int)ref_dst.ptr[bi]);
                    if (d > max_diff) {
                        max_diff = d;
                    }
                }
                CHECK(max_diff <= 1);

                SDL_DestroySurface(ss);
                SDL_DestroySurface(ds);
                guard_buf_free(&sbuf);
                guard_buf_free(&dbuf);
            }
        }

        SDL_free(dst_init);
        guard_buf_free(&ref_src);
        guard_buf_free(&ref_dst);
    }

    set_simd_mask("");
}

/* ------------------------------------------------------------------------- */
/* Case 3: FillRect, memset/2/4, memcpy, memmove (Guard-Paged 0..63 Align)   */
/* ------------------------------------------------------------------------- */

static void fillrect_and_memset_guard_pages(void)
{
    /* Part A: SDL_memset, SDL_memset2, SDL_memset4, SDL_memcpy, SDL_memmove across ALL 0..63 alignments */
    static const size_t lens[] = { 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 257 };

    for (size_t align = 0; align < 64u; ++align) {
        const size_t len = lens[align % SDL_arraysize(lens)];
        const GuardEdge edge = (align & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT;

        /* SDL_memset */
        {
            GuardBuf gb;
            guard_buf_alloc(&gb, len, edge, align, 0xA5);
            SDL_memset(gb.ptr, 0x7E, len);
            CHECK(guard_buf_check_poison(&gb));
            for (size_t i = 0; i < len; ++i) {
                CHECK(gb.ptr[i] == 0x7Eu);
            }
            guard_buf_free(&gb);
        }

        /* SDL_memset2 */
        {
            const size_t words = len;
            const size_t bytes = words * 2u;
            const Uint16 val = 0xBEEFu;
            Uint8 expected[2];
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
            expected[0] = (Uint8)(val >> 8);
            expected[1] = (Uint8)(val & 0xFFu);
#else
            expected[0] = (Uint8)(val & 0xFFu);
            expected[1] = (Uint8)(val >> 8);
#endif
            GuardBuf gb;
            guard_buf_alloc(&gb, bytes, edge, align, 0xA5);
            SDL_memset2(gb.ptr, val, words);
            CHECK(guard_buf_check_poison(&gb));
            for (size_t i = 0; i < words; ++i) {
                CHECK(gb.ptr[i * 2u] == expected[0] && gb.ptr[i * 2u + 1u] == expected[1]);
            }
            guard_buf_free(&gb);
        }

        /* SDL_memset4 */
        {
            const size_t dwords = len;
            const size_t bytes = dwords * 4u;
            const Uint32 val = 0xDEADBEEFu;
            Uint8 expected[4];
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
            expected[0] = (Uint8)((val >> 24) & 0xFFu);
            expected[1] = (Uint8)((val >> 16) & 0xFFu);
            expected[2] = (Uint8)((val >> 8) & 0xFFu);
            expected[3] = (Uint8)(val & 0xFFu);
#else
            expected[0] = (Uint8)(val & 0xFFu);
            expected[1] = (Uint8)((val >> 8) & 0xFFu);
            expected[2] = (Uint8)((val >> 16) & 0xFFu);
            expected[3] = (Uint8)((val >> 24) & 0xFFu);
#endif
            GuardBuf gb;
            guard_buf_alloc(&gb, bytes, edge, align, 0xA5);
            SDL_memset4(gb.ptr, val, dwords);
            CHECK(guard_buf_check_poison(&gb));
            for (size_t i = 0; i < dwords; ++i) {
                CHECK(SDL_memcmp(gb.ptr + i * 4u, expected, 4u) == 0);
            }
            guard_buf_free(&gb);
        }

        /* SDL_memcpy & overlapping SDL_memmove */
        if (len > 0) {
            GuardBuf sbuf, dbuf;
            guard_buf_alloc(&sbuf, len, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&dbuf, len, GUARD_EDGE_LEFT, align, 0x5A);
            fill_pattern(sbuf.ptr, len, (Uint64)(align * 97 + 1));
            SDL_memcpy(dbuf.ptr, sbuf.ptr, len);
            CHECK(guard_buf_check_poison(&sbuf));
            CHECK(guard_buf_check_poison(&dbuf));
            CHECK(SDL_memcmp(dbuf.ptr, sbuf.ptr, len) == 0);
            guard_buf_free(&sbuf);
            guard_buf_free(&dbuf);

            if (len >= 4u) {
                const size_t shift = (align % (len - 1u)) + 1u;
                const size_t move_len = len - shift;
                GuardBuf mbuf;
                guard_buf_alloc(&mbuf, len, edge, align, 0xA5);
                fill_pattern(mbuf.ptr, len, (Uint64)(align * 131 + 9));
                Uint8 orig[512];
                SDL_memcpy(orig, mbuf.ptr, len);

                /* Forward overlap (dst > src) */
                SDL_memmove(mbuf.ptr + shift, mbuf.ptr, move_len);
                CHECK(guard_buf_check_poison(&mbuf));
                CHECK(SDL_memcmp(mbuf.ptr + shift, orig, move_len) == 0);

                /* Backward overlap (dst < src) */
                SDL_memcpy(mbuf.ptr, orig, len);
                SDL_memmove(mbuf.ptr, mbuf.ptr + shift, move_len);
                CHECK(guard_buf_check_poison(&mbuf));
                CHECK(SDL_memcmp(mbuf.ptr, orig + shift, move_len) == 0);
                guard_buf_free(&mbuf);
            }
        }
    }

    /* Part B: SDL_FillSurfaceRect across 1/2/3/4 bpp & all ISA tiers */
    static const SDL_PixelFormat fill_fmts[] = {
        SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_ARGB8888
    };
    static const int fwidths[] = { 1, 3, 7, 15, 16, 17, 31, 33, 65 };
    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));

    for (size_t fi = 0; fi < SDL_arraysize(fill_fmts); ++fi) {
        const SDL_PixelFormatDetails *det = SDL_GetPixelFormatDetails(fill_fmts[fi]);
        REQUIRE(det != NULL);

        for (size_t wi = 0; wi < SDL_arraysize(fwidths); ++wi) {
            const int w = fwidths[wi];
            const int h = 3;
            const int pitch = w * det->bytes_per_pixel + 3;
            const size_t bytes = (size_t)pitch * (size_t)h;
            const Uint32 color = (det->bytes_per_pixel == 1) ? 0x5Au :
                                 (det->bytes_per_pixel == 2) ? 0xA55Au :
                                 (det->bytes_per_pixel == 3) ? 0x00123456u : 0xCAFEBABEu;

            GuardBuf ref;
            guard_buf_alloc(&ref, bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
            SDL_memset(ref.ptr, 0x11, bytes);

            set_simd_mask("-all");
            SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, fill_fmts[fi], ref.ptr, pitch);
            REQUIRE(rs != NULL);
            REQUIRE(SDL_FillSurfaceRect(rs, NULL, color));
            CHECK(guard_buf_check_poison(&ref));
            SDL_DestroySurface(rs);

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                GuardBuf gb;
                guard_buf_alloc(&gb, bytes, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 5u + fi) % 64u, 0xA5);
                SDL_memset(gb.ptr, 0x11, bytes);

                SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, fill_fmts[fi], gb.ptr, pitch);
                REQUIRE(s != NULL);
                REQUIRE(SDL_FillSurfaceRect(s, NULL, color));
                CHECK(guard_buf_check_poison(&gb));
                CHECK(SDL_memcmp(gb.ptr, ref.ptr, bytes) == 0);
                SDL_DestroySurface(s);
                guard_buf_free(&gb);
            }

            guard_buf_free(&ref);
        }
    }

    set_simd_mask("");
}

/* ------------------------------------------------------------------------- */
/* Case 4: YUV -> RGB Guard-Paged Differential Verification                  */
/* ------------------------------------------------------------------------- */

static size_t yuv_buffer_size(SDL_PixelFormat fmt, int w, int h, int *out_pitch)
{
    if (fmt == SDL_PIXELFORMAT_YUY2 || fmt == SDL_PIXELFORMAT_UYVY || fmt == SDL_PIXELFORMAT_YVYU) {
        *out_pitch = w * 2;
        return (size_t)(*out_pitch) * (size_t)h;
    }
    /* Planar / semi-planar 4:2:0 (YV12, IYUV, NV12, NV21) */
    *out_pitch = w;
    const size_t y_bytes = (size_t)w * (size_t)h;
    const size_t uv_w = (size_t)((w + 1) / 2);
    const size_t uv_h = (size_t)((h + 1) / 2);
    return y_bytes + 2u * uv_w * uv_h;
}

static void yuv_to_rgb_guard_pages(void)
{
    static const SDL_PixelFormat yuv_fmts[] = {
        SDL_PIXELFORMAT_YV12,
        SDL_PIXELFORMAT_IYUV,
        SDL_PIXELFORMAT_NV12,
        SDL_PIXELFORMAT_NV21,
        SDL_PIXELFORMAT_YUY2,
        SDL_PIXELFORMAT_UYVY,
        SDL_PIXELFORMAT_YVYU
    };
    static const SDL_PixelFormat rgb_fmts[] = {
        SDL_PIXELFORMAT_ARGB8888,
        SDL_PIXELFORMAT_ABGR8888,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_RGB565
    };
    static const int dims[][2] = {
        { 2, 2 }, { 6, 4 }, { 14, 4 }, { 16, 4 }, { 18, 6 }, { 30, 4 }, { 34, 6 }, { 66, 4 }
    };

    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));

    for (size_t yi = 0; yi < SDL_arraysize(yuv_fmts); ++yi) {
        for (size_t ri = 0; ri < SDL_arraysize(rgb_fmts); ++ri) {
            const SDL_PixelFormatDetails *rdet = SDL_GetPixelFormatDetails(rgb_fmts[ri]);
            REQUIRE(rdet != NULL);

            for (size_t di = 0; di < SDL_arraysize(dims); ++di) {
                const int w = dims[di][0];
                const int h = dims[di][1];
                int ypitch = 0;
                const size_t ysize = yuv_buffer_size(yuv_fmts[yi], w, h, &ypitch);
                const int rpitch = w * rdet->bytes_per_pixel;
                const size_t rsize = (size_t)rpitch * (size_t)h;

                GuardBuf ref_yuv, ref_rgb;
                guard_buf_alloc(&ref_yuv, ysize, GUARD_EDGE_RIGHT, 0, 0xA5);
                guard_buf_alloc(&ref_rgb, rsize, GUARD_EDGE_RIGHT, 0, 0x5A);
                fill_pattern(ref_yuv.ptr, ysize, (Uint64)(yi * 313 + ri * 47 + di * 11 + 1));
                SDL_memset(ref_rgb.ptr, 0x22, rsize);

                set_simd_mask("-all");
                REQUIRE(SDL_ConvertPixels(w, h, yuv_fmts[yi], ref_yuv.ptr, ypitch, rgb_fmts[ri], ref_rgb.ptr, rpitch));
                CHECK(guard_buf_check_poison(&ref_yuv));
                CHECK(guard_buf_check_poison(&ref_rgb));

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    for (int pass = 0; pass < 2; ++pass) {
                        const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                        const size_t align = (pass == 0) ? 0u : ((yi * 9u + ri * 5u + di * 3u) % 64u);

                        GuardBuf ybuf, rbuf;
                        guard_buf_alloc(&ybuf, ysize, edge, align, 0xA5);
                        guard_buf_alloc(&rbuf, rsize, edge, (align + 13u) % 64u, 0x5A);
                        SDL_memcpy(ybuf.ptr, ref_yuv.ptr, ysize);
                        SDL_memset(rbuf.ptr, 0x22, rsize);

                        REQUIRE(SDL_ConvertPixels(w, h, yuv_fmts[yi], ybuf.ptr, ypitch, rgb_fmts[ri], rbuf.ptr, rpitch));
                        CHECK(guard_buf_check_poison(&ybuf));
                        CHECK(guard_buf_check_poison(&rbuf));
                        if (SDL_memcmp(rbuf.ptr, ref_rgb.ptr, rsize) != 0) {
                            CHECK(!"YUV->RGB mismatch between SIMD and scalar");
                            printf("  tier=%s yuv=%llu rgb=%llu w=%d h=%d edge=%d\n",
                                   tiers[ti].name, (unsigned long long)yi, (unsigned long long)ri, w, h, (int)edge);
                        }

                        guard_buf_free(&ybuf);
                        guard_buf_free(&rbuf);
                    }
                }

                guard_buf_free(&ref_yuv);
                guard_buf_free(&ref_rgb);
            }
        }
    }

    set_simd_mask("");
}

/* ------------------------------------------------------------------------- */
/* Case 5: Audio Conversion & Resampling (Guard-Paged + Cross-Process Diff)  */
/* ------------------------------------------------------------------------- */

static Uint8 *run_audio_simd_vectors(size_t *out_len)
{
    static const SDL_AudioFormat fmts[] = {
        SDL_AUDIO_S8,
        SDL_AUDIO_U8,
        SDL_AUDIO_S16LE,
        SDL_AUDIO_S16BE,
        SDL_AUDIO_S32LE,
        SDL_AUDIO_S32BE,
        SDL_AUDIO_F32LE,
        SDL_AUDIO_F32BE
    };
    static const int sample_counts[] = { 1, 3, 7, 15, 16, 17, 31, 33, 65, 131 };

    SDL_IOStream *acc = SDL_IOFromDynamicMem();
    REQUIRE(acc != NULL);

    /* A. Integer & byte-swap formats -> F32 and back on guard-paged buffers */
    for (size_t fi = 0; fi < SDL_arraysize(fmts); ++fi) {
        const size_t bps = (size_t)SDL_AUDIO_BYTESIZE(fmts[fi]);
        for (size_t ci = 0; ci < SDL_arraysize(sample_counts); ++ci) {
            const int n = sample_counts[ci];
            const size_t src_bytes = (size_t)n * bps;

            for (int pass = 0; pass < 2; ++pass) {
                const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                const size_t align = (pass == 0) ? 0u : ((fi * 7u + ci * 11u) % 64u);

                GuardBuf sbuf;
                guard_buf_alloc(&sbuf, src_bytes, edge, align, 0xA5);

                if (SDL_AUDIO_ISFLOAT(fmts[fi])) {
                    /* Include subnormals, signed zero, normal, clipping, and infinities */
                    static const float edge_vals[] = {
                        0.0f, -0.0f, 1e-40f, -1e-40f, 1e-7f, -1e-7f,
                        0.25f, -0.25f, 0.5f, -0.5f, 0.9999999f, -0.9999999f,
                        1.0f, -1.0f, 2.5f, -2.5f
                    };
                    for (int k = 0; k < n; ++k) {
                        const float v = edge_vals[(k + (int)ci) % (int)SDL_arraysize(edge_vals)];
                        Uint32 bits = 0;
                        SDL_memcpy(&bits, &v, 4u);
                        if (SDL_AUDIO_ISBIGENDIAN(fmts[fi])) {
                            bits = SDL_Swap32(bits);
                        }
                        SDL_memcpy(sbuf.ptr + (size_t)k * 4u, &bits, 4u);
                    }
                } else {
                    fill_pattern(sbuf.ptr, src_bytes, (Uint64)(fi * 257 + ci * 29 + 1));
                }

                SDL_AudioSpec src_spec = { fmts[fi], 1, 48000 };
                SDL_AudioSpec f32_spec = { SDL_AUDIO_F32, 1, 48000 };
                Uint8 *f32_out = NULL;
                int f32_len = 0;
                REQUIRE(SDL_ConvertAudioSamples(&src_spec, sbuf.ptr, (int)src_bytes, &f32_spec, &f32_out, &f32_len));
                CHECK(guard_buf_check_poison(&sbuf));
                REQUIRE(f32_out != NULL && f32_len == n * 4);

                /* Record deterministic output bytes only once (pass 0) for differential comparison */
                if (pass == 0) {
                    REQUIRE(SDL_WriteIO(acc, f32_out, (size_t)f32_len) == (size_t)f32_len);
                }

                /* Convert F32 back to target format using a guard-paged F32 input */
                GuardBuf fbuf;
                guard_buf_alloc(&fbuf, (size_t)f32_len, edge, (align + 5u) % 64u, 0x5A);
                SDL_memcpy(fbuf.ptr, f32_out, (size_t)f32_len);
                Uint8 *back_out = NULL;
                int back_len = 0;
                REQUIRE(SDL_ConvertAudioSamples(&f32_spec, fbuf.ptr, f32_len, &src_spec, &back_out, &back_len));
                CHECK(guard_buf_check_poison(&fbuf));
                REQUIRE(back_out != NULL && back_len == (int)src_bytes);

                if (pass == 0) {
                    REQUIRE(SDL_WriteIO(acc, back_out, (size_t)back_len) == (size_t)back_len);
                }

                SDL_free(f32_out);
                SDL_free(back_out);
                guard_buf_free(&fbuf);
                guard_buf_free(&sbuf);
            }
        }
    }

    /* B. Extreme NaN / Infinity safety pass (verify no guard-page fault or UB) */
    {
        GuardBuf fbuf;
        const int n = 37;
        guard_buf_alloc(&fbuf, (size_t)n * sizeof(float), GUARD_EDGE_RIGHT, 0, 0xA5);
        float *fp = (float *)fbuf.ptr;
        for (int i = 0; i < n; ++i) {
            Uint32 bits = 0;
            switch (i % 6) {
            case 0: bits = 0x7FC00000u; break; /* qNaN */
            case 1: bits = 0x7F800000u; break; /* +Inf */
            case 2: bits = 0xFF800000u; break; /* -Inf */
            case 3: bits = 0x00000001u; break; /* min +subnormal */
            case 4: bits = 0x80000001u; break; /* min -subnormal */
            default: bits = 0x80000000u; break; /* -0.0f */
            }
            SDL_memcpy(&fp[i], &bits, 4u);
        }
        SDL_AudioSpec f32_spec = { SDL_AUDIO_F32, 1, 48000 };
        for (size_t fi = 0; fi < SDL_arraysize(fmts); ++fi) {
            SDL_AudioSpec dst_spec = { fmts[fi], 1, 48000 };
            Uint8 *out = NULL;
            int out_bytes = 0;
            REQUIRE(SDL_ConvertAudioSamples(&f32_spec, fbuf.ptr, (int)fbuf.size, &dst_spec, &out, &out_bytes));
            CHECK(guard_buf_check_poison(&fbuf));
            SDL_free(out);
        }
        guard_buf_free(&fbuf);
    }

    /* C. Resampler across odd channel counts & rates on guard-paged I/O buffers */
    {
        static const int rates[][2] = { { 44100, 48000 }, { 48000, 44100 }, { 22050, 48000 } };
        static const int channels[] = { 1, 2, 4, 6 };

        for (size_t ri = 0; ri < SDL_arraysize(rates); ++ri) {
            for (size_t ci = 0; ci < SDL_arraysize(channels); ++ci) {
                const int ch = channels[ci];
                const int in_frames = 97;
                const size_t in_bytes = (size_t)in_frames * (size_t)ch * sizeof(float);

                GuardBuf in_gb;
                guard_buf_alloc(&in_gb, in_bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
                float *in_f = (float *)in_gb.ptr;
                for (int i = 0; i < in_frames * ch; ++i) {
                    in_f[i] = SDL_sinf((float)i * 0.137f) * 0.8f;
                }

                SDL_AudioSpec src_spec = { SDL_AUDIO_F32, ch, rates[ri][0] };
                SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, ch, rates[ri][1] };
                SDL_AudioStream *stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
                REQUIRE(stream != NULL);
                REQUIRE(SDL_PutAudioStreamData(stream, in_gb.ptr, (int)in_bytes));
                REQUIRE(SDL_FlushAudioStream(stream));
                CHECK(guard_buf_check_poison(&in_gb));

                const int avail = SDL_GetAudioStreamAvailable(stream);
                REQUIRE(avail > 0);
                GuardBuf out_gb;
                guard_buf_alloc(&out_gb, (size_t)avail, GUARD_EDGE_RIGHT, 0, 0x5A);
                const int got = SDL_GetAudioStreamData(stream, out_gb.ptr, avail);
                CHECK_INT(got, avail);
                CHECK(guard_buf_check_poison(&out_gb));

                /* Write length prefix + resampled float frames for differential comparison */
                const Uint32 ulen = (Uint32)got;
                REQUIRE(SDL_WriteIO(acc, &ulen, sizeof(ulen)) == sizeof(ulen));
                REQUIRE(SDL_WriteIO(acc, out_gb.ptr, (size_t)got) == (size_t)got);

                SDL_DestroyAudioStream(stream);
                guard_buf_free(&out_gb);
                guard_buf_free(&in_gb);
            }
        }
    }

    const Sint64 total = SDL_TellIO(acc);
    REQUIRE(total > 0);
    Uint8 *res = (Uint8 *)SDL_malloc((size_t)total);
    REQUIRE(res != NULL);
    REQUIRE(SDL_SeekIO(acc, 0, SDL_IO_SEEK_SET) == 0);
    REQUIRE(SDL_ReadIO(acc, res, (size_t)total) == (size_t)total);
    SDL_CloseIO(acc);

    *out_len = (size_t)total;
    return res;
}

static bool spawn_audio_worker(const char *mask, const char *out_path)
{
    const char *args[4];
    args[0] = g_self_exe;
    args[1] = "--audio-worker";
    args[2] = out_path;
    args[3] = NULL;

    SDL_Environment *env = SDL_CreateEnvironment(true);
    if (!env) {
        return false;
    }
    SDL_SetEnvironmentVariable(env, "SDL_CPU_FEATURE_MASK", mask, true);
    SDL_SetEnvironmentVariable(env, "SDL_AUDIO_DRIVER", "dummy", true);
    SDL_SetEnvironmentVariable(env, "SDL_AUDIODRIVER", "dummy", true);

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);

    SDL_Process *proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    if (proc) {
        int exitcode = -1;
        const bool waited = SDL_WaitProcess(proc, true, &exitcode);
        SDL_DestroyProcess(proc);
        if (waited && (exitcode != 127)) {
            return (exitcode == 0);
        }
    }

#ifndef SDL_PLATFORM_WINDOWS
    /* Fallback for cross-architecture user-mode emulators (e.g. qemu-aarch64 without
     * binfmt_misc) where execve(g_self_exe) fails with ENOEXEC: fork() before audio init
     * yields a clean single-threaded child process for scalar reference generation. */
    {
        fflush(NULL);
        const pid_t pid = fork();
        if (pid == 0) {
            const int before = regression_failures;
            SDL_SetHintWithPriority(SDL_HINT_CPU_FEATURE_MASK, mask ? mask : "", SDL_HINT_OVERRIDE);
            SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
            SDL_QuitCPUInfo();
            size_t len = 0;
            Uint8 *buf = run_audio_simd_vectors(&len);
            const bool ok = (regression_failures == before && buf != NULL && len > 0 && SDL_SaveFile(out_path, buf, len));
            SDL_free(buf);
            fflush(NULL);
            _exit(ok ? 0 : 1);
        }
        if (pid > 0) {
            int status = 0;
            while (waitpid(pid, &status, 0) < 0) {
                if (errno != EINTR) {
                    return false;
                }
            }
            return WIFEXITED(status) && (WEXITSTATUS(status) == 0);
        }
    }
#endif
    return false;
}

static void audio_convert_and_resample_guard_pages(void)
{
    REQUIRE(g_self_exe != NULL);

    char *tmpdir = SDL_CreateTempDirectory();
    REQUIRE(tmpdir != NULL);

    char ref_path[1024];
    SDL_snprintf(ref_path, sizeof(ref_path), "%s/audio_scalar.bin", tmpdir);
    REQUIRE(spawn_audio_worker("-all", ref_path));

    size_t ref_len = 0;
    Uint8 *ref_data = (Uint8 *)SDL_LoadFile(ref_path, &ref_len);
    REQUIRE(ref_data != NULL && ref_len > 0);

    /* Run current process with full host SIMD (SSE/SSE2/SSSE3/NEON) */
    size_t simd_len = 0;
    Uint8 *simd_data = run_audio_simd_vectors(&simd_len);
    REQUIRE(simd_data != NULL);
    CHECK_INT(simd_len, ref_len);

    if (simd_len == ref_len) {
        /* Compute exact split point between Part A (exact bit-for-bit) and Part C (resampler float tolerance) */
        static const SDL_AudioFormat fmts[] = {
            SDL_AUDIO_S8, SDL_AUDIO_U8, SDL_AUDIO_S16LE, SDL_AUDIO_S16BE,
            SDL_AUDIO_S32LE, SDL_AUDIO_S32BE, SDL_AUDIO_F32LE, SDL_AUDIO_F32BE
        };
        static const int sample_counts[] = { 1, 3, 7, 15, 16, 17, 31, 33, 65, 131 };
        size_t part_a_bytes = 0;
        for (size_t fi = 0; fi < SDL_arraysize(fmts); ++fi) {
            const size_t bps = (size_t)SDL_AUDIO_BYTESIZE(fmts[fi]);
            for (size_t ci = 0; ci < SDL_arraysize(sample_counts); ++ci) {
                part_a_bytes += (size_t)sample_counts[ci] * 4u + (size_t)sample_counts[ci] * bps;
            }
        }
        REQUIRE(part_a_bytes < ref_len);

        /* Part A: Type conversions & byte swaps must be bit-for-bit identical */
        CHECK(SDL_memcmp(simd_data, ref_data, part_a_bytes) == 0);

        /* Part C: Resampled float streams must match within tight 1e-5f tolerance */
        size_t pos = part_a_bytes;
        float max_err = 0.0f;
        while (pos + 4u <= ref_len) {
            Uint32 rlen = 0, slen = 0;
            SDL_memcpy(&rlen, ref_data + pos, 4u);
            SDL_memcpy(&slen, simd_data + pos, 4u);
            CHECK_INT(slen, rlen);
            pos += 4u;
            REQUIRE(pos + rlen <= ref_len);
            const size_t nfloats = rlen / 4u;
            for (size_t k = 0; k < nfloats; ++k) {
                float rf = 0.0f, sf = 0.0f;
                SDL_memcpy(&rf, ref_data + pos + k * 4u, 4u);
                SDL_memcpy(&sf, simd_data + pos + k * 4u, 4u);
                const float err = SDL_fabsf(sf - rf);
                if (err > max_err) {
                    max_err = err;
                }
            }
            pos += rlen;
        }
        CHECK(max_err <= 1e-5f);
    }

    SDL_free(simd_data);
    SDL_free(ref_data);
    (void)SDL_RemovePath(tmpdir);
    SDL_free(tmpdir);
}

/* ------------------------------------------------------------------------- */
/* Case 6: CRC16, CRC32, Murmur3 Guard-Paged Verification (0..63 Align)      */
/* ------------------------------------------------------------------------- */

static Uint32 ref_crc32_bitbybit(Uint32 crc, const Uint8 *data, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (Uint32)data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

static void checksum_and_hash_guard_pages(void)
{
    static const size_t lens[] = { 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 129, 257 };

    for (size_t align = 0; align < 64u; ++align) {
        const size_t len = lens[align % SDL_arraysize(lens)];
        const GuardEdge edge = (align & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT;

        GuardBuf gb;
        guard_buf_alloc(&gb, len, edge, align, 0xA5);
        fill_pattern(gb.ptr, len, (Uint64)(align * 73 + 17));

        const Uint32 got_crc32 = SDL_crc32(0u, gb.ptr, len);
        const Uint32 exp_crc32 = ref_crc32_bitbybit(0u, gb.ptr, len);
        CHECK_INT(got_crc32, exp_crc32);

        /* Verify chunked incremental CRC32 & CRC16 match single-shot */
        if (len >= 2u) {
            const size_t split = len / 2u;
            const Uint32 inc32 = SDL_crc32(SDL_crc32(0u, gb.ptr, split), gb.ptr + split, len - split);
            CHECK_INT(inc32, got_crc32);

            const Uint16 full16 = SDL_crc16(0u, gb.ptr, len);
            const Uint16 inc16 = SDL_crc16(SDL_crc16(0u, gb.ptr, split), gb.ptr + split, len - split);
            CHECK_INT(inc16, full16);
        }

        /* Verify Murmur3 produces identical output across LEFT/RIGHT guard pages & alignments */
        const Uint32 m1 = SDL_murmur3_32(gb.ptr, len, 0x9E3779B9u);
        GuardBuf gb2;
        guard_buf_alloc(&gb2, len, (edge == GUARD_EDGE_LEFT) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT, (align + 19u) % 64u, 0x5A);
        if (len > 0) {
            SDL_memcpy(gb2.ptr, gb.ptr, len);
        }
        const Uint32 m2 = SDL_murmur3_32(gb2.ptr, len, 0x9E3779B9u);
        CHECK_INT(m2, m1);

        CHECK(guard_buf_check_poison(&gb));
        CHECK(guard_buf_check_poison(&gb2));
        guard_buf_free(&gb2);
        guard_buf_free(&gb);
    }
}

/* ------------------------------------------------------------------------- */
/* Case 7: Multi-ISA Runtime SIMD Dispatch Kernels (#295 Guard-Paged Diff)   */
/* ------------------------------------------------------------------------- */

static void simd_dispatch_kernels_guard_pages(void)
{
    static const size_t counts[] = { 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 97, 131 };
    static const Uint8 swizzle_maps[][4] = {
        { 2, 1, 0, 3 }, /* RGBA <-> BGRA */
        { 3, 2, 1, 0 }, /* RGBA <-> ABGR */
        { 1, 2, 3, 0 }, /* ARGB <-> RGBA */
        { 0, 1, 2, 3 }  /* identity */
    };

    /* Verify new CPU feature APIs & backend name respond to SDL_HINT_CPU_FEATURE_MASK */
    set_simd_mask("-all");
    CHECK(!SDL_HasAVX512BW());
    CHECK(!SDL_HasAVX512VL());
    CHECK(!SDL_HasAVX512VBMI());
    CHECK(!SDL_HasAVX10());
    CHECK(!SDL_HasARMSME());
    CHECK(!SDL_HasRISCVRVV());
    CHECK(SDL_strcmp(SDL_GetSIMDDispatchBackend(), "Scalar") == 0);

    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));
    REQUIRE(num_tiers > 0);

    for (size_t ci = 0; ci < SDL_arraysize(counts); ++ci) {
        const size_t n = counts[ci];

        /* 1. Swizzle RGBA32 (guard-paged LEFT unaligned 0..63 + RIGHT flush, plus in-place!) */
        for (size_t mi = 0; mi < SDL_arraysize(swizzle_maps); ++mi) {
            const size_t bytes = n * 4u;
            GuardBuf ref_src, ref_dst;
            guard_buf_alloc(&ref_src, bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_dst, bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
            fill_pattern(ref_src.ptr, bytes, (Uint64)(ci * 131 + mi * 17 + 1));

            set_simd_mask("-all");
            SDL_SIMDDispatch_SwizzleRGBA32(ref_dst.ptr, ref_src.ptr, n, swizzle_maps[mi]);
            CHECK(guard_buf_check_poison(&ref_src));
            CHECK(guard_buf_check_poison(&ref_dst));

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((ci * 7u + mi * 13u + ti * 5u) % 64u);
                    GuardBuf sbuf, dbuf;
                    guard_buf_alloc(&sbuf, bytes, edge, align, 0xA5);
                    guard_buf_alloc(&dbuf, bytes, edge, (align + 3u) % 64u, 0x5A);
                    if (bytes > 0) {
                        SDL_memcpy(sbuf.ptr, ref_src.ptr, bytes);
                    }
                    SDL_SIMDDispatch_SwizzleRGBA32(dbuf.ptr, sbuf.ptr, n, swizzle_maps[mi]);
                    CHECK(guard_buf_check_poison(&sbuf));
                    CHECK(guard_buf_check_poison(&dbuf));
                    if (bytes > 0) {
                        CHECK(SDL_memcmp(dbuf.ptr, ref_dst.ptr, bytes) == 0);
                    }
                    /* In-place swizzle check */
                    SDL_SIMDDispatch_SwizzleRGBA32(sbuf.ptr, sbuf.ptr, n, swizzle_maps[mi]);
                    CHECK(guard_buf_check_poison(&sbuf));
                    if (bytes > 0) {
                        CHECK(SDL_memcmp(sbuf.ptr, ref_dst.ptr, bytes) == 0);
                    }
                    guard_buf_free(&sbuf);
                    guard_buf_free(&dbuf);
                }
            }
            guard_buf_free(&ref_src);
            guard_buf_free(&ref_dst);
        }

        /* 2. ColorKey Copy 32-bit (with 1/3 pixels matching key) */
        {
            const size_t bytes = n * 4u;
            const Uint32 key = 0x00123456u;
            const Uint32 mask = 0x00FFFFFFu;
            GuardBuf ref_src, ref_dst, init_dst;
            guard_buf_alloc(&ref_src, bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_dst, bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
            guard_buf_alloc(&init_dst, bytes, GUARD_EDGE_RIGHT, 0, 0x3C);
            fill_pattern(ref_src.ptr, bytes, (Uint64)(ci * 97 + 3));
            fill_pattern(init_dst.ptr, bytes, (Uint64)(ci * 193 + 7));
            for (size_t i = 0; i < n; i += 3u) {
                const Uint32 keyed = ((Uint32)(i & 0xFFu) << 24) | key;
                SDL_memcpy(ref_src.ptr + i * 4u, &keyed, 4u);
            }
            if (bytes > 0) {
                SDL_memcpy(ref_dst.ptr, init_dst.ptr, bytes);
            }

            set_simd_mask("-all");
            SDL_SIMDDispatch_ColorKeyCopy32((Uint32 *)(void *)ref_dst.ptr, (const Uint32 *)(const void *)ref_src.ptr, n, key, mask);
            CHECK(guard_buf_check_poison(&ref_src));
            CHECK(guard_buf_check_poison(&ref_dst));

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((ci * 11u + ti * 3u) % 64u);
                    GuardBuf sbuf, dbuf;
                    guard_buf_alloc(&sbuf, bytes, edge, align, 0xA5);
                    guard_buf_alloc(&dbuf, bytes, edge, (align + 5u) % 64u, 0x5A);
                    if (bytes > 0) {
                        SDL_memcpy(sbuf.ptr, ref_src.ptr, bytes);
                        SDL_memcpy(dbuf.ptr, init_dst.ptr, bytes);
                    }
                    SDL_SIMDDispatch_ColorKeyCopy32((Uint32 *)(void *)dbuf.ptr, (const Uint32 *)(const void *)sbuf.ptr, n, key, mask);
                    CHECK(guard_buf_check_poison(&sbuf));
                    CHECK(guard_buf_check_poison(&dbuf));
                    if (bytes > 0) {
                        CHECK(SDL_memcmp(dbuf.ptr, ref_dst.ptr, bytes) == 0);
                    }
                    guard_buf_free(&sbuf);
                    guard_buf_free(&dbuf);
                }
            }
            guard_buf_free(&ref_src);
            guard_buf_free(&ref_dst);
            guard_buf_free(&init_dst);
        }

        /* 3. YUV420p -> RGBA32 Row (exact bit-for-bit across all widths, including odd widths!) */
        if (n > 0) {
            const size_t uv_len = (n + 1u) / 2u;
            const size_t rgba_len = n * 4u;
            GuardBuf ref_y, ref_u, ref_v, ref_out;
            guard_buf_alloc(&ref_y, n, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_u, uv_len, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_v, uv_len, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_out, rgba_len, GUARD_EDGE_RIGHT, 0, 0x5A);
            fill_pattern(ref_y.ptr, n, (Uint64)(ci * 41 + 11));
            fill_pattern(ref_u.ptr, uv_len, (Uint64)(ci * 43 + 13));
            fill_pattern(ref_v.ptr, uv_len, (Uint64)(ci * 47 + 17));

            set_simd_mask("-all");
            SDL_SIMDDispatch_YUV420ToRGBA32Row(ref_out.ptr, ref_y.ptr, ref_u.ptr, ref_v.ptr, n);
            CHECK(guard_buf_check_poison(&ref_y));
            CHECK(guard_buf_check_poison(&ref_u));
            CHECK(guard_buf_check_poison(&ref_v));
            CHECK(guard_buf_check_poison(&ref_out));

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((ci * 5u + ti * 7u) % 64u);
                    GuardBuf yb, ub, vb, ob;
                    guard_buf_alloc(&yb, n, edge, align, 0xA5);
                    guard_buf_alloc(&ub, uv_len, edge, (align + 1u) % 64u, 0xA5);
                    guard_buf_alloc(&vb, uv_len, edge, (align + 2u) % 64u, 0xA5);
                    guard_buf_alloc(&ob, rgba_len, edge, (align + 3u) % 64u, 0x5A);
                    SDL_memcpy(yb.ptr, ref_y.ptr, n);
                    SDL_memcpy(ub.ptr, ref_u.ptr, uv_len);
                    SDL_memcpy(vb.ptr, ref_v.ptr, uv_len);
                    SDL_SIMDDispatch_YUV420ToRGBA32Row(ob.ptr, yb.ptr, ub.ptr, vb.ptr, n);
                    CHECK(guard_buf_check_poison(&yb));
                    CHECK(guard_buf_check_poison(&ub));
                    CHECK(guard_buf_check_poison(&vb));
                    CHECK(guard_buf_check_poison(&ob));
                    CHECK(SDL_memcmp(ob.ptr, ref_out.ptr, rgba_len) == 0);
                    guard_buf_free(&yb);
                    guard_buf_free(&ub);
                    guard_buf_free(&vb);
                    guard_buf_free(&ob);
                }
            }
            guard_buf_free(&ref_y);
            guard_buf_free(&ref_u);
            guard_buf_free(&ref_v);
            guard_buf_free(&ref_out);
        }

        /* 4. Audio F32 -> S16 (including NaN, +/-Inf, subnormals, +/-1.0, clipping) */
        {
            const size_t in_bytes = n * sizeof(float);
            const size_t out_bytes = n * sizeof(Sint16);
            GuardBuf ref_in, ref_out;
            guard_buf_alloc(&ref_in, in_bytes, GUARD_EDGE_RIGHT, 0, 0xA5);
            guard_buf_alloc(&ref_out, out_bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
            static const Uint32 special_bits[] = {
                0x00000000u, /* +0.0f */
                0x80000000u, /* -0.0f */
                0x7FC00000u, /* qNaN */
                0x7F800000u, /* +Inf */
                0xFF800000u, /* -Inf */
                0x00000001u, /* min +subnormal */
                0x80000001u, /* min -subnormal */
                0x3F800000u, /* +1.0f */
                0xBF800000u, /* -1.0f */
                0x40400000u, /* +3.0f */
                0xC0400000u, /* -3.0f */
                0x3F000000u, /* +0.5f */
                0xBF000000u, /* -0.5f */
                0x3E800000u  /* +0.25f */
            };
            for (size_t i = 0; i < n; ++i) {
                const Uint32 bits = special_bits[(i + ci) % SDL_arraysize(special_bits)];
                SDL_memcpy(ref_in.ptr + i * sizeof(float), &bits, sizeof(float));
            }

            set_simd_mask("-all");
            SDL_SIMDDispatch_AudioF32ToS16((Sint16 *)(void *)ref_out.ptr, (const float *)(const void *)ref_in.ptr, n);
            CHECK(guard_buf_check_poison(&ref_in));
            CHECK(guard_buf_check_poison(&ref_out));

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((ci * 3u + ti * 11u) % 64u);
                    GuardBuf ib, ob;
                    guard_buf_alloc(&ib, in_bytes, edge, align, 0xA5);
                    guard_buf_alloc(&ob, out_bytes, edge, (align + 1u) % 64u, 0x5A);
                    if (in_bytes > 0) {
                        SDL_memcpy(ib.ptr, ref_in.ptr, in_bytes);
                    }
                    SDL_SIMDDispatch_AudioF32ToS16((Sint16 *)(void *)ob.ptr, (const float *)(const void *)ib.ptr, n);
                    CHECK(guard_buf_check_poison(&ib));
                    CHECK(guard_buf_check_poison(&ob));
                    if (out_bytes > 0) {
                        CHECK(SDL_memcmp(ob.ptr, ref_out.ptr, out_bytes) == 0);
                    }
                    guard_buf_free(&ib);
                    guard_buf_free(&ob);
                }
            }
            guard_buf_free(&ref_in);
            guard_buf_free(&ref_out);
        }

        /* 5. Memset4 & Slicing-by-8 CRC32 differential across all tiers */
        {
            const size_t bytes = n * 4u;
            const Uint32 pat = 0xA55A1234u ^ (Uint32)(ci * 0x01010101u);
            GuardBuf ref_buf;
            guard_buf_alloc(&ref_buf, bytes, GUARD_EDGE_RIGHT, 0, 0x5A);
            set_simd_mask("-all");
            SDL_memset4(ref_buf.ptr, pat, n);
            const Uint32 exp_crc = ref_crc32_bitbybit(0u, ref_buf.ptr, bytes);
            CHECK_INT(SDL_crc32(0u, ref_buf.ptr, bytes), exp_crc);

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                for (int pass = 0; pass < 2; ++pass) {
                    const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                    const size_t align = (pass == 0) ? 0u : ((ci * 7u + ti * 3u + 1u) % 64u);
                    GuardBuf db;
                    guard_buf_alloc(&db, bytes, edge, align, 0x5A);
                    SDL_SIMDDispatch_Memset4((Uint32 *)(void *)db.ptr, pat, n);
                    CHECK(guard_buf_check_poison(&db));
                    if (bytes > 0) {
                        CHECK(SDL_memcmp(db.ptr, ref_buf.ptr, bytes) == 0);
                    }
                    CHECK_INT(SDL_crc32(0u, db.ptr, bytes), exp_crc);
                    /* Also verify public SDL_memset4 wrapper on aligned & unaligned addresses */
                    if (bytes > 0) {
                        SDL_memset(db.ptr, 0, bytes);
                    }
                    SDL_memset4(db.ptr, pat, n);
                    CHECK(guard_buf_check_poison(&db));
                    if (bytes > 0) {
                        CHECK(SDL_memcmp(db.ptr, ref_buf.ptr, bytes) == 0);
                    }
                    guard_buf_free(&db);
                }
            }
            guard_buf_free(&ref_buf);
        }
    }

    set_simd_mask("");
}

static int SDLCALL cmp_i32_intmin(const void *a, const void *b)
{
    const Sint32 va = *(const Sint32 *)a;
    const Sint32 vb = *(const Sint32 *)b;
    if (va < vb) {
        return SDL_MIN_SINT32;
    }
    if (va > vb) {
        return SDL_MAX_SINT32;
    }
    return 0;
}

static int SDLCALL cmp_u64(const void *a, const void *b)
{
    const Uint64 va = *(const Uint64 *)a;
    const Uint64 vb = *(const Uint64 *)b;
    return (va < vb) ? -1 : ((va > vb) ? 1 : 0);
}

typedef struct Odd12
{
    Uint32 key;
    Uint32 tag;
    Uint32 aux;
} Odd12;

static int SDLCALL cmp_odd12(const void *a, const void *b)
{
    const Odd12 *pa = (const Odd12 *)a;
    const Odd12 *pb = (const Odd12 *)b;
    return (pa->key < pb->key) ? -1 : ((pa->key > pb->key) ? 1 : 0);
}

static void stretch_linear_and_qsort_differential(void)
{
    /* Part A: Guard-paged differential test of SDL_BlitSurfaceScaled(LINEAR) across all SIMD tiers (incl. AVX2 & 2x fast path) */
    static const struct
    {
        int sw, sh, dw, dh;
    } cases_wh[] = {
        { 1, 1, 2, 2 },
        { 3, 3, 6, 6 },
        { 7, 5, 14, 10 },
        { 16, 8, 32, 16 },
        { 33, 17, 66, 34 },
        { 64, 32, 128, 64 },
        { 17, 13, 29, 21 },
        { 63, 31, 97, 45 },
        { 97, 45, 31, 19 },
        { 65, 19, 17, 11 },
        { 63, 5, 97, 5 },
        { 2560, 4, 3072, 4 },
        { 4100, 3, 4200, 5 }
    };

    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));
    REQUIRE(num_tiers > 0);

    for (size_t ci = 0; ci < SDL_arraysize(cases_wh); ++ci) {
        const int sw = cases_wh[ci].sw;
        const int sh = cases_wh[ci].sh;
        const int dw = cases_wh[ci].dw;
        const int dh = cases_wh[ci].dh;
        const int spitch = sw * 4 + ((ci & 1u) ? 4 : 0);
        const int dpitch = dw * 4 + ((ci & 2u) ? 4 : 0);
        const size_t ssize = (size_t)spitch * (size_t)sh;
        const size_t dsize = (size_t)dpitch * (size_t)dh;

        GuardBuf ref_src, ref_dst;
        guard_buf_alloc(&ref_src, ssize, GUARD_EDGE_RIGHT, 0, 0xA5);
        guard_buf_alloc(&ref_dst, dsize, GUARD_EDGE_RIGHT, 0, 0x5A);
        fill_pattern(ref_src.ptr, ssize, (Uint64)(ci * 313 + 17));
        SDL_memset(ref_dst.ptr, 0x22, dsize);

        set_simd_mask("-all");
        SDL_Surface *rs = SDL_CreateSurfaceFrom(sw, sh, SDL_PIXELFORMAT_ARGB8888, ref_src.ptr, spitch);
        SDL_Surface *rd = SDL_CreateSurfaceFrom(dw, dh, SDL_PIXELFORMAT_ARGB8888, ref_dst.ptr, dpitch);
        REQUIRE(rs != NULL && rd != NULL);
        REQUIRE(SDL_SetSurfaceBlendMode(rs, SDL_BLENDMODE_NONE));
        REQUIRE(SDL_BlitSurfaceScaled(rs, NULL, rd, NULL, SDL_SCALEMODE_LINEAR));
        CHECK(guard_buf_check_poison(&ref_src));
        CHECK(guard_buf_check_poison(&ref_dst));
        SDL_DestroySurface(rs);
        SDL_DestroySurface(rd);

        for (size_t ti = 0; ti < num_tiers; ++ti) {
            set_simd_mask(tiers[ti].mask);
            for (int pass = 0; pass < 2; ++pass) {
                const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                const size_t align = (pass == 0) ? 0u : (((ci * 7u + ti * 3u) % 16u) * 4u);
                GuardBuf sb, db;
                guard_buf_alloc(&sb, ssize, edge, align, 0xA5);
                guard_buf_alloc(&db, dsize, edge, align, 0x5A);
                SDL_memcpy(sb.ptr, ref_src.ptr, ssize);
                SDL_memset(db.ptr, 0x22, dsize);

                SDL_Surface *ss = SDL_CreateSurfaceFrom(sw, sh, SDL_PIXELFORMAT_ARGB8888, sb.ptr, spitch);
                SDL_Surface *ds = SDL_CreateSurfaceFrom(dw, dh, SDL_PIXELFORMAT_ARGB8888, db.ptr, dpitch);
                REQUIRE(ss != NULL && ds != NULL);
                REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_NONE));
                REQUIRE(SDL_BlitSurfaceScaled(ss, NULL, ds, NULL, SDL_SCALEMODE_LINEAR));
                CHECK(guard_buf_check_poison(&sb));
                CHECK(guard_buf_check_poison(&db));

                int max_diff = 0;
                for (int y = 0; y < dh; ++y) {
                    const Uint8 *g = db.ptr + (size_t)y * (size_t)dpitch;
                    const Uint8 *e = ref_dst.ptr + (size_t)y * (size_t)dpitch;
                    for (int x = 0; x < dw * 4; ++x) {
                        const int d = SDL_abs((int)g[x] - (int)e[x]);
                        if (d > max_diff) {
                            max_diff = d;
                        }
                    }
                }
                CHECK(max_diff <= 1);

                SDL_DestroySurface(ss);
                SDL_DestroySurface(ds);
                guard_buf_free(&sb);
                guard_buf_free(&db);
            }
        }
        guard_buf_free(&ref_src);
        guard_buf_free(&ref_dst);
    }
    set_simd_mask("");

    /* Part B: SDL_qsort 4B (with INT_MIN comparator), 8B, and 12B across adversarial distributions */
    const size_t N = 2048u;
    Sint32 *a32 = (Sint32 *)SDL_malloc(N * sizeof(Sint32));
    Uint64 *a64 = (Uint64 *)SDL_malloc(N * sizeof(Uint64));
    Odd12 *a12 = (Odd12 *)SDL_malloc(N * sizeof(Odd12));
    REQUIRE(a32 != NULL && a64 != NULL && a12 != NULL);

    for (int pat = 0; pat < 5; ++pat) {
        Uint64 seed = 0x123456789ABCDEF0ULL ^ (Uint64)(pat * 997 + 1);
        for (size_t i = 0; i < N; ++i) {
            Sint32 v = 0;
            if (pat == 0) {
                v = (Sint32)i; /* already sorted */
            } else if (pat == 1) {
                v = (Sint32)(N - i); /* reverse sorted */
            } else if (pat == 2) {
                v = 42; /* all equal */
            } else if (pat == 3) {
                v = (i < N / 2u) ? (Sint32)i : (Sint32)(N - i); /* organ pipe */
            } else {
                v = (Sint32)(prng_next(&seed) & 0xFFFFFFFFu); /* random */
            }
            a32[i] = v;
            a64[i] = (Uint64)(Uint32)v ^ ((Uint64)(i & 7u) << 40);
            a12[i].key = (Uint32)v;
            a12[i].tag = (Uint32)(v ^ 0x5A5A5A5Au);
            a12[i].aux = (Uint32)(v + 17);
        }

        SDL_qsort(a32, N, sizeof(Sint32), cmp_i32_intmin);
        SDL_qsort(a64, N, sizeof(Uint64), cmp_u64);
        SDL_qsort(a12, N, sizeof(Odd12), cmp_odd12);

        for (size_t i = 1; i < N; ++i) {
            CHECK(a32[i - 1] <= a32[i]);
            CHECK(a64[i - 1] <= a64[i]);
            CHECK(a12[i - 1].key <= a12[i].key);
        }
        for (size_t i = 0; i < N; ++i) {
            CHECK_INT(a12[i].tag, a12[i].key ^ 0x5A5A5A5Au);
            CHECK_INT(a12[i].aux, a12[i].key + 17u);
        }
    }

    SDL_free(a32);
    SDL_free(a64);
    SDL_free(a12);
}

/* ------------------------------------------------------------------------- */
/* Case 9: Extended Memory & SIMD Kernels (VPCLMULQDQ, S8 CRC16, NT Stream,  */
/*         S16/F32 FMA Mixer, 24-bit Fill, 2x AVX2 Nearest, Partial Masks)   */
/* ------------------------------------------------------------------------- */

static Uint16 ref_crc16_bitbybit(Uint16 crc, const Uint8 *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        crc ^= (Uint16)data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (Uint16)((crc & 1u) ? ((crc >> 1) ^ 0xA001u) : (crc >> 1));
        }
    }
    return crc;
}

static void memory_simd_extended_guard_pages(void)
{
    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));
    REQUIRE(num_tiers > 0);

    /* 1. CRC32 across scalar, PCLMULQDQ (-vpclmulqdq), and VPCLMULQDQ (host default) */
    {
        static const size_t crc_lens[] = {
            0, 1, 7, 15, 16, 31, 32, 63, 64, 65, 127, 128, 129,
            143, 144, 159, 160, 255, 256, 257, 383, 384, 385, 513, 1025, 4099
        };
        static const char *crc_masks[] = { "-all", "-all,+sse2,+sse41", "-vpclmulqdq", "" };

        for (size_t li = 0; li < SDL_arraysize(crc_lens); ++li) {
            const size_t len = crc_lens[li];
            const size_t align = (li * 13u) % 64u;
            const GuardEdge edge = (li & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT;
            GuardBuf gb;
            guard_buf_alloc(&gb, len, edge, align, 0xA5);
            fill_pattern(gb.ptr, len, (Uint64)(li * 251 + 19));

            const Uint32 exp0 = ref_crc32_bitbybit(0u, gb.ptr, len);
            const Uint32 exp_seed = ref_crc32_bitbybit(0xCAFEBABEu, gb.ptr, len);
            const Uint16 exp16 = ref_crc16_bitbybit(0u, gb.ptr, len);
            const Uint16 exp16_seed = ref_crc16_bitbybit(0x5A3Cu, gb.ptr, len);

            CHECK_INT(SDL_crc16(0u, gb.ptr, len), exp16);
            CHECK_INT(SDL_crc16(0x5A3Cu, gb.ptr, len), exp16_seed);

            for (size_t mi = 0; mi < SDL_arraysize(crc_masks); ++mi) {
                set_simd_mask(crc_masks[mi]);
                CHECK_INT(SDL_crc32(0u, gb.ptr, len), exp0);
                CHECK_INT(SDL_crc32(0xCAFEBABEu, gb.ptr, len), exp_seed);
            }
            CHECK(guard_buf_check_poison(&gb));
            guard_buf_free(&gb);
        }
        set_simd_mask("");
    }

    /* 2. Unaligned SDL_memset2 / SDL_memset4 across SIMD tiers + >= 4 MiB NT streaming memset4 */
    {
        static const size_t counts[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 65, 131 };
        const Uint16 pat2 = 0xD1E2u;
        const Uint32 pat4 = 0x89ABCDEFu;
        for (size_t ci = 0; ci < SDL_arraysize(counts); ++ci) {
            const size_t n = counts[ci];
            const size_t align = (ci * 5u + 1u) % 64u;
            const GuardEdge edge = (ci & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT;
            GuardBuf gb2, gb4;
            guard_buf_alloc(&gb2, n * 2u, edge, align, 0xA5);
            guard_buf_alloc(&gb4, n * 4u, edge, align, 0x5A);

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                SDL_memset2(gb2.ptr, pat2, n);
                SDL_memset4(gb4.ptr, pat4, n);
                CHECK(guard_buf_check_poison(&gb2));
                CHECK(guard_buf_check_poison(&gb4));
                for (size_t k = 0; k < n; ++k) {
                    Uint16 v2 = 0;
                    Uint32 v4 = 0;
                    SDL_memcpy(&v2, gb2.ptr + k * 2u, 2u);
                    SDL_memcpy(&v4, gb4.ptr + k * 4u, 4u);
                    CHECK_INT(v2, pat2);
                    CHECK_INT(v4, pat4);
                }
            }
            guard_buf_free(&gb2);
            guard_buf_free(&gb4);
        }

        /* Large >= 16 MiB buffer exercises NT streaming path in simd_memset4_avx2/sse2 */
        const size_t big_dwords = (4u * 1024u * 1024u) + 19u;
        const size_t big_bytes = big_dwords * 4u;
        GuardBuf big_gb;
        guard_buf_alloc(&big_gb, big_bytes, GUARD_EDGE_RIGHT, 0u, 0x5A);
        set_simd_mask("");
        SDL_memset4(big_gb.ptr, 0x55AA33CCu, big_dwords);
        CHECK(guard_buf_check_poison(&big_gb));
        for (size_t k = 0; k < big_dwords; k += 4093u) {
            Uint32 v = 0;
            SDL_memcpy(&v, big_gb.ptr + k * 4u, 4u);
            CHECK_INT(v, 0x55AA33CCu);
        }
        {
            Uint32 v_last = 0;
            SDL_memcpy(&v_last, big_gb.ptr + (big_dwords - 1u) * 4u, 4u);
            CHECK_INT(v_last, 0x55AA33CCu);
        }
        guard_buf_free(&big_gb);
    }

    /* 3. Streaming copy >= 1 MiB at misaligned offsets on RIGHT/LEFT guard pages across tiers */
    {
        const size_t slen = (1024u * 1024u) + 73u;
        static const size_t dst_aligns[] = { 0u, 1u, 17u, 32u, 63u };
        GuardBuf ref_src;
        guard_buf_alloc(&ref_src, slen, GUARD_EDGE_RIGHT, 0u, 0xA5);
        fill_pattern(ref_src.ptr, slen, 0x9988776655ULL);

        for (size_t ai = 0; ai < SDL_arraysize(dst_aligns); ++ai) {
            const GuardEdge edge = (ai & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT;
            GuardBuf sb, db;
            guard_buf_alloc(&sb, slen, edge, (dst_aligns[ai] + 11u) % 64u, 0xA5);
            guard_buf_alloc(&db, slen, edge, dst_aligns[ai], 0x5A);
            SDL_memcpy(sb.ptr, ref_src.ptr, slen);

            for (size_t ti = 0; ti < num_tiers; ++ti) {
                set_simd_mask(tiers[ti].mask);
                SDL_memset(db.ptr, 0, slen);
                SDL_SIMDDispatch_StreamCopy(db.ptr, sb.ptr, slen);
                CHECK(guard_buf_check_poison(&sb));
                CHECK(guard_buf_check_poison(&db));
                CHECK(SDL_memcmp(db.ptr, ref_src.ptr, slen) == 0);
            }
            guard_buf_free(&sb);
            guard_buf_free(&db);
        }
        guard_buf_free(&ref_src);
        set_simd_mask("");
    }

    /* 4. SDL_MixAudio S16 (unit, scaled, negative, overdrive) & F32 (FMA vs AVX vs scalar) */
    {
        static const size_t mix_counts[] = { 1, 3, 7, 8, 15, 16, 17, 31, 32, 33, 65, 131 };
        static const float s16_vols[] = { 1.0f, 0.5f, -0.5f, 0.25f, 2.0f, 0.0f };
        static const float f32_vols[] = { 1.0f, 0.5f, -0.75f, 1.5f };

        for (size_t ci = 0; ci < SDL_arraysize(mix_counts); ++ci) {
            const size_t n = mix_counts[ci];
            const size_t s16_bytes = n * sizeof(Sint16);
            const size_t f32_bytes = n * sizeof(float);
            const size_t align = (ci * 7u + 1u) % 32u;

            /* S16 bit-exact differential across tiers */
            GuardBuf s16_src, s16_init, s16_ref, s16_got;
            guard_buf_alloc(&s16_src, s16_bytes, GUARD_EDGE_RIGHT, align, 0xA5);
            guard_buf_alloc(&s16_init, s16_bytes, GUARD_EDGE_RIGHT, align, 0x5A);
            guard_buf_alloc(&s16_ref, s16_bytes, GUARD_EDGE_RIGHT, 0u, 0x3C);
            guard_buf_alloc(&s16_got, s16_bytes, GUARD_EDGE_LEFT, align, 0xC3);
            fill_pattern(s16_src.ptr, s16_bytes, (Uint64)(ci * 41 + 3));
            fill_pattern(s16_init.ptr, s16_bytes, (Uint64)(ci * 83 + 9));

            for (size_t vi = 0; vi < SDL_arraysize(s16_vols); ++vi) {
                set_simd_mask("-all");
                SDL_memcpy(s16_ref.ptr, s16_init.ptr, s16_bytes);
                REQUIRE(SDL_MixAudio(s16_ref.ptr, s16_src.ptr, SDL_AUDIO_S16, (Uint32)s16_bytes, s16_vols[vi]));

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    SDL_memcpy(s16_got.ptr, s16_init.ptr, s16_bytes);
                    REQUIRE(SDL_MixAudio(s16_got.ptr, s16_src.ptr, SDL_AUDIO_S16, (Uint32)s16_bytes, s16_vols[vi]));
                    CHECK(guard_buf_check_poison(&s16_src));
                    CHECK(guard_buf_check_poison(&s16_got));
                    CHECK(SDL_memcmp(s16_got.ptr, s16_ref.ptr, s16_bytes) == 0);
                }
            }
            guard_buf_free(&s16_src);
            guard_buf_free(&s16_init);
            guard_buf_free(&s16_ref);
            guard_buf_free(&s16_got);

            /* F32 tight-tolerance differential across scalar, -fma3, and full host FMA */
            GuardBuf f32_src, f32_init, f32_ref, f32_got;
            guard_buf_alloc(&f32_src, f32_bytes, GUARD_EDGE_RIGHT, align, 0xA5);
            guard_buf_alloc(&f32_init, f32_bytes, GUARD_EDGE_RIGHT, align, 0x5A);
            guard_buf_alloc(&f32_ref, f32_bytes, GUARD_EDGE_RIGHT, 0u, 0x3C);
            guard_buf_alloc(&f32_got, f32_bytes, GUARD_EDGE_LEFT, align, 0xC3);
            for (size_t k = 0; k < n; ++k) {
                const float sv = ((float)((int)(k * 37u % 200u) - 100)) * 0.015f;
                const float dv = ((float)((int)(k * 53u % 200u) - 100)) * 0.012f;
                SDL_memcpy(f32_src.ptr + k * 4u, &sv, 4u);
                SDL_memcpy(f32_init.ptr + k * 4u, &dv, 4u);
            }
            for (size_t vi = 0; vi < SDL_arraysize(f32_vols); ++vi) {
                set_simd_mask("-all");
                SDL_memcpy(f32_ref.ptr, f32_init.ptr, f32_bytes);
                REQUIRE(SDL_MixAudio(f32_ref.ptr, f32_src.ptr, SDL_AUDIO_F32, (Uint32)f32_bytes, f32_vols[vi]));

                static const char *f32_masks[] = { "-fma3", "" };
                for (size_t mi = 0; mi < SDL_arraysize(f32_masks); ++mi) {
                    set_simd_mask(f32_masks[mi]);
                    SDL_memcpy(f32_got.ptr, f32_init.ptr, f32_bytes);
                    REQUIRE(SDL_MixAudio(f32_got.ptr, f32_src.ptr, SDL_AUDIO_F32, (Uint32)f32_bytes, f32_vols[vi]));
                    CHECK(guard_buf_check_poison(&f32_src));
                    CHECK(guard_buf_check_poison(&f32_got));
                    for (size_t k = 0; k < n; ++k) {
                        float rf = 0.0f, gf = 0.0f;
                        SDL_memcpy(&rf, f32_ref.ptr + k * 4u, 4u);
                        SDL_memcpy(&gf, f32_got.ptr + k * 4u, 4u);
                        CHECK(SDL_fabsf(gf - rf) <= 1e-6f);
                    }
                }
            }
            guard_buf_free(&f32_src);
            guard_buf_free(&f32_init);
            guard_buf_free(&f32_ref);
            guard_buf_free(&f32_got);
        }
        set_simd_mask("");
    }

    /* 5. 24-bit RGB fillrect, unaligned 2/4-bpp surface fill, 2x AVX2 nearest scale, & partial ISA mask */
    {
        static const int widths[] = { 1, 3, 4, 7, 8, 15, 16, 17, 31, 33, 65 };
        for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
            const int w = widths[wi];
            const int h = 5;
            const int pitch24 = w * 3 + ((wi & 1u) ? 5 : 0);
            GuardBuf gb24;
            guard_buf_alloc(&gb24, (size_t)pitch24 * (size_t)h, GUARD_EDGE_RIGHT, 0u, 0x5A);
            SDL_Surface *s24 = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB24, gb24.ptr, pitch24);
            REQUIRE(s24 != NULL);
            const Uint32 col = (wi & 2u) ? 0x00777777u : 0x00123456u;
            REQUIRE(SDL_FillSurfaceRect(s24, NULL, col));
            CHECK(guard_buf_check_poison(&gb24));
            for (int y = 0; y < h; ++y) {
                const Uint8 *row = gb24.ptr + (size_t)y * (size_t)pitch24;
                for (int x = 0; x < w; ++x) {
                    CHECK_INT(row[x * 3 + 0], (Uint8)(col & 0xFFu));
                    CHECK_INT(row[x * 3 + 1], (Uint8)((col >> 8) & 0xFFu));
                    CHECK_INT(row[x * 3 + 2], (Uint8)((col >> 16) & 0xFFu));
                }
            }
            SDL_DestroySurface(s24);
            guard_buf_free(&gb24);

            /* 2x nearest scale differential (scalar vs host AVX2/SSE2) */
            const int dw = w * 2;
            const int dh = h * 2;
            GuardBuf ns, nd_ref, nd_got;
            guard_buf_alloc(&ns, (size_t)w * (size_t)h * 4u, GUARD_EDGE_RIGHT, 0u, 0xA5);
            guard_buf_alloc(&nd_ref, (size_t)dw * (size_t)dh * 4u, GUARD_EDGE_RIGHT, 0u, 0x5A);
            guard_buf_alloc(&nd_got, (size_t)dw * (size_t)dh * 4u, GUARD_EDGE_LEFT, (wi % 16u) * 4u, 0x5A);
            fill_pattern(ns.ptr, (size_t)w * (size_t)h * 4u, (Uint64)(wi * 101 + 5));

            set_simd_mask("-all");
            SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, ns.ptr, w * 4);
            SDL_Surface *dr = SDL_CreateSurfaceFrom(dw, dh, SDL_PIXELFORMAT_ARGB8888, nd_ref.ptr, dw * 4);
            SDL_Surface *dg = SDL_CreateSurfaceFrom(dw, dh, SDL_PIXELFORMAT_ARGB8888, nd_got.ptr, dw * 4);
            REQUIRE(ss && dr && dg);
            REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_NONE));
            REQUIRE(SDL_BlitSurfaceScaled(ss, NULL, dr, NULL, SDL_SCALEMODE_NEAREST));

            set_simd_mask("");
            REQUIRE(SDL_BlitSurfaceScaled(ss, NULL, dg, NULL, SDL_SCALEMODE_NEAREST));
            CHECK(guard_buf_check_poison(&ns));
            CHECK(guard_buf_check_poison(&nd_got));
            CHECK(SDL_memcmp(nd_got.ptr, nd_ref.ptr, (size_t)dw * (size_t)dh * 4u) == 0);

            SDL_DestroySurface(ss);
            SDL_DestroySurface(dr);
            SDL_DestroySurface(dg);
            guard_buf_free(&ns);
            guard_buf_free(&nd_ref);
            guard_buf_free(&nd_got);
        }

        /* Partial ISA mask (-sse41,+avx2) must never fault on small-width (< 8) swizzle or alpha blits */
        set_simd_mask("-sse41,+avx2");
        SDL_Surface *s_small = SDL_CreateSurface(5, 4, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *d_small = SDL_CreateSurface(5, 4, SDL_PIXELFORMAT_BGRA8888);
        REQUIRE(s_small && d_small);
        SDL_memset(s_small->pixels, 0x80, (size_t)s_small->pitch * 4u);
        SDL_memset(d_small->pixels, 0x40, (size_t)d_small->pitch * 4u);
        REQUIRE(SDL_SetSurfaceBlendMode(s_small, SDL_BLENDMODE_NONE));
        REQUIRE(SDL_BlitSurface(s_small, NULL, d_small, NULL));
        REQUIRE(SDL_SetSurfaceBlendMode(s_small, SDL_BLENDMODE_BLEND));
        REQUIRE(SDL_BlitSurface(s_small, NULL, d_small, NULL));
        SDL_DestroySurface(s_small);
        SDL_DestroySurface(d_small);
        set_simd_mask("");
    }
}

/* ------------------------------------------------------------------------- */
/* Case 10: New Surface, Blit & YUV AVX2/SSE2 Kernels (Guard-Paged Diff)     */
/* ------------------------------------------------------------------------- */

static void surface_blit_yuv_new_simd_guard_pages(void)
{
    SimdTier tiers[12];
    const size_t num_tiers = discover_simd_tiers(tiers, SDL_arraysize(tiers));
    REQUIRE(num_tiers > 0);

    static const int widths[] = { 1, 2, 3, 7, 8, 15, 16, 17, 31, 32, 33, 64, 65 };

    /* 1. PremultiplySurfaceAlpha 8888 (all 4 alpha formats) */
    {
        static const SDL_PixelFormat pfmts[] = {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888,
            SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_BGRA8888
        };
        for (size_t fi = 0; fi < SDL_arraysize(pfmts); ++fi) {
            for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
                const int w = widths[wi], h = 3;
                const int pitch = w * 4 + ((wi & 1u) ? 4 : 0);
                const size_t bytes = (size_t)pitch * (size_t)h;
                GuardBuf orig, ref;
                guard_buf_alloc(&orig, bytes, GUARD_EDGE_RIGHT, 0u, 0xA5);
                guard_buf_alloc(&ref, bytes, GUARD_EDGE_RIGHT, 0u, 0x5A);
                fill_pattern(orig.ptr, bytes, (Uint64)(fi * 97 + wi * 13 + 5));
                SDL_memcpy(ref.ptr, orig.ptr, bytes);

                set_simd_mask("-all");
                SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, pfmts[fi], ref.ptr, pitch);
                REQUIRE(rs != NULL);
                REQUIRE(SDL_PremultiplySurfaceAlpha(rs, true));
                CHECK(guard_buf_check_poison(&ref));
                SDL_DestroySurface(rs);

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    for (int pass = 0; pass < 2; ++pass) {
                        const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                        const size_t align = (pass == 0) ? 0u : ((wi * 7u + fi * 3u + ti) % 64u);
                        GuardBuf gb;
                        guard_buf_alloc(&gb, bytes, edge, align, 0x5A);
                        SDL_memcpy(gb.ptr, orig.ptr, bytes);
                        SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, pfmts[fi], gb.ptr, pitch);
                        REQUIRE(s != NULL);
                        REQUIRE(SDL_PremultiplySurfaceAlpha(s, true));
                        CHECK(guard_buf_check_poison(&gb));
                        CHECK(SDL_memcmp(gb.ptr, ref.ptr, bytes) == 0);
                        SDL_DestroySurface(s);
                        guard_buf_free(&gb);
                    }
                }
                guard_buf_free(&orig);
                guard_buf_free(&ref);
            }
        }
    }

    /* 2. SDL_FlipSurface (H, V, H+V) across 1/2/3/4 bpp */
    {
        static const SDL_PixelFormat flip_fmts[] = {
            SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_RGB565,
            SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_ARGB8888
        };
        static const SDL_FlipMode flip_modes[] = {
            SDL_FLIP_HORIZONTAL, SDL_FLIP_VERTICAL, SDL_FLIP_HORIZONTAL_AND_VERTICAL
        };
        for (size_t fi = 0; fi < SDL_arraysize(flip_fmts); ++fi) {
            const int bpp = SDL_BYTESPERPIXEL(flip_fmts[fi]);
            for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
                const int w = widths[wi], h = 5;
                const int pitch = w * bpp + ((wi & 1u) ? 3 : 0);
                const size_t bytes = (size_t)pitch * (size_t)h;
                GuardBuf orig, ref;
                guard_buf_alloc(&orig, bytes, GUARD_EDGE_RIGHT, 0u, 0xA5);
                guard_buf_alloc(&ref, bytes, GUARD_EDGE_RIGHT, 0u, 0x5A);
                fill_pattern(orig.ptr, bytes, (Uint64)(fi * 131 + wi * 29 + 1));

                for (size_t mi = 0; mi < SDL_arraysize(flip_modes); ++mi) {
                    SDL_memcpy(ref.ptr, orig.ptr, bytes);
                    set_simd_mask("-all");
                    SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, flip_fmts[fi], ref.ptr, pitch);
                    REQUIRE(rs != NULL);
                    REQUIRE(SDL_FlipSurface(rs, flip_modes[mi]));
                    CHECK(guard_buf_check_poison(&ref));
                    SDL_DestroySurface(rs);

                    for (size_t ti = 0; ti < num_tiers; ++ti) {
                        set_simd_mask(tiers[ti].mask);
                        GuardBuf gb;
                        guard_buf_alloc(&gb, bytes, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 5u + mi * 7u) % 64u, 0x5A);
                        SDL_memcpy(gb.ptr, orig.ptr, bytes);
                        SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, flip_fmts[fi], gb.ptr, pitch);
                        REQUIRE(s != NULL);
                        REQUIRE(SDL_FlipSurface(s, flip_modes[mi]));
                        CHECK(guard_buf_check_poison(&gb));
                        CHECK(SDL_memcmp(gb.ptr, ref.ptr, bytes) == 0);
                        SDL_DestroySurface(s);
                        guard_buf_free(&gb);
                    }
                }
                guard_buf_free(&orig);
                guard_buf_free(&ref);
            }
        }
    }

    /* 3. New BlitA AVX2 kernels (SurfaceAlpha, PixelAlphaMod, Premul, Add, AddPremul, Mod, Mul) */
    {
        struct BlendCase {
            SDL_PixelFormat sfmt;
            SDL_PixelFormat dfmt;
            SDL_BlendMode mode;
            Uint8 alpha;
        };
        static const struct BlendCase bcases[] = {
            { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_XRGB8888, SDL_BLENDMODE_BLEND, 137 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_BLEND, 173 },
            { SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_BGRA8888, SDL_BLENDMODE_BLEND, 173 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_BLEND_PREMULTIPLIED, 255 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_ADD, 255 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_ADD_PREMULTIPLIED, 255 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_MOD, 255 },
            { SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_BLENDMODE_MUL, 255 }
        };
        for (size_t bi = 0; bi < SDL_arraysize(bcases); ++bi) {
            for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
                const int w = widths[wi], h = 3;
                const int pitch = w * 4;
                const size_t bytes = (size_t)pitch * (size_t)h;
                GuardBuf s_orig, d_orig, d_ref;
                guard_buf_alloc(&s_orig, bytes, GUARD_EDGE_RIGHT, 0u, 0xA5);
                guard_buf_alloc(&d_orig, bytes, GUARD_EDGE_RIGHT, 0u, 0x3C);
                guard_buf_alloc(&d_ref, bytes, GUARD_EDGE_RIGHT, 0u, 0x5A);
                fill_pattern(s_orig.ptr, bytes, (Uint64)(bi * 211 + wi * 19 + 3));
                fill_pattern(d_orig.ptr, bytes, (Uint64)(bi * 307 + wi * 23 + 7));
                SDL_memcpy(d_ref.ptr, d_orig.ptr, bytes);

                set_simd_mask("-all");
                SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, bcases[bi].sfmt, s_orig.ptr, pitch);
                SDL_Surface *rd = SDL_CreateSurfaceFrom(w, h, bcases[bi].dfmt, d_ref.ptr, pitch);
                REQUIRE(rs && rd);
                REQUIRE(SDL_SetSurfaceBlendMode(rs, bcases[bi].mode));
                REQUIRE(SDL_SetSurfaceAlphaMod(rs, bcases[bi].alpha));
                REQUIRE(SDL_BlitSurface(rs, NULL, rd, NULL));
                CHECK(guard_buf_check_poison(&s_orig));
                CHECK(guard_buf_check_poison(&d_ref));
                SDL_DestroySurface(rs);
                SDL_DestroySurface(rd);

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    for (int pass = 0; pass < 2; ++pass) {
                        const GuardEdge edge = (pass == 0) ? GUARD_EDGE_RIGHT : GUARD_EDGE_LEFT;
                        const size_t align = (pass == 0) ? 0u : ((bi * 11u + wi * 5u + ti * 3u) % 64u);
                        GuardBuf sb, db;
                        guard_buf_alloc(&sb, bytes, edge, align, 0xA5);
                        guard_buf_alloc(&db, bytes, edge, (align + 7u) % 64u, 0x5A);
                        SDL_memcpy(sb.ptr, s_orig.ptr, bytes);
                        SDL_memcpy(db.ptr, d_orig.ptr, bytes);
                        SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, bcases[bi].sfmt, sb.ptr, pitch);
                        SDL_Surface *ds = SDL_CreateSurfaceFrom(w, h, bcases[bi].dfmt, db.ptr, pitch);
                        REQUIRE(ss && ds);
                        REQUIRE(SDL_SetSurfaceBlendMode(ss, bcases[bi].mode));
                        REQUIRE(SDL_SetSurfaceAlphaMod(ss, bcases[bi].alpha));
                        REQUIRE(SDL_BlitSurface(ss, NULL, ds, NULL));
                        CHECK(guard_buf_check_poison(&sb));
                        CHECK(guard_buf_check_poison(&db));

                        const SDL_PixelFormatDetails *ddet = SDL_GetPixelFormatDetails(bcases[bi].dfmt);
                        const bool ignore_x = (ddet->Amask == 0);
                        int max_diff = 0;
                        for (size_t p = 0; p < (size_t)w * (size_t)h; ++p) {
                            Uint32 gp = 0, ep = 0;
                            SDL_memcpy(&gp, db.ptr + p * 4u, 4u);
                            SDL_memcpy(&ep, d_ref.ptr + p * 4u, 4u);
                            if (ignore_x) {
                                gp &= (ddet->Rmask | ddet->Gmask | ddet->Bmask);
                                ep &= (ddet->Rmask | ddet->Gmask | ddet->Bmask);
                            }
                            for (int sh = 0; sh < 32; sh += 8) {
                                const int d = SDL_abs((int)((gp >> sh) & 0xFFu) - (int)((ep >> sh) & 0xFFu));
                                if (d > max_diff) {
                                    max_diff = d;
                                }
                            }
                        }
                        CHECK(max_diff <= 1);
                        SDL_DestroySurface(ss);
                        SDL_DestroySurface(ds);
                        guard_buf_free(&sb);
                        guard_buf_free(&db);
                    }
                }
                guard_buf_free(&s_orig);
                guard_buf_free(&d_orig);
                guard_buf_free(&d_ref);
            }
        }
    }

    /* 4. New BlitN AVX2 kernels: RGB565/BGR565 <-> 8888, XRGB8888 -> ARGB8888 (mask alpha + colorkey) */
    {
        struct BlitNPair { SDL_PixelFormat src; SDL_PixelFormat dst; bool colorkey; };
        static const struct BlitNPair npairs[] = {
            { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ARGB8888, false },
            { SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_ABGR8888, false },
            { SDL_PIXELFORMAT_BGR565, SDL_PIXELFORMAT_ARGB8888, false },
            { SDL_PIXELFORMAT_BGR565, SDL_PIXELFORMAT_RGBA8888, false },
            { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_RGB565, false },
            { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, false },
            { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, true },
            { SDL_PIXELFORMAT_XBGR8888, SDL_PIXELFORMAT_ABGR8888, true }
        };
        for (size_t pi = 0; pi < SDL_arraysize(npairs); ++pi) {
            const int sbpp = SDL_BYTESPERPIXEL(npairs[pi].src);
            const int dbpp = SDL_BYTESPERPIXEL(npairs[pi].dst);
            for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
                const int w = widths[wi], h = 3;
                const int sp = w * sbpp, dp = w * dbpp;
                const size_t sbytes = (size_t)sp * (size_t)h;
                const size_t dbytes = (size_t)dp * (size_t)h;
                GuardBuf s_orig, d_orig, d_ref;
                guard_buf_alloc(&s_orig, sbytes, GUARD_EDGE_RIGHT, 0u, 0xA5);
                guard_buf_alloc(&d_orig, dbytes, GUARD_EDGE_RIGHT, 0u, 0x3C);
                guard_buf_alloc(&d_ref, dbytes, GUARD_EDGE_RIGHT, 0u, 0x5A);
                fill_pattern(s_orig.ptr, sbytes, (Uint64)(pi * 97 + wi * 11 + 2));
                fill_pattern(d_orig.ptr, dbytes, (Uint64)(pi * 151 + wi * 17 + 9));
                const Uint32 key = 0x00123456u;
                if (npairs[pi].colorkey && sbpp == 4) {
                    for (int k = 0; k < w * h; k += 3) {
                        const Uint32 v = ((Uint32)(k & 0xFF) << 24) | key;
                        SDL_memcpy(s_orig.ptr + (size_t)k * 4u, &v, 4u);
                    }
                }
                SDL_memcpy(d_ref.ptr, d_orig.ptr, dbytes);

                set_simd_mask("-all");
                SDL_Surface *rs = SDL_CreateSurfaceFrom(w, h, npairs[pi].src, s_orig.ptr, sp);
                SDL_Surface *rd = SDL_CreateSurfaceFrom(w, h, npairs[pi].dst, d_ref.ptr, dp);
                REQUIRE(rs && rd);
                REQUIRE(SDL_SetSurfaceBlendMode(rs, SDL_BLENDMODE_NONE));
                if (npairs[pi].colorkey) {
                    REQUIRE(SDL_SetSurfaceColorKey(rs, true, key));
                }
                REQUIRE(SDL_BlitSurface(rs, NULL, rd, NULL));
                CHECK(guard_buf_check_poison(&s_orig));
                CHECK(guard_buf_check_poison(&d_ref));
                SDL_DestroySurface(rs);
                SDL_DestroySurface(rd);

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    GuardBuf sb, db;
                    guard_buf_alloc(&sb, sbytes, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 3u + pi) % 64u, 0xA5);
                    guard_buf_alloc(&db, dbytes, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 5u + pi) % 64u, 0x5A);
                    SDL_memcpy(sb.ptr, s_orig.ptr, sbytes);
                    SDL_memcpy(db.ptr, d_orig.ptr, dbytes);
                    SDL_Surface *ss = SDL_CreateSurfaceFrom(w, h, npairs[pi].src, sb.ptr, sp);
                    SDL_Surface *ds = SDL_CreateSurfaceFrom(w, h, npairs[pi].dst, db.ptr, dp);
                    REQUIRE(ss && ds);
                    REQUIRE(SDL_SetSurfaceBlendMode(ss, SDL_BLENDMODE_NONE));
                    if (npairs[pi].colorkey) {
                        REQUIRE(SDL_SetSurfaceColorKey(ss, true, key));
                    }
                    REQUIRE(SDL_BlitSurface(ss, NULL, ds, NULL));
                    CHECK(guard_buf_check_poison(&sb));
                    CHECK(guard_buf_check_poison(&db));
                    CHECK(SDL_memcmp(db.ptr, d_ref.ptr, dbytes) == 0);
                    SDL_DestroySurface(ss);
                    SDL_DestroySurface(ds);
                    guard_buf_free(&sb);
                    guard_buf_free(&db);
                }
                guard_buf_free(&s_orig);
                guard_buf_free(&d_orig);
                guard_buf_free(&d_ref);
            }
        }
    }

    /* 5. New YUV->RGB AVX2 (I444, YUY2, UYVY, YVYU, odd height=1,3, full & limited range) */
    {
        static const SDL_PixelFormat yfmts[] = {
            SDL_PIXELFORMAT_I444, SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU,
            SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_NV12
        };
        static const SDL_Colorspace cspaces[] = {
            SDL_COLORSPACE_BT601_LIMITED, SDL_COLORSPACE_JPEG, SDL_COLORSPACE_BT709_LIMITED, SDL_COLORSPACE_BT709_FULL
        };
        static const int dims[][2] = { { 1, 1 }, { 32, 1 }, { 33, 1 }, { 34, 3 }, { 64, 3 }, { 67, 5 } };

        for (size_t yi = 0; yi < SDL_arraysize(yfmts); ++yi) {
            for (size_t ci = 0; ci < SDL_arraysize(cspaces); ++ci) {
                for (size_t di = 0; di < SDL_arraysize(dims); ++di) {
                    const int w = dims[di][0], h = dims[di][1];
                    size_t ysz = 0, ypitch = 0;
                    REQUIRE(SDL_CalculateYUVSize(yfmts[yi], w, h, &ysz, &ypitch));
                    const int rpitch = w * 4;
                    const size_t rsz = (size_t)rpitch * (size_t)h;

                    GuardBuf ref_y, ref_r;
                    guard_buf_alloc(&ref_y, ysz, GUARD_EDGE_RIGHT, 0u, 0xA5);
                    guard_buf_alloc(&ref_r, rsz, GUARD_EDGE_RIGHT, 0u, 0x5A);
                    fill_pattern(ref_y.ptr, ysz, (Uint64)(yi * 199 + ci * 31 + di * 7 + 1));

                    set_simd_mask("-all");
                    REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, yfmts[yi], cspaces[ci], 0, ref_y.ptr, (int)ypitch,
                                                           SDL_PIXELFORMAT_ARGB8888, SDL_COLORSPACE_SRGB, 0, ref_r.ptr, rpitch));
                    CHECK(guard_buf_check_poison(&ref_y));
                    CHECK(guard_buf_check_poison(&ref_r));

                    for (size_t ti = 0; ti < num_tiers; ++ti) {
                        set_simd_mask(tiers[ti].mask);
                        GuardBuf yb, rb;
                        guard_buf_alloc(&yb, ysz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (di * 7u + yi * 3u) % 64u, 0xA5);
                        guard_buf_alloc(&rb, rsz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (di * 11u + ci * 5u) % 64u, 0x5A);
                        SDL_memcpy(yb.ptr, ref_y.ptr, ysz);
                        REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, yfmts[yi], cspaces[ci], 0, yb.ptr, (int)ypitch,
                                                               SDL_PIXELFORMAT_ARGB8888, SDL_COLORSPACE_SRGB, 0, rb.ptr, rpitch));
                        CHECK(guard_buf_check_poison(&yb));
                        CHECK(guard_buf_check_poison(&rb));
                        CHECK(SDL_memcmp(rb.ptr, ref_r.ptr, rsz) == 0);
                        guard_buf_free(&yb);
                        guard_buf_free(&rb);
                    }
                    guard_buf_free(&ref_y);
                    guard_buf_free(&ref_r);
                }
            }
        }
    }

    /* 6. New RGB8888 -> YUV Q15 AVX2 & YUV -> YUV AVX2 kernels (guard-paged differential) */
    {
        static const SDL_PixelFormat yfmts[] = {
            SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
            SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU, SDL_PIXELFORMAT_I444
        };
        static const int dims[][2] = { { 1, 1 }, { 15, 3 }, { 16, 4 }, { 17, 5 }, { 32, 4 }, { 35, 7 }, { 66, 4 } };

        for (size_t yi = 0; yi < SDL_arraysize(yfmts); ++yi) {
            for (size_t di = 0; di < SDL_arraysize(dims); ++di) {
                const int w = dims[di][0], h = dims[di][1];
                size_t ysz = 0, ypitch = 0;
                REQUIRE(SDL_CalculateYUVSize(yfmts[yi], w, h, &ysz, &ypitch));
                const int rpitch = w * 4;
                const size_t rsz = (size_t)rpitch * (size_t)h;

                GuardBuf ref_r, ref_y;
                guard_buf_alloc(&ref_r, rsz, GUARD_EDGE_RIGHT, 0u, 0xA5);
                guard_buf_alloc(&ref_y, ysz, GUARD_EDGE_RIGHT, 0u, 0x5A);
                fill_pattern(ref_r.ptr, rsz, (Uint64)(yi * 317 + di * 29 + 3));

                set_simd_mask("-all");
                REQUIRE(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_BGRA8888, ref_r.ptr, rpitch, yfmts[yi], ref_y.ptr, (int)ypitch));
                CHECK(guard_buf_check_poison(&ref_r));
                CHECK(guard_buf_check_poison(&ref_y));

                for (size_t ti = 0; ti < num_tiers; ++ti) {
                    set_simd_mask(tiers[ti].mask);
                    GuardBuf rb, yb;
                    guard_buf_alloc(&rb, rsz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (di * 5u + yi) % 64u, 0xA5);
                    guard_buf_alloc(&yb, ysz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (di * 9u + yi) % 64u, 0x5A);
                    SDL_memcpy(rb.ptr, ref_r.ptr, rsz);
                    REQUIRE(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_BGRA8888, rb.ptr, rpitch, yfmts[yi], yb.ptr, (int)ypitch));
                    CHECK(guard_buf_check_poison(&rb));
                    CHECK(guard_buf_check_poison(&yb));
                    int max_diff = 0;
                    for (size_t bi = 0; bi < ysz; ++bi) {
                        const int d = SDL_abs((int)yb.ptr[bi] - (int)ref_y.ptr[bi]);
                        if (d > max_diff) {
                            max_diff = d;
                        }
                    }
                    CHECK(max_diff <= 1);
                    guard_buf_free(&rb);
                    guard_buf_free(&yb);
                }
                guard_buf_free(&ref_r);
                guard_buf_free(&ref_y);
            }
        }

        /* YUV -> YUV bit-exact differential across all planar2x2 & packed4 combinations */
        static const SDL_PixelFormat yuv2yuv[] = {
            SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12, SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
            SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU
        };
        static const int ydims[][2] = { { 1, 1 }, { 15, 3 }, { 32, 4 }, { 35, 5 }, { 66, 6 } };
        for (size_t si = 0; si < SDL_arraysize(yuv2yuv); ++si) {
            for (size_t di_f = 0; di_f < SDL_arraysize(yuv2yuv); ++di_f) {
                for (size_t wi = 0; wi < SDL_arraysize(ydims); ++wi) {
                    const int w = ydims[wi][0], h = ydims[wi][1];
                    size_t ssz = 0, sp = 0, dsz = 0, dp = 0;
                    REQUIRE(SDL_CalculateYUVSize(yuv2yuv[si], w, h, &ssz, &sp));
                    REQUIRE(SDL_CalculateYUVSize(yuv2yuv[di_f], w, h, &dsz, &dp));
                    GuardBuf ref_s, ref_d;
                    guard_buf_alloc(&ref_s, ssz, GUARD_EDGE_RIGHT, 0u, 0xA5);
                    guard_buf_alloc(&ref_d, dsz, GUARD_EDGE_RIGHT, 0u, 0x5A);
                    fill_pattern(ref_s.ptr, ssz, (Uint64)(si * 97 + di_f * 13 + wi * 7 + 1));

                    set_simd_mask("-all");
                    REQUIRE(SDL_ConvertPixels(w, h, yuv2yuv[si], ref_s.ptr, (int)sp, yuv2yuv[di_f], ref_d.ptr, (int)dp));
                    CHECK(guard_buf_check_poison(&ref_s));
                    CHECK(guard_buf_check_poison(&ref_d));

                    for (size_t ti = 0; ti < num_tiers; ++ti) {
                        set_simd_mask(tiers[ti].mask);
                        GuardBuf sb, db;
                        guard_buf_alloc(&sb, ssz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 7u + si) % 64u, 0xA5);
                        guard_buf_alloc(&db, dsz, (ti & 1u) ? GUARD_EDGE_LEFT : GUARD_EDGE_RIGHT, (wi * 11u + di_f) % 64u, 0x5A);
                        SDL_memcpy(sb.ptr, ref_s.ptr, ssz);
                        REQUIRE(SDL_ConvertPixels(w, h, yuv2yuv[si], sb.ptr, (int)sp, yuv2yuv[di_f], db.ptr, (int)dp));
                        CHECK(guard_buf_check_poison(&sb));
                        CHECK(guard_buf_check_poison(&db));
                        if (SDL_memcmp(db.ptr, ref_d.ptr, dsz) != 0) {
                            CHECK(!"YUV->YUV mismatch between SIMD and scalar");
                            printf("  tier=%s src=%s dst=%s w=%d h=%d dsz=%llu\n",
                                   tiers[ti].name, SDL_GetPixelFormatName(yuv2yuv[si]), SDL_GetPixelFormatName(yuv2yuv[di_f]), w, h, (unsigned long long)dsz);
                        }
                        guard_buf_free(&sb);
                        guard_buf_free(&db);
                    }
                    guard_buf_free(&ref_s);
                    guard_buf_free(&ref_d);
                }
            }
        }
    }

    set_simd_mask("");
}

/* ------------------------------------------------------------------------- */
/* Entry Point                                                               */
/* ------------------------------------------------------------------------- */

static const RegressionCase cases[] = {
    { "blit_swizzle_and_copy_guard_pages", blit_swizzle_and_copy_guard_pages },
    { "blit_colorkey_and_alpha_guard_pages", blit_colorkey_and_alpha_guard_pages },
    { "fillrect_and_memset_guard_pages", fillrect_and_memset_guard_pages },
    { "yuv_to_rgb_guard_pages", yuv_to_rgb_guard_pages },
    { "audio_convert_and_resample_guard_pages", audio_convert_and_resample_guard_pages },
    { "checksum_and_hash_guard_pages", checksum_and_hash_guard_pages },
    { "simd_dispatch_kernels_guard_pages", simd_dispatch_kernels_guard_pages },
    { "stretch_linear_and_qsort_differential", stretch_linear_and_qsort_differential },
    { "memory_simd_extended_guard_pages", memory_simd_extended_guard_pages },
    { "surface_blit_yuv_new_simd_guard_pages", surface_blit_yuv_new_simd_guard_pages },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    g_self_exe = (argc > 0) ? argv[0] : NULL;

    if (argc >= 3 && SDL_strcmp(argv[1], "--audio-worker") == 0) {
        size_t len = 0;
        Uint8 *buf = run_audio_simd_vectors(&len);
        const bool ok = (regression_failures == 0 && buf != NULL && len > 0 && SDL_SaveFile(argv[2], buf, len));
        SDL_free(buf);
        SDL_Quit();
        return ok ? 0 : 1;
    }

    const int rc = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return rc;
}
