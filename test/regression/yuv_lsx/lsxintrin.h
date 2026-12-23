/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The LoongArch SX intrinsics that yuv_rgb_lsx_func.h uses, in portable C for little-endian machines */
#ifndef fake_lsxintrin_h_
#define fake_lsxintrin_h_

typedef union FakeLSXVector
{
    Sint64 d[2];
    Sint16 h[8];
    Uint16 hu[8];
    Uint8 b[16];
} FakeLSXVector;

/* The code initializes vectors with two numbers, which is correct for this union, too */
#ifdef __GNUC__
#pragma GCC diagnostic ignored "-Wmissing-braces"
#endif

/* x86 compilers have a type with this name */
#define __m128i FakeLSXVector

#define FAKE_LSX_LANES(count, lane, value) \
    FakeLSXVector r;                       \
    int i;                                 \
    for (i = 0; i < (count); ++i) {        \
        r.lane[i] = (value);               \
    }                                      \
    return r

static SDL_INLINE FakeLSXVector __lsx_vld(const void *src, int offset)
{
    FakeLSXVector r;
    SDL_memcpy(&r, (const Uint8 *)src + offset, sizeof(r));
    return r;
}

static SDL_INLINE void __lsx_vst(FakeLSXVector a, void *dst, int offset)
{
    SDL_memcpy((Uint8 *)dst + offset, &a, sizeof(a));
}

/* Only the form that repeats a byte */
static SDL_INLINE FakeLSXVector __lsx_vldi(int value)
{
    FAKE_LSX_LANES(16, b, (Uint8)value);
}

static SDL_INLINE FakeLSXVector __lsx_vreplgr2vr_h(int value)
{
    FAKE_LSX_LANES(8, h, (Sint16)value);
}

static SDL_INLINE FakeLSXVector __lsx_vadd_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, hu, (Uint16)(a.hu[i] + b.hu[i]));
}

static SDL_INLINE FakeLSXVector __lsx_vsadd_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, h, (Sint16)SDL_clamp(a.h[i] + b.h[i], SDL_MIN_SINT16, SDL_MAX_SINT16));
}

static SDL_INLINE FakeLSXVector __lsx_vsub_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, hu, (Uint16)(a.hu[i] - b.hu[i]));
}

static SDL_INLINE FakeLSXVector __lsx_vmul_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, hu, (Uint16)(a.h[i] * b.h[i]));
}

static SDL_INLINE FakeLSXVector __lsx_vmadd_h(FakeLSXVector a, FakeLSXVector b, FakeLSXVector c)
{
    FAKE_LSX_LANES(8, hu, (Uint16)(a.h[i] + b.h[i] * c.h[i]));
}

static SDL_INLINE FakeLSXVector __lsx_vsrai_h(FakeLSXVector a, int bits)
{
    FAKE_LSX_LANES(8, h, (Sint16)(a.h[i] >> bits));
}

static SDL_INLINE FakeLSXVector __lsx_vmaxi_h(FakeLSXVector a, int value)
{
    FAKE_LSX_LANES(8, h, (Sint16)SDL_max(a.h[i], value));
}

static SDL_INLINE FakeLSXVector __lsx_vsat_hu(FakeLSXVector a, int bit)
{
    FAKE_LSX_LANES(8, hu, (Uint16)SDL_min(a.hu[i], (2 << bit) - 1));
}

/* The second operand provides the low half or the even lanes of the result */
static SDL_INLINE FakeLSXVector __lsx_vpickev_b(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(16, b, (i < 8) ? b.b[2 * i] : a.b[2 * (i - 8)]);
}

static SDL_INLINE FakeLSXVector __lsx_vilvl_b(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(16, b, (i & 1) ? a.b[i / 2] : b.b[i / 2]);
}

static SDL_INLINE FakeLSXVector __lsx_vilvh_b(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(16, b, (i & 1) ? a.b[8 + i / 2] : b.b[8 + i / 2]);
}

static SDL_INLINE FakeLSXVector __lsx_vilvl_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, h, (i & 1) ? a.h[i / 2] : b.h[i / 2]);
}

static SDL_INLINE FakeLSXVector __lsx_vilvh_h(FakeLSXVector a, FakeLSXVector b)
{
    FAKE_LSX_LANES(8, h, (i & 1) ? a.h[4 + i / 2] : b.h[4 + i / 2]);
}

static SDL_INLINE FakeLSXVector __lsx_vshuf_b(FakeLSXVector a, FakeLSXVector b, FakeLSXVector index)
{
    FAKE_LSX_LANES(16, b, (index.b[i] & 0x10) ? a.b[index.b[i] & 0x0F] : b.b[index.b[i] & 0x0F]);
}

#endif /* fake_lsxintrin_h_ */
