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
 * # CategoryLatency
 *
 * Cross-vendor low-latency frame-pacing markers (NVIDIA Reflex, AMD Anti-Lag 2,
 * Intel XeLL, and universal VRR-aware OS pacing fallback) and a lock-free
 * 8kHz+ high-frequency raw input ring buffer built into SDL-SZ.
 *
 * Applications can mark frame lifecycle stages with `SDL_WaitLatencySleep()`
 * and `SDL_MarkLatencyEvent()` to minimize input-to-photon latency across GPU
 * vendors without linking proprietary SDKs, and inspect exact sub-frame input
 * trajectories via `SDL_ReadRawInputHistory()` without contending on the main
 * event queue mutex.
 */

#ifndef SDL_latency_h_
#define SDL_latency_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Active low-latency pacing backend for a window or headless latency context.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_LatencyBackend
{
    SDL_LATENCY_BACKEND_NONE = 0,           /**< Low-latency pacing is disabled. */
    SDL_LATENCY_BACKEND_GENERIC = 1,        /**< Universal VRR-aware OS pacing fallback (waitable timer / DXGI / DisplayLink). */
    SDL_LATENCY_BACKEND_NVIDIA_REFLEX = 2,  /**< Dynamically loaded NVIDIA Reflex (NVAPI D3D12 / VK_NV_low_latency2). */
    SDL_LATENCY_BACKEND_AMD_ANTILAG2 = 3,   /**< Dynamically loaded AMD Anti-Lag 2 (AGS / VK_AMD_anti_lag). */
    SDL_LATENCY_BACKEND_INTEL_XELL = 4      /**< Dynamically loaded Intel Xe Low Latency (XeLL). */
} SDL_LatencyBackend;

/**
 * Low-latency operating mode.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_LatencyMode
{
    SDL_LATENCY_MODE_OFF = 0,      /**< Disabled; SDL_WaitLatencySleep() is a fast no-op. */
    SDL_LATENCY_MODE_ON = 1,       /**< Low-latency just-in-time frame pacing enabled. */
    SDL_LATENCY_MODE_ON_BOOST = 2  /**< Low-latency pacing enabled with vendor GPU boost hint when supported. */
} SDL_LatencyMode;

/**
 * Frame lifecycle latency marker identifiers.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_LatencyMarker
{
    SDL_LATENCY_MARKER_SIMULATION_START = 0,
    SDL_LATENCY_MARKER_SIMULATION_END = 1,
    SDL_LATENCY_MARKER_RENDERSUBMIT_START = 2,
    SDL_LATENCY_MARKER_RENDERSUBMIT_END = 3,
    SDL_LATENCY_MARKER_PRESENT_START = 4,
    SDL_LATENCY_MARKER_PRESENT_END = 5,
    SDL_LATENCY_MARKER_INPUT_SAMPLE = 6,
    SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_START = 7,
    SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_END = 8,
    SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_START = 9,
    SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_END = 10
} SDL_LatencyMarker;

/**
 * Configuration for low-latency frame pacing on a window (or headless default context).
 *
 * Zero-initializing this structure (`{ 0 }`) selects sensible defaults.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_LatencyConfig
{
    SDL_LatencyMode mode;       /**< Desired latency mode (OFF / ON / ON_BOOST). */
    Uint32 target_interval_us;  /**< Minimum frame interval in microseconds (0 = display refresh / uncapped). */
    bool enable_vrr_headroom;   /**< When true, keeps target interval slightly below max refresh to stay inside VRR window. */
    bool prefer_vendor_sdk;     /**< When true, probe dynamically loaded Reflex / Anti-Lag 2 / XeLL before generic pacing. */
    void *native_device;        /**< Optional backend handle (ID3D12Device*, VkDevice, etc.) for vendor SDK dispatch. */
    void *native_swapchain;     /**< Optional backend swapchain or DXGI waitable object handle. */
} SDL_LatencyConfig;

/**
 * Per-frame input-to-photon timing breakdown recorded from latency markers.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_LatencyFrameReport
{
    Uint64 frame_id;                 /**< Application frame identifier passed to SDL_MarkLatencyEvent(). */
    Uint64 input_sample_ns;          /**< Monotonic ns timestamp of INPUT_SAMPLE marker (0 if omitted). */
    Uint64 sim_start_ns;             /**< Monotonic ns timestamp of SIMULATION_START. */
    Uint64 sim_end_ns;               /**< Monotonic ns timestamp of SIMULATION_END. */
    Uint64 render_submit_start_ns;   /**< Monotonic ns timestamp of RENDERSUBMIT_START. */
    Uint64 render_submit_end_ns;     /**< Monotonic ns timestamp of RENDERSUBMIT_END. */
    Uint64 present_start_ns;         /**< Monotonic ns timestamp of PRESENT_START. */
    Uint64 present_end_ns;           /**< Monotonic ns timestamp of PRESENT_END. */
    Uint64 sleep_duration_ns;        /**< Duration spent in SDL_WaitLatencySleep() prior to this frame. */
    float sim_ms;                    /**< Simulation duration in milliseconds. */
    float render_submit_ms;          /**< Render submission duration in milliseconds. */
    float queue_ms;                  /**< Gap between render submit end and present start in milliseconds. */
    float present_ms;                /**< Present duration in milliseconds. */
    float total_cpu_to_present_ms;   /**< Total duration from SIMULATION_START to PRESENT_END in milliseconds. */
    float input_to_present_ms;       /**< Total duration from INPUT_SAMPLE (or SIMULATION_START) to PRESENT_END in ms. */
} SDL_LatencyFrameReport;

/**
 * Rolling aggregate latency telemetry suitable for HUDs and profilers.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_LatencyStats
{
    SDL_LatencyBackend active_backend; /**< Active pacing backend. */
    SDL_LatencyMode active_mode;       /**< Active pacing mode. */
    Uint64 total_frames;               /**< Total completed frames observed. */
    Uint64 last_frame_id;              /**< Frame ID of the most recently completed frame. */
    float avg_sim_ms;                  /**< Rolling average simulation time in ms. */
    float avg_render_ms;               /**< Rolling average render submission time in ms. */
    float avg_queue_ms;                /**< Rolling average render-to-present queue time in ms. */
    float avg_present_ms;              /**< Rolling average present time in ms. */
    float avg_total_ms;                /**< Rolling average CPU-to-present latency in ms. */
    float avg_input_to_present_ms;     /**< Rolling average input-to-present latency in ms. */
    float p95_total_ms;                /**< 95th percentile total latency over recent frames in ms. */
    float p99_total_ms;                /**< 99th percentile total latency over recent frames in ms. */
    Uint64 last_sleep_ns;              /**< Duration of the most recent SDL_WaitLatencySleep() call in ns. */
} SDL_LatencyStats;

/**
 * Packet categories stored in the lock-free 8kHz raw input ring buffer.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_RawInputPacketType
{
    SDL_RAW_INPUT_NONE = 0,
    SDL_RAW_INPUT_MOUSE_MOTION = 1,
    SDL_RAW_INPUT_MOUSE_BUTTON = 2,
    SDL_RAW_INPUT_MOUSE_WHEEL = 3,
    SDL_RAW_INPUT_KEY = 4,
    SDL_RAW_INPUT_GAMEPAD_AXIS = 5,
    SDL_RAW_INPUT_GAMEPAD_BUTTON = 6
} SDL_RawInputPacketType;

/**
 * Bitmask flags carried by `SDL_RawInputPacket.flags`.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_RawInputFlags;

#define SDL_RAW_INPUT_FLAG_RELATIVE  0x00000001u /**< Motion deltas are relative. */
#define SDL_RAW_INPUT_FLAG_ABSOLUTE  0x00000002u /**< Coordinates are absolute. */
#define SDL_RAW_INPUT_FLAG_DOWN      0x00000004u /**< Button or key is pressed (unset = released). */
#define SDL_RAW_INPUT_FLAG_SYNTHETIC 0x00000008u /**< Packet originated from synthetic injection or API call. */

/**
 * A compact, fixed-size raw input micro-packet captured with nanosecond
 * monotonic precision in the lock-free 8kHz ring buffer.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_RawInputPacket
{
    Uint64 timestamp_ns;          /**< Monotonic hardware/QPC nanosecond timestamp. */
    Uint64 sequence;              /**< Monotonically increasing packet sequence assigned on enqueue. */
    SDL_RawInputPacketType type;  /**< Packet type (mouse motion/button/wheel, key, gamepad). */
    Uint32 device_id;             /**< Device identifier (SDL_MouseID, SDL_KeyboardID, or SDL_JoystickID). */
    SDL_RawInputFlags flags;      /**< Bitmask of SDL_RAW_INPUT_FLAG_* flags. */
    Uint32 code;                  /**< Button index, scancode, or axis index. */
    float dx;                     /**< X motion delta, wheel X, or normalized axis value. */
    float dy;                     /**< Y motion delta or wheel Y. */
    Sint32 raw_x;                 /**< Unscaled integer raw X count/axis value. */
    Sint32 raw_y;                 /**< Unscaled integer raw Y count/axis value. */
} SDL_RawInputPacket;

/**
 * Statistics describing the lock-free 8kHz raw input ring buffer.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_RawInputStats
{
    bool enabled;            /**< True if the lock-free raw input ring buffer is currently active. */
    Uint32 capacity;         /**< Allocated power-of-two ring capacity in packets. */
    Uint32 pending_count;    /**< Approximate number of unread packets currently queued. */
    Uint64 total_pushed;     /**< Total packets successfully enqueued since enable/reset. */
    Uint64 total_read;       /**< Total packets drained via SDL_ReadRawInputHistory(). */
    Uint64 total_dropped;    /**< Total packets dropped because the ring buffer was full. */
    Uint64 last_packet_ns;   /**< Timestamp of the most recently enqueued packet. */
    float estimated_poll_hz; /**< Rolling estimate of incoming raw packet frequency in Hz. */
} SDL_RawInputStats;

/**
 * Configure low-latency frame pacing for a window (or the default headless
 * context when `window` is NULL).
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \param config pacing configuration (must not be NULL).
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetWindowLatencyConfig(SDL_Window *window, const SDL_LatencyConfig *config);

/**
 * Query the current low-latency pacing configuration for a window (or default
 * headless context when `window` is NULL).
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \param config pointer filled with the active configuration.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetWindowLatencyConfig(SDL_Window *window, SDL_LatencyConfig *config);

/**
 * Query which low-latency backend is currently active for a window.
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \returns the active `SDL_LatencyBackend`.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_LatencyBackend SDLCALL SDL_GetWindowLatencyBackend(SDL_Window *window);

/**
 * Perform optimal just-in-time low-latency frame-start sleep for a window.
 *
 * When pacing is disabled (`SDL_LATENCY_MODE_OFF`), returns immediately with
 * zero heap allocations. When enabled, dispatches to the active vendor low-latency
 * backend (Reflex / Anti-Lag 2 / XeLL) or SDL-SZ's adaptive VRR-aware OS pacing
 * scheduler.
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from the frame loop thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_WaitLatencySleep(SDL_Window *window);

/**
 * Record a frame lifecycle latency marker for input-to-photon pacing and telemetry.
 *
 * Hot-path safe: performs zero heap allocations.
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \param marker lifecycle marker stage.
 * \param frame_id monotonically increasing application frame identifier.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_MarkLatencyEvent(SDL_Window *window, SDL_LatencyMarker marker, Uint64 frame_id);

/**
 * Retrieve the most recently completed per-frame latency report.
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \param report pointer filled with the latest completed frame timing breakdown.
 * \returns true if a completed frame report was available, false otherwise.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetWindowLatencyReport(SDL_Window *window, SDL_LatencyFrameReport *report);

/**
 * Retrieve rolling aggregate latency statistics (averages and p95/p99 percentiles).
 *
 * \param window the target window, or NULL for the default global/headless context.
 * \param stats pointer filled with aggregate telemetry.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetWindowLatencyStats(SDL_Window *window, SDL_LatencyStats *stats);

/**
 * Enable or disable the lock-free 8kHz+ high-frequency raw input ring buffer.
 *
 * When disabled, raw input capture incurs only a single atomic read and zero
 * heap allocations. When enabled, allocates a cache-line-aligned power-of-two
 * lock-free MPMC ring buffer (`capacity` defaults to 8192 if 0, clamped to
 * `[64, 65536]` and rounded up to the next power of two).
 *
 * \param enabled true to enable and allocate the ring buffer, false to disable and free it.
 * \param capacity desired slot count (0 for default 8192).
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetRawInputHistoryEnabled(bool enabled, Uint32 capacity);

/**
 * Query whether the lock-free 8kHz raw input ring buffer is currently enabled.
 *
 * \returns true if enabled, false otherwise.
 *
 * \threadsafety It is safe to call this function from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_IsRawInputHistoryEnabled(void);

/**
 * Push a raw input micro-packet directly into the lock-free ring buffer.
 *
 * Lock-free and allocation-free on the hot path. If `packet->timestamp_ns` is 0,
 * SDL-SZ stamps the current monotonic nanosecond timestamp automatically.
 *
 * \param packet packet to enqueue (must not be NULL).
 * \returns true if enqueued, false if the ring buffer is disabled, full, or invalid.
 *
 * \threadsafety It is safe to call this function concurrently from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_PushRawInputPacket(const SDL_RawInputPacket *packet);

/**
 * Drain up to `max_packets` raw input micro-packets from the lock-free ring buffer
 * into a caller-supplied array with zero heap allocations and zero mutexes.
 *
 * \param out_packets destination array (must not be NULL when `max_packets > 0`).
 * \param max_packets maximum number of packets to read.
 * \returns the number of packets written into `out_packets`.
 *
 * \threadsafety It is safe to call this function from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint32 SDLCALL SDL_ReadRawInputHistory(SDL_RawInputPacket *out_packets, Uint32 max_packets);

/**
 * Discard all currently unread packets from the lock-free raw input ring buffer.
 *
 * \threadsafety It is safe to call this function from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_FlushRawInputHistory(void);

/**
 * Query statistics for the lock-free raw input ring buffer.
 *
 * \param stats pointer filled with current ring buffer statistics.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetRawInputHistoryStats(SDL_RawInputStats *stats);

/**
 * Configuration for the standardized fixed-timestep and refresh-snapped
 * frame pacer (`SDL_FramePacer`).
 *
 * Zero-initializing this struct selects sensible 60 Hz defaults
 * (16.666 ms fixed step, 250 ms spiral-of-death clamp, 2 ms refresh snap
 * tolerance, max 8 substeps per frame, refresh snapping enabled).
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FramePacerConfig
{
    Uint64 fixed_step_ns;          /**< Fixed simulation step duration in nanoseconds (0 = 1/60s = 16666667 ns). */
    Uint64 max_frame_delta_ns;     /**< Maximum clamped frame delta in ns to prevent spiral of death (0 = 250 ms). */
    Uint64 snap_tolerance_ns;      /**< Jitter window in ns for snapping deltas to multiples of display refresh (0 = 2 ms). */
    Uint32 max_substeps;           /**< Maximum fixed simulation substeps returned per frame (0 = 8). */
    bool snap_to_display_refresh;  /**< When true, snap noisy frame deltas near integer multiples of display refresh period. */
} SDL_FramePacerConfig;

/**
 * Per-frame pacing output computed by `SDL_AdvanceFramePacer()`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FramePacerStep
{
    Uint64 raw_delta_ns;         /**< Unmodified elapsed monotonic nanoseconds since the previous frame. */
    Uint64 paced_delta_ns;       /**< Snapped and clamped frame delta in nanoseconds added to the accumulator. */
    Uint64 display_interval_ns;  /**< Active display refresh interval in nanoseconds (or fixed_step_ns if unknown). */
    Uint64 accumulator_ns;       /**< Remaining sub-step accumulator in nanoseconds after stepping. */
    Uint32 num_steps;            /**< Number of fixed simulation substeps to execute this frame. */
    double interpolation_alpha;  /**< Normalized render interpolation factor in `[0.0, 1.0)`. */
    bool snapped_to_refresh;     /**< True if `raw_delta_ns` was snapped to an integer multiple of display refresh. */
    bool clamped_delta;          /**< True if `raw_delta_ns` exceeded `max_frame_delta_ns` and was clamped. */
} SDL_FramePacerStep;

/**
 * Caller-owned, zero-allocation fixed-timestep and vsync frame pacer state.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FramePacer
{
    SDL_FramePacerConfig config; /**< Active pacer configuration. */
    Uint64 last_timestamp_ns;    /**< Monotonic timestamp of the previous `SDL_AdvanceFramePacer()` call. */
    Uint64 accumulator_ns;       /**< Accumulated simulation time carried across frames. */
    Uint64 total_frames;         /**< Total frames advanced since init/reset. */
    Uint64 total_steps;          /**< Total fixed simulation steps emitted since init/reset. */
    bool initialized;            /**< True once at least one timestamp has been observed. */
} SDL_FramePacer;

/**
 * Initialize a standardized frame pacer with the given configuration.
 *
 * \param pacer caller-owned `SDL_FramePacer` struct to initialize (must not be NULL).
 * \param config optional configuration (NULL selects 60 Hz defaults with refresh snapping enabled).
 * \returns true on success or false on failure; call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread on distinct `SDL_FramePacer` instances.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_InitFramePacer(SDL_FramePacer *pacer, const SDL_FramePacerConfig *config);

/**
 * Reset a frame pacer's accumulated time and timestamp history while preserving its configuration.
 *
 * Useful after scene loads, window drags, or debugger pauses.
 *
 * \param pacer `SDL_FramePacer` instance to reset (no-op if NULL).
 *
 * \threadsafety It is safe to call this function from any thread on distinct `SDL_FramePacer` instances.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_ResetFramePacer(SDL_FramePacer *pacer);

/**
 * Advance a frame pacer by one frame using display refresh timing and fixed-timestep accumulation.
 *
 * Hot-path safe: performs zero heap allocations and takes zero locks.
 *
 * \param pacer initialized `SDL_FramePacer` instance (must not be NULL).
 * \param window optional window used to query the current display refresh interval (may be NULL).
 * \param now_ns current monotonic timestamp in nanoseconds (pass 0 to sample `SDL_GetTicksNS()`).
 * \param out_step pointer filled with fixed-step count and render interpolation alpha (must not be NULL).
 * \returns true on success or false on failure; call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread on distinct `SDL_FramePacer` instances
 *               (when `window` is non-NULL, query display mode from the video thread).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AdvanceFramePacer(SDL_FramePacer *pacer, SDL_Window *window, Uint64 now_ns, SDL_FramePacerStep *out_step);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_latency_h_ */
