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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

// This provides the default mixing callback for the SDL audio routines

#include "SDL_sysaudio.h"
#include "../cpuinfo/SDL_cpuinfo_c.h"

/* This table is used to add two sound values together and pin
 * the value to avoid overflow.  (used with permission from ARDI)
 */
static const Uint8 mix8[] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03,
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
    0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,
    0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24,
    0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
    0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50,
    0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B,
    0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66,
    0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F, 0x70, 0x71,
    0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C,
    0x7D, 0x7E, 0x7F, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x91, 0x92,
    0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D,
    0x9E, 0x9F, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8,
    0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB0, 0xB1, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE,
    0xBF, 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9,
    0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4,
    0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
    0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA,
    0xEB, 0xEC, 0xED, 0xEE, 0xEF, 0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5,
    0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

// The volume ranges from 0 - 128 (or higher for overdrive; scaled in 64-bit to saturate without wraparound)
#define MIX_MAXVOLUME 128

static SDL_INLINE float LoadUnalignedF32(const Uint8 *p)
{
    float v;
    SDL_memcpy(&v, p, sizeof(v));
    return v;
}

static SDL_INLINE void StoreUnalignedF32(Uint8 *p, float v)
{
    SDL_memcpy(p, &v, sizeof(v));
}

static SDL_INLINE Sint16 LoadUnalignedS16(const Uint8 *p)
{
    Sint16 v;
    SDL_memcpy(&v, p, sizeof(v));
    return v;
}

static SDL_INLINE void StoreUnalignedS16(Uint8 *p, Sint16 v)
{
    SDL_memcpy(p, &v, sizeof(v));
}

static SDL_INLINE Uint32 LoadUnalignedU32(const Uint8 *p)
{
    Uint32 v;
    SDL_memcpy(&v, p, sizeof(v));
    return v;
}

static SDL_INLINE void StoreUnalignedU32(Uint8 *p, Uint32 v)
{
    SDL_memcpy(p, &v, sizeof(v));
}

#ifdef SDL_AVX_INTRINSICS
static void SDL_TARGETING("avx,fma") SDL_MixAudio_F32_AVX_FMA(Uint8 *dst, const Uint8 *src, Uint32 num_samples, float fvolume)
{
    Uint32 i = 0;

    if (num_samples >= 8) {
        const __m256 max_audioval = _mm256_set1_ps(1.0f);
        const __m256 min_audioval = _mm256_set1_ps(-1.0f);
        const __m256 volume = _mm256_set1_ps(fvolume);
        for (; i + 32 <= num_samples; i += 32) {
            const float *s = (const float *)(src + i * 4u);
            float *d = (float *)(dst + i * 4u);
            __m256 v0 = _mm256_fmadd_ps(_mm256_loadu_ps(s + 0), volume, _mm256_loadu_ps(d + 0));
            __m256 v1 = _mm256_fmadd_ps(_mm256_loadu_ps(s + 8), volume, _mm256_loadu_ps(d + 8));
            __m256 v2 = _mm256_fmadd_ps(_mm256_loadu_ps(s + 16), volume, _mm256_loadu_ps(d + 16));
            __m256 v3 = _mm256_fmadd_ps(_mm256_loadu_ps(s + 24), volume, _mm256_loadu_ps(d + 24));
            v0 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v0));
            v1 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v1));
            v2 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v2));
            v3 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v3));
            _mm256_storeu_ps(d + 0, v0);
            _mm256_storeu_ps(d + 8, v1);
            _mm256_storeu_ps(d + 16, v2);
            _mm256_storeu_ps(d + 24, v3);
        }
        for (; i + 8 <= num_samples; i += 8) {
            __m256 sample = _mm256_fmadd_ps(_mm256_loadu_ps((const float *)(src + i * 4u)), volume,
                                            _mm256_loadu_ps((const float *)(dst + i * 4u)));
            sample = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, sample));
            _mm256_storeu_ps((float *)(dst + i * 4u), sample);
        }
        _mm256_zeroupper();
    }

    for (; i < num_samples; ++i) {
        float sample = LoadUnalignedF32(src + i * 4u) * fvolume + LoadUnalignedF32(dst + i * 4u);
        if (sample > 1.0f) {
            sample = 1.0f;
        } else if (sample < -1.0f) {
            sample = -1.0f;
        }
        StoreUnalignedF32(dst + i * 4u, sample);
    }
}

static void SDL_TARGETING("avx") SDL_MixAudio_F32_AVX(Uint8 *dst, const Uint8 *src, Uint32 num_samples, float fvolume)
{
    Uint32 i = 0;

    if (num_samples >= 8) {
        if (fvolume == 1.0f) {
            const __m256 max_audioval = _mm256_set1_ps(1.0f);
            const __m256 min_audioval = _mm256_set1_ps(-1.0f);
            for (; i + 32 <= num_samples; i += 32) {
                const float *s = (const float *)(src + i * 4u);
                float *d = (float *)(dst + i * 4u);
                __m256 v0 = _mm256_add_ps(_mm256_loadu_ps(s + 0), _mm256_loadu_ps(d + 0));
                __m256 v1 = _mm256_add_ps(_mm256_loadu_ps(s + 8), _mm256_loadu_ps(d + 8));
                __m256 v2 = _mm256_add_ps(_mm256_loadu_ps(s + 16), _mm256_loadu_ps(d + 16));
                __m256 v3 = _mm256_add_ps(_mm256_loadu_ps(s + 24), _mm256_loadu_ps(d + 24));
                v0 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v0));
                v1 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v1));
                v2 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v2));
                v3 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v3));
                _mm256_storeu_ps(d + 0, v0);
                _mm256_storeu_ps(d + 8, v1);
                _mm256_storeu_ps(d + 16, v2);
                _mm256_storeu_ps(d + 24, v3);
            }
            for (; i + 8 <= num_samples; i += 8) {
                __m256 sample = _mm256_add_ps(_mm256_loadu_ps((const float *)(src + i * 4u)),
                                              _mm256_loadu_ps((const float *)(dst + i * 4u)));
                sample = _mm256_min_ps(max_audioval, sample);
                sample = _mm256_max_ps(min_audioval, sample);
                _mm256_storeu_ps((float *)(dst + i * 4u), sample);
            }
        } else {
            // Keep constants local to this branch so MSVC keeps them resident in ymm registers
            const __m256 max_audioval = _mm256_set1_ps(1.0f);
            const __m256 min_audioval = _mm256_set1_ps(-1.0f);
            const __m256 volume = _mm256_set1_ps(fvolume);
            for (; i + 32 <= num_samples; i += 32) {
                const float *s = (const float *)(src + i * 4u);
                float *d = (float *)(dst + i * 4u);
                __m256 v0 = _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(s + 0), volume), _mm256_loadu_ps(d + 0));
                __m256 v1 = _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(s + 8), volume), _mm256_loadu_ps(d + 8));
                __m256 v2 = _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(s + 16), volume), _mm256_loadu_ps(d + 16));
                __m256 v3 = _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(s + 24), volume), _mm256_loadu_ps(d + 24));
                v0 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v0));
                v1 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v1));
                v2 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v2));
                v3 = _mm256_max_ps(min_audioval, _mm256_min_ps(max_audioval, v3));
                _mm256_storeu_ps(d + 0, v0);
                _mm256_storeu_ps(d + 8, v1);
                _mm256_storeu_ps(d + 16, v2);
                _mm256_storeu_ps(d + 24, v3);
            }
            for (; i + 8 <= num_samples; i += 8) {
                __m256 sample = _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps((const float *)(src + i * 4u)), volume),
                                              _mm256_loadu_ps((const float *)(dst + i * 4u)));
                sample = _mm256_min_ps(max_audioval, sample);
                sample = _mm256_max_ps(min_audioval, sample);
                _mm256_storeu_ps((float *)(dst + i * 4u), sample);
            }
        }
        _mm256_zeroupper();
    }

    for (; i < num_samples; ++i) {
        float sample = LoadUnalignedF32(src + i * 4u) * fvolume + LoadUnalignedF32(dst + i * 4u);
        if (sample > 1.0f) {
            sample = 1.0f;
        } else if (sample < -1.0f) {
            sample = -1.0f;
        }
        StoreUnalignedF32(dst + i * 4u, sample);
    }
}
#endif

#ifdef SDL_SSE_INTRINSICS
static void SDL_TARGETING("sse") SDL_MixAudio_F32_SSE(Uint8 *dst, const Uint8 *src, Uint32 num_samples, float fvolume)
{
    const __m128 max_audioval = _mm_set1_ps(1.0f);
    const __m128 min_audioval = _mm_set1_ps(-1.0f);
    Uint32 i = 0;

    if (fvolume == 1.0f) {
        for (; i + 4 <= num_samples; i += 4) {
            __m128 sample = _mm_add_ps(_mm_loadu_ps((const float *)(src + i * 4u)),
                                       _mm_loadu_ps((const float *)(dst + i * 4u)));
            sample = _mm_min_ps(max_audioval, sample);
            sample = _mm_max_ps(min_audioval, sample);
            _mm_storeu_ps((float *)(dst + i * 4u), sample);
        }
    } else {
        const __m128 volume = _mm_set1_ps(fvolume);
        for (; i + 4 <= num_samples; i += 4) {
            __m128 sample = _mm_add_ps(_mm_mul_ps(_mm_loadu_ps((const float *)(src + i * 4u)), volume),
                                       _mm_loadu_ps((const float *)(dst + i * 4u)));
            sample = _mm_min_ps(max_audioval, sample);
            sample = _mm_max_ps(min_audioval, sample);
            _mm_storeu_ps((float *)(dst + i * 4u), sample);
        }
    }

    for (; i < num_samples; ++i) {
        float sample = LoadUnalignedF32(src + i * 4u) * fvolume + LoadUnalignedF32(dst + i * 4u);
        if (sample > 1.0f) {
            sample = 1.0f;
        } else if (sample < -1.0f) {
            sample = -1.0f;
        }
        StoreUnalignedF32(dst + i * 4u, sample);
    }
}
#endif

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") SDL_MixAudio_S16_AVX2(Uint8 *dst, const Uint8 *src, Uint32 num_samples, int volume)
{
    Uint32 i = 0;

    if (volume == MIX_MAXVOLUME) {
        if (num_samples >= 16) {
            for (; i + 32 <= num_samples; i += 32) {
                const __m256i s0 = _mm256_loadu_si256((const __m256i *)(const void *)(src + i * 2u));
                const __m256i s1 = _mm256_loadu_si256((const __m256i *)(const void *)(src + i * 2u + 32u));
                const __m256i d0 = _mm256_loadu_si256((const __m256i *)(const void *)(dst + i * 2u));
                const __m256i d1 = _mm256_loadu_si256((const __m256i *)(const void *)(dst + i * 2u + 32u));
                _mm256_storeu_si256((__m256i *)(void *)(dst + i * 2u), _mm256_adds_epi16(s0, d0));
                _mm256_storeu_si256((__m256i *)(void *)(dst + i * 2u + 32u), _mm256_adds_epi16(s1, d1));
            }
            for (; i + 16 <= num_samples; i += 16) {
                const __m256i s = _mm256_loadu_si256((const __m256i *)(const void *)(src + i * 2u));
                const __m256i d = _mm256_loadu_si256((const __m256i *)(const void *)(dst + i * 2u));
                _mm256_storeu_si256((__m256i *)(void *)(dst + i * 2u), _mm256_adds_epi16(s, d));
            }
            _mm256_zeroupper();
        }
        for (; i < num_samples; ++i) {
            int sum = (int)LoadUnalignedS16(src + i * 2u) + (int)LoadUnalignedS16(dst + i * 2u);
            if (sum > SDL_MAX_SINT16) {
                sum = SDL_MAX_SINT16;
            } else if (sum < SDL_MIN_SINT16) {
                sum = SDL_MIN_SINT16;
            }
            StoreUnalignedS16(dst + i * 2u, (Sint16)sum);
        }
        return;
    }

    if (num_samples >= 16) {
        /* Exact bit-for-bit match to ((Sint64)src * volume) / 128 + dst with saturation.
         * Adding ((prod >> 31) & 127) before arithmetic >> 7 implements C truncation toward zero. */
        const __m256i vvol = _mm256_set1_epi32(volume);
        const __m256i c127 = _mm256_set1_epi32(127);
        for (; i + 16 <= num_samples; i += 16) {
            const __m128i s0 = _mm_loadu_si128((const __m128i *)(const void *)(src + i * 2u));
            const __m128i s1 = _mm_loadu_si128((const __m128i *)(const void *)(src + i * 2u + 16u));
            const __m128i d0 = _mm_loadu_si128((const __m128i *)(const void *)(dst + i * 2u));
            const __m128i d1 = _mm_loadu_si128((const __m128i *)(const void *)(dst + i * 2u + 16u));
            const __m256i p0 = _mm256_mullo_epi32(_mm256_cvtepi16_epi32(s0), vvol);
            const __m256i p1 = _mm256_mullo_epi32(_mm256_cvtepi16_epi32(s1), vvol);
            const __m256i sc0 = _mm256_srai_epi32(_mm256_add_epi32(p0, _mm256_and_si256(_mm256_srai_epi32(p0, 31), c127)), 7);
            const __m256i sc1 = _mm256_srai_epi32(_mm256_add_epi32(p1, _mm256_and_si256(_mm256_srai_epi32(p1, 31), c127)), 7);
            const __m256i sum0 = _mm256_add_epi32(sc0, _mm256_cvtepi16_epi32(d0));
            const __m256i sum1 = _mm256_add_epi32(sc1, _mm256_cvtepi16_epi32(d1));
            const __m256i out = _mm256_permute4x64_epi64(_mm256_packs_epi32(sum0, sum1), 0xD8);
            _mm256_storeu_si256((__m256i *)(void *)(dst + i * 2u), out);
        }
        _mm256_zeroupper();
    }
    for (; i < num_samples; ++i) {
        const Sint64 src1 = ((Sint64)LoadUnalignedS16(src + i * 2u) * (Sint64)volume) / MIX_MAXVOLUME;
        Sint64 dst_sample = src1 + (Sint64)LoadUnalignedS16(dst + i * 2u);
        if (dst_sample > SDL_MAX_SINT16) {
            dst_sample = SDL_MAX_SINT16;
        } else if (dst_sample < SDL_MIN_SINT16) {
            dst_sample = SDL_MIN_SINT16;
        }
        StoreUnalignedS16(dst + i * 2u, (Sint16)dst_sample);
    }
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static void SDL_TARGETING("sse2") SDL_MixAudio_S16_Unit_SSE2(Uint8 *dst, const Uint8 *src, Uint32 num_samples)
{
    Uint32 i = 0;
    for (; i + 8 <= num_samples; i += 8) {
        const __m128i s = _mm_loadu_si128((const __m128i *)(const void *)(src + i * 2u));
        const __m128i d = _mm_loadu_si128((const __m128i *)(const void *)(dst + i * 2u));
        _mm_storeu_si128((__m128i *)(void *)(dst + i * 2u), _mm_adds_epi16(s, d));
    }
    for (; i < num_samples; ++i) {
        int sum = (int)LoadUnalignedS16(src + i * 2u) + (int)LoadUnalignedS16(dst + i * 2u);
        if (sum > SDL_MAX_SINT16) {
            sum = SDL_MAX_SINT16;
        } else if (sum < SDL_MIN_SINT16) {
            sum = SDL_MIN_SINT16;
        }
        StoreUnalignedS16(dst + i * 2u, (Sint16)sum);
    }
}
#endif

#ifdef SDL_NEON_INTRINSICS
static void SDL_MixAudio_F32_NEON(Uint8 *dst, const Uint8 *src, Uint32 num_samples, float fvolume)
{
    const float32x4_t max_audioval = vdupq_n_f32(1.0f);
    const float32x4_t min_audioval = vdupq_n_f32(-1.0f);
    Uint32 i = 0;

    // vminq_f32/vmaxq_f32 propagate NaN regardless of operand order.
    if (fvolume == 1.0f) {
        for (; i + 4 <= num_samples; i += 4) {
            float32x4_t s, d;
            SDL_memcpy(&s, src + i * 4u, sizeof(s));
            SDL_memcpy(&d, dst + i * 4u, sizeof(d));
            float32x4_t sample = vaddq_f32(s, d);
            sample = vminq_f32(max_audioval, sample);
            sample = vmaxq_f32(min_audioval, sample);
            SDL_memcpy(dst + i * 4u, &sample, sizeof(sample));
        }
    } else {
        for (; i + 4 <= num_samples; i += 4) {
            float32x4_t s, d;
            SDL_memcpy(&s, src + i * 4u, sizeof(s));
            SDL_memcpy(&d, dst + i * 4u, sizeof(d));
            float32x4_t sample = vaddq_f32(vmulq_n_f32(s, fvolume), d);
            sample = vminq_f32(max_audioval, sample);
            sample = vmaxq_f32(min_audioval, sample);
            SDL_memcpy(dst + i * 4u, &sample, sizeof(sample));
        }
    }

    for (; i < num_samples; ++i) {
        float sample = LoadUnalignedF32(src + i * 4u) * fvolume + LoadUnalignedF32(dst + i * 4u);
        if (sample > 1.0f) {
            sample = 1.0f;
        } else if (sample < -1.0f) {
            sample = -1.0f;
        }
        StoreUnalignedF32(dst + i * 4u, sample);
    }
}
#endif

bool SDL_MixAudio(Uint8 *dst, const Uint8 *src, SDL_AudioFormat format, Uint32 len, float fvolume)
{
    if (len == 0) {
        return true;
    }
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    if (SDL_isnan(fvolume)) {
        return true;
    }

    Sint64 volume = 0;
    if (SDL_AUDIO_ISFLOAT(format)) {
        if (fvolume == 0.0f) {
            return true;
        }
    } else {
        if (SDL_isinf(fvolume)) {
            volume = (fvolume > 0.0f) ? (Sint64)1048576 : -(Sint64)1048576;
        } else {
            const double scaled = (double)fvolume * (double)MIX_MAXVOLUME;
            if (scaled >= 1048576.0) {
                volume = 1048576;
            } else if (scaled <= -1048576.0) {
                volume = -1048576;
            } else {
                volume = (Sint64)SDL_round(scaled);
            }
        }
        if (volume == 0) {
            return true;
        }
    }

    if (format == SDL_AUDIO_F32) {
#ifdef SDL_AVX_INTRINSICS
        if (SDL_HasAVX() && len >= 32u) {
            if (fvolume != 1.0f && SDL_HasFMA3()) {
                SDL_MixAudio_F32_AVX_FMA(dst, src, len / sizeof(float), fvolume);
            } else {
                SDL_MixAudio_F32_AVX(dst, src, len / sizeof(float), fvolume);
            }
            return true;
        }
#endif
#ifdef SDL_SSE_INTRINSICS
        if (SDL_HasSSE()) {
            SDL_MixAudio_F32_SSE(dst, src, len / sizeof(float), fvolume);
            return true;
        }
#endif
#ifdef SDL_NEON_INTRINSICS
        if (SDL_HasNEON()) {
            SDL_MixAudio_F32_NEON(dst, src, len / sizeof(float), fvolume);
            return true;
        }
#endif
    }

    if (format == SDL_AUDIO_S16) {
#ifdef SDL_AVX2_INTRINSICS
        if (SDL_HasAVX2() && len >= 32u && volume >= -32768 && volume <= 32768) {
            SDL_MixAudio_S16_AVX2(dst, src, len / sizeof(Sint16), (int)volume);
            return true;
        }
#endif
#ifdef SDL_SSE2_INTRINSICS
        if (volume == MIX_MAXVOLUME && SDL_HasSSE2()) {
            SDL_MixAudio_S16_Unit_SSE2(dst, src, len / sizeof(Sint16));
            return true;
        }
#endif
    }

    switch (format) {

    case SDL_AUDIO_U8:
    {
        if (volume >= 0 && volume <= MIX_MAXVOLUME) {
            while (len--) {
                const int scaled = (((int)(*src) - 128) * (int)volume) / MIX_MAXVOLUME + 128;
                *dst = mix8[*dst + (Uint8)scaled];
                ++dst;
                ++src;
            }
        } else {
            while (len--) {
                const Sint64 scaled = (((Sint64)(*src) - 128) * volume) / MIX_MAXVOLUME;
                Sint64 sum = (Sint64)(*dst) + scaled;
                if (sum > 255) {
                    sum = 255;
                } else if (sum < 0) {
                    sum = 0;
                }
                *dst = (Uint8)sum;
                ++dst;
                ++src;
            }
        }
    } break;

    case SDL_AUDIO_S8:
    {
        const Sint8 *src8 = (const Sint8 *)src;
        Sint8 *dst8 = (Sint8 *)dst;
        while (len--) {
            const Sint64 scaled = ((Sint64)(*src8) * volume) / MIX_MAXVOLUME;
            Sint64 dst_sample = (Sint64)(*dst8) + scaled;
            if (dst_sample > SDL_MAX_SINT8) {
                dst_sample = SDL_MAX_SINT8;
            } else if (dst_sample < SDL_MIN_SINT8) {
                dst_sample = SDL_MIN_SINT8;
            }
            *dst8 = (Sint8)dst_sample;
            ++dst8;
            ++src8;
        }
    } break;

    case SDL_AUDIO_S16LE:
    {
        len /= 2;
        while (len--) {
            const Sint64 src1 = ((Sint64)SDL_Swap16LE(LoadUnalignedS16(src)) * volume) / MIX_MAXVOLUME;
            const Sint64 src2 = (Sint64)SDL_Swap16LE(LoadUnalignedS16(dst));
            Sint64 dst_sample = src1 + src2;
            src += 2;
            if (dst_sample > SDL_MAX_SINT16) {
                dst_sample = SDL_MAX_SINT16;
            } else if (dst_sample < SDL_MIN_SINT16) {
                dst_sample = SDL_MIN_SINT16;
            }
            StoreUnalignedS16(dst, SDL_Swap16LE((Sint16)dst_sample));
            dst += 2;
        }
    } break;

    case SDL_AUDIO_S16BE:
    {
        len /= 2;
        while (len--) {
            const Sint64 src1 = ((Sint64)SDL_Swap16BE(LoadUnalignedS16(src)) * volume) / MIX_MAXVOLUME;
            const Sint64 src2 = (Sint64)SDL_Swap16BE(LoadUnalignedS16(dst));
            Sint64 dst_sample = src1 + src2;
            src += 2;
            if (dst_sample > SDL_MAX_SINT16) {
                dst_sample = SDL_MAX_SINT16;
            } else if (dst_sample < SDL_MIN_SINT16) {
                dst_sample = SDL_MIN_SINT16;
            }
            StoreUnalignedS16(dst, SDL_Swap16BE((Sint16)dst_sample));
            dst += 2;
        }
    } break;

    case SDL_AUDIO_S32LE:
    {
        len /= 4;
        while (len--) {
            const Sint64 src1 = ((Sint64)((Sint32)SDL_Swap32LE(LoadUnalignedU32(src))) * volume) / MIX_MAXVOLUME;
            const Sint64 src2 = (Sint64)((Sint32)SDL_Swap32LE(LoadUnalignedU32(dst)));
            Sint64 dst_sample = src1 + src2;
            src += 4;
            if (dst_sample > SDL_MAX_SINT32) {
                dst_sample = SDL_MAX_SINT32;
            } else if (dst_sample < SDL_MIN_SINT32) {
                dst_sample = SDL_MIN_SINT32;
            }
            StoreUnalignedU32(dst, SDL_Swap32LE((Uint32)((Sint32)dst_sample)));
            dst += 4;
        }
    } break;

    case SDL_AUDIO_S32BE:
    {
        len /= 4;
        while (len--) {
            const Sint64 src1 = ((Sint64)((Sint32)SDL_Swap32BE(LoadUnalignedU32(src))) * volume) / MIX_MAXVOLUME;
            const Sint64 src2 = (Sint64)((Sint32)SDL_Swap32BE(LoadUnalignedU32(dst)));
            Sint64 dst_sample = src1 + src2;
            src += 4;
            if (dst_sample > SDL_MAX_SINT32) {
                dst_sample = SDL_MAX_SINT32;
            } else if (dst_sample < SDL_MIN_SINT32) {
                dst_sample = SDL_MIN_SINT32;
            }
            StoreUnalignedU32(dst, SDL_Swap32BE((Uint32)((Sint32)dst_sample)));
            dst += 4;
        }
    } break;

    case SDL_AUDIO_F32LE:
    {
        len /= 4;
        while (len--) {
            const float src1 = SDL_SwapFloatLE(LoadUnalignedF32(src)) * fvolume;
            const float src2 = SDL_SwapFloatLE(LoadUnalignedF32(dst));
            float dst_sample = src1 + src2;
            src += 4;
            if (dst_sample > 1.0f) {
                dst_sample = 1.0f;
            } else if (dst_sample < -1.0f) {
                dst_sample = -1.0f;
            }
            StoreUnalignedF32(dst, SDL_SwapFloatLE(dst_sample));
            dst += 4;
        }
    } break;

    case SDL_AUDIO_F32BE:
    {
        len /= 4;
        while (len--) {
            const float src1 = SDL_SwapFloatBE(LoadUnalignedF32(src)) * fvolume;
            const float src2 = SDL_SwapFloatBE(LoadUnalignedF32(dst));
            float dst_sample = src1 + src2;
            src += 4;
            if (dst_sample > 1.0f) {
                dst_sample = 1.0f;
            } else if (dst_sample < -1.0f) {
                dst_sample = -1.0f;
            }
            StoreUnalignedF32(dst, SDL_SwapFloatBE(dst_sample));
            dst += 4;
        }
    } break;

    default: // If this happens... FIXME!
        return SDL_SetError("SDL_MixAudio(): unknown audio format");
    }

    return true;
}
