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
 * # CategoryFlightRecorder
 *
 * Deterministic record, replay, and ring-buffer crash-capture engine built
 * into SDL-SZ.
 *
 * `SDL_FlightRecorder` captures SDL's nondeterministic platform boundaries —
 * input and window events, monotonic clocks (`SDL_GetTicksNS()`,
 * `SDL_GetTicks()`, `SDL_GetPerformanceCounter()`,
 * `SDL_GetPerformanceFrequency()`), global PRNG seeds (`SDL_srand()`,
 * `SDL_rand*()`), and `SDL_AsyncIO` completion ordering — into a compact,
 * CRC32-verified `.sdlrec` binary trace so runs can be replayed bit-identically
 * for crash reproduction, headless CI testing, and deterministic benchmarking.
 *
 * Applications can activate the recorder with zero code changes via the
 * `SDL_HINT_SZ_FLIGHT_RECORDER_MODE` and `SDL_HINT_SZ_FLIGHT_RECORDER_PATH`
 * hints/environment variables, or drive it programmatically via the functions
 * in this header.
 */

#ifndef SDL_flightrecorder_h_
#define SDL_flightrecorder_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Operating mode of the SDL-SZ flight recorder.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_FlightRecorderMode
{
    SDL_FLIGHT_RECORDER_MODE_OFF = 0,        /**< Inactive; zero steady-state overhead. */
    SDL_FLIGHT_RECORDER_MODE_RECORD = 1,     /**< Streaming record to a file or SDL_IOStream. */
    SDL_FLIGHT_RECORDER_MODE_REPLAY = 2,     /**< Deterministic replay from a validated `.sdlrec` trace. */
    SDL_FLIGHT_RECORDER_MODE_RINGBUFFER = 3  /**< Bounded in-memory ring buffer; dump on demand or assertion. */
} SDL_FlightRecorderMode;

/**
 * Bitmask flags controlling flight recorder capture domains and behavior.
 *
 * Passing `0` in `SDL_FlightRecorderConfig.flags` selects
 * `SDL_FLIGHT_RECORDER_FLAG_ALL`.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_FlightRecorderFlags;

#define SDL_FLIGHT_RECORDER_FLAG_EVENTS              0x00000001u /**< Capture/replay SDL event streams (including string payloads). */
#define SDL_FLIGHT_RECORDER_FLAG_CLOCK               0x00000002u /**< Capture/replay SDL_GetTicksNS/SDL_GetTicks/SDL_GetPerformanceCounter/Frequency. */
#define SDL_FLIGHT_RECORDER_FLAG_RANDOM              0x00000004u /**< Capture/replay SDL_srand/SDL_rand* global PRNG state. */
#define SDL_FLIGHT_RECORDER_FLAG_ASYNCIO             0x00000008u /**< Capture/replay deterministic SDL_AsyncIO completion ordering. */
#define SDL_FLIGHT_RECORDER_FLAG_ALL                 0x0000000Fu /**< Enable all deterministic capture domains. */
#define SDL_FLIGHT_RECORDER_FLAG_DUMP_ON_ASSERT      0x00000010u /**< In ringbuffer mode, automatically dump trace on SDL_assert failure. */
#define SDL_FLIGHT_RECORDER_FLAG_ABORT_ON_DIVERGENCE 0x00000020u /**< In replay mode, mark replay error state on state-hash mismatch. */

/**
 * Configuration options when starting flight recording, ring-buffer capture,
 * or deterministic replay.
 *
 * Zero-initializing this structure (`{ 0 }`) selects sensible defaults.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FlightRecorderConfig
{
    SDL_FlightRecorderFlags flags; /**< Domain/behavior bitmask (0 defaults to SDL_FLIGHT_RECORDER_FLAG_ALL). */
    size_t ring_capacity;          /**< Ring-buffer capacity in bytes (0 defaults to 4 MiB; clamped to [4 KiB, 256 MiB]). */
    Uint64 initial_seed;           /**< Optional explicit PRNG seed for record/ringbuffer mode (0 = capture/auto-seed). */
    const char *app_name;          /**< Optional UTF-8 application label stored in the `.sdlrec` header (NULL = SDL app metadata). */
} SDL_FlightRecorderConfig;

/**
 * Details describing a deterministic state-hash divergence detected during
 * replay.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FlightRecorderDivergence
{
    Uint64 checkpoint_index; /**< 0-based sequential checkpoint index of the mismatch. */
    Uint64 frame_index;      /**< Frame index active when the mismatch was detected. */
    Uint64 expected_hash;    /**< State hash recorded in the `.sdlrec` trace. */
    Uint64 actual_hash;      /**< Live state hash supplied by the application during replay. */
} SDL_FlightRecorderDivergence;

/**
 * Callback invoked immediately when `SDL_AddFlightRecorderStateHash()` detects
 * a state-hash mismatch during deterministic replay.
 *
 * \param userdata the pointer registered with
 *                 SDL_SetFlightRecorderDivergenceCallback().
 * \param divergence details of the detected state-hash mismatch.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_SetFlightRecorderDivergenceCallback
 */
typedef void (SDLCALL *SDL_FlightRecorderDivergenceCallback)(void *userdata, const SDL_FlightRecorderDivergence *divergence);

/**
 * Live runtime or offline-validated statistics for an `SDL_FlightRecorder`
 * session or `.sdlrec` trace.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_FlightRecorderStats
{
    SDL_FlightRecorderMode mode;                  /**< Current mode (or RECORD/RINGBUFFER when returned by offline validation). */
    SDL_FlightRecorderFlags flags;                /**< Active or recorded domain/behavior flags. */
    Uint64 frame_count;                           /**< Number of frame boundaries recorded or replayed. */
    Uint64 event_count;                           /**< Number of SDL events recorded or replayed. */
    Uint64 clock_samples;                         /**< Number of virtualized clock queries recorded or replayed. */
    Uint64 prng_reseeds;                          /**< Number of SDL_srand() seed events recorded or replayed. */
    Uint64 asyncio_completions;                   /**< Number of SDL_AsyncIO completions recorded or replayed. */
    Uint64 marker_count;                          /**< Number of custom markers recorded or replayed. */
    Uint64 state_hash_count;                      /**< Number of state-hash checkpoints recorded or verified. */
    Uint64 divergence_count;                      /**< Number of state-hash divergences detected during replay. */
    Uint64 bytes_written;                         /**< Encoded trace bytes written (or currently buffered in ringbuffer mode). */
    Uint64 bytes_read;                            /**< Encoded trace bytes parsed/consumed during replay or validation. */
    Uint64 ring_overwrites;                       /**< Number of oldest records evicted in ringbuffer mode. */
    Uint64 recorded_perf_frequency;               /**< Performance counter frequency stored in the trace header. */
    Uint64 initial_seed;                          /**< Initial PRNG seed stored in the trace header. */
    SDL_FlightRecorderDivergence last_divergence; /**< Details of the most recent state-hash divergence, if any. */
    bool replay_finished;                         /**< True once replay has consumed all recorded streams. */
} SDL_FlightRecorderStats;

/**
 * Start streaming deterministic flight recording to a `.sdlrec` file.
 *
 * If `path` is NULL, SDL checks `SDL_HINT_SZ_FLIGHT_RECORDER_PATH`. Any
 * currently active recording, ring buffer, or replay must be stopped first
 * with SDL_StopFlightRecorder().
 *
 * \param path UTF-8 filesystem path to write the `.sdlrec` trace, or NULL to
 *             use `SDL_HINT_SZ_FLIGHT_RECORDER_PATH`.
 * \param config optional configuration parameters, or NULL for defaults.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightRecordingIO
 * \sa SDL_StopFlightRecorder
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StartFlightRecording(const char *path, const SDL_FlightRecorderConfig *config);

/**
 * Start streaming deterministic flight recording to an `SDL_IOStream`.
 *
 * Useful for writing `.sdlrec` traces into memory buffers
 * (`SDL_IOFromDynamicMem()`), pipes, or custom storage backends.
 *
 * \param dst writable `SDL_IOStream` to receive the `.sdlrec` binary stream.
 * \param closeio if true, SDL closes `dst` when recording stops or if starting
 *                recording fails.
 * \param config optional configuration parameters, or NULL for defaults.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightRecording
 * \sa SDL_StopFlightRecorder
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StartFlightRecordingIO(SDL_IOStream *dst, bool closeio, const SDL_FlightRecorderConfig *config);

/**
 * Start bounded in-memory ring-buffer flight recording.
 *
 * Allocates a fixed-capacity circular buffer once upfront and performs zero
 * per-record heap allocations during steady-state capture. Oldest records are
 * evicted automatically while maintaining consistent clock and PRNG bases so
 * snapshots dumped via SDL_DumpFlightRecorderRingBuffer() remain valid,
 * self-contained `.sdlrec` traces.
 *
 * \param config optional configuration parameters (`ring_capacity`, `flags`,
 *               etc.), or NULL for defaults (4 MiB).
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_DumpFlightRecorderRingBuffer
 * \sa SDL_DumpFlightRecorderRingBufferIO
 * \sa SDL_StopFlightRecorder
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StartFlightRingBuffer(const SDL_FlightRecorderConfig *config);

/**
 * Snapshot the active in-memory flight recorder ring buffer to a `.sdlrec`
 * file without stopping capture.
 *
 * \param path UTF-8 filesystem path to write the snapshot, or NULL to use
 *             `SDL_HINT_SZ_FLIGHT_RECORDER_PATH`.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightRingBuffer
 * \sa SDL_DumpFlightRecorderRingBufferIO
 */
extern SDL_DECLSPEC bool SDLCALL SDL_DumpFlightRecorderRingBuffer(const char *path);

/**
 * Snapshot the active in-memory flight recorder ring buffer to an
 * `SDL_IOStream` without stopping capture.
 *
 * \param dst writable `SDL_IOStream` to receive the complete `.sdlrec` snapshot.
 * \param closeio if true, SDL closes `dst` before returning (on both success
 *                and failure).
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightRingBuffer
 * \sa SDL_DumpFlightRecorderRingBuffer
 */
extern SDL_DECLSPEC bool SDLCALL SDL_DumpFlightRecorderRingBufferIO(SDL_IOStream *dst, bool closeio);

/**
 * Load, strictly validate, and start deterministic replay from a `.sdlrec`
 * file.
 *
 * Replay files are treated as untrusted input: magic bytes, format version,
 * header CRC32, stream CRC32, record lengths, varint encodings, event bounds,
 * and string limits are all validated before activating replay.
 *
 * \param path UTF-8 filesystem path to the `.sdlrec` trace, or NULL to use
 *             `SDL_HINT_SZ_FLIGHT_RECORDER_PATH`.
 * \param config optional override flags (e.g., to restrict which domains are
 *               replayed or enable `SDL_FLIGHT_RECORDER_FLAG_ABORT_ON_DIVERGENCE`),
 *               or NULL to replay all domains present in the trace.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightReplayIO
 * \sa SDL_StopFlightRecorder
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StartFlightReplay(const char *path, const SDL_FlightRecorderConfig *config);

/**
 * Load, strictly validate, and start deterministic replay from an
 * `SDL_IOStream`.
 *
 * \param src readable `SDL_IOStream` containing a `.sdlrec` binary trace.
 * \param closeio if true, SDL closes `src` before returning (on both success
 *                and failure).
 * \param config optional override configuration, or NULL for defaults.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartFlightReplay
 * \sa SDL_StopFlightRecorder
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StartFlightReplayIO(SDL_IOStream *src, bool closeio, const SDL_FlightRecorderConfig *config);

/**
 * Stop any active flight recording, ring buffer, or replay session.
 *
 * In `RECORD` mode, flushes buffered records and writes the CRC32-verified
 * `.sdlrec` footer before closing the stream. Safe to call when already
 * stopped.
 *
 * \returns true on success or false if flushing/finalizing the output stream
 *          failed; call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StopFlightRecorder(void);

/**
 * Query the current operating mode of the flight recorder.
 *
 * \returns the current `SDL_FlightRecorderMode`.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
SDL_NODISCARD extern SDL_DECLSPEC SDL_FlightRecorderMode SDLCALL SDL_GetFlightRecorderMode(void);

/**
 * Retrieve live runtime statistics for the flight recorder.
 *
 * \param stats pointer to an `SDL_FlightRecorderStats` structure to fill.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetFlightRecorderStats(SDL_FlightRecorderStats *stats);

/**
 * Mark an explicit deterministic frame boundary.
 *
 * Applications using zero-code hint/environment activation do not need to call
 * this function — `SDL_PumpEvents()` / `SDL_PollEvent()` automatically synchronize
 * recorded event batches. Calling `SDL_StepFlightRecorderFrame()` once per game
 * tick adds explicit frame-indexed checkpoints for state-hash attribution and
 * frame-locked deterministic replay.
 *
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_StepFlightRecorderFrame(void);

/**
 * Insert a named UTF-8 marker into the active trace.
 *
 * During recording or ring-buffer capture, writes a timestamped marker record
 * (labels are capped at 1024 bytes). During replay, advances and matches the
 * marker stream. When inactive, acts as a fast no-op returning true.
 *
 * \param label non-NULL NUL-terminated UTF-8 marker string.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AddFlightRecorderMarker(const char *label);

/**
 * Record or verify a deterministic application state-hash checkpoint.
 *
 * In `RECORD` or `RINGBUFFER` mode, writes `hash` with the current sequential
 * checkpoint index and frame number. In `REPLAY` mode, compares `hash` against
 * the recorded checkpoint hash at the same sequential index; on mismatch,
 * increments `divergence_count`, records `last_divergence`, invokes any
 * registered divergence callback, sets an SDL error describing the exact
 * checkpoint/frame/hashes, and returns false.
 *
 * When inactive (`OFF`), acts as a fast no-op returning true.
 *
 * \param hash 64-bit deterministic hash of application/simulation state.
 * \returns true if recorded/matched (or inactive), or false if a replay
 *          divergence or I/O error occurred; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_SetFlightRecorderDivergenceCallback
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AddFlightRecorderStateHash(Uint64 hash);

/**
 * Register a callback to be invoked immediately when a state-hash divergence
 * is detected during replay.
 *
 * Pass `NULL` for `callback` to clear any previously registered callback.
 *
 * \param callback function to invoke on replay divergence, or NULL to clear.
 * \param userdata opaque pointer forwarded to `callback`.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_AddFlightRecorderStateHash
 */
extern SDL_DECLSPEC void SDLCALL SDL_SetFlightRecorderDivergenceCallback(SDL_FlightRecorderDivergenceCallback callback, void *userdata);

/**
 * Validate a `.sdlrec` trace file offline without altering active recorder
 * state.
 *
 * Verifies header magic, format version, header CRC32, stream CRC32, all
 * record bounds, varints, event payloads, and string limits.
 *
 * \param path UTF-8 filesystem path to the `.sdlrec` file to validate.
 * \param out_stats optional pointer filled with trace summary statistics on
 *                  success; may be NULL.
 * \returns true if the trace is completely valid, or false if malformed,
 *          truncated, corrupted, or unreadable; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_ValidateFlightRecordingIO
 */
SDL_NODISCARD extern SDL_DECLSPEC bool SDLCALL SDL_ValidateFlightRecording(const char *path, SDL_FlightRecorderStats *out_stats);

/**
 * Validate a `.sdlrec` trace stream offline without altering active recorder
 * state.
 *
 * \param src readable `SDL_IOStream` containing the `.sdlrec` trace.
 * \param closeio if true, SDL closes `src` before returning (on both success
 *                and failure).
 * \param out_stats optional pointer filled with trace summary statistics on
 *                  success; may be NULL.
 * \returns true if the trace is completely valid, or false on validation or
 *          I/O failure; call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_ValidateFlightRecording
 */
SDL_NODISCARD extern SDL_DECLSPEC bool SDLCALL SDL_ValidateFlightRecordingIO(SDL_IOStream *src, bool closeio, SDL_FlightRecorderStats *out_stats);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_flightrecorder_h_ */
