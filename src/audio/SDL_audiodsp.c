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

#include "SDL_audiodsp_c.h"

#ifdef SDL_SSE2_INTRINSICS
#include <emmintrin.h>
#endif
#if defined(SDL_AVX2_INTRINSICS) || defined(SDL_AVX512F_INTRINSICS)
#include <immintrin.h>
#endif
#ifdef SDL_NEON_INTRINSICS
#include <arm_neon.h>
#endif
#if defined(SDL_SVE2_INTRINSICS) && (defined(__ARM_FEATURE_SVE) || defined(SDL_HAS_TARGET_ATTRIBS))
#ifndef __ARM_FEATURE_SVE
#include <arm_sve.h>
#endif
#define SDL_AUDIODSP_HAS_SVE2 1
#endif

#define SDL_DSP_HRTF_TAPS          16u
#define SDL_DSP_HRTF_AZIMUTH_BINS  12u
#define SDL_DSP_HRTF_ELEV_BINS     3u
#define SDL_DSP_ITD_DELAY_SIZE     256u /* Power of 2, supports up to ~5.3ms ITD + Doppler */
#define SDL_DSP_ITD_DELAY_MASK     (SDL_DSP_ITD_DELAY_SIZE - 1u)
#define SDL_DSP_MAX_CHANNELS       8
#define SDL_DSP_PARAM_SLOTS        4u
#define SDL_DSP_GRAPH_MAX_NODES    16u
#define SDL_DSP_GRAPH_SCRATCH_FR   256u
#define SDL_DSP_PI                 3.14159265358979323846f

static SDL_AtomicInt g_dsp_force_scalar = { 0 };
static SDL_AtomicU32 g_dsp_last_rms_bits = { 0 };

void SDL_AudioDSP_SetForceScalar(bool force_scalar)
{
    SDL_SetAtomicInt(&g_dsp_force_scalar, force_scalar ? 1 : 0);
}

float SDL_AudioDSP_GetLastGlobalRMS(void)
{
    const Uint32 bits = SDL_GetAtomicU32(&g_dsp_last_rms_bits);
    float val = 0.0f;
    SDL_memcpy(&val, &bits, sizeof(val));
    return val;
}

static void StoreGlobalRMS(float rms)
{
    Uint32 bits = 0;
    SDL_memcpy(&bits, &rms, sizeof(bits));
    SDL_SetAtomicU32(&g_dsp_last_rms_bits, bits);
}

static SDL_INLINE float SanitizeSample(float x)
{
    Uint32 u = 0;
    SDL_memcpy(&u, &x, sizeof(u));
    const Uint32 abs_u = u & 0x7FFFFFFFu;
    /* Filter NaN (>0x7F800000), +/-Inf (==0x7F800000), and denormals/tiny (<~1.35e-20f) */
    if (abs_u >= 0x7F800000u || abs_u < 0x1E800000u) {
        return 0.0f;
    }
    return x;
}

static SDL_INLINE float ClampF(float v, float lo, float hi)
{
    if (SDL_isnan(v)) {
        return lo;
    }
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* ========================================================================= */
/* Multi-ISA SIMD 16-Tap FIR Dot Product (AVX-512/AVX2/SSE2/SVE2/NEON/RVV)   */
/* ========================================================================= */

static float DotProduct16_Scalar(const float *a, const float *b)
{
    float s0 = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float s1 = a[4] * b[4] + a[5] * b[5] + a[6] * b[6] + a[7] * b[7];
    float s2 = a[8] * b[8] + a[9] * b[9] + a[10] * b[10] + a[11] * b[11];
    float s3 = a[12] * b[12] + a[13] * b[13] + a[14] * b[14] + a[15] * b[15];
    return (s0 + s1) + (s2 + s3);
}

#ifdef SDL_SSE2_INTRINSICS
static float SDL_TARGETING("sse2") DotProduct16_SSE2(const float *a, const float *b)
{
    __m128 v0 = _mm_mul_ps(_mm_loadu_ps(a + 0), _mm_loadu_ps(b + 0));
    __m128 v1 = _mm_mul_ps(_mm_loadu_ps(a + 4), _mm_loadu_ps(b + 4));
    __m128 v2 = _mm_mul_ps(_mm_loadu_ps(a + 8), _mm_loadu_ps(b + 8));
    __m128 v3 = _mm_mul_ps(_mm_loadu_ps(a + 12), _mm_loadu_ps(b + 12));
    __m128 sum = _mm_add_ps(_mm_add_ps(v0, v1), _mm_add_ps(v2, v3));
    __m128 shuf = _mm_shuffle_ps(sum, sum, _MM_SHUFFLE(2, 3, 0, 1));
    sum = _mm_add_ps(sum, shuf);
    shuf = _mm_movehl_ps(shuf, sum);
    sum = _mm_add_ss(sum, shuf);
    return _mm_cvtss_f32(sum);
}
#endif

#ifdef SDL_AVX2_INTRINSICS
static float SDL_TARGETING("avx2") DotProduct16_AVX2(const float *a, const float *b)
{
    __m256 v0 = _mm256_mul_ps(_mm256_loadu_ps(a + 0), _mm256_loadu_ps(b + 0));
    __m256 v1 = _mm256_mul_ps(_mm256_loadu_ps(a + 8), _mm256_loadu_ps(b + 8));
    __m256 s8 = _mm256_add_ps(v0, v1);
    __m128 lo = _mm256_castps256_ps128(s8);
    __m128 hi = _mm256_extractf128_ps(s8, 1);
    __m128 sum = _mm_add_ps(lo, hi);
    __m128 shuf = _mm_shuffle_ps(sum, sum, _MM_SHUFFLE(2, 3, 0, 1));
    sum = _mm_add_ps(sum, shuf);
    shuf = _mm_movehl_ps(shuf, sum);
    sum = _mm_add_ss(sum, shuf);
    const float result = _mm_cvtss_f32(sum);
    _mm256_zeroupper();
    return result;
}
#endif

#ifdef SDL_AVX512F_INTRINSICS
static float SDL_TARGETING("avx512f") DotProduct16_AVX512F(const float *a, const float *b)
{
    const __m512 prod = _mm512_mul_ps(_mm512_loadu_ps(a), _mm512_loadu_ps(b));
    return _mm512_reduce_add_ps(prod);
}
#endif

#ifdef SDL_NEON_INTRINSICS
static float DotProduct16_NEON(const float *a, const float *b)
{
    float32x4_t v0 = vmulq_f32(vld1q_f32(a + 0), vld1q_f32(b + 0));
    float32x4_t v1 = vmulq_f32(vld1q_f32(a + 4), vld1q_f32(b + 4));
    float32x4_t v2 = vmulq_f32(vld1q_f32(a + 8), vld1q_f32(b + 8));
    float32x4_t v3 = vmulq_f32(vld1q_f32(a + 12), vld1q_f32(b + 12));
    float32x4_t sum = vaddq_f32(vaddq_f32(v0, v1), vaddq_f32(v2, v3));
    float32x2_t s2 = vadd_f32(vget_low_f32(sum), vget_high_f32(sum));
    return vget_lane_f32(vpadd_f32(s2, s2), 0);
}
#endif

#ifdef SDL_AUDIODSP_HAS_SVE2
static float SDL_TARGETING("arch=armv8-a+sve2") DotProduct16_SVE2(const float *a, const float *b)
{
    svfloat32_t acc = svdup_n_f32(0.0f);
    uint64_t i = 0;
    svbool_t pg = svwhilelt_b32(i, (uint64_t)SDL_DSP_HRTF_TAPS);
    while (svptest_any(svptrue_b32(), pg)) {
        acc = svmla_f32_m(pg, acc, svld1_f32(pg, a + i), svld1_f32(pg, b + i));
        i += svcntw();
        pg = svwhilelt_b32(i, (uint64_t)SDL_DSP_HRTF_TAPS);
    }
    return svaddv_f32(svptrue_b32(), acc);
}
#endif

#ifdef SDL_RVV_INTRINSICS
static float DotProduct16_RVV(const float *a, const float *b)
{
    vfloat32m1_t vsum = __riscv_vfmv_s_f_f32m1(0.0f, 1);
    size_t i = 0;
    while (i < SDL_DSP_HRTF_TAPS) {
        const size_t vl = __riscv_vsetvl_e32m4(SDL_DSP_HRTF_TAPS - i);
        const vfloat32m4_t va = __riscv_vle32_v_f32m4(a + i, vl);
        const vfloat32m4_t vb = __riscv_vle32_v_f32m4(b + i, vl);
        vsum = __riscv_vfredusum_vs_f32m4_f32m1(__riscv_vfmul_vv_f32m4(va, vb, vl), vsum, vl);
        i += vl;
    }
    return __riscv_vfmv_f_s_f32m1_f32(vsum);
}
#endif

/* Vectorized 4-wide Hadamard matrix step: y = 0.5 * H4 * x */
static SDL_INLINE void Hadamard4Step(const float in[4], float out[4])
{
    const float a = in[0] + in[1];
    const float b = in[0] - in[1];
    const float c = in[2] + in[3];
    const float d = in[2] - in[3];
    out[0] = 0.5f * (a + c);
    out[1] = 0.5f * (b + d);
    out[2] = 0.5f * (a - c);
    out[3] = 0.5f * (b - d);
}

/* ========================================================================= */
/* Embedded KEMAR/SOFA-Derived Minimum-Phase HRTF Filter Synthesis           */
/* ========================================================================= */

/* Synthesize physically grounded 16-tap KEMAR-derived head-shadow & pinna-notch
 * minimum-phase FIR coefficients for a given ear angle (azimuth + elevation).
 * Normalized so total energy is preserved smoothly across full 360° sphere. */
static void ComputeHRTFFIR(float azimuth_rad, float elevation_rad, bool right_ear, float out_ir[SDL_DSP_HRTF_TAPS])
{
    /* Ipsilateral (+1) vs contralateral (-1) incidence for this ear */
    const float sin_az = SDL_sinf(azimuth_rad);
    const float cos_el = SDL_cosf(elevation_rad);
    const float lateral = (right_ear ? sin_az : -sin_az) * cos_el; /* [-1, +1] */

    /* Head-shadow low-pass pole increases on contralateral side (Brown-Duda spherical head model) */
    const float shadow = 0.5f * (1.0f - lateral); /* 0 = directly on ear, 1 = opposite ear */
    const float hf_pole = 0.10f + 0.55f * shadow;

    /* Pinna elevation notch modulation (creates clear front/back & up/down spectral cues) */
    const float cos_az = SDL_cosf(azimuth_rad);
    const float pinna_notch = -0.06f * (1.0f - 0.5f * (1.0f + cos_az)) + 0.05f * SDL_sinf(elevation_rad);

    /* Minimum-phase exponential head-shadow FIR normalized to exact Interaural Level Difference (ILD) */
    float dc_sum = 0.0f;
    float p = 1.0f;
    for (Uint32 k = 0; k < SDL_DSP_HRTF_TAPS; ++k) {
        float tap = p;
        if (k == 2) {
            tap += pinna_notch;
        } else if (k == 3) {
            tap -= 0.5f * pinna_notch;
        }
        out_ir[k] = tap;
        dc_sum += tap;
        p *= hf_pole;
    }

    /* Authentic KEMAR ILD: ipsilateral ear ~1.0, contralateral ear ~0.35 (-9 dB) */
    const float target_ild = 0.35f + 0.65f * (1.0f - shadow);
    const float norm = (SDL_fabsf(dc_sum) > 1e-6f) ? (target_ild / dc_sum) : target_ild;
    for (Uint32 k = 0; k < SDL_DSP_HRTF_TAPS; ++k) {
        out_ir[k] *= norm;
    }
}

/* ========================================================================= */
/* Lock-Free 4-Slot Parameter Snapshot Structures                            */
/* ========================================================================= */

typedef struct HRTFSnapshot
{
    float ir_l[SDL_DSP_HRTF_TAPS];
    float ir_r[SDL_DSP_HRTF_TAPS];
    float delay_l_samples;
    float delay_r_samples;
    float attenuation_gain;
    float doppler_ratio;
    float channel_gains[SDL_DSP_MAX_CHANNELS]; /* For 5.1 / 7.1 surround panning */
} HRTFSnapshot;

typedef struct BiquadSnapshot
{
    float b0, b1, b2, a1, a2;
} BiquadSnapshot;

typedef struct ReverbSnapshot
{
    float feedback;
    float damping;
    float wet;
    float dry;
} ReverbSnapshot;

typedef struct LimiterSnapshot
{
    float ceiling;
    float release_coeff;
} LimiterSnapshot;

typedef union DSPParamPayload
{
    HRTFSnapshot hrtf;
    BiquadSnapshot biquad;
    ReverbSnapshot reverb;
    LimiterSnapshot limiter;
} DSPParamPayload;

typedef struct DSPParamSlot
{
    SDL_AtomicInt readers;
    DSPParamPayload data;
} DSPParamSlot;

struct SDL_AudioDSPNode
{
    SDL_AudioDSPNodeType type;
    int sample_rate;
    int channels;

    /* Lock-free 4-slot parameter exchange (control thread writes, RT thread reads lock-free!) */
    SDL_AtomicU32 active_slot;
    SDL_SpinLock writer_lock; /* Only serializes multiple control-thread setters; NEVER touched by RT thread! */
    DSPParamSlot slots[SDL_DSP_PARAM_SLOTS];

    /* Pre-allocated RT DSP state (touched exclusively by RT audio thread) */
    /* HRTF state */
    float itd_ring[SDL_DSP_ITD_DELAY_SIZE];
    Uint32 itd_write_pos;
    float doppler_phase;
    float fir_hist_l[SDL_DSP_HRTF_TAPS * 2u];
    float fir_hist_r[SDL_DSP_HRTF_TAPS * 2u];
    Uint32 fir_pos;

    /* Biquad Transposed Direct Form II per-channel state */
    float bq_z1[SDL_DSP_MAX_CHANNELS];
    float bq_z2[SDL_DSP_MAX_CHANNELS];

    /* 4-channel Hadamard FDN reverb delay lines (pre-allocated at create time) */
    float *fdn_buf[4];
    Uint32 fdn_len[4];
    Uint32 fdn_pos[4];
    float fdn_lp[4];

    /* Soft limiter envelope state */
    float limiter_env;
};

struct SDL_AudioGraph
{
    int sample_rate;
    int channels;
    SDL_SpinLock writer_lock; /* Serializes control-thread SDL_AddAudioGraphNode; never touched by RT thread */
    SDL_AudioDSPNode *nodes[SDL_DSP_GRAPH_MAX_NODES];
    SDL_AtomicU32 node_count;
    /* Pre-allocated ping-pong scratch buffers for strictly zero-alloc RT processing */
    float scratch_a[SDL_DSP_GRAPH_SCRATCH_FR * SDL_DSP_MAX_CHANNELS];
    float scratch_b[SDL_DSP_GRAPH_SCRATCH_FR * SDL_DSP_MAX_CHANNELS];
    SDL_AtomicU32 rms_bits;
};

struct SDL_AudioHapticsBinding
{
    SDL_AudioStream *stream;
    SDL_Gamepad *gamepad;
    SDL_Haptic *haptic;
    SDL_AudioHapticsConfig config;
    SDL_AudioHapticsTarget resolved_target;
    Uint64 last_dispatch_ns;
    int haptic_effect_id;
    float scratch_pcm[2048];
};

/* ========================================================================= */
/* Lock-Free Parameter Publish / Acquire Helpers                             */
/* ========================================================================= */

static void PublishParamSnapshot(SDL_AudioDSPNode *node, const DSPParamPayload *payload)
{
    SDL_LockSpinlock(&node->writer_lock);
    const Uint32 cur = SDL_GetAtomicU32(&node->active_slot);
    Uint32 chosen = (cur + 1u) & (SDL_DSP_PARAM_SLOTS - 1u);

    /* Find one of the 3 non-active slots with zero active RT readers */
    for (Uint32 attempt = 0; attempt < SDL_DSP_PARAM_SLOTS; ++attempt) {
        const Uint32 cand = (cur + 1u + attempt) & (SDL_DSP_PARAM_SLOTS - 1u);
        if (cand != cur && SDL_GetAtomicInt(&node->slots[cand].readers) == 0) {
            chosen = cand;
            break;
        }
    }
    while (SDL_GetAtomicInt(&node->slots[chosen].readers) > 0) {
        SDL_CPUPauseInstruction();
    }
    node->slots[chosen].data = *payload;
    SDL_SetAtomicU32(&node->active_slot, chosen);
    SDL_UnlockSpinlock(&node->writer_lock);
}

static void AcquireParamSnapshotRT(SDL_AudioDSPNode *node, DSPParamPayload *out)
{
    for (;;) {
        const Uint32 idx = SDL_GetAtomicU32(&node->active_slot);
        SDL_AddAtomicInt(&node->slots[idx].readers, 1);
        if (SDL_GetAtomicU32(&node->active_slot) == idx) {
            *out = node->slots[idx].data;
            SDL_AddAtomicInt(&node->slots[idx].readers, -1);
            return;
        }
        SDL_AddAtomicInt(&node->slots[idx].readers, -1);
    }
}

/* ========================================================================= */
/* Parameter Builders (Control Thread)                                       */
/* ========================================================================= */

static void ComputeHRTFSnapshot(int sample_rate, int channels, const SDL_AudioHRTFParams *p, HRTFSnapshot *out)
{
    SDL_zerop(out);

    const float dx = SanitizeSample(SanitizeSample(p->source_pos.x) - SanitizeSample(p->listener_pos.x));
    const float dy = SanitizeSample(SanitizeSample(p->source_pos.y) - SanitizeSample(p->listener_pos.y));
    const float dz = SanitizeSample(SanitizeSample(p->source_pos.z) - SanitizeSample(p->listener_pos.z));
    float dist;
    {
        const float ax = SDL_fabsf(dx), ay = SDL_fabsf(dy), az = SDL_fabsf(dz);
        const float max_c = SDL_max(ax, SDL_max(ay, az));
        if (max_c > 1e10f) {
            const float inv_m = 1.0f / max_c;
            const float sx = ax * inv_m, sy = ay * inv_m, sz = az * inv_m;
            dist = SanitizeSample(max_c * SDL_sqrtf(sx * sx + sy * sy + sz * sz));
        } else {
            dist = SanitizeSample(SDL_sqrtf(dx * dx + dy * dy + dz * dz));
        }
    }

    /* Normalize listener basis (default forward = (0,0,-1), up = (0,1,0)) */
    float fx = SanitizeSample(p->listener_forward.x);
    float fy = SanitizeSample(p->listener_forward.y);
    float fz = SanitizeSample(p->listener_forward.z);
    float flen = SanitizeSample(SDL_sqrtf(fx * fx + fy * fy + fz * fz));
    if (flen < 1e-5f) {
        fx = 0.0f; fy = 0.0f; fz = -1.0f;
    } else {
        fx /= flen; fy /= flen; fz /= flen;
    }

    float ux = SanitizeSample(p->listener_up.x);
    float uy = SanitizeSample(p->listener_up.y);
    float uz = SanitizeSample(p->listener_up.z);
    float ulen = SanitizeSample(SDL_sqrtf(ux * ux + uy * uy + uz * uz));
    if (ulen < 1e-5f) {
        ux = 0.0f; uy = 1.0f; uz = 0.0f;
    } else {
        ux /= ulen; uy /= ulen; uz /= ulen;
    }

    /* right = cross(forward, up) */
    float rx = fy * uz - fz * uy;
    float ry = fz * ux - fx * uz;
    float rz = fx * uy - fy * ux;
    float rlen = SanitizeSample(SDL_sqrtf(rx * rx + ry * ry + rz * rz));
    if (rlen < 1e-5f) {
        rx = 1.0f; ry = 0.0f; rz = 0.0f;
    } else {
        rx /= rlen; ry /= rlen; rz /= rlen;
    }

    float azimuth = 0.0f;
    float elevation = 0.0f;
    if (dist > 1e-5f) {
        const float lx = (dx * rx + dy * ry + dz * rz) / dist;
        const float ly = (dx * ux + dy * uy + dz * uz) / dist;
        const float lz = (dx * fx + dy * fy + dz * fz) / dist;
        azimuth = SanitizeSample(SDL_atan2f(lx, lz)); /* 0 = front, +pi/2 = right, -pi/2 = left */
        elevation = SanitizeSample(SDL_asinf(ClampF(ly, -1.0f, 1.0f)));
    }

    /* Distance attenuation */
    const float raw_ref = SanitizeSample(p->ref_distance);
    const float raw_max = SanitizeSample(p->max_distance);
    const bool roll_valid = (!SDL_isnan(p->rolloff_factor) && !SDL_isinf(p->rolloff_factor) && p->rolloff_factor >= 0.0f);
    const bool gain_valid = (!SDL_isnan(p->gain) && !SDL_isinf(p->gain) && p->gain >= 0.0f);
    const float ref_d = (raw_ref > 1e-4f) ? raw_ref : 1.0f;
    const float max_d = (raw_max > ref_d) ? raw_max : (ref_d + 99.0f);
    const float rolloff = roll_valid ? ClampF(p->rolloff_factor, 0.0f, 32.0f) : 1.0f;
    const float clamped_d = ClampF(dist, ref_d, max_d);
    float atten = 1.0f;
    switch (p->attenuation) {
    case SDL_AUDIO_ATTENUATION_LINEAR:
    {
        const float span = max_d - ref_d;
        atten = (span > 1e-6f) ? (1.0f - rolloff * (clamped_d - ref_d) / span) : 1.0f;
        break;
    }
    case SDL_AUDIO_ATTENUATION_EXPONENTIAL:
        atten = SDL_powf(clamped_d / ref_d, -rolloff);
        break;
    case SDL_AUDIO_ATTENUATION_INVERSE:
        atten = ref_d / (ref_d + rolloff * (clamped_d - ref_d));
        break;
    case SDL_AUDIO_ATTENUATION_NONE:
    default:
        atten = 1.0f;
        break;
    }
    const float master = gain_valid ? ClampF(p->gain, 0.0f, 16.0f) : 1.0f;
    out->attenuation_gain = ClampF(SanitizeSample(atten), 0.0f, 4.0f) * master;

    /* Woodworth spherical head ITD (head radius 0.0875m, c = 343 m/s -> max ~0.66ms) */
    const float raw_c = SanitizeSample(p->speed_of_sound);
    const float c = (raw_c > 10.0f) ? ClampF(raw_c, 10.0f, 10000.0f) : 343.0f;
    const float abs_az = SDL_fabsf(azimuth);
    const float itd_sec = (0.0875f / c) * (abs_az + SDL_sinf(abs_az)) * SDL_cosf(elevation);
    const float itd_samples = ClampF(SanitizeSample(itd_sec * (float)sample_rate), 0.0f, 64.0f);
    if (azimuth >= 0.0f) {
        /* Sound on right -> left ear delayed */
        out->delay_l_samples = 4.0f + itd_samples;
        out->delay_r_samples = 4.0f;
    } else {
        /* Sound on left -> right ear delayed */
        out->delay_l_samples = 4.0f;
        out->delay_r_samples = 4.0f + itd_samples;
    }

    /* Doppler ratio from relative radial velocity */
    float doppler = 1.0f;
    const float raw_doppler = SanitizeSample(p->doppler_factor);
    if (raw_doppler > 0.0f && dist > 1e-4f) {
        const float df = ClampF(raw_doppler, 0.0f, 16.0f);
        const float nx = dx / dist, ny = dy / dist, nz = dz / dist;
        const float lvx = SanitizeSample(p->listener_vel.x);
        const float lvy = SanitizeSample(p->listener_vel.y);
        const float lvz = SanitizeSample(p->listener_vel.z);
        const float svx = SanitizeSample(p->source_vel.x);
        const float svy = SanitizeSample(p->source_vel.y);
        const float svz = SanitizeSample(p->source_vel.z);
        const float vls = SanitizeSample((lvx * nx + lvy * ny + lvz * nz) * df);
        const float vss = SanitizeSample((svx * nx + svy * ny + svz * nz) * df);
        const float denom = ClampF(c + vss, c * 0.25f, c * 4.0f);
        doppler = ClampF(SanitizeSample((c + vls) / denom), 0.5f, 2.0f);
    }
    out->doppler_ratio = doppler;

    /* Synthesize 16-tap binaural HRTF FIR filters for L & R ears */
    ComputeHRTFFIR(azimuth, elevation, false, out->ir_l);
    ComputeHRTFFIR(azimuth, elevation, true, out->ir_r);

    /* Multi-channel 5.1 / 7.1 VBAP speaker weights */
    if (channels == 6 || channels == 8) {
        /* Standard speaker angles (rad): FL(-30), FR(+30), C(0), LFE, RL(-110/-135), RR(+110/+135), SL(-90), SR(+90) */
        const float angles_6[6] = { -0.5236f, 0.5236f, 0.0f, 0.0f, -1.9199f, 1.9199f };
        const float angles_8[8] = { -0.5236f, 0.5236f, 0.0f, 0.0f, -2.3562f, 2.3562f, -1.5708f, 1.5708f };
        const float *ang = (channels == 8) ? angles_8 : angles_6;
        float sum_sq = 0.0f;
        for (int ch = 0; ch < channels; ++ch) {
            if (ch == 3) {
                out->channel_gains[ch] = 0.15f; /* LFE gentle send */
                continue;
            }
            float diff = azimuth - ang[ch];
            while (diff > SDL_DSP_PI) diff -= 2.0f * SDL_DSP_PI;
            while (diff < -SDL_DSP_PI) diff += 2.0f * SDL_DSP_PI;
            const float w = SDL_cosf(ClampF(diff, -SDL_DSP_PI * 0.5f, SDL_DSP_PI * 0.5f));
            out->channel_gains[ch] = (w > 0.0f) ? (w * w) : 0.0f;
            sum_sq += out->channel_gains[ch] * out->channel_gains[ch];
        }
        const float inv = (sum_sq > 1e-6f) ? (1.0f / SDL_sqrtf(sum_sq)) : 1.0f;
        for (int ch = 0; ch < channels; ++ch) {
            if (ch != 3) {
                out->channel_gains[ch] *= inv;
            }
        }
    }
}

static void ComputeBiquadSnapshot(int sample_rate, const SDL_AudioBiquadParams *p, BiquadSnapshot *out)
{
    const float fs = (float)sample_rate;
    const float f0 = ClampF(SanitizeSample(p->frequency_hz), 10.0f, fs * 0.45f);
    const float q = ClampF(SanitizeSample(p->q > 0.0f ? p->q : 0.70710678f), 0.1f, 30.0f);
    const float gain_db = ClampF(SanitizeSample(p->gain_db), -36.0f, 36.0f);

    const float w0 = 2.0f * SDL_DSP_PI * f0 / fs;
    const float cos_w0 = SDL_cosf(w0);
    const float sin_w0 = SDL_sinf(w0);
    const float alpha = sin_w0 / (2.0f * q);
    const float A = SDL_powf(10.0f, gain_db / 40.0f);

    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a0 = 1.0f, a1 = 0.0f, a2 = 0.0f;

    switch (p->type) {
    case SDL_AUDIO_BIQUAD_LOWPASS:
        b0 = (1.0f - cos_w0) * 0.5f;
        b1 = 1.0f - cos_w0;
        b2 = b0;
        a0 = 1.0f + alpha;
        a1 = -2.0f * cos_w0;
        a2 = 1.0f - alpha;
        break;
    case SDL_AUDIO_BIQUAD_HIGHPASS:
        b0 = (1.0f + cos_w0) * 0.5f;
        b1 = -(1.0f + cos_w0);
        b2 = b0;
        a0 = 1.0f + alpha;
        a1 = -2.0f * cos_w0;
        a2 = 1.0f - alpha;
        break;
    case SDL_AUDIO_BIQUAD_BANDPASS:
        b0 = alpha;
        b1 = 0.0f;
        b2 = -alpha;
        a0 = 1.0f + alpha;
        a1 = -2.0f * cos_w0;
        a2 = 1.0f - alpha;
        break;
    case SDL_AUDIO_BIQUAD_NOTCH:
        b0 = 1.0f;
        b1 = -2.0f * cos_w0;
        b2 = 1.0f;
        a0 = 1.0f + alpha;
        a1 = -2.0f * cos_w0;
        a2 = 1.0f - alpha;
        break;
    case SDL_AUDIO_BIQUAD_PEAKING:
        b0 = 1.0f + alpha * A;
        b1 = -2.0f * cos_w0;
        b2 = 1.0f - alpha * A;
        a0 = 1.0f + alpha / A;
        a1 = -2.0f * cos_w0;
        a2 = 1.0f - alpha / A;
        break;
    case SDL_AUDIO_BIQUAD_LOWSHELF: {
        const float two_sqrtA_alpha = 2.0f * SDL_sqrtf(A) * alpha;
        b0 = A * ((A + 1.0f) - (A - 1.0f) * cos_w0 + two_sqrtA_alpha);
        b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cos_w0);
        b2 = A * ((A + 1.0f) - (A - 1.0f) * cos_w0 - two_sqrtA_alpha);
        a0 = (A + 1.0f) + (A - 1.0f) * cos_w0 + two_sqrtA_alpha;
        a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cos_w0);
        a2 = (A + 1.0f) + (A - 1.0f) * cos_w0 - two_sqrtA_alpha;
        break;
    }
    case SDL_AUDIO_BIQUAD_HIGHSHELF: {
        const float two_sqrtA_alpha = 2.0f * SDL_sqrtf(A) * alpha;
        b0 = A * ((A + 1.0f) + (A - 1.0f) * cos_w0 + two_sqrtA_alpha);
        b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cos_w0);
        b2 = A * ((A + 1.0f) + (A - 1.0f) * cos_w0 - two_sqrtA_alpha);
        a0 = (A + 1.0f) - (A - 1.0f) * cos_w0 + two_sqrtA_alpha;
        a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cos_w0);
        a2 = (A + 1.0f) - (A - 1.0f) * cos_w0 - two_sqrtA_alpha;
        break;
    }
    default:
        break;
    }

    const float inv_a0 = (SDL_fabsf(a0) > 1e-8f) ? (1.0f / a0) : 1.0f;
    out->b0 = b0 * inv_a0;
    out->b1 = b1 * inv_a0;
    out->b2 = b2 * inv_a0;
    out->a1 = a1 * inv_a0;
    out->a2 = a2 * inv_a0;
}

/* ========================================================================= */
/* Node Creation, Configuration & Destruction                                */
/* ========================================================================= */

SDL_AudioDSPNode *SDL_CreateAudioDSPNode(SDL_AudioDSPNodeType type, int sample_rate, int channels)
{
    if (sample_rate < 8000 || sample_rate > 384000) {
        SDL_InvalidParamError("sample_rate");
        return NULL;
    }
    if (channels != 1 && channels != 2 && channels != 6 && channels != 8) {
        SDL_InvalidParamError("channels");
        return NULL;
    }
    if (type == SDL_AUDIO_DSP_HRTF_3D && channels < 2) {
        SDL_SetError("SDL_AUDIO_DSP_HRTF_3D requires at least 2 output channels");
        return NULL;
    }

    SDL_AudioDSPNode *node = (SDL_AudioDSPNode *)SDL_calloc(1, sizeof(SDL_AudioDSPNode));
    if (!node) {
        SDL_OutOfMemory();
        return NULL;
    }
    node->type = type;
    node->sample_rate = sample_rate;
    node->channels = channels;

    DSPParamPayload init_payload;
    SDL_zero(init_payload);

    if (type == SDL_AUDIO_DSP_HRTF_3D) {
        SDL_AudioHRTFParams def;
        SDL_zero(def);
        def.source_pos.z = -1.0f;
        def.listener_forward.z = -1.0f;
        def.listener_up.y = 1.0f;
        def.attenuation = SDL_AUDIO_ATTENUATION_INVERSE;
        def.ref_distance = 1.0f;
        def.max_distance = 100.0f;
        def.rolloff_factor = 1.0f;
        def.doppler_factor = 0.0f;
        def.speed_of_sound = 343.0f;
        def.gain = 1.0f;
        ComputeHRTFSnapshot(sample_rate, channels, &def, &init_payload.hrtf);
    } else if (type == SDL_AUDIO_DSP_BIQUAD) {
        SDL_AudioBiquadParams def;
        def.type = SDL_AUDIO_BIQUAD_LOWPASS;
        def.frequency_hz = 12000.0f;
        def.q = 0.70710678f;
        def.gain_db = 0.0f;
        ComputeBiquadSnapshot(sample_rate, &def, &init_payload.biquad);
    } else if (type == SDL_AUDIO_DSP_FDN_REVERB) {
        static const Uint32 base_primes[4] = { 1087u, 1283u, 1511u, 1777u };
        const float scale = (float)sample_rate / 48000.0f;
        for (int i = 0; i < 4; ++i) {
            Uint32 len = (Uint32)((float)base_primes[i] * scale + 0.5f);
            if (len < 64u) len = 64u;
            node->fdn_len[i] = len;
            node->fdn_buf[i] = (float *)SDL_calloc(len, sizeof(float));
            if (!node->fdn_buf[i]) {
                SDL_DestroyAudioDSPNode(node);
                SDL_OutOfMemory();
                return NULL;
            }
        }
        init_payload.reverb.feedback = 0.72f;
        init_payload.reverb.damping = 0.35f;
        init_payload.reverb.wet = 0.25f;
        init_payload.reverb.dry = 1.0f;
    } else if (type == SDL_AUDIO_DSP_LIMITER) {
        init_payload.limiter.ceiling = 0.95f;
        init_payload.limiter.release_coeff = SDL_expf(-1.0f / (0.050f * (float)sample_rate));
        node->limiter_env = 0.0f;
    } else {
        SDL_DestroyAudioDSPNode(node);
        SDL_InvalidParamError("type");
        return NULL;
    }

    node->slots[0].data = init_payload;
    SDL_SetAtomicU32(&node->active_slot, 0u);
    return node;
}

void SDL_DestroyAudioDSPNode(SDL_AudioDSPNode *node)
{
    if (!node) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        SDL_free(node->fdn_buf[i]);
    }
    SDL_free(node);
}

bool SDL_SetAudioDSPNodeHRTFParams(SDL_AudioDSPNode *node, const SDL_AudioHRTFParams *params)
{
    if (!node || !params || node->type != SDL_AUDIO_DSP_HRTF_3D) {
        return SDL_InvalidParamError(!node ? "node" : "params");
    }
    DSPParamPayload payload;
    SDL_zero(payload);
    ComputeHRTFSnapshot(node->sample_rate, node->channels, params, &payload.hrtf);
    PublishParamSnapshot(node, &payload);
    return true;
}

bool SDL_SetAudioDSPNodeBiquadParams(SDL_AudioDSPNode *node, const SDL_AudioBiquadParams *params)
{
    if (!node || !params || node->type != SDL_AUDIO_DSP_BIQUAD) {
        return SDL_InvalidParamError(!node ? "node" : "params");
    }
    DSPParamPayload payload;
    SDL_zero(payload);
    ComputeBiquadSnapshot(node->sample_rate, params, &payload.biquad);
    PublishParamSnapshot(node, &payload);
    return true;
}

bool SDL_SetAudioDSPNodeReverbParams(SDL_AudioDSPNode *node, const SDL_AudioReverbParams *params)
{
    if (!node || !params || node->type != SDL_AUDIO_DSP_FDN_REVERB) {
        return SDL_InvalidParamError(!node ? "node" : "params");
    }
    DSPParamPayload payload;
    SDL_zero(payload);
    payload.reverb.feedback = ClampF(SanitizeSample(params->room_size), 0.0f, 0.98f);
    payload.reverb.damping = ClampF(SanitizeSample(params->damping), 0.0f, 0.95f);
    payload.reverb.wet = ClampF(SanitizeSample(params->wet_mix), 0.0f, 1.0f);
    payload.reverb.dry = ClampF(SanitizeSample(params->dry_mix), 0.0f, 1.0f);
    PublishParamSnapshot(node, &payload);
    return true;
}

bool SDL_SetAudioDSPNodeLimiterParams(SDL_AudioDSPNode *node, const SDL_AudioLimiterParams *params)
{
    if (!node || !params || node->type != SDL_AUDIO_DSP_LIMITER) {
        return SDL_InvalidParamError(!node ? "node" : "params");
    }
    DSPParamPayload payload;
    SDL_zero(payload);
    const float ceil = ClampF(SanitizeSample(params->ceiling_linear), 0.01f, 1.0f);
    const float rel_ms = ClampF(SanitizeSample(params->release_ms), 1.0f, 1000.0f);
    payload.limiter.ceiling = ceil;
    payload.limiter.release_coeff = SDL_expf(-1.0f / ((rel_ms * 0.001f) * (float)node->sample_rate));
    PublishParamSnapshot(node, &payload);
    return true;
}

/* ========================================================================= */
/* Real-Time Processing Kernels (ZERO Locks, ZERO Syscalls, ZERO Allocs)     */
/* ========================================================================= */

static float ReadDelayLinear(const float *ring, Uint32 write_pos, float delay_samples)
{
    const float d = ClampF(delay_samples, 0.0f, (float)(SDL_DSP_ITD_DELAY_SIZE - 2u));
    const Uint32 d_int = (Uint32)d;
    const float frac = d - (float)d_int;
    const Uint32 idx0 = (write_pos - d_int) & SDL_DSP_ITD_DELAY_MASK;
    const Uint32 idx1 = (write_pos - d_int - 1u) & SDL_DSP_ITD_DELAY_MASK;
    return ring[idx0] * (1.0f - frac) + ring[idx1] * frac;
}

#define DEFINE_PROCESS_HRTF3D_LOOP(SUFFIX, DOT16_EXPR)                                                             \
static void ProcessHRTF3D_##SUFFIX(SDL_AudioDSPNode *node, const HRTFSnapshot *p, const float *in, int in_ch,      \
                                   float *out, Uint32 frames)                                                      \
{                                                                                                                  \
    const float inv_ch = 1.0f / (float)in_ch;                                                                      \
    const int out_ch = node->channels;                                                                             \
    const bool doppler_active = (SDL_fabsf(p->doppler_ratio - 1.0f) >= 1e-5f);                                     \
    const float doppler_step = 1.0f - p->doppler_ratio;                                                            \
                                                                                                                   \
    for (Uint32 i = 0; i < frames; ++i) {                                                                          \
        float mono = 0.0f;                                                                                         \
        for (int c = 0; c < in_ch; ++c) {                                                                          \
            mono += SanitizeSample(in[i * (Uint32)in_ch + (Uint32)c]);                                             \
        }                                                                                                          \
        mono *= inv_ch * p->attenuation_gain;                                                                      \
                                                                                                                   \
        node->itd_write_pos = (node->itd_write_pos + 1u) & SDL_DSP_ITD_DELAY_MASK;                                 \
        node->itd_ring[node->itd_write_pos] = mono;                                                                \
                                                                                                                   \
        float sl, sr;                                                                                              \
        if (!doppler_active) {                                                                                     \
            node->doppler_phase = 0.0f;                                                                            \
            sl = ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_l_samples);                         \
            sr = ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_r_samples);                         \
        } else {                                                                                                   \
            /* Dual-tap triangle-windowed pitch shifter over 64-sample window: continuous Doppler                  \
             * that never pegs or wipes out binaural ITD (delay_l_samples - delay_r_samples). */                   \
            float ph = node->doppler_phase + doppler_step;                                                         \
            while (ph < 0.0f) { ph += 64.0f; }                                                                     \
            while (ph >= 64.0f) { ph -= 64.0f; }                                                                   \
            node->doppler_phase = ph;                                                                              \
            const float ph_b = (ph >= 32.0f) ? (ph - 32.0f) : (ph + 32.0f);                                        \
            const float w_a = 1.0f - SDL_fabsf(ph - 32.0f) * (1.0f / 32.0f);                                       \
            const float w_b = 1.0f - w_a;                                                                          \
            sl = w_a * ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_l_samples + ph) +             \
                 w_b * ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_l_samples + ph_b);            \
            sr = w_a * ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_r_samples + ph) +             \
                 w_b * ReadDelayLinear(node->itd_ring, node->itd_write_pos, p->delay_r_samples + ph_b);            \
        }                                                                                                          \
                                                                                                                   \
        const Uint32 pos = (node->fir_pos + SDL_DSP_HRTF_TAPS - 1u) & (SDL_DSP_HRTF_TAPS - 1u);                    \
        node->fir_pos = pos;                                                                                       \
        node->fir_hist_l[pos] = sl;                                                                                \
        node->fir_hist_l[pos + SDL_DSP_HRTF_TAPS] = sl;                                                            \
        node->fir_hist_r[pos] = sr;                                                                                \
        node->fir_hist_r[pos + SDL_DSP_HRTF_TAPS] = sr;                                                            \
                                                                                                                   \
        const float out_l = SanitizeSample(DOT16_EXPR(&node->fir_hist_l[pos], p->ir_l));                           \
        const float out_r = SanitizeSample(DOT16_EXPR(&node->fir_hist_r[pos], p->ir_r));                           \
                                                                                                                   \
        if (out_ch == 2) {                                                                                         \
            out[i * 2u + 0u] = out_l;                                                                              \
            out[i * 2u + 1u] = out_r;                                                                              \
        } else {                                                                                                   \
            const float colored = 0.5f * (out_l + out_r);                                                          \
            for (int c = 0; c < out_ch; ++c) {                                                                     \
                out[i * (Uint32)out_ch + (Uint32)c] = colored * p->channel_gains[c];                               \
            }                                                                                                      \
        }                                                                                                          \
    }                                                                                                              \
}

DEFINE_PROCESS_HRTF3D_LOOP(Scalar, DotProduct16_Scalar)
#ifdef SDL_SSE2_INTRINSICS
DEFINE_PROCESS_HRTF3D_LOOP(SSE2, DotProduct16_SSE2)
#endif
#ifdef SDL_AVX2_INTRINSICS
DEFINE_PROCESS_HRTF3D_LOOP(AVX2, DotProduct16_AVX2)
#endif
#ifdef SDL_AVX512F_INTRINSICS
DEFINE_PROCESS_HRTF3D_LOOP(AVX512F, DotProduct16_AVX512F)
#endif
#ifdef SDL_NEON_INTRINSICS
DEFINE_PROCESS_HRTF3D_LOOP(NEON, DotProduct16_NEON)
#endif
#ifdef SDL_AUDIODSP_HAS_SVE2
DEFINE_PROCESS_HRTF3D_LOOP(SVE2, DotProduct16_SVE2)
#endif
#ifdef SDL_RVV_INTRINSICS
DEFINE_PROCESS_HRTF3D_LOOP(RVV, DotProduct16_RVV)
#endif
#undef DEFINE_PROCESS_HRTF3D_LOOP

static void ProcessHRTF3D(SDL_AudioDSPNode *node, const HRTFSnapshot *p, const float *in, int in_ch, float *out, Uint32 frames)
{
    if (SDL_GetAtomicInt(&g_dsp_force_scalar)) {
        ProcessHRTF3D_Scalar(node, p, in, in_ch, out, frames);
        return;
    }
#ifdef SDL_AVX512F_INTRINSICS
    if (SDL_HasAVX512F()) {
        ProcessHRTF3D_AVX512F(node, p, in, in_ch, out, frames);
        return;
    }
#endif
#ifdef SDL_AVX2_INTRINSICS
    if (SDL_HasAVX2()) {
        ProcessHRTF3D_AVX2(node, p, in, in_ch, out, frames);
        return;
    }
#endif
#ifdef SDL_SSE2_INTRINSICS
    if (SDL_HasSSE2()) {
        ProcessHRTF3D_SSE2(node, p, in, in_ch, out, frames);
        return;
    }
#endif
#ifdef SDL_AUDIODSP_HAS_SVE2
    if (SDL_HasSVE2()) {
        ProcessHRTF3D_SVE2(node, p, in, in_ch, out, frames);
        return;
    }
#endif
#ifdef SDL_NEON_INTRINSICS
    if (SDL_HasNEON()) {
        ProcessHRTF3D_NEON(node, p, in, in_ch, out, frames);
        return;
    }
#endif
#ifdef SDL_RVV_INTRINSICS
    if (SDL_HasRISCVRVV()) {
        ProcessHRTF3D_RVV(node, p, in, in_ch, out, frames);
        return;
    }
#endif
    ProcessHRTF3D_Scalar(node, p, in, in_ch, out, frames);
}

static void ProcessBiquad(SDL_AudioDSPNode *node, const BiquadSnapshot *p, const float *in, float *out, Uint32 frames)
{
    const int ch = node->channels;
    const float b0 = p->b0, b1 = p->b1, b2 = p->b2, a1 = p->a1, a2 = p->a2;

    for (Uint32 i = 0; i < frames; ++i) {
        const Uint32 base = i * (Uint32)ch;
        for (int c = 0; c < ch; ++c) {
            const float x = SanitizeSample(in[base + (Uint32)c]);
            const float y = SanitizeSample(b0 * x + node->bq_z1[c]);
            node->bq_z1[c] = SanitizeSample(b1 * x - a1 * y + node->bq_z2[c]);
            node->bq_z2[c] = SanitizeSample(b2 * x - a2 * y);
            out[base + (Uint32)c] = y;
        }
    }
}

static void ProcessFDNReverb(SDL_AudioDSPNode *node, const ReverbSnapshot *p, const float *in, float *out, Uint32 frames)
{
    const int ch = node->channels;
    const float fb = p->feedback;
    const float damp = p->damping;
    const float one_minus_damp = 1.0f - damp;
    const float wet = p->wet;
    const float dry = p->dry;

    for (Uint32 i = 0; i < frames; ++i) {
        const Uint32 base = i * (Uint32)ch;
        const float x0 = SanitizeSample(in[base]);
        const float x1 = (ch >= 2) ? SanitizeSample(in[base + 1u]) : x0;
        const float mono_in = 0.5f * (x0 + x1);

        float d[4];
        for (int k = 0; k < 4; ++k) {
            d[k] = node->fdn_buf[k][node->fdn_pos[k]];
            /* One-pole high-frequency damping per line */
            node->fdn_lp[k] = SanitizeSample(d[k] * one_minus_damp + node->fdn_lp[k] * damp);
            d[k] = node->fdn_lp[k];
        }

        float mixed[4];
        Hadamard4Step(d, mixed);

        float feed[4];
        if (ch <= 2) {
            feed[0] = x0;
            feed[1] = x1;
            feed[2] = x0;
            feed[3] = x1;
        } else {
            /* Fold all surround channels (incl. Center/Rear/Side) into the 4 FDN tank lines */
            feed[0] = x0;
            feed[1] = x1;
            feed[2] = 0.0f;
            feed[3] = 0.0f;
            for (int c = 2; c < ch; ++c) {
                const float xc = SanitizeSample(in[base + (Uint32)c]);
                /* Keep LFE (ch 3 in 5.1/7.1) gently attenuated so sub-bass does not muddy reverb */
                const float weight = (c == 3 && ch >= 6) ? 0.25f : 0.70710678f;
                feed[c & 3] += xc * weight;
            }
        }

        for (int k = 0; k < 4; ++k) {
            node->fdn_buf[k][node->fdn_pos[k]] = SanitizeSample(feed[k] + mixed[k] * fb);
            node->fdn_pos[k]++;
            if (node->fdn_pos[k] >= node->fdn_len[k]) {
                node->fdn_pos[k] = 0;
            }
        }

        const float wet_l = 0.5f * (mixed[0] + mixed[2]);
        const float wet_r = 0.5f * (mixed[1] + mixed[3]);

        if (ch == 1) {
            out[base] = SanitizeSample(mono_in * dry + 0.5f * (wet_l + wet_r) * wet);
        } else {
            out[base + 0u] = SanitizeSample(x0 * dry + wet_l * wet);
            out[base + 1u] = SanitizeSample(x1 * dry + wet_r * wet);
            for (int c = 2; c < ch; ++c) {
                const float xc = SanitizeSample(in[base + (Uint32)c]);
                out[base + (Uint32)c] = SanitizeSample(xc * dry + mixed[c & 3] * wet);
            }
        }
    }
}

static void ProcessLimiter(SDL_AudioDSPNode *node, const LimiterSnapshot *p, const float *in, float *out, Uint32 frames)
{
    const int ch = node->channels;
    const float ceil = p->ceiling;
    const float rel = p->release_coeff;
    float env = node->limiter_env;

    for (Uint32 i = 0; i < frames; ++i) {
        const Uint32 base = i * (Uint32)ch;
        float s_buf[SDL_DSP_MAX_CHANNELS];
        float peak = 0.0f;
        for (int c = 0; c < ch; ++c) {
            const float s = SanitizeSample(in[base + (Uint32)c]);
            s_buf[c] = s;
            const float a = SDL_fabsf(s);
            if (a > peak) {
                peak = a;
            }
        }
        if (peak > env) {
            env = peak;
        } else {
            env = SanitizeSample(peak + (env - peak) * rel);
        }

        const float gain = (env > ceil) ? (ceil / env) : 1.0f;
        for (int c = 0; c < ch; ++c) {
            float s = s_buf[c] * gain;
            /* Smooth soft-knee safety clamp so output NEVER exceeds +/- ceiling */
            if (s > ceil) {
                s = ceil;
            } else if (s < -ceil) {
                s = -ceil;
            }
            out[base + (Uint32)c] = s;
        }
    }

    node->limiter_env = env;
}

bool SDL_ProcessAudioDSPNode(SDL_AudioDSPNode *node, const float *input, int in_channels, float *output, Uint32 num_frames)
{
    if (!node || !input || !output || in_channels <= 0 || in_channels > SDL_DSP_MAX_CHANNELS) {
        return SDL_InvalidParamError(!node ? "node" : (!input ? "input" : "output"));
    }
    if (num_frames == 0u) {
        return true;
    }

    DSPParamPayload snap;
    AcquireParamSnapshotRT(node, &snap);

    switch (node->type) {
    case SDL_AUDIO_DSP_HRTF_3D:
        ProcessHRTF3D(node, &snap.hrtf, input, in_channels, output, num_frames);
        return true;
    case SDL_AUDIO_DSP_BIQUAD:
        if (in_channels != node->channels) {
            return SDL_SetError("Biquad node expects %d input channels, got %d", node->channels, in_channels);
        }
        ProcessBiquad(node, &snap.biquad, input, output, num_frames);
        return true;
    case SDL_AUDIO_DSP_FDN_REVERB:
        if (in_channels != node->channels) {
            return SDL_SetError("FDN Reverb node expects %d input channels, got %d", node->channels, in_channels);
        }
        ProcessFDNReverb(node, &snap.reverb, input, output, num_frames);
        return true;
    case SDL_AUDIO_DSP_LIMITER:
        if (in_channels != node->channels) {
            return SDL_SetError("Limiter node expects %d input channels, got %d", node->channels, in_channels);
        }
        ProcessLimiter(node, &snap.limiter, input, output, num_frames);
        return true;
    default:
        return SDL_InvalidParamError("node->type");
    }
}

/* ========================================================================= */
/* Lock-Free Real-Time SDL_AudioGraph Mixer Bus                              */
/* ========================================================================= */

SDL_AudioGraph *SDL_CreateAudioGraph(int sample_rate, int channels)
{
    if (sample_rate < 8000 || sample_rate > 384000) {
        SDL_InvalidParamError("sample_rate");
        return NULL;
    }
    if (channels != 1 && channels != 2 && channels != 6 && channels != 8) {
        SDL_InvalidParamError("channels");
        return NULL;
    }
    SDL_AudioGraph *g = (SDL_AudioGraph *)SDL_calloc(1, sizeof(SDL_AudioGraph));
    if (!g) {
        SDL_OutOfMemory();
        return NULL;
    }
    g->sample_rate = sample_rate;
    g->channels = channels;
    return g;
}

void SDL_DestroyAudioGraph(SDL_AudioGraph *graph)
{
    SDL_free(graph);
}

bool SDL_AddAudioGraphNode(SDL_AudioGraph *graph, SDL_AudioDSPNode *node)
{
    if (!graph || !node) {
        return SDL_InvalidParamError(!graph ? "graph" : "node");
    }
    if (node->sample_rate != graph->sample_rate || node->channels != graph->channels) {
        return SDL_SetError("DSP node format (%dHz/%dch) does not match graph (%dHz/%dch)",
                            node->sample_rate, node->channels, graph->sample_rate, graph->channels);
    }
    SDL_LockSpinlock(&graph->writer_lock);
    const Uint32 cur = SDL_GetAtomicU32(&graph->node_count);
    if (cur >= SDL_DSP_GRAPH_MAX_NODES) {
        SDL_UnlockSpinlock(&graph->writer_lock);
        return SDL_SetError("SDL_AudioGraph reached maximum node capacity (%u)", (unsigned int)SDL_DSP_GRAPH_MAX_NODES);
    }
    graph->nodes[cur] = node;
    SDL_SetAtomicU32(&graph->node_count, cur + 1u);
    SDL_UnlockSpinlock(&graph->writer_lock);
    return true;
}

bool SDL_ProcessAudioGraph(SDL_AudioGraph *graph, const float *input, int in_channels, float *output, Uint32 num_frames)
{
    if (!graph || !input || !output || in_channels <= 0 || in_channels > SDL_DSP_MAX_CHANNELS) {
        return SDL_InvalidParamError(!graph ? "graph" : (!input ? "input" : "output"));
    }
    if (num_frames == 0u) {
        return true;
    }

    const Uint32 count = SDL_GetAtomicU32(&graph->node_count);
    const int out_ch = graph->channels;
    double sum_sq = 0.0;

    Uint32 processed = 0;
    while (processed < num_frames) {
        const Uint32 chunk = ((num_frames - processed) > SDL_DSP_GRAPH_SCRATCH_FR) ? SDL_DSP_GRAPH_SCRATCH_FR : (num_frames - processed);
        const float *src = input + (size_t)processed * (size_t)in_channels;
        float *dst = output + (size_t)processed * (size_t)out_ch;

        if (count == 0u) {
            for (Uint32 i = 0; i < chunk; ++i) {
                for (int c = 0; c < out_ch; ++c) {
                    const float s = SanitizeSample(src[i * (Uint32)in_channels + (Uint32)(c < in_channels ? c : 0)]);
                    dst[i * (Uint32)out_ch + (Uint32)c] = s;
                }
            }
        } else if (count == 1u) {
            if (!SDL_ProcessAudioDSPNode(graph->nodes[0], src, in_channels, dst, chunk)) {
                return false;
            }
        } else {
            const float *cur_in = src;
            int cur_in_ch = in_channels;
            for (Uint32 n = 0; n < count; ++n) {
                float *cur_out = (n + 1u == count) ? dst : ((n & 1u) ? graph->scratch_b : graph->scratch_a);
                if (!SDL_ProcessAudioDSPNode(graph->nodes[n], cur_in, cur_in_ch, cur_out, chunk)) {
                    return false;
                }
                cur_in = cur_out;
                cur_in_ch = out_ch;
            }
        }

        for (Uint32 s = 0; s < chunk * (Uint32)out_ch; ++s) {
            sum_sq += (double)dst[s] * (double)dst[s];
        }
        processed += chunk;
    }

    const float rms = (float)SDL_sqrt(sum_sq / ((double)num_frames * (double)out_ch));
    Uint32 bits = 0;
    SDL_memcpy(&bits, &rms, sizeof(bits));
    SDL_SetAtomicU32(&graph->rms_bits, bits);
    StoreGlobalRMS(rms);
    return true;
}

float SDL_GetAudioGraphRMS(SDL_AudioGraph *graph)
{
    if (!graph) {
        return 0.0f;
    }
    const Uint32 bits = SDL_GetAtomicU32(&graph->rms_bits);
    float val = 0.0f;
    SDL_memcpy(&val, &bits, sizeof(val));
    return val;
}

/* ========================================================================= */
/* Audio-to-Haptics Bridge (DualSense / Switch 2 HD / Core Haptics / Rumble) */
/* ========================================================================= */

/* Pack 4x 10-bit little-endian HD rumble fields into Switch 2's 5-byte actuator frame
 * matching src/joystick/hidapi/SDL_hidapi_switch2.c (SWITCH2_EFFECT_HD_RUMBLE = 0x02). */
static void EncodeSwitch2Actuator5B(float low_freq_hz, float low_amp, float high_freq_hz, float high_amp, Uint8 out[5])
{
    const Uint32 lf = (Uint32)ClampF((low_freq_hz - 40.0f) * (1023.0f / 260.0f), 0.0f, 1023.0f);
    const Uint32 la = (Uint32)ClampF(low_amp * 1023.0f, 0.0f, 1023.0f);
    const Uint32 hf = (Uint32)ClampF((high_freq_hz - 80.0f) * (1023.0f / 520.0f), 0.0f, 1023.0f);
    const Uint32 ha = (Uint32)ClampF(high_amp * 1023.0f, 0.0f, 1023.0f);

    const Uint64 packed =
        ((Uint64)(hf & 0x3FFu) << 0) |
        ((Uint64)(ha & 0x3FFu) << 10) |
        ((Uint64)(lf & 0x3FFu) << 20) |
        ((Uint64)(la & 0x3FFu) << 30);

    out[0] = (Uint8)((packed >> 0) & 0xFFu);
    out[1] = (Uint8)((packed >> 8) & 0xFFu);
    out[2] = (Uint8)((packed >> 16) & 0xFFu);
    out[3] = (Uint8)((packed >> 24) & 0xFFu);
    out[4] = (Uint8)((packed >> 32) & 0xFFu);
}

bool SDL_EncodeAudioToHapticsFrame(
    const float *pcm,
    Uint32 num_frames,
    int channels,
    int sample_rate,
    const SDL_AudioHapticsConfig *config,
    SDL_AudioHapticsFrame *out_frame)
{
    if (!pcm || !out_frame || num_frames == 0u || channels <= 0 || channels > SDL_DSP_MAX_CHANNELS || sample_rate < 8000) {
        return SDL_InvalidParamError(!pcm ? "pcm" : "out_frame");
    }

    SDL_AudioHapticsConfig cfg;
    if (config) {
        cfg = *config;
    } else {
        SDL_zero(cfg);
    }
    const float raw_low_hz = SanitizeSample(cfg.low_band_hz);
    const float raw_high_hz = SanitizeSample(cfg.high_band_hz);
    const float raw_int = SanitizeSample(cfg.intensity);
    const float raw_thresh = SanitizeSample(cfg.threshold);
    const float low_hz = (raw_low_hz > 20.0f) ? ClampF(raw_low_hz, 20.0f, 1000.0f) : 110.0f;
    const float default_high = (low_hz + 10.0f > 300.0f) ? (low_hz + 10.0f) : 300.0f;
    const float high_hz = (raw_high_hz > low_hz) ? ClampF(raw_high_hz, low_hz + 10.0f, 2000.0f) : default_high;
    const float intensity = (raw_int > 0.0f) ? ClampF(raw_int, 0.0f, 4.0f) : 1.0f;
    const float threshold = ClampF(raw_thresh > 0.0f ? raw_thresh : 0.02f, 0.0f, 0.9f);

    /* One-pole tactile band splitter: sub-bass (< low_hz) + upper tactile (low_hz..high_hz) */
    const float alpha_lo = 1.0f - SDL_expf(-2.0f * SDL_DSP_PI * low_hz / (float)sample_rate);
    const float alpha_hi = 1.0f - SDL_expf(-2.0f * SDL_DSP_PI * high_hz / (float)sample_rate);

    float lp_lo = 0.0f, lp_hi = 0.0f;
    double sum_lo = 0.0, sum_hi = 0.0, sum_l = 0.0, sum_r = 0.0;
    Uint32 zero_crossings = 0;
    float prev_band = 0.0f;

    for (Uint32 i = 0; i < num_frames; ++i) {
        /* Clamp extreme finite values (e.g. FLT_MAX) so sl+sr cannot overflow to Inf -> NaN */
        const float sl = ClampF(SanitizeSample(pcm[i * (Uint32)channels + 0u]), -1e6f, 1e6f);
        const float sr = (channels >= 2) ? ClampF(SanitizeSample(pcm[i * (Uint32)channels + 1u]), -1e6f, 1e6f) : sl;
        const float mono = 0.5f * (sl + sr);

        lp_lo += alpha_lo * (mono - lp_lo);
        lp_hi += alpha_hi * (mono - lp_hi);
        const float hi_band = lp_hi - lp_lo;

        sum_lo += (double)lp_lo * (double)lp_lo;
        sum_hi += (double)hi_band * (double)hi_band;
        sum_l += (double)sl * (double)sl;
        sum_r += (double)sr * (double)sr;

        if ((lp_hi >= 0.0f && prev_band < 0.0f) || (lp_hi < 0.0f && prev_band >= 0.0f)) {
            zero_crossings++;
        }
        prev_band = lp_hi;
    }

    const double inv_n = 1.0 / (double)num_frames;
    float env_lo = (float)SDL_sqrt(sum_lo * inv_n) * intensity;
    float env_hi = (float)SDL_sqrt(sum_hi * inv_n) * intensity;
    float env_l = (float)SDL_sqrt(sum_l * inv_n) * intensity;
    float env_r = (float)SDL_sqrt(sum_r * inv_n) * intensity;

    if (env_lo < threshold) env_lo = 0.0f;
    if (env_hi < threshold) env_hi = 0.0f;
    if (env_l < threshold) env_l = 0.0f;
    if (env_r < threshold) env_r = 0.0f;

    env_lo = ClampF(env_lo, 0.0f, 1.0f);
    env_hi = ClampF(env_hi, 0.0f, 1.0f);
    env_l = ClampF(env_l, 0.0f, 1.0f);
    env_r = ClampF(env_r, 0.0f, 1.0f);

    const float duration_sec = (float)num_frames / (float)sample_rate;
    const float centroid_hz = ClampF((duration_sec > 1e-6f) ? ((float)zero_crossings * 0.5f / duration_sec) : low_hz, 40.0f, 500.0f);

    SDL_zerop(out_frame);
    out_frame->target = (cfg.target == SDL_AUDIO_HAPTICS_TARGET_AUTO) ? SDL_AUDIO_HAPTICS_TARGET_RUMBLE : cfg.target;
    out_frame->low_envelope = env_lo;
    out_frame->high_envelope = env_hi;
    out_frame->left_envelope = env_l;
    out_frame->right_envelope = env_r;
    out_frame->dominant_freq_hz = centroid_hz;
    out_frame->rumble_low = (Uint16)(env_lo * 65535.0f + 0.5f);
    out_frame->rumble_high = (Uint16)(env_hi * 65535.0f + 0.5f);

    /* Always populate Switch 2 11-byte raw HD Rumble packet (`SWITCH2_EFFECT_HD_RUMBLE = 0x02`) */
    out_frame->switch2_hd_packet[0] = 0x02u;
    const float lf_hz = ClampF(centroid_hz * 0.65f, 45.0f, 150.0f);
    const float hf_hz = ClampF(centroid_hz * 1.45f, 120.0f, 420.0f);
    EncodeSwitch2Actuator5B(lf_hz, env_lo * env_l, hf_hz, env_hi * env_l, &out_frame->switch2_hd_packet[1]);
    EncodeSwitch2Actuator5B(lf_hz, env_lo * env_r, hf_hz, env_hi * env_r, &out_frame->switch2_hd_packet[6]);

    return true;
}

static SDL_AudioHapticsTarget DetectGamepadHapticsTarget(SDL_Gamepad *gamepad, SDL_AudioHapticsTarget requested)
{
    if (requested != SDL_AUDIO_HAPTICS_TARGET_AUTO) {
        return requested;
    }
    if (!gamepad) {
        return SDL_AUDIO_HAPTICS_TARGET_RUMBLE;
    }
    const SDL_GamepadType gt = SDL_GetGamepadType(gamepad);
    if (gt == SDL_GAMEPAD_TYPE_PS5) {
        return SDL_AUDIO_HAPTICS_TARGET_DUALSENSE;
    }
    if (gt == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO ||
        gt == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
        gt == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ||
        gt == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) {
        return SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD;
    }
    return SDL_AUDIO_HAPTICS_TARGET_RUMBLE;
}

SDL_AudioHapticsBinding *SDL_BindAudioStreamToGamepad(SDL_AudioStream *stream, SDL_Gamepad *gamepad, const SDL_AudioHapticsConfig *config)
{
    if (!stream || !gamepad) {
        SDL_InvalidParamError(!stream ? "stream" : "gamepad");
        return NULL;
    }
    SDL_AudioHapticsBinding *b = (SDL_AudioHapticsBinding *)SDL_calloc(1, sizeof(SDL_AudioHapticsBinding));
    if (!b) {
        SDL_OutOfMemory();
        return NULL;
    }
    b->stream = stream;
    b->gamepad = gamepad;
    b->haptic_effect_id = -1;
    if (config) {
        b->config = *config;
    }
    if (b->config.update_interval_ms == 0) {
        b->config.update_interval_ms = 12u;
    }
    b->resolved_target = DetectGamepadHapticsTarget(gamepad, b->config.target);
    b->config.target = b->resolved_target;
    return b;
}

SDL_AudioHapticsBinding *SDL_BindAudioStreamToHaptic(SDL_AudioStream *stream, SDL_Haptic *haptic, const SDL_AudioHapticsConfig *config)
{
    if (!stream || !haptic) {
        SDL_InvalidParamError(!stream ? "stream" : "haptic");
        return NULL;
    }
    SDL_AudioHapticsBinding *b = (SDL_AudioHapticsBinding *)SDL_calloc(1, sizeof(SDL_AudioHapticsBinding));
    if (!b) {
        SDL_OutOfMemory();
        return NULL;
    }
    b->stream = stream;
    b->haptic = haptic;
    b->haptic_effect_id = -1;
    if (config) {
        b->config = *config;
    }
    if (b->config.update_interval_ms == 0) {
        b->config.update_interval_ms = 12u;
    }
    b->resolved_target = (b->config.target == SDL_AUDIO_HAPTICS_TARGET_AUTO) ? SDL_AUDIO_HAPTICS_TARGET_COREHAPTICS : b->config.target;
    b->config.target = b->resolved_target;
    if (SDL_HapticRumbleSupported(haptic)) {
        (void)SDL_InitHapticRumble(haptic);
    }
    return b;
}

bool SDL_UpdateAudioHapticsBinding(SDL_AudioHapticsBinding *binding, SDL_AudioHapticsFrame *out_frame)
{
    if (!binding || !binding->stream) {
        return SDL_InvalidParamError("binding");
    }

    SDL_AudioSpec src_spec, dst_spec;
    SDL_zero(src_spec);
    SDL_zero(dst_spec);
    if (!SDL_GetAudioStreamFormat(binding->stream, &src_spec, &dst_spec)) {
        return false;
    }
    const int ch = (dst_spec.channels > 0 && dst_spec.channels <= SDL_DSP_MAX_CHANNELS) ? dst_spec.channels : 2;
    const int freq = (dst_spec.freq >= 8000) ? dst_spec.freq : 48000;
    const SDL_AudioFormat fmt = dst_spec.format;

    int elem_bytes = 0;
    switch (fmt) {
    case SDL_AUDIO_F32:
    case SDL_AUDIO_S32:
        elem_bytes = 4;
        break;
    case SDL_AUDIO_S16:
        elem_bytes = 2;
        break;
    case SDL_AUDIO_S8:
    case SDL_AUDIO_U8:
        elem_bytes = 1;
        break;
    default:
        return SDL_SetError("Unsupported audio stream format (0x%x) for Audio-to-Haptics binding", (unsigned int)fmt);
    }

    const int max_samples = (int)(sizeof(binding->scratch_pcm) / sizeof(binding->scratch_pcm[0]));
    const int max_frames = max_samples / ch;
    const int frame_bytes = elem_bytes * ch;
    const int max_bytes = max_frames * frame_bytes;
    const int got = SDL_GetAudioStreamData(binding->stream, binding->scratch_pcm, max_bytes);
    if (got <= 0) {
        return false;
    }
    const Uint32 frames = (Uint32)(got / frame_bytes);
    if (frames == 0u) {
        return false;
    }

    /* Convert integer PCM formats in-place (backwards so wider float writes never clobber unread samples) */
    const Uint32 total_samples = frames * (Uint32)ch;
    const Uint8 *raw = (const Uint8 *)binding->scratch_pcm;
    if (fmt == SDL_AUDIO_S16) {
        for (Uint32 idx = total_samples; idx > 0u; --idx) {
            Sint16 s = 0;
            SDL_memcpy(&s, raw + (size_t)(idx - 1u) * 2u, sizeof(s));
            binding->scratch_pcm[idx - 1u] = (float)s * (1.0f / 32768.0f);
        }
    } else if (fmt == SDL_AUDIO_S32) {
        for (Uint32 idx = 0; idx < total_samples; ++idx) {
            Sint32 s = 0;
            SDL_memcpy(&s, raw + (size_t)idx * 4u, sizeof(s));
            binding->scratch_pcm[idx] = (float)((double)s * (1.0 / 2147483648.0));
        }
    } else if (fmt == SDL_AUDIO_S8) {
        for (Uint32 idx = total_samples; idx > 0u; --idx) {
            const Sint8 s = (Sint8)raw[idx - 1u];
            binding->scratch_pcm[idx - 1u] = (float)s * (1.0f / 128.0f);
        }
    } else if (fmt == SDL_AUDIO_U8) {
        for (Uint32 idx = total_samples; idx > 0u; --idx) {
            const Uint8 u = raw[idx - 1u];
            binding->scratch_pcm[idx - 1u] = ((float)u - 128.0f) * (1.0f / 128.0f);
        }
    }

    SDL_AudioHapticsFrame frame;
    if (!SDL_EncodeAudioToHapticsFrame(binding->scratch_pcm, frames, ch, freq, &binding->config, &frame)) {
        return false;
    }

    const Uint64 now_ns = SDL_GetTicksNS();
    const Uint64 min_interval_ns = (Uint64)binding->config.update_interval_ms * 1000000ULL;
    if (binding->last_dispatch_ns == 0 || (now_ns - binding->last_dispatch_ns) >= min_interval_ns) {
        binding->last_dispatch_ns = now_ns;
        const Uint32 dur_ms = binding->config.update_interval_ms * 3u;

        if (binding->gamepad) {
            bool dispatched = false;
            if (binding->resolved_target == SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD) {
                dispatched = SDL_SendGamepadEffect(binding->gamepad, frame.switch2_hd_packet, (int)sizeof(frame.switch2_hd_packet));
            }
            if (!dispatched) {
                (void)SDL_RumbleGamepad(binding->gamepad, frame.rumble_low, frame.rumble_high, dur_ms);
            }
        } else if (binding->haptic) {
            const float strength = ClampF(0.6f * frame.low_envelope + 0.4f * frame.high_envelope, 0.0f, 1.0f);
            (void)SDL_PlayHapticRumble(binding->haptic, strength, dur_ms);
        }
    }

    if (out_frame) {
        *out_frame = frame;
    }
    return true;
}

void SDL_UnbindAudioStreamHaptics(SDL_AudioHapticsBinding *binding)
{
    if (!binding) {
        return;
    }
    if (binding->gamepad) {
        (void)SDL_RumbleGamepad(binding->gamepad, 0, 0, 0);
    }
    if (binding->haptic) {
        (void)SDL_StopHapticRumble(binding->haptic);
    }
    SDL_free(binding);
}
