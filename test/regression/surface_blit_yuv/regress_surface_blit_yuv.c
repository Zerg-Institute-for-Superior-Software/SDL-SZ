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

#include "SDL_internal.h"
#include "cpuinfo/SDL_cpuinfo_c.h"
#include "video/SDL_surface_c.h"
#include "video/SDL_yuv_c.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include <math.h>
#include "regression.h"

/* ------------------------------------------------------------------------- */
/* Guard-Page Allocator Helper                                               */
/* ------------------------------------------------------------------------- */

typedef struct GuardBuf
{
    Uint8 *mapping;
    size_t mapping_size;
    Uint8 *usable_base;
    size_t usable_size;
    Uint8 *ptr;
    size_t size;
    Uint8 poison;
} GuardBuf;

static void guard_alloc(GuardBuf *gb, size_t size, bool right_flush, size_t left_align, Uint8 poison)
{
    SDL_zerop(gb);
    const int ps_i = SDL_GetSystemPageSize();
    const size_t ps = (ps_i > 0) ? (size_t)ps_i : 4096u;
    const size_t align = right_flush ? 0u : (left_align % 64u);
    const size_t data_pages = ((size + align) + ps - 1u) / ps;
    const size_t n_data = data_pages ? data_pages : 1u;
    const size_t total = (n_data + 2u) * ps;
    Uint8 *base = NULL;

#ifdef SDL_PLATFORM_WINDOWS
    base = (Uint8 *)VirtualAlloc(NULL, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(base != NULL);
    DWORD old_prot = 0;
    REQUIRE(VirtualProtect(base, ps, PAGE_NOACCESS, &old_prot) != 0);
    REQUIRE(VirtualProtect(base + (n_data + 1u) * ps, ps, PAGE_NOACCESS, &old_prot) != 0);
#else
    void *m = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    REQUIRE(m != MAP_FAILED);
    base = (Uint8 *)m;
    REQUIRE(mprotect(base, ps, PROT_NONE) == 0);
    REQUIRE(mprotect(base + (n_data + 1u) * ps, ps, PROT_NONE) == 0);
#endif

    gb->mapping = base;
    gb->mapping_size = total;
    gb->usable_base = base + ps;
    gb->usable_size = n_data * ps;
    gb->size = size;
    gb->poison = poison;
    SDL_memset(gb->usable_base, poison, gb->usable_size);
    gb->ptr = right_flush ? (gb->usable_base + gb->usable_size - size) : (gb->usable_base + align);
}

static bool guard_check(const GuardBuf *gb)
{
    const size_t prefix = (size_t)(gb->ptr - gb->usable_base);
    for (size_t i = 0; i < prefix; ++i) {
        if (gb->usable_base[i] != gb->poison) {
            return false;
        }
    }
    for (size_t i = prefix + gb->size; i < gb->usable_size; ++i) {
        if (gb->usable_base[i] != gb->poison) {
            return false;
        }
    }
    return true;
}

static void guard_free(GuardBuf *gb)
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

static void set_cpu_mask(const char *mask)
{
    SDL_SetHint(SDL_HINT_CPU_FEATURE_MASK, mask ? mask : "");
    SDL_QuitCPUInfo();
}

/* ------------------------------------------------------------------------- */
/* Case 1: Surface Edge Cases, Bounds, Fill, Flip, Clear, Read, RLE          */
/* ------------------------------------------------------------------------- */

static void surface_edge_cases_and_bounds(void)
{
    /* Negative dimensions and 0-bpp formats must fail cleanly without UB or SIGFPE */
    CHECK(SDL_CreateSurface(-1, 10, SDL_PIXELFORMAT_ARGB8888) == NULL);
    CHECK(SDL_CreateSurface(10, -1, SDL_PIXELFORMAT_ARGB8888) == NULL);
    CHECK(SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_UNKNOWN) == NULL);
    {
        /* MJPG is a valid FOURCC with 0 bpp; must not divide-by-zero */
        SDL_Surface *mjpg = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_MJPG);
        if (mjpg) {
            SDL_DestroySurface(mjpg);
        }
    }
    {
        Uint8 dummy[64] = { 0 };
        CHECK(SDL_CreateSurfaceFrom(-1, 4, SDL_PIXELFORMAT_ARGB8888, dummy, 16) == NULL);
        CHECK(SDL_CreateSurfaceFrom(4, -1, SDL_PIXELFORMAT_ARGB8888, dummy, 16) == NULL);
        CHECK(SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_UNKNOWN, dummy, 16) == NULL);
    }

    /* Self-alternate-image cycle must be rejected */
    {
        SDL_Surface *s = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s != NULL);
        CHECK(!SDL_AddSurfaceAlternateImage(s, s));
        SDL_DestroySurface(s);
    }

    /* SDL_MapSurfaceRGBA(NULL) must return 0 safely */
    CHECK_INT(SDL_MapSurfaceRGBA(NULL, 10, 20, 30, 40), 0);

    /* SDL_GetMasksForPixelFormat must reject NULL out-params without crashing */
    {
        int bpp = 0;
        Uint32 r = 0, g = 0, b = 0, a = 0;
        CHECK(!SDL_GetMasksForPixelFormat(SDL_PIXELFORMAT_ARGB8888, &bpp, &r, NULL, NULL, NULL));
        CHECK(!SDL_GetMasksForPixelFormat(SDL_PIXELFORMAT_RGBA8888, NULL, NULL, NULL, NULL, NULL));
        CHECK(SDL_GetMasksForPixelFormat(SDL_PIXELFORMAT_ARGB8888, &bpp, &r, &g, &b, &a));
        CHECK_INT(bpp, 32);
        CHECK_INT(r, 0x00FF0000u);
    }

    /* SDL_SetPaletteColors bounds validation */
    {
        SDL_Palette *pal = SDL_CreatePalette(4);
        SDL_Color cols[4] = { { 1, 2, 3, 255 }, { 4, 5, 6, 255 }, { 7, 8, 9, 255 }, { 10, 11, 12, 255 } };
        REQUIRE(pal != NULL);
        CHECK(!SDL_SetPaletteColors(pal, cols, -1, 2));
        CHECK(!SDL_SetPaletteColors(pal, cols, 0, -1));
        CHECK(!SDL_SetPaletteColors(pal, NULL, 0, 2));
        CHECK(SDL_SetPaletteColors(pal, cols, 3, 2)); /* safely clamped to 1 entry */
        CHECK(SDL_SetPaletteColors(pal, cols, 0, 4));
        SDL_DestroyPalette(pal);
    }

    /* Sub-8bpp fill: 4bpp full-surface odd-width nibble mask, empty clip & count=0 */
    {
        SDL_Surface *s4 = SDL_CreateSurface(9, 2, SDL_PIXELFORMAT_INDEX4MSB);
        REQUIRE(s4 != NULL);
        SDL_memset(s4->pixels, 0x0A, (size_t)s4->pitch * 2u);
        /* Full-surface 4bpp fill with color 0xF5 -> masked to 0x5; unused low nibble of byte 4 preserved (0x0A -> 0x5A) */
        REQUIRE(SDL_FillSurfaceRect(s4, NULL, 0xF5u));
        const Uint8 *row0 = (const Uint8 *)s4->pixels;
        CHECK_INT(row0[0], 0x55u);
        CHECK_INT(row0[3], 0x55u);
        CHECK_INT(row0[4], 0x5Au);

        /* Sub-rect on 4bpp is unsupported; count == 0 and clipped-out rect must succeed cleanly */
        SDL_Rect sub = { 1, 0, 4, 1 };
        CHECK(!SDL_FillSurfaceRect(s4, &sub, 0x03u));
        CHECK(SDL_FillSurfaceRects(s4, &sub, 0, 0x03u));
        SDL_Rect oob = { 100, 100, 5, 5 };
        CHECK(SDL_FillSurfaceRect(s4, &oob, 0x03u));
        SDL_DestroySurface(s4);

        SDL_Surface *s1 = SDL_CreateSurface(16, 2, SDL_PIXELFORMAT_INDEX1MSB);
        REQUIRE(s1 != NULL);
        CHECK(!SDL_FillSurfaceRect(s1, NULL, 0xFFu));
        CHECK(SDL_FillSurfaceRect(s1, &oob, 0xFFu));
        SDL_DestroySurface(s1);
    }

    /* SDL_FlipSurface HORIZONTAL_AND_VERTICAL correctness & invalid mode atomicity */
    {
        SDL_Surface *s = SDL_CreateSurface(19, 11, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *ref = SDL_CreateSurface(19, 11, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s && ref);
        for (int y = 0; y < 11; ++y) {
            Uint32 *ps = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
            Uint32 *pr = (Uint32 *)((Uint8 *)ref->pixels + y * ref->pitch);
            for (int x = 0; x < 19; ++x) {
                ps[x] = pr[x] = 0xFF000000u | ((Uint32)y << 16) | ((Uint32)x << 8) | (Uint32)((x + y) & 0xFF);
            }
        }
        CHECK(!SDL_FlipSurface(s, (SDL_FlipMode)99));
        CHECK(SDL_memcmp(s->pixels, ref->pixels, (size_t)s->pitch * 11u) == 0);

        REQUIRE(SDL_FlipSurface(s, SDL_FLIP_HORIZONTAL_AND_VERTICAL));
        REQUIRE(SDL_FlipSurface(ref, SDL_FLIP_HORIZONTAL));
        REQUIRE(SDL_FlipSurface(ref, SDL_FLIP_VERTICAL));
        CHECK(SDL_memcmp(s->pixels, ref->pixels, (size_t)s->pitch * 11u) == 0);
        SDL_DestroySurface(s);
        SDL_DestroySurface(ref);
    }

    /* SDL_ClearSurface & SDL_ReadSurfacePixel on YUV and wide float surfaces */
    {
        static const SDL_PixelFormat yuv_fmts[] = {
            SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12,
            SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
            SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU,
            SDL_PIXELFORMAT_I444
        };
        for (size_t i = 0; i < SDL_arraysize(yuv_fmts); ++i) {
            SDL_Surface *s = SDL_CreateSurface(16, 12, yuv_fmts[i]);
            REQUIRE(s != NULL);
            REQUIRE(SDL_ClearSurface(s, 0.25f, 0.50f, 0.75f, 1.0f));
            Uint8 r = 0, g = 0, b = 0, a = 0;
            REQUIRE(SDL_ReadSurfacePixel(s, 7, 5, &r, &g, &b, &a));
            CHECK(SDL_abs((int)r - 64) <= 6);
            CHECK(SDL_abs((int)g - 128) <= 6);
            CHECK(SDL_abs((int)b - 191) <= 6);
            CHECK_INT(a, 255);
            CHECK(!SDL_ReadSurfacePixel(s, -1, 0, &r, &g, &b, &a));
            CHECK(!SDL_ReadSurfacePixel(s, 16, 0, &r, &g, &b, &a));
            SDL_DestroySurface(s);
        }

        SDL_Surface *sf = SDL_CreateSurface(33, 7, SDL_PIXELFORMAT_RGBA128_FLOAT);
        REQUIRE(sf != NULL);
        REQUIRE(SDL_ClearSurface(sf, 0.2f, 0.4f, 0.6f, 0.8f));
        float fr = 0, fg = 0, fb = 0, fa = 0;
        REQUIRE(SDL_ReadSurfacePixelFloat(sf, 32, 6, &fr, &fg, &fb, &fa));
        CHECK(SDL_fabsf(fr - 0.2f) < 1e-5f);
        CHECK(SDL_fabsf(fg - 0.4f) < 1e-5f);
        CHECK(SDL_fabsf(fb - 0.6f) < 1e-5f);
        CHECK(SDL_fabsf(fa - 0.8f) < 1e-5f);
        SDL_DestroySurface(sf);
    }

    /* RLE flag preservation during ReadSurfacePixel OOB and ConvertSurface */
    {
        SDL_Surface *s = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s != NULL);
        REQUIRE(SDL_FillSurfaceRect(s, NULL, 0xFF112233u));
        REQUIRE(SDL_SetSurfaceColorKey(s, true, 0xFF000000u));
        REQUIRE(SDL_SetSurfaceRLE(s, true));
        /* Trigger RLE encoding via a blit */
        SDL_Surface *d = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(d != NULL);
        REQUIRE(SDL_BlitSurface(s, NULL, d, NULL));
        Uint8 r, g, b, a;
        CHECK(!SDL_ReadSurfacePixel(s, 99, 99, &r, &g, &b, &a));
        SDL_Surface *conv = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA8888);
        REQUIRE(conv != NULL);
        CHECK(SDL_SurfaceHasRLE(s));
        SDL_DestroySurface(conv);
        SDL_DestroySurface(d);
        SDL_DestroySurface(s);
    }

    /* PremultiplyAlpha on 8888 (linear=true sRGB exact LUT across all 256 alphas & 4 formats) and RGBA128_FLOAT */
    {
        static const SDL_PixelFormat pfmts[] = {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_ABGR8888,
            SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_BGRA8888
        };
        static const Uint8 sample_c[] = { 0, 1, 13, 64, 127, 128, 191, 254, 255 };
        for (size_t fi = 0; fi < SDL_arraysize(pfmts); ++fi) {
            const int w = 256, h = (int)SDL_arraysize(sample_c);
            SDL_Surface *s_fast = SDL_CreateSurface(w, h, pfmts[fi]);
            SDL_Surface *s_ref = SDL_CreateSurface(w, h, pfmts[fi]);
            REQUIRE(s_fast && s_ref);
            /* Trigger props on s_ref so it routes through the ARGB128_FLOAT reference path */
            REQUIRE(SDL_GetSurfaceProperties(s_ref) != 0);
            for (int y = 0; y < h; ++y) {
                const Uint8 c = sample_c[y];
                for (int x = 0; x < w; ++x) {
                    const Uint8 a = (Uint8)x;
                    const Uint8 g = (Uint8)((c + x) & 0xFF);
                    const Uint8 b = (Uint8)((255 - c));
                    REQUIRE(SDL_WriteSurfacePixel(s_fast, x, y, c, g, b, a));
                    REQUIRE(SDL_WriteSurfacePixel(s_ref, x, y, c, g, b, a));
                }
            }
            REQUIRE(SDL_PremultiplySurfaceAlpha(s_fast, true));
            REQUIRE(SDL_PremultiplySurfaceAlpha(s_ref, true));
            for (int y = 0; y < h; ++y) {
                CHECK(SDL_memcmp((const Uint8 *)s_fast->pixels + (size_t)y * (size_t)s_fast->pitch,
                                 (const Uint8 *)s_ref->pixels + (size_t)y * (size_t)s_ref->pitch,
                                 (size_t)w * 4u) == 0);
            }
            SDL_DestroySurface(s_fast);
            SDL_DestroySurface(s_ref);
        }

        SDL_Surface *sf = SDL_CreateSurface(9, 4, SDL_PIXELFORMAT_RGBA128_FLOAT);
        REQUIRE(sf != NULL);
        REQUIRE(SDL_ClearSurface(sf, 0.8f, 0.4f, 0.2f, 0.5f));
        REQUIRE(SDL_PremultiplySurfaceAlpha(sf, true));
        float fr = 0, fg = 0, fb = 0, fa = 0;
        REQUIRE(SDL_ReadSurfacePixelFloat(sf, 4, 2, &fr, &fg, &fb, &fa));
        CHECK(SDL_fabsf(fr - 0.4f) < 1e-5f);
        CHECK(SDL_fabsf(fg - 0.2f) < 1e-5f);
        CHECK(SDL_fabsf(fb - 0.1f) < 1e-5f);
        CHECK(SDL_fabsf(fa - 0.5f) < 1e-5f);
        SDL_DestroySurface(sf);
    }
}

/* ------------------------------------------------------------------------- */
/* Case 2: Scale, 9Grid, TiledScale, Rotate                                  */
/* ------------------------------------------------------------------------- */

static void surface_scale_9grid_tiled_rotate(void)
{
    /* Out-of-bounds srcrect in SDL_BlitSurfaceScaled must be a no-op; zero-sized in-bounds srcrect samples (x,y) per SDL3 contract */
    {
        SDL_Surface *s = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *d = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s && d);
        REQUIRE(SDL_FillSurfaceRect(s, NULL, 0xFFFF0000u));
        REQUIRE(SDL_FillSurfaceRect(d, NULL, 0xFF00FF00u));
        SDL_Rect oob = { 100, 100, 0, 8 };
        REQUIRE(SDL_BlitSurfaceScaled(s, &oob, d, NULL, SDL_SCALEMODE_NEAREST));
        Uint8 r, g, b, a;
        REQUIRE(SDL_ReadSurfacePixel(d, 8, 8, &r, &g, &b, &a));
        CHECK_INT(r, 0);
        CHECK_INT(g, 255);
        CHECK_INT(b, 0);
        SDL_DestroySurface(s);
        SDL_DestroySurface(d);
    }

    /* SDL_BlitSurface9Grid: verify asymmetric top_height != bottom_height */
    {
        /* 12x12 source: top 2 rows = RED, middle 6 rows = GREEN, bottom 4 rows = BLUE */
        SDL_Surface *s = SDL_CreateSurface(12, 12, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *d = SDL_CreateSurface(24, 24, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s && d);
        SDL_Rect r_top = { 0, 0, 12, 2 };
        SDL_Rect r_mid = { 0, 2, 12, 6 };
        SDL_Rect r_bot = { 0, 8, 12, 4 };
        REQUIRE(SDL_FillSurfaceRect(s, &r_top, 0xFFFF0000u));
        REQUIRE(SDL_FillSurfaceRect(s, &r_mid, 0xFF00FF00u));
        REQUIRE(SDL_FillSurfaceRect(s, &r_bot, 0xFF0000FFu));
        REQUIRE(SDL_FillSurfaceRect(d, NULL, 0xFF000000u));

        /* top_height=2, bottom_height=4: rows 20..23 of dst MUST be BLUE (bottom_height=4!) */
        REQUIRE(SDL_BlitSurface9Grid(s, NULL, 3, 3, 2, 4, 1.0f, SDL_SCALEMODE_NEAREST, d, NULL));
        Uint8 r, g, b, a;
        /* Check bottom-left (x=1, y=20), bottom-center (x=12, y=20), bottom-right (x=22, y=20) */
        const int xs[3] = { 1, 12, 22 };
        for (int i = 0; i < 3; ++i) {
            REQUIRE(SDL_ReadSurfacePixel(d, xs[i], 20, &r, &g, &b, &a));
            CHECK_INT(r, 0);
            CHECK_INT(g, 0);
            CHECK_INT(b, 255);
        }
        /* Row y=19 must still be middle GREEN */
        REQUIRE(SDL_ReadSurfacePixel(d, 12, 19, &r, &g, &b, &a));
        CHECK_INT(g, 255);
        SDL_DestroySurface(s);
        SDL_DestroySurface(d);
    }

    /* SDL_BlitSurfaceTiledWithScale validation & correctness */
    {
        SDL_Surface *s = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *d = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s && d);
        REQUIRE(SDL_FillSurfaceRect(s, NULL, 0xFF123456u));
        CHECK(!SDL_BlitSurfaceTiledWithScale(s, NULL, 2.0f, (SDL_ScaleMode)99, d, NULL));
        CHECK(SDL_BlitSurfaceTiledWithScale(s, NULL, 0.0f, SDL_SCALEMODE_NEAREST, d, NULL)); /* scale 0 = safe no-op */
        CHECK(!SDL_BlitSurfaceTiledWithScale(s, NULL, -1.0f, SDL_SCALEMODE_NEAREST, d, NULL));
        CHECK(!SDL_BlitSurfaceTiledWithScale(s, NULL, (float)NAN, SDL_SCALEMODE_NEAREST, d, NULL));
        CHECK(!SDL_BlitSurfaceTiledWithScale(s, NULL, (float)INFINITY, SDL_SCALEMODE_NEAREST, d, NULL));
        CHECK(!SDL_BlitSurfaceTiledWithScale(s, NULL, 1e30f, SDL_SCALEMODE_NEAREST, d, NULL));
        REQUIRE(SDL_BlitSurfaceTiledWithScale(s, NULL, 1.5f, SDL_SCALEMODE_NEAREST, d, NULL));
        Uint8 r, g, b, a;
        REQUIRE(SDL_ReadSurfacePixel(d, 31, 31, &r, &g, &b, &a));
        CHECK_INT(r, 0x12);
        CHECK_INT(g, 0x34);
        CHECK_INT(b, 0x56);
        SDL_DestroySurface(s);
        SDL_DestroySurface(d);
    }

    /* SDL_RotateSurface: NaN/Inf rejection, exact 90/180/270, props preservation, arbitrary angle */
    {
        SDL_Surface *s = SDL_CreateSurface(33, 19, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s != NULL);
        for (int y = 0; y < 19; ++y) {
            Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
            for (int x = 0; x < 33; ++x) {
                row[x] = 0xFF000000u | ((Uint32)y << 16) | ((Uint32)x << 8) | (Uint32)((x * 3 + y) & 0xFF);
            }
        }
        SDL_PropertiesID props = SDL_GetSurfaceProperties(s);
        REQUIRE(props != 0);
        REQUIRE(SDL_SetFloatProperty(props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 250.0f));

        CHECK(SDL_RotateSurface(s, (float)NAN) == NULL);
        CHECK(SDL_RotateSurface(s, (float)INFINITY) == NULL);
        CHECK(SDL_RotateSurface(s, -(float)INFINITY) == NULL);

        /* Rotate 90 degrees four times -> must equal original bit-for-bit! */
        SDL_Surface *r1 = SDL_RotateSurface(s, 90.0f);
        REQUIRE(r1 != NULL && r1->w == 19 && r1->h == 33);
        CHECK(SDL_fabsf(SDL_GetFloatProperty(SDL_GetSurfaceProperties(r1), SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0.0f) - 250.0f) < 1e-4f);
        SDL_Surface *r2 = SDL_RotateSurface(r1, 90.0f);
        REQUIRE(r2 != NULL && r2->w == 33 && r2->h == 19);
        SDL_Surface *r180 = SDL_RotateSurface(s, 180.0f);
        REQUIRE(r180 != NULL && r180->w == 33 && r180->h == 19);
        for (int y = 0; y < 19; ++y) {
            CHECK(SDL_memcmp((const Uint8 *)r2->pixels + y * r2->pitch,
                             (const Uint8 *)r180->pixels + y * r180->pitch, 33u * 4u) == 0);
        }
        SDL_Surface *r3 = SDL_RotateSurface(r2, 90.0f);
        REQUIRE(r3 != NULL && r3->w == 19 && r3->h == 33);
        SDL_Surface *r270 = SDL_RotateSurface(s, 270.0f);
        REQUIRE(r270 != NULL && r270->w == 19 && r270->h == 33);
        for (int y = 0; y < 33; ++y) {
            CHECK(SDL_memcmp((const Uint8 *)r3->pixels + y * r3->pitch,
                             (const Uint8 *)r270->pixels + y * r270->pitch, 19u * 4u) == 0);
        }
        SDL_Surface *r4 = SDL_RotateSurface(r3, 90.0f);
        REQUIRE(r4 != NULL && r4->w == 33 && r4->h == 19);
        for (int y = 0; y < 19; ++y) {
            CHECK(SDL_memcmp((const Uint8 *)r4->pixels + y * r4->pitch,
                             (const Uint8 *)s->pixels + y * s->pitch, 33u * 4u) == 0);
        }

        SDL_Surface *rarb = SDL_RotateSurface(s, 37.5f);
        REQUIRE(rarb != NULL && rarb->w > 0 && rarb->h > 0);
        SDL_DestroySurface(rarb);
        SDL_DestroySurface(r1);
        SDL_DestroySurface(r2);
        SDL_DestroySurface(r3);
        SDL_DestroySurface(r4);
        SDL_DestroySurface(r180);
        SDL_DestroySurface(r270);
        SDL_DestroySurface(s);
    }

    /* Quarter turns only rearrange pixels. Even low channel bits and duplicate
       palette indices must survive, including on padded, unaligned rows. */
    {
        static const SDL_PixelFormat formats[] = {
            SDL_PIXELFORMAT_INDEX8, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB24,
            SDL_PIXELFORMAT_ARGB2101010, SDL_PIXELFORMAT_RGB48, SDL_PIXELFORMAT_RGBA64,
            SDL_PIXELFORMAT_RGB96_FLOAT, SDL_PIXELFORMAT_RGBA128_FLOAT
        };
        static const float angles[] = { 360.0f, 450.0f, -180.0f, -90.0f };
        enum
        {
            W = 19,
            H = 7
        };
        Uint8 storage[1 + H * (W * 16 + 3)];

        for (size_t i = 0; i < SDL_arraysize(formats); ++i) {
            const int bpp = SDL_BYTESPERPIXEL(formats[i]);
            const int pitch = W * bpp + 3;
            SDL_Surface *src = SDL_CreateSurfaceFrom(W, H, formats[i], storage + 1, pitch);
            REQUIRE(src != NULL);
            if (formats[i] == SDL_PIXELFORMAT_INDEX8) {
                REQUIRE(SDL_CreateSurfacePalette(src) != NULL);
            }
            for (size_t n = 0; n < sizeof(storage); ++n) {
                storage[n] = (Uint8)((n * 37u + 5u) % 127u);
            }
            REQUIRE(SDL_SetFloatProperty(SDL_GetSurfaceProperties(src), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 4.0f));
            for (size_t j = 0; j < SDL_arraysize(angles); ++j) {
                SDL_Surface *dst = SDL_RotateSurface(src, angles[j]);
                REQUIRE(dst && dst->format == src->format);
                REQUIRE(dst->w == ((j & 1) ? H : W) && dst->h == ((j & 1) ? W : H));
                CHECK(SDL_GetSurfacePalette(dst) == SDL_GetSurfacePalette(src));
                CHECK(SDL_GetSurfaceColorspace(dst) == SDL_GetSurfaceColorspace(src));
                CHECK(SDL_GetFloatProperty(SDL_GetSurfaceProperties(dst), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 0.0f) == 4.0f);
                bool exact = true;
                for (int y = 0; y < H; ++y) {
                    for (int x = 0; x < W; ++x) {
                        const int dx[] = { x, H - 1 - y, W - 1 - x, y };
                        const int dy[] = { y, x, H - 1 - y, W - 1 - x };
                        const Uint8 *expected = storage + 1 + y * pitch + x * bpp;
                        const Uint8 *actual = (const Uint8 *)dst->pixels + dy[j] * dst->pitch + dx[j] * bpp;
                        exact = exact && SDL_memcmp(expected, actual, bpp) == 0;
                    }
                }
                CHECK(exact);
                SDL_DestroySurface(dst);
            }
            SDL_DestroySurface(src);
        }
    }

    /* Wide > 2048px linear scale exercises AVX2 dynamic buffer allocation path */
    {
        SDL_Surface *s = SDL_CreateSurface(2200, 4, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s != NULL);
        REQUIRE(SDL_FillSurfaceRect(s, NULL, 0xFF4488CCu));
        SDL_Surface *d = SDL_ScaleSurface(s, 2400, 4, SDL_SCALEMODE_LINEAR);
        REQUIRE(d != NULL && d->w == 2400 && d->h == 4);
        Uint8 r, g, b, a;
        REQUIRE(SDL_ReadSurfacePixel(d, 2399, 3, &r, &g, &b, &a));
        CHECK_INT(r, 0x44);
        CHECK_INT(g, 0x88);
        CHECK_INT(b, 0xCC);
        CHECK_INT(a, 0xFF);
        SDL_DestroySurface(d);
        SDL_DestroySurface(s);
    }
}

/* ------------------------------------------------------------------------- */
/* Case 3: Blit Memory Safety & Correctness                                  */
/* ------------------------------------------------------------------------- */

static void blit_safety_and_correctness(void)
{
    /* Guard-paged Blit16to16SurfaceAlpha128 (catches 2-byte heap over-read & under-read!) */
    {
        static const int widths[] = { 1, 2, 3, 4, 5, 7, 15, 16, 17 };
        for (size_t wi = 0; wi < SDL_arraysize(widths); ++wi) {
            const int w = widths[wi];
            const int h = 3;
            const int pitch = w * 2;
            const size_t bytes = (size_t)pitch * (size_t)h;

            for (int edge = 0; edge < 2; ++edge) {
                GuardBuf sb, db;
                guard_alloc(&sb, bytes, edge == 0, 2u, 0xA5);
                guard_alloc(&db, bytes, edge == 0, 2u, 0x5A);
                SDL_memset(sb.ptr, 0x3C, bytes);
                SDL_memset(db.ptr, 0xC3, bytes);

                SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB565, sb.ptr, pitch);
                SDL_Surface *d = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB565, db.ptr, pitch);
                REQUIRE(s && d);
                REQUIRE(SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND));
                REQUIRE(SDL_SetSurfaceAlphaMod(s, 128));
                REQUIRE(SDL_BlitSurface(s, NULL, d, NULL));
                CHECK(guard_check(&sb));
                CHECK(guard_check(&db));
                SDL_DestroySurface(s);
                SDL_DestroySurface(d);
                guard_free(&sb);
                guard_free(&db);
            }
        }
    }

    /* ARRAY_WIDE identity blit + self-overlap + NaN/Inf float -> 1010102 clamp safety */
    {
        SDL_Surface *sf = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_RGBA128_FLOAT);
        SDL_Surface *df = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_RGBA128_FLOAT);
        REQUIRE(sf && df);
        float *p = (float *)sf->pixels;
        for (int i = 0; i < 16 * 4 * 4; ++i) {
            p[i] = (float)(i % 17) * 0.05f;
        }
        REQUIRE(SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_NONE));
        REQUIRE(SDL_BlitSurface(sf, NULL, df, NULL));
        CHECK(SDL_memcmp(sf->pixels, df->pixels, (size_t)sf->pitch * 4u) == 0);

        /* Self-overlap blit on wide format */
        SDL_Rect sr = { 0, 0, 12, 3 };
        SDL_Rect dr = { 2, 1, 12, 3 };
        REQUIRE(SDL_BlitSurface(df, &sr, df, &dr));

        /* NaN / Inf / out-of-range float pixels -> ARGB2101010 / ABGR2101010 / ARGB8888 */
        p[0] = (float)NAN; p[1] = (float)INFINITY; p[2] = -(float)INFINITY; p[3] = 2.0f;
        p[4] = -5.0f; p[5] = 0.5f; p[6] = (float)NAN; p[7] = (float)NAN;

        SDL_PropertiesID sp = SDL_GetSurfaceProperties(sf);
        SDL_SetFloatProperty(sp, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0.0f);
        SDL_SetFloatProperty(sp, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, -1.0f);

        SDL_Surface *d10 = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_ARGB2101010);
        SDL_Surface *d10b = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_ABGR2101010);
        SDL_Surface *d8 = SDL_CreateSurface(16, 4, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(d10 && d10b && d8);
        REQUIRE(SDL_BlitSurface(sf, NULL, d10, NULL));
        REQUIRE(SDL_BlitSurface(sf, NULL, d10b, NULL));
        REQUIRE(SDL_BlitSurface(sf, NULL, d8, NULL));

        SDL_DestroySurface(d10);
        SDL_DestroySurface(d10b);
        SDL_DestroySurface(d8);
        SDL_DestroySurface(sf);
        SDL_DestroySurface(df);
    }

    /* < 8bpp indexed surfaces with palette across BLEND / ADD / MOD / MUL */
    {
        static const SDL_PixelFormat sub8_fmts[] = {
            SDL_PIXELFORMAT_INDEX1LSB, SDL_PIXELFORMAT_INDEX1MSB,
            SDL_PIXELFORMAT_INDEX2LSB, SDL_PIXELFORMAT_INDEX4LSB, SDL_PIXELFORMAT_INDEX4MSB
        };
        static const SDL_BlendMode modes[] = {
            SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD, SDL_BLENDMODE_MOD, SDL_BLENDMODE_MUL
        };
        for (size_t fi = 0; fi < SDL_arraysize(sub8_fmts); ++fi) {
            SDL_Surface *s = SDL_CreateSurface(13, 5, sub8_fmts[fi]);
            SDL_Surface *d = SDL_CreateSurface(13, 5, SDL_PIXELFORMAT_ARGB8888);
            REQUIRE(s && d);
            SDL_Palette *pal = SDL_CreateSurfacePalette(s);
            REQUIRE(pal != NULL);
            SDL_Color colors[16];
            for (int c = 0; c < 16; ++c) {
                colors[c].r = (Uint8)(c * 16);
                colors[c].g = (Uint8)(255 - c * 16);
                colors[c].b = (Uint8)(c * 8 + 64);
                colors[c].a = 128;
            }
            REQUIRE(SDL_SetPaletteColors(pal, colors, 0, pal->ncolors < 16 ? pal->ncolors : 16));
            SDL_memset(s->pixels, 0x55, (size_t)s->pitch * (size_t)s->h);
            for (size_t mi = 0; mi < SDL_arraysize(modes); ++mi) {
                REQUIRE(SDL_FillSurfaceRect(d, NULL, 0xFF406080u));
                REQUIRE(SDL_SetSurfaceBlendMode(s, modes[mi]));
                CHECK(SDL_BlitSurface(s, NULL, d, NULL));
            }
            SDL_DestroySurface(s);
            SDL_DestroySurface(d);
        }
    }

    /* Blit to FOURCC destination must be rejected cleanly */
    {
        SDL_Surface *s = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *d = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_IYUV);
        REQUIRE(s && d);
        CHECK(!SDL_BlitSurface(s, NULL, d, NULL));
        SDL_DestroySurface(s);
        SDL_DestroySurface(d);
    }
}

/* ------------------------------------------------------------------------- */
/* Case 4: YUV Safety, 4:2:2 Guard Pages, Validation, BT.2020, All 8888->YUV */
/* ------------------------------------------------------------------------- */

static void yuv_safety_and_edge_cases(void)
{
    /* Guard-paged 4:2:2 (YUY2, UYVY, YVYU) height=1,2,3 width=32,34,64 flush on RIGHT guard page */
    {
        static const SDL_PixelFormat fmts422[] = {
            SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU
        };
        static const SDL_PixelFormat rgb_fmts[] = {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_RGB565
        };
        static const char *masks[] = { "-all", "-all,+sse,+sse2", "" };
        static const int ws[] = { 32, 34, 64 };
        static const int hs[] = { 1, 2, 3 };

        for (size_t mi = 0; mi < SDL_arraysize(masks); ++mi) {
            set_cpu_mask(masks[mi]);
            for (size_t fi = 0; fi < SDL_arraysize(fmts422); ++fi) {
                for (size_t ri = 0; ri < SDL_arraysize(rgb_fmts); ++ri) {
                    const int bpp = SDL_BYTESPERPIXEL(rgb_fmts[ri]);
                    for (size_t wi = 0; wi < SDL_arraysize(ws); ++wi) {
                        for (size_t hi = 0; hi < SDL_arraysize(hs); ++hi) {
                            const int w = ws[wi], h = hs[hi];
                            const int ypitch = ((w + 1) / 2) * 4;
                            const int rpitch = w * bpp;
                            GuardBuf yb, rb;
                            guard_alloc(&yb, (size_t)ypitch * (size_t)h, true, 0u, 0xA5);
                            guard_alloc(&rb, (size_t)rpitch * (size_t)h, true, 0u, 0x5A);
                            SDL_memset(yb.ptr, 0x80, yb.size);
                            REQUIRE(SDL_ConvertPixels(w, h, fmts422[fi], yb.ptr, ypitch, rgb_fmts[ri], rb.ptr, rpitch));
                            CHECK(guard_check(&yb));
                            CHECK(guard_check(&rb));
                            guard_free(&yb);
                            guard_free(&rb);
                        }
                    }
                }
            }
        }
        set_cpu_mask("");
    }

    /* SDL_CalculateYUVSize & pitch/param validation */
    {
        size_t sz = 0, pt = 0;
        CHECK(!SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, -4, 4, &sz, &pt));
        CHECK(!SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, 4, -4, &sz, &pt));
        CHECK(!SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, 0x7FFFFFFF, 0x7FFFFFFF, &sz, &pt));
        CHECK(SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, 0, 0, &sz, &pt));
        CHECK_INT(sz, 0);

        Uint8 buf[512] = { 0 };
        /* Negative & undersized pitches rejected */
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_IYUV, buf, -16, SDL_PIXELFORMAT_ARGB8888, buf, 64));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_IYUV, buf, 8, SDL_PIXELFORMAT_ARGB8888, buf, 64));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_IYUV, buf, 16, SDL_PIXELFORMAT_ARGB8888, buf, 32));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_ARGB8888, buf, 32, SDL_PIXELFORMAT_IYUV, buf, 16));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_ARGB8888, buf, 64, SDL_PIXELFORMAT_IYUV, buf, 8));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_IYUV, buf, 8, SDL_PIXELFORMAT_NV12, buf, 16));
        CHECK(!SDL_ConvertPixels(16, 8, SDL_PIXELFORMAT_IYUV, buf, 16, SDL_PIXELFORMAT_NV12, buf, 8));
        /* Unsupported RGB -> YUV destinations rejected cleanly */
        CHECK(!SDL_ConvertPixels(8, 8, SDL_PIXELFORMAT_ARGB8888, buf, 32, SDL_PIXELFORMAT_MJPG, buf, 32));
        CHECK(!SDL_ConvertPixels(8, 8, SDL_PIXELFORMAT_ARGB8888, buf, 32, SDL_PIXELFORMAT_I0FL, buf, 16));
        CHECK(!SDL_ConvertPixels(8, 8, SDL_PIXELFORMAT_ARGB8888, buf, 32, SDL_PIXELFORMAT_I4FL, buf, 16));
        /* Invalid MJPG data must fail and set an error string */
        SDL_ClearError();
        CHECK(!SDL_ConvertPixels(8, 8, SDL_PIXELFORMAT_MJPG, buf, 16, SDL_PIXELFORMAT_NV12, buf, 8));
        CHECK(*SDL_GetError() != '\0');
        CHECK(!SDL_ConvertPixels(8, 8, SDL_PIXELFORMAT_MJPG, buf, -1, SDL_PIXELFORMAT_NV12, buf, 8));
    }

    /* Failed P010 -> NV12 and I0FL -> IYUV must NOT clobber dst buffer */
    {
        Uint8 src[256];
        Uint8 dst[256];
        SDL_memset(src, 0x11, sizeof(src));
        SDL_memset(dst, 0xEE, sizeof(dst));
        CHECK(!SDL_ConvertPixels(8, 4, SDL_PIXELFORMAT_P010, src, 16, SDL_PIXELFORMAT_NV12, dst, 8));
        for (size_t i = 0; i < sizeof(dst); ++i) {
            CHECK_INT(dst[i], 0xEEu);
        }
        CHECK(!SDL_ConvertPixels(8, 4, SDL_PIXELFORMAT_I0FL, src, 16, SDL_PIXELFORMAT_IYUV, dst, 8));
        for (size_t i = 0; i < sizeof(dst); ++i) {
            CHECK_INT(dst[i], 0xEEu);
        }
    }

    /* In-place YUV->YUV with differing pitches must match out-of-place */
    {
        const int w = 16, h = 8;
        const int sp = 24, dp = 16;
        size_t s_sz = 0, d_sz = 0;
        REQUIRE(SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, sp, h, &s_sz, NULL));
        REQUIRE(SDL_CalculateYUVSize(SDL_PIXELFORMAT_IYUV, dp, h, &d_sz, NULL));
        Uint8 *buf_in = (Uint8 *)SDL_malloc(s_sz);
        Uint8 *buf_ref = (Uint8 *)SDL_malloc(d_sz);
        Uint8 *buf_inplace = (Uint8 *)SDL_malloc(s_sz);
        REQUIRE(buf_in && buf_ref && buf_inplace);
        for (size_t i = 0; i < s_sz; ++i) {
            buf_in[i] = (Uint8)((i * 37u + 13u) & 0xFFu);
        }
        SDL_memcpy(buf_inplace, buf_in, s_sz);
        REQUIRE(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_IYUV, buf_in, sp, SDL_PIXELFORMAT_IYUV, buf_ref, dp));
        REQUIRE(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_IYUV, buf_inplace, sp, SDL_PIXELFORMAT_IYUV, buf_inplace, dp));
        CHECK(SDL_memcmp(buf_inplace, buf_ref, d_sz) == 0);
        SDL_free(buf_in);
        SDL_free(buf_ref);
        SDL_free(buf_inplace);
    }

    /* BT.2020 Limited Range round-trip (P010 <-> XBGR2101010 & ABGR2101010, and 8-bit NV12 <-> ARGB8888) */
    {
        const int w = 32, h = 8;
        Uint32 src10[32 * 8];
        Uint32 dst10[32 * 8];
        for (int i = 0; i < w * h; ++i) {
            const Uint32 r = 640u, g = 512u, b = 384u;
            src10[i] = (3u << 30) | (b << 20) | (g << 10) | r;
        }
        size_t p010_sz = 0, p010_pitch = 0;
        REQUIRE(SDL_CalculateYUVSize(SDL_PIXELFORMAT_P010, w, h, &p010_sz, &p010_pitch));
        Uint8 *p010 = (Uint8 *)SDL_malloc(p010_sz);
        REQUIRE(p010 != NULL);
        REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, SDL_PIXELFORMAT_ABGR2101010, SDL_COLORSPACE_HDR10, 0, src10, w * 4,
                                               SDL_PIXELFORMAT_P010, SDL_COLORSPACE_BT2020_LIMITED, 0, p010, (int)p010_pitch));
        REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, SDL_PIXELFORMAT_P010, SDL_COLORSPACE_BT2020_LIMITED, 0, p010, (int)p010_pitch,
                                               SDL_PIXELFORMAT_XBGR2101010, SDL_COLORSPACE_HDR10, 0, dst10, w * 4));
        const int r_out = (int)(dst10[0] & 0x3FFu);
        const int g_out = (int)((dst10[0] >> 10) & 0x3FFu);
        const int b_out = (int)((dst10[0] >> 20) & 0x3FFu);
        CHECK(SDL_abs(r_out - 640) <= 12);
        CHECK(SDL_abs(g_out - 512) <= 12);
        CHECK(SDL_abs(b_out - 384) <= 12);
        SDL_free(p010);

        /* 8-bit NV12 BT.2020 Limited */
        Uint32 src8[32 * 8], dst8[32 * 8];
        for (int i = 0; i < w * h; ++i) {
            src8[i] = 0xFF806040u;
        }
        size_t nv12_sz = 0, nv12_pitch = 0;
        REQUIRE(SDL_CalculateYUVSize(SDL_PIXELFORMAT_NV12, w, h, &nv12_sz, &nv12_pitch));
        Uint8 *nv12 = (Uint8 *)SDL_malloc(nv12_sz);
        REQUIRE(nv12 != NULL);
        REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, SDL_PIXELFORMAT_ARGB8888, SDL_COLORSPACE_SRGB, 0, src8, w * 4,
                                               SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_BT2020_LIMITED, 0, nv12, (int)nv12_pitch));
        REQUIRE(SDL_ConvertPixelsAndColorspace(w, h, SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_BT2020_LIMITED, 0, nv12, (int)nv12_pitch,
                                               SDL_PIXELFORMAT_ARGB8888, SDL_COLORSPACE_SRGB, 0, dst8, w * 4));
        CHECK(SDL_abs((int)((dst8[0] >> 16) & 0xFFu) - 0x80) <= 4);
        CHECK(SDL_abs((int)((dst8[0] >> 8) & 0xFFu) - 0x60) <= 4);
        CHECK(SDL_abs((int)(dst8[0] & 0xFFu) - 0x40) <= 4);
        SDL_free(nv12);
    }

    /* All 8 packed-8888 formats directly to all 8 8-bit YUV formats match ARGB8888 reference */
    {
        static const SDL_PixelFormat rgb8888_fmts[] = {
            SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_XRGB8888,
            SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_XBGR8888,
            SDL_PIXELFORMAT_RGBA8888, SDL_PIXELFORMAT_RGBX8888,
            SDL_PIXELFORMAT_BGRA8888, SDL_PIXELFORMAT_BGRX8888
        };
        static const SDL_PixelFormat yuv_fmts[] = {
            SDL_PIXELFORMAT_IYUV, SDL_PIXELFORMAT_YV12,
            SDL_PIXELFORMAT_NV12, SDL_PIXELFORMAT_NV21,
            SDL_PIXELFORMAT_YUY2, SDL_PIXELFORMAT_UYVY, SDL_PIXELFORMAT_YVYU,
            SDL_PIXELFORMAT_I444
        };
        const int w = 35, h = 7;
        SDL_Surface *base = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(base != NULL);
        for (int y = 0; y < h; ++y) {
            Uint32 *row = (Uint32 *)((Uint8 *)base->pixels + y * base->pitch);
            for (int x = 0; x < w; ++x) {
                row[x] = 0xFF000000u | ((Uint32)((x * 7) & 0xFF) << 16) | ((Uint32)((y * 31) & 0xFF) << 8) | (Uint32)(((x + y) * 11) & 0xFF);
            }
        }
        for (size_t yi = 0; yi < SDL_arraysize(yuv_fmts); ++yi) {
            size_t ysz = 0, ypitch = 0;
            REQUIRE(SDL_CalculateYUVSize(yuv_fmts[yi], w, h, &ysz, &ypitch));
            Uint8 *ref = (Uint8 *)SDL_malloc(ysz);
            Uint8 *got = (Uint8 *)SDL_malloc(ysz);
            REQUIRE(ref && got);
            REQUIRE(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_ARGB8888, base->pixels, base->pitch, yuv_fmts[yi], ref, (int)ypitch));
            for (size_t ri = 0; ri < SDL_arraysize(rgb8888_fmts); ++ri) {
                SDL_Surface *conv = SDL_ConvertSurface(base, rgb8888_fmts[ri]);
                REQUIRE(conv != NULL);
                REQUIRE(SDL_ConvertPixels(w, h, rgb8888_fmts[ri], conv->pixels, conv->pitch, yuv_fmts[yi], got, (int)ypitch));
                CHECK(SDL_memcmp(got, ref, ysz) == 0);
                SDL_DestroySurface(conv);
            }
            SDL_free(ref);
            SDL_free(got);
        }
        SDL_DestroySurface(base);
    }
}

static const RegressionCase cases[] = {
    { "surface_edge_cases_and_bounds", surface_edge_cases_and_bounds },
    { "surface_scale_9grid_tiled_rotate", surface_scale_9grid_tiled_rotate },
    { "blit_safety_and_correctness", blit_safety_and_correctness },
    { "yuv_safety_and_edge_cases", yuv_safety_and_edge_cases },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    const int rc = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return rc;
}
