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

#include "SDL_sysaudio.h"

#include "SDL_audioqueue.h"
#include "SDL_audioresample.h"

#ifndef SDL_INT_MAX
#define SDL_INT_MAX ((int)(~0u>>1))
#endif

#ifdef SDL_AVX512F_INTRINSICS
static void SDL_TARGETING("avx512f") ApplyAudioGain_AVX512F(float *dst, const float *src, int total_samples, float gain)
{
    int i = 0;
    if (total_samples >= 16) {
        const __m512 vgain = _mm512_set1_ps(gain);
        for (; i + 64 <= total_samples; i += 64) {
            _mm512_storeu_ps(&dst[i + 0], _mm512_mul_ps(_mm512_loadu_ps(&src[i + 0]), vgain));
            _mm512_storeu_ps(&dst[i + 16], _mm512_mul_ps(_mm512_loadu_ps(&src[i + 16]), vgain));
            _mm512_storeu_ps(&dst[i + 32], _mm512_mul_ps(_mm512_loadu_ps(&src[i + 32]), vgain));
            _mm512_storeu_ps(&dst[i + 48], _mm512_mul_ps(_mm512_loadu_ps(&src[i + 48]), vgain));
        }
        for (; i + 16 <= total_samples; i += 16) {
            _mm512_storeu_ps(&dst[i], _mm512_mul_ps(_mm512_loadu_ps(&src[i]), vgain));
        }
        _mm256_zeroupper();
    }
    for (; i < total_samples; ++i) {
        dst[i] = src[i] * gain;
    }
}
#endif
#ifdef SDL_AVX_INTRINSICS
static void SDL_TARGETING("avx") ApplyAudioGain_AVX(float *dst, const float *src, int total_samples, float gain)
{
    int i = 0;
    if (total_samples >= 8) {
        const __m256 vgain = _mm256_set1_ps(gain);
        for (; i + 32 <= total_samples; i += 32) {
            _mm256_storeu_ps(&dst[i + 0], _mm256_mul_ps(_mm256_loadu_ps(&src[i + 0]), vgain));
            _mm256_storeu_ps(&dst[i + 8], _mm256_mul_ps(_mm256_loadu_ps(&src[i + 8]), vgain));
            _mm256_storeu_ps(&dst[i + 16], _mm256_mul_ps(_mm256_loadu_ps(&src[i + 16]), vgain));
            _mm256_storeu_ps(&dst[i + 24], _mm256_mul_ps(_mm256_loadu_ps(&src[i + 24]), vgain));
        }
        for (; i + 8 <= total_samples; i += 8) {
            _mm256_storeu_ps(&dst[i], _mm256_mul_ps(_mm256_loadu_ps(&src[i]), vgain));
        }
        _mm256_zeroupper();
    }
    for (; i < total_samples; ++i) {
        dst[i] = src[i] * gain;
    }
}
#endif
#ifdef SDL_SSE_INTRINSICS
static void SDL_TARGETING("sse") ApplyAudioGain_SSE(float *dst, const float *src, int total_samples, float gain)
{
    const __m128 vgain = _mm_set1_ps(gain);
    int i = 0;
    for (; i + 16 <= total_samples; i += 16) {
        _mm_storeu_ps(&dst[i + 0], _mm_mul_ps(_mm_loadu_ps(&src[i + 0]), vgain));
        _mm_storeu_ps(&dst[i + 4], _mm_mul_ps(_mm_loadu_ps(&src[i + 4]), vgain));
        _mm_storeu_ps(&dst[i + 8], _mm_mul_ps(_mm_loadu_ps(&src[i + 8]), vgain));
        _mm_storeu_ps(&dst[i + 12], _mm_mul_ps(_mm_loadu_ps(&src[i + 12]), vgain));
    }
    for (; i + 4 <= total_samples; i += 4) {
        _mm_storeu_ps(&dst[i], _mm_mul_ps(_mm_loadu_ps(&src[i]), vgain));
    }
    for (; i < total_samples; ++i) {
        dst[i] = src[i] * gain;
    }
}
#endif
#ifdef SDL_NEON_INTRINSICS
static void ApplyAudioGain_NEON(float *dst, const float *src, int total_samples, float gain)
{
    int i = 0;
    for (; i + 16 <= total_samples; i += 16) {
        vst1q_f32(&dst[i + 0], vmulq_n_f32(vld1q_f32(&src[i + 0]), gain));
        vst1q_f32(&dst[i + 4], vmulq_n_f32(vld1q_f32(&src[i + 4]), gain));
        vst1q_f32(&dst[i + 8], vmulq_n_f32(vld1q_f32(&src[i + 8]), gain));
        vst1q_f32(&dst[i + 12], vmulq_n_f32(vld1q_f32(&src[i + 12]), gain));
    }
    for (; i + 4 <= total_samples; i += 4) {
        vst1q_f32(&dst[i], vmulq_n_f32(vld1q_f32(&src[i]), gain));
    }
    for (; i < total_samples; ++i) {
        dst[i] = src[i] * gain;
    }
}
#endif

static void ApplyAudioGain(float *dst, const float *src, int total_samples, float gain)
{
#ifdef SDL_AVX512F_INTRINSICS
    if (SDL_HasAVX512F() && total_samples >= 16) {
        ApplyAudioGain_AVX512F(dst, src, total_samples, gain);
        return;
    }
#endif
#ifdef SDL_AVX_INTRINSICS
    if (SDL_HasAVX() && total_samples >= 8) {
        ApplyAudioGain_AVX(dst, src, total_samples, gain);
        return;
    }
#endif
#ifdef SDL_SSE_INTRINSICS
    if (SDL_HasSSE() && total_samples >= 4) {
        ApplyAudioGain_SSE(dst, src, total_samples, gain);
        return;
    }
#endif
#ifdef SDL_NEON_INTRINSICS
    if (SDL_HasNEON() && total_samples >= 4) {
        ApplyAudioGain_NEON(dst, src, total_samples, gain);
        return;
    }
#endif
    for (int i = 0; i < total_samples; ++i) {
        dst[i] = src[i] * gain;
    }
}

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") SDL_ConvertStereoToMono_AVX2(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("stereo", "mono (using AVX2)");

    int i = 0;
    if (num_frames >= 8) {
        const __m256 half = _mm256_set1_ps(0.5f);
        for (; i + 16 <= num_frames; i += 16) {
            const float *s = src + (size_t)i * 2u;
            const __m256 v0 = _mm256_loadu_ps(s + 0);
            const __m256 v1 = _mm256_loadu_ps(s + 8);
            const __m256 v2 = _mm256_loadu_ps(s + 16);
            const __m256 v3 = _mm256_loadu_ps(s + 24);
            const __m256 l0 = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(2, 0, 2, 0));
            const __m256 r0 = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(3, 1, 3, 1));
            const __m256 l1 = _mm256_shuffle_ps(v2, v3, _MM_SHUFFLE(2, 0, 2, 0));
            const __m256 r1 = _mm256_shuffle_ps(v2, v3, _MM_SHUFFLE(3, 1, 3, 1));
            const __m256 m0 = _mm256_mul_ps(_mm256_add_ps(l0, r0), half);
            const __m256 m1 = _mm256_mul_ps(_mm256_add_ps(l1, r1), half);
            _mm256_storeu_ps(dst + i + 0, _mm256_castsi256_ps(_mm256_permute4x64_epi64(_mm256_castps_si256(m0), _MM_SHUFFLE(3, 1, 2, 0))));
            _mm256_storeu_ps(dst + i + 8, _mm256_castsi256_ps(_mm256_permute4x64_epi64(_mm256_castps_si256(m1), _MM_SHUFFLE(3, 1, 2, 0))));
        }
        for (; i + 8 <= num_frames; i += 8) {
            const float *s = src + (size_t)i * 2u;
            const __m256 v0 = _mm256_loadu_ps(s + 0);
            const __m256 v1 = _mm256_loadu_ps(s + 8);
            const __m256 l0 = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(2, 0, 2, 0));
            const __m256 r0 = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(3, 1, 3, 1));
            const __m256 m0 = _mm256_mul_ps(_mm256_add_ps(l0, r0), half);
            _mm256_storeu_ps(dst + i, _mm256_castsi256_ps(_mm256_permute4x64_epi64(_mm256_castps_si256(m0), _MM_SHUFFLE(3, 1, 2, 0))));
        }
        _mm256_zeroupper();
    }
    for (; i < num_frames; ++i) {
        dst[i] = (src[(size_t)i * 2u] + src[(size_t)i * 2u + 1u]) * 0.5f;
    }
}

static void SDL_TARGETING("avx2") SDL_Convert71ToStereo_AVX2(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("7.1", "stereo (using AVX2)");

    const __m256 wL = _mm256_setr_ps(0.211866662f, 0.0f, 0.150266662f, 0.066666670f,
                                     0.181066677f, 0.111066669f, 0.194133341f, 0.085866667f);
    const __m256 wR = _mm256_setr_ps(0.0f, 0.211866662f, 0.150266662f, 0.066666670f,
                                     0.111066669f, 0.181066677f, 0.085866667f, 0.194133341f);
    int i = 0;
    for (; i + 2 <= num_frames; i += 2) {
        const __m256 f0 = _mm256_loadu_ps(src + (size_t)i * 8u + 0);
        const __m256 f1 = _mm256_loadu_ps(src + (size_t)i * 8u + 8);
        const __m256 pL0 = _mm256_mul_ps(f0, wL);
        const __m256 pR0 = _mm256_mul_ps(f0, wR);
        const __m256 pL1 = _mm256_mul_ps(f1, wL);
        const __m256 pR1 = _mm256_mul_ps(f1, wR);
        const __m128 sL0 = _mm_add_ps(_mm256_castps256_ps128(pL0), _mm256_extractf128_ps(pL0, 1));
        const __m128 sR0 = _mm_add_ps(_mm256_castps256_ps128(pR0), _mm256_extractf128_ps(pR0, 1));
        const __m128 sL1 = _mm_add_ps(_mm256_castps256_ps128(pL1), _mm256_extractf128_ps(pL1, 1));
        const __m128 sR1 = _mm_add_ps(_mm256_castps256_ps128(pR1), _mm256_extractf128_ps(pR1, 1));
        const __m128 h0 = _mm_hadd_ps(sL0, sR0);
        const __m128 h1 = _mm_hadd_ps(sL1, sR1);
        _mm_storeu_ps(dst + (size_t)i * 2u, _mm_hadd_ps(h0, h1));
    }
    for (; i < num_frames; ++i) {
        const __m256 f0 = _mm256_loadu_ps(src + (size_t)i * 8u);
        const __m256 pL0 = _mm256_mul_ps(f0, wL);
        const __m256 pR0 = _mm256_mul_ps(f0, wR);
        const __m128 sL0 = _mm_add_ps(_mm256_castps256_ps128(pL0), _mm256_extractf128_ps(pL0, 1));
        const __m128 sR0 = _mm_add_ps(_mm256_castps256_ps128(pR0), _mm256_extractf128_ps(pR0, 1));
        const __m128 h0 = _mm_hadd_ps(sL0, sR0);
        _mm_storel_pi((__m64 *)(dst + (size_t)i * 2u), _mm_hadd_ps(h0, h0));
    }
    _mm256_zeroupper();
}
#endif

#ifdef SDL_AVX_INTRINSICS
static void SDL_TARGETING("avx") SDL_ConvertMonoToStereo_AVX(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("mono", "stereo (using AVX)");

    const bool overlaps = ((uintptr_t)dst < (uintptr_t)(src + num_frames)) && ((uintptr_t)src < (uintptr_t)(dst + (size_t)num_frames * 2u));
    if (!overlaps) {
        int i = 0;
        if (num_frames >= 8) {
            for (; i + 16 <= num_frames; i += 16) {
                const __m256 v0 = _mm256_loadu_ps(src + i + 0);
                const __m256 v1 = _mm256_loadu_ps(src + i + 8);
                const __m256 lo0 = _mm256_unpacklo_ps(v0, v0);
                const __m256 hi0 = _mm256_unpackhi_ps(v0, v0);
                const __m256 lo1 = _mm256_unpacklo_ps(v1, v1);
                const __m256 hi1 = _mm256_unpackhi_ps(v1, v1);
                _mm256_storeu_ps(dst + (size_t)i * 2u + 0, _mm256_permute2f128_ps(lo0, hi0, 0x20));
                _mm256_storeu_ps(dst + (size_t)i * 2u + 8, _mm256_permute2f128_ps(lo0, hi0, 0x31));
                _mm256_storeu_ps(dst + (size_t)i * 2u + 16, _mm256_permute2f128_ps(lo1, hi1, 0x20));
                _mm256_storeu_ps(dst + (size_t)i * 2u + 24, _mm256_permute2f128_ps(lo1, hi1, 0x31));
            }
            for (; i + 8 <= num_frames; i += 8) {
                const __m256 v0 = _mm256_loadu_ps(src + i);
                const __m256 lo0 = _mm256_unpacklo_ps(v0, v0);
                const __m256 hi0 = _mm256_unpackhi_ps(v0, v0);
                _mm256_storeu_ps(dst + (size_t)i * 2u + 0, _mm256_permute2f128_ps(lo0, hi0, 0x20));
                _mm256_storeu_ps(dst + (size_t)i * 2u + 8, _mm256_permute2f128_ps(lo0, hi0, 0x31));
            }
            _mm256_zeroupper();
        }
        for (; i < num_frames; ++i) {
            const float s = src[i];
            dst[(size_t)i * 2u + 0] = s;
            dst[(size_t)i * 2u + 1] = s;
        }
    } else {
        int i = num_frames;
        if (i >= 8) {
            while (i >= 8) {
                i -= 8;
                const __m256 v0 = _mm256_loadu_ps(src + i);
                const __m256 lo0 = _mm256_unpacklo_ps(v0, v0);
                const __m256 hi0 = _mm256_unpackhi_ps(v0, v0);
                _mm256_storeu_ps(dst + (size_t)i * 2u + 0, _mm256_permute2f128_ps(lo0, hi0, 0x20));
                _mm256_storeu_ps(dst + (size_t)i * 2u + 8, _mm256_permute2f128_ps(lo0, hi0, 0x31));
            }
            _mm256_zeroupper();
        }
        while (i > 0) {
            --i;
            const float s = src[i];
            dst[(size_t)i * 2u + 1] = s;
            dst[(size_t)i * 2u + 0] = s;
        }
    }
}
#endif

#ifdef SDL_NEON_INTRINSICS
static void SDL_ConvertStereoToMono_NEON(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("stereo", "mono (using NEON)");
    int i = 0;
    for (; i + 4 <= num_frames; i += 4) {
        const float32x4x2_t lr = vld2q_f32(src + (size_t)i * 2u);
        vst1q_f32(dst + i, vmulq_n_f32(vaddq_f32(lr.val[0], lr.val[1]), 0.5f));
    }
    for (; i < num_frames; ++i) {
        dst[i] = (src[(size_t)i * 2u] + src[(size_t)i * 2u + 1u]) * 0.5f;
    }
}

static void SDL_ConvertMonoToStereo_NEON(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("mono", "stereo (using NEON)");
    int i = num_frames;
    while (i >= 4) {
        i -= 4;
        const float32x4_t v = vld1q_f32(src + i);
        const float32x4x2_t lr = { { v, v } };
        vst2q_f32(dst + (size_t)i * 2u, lr);
    }
    while (i > 0) {
        --i;
        const float s = src[i];
        dst[(size_t)i * 2u + 1] = s;
        dst[(size_t)i * 2u + 0] = s;
    }
}
#endif

#ifdef SDL_SSE3_INTRINSICS
// Convert from stereo to mono. Average left and right.
static void SDL_TARGETING("sse3") SDL_ConvertStereoToMono_SSE3(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("stereo", "mono (using SSE3)");

    const __m128 divby2 = _mm_set1_ps(0.5f);
    int i = num_frames;

    /* Do SSE blocks as long as we have 16 bytes available.
       Just use unaligned load/stores, if the memory at runtime is
       aligned it'll be just as fast on modern processors */
    while (i >= 4) {  // 4 * float32
        _mm_storeu_ps(dst, _mm_mul_ps(_mm_hadd_ps(_mm_loadu_ps(src), _mm_loadu_ps(src + 4)), divby2));
        i -= 4;
        src += 8;
        dst += 4;
    }

    // Finish off any leftovers with scalar operations.
    while (i) {
        *dst = (src[0] + src[1]) * 0.5f;
        dst++;
        i--;
        src += 2;
    }
}
#endif

#ifdef SDL_SSE_INTRINSICS
// Convert from mono to stereo. Duplicate to stereo left and right.
static void SDL_TARGETING("sse") SDL_ConvertMonoToStereo_SSE(float *dst, const float *src, int num_frames)
{
    LOG_DEBUG_AUDIO_CONVERT("mono", "stereo (using SSE)");

    // convert backwards, since output is growing in-place.
    src += (num_frames-4) * 1;
    dst += (num_frames-4) * 2;

    /* Do SSE blocks as long as we have 16 bytes available.
       Just use unaligned load/stores, if the memory at runtime is
       aligned it'll be just as fast on modern processors */
    // convert backwards, since output is growing in-place.
    int i = num_frames;
    while (i >= 4) {                                           // 4 * float32
        const __m128 input = _mm_loadu_ps(src);                // A B C D
        _mm_storeu_ps(dst, _mm_unpacklo_ps(input, input));     // A A B B
        _mm_storeu_ps(dst + 4, _mm_unpackhi_ps(input, input)); // C C D D
        i -= 4;
        src -= 4;
        dst -= 8;
    }

    // Finish off any leftovers with scalar operations.
    src += 3;
    dst += 6;   // adjust for smaller buffers.
    while (i) {  // convert backwards, since output is growing in-place.
        const float srcFC = src[0];
        dst[1] /* FR */ = srcFC;
        dst[0] /* FL */ = srcFC;
        i--;
        src--;
        dst -= 2;
    }
}
#endif

// Include the autogenerated channel converters...
#include "SDL_audio_channel_converters.h"

static bool SDL_IsSupportedAudioFormat(const SDL_AudioFormat fmt)
{
    switch (fmt) {
    case SDL_AUDIO_U8:
    case SDL_AUDIO_S8:
    case SDL_AUDIO_S16LE:
    case SDL_AUDIO_S16BE:
    case SDL_AUDIO_S32LE:
    case SDL_AUDIO_S32BE:
    case SDL_AUDIO_F32LE:
    case SDL_AUDIO_F32BE:
        return true;  // supported.

    default:
        break;
    }

    return false;  // unsupported.
}

static bool SDL_IsSupportedChannelCount(const int channels)
{
    return ((channels >= 1) && (channels <= 8));
}

bool SDL_ChannelMapIsBogus(const int *chmap, int channels)
{
    if (chmap) {
        for (int i = 0; i < channels; i++) {
            const int mapping = chmap[i];
            if ((mapping < -1) || (mapping >= channels)) {
                return true;
            }
        }
    }
    return false;
}

bool SDL_ChannelMapIsDefault(const int *chmap, int channels)
{
    if (chmap) {
        for (int i = 0; i < channels; i++) {
            if (chmap[i] != i) {
                return false;
            }
        }
    }
    return true;
}

// Swizzle audio channels. src and dst can be the same pointer. It does not change the buffer size.
static void SwizzleAudio(const int num_frames, void *dst, const void *src, int channels, const int *map, SDL_AudioFormat fmt)
{
    const int bitsize = (int) SDL_AUDIO_BITSIZE(fmt);

    bool has_null_mappings = false;  // !!! FIXME: calculate this when setting the channel map instead.
    for (int i = 0; i < channels; i++) {
        if (map[i] == -1) {
            has_null_mappings = true;
            break;
        }
    }

    #define CHANNEL_SWIZZLE(bits) { \
        Uint##bits *tdst = (Uint##bits *) dst; /* treat as UintX; we only care about moving bits and not the type here. */ \
        const Uint##bits *tsrc = (const Uint##bits *) src; \
        if (src != dst) {  /* don't need to copy to a temporary frame first. */ \
            if (has_null_mappings) { \
                const Uint##bits silence = (Uint##bits) SDL_GetSilenceValueForFormat(fmt); \
                for (int i = 0; i < num_frames; i++, tsrc += channels, tdst += channels) { \
                    for (int ch = 0; ch < channels; ch++) { \
                        const int m = map[ch]; \
                        tdst[ch] = (m == -1) ? silence : tsrc[m]; \
                    } \
                } \
            } else { \
                for (int i = 0; i < num_frames; i++, tsrc += channels, tdst += channels) { \
                    for (int ch = 0; ch < channels; ch++) { \
                        tdst[ch] = tsrc[map[ch]]; \
                    } \
                } \
            } \
        } else { \
            bool isstack; \
            Uint##bits *tmp = (Uint##bits *) SDL_small_alloc(int, channels, &isstack); /* !!! FIXME: allocate this when setting the channel map instead. */ \
            if (tmp) { \
                if (has_null_mappings) { \
                    const Uint##bits silence = (Uint##bits) SDL_GetSilenceValueForFormat(fmt); \
                    for (int i = 0; i < num_frames; i++, tsrc += channels, tdst += channels) { \
                        for (int ch = 0; ch < channels; ch++) { \
                            const int m = map[ch]; \
                            tmp[ch] = (m == -1) ? silence : tsrc[m]; \
                        } \
                        for (int ch = 0; ch < channels; ch++) { \
                            tdst[ch] = tmp[ch]; \
                        } \
                    } \
                } else { \
                    for (int i = 0; i < num_frames; i++, tsrc += channels, tdst += channels) { \
                        for (int ch = 0; ch < channels; ch++) { \
                            tmp[ch] = tsrc[map[ch]]; \
                        } \
                        for (int ch = 0; ch < channels; ch++) { \
                            tdst[ch] = tmp[ch]; \
                        } \
                    } \
                } \
                SDL_small_free(tmp, isstack); \
            } \
        } \
    }

    switch (bitsize) {
        case 8: CHANNEL_SWIZZLE(8); break;
        case 16: CHANNEL_SWIZZLE(16); break;
        case 32: CHANNEL_SWIZZLE(32); break;
        // we don't currently have int64 or double audio datatypes, so no `case 64` for now.
        default: SDL_assert(!"Unsupported audio datatype size"); break;
    }

    #undef CHANNEL_SWIZZLE
}


// See if swizzling twice with the same map leaves everything where it was. This is not the case for maps that drop channels, for example.
static bool ChannelMapIsSelfInverse(const int *chmap, int channels)
{
    if (chmap) {
        for (int i = 0; i < channels; i++) {
            if ((chmap[i] == -1) || (chmap[chmap[i]] != i)) {
                return false;
            }
        }
    }
    return true;
}

// This does type and channel conversions _but not resampling_ (resampling happens in SDL_AudioStream).
// This does not check parameter validity, (beyond asserts), it expects you did that already!
// All of this has to function as if src==dst==scratch (conversion in-place), but as a convenience
// if you're just going to copy the final output elsewhere, you can specify a different output pointer.
//
// The scratch buffer must be able to store `num_frames * CalculateMaxSampleFrameSize(src_format, src_channels, dst_format, dst_channels)` bytes.
// If the scratch buffer is NULL, this restriction applies to the output buffer instead.
//
// Since this is a convenient point that audio goes through even if it doesn't need format conversion,
// we also handle gain adjustment here, so we don't have to make another pass over the data later.
// Strictly speaking, this is also a "conversion".  :)
void ConvertAudio(int num_frames,
                  const void *src, SDL_AudioFormat src_format, int src_channels, const int *src_map,
                  void *dst, SDL_AudioFormat dst_format, int dst_channels, const int *dst_map,
                  void *scratch, float gain)
{
    SDL_assert(src != NULL);
    SDL_assert(dst != NULL);
    SDL_assert(SDL_IsSupportedAudioFormat(src_format));
    SDL_assert(SDL_IsSupportedAudioFormat(dst_format));
    SDL_assert(SDL_IsSupportedChannelCount(src_channels));
    SDL_assert(SDL_IsSupportedChannelCount(dst_channels));

    if (!num_frames) {
        return;  // no data to convert, quit.
    }

#if DEBUG_AUDIO_CONVERT
    SDL_Log("SDL_AUDIO_CONVERT: Convert format %04x->%04x, channels %u->%u", src_format, dst_format, src_channels, dst_channels);
#endif

    const int dst_bitsize = (int) SDL_AUDIO_BITSIZE(dst_format);
    const int dst_sample_frame_size = (dst_bitsize / 8) * dst_channels;

    const bool chmaps_match = (src_channels == dst_channels) && SDL_AudioChannelMapsEqual(src_channels, src_map, dst_map);
    if (chmaps_match && ChannelMapIsSelfInverse(src_map, src_channels)) {
        src_map = dst_map = NULL;  // NULL both these out so we don't do any unnecessary swizzling.
    }

    /* Type conversion goes like this now:
        - swizzle through source channel map to "standard" layout.
        - byteswap to CPU native format first if necessary.
        - convert to native Float32 if necessary.
        - change channel count if necessary.
        - convert to final data format.
        - byteswap back to foreign format if necessary.
        - swizzle through dest channel map from "standard" layout.

       The expectation is we can process data faster in float32
       (possibly with SIMD), and making several passes over the same
       buffer is likely to be CPU cache-friendly, avoiding the
       biggest performance hit in modern times. Previously we had
       (script-generated) custom converters for every data type and
       it was a bloat on SDL compile times and final library size. */

    // Fast path for zero gain: output is pure silence regardless of source format or channel layout.
    if (gain == 0.0f) {
        SDL_memset(dst, SDL_GetSilenceValueForFormat(dst_format), (size_t)num_frames * dst_sample_frame_size);
        return;
    }

    // swizzle input to "standard" format if necessary.
    if (src_map) {
        void *buf = scratch ? scratch : dst;  // use scratch if available, since it has to be big enough to hold src, unless it's NULL, then dst has to be.
        SwizzleAudio(num_frames, buf, src, src_channels, src_map, src_format);
        src = buf;
    }

    // see if we can skip float conversion entirely.
    if ((src_channels == dst_channels) && (gain == 1.0f)) {
        if (src_format == dst_format) {
            // nothing to do, we're already in the right format, just copy it over if necessary.
            if (dst_map) {
                SwizzleAudio(num_frames, dst, src, dst_channels, dst_map, dst_format);
            } else if (src != dst) {
                SDL_memcpy(dst, src, (size_t)num_frames * (size_t)dst_sample_frame_size);
            }
            return;
        }

        // just a byteswap needed?
        if ((src_format ^ dst_format) == SDL_AUDIO_MASK_BIG_ENDIAN) {
            if (dst_map) {  // do this first, in case we duplicate channels, we can avoid an extra copy if src != dst.
                SwizzleAudio(num_frames, dst, src, dst_channels, dst_map, dst_format);
                src = dst;
            }
            ConvertAudioSwapEndian(dst, src, num_frames * dst_channels, dst_bitsize);
            return;  // all done.
        }
    }

    if (!scratch) {
        scratch = dst;
    }

    const bool srcconvert = src_format != SDL_AUDIO_F32;
    const bool channelconvert = src_channels != dst_channels;
    const bool dstconvert = dst_format != SDL_AUDIO_F32;

    // get us to float format.
    if (srcconvert) {
        void *buf = (channelconvert || dstconvert) ? scratch : dst;
        ConvertAudioToFloat((float *) buf, src, num_frames * src_channels, src_format);
        src = buf;
    }

    // Gain adjustment
    if (gain != 1.0f) {
        float *buf = (float *)((channelconvert || dstconvert) ? scratch : dst);
        const int total_samples = num_frames * src_channels;
        ApplyAudioGain(buf, (const float *)src, total_samples, gain);
        src = buf;
    }

    // Channel conversion

    if (channelconvert) {
        SDL_AudioChannelConverter channel_converter;
        SDL_AudioChannelConverter override = NULL;

        // SDL_IsSupportedChannelCount should have caught these asserts, or we added a new format and forgot to update the table.
        SDL_assert(src_channels <= SDL_arraysize(channel_converters));
        SDL_assert(dst_channels <= SDL_arraysize(channel_converters[0]));

        channel_converter = channel_converters[src_channels - 1][dst_channels - 1];
        SDL_assert(channel_converter != NULL);

        // swap in some SIMD versions for a few of these.
        if (channel_converter == SDL_ConvertStereoToMono) {
            #ifdef SDL_AVX2_INTRINSICS
            if (!override && SDL_HasAVX2() && num_frames >= 8) { override = SDL_ConvertStereoToMono_AVX2; }
            #endif
            #ifdef SDL_SSE3_INTRINSICS
            if (!override && SDL_HasSSE3()) { override = SDL_ConvertStereoToMono_SSE3; }
            #endif
            #ifdef SDL_NEON_INTRINSICS
            if (!override && SDL_HasNEON()) { override = SDL_ConvertStereoToMono_NEON; }
            #endif
        } else if (channel_converter == SDL_ConvertMonoToStereo) {
            #ifdef SDL_AVX_INTRINSICS
            if (!override && SDL_HasAVX() && num_frames >= 8) { override = SDL_ConvertMonoToStereo_AVX; }
            #endif
            #ifdef SDL_SSE_INTRINSICS
            if (!override && SDL_HasSSE()) { override = SDL_ConvertMonoToStereo_SSE; }
            #endif
            #ifdef SDL_NEON_INTRINSICS
            if (!override && SDL_HasNEON()) { override = SDL_ConvertMonoToStereo_NEON; }
            #endif
        } else if (channel_converter == SDL_Convert71ToStereo) {
            #ifdef SDL_AVX2_INTRINSICS
            if (!override && SDL_HasAVX2()) { override = SDL_Convert71ToStereo_AVX2; }
            #endif
        }

        if (override) {
            channel_converter = override;
        }

        void *buf = dstconvert ? scratch : dst;
        channel_converter((float *) buf, (const float *) src, num_frames);
        src = buf;
    }

    // Resampling is not done in here. SDL_AudioStream handles that.

    // Move to final data type.
    if (dstconvert) {
        ConvertAudioFromFloat(dst, (const float *) src, num_frames * dst_channels, dst_format);
        src = dst;
    }

    SDL_assert(src == dst);  // if we got here, we _had_ to have done _something_. Otherwise, we should have memcpy'd!

    if (dst_map) {
        SwizzleAudio(num_frames, dst, src, dst_channels, dst_map, dst_format);
    }
}

// Calculate the largest frame size needed to convert between the two formats.
static int CalculateMaxFrameSize(SDL_AudioFormat src_format, int src_channels, SDL_AudioFormat dst_format, int dst_channels)
{
    const int src_format_size = SDL_AUDIO_BYTESIZE(src_format);
    const int dst_format_size = SDL_AUDIO_BYTESIZE(dst_format);
    const int max_app_format_size = SDL_max(src_format_size, dst_format_size);
    const int max_format_size = SDL_max(max_app_format_size, sizeof (float));  // ConvertAudio and ResampleAudio use floats.
    const int max_channels = SDL_max(src_channels, dst_channels);
    return max_format_size * max_channels;
}

static Sint64 GetAudioStreamResampleRate(SDL_AudioStream *stream, int src_freq, Sint64 resample_offset)
{
    const int dst_freq = stream->dst_spec.freq;
    Sint64 resample_rate;

    if (stream->freq_ratio == 1.0f) {
        if (src_freq == dst_freq && resample_offset == 0) {
            return 0;
        }
        resample_rate = SDL_GetResampleRate(src_freq, dst_freq);
    } else {
        // Don't store the scaled frequency in an int: it can have a fraction, be less than 1, or be too large.
        // Other than that, this does the same as SDL_GetResampleRate().
        const float scaled_freq = (float)src_freq * stream->freq_ratio;
        const double rate = SDL_ceil(((double)scaled_freq * 4294967296.0) / dst_freq);
        const double max_rate = (double)SDL_MAX_SINT32 * 4294967296.0;
        resample_rate = (Sint64)SDL_min(rate, max_rate);
    }
    // If src_freq == dst_freq, and we aren't between frames, don't resample
    if ((resample_rate == 0x100000000) && (resample_offset == 0)) {
        resample_rate = 0;
    }

    return resample_rate;
}

static bool UpdateAudioStreamInputSpec(SDL_AudioStream *stream, const SDL_AudioSpec *spec, const int *chmap)
{
    if (SDL_AudioSpecsEqual(&stream->input_spec, spec, stream->input_chmap, chmap)) {
        return true;
    }

    if (!SDL_ResetAudioQueueHistory(stream->queue, SDL_GetResamplerHistoryFrames())) {
        return false;
    }

    if (!chmap) {
        stream->input_chmap = NULL;
    } else {
        const size_t chmaplen = sizeof (*chmap) * spec->channels;
        stream->input_chmap = stream->input_chmap_storage;
        SDL_memcpy(stream->input_chmap, chmap, chmaplen);
    }

    SDL_copyp(&stream->input_spec, spec);

    return true;
}

SDL_AudioStream *SDL_CreateAudioStream(const SDL_AudioSpec *src_spec, const SDL_AudioSpec *dst_spec)
{
    SDL_ChooseAudioConverters();
    SDL_SetupAudioResampler();

    SDL_AudioStream *result = (SDL_AudioStream *)SDL_calloc(1, sizeof(SDL_AudioStream));
    if (!result) {
        return NULL;
    }

    result->freq_ratio = 1.0f;
    result->gain = 1.0f;
    result->queue = SDL_CreateAudioQueue(16384);

    if (!result->queue) {
        SDL_free(result);
        return NULL;
    }

    result->lock = SDL_CreateMutex();
    if (!result->lock) {
        SDL_DestroyAudioQueue(result->queue);
        SDL_free(result);
        return NULL;
    }

    OnAudioStreamCreated(result);

    if (!SDL_SetAudioStreamFormat(result, src_spec, dst_spec)) {
        SDL_DestroyAudioStream(result);
        return NULL;
    }

    return result;
}

SDL_PropertiesID SDL_GetAudioStreamProperties(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return 0;
    }

    SDL_LockMutex(stream->lock);
    if (stream->props == 0) {
        stream->props = SDL_CreateProperties();
    }
    SDL_UnlockMutex(stream->lock);
    return stream->props;
}

bool SDL_SetAudioStreamGetCallback(SDL_AudioStream *stream, SDL_AudioStreamCallback callback, void *userdata)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);
    stream->get_callback = callback;
    stream->get_callback_userdata = userdata;
    SDL_UnlockMutex(stream->lock);
    return true;
}

bool SDL_SetAudioStreamPutCallback(SDL_AudioStream *stream, SDL_AudioStreamCallback callback, void *userdata)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);
    stream->put_callback = callback;
    stream->put_callback_userdata = userdata;
    SDL_UnlockMutex(stream->lock);
    return true;
}

bool SDL_LockAudioStream(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);
    return true;
}

bool SDL_UnlockAudioStream(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_UnlockMutex(stream->lock);
    return true;
}

bool SDL_GetAudioStreamFormat(SDL_AudioStream *stream, SDL_AudioSpec *src_spec, SDL_AudioSpec *dst_spec)
{
    CHECK_PARAM(!stream) {
        if (src_spec) {
            SDL_zerop(src_spec);
        }
        if (dst_spec) {
            SDL_zerop(dst_spec);
        }
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);
    if (src_spec) {
        SDL_copyp(src_spec, &stream->src_spec);
    }
    if (dst_spec) {
        SDL_copyp(dst_spec, &stream->dst_spec);
    }
    SDL_UnlockMutex(stream->lock);

    if (src_spec && src_spec->format == 0) {
        return SDL_SetError("Stream has no source format");
    } else if (dst_spec && dst_spec->format == 0) {
        return SDL_SetError("Stream has no destination format");
    }

    return true;
}

bool SDL_SetAudioStreamFormat(SDL_AudioStream *stream, const SDL_AudioSpec *src_spec, const SDL_AudioSpec *dst_spec)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    // note that while we've removed the maximum frequency checks, SDL _will_
    // fail to resample to extremely high sample rates correctly. Really high,
    // like 196608000Hz. File a bug.  :P

    if (src_spec) {
        CHECK_PARAM(!SDL_IsSupportedAudioFormat(src_spec->format)) {
            return SDL_InvalidParamError("src_spec->format");
        }
        CHECK_PARAM(!SDL_IsSupportedChannelCount(src_spec->channels)) {
            return SDL_InvalidParamError("src_spec->channels");
        }
        CHECK_PARAM(src_spec->freq <= 0) {
            return SDL_InvalidParamError("src_spec->freq");
        }
    }

    if (dst_spec) {
        CHECK_PARAM(!SDL_IsSupportedAudioFormat(dst_spec->format)) {
            return SDL_InvalidParamError("dst_spec->format");
        }
        CHECK_PARAM(!SDL_IsSupportedChannelCount(dst_spec->channels)) {
            return SDL_InvalidParamError("dst_spec->channels");
        }
        CHECK_PARAM(dst_spec->freq <= 0) {
            return SDL_InvalidParamError("dst_spec->freq");
        }
    }

    SDL_LockMutex(stream->lock);

    // quietly refuse to change the format of the end currently bound to a device.
    if (stream->bound_device) {
        if (stream->bound_device->physical_device->recording) {
            src_spec = NULL;
        } else {
            dst_spec = NULL;
        }
    }

    if (src_spec) {
        if (src_spec->channels != stream->src_spec.channels) {
            SDL_free(stream->src_chmap);
            stream->src_chmap = NULL;
        }
        SDL_copyp(&stream->src_spec, src_spec);
    }

    if (dst_spec) {
        if (dst_spec->channels != stream->dst_spec.channels) {
            SDL_free(stream->dst_chmap);
            stream->dst_chmap = NULL;
        }
        SDL_copyp(&stream->dst_spec, dst_spec);
    }

    SDL_UnlockMutex(stream->lock);

    return true;
}

bool SetAudioStreamChannelMap(SDL_AudioStream *stream, const SDL_AudioSpec *spec, int **stream_chmap, const int *chmap, int channels, int isinput)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    bool result = true;

    SDL_LockMutex(stream->lock);

    if (channels != spec->channels) {
        result = SDL_SetError("Wrong number of channels");
    } else if (!*stream_chmap && !chmap) {
        // already at default, we're good.
    } else if (*stream_chmap && chmap && (SDL_memcmp(*stream_chmap, chmap, sizeof (*chmap) * channels) == 0)) {
        // already have this map, don't allocate/copy it again.
    } else if (SDL_ChannelMapIsBogus(chmap, channels)) {
        result = SDL_SetError("Invalid channel mapping");
    } else {
        if (SDL_ChannelMapIsDefault(chmap, channels)) {
            chmap = NULL;  // just apply a default mapping.
        }
        if (chmap) {
            int *dupmap = SDL_ChannelMapDup(chmap, channels);
            if (!dupmap) {
                result = SDL_SetError("Invalid channel mapping");
            } else {
                SDL_free(*stream_chmap);
                *stream_chmap = dupmap;
            }
        } else {
            SDL_free(*stream_chmap);
            *stream_chmap = NULL;
        }
    }

    SDL_UnlockMutex(stream->lock);
    return result;
}

bool SDL_SetAudioStreamInputChannelMap(SDL_AudioStream *stream, const int *chmap, int channels)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    return SetAudioStreamChannelMap(stream, &stream->src_spec, &stream->src_chmap, chmap, channels, 1);
}

bool SDL_SetAudioStreamOutputChannelMap(SDL_AudioStream *stream, const int *chmap, int channels)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    return SetAudioStreamChannelMap(stream, &stream->dst_spec, &stream->dst_chmap, chmap, channels, 0);
}

int *SDL_GetAudioStreamInputChannelMap(SDL_AudioStream *stream, int *count)
{
    int *result = NULL;
    int channels = 0;
    if (stream) {
        SDL_LockMutex(stream->lock);
        channels = stream->src_spec.channels;
        result = SDL_ChannelMapDup(stream->src_chmap, channels);
        SDL_UnlockMutex(stream->lock);
    }

    if (count) {
        *count = channels;
    }

    return result;
}

int *SDL_GetAudioStreamOutputChannelMap(SDL_AudioStream *stream, int *count)
{
    int *result = NULL;
    int channels = 0;
    if (stream) {
        SDL_LockMutex(stream->lock);
        channels = stream->dst_spec.channels;
        result = SDL_ChannelMapDup(stream->dst_chmap, channels);
        SDL_UnlockMutex(stream->lock);
    }

    if (count) {
        *count = channels;
    }

    return result;
}

float SDL_GetAudioStreamFrequencyRatio(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return 0.0f;
    }

    SDL_LockMutex(stream->lock);
    const float freq_ratio = stream->freq_ratio;
    SDL_UnlockMutex(stream->lock);

    return freq_ratio;
}

bool SDL_SetAudioStreamFrequencyRatio(SDL_AudioStream *stream, float freq_ratio)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    // Picked mostly arbitrarily.
    const float min_freq_ratio = 0.01f;
    const float max_freq_ratio = 100.0f;

    if (!(freq_ratio >= min_freq_ratio)) {  // this is true for NaN, too.
        return SDL_SetError("Frequency ratio is too low");
    } else if (freq_ratio > max_freq_ratio) {
        return SDL_SetError("Frequency ratio is too high");
    }

    SDL_LockMutex(stream->lock);
    stream->freq_ratio = freq_ratio;
    SDL_UnlockMutex(stream->lock);

    return true;
}

float SDL_GetAudioStreamGain(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return -1.0f;
    }

    SDL_LockMutex(stream->lock);
    const float gain = stream->gain;
    SDL_UnlockMutex(stream->lock);

    return gain;
}

bool SDL_SetAudioStreamGain(SDL_AudioStream *stream, float gain)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    CHECK_PARAM(!(gain >= 0.0f)) {  // this is true for NaN, too.
        return SDL_InvalidParamError("gain");
    }

    SDL_LockMutex(stream->lock);
    stream->gain = gain;
    SDL_UnlockMutex(stream->lock);

    return true;
}

static bool CheckAudioStreamIsFullySetup(SDL_AudioStream *stream)
{
    if (stream->src_spec.format == SDL_AUDIO_UNKNOWN) {
        return SDL_SetError("Stream has no source format");
    } else if (stream->dst_spec.format == SDL_AUDIO_UNKNOWN) {
        return SDL_SetError("Stream has no destination format");
    }

    return true;
}

// you MUST hold `stream->lock` when calling this, and validate your parameters!
static bool PutAudioStreamBufferInternal(SDL_AudioStream *stream, const SDL_AudioSpec *spec, const int *chmap, const void *buf, int len, SDL_ReleaseAudioBufferCallback callback, void *userdata)
{
    SDL_AudioTrack *track = NULL;

    if (stream->destroying) {
        return SDL_SetError("Stream is being destroyed");
    }

    if (callback) {
        track = SDL_CreateAudioTrack(stream->queue, spec, chmap, (Uint8 *)buf, len, len, callback, userdata);
        if (!track) {
            return false;
        }
    }

    const int prev_available = stream->put_callback ? SDL_GetAudioStreamAvailable(stream) : 0;

    bool retval = true;

    if (track) {
        SDL_AddTrackToAudioQueue(stream->queue, track);
    } else {
        retval = SDL_WriteToAudioQueue(stream->queue, spec, chmap, (const Uint8 *)buf, len);
    }

    if (retval) {
        if (stream->put_callback) {
            const int newavail = SDL_GetAudioStreamAvailable(stream) - prev_available;
            stream->put_callback(stream->put_callback_userdata, stream, newavail, newavail);
        }
    }

    return retval;
}

static bool PutAudioStreamBuffer(SDL_AudioStream *stream, const void *buf, int len, SDL_ReleaseAudioBufferCallback callback, void *userdata)
{
#if DEBUG_AUDIOSTREAM
    SDL_Log("AUDIOSTREAM: wants to put %d bytes", len);
#endif

    SDL_LockMutex(stream->lock);

    if (!CheckAudioStreamIsFullySetup(stream)) {
        SDL_UnlockMutex(stream->lock);
        return false;
    }

    if ((len % SDL_AUDIO_FRAMESIZE(stream->src_spec)) != 0) {
        SDL_UnlockMutex(stream->lock);
        return SDL_SetError("Can't add partial sample frames");
    }

    const bool retval = PutAudioStreamBufferInternal(stream, &stream->src_spec, stream->src_chmap, buf, len, callback, userdata);

    SDL_UnlockMutex(stream->lock);

    return retval;
}

static void SDLCALL FreeAllocatedAudioBuffer(void *userdata, const void *buf, int len)
{
    SDL_free((void *)buf);
}

bool SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *buf, int len)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    CHECK_PARAM(!buf) {
        return SDL_InvalidParamError("buf");
    }
    CHECK_PARAM(len < 0) {
        return SDL_InvalidParamError("len");
    }

    if (len == 0) {
        return true; // nothing to do.
    }

    // When copying in large amounts of data, try and do as much work as possible
    // outside of the stream lock, otherwise the output device is likely to be starved.
    const int large_input_thresh = 64 * 1024;

    if (len >= large_input_thresh) {
        void *data = SDL_malloc(len);

        if (!data) {
            return false;
        }

        SDL_memcpy(data, buf, len);

        bool ret = PutAudioStreamBuffer(stream, data, len, FreeAllocatedAudioBuffer, NULL);
        if (!ret) {
            SDL_free(data);
        }
        return ret;
    }

    return PutAudioStreamBuffer(stream, buf, len, NULL, NULL);
}


#define GENERIC_INTERLEAVE_FUNCTION(bits) \
    static void InterleaveAudioChannelsGeneric##bits(void *output, const void * const *channel_buffers, const int channels, int num_samples) { \
        Uint8 *dst = (Uint8 *) output; \
        const size_t elem_size = sizeof(Uint##bits); \
        for (int frame = 0; frame < num_samples; frame++) { \
            const size_t offset = (size_t)frame * elem_size; \
            for (int channel = 0; channel < channels; channel++) { \
                SDL_memcpy(dst, (const Uint8 *)channel_buffers[channel] + offset, elem_size); \
                dst += elem_size; \
            } \
        } \
    }

GENERIC_INTERLEAVE_FUNCTION(8)
GENERIC_INTERLEAVE_FUNCTION(16)
GENERIC_INTERLEAVE_FUNCTION(32)
//GENERIC_INTERLEAVE_FUNCTION(64)   (we don't have any 64-bit audio data types at the moment.)
#undef GENERIC_INTERLEAVE_FUNCTION

#define GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION(bits) \
    static void InterleaveAudioChannelsWithNullsGeneric##bits(void *output, const void * const *channel_buffers, const int channels, int num_samples, const int isilence) { \
        const Uint##bits silence = (Uint##bits) isilence; \
        Uint8 *dst = (Uint8 *) output; \
        const size_t elem_size = sizeof(Uint##bits); \
        for (int frame = 0; frame < num_samples; frame++) { \
            const size_t offset = (size_t)frame * elem_size; \
            for (int channel = 0; channel < channels; channel++) { \
                if (channel_buffers[channel]) { \
                    SDL_memcpy(dst, (const Uint8 *)channel_buffers[channel] + offset, elem_size); \
                } else { \
                    SDL_memcpy(dst, &silence, elem_size); \
                } \
                dst += elem_size; \
            } \
        } \
    }

GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION(8)
GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION(16)
GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION(32)
//GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION(64)   (we don't have any 64-bit audio data types at the moment.)
#undef GENERIC_INTERLEAVE_WITH_NULLS_FUNCTION

#ifdef SDL_AVX2_INTRINSICS
static void SDL_TARGETING("avx2") InterleaveStereo32_AVX2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    if (num_samples >= 8) {
        for (; i + 16 <= num_samples; i += 16) {
            const __m256i l0 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 4u));
            const __m256i r0 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 4u));
            const __m256i l1 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 4u + 32u));
            const __m256i r1 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 4u + 32u));
            const __m256i lo0 = _mm256_unpacklo_epi32(l0, r0);
            const __m256i hi0 = _mm256_unpackhi_epi32(l0, r0);
            const __m256i lo1 = _mm256_unpacklo_epi32(l1, r1);
            const __m256i hi1 = _mm256_unpackhi_epi32(l1, r1);
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 0u), _mm256_permute2x128_si256(lo0, hi0, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 32u), _mm256_permute2x128_si256(lo0, hi0, 0x31));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 64u), _mm256_permute2x128_si256(lo1, hi1, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 96u), _mm256_permute2x128_si256(lo1, hi1, 0x31));
        }
        for (; i + 8 <= num_samples; i += 8) {
            const __m256i l0 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 4u));
            const __m256i r0 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 4u));
            const __m256i lo0 = _mm256_unpacklo_epi32(l0, r0);
            const __m256i hi0 = _mm256_unpackhi_epi32(l0, r0);
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 0u), _mm256_permute2x128_si256(lo0, hi0, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 8u + 32u), _mm256_permute2x128_si256(lo0, hi0, 0x31));
        }
        _mm256_zeroupper();
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 8u + 0u, pl + (size_t)i * 4u, 4);
        SDL_memcpy(dst + (size_t)i * 8u + 4u, pr + (size_t)i * 4u, 4);
    }
}

static void SDL_TARGETING("avx2") InterleaveStereo16_AVX2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    if (num_samples >= 16) {
        for (; i + 32 <= num_samples; i += 32) {
            const __m256i l0 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 2u));
            const __m256i r0 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 2u));
            const __m256i l1 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 2u + 32u));
            const __m256i r1 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 2u + 32u));
            const __m256i lo0 = _mm256_unpacklo_epi16(l0, r0);
            const __m256i hi0 = _mm256_unpackhi_epi16(l0, r0);
            const __m256i lo1 = _mm256_unpacklo_epi16(l1, r1);
            const __m256i hi1 = _mm256_unpackhi_epi16(l1, r1);
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 0u), _mm256_permute2x128_si256(lo0, hi0, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 32u), _mm256_permute2x128_si256(lo0, hi0, 0x31));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 64u), _mm256_permute2x128_si256(lo1, hi1, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 96u), _mm256_permute2x128_si256(lo1, hi1, 0x31));
        }
        for (; i + 16 <= num_samples; i += 16) {
            const __m256i l0 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + (size_t)i * 2u));
            const __m256i r0 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + (size_t)i * 2u));
            const __m256i lo0 = _mm256_unpacklo_epi16(l0, r0);
            const __m256i hi0 = _mm256_unpackhi_epi16(l0, r0);
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 0u), _mm256_permute2x128_si256(lo0, hi0, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 4u + 32u), _mm256_permute2x128_si256(lo0, hi0, 0x31));
        }
        _mm256_zeroupper();
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 4u + 0u, pl + (size_t)i * 2u, 2);
        SDL_memcpy(dst + (size_t)i * 4u + 2u, pr + (size_t)i * 2u, 2);
    }
}

static void SDL_TARGETING("avx2") InterleaveStereo8_AVX2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    if (num_samples >= 32) {
        for (; i + 32 <= num_samples; i += 32) {
            const __m256i l0 = _mm256_loadu_si256((const __m256i *)(const void *)(pl + i));
            const __m256i r0 = _mm256_loadu_si256((const __m256i *)(const void *)(pr + i));
            const __m256i lo0 = _mm256_unpacklo_epi8(l0, r0);
            const __m256i hi0 = _mm256_unpackhi_epi8(l0, r0);
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 2u + 0u), _mm256_permute2x128_si256(lo0, hi0, 0x20));
            _mm256_storeu_si256((__m256i *)(void *)(dst + (size_t)i * 2u + 32u), _mm256_permute2x128_si256(lo0, hi0, 0x31));
        }
        _mm256_zeroupper();
    }
    for (; i < num_samples; ++i) {
        dst[(size_t)i * 2u + 0u] = pl[i];
        dst[(size_t)i * 2u + 1u] = pr[i];
    }
}
#endif

#ifdef SDL_SSE2_INTRINSICS
static void SDL_TARGETING("sse2") InterleaveStereo32_SSE2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 4 <= num_samples; i += 4) {
        const __m128i l0 = _mm_loadu_si128((const __m128i *)(const void *)(pl + (size_t)i * 4u));
        const __m128i r0 = _mm_loadu_si128((const __m128i *)(const void *)(pr + (size_t)i * 4u));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 8u + 0u), _mm_unpacklo_epi32(l0, r0));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 8u + 16u), _mm_unpackhi_epi32(l0, r0));
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 8u + 0u, pl + (size_t)i * 4u, 4);
        SDL_memcpy(dst + (size_t)i * 8u + 4u, pr + (size_t)i * 4u, 4);
    }
}

static void SDL_TARGETING("sse2") InterleaveStereo16_SSE2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 8 <= num_samples; i += 8) {
        const __m128i l0 = _mm_loadu_si128((const __m128i *)(const void *)(pl + (size_t)i * 2u));
        const __m128i r0 = _mm_loadu_si128((const __m128i *)(const void *)(pr + (size_t)i * 2u));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 4u + 0u), _mm_unpacklo_epi16(l0, r0));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 4u + 16u), _mm_unpackhi_epi16(l0, r0));
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 4u + 0u, pl + (size_t)i * 2u, 2);
        SDL_memcpy(dst + (size_t)i * 4u + 2u, pr + (size_t)i * 2u, 2);
    }
}

static void SDL_TARGETING("sse2") InterleaveStereo8_SSE2(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 16 <= num_samples; i += 16) {
        const __m128i l0 = _mm_loadu_si128((const __m128i *)(const void *)(pl + i));
        const __m128i r0 = _mm_loadu_si128((const __m128i *)(const void *)(pr + i));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 2u + 0u), _mm_unpacklo_epi8(l0, r0));
        _mm_storeu_si128((__m128i *)(void *)(dst + (size_t)i * 2u + 16u), _mm_unpackhi_epi8(l0, r0));
    }
    for (; i < num_samples; ++i) {
        dst[(size_t)i * 2u + 0u] = pl[i];
        dst[(size_t)i * 2u + 1u] = pr[i];
    }
}
#endif

#ifdef SDL_NEON_INTRINSICS
static void InterleaveStereo32_NEON(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 4 <= num_samples; i += 4) {
        uint32x4x2_t lr;
        SDL_memcpy(&lr.val[0], pl + (size_t)i * 4u, 16);
        SDL_memcpy(&lr.val[1], pr + (size_t)i * 4u, 16);
        vst2q_u32((Uint32 *)(void *)(dst + (size_t)i * 8u), lr);
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 8u + 0u, pl + (size_t)i * 4u, 4);
        SDL_memcpy(dst + (size_t)i * 8u + 4u, pr + (size_t)i * 4u, 4);
    }
}

static void InterleaveStereo16_NEON(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 8 <= num_samples; i += 8) {
        uint16x8x2_t lr;
        SDL_memcpy(&lr.val[0], pl + (size_t)i * 2u, 16);
        SDL_memcpy(&lr.val[1], pr + (size_t)i * 2u, 16);
        vst2q_u16((Uint16 *)(void *)(dst + (size_t)i * 4u), lr);
    }
    for (; i < num_samples; ++i) {
        SDL_memcpy(dst + (size_t)i * 4u + 0u, pl + (size_t)i * 2u, 2);
        SDL_memcpy(dst + (size_t)i * 4u + 2u, pr + (size_t)i * 2u, 2);
    }
}

static void InterleaveStereo8_NEON(void *output, const void *src_l, const void *src_r, int num_samples)
{
    Uint8 *dst = (Uint8 *)output;
    const Uint8 *pl = (const Uint8 *)src_l;
    const Uint8 *pr = (const Uint8 *)src_r;
    int i = 0;
    for (; i + 16 <= num_samples; i += 16) {
        uint8x16x2_t lr;
        lr.val[0] = vld1q_u8(pl + i);
        lr.val[1] = vld1q_u8(pr + i);
        vst2q_u8(dst + (size_t)i * 2u, lr);
    }
    for (; i < num_samples; ++i) {
        dst[(size_t)i * 2u + 0u] = pl[i];
        dst[(size_t)i * 2u + 1u] = pr[i];
    }
}
#endif

static void InterleaveAudioChannels(void *output, const void * const *channel_buffers, int channels, int num_samples, const SDL_AudioSpec *spec)
{
    bool have_null_channel = false;
    void *channels_full[16];

    // if didn't specify enough channels, pad out a channel array with NULLs.
    if ((channels >= 0) && (channels < spec->channels)) {
        have_null_channel = true;
        SDL_assert(SDL_IsSupportedChannelCount(spec->channels));
        SDL_assert(spec->channels <= SDL_arraysize(channels_full));
        SDL_memcpy(channels_full, channel_buffers, channels * sizeof (*channel_buffers));
        SDL_memset(channels_full + channels, 0, (spec->channels - channels) * sizeof (*channel_buffers));
        channel_buffers = (const void * const *) channels_full;
    }

    channels = spec->channels;  // it's either < 0, needs to be clamped to spec->channels, or we just padded it out to spec->channels with channels_full.

    if (!have_null_channel) {
        for (int i = 0; i < channels; i++) {
            if (channel_buffers[i] == NULL) {
                have_null_channel = true;
                break;
            }
        }
    }

    const int bitsize = (int)SDL_AUDIO_BITSIZE(spec->format);

    if (have_null_channel) {
        const int silence = SDL_GetSilenceValueForFormat(spec->format);
        switch (bitsize) {
            case 8: InterleaveAudioChannelsWithNullsGeneric8(output, channel_buffers, channels, num_samples, silence); break;
            case 16: InterleaveAudioChannelsWithNullsGeneric16(output, channel_buffers, channels, num_samples, silence); break;
            case 32: InterleaveAudioChannelsWithNullsGeneric32(output, channel_buffers, channels, num_samples, silence); break;
            //case 64: InterleaveAudioChannelsGeneric64(output, channel_buffers, channels, num_samples); break;  (we don't have any 64-bit audio data types at the moment.)
            default: SDL_assert(!"Missing needed generic audio interleave function!"); SDL_memset(output, 0, (size_t)SDL_AUDIO_FRAMESIZE(*spec) * (size_t)num_samples); break;
        }
    } else {
#if defined(SDL_AVX2_INTRINSICS) || defined(SDL_SSE2_INTRINSICS) || defined(SDL_NEON_INTRINSICS)
        if (channels == 2) {
            const void *src_l = channel_buffers[0];
            const void *src_r = channel_buffers[1];
#ifdef SDL_AVX2_INTRINSICS
            if (SDL_HasAVX2()) {
                if (bitsize == 32 && num_samples >= 8) { InterleaveStereo32_AVX2(output, src_l, src_r, num_samples); return; }
                if (bitsize == 16 && num_samples >= 16) { InterleaveStereo16_AVX2(output, src_l, src_r, num_samples); return; }
                if (bitsize == 8 && num_samples >= 32) { InterleaveStereo8_AVX2(output, src_l, src_r, num_samples); return; }
            }
#endif
#ifdef SDL_SSE2_INTRINSICS
            if (SDL_HasSSE2()) {
                if (bitsize == 32 && num_samples >= 4) { InterleaveStereo32_SSE2(output, src_l, src_r, num_samples); return; }
                if (bitsize == 16 && num_samples >= 8) { InterleaveStereo16_SSE2(output, src_l, src_r, num_samples); return; }
                if (bitsize == 8 && num_samples >= 16) { InterleaveStereo8_SSE2(output, src_l, src_r, num_samples); return; }
            }
#endif
#ifdef SDL_NEON_INTRINSICS
            if (SDL_HasNEON()) {
                if (bitsize == 32 && num_samples >= 4) { InterleaveStereo32_NEON(output, src_l, src_r, num_samples); return; }
                if (bitsize == 16 && num_samples >= 8) { InterleaveStereo16_NEON(output, src_l, src_r, num_samples); return; }
                if (bitsize == 8 && num_samples >= 16) { InterleaveStereo8_NEON(output, src_l, src_r, num_samples); return; }
            }
#endif
        }
#endif
        switch (bitsize) {
            case 8: InterleaveAudioChannelsGeneric8(output, channel_buffers, channels, num_samples); break;
            case 16: InterleaveAudioChannelsGeneric16(output, channel_buffers, channels, num_samples); break;
            case 32: InterleaveAudioChannelsGeneric32(output, channel_buffers, channels, num_samples); break;
            //case 64: InterleaveAudioChannelsGeneric64(output, channel_buffers, channels, num_samples); break;  (we don't have any 64-bit audio data types at the moment.)
            default: SDL_assert(!"Missing needed generic audio interleave function!"); SDL_memset(output, 0, (size_t)SDL_AUDIO_FRAMESIZE(*spec) * (size_t)num_samples); break;
        }
    }
}

bool SDL_PutAudioStreamPlanarData(SDL_AudioStream *stream, const void * const *channel_buffers, int num_channels, int num_samples)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    CHECK_PARAM(!channel_buffers) {
        return SDL_InvalidParamError("channel_buffers");
    }
    CHECK_PARAM(num_samples < 0) {
        return SDL_InvalidParamError("num_samples");
    }

    if (num_samples == 0) {
        return true; // nothing to do.
    }

    // we do the interleaving up front without the lock held, so the audio device doesn't starve while we work.
    //  but we _do_ need to know the current input spec.
    SDL_AudioSpec spec;
    int chmap_copy[SDL_MAX_CHANNELMAP_CHANNELS];
    int *chmap = NULL;
    SDL_LockMutex(stream->lock);
    if (!CheckAudioStreamIsFullySetup(stream)) {
        SDL_UnlockMutex(stream->lock);
        return false;
    }
    SDL_copyp(&spec, &stream->src_spec);
    if (stream->src_chmap) {
        chmap = chmap_copy;
        SDL_memcpy(chmap, stream->src_chmap, sizeof (*chmap) * spec.channels);
    }
    SDL_UnlockMutex(stream->lock);

    if (num_samples > (SDL_INT_MAX / (int) SDL_AUDIO_FRAMESIZE(spec))) {
        return SDL_InvalidParamError("num_samples");
    }

    if ((spec.channels == 1) && (num_channels != 0) && channel_buffers[0]) {  // nothing to interleave, just use the usual function.
        return SDL_PutAudioStreamData(stream, channel_buffers[0], SDL_AUDIO_FRAMESIZE(spec) * num_samples);
    }

    bool retval = false;

    const int len = SDL_AUDIO_FRAMESIZE(spec) * num_samples;
    #if DEBUG_AUDIOSTREAM
    SDL_Log("AUDIOSTREAM: wants to put %d bytes of planar data", len);
    #endif

    // Is the data small enough to just interleave it on the stack and put it through the normal interface?
    #define INTERLEAVE_STACK_SIZE 1024
    Uint32 stackbuf[INTERLEAVE_STACK_SIZE / sizeof(Uint32)];
    void *data = stackbuf;
    SDL_ReleaseAudioBufferCallback callback = NULL;

    if (len > INTERLEAVE_STACK_SIZE) {
        // too big for the stack? Just SDL_malloc a block and interleave into that. To avoid the extra copy, we'll just set it as a
        //  new track in the queue (the distinction is specifying a callback to PutAudioStreamBufferInternal, to release the buffer).
        data = SDL_malloc(len);
        if (!data) {
            return false;
        }
        callback = FreeAllocatedAudioBuffer;
    }

    InterleaveAudioChannels(data, channel_buffers, num_channels, num_samples, &spec);

    // it's okay if the stream format changed on another thread while we didn't hold the lock; PutAudioStreamBufferInternal will notice
    //  and set up a new track with the right format, and the next SDL_PutAudioStreamData will notice that stream->src_spec doesn't
    //  match the new track and set up a new one again. It's a bad idea to change the format on another thread while putting here,
    //  but everything _will_ work out with the format that was (presumably) expected.
    SDL_LockMutex(stream->lock);
    retval = PutAudioStreamBufferInternal(stream, &spec, chmap, data, len, callback, NULL);
    SDL_UnlockMutex(stream->lock);

    if (!retval && callback) {
        SDL_free(data);  // it didn't get into the queue, so the callback won't do this.
    }
    return retval;
}

static void SDLCALL DontFreeThisAudioBuffer(void *userdata, const void *buf, int len)
{
    // We don't own the buffer, but know it will outlive the stream
}

bool SDL_PutAudioStreamDataNoCopy(SDL_AudioStream *stream, const void *buf, int len, SDL_AudioStreamDataCompleteCallback callback, void *userdata)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }
    CHECK_PARAM(!buf) {
        return SDL_InvalidParamError("buf");
    }
    CHECK_PARAM(len < 0) {
        return SDL_InvalidParamError("len");
    }

    if (len == 0) {
        if (callback) {
            callback(userdata, buf, len);
        }
        return true; // nothing to do.
    }

    return PutAudioStreamBuffer(stream, buf, len, callback ? callback : DontFreeThisAudioBuffer, userdata);
}

bool SDL_FlushAudioStream(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);
    SDL_FlushAudioQueue(stream->queue);
    SDL_UnlockMutex(stream->lock);

    return true;
}

/* this does not save the previous contents of stream->work_buffer. It's a work buffer!!
   The returned buffer is aligned/padded for use with SIMD instructions. */
static Uint8 *EnsureAudioStreamWorkBufferSize(SDL_AudioStream *stream, size_t newlen)
{
    if (stream->work_buffer_allocation >= newlen) {
        return stream->work_buffer;
    }

    Uint8 *ptr = (Uint8 *) SDL_aligned_alloc(SDL_GetSIMDAlignment(), newlen);
    if (!ptr) {
        return NULL;  // previous work buffer is still valid!
    }

    SDL_aligned_free(stream->work_buffer);
    stream->work_buffer = ptr;
    stream->work_buffer_allocation = newlen;
    return ptr;
}

static Sint64 NextAudioStreamIter(SDL_AudioStream *stream, void **inout_iter,
    Sint64 *inout_resample_offset, SDL_AudioSpec *out_spec, int **out_chmap, bool *out_flushed)
{
    SDL_AudioSpec spec;
    bool flushed;
    int *chmap;
    size_t queued_bytes = SDL_NextAudioQueueIter(stream->queue, inout_iter, &spec, &chmap, &flushed);

    if (out_spec) {
        SDL_copyp(out_spec, &spec);
    }

    if (out_chmap) {
        *out_chmap = chmap;
    }

    // There is infinite audio available, whether or not we are resampling
    if (queued_bytes == SDL_SIZE_MAX) {
        *inout_resample_offset = 0;

        if (out_flushed) {
            *out_flushed = false;
        }

        return SDL_MAX_SINT32;
    }

    Sint64 resample_offset = *inout_resample_offset;
    Sint64 resample_rate = GetAudioStreamResampleRate(stream, spec.freq, resample_offset);
    Sint64 output_frames = (Sint64)(queued_bytes / SDL_AUDIO_FRAMESIZE(spec));

    if (resample_rate) {
        // Resampling requires padding frames to the left and right of the current position.
        // Past the end of the track, the right padding is filled with silence.
        // But we only want to do that if the track is actually finished (flushed).
        if (!flushed) {
            output_frames -= SDL_GetResamplerPaddingFrames(resample_rate);
        }

        output_frames = SDL_GetResamplerOutputFrames(output_frames, resample_rate, &resample_offset);
    }

    if (flushed) {
        resample_offset = 0;
    }

    *inout_resample_offset = resample_offset;

    if (out_flushed) {
        *out_flushed = flushed;
    }

    return output_frames;
}

// If out_new_track isn't NULL, it says whether data that is added now would start a new track, instead of continuing the last one.
static Sint64 GetAudioStreamAvailableFrames(SDL_AudioStream *stream, Sint64 *out_resample_offset, bool *out_new_track)
{
    void *iter = SDL_BeginAudioQueueIter(stream->queue);

    Sint64 resample_offset = stream->resample_offset;
    Sint64 output_frames = 0;
    SDL_AudioSpec spec;
    int *chmap = NULL;
    bool flushed = true;

    SDL_zero(spec);

    while (iter) {
        output_frames += NextAudioStreamIter(stream, &iter, &resample_offset, &spec, &chmap, &flushed);

        // Already got loads of frames. Just clamp it to something reasonable
        if (output_frames >= SDL_MAX_SINT32) {
            output_frames = SDL_MAX_SINT32;
            break;
        }
    }

    if (out_resample_offset) {
        *out_resample_offset = resample_offset;
    }

    if (out_new_track) {
        *out_new_track = flushed || !SDL_AudioSpecsEqual(&spec, &stream->src_spec, chmap, stream->src_chmap);
    }

    return output_frames;
}

static Sint64 GetAudioStreamHead(SDL_AudioStream *stream, SDL_AudioSpec *out_spec, int **out_chmap, bool *out_flushed)
{
    void *iter = SDL_BeginAudioQueueIter(stream->queue);

    if (!iter) {
        SDL_zerop(out_spec);
        *out_flushed = false;
        return 0;
    }

    Sint64 resample_offset = stream->resample_offset;
    return NextAudioStreamIter(stream, &iter, &resample_offset, out_spec, out_chmap, out_flushed);
}

// Take the work buffer away from the stream, so that something else that runs in the meantime uses its own.
static Uint8 *DetachAudioStreamWorkBuffer(SDL_AudioStream *stream, size_t *allocation)
{
    Uint8 *work_buffer = stream->work_buffer;

    *allocation = stream->work_buffer_allocation;
    stream->work_buffer = NULL;
    stream->work_buffer_allocation = 0;

    return work_buffer;
}

static void ReattachAudioStreamWorkBuffer(SDL_AudioStream *stream, Uint8 *work_buffer, size_t allocation)
{
    SDL_aligned_free(stream->work_buffer);
    stream->work_buffer = work_buffer;
    stream->work_buffer_allocation = allocation;
}

// You must hold stream->lock and validate your parameters before calling this!
// Enough input data MUST be available!
//
// SDL_ReadFromAudioQueue() can call completion callbacks of the app, which can use this stream for anything but destroying it.
// So nothing in here can depend on the state of the stream after that.
static bool GetAudioStreamDataInternal(SDL_AudioStream *stream, void *buf, int output_frames, float gain, Sint64 resample_rate)
{
    const SDL_AudioSpec *src_spec = &stream->input_spec;
    const SDL_AudioSpec *dst_spec = &stream->dst_spec;

    const SDL_AudioFormat src_format = src_spec->format;
    const int src_channels = src_spec->channels;

    const SDL_AudioFormat dst_format = dst_spec->format;
    const int dst_channels = dst_spec->channels;
    int dst_map_copy[SDL_MAX_CHANNELMAP_CHANNELS];
    const int *dst_map = NULL;
    if (stream->dst_chmap) {
        SDL_memcpy(dst_map_copy, stream->dst_chmap, sizeof (*dst_map_copy) * dst_channels);
        dst_map = dst_map_copy;
    }

    const int max_frame_size = CalculateMaxFrameSize(src_format, src_channels, dst_format, dst_channels);

#if DEBUG_AUDIOSTREAM
    SDL_Log("AUDIOSTREAM: asking for %d frames.", output_frames);
#endif

    SDL_assert(output_frames > 0);

    // Not resampling? It's an easy conversion (and maybe not even that!)
    if (resample_rate == 0) {
        Uint8 *work_buffer = NULL;

        // Ensure we have enough scratch space for any conversions or channel-map swizzles (alignment safety)
        if ((src_format != dst_format) || (src_channels != dst_channels) || (gain != 1.0f) || (stream->input_chmap != NULL) || (dst_map != NULL)) {
            work_buffer = EnsureAudioStreamWorkBufferSize(stream, (size_t)output_frames * (size_t)max_frame_size);

            if (!work_buffer) {
                return false;
            }
        }

        if (SDL_ReadFromAudioQueue(stream->queue, (Uint8 *)buf, dst_format, dst_channels, dst_map, 0, output_frames, 0, work_buffer, gain) != buf) {
            return SDL_SetError("Not enough data in queue");
        }

        return true;
    }

    // Time to do some resampling!
    // Calculate the number of input frames necessary for this request.
    // Because resampling happens "between" frames, The same number of output_frames
    // can require a different number of input_frames, depending on the resample_offset.
    // In fact, input_frames can sometimes even be zero when upsampling.
    const int input_frames = (int) SDL_GetResamplerInputFrames(output_frames, resample_rate, stream->resample_offset);

    // Make sure that no size overflows an int below. This leaves more than enough room for the padding and the output.
    if (input_frames > ((SDL_INT_MAX / 2) / max_frame_size)) {
        return SDL_SetError("Input sample rate is too high to resample");
    }

    const int padding_frames = SDL_GetResamplerPaddingFrames(resample_rate);

    const SDL_AudioFormat resample_format = SDL_AUDIO_F32;

    // If increasing channels, do it after resampling, since we'd just
    // do more work to resample duplicate channels. If we're decreasing, do
    // it first so we resample the interpolated data instead of interpolating
    // the resampled data.
    const int resample_channels = SDL_min(src_channels, dst_channels);

    // The size of the frame used when resampling
    const int resample_frame_size = SDL_AUDIO_BYTESIZE(resample_format) * resample_channels;

    // The main portion of the work_buffer can be used to store 3 things:
    // src_sample_frame_size * (left_padding+input_buffer+right_padding)
    //   resample_frame_size * (left_padding+input_buffer+right_padding)
    // dst_sample_frame_size * output_frames
    //
    // ResampleAudio also requires an additional buffer if it can't write straight to the output:
    //   resample_frame_size * output_frames
    //
    // Note, ConvertAudio requires (num_frames * max_sample_frame_size) of scratch space
    const size_t work_buffer_frames = (size_t)input_frames + ((size_t)padding_frames * 2u);
    size_t work_buffer_capacity = work_buffer_frames * (size_t)max_frame_size;
    size_t resample_buffer_offset = 0;
    bool has_resample_buffer = false;

    // Check if we can resample directly into the output buffer.
    // Note, this is just to avoid extra copies.
    // Some other formats may fit directly into the output buffer, but i'd rather process data in a SIMD-aligned buffer.
    if ((dst_format != resample_format) || (dst_channels != resample_channels)) {
        // Allocate space for converting the resampled output to the destination format
        const size_t resample_convert_bytes = (size_t)output_frames * (size_t)max_frame_size;
        work_buffer_capacity = SDL_max(work_buffer_capacity, resample_convert_bytes);

        // SIMD-align the buffer
        const size_t simd_alignment = SDL_GetSIMDAlignment();
        work_buffer_capacity = ((work_buffer_capacity + simd_alignment - 1u) / simd_alignment) * simd_alignment;

        // Allocate space for the resampled output
        const size_t resample_bytes = (size_t)output_frames * (size_t)resample_frame_size;
        resample_buffer_offset = work_buffer_capacity;
        has_resample_buffer = true;
        work_buffer_capacity += resample_bytes;
    }

    if (!EnsureAudioStreamWorkBufferSize(stream, work_buffer_capacity)) {
        return false;
    }

    size_t work_buffer_allocation;
    Uint8 *work_buffer = DetachAudioStreamWorkBuffer(stream, &work_buffer_allocation);

    // This is where SDL_ResampleAudio() will arrive.
    Sint64 resample_offset = stream->resample_offset;
    stream->resample_offset += ((Sint64)output_frames * resample_rate) - ((Sint64)input_frames << 32);

    // adjust gain either before resampling or after, depending on which point has less
    // samples to process.
    const float preresample_gain = (input_frames > output_frames) ? 1.0f : gain;
    const float postresample_gain = (input_frames > output_frames) ? gain : 1.0f;

    // (dst channel map is NULL because we'll do the final swizzle on ConvertAudio after resample.)
    const Uint8 *input_buffer = SDL_ReadFromAudioQueue(stream->queue,
        NULL, resample_format, resample_channels, NULL,
        padding_frames, input_frames, padding_frames, work_buffer, preresample_gain);

    if (!input_buffer) {
        ReattachAudioStreamWorkBuffer(stream, work_buffer, work_buffer_allocation);
        return SDL_SetError("Not enough data in queue (resample)");
    }

    input_buffer += (size_t)padding_frames * (size_t)resample_frame_size;

    // Decide where the resampled output goes
    void *resample_buffer = has_resample_buffer ? (work_buffer + resample_buffer_offset) : buf;

    SDL_ResampleAudio(resample_channels,
                  (const float *)input_buffer, input_frames,
                  (float *)resample_buffer, output_frames,
                  resample_rate, &resample_offset);

    // Convert to the final format, if necessary (src channel map is NULL because SDL_ReadFromAudioQueue already handled this).
    if (resample_buffer != buf || dst_format != resample_format || dst_channels != resample_channels || dst_map != NULL || postresample_gain != 1.0f) {
        ConvertAudio(output_frames, resample_buffer, resample_format, resample_channels, NULL, buf, dst_format, dst_channels, dst_map, work_buffer, postresample_gain);
    }

    ReattachAudioStreamWorkBuffer(stream, work_buffer, work_buffer_allocation);
    return true;
}

// get converted/resampled data from the stream
int SDL_GetAudioStreamDataAdjustGain(SDL_AudioStream *stream, void *voidbuf, int len, float extra_gain)
{
    Uint8 *buf = (Uint8 *) voidbuf;

#if DEBUG_AUDIOSTREAM
    SDL_Log("AUDIOSTREAM: want to get %d converted bytes", len);
#endif

    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return -1;
    }
    CHECK_PARAM(!buf) {
        SDL_InvalidParamError("buf");
        return -1;
    }
    CHECK_PARAM(len < 0) {
        SDL_InvalidParamError("len");
        return -1;
    }

    if (len == 0) {
        return 0; // nothing to do.
    }

    SDL_LockMutex(stream->lock);

    if (!CheckAudioStreamIsFullySetup(stream)) {
        SDL_UnlockMutex(stream->lock);
        return -1;
    }

    const float gain = stream->gain * extra_gain;

    // give the callback a chance to fill in more stream data if it wants.
    if (stream->get_callback) {
        Sint64 total_request = len / SDL_AUDIO_FRAMESIZE(stream->dst_spec);  // start with sample frames desired
        Sint64 additional_request = total_request;

        Sint64 resample_offset = 0;
        bool new_track = false;
        Sint64 available_frames = GetAudioStreamAvailableFrames(stream, &resample_offset, &new_track);

        additional_request -= SDL_min(additional_request, available_frames);

        if (new_track) {
            resample_offset = 0;
        }

        Sint64 resample_rate = GetAudioStreamResampleRate(stream, stream->src_spec.freq, resample_offset);

        if (resample_rate) {
            // The resampler can't output anything before it has the padding on the right, so a new track needs that, too.
            // If more data gets added to the last track, the offset includes what is missing.
            if (new_track && (additional_request > 0)) {
                resample_offset += (Sint64)SDL_GetResamplerPaddingFrames(resample_rate) << 32;
            }
            total_request = SDL_GetResamplerInputFrames(total_request, resample_rate, resample_offset);
            additional_request = SDL_GetResamplerInputFrames(additional_request, resample_rate, resample_offset);
        }

        total_request *= SDL_AUDIO_FRAMESIZE(stream->src_spec);  // convert sample frames to bytes.
        additional_request *= SDL_AUDIO_FRAMESIZE(stream->src_spec);  // convert sample frames to bytes.
        stream->get_callback(stream->get_callback_userdata, stream, (int) SDL_min(additional_request, SDL_INT_MAX), (int) SDL_min(total_request, SDL_INT_MAX));
    }

    // Process the data in chunks to avoid allocating too much memory (and potential integer overflows)
    const int chunk_size = 4096;
    const int max_input_frames = 1024 * 1024;  // one output frame can need many input frames, if the input rate is a lot higher.

    int total = 0;

    while (total < len) {
        // The get callback, and the completion callback of any track, might have changed the output format.
        const int dst_frame_size = SDL_AUDIO_FRAMESIZE(stream->dst_spec);
        if ((len - total) < dst_frame_size) {
            break;  // no room for another sample frame.
        }

        // Audio is processed a track at a time.
        SDL_AudioSpec input_spec;
        int *input_chmap;
        bool flushed;
        const Sint64 available_frames = GetAudioStreamHead(stream, &input_spec, &input_chmap, &flushed);

        if (available_frames == 0) {
            if (flushed) {
                // Do this first, because the completion callbacks of the track might read what comes next.
                SDL_zero(stream->input_spec);
                stream->resample_offset = 0;
                stream->input_chmap = NULL;
                SDL_PopAudioQueueHead(stream->queue);
                continue;
            }
            // There are no frames available, but the track hasn't been flushed, so more might be added later.
            break;
        }

        if (!UpdateAudioStreamInputSpec(stream, &input_spec, input_chmap)) {
            total = total ? total : -1;
            break;
        }

        // Clamp the output length to the maximum currently available.
        // GetAudioStreamDataInternal requires enough input data is available.
        int output_frames = (len - total) / dst_frame_size;
        output_frames = SDL_min(output_frames, chunk_size);
        output_frames = (int) SDL_min(output_frames, available_frames);

        // The app can give us any address, but the converters need one that is aligned to the size of a sample.
        Uint32 aligned_buffer[256];
        void *dst = &buf[total];
        const bool unaligned = ((uintptr_t)dst % SDL_AUDIO_BYTESIZE(stream->dst_spec.format)) != 0;
        if (unaligned) {
            dst = aligned_buffer;
            output_frames = SDL_min(output_frames, (int)sizeof(aligned_buffer) / dst_frame_size);
        }

        const Sint64 resample_rate = GetAudioStreamResampleRate(stream, stream->input_spec.freq, stream->resample_offset);
        if (resample_rate) {
            Sint64 resample_offset = stream->resample_offset;
            const Sint64 max_output_frames = SDL_GetResamplerOutputFrames(max_input_frames, resample_rate, &resample_offset);
            output_frames = (int) SDL_clamp(max_output_frames, 1, output_frames);
        }

        if (!GetAudioStreamDataInternal(stream, dst, output_frames, gain, resample_rate)) {
            total = total ? total : -1;
            break;
        }

        if (unaligned) {
            SDL_memcpy(&buf[total], dst, output_frames * dst_frame_size);
        }
        total += output_frames * dst_frame_size;
    }

    SDL_UnlockMutex(stream->lock);

#if DEBUG_AUDIOSTREAM
    SDL_Log("AUDIOSTREAM: Final result was %d", total);
#endif

    return total;
}

int SDL_GetAudioStreamData(SDL_AudioStream *stream, void *voidbuf, int len)
{
    return SDL_GetAudioStreamDataAdjustGain(stream, voidbuf, len, 1.0f);
}

// number of converted/resampled bytes available for output
int SDL_GetAudioStreamAvailable(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return -1;
    }

    SDL_LockMutex(stream->lock);

    if (!CheckAudioStreamIsFullySetup(stream)) {
        SDL_UnlockMutex(stream->lock);
        return 0;
    }

    Sint64 count = GetAudioStreamAvailableFrames(stream, NULL, NULL);

    // convert from sample frames to bytes in destination format.
    count *= SDL_AUDIO_FRAMESIZE(stream->dst_spec);

    SDL_UnlockMutex(stream->lock);

    // if this overflows an int, just clamp it to a maximum.
    return (int) SDL_min(count, SDL_INT_MAX);
}

// number of sample frames that are currently queued as input.
int SDL_GetAudioStreamQueued(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        SDL_InvalidParamError("stream");
        return -1;
    }

    SDL_LockMutex(stream->lock);

    size_t total = SDL_GetAudioQueueQueued(stream->queue);

    SDL_UnlockMutex(stream->lock);

    // if this overflows an int, just clamp it to a maximum.
    return (int) SDL_min(total, SDL_INT_MAX);
}

bool SDL_ClearAudioStream(SDL_AudioStream *stream)
{
    CHECK_PARAM(!stream) {
        return SDL_InvalidParamError("stream");
    }

    SDL_LockMutex(stream->lock);

    // Do this first, because the completion callbacks of the data might use the stream.
    SDL_zero(stream->input_spec);
    stream->input_chmap = NULL;
    stream->resample_offset = 0;
    SDL_ClearAudioQueue(stream->queue);

    SDL_UnlockMutex(stream->lock);
    return true;
}

void SDL_DestroyAudioStream(SDL_AudioStream *stream)
{
    if (!stream) {
        return;
    }

    SDL_DestroyProperties(stream->props);

    OnAudioStreamDestroy(stream);

    const bool simplified = stream->simplified;
    if (simplified) {
        // Another thread might close the device at any time, which unbinds the stream and frees the device, so this needs the lock.
        SDL_AudioDeviceID devid = 0;
        SDL_LockMutex(stream->lock);
        if (stream->bound_device) {
            SDL_assert(stream->bound_device->simplified);
            devid = stream->bound_device->instance_id;
        }
        SDL_UnlockMutex(stream->lock);

        if (devid) {
            SDL_CloseAudioDevice(devid);  // this will unbind the stream.
        }
    } else {
        SDL_UnbindAudioStream(stream);
    }

    // This calls the completion callbacks of the data that is still queued. They can use the stream, but
    // they can't add more data, because nobody would free that.
    stream->destroying = true;
    SDL_DestroyAudioQueue(stream->queue);

    SDL_aligned_free(stream->work_buffer);
    SDL_free(stream->src_chmap);
    SDL_free(stream->dst_chmap);
    SDL_DestroyMutex(stream->lock);

    SDL_free(stream);
}

bool SDL_ConvertAudioSamples(const SDL_AudioSpec *src_spec, const Uint8 *src_data, int src_len, const SDL_AudioSpec *dst_spec, Uint8 **dst_data, int *dst_len)
{
    if (dst_data) {
        *dst_data = NULL;
    }

    if (dst_len) {
        *dst_len = 0;
    }

    CHECK_PARAM(!src_data) {
        return SDL_InvalidParamError("src_data");
    }
    CHECK_PARAM(src_len < 0) {
        return SDL_InvalidParamError("src_len");
    }
    CHECK_PARAM(!dst_data) {
        return SDL_InvalidParamError("dst_data");
    }
    CHECK_PARAM(!dst_len) {
        return SDL_InvalidParamError("dst_len");
    }

    bool result = false;
    Uint8 *dst = NULL;
    int dstlen = 0;

    SDL_AudioStream *stream = SDL_CreateAudioStream(src_spec, dst_spec);
    if (stream) {
        if (SDL_PutAudioStreamDataNoCopy(stream, src_data, src_len, NULL, NULL) && SDL_FlushAudioStream(stream)) {
            dstlen = SDL_GetAudioStreamAvailable(stream);
            if (dstlen >= 0) {
                dst = (Uint8 *)SDL_malloc(dstlen);
                if (dst) {
                    result = (SDL_GetAudioStreamData(stream, dst, dstlen) == dstlen);
                }
            }
        }
    }

    if (result) {
        *dst_data = dst;
        *dst_len = dstlen;
    } else {
        SDL_free(dst);
    }

    SDL_DestroyAudioStream(stream);
    return result;
}
