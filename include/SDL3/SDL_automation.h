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
 * # CategoryAutomation
 *
 * Opt-in local IPC Automation & AI-Agent Bridge for SDL-SZ.
 *
 * Strictly disabled by default at compile time (`-DSDL_SZ_AUTOMATION_BRIDGE=OFF`).
 * When compiled in with `-DSDL_SZ_AUTOMATION_BRIDGE=ON` and explicitly enabled
 * at runtime with a per-session authentication token, this bridge exposes a
 * local-only IPC endpoint (Windows Named Pipe with `PIPE_REJECT_REMOTE_CLIENTS`
 * or POSIX `AF_UNIX` socket with `0600` permissions — never listening on TCP or
 * any network interface) allowing QA harnesses, CI runners, and AI agents to:
 *
 * - Capture exact framebuffers (`SDL_GPU` via capture callback, `SDL_Renderer`,
 *   or `SDL_Surface`) as PNG or raw RGBA without OS screen-capture permissions
 *   or window focus.
 * - Inject deterministic virtual input events (keyboard, mouse, gamepad, pen,
 *   touch) cleanly through SDL's event queue (integrating with
 *   `SDL_FlightRecorder`).
 * - Introspect live window geometry, X-Ray frame/memory/GPU stats, frame pacing
 *   latency stats, audio RMS activity, SIMD dispatch backend, and structured
 *   application-registered `SDL_PropertiesID` state trees.
 */

#ifndef SDL_automation_h_
#define SDL_automation_h_

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>

#include <SDL3/SDL_begin_code.h>
/* Set up for C function definitions, even when using C++ */
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Optional callback returning a freshly owned `SDL_Surface *` snapshot of the
 * active framebuffer (for example, an `SDL_GPU` swapchain/offscreen readback).
 *
 * The automation bridge calls `SDL_DestroySurface()` on the returned surface
 * after encoding it. Invoked on the main thread from
 * `SDL_PumpAutomationRequests()` / `SDL_PumpEvents()`.
 *
 * \param userdata opaque pointer passed to `SDL_RegisterAutomationCaptureCallback()`.
 * \returns a newly allocated `SDL_Surface *` on success, or NULL on failure.
 *
 * \since This datatype is available since SDL-SZ 3.6.0.
 */
typedef SDL_Surface *(SDLCALL *SDL_AutomationCaptureCallback)(void *userdata);

/**
 * Runtime configuration for starting the opt-in SDL-SZ Automation Bridge.
 *
 * \since This struct is available since SDL-SZ 3.6.0.
 */
typedef struct SDL_AutomationBridgeConfig
{
    const char *endpoint;       /**< Optional local IPC path (`\\.\pipe\<name>` on Windows or `AF_UNIX` path on POSIX). NULL auto-generates a unique local endpoint. */
    const char *auth_token;     /**< Per-session secret token required on every request. Required unless `auto_generate_token` is true. */
    bool auto_generate_token;   /**< If true and `auth_token` is NULL/empty, generates a 128-bit random hex token retrievable via `SDL_GetAutomationToken()`. */
    Uint32 max_frame_bytes;     /**< Maximum raw/encoded capture payload size in bytes (0 defaults to 32 MiB). */
    SDL_PropertiesID props;     /**< Optional extra configuration properties (0 for defaults). */
} SDL_AutomationBridgeConfig;

/**
 * Query whether the SDL-SZ Automation Bridge was compiled into this binary.
 *
 * Returns true only when built with `-DSDL_SZ_AUTOMATION_BRIDGE=ON`.
 *
 * \returns true if compiled in, false if compiled out (default for release builds).
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AutomationIsCompiledIn(void);

/**
 * Start the local-only Automation & AI-Agent IPC Bridge.
 *
 * Requires both compile-time opt-in (`-DSDL_SZ_AUTOMATION_BRIDGE=ON`) and a
 * non-empty authentication token (supplied in `config->auth_token` or
 * auto-generated when `config->auto_generate_token` is true).
 *
 * \param config bridge configuration (must not be NULL).
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StopAutomationBridge
 * \sa SDL_AutomationIsActive
 */
SDL_NODISCARD extern SDL_DECLSPEC bool SDLCALL SDL_StartAutomationBridge(const SDL_AutomationBridgeConfig *config);

/**
 * Stop the active Automation Bridge listener, unlink any local socket file,
 * and join the background IPC thread.
 *
 * Safe to call when the bridge is inactive or compiled out.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 *
 * \sa SDL_StartAutomationBridge
 */
extern SDL_DECLSPEC void SDLCALL SDL_StopAutomationBridge(void);

/**
 * Query whether the Automation Bridge is currently active and accepting
 * authenticated local IPC commands.
 *
 * \returns true if the bridge is running, false otherwise.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_AutomationIsActive(void);

/**
 * Copy the active local IPC endpoint path into a caller-provided buffer.
 *
 * \param buf destination buffer to receive the NUL-terminated UTF-8 endpoint path.
 * \param maxlen capacity of `buf` in bytes (including NUL terminator).
 * \returns true on success or false if the bridge is inactive or `buf` is invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetAutomationEndpoint(char *buf, size_t maxlen);

/**
 * Copy the active per-session authentication token into a caller-provided buffer.
 *
 * \param buf destination buffer to receive the NUL-terminated UTF-8 token.
 * \param maxlen capacity of `buf` in bytes (including NUL terminator).
 * \returns true on success or false if the bridge is inactive or `buf` is invalid.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_GetAutomationToken(char *buf, size_t maxlen);

/**
 * Register or unregister a named `SDL_PropertiesID` state tree for live
 * `introspect` queries over the Automation Bridge.
 *
 * Passing `props == 0` unregisters `namespace_name`. The application retains
 * ownership of `props` and must unregister it before destroying it.
 *
 * \param namespace_name non-empty UTF-8 namespace key (e.g. `"game"`, `"ui"`).
 * \param props `SDL_PropertiesID` whose properties are exposed, or 0 to unregister.
 * \returns true on success or false on failure; call SDL_GetError() for more
 *          information.
 *
 * \threadsafety It is safe to call this function from any thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_RegisterAutomationState(const char *namespace_name, SDL_PropertiesID props);

/**
 * Register (or clear with NULL) an `SDL_Renderer` target for direct
 * `capture_frame` readback via `SDL_RenderReadPixels()`.
 *
 * \param renderer active `SDL_Renderer *` owned by the application, or NULL to clear.
 * \returns true on success or false if compiled out.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_RegisterAutomationRenderer(SDL_Renderer *renderer);

/**
 * Register (or clear with NULL) an `SDL_Surface` target for direct
 * `capture_frame` readback in headless/software rendering apps.
 *
 * \param surface `SDL_Surface *` owned by the application, or NULL to clear.
 * \returns true on success or false if compiled out.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_RegisterAutomationSurface(SDL_Surface *surface);

/**
 * Register (or clear with NULL) a custom framebuffer capture callback (for
 * example, to read back an `SDL_GPU` render target or swapchain texture).
 *
 * \param callback capture callback returning an owned `SDL_Surface *`, or NULL to clear.
 * \param userdata opaque pointer forwarded to `callback`.
 * \returns true on success or false if compiled out.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_RegisterAutomationCaptureCallback(SDL_AutomationCaptureCallback callback, void *userdata);

/**
 * Service any pending main-thread automation requests (such as direct
 * framebuffer capture or window introspection).
 *
 * Automatically invoked from `SDL_PumpEvents()` when the bridge is active;
 * headless applications that do not pump events may call this directly once
 * per frame.
 *
 * \returns number of pending main-thread requests serviced.
 *
 * \threadsafety Call from the main thread.
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC int SDLCALL SDL_PumpAutomationRequests(void);

/**
 * Execute a single JSON automation command directly in-process using the exact
 * same constant-time token verification and command dispatcher as the local IPC
 * listener.
 *
 * Useful for embedded QA harnesses and deterministic tests. Caller must free
 * `*response_json_out` using `SDL_free()`.
 *
 * \param auth_token per-session authentication token to verify.
 * \param request_json NUL-terminated UTF-8 JSON command object.
 * \param response_json_out receives a newly allocated NUL-terminated JSON response string.
 * \returns true if a response was produced (check `"ok"` in JSON for command
 *          status), or false on invalid parameters / compile-out / OOM.
 *
 * \threadsafety It is safe to call this function from any thread (main-thread
 *               commands execute inline when called on the main thread).
 *
 * \since This function is available since SDL-SZ 3.6.0.
 */
extern SDL_DECLSPEC bool SDLCALL SDL_ExecuteAutomationCommand(const char *auth_token, const char *request_json, char **response_json_out);

/* Ends C function definitions when using C++ */
#ifdef __cplusplus
}
#endif
#include <SDL3/SDL_close_code.h>

#endif /* SDL_automation_h_ */
