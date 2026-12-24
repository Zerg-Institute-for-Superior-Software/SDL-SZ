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
 * # CategoryGPUIO
 *
 * Asynchronous zero-copy NVMe-to-VRAM streaming pipeline for `SDL_GPU`.
 *
 * `SDL_GPUIOQueue` fuses `SDL_AsyncIO` (`io_uring` on Linux, Windows IORing,
 * or worker queues), `SDL_Storage`, optional native OS GPU I/O fast paths
 * (Windows D3D12 DirectStorage and Apple Metal 3 `MTLIOCommandQueue`), and
 * built-in bounds-checked asset decompression (`LZ4`, `GDeflate`/RFC 1951, or
 * custom codecs) into a single cross-platform streaming queue targeting
 * `SDL_GPUBuffer` and `SDL_GPUTexture` resources.
 *
 * Uncompressed file loads read directly into mapped `SDL_GPUTransferBuffer`
 * staging ring slots (or directly to VRAM via DirectStorage / Metal IO) with
 * zero CPU bounce buffers, and large buffer transfers are automatically
 * chunked across ring slots so bounded staging budgets can stream arbitrarily
 * large assets without stalling the main thread.
 */

#ifndef SDL_gpu_io_h_
#define SDL_gpu_io_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_asyncio.h>
#include <SDL3/SDL_storage.h>
#include <SDL3/SDL_properties.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Opaque handle to an asynchronous storage-to-VRAM streaming queue bound to
 * an `SDL_GPUDevice`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_CreateGPUIOQueue
 * \sa SDL_DestroyGPUIOQueue
 */
typedef struct SDL_GPUIOQueue SDL_GPUIOQueue;

/**
 * Compression codecs supported by `SDL_GPUIOQueue` streaming requests.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_GPUCompressionCodec
{
    SDL_GPU_COMPRESSION_NONE = 0,     /**< Uncompressed raw payload (zero-copy direct read into staging / DirectStorage / Metal IO). */
    SDL_GPU_COMPRESSION_LZ4 = 1,      /**< Standard LZ4 raw block format (single-pass bounds-checked decode directly into staging). */
    SDL_GPU_COMPRESSION_GDEFLATE = 2, /**< GDeflate v1 tiled RFC 1951 deflate stream (GPU-accelerated via DirectStorage when available). */
    SDL_GPU_COMPRESSION_ZSTD = 3,     /**< Zstandard stream (dispatched via `decompress_callback` when provided). */
    SDL_GPU_COMPRESSION_CUSTOM = 4    /**< Application-defined codec dispatched via `decompress_callback`. */
} SDL_GPUCompressionCodec;

/**
 * Completion status of an asynchronous GPU I/O streaming request.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_GPUIOResult
{
    SDL_GPU_IO_COMPLETE = 0, /**< Data read, decompressed (if needed), and uploaded to VRAM successfully. */
    SDL_GPU_IO_FAILURE = 1,  /**< Validation, storage I/O, decompression, or GPU upload failed (see `error`). */
    SDL_GPU_IO_CANCELED = 2  /**< Request was canceled before completion via SDL_CancelGPUIOQueue(). */
} SDL_GPUIOResult;

/**
 * Streaming backend powering an `SDL_GPUIOQueue` or individual request.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_GPUIOBackendType
{
    SDL_GPU_IO_BACKEND_STAGING_RING = 0,  /**< Zero-copy `SDL_AsyncIO` (`io_uring` / Windows IORing / worker pool) -> mapped transfer ring -> GPU CopyPass. */
    SDL_GPU_IO_BACKEND_DIRECTSTORAGE = 1, /**< Native Windows D3D12 DirectStorage (`IDStorageQueue` + GPU GDeflate). */
    SDL_GPU_IO_BACKEND_METAL_IO = 2       /**< Native Apple Metal 3 Fast Resource Loading (`MTLIOCommandQueue`). */
} SDL_GPUIOBackendType;

/**
 * Configuration flags for `SDL_CreateGPUIOQueue()`.
 *
 * Passing `0` defaults to `SDL_GPU_IO_QUEUE_FLAG_PREFER_NATIVE`.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_GPUIOQueueFlags;

#define SDL_GPU_IO_QUEUE_FLAG_PREFER_NATIVE 0x00000001u /**< Prefer native DirectStorage / Metal IO fast paths when available. */
#define SDL_GPU_IO_QUEUE_FLAG_FORCE_STAGING 0x00000002u /**< Force portable zero-copy `SDL_AsyncIO` + mapped transfer ring path. */
#define SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP   0x00000004u /**< Do not spawn a background worker thread; drive uploads during poll/wait calls. */

/**
 * Optional callback used to decompress `SDL_GPU_COMPRESSION_ZSTD` or
 * `SDL_GPU_COMPRESSION_CUSTOM` payloads directly into mapped staging memory.
 *
 * \param userdata opaque pointer from `SDL_GPUIOQueueCreateInfo.decompress_userdata`.
 * \param codec codec requested for this payload.
 * \param src pointer to compressed source bytes.
 * \param src_size size of compressed source bytes.
 * \param dst pointer to destination buffer (mapped GPU transfer buffer).
 * \param dst_size capacity and expected uncompressed size in bytes.
 * \param out_decompressed_size must be set to actual bytes written on success.
 * \returns true on success or false on decompression failure.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef bool (SDLCALL *SDL_GPUIODecompressCallback)(
    void *userdata,
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_size,
    size_t *out_decompressed_size);

/**
 * Parameters for creating an `SDL_GPUIOQueue`.
 *
 * Zero-initializing (`{ 0 }`) selects sensible defaults (4 staging slots of
 * 4 MiB each, up to 256 in-flight requests, preferring native hardware GPU I/O
 * paths where available).
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUIOQueueCreateInfo
{
    SDL_GPUIOQueueFlags flags;                       /**< Queue creation flags (0 defaults to SDL_GPU_IO_QUEUE_FLAG_PREFER_NATIVE). */
    Uint32 staging_slot_count;                       /**< Number of upload staging ring slots (0 defaults to 4; clamped [1, 32]). */
    Uint32 staging_slot_size;                        /**< Bytes per staging ring slot (0 defaults to 4 MiB; clamped [4 KiB, 64 MiB]). */
    Uint32 max_inflight_requests;                    /**< Maximum queued + in-flight requests (0 defaults to 256; clamped [1, 4096]). */
    SDL_AsyncIOQueue *asyncio_queue;                 /**< Optional external `SDL_AsyncIOQueue` to share (NULL = queue owns its own). */
    SDL_GPUIODecompressCallback decompress_callback; /**< Optional decompressor callback for ZSTD / CUSTOM codecs. */
    void *decompress_userdata;                       /**< Opaque pointer passed to `decompress_callback`. */
    SDL_PropertiesID props;                          /**< Optional extension properties (0 if unused). */
} SDL_GPUIOQueueCreateInfo;

/**
 * Request descriptor for streaming file, `SDL_Storage`, or memory data into
 * an `SDL_GPUBuffer`.
 *
 * Exactly one of `file_path` or `memory_src` must be non-NULL.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUBufferLoadInfo
{
    const char *file_path;         /**< UTF-8 OS file path, or relative path inside `storage` when `storage != NULL`. */
    SDL_Storage *storage;          /**< Optional `SDL_Storage` container (NULL = direct OS filesystem via `SDL_AsyncIO`). */
    const void *memory_src;        /**< Optional in-memory source buffer (must remain valid until outcome arrives; mutually exclusive with `file_path`). */
    Uint64 src_offset;             /**< Byte offset into file, storage entry, or memory source. */
    Uint64 src_size;               /**< Source byte count to read (for `SDL_GPU_COMPRESSION_NONE`, 0 defaults to `uncompressed_size`). */
    SDL_GPUCompressionCodec codec; /**< Compression codec of the source payload. */
    SDL_GPUBuffer *dst_buffer;     /**< Destination `SDL_GPUBuffer` handle. */
    Uint32 dst_offset;             /**< Byte offset into `dst_buffer`. */
    Uint32 uncompressed_size;      /**< Exact uncompressed byte size to upload into `dst_buffer`. */
    bool cycle;                    /**< Whether to cycle `dst_buffer` on upload. */
    void *userdata;                /**< Opaque pointer returned verbatim in `SDL_GPUIOOutcome`. */
} SDL_GPUBufferLoadInfo;

/**
 * Request descriptor for streaming file, `SDL_Storage`, or memory data into
 * an `SDL_GPUTextureRegion`.
 *
 * Exactly one of `file_path` or `memory_src` must be non-NULL.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUTextureLoadInfo
{
    const char *file_path;           /**< UTF-8 OS file path, or relative path inside `storage` when `storage != NULL`. */
    SDL_Storage *storage;            /**< Optional `SDL_Storage` container (NULL = direct OS filesystem via `SDL_AsyncIO`). */
    const void *memory_src;          /**< Optional in-memory source buffer (must remain valid until outcome arrives; mutually exclusive with `file_path`). */
    Uint64 src_offset;               /**< Byte offset into file, storage entry, or memory source. */
    Uint64 src_size;                 /**< Source byte count to read (for `SDL_GPU_COMPRESSION_NONE`, 0 defaults to expected uncompressed size). */
    SDL_GPUCompressionCodec codec;   /**< Compression codec of the source payload. */
    SDL_GPUTextureRegion dst_region; /**< Destination texture and subresource region. */
    Uint32 pixels_per_row;           /**< Source row pitch in pixels (0 = tightly packed `dst_region.w`). */
    Uint32 rows_per_layer;           /**< Source slice height in rows (0 = tightly packed `dst_region.h`). */
    Uint32 uncompressed_size;        /**< Expected uncompressed byte size (0 = auto-calculate from `dst_region` and pitches). */
    bool cycle;                      /**< Whether to cycle `dst_region.texture` on upload. */
    void *userdata;                  /**< Opaque pointer returned verbatim in `SDL_GPUIOOutcome`. */
} SDL_GPUTextureLoadInfo;

/**
 * Result of a completed, failed, or canceled `SDL_GPUIOQueue` request.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUIOOutcome
{
    SDL_GPUIOResult result;            /**< Completion status. */
    SDL_GPUIOBackendType backend_used; /**< Backend path that executed this request. */
    SDL_GPUCompressionCodec codec;     /**< Compression codec used for this request. */
    SDL_GPUBuffer *buffer;             /**< Destination buffer (non-NULL for buffer loads). */
    SDL_GPUTexture *texture;           /**< Destination texture (non-NULL for texture loads). */
    Uint64 bytes_read;                 /**< Bytes read from storage or memory source. */
    Uint64 bytes_uploaded;             /**< Uncompressed bytes uploaded to VRAM. */
    void *userdata;                    /**< Application userdata supplied in the load info. */
    char error[128];                   /**< Diagnostic error message when `result == SDL_GPU_IO_FAILURE`. */
} SDL_GPUIOOutcome;

/**
 * Live telemetry and throughput statistics for an `SDL_GPUIOQueue`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUIOQueueStats
{
    SDL_GPUIOBackendType active_backend; /**< Primary streaming backend active for this queue. */
    Uint32 staging_slot_count;           /**< Number of allocated staging ring slots. */
    Uint32 staging_slot_size;            /**< Size in bytes of each staging ring slot. */
    Uint32 pending_requests;             /**< Queued requests awaiting SDL_SubmitGPUIOQueue(). */
    Uint32 inflight_requests;            /**< Submitted requests currently in progress. */
    Uint32 completed_queued;             /**< Finished outcomes ready to retrieve. */
    Uint64 total_requests_completed;     /**< Cumulative successful completions. */
    Uint64 total_requests_failed;        /**< Cumulative failed requests. */
    Uint64 total_requests_canceled;      /**< Cumulative canceled requests. */
    Uint64 total_bytes_read;             /**< Cumulative bytes read from storage/memory. */
    Uint64 total_bytes_uploaded;         /**< Cumulative uncompressed bytes uploaded to VRAM. */
    Uint64 total_gpu_submits;            /**< Cumulative GPU copy command buffer submissions. */
    Uint64 zero_copy_direct_reads;       /**< Requests read directly into mapped staging / native GPU I/O without CPU bounce copy. */
} SDL_GPUIOQueueStats;

/**
 * Create an asynchronous NVMe-to-VRAM streaming queue for an `SDL_GPUDevice`.
 *
 * \param device an initialized `SDL_GPUDevice`.
 * \param createinfo optional queue configuration, or NULL for defaults.
 * \returns a new `SDL_GPUIOQueue` handle on success, or NULL on failure; call
 *          SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_DestroyGPUIOQueue
 */
SDL_NODISCARD extern SDL_DECLSPEC SDL_GPUIOQueue * SDLCALL SDL_CreateGPUIOQueue(
    SDL_GPUDevice *device,
    const SDL_GPUIOQueueCreateInfo *createinfo);

/**
 * Destroy an `SDL_GPUIOQueue`, canceling pending requests and releasing all
 * staging buffers, fences, and native I/O handles.
 *
 * Passing NULL is a safe no-op. The queue must be destroyed before destroying
 * its parent `SDL_GPUDevice`.
 *
 * \param queue the `SDL_GPUIOQueue` to destroy, or NULL.
 *
 * \threadsafety Do not call concurrently with other operations on the same
 *               `queue`.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_CreateGPUIOQueue
 */
extern SDL_DECLSPEC void SDLCALL SDL_DestroyGPUIOQueue(SDL_GPUIOQueue *queue);

/**
 * Enqueue an asynchronous load from a file, `SDL_Storage`, or memory buffer
 * into an `SDL_GPUBuffer`.
 *
 * All offsets, byte sizes, buffer bounds, and codec parameters are strictly
 * validated before enqueueing. Enqueued requests begin executing when
 * SDL_SubmitGPUIOQueue() is called.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param info buffer load request parameters.
 * \returns true if enqueued, or false on validation/capacity error; call
 *          SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_SubmitGPUIOQueue
 * \sa SDL_GetGPUIOOutcome
 */
extern SDL_DECLSPEC bool SDLCALL SDL_LoadFileToGPUBufferAsync(
    SDL_GPUIOQueue *queue,
    const SDL_GPUBufferLoadInfo *info);

/**
 * Enqueue an asynchronous load from a file, `SDL_Storage`, or memory buffer
 * into an `SDL_GPUTextureRegion`.
 *
 * All subresource mip/layer/depth/pixel extents, pitches, byte sizes, and
 * codec parameters are strictly validated against the destination texture
 * metadata before enqueueing. Enqueued requests begin executing when
 * SDL_SubmitGPUIOQueue() is called.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param info texture load request parameters.
 * \returns true if enqueued, or false on validation/capacity error; call
 *          SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_SubmitGPUIOQueue
 * \sa SDL_GetGPUIOOutcome
 */
extern SDL_DECLSPEC bool SDLCALL SDL_LoadFileToGPUTextureAsync(
    SDL_GPUIOQueue *queue,
    const SDL_GPUTextureLoadInfo *info);

/**
 * Submit all newly enqueued requests in `queue` for asynchronous execution.
 *
 * Submitting batches pending reads/uploads so they overlap across NVMe I/O,
 * decompression, and GPU copy passes without blocking the calling thread.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SubmitGPUIOQueue(SDL_GPUIOQueue *queue);

/**
 * Non-blocking poll for the next completed, failed, or canceled GPU I/O
 * request outcome.
 *
 * In `SDL_GPU_IO_QUEUE_FLAG_MANUAL_PUMP` mode, this function also advances
 * in-flight requests synchronously without blocking on the GPU.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param outcome pointer to fill if an outcome is ready.
 * \returns true if an outcome was retrieved, or false if none is ready yet.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_WaitGPUIOOutcome
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetGPUIOOutcome(
    SDL_GPUIOQueue *queue,
    SDL_GPUIOOutcome *outcome);

/**
 * Wait up to `timeout_ms` milliseconds for the next completed GPU I/O request
 * outcome.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param outcome pointer to fill if an outcome arrives.
 * \param timeout_ms milliseconds to wait (`< 0` waits indefinitely until an
 *                   outcome arrives or the queue becomes idle/destroyed;
 *                   `0` performs a non-blocking poll).
 * \returns true if an outcome was retrieved, or false on timeout or invalid
 *          arguments.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_GetGPUIOOutcome
 */
extern SDL_DECLSPEC bool SDLCALL SDL_WaitGPUIOOutcome(
    SDL_GPUIOQueue *queue,
    SDL_GPUIOOutcome *outcome,
    Sint32 timeout_ms);

/**
 * Cancel all pending (not yet completed) requests in `queue`.
 *
 * Canceled requests emit an `SDL_GPUIOOutcome` with `result == SDL_GPU_IO_CANCELED`
 * so applications can deterministically reclaim userdata and target resources.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC void SDLCALL SDL_CancelGPUIOQueue(SDL_GPUIOQueue *queue);

/**
 * Retrieve live telemetry and throughput counters for `queue`.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param stats pointer to an `SDL_GPUIOQueueStats` structure to fill.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetGPUIOQueueStats(
    SDL_GPUIOQueue *queue,
    SDL_GPUIOQueueStats *stats);

/**
 * Query the primary active backend type used by `queue`.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \returns the active `SDL_GPUIOBackendType`.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
SDL_NODISCARD extern SDL_DECLSPEC SDL_GPUIOBackendType SDLCALL SDL_GetGPUIOQueueBackend(
    SDL_GPUIOQueue *queue);

/**
 * Query whether `queue` supports decompressing payloads encoded with `codec`.
 *
 * Built-in codecs (`NONE`, `LZ4`, `GDEFLATE`) are always supported on every
 * platform. `ZSTD` and `CUSTOM` are supported when a `decompress_callback`
 * was provided at queue creation.
 *
 * \param queue a valid `SDL_GPUIOQueue`.
 * \param codec the compression codec to query.
 * \returns true if `codec` is supported by `queue`, false otherwise.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
SDL_NODISCARD extern SDL_DECLSPEC bool SDLCALL SDL_GPUIOQueueSupportsCodec(
    SDL_GPUIOQueue *queue,
    SDL_GPUCompressionCodec codec);

/**
 * Compress a raw asset buffer using one of SDL-SZ's built-in GPU I/O codecs
 * (`SDL_GPU_COMPRESSION_NONE`, `SDL_GPU_COMPRESSION_LZ4`, or
 * `SDL_GPU_COMPRESSION_GDEFLATE`).
 *
 * \param codec target compression codec.
 * \param src pointer to uncompressed input bytes.
 * \param src_size size of uncompressed input in bytes.
 * \param dst destination buffer to receive compressed bytes.
 * \param dst_capacity capacity of `dst` in bytes.
 * \param out_compressed_size receives exact compressed byte length on success.
 * \returns true on success or false on failure (including insufficient
 *          `dst_capacity`); call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_DecompressGPUIOData
 */
extern SDL_DECLSPEC bool SDLCALL SDL_CompressGPUIOData(
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_capacity,
    size_t *out_compressed_size);

/**
 * Decompress a payload encoded with one of SDL-SZ's built-in GPU I/O codecs
 * (`SDL_GPU_COMPRESSION_NONE`, `SDL_GPU_COMPRESSION_LZ4`, or
 * `SDL_GPU_COMPRESSION_GDEFLATE`).
 *
 * Strictly validates all headers, offsets, Huffman trees, and output bounds
 * against untrusted/corrupted compressed streams.
 *
 * \param codec source compression codec.
 * \param src pointer to compressed bytes.
 * \param src_size size of compressed bytes.
 * \param dst destination buffer to receive uncompressed bytes.
 * \param dst_size exact expected uncompressed output size in bytes.
 * \param out_decompressed_size optional pointer receiving actual decompressed
 *                              byte count on success; may be NULL.
 * \returns true on success or false if the compressed payload is malformed,
 *          truncated, or does not decode to `dst_size` bytes; call
 *          SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_CompressGPUIOData
 */
extern SDL_DECLSPEC bool SDLCALL SDL_DecompressGPUIOData(
    SDL_GPUCompressionCodec codec,
    const void *src,
    size_t src_size,
    void *dst,
    size_t dst_size,
    size_t *out_decompressed_size);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_gpu_io_h_ */
