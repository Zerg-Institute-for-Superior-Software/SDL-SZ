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
 * # CategorySandbox
 *
 * Opt-in defense-in-depth security primitives for untrusted user-generated
 * content (UGC), mods, community assets, and save data:
 *
 * 1. **Capability-Based Jailed `SDL_Storage`** (`SDL_OpenJailedStorage`):
 *    Enforces OS-level root directory confinement with zero symlink/NTFS
 *    junction traversal escapes, zero TOCTOU race windows, fine-grained
 *    capability bitmasks, and strict per-file/total quota caps.
 * 2. **Per-Subsystem Memory Budgets** (`SDL_SetSubsystemMemoryBudget`):
 *    Caps memory consumption for untrusted-heavy subsystems so adversarial
 *    decompression bombs or oversized payloads return clean `SDL_OutOfMemory()`
 *    instead of triggering the OS OOM killer.
 * 3. **Sandboxed Subprocess Asset Decoding** (`SDL_LoadBMPSandboxed_IO`,
 *    `SDL_LoadWAVSandboxed_IO`, `SDL_RunSandboxDecoderWorker`):
 *    Isolates parsing of untrusted external assets inside a disposable,
 *    OS-restricted helper subprocess (Win32 Job Objects / POSIX `rlimit` +
 *    `PR_SET_NO_NEW_PRIVS`) with strict input, output, RAM, and wall-clock
 *    timeout caps.
 */

#ifndef SDL_sandbox_h_
#define SDL_sandbox_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_storage.h>
#include <SDL3/SDL_surface.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. Capability-Based Jailed SDL_Storage
 * ============================================================================ */

/**
 * Fine-grained capability bitmask controlling permitted operations on a
 * jailed `SDL_Storage` opened with SDL_OpenJailedStorage().
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_StorageCapabilityFlags;

#define SDL_STORAGE_CAP_READ      0x00000001u /**< Allow reading files and querying path metadata. */
#define SDL_STORAGE_CAP_WRITE     0x00000002u /**< Allow writing/overwriting existing files. */
#define SDL_STORAGE_CAP_CREATE    0x00000004u /**< Allow creating new files (via write or copy). */
#define SDL_STORAGE_CAP_DELETE    0x00000008u /**< Allow removing files or empty directories. */
#define SDL_STORAGE_CAP_ENUMERATE 0x00000010u /**< Allow listing directory contents and globbing. */
#define SDL_STORAGE_CAP_MKDIR     0x00000020u /**< Allow creating subdirectories. */
#define SDL_STORAGE_CAP_RENAME    0x00000040u /**< Allow renaming/moving paths inside the jail. */
#define SDL_STORAGE_CAP_ALL       0x0000007Fu /**< All jailed storage capabilities enabled. */

/**
 * Enforcement flags for SDL_OpenJailedStorage().
 *
 * Symlink, NTFS junction, and reparse-point traversal blocking is always
 * active regardless of flags.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_JailedStorageFlags;

#define SDL_JAILED_STORAGE_FLAG_NO_SYMLINKS  0x00000001u /**< Reject symlinks, NTFS junctions, and reparse points (always enforced). */
#define SDL_JAILED_STORAGE_FLAG_NO_HARDLINKS 0x00000002u /**< Reject reading/writing files with OS link count > 1. */
#define SDL_JAILED_STORAGE_FLAG_CREATE_ROOT  0x00000004u /**< Create root_path directory if it does not exist. */

/**
 * Configuration for creating a capability-based jailed `SDL_Storage`.
 *
 * Zero-initializing (`{ 0 }`) creates a read-only, symlink-proof jail
 * (`SDL_STORAGE_CAP_READ | SDL_STORAGE_CAP_ENUMERATE`, max depth 32).
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_JailedStorageConfig
{
    SDL_StorageCapabilityFlags capabilities; /**< Allowed operation bitmask (0 = READ | ENUMERATE). */
    SDL_JailedStorageFlags flags;            /**< Confinement flags (NO_SYMLINKS always enforced). */
    Uint64 max_file_size;                    /**< Maximum bytes per single file read/write (0 = unlimited). */
    Uint64 max_total_bytes;                  /**< Hard total byte quota across all files in the jail (0 = unlimited). */
    Uint32 max_files;                        /**< Maximum number of files permitted in the jail (0 = unlimited). */
    Uint32 max_path_depth;                   /**< Maximum directory nesting depth (0 defaults to 32). */
} SDL_JailedStorageConfig;

/**
 * Live quota and security-enforcement telemetry for a jailed `SDL_Storage`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_JailedStorageStats
{
    Uint64 bytes_used;              /**< Tracked total file bytes currently stored in the jail. */
    Uint64 max_total_bytes;         /**< Configured byte quota (0 = unlimited). */
    Uint32 file_count;              /**< Tracked number of regular files inside the jail. */
    Uint32 max_files;               /**< Configured maximum file count (0 = unlimited). */
    Uint64 denied_operations;       /**< Operations rejected due to missing capability or quota cap. */
    Uint64 escape_attempts_blocked; /**< Traversal, symlink, NTFS junction, ADS, or hardlink escapes blocked. */
} SDL_JailedStorageStats;

/**
 * Open a capability-based jailed `SDL_Storage` confined strictly beneath
 * `root_path`.
 *
 * Every path operation is anchored to a pinned OS directory handle (`openat2`
 * with `RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS` on Linux, step-by-step
 * `openat(O_NOFOLLOW)` on POSIX/macOS, and `FILE_FLAG_OPEN_REPARSE_POINT` +
 * `GetFinalPathNameByHandleW` verification on Windows) to prevent symlink,
 * NTFS junction, alternate data stream, reserved device name, and TOCTOU
 * escapes.
 *
 * Close the returned storage with SDL_CloseStorage().
 *
 * \param root_path OS path to the jail root directory (must not be a symlink
 *                  or reparse point).
 * \param config optional jail capabilities and quotas, or NULL for read-only
 *               defaults.
 * \returns a new jailed `SDL_Storage` handle on success, or NULL on failure;
 *          call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_GetJailedStorageStats
 * \sa SDL_CloseStorage
 */
SDL_NODISCARD extern SDL_DECLSPEC SDL_Storage * SDLCALL SDL_OpenJailedStorage(
    const char *root_path,
    const SDL_JailedStorageConfig *config);

/**
 * Query live quota usage and blocked-escape counters for a jailed
 * `SDL_Storage` created by SDL_OpenJailedStorage().
 *
 * \param storage a jailed `SDL_Storage` handle.
 * \param stats pointer to an `SDL_JailedStorageStats` structure to fill.
 * \returns true on success, or false if `storage` is not a jailed storage or
 *          arguments are invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetJailedStorageStats(
    SDL_Storage *storage,
    SDL_JailedStorageStats *stats);

/* ============================================================================
 * 2. Per-Subsystem Memory Budgets
 * ============================================================================ */

/**
 * Subsystems supporting opt-in hard memory budgets.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_MemorySubsystem
{
    SDL_MEM_SUBSYSTEM_SURFACE = 0,    /**< `SDL_Surface` pixel buffers & image decoders. */
    SDL_MEM_SUBSYSTEM_AUDIO = 1,      /**< Decoded WAV / untrusted audio buffers. */
    SDL_MEM_SUBSYSTEM_CLIPBOARD = 2,  /**< Clipboard payloads. */
    SDL_MEM_SUBSYSTEM_GPU_IO = 3,     /**< `SDL_GPUIOQueue` staging/decompression buffers. */
    SDL_MEM_SUBSYSTEM_STORAGE = 4,    /**< Jailed `SDL_Storage` read/write transfers. */
    SDL_MEM_SUBSYSTEM_PROPERTIES = 5, /**< Application/untrusted property allocations. */
    SDL_MEM_SUBSYSTEM_CUSTOM = 6,     /**< Application-defined custom budget bucket. */
    SDL_MEM_SUBSYSTEM_COUNT = 7       /**< Sentinel count of subsystems. */
} SDL_MemorySubsystem;

/**
 * Accounting statistics for a subsystem memory budget.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_SubsystemMemoryStats
{
    Uint64 budget_bytes;   /**< Configured hard byte cap (0 = unlimited). */
    Uint64 current_bytes;  /**< Bytes currently reserved in this subsystem. */
    Uint64 peak_bytes;     /**< Highest simultaneously reserved byte count observed. */
    Uint64 rejected_count; /**< Cumulative allocation attempts rejected by the budget. */
    Uint64 rejected_bytes; /**< Cumulative bytes rejected by the budget. */
} SDL_SubsystemMemoryStats;

/**
 * Configure a hard memory budget (in bytes) for an SDL subsystem.
 *
 * Passing `max_bytes == 0` disables the cap (unlimited, default) with zero
 * runtime overhead on normal paths. When non-zero, reservations that would
 * cause `current_bytes + bytes > max_bytes` fail cleanly with
 * `SDL_OutOfMemory()`.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \param max_bytes maximum concurrent bytes allowed, or `0` for unlimited.
 * \returns true on success or false if `subsystem` is invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_GetSubsystemMemoryBudget
 * \sa SDL_GetSubsystemMemoryStats
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetSubsystemMemoryBudget(
    SDL_MemorySubsystem subsystem,
    Uint64 max_bytes);

/**
 * Query the configured memory budget in bytes for `subsystem`.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \returns configured byte limit, or `0` if unlimited or invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint64 SDLCALL SDL_GetSubsystemMemoryBudget(
    SDL_MemorySubsystem subsystem);

/**
 * Query the currently reserved memory usage in bytes for `subsystem`.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \returns currently reserved bytes, or `0` if invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint64 SDLCALL SDL_GetSubsystemMemoryUsage(
    SDL_MemorySubsystem subsystem);

/**
 * Retrieve complete budget, current usage, peak usage, and rejection stats
 * for `subsystem`.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \param stats pointer to an `SDL_SubsystemMemoryStats` structure to fill.
 * \returns true on success or false on invalid arguments.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetSubsystemMemoryStats(
    SDL_MemorySubsystem subsystem,
    SDL_SubsystemMemoryStats *stats);

/**
 * Atomically reserve `bytes` against `subsystem`'s configured memory budget.
 *
 * If a non-zero budget is active and reserving `bytes` would exceed it (or
 * overflow `Uint64`), increments rejection telemetry, calls `SDL_OutOfMemory()`,
 * and returns false.
 *
 * Every successful reservation should be matched with a corresponding
 * SDL_ReleaseSubsystemMemory() call when the allocation is freed.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \param bytes number of bytes to reserve.
 * \returns true if reserved (or if `bytes == 0`), false if rejected.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_ReleaseSubsystemMemory
 */
extern SDL_DECLSPEC bool SDLCALL SDL_TryReserveSubsystemMemory(
    SDL_MemorySubsystem subsystem,
    Uint64 bytes);

/**
 * Release previously reserved `bytes` from `subsystem`'s memory accounting.
 *
 * Clamps cleanly at 0 so mismatched calls never underflow.
 *
 * \param subsystem the target `SDL_MemorySubsystem`.
 * \param bytes number of bytes to release.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_TryReserveSubsystemMemory
 */
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseSubsystemMemory(
    SDL_MemorySubsystem subsystem,
    Uint64 bytes);

/* ============================================================================
 * 3. Sandboxed Subprocess Asset Decoding
 * ============================================================================ */

/**
 * Execution mode flags for sandboxed untrusted asset decoding.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef Uint32 SDL_SandboxDecodeFlags;

#define SDL_SANDBOX_DECODE_PREFER_SUBPROCESS  0x00000001u /**< Isolate decoding in a restricted child subprocess when helper_path or hint is available. */
#define SDL_SANDBOX_DECODE_REQUIRE_SUBPROCESS 0x00000002u /**< Fail rather than falling back to in-process guarded decoding if subprocess helper is unavailable. */
#define SDL_SANDBOX_DECODE_IN_PROCESS         0x00000004u /**< Enforce strict input/output/dimension/budget caps in-process without spawning a child process. */

/**
 * Policy limits for sandboxed untrusted asset decoding.
 *
 * Zero-initializing (`{ 0 }`) applies safe defaults: 32 MiB max input,
 * 64 MiB max output, 128 MiB worker memory limit, 5000 ms timeout,
 * 8192x8192 max image dimensions, and 8 max audio channels.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_SandboxDecodeConfig
{
    SDL_SandboxDecodeFlags flags;   /**< Mode flags (0 defaults to SDL_SANDBOX_DECODE_PREFER_SUBPROCESS). */
    const char *helper_path;        /**< Optional helper binary invoking SDL_RunSandboxDecoderWorker(); NULL falls back to SDL_HINT_SZ_SANDBOX_HELPER_PATH. */
    Uint64 max_input_bytes;         /**< Maximum encoded input stream bytes (0 defaults to 32 MiB). */
    Uint64 max_output_bytes;        /**< Maximum decoded pixel/PCM output bytes (0 defaults to 64 MiB). */
    Uint64 max_worker_memory_bytes; /**< Hard OS Job Object / RLIMIT_AS memory cap for worker subprocess (0 defaults to 128 MiB). */
    Uint32 timeout_ms;              /**< Wall-clock timeout in ms before forcefully killing worker subprocess (0 defaults to 5000 ms). */
    Uint32 max_width;               /**< Maximum decoded surface width in pixels (0 defaults to 8192). */
    Uint32 max_height;              /**< Maximum decoded surface height in pixels (0 defaults to 8192). */
    Uint32 max_audio_channels;      /**< Maximum decoded audio channels (0 defaults to 8). */
} SDL_SandboxDecodeConfig;

/**
 * Decode an untrusted BMP image stream under strict sandbox isolation and
 * resource limits.
 *
 * When a sandbox helper binary is configured (via `config->helper_path` or
 * `SDL_HINT_SZ_SANDBOX_HELPER_PATH`), spawns a disposable restricted child
 * process (Win32 Job Object memory/UI/process limits or POSIX `rlimit` +
 * `PR_SET_NO_NEW_PRIVS`), enforces `timeout_ms`, and strictly validates the
 * decoded pixel payload before constructing the parent `SDL_Surface`.
 *
 * \param src input stream containing BMP data.
 * \param closeio true to close `src` before returning.
 * \param config optional sandbox limits, or NULL for safe defaults.
 * \returns a newly created `SDL_Surface` on success, or NULL on error/policy
 *          violation; call SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_RunSandboxDecoderWorker
 * \sa SDL_LoadWAVSandboxed_IO
 */
SDL_NODISCARD extern SDL_DECLSPEC SDL_Surface * SDLCALL SDL_LoadBMPSandboxed_IO(
    SDL_IOStream *src,
    bool closeio,
    const SDL_SandboxDecodeConfig *config);

/**
 * Decode an untrusted WAV audio stream under strict sandbox isolation and
 * resource limits.
 *
 * Caller owns `*audio_buf` on success and must free it with SDL_free().
 *
 * \param src input stream containing WAV data.
 * \param closeio true to close `src` before returning.
 * \param spec output `SDL_AudioSpec` filled on success.
 * \param audio_buf output pointer receiving decoded PCM buffer on success.
 * \param audio_len output byte length of decoded PCM buffer on success.
 * \param config optional sandbox limits, or NULL for safe defaults.
 * \returns true on success, or false on error/policy violation; call
 *          SDL_GetError() for more information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_RunSandboxDecoderWorker
 * \sa SDL_LoadBMPSandboxed_IO
 */
extern SDL_DECLSPEC bool SDLCALL SDL_LoadWAVSandboxed_IO(
    SDL_IOStream *src,
    bool closeio,
    SDL_AudioSpec *spec,
    Uint8 **audio_buf,
    Uint32 *audio_len,
    const SDL_SandboxDecodeConfig *config);

/**
 * Entry-point helper allowing any application executable to act as its own
 * isolated sandboxed asset decoder worker when launched with
 * `--sdl-sz-sandbox-worker`.
 *
 * Call this at the very start of `main(argc, argv)`:
 *
 * ```c
 * int sandbox_rc = 0;
 * if (SDL_RunSandboxDecoderWorker(argc, argv, &sandbox_rc)) {
 *     return sandbox_rc;
 * }
 * ```
 *
 * When invoked without `--sdl-sz-sandbox-worker`, immediately returns `false`
 * with zero side effects. When invoked as a worker, applies OS process
 * hardening (`PR_SET_NO_NEW_PRIVS`, `RLIMIT_AS`, `RLIMIT_CPU`, `RLIMIT_FSIZE=0`,
 * `RLIMIT_CORE=0`, and internal subsystem budgets), decodes a single binary
 * IPC request from `stdin`, writes the validated result to `stdout`, sets
 * `*out_exit_code`, and returns `true`.
 *
 * \param argc argument count from `main()`.
 * \param argv argument vector from `main()`.
 * \param out_exit_code optional pointer receiving the exit code to return from
 *                      `main()`.
 * \returns true if this process executed as a sandbox decoder worker (caller
 *          should exit immediately with `*out_exit_code`), or false for normal
 *          application startup.
 *
 * \threadsafety Call from `main()` before initializing SDL subsystems.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_RunSandboxDecoderWorker(
    int argc,
    char *const *argv,
    int *out_exit_code);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_sandbox_h_ */
