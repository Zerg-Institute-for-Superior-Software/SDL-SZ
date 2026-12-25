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
 * # CategoryXRay
 *
 * Zero-overhead opt-in diagnostic HUD overlay and structured Perfetto / Chrome
 * Trace Event JSON / Tracy trace exporter built into SDL-SZ.
 *
 * When disabled at runtime (default) or compiled out with `-DSDL_SZ_XRAY=OFF`,
 * X-Ray incurs zero hot-path overhead. When enabled via `SDL_XRayEnable()` or
 * `SDL_HINT_SZ_XRAY_OVERLAY` / `SDL_HINT_SZ_TRACE_EXPORT`, it tracks frame
 * times (Avg / 1% Low / 0.1% Low + 120-frame sparkline), per-pass GPU timings
 * and stall warnings, input-to-photon latency stages, audio queue depth/xruns,
 * per-frame heap allocation counts, and lock-free subsystem/application trace
 * spans without heap allocations on the hot path.
 */

#ifndef SDL_xray_h_
#define SDL_xray_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Bitmask flags selecting which X-Ray telemetry & diagnostic features are active.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_XRayFlags;

#define SDL_XRAY_FLAG_NONE              0x00000000u /**< Disabled. */
#define SDL_XRAY_FLAG_OVERLAY           0x00000001u /**< Enable diagnostic HUD overlay rendering. */
#define SDL_XRAY_FLAG_TRACE             0x00000002u /**< Enable lock-free trace span ring buffer. */
#define SDL_XRAY_FLAG_ALLOC_TRACKING    0x00000004u /**< Track SDL_malloc/calloc/realloc/free counts per frame. */
#define SDL_XRAY_FLAG_GPU_TIMINGS       0x00000008u /**< Track per-pass GPU timings and pipeline stall warnings. */
#define SDL_XRAY_FLAG_AUDIO_TELEMETRY   0x00000010u /**< Track audio queue fill depth and xrun/underrun counts. */
#define SDL_XRAY_FLAG_LATENCY_TELEMETRY 0x00000020u /**< Pull live input-to-photon breakdown from SDL_latency. */
#define SDL_XRAY_FLAG_ALL               0x0000003Fu /**< Enable all X-Ray diagnostic features. */

/**
 * Output wire format for `SDL_TraceExportToIO()` and `SDL_TraceExportToFile()`.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_XRayTraceFormat
{
    SDL_XRAY_TRACE_FORMAT_AUTO = 0,              /**< Infer from filename extension (.pftrace/.perfetto -> Protobuf, .tracy -> Tracy, else JSON). */
    SDL_XRAY_TRACE_FORMAT_CHROME_JSON = 1,       /**< Chrome trace_event JSON format (chrome://tracing & Perfetto UI). */
    SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF = 2, /**< Native Perfetto protobuf (`perfetto.protos.Trace` wire format). */
    SDL_XRAY_TRACE_FORMAT_TRACY_STREAM = 3       /**< Framed binary Tracy-compatible telemetry stream. */
} SDL_XRayTraceFormat;

#define SDL_XRAY_SPARKLINE_SAMPLES 120
#define SDL_XRAY_MAX_GPU_PASSES    16

/**
 * Recorded timing entry for an individual GPU pass within the latest frame.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_XRayGPUPassTiming
{
    char name[64];     /**< Pass label (e.g. "ShadowMap", "GBuffer", "ComputeCull"). */
    float duration_ms; /**< Pass execution time in milliseconds. */
    bool stalled;      /**< True if a pipeline/synchronization stall was flagged. */
} SDL_XRayGPUPassTiming;

/**
 * Snapshot of live diagnostic metrics gathered by SDL-SZ X-Ray.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_XRayFrameStats
{
    Uint64 frame_number;                                       /**< Total frames marked. */
    float current_frame_ms;                                    /**< Duration of the most recent frame in ms. */
    float avg_frame_ms;                                        /**< Rolling average frame duration in ms. */
    float fps;                                                 /**< Smoothed frames per second. */
    float low_1pct_ms;                                         /**< 1% low (99th percentile) frame duration in ms. */
    float low_0_1pct_ms;                                       /**< 0.1% low (99.9th percentile) frame duration in ms. */
    Uint32 sparkline_count;                                    /**< Valid entries in `sparkline_ms` (oldest to newest). */
    float sparkline_ms[SDL_XRAY_SPARKLINE_SAMPLES];            /**< Recent frame durations for sparkline rendering. */
    Uint32 gpu_pass_count;                                     /**< Number of valid entries in `gpu_passes`. */
    SDL_XRayGPUPassTiming gpu_passes[SDL_XRAY_MAX_GPU_PASSES]; /**< Per-pass GPU timings for the latest frame. */
    Uint32 gpu_stall_warnings;                                 /**< Cumulative GPU pipeline stall warnings observed. */
    float latency_sim_ms;                                      /**< Input-to-photon simulation stage ms (from SDL_latency). */
    float latency_render_ms;                                   /**< Input-to-photon render submit stage ms. */
    float latency_queue_ms;                                    /**< Input-to-photon queue stage ms. */
    float latency_present_ms;                                  /**< Input-to-photon present stage ms. */
    float latency_total_ms;                                    /**< Input-to-photon total latency ms. */
    Uint32 audio_queued_bytes;                                 /**< Latest observed audio stream queue depth in bytes. */
    Uint64 audio_xrun_count;                                   /**< Cumulative audio underrun/xrun counter. */
    Uint64 frame_alloc_count;                                  /**< Heap allocations (`SDL_malloc/calloc/realloc`) during last frame. */
    Uint64 frame_free_count;                                   /**< Heap frees (`SDL_free`) during last frame. */
    Uint64 frame_alloc_bytes;                                  /**< Heap bytes requested during last frame. */
    Uint64 total_alloc_count;                                  /**< Total heap allocations observed while tracking was enabled. */
    Uint64 surface_memory_bytes;                               /**< Active SDL_Surface memory usage (from SDL_sandbox accounting). */
    Uint64 gpu_memory_bytes;                                   /**< Active GPU streaming/staging memory usage. */
    Uint64 trace_events_recorded;                              /**< Total trace events captured into the lock-free ring. */
    Uint64 trace_events_dropped;                               /**< Trace events dropped due to ring contention. */
    char banner_message[128];                                  /**< Optional dev warning/error banner (e.g. shader hot-reload error). */
} SDL_XRayFrameStats;

/**
 * Enable SDL-SZ X-Ray telemetry, diagnostic HUD, and/or lock-free trace capture.
 *
 * \param flags bitmask of `SDL_XRAY_FLAG_*` features (0 defaults to `SDL_XRAY_FLAG_ALL`).
 * \returns true on success or false on failure (or if compiled out via `-DSDL_SZ_XRAY=OFF`).
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_XRayEnable(SDL_XRayFlags flags);

/**
 * Disable all SDL-SZ X-Ray features and release the trace ring buffer.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRayDisable(void);

/**
 * Query the currently enabled SDL-SZ X-Ray feature flags.
 *
 * \returns bitmask of active `SDL_XRAY_FLAG_*` flags (0 when disabled).
 *
 * \threadsafety It is safe to call this function from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC SDL_XRayFlags SDLCALL SDL_XRayGetFlags(void);

/**
 * Show or hide the live diagnostic HUD overlay without disabling telemetry collection.
 *
 * \param visible true to show overlay, false to hide it.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRaySetOverlayVisible(bool visible);

/**
 * Query whether the X-Ray diagnostic HUD overlay is currently visible.
 *
 * \returns true if visible, false otherwise.
 *
 * \threadsafety It is safe to call this function from any thread (lock-free).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_XRayIsOverlayVisible(void);

/**
 * Set or clear a highlighted diagnostic banner message displayed inside the X-Ray HUD
 * (e.g., live shader hot-reload compile errors or frame-budget alerts).
 *
 * \param message UTF-8 banner text, or NULL / empty string to clear the banner.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRaySetBannerMessage(const char *message);

/**
 * Advance the X-Ray frame boundary, snapshot per-frame allocation and timing
 * metrics, update the 120-frame sparkline, and compute rolling 1% / 0.1% lows.
 *
 * Hot-path safe: performs zero heap allocations.
 *
 * \threadsafety It is safe to call this function from the frame loop thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRayMarkFrame(void);

/**
 * Record an individual GPU pass duration (e.g. from `SDL_GPU` timestamp queries)
 * and optional stall flag for the active frame.
 *
 * Hot-path safe: performs zero heap allocations.
 *
 * \param pass_name short pass name (truncated to 63 bytes).
 * \param duration_ms pass duration in milliseconds.
 * \param stalled true if a GPU pipeline/barrier stall was detected.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRayRecordGPUPassTiming(const char *pass_name, float duration_ms, bool stalled);

/**
 * Record audio queue fill depth and optional xrun/underrun event.
 *
 * Hot-path safe: lock-free and allocation-free.
 *
 * \param queued_bytes current audio queue depth in bytes.
 * \param xrun_occurred true if an audio underrun/xrun occurred during this callback.
 *
 * \threadsafety It is safe to call this function from the real-time audio thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_XRayRecordAudioStats(Uint32 queued_bytes, bool xrun_occurred);

/**
 * Retrieve a complete snapshot of live X-Ray frame, GPU, latency, audio, and
 * memory telemetry metrics.
 *
 * \param stats pointer filled with the current telemetry snapshot.
 * \returns true on success or false on failure.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_XRayGetStats(SDL_XRayFrameStats *stats);

/**
 * Render the X-Ray diagnostic HUD overlay onto an active `SDL_Renderer` using
 * SDL's built-in bitmap debug font and sparkline bars.
 *
 * Performs zero heap allocations in steady state (after the renderer's one-time
 * debug font atlas initialization).
 *
 * \param renderer target `SDL_Renderer`.
 * \returns true on success or false on failure.
 *
 * \threadsafety Must be called from the thread owning `renderer`.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_XRayRenderOverlay(SDL_Renderer *renderer);

/**
 * Rasterize the X-Ray diagnostic HUD overlay directly onto an `SDL_Surface`
 * using SDL's embedded 8x8 bitmap font with zero heap allocations.
 *
 * Suitable for `SDL_GPU` HUD upload textures, software framebuffers, and
 * headless CI/automation capture.
 *
 * \param surface destination 32-bit RGBA/ARGB/BGRA/ABGR/XRGB/XBGR `SDL_Surface`.
 * \returns true on success or false on failure.
 *
 * \threadsafety Caller must synchronize access to `surface`.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_XRayRenderOverlayToSurface(SDL_Surface *surface);

/**
 * Begin a custom profiling trace zone in the lock-free trace ring buffer.
 *
 * Hot-path safe: strictly lock-free and zero-alloc. When tracing is disabled,
 * returns 0 immediately in a single cold branch.
 *
 * \param category short subsystem/category string (e.g. "physics", "render").
 * \param name zone name (e.g. "StepWorld").
 * \returns opaque zone start timestamp token to pass to `SDL_TraceZoneEnd()`, or 0 if tracing is disabled.
 *
 * \threadsafety It is safe to call this function concurrently from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint64 SDLCALL SDL_TraceZoneBegin(const char *category, const char *name);

/**
 * End a profiling trace zone started by `SDL_TraceZoneBegin()` and commit the
 * duration span into the lock-free ring buffer.
 *
 * Hot-path safe: strictly lock-free and zero-alloc.
 *
 * \param zone_token token returned by `SDL_TraceZoneBegin()`.
 * \param category short subsystem/category string matching `SDL_TraceZoneBegin()`.
 * \param name zone name matching `SDL_TraceZoneBegin()`.
 *
 * \threadsafety It is safe to call this function concurrently from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_TraceZoneEnd(Uint64 zone_token, const char *category, const char *name);

/**
 * Record a zero-duration instant event into the lock-free trace ring buffer.
 *
 * \param category short category string.
 * \param name event name.
 *
 * \threadsafety It is safe to call this function concurrently from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_TraceInstantEvent(const char *category, const char *name);

/**
 * Record a numeric counter sample into the lock-free trace ring buffer.
 *
 * \param name counter series name (e.g. "AllocBytes", "FrameMs").
 * \param value numeric sample value.
 *
 * \threadsafety It is safe to call this function concurrently from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_TraceCounter(const char *name, double value);

/**
 * Export captured trace events to an `SDL_IOStream` in Perfetto Protobuf,
 * Chrome `trace_event` JSON, or Tracy binary stream format.
 *
 * \param dst writable `SDL_IOStream` (not closed by this call).
 * \param format desired output wire format (`AUTO` defaults to Chrome JSON on streams).
 * \param reset_buffer if true, consumes/clears exported slots from the ring buffer.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function concurrently with active tracing.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_TraceExportToIO(SDL_IOStream *dst, SDL_XRayTraceFormat format, bool reset_buffer);

/**
 * Export captured trace events directly to a file on disk.
 *
 * When `format` is `SDL_XRAY_TRACE_FORMAT_AUTO`, the format is inferred from
 * the path extension (`.pftrace` / `.perfetto` / `.pb` -> Perfetto Protobuf,
 * `.tracy` -> Tracy binary stream, otherwise Chrome `trace_event` JSON).
 *
 * \param path output file path.
 * \param format desired wire format or `SDL_XRAY_TRACE_FORMAT_AUTO`.
 * \param reset_buffer if true, consumes/clears exported slots from the ring buffer.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function concurrently with active tracing.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_TraceExportToFile(const char *path, SDL_XRayTraceFormat format, bool reset_buffer);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_xray_h_ */
