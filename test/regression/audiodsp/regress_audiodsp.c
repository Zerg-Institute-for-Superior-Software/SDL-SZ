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
#include "audio/SDL_audiodsp_c.h"
#include "regression.h"

#include <math.h>

/* Counting allocator for strict RT zero-alloc enforcement */
static SDL_malloc_func g_orig_malloc = NULL;
static SDL_calloc_func g_orig_calloc = NULL;
static SDL_realloc_func g_orig_realloc = NULL;
static SDL_free_func g_orig_free = NULL;
static SDL_AtomicInt g_gate_armed;
static SDL_AtomicInt g_alloc_hits;

static void *SDLCALL dsp_count_malloc(size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) SDL_AddAtomicInt(&g_alloc_hits, 1);
    return g_orig_malloc(s);
}
static void *SDLCALL dsp_count_calloc(size_t n, size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) SDL_AddAtomicInt(&g_alloc_hits, 1);
    return g_orig_calloc(n, s);
}
static void *SDLCALL dsp_count_realloc(void *p, size_t s)
{
    if (SDL_GetAtomicInt(&g_gate_armed)) SDL_AddAtomicInt(&g_alloc_hits, 1);
    return g_orig_realloc(p, s);
}
static void SDLCALL dsp_count_free(void *p) { g_orig_free(p); }

static void install_dsp_alloc_gate(void)
{
    SDL_GetOriginalMemoryFunctions(&g_orig_malloc, &g_orig_calloc, &g_orig_realloc, &g_orig_free);
    SDL_SetAtomicInt(&g_gate_armed, 0);
    SDL_SetAtomicInt(&g_alloc_hits, 0);
    SDL_SetMemoryFunctions(dsp_count_malloc, dsp_count_calloc, dsp_count_realloc, dsp_count_free);
}

static float ComputeChannelRMS(const float *buf, Uint32 frames, int channels, int ch)
{
    double sum = 0.0;
    for (Uint32 i = 0; i < frames; ++i) {
        const float v = buf[i * (Uint32)channels + (Uint32)ch];
        sum += (double)v * (double)v;
    }
    return (float)SDL_sqrt(sum / (double)frames);
}

static void test_hrtf_3d_spatial_itd_attenuation_and_simd_vs_scalar(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    /* Generate a 1 kHz mono test tone */
    static const Uint32 odd_counts[] = { 1, 7, 15, 16, 17, 63, 127, 257, 513 };
    float mono[513];
    for (Uint32 i = 0; i < 513; ++i) {
        mono[i] = 0.7f * SDL_sinf(2.0f * 3.14159265f * 1000.0f * (float)i / 48000.0f);
    }

    /* Differential SIMD vs Scalar verification across odd sample counts */
    SDL_AudioHRTFParams right_src;
    SDL_zero(right_src);
    right_src.source_pos.x = 3.0f; /* strongly to the listener's right */
    right_src.source_pos.z = -1.0f;
    right_src.listener_forward.z = -1.0f;
    right_src.listener_up.y = 1.0f;
    right_src.attenuation = SDL_AUDIO_ATTENUATION_INVERSE;
    right_src.ref_distance = 1.0f;
    right_src.max_distance = 50.0f;
    right_src.rolloff_factor = 1.0f;
    right_src.gain = 1.0f;

    float out_simd[513 * 2];
    float out_scalar[513 * 2];

    for (size_t c = 0; c < SDL_arraysize(odd_counts); ++c) {
        const Uint32 n = odd_counts[c];
        SDL_AudioDSPNode *n_simd = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        SDL_AudioDSPNode *n_scalar = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        REQUIRE(n_simd && n_scalar);
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_simd, &right_src));
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_scalar, &right_src));

        SDL_AudioDSP_SetForceScalar(false);
        CHECK(SDL_ProcessAudioDSPNode(n_simd, mono, 1, out_simd, n));

        SDL_AudioDSP_SetForceScalar(true);
        CHECK(SDL_ProcessAudioDSPNode(n_scalar, mono, 1, out_scalar, n));
        SDL_AudioDSP_SetForceScalar(false);

        float max_diff = 0.0f;
        for (Uint32 i = 0; i < n * 2u; ++i) {
            const float d = SDL_fabsf(out_simd[i] - out_scalar[i]);
            if (d > max_diff) max_diff = d;
        }
        CHECK(max_diff < 1e-5f);

        if (n >= 256) {
            /* Source on +X right side MUST produce higher RMS in Right ear than Left ear! */
            const float rms_l = ComputeChannelRMS(out_simd, n, 2, 0);
            const float rms_r = ComputeChannelRMS(out_simd, n, 2, 1);
            CHECK(rms_r > rms_l * 1.15f);
        }

        SDL_DestroyAudioDSPNode(n_simd);
        SDL_DestroyAudioDSPNode(n_scalar);
    }

    /* Distance attenuation monotonicity: 2m louder than 15m */
    SDL_AudioDSPNode *near_node = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
    SDL_AudioDSPNode *far_node = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
    REQUIRE(near_node && far_node);
    SDL_AudioHRTFParams p_near = right_src;
    p_near.source_pos.x = 0.0f; p_near.source_pos.z = -2.0f;
    SDL_AudioHRTFParams p_far = right_src;
    p_far.source_pos.x = 0.0f; p_far.source_pos.z = -15.0f;
    CHECK(SDL_SetAudioDSPNodeHRTFParams(near_node, &p_near));
    CHECK(SDL_SetAudioDSPNodeHRTFParams(far_node, &p_far));
    CHECK(SDL_ProcessAudioDSPNode(near_node, mono, 1, out_simd, 512));
    CHECK(SDL_ProcessAudioDSPNode(far_node, mono, 1, out_scalar, 512));
    CHECK(ComputeChannelRMS(out_simd, 512, 2, 0) > ComputeChannelRMS(out_scalar, 512, 2, 0) * 3.0f);
    SDL_DestroyAudioDSPNode(near_node);
    SDL_DestroyAudioDSPNode(far_node);

    /* 7.1 surround VBAP panning sanity */
    SDL_AudioDSPNode *s71 = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 8);
    REQUIRE(s71 != NULL);
    CHECK(SDL_SetAudioDSPNodeHRTFParams(s71, &right_src));
    float out_71[128 * 8];
    CHECK(SDL_ProcessAudioDSPNode(s71, mono, 1, out_71, 128));
    CHECK(ComputeChannelRMS(out_71, 128, 8, 1) > ComputeChannelRMS(out_71, 128, 8, 0)); /* FR > FL */
    SDL_DestroyAudioDSPNode(s71);

    SDL_Quit();
}

static void test_biquad_reverb_limiter_nan_inf_denormal_hardening(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_AudioGraph *g = SDL_CreateAudioGraph(48000, 2);
    SDL_AudioDSPNode *hrtf = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
    SDL_AudioDSPNode *bq = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, 2);
    SDL_AudioDSPNode *rev = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_FDN_REVERB, 48000, 2);
    SDL_AudioDSPNode *lim = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_LIMITER, 48000, 2);
    REQUIRE(g && hrtf && bq && rev && lim);

    SDL_AudioBiquadParams bp = { SDL_AUDIO_BIQUAD_LOWPASS, 800.0f, 0.707f, 0.0f };
    SDL_AudioReverbParams rp = { 0.80f, 0.40f, 0.35f, 0.9f };
    SDL_AudioLimiterParams lp = { 0.85f, 20.0f };
    CHECK(SDL_SetAudioDSPNodeBiquadParams(bq, &bp));
    CHECK(SDL_SetAudioDSPNodeReverbParams(rev, &rp));
    CHECK(SDL_SetAudioDSPNodeLimiterParams(lim, &lp));

    CHECK(SDL_AddAudioGraphNode(g, hrtf));
    CHECK(SDL_AddAudioGraphNode(g, bq));
    CHECK(SDL_AddAudioGraphNode(g, rev));
    CHECK(SDL_AddAudioGraphNode(g, lim));

    /* Hostile input buffer mixing NaN, +Inf, -Inf, subnormals, and massive +500.0 spikes */
    float hostile[512];
    const Uint32 nan_bits = 0x7FC00000u;
    const Uint32 inf_bits = 0x7F800000u;
    float nan_val = 0.0f, inf_val = 0.0f;
    SDL_memcpy(&nan_val, &nan_bits, sizeof(float));
    SDL_memcpy(&inf_val, &inf_bits, sizeof(float));
    for (int i = 0; i < 512; ++i) {
        if (i % 13 == 0) hostile[i] = nan_val;
        else if (i % 13 == 1) hostile[i] = inf_val;
        else if (i % 13 == 2) hostile[i] = -inf_val;
        else if (i % 13 == 3) hostile[i] = 1e-38f;
        else if (i % 13 == 4) hostile[i] = 500.0f;
        else hostile[i] = 0.5f * SDL_sinf((float)i * 0.1f);
    }

    /* Regression: NaN/Inf inside HRTF spatial params MUST NOT trigger UBSan or emit NaN output */
    {
        SDL_AudioHRTFParams bad_hp;
        SDL_zero(bad_hp);
        bad_hp.source_pos.x = 2.0f;
        bad_hp.source_pos.z = -3.0f;
        bad_hp.listener_forward.x = nan_val;
        bad_hp.listener_forward.z = -1.0f;
        bad_hp.listener_up.y = inf_val;
        bad_hp.ref_distance = nan_val;
        bad_hp.max_distance = inf_val;
        bad_hp.rolloff_factor = nan_val;
        bad_hp.doppler_factor = nan_val;
        bad_hp.speed_of_sound = nan_val;
        bad_hp.source_vel.x = inf_val;
        bad_hp.gain = nan_val;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(hrtf, &bad_hp));
        float out_bad[128 * 2];
        CHECK(SDL_ProcessAudioDSPNode(hrtf, hostile, 1, out_bad, 128));
        for (int i = 0; i < 128 * 2; ++i) {
            CHECK(!SDL_isnan(out_bad[i]) && !SDL_isinf(out_bad[i]));
        }
    }

    float out[512 * 2];
    CHECK(SDL_ProcessAudioGraph(g, hostile, 1, out, 512));

    for (int i = 0; i < 512 * 2; ++i) {
        CHECK(!SDL_isnan(out[i]));
        CHECK(!SDL_isinf(out[i]));
        CHECK(SDL_fabsf(out[i]) <= 0.851f); /* Soft limiter strictly enforces ceiling */
    }
    CHECK(SDL_GetAudioGraphRMS(g) > 0.0f);

    SDL_DestroyAudioGraph(g);
    SDL_DestroyAudioDSPNode(lim);
    SDL_DestroyAudioDSPNode(rev);
    SDL_DestroyAudioDSPNode(bq);
    SDL_DestroyAudioDSPNode(hrtf);
    SDL_Quit();
}

typedef struct ParamSweepArgs
{
    SDL_AudioDSPNode *hrtf;
    SDL_AudioDSPNode *biquad;
    SDL_AtomicInt *ready;
    SDL_AtomicInt *stop;
} ParamSweepArgs;

static int SDLCALL param_sweep_thread(void *userdata)
{
    ParamSweepArgs *a = (ParamSweepArgs *)userdata;
    SDL_AddAtomicInt(a->ready, 1);
    int step = 0;
    while (SDL_GetAtomicInt(a->stop) == 0) {
        const float angle = (float)(step % 360) * (3.14159265f / 180.0f);
        SDL_AudioHRTFParams hp;
        SDL_zero(hp);
        hp.source_pos.x = 4.0f * SDL_sinf(angle);
        hp.source_pos.z = -4.0f * SDL_cosf(angle);
        hp.source_vel.x = 12.0f * SDL_cosf(angle);
        hp.listener_forward.z = -1.0f;
        hp.listener_up.y = 1.0f;
        hp.attenuation = SDL_AUDIO_ATTENUATION_INVERSE;
        hp.ref_distance = 1.0f;
        hp.max_distance = 100.0f;
        hp.rolloff_factor = 1.0f;
        hp.doppler_factor = 1.0f;
        hp.speed_of_sound = 343.0f;
        hp.gain = 1.0f;
        (void)SDL_SetAudioDSPNodeHRTFParams(a->hrtf, &hp);

        SDL_AudioBiquadParams bp = { SDL_AUDIO_BIQUAD_LOWPASS, 400.0f + (float)((step * 37) % 8000), 0.707f, 0.0f };
        (void)SDL_SetAudioDSPNodeBiquadParams(a->biquad, &bp);
        step++;
    }
    return 0;
}

static void test_rt_audio_graph_zero_alloc_and_concurrent_param_sweep(void)
{
    install_dsp_alloc_gate();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    SDL_AudioGraph *g = SDL_CreateAudioGraph(48000, 2);
    SDL_AudioDSPNode *hrtf = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
    SDL_AudioDSPNode *bq = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, 2);
    SDL_AudioDSPNode *rev = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_FDN_REVERB, 48000, 2);
    SDL_AudioDSPNode *lim = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_LIMITER, 48000, 2);
    REQUIRE(g && hrtf && bq && rev && lim);
    REQUIRE(SDL_AddAudioGraphNode(g, hrtf));
    REQUIRE(SDL_AddAudioGraphNode(g, bq));
    REQUIRE(SDL_AddAudioGraphNode(g, rev));
    REQUIRE(SDL_AddAudioGraphNode(g, lim));

    SDL_AtomicInt ready, stop;
    SDL_SetAtomicInt(&ready, 0);
    SDL_SetAtomicInt(&stop, 0);
    ParamSweepArgs args = { hrtf, bq, &ready, &stop };
    SDL_Thread *sweeper = SDL_CreateThread(param_sweep_thread, "DSPSweep", &args);
    REQUIRE(sweeper != NULL);
    while (SDL_GetAtomicInt(&ready) == 0) {
        SDL_Delay(1);
    }

    float in_buf[256];
    float out_buf[256 * 2];
    for (int i = 0; i < 256; ++i) {
        in_buf[i] = 0.4f * SDL_sinf((float)i * 0.15f);
    }

    /* Strictly enforce ZERO heap allocations across 300 RT audio blocks + concurrent parameter sweeps! */
    SDL_SetAtomicInt(&g_alloc_hits, 0);
    SDL_SetAtomicInt(&g_gate_armed, 1);

    for (int b = 0; b < 300; ++b) {
        CHECK(SDL_ProcessAudioGraph(g, in_buf, 1, out_buf, 256));
        for (int s = 0; s < 512; ++s) {
            CHECK(!SDL_isnan(out_buf[s]) && !SDL_isinf(out_buf[s]));
        }
    }

    SDL_SetAtomicInt(&g_gate_armed, 0);
    const int allocs = SDL_GetAtomicInt(&g_alloc_hits);

    SDL_SetAtomicInt(&stop, 1);
    SDL_WaitThread(sweeper, NULL);

    CHECK_INT(allocs, 0);

    SDL_DestroyAudioGraph(g);
    SDL_DestroyAudioDSPNode(lim);
    SDL_DestroyAudioDSPNode(rev);
    SDL_DestroyAudioDSPNode(bq);
    SDL_DestroyAudioDSPNode(hrtf);
    SDL_Quit();
}

static void test_audio_to_haptics_switch2_dualsense_and_virtual_gamepad(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMEPAD));

    /* 1. Low-frequency bass explosion (65 Hz, panned strongly left) -> high low_envelope & valid Switch 2 HD packet */
    float bass_pcm[480 * 2];
    for (int i = 0; i < 480; ++i) {
        const float v = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
        bass_pcm[i * 2 + 0] = v;        /* Left strong */
        bass_pcm[i * 2 + 1] = v * 0.1f; /* Right weak */
    }

    SDL_AudioHapticsConfig cfg;
    SDL_zero(cfg);
    cfg.target = SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD;
    cfg.intensity = 1.5f;

    SDL_AudioHapticsFrame bass_frame;
    CHECK(SDL_EncodeAudioToHapticsFrame(bass_pcm, 480, 2, 48000, &cfg, &bass_frame));
    CHECK_INT(bass_frame.switch2_hd_packet[0], 0x02); /* SWITCH2_EFFECT_HD_RUMBLE */
    CHECK(bass_frame.low_envelope > 0.3f);
    CHECK(bass_frame.left_envelope > bass_frame.right_envelope * 3.0f);
    CHECK(bass_frame.rumble_low > 15000);
    /* Left 5-byte Switch 2 actuator payload must be non-zero */
    Uint32 left_or = 0;
    for (int k = 1; k <= 5; ++k) left_or |= bass_frame.switch2_hd_packet[k];
    CHECK(left_or != 0u);

    /* 2. Silence must be gated to zero rumble */
    float silence[480 * 2];
    SDL_zero(silence);
    SDL_AudioHapticsFrame silent_frame;
    CHECK(SDL_EncodeAudioToHapticsFrame(silence, 480, 2, 48000, &cfg, &silent_frame));
    CHECK_INT(silent_frame.rumble_low, 0);
    CHECK_INT(silent_frame.rumble_high, 0);

    /* 3. End-to-end SDL_AudioStream -> Virtual SDL_Gamepad Audio-to-Haptics bridge */
    SDL_VirtualJoystickDesc vdesc;
    SDL_INIT_INTERFACE(&vdesc);
    vdesc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    vdesc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    vdesc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    vdesc.name = "SDL-SZ Virtual DualSense";
    SDL_JoystickID jid = SDL_AttachVirtualJoystick(&vdesc);
    REQUIRE(jid != 0);
    SDL_Gamepad *gp = SDL_OpenGamepad(jid);
    REQUIRE(gp != NULL);

    SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);
    CHECK(SDL_PutAudioStreamData(stream, bass_pcm, (int)sizeof(bass_pcm)));

    SDL_AudioHapticsBinding *binding = SDL_BindAudioStreamToGamepad(stream, gp, &cfg);
    REQUIRE(binding != NULL);

    SDL_AudioHapticsFrame live_frame;
    CHECK(SDL_UpdateAudioHapticsBinding(binding, &live_frame));
    CHECK(live_frame.low_envelope > 0.3f);
    CHECK(live_frame.rumble_low > 15000);

    SDL_UnbindAudioStreamHaptics(binding);
    SDL_DestroyAudioStream(stream);

    /* 4. Regression: SDL_AUDIO_S16 stream must be normalized properly (not reinterpreted as raw float bytes!) */
    SDL_AudioSpec s16_spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *s16_stream = SDL_CreateAudioStream(&s16_spec, &s16_spec);
    REQUIRE(s16_stream != NULL);
    SDL_AudioHapticsBinding *s16_binding = SDL_BindAudioStreamToGamepad(s16_stream, gp, &cfg);
    REQUIRE(s16_binding != NULL);

    /* Quiet S16 signal (~0.003 linear < 0.02 threshold) MUST gate to zero instead of saturating to 1.0 */
    Sint16 quiet_s16[480 * 2];
    for (int i = 0; i < 480 * 2; ++i) {
        quiet_s16[i] = 100;
    }
    CHECK(SDL_PutAudioStreamData(s16_stream, quiet_s16, (int)sizeof(quiet_s16)));
    SDL_AudioHapticsFrame quiet_frame;
    CHECK(SDL_UpdateAudioHapticsBinding(s16_binding, &quiet_frame));
    CHECK_INT(quiet_frame.rumble_low, 0);
    CHECK_INT(quiet_frame.rumble_high, 0);

    /* Strong 65 Hz S16 bass sine must match float32 bass envelope closely */
    Sint16 bass_s16[480 * 2];
    for (int i = 0; i < 480; ++i) {
        const float v = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
        bass_s16[i * 2 + 0] = (Sint16)(v * 32767.0f);
        bass_s16[i * 2 + 1] = (Sint16)(v * 0.1f * 32767.0f);
    }
    CHECK(SDL_PutAudioStreamData(s16_stream, bass_s16, (int)sizeof(bass_s16)));
    SDL_AudioHapticsFrame s16_frame;
    CHECK(SDL_UpdateAudioHapticsBinding(s16_binding, &s16_frame));
    CHECK(SDL_fabsf(s16_frame.low_envelope - bass_frame.low_envelope) < 0.02f);
    CHECK(s16_frame.left_envelope > s16_frame.right_envelope * 3.0f);

    SDL_UnbindAudioStreamHaptics(s16_binding);
    SDL_DestroyAudioStream(s16_stream);
    SDL_CloseGamepad(gp);
    SDL_DetachVirtualJoystick(jid);
    SDL_Quit();
}

static void test_hrtf_doppler_itd_surround_reverb_and_haptics_edge_cases(void)
{
    /* 1. Continuous approaching Doppler over 2048 frames must preserve binaural ITD & not peg to 0 */
    SDL_AudioDSPNode *hrtf = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
    REQUIRE(hrtf != NULL);
    SDL_AudioHRTFParams p;
    SDL_zero(p);
    p.source_pos.x = 5.0f; /* to the right */
    p.source_pos.z = -1.0f;
    p.source_vel.x = -34.0f; /* approaching (~10% c) */
    p.listener_forward.z = -1.0f;
    p.listener_up.y = 1.0f;
    p.doppler_factor = 1.0f;
    p.speed_of_sound = 343.0f;
    p.attenuation = SDL_AUDIO_ATTENUATION_NONE;
    p.gain = 1.0f;
    CHECK(SDL_SetAudioDSPNodeHRTFParams(hrtf, &p));

    float in_mono[2048];
    float out_stereo[2048 * 2];
    for (int i = 0; i < 2048; ++i) {
        in_mono[i] = 0.5f * SDL_sinf(2.0f * 3.14159265f * 1000.0f * (float)i / 48000.0f);
    }
    CHECK(SDL_ProcessAudioDSPNode(hrtf, in_mono, 1, out_stereo, 2048));

    /* Check frames 1024..2047: left vs right must remain distinct (ITD not wiped to 0) and finite */
    double diff_sq = 0.0;
    for (int i = 1024; i < 2048; ++i) {
        const float l = out_stereo[i * 2 + 0];
        const float r = out_stereo[i * 2 + 1];
        CHECK(!SDL_isnan(l) && !SDL_isinf(l));
        CHECK(!SDL_isnan(r) && !SDL_isinf(r));
        const double d = (double)l - (double)r;
        diff_sq += d * d;
    }
    CHECK(diff_sq > 1.0);

    /* 2. Linear attenuation with ref_distance = 2e9f (ULP > 99) and huge coordinates must not divide by zero */
    p.attenuation = SDL_AUDIO_ATTENUATION_LINEAR;
    p.ref_distance = 2e9f;
    p.max_distance = 0.0f;
    p.source_pos.x = 1e20f;
    p.source_pos.y = 1e20f;
    p.source_pos.z = 1e20f;
    CHECK(SDL_SetAudioDSPNodeHRTFParams(hrtf, &p));
    CHECK(SDL_ProcessAudioDSPNode(hrtf, in_mono, 1, out_stereo, 64));
    for (int i = 0; i < 64 * 2; ++i) {
        CHECK(!SDL_isnan(out_stereo[i]) && !SDL_isinf(out_stereo[i]));
    }
    SDL_DestroyAudioDSPNode(hrtf);

    /* 3. 5.1 FDN reverb must excite wet tail from Center channel (channel 2), not only FL/FR */
    SDL_AudioDSPNode *rev = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_FDN_REVERB, 48000, 6);
    REQUIRE(rev != NULL);
    SDL_AudioReverbParams rp;
    SDL_zero(rp);
    rp.room_size = 0.8f;
    rp.damping = 0.2f;
    rp.wet_mix = 1.0f;
    rp.dry_mix = 0.0f;
    CHECK(SDL_SetAudioDSPNodeReverbParams(rev, &rp));

    float in_51[2048 * 6];
    float out_51[2048 * 6];
    SDL_zero(in_51);
    /* Impulse solely on Center channel (c == 2) */
    for (int i = 0; i < 64; ++i) {
        in_51[i * 6 + 2] = 0.8f;
    }
    CHECK(SDL_ProcessAudioDSPNode(rev, in_51, 6, out_51, 2048));
    double wet_energy = 0.0;
    for (int i = 100; i < 2048 * 6; ++i) {
        wet_energy += (double)out_51[i] * (double)out_51[i];
    }
    CHECK(wet_energy > 0.01);
    SDL_DestroyAudioDSPNode(rev);

    /* 4. Haptics crossover with low_band_hz=500, high_band_hz=0 and FLT_MAX input must saturate cleanly */
    float hot_pcm[256 * 2];
    for (int i = 0; i < 256 * 2; ++i) {
        hot_pcm[i] = 3.4e38f;
    }
    SDL_AudioHapticsConfig hcfg;
    SDL_zero(hcfg);
    hcfg.low_band_hz = 500.0f;
    hcfg.high_band_hz = 0.0f;
    hcfg.intensity = 1.0f;
    SDL_AudioHapticsFrame hf;
    CHECK(SDL_EncodeAudioToHapticsFrame(hot_pcm, 256, 2, 48000, &hcfg, &hf));
    CHECK(!SDL_isnan(hf.low_envelope) && hf.low_envelope > 0.5f);
    CHECK(!SDL_isnan(hf.high_envelope));
}

static void test_hrtf_rear_itd_basis_inplace_simd_parity_and_surround_haptics(void)
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMEPAD));

    /* 1. Rear-hemisphere Woodworth ITD symmetry & +-180 deg seam continuity */
    float tone[513];
    for (Uint32 i = 0; i < 513; ++i) {
        tone[i] = 0.65f * SDL_sinf(2.0f * 3.14159265f * 1000.0f * (float)i / 48000.0f);
    }

    SDL_AudioHRTFParams p;
    SDL_zero(p);
    p.listener_forward.z = -1.0f;
    p.listener_up.y = 1.0f;
    p.attenuation = SDL_AUDIO_ATTENUATION_NONE;
    p.ref_distance = 1.0f;
    p.max_distance = 50.0f;
    p.rolloff_factor = 1.0f;
    p.gain = 1.0f;

    /* Dead behind (0, 0, +3): L and R must be symmetric */
    {
        SDL_AudioDSPNode *n = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        REQUIRE(n != NULL);
        p.source_pos.x = 0.0f;
        p.source_pos.y = 0.0f;
        p.source_pos.z = 3.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &p));
        float out[512 * 2];
        CHECK(SDL_ProcessAudioDSPNode(n, tone, 1, out, 512));
        const float rms_l = ComputeChannelRMS(out, 512, 2, 0);
        const float rms_r = ComputeChannelRMS(out, 512, 2, 1);
        CHECK(rms_l > 0.1f);
        CHECK(SDL_fabsf(rms_l - rms_r) < 1e-4f);

        /* Crossing the +-180 deg rear seam (+0.02 -> -0.02) must stay continuous (no ITD click) */
        p.source_pos.x = 0.02f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &p));
        float seg_a[256 * 2];
        CHECK(SDL_ProcessAudioDSPNode(n, tone, 1, seg_a, 256));

        p.source_pos.x = -0.02f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &p));
        float seg_b[256 * 2];
        CHECK(SDL_ProcessAudioDSPNode(n, tone + 256, 1, seg_b, 256));

        const float jump_l = SDL_fabsf(seg_b[0] - seg_a[255 * 2 + 0]);
        const float jump_r = SDL_fabsf(seg_b[1] - seg_a[255 * 2 + 1]);
        CHECK(jump_l < 0.25f);
        CHECK(jump_r < 0.25f);
        SDL_DestroyAudioDSPNode(n);
    }

    /* Dead-right (90 deg) must produce stronger lateral L-R ITD separation than near-rear-right */
    {
        SDL_AudioDSPNode *n_side = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        SDL_AudioDSPNode *n_rear = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        REQUIRE(n_side && n_rear);

        p.source_pos.x = 3.0f;
        p.source_pos.z = 0.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_side, &p));
        p.source_pos.x = 0.5f;
        p.source_pos.z = 3.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_rear, &p));

        float out_side[512 * 2];
        float out_rear[512 * 2];
        CHECK(SDL_ProcessAudioDSPNode(n_side, tone, 1, out_side, 512));
        CHECK(SDL_ProcessAudioDSPNode(n_rear, tone, 1, out_rear, 512));

        double diff_side = 0.0, diff_rear = 0.0;
        for (int i = 128; i < 512; ++i) {
            const double ds = (double)out_side[i * 2] - (double)out_side[i * 2 + 1];
            const double dr = (double)out_rear[i * 2] - (double)out_rear[i * 2 + 1];
            diff_side += ds * ds;
            diff_rear += dr * dr;
        }
        CHECK(diff_side > diff_rear * 2.0);
        SDL_DestroyAudioDSPNode(n_side);
        SDL_DestroyAudioDSPNode(n_rear);
    }

    /* 2. Listener orthonormal basis & collinear forward/up fallback */
    {
        SDL_AudioDSPNode *n = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        REQUIRE(n != NULL);
        SDL_AudioHRTFParams bp = p;
        bp.source_pos.x = 3.0f;
        bp.source_pos.y = 0.0f;
        bp.source_pos.z = -1.0f;
        /* Non-orthogonal pitched forward + vertical up */
        bp.listener_forward.x = 0.0f;
        bp.listener_forward.y = 0.70710678f;
        bp.listener_forward.z = -0.70710678f;
        bp.listener_up.x = 0.0f;
        bp.listener_up.y = 1.0f;
        bp.listener_up.z = 0.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &bp));
        float out[256 * 2];
        CHECK(SDL_ProcessAudioDSPNode(n, tone, 1, out, 256));
        for (int i = 0; i < 256 * 2; ++i) {
            CHECK(!SDL_isnan(out[i]) && !SDL_isinf(out[i]));
        }
        CHECK(ComputeChannelRMS(out, 256, 2, 1) > ComputeChannelRMS(out, 256, 2, 0) * 1.1f);

        /* Collinear forward and up: (0, 1, 0) and (1, 0, 0) must not degenerate to zero/NaN */
        bp.listener_forward.x = 0.0f;
        bp.listener_forward.y = 1.0f;
        bp.listener_forward.z = 0.0f;
        bp.listener_up.x = 0.0f;
        bp.listener_up.y = 1.0f;
        bp.listener_up.z = 0.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &bp));
        CHECK(SDL_ProcessAudioDSPNode(n, tone, 1, out, 256));
        for (int i = 0; i < 256 * 2; ++i) {
            CHECK(!SDL_isnan(out[i]) && !SDL_isinf(out[i]));
        }
        CHECK(ComputeChannelRMS(out, 256, 2, 0) + ComputeChannelRMS(out, 256, 2, 1) > 0.1f);

        bp.listener_forward.x = 1.0f;
        bp.listener_forward.y = 0.0f;
        bp.listener_forward.z = 0.0f;
        bp.listener_up.x = 1.0f;
        bp.listener_up.y = 0.0f;
        bp.listener_up.z = 0.0f;
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n, &bp));
        CHECK(SDL_ProcessAudioDSPNode(n, tone, 1, out, 256));
        for (int i = 0; i < 256 * 2; ++i) {
            CHECK(!SDL_isnan(out[i]) && !SDL_isinf(out[i]));
        }
        CHECK(ComputeChannelRMS(out, 256, 2, 0) + ComputeChannelRMS(out, 256, 2, 1) > 0.1f);
        SDL_DestroyAudioDSPNode(n);
    }

    /* 3. In-place channel-expanding safety (input == output, 512 frames > 256 scratch chunk) */
    {
        p.source_pos.x = 2.5f;
        p.source_pos.y = 0.3f;
        p.source_pos.z = -1.5f;

        /* Single HRTF node in-place */
        SDL_AudioDSPNode *n_in = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        SDL_AudioDSPNode *n_ref = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
        REQUIRE(n_in && n_ref);
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_in, &p));
        CHECK(SDL_SetAudioDSPNodeHRTFParams(n_ref, &p));

        float inplace_buf[512 * 2];
        float ref_out[512 * 2];
        SDL_memcpy(inplace_buf, tone, 512 * sizeof(float));
        CHECK(SDL_ProcessAudioDSPNode(n_in, inplace_buf, 1, inplace_buf, 512));
        CHECK(SDL_ProcessAudioDSPNode(n_ref, tone, 1, ref_out, 512));
        float max_diff = 0.0f;
        for (int i = 0; i < 512 * 2; ++i) {
            const float d = SDL_fabsf(inplace_buf[i] - ref_out[i]);
            if (d > max_diff) max_diff = d;
        }
        CHECK(max_diff < 1e-6f);
        SDL_DestroyAudioDSPNode(n_in);
        SDL_DestroyAudioDSPNode(n_ref);

        /* Graph with 0 nodes, 1 HRTF node, and 2 nodes (HRTF + Biquad) in-place */
        for (int mode = 0; mode < 3; ++mode) {
            SDL_AudioGraph *g_in = SDL_CreateAudioGraph(48000, 2);
            SDL_AudioGraph *g_ref = SDL_CreateAudioGraph(48000, 2);
            SDL_AudioDSPNode *h_in = NULL, *h_ref = NULL, *b_in = NULL, *b_ref = NULL;
            REQUIRE(g_in && g_ref);
            if (mode >= 1) {
                h_in = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
                h_ref = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_HRTF_3D, 48000, 2);
                REQUIRE(h_in && h_ref);
                CHECK(SDL_SetAudioDSPNodeHRTFParams(h_in, &p));
                CHECK(SDL_SetAudioDSPNodeHRTFParams(h_ref, &p));
                CHECK(SDL_AddAudioGraphNode(g_in, h_in));
                CHECK(SDL_AddAudioGraphNode(g_ref, h_ref));
            }
            if (mode >= 2) {
                SDL_AudioBiquadParams bqp = { SDL_AUDIO_BIQUAD_LOWPASS, 1500.0f, 0.707f, 0.0f };
                b_in = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, 2);
                b_ref = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, 2);
                REQUIRE(b_in && b_ref);
                CHECK(SDL_SetAudioDSPNodeBiquadParams(b_in, &bqp));
                CHECK(SDL_SetAudioDSPNodeBiquadParams(b_ref, &bqp));
                CHECK(SDL_AddAudioGraphNode(g_in, b_in));
                CHECK(SDL_AddAudioGraphNode(g_ref, b_ref));
            }

            SDL_memcpy(inplace_buf, tone, 512 * sizeof(float));
            CHECK(SDL_ProcessAudioGraph(g_in, inplace_buf, 1, inplace_buf, 512));
            CHECK(SDL_ProcessAudioGraph(g_ref, tone, 1, ref_out, 512));
            max_diff = 0.0f;
            for (int i = 0; i < 512 * 2; ++i) {
                const float d = SDL_fabsf(inplace_buf[i] - ref_out[i]);
                if (d > max_diff) max_diff = d;
            }
            CHECK(max_diff < 1e-6f);

            SDL_DestroyAudioGraph(g_in);
            SDL_DestroyAudioGraph(g_ref);
            SDL_DestroyAudioDSPNode(b_in);
            SDL_DestroyAudioDSPNode(b_ref);
            SDL_DestroyAudioDSPNode(h_in);
            SDL_DestroyAudioDSPNode(h_ref);
        }
    }

    /* 4. SIMD vs Scalar differential parity across Biquad (1/2/6/8ch), FDN Reverb (1/2/6/8ch), and Graph RMS */
    {
        static const int ch_list[] = { 1, 2, 6, 8 };
        static const Uint32 frame_list[] = { 1, 17, 129, 257 };
        const Uint32 nan_bits = 0x7FC00000u;
        const Uint32 inf_bits = 0x7F800000u;
        float nan_val = 0.0f, inf_val = 0.0f;
        SDL_memcpy(&nan_val, &nan_bits, sizeof(float));
        SDL_memcpy(&inf_val, &inf_bits, sizeof(float));

        float src_8ch[512 * 8];
        float out_simd[512 * 8];
        float out_scalar[512 * 8];
        for (int i = 0; i < 512 * 8; ++i) {
            if (i % 53 == 0) src_8ch[i] = nan_val;
            else if (i % 53 == 1) src_8ch[i] = inf_val;
            else if (i % 53 == 2) src_8ch[i] = -inf_val;
            else if (i % 53 == 3) src_8ch[i] = 1e-38f;
            else src_8ch[i] = 0.5f * SDL_sinf((float)i * 0.07f + (float)(i & 7));
        }

        SDL_AudioBiquadParams bqp = { SDL_AUDIO_BIQUAD_PEAKING, 1200.0f, 1.2f, 4.5f };
        for (size_t ci = 0; ci < SDL_arraysize(ch_list); ++ci) {
            const int ch = ch_list[ci];
            for (size_t fi = 0; fi < SDL_arraysize(frame_list); ++fi) {
                const Uint32 nf = frame_list[fi];
                SDL_AudioDSPNode *bs = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, ch);
                SDL_AudioDSPNode *bc = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_BIQUAD, 48000, ch);
                REQUIRE(bs && bc);
                CHECK(SDL_SetAudioDSPNodeBiquadParams(bs, &bqp));
                CHECK(SDL_SetAudioDSPNodeBiquadParams(bc, &bqp));

                SDL_AudioDSP_SetForceScalar(false);
                CHECK(SDL_ProcessAudioDSPNode(bs, src_8ch, ch, out_simd, nf));
                SDL_AudioDSP_SetForceScalar(true);
                CHECK(SDL_ProcessAudioDSPNode(bc, src_8ch, ch, out_scalar, nf));
                SDL_AudioDSP_SetForceScalar(false);

                float max_diff = 0.0f;
                for (Uint32 i = 0; i < nf * (Uint32)ch; ++i) {
                    CHECK(!SDL_isnan(out_simd[i]) && !SDL_isinf(out_simd[i]));
                    const float d = SDL_fabsf(out_simd[i] - out_scalar[i]);
                    if (d > max_diff) max_diff = d;
                }
                CHECK(max_diff < 1e-5f);
                SDL_DestroyAudioDSPNode(bs);
                SDL_DestroyAudioDSPNode(bc);
            }

            SDL_AudioReverbParams rp = { 0.78f, 0.35f, 0.45f, 0.85f };
            SDL_AudioDSPNode *rs = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_FDN_REVERB, 48000, ch);
            SDL_AudioDSPNode *rc = SDL_CreateAudioDSPNode(SDL_AUDIO_DSP_FDN_REVERB, 48000, ch);
            REQUIRE(rs && rc);
            CHECK(SDL_SetAudioDSPNodeReverbParams(rs, &rp));
            CHECK(SDL_SetAudioDSPNodeReverbParams(rc, &rp));

            SDL_AudioDSP_SetForceScalar(false);
            CHECK(SDL_ProcessAudioDSPNode(rs, src_8ch, ch, out_simd, 512));
            SDL_AudioDSP_SetForceScalar(true);
            CHECK(SDL_ProcessAudioDSPNode(rc, src_8ch, ch, out_scalar, 512));
            SDL_AudioDSP_SetForceScalar(false);

            float max_diff = 0.0f;
            for (Uint32 i = 0; i < 512u * (Uint32)ch; ++i) {
                CHECK(!SDL_isnan(out_simd[i]) && !SDL_isinf(out_simd[i]));
                const float d = SDL_fabsf(out_simd[i] - out_scalar[i]);
                if (d > max_diff) max_diff = d;
            }
            CHECK(max_diff < 1e-5f);
            SDL_DestroyAudioDSPNode(rs);
            SDL_DestroyAudioDSPNode(rc);
        }

        /* Graph RMS SIMD vs Scalar parity on odd 513-frame stereo buffer */
        SDL_AudioGraph *gs = SDL_CreateAudioGraph(48000, 2);
        SDL_AudioGraph *gc = SDL_CreateAudioGraph(48000, 2);
        REQUIRE(gs && gc);
        SDL_AudioDSP_SetForceScalar(false);
        CHECK(SDL_ProcessAudioGraph(gs, src_8ch, 2, out_simd, 513));
        const float rms_simd = SDL_GetAudioGraphRMS(gs);
        SDL_AudioDSP_SetForceScalar(true);
        CHECK(SDL_ProcessAudioGraph(gc, src_8ch, 2, out_scalar, 513));
        const float rms_scalar = SDL_GetAudioGraphRMS(gc);
        SDL_AudioDSP_SetForceScalar(false);
        CHECK(!SDL_isnan(rms_simd) && !SDL_isinf(rms_simd) && rms_simd > 0.0f);
        CHECK(SDL_fabsf(rms_simd - rms_scalar) < 1e-5f);
        SDL_DestroyAudioGraph(gs);
        SDL_DestroyAudioGraph(gc);
    }

    /* 5. Surround 5.1/7.1 Audio-to-Haptics LFE & surround folding */
    {
        SDL_AudioHapticsConfig cfg;
        SDL_zero(cfg);
        cfg.target = SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD;
        cfg.intensity = 1.5f;

        /* 5.1 with bass impulse solely on LFE (ch 3) */
        float pcm_51[480 * 6];
        SDL_zero(pcm_51);
        for (int i = 0; i < 480; ++i) {
            pcm_51[i * 6 + 3] = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
        }
        SDL_AudioHapticsFrame f51;
        CHECK(SDL_EncodeAudioToHapticsFrame(pcm_51, 480, 6, 48000, &cfg, &f51));
        CHECK(f51.low_envelope > 0.25f);
        CHECK(f51.rumble_low > 10000);

        /* 7.1 with bass solely on Side-Right (ch 7) -> right_envelope > left_envelope */
        float pcm_71[480 * 8];
        SDL_zero(pcm_71);
        for (int i = 0; i < 480; ++i) {
            pcm_71[i * 8 + 7] = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
        }
        SDL_AudioHapticsFrame f71;
        CHECK(SDL_EncodeAudioToHapticsFrame(pcm_71, 480, 8, 48000, &cfg, &f71));
        CHECK(f71.low_envelope > 0.10f);
        CHECK(f71.right_envelope > 0.20f);
        CHECK(f71.right_envelope > f71.left_envelope * 3.0f);
    }

    /* 6. Big-endian S16BE / F32BE haptics binding & update_interval_ms overflow clamp */
    {
        SDL_VirtualJoystickDesc vdesc;
        SDL_INIT_INTERFACE(&vdesc);
        vdesc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        vdesc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        vdesc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        vdesc.name = "SDL-SZ BE Haptics Pad";
        SDL_JoystickID jid = SDL_AttachVirtualJoystick(&vdesc);
        REQUIRE(jid != 0);
        SDL_Gamepad *gp = SDL_OpenGamepad(jid);
        REQUIRE(gp != NULL);

        SDL_AudioHapticsConfig cfg;
        SDL_zero(cfg);
        cfg.target = SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD;
        cfg.intensity = 1.5f;
        cfg.update_interval_ms = 0xFFFFFFFFu; /* huge value must clamp cleanly */

        /* S16BE */
        SDL_AudioSpec s16be_spec = { SDL_AUDIO_S16BE, 2, 48000 };
        SDL_AudioStream *s16be_stream = SDL_CreateAudioStream(&s16be_spec, &s16be_spec);
        REQUIRE(s16be_stream != NULL);
        SDL_AudioHapticsBinding *b16 = SDL_BindAudioStreamToGamepad(s16be_stream, gp, &cfg);
        REQUIRE(b16 != NULL);

        Sint16 bass_s16be[480 * 2];
        for (int i = 0; i < 480; ++i) {
            const float v = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
            const Sint16 sl = (Sint16)(v * 32767.0f);
            const Sint16 sr = (Sint16)(v * 0.1f * 32767.0f);
            bass_s16be[i * 2 + 0] = (Sint16)SDL_Swap16BE((Uint16)sl);
            bass_s16be[i * 2 + 1] = (Sint16)SDL_Swap16BE((Uint16)sr);
        }
        CHECK(SDL_PutAudioStreamData(s16be_stream, bass_s16be, (int)sizeof(bass_s16be)));
        SDL_AudioHapticsFrame f16be;
        CHECK(SDL_UpdateAudioHapticsBinding(b16, &f16be));
        CHECK(f16be.low_envelope > 0.3f);
        CHECK(f16be.left_envelope > f16be.right_envelope * 3.0f);
        SDL_UnbindAudioStreamHaptics(b16);
        SDL_DestroyAudioStream(s16be_stream);

        /* F32BE */
        SDL_AudioSpec f32be_spec = { SDL_AUDIO_F32BE, 2, 48000 };
        SDL_AudioStream *f32be_stream = SDL_CreateAudioStream(&f32be_spec, &f32be_spec);
        REQUIRE(f32be_stream != NULL);
        SDL_AudioHapticsBinding *b32 = SDL_BindAudioStreamToGamepad(f32be_stream, gp, &cfg);
        REQUIRE(b32 != NULL);

        float bass_f32be[480 * 2];
        for (int i = 0; i < 480; ++i) {
            const float v = 0.9f * SDL_sinf(2.0f * 3.14159265f * 65.0f * (float)i / 48000.0f);
            bass_f32be[i * 2 + 0] = SDL_SwapFloatBE(v);
            bass_f32be[i * 2 + 1] = SDL_SwapFloatBE(v * 0.1f);
        }
        CHECK(SDL_PutAudioStreamData(f32be_stream, bass_f32be, (int)sizeof(bass_f32be)));
        SDL_AudioHapticsFrame f32be;
        CHECK(SDL_UpdateAudioHapticsBinding(b32, &f32be));
        CHECK(f32be.low_envelope > 0.3f);
        CHECK(f32be.left_envelope > f32be.right_envelope * 3.0f);
        SDL_UnbindAudioStreamHaptics(b32);
        SDL_DestroyAudioStream(f32be_stream);

        SDL_CloseGamepad(gp);
        SDL_DetachVirtualJoystick(jid);
    }

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "hrtf_3d_spatial_itd_attenuation_and_simd_vs_scalar", test_hrtf_3d_spatial_itd_attenuation_and_simd_vs_scalar },
    { "biquad_reverb_limiter_nan_inf_denormal_hardening", test_biquad_reverb_limiter_nan_inf_denormal_hardening },
    { "rt_audio_graph_zero_alloc_and_concurrent_param_sweep", test_rt_audio_graph_zero_alloc_and_concurrent_param_sweep },
    { "audio_to_haptics_switch2_dualsense_and_virtual_gamepad", test_audio_to_haptics_switch2_dualsense_and_virtual_gamepad },
    { "hrtf_doppler_itd_surround_reverb_and_haptics_edge_cases", test_hrtf_doppler_itd_surround_reverb_and_haptics_edge_cases },
    { "hrtf_rear_itd_basis_inplace_simd_parity_and_surround_haptics", test_hrtf_rear_itd_basis_inplace_simd_parity_and_surround_haptics },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
