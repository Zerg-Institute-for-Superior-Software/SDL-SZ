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

#include "SDL_latency_c.h"
#include "../video/SDL_sysvideo.h"

#ifdef SDL_PLATFORM_WINDOWS
#include "../core/windows/SDL_windows.h"
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

/* ========================================================================= */
/* Constants & Internal Structures                                           */
/* ========================================================================= */

#define SDL_LATENCY_MAX_CONTEXTS        32
#define SDL_LATENCY_FRAME_SLOTS         64
#define SDL_LATENCY_HISTORY_SAMPLES     128
#define SDL_LATENCY_CACHELINE_BYTES     64
#define SDL_RAW_INPUT_DEFAULT_CAPACITY  8192u
#define SDL_RAW_INPUT_MIN_CAPACITY      64u
#define SDL_RAW_INPUT_MAX_CAPACITY      65536u

/* ========================================================================= */
/* Dynamically Loaded Vendor Low-Latency SDK Definitions (Zero Hard Deps)    */
/* ========================================================================= */

/* NVIDIA Reflex NVAPI interface IDs & ABI structs */
#define SDL_NVAPI_ID_INITIALIZE             0x0150E828u
#define SDL_NVAPI_ID_UNLOAD                 0xD22BDD7Eu
#define SDL_NVAPI_ID_D3D_SET_SLEEP_MODE     0xAC1CA9E0u
#define SDL_NVAPI_ID_D3D_SLEEP              0x852CD1D2u
#define SDL_NVAPI_ID_D3D_SET_LATENCY_MARKER 0xD9984C05u

typedef int (*SDL_NvAPI_Initialize_fn)(void);
typedef int (*SDL_NvAPI_Unload_fn)(void);
typedef void *(*SDL_NvAPI_QueryInterface_fn)(Uint32 id);

typedef struct SDL_NV_SET_SLEEP_MODE_PARAMS_V1
{
    Uint32 version;
    Uint8 bLowLatencyMode;
    Uint8 bLowLatencyBoost;
    Uint32 minimumIntervalUs;
    Uint8 bUseMarkersToOptimize;
    Uint8 bUseMinQueueTime;
    Uint8 rsvd[30];
} SDL_NV_SET_SLEEP_MODE_PARAMS_V1;
SDL_COMPILE_TIME_ASSERT(nv_sleep_params_v1, sizeof(SDL_NV_SET_SLEEP_MODE_PARAMS_V1) == 44);

typedef struct SDL_NV_LATENCY_MARKER_PARAMS_V1
{
    Uint32 version;
    Uint64 frameID;
    Uint32 markerType;
    Uint8 rsvd[32];
} SDL_NV_LATENCY_MARKER_PARAMS_V1;

typedef int (*SDL_NvAPI_D3D_SetSleepMode_fn)(void *pDev, SDL_NV_SET_SLEEP_MODE_PARAMS_V1 *pParams);
typedef int (*SDL_NvAPI_D3D_Sleep_fn)(void *pDev);
typedef int (*SDL_NvAPI_D3D_SetLatencyMarker_fn)(void *pDev, SDL_NV_LATENCY_MARKER_PARAMS_V1 *pParams);

/* Intel XeLL dynamic interface */
typedef struct SDL_XeLL_SleepParams
{
    Uint32 bLowLatencyMode;
    Uint32 bLowLatencyBoost;
    Uint32 minimumIntervalUs;
} SDL_XeLL_SleepParams;

typedef int (*SDL_XeLL_D3D12CreateContext_fn)(void *device, void **out_ctx);
typedef int (*SDL_XeLL_DestroyContext_fn)(void *ctx);
typedef int (*SDL_XeLL_SetSleepMode_fn)(void *ctx, const SDL_XeLL_SleepParams *params);
typedef int (*SDL_XeLL_Sleep_fn)(void *ctx, Uint32 frame_id);
typedef int (*SDL_XeLL_AddMarkerData_fn)(void *ctx, Uint32 frame_id, Uint32 marker_type);

typedef struct SDL_LatencyVendorLibs
{
    bool probed;
    SDL_SharedObject *nvapi_so;
    bool nvapi_initialized;
    SDL_NvAPI_Unload_fn nv_unload;
    SDL_NvAPI_D3D_SetSleepMode_fn nv_set_sleep_mode;
    SDL_NvAPI_D3D_Sleep_fn nv_sleep;
    SDL_NvAPI_D3D_SetLatencyMarker_fn nv_set_marker;

    SDL_SharedObject *xell_so;
    SDL_XeLL_D3D12CreateContext_fn xell_create;
    SDL_XeLL_DestroyContext_fn xell_destroy;
    SDL_XeLL_SetSleepMode_fn xell_set_sleep_mode;
    SDL_XeLL_Sleep_fn xell_sleep;
    SDL_XeLL_AddMarkerData_fn xell_add_marker;
} SDL_LatencyVendorLibs;

typedef struct SDL_LatencyFrameSlot
{
    bool valid;
    bool completed;
    Uint64 frame_id;
    Uint64 input_sample_ns;
    Uint64 sim_start_ns;
    Uint64 sim_end_ns;
    Uint64 render_submit_start_ns;
    Uint64 render_submit_end_ns;
    Uint64 present_start_ns;
    Uint64 present_end_ns;
    Uint64 sleep_duration_ns;
} SDL_LatencyFrameSlot;

typedef struct SDL_LatencyContext
{
    bool in_use;
    SDL_WindowID window_id;
    SDL_LatencyConfig config;
    SDL_LatencyBackend backend;
    void *xell_ctx;

#ifdef SDL_PLATFORM_WINDOWS
    HANDLE waitable_timer;
#endif

    /* Pacing state */
    Uint64 last_frame_deadline_ns;
    Uint64 last_sleep_end_ns;
    Uint64 last_sleep_duration_ns;
    Uint64 pending_sleep_duration_ns;
    double ewma_work_ns;
    Uint64 next_sleep_frame_id;

    /* Per-frame marker ring & telemetry history */
    SDL_LatencyFrameSlot slots[SDL_LATENCY_FRAME_SLOTS];
    SDL_LatencyFrameReport latest_report;
    bool has_latest_report;

    float history_total_ms[SDL_LATENCY_HISTORY_SAMPLES];
    float history_sim_ms[SDL_LATENCY_HISTORY_SAMPLES];
    float history_render_ms[SDL_LATENCY_HISTORY_SAMPLES];
    float history_queue_ms[SDL_LATENCY_HISTORY_SAMPLES];
    float history_present_ms[SDL_LATENCY_HISTORY_SAMPLES];
    float history_input_ms[SDL_LATENCY_HISTORY_SAMPLES];
    Uint32 history_write;
    Uint32 history_count;
    Uint64 total_completed_frames;
} SDL_LatencyContext;

static SDL_SpinLock g_latency_lock = 0;
static SDL_AtomicInt g_latency_in_flight = { 0 };
static SDL_AtomicInt g_vendor_probe_state = { 0 }; /* 0=unprobed, 1=probing, 2=probed */
static SDL_LatencyContext g_latency_contexts[SDL_LATENCY_MAX_CONTEXTS];
static SDL_LatencyVendorLibs g_vendor_libs;
static void *g_marker_hook = NULL;
static SDL_WindowID g_latest_active_window_id = 0;

static void WaitForLatencyQuiescence(void)
{
    while (SDL_GetAtomicInt(&g_latency_in_flight) > 0) {
        SDL_DelayNS(100000ULL);
    }
}

static bool MapMarkerToNVAPI(SDL_LatencyMarker marker, Uint32 *out_nv_marker)
{
    switch (marker) {
    case SDL_LATENCY_MARKER_SIMULATION_START:
        *out_nv_marker = 0u;
        return true;
    case SDL_LATENCY_MARKER_SIMULATION_END:
        *out_nv_marker = 1u;
        return true;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_START:
        *out_nv_marker = 2u;
        return true;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_END:
        *out_nv_marker = 3u;
        return true;
    case SDL_LATENCY_MARKER_PRESENT_START:
        *out_nv_marker = 4u;
        return true;
    case SDL_LATENCY_MARKER_PRESENT_END:
        *out_nv_marker = 5u;
        return true;
    case SDL_LATENCY_MARKER_INPUT_SAMPLE:
        *out_nv_marker = 6u;
        return true;
    /* NVAPI 7 = TRIGGER_FLASH, 8 = PC_LATENCY_PING; OOB markers start at 9 */
    case SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_START:
        *out_nv_marker = 9u;
        return true;
    case SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_END:
        *out_nv_marker = 10u;
        return true;
    case SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_START:
        *out_nv_marker = 11u;
        return true;
    case SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_END:
        *out_nv_marker = 12u;
        return true;
    default:
        return false;
    }
}

static bool MapMarkerToXeLL(SDL_LatencyMarker marker, Uint32 *out_xell_marker)
{
    switch (marker) {
    case SDL_LATENCY_MARKER_SIMULATION_START:
        *out_xell_marker = 0u;
        return true;
    case SDL_LATENCY_MARKER_SIMULATION_END:
        *out_xell_marker = 1u;
        return true;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_START:
        *out_xell_marker = 2u;
        return true;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_END:
        *out_xell_marker = 3u;
        return true;
    case SDL_LATENCY_MARKER_PRESENT_START:
        *out_xell_marker = 4u;
        return true;
    case SDL_LATENCY_MARKER_PRESENT_END:
        *out_xell_marker = 5u;
        return true;
    case SDL_LATENCY_MARKER_INPUT_SAMPLE:
        *out_xell_marker = 6u;
        return true;
    default:
        return false;
    }
}

/* ========================================================================= */
/* Lock-Free 8kHz MPMC Raw Input Ring Buffer (Vyukov Bounded Queue)          */
/* ========================================================================= */

typedef struct SDL_RawInputSlot
{
    SDL_AtomicU32 seq;
    Uint32 pad0;
    SDL_RawInputPacket packet;
} SDL_RawInputSlot;

typedef struct SDL_RawInputRing
{
    Uint32 capacity;
    Uint32 mask;
    Uint64 base_ts_ns;

    Uint8 pad_head[SDL_LATENCY_CACHELINE_BYTES];
    SDL_AtomicU32 write_pos;
    Uint8 pad_tail[SDL_LATENCY_CACHELINE_BYTES];
    SDL_AtomicU32 read_pos;
    Uint8 pad_stats[SDL_LATENCY_CACHELINE_BYTES];
    SDL_AtomicU32 pushed_lo;
    SDL_AtomicU32 pushed_hi;
    SDL_AtomicU32 read_lo;
    SDL_AtomicU32 read_hi;
    SDL_AtomicU32 dropped_lo;
    SDL_AtomicU32 dropped_hi;
    SDL_SpinLock ts_lock;
    Uint64 last_packet_ns;
    Uint32 ewma_dt_us;
    Uint8 pad_slots[SDL_LATENCY_CACHELINE_BYTES];

    SDL_RawInputSlot slots[1]; /* Flexible trailing array of `capacity` slots */
} SDL_RawInputRing;

SDL_AtomicInt SDL_sz_raw_input_ring_enabled = { 0 };
static SDL_AtomicInt g_raw_input_in_flight = { 0 };
static void *g_raw_input_ring = NULL;
static SDL_SpinLock g_raw_input_config_lock = 0;

/* ========================================================================= */
/* Helper Utilities                                                          */
/* ========================================================================= */

static Uint32 NextPowerOfTwo32(Uint32 v)
{
    if (v <= SDL_RAW_INPUT_MIN_CAPACITY) {
        return SDL_RAW_INPUT_MIN_CAPACITY;
    }
    if (v >= SDL_RAW_INPUT_MAX_CAPACITY) {
        return SDL_RAW_INPUT_MAX_CAPACITY;
    }
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    v++;
    return v;
}

static void AtomicInc64(SDL_AtomicU32 *lo, SDL_AtomicU32 *hi)
{
    const Uint32 prev = SDL_AddAtomicU32(lo, 1u);
    if (prev == 0xFFFFFFFFu) {
        SDL_AddAtomicU32(hi, 1u);
    }
}

static Uint64 AtomicLoad64(SDL_AtomicU32 *lo, SDL_AtomicU32 *hi)
{
    const Uint32 h1 = SDL_GetAtomicU32(hi);
    const Uint32 l = SDL_GetAtomicU32(lo);
    const Uint32 h2 = SDL_GetAtomicU32(hi);
    if (h1 != h2) {
        return ((Uint64)h2 << 32) | (Uint64)SDL_GetAtomicU32(lo);
    }
    return ((Uint64)h1 << 32) | (Uint64)l;
}

static float ComputePercentile(const float *samples, Uint32 count, float fraction)
{
    float sorted[SDL_LATENCY_HISTORY_SAMPLES];
    Uint32 i, j;

    if (count == 0) {
        return 0.0f;
    }
    if (count > SDL_LATENCY_HISTORY_SAMPLES) {
        count = SDL_LATENCY_HISTORY_SAMPLES;
    }
    SDL_memcpy(sorted, samples, (size_t)count * sizeof(float));

    /* Insertion sort is tiny and zero-alloc for <= 128 samples */
    for (i = 1; i < count; ++i) {
        const float key = sorted[i];
        j = i;
        while (j > 0 && sorted[j - 1] > key) {
            sorted[j] = sorted[j - 1];
            --j;
        }
        sorted[j] = key;
    }

    Uint32 idx = (Uint32)(fraction * (float)(count - 1) + 0.5f);
    if (idx >= count) {
        idx = count - 1;
    }
    return sorted[idx];
}

/* ========================================================================= */
/* Vendor Low-Latency SDK Dynamic Probing (Zero Hard Dependencies)           */
/* ========================================================================= */

static void EnsureVendorLibrariesProbed(void)
{
    if (SDL_GetAtomicInt(&g_vendor_probe_state) == 2) {
        return;
    }

    if (SDL_CompareAndSwapAtomicInt(&g_vendor_probe_state, 0, 1)) {
        SDL_LatencyVendorLibs tmp;
        SDL_zero(tmp);
        tmp.probed = true;

#ifdef SDL_PLATFORM_WINDOWS
        /* Probe NVIDIA NVAPI (Reflex) dynamically outside spinlocks */
#if defined(_WIN64) || defined(__x86_64__) || defined(_M_X64) || defined(_M_ARM64)
        tmp.nvapi_so = SDL_LoadObject("nvapi64.dll");
#else
        tmp.nvapi_so = SDL_LoadObject("nvapi.dll");
#endif
        if (tmp.nvapi_so) {
            SDL_NvAPI_QueryInterface_fn qi = (SDL_NvAPI_QueryInterface_fn)SDL_LoadFunction(tmp.nvapi_so, "nvapi_QueryInterface");
            if (qi) {
                SDL_NvAPI_Initialize_fn nv_init = (SDL_NvAPI_Initialize_fn)qi(SDL_NVAPI_ID_INITIALIZE);
                tmp.nv_unload = (SDL_NvAPI_Unload_fn)qi(SDL_NVAPI_ID_UNLOAD);
                tmp.nv_set_sleep_mode = (SDL_NvAPI_D3D_SetSleepMode_fn)qi(SDL_NVAPI_ID_D3D_SET_SLEEP_MODE);
                tmp.nv_sleep = (SDL_NvAPI_D3D_Sleep_fn)qi(SDL_NVAPI_ID_D3D_SLEEP);
                tmp.nv_set_marker = (SDL_NvAPI_D3D_SetLatencyMarker_fn)qi(SDL_NVAPI_ID_D3D_SET_LATENCY_MARKER);
                if (nv_init && tmp.nv_set_sleep_mode && tmp.nv_sleep && tmp.nv_set_marker) {
                    if (nv_init() == 0) {
                        tmp.nvapi_initialized = true;
                    }
                }
            }
            if (!tmp.nvapi_initialized) {
                SDL_UnloadObject(tmp.nvapi_so);
                tmp.nvapi_so = NULL;
                tmp.nv_unload = NULL;
                tmp.nv_set_sleep_mode = NULL;
                tmp.nv_sleep = NULL;
                tmp.nv_set_marker = NULL;
            }
        }

        /* Probe Intel XeLL dynamically */
        tmp.xell_so = SDL_LoadObject("libxell.dll");
        if (tmp.xell_so) {
            tmp.xell_create = (SDL_XeLL_D3D12CreateContext_fn)SDL_LoadFunction(tmp.xell_so, "xellD3D12CreateContext");
            tmp.xell_destroy = (SDL_XeLL_DestroyContext_fn)SDL_LoadFunction(tmp.xell_so, "xellDestroyContext");
            tmp.xell_set_sleep_mode = (SDL_XeLL_SetSleepMode_fn)SDL_LoadFunction(tmp.xell_so, "xellSetSleepMode");
            tmp.xell_sleep = (SDL_XeLL_Sleep_fn)SDL_LoadFunction(tmp.xell_so, "xellSleep");
            tmp.xell_add_marker = (SDL_XeLL_AddMarkerData_fn)SDL_LoadFunction(tmp.xell_so, "xellAddMarkerData");
            if (!tmp.xell_create || !tmp.xell_set_sleep_mode || !tmp.xell_sleep) {
                SDL_UnloadObject(tmp.xell_so);
                tmp.xell_so = NULL;
                tmp.xell_create = NULL;
                tmp.xell_destroy = NULL;
                tmp.xell_set_sleep_mode = NULL;
                tmp.xell_sleep = NULL;
                tmp.xell_add_marker = NULL;
            }
        }
        /* Note: AMD AGS agsDriverExtensionsDX12_AntiLag2Update requires an AGSContext*
         * created via agsInitialize/agsDriverExtensionsDX12_CreateDevice rather than an
         * externally owned ID3D12Device*; do not invoke it with native_device. */
#elif defined(SDL_PLATFORM_LINUX)
        /* Probe Intel XeLL shared library on Linux if present */
        tmp.xell_so = SDL_LoadObject("libxell.so");
        if (tmp.xell_so) {
            tmp.xell_create = (SDL_XeLL_D3D12CreateContext_fn)SDL_LoadFunction(tmp.xell_so, "xellD3D12CreateContext");
            tmp.xell_destroy = (SDL_XeLL_DestroyContext_fn)SDL_LoadFunction(tmp.xell_so, "xellDestroyContext");
            tmp.xell_set_sleep_mode = (SDL_XeLL_SetSleepMode_fn)SDL_LoadFunction(tmp.xell_so, "xellSetSleepMode");
            tmp.xell_sleep = (SDL_XeLL_Sleep_fn)SDL_LoadFunction(tmp.xell_so, "xellSleep");
            tmp.xell_add_marker = (SDL_XeLL_AddMarkerData_fn)SDL_LoadFunction(tmp.xell_so, "xellAddMarkerData");
            if (!tmp.xell_create || !tmp.xell_set_sleep_mode || !tmp.xell_sleep) {
                SDL_UnloadObject(tmp.xell_so);
                tmp.xell_so = NULL;
                tmp.xell_create = NULL;
                tmp.xell_destroy = NULL;
                tmp.xell_set_sleep_mode = NULL;
                tmp.xell_sleep = NULL;
                tmp.xell_add_marker = NULL;
            }
        }
#endif

        SDL_LockSpinlock(&g_latency_lock);
        g_vendor_libs = tmp;
        SDL_UnlockSpinlock(&g_latency_lock);
        SDL_SetAtomicInt(&g_vendor_probe_state, 2);
    } else {
        while (SDL_GetAtomicInt(&g_vendor_probe_state) == 1) {
            SDL_DelayNS(100000ULL);
        }
    }
}

static void UnloadVendorLibrariesDetached(SDL_LatencyVendorLibs *libs)
{
    if (libs->nvapi_initialized && libs->nv_unload) {
        libs->nv_unload();
    }
    if (libs->nvapi_so) {
        SDL_UnloadObject(libs->nvapi_so);
    }
    if (libs->xell_so) {
        SDL_UnloadObject(libs->xell_so);
    }
    SDL_zerop(libs);
}

/* ========================================================================= */
/* Per-Window Latency Context Management                                     */
/* ========================================================================= */

typedef struct DetachedLatencyResources
{
    void *xell_ctx;
    SDL_XeLL_DestroyContext_fn xell_destroy;
#ifdef SDL_PLATFORM_WINDOWS
    HANDLE waitable_timer;
#endif
} DetachedLatencyResources;

static void DetachContextResourcesLocked(SDL_LatencyContext *ctx, DetachedLatencyResources *out)
{
    out->xell_ctx = ctx->xell_ctx;
    out->xell_destroy = g_vendor_libs.xell_destroy;
    ctx->xell_ctx = NULL;
#ifdef SDL_PLATFORM_WINDOWS
    out->waitable_timer = ctx->waitable_timer;
    ctx->waitable_timer = NULL;
#endif
}

static void DestroyDetachedResources(const DetachedLatencyResources *res)
{
    const bool has_any = (res->xell_ctx != NULL)
#ifdef SDL_PLATFORM_WINDOWS
                         || (res->waitable_timer != NULL)
#endif
        ;
    if (!has_any) {
        return;
    }
    WaitForLatencyQuiescence();
    if (res->xell_ctx && res->xell_destroy) {
        res->xell_destroy(res->xell_ctx);
    }
#ifdef SDL_PLATFORM_WINDOWS
    if (res->waitable_timer) {
        CloseHandle(res->waitable_timer);
    }
#endif
}

static SDL_WindowID ResolveWindowID(SDL_Window *window)
{
    if (!window) {
        return 0;
    }
    return SDL_GetWindowID(window);
}

static SDL_LatencyContext *FindOrCreateContextLocked(SDL_WindowID window_id, bool create)
{
    if (window_id == 0) {
        SDL_LatencyContext *def = &g_latency_contexts[0];
        if (!def->in_use && create) {
            SDL_zerop(def);
            def->in_use = true;
            def->window_id = 0;
        }
        return def->in_use ? def : NULL;
    }

    int free_slot = -1;
    for (int i = 1; i < SDL_LATENCY_MAX_CONTEXTS; ++i) {
        if (g_latency_contexts[i].in_use && g_latency_contexts[i].window_id == window_id) {
            return &g_latency_contexts[i];
        }
        if (!g_latency_contexts[i].in_use && free_slot < 0) {
            free_slot = i;
        }
    }

    if (!create || free_slot < 0) {
        return NULL;
    }

    SDL_LatencyContext *ctx = &g_latency_contexts[free_slot];
    SDL_zerop(ctx);
    ctx->in_use = true;
    ctx->window_id = window_id;
    return ctx;
}

static Uint64 ComputeTargetIntervalNS(SDL_Window *window, const SDL_LatencyConfig *cfg)
{
    Uint64 interval_ns = 0;
    if (cfg->target_interval_us > 0) {
        interval_ns = (Uint64)cfg->target_interval_us * 1000ULL;
    } else if (window) {
        SDL_DisplayID display_id = SDL_GetDisplayForWindow(window);
        if (display_id) {
            const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display_id);
            if (mode && mode->refresh_rate > 1.0f) {
                interval_ns = (Uint64)(1000000000.0 / (double)mode->refresh_rate);
            }
        }
    }

    if (interval_ns > 0 && cfg->enable_vrr_headroom) {
        /* Target ~97% of max refresh interval (3% VRR headroom) to stay cleanly inside VRR window */
        interval_ns = (interval_ns * 97ULL) / 100ULL;
    }
    return interval_ns;
}

/* ========================================================================= */
/* Public Latency Frame-Pacing API                                           */
/* ========================================================================= */

bool SDL_SetWindowLatencyConfig(SDL_Window *window, const SDL_LatencyConfig *config)
{
    if (!config) {
        return SDL_InvalidParamError("config");
    }
    if (config->mode < SDL_LATENCY_MODE_OFF || config->mode > SDL_LATENCY_MODE_ON_BOOST) {
        return SDL_InvalidParamError("config->mode");
    }

    const SDL_WindowID window_id = ResolveWindowID(window);

    /* Probe vendor DLLs outside g_latency_lock so dynamic loading never stalls the spinlock */
    if (config->mode != SDL_LATENCY_MODE_OFF && config->prefer_vendor_sdk && config->native_device) {
        EnsureVendorLibrariesProbed();
    }

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, true);
    if (!ctx) {
        SDL_UnlockSpinlock(&g_latency_lock);
        return SDL_SetError("Maximum number of SDL_Window latency contexts (%d) exceeded", SDL_LATENCY_MAX_CONTEXTS);
    }

    const SDL_LatencyBackend prev_backend = ctx->backend;
    void *prev_native_device = ctx->config.native_device;

    /* Detach previous XeLL context so it can be destroyed safely after in-flight quiescence */
    DetachedLatencyResources detached;
    SDL_zero(detached);
    detached.xell_ctx = ctx->xell_ctx;
    detached.xell_destroy = g_vendor_libs.xell_destroy;
    ctx->xell_ctx = NULL;

    ctx->config = *config;
    g_latest_active_window_id = window_id;

    if (config->mode == SDL_LATENCY_MODE_OFF) {
        SDL_NvAPI_D3D_SetSleepMode_fn nv_disable =
            (prev_backend == SDL_LATENCY_BACKEND_NVIDIA_REFLEX && prev_native_device && g_vendor_libs.nvapi_initialized)
                ? g_vendor_libs.nv_set_sleep_mode
                : NULL;
        ctx->backend = SDL_LATENCY_BACKEND_NONE;
        if (nv_disable) {
            SDL_AddAtomicInt(&g_latency_in_flight, 1);
        }
        SDL_UnlockSpinlock(&g_latency_lock);
        if (nv_disable) {
            SDL_NV_SET_SLEEP_MODE_PARAMS_V1 off_params;
            SDL_zero(off_params);
            off_params.version = (Uint32)(sizeof(off_params) | (1u << 16));
            off_params.bLowLatencyMode = 0u;
            off_params.bLowLatencyBoost = 0u;
            nv_disable(prev_native_device, &off_params);
            SDL_AddAtomicInt(&g_latency_in_flight, -1);
        }
        DestroyDetachedResources(&detached);
        return true;
    }

    ctx->backend = SDL_LATENCY_BACKEND_GENERIC;

    if (config->prefer_vendor_sdk && config->native_device) {
        /* 1. Try NVIDIA Reflex (NVAPI D3D12) */
        if (g_vendor_libs.nvapi_initialized && g_vendor_libs.nv_set_sleep_mode) {
            SDL_NV_SET_SLEEP_MODE_PARAMS_V1 params;
            SDL_zero(params);
            params.version = (Uint32)(sizeof(params) | (1u << 16));
            params.bLowLatencyMode = 1u;
            params.bLowLatencyBoost = (config->mode == SDL_LATENCY_MODE_ON_BOOST) ? 1u : 0u;
            params.minimumIntervalUs = config->target_interval_us;
            params.bUseMarkersToOptimize = 1u;
            if (g_vendor_libs.nv_set_sleep_mode(config->native_device, &params) == 0) {
                ctx->backend = SDL_LATENCY_BACKEND_NVIDIA_REFLEX;
            }
        }

        /* 2. Try Intel XeLL */
        if (ctx->backend == SDL_LATENCY_BACKEND_GENERIC && g_vendor_libs.xell_create && g_vendor_libs.xell_set_sleep_mode) {
            void *xell_ctx = NULL;
            if (g_vendor_libs.xell_create(config->native_device, &xell_ctx) == 0 && xell_ctx) {
                SDL_XeLL_SleepParams sp;
                sp.bLowLatencyMode = 1u;
                sp.bLowLatencyBoost = (config->mode == SDL_LATENCY_MODE_ON_BOOST) ? 1u : 0u;
                sp.minimumIntervalUs = config->target_interval_us;
                if (g_vendor_libs.xell_set_sleep_mode(xell_ctx, &sp) == 0) {
                    ctx->xell_ctx = xell_ctx;
                    ctx->backend = SDL_LATENCY_BACKEND_INTEL_XELL;
                } else if (g_vendor_libs.xell_destroy) {
                    g_vendor_libs.xell_destroy(xell_ctx);
                }
            }
        }
    }

#ifdef SDL_PLATFORM_WINDOWS
    if (!ctx->waitable_timer) {
        ctx->waitable_timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!ctx->waitable_timer) {
            ctx->waitable_timer = CreateWaitableTimerW(NULL, FALSE, NULL);
        }
    }
#endif

    SDL_UnlockSpinlock(&g_latency_lock);
    DestroyDetachedResources(&detached);
    return true;
}

bool SDL_GetWindowLatencyConfig(SDL_Window *window, SDL_LatencyConfig *config)
{
    if (!config) {
        return SDL_InvalidParamError("config");
    }

    const SDL_WindowID window_id = ResolveWindowID(window);

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, false);
    if (ctx) {
        *config = ctx->config;
    } else {
        SDL_zerop(config);
    }
    SDL_UnlockSpinlock(&g_latency_lock);
    return true;
}

SDL_LatencyBackend SDL_GetWindowLatencyBackend(SDL_Window *window)
{
    const SDL_WindowID window_id = ResolveWindowID(window);
    SDL_LatencyBackend backend = SDL_LATENCY_BACKEND_NONE;

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, false);
    if (ctx) {
        backend = ctx->backend;
    }
    SDL_UnlockSpinlock(&g_latency_lock);
    return backend;
}

bool SDL_WaitLatencySleep(SDL_Window *window)
{
    const SDL_WindowID window_id = ResolveWindowID(window);
    SDL_LatencyConfig cfg;
    SDL_LatencyBackend backend = SDL_LATENCY_BACKEND_NONE;
    void *xell_ctx = NULL;
    Uint64 last_deadline = 0;
    double ewma_work_ns = 0.0;
    Uint64 frame_seq = 0;
#ifdef SDL_PLATFORM_WINDOWS
    HANDLE timer_handle = NULL;
#endif

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, false);
    if (!ctx || ctx->config.mode == SDL_LATENCY_MODE_OFF || ctx->backend == SDL_LATENCY_BACKEND_NONE) {
        SDL_UnlockSpinlock(&g_latency_lock);
        return true;
    }
    cfg = ctx->config;
    backend = ctx->backend;
    xell_ctx = ctx->xell_ctx;
    SDL_NvAPI_D3D_Sleep_fn nv_sleep = g_vendor_libs.nv_sleep;
    SDL_XeLL_Sleep_fn xell_sleep = g_vendor_libs.xell_sleep;
    last_deadline = ctx->last_frame_deadline_ns;
    ewma_work_ns = ctx->ewma_work_ns;
    frame_seq = ++ctx->next_sleep_frame_id;
#ifdef SDL_PLATFORM_WINDOWS
    timer_handle = ctx->waitable_timer;
#endif
    SDL_AddAtomicInt(&g_latency_in_flight, 1);
    SDL_UnlockSpinlock(&g_latency_lock);

    const Uint64 sleep_start_ns = SDL_GetTicksNS();

    if (backend == SDL_LATENCY_BACKEND_NVIDIA_REFLEX && nv_sleep && cfg.native_device) {
        nv_sleep(cfg.native_device);
    } else if (backend == SDL_LATENCY_BACKEND_INTEL_XELL && xell_sleep && xell_ctx) {
        xell_sleep(xell_ctx, (Uint32)frame_seq);
    } else {
        /* Universal OS VRR-aware just-in-time pacing fallback */
        const Uint64 target_interval_ns = ComputeTargetIntervalNS(window, &cfg);
        if (target_interval_ns > 0) {
            Uint64 next_deadline = (last_deadline > 0) ? (last_deadline + target_interval_ns) : (sleep_start_ns + target_interval_ns);
            /* If we already missed the deadline by > 1 frame, re-anchor to avoid catch-up bursts */
            if (next_deadline <= sleep_start_ns) {
                next_deadline = sleep_start_ns;
            } else {
                /* Adaptive just-in-time wake: wake slightly early by a small safety margin when EWMA work approaches budget */
                Uint64 remaining_ns = next_deadline - sleep_start_ns;
                const Uint64 work_ns = (ewma_work_ns > 0.0) ? (Uint64)ewma_work_ns : 0ULL;
                if (work_ns > 0 && work_ns < target_interval_ns) {
                    const Uint64 max_jit_sleep = target_interval_ns - work_ns;
                    if (remaining_ns > max_jit_sleep) {
                        remaining_ns = max_jit_sleep;
                        next_deadline = sleep_start_ns + remaining_ns;
                    }
                }

#ifdef SDL_PLATFORM_WINDOWS
                /* Use high-resolution waitable timer for bulk sleep (> 1.5 ms), then SDL_DelayPrecise for sub-ms finish */
                if (timer_handle && remaining_ns > 1500000ULL) {
                    const Uint64 coarse_ns = remaining_ns - 500000ULL;
                    LARGE_INTEGER due_time;
                    due_time.QuadPart = -(LONGLONG)(coarse_ns / 100ULL);
                    if (SetWaitableTimer(timer_handle, &due_time, 0, NULL, NULL, FALSE)) {
                        WaitForSingleObject(timer_handle, INFINITE);
                    }
                }
#endif
                const Uint64 after_coarse = SDL_GetTicksNS();
                if (next_deadline > after_coarse) {
                    SDL_DelayPrecise(next_deadline - after_coarse);
                }
            }

            SDL_AddAtomicInt(&g_latency_in_flight, -1);
            const Uint64 sleep_end_ns = SDL_GetTicksNS();
            SDL_LockSpinlock(&g_latency_lock);
            ctx = FindOrCreateContextLocked(window_id, false);
            if (ctx) {
                ctx->last_frame_deadline_ns = (sleep_end_ns > next_deadline) ? sleep_end_ns : next_deadline;
                ctx->last_sleep_end_ns = sleep_end_ns;
                ctx->last_sleep_duration_ns = sleep_end_ns - sleep_start_ns;
                ctx->pending_sleep_duration_ns = ctx->last_sleep_duration_ns;
            }
            SDL_UnlockSpinlock(&g_latency_lock);
            return true;
        }
    }

    SDL_AddAtomicInt(&g_latency_in_flight, -1);
    const Uint64 sleep_end_ns = SDL_GetTicksNS();
    SDL_LockSpinlock(&g_latency_lock);
    ctx = FindOrCreateContextLocked(window_id, false);
    if (ctx) {
        ctx->last_sleep_end_ns = sleep_end_ns;
        ctx->last_sleep_duration_ns = sleep_end_ns - sleep_start_ns;
        ctx->pending_sleep_duration_ns = ctx->last_sleep_duration_ns;
    }
    SDL_UnlockSpinlock(&g_latency_lock);
    return true;
}

static void FinalizeFrameReportLocked(SDL_LatencyContext *ctx, SDL_LatencyFrameSlot *slot)
{
    SDL_LatencyFrameReport rep;
    SDL_zero(rep);
    rep.frame_id = slot->frame_id;
    rep.input_sample_ns = slot->input_sample_ns;
    rep.sim_start_ns = slot->sim_start_ns;
    rep.sim_end_ns = slot->sim_end_ns;
    rep.render_submit_start_ns = slot->render_submit_start_ns;
    rep.render_submit_end_ns = slot->render_submit_end_ns;
    rep.present_start_ns = slot->present_start_ns;
    rep.present_end_ns = slot->present_end_ns;
    rep.sleep_duration_ns = slot->sleep_duration_ns;

    if (slot->sim_end_ns >= slot->sim_start_ns && slot->sim_start_ns > 0) {
        rep.sim_ms = (float)(slot->sim_end_ns - slot->sim_start_ns) * 1e-6f;
    }
    if (slot->render_submit_end_ns >= slot->render_submit_start_ns && slot->render_submit_start_ns > 0) {
        rep.render_submit_ms = (float)(slot->render_submit_end_ns - slot->render_submit_start_ns) * 1e-6f;
    }
    if (slot->present_start_ns >= slot->render_submit_end_ns && slot->render_submit_end_ns > 0) {
        rep.queue_ms = (float)(slot->present_start_ns - slot->render_submit_end_ns) * 1e-6f;
    }
    if (slot->present_end_ns >= slot->present_start_ns && slot->present_start_ns > 0) {
        rep.present_ms = (float)(slot->present_end_ns - slot->present_start_ns) * 1e-6f;
    }

    const Uint64 cpu_anchor = (slot->sim_start_ns > 0) ? slot->sim_start_ns
                                                       : ((slot->render_submit_start_ns > 0) ? slot->render_submit_start_ns : slot->present_start_ns);
    if (slot->present_end_ns >= cpu_anchor && cpu_anchor > 0) {
        rep.total_cpu_to_present_ms = (float)(slot->present_end_ns - cpu_anchor) * 1e-6f;
    }

    const Uint64 input_anchor = (slot->input_sample_ns > 0) ? slot->input_sample_ns : cpu_anchor;
    if (slot->present_end_ns >= input_anchor && input_anchor > 0) {
        rep.input_to_present_ms = (float)(slot->present_end_ns - input_anchor) * 1e-6f;
    }

    /* Update EWMA CPU work estimate (sim + render submit) for just-in-time sleep pacing */
    const double work_ns = (double)(rep.sim_ms + rep.render_submit_ms) * 1e6;
    if (work_ns > 0.0) {
        if (ctx->ewma_work_ns <= 0.0) {
            ctx->ewma_work_ns = work_ns;
        } else {
            ctx->ewma_work_ns = ctx->ewma_work_ns * 0.85 + work_ns * 0.15;
        }
    }

    const Uint32 idx = ctx->history_write;
    ctx->history_total_ms[idx] = rep.total_cpu_to_present_ms;
    ctx->history_sim_ms[idx] = rep.sim_ms;
    ctx->history_render_ms[idx] = rep.render_submit_ms;
    ctx->history_queue_ms[idx] = rep.queue_ms;
    ctx->history_present_ms[idx] = rep.present_ms;
    ctx->history_input_ms[idx] = rep.input_to_present_ms;
    ctx->history_write = (idx + 1u) % SDL_LATENCY_HISTORY_SAMPLES;
    if (ctx->history_count < SDL_LATENCY_HISTORY_SAMPLES) {
        ctx->history_count++;
    }

    ctx->latest_report = rep;
    ctx->has_latest_report = true;
    ctx->total_completed_frames++;
    slot->completed = true;
}

bool SDL_MarkLatencyEvent(SDL_Window *window, SDL_LatencyMarker marker, Uint64 frame_id)
{
    if (marker < SDL_LATENCY_MARKER_SIMULATION_START || marker > SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_END) {
        return SDL_InvalidParamError("marker");
    }

    const Uint64 now_ns = SDL_GetTicksNS();
    const SDL_WindowID window_id = ResolveWindowID(window);
    SDL_LatencyBackend backend = SDL_LATENCY_BACKEND_NONE;
    void *native_device = NULL;
    void *xell_ctx = NULL;

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, true);
    if (!ctx) {
        SDL_UnlockSpinlock(&g_latency_lock);
        return SDL_SetError("Maximum number of SDL_Window latency contexts exceeded");
    }

    g_latest_active_window_id = window_id;
    backend = ctx->backend;
    native_device = ctx->config.native_device;
    xell_ctx = ctx->xell_ctx;
    SDL_NvAPI_D3D_SetLatencyMarker_fn nv_set_marker = g_vendor_libs.nv_set_marker;
    SDL_XeLL_AddMarkerData_fn xell_add_marker = g_vendor_libs.xell_add_marker;

    SDL_LatencyFrameSlot *slot = &ctx->slots[frame_id % SDL_LATENCY_FRAME_SLOTS];
    if (!slot->valid || slot->frame_id != frame_id) {
        SDL_zerop(slot);
        slot->valid = true;
        slot->frame_id = frame_id;
        slot->sleep_duration_ns = ctx->pending_sleep_duration_ns;
        ctx->pending_sleep_duration_ns = 0;
    }

    switch (marker) {
    case SDL_LATENCY_MARKER_INPUT_SAMPLE:
        slot->input_sample_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_SIMULATION_START:
        slot->sim_start_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_SIMULATION_END:
        slot->sim_end_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_START:
    case SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_START:
        slot->render_submit_start_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_RENDERSUBMIT_END:
    case SDL_LATENCY_MARKER_OUT_OF_BAND_RENDERSUBMIT_END:
        slot->render_submit_end_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_PRESENT_START:
    case SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_START:
        slot->present_start_ns = now_ns;
        break;
    case SDL_LATENCY_MARKER_PRESENT_END:
    case SDL_LATENCY_MARKER_OUT_OF_BAND_PRESENT_END:
        slot->present_end_ns = now_ns;
        if (!slot->completed) {
            FinalizeFrameReportLocked(ctx, slot);
        }
        break;
    default:
        break;
    }

    const bool has_vendor_forward =
        (backend == SDL_LATENCY_BACKEND_NVIDIA_REFLEX && nv_set_marker && native_device) ||
        (backend == SDL_LATENCY_BACKEND_INTEL_XELL && xell_add_marker && xell_ctx);
    if (has_vendor_forward) {
        SDL_AddAtomicInt(&g_latency_in_flight, 1);
    }
    SDL_UnlockSpinlock(&g_latency_lock);

    /* Forward to active vendor backend outside spinlock with exact vendor marker mapping */
    if (has_vendor_forward) {
        if (backend == SDL_LATENCY_BACKEND_NVIDIA_REFLEX && nv_set_marker && native_device) {
            Uint32 nv_marker = 0;
            if (MapMarkerToNVAPI(marker, &nv_marker)) {
                SDL_NV_LATENCY_MARKER_PARAMS_V1 mp;
                SDL_zero(mp);
                mp.version = (Uint32)(sizeof(mp) | (1u << 16));
                mp.frameID = frame_id;
                mp.markerType = nv_marker;
                nv_set_marker(native_device, &mp);
            }
        } else if (backend == SDL_LATENCY_BACKEND_INTEL_XELL && xell_add_marker && xell_ctx) {
            Uint32 xell_marker = 0;
            if (MapMarkerToXeLL(marker, &xell_marker)) {
                xell_add_marker(xell_ctx, (Uint32)frame_id, xell_marker);
            }
        }
        SDL_AddAtomicInt(&g_latency_in_flight, -1);
    }

    /* Optional internal telemetry subscriber (e.g., SDL-SZ X-Ray trace exporter) */
    SDL_LatencyMarkerHook hook = (SDL_LatencyMarkerHook)SDL_GetAtomicPointer(&g_marker_hook);
    if (hook) {
        hook(window_id, marker, frame_id, now_ns);
    }

    return true;
}

bool SDL_GetWindowLatencyReport(SDL_Window *window, SDL_LatencyFrameReport *report)
{
    if (!report) {
        return SDL_InvalidParamError("report");
    }

    const SDL_WindowID window_id = ResolveWindowID(window);
    bool found = false;

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, false);
    if (ctx && ctx->has_latest_report) {
        *report = ctx->latest_report;
        found = true;
    } else {
        SDL_zerop(report);
    }
    SDL_UnlockSpinlock(&g_latency_lock);
    return found;
}

static void FillLatencyStatsLocked(const SDL_LatencyContext *ctx, SDL_LatencyStats *stats)
{
    SDL_zerop(stats);
    if (!ctx) {
        return;
    }
    stats->active_backend = ctx->backend;
    stats->active_mode = ctx->config.mode;
    stats->total_frames = ctx->total_completed_frames;
    stats->last_frame_id = ctx->has_latest_report ? ctx->latest_report.frame_id : 0;
    stats->last_sleep_ns = ctx->last_sleep_duration_ns;

    const Uint32 n = ctx->history_count;
    if (n > 0) {
        double sum_sim = 0.0, sum_ren = 0.0, sum_q = 0.0, sum_pres = 0.0, sum_tot = 0.0, sum_in = 0.0;
        for (Uint32 i = 0; i < n; ++i) {
            sum_sim += ctx->history_sim_ms[i];
            sum_ren += ctx->history_render_ms[i];
            sum_q += ctx->history_queue_ms[i];
            sum_pres += ctx->history_present_ms[i];
            sum_tot += ctx->history_total_ms[i];
            sum_in += ctx->history_input_ms[i];
        }
        const double inv = 1.0 / (double)n;
        stats->avg_sim_ms = (float)(sum_sim * inv);
        stats->avg_render_ms = (float)(sum_ren * inv);
        stats->avg_queue_ms = (float)(sum_q * inv);
        stats->avg_present_ms = (float)(sum_pres * inv);
        stats->avg_total_ms = (float)(sum_tot * inv);
        stats->avg_input_to_present_ms = (float)(sum_in * inv);
        stats->p95_total_ms = ComputePercentile(ctx->history_total_ms, n, 0.95f);
        stats->p99_total_ms = ComputePercentile(ctx->history_total_ms, n, 0.99f);
    }
}

bool SDL_GetWindowLatencyStats(SDL_Window *window, SDL_LatencyStats *stats)
{
    if (!stats) {
        return SDL_InvalidParamError("stats");
    }

    const SDL_WindowID window_id = ResolveWindowID(window);

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(window_id, false);
    FillLatencyStatsLocked(ctx, stats);
    SDL_UnlockSpinlock(&g_latency_lock);
    return true;
}

bool SDL_LatencyGetLatestGlobalStats(SDL_LatencyStats *stats)
{
    if (!stats) {
        return false;
    }

    SDL_LockSpinlock(&g_latency_lock);
    SDL_LatencyContext *ctx = FindOrCreateContextLocked(g_latest_active_window_id, false);
    if (!ctx || ctx->total_completed_frames == 0) {
        ctx = FindOrCreateContextLocked(0, false);
    }
    FillLatencyStatsLocked(ctx, stats);
    const bool has_data = (ctx != NULL && ctx->total_completed_frames > 0);
    SDL_UnlockSpinlock(&g_latency_lock);
    return has_data;
}

void SDL_LatencySetMarkerHook(SDL_LatencyMarkerHook hook)
{
    SDL_SetAtomicPointer(&g_marker_hook, (void *)hook);
}

/* ========================================================================= */
/* Lock-Free 8kHz High-Frequency Raw Input Ring Buffer                       */
/* ========================================================================= */

static void WaitForRawInputQuiescence(void)
{
    while (SDL_GetAtomicInt(&g_raw_input_in_flight) > 0) {
        SDL_CPUPauseInstruction();
    }
}

bool SDL_SetRawInputHistoryEnabled(bool enabled, Uint32 capacity)
{
    SDL_LockSpinlock(&g_raw_input_config_lock);

    /* Detach old ring pointer and disable BEFORE waiting for quiescence so no new reader sees old_ring */
    SDL_SetAtomicInt(&SDL_sz_raw_input_ring_enabled, 0);
    SDL_RawInputRing *old_ring = (SDL_RawInputRing *)SDL_SetAtomicPointer(&g_raw_input_ring, NULL);
    WaitForRawInputQuiescence();
    if (old_ring) {
        SDL_free(old_ring);
    }

    if (!enabled) {
        SDL_UnlockSpinlock(&g_raw_input_config_lock);
        return true;
    }

    const Uint32 cap = NextPowerOfTwo32(capacity ? capacity : SDL_RAW_INPUT_DEFAULT_CAPACITY);
    const size_t alloc_size = sizeof(SDL_RawInputRing) + (size_t)(cap - 1u) * sizeof(SDL_RawInputSlot);
    SDL_RawInputRing *ring = (SDL_RawInputRing *)SDL_calloc(1, alloc_size);
    if (!ring) {
        SDL_UnlockSpinlock(&g_raw_input_config_lock);
        return SDL_OutOfMemory();
    }

    ring->capacity = cap;
    ring->mask = cap - 1u;
    ring->base_ts_ns = SDL_GetTicksNS();
    for (Uint32 i = 0; i < cap; ++i) {
        SDL_SetAtomicU32(&ring->slots[i].seq, i);
    }

    SDL_SetAtomicPointer(&g_raw_input_ring, ring);
    SDL_SetAtomicInt(&SDL_sz_raw_input_ring_enabled, 1);

    SDL_UnlockSpinlock(&g_raw_input_config_lock);
    return true;
}

bool SDL_IsRawInputHistoryEnabled(void)
{
    return SDL_GetAtomicInt(&SDL_sz_raw_input_ring_enabled) != 0;
}

static bool EnqueueRawInputLockedFree(SDL_RawInputRing *ring, const SDL_RawInputPacket *src)
{
    Uint32 pos = SDL_GetAtomicU32(&ring->write_pos);
    for (;;) {
        SDL_RawInputSlot *slot = &ring->slots[pos & ring->mask];
        const Uint32 seq = SDL_GetAtomicU32(&slot->seq);
        const Uint32 udiff = seq - pos;
        if (udiff == 0u) {
            if (SDL_CompareAndSwapAtomicU32(&ring->write_pos, pos, pos + 1u)) {
                SDL_RawInputPacket pkt = *src;
                if (pkt.timestamp_ns == 0) {
                    pkt.timestamp_ns = SDL_GetTicksNS();
                }
                pkt.sequence = (Uint64)pos + 1ULL;
                slot->packet = pkt;
                SDL_SetAtomicU32(&slot->seq, pos + 1u);

                AtomicInc64(&ring->pushed_lo, &ring->pushed_hi);

                /* Update 64-bit monotonic timestamp and inter-packet delta without blocking the hot path */
                if (SDL_TryLockSpinlock(&ring->ts_lock)) {
                    if (pkt.timestamp_ns > ring->last_packet_ns) {
                        if (ring->last_packet_ns > 0) {
                            const Uint64 dt_us64 = (pkt.timestamp_ns - ring->last_packet_ns) / 1000ULL;
                            if (dt_us64 > 0ULL && dt_us64 < 1000000ULL) {
                                const Uint32 dt_us = (Uint32)dt_us64;
                                const Uint32 prev_ewma = ring->ewma_dt_us;
                                const Uint32 next_ewma = (prev_ewma == 0u) ? dt_us : ((prev_ewma * 7u + dt_us) / 8u);
                                ring->ewma_dt_us = next_ewma > 0u ? next_ewma : 1u;
                            }
                        }
                        ring->last_packet_ns = pkt.timestamp_ns;
                    }
                    SDL_UnlockSpinlock(&ring->ts_lock);
                }
                return true;
            }
        } else if (udiff >= 0x80000000u) {
            /* Ring is full — drop packet cleanly without blocking the raw input thread */
            AtomicInc64(&ring->dropped_lo, &ring->dropped_hi);
            return false;
        } else {
            pos = SDL_GetAtomicU32(&ring->write_pos);
        }
    }
}

bool SDL_PushRawInputPacket(const SDL_RawInputPacket *packet)
{
    if (!packet || packet->type == SDL_RAW_INPUT_NONE) {
        return false;
    }
    if (!SDL_LatencyRawInputActive()) {
        return false;
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, 1);
    if (!SDL_LatencyRawInputActive()) {
        SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
        return false;
    }

    SDL_RawInputRing *ring = (SDL_RawInputRing *)SDL_GetAtomicPointer(&g_raw_input_ring);
    bool pushed = false;
    if (ring) {
        pushed = EnqueueRawInputLockedFree(ring, packet);
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
    return pushed;
}

static bool DequeueRawInputLockFree(SDL_RawInputRing *ring, SDL_RawInputPacket *out)
{
    Uint32 pos = SDL_GetAtomicU32(&ring->read_pos);
    for (;;) {
        SDL_RawInputSlot *slot = &ring->slots[pos & ring->mask];
        const Uint32 seq = SDL_GetAtomicU32(&slot->seq);
        const Uint32 udiff = seq - (pos + 1u);
        if (udiff == 0u) {
            if (SDL_CompareAndSwapAtomicU32(&ring->read_pos, pos, pos + 1u)) {
                if (out) {
                    *out = slot->packet;
                }
                SDL_SetAtomicU32(&slot->seq, pos + ring->mask + 1u);
                AtomicInc64(&ring->read_lo, &ring->read_hi);
                return true;
            }
        } else if (udiff >= 0x80000000u) {
            return false;
        } else {
            pos = SDL_GetAtomicU32(&ring->read_pos);
        }
    }
}

Uint32 SDL_ReadRawInputHistory(SDL_RawInputPacket *out_packets, Uint32 max_packets)
{
    if (max_packets == 0 || !out_packets) {
        return 0;
    }
    if (!SDL_LatencyRawInputActive()) {
        return 0;
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, 1);
    if (!SDL_LatencyRawInputActive()) {
        SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
        return 0;
    }

    SDL_RawInputRing *ring = (SDL_RawInputRing *)SDL_GetAtomicPointer(&g_raw_input_ring);
    Uint32 count = 0;
    if (ring) {
        while (count < max_packets) {
            if (!DequeueRawInputLockFree(ring, &out_packets[count])) {
                break;
            }
            count++;
        }
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
    return count;
}

void SDL_FlushRawInputHistory(void)
{
    if (!SDL_LatencyRawInputActive()) {
        return;
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, 1);
    if (SDL_LatencyRawInputActive()) {
        SDL_RawInputRing *ring = (SDL_RawInputRing *)SDL_GetAtomicPointer(&g_raw_input_ring);
        if (ring) {
            Uint32 budget = ring->capacity;
            while (budget-- > 0 && DequeueRawInputLockFree(ring, NULL)) {
            }
        }
    }
    SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
}

bool SDL_GetRawInputHistoryStats(SDL_RawInputStats *stats)
{
    if (!stats) {
        return SDL_InvalidParamError("stats");
    }
    SDL_zerop(stats);

    if (!SDL_LatencyRawInputActive()) {
        return true;
    }

    SDL_AddAtomicInt(&g_raw_input_in_flight, 1);
    if (SDL_LatencyRawInputActive()) {
        SDL_RawInputRing *ring = (SDL_RawInputRing *)SDL_GetAtomicPointer(&g_raw_input_ring);
        if (ring) {
            stats->enabled = true;
            stats->capacity = ring->capacity;
            const Uint32 w = SDL_GetAtomicU32(&ring->write_pos);
            const Uint32 r = SDL_GetAtomicU32(&ring->read_pos);
            const Uint32 pending = w - r;
            stats->pending_count = (pending >= 0x80000000u) ? 0u : SDL_min(pending, ring->capacity);
            stats->total_pushed = AtomicLoad64(&ring->pushed_lo, &ring->pushed_hi);
            stats->total_read = AtomicLoad64(&ring->read_lo, &ring->read_hi);
            stats->total_dropped = AtomicLoad64(&ring->dropped_lo, &ring->dropped_hi);
            SDL_LockSpinlock(&ring->ts_lock);
            stats->last_packet_ns = ring->last_packet_ns;
            const Uint32 avg_dt = ring->ewma_dt_us;
            SDL_UnlockSpinlock(&ring->ts_lock);
            if (avg_dt > 0) {
                stats->estimated_poll_hz = 1000000.0f / (float)avg_dt;
            }
        }
    }
    SDL_AddAtomicInt(&g_raw_input_in_flight, -1);
    return true;
}

/* ========================================================================= */
/* Internal Platform Raw Input Capture Helpers                               */
/* ========================================================================= */

void SDL_LatencyPushRawMouseMotion(Uint64 timestamp_ns, Uint32 mouse_id, bool relative, float dx, float dy, Sint32 raw_x, Sint32 raw_y)
{
    if (!SDL_LatencyRawInputActive()) {
        return;
    }
    SDL_RawInputPacket pkt;
    SDL_zero(pkt);
    pkt.timestamp_ns = timestamp_ns;
    pkt.type = SDL_RAW_INPUT_MOUSE_MOTION;
    pkt.device_id = mouse_id;
    pkt.flags = relative ? SDL_RAW_INPUT_FLAG_RELATIVE : SDL_RAW_INPUT_FLAG_ABSOLUTE;
    pkt.dx = dx;
    pkt.dy = dy;
    pkt.raw_x = raw_x;
    pkt.raw_y = raw_y;
    (void)SDL_PushRawInputPacket(&pkt);
}

void SDL_LatencyPushRawMouseButton(Uint64 timestamp_ns, Uint32 mouse_id, Uint32 button, bool down)
{
    if (!SDL_LatencyRawInputActive()) {
        return;
    }
    SDL_RawInputPacket pkt;
    SDL_zero(pkt);
    pkt.timestamp_ns = timestamp_ns;
    pkt.type = SDL_RAW_INPUT_MOUSE_BUTTON;
    pkt.device_id = mouse_id;
    pkt.flags = down ? SDL_RAW_INPUT_FLAG_DOWN : 0u;
    pkt.code = button;
    (void)SDL_PushRawInputPacket(&pkt);
}

void SDL_LatencyPushRawMouseWheel(Uint64 timestamp_ns, Uint32 mouse_id, float dx, float dy)
{
    if (!SDL_LatencyRawInputActive()) {
        return;
    }
    SDL_RawInputPacket pkt;
    SDL_zero(pkt);
    pkt.timestamp_ns = timestamp_ns;
    pkt.type = SDL_RAW_INPUT_MOUSE_WHEEL;
    pkt.device_id = mouse_id;
    pkt.dx = dx;
    pkt.dy = dy;
    (void)SDL_PushRawInputPacket(&pkt);
}

void SDL_LatencyPushRawKey(Uint64 timestamp_ns, Uint32 keyboard_id, Uint32 scancode, bool down)
{
    if (!SDL_LatencyRawInputActive()) {
        return;
    }
    SDL_RawInputPacket pkt;
    SDL_zero(pkt);
    pkt.timestamp_ns = timestamp_ns;
    pkt.type = SDL_RAW_INPUT_KEY;
    pkt.device_id = keyboard_id;
    pkt.flags = down ? SDL_RAW_INPUT_FLAG_DOWN : 0u;
    pkt.code = scancode;
    (void)SDL_PushRawInputPacket(&pkt);
}

/* ========================================================================= */
/* Standardized Fixed-Timestep & Display-Refresh-Snapped Frame Pacer         */
/* ========================================================================= */

#define SDL_FRAME_PACER_DEFAULT_STEP_NS    16666667ULL   /* ~60 Hz */
#define SDL_FRAME_PACER_DEFAULT_CLAMP_NS   250000000ULL  /* 250 ms spiral-of-death cap */
#define SDL_FRAME_PACER_DEFAULT_SNAP_NS    2000000ULL    /* 2 ms vsync jitter tolerance */
#define SDL_FRAME_PACER_DEFAULT_MAX_STEPS  8u

static Uint64 QueryWindowDisplayIntervalNS(SDL_Window *window, Uint64 fallback_ns)
{
    if (window && SDL_WasInit(SDL_INIT_VIDEO)) {
        const SDL_DisplayID display_id = SDL_GetDisplayForWindow(window);
        if (display_id != 0) {
            const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display_id);
            if (mode) {
                if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0) {
                    const Uint64 num = (Uint64)mode->refresh_rate_denominator * 1000000000ULL;
                    const Uint64 interval = num / (Uint64)mode->refresh_rate_numerator;
                    if (interval >= 1000000ULL && interval <= 100000000ULL) {
                        return interval;
                    }
                } else if (mode->refresh_rate >= 10.0f && mode->refresh_rate <= 1000.0f) {
                    return (Uint64)(1000000000.0 / (double)mode->refresh_rate);
                }
            }
        }
    }
    return fallback_ns;
}

bool SDL_InitFramePacer(SDL_FramePacer *pacer, const SDL_FramePacerConfig *config)
{
    CHECK_PARAM(!pacer) {
        return SDL_InvalidParamError("pacer");
    }

    SDL_zerop(pacer);
    if (config) {
        pacer->config = *config;
    } else {
        pacer->config.snap_to_display_refresh = true;
    }

    if (pacer->config.fixed_step_ns == 0) {
        pacer->config.fixed_step_ns = SDL_FRAME_PACER_DEFAULT_STEP_NS;
    }
    if (pacer->config.max_frame_delta_ns == 0) {
        pacer->config.max_frame_delta_ns = SDL_FRAME_PACER_DEFAULT_CLAMP_NS;
    }
    if (pacer->config.max_frame_delta_ns < pacer->config.fixed_step_ns) {
        pacer->config.max_frame_delta_ns = pacer->config.fixed_step_ns;
    }
    if (pacer->config.snap_tolerance_ns == 0) {
        pacer->config.snap_tolerance_ns = SDL_FRAME_PACER_DEFAULT_SNAP_NS;
    }
    if (pacer->config.max_substeps == 0) {
        pacer->config.max_substeps = SDL_FRAME_PACER_DEFAULT_MAX_STEPS;
    }

    return true;
}

void SDL_ResetFramePacer(SDL_FramePacer *pacer)
{
    if (!pacer) {
        return;
    }
    pacer->last_timestamp_ns = 0;
    pacer->accumulator_ns = 0;
    pacer->total_frames = 0;
    pacer->total_steps = 0;
    pacer->initialized = false;
}

bool SDL_AdvanceFramePacer(SDL_FramePacer *pacer, SDL_Window *window, Uint64 now_ns, SDL_FramePacerStep *out_step)
{
    CHECK_PARAM(!pacer) {
        return SDL_InvalidParamError("pacer");
    }
    CHECK_PARAM(!out_step) {
        return SDL_InvalidParamError("out_step");
    }

    if (pacer->config.fixed_step_ns == 0) {
        (void)SDL_InitFramePacer(pacer, NULL);
    }

    if (now_ns == 0) {
        now_ns = SDL_GetTicksNS();
    }

    SDL_zerop(out_step);
    const Uint64 step_ns = pacer->config.fixed_step_ns;
    const Uint64 display_interval_ns = QueryWindowDisplayIntervalNS(window, step_ns);
    out_step->display_interval_ns = display_interval_ns;

    if (!pacer->initialized) {
        pacer->initialized = true;
        pacer->last_timestamp_ns = now_ns;
        pacer->total_frames = 1;
        out_step->accumulator_ns = pacer->accumulator_ns;
        out_step->interpolation_alpha = 0.0;
        return true;
    }

    Uint64 raw_delta_ns = 0;
    if (now_ns > pacer->last_timestamp_ns) {
        raw_delta_ns = now_ns - pacer->last_timestamp_ns;
    }
    pacer->last_timestamp_ns = now_ns;
    out_step->raw_delta_ns = raw_delta_ns;

    Uint64 paced_delta_ns = raw_delta_ns;
    if (paced_delta_ns > pacer->config.max_frame_delta_ns) {
        paced_delta_ns = pacer->config.max_frame_delta_ns;
        out_step->clamped_delta = true;
    }

    if (pacer->config.snap_to_display_refresh && !out_step->clamped_delta && display_interval_ns > 0 && paced_delta_ns > 0) {
        const Uint64 tol = pacer->config.snap_tolerance_ns;
        for (Uint64 mult = 1; mult <= 4; ++mult) {
            const Uint64 target = display_interval_ns * mult;
            const Uint64 diff = (paced_delta_ns >= target) ? (paced_delta_ns - target) : (target - paced_delta_ns);
            if (diff <= tol) {
                paced_delta_ns = target;
                out_step->snapped_to_refresh = true;
                break;
            }
        }
    }

    out_step->paced_delta_ns = paced_delta_ns;
    pacer->accumulator_ns += paced_delta_ns;

    Uint32 steps = 0;
    while (pacer->accumulator_ns >= step_ns && steps < pacer->config.max_substeps) {
        pacer->accumulator_ns -= step_ns;
        ++steps;
    }
    if (pacer->accumulator_ns >= step_ns) {
        /* Drop excess backlog beyond max_substeps to prevent unbounded catch-up lag. */
        pacer->accumulator_ns = pacer->accumulator_ns % step_ns;
    }

    pacer->total_frames += 1;
    pacer->total_steps += steps;

    out_step->num_steps = steps;
    out_step->accumulator_ns = pacer->accumulator_ns;
    out_step->interpolation_alpha = (double)pacer->accumulator_ns / (double)step_ns;
    return true;
}

/* ========================================================================= */
/* Subsystem Lifecycle                                                       */
/* ========================================================================= */

void SDL_InitLatency(void)
{
    const char *mode_hint = SDL_GetHint(SDL_HINT_SZ_LATENCY_MODE);
    if (mode_hint && *mode_hint) {
        SDL_LatencyConfig cfg;
        SDL_zero(cfg);
        cfg.prefer_vendor_sdk = true;
        cfg.enable_vrr_headroom = true;
        if (SDL_strcasecmp(mode_hint, "on") == 0 || SDL_strcmp(mode_hint, "1") == 0) {
            cfg.mode = SDL_LATENCY_MODE_ON;
            (void)SDL_SetWindowLatencyConfig(NULL, &cfg);
        } else if (SDL_strcasecmp(mode_hint, "boost") == 0 || SDL_strcmp(mode_hint, "2") == 0) {
            cfg.mode = SDL_LATENCY_MODE_ON_BOOST;
            (void)SDL_SetWindowLatencyConfig(NULL, &cfg);
        }
    }

    const char *cap_hint = SDL_GetHint(SDL_HINT_SZ_RAW_INPUT_RING_CAPACITY);
    if (cap_hint && *cap_hint) {
        const unsigned long cap = SDL_strtoul(cap_hint, NULL, 10);
        if (cap > 0) {
            (void)SDL_SetRawInputHistoryEnabled(true, (Uint32)cap);
        }
    }
}

void SDL_LatencyOnWindowDestroyed(SDL_Window *window)
{
    if (!window) {
        return;
    }
    const SDL_WindowID window_id = window->id;
    if (window_id == 0) {
        return;
    }

    DetachedLatencyResources detached;
    SDL_zero(detached);

    SDL_LockSpinlock(&g_latency_lock);
    for (int i = 1; i < SDL_LATENCY_MAX_CONTEXTS; ++i) {
        if (g_latency_contexts[i].in_use && g_latency_contexts[i].window_id == window_id) {
            DetachContextResourcesLocked(&g_latency_contexts[i], &detached);
            SDL_zero(g_latency_contexts[i]);
            if (g_latest_active_window_id == window_id) {
                g_latest_active_window_id = 0;
            }
            break;
        }
    }
    SDL_UnlockSpinlock(&g_latency_lock);

    DestroyDetachedResources(&detached);
}

void SDL_QuitLatency(void)
{
    (void)SDL_SetRawInputHistoryEnabled(false, 0);
    SDL_SetAtomicPointer(&g_marker_hook, NULL);

    DetachedLatencyResources detached[SDL_LATENCY_MAX_CONTEXTS];
    SDL_zeroa(detached);
    SDL_LatencyVendorLibs detached_libs;
    SDL_zero(detached_libs);

    while (SDL_GetAtomicInt(&g_vendor_probe_state) == 1) {
        SDL_DelayNS(100000ULL);
    }

    SDL_LockSpinlock(&g_latency_lock);
    for (int i = 0; i < SDL_LATENCY_MAX_CONTEXTS; ++i) {
        if (g_latency_contexts[i].in_use) {
            DetachContextResourcesLocked(&g_latency_contexts[i], &detached[i]);
            SDL_zero(g_latency_contexts[i]);
        }
    }
    g_latest_active_window_id = 0;
    detached_libs = g_vendor_libs;
    SDL_zero(g_vendor_libs);
    SDL_SetAtomicInt(&g_vendor_probe_state, 0);
    SDL_UnlockSpinlock(&g_latency_lock);

    WaitForLatencyQuiescence();
    for (int i = 0; i < SDL_LATENCY_MAX_CONTEXTS; ++i) {
        if (detached[i].xell_ctx && detached[i].xell_destroy) {
            detached[i].xell_destroy(detached[i].xell_ctx);
        }
#ifdef SDL_PLATFORM_WINDOWS
        if (detached[i].waitable_timer) {
            CloseHandle(detached[i].waitable_timer);
        }
#endif
    }
    UnloadVendorLibrariesDetached(&detached_libs);
}
