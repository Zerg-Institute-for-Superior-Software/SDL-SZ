/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Lets another thread run at the assertions of SDL_audiocvt.c, to see what
 * happens if the thread that uses a stream is interrupted there.
 */
#include "SDL_internal.h"

static void InterruptAtAssertion(void);

#undef SDL_assert
#define SDL_assert(condition) ((void)(InterruptAtAssertion(), (condition)))

#include "../../../src/audio/SDL_audiocvt.c"

#include "regression.h"

static SDL_AudioStream *interrupted_stream;
static SDL_AudioDeviceID device_to_close;

static int SDLCALL CloseDeviceThread(void *data)
{
    SDL_AudioStream *stream = (SDL_AudioStream *)data;

    /* Closing the device needs the lock of the stream. If the interrupted thread has it, it goes on first. */
    if (SDL_TryLockMutex(stream->lock)) {
        SDL_UnlockMutex(stream->lock);
        SDL_CloseAudioDevice(device_to_close);
    }
    return 0;
}

static void InterruptAtAssertion(void)
{
    if (interrupted_stream) {
        SDL_Thread *thread = SDL_CreateThread(CloseDeviceThread, "CloseDevice", interrupted_stream);
        REQUIRE(thread != NULL);
        interrupted_stream = NULL;
        SDL_WaitThread(thread, NULL);
    }
}

static void close_device_while_destroying(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioSpec device_spec;
    int i;

    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_AUDIO)) {
        SKIP("the dummy audio driver isn't available");
    }

    /* without and with another thread that closes the device */
    for (i = 0; i < 2; ++i) {
        SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        REQUIRE(stream != NULL);
        device_to_close = SDL_GetAudioStreamDevice(stream);
        REQUIRE(device_to_close != 0);
        CHECK(SDL_GetAudioDeviceFormat(device_to_close, &device_spec, NULL));

        interrupted_stream = (i == 1) ? stream : NULL;
        SDL_DestroyAudioStream(stream);
        CHECK(!SDL_GetAudioDeviceFormat(device_to_close, &device_spec, NULL));
    }

    SDL_Quit();
}

static void mixer_and_f32_cvt_saturation_and_alignment(void)
{
    /* NULL parameter validation */
    Uint8 dummy[16] = { 0 };
    CHECK(!SDL_MixAudio(NULL, dummy, SDL_AUDIO_S16, 16, 1.0f));
    CHECK(!SDL_MixAudio(dummy, NULL, SDL_AUDIO_S16, 16, 1.0f));

    /* Overdrive (fvolume > 1.0f) must saturate without polarity wraparound across U8/S8/S16, even unaligned */
    Uint8 s16_src_raw[32 + 4], s16_dst_raw[32 + 4];
    SDL_zero(s16_src_raw);
    SDL_zero(s16_dst_raw);
    Uint8 *s16_src = s16_src_raw + 1;
    Uint8 *s16_dst = s16_dst_raw + 3;
    const Sint16 peak = 32000;
    for (int i = 0; i < 16; ++i) {
        SDL_memcpy(s16_src + i * 2, &peak, 2);
    }
    CHECK(SDL_MixAudio(s16_dst, s16_src, SDL_AUDIO_S16, 32, 2.0f));
    for (int i = 0; i < 16; ++i) {
        Sint16 v = 0;
        SDL_memcpy(&v, s16_dst + i * 2, 2);
        CHECK_INT(v, SDL_MAX_SINT16);
    }

    /* NaN and +Inf volume must not UB/wrap */
    volatile float zero_f = 0.0f;
    const float nan_f = zero_f / zero_f;
    const float inf_f = 1.0f / zero_f;
    Uint8 u8_src[8] = { 255, 255, 0, 0, 200, 50, 128, 128 };
    Uint8 u8_dst[8] = { 128, 128, 128, 128, 128, 128, 128, 128 };
    CHECK(SDL_MixAudio(u8_dst, u8_src, SDL_AUDIO_U8, 8, nan_f));
    CHECK_INT(u8_dst[0], 128);
    CHECK(SDL_MixAudio(u8_dst, u8_src, SDL_AUDIO_U8, 8, 2.0f));
    CHECK_INT(u8_dst[0], 255);
    CHECK_INT(u8_dst[2], 0);
    CHECK(SDL_MixAudio(u8_dst, u8_src, SDL_AUDIO_U8, 8, inf_f));
    CHECK_INT(u8_dst[0], 255);

    /* F32 -> S8/U8/S16/S32 loud finite & Inf/NaN saturation */
    const float vec[16] = { -inf_f, -512.0f, -300.0f, -256.0f, -1.0f, 0.0f, 1.0f, 255.0f,
                            256.0f, 512.0f, inf_f, nan_f, 0.5f, -0.5f, 1e30f, -1e30f };
    SDL_AudioSpec src_spec = { SDL_AUDIO_F32, 1, 48000 };
    SDL_AudioSpec dst_s8 = { SDL_AUDIO_S8, 1, 48000 };
    SDL_AudioSpec dst_u8 = { SDL_AUDIO_U8, 1, 48000 };
    SDL_AudioSpec dst_s16 = { SDL_AUDIO_S16, 1, 48000 };
    SDL_AudioSpec dst_s32 = { SDL_AUDIO_S32, 1, 48000 };
    Uint8 *out = NULL;
    int out_len = 0;

    CHECK(SDL_ConvertAudioSamples(&src_spec, (const Uint8 *)vec, sizeof(vec), &dst_s8, &out, &out_len));
    CHECK_INT(((Sint8 *)out)[0], -128);
    CHECK_INT(((Sint8 *)out)[8], 127); /* +256.0f */
    CHECK_INT(((Sint8 *)out)[9], 127); /* +512.0f */
    CHECK_INT(((Sint8 *)out)[11], 0);  /* NaN */
    SDL_free(out);

    CHECK(SDL_ConvertAudioSamples(&src_spec, (const Uint8 *)vec, sizeof(vec), &dst_u8, &out, &out_len));
    CHECK_INT(out[0], 0);
    CHECK_INT(out[7], 255); /* +255.0f */
    CHECK_INT(out[8], 255); /* +256.0f */
    CHECK_INT(out[11], 128); /* NaN -> 0.0f -> 128 */
    SDL_free(out);

    CHECK(SDL_ConvertAudioSamples(&src_spec, (const Uint8 *)vec, sizeof(vec), &dst_s16, &out, &out_len));
    CHECK_INT(((Sint16 *)out)[0], -32768);
    CHECK_INT(((Sint16 *)out)[2], -32768); /* -300.0f */
    CHECK_INT(((Sint16 *)out)[10], 32767); /* +Inf */
    CHECK_INT(((Sint16 *)out)[11], 0);     /* NaN */
    SDL_free(out);

    CHECK(SDL_ConvertAudioSamples(&src_spec, (const Uint8 *)vec, sizeof(vec), &dst_s32, &out, &out_len));
    CHECK_INT(((Sint32 *)out)[0], SDL_MIN_SINT32);
    CHECK_INT(((Sint32 *)out)[10], SDL_MAX_SINT32);
    CHECK_INT(((Sint32 *)out)[11], 0); /* NaN must map to 0 */
    SDL_free(out);
}

static void resampler_extreme_rates_and_unaligned_chmap(void)
{
    /* NULL channel map calls must not deref NULL */
    CHECK(!SDL_SetAudioStreamInputChannelMap(NULL, NULL, 0));
    CHECK(!SDL_SetAudioStreamOutputChannelMap(NULL, NULL, 0));

    /* Extreme sample rates: must not overflow Sint64 in GetResamplerOutputFrames / ResampleAudio */
    Sint64 offset = 0;
    const Sint64 rate = SDL_GetResampleRate(1500000000, 1);
    const Sint64 out_frames = SDL_GetResamplerOutputFrames(2000000000LL, rate, &offset);
    CHECK(out_frames == 2);
    CHECK(offset >= 0 && offset < rate);
    CHECK_INT((int)SDL_GetResamplerInputFrames(0, rate, rate), 0);

    /* Unaligned NoCopy S16 buffer through channel-mapped stream + gain == 0.0f silence fast path */
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);
    const int chmap[2] = { 1, 0 };
    CHECK(SDL_SetAudioStreamOutputChannelMap(stream, chmap, 2));

    Uint8 raw[64 + 4];
    Uint8 *unaligned = raw + 1;
    const Sint16 pairs[16][2] = { { 100, 200 }, { 300, 400 } };
    SDL_memcpy(unaligned, pairs, 64);
    CHECK(SDL_PutAudioStreamDataNoCopy(stream, unaligned, 64, NULL, NULL));

    Sint16 got[32];
    CHECK_INT(SDL_GetAudioStreamData(stream, got, 64), 64);
    CHECK_INT(got[0], 200);
    CHECK_INT(got[1], 100);
    CHECK_INT(got[2], 400);
    CHECK_INT(got[3], 300);

    /* Unaligned planar data */
    const void *planes[2] = { raw + 1, raw + 33 };
    CHECK(SDL_PutAudioStreamPlanarData(stream, planes, 2, 8));
    CHECK(SDL_SetAudioStreamGain(stream, 0.0f));
    SDL_memset(got, 0x55, sizeof(got));
    CHECK_INT(SDL_GetAudioStreamData(stream, got, 32), 32);
    for (int i = 0; i < 16; ++i) {
        CHECK_INT(got[i], 0);
    }

    SDL_DestroyAudioStream(stream);
}

static SDL_malloc_func aq_orig_malloc;
static SDL_calloc_func aq_orig_calloc;
static SDL_realloc_func aq_orig_realloc;
static SDL_free_func aq_orig_free;
static int aq_fail_after;

static void *SDLCALL aq_oom_malloc(size_t size)
{
    if (aq_fail_after == 0) {
        return NULL;
    }
    if (aq_fail_after > 0) {
        --aq_fail_after;
    }
    return aq_orig_malloc(size);
}

static void *SDLCALL aq_oom_calloc(size_t nmemb, size_t size)
{
    if (aq_fail_after == 0) {
        return NULL;
    }
    if (aq_fail_after > 0) {
        --aq_fail_after;
    }
    return aq_orig_calloc(nmemb, size);
}

static void *SDLCALL aq_oom_realloc(void *mem, size_t size)
{
    if (aq_fail_after == 0) {
        return NULL;
    }
    if (aq_fail_after > 0) {
        --aq_fail_after;
    }
    return aq_orig_realloc(mem, size);
}

static void SDLCALL aq_oom_free(void *mem)
{
    aq_orig_free(mem);
}

static void audioqueue_atomic_oom_and_null_read(void)
{
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);

    /* Prime with 100 bytes */
    Uint8 seed[100];
    SDL_memset(seed, 0x11, sizeof(seed));
    CHECK(SDL_PutAudioStreamData(stream, seed, sizeof(seed)));
    const int before = SDL_GetAudioStreamQueued(stream);
    CHECK_INT(before, 100);

    /* Attempt 32 KiB multi-chunk write where 2nd chunk allocation fails -> queued bytes must stay 100 */
    Uint8 *big = (Uint8 *)SDL_calloc(1, 32768);
    REQUIRE(big != NULL);

    SDL_GetMemoryFunctions(&aq_orig_malloc, &aq_orig_calloc, &aq_orig_realloc, &aq_orig_free);
    aq_fail_after = 2; /* allow first new chunk+track, fail subsequent */
    SDL_SetMemoryFunctions(aq_oom_malloc, aq_oom_calloc, aq_oom_realloc, aq_oom_free);
    const bool put_ok = SDL_PutAudioStreamData(stream, big, 32768);
    SDL_SetMemoryFunctions(aq_orig_malloc, aq_orig_calloc, aq_orig_realloc, aq_orig_free);

    CHECK(!put_ok);
    CHECK_INT(SDL_GetAudioStreamQueued(stream), before);
    SDL_free(big);

    /* Direct SDL_ReadFromAudioQueue past end of incomplete track must return NULL safely (not crash) */
    Uint8 dst[4096];
    Uint8 scratch[4096];
    const Uint8 *res = SDL_ReadFromAudioQueue(stream->queue, dst, SDL_AUDIO_S16, 2, NULL, 0, 500, 0, scratch, 1.0f);
    CHECK(res == NULL);

    SDL_DestroyAudioStream(stream);
}

static void simd_channel_cvt_planar_interleave_resampler_and_hardening(void)
{
    static const int counts[] = { 1, 3, 7, 8, 15, 16, 17, 31, 32, 33, 65, 129, 257, 513 };

    /* 1. SIMD Stereo Planar Interleaving (8-bit, 16-bit, 32-bit) across odd & large frame counts */
    {
        Uint8 l8[520], r8[520], out8[520 * 2];
        Sint16 l16[520], r16[520], out16[520 * 2];
        float l32[520], r32[520], out32[520 * 2];
        for (int i = 0; i < 520; ++i) {
            l8[i] = (Uint8)((i * 7 + 13) & 0xFF);
            r8[i] = (Uint8)((i * 11 + 101) & 0xFF);
            l16[i] = (Sint16)(i * 53 - 12000);
            r16[i] = (Sint16)(15000 - i * 41);
            l32[i] = (float)i * 0.001f - 0.25f;
            r32[i] = 0.5f - (float)i * 0.0007f;
        }

        const SDL_AudioSpec sp8 = { SDL_AUDIO_U8, 2, 48000 };
        const SDL_AudioSpec sp16 = { SDL_AUDIO_S16, 2, 48000 };
        const SDL_AudioSpec sp32 = { SDL_AUDIO_F32, 2, 48000 };
        SDL_AudioStream *st8 = SDL_CreateAudioStream(&sp8, &sp8);
        SDL_AudioStream *st16 = SDL_CreateAudioStream(&sp16, &sp16);
        SDL_AudioStream *st32 = SDL_CreateAudioStream(&sp32, &sp32);
        REQUIRE(st8 && st16 && st32);

        for (size_t ci = 0; ci < SDL_arraysize(counts); ++ci) {
            const int n = counts[ci];
            const void *p8[2] = { l8 + 1, r8 + 3 };
            CHECK(SDL_PutAudioStreamPlanarData(st8, p8, 2, n));
            CHECK_INT(SDL_GetAudioStreamData(st8, out8, n * 2), n * 2);
            for (int i = 0; i < n; ++i) {
                CHECK_INT(out8[i * 2 + 0], l8[i + 1]);
                CHECK_INT(out8[i * 2 + 1], r8[i + 3]);
            }

            const void *p16[2] = { l16 + 1, r16 + 2 };
            CHECK(SDL_PutAudioStreamPlanarData(st16, p16, 2, n));
            CHECK_INT(SDL_GetAudioStreamData(st16, out16, n * 4), n * 4);
            for (int i = 0; i < n; ++i) {
                CHECK_INT(out16[i * 2 + 0], l16[i + 1]);
                CHECK_INT(out16[i * 2 + 1], r16[i + 2]);
            }

            const void *p32[2] = { l32 + 1, r32 + 3 };
            CHECK(SDL_PutAudioStreamPlanarData(st32, p32, 2, n));
            CHECK_INT(SDL_GetAudioStreamData(st32, out32, n * 8), n * 8);
            for (int i = 0; i < n; ++i) {
                CHECK(out32[i * 2 + 0] == l32[i + 1]);
                CHECK(out32[i * 2 + 1] == r32[i + 3]);
            }
        }
        SDL_DestroyAudioStream(st8);
        SDL_DestroyAudioStream(st16);
        SDL_DestroyAudioStream(st32);
    }

    /* 2. SIMD Channel Conversions (Stereo->Mono, Mono->Stereo in-place/out-of-place, 7.1->Stereo) & Gain */
    {
        float in_buf[513 * 8];
        float simd_out[513 * 8];
        float ref_out[513 * 8];
        float inplace_buf[513 * 2];
        for (int i = 0; i < 513 * 8; ++i) {
            in_buf[i] = 0.75f * SDL_sinf((float)i * 0.13f) - 0.1f;
        }

        for (size_t ci = 0; ci < SDL_arraysize(counts); ++ci) {
            const int n = counts[ci];

            /* Stereo -> Mono */
            SDL_ConvertStereoToMono(ref_out, in_buf, n);
            ConvertAudio(n, in_buf, SDL_AUDIO_F32, 2, NULL, simd_out, SDL_AUDIO_F32, 1, NULL, NULL, 1.0f);
            for (int i = 0; i < n; ++i) {
                CHECK(SDL_fabsf(simd_out[i] - ref_out[i]) < 1e-6f);
            }

            /* Mono -> Stereo (out-of-place and in-place) */
            SDL_ConvertMonoToStereo(ref_out, in_buf, n);
            ConvertAudio(n, in_buf, SDL_AUDIO_F32, 1, NULL, simd_out, SDL_AUDIO_F32, 2, NULL, NULL, 1.0f);
            SDL_memcpy(inplace_buf, in_buf, (size_t)n * sizeof(float));
            ConvertAudio(n, inplace_buf, SDL_AUDIO_F32, 1, NULL, inplace_buf, SDL_AUDIO_F32, 2, NULL, NULL, 1.0f);
            for (int i = 0; i < n * 2; ++i) {
                CHECK(simd_out[i] == ref_out[i]);
                CHECK(inplace_buf[i] == ref_out[i]);
            }

            /* 7.1 -> Stereo */
            SDL_Convert71ToStereo(ref_out, in_buf, n);
            ConvertAudio(n, in_buf, SDL_AUDIO_F32, 8, NULL, simd_out, SDL_AUDIO_F32, 2, NULL, NULL, 1.0f);
            for (int i = 0; i < n * 2; ++i) {
                CHECK(SDL_fabsf(simd_out[i] - ref_out[i]) < 1e-5f);
            }

            /* Gain adjustment across odd counts (AVX512/AVX/SSE/NEON paths) */
            const float gain = 0.375f;
            ConvertAudio(n, in_buf, SDL_AUDIO_F32, 2, NULL, simd_out, SDL_AUDIO_F32, 2, NULL, NULL, gain);
            for (int i = 0; i < n * 2; ++i) {
                CHECK(SDL_fabsf(simd_out[i] - (in_buf[i] * gain)) < 1e-6f);
            }
        }
    }

    /* 3. Polyphase Resampler (1ch, 2ch, 4ch, 8ch) upsample 44.1->48k and downsample 48->44.1k */
    {
        static const int ch_list[] = { 1, 2, 4, 8 };
        static const int rate_pairs[][2] = { { 44100, 48000 }, { 48000, 44100 } };
        float *in_pcm = (float *)SDL_malloc(2048u * 8u * sizeof(float));
        float *out_pcm = (float *)SDL_malloc(4096u * 8u * sizeof(float));
        REQUIRE(in_pcm && out_pcm);

        for (size_t ci = 0; ci < SDL_arraysize(ch_list); ++ci) {
            const int ch = ch_list[ci];
            for (size_t ri = 0; ri < SDL_arraysize(rate_pairs); ++ri) {
                const int src_hz = rate_pairs[ri][0];
                const int dst_hz = rate_pairs[ri][1];
                for (int i = 0; i < 2048; ++i) {
                    for (int c = 0; c < ch; ++c) {
                        const float phase = (float)c * 0.4f;
                        in_pcm[i * ch + c] = 0.6f * SDL_sinf(2.0f * 3.14159265f * 440.0f * (float)i / (float)src_hz + phase);
                    }
                }
                const SDL_AudioSpec src_spec = { SDL_AUDIO_F32, ch, src_hz };
                const SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, ch, dst_hz };
                SDL_AudioStream *st = SDL_CreateAudioStream(&src_spec, &dst_spec);
                REQUIRE(st != NULL);
                CHECK(SDL_PutAudioStreamData(st, in_pcm, 2048 * ch * (int)sizeof(float)));
                CHECK(SDL_FlushAudioStream(st));
                const int got_bytes = SDL_GetAudioStreamData(st, out_pcm, 4096 * ch * (int)sizeof(float));
                const int got_frames = got_bytes / (ch * (int)sizeof(float));
                const int expected_frames = (int)(((Sint64)2048 * dst_hz) / src_hz);
                CHECK(got_frames >= expected_frames - 4 && got_frames <= expected_frames + 4);

                for (int c = 0; c < ch; ++c) {
                    double sum_sq = 0.0;
                    for (int i = 64; i < got_frames - 64; ++i) {
                        const float v = out_pcm[i * ch + c];
                        CHECK(!SDL_isnan(v) && !SDL_isinf(v));
                        sum_sq += (double)v * (double)v;
                    }
                    const double rms = SDL_sqrt(sum_sq / (double)(got_frames - 128));
                    /* Expected RMS of 0.6 * sin is 0.6 / sqrt(2) ~= 0.424 */
                    CHECK(rms > 0.35 && rms < 0.50);
                }
                SDL_DestroyAudioStream(st);
            }
        }
        SDL_free(in_pcm);
        SDL_free(out_pcm);
    }

    /* 4. WAV Loader overflow hardening: huge RIFF/chunk sizes must fail cleanly */
    {
        static const Uint8 hostile_wav[] = {
            'R', 'I', 'F', 'F', 0xFF, 0xFF, 0xFF, 0xFF,
            'W', 'A', 'V', 'E',
            'f', 'm', 't', ' ', 0x10, 0x00, 0x00, 0x00,
            0x01, 0x00, 0x01, 0x00, 0x80, 0xBB, 0x00, 0x00,
            0x00, 0x77, 0x01, 0x00, 0x02, 0x00, 0x10, 0x00,
            'd', 'a', 't', 'a', 0xFF, 0xFF, 0xFF, 0xFF,
            0x00, 0x00, 0x00, 0x00
        };
        SDL_IOStream *io = SDL_IOFromConstMem(hostile_wav, sizeof(hostile_wav));
        REQUIRE(io != NULL);
        SDL_AudioSpec spec;
        Uint8 *buf = NULL;
        Uint32 len = 0;
        const bool ok = SDL_LoadWAV_IO(io, true, &spec, &buf, &len);
        if (ok) {
            /* If strictness allows truncated data chunk, len must never exceed remaining bytes (4) */
            CHECK(len <= 4u);
            SDL_free(buf);
        }
    }

    /* 5. Dummy audio driver hint hardening: Inf timescale / huge sample_frames must not hang or overflow */
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_AUDIO_DUMMY_TIMESCALE, "inf");
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "2147483647");
        if (SDL_Init(SDL_INIT_AUDIO)) {
            const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
            SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
            if (dev != 0) {
                SDL_CloseAudioDevice(dev);
            }
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
        SDL_SetHint(SDL_HINT_AUDIO_DUMMY_TIMESCALE, NULL);
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, NULL);
    }
}

static const RegressionCase cases[] = {
    { "close_device_while_destroying", close_device_while_destroying },
    { "mixer_and_f32_cvt_saturation_and_alignment", mixer_and_f32_cvt_saturation_and_alignment },
    { "resampler_extreme_rates_and_unaligned_chmap", resampler_extreme_rates_and_unaligned_chmap },
    { "audioqueue_atomic_oom_and_null_read", audioqueue_atomic_oom_and_null_read },
    { "simd_channel_cvt_planar_interleave_resampler_and_hardening", simd_channel_cvt_planar_interleave_resampler_and_hardening },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
