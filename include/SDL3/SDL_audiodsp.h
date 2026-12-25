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

/**
 * # CategoryAudioDSP
 *
 * Zero-dependency, lock-free, allocation-free real-time SIMD audio DSP graph
 * (3D binaural KEMAR/SOFA-derived HRTF spatializer, biquad EQ/filters,
 * 4-channel Hadamard FDN reverb, soft limiter) and Audio-to-Haptics tactile
 * bridge (DualSense voice-coil, Switch / Switch 2 HD Rumble, Core Haptics,
 * and universal dual-motor rumble fallback) built directly into SDL-SZ.
 */

#ifndef SDL_audiodsp_h_
#define SDL_audiodsp_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_haptic.h>

#include <SDL3/SDL_begin_code.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct SDL_AudioDSPNode SDL_AudioDSPNode;
typedef struct SDL_AudioGraph SDL_AudioGraph;
typedef struct SDL_AudioHapticsBinding SDL_AudioHapticsBinding;

/**
 * DSP node types supported in an `SDL_AudioGraph` or standalone RT callback.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_AudioDSPNodeType
{
    SDL_AUDIO_DSP_HRTF_3D = 0,    /**< 3D binaural HRTF + ITD + distance attenuation + Doppler + 5.1/7.1 panning. */
    SDL_AUDIO_DSP_BIQUAD = 1,     /**< Vectorized Transposed Direct Form II biquad filter (LP/HP/BP/EQ). */
    SDL_AUDIO_DSP_FDN_REVERB = 2, /**< Lightweight 4-channel Hadamard Feedback Delay Network reverb. */
    SDL_AUDIO_DSP_LIMITER = 3     /**< Soft-knee peak limiter preventing digital clipping. */
} SDL_AudioDSPNodeType;

/**
 * Distance attenuation models for 3D spatial audio.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_AudioAttenuationModel
{
    SDL_AUDIO_ATTENUATION_NONE = 0,
    SDL_AUDIO_ATTENUATION_INVERSE = 1,
    SDL_AUDIO_ATTENUATION_LINEAR = 2,
    SDL_AUDIO_ATTENUATION_EXPONENTIAL = 3
} SDL_AudioAttenuationModel;

/**
 * Biquad filter response types.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_AudioBiquadType
{
    SDL_AUDIO_BIQUAD_LOWPASS = 0,
    SDL_AUDIO_BIQUAD_HIGHPASS = 1,
    SDL_AUDIO_BIQUAD_BANDPASS = 2,
    SDL_AUDIO_BIQUAD_NOTCH = 3,
    SDL_AUDIO_BIQUAD_PEAKING = 4,
    SDL_AUDIO_BIQUAD_LOWSHELF = 5,
    SDL_AUDIO_BIQUAD_HIGHSHELF = 6
} SDL_AudioBiquadType;

/**
 * 3D vector helper for spatial audio positions and velocities.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioVec3
{
    float x;
    float y;
    float z;
} SDL_AudioVec3;

/**
 * Spatial parameters for `SDL_AUDIO_DSP_HRTF_3D` nodes.
 *
 * Right-handed coordinate system: +X right, +Y up, -Z forward.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioHRTFParams
{
    SDL_AudioVec3 source_pos;              /**< 3D world position of sound source. */
    SDL_AudioVec3 source_vel;              /**< 3D velocity of sound source (m/s) for Doppler. */
    SDL_AudioVec3 listener_pos;            /**< 3D world position of listener. */
    SDL_AudioVec3 listener_vel;            /**< 3D velocity of listener (m/s) for Doppler. */
    SDL_AudioVec3 listener_forward;        /**< Normalized forward vector (default 0, 0, -1). */
    SDL_AudioVec3 listener_up;             /**< Normalized up vector (default 0, 1, 0). */
    SDL_AudioAttenuationModel attenuation; /**< Distance rolloff curve. */
    float ref_distance;                    /**< Distance at which gain is 1.0 (default 1.0). */
    float max_distance;                    /**< Maximum attenuation clamp distance (default 100.0). */
    float rolloff_factor;                  /**< Attenuation steepness (default 1.0). */
    float doppler_factor;                  /**< Doppler intensity multiplier (0 = off, 1.0 = physical). */
    float speed_of_sound;                  /**< Speed of sound in m/s (default 343.0). */
    float gain;                            /**< Master source gain multiplier (default 1.0). */
} SDL_AudioHRTFParams;

/**
 * Filter parameters for `SDL_AUDIO_DSP_BIQUAD` nodes.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioBiquadParams
{
    SDL_AudioBiquadType type; /**< Filter topology (LP/HP/BP/Notch/EQ/Shelf). */
    float frequency_hz;       /**< Cutoff or center frequency in Hz. */
    float q;                  /**< Quality factor (default 0.7071). */
    float gain_db;            /**< Boost/cut gain in dB for peaking/shelf filters. */
} SDL_AudioBiquadParams;

/**
 * Parameters for `SDL_AUDIO_DSP_FDN_REVERB` nodes.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioReverbParams
{
    float room_size; /**< Feedback decay scaling in [0.0, 0.98] (default 0.72). */
    float damping;   /**< High-frequency absorption in [0.0, 0.95] (default 0.35). */
    float wet_mix;   /**< Wet reverb output level in [0.0, 1.0] (default 0.25). */
    float dry_mix;   /**< Dry direct signal level in [0.0, 1.0] (default 1.0). */
} SDL_AudioReverbParams;

/**
 * Parameters for `SDL_AUDIO_DSP_LIMITER` nodes.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioLimiterParams
{
    float ceiling_linear; /**< Maximum peak amplitude ceiling in (0.01, 1.0] (default 0.95). */
    float release_ms;     /**< Gain recovery release time in ms (default 50.0). */
} SDL_AudioLimiterParams;

/**
 * Target tactile hardware backend for the Audio-to-Haptics bridge.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_AudioHapticsTarget
{
    SDL_AUDIO_HAPTICS_TARGET_AUTO = 0,        /**< Auto-detect from bound SDL_Gamepad / SDL_Haptic. */
    SDL_AUDIO_HAPTICS_TARGET_DUALSENSE = 1,   /**< PlayStation DualSense voice-coil HD haptics. */
    SDL_AUDIO_HAPTICS_TARGET_SWITCH2_HD = 2,  /**< Nintendo Switch / Switch 2 11-byte raw HD Rumble packet. */
    SDL_AUDIO_HAPTICS_TARGET_COREHAPTICS = 3, /**< Apple Core Haptics continuous transient envelope. */
    SDL_AUDIO_HAPTICS_TARGET_RUMBLE = 4       /**< Standard dual-motor low/high rumble envelope fallback. */
} SDL_AudioHapticsTarget;

/**
 * Tactile shaping configuration for Audio-to-Haptics bindings.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioHapticsConfig
{
    SDL_AudioHapticsTarget target; /**< Desired tactile target (0 = AUTO). */
    float low_band_hz;             /**< Low tactile crossover frequency in Hz (default 110.0). */
    float high_band_hz;            /**< High tactile band upper frequency in Hz (default 300.0). */
    float intensity;               /**< Output gain scaling in [0.0, 4.0] (default 1.0). */
    float threshold;               /**< Noise gate floor in [0.0, 1.0] (default 0.02). */
    Uint32 update_interval_ms;     /**< Minimum haptic dispatch interval in ms (default 12). */
} SDL_AudioHapticsConfig;

/**
 * Encoded tactile haptic frame synthesized from an audio PCM window.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AudioHapticsFrame
{
    SDL_AudioHapticsTarget target; /**< Target encoding produced. */
    float low_envelope;            /**< Low-frequency tactile envelope [0.0, 1.0]. */
    float high_envelope;           /**< High-frequency tactile envelope [0.0, 1.0]. */
    float left_envelope;           /**< Left-channel tactile amplitude [0.0, 1.0]. */
    float right_envelope;          /**< Right-channel tactile amplitude [0.0, 1.0]. */
    float dominant_freq_hz;        /**< Estimated tactile centroid frequency in Hz. */
    Uint16 rumble_low;             /**< Mapped 16-bit low-frequency motor strength. */
    Uint16 rumble_high;            /**< Mapped 16-bit high-frequency motor strength. */
    Uint8 switch2_hd_packet[11];   /**< Ready-to-send Switch 2 raw HD Rumble packet (`0x02` + 5B L + 5B R). */
} SDL_AudioHapticsFrame;

/* ========================================================================= */
/* Lock-Free Real-Time Audio DSP Node & Graph API                            */
/* ========================================================================= */

/**
 * Create a pre-allocated real-time-safe audio DSP node.
 *
 * All delay lines and state buffers are allocated upfront so
 * `SDL_ProcessAudioDSPNode()` executes with zero locks and zero heap allocations.
 *
 * \param type DSP node kind (HRTF 3D, Biquad, FDN Reverb, or Soft Limiter).
 * \param sample_rate processing sample rate in Hz (e.g. 48000).
 * \param channels output channel count (1, 2, 6, or 8; HRTF 3D requires >= 2).
 * \returns newly created `SDL_AudioDSPNode`, or NULL on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_AudioDSPNode *SDLCALL SDL_CreateAudioDSPNode(
    SDL_AudioDSPNodeType type,
    int sample_rate,
    int channels);

/**
 * Destroy an `SDL_AudioDSPNode` and release its pre-allocated buffers.
 *
 * \param node the DSP node to destroy (NULL is a safe no-op).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DestroyAudioDSPNode(SDL_AudioDSPNode *node);

/**
 * Lock-free update of 3D HRTF spatializer parameters (safe from game thread
 * while audio thread processes concurrently).
 *
 * \param node an `SDL_AUDIO_DSP_HRTF_3D` node.
 * \param params new spatial parameters.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetAudioDSPNodeHRTFParams(
    SDL_AudioDSPNode *node,
    const SDL_AudioHRTFParams *params);

/**
 * Lock-free update of biquad filter parameters.
 *
 * \param node an `SDL_AUDIO_DSP_BIQUAD` node.
 * \param params new filter parameters.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetAudioDSPNodeBiquadParams(
    SDL_AudioDSPNode *node,
    const SDL_AudioBiquadParams *params);

/**
 * Lock-free update of FDN reverb parameters.
 *
 * \param node an `SDL_AUDIO_DSP_FDN_REVERB` node.
 * \param params new reverb parameters.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetAudioDSPNodeReverbParams(
    SDL_AudioDSPNode *node,
    const SDL_AudioReverbParams *params);

/**
 * Lock-free update of soft limiter parameters.
 *
 * \param node an `SDL_AUDIO_DSP_LIMITER` node.
 * \param params new limiter parameters.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetAudioDSPNodeLimiterParams(
    SDL_AudioDSPNode *node,
    const SDL_AudioLimiterParams *params);

/**
 * Process float32 interleaved PCM frames through a single DSP node.
 *
 * **Strictly real-time safe:** performs zero locks, zero syscalls, and zero
 * heap allocations. Sanitizes NaN, Inf, and subnormal inputs cleanly.
 *
 * For `SDL_AUDIO_DSP_HRTF_3D`, `input` may be mono (`in_channels == 1`) or
 * interleaved stereo (`in_channels == 2`, downmixed to mono before binaural
 * FIR synthesis) while `output` receives `node->channels` interleaved float32
 * frames. For Biquad/Reverb/Limiter, `input` and `output` may alias for
 * in-place processing.
 *
 * \param node the DSP node.
 * \param input source float32 samples.
 * \param in_channels channel count of `input`.
 * \param output destination float32 buffer (`num_frames * node_channels` floats).
 * \param num_frames number of audio frames to process.
 * \returns true on success or false on invalid parameters.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_ProcessAudioDSPNode(
    SDL_AudioDSPNode *node,
    const float *input,
    int in_channels,
    float *output,
    Uint32 num_frames);

/**
 * Create a lock-free real-time `SDL_AudioGraph` mixer bus chaining up to 16 DSP nodes.
 *
 * \param sample_rate graph sample rate in Hz.
 * \param channels output channel count (2, 6, or 8).
 * \returns newly created `SDL_AudioGraph`, or NULL on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_AudioGraph *SDLCALL SDL_CreateAudioGraph(int sample_rate, int channels);

/**
 * Destroy an `SDL_AudioGraph` (does not destroy caller-owned DSP nodes).
 *
 * \param graph the audio graph to destroy.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_DestroyAudioGraph(SDL_AudioGraph *graph);

/**
 * Append a DSP node to an `SDL_AudioGraph` processing chain.
 *
 * \param graph the audio graph.
 * \param node the DSP node to append.
 * \returns true on success or false if graph is full or mismatched.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AddAudioGraphNode(SDL_AudioGraph *graph, SDL_AudioDSPNode *node);

/**
 * Process interleaved float32 PCM frames sequentially through all nodes in an
 * `SDL_AudioGraph` with zero locks and zero heap allocations.
 *
 * \param graph the audio graph.
 * \param input input float32 PCM buffer.
 * \param in_channels input channel count.
 * \param output destination float32 PCM buffer (`num_frames * graph_channels` floats).
 * \param num_frames number of frames to process.
 * \returns true on success or false on invalid parameters.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_ProcessAudioGraph(
    SDL_AudioGraph *graph,
    const float *input,
    int in_channels,
    float *output,
    Uint32 num_frames);

/**
 * Query the latest output RMS amplitude observed by an `SDL_AudioGraph` (lock-free).
 *
 * \param graph the audio graph.
 * \returns latest RMS amplitude in `[0.0, 1.0+]`.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC float SDLCALL SDL_GetAudioGraphRMS(SDL_AudioGraph *graph);

/* ========================================================================= */
/* Audio-to-Haptics Bridge (DualSense / Switch 2 / Core Haptics / Rumble)    */
/* ========================================================================= */

/**
 * Encode an interleaved float32 PCM window directly into a tactile
 * `SDL_AudioHapticsFrame` (including Switch 2 raw HD Rumble bytes, DualSense
 * voice-coil amplitudes, and dual-motor rumble intensities).
 *
 * Strictly real-time safe: zero locks and zero heap allocations.
 *
 * \param pcm interleaved float32 audio samples.
 * \param num_frames number of audio frames.
 * \param channels number of channels in `pcm`.
 * \param sample_rate sample rate in Hz.
 * \param config optional tactile shaper config (NULL for defaults).
 * \param out_frame destination `SDL_AudioHapticsFrame`.
 * \returns true on success or false on invalid parameters.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_EncodeAudioToHapticsFrame(
    const float *pcm,
    Uint32 num_frames,
    int channels,
    int sample_rate,
    const SDL_AudioHapticsConfig *config,
    SDL_AudioHapticsFrame *out_frame);

/**
 * Bind an `SDL_AudioStream` to an `SDL_Gamepad` so audio fed into the stream
 * automatically drives DualSense voice-coil haptics, Switch / Switch 2 HD
 * Rumble (`SDL_SendGamepadEffect`), or classic dual-motor rumble.
 *
 * \param stream the source `SDL_AudioStream`.
 * \param gamepad the target `SDL_Gamepad`.
 * \param config optional tactile shaping configuration (NULL for defaults).
 * \returns a binding handle to release with `SDL_UnbindAudioStreamHaptics()`, or NULL on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_AudioHapticsBinding *SDLCALL SDL_BindAudioStreamToGamepad(
    SDL_AudioStream *stream,
    SDL_Gamepad *gamepad,
    const SDL_AudioHapticsConfig *config);

/**
 * Bind an `SDL_AudioStream` to an `SDL_Haptic` device (including Apple Core
 * Haptics / force-feedback devices) for audio-driven tactile playback.
 *
 * \param stream the source `SDL_AudioStream`.
 * \param haptic the target `SDL_Haptic` device.
 * \param config optional tactile shaping configuration (NULL for defaults).
 * \returns a binding handle to release with `SDL_UnbindAudioStreamHaptics()`, or NULL on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_AudioHapticsBinding *SDLCALL SDL_BindAudioStreamToHaptic(
    SDL_AudioStream *stream,
    SDL_Haptic *haptic,
    const SDL_AudioHapticsConfig *config);

/**
 * Pull available audio from a bound `SDL_AudioStream`, synthesize a tactile
 * frame, and dispatch it to the bound `SDL_Gamepad` or `SDL_Haptic`.
 *
 * \param binding the active audio-to-haptics binding.
 * \param out_frame optional pointer receiving the synthesized tactile frame.
 * \returns true if a frame was processed, false on error or empty stream.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_UpdateAudioHapticsBinding(
    SDL_AudioHapticsBinding *binding,
    SDL_AudioHapticsFrame *out_frame);

/**
 * Unbind and destroy an `SDL_AudioHapticsBinding`, stopping active controller rumble.
 *
 * \param binding the binding handle to destroy (NULL is a safe no-op).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_UnbindAudioStreamHaptics(SDL_AudioHapticsBinding *binding);

#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_audiodsp_h_ */
