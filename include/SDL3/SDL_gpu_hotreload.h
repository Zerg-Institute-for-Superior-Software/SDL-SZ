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
 * # CategoryGPUHotReload
 *
 * Opt-in live shader hot-reload sidecar for zero-restart `SDL_GPU` graphics
 * and compute pipeline swapping in development builds.
 *
 * Activate via `SDL_PROP_GPU_DEVICE_CREATE_HOT_RELOAD_BOOLEAN`,
 * `SDL_HINT_SZ_GPU_SHADER_HOT_RELOAD=1`, or
 * `SDL_SetGPUShaderHotReloadEnabled()`. Inactive by default with zero
 * steady-state runtime overhead in release builds.
 */

#ifndef SDL_gpu_hotreload_h_
#define SDL_gpu_hotreload_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_properties.h>

#include <SDL3/SDL_begin_code.h>
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Device creation property enabling live shader hot-reload on an `SDL_GPUDevice`.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_DEVICE_CREATE_HOT_RELOAD_BOOLEAN "SDL.gpu.device.create.hot_reload"

/**
 * Shader or compute pipeline creation property specifying the source file path
 * (`.slang`, `.hlsl`, `.wgsl`, `.glsl`, `.metal`, etc.) to watch for live hot-reload.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_SHADER_CREATE_SOURCE_PATH_STRING "SDL.gpu.shader.create.source_path"

/**
 * Optional shader/compute creation property specifying an external sidecar
 * compiler command template (supporting `{src}`, `{out}`, `{entry}`, `{stage}`,
 * `{format}`, and `{flags}` placeholders) executed asynchronously via `SDL_CreateProcess`.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_SHADER_CREATE_COMPILE_COMMAND_STRING "SDL.gpu.shader.create.compile_command"

/**
 * Optional shader/compute creation property supplying compiler flags passed to
 * the compiler callback or sidecar command.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_SHADER_CREATE_COMPILE_FLAGS_STRING "SDL.gpu.shader.create.compile_flags"

/**
 * Optional shader/compute creation property specifying an additional `#include`
 * search directory for recursive dependency watching.
 *
 * \since This macro is available since SDL-SZ 3.6.0.
 */
#define SDL_PROP_GPU_SHADER_CREATE_INCLUDE_DIR_STRING "SDL.gpu.shader.create.include_dir"

/**
 * Status of a shader hot-reload attempt.
 *
 * \since This enum is available since SDL-SZ 3.6.0.
 */
typedef enum SDL_GPUHotReloadStatus
{
    SDL_GPU_HOTRELOAD_STATUS_SUCCESS = 0,          /**< Shader recompiled and dependent pipelines atomically swapped. */
    SDL_GPU_HOTRELOAD_STATUS_COMPILE_FAILED = 1,   /**< Compilation failed; last known good pipeline kept live. */
    SDL_GPU_HOTRELOAD_STATUS_PIPELINE_FAILED = 2   /**< Backend pipeline rebuild failed; last known good pipeline kept live. */
} SDL_GPUHotReloadStatus;

/**
 * Compilation request passed to a registered `SDL_GPUShaderCompileCallback`
 * on the background hot-reload worker thread.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUShaderHotReloadRequest
{
    const char *source_path;          /**< Tracked primary shader source path. */
    const char *entrypoint;           /**< Shader entry point name. */
    const char *compile_flags;        /**< Optional compiler flags string (may be NULL). */
    const char *include_dir;          /**< Optional `#include` search directory (may be NULL). */
    SDL_GPUShaderFormat format;       /**< Target bytecode format (SPIR-V / DXIL / MSL / DXBC / etc.). */
    SDL_GPUShaderStage stage;         /**< Vertex or Fragment stage (ignored when `is_compute` is true). */
    bool is_compute;                  /**< True when compiling a compute pipeline shader. */
} SDL_GPUShaderHotReloadRequest;

/**
 * Notification payload delivered to an optional `SDL_GPUShaderHotReloadEventCallback`.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUShaderHotReloadEvent
{
    SDL_GPUHotReloadStatus status;    /**< Outcome of the reload operation. */
    const char *source_path;          /**< Source file that triggered the reload. */
    const char *diagnostic;           /**< Structured error diagnostic on failure (empty on success). */
    Uint32 pipelines_swapped;         /**< Number of dependent pipelines atomically swapped. */
    Uint64 reload_generation;         /**< Monotonically increasing reload counter. */
} SDL_GPUShaderHotReloadEvent;

/**
 * Aggregate runtime statistics for live shader hot-reload on a GPU device.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_GPUHotReloadStats
{
    bool enabled;                     /**< True if hot-reload watcher is active on this device. */
    Uint32 tracked_shaders;           /**< Number of currently tracked shaders. */
    Uint32 tracked_pipelines;         /**< Number of tracked dependent graphics + compute pipelines. */
    Uint32 watched_files;             /**< Total primary + `#include` dependency files watched. */
    Uint32 pending_retired_pipelines; /**< Retired old pipelines waiting for in-flight GPU frames to complete. */
    Uint64 successful_swaps;          /**< Total atomic pipeline swaps completed. */
    Uint64 failed_compiles;           /**< Total compile/rebuild failures rolled back safely. */
    char last_error[256];             /**< Most recent compile diagnostic (cleared on successful recovery). */
} SDL_GPUHotReloadStats;

/**
 * Application-supplied shader compiler callback invoked asynchronously on the
 * hot-reload worker thread (e.g., Slang, DXC, shaderc, or custom pipeline).
 *
 * On success, allocate `*out_bytecode` via `SDL_malloc()` and set `*out_size`,
 * returning true. On failure, write a human-readable diagnostic into `err_buf`
 * and return false; SDL-SZ keeps the previous pipeline live.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef bool (SDLCALL *SDL_GPUShaderCompileCallback)(
    void *userdata,
    const SDL_GPUShaderHotReloadRequest *request,
    Uint8 **out_bytecode,
    size_t *out_size,
    char *err_buf,
    size_t err_buf_size);

/**
 * Optional notification callback invoked at safe frame boundaries when a
 * shader hot-reload succeeds or fails.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef void (SDLCALL *SDL_GPUShaderHotReloadEventCallback)(
    void *userdata,
    const SDL_GPUShaderHotReloadEvent *event);

/**
 * Enable or disable live shader hot-reload on an `SDL_GPUDevice`.
 *
 * \param device the GPU device.
 * \param enabled true to start the background file watcher and pipeline tracker, false to stop and flush.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetGPUShaderHotReloadEnabled(
    SDL_GPUDevice *device,
    bool enabled);

/**
 * Query whether live shader hot-reload is currently active on a GPU device.
 *
 * \param device the GPU device.
 * \returns true if enabled, false otherwise.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_IsGPUShaderHotReloadEnabled(
    SDL_GPUDevice *device);

/**
 * Register an in-process asynchronous compiler hook (e.g. Slang / DXC / shaderc)
 * for live shader hot-reload on a GPU device.
 *
 * \param device the GPU device.
 * \param compiler compiler callback invoked on the background worker thread, or NULL to clear.
 * \param userdata opaque pointer passed to `compiler`.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetGPUShaderHotReloadCompiler(
    SDL_GPUDevice *device,
    SDL_GPUShaderCompileCallback compiler,
    void *userdata);

/**
 * Register a notification callback invoked when hot-reload swaps or failures occur.
 *
 * \param device the GPU device.
 * \param callback event callback, or NULL to clear.
 * \param userdata opaque pointer passed to `callback`.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_SetGPUShaderHotReloadEventCallback(
    SDL_GPUDevice *device,
    SDL_GPUShaderHotReloadEventCallback callback,
    void *userdata);

/**
 * Trigger an immediate asynchronous filesystem scan of all tracked shaders and
 * `#include` dependencies without waiting for the background poll interval.
 *
 * \param device the GPU device.
 * \returns true if scan was triggered, false if hot-reload is inactive.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_TriggerGPUShaderHotReloadCheck(
    SDL_GPUDevice *device);

/**
 * Apply any completed background shader compilations at a safe frame boundary,
 * atomically swapping dependent backend pipelines and advancing deferred
 * retirement of old pipelines.
 *
 * Also invoked automatically on `SDL_SubmitGPUCommandBuffer()`.
 *
 * \param device the GPU device.
 * \returns number of pipelines atomically swapped during this call.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC Uint32 SDLCALL SDL_PollGPUShaderHotReload(
    SDL_GPUDevice *device);

/**
 * Query runtime statistics and last error diagnostic for shader hot-reload.
 *
 * \param device the GPU device.
 * \param stats pointer filled with current hot-reload statistics.
 * \returns true on success or false on failure.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetGPUShaderHotReloadStats(
    SDL_GPUDevice *device,
    SDL_GPUHotReloadStats *stats);

#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_gpu_hotreload_h_ */
