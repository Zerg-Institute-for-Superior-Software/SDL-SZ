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

#include "SDL_xray_c.h"
#include "../events/SDL_latency_c.h"
#include "../render/SDL_render_debug_font.h"
#include "../video/SDL_surface_c.h"

#define SDL_XRAY_HISTORY_CAPACITY   1024u
#define SDL_XRAY_TRACE_CAPACITY     16384u
#define SDL_XRAY_TRACE_MASK         (SDL_XRAY_TRACE_CAPACITY - 1u)
#define SDL_XRAY_MAX_TRACK_CACHE    64u

typedef enum SDL_TraceEventKind
{
    SDL_TRACE_KIND_ZONE = 1,
    SDL_TRACE_KIND_INSTANT = 2,
    SDL_TRACE_KIND_COUNTER = 3
} SDL_TraceEventKind;

typedef struct SDL_TraceSlot
{
    SDL_AtomicU32 state; /* 0 = FREE, 1 = WRITING/LOCKED, 2 = READY */
    Uint32 seq_order;
    Uint64 ts_ns;
    Uint64 dur_ns;
    Uint64 tid;
    double counter_value;
    Uint8 kind;
    char cat[24];
    char name[48];
} SDL_TraceSlot;

typedef struct SDL_TraceRing
{
    SDL_AtomicU32 write_cursor;
    SDL_AtomicU32 recorded_lo;
    SDL_AtomicU32 recorded_hi;
    SDL_AtomicU32 dropped_lo;
    SDL_AtomicU32 dropped_hi;
    Uint64 origin_ns;
    SDL_TraceSlot slots[SDL_XRAY_TRACE_CAPACITY];
} SDL_TraceRing;

#ifndef SDL_SZ_XRAY_DISABLED

SDL_AtomicU32 SDL_sz_xray_active_flags = { 0 };
SDL_AtomicInt SDL_sz_xray_overlay_visible = { 0 };

static SDL_AtomicInt g_trace_in_flight = { 0 };
static SDL_AtomicInt g_xray_lifecycle_lock = { 0 };
static void *g_trace_ring_ptr = NULL;
static SDL_SpinLock g_xray_lock = 0;

static void XRayAcquireLifecycleLock(void)
{
    while (!SDL_CompareAndSwapAtomicInt(&g_xray_lifecycle_lock, 0, 1)) {
        SDL_Delay(0);
    }
}

static void XRayReleaseLifecycleLock(void)
{
    SDL_SetAtomicInt(&g_xray_lifecycle_lock, 0);
}

/* Lock-free per-frame allocation counters (incremented from SDL_malloc/free when enabled) */
static SDL_AtomicU32 g_alloc_frame_count = { 0 };
static SDL_AtomicU32 g_free_frame_count = { 0 };
static SDL_AtomicU32 g_alloc_frame_bytes_lo = { 0 };
static SDL_AtomicU32 g_alloc_frame_bytes_hi = { 0 };
static SDL_AtomicU32 g_alloc_total_lo = { 0 };
static SDL_AtomicU32 g_alloc_total_hi = { 0 };

/* Lock-free audio telemetry counters (safe from RT audio thread) */
static SDL_AtomicU32 g_audio_queued_bytes = { 0 };
static SDL_AtomicU32 g_audio_xrun_lo = { 0 };
static SDL_AtomicU32 g_audio_xrun_hi = { 0 };

/* Frame timing & overlay state protected by g_xray_lock */
typedef struct SDL_XRayState
{
    Uint64 frame_number;
    Uint64 last_frame_ns;
    float current_frame_ms;
    float history_ms[SDL_XRAY_HISTORY_CAPACITY];
    Uint32 history_write;
    Uint32 history_count;

    float sparkline_ms[SDL_XRAY_SPARKLINE_SAMPLES];
    Uint32 sparkline_write;
    Uint32 sparkline_count;

    /* Double-buffered GPU pass timings: active_passes collects during frame, last_passes displayed */
    SDL_XRayGPUPassTiming active_passes[SDL_XRAY_MAX_GPU_PASSES];
    Uint32 active_pass_count;
    SDL_XRayGPUPassTiming last_passes[SDL_XRAY_MAX_GPU_PASSES];
    Uint32 last_pass_count;
    Uint32 gpu_stall_warnings;

    Uint64 last_frame_alloc_count;
    Uint64 last_frame_free_count;
    Uint64 last_frame_alloc_bytes;

    SDL_Scancode hotkey_scancode;
    SDL_Keymod hotkey_mod_mask;
    char auto_export_path[512];
    SDL_XRayTraceFormat auto_export_format;
    char banner_message[128];
} SDL_XRayState;

static SDL_XRayState g_xray_state;

/* ========================================================================= */
/* Internal Atomic & Utility Helpers                                         */
/* ========================================================================= */

static void XRayAtomicInc64(SDL_AtomicU32 *lo, SDL_AtomicU32 *hi)
{
    const Uint32 prev = SDL_AddAtomicU32(lo, 1u);
    if (prev == 0xFFFFFFFFu) {
        SDL_AddAtomicU32(hi, 1u);
    }
}

static Uint64 XRayAtomicLoad64(SDL_AtomicU32 *lo, SDL_AtomicU32 *hi)
{
    const Uint32 h1 = SDL_GetAtomicU32(hi);
    const Uint32 l = SDL_GetAtomicU32(lo);
    const Uint32 h2 = SDL_GetAtomicU32(hi);
    if (h1 != h2) {
        return ((Uint64)h2 << 32) | (Uint64)SDL_GetAtomicU32(lo);
    }
    return ((Uint64)h1 << 32) | (Uint64)l;
}

static void CopyShortString(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < dst_size && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static Uint64 Fnv1a64(const char *s)
{
    Uint64 h = 14695981039346656037ULL;
    if (s) {
        while (*s) {
            h ^= (Uint64)(Uint8)(*s++);
            h *= 1099511628211ULL;
        }
    }
    return h;
}

static void ComputeHighPercentilesInPlace(float *samples, Uint32 count, float *out_p99, float *out_p999)
{
    /* Compute both 1% low (p99) and 0.1% low (p99.9) in a single Shell sort pass,
     * zero recursion and zero heap allocation (caller passes stack snapshot). */
    if (count == 0) {
        *out_p99 = 0.0f;
        *out_p999 = 0.0f;
        return;
    }
    if (count > SDL_XRAY_HISTORY_CAPACITY) {
        count = SDL_XRAY_HISTORY_CAPACITY;
    }

    for (Uint32 gap = count / 2u; gap > 0u; gap /= 2u) {
        for (Uint32 i = gap; i < count; ++i) {
            const float val = samples[i];
            Uint32 j = i;
            while (j >= gap && samples[j - gap] > val) {
                samples[j] = samples[j - gap];
                j -= gap;
            }
            samples[j] = val;
        }
    }

    Uint32 idx99 = (Uint32)(0.99f * (float)(count - 1u) + 0.5f);
    if (idx99 >= count) {
        idx99 = count - 1u;
    }
    Uint32 idx999 = (Uint32)(0.999f * (float)(count - 1u) + 0.5f);
    if (idx999 >= count) {
        idx999 = count - 1u;
    }
    *out_p99 = samples[idx99];
    *out_p999 = samples[idx999];
}

static void WaitForTraceQuiescence(void)
{
    while (SDL_GetAtomicInt(&g_trace_in_flight) > 0) {
        SDL_CPUPauseInstruction();
    }
}

static void RecordTraceEventLockFree(SDL_TraceEventKind kind, Uint64 ts_ns, Uint64 dur_ns, const char *cat, const char *name, double counter_val)
{
    if (!SDL_XRAY_TRACE_ACTIVE()) {
        return;
    }

    SDL_AddAtomicInt(&g_trace_in_flight, 1);
    if (!SDL_XRAY_TRACE_ACTIVE()) {
        SDL_AddAtomicInt(&g_trace_in_flight, -1);
        return;
    }

    SDL_TraceRing *ring = (SDL_TraceRing *)SDL_GetAtomicPointer(&g_trace_ring_ptr);
    if (ring) {
        const Uint32 order = SDL_AddAtomicU32(&ring->write_cursor, 1u);
        SDL_TraceSlot *slot = &ring->slots[order & SDL_XRAY_TRACE_MASK];

        /* Claim slot exclusively whether free (0) or overwriting wrapped ready (2) */
        bool claimed = SDL_CompareAndSwapAtomicU32(&slot->state, 0u, 1u);
        if (!claimed) {
            claimed = SDL_CompareAndSwapAtomicU32(&slot->state, 2u, 1u);
        }

        if (claimed) {
            slot->seq_order = order;
            slot->ts_ns = ts_ns;
            slot->dur_ns = dur_ns;
            slot->tid = (Uint64)SDL_GetCurrentThreadID();
            slot->counter_value = counter_val;
            slot->kind = (Uint8)kind;
            CopyShortString(slot->cat, sizeof(slot->cat), cat ? cat : "sdl");
            CopyShortString(slot->name, sizeof(slot->name), name ? name : "event");
            SDL_SetAtomicU32(&slot->state, 2u);
            XRayAtomicInc64(&ring->recorded_lo, &ring->recorded_hi);
        } else {
            XRayAtomicInc64(&ring->dropped_lo, &ring->dropped_hi);
        }
    }

    SDL_AddAtomicInt(&g_trace_in_flight, -1);
}

static const char *LatencyMarkerToName(SDL_LatencyMarker marker)
{
    switch (marker) {
    case SDL_LATENCY_MARKER_SIMULATION_START: return "Latency:SimStart";
    case SDL_LATENCY_MARKER_SIMULATION_END: return "Latency:SimEnd";
    case SDL_LATENCY_MARKER_RENDERSUBMIT_START: return "Latency:RenderSubmitStart";
    case SDL_LATENCY_MARKER_RENDERSUBMIT_END: return "Latency:RenderSubmitEnd";
    case SDL_LATENCY_MARKER_PRESENT_START: return "Latency:PresentStart";
    case SDL_LATENCY_MARKER_PRESENT_END: return "Latency:PresentEnd";
    case SDL_LATENCY_MARKER_INPUT_SAMPLE: return "Latency:InputSample";
    default: return "Latency:Marker";
    }
}

static void XRayLatencyMarkerCallback(SDL_WindowID window_id, SDL_LatencyMarker marker, Uint64 frame_id, Uint64 timestamp_ns)
{
    (void)window_id;
    (void)frame_id;
    RecordTraceEventLockFree(SDL_TRACE_KIND_INSTANT, timestamp_ns, 0ULL, "latency", LatencyMarkerToName(marker), 0.0);
}

/* ========================================================================= */
/* Internal Hooks Called from SDL Subsystems                                 */
/* ========================================================================= */

void SDL_XRayOnAllocInternal(size_t bytes)
{
    SDL_AddAtomicU32(&g_alloc_frame_count, 1u);
    const Uint64 b64 = (Uint64)bytes;
    const Uint32 lo = (Uint32)(b64 & 0xFFFFFFFFULL);
    const Uint32 hi = (Uint32)(b64 >> 32);
    const Uint32 prev_lo = SDL_AddAtomicU32(&g_alloc_frame_bytes_lo, lo);
    if (prev_lo > 0xFFFFFFFFu - lo) {
        SDL_AddAtomicU32(&g_alloc_frame_bytes_hi, 1u);
    }
    if (hi != 0u) {
        SDL_AddAtomicU32(&g_alloc_frame_bytes_hi, hi);
    }
    XRayAtomicInc64(&g_alloc_total_lo, &g_alloc_total_hi);
}

void SDL_XRayOnFreeInternal(void)
{
    SDL_AddAtomicU32(&g_free_frame_count, 1u);
}

void SDL_XRayOnKeyEventInternal(SDL_Scancode scancode, SDL_Keymod mod, bool down)
{
    if (!down) {
        return;
    }
    SDL_Scancode target = SDL_SCANCODE_UNKNOWN;
    SDL_Keymod req_mod = SDL_KMOD_NONE;
    SDL_LockSpinlock(&g_xray_lock);
    target = g_xray_state.hotkey_scancode;
    req_mod = g_xray_state.hotkey_mod_mask;
    SDL_UnlockSpinlock(&g_xray_lock);

    if (target != SDL_SCANCODE_UNKNOWN && scancode == target) {
        bool mods_ok = true;
        if ((req_mod & SDL_KMOD_SHIFT) != 0 && (mod & SDL_KMOD_SHIFT) == 0) {
            mods_ok = false;
        }
        if ((req_mod & SDL_KMOD_CTRL) != 0 && (mod & SDL_KMOD_CTRL) == 0) {
            mods_ok = false;
        }
        if ((req_mod & SDL_KMOD_ALT) != 0 && (mod & SDL_KMOD_ALT) == 0) {
            mods_ok = false;
        }
        if ((req_mod & SDL_KMOD_GUI) != 0 && (mod & SDL_KMOD_GUI) == 0) {
            mods_ok = false;
        }
        if (mods_ok) {
            const int cur = SDL_GetAtomicInt(&SDL_sz_xray_overlay_visible);
            SDL_SetAtomicInt(&SDL_sz_xray_overlay_visible, cur ? 0 : 1);
        }
    }
}

void SDL_XRayOnRenderPresentInternal(SDL_Renderer *renderer)
{
    if (!SDL_XRAY_IS_ENABLED()) {
        return;
    }
    SDL_XRayMarkFrame();
    if (renderer && SDL_XRAY_OVERLAY_AUTO_ACTIVE()) {
        (void)SDL_XRayRenderOverlay(renderer);
    }
}

/* ========================================================================= */
/* Public X-Ray Lifecycle & Telemetry API                                    */
/* ========================================================================= */

bool SDL_XRayEnable(SDL_XRayFlags flags)
{
    if (flags == 0u) {
        flags = SDL_XRAY_FLAG_ALL;
    }
    flags &= SDL_XRAY_FLAG_ALL;

    XRayAcquireLifecycleLock();

    if ((flags & SDL_XRAY_FLAG_TRACE) != 0u && SDL_GetAtomicPointer(&g_trace_ring_ptr) == NULL) {
        /* Temporarily pause alloc tracking while allocating the trace ring once */
        const Uint32 prev_flags = SDL_GetAtomicU32(&SDL_sz_xray_active_flags);
        SDL_SetAtomicU32(&SDL_sz_xray_active_flags, prev_flags & ~SDL_XRAY_FLAG_ALLOC_TRACKING);

        SDL_TraceRing *ring = (SDL_TraceRing *)SDL_calloc(1, sizeof(SDL_TraceRing));
        if (!ring) {
            SDL_SetAtomicU32(&SDL_sz_xray_active_flags, prev_flags);
            XRayReleaseLifecycleLock();
            return SDL_OutOfMemory();
        }
        ring->origin_ns = SDL_GetTicksNS();

        SDL_TraceRing *unused_ring = NULL;
        SDL_LockSpinlock(&g_xray_lock);
        if (SDL_GetAtomicPointer(&g_trace_ring_ptr) == NULL) {
            SDL_SetAtomicPointer(&g_trace_ring_ptr, ring);
        } else {
            unused_ring = ring;
        }
        SDL_UnlockSpinlock(&g_xray_lock);
        if (unused_ring) {
            SDL_free(unused_ring);
        }
    }

    SDL_LockSpinlock(&g_xray_lock);
    if (g_xray_state.hotkey_scancode == SDL_SCANCODE_UNKNOWN) {
        g_xray_state.hotkey_scancode = SDL_SCANCODE_F12;
        g_xray_state.hotkey_mod_mask = SDL_KMOD_NONE;
    }
    SDL_UnlockSpinlock(&g_xray_lock);

    SDL_SetAtomicU32(&SDL_sz_xray_active_flags, flags);
    if ((flags & SDL_XRAY_FLAG_OVERLAY) != 0u) {
        SDL_SetAtomicInt(&SDL_sz_xray_overlay_visible, 1);
    }

    if ((flags & SDL_XRAY_FLAG_TRACE) != 0u) {
        SDL_LatencySetMarkerHook(XRayLatencyMarkerCallback);
    }

    XRayReleaseLifecycleLock();
    return true;
}

void SDL_XRayDisable(void)
{
    XRayAcquireLifecycleLock();

    SDL_LatencySetMarkerHook(NULL);
    SDL_SetAtomicU32(&SDL_sz_xray_active_flags, 0u);
    SDL_SetAtomicInt(&SDL_sz_xray_overlay_visible, 0);

    SDL_LockSpinlock(&g_xray_lock);
    SDL_TraceRing *ring = (SDL_TraceRing *)SDL_SetAtomicPointer(&g_trace_ring_ptr, NULL);
    SDL_UnlockSpinlock(&g_xray_lock);

    WaitForTraceQuiescence();
    if (ring) {
        SDL_free(ring);
    }

    SDL_LockSpinlock(&g_xray_lock);
    SDL_zero(g_xray_state);
    SDL_UnlockSpinlock(&g_xray_lock);

    SDL_SetAtomicU32(&g_alloc_frame_count, 0u);
    SDL_SetAtomicU32(&g_free_frame_count, 0u);
    SDL_SetAtomicU32(&g_alloc_frame_bytes_lo, 0u);
    SDL_SetAtomicU32(&g_alloc_total_lo, 0u);
    SDL_SetAtomicU32(&g_alloc_total_hi, 0u);
    SDL_SetAtomicU32(&g_audio_queued_bytes, 0u);
    SDL_SetAtomicU32(&g_audio_xrun_lo, 0u);
    SDL_SetAtomicU32(&g_audio_xrun_hi, 0u);

    XRayReleaseLifecycleLock();
}

SDL_XRayFlags SDL_XRayGetFlags(void)
{
    return (SDL_XRayFlags)SDL_GetAtomicU32(&SDL_sz_xray_active_flags);
}

void SDL_XRaySetOverlayVisible(bool visible)
{
    SDL_SetAtomicInt(&SDL_sz_xray_overlay_visible, visible ? 1 : 0);
}

bool SDL_XRayIsOverlayVisible(void)
{
    return SDL_GetAtomicInt(&SDL_sz_xray_overlay_visible) != 0;
}

void SDL_XRaySetBannerMessage(const char *message)
{
    SDL_LockSpinlock(&g_xray_lock);
    CopyShortString(g_xray_state.banner_message, sizeof(g_xray_state.banner_message), message);
    SDL_UnlockSpinlock(&g_xray_lock);
}

void SDL_XRayMarkFrame(void)
{
    const SDL_XRayFlags flags = SDL_XRayGetFlags();
    if (flags == 0u) {
        return;
    }

    const Uint64 now_ns = SDL_GetTicksNS();
    const Uint32 f_allocs = SDL_SetAtomicU32(&g_alloc_frame_count, 0u);
    const Uint32 f_frees = SDL_SetAtomicU32(&g_free_frame_count, 0u);
    const Uint32 f_bytes_lo = SDL_SetAtomicU32(&g_alloc_frame_bytes_lo, 0u);
    const Uint32 f_bytes_hi = SDL_SetAtomicU32(&g_alloc_frame_bytes_hi, 0u);
    const Uint64 f_bytes = (((Uint64)f_bytes_hi) << 32) | (Uint64)f_bytes_lo;
    float frame_ms = 0.0f;

    SDL_LockSpinlock(&g_xray_lock);
    g_xray_state.frame_number++;
    if (g_xray_state.last_frame_ns > 0 && now_ns >= g_xray_state.last_frame_ns) {
        frame_ms = (float)(now_ns - g_xray_state.last_frame_ns) * 1e-6f;
    }
    g_xray_state.last_frame_ns = now_ns;
    g_xray_state.current_frame_ms = frame_ms;

    if (g_xray_state.frame_number > 1 && frame_ms > 0.0f) {
        g_xray_state.history_ms[g_xray_state.history_write] = frame_ms;
        g_xray_state.history_write = (g_xray_state.history_write + 1u) % SDL_XRAY_HISTORY_CAPACITY;
        if (g_xray_state.history_count < SDL_XRAY_HISTORY_CAPACITY) {
            g_xray_state.history_count++;
        }

        g_xray_state.sparkline_ms[g_xray_state.sparkline_write] = frame_ms;
        g_xray_state.sparkline_write = (g_xray_state.sparkline_write + 1u) % SDL_XRAY_SPARKLINE_SAMPLES;
        if (g_xray_state.sparkline_count < SDL_XRAY_SPARKLINE_SAMPLES) {
            g_xray_state.sparkline_count++;
        }
    }

    /* Snapshot active GPU pass list for HUD display and reset for next frame */
    if (g_xray_state.active_pass_count > 0) {
        SDL_memcpy(g_xray_state.last_passes, g_xray_state.active_passes,
                   (size_t)g_xray_state.active_pass_count * sizeof(SDL_XRayGPUPassTiming));
        g_xray_state.last_pass_count = g_xray_state.active_pass_count;
        g_xray_state.active_pass_count = 0;
    }

    g_xray_state.last_frame_alloc_count = f_allocs;
    g_xray_state.last_frame_free_count = f_frees;
    g_xray_state.last_frame_alloc_bytes = f_bytes;
    SDL_UnlockSpinlock(&g_xray_lock);

    if ((flags & SDL_XRAY_FLAG_TRACE) != 0u) {
        RecordTraceEventLockFree(SDL_TRACE_KIND_INSTANT, now_ns, 0ULL, "frame", "FrameMark", 0.0);
        if (frame_ms > 0.0f) {
            RecordTraceEventLockFree(SDL_TRACE_KIND_COUNTER, now_ns, 0ULL, "frame", "FrameTimeMs", (double)frame_ms);
        }
        if ((flags & SDL_XRAY_FLAG_ALLOC_TRACKING) != 0u) {
            RecordTraceEventLockFree(SDL_TRACE_KIND_COUNTER, now_ns, 0ULL, "memory", "FrameAllocs", (double)f_allocs);
        }
    }
}

void SDL_XRayRecordGPUPassTiming(const char *pass_name, float duration_ms, bool stalled)
{
    const SDL_XRayFlags flags = SDL_XRayGetFlags();
    if ((flags & SDL_XRAY_FLAG_GPU_TIMINGS) == 0u) {
        return;
    }

    const bool valid_dur = !SDL_isnan(duration_ms) && !SDL_isinf(duration_ms) && duration_ms > 0.0f;
    const float safe_ms = valid_dur ? (duration_ms > 1e10f ? 1e10f : duration_ms) : 0.0f;

    SDL_LockSpinlock(&g_xray_lock);
    if (g_xray_state.active_pass_count < SDL_XRAY_MAX_GPU_PASSES) {
        SDL_XRayGPUPassTiming *slot = &g_xray_state.active_passes[g_xray_state.active_pass_count++];
        CopyShortString(slot->name, sizeof(slot->name), pass_name ? pass_name : "GPUPass");
        slot->duration_ms = safe_ms;
        slot->stalled = stalled;
    }
    if (stalled) {
        g_xray_state.gpu_stall_warnings++;
    }
    SDL_UnlockSpinlock(&g_xray_lock);

    if ((flags & SDL_XRAY_FLAG_TRACE) != 0u) {
        const Uint64 now_ns = SDL_GetTicksNS();
        const Uint64 dur_ns = valid_dur ? (Uint64)((double)safe_ms * 1e6) : 0ULL;
        const Uint64 start_ns = (now_ns > dur_ns) ? (now_ns - dur_ns) : now_ns;
        RecordTraceEventLockFree(SDL_TRACE_KIND_ZONE, start_ns, dur_ns, "gpu", pass_name ? pass_name : "GPUPass", 0.0);
    }
}

void SDL_XRayRecordAudioStats(Uint32 queued_bytes, bool xrun_occurred)
{
    const SDL_XRayFlags flags = SDL_XRayGetFlags();
    if ((flags & SDL_XRAY_FLAG_AUDIO_TELEMETRY) == 0u) {
        return;
    }
    SDL_SetAtomicU32(&g_audio_queued_bytes, queued_bytes);
    if (xrun_occurred) {
        XRayAtomicInc64(&g_audio_xrun_lo, &g_audio_xrun_hi);
        if ((flags & SDL_XRAY_FLAG_TRACE) != 0u) {
            RecordTraceEventLockFree(SDL_TRACE_KIND_INSTANT, SDL_GetTicksNS(), 0ULL, "audio", "AudioXRun", 0.0);
        }
    }
}

bool SDL_XRayGetStats(SDL_XRayFrameStats *stats)
{
    if (!stats) {
        return SDL_InvalidParamError("stats");
    }
    SDL_zerop(stats);

    float history_copy[SDL_XRAY_HISTORY_CAPACITY];
    Uint32 history_count = 0;

    SDL_LockSpinlock(&g_xray_lock);
    stats->frame_number = g_xray_state.frame_number;
    stats->current_frame_ms = g_xray_state.current_frame_ms;

    history_count = g_xray_state.history_count;
    if (history_count > 0) {
        SDL_memcpy(history_copy, g_xray_state.history_ms, (size_t)history_count * sizeof(float));
    }

    /* Copy sparkline oldest -> newest */
    stats->sparkline_count = g_xray_state.sparkline_count;
    if (g_xray_state.sparkline_count > 0) {
        const Uint32 start = (g_xray_state.sparkline_count == SDL_XRAY_SPARKLINE_SAMPLES)
                                 ? g_xray_state.sparkline_write
                                 : 0u;
        for (Uint32 i = 0; i < g_xray_state.sparkline_count; ++i) {
            stats->sparkline_ms[i] = g_xray_state.sparkline_ms[(start + i) % SDL_XRAY_SPARKLINE_SAMPLES];
        }
    }

    /* Show active passes if no frame boundary swapped yet, otherwise latest completed frame passes */
    const Uint32 pcount = (g_xray_state.last_pass_count > 0) ? g_xray_state.last_pass_count : g_xray_state.active_pass_count;
    const SDL_XRayGPUPassTiming *psrc = (g_xray_state.last_pass_count > 0) ? g_xray_state.last_passes : g_xray_state.active_passes;
    stats->gpu_pass_count = pcount;
    if (pcount > 0) {
        SDL_memcpy(stats->gpu_passes, psrc, (size_t)pcount * sizeof(SDL_XRayGPUPassTiming));
    }
    stats->gpu_stall_warnings = g_xray_state.gpu_stall_warnings;

    stats->frame_alloc_count = g_xray_state.last_frame_alloc_count;
    stats->frame_free_count = g_xray_state.last_frame_free_count;
    stats->frame_alloc_bytes = g_xray_state.last_frame_alloc_bytes;
    CopyShortString(stats->banner_message, sizeof(stats->banner_message), g_xray_state.banner_message);
    SDL_UnlockSpinlock(&g_xray_lock);

    if (history_count > 0) {
        double sum = 0.0;
        for (Uint32 i = 0; i < history_count; ++i) {
            sum += history_copy[i];
        }
        stats->avg_frame_ms = (float)(sum / (double)history_count);
        if (stats->avg_frame_ms > 0.0001f) {
            stats->fps = 1000.0f / stats->avg_frame_ms;
        }
        ComputeHighPercentilesInPlace(history_copy, history_count, &stats->low_1pct_ms, &stats->low_0_1pct_ms);
    }

    /* Pull live input-to-photon latency stats from SDL_latency (#290) */
    SDL_LatencyStats lat;
    if (SDL_LatencyGetLatestGlobalStats(&lat)) {
        stats->latency_sim_ms = lat.avg_sim_ms;
        stats->latency_render_ms = lat.avg_render_ms;
        stats->latency_queue_ms = lat.avg_queue_ms;
        stats->latency_present_ms = lat.avg_present_ms;
        stats->latency_total_ms = lat.avg_total_ms;
    }

    stats->audio_queued_bytes = SDL_GetAtomicU32(&g_audio_queued_bytes);
    stats->audio_xrun_count = XRayAtomicLoad64(&g_audio_xrun_lo, &g_audio_xrun_hi);
    stats->total_alloc_count = XRayAtomicLoad64(&g_alloc_total_lo, &g_alloc_total_hi);
    stats->surface_memory_bytes = SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_SURFACE);
    stats->gpu_memory_bytes = SDL_GetSubsystemMemoryUsage(SDL_MEM_SUBSYSTEM_GPU_IO);

    SDL_AddAtomicInt(&g_trace_in_flight, 1);
    SDL_TraceRing *ring = (SDL_TraceRing *)SDL_GetAtomicPointer(&g_trace_ring_ptr);
    if (ring) {
        stats->trace_events_recorded = XRayAtomicLoad64(&ring->recorded_lo, &ring->recorded_hi);
        stats->trace_events_dropped = XRayAtomicLoad64(&ring->dropped_lo, &ring->dropped_hi);
    }
    SDL_AddAtomicInt(&g_trace_in_flight, -1);

    return true;
}

/* ========================================================================= */
/* Zero-Alloc Diagnostic HUD Rendering (SDL_Renderer & SDL_Surface)          */
/* ========================================================================= */

bool SDL_XRayRenderOverlay(SDL_Renderer *renderer)
{
    if (!renderer) {
        return SDL_InvalidParamError("renderer");
    }

    SDL_XRayFrameStats st;
    if (!SDL_XRayGetStats(&st)) {
        return false;
    }

    float orig_r = 0.0f, orig_g = 0.0f, orig_b = 0.0f, orig_a = 1.0f;
    SDL_BlendMode orig_blend = SDL_BLENDMODE_NONE;
    float orig_scale_x = 1.0f, orig_scale_y = 1.0f;
    SDL_Rect orig_clip;
    SDL_Rect orig_viewport;
    SDL_zero(orig_clip);
    SDL_zero(orig_viewport);
    const bool had_viewport = SDL_RenderViewportSet(renderer);
    if (had_viewport) {
        (void)SDL_GetRenderViewport(renderer, &orig_viewport);
        (void)SDL_SetRenderViewport(renderer, NULL);
    }
    const bool had_clip = SDL_RenderClipEnabled(renderer);
    if (had_clip) {
        (void)SDL_GetRenderClipRect(renderer, &orig_clip);
        (void)SDL_SetRenderClipRect(renderer, NULL);
    }
    (void)SDL_GetRenderScale(renderer, &orig_scale_x, &orig_scale_y);
    const bool reset_scale = (orig_scale_x != 1.0f || orig_scale_y != 1.0f);
    if (reset_scale) {
        (void)SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    }
    (void)SDL_GetRenderDrawColorFloat(renderer, &orig_r, &orig_g, &orig_b, &orig_a);
    (void)SDL_GetRenderDrawBlendMode(renderer, &orig_blend);
    (void)SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    const float panel_x = 8.0f;
    const float panel_y = 8.0f;
    const float panel_w = 340.0f;
    float panel_h = 114.0f;
    if (st.gpu_pass_count > 0) {
        const Uint32 shown = st.gpu_pass_count > 4u ? 4u : st.gpu_pass_count;
        panel_h += (float)shown * 11.0f + 4.0f;
    }
    if (st.banner_message[0] != '\0') {
        panel_h += 16.0f;
    }

    /* Translucent dark backdrop */
    const SDL_FRect bg = { panel_x, panel_y, panel_w, panel_h };
    (void)SDL_SetRenderDrawColor(renderer, 12, 16, 24, 210);
    (void)SDL_RenderFillRect(renderer, &bg);
    (void)SDL_SetRenderDrawColor(renderer, 60, 200, 140, 220);
    (void)SDL_RenderRect(renderer, &bg);

    char line[128];
    float y = panel_y + 6.0f;

    (void)SDL_SetRenderDrawColor(renderer, 80, 245, 160, 255);
    SDL_snprintf(line, sizeof(line), "SDL-SZ X-RAY  FPS:%5.1f  AVG:%5.2fms", (double)st.fps, (double)st.avg_frame_ms);
    (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
    y += 11.0f;

    (void)SDL_SetRenderDrawColor(renderer, 210, 225, 240, 255);
    SDL_snprintf(line, sizeof(line), "1%%:%5.2fms  0.1%%:%5.2fms  F:%" SDL_PRIu64,
                 (double)st.low_1pct_ms, (double)st.low_0_1pct_ms, st.frame_number);
    (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
    y += 11.0f;

    SDL_snprintf(line, sizeof(line), "LAT S:%4.1f R:%4.1f Q:%4.1f P:%4.1f T:%4.1f",
                 (double)st.latency_sim_ms, (double)st.latency_render_ms,
                 (double)st.latency_queue_ms, (double)st.latency_present_ms,
                 (double)st.latency_total_ms);
    (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
    y += 11.0f;

    SDL_snprintf(line, sizeof(line), "ALLOC:%" SDL_PRIu64 "/f  AUD:%uB XR:%" SDL_PRIu64,
                 st.frame_alloc_count, (unsigned int)st.audio_queued_bytes, st.audio_xrun_count);
    (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
    y += 11.0f;

    SDL_snprintf(line, sizeof(line), "MEM SURF:%" SDL_PRIu64 "KB GPU:%" SDL_PRIu64 "KB STALL:%u",
                 (Uint64)(st.surface_memory_bytes / SDL_UINT64_C(1024)),
                 (Uint64)(st.gpu_memory_bytes / SDL_UINT64_C(1024)),
                 (unsigned int)st.gpu_stall_warnings);
    (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
    y += 13.0f;

    /* Frame-time sparkline (up to 120 bars) */
    const float graph_x = panel_x + 6.0f;
    const float graph_y = y;
    const float graph_w = panel_w - 12.0f;
    const float graph_h = 34.0f;
    const SDL_FRect graph_bg = { graph_x, graph_y, graph_w, graph_h };
    (void)SDL_SetRenderDrawColor(renderer, 24, 30, 42, 230);
    (void)SDL_RenderFillRect(renderer, &graph_bg);

    if (st.sparkline_count > 0) {
        SDL_FRect green_bars[SDL_XRAY_SPARKLINE_SAMPLES];
        SDL_FRect yellow_bars[SDL_XRAY_SPARKLINE_SAMPLES];
        SDL_FRect red_bars[SDL_XRAY_SPARKLINE_SAMPLES];
        int green_n = 0, yellow_n = 0, red_n = 0;

        const float bar_w = graph_w / (float)SDL_XRAY_SPARKLINE_SAMPLES;
        const Uint32 offset = SDL_XRAY_SPARKLINE_SAMPLES - st.sparkline_count;
        for (Uint32 i = 0; i < st.sparkline_count; ++i) {
            const float ms = st.sparkline_ms[i];
            float norm = ms / 33.33f;
            if (norm > 1.0f) {
                norm = 1.0f;
            }
            const float bh = (norm * (graph_h - 2.0f) < 1.0f) ? 1.0f : (norm * (graph_h - 2.0f));
            const SDL_FRect bar = {
                graph_x + (float)(offset + i) * bar_w,
                graph_y + graph_h - 1.0f - bh,
                (bar_w > 1.5f) ? (bar_w - 0.5f) : 1.0f,
                bh
            };
            if (ms <= 16.7f) {
                green_bars[green_n++] = bar;
            } else if (ms <= 33.3f) {
                yellow_bars[yellow_n++] = bar;
            } else {
                red_bars[red_n++] = bar;
            }
        }
        if (green_n > 0) {
            (void)SDL_SetRenderDrawColor(renderer, 70, 220, 120, 255);
            (void)SDL_RenderFillRects(renderer, green_bars, green_n);
        }
        if (yellow_n > 0) {
            (void)SDL_SetRenderDrawColor(renderer, 245, 200, 60, 255);
            (void)SDL_RenderFillRects(renderer, yellow_bars, yellow_n);
        }
        if (red_n > 0) {
            (void)SDL_SetRenderDrawColor(renderer, 240, 75, 75, 255);
            (void)SDL_RenderFillRects(renderer, red_bars, red_n);
        }
    }
    y += graph_h + 6.0f;

    /* Per-pass GPU timings (top 4) */
    const Uint32 shown_passes = st.gpu_pass_count > 4u ? 4u : st.gpu_pass_count;
    for (Uint32 i = 0; i < shown_passes; ++i) {
        if (st.gpu_passes[i].stalled) {
            (void)SDL_SetRenderDrawColor(renderer, 255, 110, 90, 255);
        } else {
            (void)SDL_SetRenderDrawColor(renderer, 150, 220, 255, 255);
        }
        SDL_snprintf(line, sizeof(line), "GPU %-18.18s %6.2fms%s",
                     st.gpu_passes[i].name, (double)st.gpu_passes[i].duration_ms,
                     st.gpu_passes[i].stalled ? " [STALL]" : "");
        (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y, line);
        y += 11.0f;
    }

    if (st.banner_message[0] != '\0') {
        const SDL_FRect banner_bg = { panel_x + 4.0f, y, panel_w - 8.0f, 13.0f };
        (void)SDL_SetRenderDrawColor(renderer, 180, 35, 35, 235);
        (void)SDL_RenderFillRect(renderer, &banner_bg);
        (void)SDL_SetRenderDrawColor(renderer, 255, 245, 210, 255);
        SDL_snprintf(line, sizeof(line), "%.40s", st.banner_message);
        (void)SDL_RenderDebugText(renderer, panel_x + 6.0f, y + 2.0f, line);
    }

    (void)SDL_SetRenderDrawBlendMode(renderer, orig_blend);
    (void)SDL_SetRenderDrawColorFloat(renderer, orig_r, orig_g, orig_b, orig_a);
    if (reset_scale) {
        (void)SDL_SetRenderScale(renderer, orig_scale_x, orig_scale_y);
    }
    if (had_clip) {
        (void)SDL_SetRenderClipRect(renderer, &orig_clip);
    }
    if (had_viewport) {
        (void)SDL_SetRenderViewport(renderer, &orig_viewport);
    }
    return true;
}

static void SurfaceFillRectBlend(SDL_Surface *surf, int rx, int ry, int rw, int rh, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (rw <= 0 || rh <= 0) {
        return;
    }
    const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(surf->format);
    if (!fmt) {
        return;
    }
    const int x0 = rx < 0 ? 0 : rx;
    const int y0 = ry < 0 ? 0 : ry;
    const Sint64 x1_64 = (Sint64)rx + (Sint64)rw;
    const Sint64 y1_64 = (Sint64)ry + (Sint64)rh;
    const int x1 = (x1_64 > (Sint64)surf->w) ? surf->w : (int)x1_64;
    const int y1 = (y1_64 > (Sint64)surf->h) ? surf->h : (int)y1_64;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    if (a == 255) {
        const Uint32 mapped = SDL_MapRGBA(fmt, NULL, r, g, b, 255);
        for (int y = y0; y < y1; ++y) {
            Uint8 *row_ptr = (Uint8 *)surf->pixels + (size_t)y * (size_t)surf->pitch + (size_t)x0 * 4u;
            for (int x = x0; x < x1; ++x) {
                SDL_memcpy(row_ptr, &mapped, sizeof(mapped));
                row_ptr += 4u;
            }
        }
        return;
    }

    const Uint32 ra = (Uint32)r * (Uint32)a;
    const Uint32 ga = (Uint32)g * (Uint32)a;
    const Uint32 ba = (Uint32)b * (Uint32)a;
    const Uint32 inv_a = 255u - (Uint32)a;
    for (int y = y0; y < y1; ++y) {
        Uint8 *row_ptr = (Uint8 *)surf->pixels + (size_t)y * (size_t)surf->pitch + (size_t)x0 * 4u;
        for (int x = x0; x < x1; ++x) {
            Uint32 dst_px = 0;
            SDL_memcpy(&dst_px, row_ptr, sizeof(dst_px));
            Uint8 dr = 0, dg = 0, db = 0, da = 255;
            SDL_GetRGBA(dst_px, fmt, NULL, &dr, &dg, &db, &da);
            const Uint32 sr = ra + (Uint32)dr * inv_a;
            const Uint32 sg = ga + (Uint32)dg * inv_a;
            const Uint32 sb = ba + (Uint32)db * inv_a;
            const Uint8 out_r = (Uint8)((sr + 1u + (sr >> 8)) >> 8);
            const Uint8 out_g = (Uint8)((sg + 1u + (sg >> 8)) >> 8);
            const Uint8 out_b = (Uint8)((sb + 1u + (sb >> 8)) >> 8);
            const Uint32 out_px = SDL_MapRGBA(fmt, NULL, out_r, out_g, out_b, 255);
            SDL_memcpy(row_ptr, &out_px, sizeof(out_px));
            row_ptr += 4u;
        }
    }
}

static void SurfaceDrawDebugString(SDL_Surface *surf, int x, int y, const char *s, Uint8 r, Uint8 g, Uint8 b)
{
    if (!s || !*s) {
        return;
    }
    const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(surf->format);
    if (!fmt) {
        return;
    }
    const Uint32 mapped = SDL_MapRGBA(fmt, NULL, r, g, b, 255);
    int curx = x;
    while (*s) {
        const unsigned char c = (unsigned char)*s++;
        if (c >= 33 && (int)(c - 33) < SDL_DEBUG_FONT_NUM_GLYPHS) {
            const Uint8 *glyph = SDL_RenderDebugTextFontData + ((size_t)(c - 33) * 8u);
            for (int row = 0; row < 8; ++row) {
                const int py = y + row;
                if (py < 0 || py >= surf->h) {
                    continue;
                }
                const Uint8 bits = glyph[row];
                if (bits == 0) {
                    continue;
                }
                Uint8 *row_base = (Uint8 *)surf->pixels + (size_t)py * (size_t)surf->pitch;
                for (int col = 0; col < 8; ++col) {
                    if ((bits >> col) & 1u) {
                        const int px = curx + col;
                        if (px >= 0 && px < surf->w) {
                            SDL_memcpy(row_base + (size_t)px * 4u, &mapped, sizeof(mapped));
                        }
                    }
                }
            }
        }
        curx += 8;
    }
}

bool SDL_XRayRenderOverlayToSurface(SDL_Surface *surface)
{
    if (!surface || surface->w <= 0 || surface->h <= 0) {
        return SDL_InvalidParamError("surface");
    }
    if (SDL_BYTESPERPIXEL(surface->format) != 4) {
        return SDL_SetError("SDL_XRayRenderOverlayToSurface requires a 32-bit pixel format surface");
    }

    SDL_XRayFrameStats st;
    if (!SDL_XRayGetStats(&st)) {
        return false;
    }

    if (SDL_MUSTLOCK(surface) && !SDL_LockSurface(surface)) {
        return false;
    }
    if (!surface->pixels || surface->pitch <= 0 || (size_t)surface->pitch < (size_t)surface->w * 4u) {
        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
        return SDL_InvalidParamError("surface");
    }

    const int px = 8, py = 8, pw = 336;
    int ph = 104 + (st.banner_message[0] != '\0' ? 16 : 0);
    SurfaceFillRectBlend(surface, px, py, pw, ph, 12, 16, 24, 215);

    char line[128];
    int y = py + 6;
    SDL_snprintf(line, sizeof(line), "SDL-SZ X-RAY FPS:%5.1f AVG:%5.2fms", (double)st.fps, (double)st.avg_frame_ms);
    SurfaceDrawDebugString(surface, px + 6, y, line, 80, 245, 160);
    y += 11;

    SDL_snprintf(line, sizeof(line), "1%%:%5.2fms 0.1%%:%5.2fms F:%" SDL_PRIu64,
                 (double)st.low_1pct_ms, (double)st.low_0_1pct_ms, st.frame_number);
    SurfaceDrawDebugString(surface, px + 6, y, line, 220, 230, 245);
    y += 11;

    SDL_snprintf(line, sizeof(line), "ALLOC:%" SDL_PRIu64 "/f AUD:%uB XR:%" SDL_PRIu64,
                 st.frame_alloc_count, (unsigned int)st.audio_queued_bytes, st.audio_xrun_count);
    SurfaceDrawDebugString(surface, px + 6, y, line, 200, 220, 240);
    y += 13;

    const int gx = px + 6, gy = y, gw = pw - 12, gh = 36;
    SurfaceFillRectBlend(surface, gx, gy, gw, gh, 24, 30, 42, 235);
    for (Uint32 i = 0; i < st.sparkline_count; ++i) {
        const float ms = st.sparkline_ms[i];
        float norm = ms / 33.33f;
        if (norm > 1.0f) {
            norm = 1.0f;
        }
        int bh = (int)(norm * (float)(gh - 2));
        if (bh < 1) {
            bh = 1;
        }
        const Uint32 offset = SDL_XRAY_SPARKLINE_SAMPLES - st.sparkline_count;
        const int bx = gx + (int)(((offset + i) * (Uint32)gw) / SDL_XRAY_SPARKLINE_SAMPLES);
        const Uint8 cr = (ms <= 16.7f) ? 70 : ((ms <= 33.3f) ? 245 : 240);
        const Uint8 cg = (ms <= 16.7f) ? 220 : ((ms <= 33.3f) ? 200 : 75);
        const Uint8 cb = (ms <= 16.7f) ? 120 : ((ms <= 33.3f) ? 60 : 75);
        SurfaceFillRectBlend(surface, bx, gy + gh - 1 - bh, 2, bh, cr, cg, cb, 255);
    }
    y += gh + 6;

    if (st.banner_message[0] != '\0') {
        SurfaceFillRectBlend(surface, px + 4, y, pw - 8, 12, 180, 35, 35, 240);
        SDL_snprintf(line, sizeof(line), "%.39s", st.banner_message);
        SurfaceDrawDebugString(surface, px + 6, y + 2, line, 255, 245, 210);
    }

    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    return true;
}

/* ========================================================================= */
/* Public Lock-Free Trace Recording API                                      */
/* ========================================================================= */

Uint64 SDL_TraceZoneBegin(const char *category, const char *name)
{
    (void)category;
    (void)name;
    if (!SDL_XRAY_TRACE_ACTIVE()) {
        return 0ULL;
    }
    const Uint64 ts = SDL_GetTicksNS();
    return ts ? ts : 1ULL;
}

void SDL_TraceZoneEnd(Uint64 zone_token, const char *category, const char *name)
{
    if (zone_token == 0ULL || !SDL_XRAY_TRACE_ACTIVE()) {
        return;
    }
    const Uint64 end_ns = SDL_GetTicksNS();
    const Uint64 dur_ns = (end_ns >= zone_token) ? (end_ns - zone_token) : 0ULL;
    RecordTraceEventLockFree(SDL_TRACE_KIND_ZONE, zone_token, dur_ns, category, name, 0.0);
}

void SDL_TraceInstantEvent(const char *category, const char *name)
{
    if (!SDL_XRAY_TRACE_ACTIVE()) {
        return;
    }
    RecordTraceEventLockFree(SDL_TRACE_KIND_INSTANT, SDL_GetTicksNS(), 0ULL, category, name, 0.0);
}

void SDL_TraceCounter(const char *name, double value)
{
    if (!SDL_XRAY_TRACE_ACTIVE()) {
        return;
    }
    RecordTraceEventLockFree(SDL_TRACE_KIND_COUNTER, SDL_GetTicksNS(), 0ULL, "counter", name, value);
}

/* ========================================================================= */
/* Structured Trace Exporters (Chrome JSON, Perfetto Protobuf, Tracy Stream) */
/* ========================================================================= */

typedef struct SDL_TraceExportRecord
{
    Uint32 seq_order;
    Uint64 ts_ns;
    Uint64 dur_ns;
    Uint64 tid;
    double counter_value;
    Uint8 kind;
    char cat[24];
    char name[48];
} SDL_TraceExportRecord;

static bool WriteAll(SDL_IOStream *dst, const void *buf, size_t len)
{
    if (len == 0) {
        return true;
    }
    return SDL_WriteIO(dst, buf, len) == len;
}

static bool WriteFormatted(SDL_IOStream *dst, const char *buf, size_t cap, int snprintf_ret)
{
    if (snprintf_ret <= 0 || cap == 0) {
        return snprintf_ret == 0;
    }
    const size_t max_len = cap - 1u;
    const size_t write_len = ((size_t)snprintf_ret < max_len) ? (size_t)snprintf_ret : max_len;
    return WriteAll(dst, buf, write_len);
}

static bool WriteJsonEscaped(SDL_IOStream *dst, const char *s)
{
    char buf[256];
    size_t pos = 0;
    buf[pos++] = '"';

    if (s) {
        while (*s) {
            const unsigned char c = (unsigned char)*s++;
            if (pos + 8u >= sizeof(buf)) {
                if (!WriteAll(dst, buf, pos)) {
                    return false;
                }
                pos = 0;
            }
            if (c == '"' || c == '\\') {
                buf[pos++] = '\\';
                buf[pos++] = (char)c;
            } else if (c < 0x20u) {
                const int n = SDL_snprintf(buf + pos, sizeof(buf) - pos, "\\u%04x", (unsigned int)c);
                if (n > 0 && (size_t)n < sizeof(buf) - pos) {
                    pos += (size_t)n;
                }
            } else {
                buf[pos++] = (char)c;
            }
        }
    }

    if (pos + 1u > sizeof(buf)) {
        if (!WriteAll(dst, buf, pos)) {
            return false;
        }
        pos = 0;
    }
    buf[pos++] = '"';
    return WriteAll(dst, buf, pos);
}

static bool ExportChromeJSON(SDL_IOStream *dst, const SDL_TraceExportRecord *recs, Uint32 count, Uint64 origin_ns)
{
    const char *header = "{\"traceEvents\":[\n";
    if (!WriteAll(dst, header, SDL_strlen(header))) {
        return false;
    }

    for (Uint32 i = 0; i < count; ++i) {
        const SDL_TraceExportRecord *r = &recs[i];
        const Uint64 rel_us = (r->ts_ns >= origin_ns) ? ((r->ts_ns - origin_ns) / 1000ULL) : 0ULL;
        const Uint64 dur_us = r->dur_ns / 1000ULL;
        char buf[256];

        if (i > 0 && !WriteAll(dst, ",\n", 2)) {
            return false;
        }
        if (!WriteAll(dst, "{\"name\":", 8) || !WriteJsonEscaped(dst, r->name)) {
            return false;
        }
        if (!WriteAll(dst, ",\"cat\":", 7) || !WriteJsonEscaped(dst, r->cat)) {
            return false;
        }

        if (r->kind == SDL_TRACE_KIND_ZONE) {
            const int n = SDL_snprintf(buf, sizeof(buf), ",\"ph\":\"X\",\"pid\":1,\"tid\":%" SDL_PRIu64 ",\"ts\":%" SDL_PRIu64 ",\"dur\":%" SDL_PRIu64 "}",
                                       r->tid, rel_us, dur_us);
            if (!WriteFormatted(dst, buf, sizeof(buf), n)) {
                return false;
            }
        } else if (r->kind == SDL_TRACE_KIND_COUNTER) {
            double val = r->counter_value;
            if (SDL_isnan(val) || SDL_isinf(val)) {
                val = 0.0;
            }
            const int n = (SDL_fabs(val) < 1e15)
                ? SDL_snprintf(buf, sizeof(buf), ",\"ph\":\"C\",\"pid\":1,\"tid\":%" SDL_PRIu64 ",\"ts\":%" SDL_PRIu64 ",\"args\":{\"value\":%.6f}}",
                               r->tid, rel_us, val)
                : SDL_snprintf(buf, sizeof(buf), ",\"ph\":\"C\",\"pid\":1,\"tid\":%" SDL_PRIu64 ",\"ts\":%" SDL_PRIu64 ",\"args\":{\"value\":%.9g}}",
                               r->tid, rel_us, val);
            if (!WriteFormatted(dst, buf, sizeof(buf), n)) {
                return false;
            }
        } else {
            const int n = SDL_snprintf(buf, sizeof(buf), ",\"ph\":\"i\",\"s\":\"t\",\"pid\":1,\"tid\":%" SDL_PRIu64 ",\"ts\":%" SDL_PRIu64 "}",
                                       r->tid, rel_us);
            if (!WriteFormatted(dst, buf, sizeof(buf), n)) {
                return false;
            }
        }
    }

    const char *footer = "\n],\"displayTimeUnit\":\"ms\"}\n";
    return WriteAll(dst, footer, SDL_strlen(footer));
}

/* Protobuf wire-format helpers for Perfetto (`perfetto.protos.Trace`) */
typedef struct ProtoBufWriter
{
    Uint8 *data;
    size_t cap;
    size_t len;
    bool overflow;
} ProtoBufWriter;

static void PbWriteVarint(ProtoBufWriter *w, Uint64 v)
{
    do {
        Uint8 b = (Uint8)(v & 0x7Fu);
        v >>= 7;
        if (v != 0) {
            b |= 0x80u;
        }
        if (w->len < w->cap) {
            w->data[w->len++] = b;
        } else {
            w->overflow = true;
        }
    } while (v != 0);
}

static void PbWriteTag(ProtoBufWriter *w, Uint32 field_num, Uint32 wire_type)
{
    PbWriteVarint(w, ((Uint64)field_num << 3) | (Uint64)(wire_type & 7u));
}

static void PbWriteBytes(ProtoBufWriter *w, Uint32 field_num, const void *bytes, size_t len)
{
    PbWriteTag(w, field_num, 2u);
    PbWriteVarint(w, (Uint64)len);
    if (w->len <= w->cap && len <= w->cap - w->len) {
        if (len > 0) {
            SDL_memcpy(w->data + w->len, bytes, len);
            w->len += len;
        }
    } else {
        w->overflow = true;
    }
}

static void PbWriteString(ProtoBufWriter *w, Uint32 field_num, const char *s)
{
    const size_t len = s ? SDL_strlen(s) : 0;
    PbWriteBytes(w, field_num, s, len);
}

static void PbWriteDouble(ProtoBufWriter *w, Uint32 field_num, double val)
{
    Uint64 bits = 0;
    SDL_memcpy(&bits, &val, sizeof(bits));
    PbWriteTag(w, field_num, 1u); /* fixed64 */
    Uint8 le[8];
    for (int i = 0; i < 8; ++i) {
        le[i] = (Uint8)((bits >> (i * 8)) & 0xFFu);
    }
    if (w->len <= w->cap && sizeof(le) <= w->cap - w->len) {
        SDL_memcpy(w->data + w->len, le, 8);
        w->len += 8;
    } else {
        w->overflow = true;
    }
}

static bool EmitPerfettoTracePacket(SDL_IOStream *dst, const Uint8 *pkt_bytes, size_t pkt_len)
{
    Uint8 hdr[16];
    ProtoBufWriter hw = { hdr, sizeof(hdr), 0, false };
    PbWriteTag(&hw, 1u, 2u); /* Trace.packet = 1 */
    PbWriteVarint(&hw, (Uint64)pkt_len);
    return !hw.overflow && WriteAll(dst, hw.data, hw.len) && WriteAll(dst, pkt_bytes, pkt_len);
}

static bool EmitPerfettoTrackDescriptor(SDL_IOStream *dst, Uint64 track_uuid, const char *track_name, bool is_counter)
{
    Uint8 desc_buf[160];
    ProtoBufWriter dw = { desc_buf, sizeof(desc_buf), 0, false };
    PbWriteTag(&dw, 1u, 0u); /* TrackDescriptor.uuid = 1 */
    PbWriteVarint(&dw, track_uuid);
    PbWriteString(&dw, 2u, track_name); /* TrackDescriptor.name = 2 */
    if (is_counter) {
        PbWriteBytes(&dw, 8u, NULL, 0); /* TrackDescriptor.counter = 8 (empty CounterDescriptor) */
    }

    Uint8 pkt_buf[224];
    ProtoBufWriter pw = { pkt_buf, sizeof(pkt_buf), 0, false };
    PbWriteTag(&pw, 10u, 0u); /* trusted_packet_sequence_id = 10 */
    PbWriteVarint(&pw, 1u);
    PbWriteTag(&pw, 13u, 0u); /* sequence_flags = 13 (SEQ_INCREMENTAL_STATE_CLEARED) */
    PbWriteVarint(&pw, 1u);
    PbWriteBytes(&pw, 60u, dw.data, dw.len); /* track_descriptor = 60 */
    return !dw.overflow && !pw.overflow && EmitPerfettoTracePacket(dst, pw.data, pw.len);
}

static bool EmitPerfettoTrackEventPacket(SDL_IOStream *dst, Uint64 ts_ns, Uint32 ev_type, Uint64 track_uuid, const char *cat, const char *name, bool has_counter, double counter_val)
{
    Uint8 ev_buf[224];
    ProtoBufWriter ew = { ev_buf, sizeof(ev_buf), 0, false };
    PbWriteTag(&ew, 9u, 0u); /* TrackEvent.type = 9 */
    PbWriteVarint(&ew, ev_type);
    PbWriteTag(&ew, 11u, 0u); /* TrackEvent.track_uuid = 11 */
    PbWriteVarint(&ew, track_uuid);
    if (cat && *cat) {
        PbWriteString(&ew, 22u, cat); /* TrackEvent.categories = 22 */
    }
    if (name && *name) {
        PbWriteString(&ew, 23u, name); /* TrackEvent.name = 23 */
    }
    if (has_counter) {
        PbWriteDouble(&ew, 44u, counter_val); /* TrackEvent.double_counter_value = 44 */
    }

    Uint8 pkt_buf[300];
    ProtoBufWriter pw = { pkt_buf, sizeof(pkt_buf), 0, false };
    PbWriteTag(&pw, 8u, 0u); /* TracePacket.timestamp = 8 (ns) */
    PbWriteVarint(&pw, ts_ns);
    PbWriteTag(&pw, 10u, 0u); /* trusted_packet_sequence_id = 10 */
    PbWriteVarint(&pw, 1u);
    PbWriteBytes(&pw, 11u, ew.data, ew.len); /* track_event = 11 */
    return !ew.overflow && !pw.overflow && EmitPerfettoTracePacket(dst, pw.data, pw.len);
}

static bool ExportPerfettoProtobuf(SDL_IOStream *dst, const SDL_TraceExportRecord *recs, Uint32 count, Uint64 origin_ns)
{
    Uint64 seen_stack[SDL_XRAY_MAX_TRACK_CACHE];
    Uint64 *seen_tracks = seen_stack;
    Uint32 seen_count = 0;
    Uint32 seen_cap = SDL_XRAY_MAX_TRACK_CACHE;
    bool ok = true;

    for (Uint32 i = 0; i < count; ++i) {
        const SDL_TraceExportRecord *r = &recs[i];
        const bool is_counter = (r->kind == SDL_TRACE_KIND_COUNTER);
        const Uint64 track_uuid = is_counter
                                      ? (0x535AC00000000000ULL ^ Fnv1a64(r->name))
                                      : (0x535A000000000000ULL ^ r->tid);

        bool found = false;
        for (Uint32 k = 0; k < seen_count; ++k) {
            if (seen_tracks[k] == track_uuid) {
                found = true;
                break;
            }
        }
        if (!found) {
            bool recorded_track = false;
            if (seen_count < seen_cap) {
                seen_tracks[seen_count++] = track_uuid;
                recorded_track = true;
            } else if (seen_cap <= (SDL_MAX_UINT32 / 2u)) {
                const Uint32 new_cap = seen_cap * 2u;
                Uint64 *grown = (seen_tracks == seen_stack)
                                    ? (Uint64 *)SDL_malloc((size_t)new_cap * sizeof(Uint64))
                                    : (Uint64 *)SDL_realloc(seen_tracks, (size_t)new_cap * sizeof(Uint64));
                if (grown) {
                    if (seen_tracks == seen_stack) {
                        SDL_memcpy(grown, seen_stack, (size_t)seen_count * sizeof(Uint64));
                    }
                    seen_tracks = grown;
                    seen_cap = new_cap;
                    seen_tracks[seen_count++] = track_uuid;
                    recorded_track = true;
                }
            }
            if (recorded_track) {
                char tname[64];
                if (is_counter) {
                    CopyShortString(tname, sizeof(tname), r->name);
                } else {
                    SDL_snprintf(tname, sizeof(tname), "SDL-SZ Thread %" SDL_PRIu64, r->tid);
                }
                if (!EmitPerfettoTrackDescriptor(dst, track_uuid, tname, is_counter)) {
                    ok = false;
                    break;
                }
            }
        }

        const Uint64 rel_ns = (r->ts_ns >= origin_ns) ? (r->ts_ns - origin_ns) : 0ULL;
        if (r->kind == SDL_TRACE_KIND_ZONE) {
            /* TrackEvent.Type: TYPE_SLICE_BEGIN = 1, TYPE_SLICE_END = 2 */
            const Uint64 end_ns = (r->dur_ns > SDL_MAX_UINT64 - rel_ns) ? SDL_MAX_UINT64 : (rel_ns + r->dur_ns);
            if (!EmitPerfettoTrackEventPacket(dst, rel_ns, 1u, track_uuid, r->cat, r->name, false, 0.0)) {
                ok = false;
                break;
            }
            if (!EmitPerfettoTrackEventPacket(dst, end_ns, 2u, track_uuid, NULL, NULL, false, 0.0)) {
                ok = false;
                break;
            }
        } else if (r->kind == SDL_TRACE_KIND_COUNTER) {
            /* TYPE_COUNTER = 4 */
            if (!EmitPerfettoTrackEventPacket(dst, rel_ns, 4u, track_uuid, r->cat, r->name, true, r->counter_value)) {
                ok = false;
                break;
            }
        } else {
            /* TYPE_INSTANT = 3 */
            if (!EmitPerfettoTrackEventPacket(dst, rel_ns, 3u, track_uuid, r->cat, r->name, false, 0.0)) {
                ok = false;
                break;
            }
        }
    }
    if (seen_tracks != seen_stack) {
        SDL_free(seen_tracks);
    }
    return ok;
}

static bool ExportTracyStream(SDL_IOStream *dst, const SDL_TraceExportRecord *recs, Uint32 count, Uint64 origin_ns)
{
    /* Framed little-endian binary telemetry stream compatible with Tracy importers */
    Uint8 hdr[24];
    hdr[0] = 'S';
    hdr[1] = 'Z';
    hdr[2] = 'T';
    hdr[3] = 'R';
    const Uint32 version = SDL_Swap32LE(1u);
    const Uint32 cnt_le = SDL_Swap32LE(count);
    const Uint64 freq_le = SDL_Swap64LE(1000000000ULL);
    const Uint32 flags_le = SDL_Swap32LE(0u);
    SDL_memcpy(hdr + 4, &version, 4);
    SDL_memcpy(hdr + 8, &cnt_le, 4);
    SDL_memcpy(hdr + 12, &flags_le, 4);
    SDL_memcpy(hdr + 16, &freq_le, 8);

    Uint32 crc = SDL_crc32(0u, hdr, sizeof(hdr));
    if (!WriteAll(dst, hdr, sizeof(hdr))) {
        return false;
    }

    for (Uint32 i = 0; i < count; ++i) {
        const SDL_TraceExportRecord *r = &recs[i];
        Uint8 pkt[108];
        SDL_zero(pkt);
        const Uint64 rel_ns = (r->ts_ns >= origin_ns) ? (r->ts_ns - origin_ns) : 0ULL;
        const Uint64 ts_le = SDL_Swap64LE(rel_ns);
        const Uint64 dur_le = SDL_Swap64LE(r->dur_ns);
        const Uint64 tid_le = SDL_Swap64LE(r->tid);
        Uint64 val_bits = 0;
        SDL_memcpy(&val_bits, &r->counter_value, 8);
        val_bits = SDL_Swap64LE(val_bits);

        pkt[0] = r->kind;
        SDL_memcpy(pkt + 4, &ts_le, 8);
        SDL_memcpy(pkt + 12, &dur_le, 8);
        SDL_memcpy(pkt + 20, &tid_le, 8);
        SDL_memcpy(pkt + 28, &val_bits, 8);
        SDL_memcpy(pkt + 36, r->cat, sizeof(r->cat));
        SDL_memcpy(pkt + 60, r->name, sizeof(r->name));

        crc = SDL_crc32(crc, pkt, sizeof(pkt));
        if (!WriteAll(dst, pkt, sizeof(pkt))) {
            return false;
        }
    }

    const Uint32 crc_le = SDL_Swap32LE(crc);
    return WriteAll(dst, &crc_le, sizeof(crc_le));
}

static int SDLCALL CompareTraceExportRecords(const void *a, const void *b)
{
    const SDL_TraceExportRecord *ra = (const SDL_TraceExportRecord *)a;
    const SDL_TraceExportRecord *rb = (const SDL_TraceExportRecord *)b;
    if (ra->ts_ns < rb->ts_ns) {
        return -1;
    }
    if (ra->ts_ns > rb->ts_ns) {
        return 1;
    }
    if (ra->seq_order < rb->seq_order) {
        return -1;
    }
    if (ra->seq_order > rb->seq_order) {
        return 1;
    }
    return 0;
}

bool SDL_TraceExportToIO(SDL_IOStream *dst, SDL_XRayTraceFormat format, bool reset_buffer)
{
    if (!dst) {
        return SDL_InvalidParamError("dst");
    }
    if (format == SDL_XRAY_TRACE_FORMAT_AUTO) {
        format = SDL_XRAY_TRACE_FORMAT_CHROME_JSON;
    }

    SDL_TraceExportRecord *recs = (SDL_TraceExportRecord *)SDL_malloc(SDL_XRAY_TRACE_CAPACITY * sizeof(SDL_TraceExportRecord));
    if (!recs) {
        return SDL_OutOfMemory();
    }

    Uint32 count = 0;
    Uint64 origin_ns = 0;

    SDL_AddAtomicInt(&g_trace_in_flight, 1);
    SDL_TraceRing *ring = (SDL_TraceRing *)SDL_GetAtomicPointer(&g_trace_ring_ptr);
    if (ring) {
        origin_ns = ring->origin_ns;
        for (Uint32 i = 0; i < SDL_XRAY_TRACE_CAPACITY; ++i) {
            SDL_TraceSlot *slot = &ring->slots[i];
            if (SDL_CompareAndSwapAtomicU32(&slot->state, 2u, 1u)) {
                SDL_TraceExportRecord *out = &recs[count++];
                out->seq_order = slot->seq_order;
                out->ts_ns = slot->ts_ns;
                out->dur_ns = slot->dur_ns;
                out->tid = slot->tid;
                out->counter_value = slot->counter_value;
                out->kind = slot->kind;
                SDL_memcpy(out->cat, slot->cat, sizeof(out->cat));
                SDL_memcpy(out->name, slot->name, sizeof(out->name));
                SDL_SetAtomicU32(&slot->state, reset_buffer ? 0u : 2u);
            }
        }
    }
    SDL_AddAtomicInt(&g_trace_in_flight, -1);

    if (count > 1) {
        SDL_qsort(recs, count, sizeof(SDL_TraceExportRecord), CompareTraceExportRecords);
    }

    bool ok = false;
    switch (format) {
    case SDL_XRAY_TRACE_FORMAT_CHROME_JSON:
        ok = ExportChromeJSON(dst, recs, count, origin_ns);
        break;
    case SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF:
        ok = ExportPerfettoProtobuf(dst, recs, count, origin_ns);
        break;
    case SDL_XRAY_TRACE_FORMAT_TRACY_STREAM:
        ok = ExportTracyStream(dst, recs, count, origin_ns);
        break;
    default:
        ok = SDL_InvalidParamError("format");
        break;
    }

    SDL_free(recs);
    return ok;
}

static SDL_XRayTraceFormat DetectFormatFromPath(const char *path)
{
    if (!path) {
        return SDL_XRAY_TRACE_FORMAT_CHROME_JSON;
    }
    const char *dot = SDL_strrchr(path, '.');
    if (dot) {
        if (SDL_strcasecmp(dot, ".perfetto") == 0 || SDL_strcasecmp(dot, ".pftrace") == 0 || SDL_strcasecmp(dot, ".pb") == 0) {
            return SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF;
        }
        if (SDL_strcasecmp(dot, ".tracy") == 0) {
            return SDL_XRAY_TRACE_FORMAT_TRACY_STREAM;
        }
    }
    return SDL_XRAY_TRACE_FORMAT_CHROME_JSON;
}

bool SDL_TraceExportToFile(const char *path, SDL_XRayTraceFormat format, bool reset_buffer)
{
    if (!path || !*path) {
        return SDL_InvalidParamError("path");
    }
    if (format == SDL_XRAY_TRACE_FORMAT_AUTO) {
        format = DetectFormatFromPath(path);
    }

    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    if (!io) {
        return false;
    }
    const bool ok = SDL_TraceExportToIO(io, format, reset_buffer);
    const bool closed = SDL_CloseIO(io);
    return ok && closed;
}

/* ========================================================================= */
/* Hint-Driven Auto-Activation & Teardown                                    */
/* ========================================================================= */

static void ParseHotkeyHint(const char *hint)
{
    if (!hint || !*hint) {
        return;
    }
    SDL_Keymod mods = SDL_KMOD_NONE;
    const char *key = hint;
    for (;;) {
        if (SDL_strncasecmp(key, "Shift+", 6) == 0) {
            mods |= SDL_KMOD_SHIFT;
            key += 6;
        } else if (SDL_strncasecmp(key, "Ctrl+", 5) == 0) {
            mods |= SDL_KMOD_CTRL;
            key += 5;
        } else if (SDL_strncasecmp(key, "Alt+", 4) == 0) {
            mods |= SDL_KMOD_ALT;
            key += 4;
        } else if (SDL_strncasecmp(key, "GUI+", 4) == 0) {
            mods |= SDL_KMOD_GUI;
            key += 4;
        } else {
            break;
        }
    }
    const SDL_Scancode sc = SDL_GetScancodeFromName(key);
    if (sc != SDL_SCANCODE_UNKNOWN) {
        SDL_LockSpinlock(&g_xray_lock);
        g_xray_state.hotkey_scancode = sc;
        g_xray_state.hotkey_mod_mask = mods;
        SDL_UnlockSpinlock(&g_xray_lock);
    }
}

void SDL_InitXRayFromHints(void)
{
    SDL_XRayFlags flags = 0u;

    const char *overlay_hint = SDL_GetHint(SDL_HINT_SZ_XRAY_OVERLAY);
    if (overlay_hint && *overlay_hint && SDL_strcmp(overlay_hint, "0") != 0 && SDL_strcasecmp(overlay_hint, "false") != 0 && SDL_strcasecmp(overlay_hint, "off") != 0) {
        flags |= SDL_XRAY_FLAG_OVERLAY | SDL_XRAY_FLAG_ALLOC_TRACKING | SDL_XRAY_FLAG_GPU_TIMINGS |
                 SDL_XRAY_FLAG_AUDIO_TELEMETRY | SDL_XRAY_FLAG_LATENCY_TELEMETRY;
    }

    const char *trace_path = SDL_GetHint(SDL_HINT_SZ_TRACE_EXPORT);
    if (trace_path && *trace_path) {
        flags |= SDL_XRAY_FLAG_TRACE;
        SDL_XRayTraceFormat fmt = SDL_XRAY_TRACE_FORMAT_AUTO;
        const char *fmt_hint = SDL_GetHint(SDL_HINT_SZ_TRACE_FORMAT);
        if (fmt_hint && *fmt_hint) {
            if (SDL_strcasecmp(fmt_hint, "json") == 0) {
                fmt = SDL_XRAY_TRACE_FORMAT_CHROME_JSON;
            } else if (SDL_strcasecmp(fmt_hint, "perfetto") == 0 || SDL_strcasecmp(fmt_hint, "protobuf") == 0) {
                fmt = SDL_XRAY_TRACE_FORMAT_PERFETTO_PROTOBUF;
            } else if (SDL_strcasecmp(fmt_hint, "tracy") == 0) {
                fmt = SDL_XRAY_TRACE_FORMAT_TRACY_STREAM;
            }
        }
        SDL_LockSpinlock(&g_xray_lock);
        CopyShortString(g_xray_state.auto_export_path, sizeof(g_xray_state.auto_export_path), trace_path);
        g_xray_state.auto_export_format = fmt;
        SDL_UnlockSpinlock(&g_xray_lock);
    }

    ParseHotkeyHint(SDL_GetHint(SDL_HINT_SZ_XRAY_HOTKEY));

    if (flags != 0u) {
        (void)SDL_XRayEnable(flags);
    }
}

void SDL_QuitXRay(void)
{
    char export_path[512];
    SDL_XRayTraceFormat export_fmt = SDL_XRAY_TRACE_FORMAT_AUTO;
    SDL_LockSpinlock(&g_xray_lock);
    CopyShortString(export_path, sizeof(export_path), g_xray_state.auto_export_path);
    export_fmt = g_xray_state.auto_export_format;
    SDL_UnlockSpinlock(&g_xray_lock);

    if (export_path[0] != '\0' && SDL_XRAY_TRACE_ACTIVE()) {
        (void)SDL_TraceExportToFile(export_path, export_fmt, true);
    }

    SDL_XRayDisable();
}

#else /* SDL_SZ_XRAY_DISABLED */

bool SDL_XRayEnable(SDL_XRayFlags flags) { (void)flags; return SDL_SetError("SDL-SZ X-Ray was disabled at compile time (-DSDL_SZ_XRAY=OFF)"); }
void SDL_XRayDisable(void) {}
SDL_XRayFlags SDL_XRayGetFlags(void) { return 0u; }
void SDL_XRaySetOverlayVisible(bool visible) { (void)visible; }
bool SDL_XRayIsOverlayVisible(void) { return false; }
void SDL_XRaySetBannerMessage(const char *message) { (void)message; }
void SDL_XRayMarkFrame(void) {}
void SDL_XRayRecordGPUPassTiming(const char *pass_name, float duration_ms, bool stalled) { (void)pass_name; (void)duration_ms; (void)stalled; }
void SDL_XRayRecordAudioStats(Uint32 queued_bytes, bool xrun_occurred) { (void)queued_bytes; (void)xrun_occurred; }
bool SDL_XRayGetStats(SDL_XRayFrameStats *stats) { if (stats) { SDL_zerop(stats); } return false; }
bool SDL_XRayRenderOverlay(SDL_Renderer *renderer) { (void)renderer; return false; }
bool SDL_XRayRenderOverlayToSurface(SDL_Surface *surface) { (void)surface; return false; }
Uint64 SDL_TraceZoneBegin(const char *category, const char *name) { (void)category; (void)name; return 0ULL; }
void SDL_TraceZoneEnd(Uint64 zone_token, const char *category, const char *name) { (void)zone_token; (void)category; (void)name; }
void SDL_TraceInstantEvent(const char *category, const char *name) { (void)category; (void)name; }
void SDL_TraceCounter(const char *name, double value) { (void)name; (void)value; }
bool SDL_TraceExportToIO(SDL_IOStream *dst, SDL_XRayTraceFormat format, bool reset_buffer) { (void)dst; (void)format; (void)reset_buffer; return SDL_SetError("SDL-SZ X-Ray disabled at compile time"); }
bool SDL_TraceExportToFile(const char *path, SDL_XRayTraceFormat format, bool reset_buffer) { (void)path; (void)format; (void)reset_buffer; return SDL_SetError("SDL-SZ X-Ray disabled at compile time"); }
void SDL_InitXRayFromHints(void) {}
void SDL_QuitXRay(void) {}

#endif /* !SDL_SZ_XRAY_DISABLED */
