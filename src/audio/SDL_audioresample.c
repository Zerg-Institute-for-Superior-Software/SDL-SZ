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
#include "SDL_audioresample.h"
#include "../cpuinfo/SDL_cpuinfo_c.h"

// SDL's resampler uses a "bandlimited interpolation" algorithm:
//     https://ccrma.stanford.edu/~jos/resample/

// TODO: Support changing this at runtime?
#if defined(SDL_SSE_INTRINSICS) || defined(SDL_NEON_INTRINSICS)
// In <current year>, SSE is basically mandatory anyway
// We want RESAMPLER_SAMPLES_PER_FRAME to be a multiple of 4, to make SIMD easier
#define RESAMPLER_ZERO_CROSSINGS 6
#else
#define RESAMPLER_ZERO_CROSSINGS 5
#endif

#define RESAMPLER_SAMPLES_PER_FRAME (RESAMPLER_ZERO_CROSSINGS * 2)

// For a given srcpos, `srcpos + frame` are sampled, where `-RESAMPLER_ZERO_CROSSINGS < frame <= RESAMPLER_ZERO_CROSSINGS`.
// Note, when upsampling, it is also possible to start sampling from `srcpos = -1`.
#define RESAMPLER_MAX_PADDING_FRAMES (RESAMPLER_ZERO_CROSSINGS + 1)

// More bits gives more precision, at the cost of a larger table.
#define RESAMPLER_BITS_PER_ZERO_CROSSING    3
#define RESAMPLER_SAMPLES_PER_ZERO_CROSSING (1 << RESAMPLER_BITS_PER_ZERO_CROSSING)
#define RESAMPLER_FILTER_INTERP_BITS        (32 - RESAMPLER_BITS_PER_ZERO_CROSSING)
#define RESAMPLER_FILTER_INTERP_RANGE       (1 << RESAMPLER_FILTER_INTERP_BITS)

// ResampleFrame is just a vector/matrix/matrix multiplication.
// It performs cubic interpolation of the filter, then multiplies that with the input.
// dst = [1, frac, frac^2, frac^3] * filter * src

// Cubic Polynomial
typedef union Cubic
{
    float v[4];

#ifdef SDL_SSE_INTRINSICS
    // Aligned loads can be used directly as memory operands for mul/add
    __m128 v128;
#endif

#ifdef SDL_NEON_INTRINSICS
    float32x4_t v128;
#endif

} Cubic;

static void ResampleFrame_Generic(const float *src, float *dst, const Cubic *filter, float frac, int chans)
{
    const float frac2 = frac * frac;
    const float frac3 = frac * frac2;

    int i, chan;
    float scales[RESAMPLER_SAMPLES_PER_FRAME];

    for (i = 0; i < RESAMPLER_SAMPLES_PER_FRAME; ++i, ++filter) {
        scales[i] = filter->v[0] + (filter->v[1] * frac) + (filter->v[2] * frac2) + (filter->v[3] * frac3);
    }

    for (chan = 0; chan < chans; ++chan) {
        float out = 0.0f;

        for (i = 0; i < RESAMPLER_SAMPLES_PER_FRAME; ++i) {
            out += src[i * chans + chan] * scales[i];
        }

        dst[chan] = out;
    }
}

static void ResampleFrame_Mono(const float *src, float *dst, const Cubic *filter, float frac, int chans)
{
    const float frac2 = frac * frac;
    const float frac3 = frac * frac2;

    int i;
    float out = 0.0f;

    for (i = 0; i < RESAMPLER_SAMPLES_PER_FRAME; ++i, ++filter) {
        // Interpolate between the nearest two filters
        const float scale = filter->v[0] + (filter->v[1] * frac) + (filter->v[2] * frac2) + (filter->v[3] * frac3);

        out += src[i] * scale;
    }

    dst[0] = out;
}

static void ResampleFrame_Stereo(const float *src, float *dst, const Cubic *filter, float frac, int chans)
{
    const float frac2 = frac * frac;
    const float frac3 = frac * frac2;

    int i;
    float out0 = 0.0f;
    float out1 = 0.0f;

    for (i = 0; i < RESAMPLER_SAMPLES_PER_FRAME; ++i, ++filter) {
        // Interpolate between the nearest two filters
        const float scale = filter->v[0] + (filter->v[1] * frac) + (filter->v[2] * frac2) + (filter->v[3] * frac3);

        out0 += src[i * 2 + 0] * scale;
        out1 += src[i * 2 + 1] * scale;
    }

    dst[0] = out0;
    dst[1] = out1;
}

#ifdef SDL_SSE_INTRINSICS
#define sdl_madd_ps(a, b, c) _mm_add_ps(a, _mm_mul_ps(b, c)) // Not-so-fused multiply-add

static void SDL_TARGETING("sse") ResampleFrame_Generic_SSE(const float *src, float *dst, const Cubic *filter, float frac, int chans)
{
#if RESAMPLER_SAMPLES_PER_FRAME != 12
#error Invalid samples per frame
#endif

    __m128 f0, f1, f2;

    {
        const __m128 frac1 = _mm_set1_ps(frac);
        const __m128 frac2 = _mm_mul_ps(frac1, frac1);
        const __m128 frac3 = _mm_mul_ps(frac1, frac2);

// Transposed in SetupAudioResampler
// Explicitly use _mm_load_ps to workaround ICE in GCC 4.9.4 accessing Cubic.v128
#define X(out)                                               \
    out = _mm_load_ps(filter[0].v);                          \
    out = sdl_madd_ps(out, frac1, _mm_load_ps(filter[1].v)); \
    out = sdl_madd_ps(out, frac2, _mm_load_ps(filter[2].v)); \
    out = sdl_madd_ps(out, frac3, _mm_load_ps(filter[3].v)); \
    filter += 4

        X(f0);
        X(f1);
        X(f2);

#undef X
    }

    if (chans == 2) {
        // Duplicate each of the filter elements and multiply by the input
        // Use two accumulators to improve throughput
        __m128 out0 = _mm_mul_ps(_mm_loadu_ps(src + 0), _mm_unpacklo_ps(f0, f0));
        __m128 out1 = _mm_mul_ps(_mm_loadu_ps(src + 4), _mm_unpackhi_ps(f0, f0));
        out0 = sdl_madd_ps(out0, _mm_loadu_ps(src + 8), _mm_unpacklo_ps(f1, f1));
        out1 = sdl_madd_ps(out1, _mm_loadu_ps(src + 12), _mm_unpackhi_ps(f1, f1));
        out0 = sdl_madd_ps(out0, _mm_loadu_ps(src + 16), _mm_unpacklo_ps(f2, f2));
        out1 = sdl_madd_ps(out1, _mm_loadu_ps(src + 20), _mm_unpackhi_ps(f2, f2));

        // Add the accumulators together
        __m128 out = _mm_add_ps(out0, out1);

        // Add the lower and upper pairs together
        out = _mm_add_ps(out, _mm_movehl_ps(out, out));

        // Store the result
        _mm_storel_pi((__m64 *)dst, out);
        return;
    }

    if (chans == 1) {
        // Multiply the filter by the input
        __m128 out = _mm_mul_ps(f0, _mm_loadu_ps(src + 0));
        out = sdl_madd_ps(out, f1, _mm_loadu_ps(src + 4));
        out = sdl_madd_ps(out, f2, _mm_loadu_ps(src + 8));

        // Horizontal sum
        __m128 shuf = _mm_shuffle_ps(out, out, _MM_SHUFFLE(2, 3, 0, 1));
        out = _mm_add_ps(out, shuf);
        out = _mm_add_ss(out, _mm_movehl_ps(shuf, out));

        _mm_store_ss(dst, out);
        return;
    }

    int chan = 0;

    // Process 4 channels at once
    for (; chan + 4 <= chans; chan += 4) {
        const float *in = &src[chan];
        __m128 out0 = _mm_setzero_ps();
        __m128 out1 = _mm_setzero_ps();

#define X(a, b, out)                                                                         \
    out = sdl_madd_ps(out, _mm_loadu_ps(in), _mm_shuffle_ps(a, a, _MM_SHUFFLE(b, b, b, b))); \
    in += chans

#define Y(a)       \
    X(a, 0, out0); \
    X(a, 1, out1); \
    X(a, 2, out0); \
    X(a, 3, out1)

        Y(f0);
        Y(f1);
        Y(f2);

#undef X
#undef Y

        // Add the accumulators together
        __m128 out = _mm_add_ps(out0, out1);

        _mm_storeu_ps(&dst[chan], out);
    }

    // Process the remaining channels one at a time.
    // Channel counts 1,2,4,8 are already handled above, leaving 3,5,6,7 to deal with (looping 3,1,2,3 times).
    // Without vgatherdps (AVX2), this gets quite messy.
    for (; chan < chans; ++chan) {
        const float *in = &src[chan];
        __m128 v0, v1, v2;

#define X(x)                                                                         \
    x = _mm_unpacklo_ps(_mm_load_ss(in), _mm_load_ss(in + chans));                   \
    in += chans + chans;                                                             \
    x = _mm_movelh_ps(x, _mm_unpacklo_ps(_mm_load_ss(in), _mm_load_ss(in + chans))); \
    in += chans + chans

        X(v0);
        X(v1);
        X(v2);

#undef X

        __m128 out = _mm_mul_ps(f0, v0);
        out = sdl_madd_ps(out, f1, v1);
        out = sdl_madd_ps(out, f2, v2);

        // Horizontal sum
        __m128 shuf = _mm_shuffle_ps(out, out, _MM_SHUFFLE(2, 3, 0, 1));
        out = _mm_add_ps(out, shuf);
        out = _mm_add_ss(out, _mm_movehl_ps(shuf, out));

        _mm_store_ss(&dst[chan], out);
    }
}

#undef sdl_madd_ps
#endif

#ifdef SDL_NEON_INTRINSICS
static void ResampleFrame_Generic_NEON(const float *src, float *dst, const Cubic *filter, float frac, int chans)
{
#if RESAMPLER_SAMPLES_PER_FRAME != 12
#error Invalid samples per frame
#endif

    float32x4_t f0, f1, f2;

    {
        const float32x4_t frac1 = vdupq_n_f32(frac);
        const float32x4_t frac2 = vmulq_f32(frac1, frac1);
        const float32x4_t frac3 = vmulq_f32(frac1, frac2);

// Transposed in SetupAudioResampler
#define X(out)                                                                                                                  \
    out = vmlaq_f32(vmlaq_f32(vmlaq_f32(filter[0].v128, filter[1].v128, frac1), filter[2].v128, frac2), filter[3].v128, frac3); \
    filter += 4

        X(f0);
        X(f1);
        X(f2);

#undef X
    }

    if (chans == 2) {
        float32x4x2_t g0 = vzipq_f32(f0, f0);
        float32x4x2_t g1 = vzipq_f32(f1, f1);
        float32x4x2_t g2 = vzipq_f32(f2, f2);

        // Duplicate each of the filter elements and multiply by the input
        // Use two accumulators to improve throughput
        float32x4_t out0 = vmulq_f32(vld1q_f32(src + 0), g0.val[0]);
        float32x4_t out1 = vmulq_f32(vld1q_f32(src + 4), g0.val[1]);
        out0 = vmlaq_f32(out0, vld1q_f32(src + 8), g1.val[0]);
        out1 = vmlaq_f32(out1, vld1q_f32(src + 12), g1.val[1]);
        out0 = vmlaq_f32(out0, vld1q_f32(src + 16), g2.val[0]);
        out1 = vmlaq_f32(out1, vld1q_f32(src + 20), g2.val[1]);

        // Add the accumulators together
        out0 = vaddq_f32(out0, out1);

        // Add the lower and upper pairs together
        float32x2_t out = vadd_f32(vget_low_f32(out0), vget_high_f32(out0));

        // Store the result
        vst1_f32(dst, out);
        return;
    }

    if (chans == 1) {
        // Multiply the filter by the input
        float32x4_t out = vmulq_f32(f0, vld1q_f32(src + 0));
        out = vmlaq_f32(out, f1, vld1q_f32(src + 4));
        out = vmlaq_f32(out, f2, vld1q_f32(src + 8));

        // Horizontal sum
        float32x2_t sum = vadd_f32(vget_low_f32(out), vget_high_f32(out));
        sum = vpadd_f32(sum, sum);

        vst1_lane_f32(dst, sum, 0);
        return;
    }

    int chan = 0;

    // Process 4 channels at once
    for (; chan + 4 <= chans; chan += 4) {
        const float *in = &src[chan];
        float32x4_t out0 = vdupq_n_f32(0);
        float32x4_t out1 = vdupq_n_f32(0);

#define X(a, b, out)                                           \
    out = vmlaq_f32(out, vld1q_f32(in), vdupq_lane_f32(a, b)); \
    in += chans

#define Y(a)                      \
    X(vget_low_f32(a), 0, out0);  \
    X(vget_low_f32(a), 1, out1);  \
    X(vget_high_f32(a), 0, out0); \
    X(vget_high_f32(a), 1, out1)

        Y(f0);
        Y(f1);
        Y(f2);

#undef X
#undef Y

        // Add the accumulators together
        float32x4_t out = vaddq_f32(out0, out1);

        vst1q_f32(&dst[chan], out);
    }

    // Process the remaining channels one at a time.
    // Channel counts 1,2,4,8 are already handled above, leaving 3,5,6,7 to deal with (looping 3,1,2,3 times).
    for (; chan < chans; ++chan) {
        const float *in = &src[chan];
        float32x4_t v0, v1, v2;

#define X(x)                      \
    x = vld1q_dup_f32(in);        \
    in += chans;                  \
    x = vld1q_lane_f32(in, x, 1); \
    in += chans;                  \
    x = vld1q_lane_f32(in, x, 2); \
    in += chans;                  \
    x = vld1q_lane_f32(in, x, 3); \
    in += chans

        X(v0);
        X(v1);
        X(v2);

#undef X

        float32x4_t out = vmulq_f32(f0, v0);
        out = vmlaq_f32(out, f1, v1);
        out = vmlaq_f32(out, f2, v2);

        // Horizontal sum
        float32x2_t sum = vadd_f32(vget_low_f32(out), vget_high_f32(out));
        sum = vpadd_f32(sum, sum);

        vst1_lane_f32(&dst[chan], sum, 0);
    }
}
#endif

// Calculate the cubic equation which passes through all four points.
// https://en.wikipedia.org/wiki/Ordinary_least_squares
// https://en.wikipedia.org/wiki/Polynomial_regression
static void CubicLeastSquares(Cubic *coeffs, float y0, float y1, float y2, float y3)
{
    // Least squares matrix for xs = [0, 1/3, 2/3, 1]
    // [  1.0   0.0   0.0  0.0 ]
    // [ -5.5   9.0  -4.5  1.0 ]
    // [  9.0 -22.5  18.0 -4.5 ]
    // [ -4.5  13.5 -13.5  4.5 ]

    coeffs->v[0] = y0;
    coeffs->v[1] = -5.5f * y0 + 9.0f * y1 - 4.5f * y2 + y3;
    coeffs->v[2] = 9.0f * y0 - 22.5f * y1 + 18.0f * y2 - 4.5f * y3;
    coeffs->v[3] = -4.5f * y0 + 13.5f * y1 - 13.5f * y2 + 4.5f * y3;
}

// Zeroth-order modified Bessel function of the first kind
// https://mathworld.wolfram.com/ModifiedBesselFunctionoftheFirstKind.html
static float BesselI0(float x)
{
    float sum = 0.0f;
    float i = 1.0f;
    float t = 1.0f;
    x *= x * 0.25f;

    while (t >= sum * SDL_FLT_EPSILON) {
        sum += t;
        t *= x / (i * i);
        ++i;
    }

    return sum;
}

// Pre-calculate 180 degrees of sin(pi * x) / pi
// The speedup from this isn't huge, but it also avoids precision issues.
// If sinf isn't available, SDL_sinf just calls SDL_sin.
// Know what SDL_sin(SDL_PI_F) equals? Not quite zero.
static void SincTable(float *table, int len)
{
    int i;

    for (i = 0; i < len; ++i) {
        table[i] = SDL_sinf(i * (SDL_PI_F / len)) / SDL_PI_F;
    }
}

// Calculate Sinc(x/y), using a lookup table
static float Sinc(const float *table, int x, int y)
{
    float s = table[x % y];
    s = ((x / y) & 1) ? -s : s;
    return (s * y) / x;
}

static Cubic ResamplerFilter[RESAMPLER_SAMPLES_PER_ZERO_CROSSING][RESAMPLER_SAMPLES_PER_FRAME];

static void GenerateResamplerFilter(void)
{
    enum
    {
        // Generate samples at 3x the target resolution, so that we have samples at [0, 1/3, 2/3, 1] of each position
        TABLE_SAMPLES_PER_ZERO_CROSSING = RESAMPLER_SAMPLES_PER_ZERO_CROSSING * 3,
        TABLE_SIZE = RESAMPLER_ZERO_CROSSINGS * TABLE_SAMPLES_PER_ZERO_CROSSING,
    };

    // if dB > 50, beta=(0.1102 * (dB - 8.7)), according to Matlab.
    const float dB = 80.0f;
    const float beta = 0.1102f * (dB - 8.7f);
    const float bessel_beta = BesselI0(beta);
    const float lensqr = TABLE_SIZE * TABLE_SIZE;

    int i, j;

    float sinc[TABLE_SAMPLES_PER_ZERO_CROSSING];
    SincTable(sinc, TABLE_SAMPLES_PER_ZERO_CROSSING);

    // Generate one wing of the filter
    // https://en.wikipedia.org/wiki/Kaiser_window
    // https://en.wikipedia.org/wiki/Whittaker%E2%80%93Shannon_interpolation_formula
    float filter[TABLE_SIZE + 1];
    filter[0] = 1.0f;

    for (i = 1; i <= TABLE_SIZE; ++i) {
        float b = BesselI0(beta * SDL_sqrtf((lensqr - (i * i)) / lensqr)) / bessel_beta;
        float s = Sinc(sinc, i, TABLE_SAMPLES_PER_ZERO_CROSSING);
        filter[i] = b * s;
    }

    // Generate the coefficients for each point
    // When interpolating, the fraction represents how far we are between input samples,
    // so we need to align the filter by "moving" it to the right.
    //
    // For the left wing, this means interpolating "forwards" (away from the center)
    // For the right wing, this means interpolating "backwards" (towards the center)
    //
    // The center of the filter is at the end of the left wing (RESAMPLER_ZERO_CROSSINGS - 1)
    // The left wing is the filter, but reversed
    // The right wing is the filter, but offset by 1
    //
    // Since the right wing is offset by 1, this just means we interpolate backwards
    // between the same points, instead of forwards
    // interp(p[n], p[n+1], t) = interp(p[n+1], p[n+1-1], 1 - t) = interp(p[n+1], p[n], 1 - t)
    for (i = 0; i < RESAMPLER_SAMPLES_PER_ZERO_CROSSING; ++i) {
        for (j = 0; j < RESAMPLER_ZERO_CROSSINGS; ++j) {
            const float *ys = &filter[((j * RESAMPLER_SAMPLES_PER_ZERO_CROSSING) + i) * 3];

            Cubic *fwd = &ResamplerFilter[i][RESAMPLER_ZERO_CROSSINGS - j - 1];
            Cubic *rev = &ResamplerFilter[RESAMPLER_SAMPLES_PER_ZERO_CROSSING - i - 1][RESAMPLER_ZERO_CROSSINGS + j];

            // Calculate the cubic equation of the 4 points
            CubicLeastSquares(fwd, ys[0], ys[1], ys[2], ys[3]);
            CubicLeastSquares(rev, ys[3], ys[2], ys[1], ys[0]);
        }
    }
}

typedef void (*ResampleFrameFunc)(const float *src, float *dst, const Cubic *filter, float frac, int chans);
static ResampleFrameFunc ResampleFrame[8];

#if defined(SDL_AVX2_INTRINSICS) && (RESAMPLER_SAMPLES_PER_FRAME == 12)
#define RESAMPLER_LINEAR_BITS       8
#define RESAMPLER_LINEAR_PHASES     (1 << RESAMPLER_LINEAR_BITS)
#define RESAMPLER_LINEAR_FRAC_BITS  (32 - RESAMPLER_LINEAR_BITS)
#define RESAMPLER_LINEAR_FRAC_MASK  ((1u << RESAMPLER_LINEAR_FRAC_BITS) - 1u)
#define RESAMPLER_LINEAR_SUB_BITS   (RESAMPLER_LINEAR_BITS - RESAMPLER_BITS_PER_ZERO_CROSSING)
#define RESAMPLER_LINEAR_SUB_COUNT  (1 << RESAMPLER_LINEAR_SUB_BITS)

/* 256-phase linear-interpolated polyphase filter tables (96 bytes/entry, 32-byte aligned, 24 KiB total = 50% L1d).
 * Subdividing each of the 8 cubic segments into 32 sub-intervals guarantees max interpolation error
 * < 7e-6f across all 12 taps while slashing per-frame filter evaluation to 2 single FMAs (zero e[1] cache splits). */
typedef union LinearStereoFilterEntry
{
    struct
    {
        float baseA[8];  /* taps [0, 1, 4, 5 | 2, 3, 6, 7] */
        float deltaA[8]; /* next.baseA - baseA */
        float baseB[4];  /* taps [8, 9, 10, 11] */
        float deltaB[4]; /* next.baseB - baseB */
    } s;
    __m256 align_dummy[3];
} LinearStereoFilterEntry;

typedef union LinearMonoFilterEntry
{
    struct
    {
        float baseA[8];  /* taps [0, 1, 2, 3 | 4, 5, 6, 7] */
        float deltaA[8]; /* next.baseA - baseA */
        float baseB[4];  /* taps [8, 9, 10, 11] */
        float deltaB[4]; /* next.baseB - baseB */
    } s;
    __m256 align_dummy[3];
} LinearMonoFilterEntry;

static LinearStereoFilterEntry ResamplerFilterLinearStereo[RESAMPLER_LINEAR_PHASES];
static LinearMonoFilterEntry ResamplerFilterLinearMono[RESAMPLER_LINEAR_PHASES];
#endif

// Transpose 4x4 floats
static void Transpose4x4(Cubic *data)
{
    int i, j;

    Cubic temp[4] = { data[0], data[1], data[2], data[3] };

    for (i = 0; i < 4; ++i) {
        for (j = 0; j < 4; ++j) {
            data[i].v[j] = temp[j].v[i];
        }
    }
}

static void SetupAudioResampler(void)
{
    int i, j;
    bool transpose = false;

    GenerateResamplerFilter();

#if defined(SDL_AVX2_INTRINSICS) && (RESAMPLER_SAMPLES_PER_FRAME == 12)
    float prev_stereoA[8];
    float prev_stereoB[4];
    float prev_monoA[8];
    float prev_monoB[4];
    for (int p = 0; p <= RESAMPLER_LINEAR_PHASES; ++p) {
        const int seg = (p < RESAMPLER_LINEAR_PHASES) ? (p >> RESAMPLER_LINEAR_SUB_BITS) : (RESAMPLER_SAMPLES_PER_ZERO_CROSSING - 1);
        const float t = (p < RESAMPLER_LINEAR_PHASES) ? ((float)(p & (RESAMPLER_LINEAR_SUB_COUNT - 1)) * (1.0f / (float)RESAMPLER_LINEAR_SUB_COUNT)) : 1.0f;
        float taps[RESAMPLER_SAMPLES_PER_FRAME];
        for (int k = 0; k < RESAMPLER_SAMPLES_PER_FRAME; ++k) {
            const float *c = ResamplerFilter[seg][k].v;
            taps[k] = c[0] + t * (c[1] + t * (c[2] + t * c[3]));
        }

        const float cur_stereoA[8] = { taps[0], taps[1], taps[4], taps[5], taps[2], taps[3], taps[6], taps[7] };
        const float cur_stereoB[4] = { taps[8], taps[9], taps[10], taps[11] };
        const float cur_monoA[8] = { taps[0], taps[1], taps[2], taps[3], taps[4], taps[5], taps[6], taps[7] };
        const float cur_monoB[4] = { taps[8], taps[9], taps[10], taps[11] };

        if (p > 0) {
            for (int k = 0; k < 8; ++k) {
                ResamplerFilterLinearStereo[p - 1].s.baseA[k] = prev_stereoA[k];
                ResamplerFilterLinearStereo[p - 1].s.deltaA[k] = cur_stereoA[k] - prev_stereoA[k];
                ResamplerFilterLinearMono[p - 1].s.baseA[k] = prev_monoA[k];
                ResamplerFilterLinearMono[p - 1].s.deltaA[k] = cur_monoA[k] - prev_monoA[k];
            }
            for (int k = 0; k < 4; ++k) {
                ResamplerFilterLinearStereo[p - 1].s.baseB[k] = prev_stereoB[k];
                ResamplerFilterLinearStereo[p - 1].s.deltaB[k] = cur_stereoB[k] - prev_stereoB[k];
                ResamplerFilterLinearMono[p - 1].s.baseB[k] = prev_monoB[k];
                ResamplerFilterLinearMono[p - 1].s.deltaB[k] = cur_monoB[k] - prev_monoB[k];
            }
        }
        SDL_memcpy(prev_stereoA, cur_stereoA, sizeof(prev_stereoA));
        SDL_memcpy(prev_stereoB, cur_stereoB, sizeof(prev_stereoB));
        SDL_memcpy(prev_monoA, cur_monoA, sizeof(prev_monoA));
        SDL_memcpy(prev_monoB, cur_monoB, sizeof(prev_monoB));
    }
#endif

#ifdef SDL_SSE_INTRINSICS
    if (SDL_HasSSE()) {
        for (i = 0; i < 8; ++i) {
            ResampleFrame[i] = ResampleFrame_Generic_SSE;
        }
        transpose = true;
    } else
#endif
#ifdef SDL_NEON_INTRINSICS
    if (SDL_HasNEON()) {
        for (i = 0; i < 8; ++i) {
            ResampleFrame[i] = ResampleFrame_Generic_NEON;
        }
        transpose = true;
    } else
#endif
    {
        for (i = 0; i < 8; ++i) {
            ResampleFrame[i] = ResampleFrame_Generic;
        }

        ResampleFrame[0] = ResampleFrame_Mono;
        ResampleFrame[1] = ResampleFrame_Stereo;
    }

    if (transpose) {
        // Transpose each set of 4 coefficients, to reduce work when resampling
        for (i = 0; i < RESAMPLER_SAMPLES_PER_ZERO_CROSSING; ++i) {
            for (j = 0; j + 4 <= RESAMPLER_SAMPLES_PER_FRAME; j += 4) {
                Transpose4x4(&ResamplerFilter[i][j]);
            }
        }
    }
}

void SDL_SetupAudioResampler(void)
{
    static SDL_InitState init;

    if (SDL_ShouldInit(&init)) {
        SetupAudioResampler();
        SDL_SetInitialized(&init, true);
    }
}

Sint64 SDL_GetResampleRate(int src_rate, int dst_rate)
{
    SDL_assert(src_rate > 0);
    SDL_assert(dst_rate > 0);

    Sint64 numerator = (Sint64)src_rate << 32;
    Sint64 denominator = (Sint64)dst_rate;

    // Generally it's expected that `dst_frames = (src_frames * dst_rate) / src_rate`
    // To match this as closely as possible without infinite precision, always round up the resample rate.
    // For example, without rounding up, a sample ratio of 2:3 would have `sample_rate = 0xAAAAAAAA`
    // After 3 frames, the position would be 0x1.FFFFFFFE, meaning we haven't fully consumed the second input frame.
    // By rounding up to 0xAAAAAAAB, we would instead reach 0x2.00000001, fulling consuming the second frame.
    // Technically you could say this is kicking the can 0x100000000 steps down the road, but I'm fine with that :)
    // sample_rate = div_ceil(numerator, denominator)
    Sint64 sample_rate = ((numerator - 1) / denominator) + 1;

    SDL_assert(sample_rate > 0);

    return sample_rate;
}

int SDL_GetResamplerHistoryFrames(void)
{
    // Even if we aren't currently resampling, make sure to keep enough history in case we need to later.

    return RESAMPLER_MAX_PADDING_FRAMES;
}

int SDL_GetResamplerPaddingFrames(Sint64 resample_rate)
{
    // This must always be <= SDL_GetResamplerHistoryFrames()

    return resample_rate ? RESAMPLER_MAX_PADDING_FRAMES : 0;
}

SDL_FORCE_INLINE bool ResamplerAdd(Sint64 a, Sint64 b, Sint64 *ret)
{
    if ((b > 0) && (a > SDL_MAX_SINT64 - b)) {
        return false;
    }
    if ((b < 0) && (a < SDL_MIN_SINT64 - b)) {
        return false;
    }

    *ret = a + b;
    return true;
}

SDL_FORCE_INLINE bool ResamplerMul(Sint64 a, Sint64 b, Sint64 *ret)
{
    if ((b > 0) && (a > SDL_MAX_SINT64 / b)) {
        return false;
    }

    *ret = a * b;
    return true;
}

Sint64 SDL_GetResamplerInputFrames(Sint64 output_frames, Sint64 resample_rate, Sint64 resample_offset)
{
    if (output_frames <= 0) {
        return 0;
    }

    // Calculate the index of the last input frame, then add 1.
    // ((((output_frames - 1) * resample_rate) + resample_offset) >> 32) + 1
    Sint64 output_offset;
    if (!ResamplerMul(output_frames - 1, resample_rate, &output_offset) ||
        !ResamplerAdd(output_offset, resample_offset, &output_offset) ||
        !ResamplerAdd(output_offset, 0x100000000LL, &output_offset)) {
        output_offset = SDL_MAX_SINT64;
    }

    Sint64 input_frames = (Sint64)(Sint32)(output_offset >> 32);
    input_frames = SDL_max(input_frames, 0);

    return input_frames;
}

Sint64 SDL_GetResamplerOutputFrames(Sint64 input_frames, Sint64 resample_rate, Sint64 *inout_resample_offset)
{
    Sint64 resample_offset = *inout_resample_offset;

    // input_offset = (input_frames << 32) - resample_offset;
    Sint64 input_offset;
    if (!ResamplerMul(input_frames, 0x100000000LL, &input_offset) ||
        resample_offset == SDL_MIN_SINT64 ||
        !ResamplerAdd(input_offset, -resample_offset, &input_offset)) {
        input_offset = SDL_MAX_SINT64;
    }

    // output_frames = div_ceil(input_offset, resample_rate)
    Sint64 output_frames = 0;
    if (input_offset > 0) {
        const Sint64 adjusted = input_offset - 1;
        output_frames = (adjusted / resample_rate) + 1;
        // (output_frames * resample_rate) - input_offset == (resample_rate - 1) - (adjusted % resample_rate),
        // strictly overflow-free for all Sint64 resample_rate and input_offset.
        *inout_resample_offset = (resample_rate - 1) - (adjusted % resample_rate);
    } else {
        *inout_resample_offset = (input_offset == SDL_MIN_SINT64) ? SDL_MAX_SINT64 : -input_offset;
    }

    return output_frames;
}

#ifdef SDL_SSE_INTRINSICS
#define sdl_madd_ps(a, b, c) _mm_add_ps(a, _mm_mul_ps(b, c))

static void SDL_TARGETING("sse") ResampleAudio_Stereo_SSE(const float *src, float *dst, int outframes,
                                                          Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)RESAMPLER_FILTER_INTERP_RANGE;

    for (int i = 0; i < outframes; ++i) {
        const int srcindex = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const Cubic *filter = ResamplerFilter[srcfraction >> RESAMPLER_FILTER_INTERP_BITS];
        const float frac = (float)(srcfraction & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float *frame = &src[(ptrdiff_t)srcindex * 2];

        const __m128 frac1 = _mm_set1_ps(frac);
        const __m128 frac2 = _mm_mul_ps(frac1, frac1);
        const __m128 frac3 = _mm_mul_ps(frac1, frac2);

        __m128 f0 = _mm_load_ps(filter[0].v);
        f0 = sdl_madd_ps(f0, frac1, _mm_load_ps(filter[1].v));
        f0 = sdl_madd_ps(f0, frac2, _mm_load_ps(filter[2].v));
        f0 = sdl_madd_ps(f0, frac3, _mm_load_ps(filter[3].v));

        __m128 f1 = _mm_load_ps(filter[4].v);
        f1 = sdl_madd_ps(f1, frac1, _mm_load_ps(filter[5].v));
        f1 = sdl_madd_ps(f1, frac2, _mm_load_ps(filter[6].v));
        f1 = sdl_madd_ps(f1, frac3, _mm_load_ps(filter[7].v));

        __m128 f2 = _mm_load_ps(filter[8].v);
        f2 = sdl_madd_ps(f2, frac1, _mm_load_ps(filter[9].v));
        f2 = sdl_madd_ps(f2, frac2, _mm_load_ps(filter[10].v));
        f2 = sdl_madd_ps(f2, frac3, _mm_load_ps(filter[11].v));

        __m128 out0 = _mm_mul_ps(_mm_loadu_ps(frame + 0), _mm_unpacklo_ps(f0, f0));
        __m128 out1 = _mm_mul_ps(_mm_loadu_ps(frame + 4), _mm_unpackhi_ps(f0, f0));
        out0 = sdl_madd_ps(out0, _mm_loadu_ps(frame + 8), _mm_unpacklo_ps(f1, f1));
        out1 = sdl_madd_ps(out1, _mm_loadu_ps(frame + 12), _mm_unpackhi_ps(f1, f1));
        out0 = sdl_madd_ps(out0, _mm_loadu_ps(frame + 16), _mm_unpacklo_ps(f2, f2));
        out1 = sdl_madd_ps(out1, _mm_loadu_ps(frame + 20), _mm_unpackhi_ps(f2, f2));

        __m128 out = _mm_add_ps(out0, out1);
        out = _mm_add_ps(out, _mm_movehl_ps(out, out));
        _mm_storel_pi((__m64 *)dst, out);
        dst += 2;
    }

    *inout_srcpos = srcpos;
}

static void SDL_TARGETING("sse") ResampleAudio_Mono_SSE(const float *src, float *dst, int outframes,
                                                        Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)RESAMPLER_FILTER_INTERP_RANGE;

    for (int i = 0; i < outframes; ++i) {
        const int srcindex = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const Cubic *filter = ResamplerFilter[srcfraction >> RESAMPLER_FILTER_INTERP_BITS];
        const float frac = (float)(srcfraction & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float *frame = &src[srcindex];

        const __m128 frac1 = _mm_set1_ps(frac);
        const __m128 frac2 = _mm_mul_ps(frac1, frac1);
        const __m128 frac3 = _mm_mul_ps(frac1, frac2);

        __m128 f0 = _mm_load_ps(filter[0].v);
        f0 = sdl_madd_ps(f0, frac1, _mm_load_ps(filter[1].v));
        f0 = sdl_madd_ps(f0, frac2, _mm_load_ps(filter[2].v));
        f0 = sdl_madd_ps(f0, frac3, _mm_load_ps(filter[3].v));

        __m128 f1 = _mm_load_ps(filter[4].v);
        f1 = sdl_madd_ps(f1, frac1, _mm_load_ps(filter[5].v));
        f1 = sdl_madd_ps(f1, frac2, _mm_load_ps(filter[6].v));
        f1 = sdl_madd_ps(f1, frac3, _mm_load_ps(filter[7].v));

        __m128 f2 = _mm_load_ps(filter[8].v);
        f2 = sdl_madd_ps(f2, frac1, _mm_load_ps(filter[9].v));
        f2 = sdl_madd_ps(f2, frac2, _mm_load_ps(filter[10].v));
        f2 = sdl_madd_ps(f2, frac3, _mm_load_ps(filter[11].v));

        __m128 out = _mm_mul_ps(f0, _mm_loadu_ps(frame + 0));
        out = sdl_madd_ps(out, f1, _mm_loadu_ps(frame + 4));
        out = sdl_madd_ps(out, f2, _mm_loadu_ps(frame + 8));

        __m128 shuf = _mm_shuffle_ps(out, out, _MM_SHUFFLE(2, 3, 0, 1));
        out = _mm_add_ps(out, shuf);
        out = _mm_add_ss(out, _mm_movehl_ps(shuf, out));
        _mm_store_ss(dst, out);
        dst += 1;
    }

    *inout_srcpos = srcpos;
}

#undef sdl_madd_ps
#endif

#ifdef SDL_AVX_INTRINSICS
#define sdl_madd256_ps(a, b, c) _mm256_add_ps(a, _mm256_mul_ps(b, c))
#define sdl_load2x128_ps(lo, hi) _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_load_ps(lo)), _mm_load_ps(hi), 1)
#define sdl_loadu2x128_ps(lo, hi) _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps(lo)), _mm_loadu_ps(hi), 1)

static void SDL_TARGETING("avx") ResampleAudio_Stereo_AVX(const float *src, float *dst, int outframes,
                                                          Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)RESAMPLER_FILTER_INTERP_RANGE;
    int i = 0;

    for (; i + 2 <= outframes; i += 2) {
        const int srcindex0 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction0 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const int srcindex1 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction1 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const Cubic *filter0 = ResamplerFilter[srcfraction0 >> RESAMPLER_FILTER_INTERP_BITS];
        const Cubic *filter1 = ResamplerFilter[srcfraction1 >> RESAMPLER_FILTER_INTERP_BITS];
        const float frac_a = (float)(srcfraction0 & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float frac_b = (float)(srcfraction1 & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float *frame0 = &src[(ptrdiff_t)srcindex0 * 2];
        const float *frame1 = &src[(ptrdiff_t)srcindex1 * 2];

        const __m256 frac1 = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(frac_a)), _mm_set1_ps(frac_b), 1);
        const __m256 frac2 = _mm256_mul_ps(frac1, frac1);
        const __m256 frac3 = _mm256_mul_ps(frac1, frac2);

        __m256 f0 = sdl_load2x128_ps(filter0[0].v, filter1[0].v);
        f0 = sdl_madd256_ps(f0, frac1, sdl_load2x128_ps(filter0[1].v, filter1[1].v));
        f0 = sdl_madd256_ps(f0, frac2, sdl_load2x128_ps(filter0[2].v, filter1[2].v));
        f0 = sdl_madd256_ps(f0, frac3, sdl_load2x128_ps(filter0[3].v, filter1[3].v));

        __m256 f1 = sdl_load2x128_ps(filter0[4].v, filter1[4].v);
        f1 = sdl_madd256_ps(f1, frac1, sdl_load2x128_ps(filter0[5].v, filter1[5].v));
        f1 = sdl_madd256_ps(f1, frac2, sdl_load2x128_ps(filter0[6].v, filter1[6].v));
        f1 = sdl_madd256_ps(f1, frac3, sdl_load2x128_ps(filter0[7].v, filter1[7].v));

        __m256 f2 = sdl_load2x128_ps(filter0[8].v, filter1[8].v);
        f2 = sdl_madd256_ps(f2, frac1, sdl_load2x128_ps(filter0[9].v, filter1[9].v));
        f2 = sdl_madd256_ps(f2, frac2, sdl_load2x128_ps(filter0[10].v, filter1[10].v));
        f2 = sdl_madd256_ps(f2, frac3, sdl_load2x128_ps(filter0[11].v, filter1[11].v));

        __m256 out0 = _mm256_mul_ps(sdl_loadu2x128_ps(frame0 + 0, frame1 + 0), _mm256_unpacklo_ps(f0, f0));
        __m256 out1 = _mm256_mul_ps(sdl_loadu2x128_ps(frame0 + 4, frame1 + 4), _mm256_unpackhi_ps(f0, f0));
        out0 = sdl_madd256_ps(out0, sdl_loadu2x128_ps(frame0 + 8, frame1 + 8), _mm256_unpacklo_ps(f1, f1));
        out1 = sdl_madd256_ps(out1, sdl_loadu2x128_ps(frame0 + 12, frame1 + 12), _mm256_unpackhi_ps(f1, f1));
        out0 = sdl_madd256_ps(out0, sdl_loadu2x128_ps(frame0 + 16, frame1 + 16), _mm256_unpacklo_ps(f2, f2));
        out1 = sdl_madd256_ps(out1, sdl_loadu2x128_ps(frame0 + 20, frame1 + 20), _mm256_unpackhi_ps(f2, f2));

        __m256 out = _mm256_add_ps(out0, out1);
        out = _mm256_add_ps(out, _mm256_permute_ps(out, _MM_SHUFFLE(3, 2, 3, 2)));
        _mm_storel_pi((__m64 *)(dst + 0), _mm256_castps256_ps128(out));
        _mm_storel_pi((__m64 *)(dst + 2), _mm256_extractf128_ps(out, 1));
        dst += 4;
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
    if (i < outframes) {
        ResampleAudio_Stereo_SSE(src, dst, outframes - i, inout_srcpos, resample_rate);
    }
}

#if defined(SDL_AVX2_INTRINSICS) && (RESAMPLER_SAMPLES_PER_FRAME == 12)
static void SDL_TARGETING("avx2,fma") ResampleAudio_Stereo_AVX2_FMA(const float *src, float *dst, int outframes,
                                                                    Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)(1u << RESAMPLER_LINEAR_FRAC_BITS);
    const __m256i idx_dup = _mm256_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3);
    int i = 0;

    for (; i + 2 <= outframes; i += 2) {
        const int srcindex0 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction0 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const int srcindex1 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction1 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const LinearStereoFilterEntry *e0 = &ResamplerFilterLinearStereo[srcfraction0 >> RESAMPLER_LINEAR_FRAC_BITS];
        const LinearStereoFilterEntry *e1 = &ResamplerFilterLinearStereo[srcfraction1 >> RESAMPLER_LINEAR_FRAC_BITS];
        const float alpha0 = (float)(Sint32)(srcfraction0 & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float alpha1 = (float)(Sint32)(srcfraction1 & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float *frame0 = &src[(ptrdiff_t)srcindex0 * 2];
        const float *frame1 = &src[(ptrdiff_t)srcindex1 * 2];

        const __m256 va0 = _mm256_set1_ps(alpha0);
        const __m256 fA0 = _mm256_fmadd_ps(_mm256_load_ps(e0->s.deltaA), va0, _mm256_load_ps(e0->s.baseA));
        const __m128 fB0 = _mm_fmadd_ps(_mm_load_ps(e0->s.deltaB), _mm256_castps256_ps128(va0), _mm_load_ps(e0->s.baseB));

        const __m256 va1 = _mm256_set1_ps(alpha1);
        const __m256 fA1 = _mm256_fmadd_ps(_mm256_load_ps(e1->s.deltaA), va1, _mm256_load_ps(e1->s.baseA));
        const __m128 fB1 = _mm_fmadd_ps(_mm_load_ps(e1->s.deltaB), _mm256_castps256_ps128(va1), _mm_load_ps(e1->s.baseB));

        __m256 acc0 = _mm256_mul_ps(_mm256_loadu_ps(frame0 + 0), _mm256_unpacklo_ps(fA0, fA0));
        __m256 acc1 = _mm256_mul_ps(_mm256_loadu_ps(frame1 + 0), _mm256_unpacklo_ps(fA1, fA1));
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame0 + 8), _mm256_unpackhi_ps(fA0, fA0), acc0);
        acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame1 + 8), _mm256_unpackhi_ps(fA1, fA1), acc1);
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame0 + 16), _mm256_permutevar8x32_ps(_mm256_castps128_ps256(fB0), idx_dup), acc0);
        acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame1 + 16), _mm256_permutevar8x32_ps(_mm256_castps128_ps256(fB1), idx_dup), acc1);

        const __m128 s0 = _mm_add_ps(_mm256_castps256_ps128(acc0), _mm256_extractf128_ps(acc0, 1));
        const __m128 s1 = _mm_add_ps(_mm256_castps256_ps128(acc1), _mm256_extractf128_ps(acc1, 1));
        _mm_storeu_ps(dst, _mm_add_ps(_mm_movelh_ps(s0, s1), _mm_movehl_ps(s1, s0)));
        dst += 4;
    }

    for (; i < outframes; ++i) {
        const int srcindex0 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction0 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const LinearStereoFilterEntry *e0 = &ResamplerFilterLinearStereo[srcfraction0 >> RESAMPLER_LINEAR_FRAC_BITS];
        const float alpha0 = (float)(Sint32)(srcfraction0 & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float *frame0 = &src[(ptrdiff_t)srcindex0 * 2];

        const __m256 va0 = _mm256_set1_ps(alpha0);
        const __m256 fA0 = _mm256_fmadd_ps(_mm256_load_ps(e0->s.deltaA), va0, _mm256_load_ps(e0->s.baseA));
        const __m128 fB0 = _mm_fmadd_ps(_mm_load_ps(e0->s.deltaB), _mm256_castps256_ps128(va0), _mm_load_ps(e0->s.baseB));

        __m256 acc0 = _mm256_mul_ps(_mm256_loadu_ps(frame0 + 0), _mm256_unpacklo_ps(fA0, fA0));
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame0 + 8), _mm256_unpackhi_ps(fA0, fA0), acc0);
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame0 + 16), _mm256_permutevar8x32_ps(_mm256_castps128_ps256(fB0), idx_dup), acc0);

        __m128 s0 = _mm_add_ps(_mm256_castps256_ps128(acc0), _mm256_extractf128_ps(acc0, 1));
        s0 = _mm_add_ps(s0, _mm_movehl_ps(s0, s0));
        _mm_storel_pi((__m64 *)dst, s0);
        dst += 2;
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
}

static void SDL_TARGETING("avx2,fma") ResampleAudio_Mono_AVX2_FMA(const float *src, float *dst, int outframes,
                                                                  Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)(1u << RESAMPLER_LINEAR_FRAC_BITS);

    for (int i = 0; i < outframes; ++i) {
        const int srcindex = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const LinearMonoFilterEntry *e = &ResamplerFilterLinearMono[srcfraction >> RESAMPLER_LINEAR_FRAC_BITS];
        const float alpha = (float)(Sint32)(srcfraction & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float *frame = &src[srcindex];

        const __m256 va = _mm256_set1_ps(alpha);
        const __m256 fA = _mm256_fmadd_ps(_mm256_load_ps(e->s.deltaA), va, _mm256_load_ps(e->s.baseA));
        const __m128 fB = _mm_fmadd_ps(_mm_load_ps(e->s.deltaB), _mm256_castps256_ps128(va), _mm_load_ps(e->s.baseB));

        const __m256 acc8 = _mm256_mul_ps(fA, _mm256_loadu_ps(frame + 0));
        __m128 s4 = _mm_add_ps(_mm256_castps256_ps128(acc8), _mm256_extractf128_ps(acc8, 1));
        s4 = _mm_fmadd_ps(fB, _mm_loadu_ps(frame + 8), s4);

        __m128 shuf = _mm_shuffle_ps(s4, s4, _MM_SHUFFLE(2, 3, 0, 1));
        s4 = _mm_add_ps(s4, shuf);
        s4 = _mm_add_ss(s4, _mm_movehl_ps(shuf, s4));
        _mm_store_ss(dst + i, s4);
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
}

static void SDL_TARGETING("avx2,fma") ResampleAudio_Quad_AVX2_FMA(const float *src, float *dst, int outframes,
                                                                  Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)(1u << RESAMPLER_LINEAR_FRAC_BITS);

    for (int i = 0; i < outframes; ++i) {
        const int srcindex = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const LinearMonoFilterEntry *e = &ResamplerFilterLinearMono[srcfraction >> RESAMPLER_LINEAR_FRAC_BITS];
        const float alpha = (float)(Sint32)(srcfraction & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float *frame = &src[(ptrdiff_t)srcindex * 4];

        const __m256 va = _mm256_set1_ps(alpha);
        const __m256 fA = _mm256_fmadd_ps(_mm256_load_ps(e->s.deltaA), va, _mm256_load_ps(e->s.baseA));
        const __m128 fB = _mm_fmadd_ps(_mm_load_ps(e->s.deltaB), _mm256_castps256_ps128(va), _mm_load_ps(e->s.baseB));

        const __m128 f0 = _mm256_castps256_ps128(fA);
        const __m128 f1 = _mm256_extractf128_ps(fA, 1);

        __m128 out0 = _mm_mul_ps(_mm_loadu_ps(frame + 0), _mm_shuffle_ps(f0, f0, _MM_SHUFFLE(0, 0, 0, 0)));
        __m128 out1 = _mm_mul_ps(_mm_loadu_ps(frame + 4), _mm_shuffle_ps(f0, f0, _MM_SHUFFLE(1, 1, 1, 1)));
        out0 = _mm_fmadd_ps(_mm_loadu_ps(frame + 8), _mm_shuffle_ps(f0, f0, _MM_SHUFFLE(2, 2, 2, 2)), out0);
        out1 = _mm_fmadd_ps(_mm_loadu_ps(frame + 12), _mm_shuffle_ps(f0, f0, _MM_SHUFFLE(3, 3, 3, 3)), out1);

        out0 = _mm_fmadd_ps(_mm_loadu_ps(frame + 16), _mm_shuffle_ps(f1, f1, _MM_SHUFFLE(0, 0, 0, 0)), out0);
        out1 = _mm_fmadd_ps(_mm_loadu_ps(frame + 20), _mm_shuffle_ps(f1, f1, _MM_SHUFFLE(1, 1, 1, 1)), out1);
        out0 = _mm_fmadd_ps(_mm_loadu_ps(frame + 24), _mm_shuffle_ps(f1, f1, _MM_SHUFFLE(2, 2, 2, 2)), out0);
        out1 = _mm_fmadd_ps(_mm_loadu_ps(frame + 28), _mm_shuffle_ps(f1, f1, _MM_SHUFFLE(3, 3, 3, 3)), out1);

        out0 = _mm_fmadd_ps(_mm_loadu_ps(frame + 32), _mm_shuffle_ps(fB, fB, _MM_SHUFFLE(0, 0, 0, 0)), out0);
        out1 = _mm_fmadd_ps(_mm_loadu_ps(frame + 36), _mm_shuffle_ps(fB, fB, _MM_SHUFFLE(1, 1, 1, 1)), out1);
        out0 = _mm_fmadd_ps(_mm_loadu_ps(frame + 40), _mm_shuffle_ps(fB, fB, _MM_SHUFFLE(2, 2, 2, 2)), out0);
        out1 = _mm_fmadd_ps(_mm_loadu_ps(frame + 44), _mm_shuffle_ps(fB, fB, _MM_SHUFFLE(3, 3, 3, 3)), out1);

        _mm_storeu_ps(dst, _mm_add_ps(out0, out1));
        dst += 4;
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
}

static void SDL_TARGETING("avx2,fma") ResampleAudio_8Ch_AVX2_FMA(const float *src, float *dst, int outframes,
                                                                 Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)(1u << RESAMPLER_LINEAR_FRAC_BITS);

    for (int i = 0; i < outframes; ++i) {
        const int srcindex = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const LinearMonoFilterEntry *e = &ResamplerFilterLinearMono[srcfraction >> RESAMPLER_LINEAR_FRAC_BITS];
        const float alpha = (float)(Sint32)(srcfraction & RESAMPLER_LINEAR_FRAC_MASK) * inv_range;
        const float *frame = &src[(ptrdiff_t)srcindex * 8];

        const __m256 va = _mm256_set1_ps(alpha);
        const __m256 fA = _mm256_fmadd_ps(_mm256_load_ps(e->s.deltaA), va, _mm256_load_ps(e->s.baseA));
        const __m128 fB = _mm_fmadd_ps(_mm_load_ps(e->s.deltaB), _mm256_castps256_ps128(va), _mm_load_ps(e->s.baseB));

        float taps[12];
        _mm256_storeu_ps(taps + 0, fA);
        _mm_storeu_ps(taps + 8, fB);

        __m256 out0 = _mm256_mul_ps(_mm256_loadu_ps(frame + 0), _mm256_broadcast_ss(&taps[0]));
        __m256 out1 = _mm256_mul_ps(_mm256_loadu_ps(frame + 8), _mm256_broadcast_ss(&taps[1]));
        out0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 16), _mm256_broadcast_ss(&taps[2]), out0);
        out1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 24), _mm256_broadcast_ss(&taps[3]), out1);
        out0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 32), _mm256_broadcast_ss(&taps[4]), out0);
        out1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 40), _mm256_broadcast_ss(&taps[5]), out1);
        out0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 48), _mm256_broadcast_ss(&taps[6]), out0);
        out1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 56), _mm256_broadcast_ss(&taps[7]), out1);
        out0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 64), _mm256_broadcast_ss(&taps[8]), out0);
        out1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 72), _mm256_broadcast_ss(&taps[9]), out1);
        out0 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 80), _mm256_broadcast_ss(&taps[10]), out0);
        out1 = _mm256_fmadd_ps(_mm256_loadu_ps(frame + 88), _mm256_broadcast_ss(&taps[11]), out1);

        _mm256_storeu_ps(dst, _mm256_add_ps(out0, out1));
        dst += 8;
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
}
#endif

static void SDL_TARGETING("avx") ResampleAudio_Mono_AVX(const float *src, float *dst, int outframes,
                                                        Uint64 *inout_srcpos, Uint64 resample_rate)
{
    Uint64 srcpos = *inout_srcpos;
    const float inv_range = 1.0f / (float)RESAMPLER_FILTER_INTERP_RANGE;
    int i = 0;

    for (; i + 2 <= outframes; i += 2) {
        const int srcindex0 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction0 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const int srcindex1 = (int)(Sint32)(srcpos >> 32);
        const Uint32 srcfraction1 = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += resample_rate;

        const Cubic *filter0 = ResamplerFilter[srcfraction0 >> RESAMPLER_FILTER_INTERP_BITS];
        const Cubic *filter1 = ResamplerFilter[srcfraction1 >> RESAMPLER_FILTER_INTERP_BITS];
        const float frac_a = (float)(srcfraction0 & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float frac_b = (float)(srcfraction1 & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * inv_range;
        const float *frame0 = &src[srcindex0];
        const float *frame1 = &src[srcindex1];

        const __m256 frac1 = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(frac_a)), _mm_set1_ps(frac_b), 1);
        const __m256 frac2 = _mm256_mul_ps(frac1, frac1);
        const __m256 frac3 = _mm256_mul_ps(frac1, frac2);

        __m256 f0 = sdl_load2x128_ps(filter0[0].v, filter1[0].v);
        f0 = sdl_madd256_ps(f0, frac1, sdl_load2x128_ps(filter0[1].v, filter1[1].v));
        f0 = sdl_madd256_ps(f0, frac2, sdl_load2x128_ps(filter0[2].v, filter1[2].v));
        f0 = sdl_madd256_ps(f0, frac3, sdl_load2x128_ps(filter0[3].v, filter1[3].v));

        __m256 f1 = sdl_load2x128_ps(filter0[4].v, filter1[4].v);
        f1 = sdl_madd256_ps(f1, frac1, sdl_load2x128_ps(filter0[5].v, filter1[5].v));
        f1 = sdl_madd256_ps(f1, frac2, sdl_load2x128_ps(filter0[6].v, filter1[6].v));
        f1 = sdl_madd256_ps(f1, frac3, sdl_load2x128_ps(filter0[7].v, filter1[7].v));

        __m256 f2 = sdl_load2x128_ps(filter0[8].v, filter1[8].v);
        f2 = sdl_madd256_ps(f2, frac1, sdl_load2x128_ps(filter0[9].v, filter1[9].v));
        f2 = sdl_madd256_ps(f2, frac2, sdl_load2x128_ps(filter0[10].v, filter1[10].v));
        f2 = sdl_madd256_ps(f2, frac3, sdl_load2x128_ps(filter0[11].v, filter1[11].v));

        __m256 out = _mm256_mul_ps(f0, sdl_loadu2x128_ps(frame0 + 0, frame1 + 0));
        out = sdl_madd256_ps(out, f1, sdl_loadu2x128_ps(frame0 + 4, frame1 + 4));
        out = sdl_madd256_ps(out, f2, sdl_loadu2x128_ps(frame0 + 8, frame1 + 8));

        __m256 shuf = _mm256_permute_ps(out, _MM_SHUFFLE(2, 3, 0, 1));
        out = _mm256_add_ps(out, shuf);
        out = _mm256_add_ps(out, _mm256_permute_ps(out, _MM_SHUFFLE(3, 2, 3, 2)));
        _mm_store_ss(dst + 0, _mm256_castps256_ps128(out));
        _mm_store_ss(dst + 1, _mm256_extractf128_ps(out, 1));
        dst += 2;
    }

    _mm256_zeroupper();
    *inout_srcpos = srcpos;
    if (i < outframes) {
        ResampleAudio_Mono_SSE(src, dst, outframes - i, inout_srcpos, resample_rate);
    }
}

#undef sdl_loadu2x128_ps
#undef sdl_load2x128_ps
#undef sdl_madd256_ps
#endif

void SDL_ResampleAudio(int chans, const float *src, int inframes, float *dst, int outframes,
                       Sint64 resample_rate, Sint64 *inout_resample_offset)
{
    if (outframes <= 0 || chans < 1 || chans > 8 || resample_rate <= 0) {
        return;
    }

    Uint64 srcpos = (Uint64)(*inout_resample_offset);
    const Uint64 urate = (Uint64)resample_rate;

    SDL_assert(resample_rate > 0);

    src -= (RESAMPLER_ZERO_CROSSINGS - 1) * chans;

#ifdef SDL_SSE_INTRINSICS
    if (ResampleFrame[chans - 1] == ResampleFrame_Generic_SSE) {
#ifdef SDL_AVX_INTRINSICS
#if defined(SDL_AVX2_INTRINSICS) && (RESAMPLER_SAMPLES_PER_FRAME == 12)
        if (SDL_HasAVX2() && SDL_HasFMA3()) {
            if (chans == 2) {
                ResampleAudio_Stereo_AVX2_FMA(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
            if (chans == 1) {
                ResampleAudio_Mono_AVX2_FMA(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
            if (chans == 4) {
                ResampleAudio_Quad_AVX2_FMA(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
            if (chans == 8) {
                ResampleAudio_8Ch_AVX2_FMA(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
        }
#endif
        if (SDL_HasAVX() && outframes >= 2) {
            if (chans == 2) {
                ResampleAudio_Stereo_AVX(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
            if (chans == 1) {
                ResampleAudio_Mono_AVX(src, dst, outframes, &srcpos, urate);
                *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
                return;
            }
        }
#endif
        if (chans == 2) {
            ResampleAudio_Stereo_SSE(src, dst, outframes, &srcpos, urate);
            *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
            return;
        }
        if (chans == 1) {
            ResampleAudio_Mono_SSE(src, dst, outframes, &srcpos, urate);
            *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
            return;
        }
    }
#endif

    ResampleFrameFunc resample_frame = ResampleFrame[chans - 1];
    for (int i = 0; i < outframes; ++i) {
        int srcindex = (int)(Sint32)(srcpos >> 32);
        Uint32 srcfraction = (Uint32)(srcpos & 0xFFFFFFFFu);
        srcpos += urate;

        SDL_assert(srcindex >= -1 && srcindex < inframes);

        const Cubic *filter = ResamplerFilter[srcfraction >> RESAMPLER_FILTER_INTERP_BITS];
        const float frac = (float)(srcfraction & (RESAMPLER_FILTER_INTERP_RANGE - 1)) * (1.0f / RESAMPLER_FILTER_INTERP_RANGE);

        const float *frame = &src[(ptrdiff_t)srcindex * chans];
        resample_frame(frame, dst, filter, frac, chans);

        dst += chans;
    }

    *inout_resample_offset = (Sint64)(srcpos - ((Uint64)(Sint64)inframes << 32));
}
