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
#include "SDL_flightrecorder_c.h"
#include "../events/SDL_events_c.h"
#include "../timer/SDL_timer_c.h"

/* =========================================================================
 * .sdlrec Binary Trace Format v1 Constants & Hard Security Limits
 * ========================================================================= */

#define SDLREC_MAGIC                 "SDLREC01"
#define SDLREC_MAGIC_LEN             8u
#define SDLREC_VERSION               1u
#define SDLREC_HEADER_SIZE           64u
#define SDLREC_FOOTER_PAYLOAD_SIZE   32u
#define SDLREC_FOOTER_MAGIC          0x444E4552u /* "REND" little-endian */

#define SDLREC_HDRFLAG_HAS_FOOTER      (1u << 0)
#define SDLREC_HDRFLAG_FROM_RINGBUFFER (1u << 1)

#define SDLREC_DEFAULT_RING_CAPACITY (4u * 1024u * 1024u)
#define SDLREC_MIN_RING_CAPACITY     (4u * 1024u)
#define SDLREC_MAX_RING_CAPACITY     (256u * 1024u * 1024u)

#define SDLREC_MAX_TRACE_BYTES       (256u * 1024u * 1024u)
#define SDLREC_MAX_RECORD_PAYLOAD    (1024u * 1024u)
#define SDLREC_MAX_APP_NAME_LEN      256u
#define SDLREC_MAX_MARKER_LEN        1024u
#define SDLREC_MAX_STRING_LEN        (64u * 1024u)
#define SDLREC_MAX_STRING_ARRAY      256u
#define SDLREC_MAX_RECORDS           (16u * 1024u * 1024u)

/* Record tags */
#define SDLREC_TAG_FRAME_STEP        0x01u
#define SDLREC_TAG_EVENT             0x02u
#define SDLREC_TAG_CLOCK_TICKS_NS    0x03u
#define SDLREC_TAG_CLOCK_PERF        0x04u
#define SDLREC_TAG_PRNG_SEED         0x05u
#define SDLREC_TAG_ASYNCIO_RESULT    0x06u
#define SDLREC_TAG_MARKER            0x07u
#define SDLREC_TAG_STATE_HASH        0x08u
#define SDLREC_TAG_PUMP_BARRIER      0x09u
#define SDLREC_TAG_FOOTER            0xFFu

/* Event string attachment kinds (encoded in REC_EVENT) */
#define SDLREC_EVSTR_NONE            0u
#define SDLREC_EVSTR_TEXT_INPUT      1u
#define SDLREC_EVSTR_TEXT_EDITING    2u
#define SDLREC_EVSTR_EDIT_CANDIDATES 3u
#define SDLREC_EVSTR_DROP            4u
#define SDLREC_EVSTR_CLIPBOARD       5u
#define SDLREC_EVSTR_NOTIFICATION    6u

/* Exported atomic fast-path mask (0 when inactive) */
SDL_AtomicInt SDL_flight_recorder_active_mask;

/* =========================================================================
 * Replay Plan Data Structures
 * ========================================================================= */

typedef struct SDL_FlightReplayEvent
{
    SDL_Event event;
    Uint8 str_kind;
    char *str1;       /* text / source / action_id */
    char *str2;       /* drop.data */
    char **str_array; /* candidates / mime_types */
    Sint32 str_array_count;
} SDL_FlightReplayEvent;

typedef struct SDL_FlightEventBatch
{
    size_t start_index;
    size_t count;
} SDL_FlightEventBatch;

typedef struct SDL_FlightClockEntry
{
    Uint64 delta;  /* unsigned wrap-around delta (matches exact recorded diff) */
    Uint64 repeat; /* count - 1 */
} SDL_FlightClockEntry;

typedef struct SDL_FlightAsyncIORecord
{
    Uint64 seq_id;
    Uint8 task_type;
    Uint8 result;
    Uint64 offset;
    Uint64 bytes_requested;
    Uint64 bytes_transferred;
} SDL_FlightAsyncIORecord;

typedef struct SDL_FlightStateHashRecord
{
    Uint64 checkpoint_index;
    Uint64 frame_index;
    Uint64 hash;
} SDL_FlightStateHashRecord;

typedef struct SDL_FlightMarkerRecord
{
    Uint64 frame_index;
    char *label;
} SDL_FlightMarkerRecord;

typedef struct SDL_FlightReplayPlan
{
    SDL_FlightRecorderFlags trace_flags;
    Uint64 perf_frequency;
    Uint64 initial_ticks_ns;
    Uint64 initial_perf_counter;
    Uint64 initial_prng_seed;
    Uint64 total_frames;
    Uint64 total_bytes;
    bool from_ringbuffer;

    SDL_FlightReplayEvent *events;
    size_t num_events;
    size_t cap_events;

    SDL_FlightEventBatch *batches;
    size_t num_batches;
    size_t cap_batches;

    SDL_FlightClockEntry *ticks_entries;
    size_t num_ticks_entries;
    size_t cap_ticks_entries;
    Uint64 total_ticks_samples;

    SDL_FlightClockEntry *perf_entries;
    size_t num_perf_entries;
    size_t cap_perf_entries;
    Uint64 total_perf_samples;

    Uint64 *prng_seeds;
    size_t num_prng_seeds;
    size_t cap_prng_seeds;

    SDL_FlightAsyncIORecord *asyncio_records;
    size_t num_asyncio_records;
    size_t cap_asyncio_records;

    SDL_FlightStateHashRecord *state_hashes;
    size_t num_state_hashes;
    size_t cap_state_hashes;

    SDL_FlightMarkerRecord *markers;
    size_t num_markers;
    size_t cap_markers;

    /* Live replay cursors */
    size_t cur_batch;
    size_t cur_ticks_entry;
    Uint64 cur_ticks_repeat_used;
    Uint64 cur_ticks_ns;
    size_t cur_perf_entry;
    Uint64 cur_perf_repeat_used;
    Uint64 cur_perf_counter;
    size_t cur_prng_seed;
    size_t cur_asyncio;
    size_t cur_state_hash;
    size_t cur_marker;
} SDL_FlightReplayPlan;

/* =========================================================================
 * Global Flight Recorder State
 * ========================================================================= */

typedef struct SDL_FlightRecorderState
{
    void *lock_ptr; /* SDL_Mutex *, accessed atomically via SDL_GetAtomicPointer/SDL_SetAtomicPointer */
    SDL_AtomicU32 session_tid_lo;
    SDL_AtomicU32 session_tid_hi;
    SDL_FlightRecorderMode mode;
    SDL_FlightRecorderFlags flags;
    bool started_from_hints;
    bool io_error;
    bool dumping_ring;

    /* Streaming RECORD state */
    SDL_IOStream *io;
    bool closeio;
    Uint32 stream_crc32;
    Uint64 total_records_written;

    /* Shared RECORD / RINGBUFFER state */
    char app_name[SDLREC_MAX_APP_NAME_LEN + 1];
    Uint64 perf_frequency;
    Uint64 initial_ticks_ns;
    Uint64 initial_perf_counter;
    Uint64 initial_prng_seed;

    Uint64 last_ticks_ns;
    Uint64 last_perf_counter;
    Uint64 last_frame_ticks_ns;
    Uint64 events_since_barrier;
    Uint64 pump_index;

    /* RLE compression accumulators for clocks */
    bool pending_ticks_rle;
    Uint64 pending_ticks_delta;
    Uint64 pending_ticks_repeat;

    bool pending_perf_rle;
    Uint64 pending_perf_delta;
    Uint64 pending_perf_repeat;

    /* RINGBUFFER state (single upfront allocation, zero per-record malloc) */
    Uint8 *ring_buf;
    size_t ring_capacity;
    size_t ring_head;
    size_t ring_tail;
    size_t ring_used;
    Uint64 ring_base_ticks_ns;
    Uint64 ring_base_perf_counter;
    Uint64 ring_base_prng_seed;
    Uint64 ring_record_count;
    Uint64 ring_frame_count;
    Uint64 ring_event_count;

    /* Scratch encoding buffer for zero-malloc steady-state record framing */
    Uint8 *scratch_buf;
    size_t scratch_cap;

    /* REPLAY state */
    SDL_FlightReplayPlan *replay;

    /* AsyncIO deterministic sequence counter (reset per session) */
    Uint64 asyncio_seq_counter;

    /* Divergence callback */
    SDL_FlightRecorderDivergenceCallback divergence_cb;
    void *divergence_userdata;

    /* Live stats */
    SDL_FlightRecorderStats stats;
} SDL_FlightRecorderState;

static SDL_FlightRecorderState g_fr;
static SDL_SpinLock g_fr_init_spinlock;
static SDL_AtomicInt g_fr_in_flight;
static SDL_AtomicInt g_fr_injecting_depth;

/* =========================================================================
 * Locking & Fast-Path Mask Helpers
 * ========================================================================= */

static void FR_SetSessionThreadID(SDL_ThreadID tid)
{
    const Uint64 v = (Uint64)tid;
    SDL_SetAtomicU32(&g_fr.session_tid_hi, (Uint32)(v >> 32));
    SDL_SetAtomicU32(&g_fr.session_tid_lo, (Uint32)(v & 0xFFFFFFFFu));
}

static SDL_ThreadID FR_GetSessionThreadID(void)
{
    for (;;) {
        const Uint32 h1 = SDL_GetAtomicU32(&g_fr.session_tid_hi);
        const Uint32 l = SDL_GetAtomicU32(&g_fr.session_tid_lo);
        const Uint32 h2 = SDL_GetAtomicU32(&g_fr.session_tid_hi);
        if (h1 == h2) {
            return (SDL_ThreadID)(((Uint64)h1 << 32) | (Uint64)l);
        }
    }
}

static SDL_Mutex *FR_AcquireLockRef(void)
{
    SDL_AddAtomicInt(&g_fr_in_flight, 1);
    SDL_Mutex *m = (SDL_Mutex *)SDL_GetAtomicPointer(&g_fr.lock_ptr);
    if (!m) {
        SDL_AddAtomicInt(&g_fr_in_flight, -1);
        return NULL;
    }
    return m;
}

static SDL_Mutex *FR_EnsureLockRef(void)
{
    SDL_AddAtomicInt(&g_fr_in_flight, 1);
    SDL_Mutex *m = (SDL_Mutex *)SDL_GetAtomicPointer(&g_fr.lock_ptr);
    if (m) {
        return m;
    }
    SDL_LockSpinlock(&g_fr_init_spinlock);
    m = (SDL_Mutex *)SDL_GetAtomicPointer(&g_fr.lock_ptr);
    if (!m) {
        m = SDL_CreateMutex();
        if (m) {
            SDL_SetAtomicPointer(&g_fr.lock_ptr, m);
        }
    }
    SDL_UnlockSpinlock(&g_fr_init_spinlock);
    if (!m) {
        SDL_AddAtomicInt(&g_fr_in_flight, -1);
        return NULL;
    }
    return m;
}

static void FR_ReleaseLockRef(void)
{
    SDL_AddAtomicInt(&g_fr_in_flight, -1);
}

static void FR_UpdateHookMaskLocked(void)
{
    int mask = 0;

    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS) {
            mask |= SDL_FR_HOOK_EVENTS_RECORD;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) {
            mask |= SDL_FR_HOOK_CLOCK_RECORD;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) {
            mask |= SDL_FR_HOOK_RANDOM_RECORD;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_ASYNCIO) {
            mask |= SDL_FR_HOOK_ASYNCIO_RECORD;
        }
        if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER &&
            (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_DUMP_ON_ASSERT)) {
            mask |= SDL_FR_HOOK_DUMP_ON_ASSERT;
        }
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY) {
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS) {
            mask |= SDL_FR_HOOK_EVENTS_REPLAY;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) {
            mask |= SDL_FR_HOOK_CLOCK_REPLAY;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) {
            mask |= SDL_FR_HOOK_RANDOM_REPLAY;
        }
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_ASYNCIO) {
            mask |= SDL_FR_HOOK_ASYNCIO_REPLAY;
        }
    }

    SDL_SetAtomicInt(&SDL_flight_recorder_active_mask, mask);
}

/* =========================================================================
 * Little-Endian & Varint / ZigZag Safe Encoding/Decoding Helpers
 * ========================================================================= */

static void WriteU32LE(Uint8 *dst, Uint32 v)
{
    dst[0] = (Uint8)(v & 0xFFu);
    dst[1] = (Uint8)((v >> 8) & 0xFFu);
    dst[2] = (Uint8)((v >> 16) & 0xFFu);
    dst[3] = (Uint8)((v >> 24) & 0xFFu);
}

static void WriteU64LE(Uint8 *dst, Uint64 v)
{
    dst[0] = (Uint8)(v & 0xFFu);
    dst[1] = (Uint8)((v >> 8) & 0xFFu);
    dst[2] = (Uint8)((v >> 16) & 0xFFu);
    dst[3] = (Uint8)((v >> 24) & 0xFFu);
    dst[4] = (Uint8)((v >> 32) & 0xFFu);
    dst[5] = (Uint8)((v >> 40) & 0xFFu);
    dst[6] = (Uint8)((v >> 48) & 0xFFu);
    dst[7] = (Uint8)((v >> 56) & 0xFFu);
}

static Uint32 ReadU32LE(const Uint8 *src)
{
    return ((Uint32)src[0]) |
           ((Uint32)src[1] << 8) |
           ((Uint32)src[2] << 16) |
           ((Uint32)src[3] << 24);
}

static Uint64 ReadU64LE(const Uint8 *src)
{
    return ((Uint64)src[0]) |
           ((Uint64)src[1] << 8) |
           ((Uint64)src[2] << 16) |
           ((Uint64)src[3] << 24) |
           ((Uint64)src[4] << 32) |
           ((Uint64)src[5] << 40) |
           ((Uint64)src[6] << 48) |
           ((Uint64)src[7] << 56);
}

/* Unsigned ZigZag encoding for 64-bit signed/modular deltas (zero signed UB) */
static Uint64 ZigZagEncode64(Uint64 udiff)
{
    const Uint64 sign_mask = (udiff >> 63) ? ~((Uint64)0) : (Uint64)0;
    return (udiff << 1) ^ sign_mask;
}

static Uint64 ZigZagDecode64(Uint64 zz)
{
    const Uint64 mask = (zz & 1u) ? ~((Uint64)0) : (Uint64)0;
    return (zz >> 1) ^ mask;
}

static size_t WriteVarU64(Uint8 *dst, Uint64 v)
{
    size_t n = 0;
    while (v >= 0x80u) {
        dst[n++] = (Uint8)((v & 0x7Fu) | 0x80u);
        v >>= 7;
    }
    dst[n++] = (Uint8)v;
    return n;
}

static bool ReadVarU64(const Uint8 *src, size_t len, size_t *pos, Uint64 *out_val)
{
    Uint64 result = 0;
    unsigned int shift = 0;
    size_t p = *pos;

    for (unsigned int i = 0; i < 10; ++i) {
        if (p >= len) {
            return false;
        }
        const Uint8 b = src[p++];
        if (i == 9 && (b & 0x7Eu) != 0) {
            /* 10th byte may only supply bit 63 (value 0 or 1, no continuation bit). */
            return false;
        }
        result |= ((Uint64)(b & 0x7Fu)) << shift;
        if ((b & 0x80u) == 0) {
            *pos = p;
            *out_val = result;
            return true;
        }
        shift += 7;
    }
    return false;
}

/* =========================================================================
 * Dynamic Array Helpers (Overflow-Safe)
 * ========================================================================= */

static bool FR_GrowArray(void **ptr, size_t *cap, size_t needed, size_t elem_size)
{
    if (needed <= *cap) {
        return true;
    }
    if (elem_size == 0 || needed > SDL_SIZE_MAX / elem_size) {
        return SDL_OutOfMemory();
    }
    size_t new_cap = (*cap == 0) ? 32u : *cap;
    while (new_cap < needed) {
        if (new_cap > (SDL_SIZE_MAX / 2u) / elem_size) {
            new_cap = needed;
            break;
        }
        new_cap *= 2u;
    }
    void *new_ptr = SDL_realloc(*ptr, new_cap * elem_size);
    if (!new_ptr) {
        return false;
    }
    *ptr = new_ptr;
    *cap = new_cap;
    return true;
}

static bool FR_EnsureScratchLocked(size_t needed)
{
    if (needed <= g_fr.scratch_cap) {
        return true;
    }
    if (needed > SDLREC_MAX_RECORD_PAYLOAD + 32u) {
        return SDL_SetError("Flight recorder record exceeds maximum size");
    }
    size_t new_cap = (g_fr.scratch_cap == 0) ? 2048u : g_fr.scratch_cap;
    while (new_cap < needed) {
        new_cap *= 2u;
    }
    Uint8 *buf = (Uint8 *)SDL_realloc(g_fr.scratch_buf, new_cap);
    if (!buf) {
        return false;
    }
    g_fr.scratch_buf = buf;
    g_fr.scratch_cap = new_cap;
    return true;
}

/* =========================================================================
 * Event Payload Layout & Pointer-Bearing Event Serialization
 * ========================================================================= */

static size_t FR_GetEventStructSize(Uint32 type)
{
    switch (type) {
    case SDL_EVENT_QUIT:
        return sizeof(SDL_QuitEvent);
    case SDL_EVENT_TERMINATING:
    case SDL_EVENT_LOW_MEMORY:
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
    case SDL_EVENT_WILL_ENTER_FOREGROUND:
    case SDL_EVENT_DID_ENTER_FOREGROUND:
    case SDL_EVENT_LOCALE_CHANGED:
    case SDL_EVENT_SYSTEM_THEME_CHANGED:
    case SDL_EVENT_KEYMAP_CHANGED:
    case SDL_EVENT_SCREEN_KEYBOARD_SHOWN:
    case SDL_EVENT_SCREEN_KEYBOARD_HIDDEN:
        return sizeof(SDL_CommonEvent);
    case SDL_EVENT_DISPLAY_ORIENTATION:
    case SDL_EVENT_DISPLAY_ADDED:
    case SDL_EVENT_DISPLAY_REMOVED:
    case SDL_EVENT_DISPLAY_MOVED:
    case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
    case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
    case SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED:
        return sizeof(SDL_DisplayEvent);
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_METAL_VIEW_RESIZED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    case SDL_EVENT_WINDOW_HIT_TEST:
    case SDL_EVENT_WINDOW_ICCPROF_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
    case SDL_EVENT_WINDOW_OCCLUDED:
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
    case SDL_EVENT_WINDOW_DESTROYED:
    case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
    case SDL_EVENT_WINDOW_SETTINGS_CHANGED:
        return sizeof(SDL_WindowEvent);
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return sizeof(SDL_KeyboardEvent);
    case SDL_EVENT_TEXT_EDITING:
        return sizeof(SDL_TextEditingEvent);
    case SDL_EVENT_TEXT_INPUT:
        return sizeof(SDL_TextInputEvent);
    case SDL_EVENT_KEYBOARD_ADDED:
    case SDL_EVENT_KEYBOARD_REMOVED:
        return sizeof(SDL_KeyboardDeviceEvent);
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        return sizeof(SDL_TextEditingCandidatesEvent);
    case SDL_EVENT_MOUSE_MOTION:
        return sizeof(SDL_MouseMotionEvent);
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return sizeof(SDL_MouseButtonEvent);
    case SDL_EVENT_MOUSE_WHEEL:
        return sizeof(SDL_MouseWheelEvent);
    case SDL_EVENT_MOUSE_ADDED:
    case SDL_EVENT_MOUSE_REMOVED:
        return sizeof(SDL_MouseDeviceEvent);
    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
        return sizeof(SDL_JoyAxisEvent);
    case SDL_EVENT_JOYSTICK_BALL_MOTION:
        return sizeof(SDL_JoyBallEvent);
    case SDL_EVENT_JOYSTICK_HAT_MOTION:
        return sizeof(SDL_JoyHatEvent);
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
        return sizeof(SDL_JoyButtonEvent);
    case SDL_EVENT_JOYSTICK_ADDED:
    case SDL_EVENT_JOYSTICK_REMOVED:
    case SDL_EVENT_JOYSTICK_UPDATE_COMPLETE:
        return sizeof(SDL_JoyDeviceEvent);
    case SDL_EVENT_JOYSTICK_BATTERY_UPDATED:
        return sizeof(SDL_JoyBatteryEvent);
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return sizeof(SDL_GamepadAxisEvent);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return sizeof(SDL_GamepadButtonEvent);
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_GAMEPAD_REMAPPED:
    case SDL_EVENT_GAMEPAD_UPDATE_COMPLETE:
    case SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED:
        return sizeof(SDL_GamepadDeviceEvent);
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        return sizeof(SDL_GamepadTouchpadEvent);
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
        return sizeof(SDL_GamepadSensorEvent);
    case SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH:
    case SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE:
        return sizeof(SDL_GamepadCapSenseEvent);
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED:
        return sizeof(SDL_TouchFingerEvent);
    case SDL_EVENT_PINCH_BEGIN:
    case SDL_EVENT_PINCH_UPDATE:
    case SDL_EVENT_PINCH_END:
        return sizeof(SDL_PinchFingerEvent);
    case SDL_EVENT_HOLD_BEGIN:
    case SDL_EVENT_HOLD_END:
        return sizeof(SDL_HoldFingerEvent);
    case SDL_EVENT_CLIPBOARD_UPDATE:
        return sizeof(SDL_ClipboardEvent);
    case SDL_EVENT_DROP_FILE:
    case SDL_EVENT_DROP_TEXT:
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_COMPLETE:
    case SDL_EVENT_DROP_POSITION:
    case SDL_EVENT_DROP_WINDOW:
        return sizeof(SDL_DropEvent);
    case SDL_EVENT_AUDIO_DEVICE_ADDED:
    case SDL_EVENT_AUDIO_DEVICE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
    case SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED:
        return sizeof(SDL_AudioDeviceEvent);
    case SDL_EVENT_SENSOR_UPDATE:
        return sizeof(SDL_SensorEvent);
    case SDL_EVENT_LOCATION:
        return sizeof(SDL_LocationEvent);
    case SDL_EVENT_PEN_PROXIMITY_IN:
    case SDL_EVENT_PEN_PROXIMITY_OUT:
        return sizeof(SDL_PenProximityEvent);
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
        return sizeof(SDL_PenTouchEvent);
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
        return sizeof(SDL_PenButtonEvent);
    case SDL_EVENT_PEN_MOTION:
        return sizeof(SDL_PenMotionEvent);
    case SDL_EVENT_PEN_AXIS:
        return sizeof(SDL_PenAxisEvent);
    case SDL_EVENT_CAMERA_DEVICE_ADDED:
    case SDL_EVENT_CAMERA_DEVICE_REMOVED:
    case SDL_EVENT_CAMERA_DEVICE_APPROVED:
    case SDL_EVENT_CAMERA_DEVICE_DENIED:
        return sizeof(SDL_CameraDeviceEvent);
    case SDL_EVENT_NOTIFICATION_ACTION_INVOKED:
    case SDL_EVENT_NOTIFICATION_DISMISSED:
        return sizeof(SDL_NotificationEvent);
    case SDL_EVENT_RENDER_TARGETS_RESET:
    case SDL_EVENT_RENDER_DEVICE_RESET:
    case SDL_EVENT_RENDER_DEVICE_LOST:
        return sizeof(SDL_RenderEvent);
    default:
        if (type >= SDL_EVENT_USER && type <= SDL_EVENT_LAST) {
            return sizeof(SDL_UserEvent);
        }
        return sizeof(SDL_CommonEvent);
    }
}

static Uint8 FR_GetEventStringKind(Uint32 type)
{
    switch (type) {
    case SDL_EVENT_TEXT_INPUT:
        return SDLREC_EVSTR_TEXT_INPUT;
    case SDL_EVENT_TEXT_EDITING:
        return SDLREC_EVSTR_TEXT_EDITING;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        return SDLREC_EVSTR_EDIT_CANDIDATES;
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_FILE:
    case SDL_EVENT_DROP_TEXT:
    case SDL_EVENT_DROP_COMPLETE:
    case SDL_EVENT_DROP_POSITION:
    case SDL_EVENT_DROP_WINDOW:
        return SDLREC_EVSTR_DROP;
    case SDL_EVENT_CLIPBOARD_UPDATE:
        return SDLREC_EVSTR_CLIPBOARD;
    case SDL_EVENT_NOTIFICATION_ACTION_INVOKED:
    case SDL_EVENT_NOTIFICATION_DISMISSED:
        return SDLREC_EVSTR_NOTIFICATION;
    default:
        return SDLREC_EVSTR_NONE;
    }
}

static void FR_SanitizeBoolField(bool *field)
{
    unsigned char raw = 0;
    SDL_memcpy(&raw, field, sizeof(raw));
    *field = (raw != 0);
}

static void FR_SanitizeEventBools(SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        FR_SanitizeBoolField(&ev->key.down);
        FR_SanitizeBoolField(&ev->key.repeat);
        break;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        FR_SanitizeBoolField(&ev->edit_candidates.horizontal);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        FR_SanitizeBoolField(&ev->button.down);
        break;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
        FR_SanitizeBoolField(&ev->jbutton.down);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        FR_SanitizeBoolField(&ev->gbutton.down);
        break;
    case SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH:
    case SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE:
        FR_SanitizeBoolField(&ev->gcapsense.down);
        break;
    case SDL_EVENT_AUDIO_DEVICE_ADDED:
    case SDL_EVENT_AUDIO_DEVICE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
    case SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED:
        FR_SanitizeBoolField(&ev->adevice.recording);
        break;
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
        FR_SanitizeBoolField(&ev->ptouch.eraser);
        FR_SanitizeBoolField(&ev->ptouch.down);
        break;
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
        FR_SanitizeBoolField(&ev->pbutton.down);
        break;
    case SDL_EVENT_CLIPBOARD_UPDATE:
        FR_SanitizeBoolField(&ev->clipboard.owner);
        break;
    default:
        break;
    }
}

static void FR_ZeroEventPointers(SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_EVENT_TEXT_INPUT:
        ev->text.text = NULL;
        break;
    case SDL_EVENT_TEXT_EDITING:
        ev->edit.text = NULL;
        break;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        ev->edit_candidates.candidates = NULL;
        break;
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_FILE:
    case SDL_EVENT_DROP_TEXT:
    case SDL_EVENT_DROP_COMPLETE:
    case SDL_EVENT_DROP_POSITION:
    case SDL_EVENT_DROP_WINDOW:
        ev->drop.source = NULL;
        ev->drop.data = NULL;
        break;
    case SDL_EVENT_CLIPBOARD_UPDATE:
        ev->clipboard.mime_types = NULL;
        break;
    case SDL_EVENT_NOTIFICATION_ACTION_INVOKED:
    case SDL_EVENT_NOTIFICATION_DISMISSED:
        ev->notification.action_id = NULL;
        break;
    default:
        if (ev->type >= SDL_EVENT_USER && ev->type <= SDL_EVENT_LAST) {
            ev->user.data1 = NULL;
            ev->user.data2 = NULL;
        }
        break;
    }
}

/* =========================================================================
 * Header Builder & Ring Buffer Circular Operations
 * ========================================================================= */

static void FR_BuildHeader(Uint8 hdr[SDLREC_HEADER_SIZE],
                           SDL_FlightRecorderFlags capture_flags,
                           Uint32 header_flags,
                           Uint64 perf_frequency,
                           Uint64 initial_ticks_ns,
                           Uint64 initial_perf_counter,
                           Uint64 initial_prng_seed,
                           Uint32 app_name_len)
{
    SDL_memset(hdr, 0, SDLREC_HEADER_SIZE);
    SDL_memcpy(hdr + 0, SDLREC_MAGIC, SDLREC_MAGIC_LEN);
    WriteU32LE(hdr + 8, SDLREC_VERSION);
    WriteU32LE(hdr + 12, SDLREC_HEADER_SIZE);
    WriteU32LE(hdr + 16, capture_flags);
    WriteU32LE(hdr + 20, header_flags);
    WriteU64LE(hdr + 24, perf_frequency);
    WriteU64LE(hdr + 32, initial_ticks_ns);
    WriteU64LE(hdr + 40, initial_perf_counter);
    WriteU64LE(hdr + 48, initial_prng_seed);
    WriteU32LE(hdr + 56, app_name_len);
    const Uint32 crc = SDL_crc32(0, hdr, 60);
    WriteU32LE(hdr + 60, crc);
}

static void FR_RingReadBytes(size_t offset, Uint8 *dst, size_t len)
{
    const size_t cap = g_fr.ring_capacity;
    size_t pos = offset % cap;
    size_t first = SDL_min(len, cap - pos);
    SDL_memcpy(dst, g_fr.ring_buf + pos, first);
    if (len > first) {
        SDL_memcpy(dst + first, g_fr.ring_buf, len - first);
    }
}

static void FR_RingWriteBytes(size_t offset, const Uint8 *src, size_t len)
{
    const size_t cap = g_fr.ring_capacity;
    size_t pos = offset % cap;
    size_t first = SDL_min(len, cap - pos);
    SDL_memcpy(g_fr.ring_buf + pos, src, first);
    if (len > first) {
        SDL_memcpy(g_fr.ring_buf, src + first, len - first);
    }
}

/* Evicts the single oldest framed record from the ring buffer, updating
 * surviving clock/PRNG base state so any later snapshot stays replayable. */
static bool FR_RingEvictOldestLocked(void)
{
    if (g_fr.ring_used < 4u) {
        g_fr.ring_head = 0;
        g_fr.ring_tail = 0;
        g_fr.ring_used = 0;
        return false;
    }

    Uint8 len_bytes[4];
    FR_RingReadBytes(g_fr.ring_head, len_bytes, 4);
    const Uint32 rec_len = ReadU32LE(len_bytes);
    const size_t entry_total = (size_t)rec_len + 4u;
    if (rec_len == 0 || entry_total > g_fr.ring_used) {
        /* Defensive reset on impossible internal inconsistency */
        g_fr.ring_head = 0;
        g_fr.ring_tail = 0;
        g_fr.ring_used = 0;
        return false;
    }

    /* Inspect record tag + small payload to update surviving base state */
    Uint8 tag = 0;
    FR_RingReadBytes((g_fr.ring_head + 4u) % g_fr.ring_capacity, &tag, 1);

    if (tag == SDLREC_TAG_CLOCK_TICKS_NS || tag == SDLREC_TAG_CLOCK_PERF || tag == SDLREC_TAG_PRNG_SEED) {
        Uint8 small_buf[64];
        const size_t to_read = SDL_min((size_t)rec_len, sizeof(small_buf));
        FR_RingReadBytes((g_fr.ring_head + 4u) % g_fr.ring_capacity, small_buf, to_read);
        size_t pos = 1;
        Uint64 payload_len = 0;
        if (ReadVarU64(small_buf, to_read, &pos, &payload_len) && payload_len <= (Uint64)(to_read - pos)) {
            const size_t rec_end = pos + (size_t)payload_len;
            if (tag == SDLREC_TAG_CLOCK_TICKS_NS) {
                Uint64 zz = 0, rep = 0;
                if (ReadVarU64(small_buf, rec_end, &pos, &zz) &&
                    ReadVarU64(small_buf, rec_end, &pos, &rep)) {
                    const Uint64 delta = ZigZagDecode64(zz);
                    g_fr.ring_base_ticks_ns += delta * (rep + 1u);
                }
            } else if (tag == SDLREC_TAG_CLOCK_PERF) {
                Uint64 zz = 0, rep = 0;
                if (ReadVarU64(small_buf, rec_end, &pos, &zz) &&
                    ReadVarU64(small_buf, rec_end, &pos, &rep)) {
                    const Uint64 delta = ZigZagDecode64(zz);
                    g_fr.ring_base_perf_counter += delta * (rep + 1u);
                }
            } else if (tag == SDLREC_TAG_PRNG_SEED && payload_len == 8u) {
                g_fr.ring_base_prng_seed = ReadU64LE(small_buf + pos);
            }
        }
    } else if (tag == SDLREC_TAG_EVENT && g_fr.ring_event_count > 0) {
        g_fr.ring_event_count--;
    } else if (tag == SDLREC_TAG_FRAME_STEP && g_fr.ring_frame_count > 0) {
        g_fr.ring_frame_count--;
    }

    g_fr.ring_head = (g_fr.ring_head + entry_total) % g_fr.ring_capacity;
    g_fr.ring_used -= entry_total;
    if (g_fr.ring_record_count > 0) {
        g_fr.ring_record_count--;
    }
    g_fr.stats.ring_overwrites++;
    g_fr.stats.bytes_written = g_fr.ring_used;
    return true;
}

/* =========================================================================
 * Low-Level Record Emission (Streams to IO or Ring Buffer)
 * ========================================================================= */

static bool FR_WriteRawStreamLocked(const void *data, size_t len)
{
    if (!g_fr.io || g_fr.io_error) {
        return false;
    }
    if (len == 0) {
        return true;
    }
    if (SDL_WriteIO(g_fr.io, data, len) != len) {
        g_fr.io_error = true;
        return false;
    }
    g_fr.stream_crc32 = SDL_crc32(g_fr.stream_crc32, data, len);
    g_fr.stats.bytes_written += len;
    return true;
}

static bool FR_EmitRecordLocked(Uint8 tag, const Uint8 *payload, size_t payload_len)
{
    if (payload_len > SDLREC_MAX_RECORD_PAYLOAD) {
        return SDL_SetError("Flight recorder record payload too large");
    }

    Uint8 rec_hdr[16];
    rec_hdr[0] = tag;
    const size_t var_len = WriteVarU64(rec_hdr + 1, (Uint64)payload_len);
    const size_t rec_hdr_len = 1u + var_len;
    const size_t total_rec_len = rec_hdr_len + payload_len;

    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD) {
        if (!FR_WriteRawStreamLocked(rec_hdr, rec_hdr_len)) {
            return false;
        }
        if (payload_len > 0 && !FR_WriteRawStreamLocked(payload, payload_len)) {
            return false;
        }
        if (tag != SDLREC_TAG_FOOTER) {
            g_fr.total_records_written++;
        }
        return true;
    }

    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        const size_t framed_len = 4u + total_rec_len;
        if (!g_fr.ring_buf || framed_len > g_fr.ring_capacity) {
            /* Single record larger than entire ring buffer: skip safely */
            return false;
        }
        while (g_fr.ring_capacity - g_fr.ring_used < framed_len) {
            if (!FR_RingEvictOldestLocked()) {
                break;
            }
        }
        Uint8 frame_len_le[4];
        WriteU32LE(frame_len_le, (Uint32)total_rec_len);
        FR_RingWriteBytes(g_fr.ring_tail, frame_len_le, 4u);
        g_fr.ring_tail = (g_fr.ring_tail + 4u) % g_fr.ring_capacity;
        FR_RingWriteBytes(g_fr.ring_tail, rec_hdr, rec_hdr_len);
        g_fr.ring_tail = (g_fr.ring_tail + rec_hdr_len) % g_fr.ring_capacity;
        if (payload_len > 0) {
            FR_RingWriteBytes(g_fr.ring_tail, payload, payload_len);
            g_fr.ring_tail = (g_fr.ring_tail + payload_len) % g_fr.ring_capacity;
        }
        g_fr.ring_used += framed_len;
        g_fr.ring_record_count++;
        if (tag == SDLREC_TAG_EVENT) {
            g_fr.ring_event_count++;
        } else if (tag == SDLREC_TAG_FRAME_STEP) {
            g_fr.ring_frame_count++;
        }
        g_fr.stats.bytes_written = g_fr.ring_used;
        return true;
    }

    return false;
}

static bool FR_FlushTicksRLELocked(void)
{
    if (!g_fr.pending_ticks_rle) {
        return true;
    }
    Uint8 buf[24];
    size_t pos = 0;
    pos += WriteVarU64(buf + pos, ZigZagEncode64(g_fr.pending_ticks_delta));
    pos += WriteVarU64(buf + pos, g_fr.pending_ticks_repeat);
    g_fr.pending_ticks_rle = false;
    g_fr.pending_ticks_delta = 0;
    g_fr.pending_ticks_repeat = 0;
    return FR_EmitRecordLocked(SDLREC_TAG_CLOCK_TICKS_NS, buf, pos);
}

static bool FR_FlushPerfRLELocked(void)
{
    if (!g_fr.pending_perf_rle) {
        return true;
    }
    Uint8 buf[24];
    size_t pos = 0;
    pos += WriteVarU64(buf + pos, ZigZagEncode64(g_fr.pending_perf_delta));
    pos += WriteVarU64(buf + pos, g_fr.pending_perf_repeat);
    g_fr.pending_perf_rle = false;
    g_fr.pending_perf_delta = 0;
    g_fr.pending_perf_repeat = 0;
    return FR_EmitRecordLocked(SDLREC_TAG_CLOCK_PERF, buf, pos);
}

static bool FR_FlushPendingRLELocked(void)
{
    const bool ok1 = FR_FlushTicksRLELocked();
    const bool ok2 = FR_FlushPerfRLELocked();
    return ok1 && ok2;
}

/* =========================================================================
 * Replay Plan Cleanup & Strict Untrusted-Input Parser / Validator
 * ========================================================================= */

static void FR_DestroyReplayPlan(SDL_FlightReplayPlan *plan)
{
    if (!plan) {
        return;
    }
    for (size_t i = 0; i < plan->num_events; ++i) {
        SDL_free(plan->events[i].str1);
        SDL_free(plan->events[i].str2);
        if (plan->events[i].str_array) {
            for (Sint32 j = 0; j < plan->events[i].str_array_count; ++j) {
                SDL_free(plan->events[i].str_array[j]);
            }
            SDL_free(plan->events[i].str_array);
        }
    }
    SDL_free(plan->events);
    SDL_free(plan->batches);
    SDL_free(plan->ticks_entries);
    SDL_free(plan->perf_entries);
    SDL_free(plan->prng_seeds);
    SDL_free(plan->asyncio_records);
    SDL_free(plan->state_hashes);
    for (size_t i = 0; i < plan->num_markers; ++i) {
        SDL_free(plan->markers[i].label);
    }
    SDL_free(plan->markers);
    SDL_free(plan);
}

static bool FR_ReadBoundedString(const Uint8 *buf, size_t end, size_t *pos, size_t max_len, bool allow_null_flag, char **out_str)
{
    if (out_str) {
        *out_str = NULL;
    }
    if (allow_null_flag) {
        if (*pos >= end) {
            return false;
        }
        const Uint8 present = buf[(*pos)++];
        if (present == 0) {
            return true;
        }
        if (present != 1) {
            return false;
        }
    }
    Uint64 slen = 0;
    if (!ReadVarU64(buf, end, pos, &slen)) {
        return false;
    }
    if (slen > max_len || slen > end - *pos) {
        return false;
    }
    /* Reject embedded NUL bytes inside UTF-8 string payloads */
    for (Uint64 i = 0; i < slen; ++i) {
        if (buf[*pos + (size_t)i] == '\0') {
            return false;
        }
    }
    if (out_str) {
        char *copy = (char *)SDL_malloc((size_t)slen + 1u);
        if (!copy) {
            return false;
        }
        if (slen > 0) {
            SDL_memcpy(copy, buf + *pos, (size_t)slen);
        }
        copy[slen] = '\0';
        *out_str = copy;
    }
    *pos += (size_t)slen;
    return true;
}

static bool FR_ReadBoundedStringArray(const Uint8 *buf, size_t end, size_t *pos, char ***out_arr, Sint32 *out_count)
{
    if (out_arr) {
        *out_arr = NULL;
    }
    if (out_count) {
        *out_count = 0;
    }
    Uint64 count = 0;
    if (!ReadVarU64(buf, end, pos, &count)) {
        return false;
    }
    if (count > SDLREC_MAX_STRING_ARRAY) {
        return false;
    }
    char **arr = NULL;
    if (out_arr && count > 0) {
        arr = (char **)SDL_calloc((size_t)count, sizeof(char *));
        if (!arr) {
            return false;
        }
    }
    for (Uint64 i = 0; i < count; ++i) {
        char *s = NULL;
        if (!FR_ReadBoundedString(buf, end, pos, SDLREC_MAX_STRING_LEN, false, out_arr ? &s : NULL)) {
            if (arr) {
                for (Uint64 j = 0; j < i; ++j) {
                    SDL_free(arr[j]);
                }
                SDL_free(arr);
            }
            return false;
        }
        if (arr) {
            arr[i] = s;
        }
    }
    if (out_arr) {
        *out_arr = arr;
    }
    if (out_count) {
        *out_count = (Sint32)count;
    }
    return true;
}

static bool FR_AppendBatch(SDL_FlightReplayPlan *plan, size_t start_idx, size_t count)
{
    if (!FR_GrowArray((void **)&plan->batches, &plan->cap_batches, plan->num_batches + 1u, sizeof(SDL_FlightEventBatch))) {
        return false;
    }
    plan->batches[plan->num_batches].start_index = start_idx;
    plan->batches[plan->num_batches].count = count;
    plan->num_batches++;
    return true;
}

/* Reads an entire SDL_IOStream into a bounded buffer (<= SDLREC_MAX_TRACE_BYTES). */
static Uint8 *FR_ReadAllBounded(SDL_IOStream *src, size_t *out_len)
{
    *out_len = 0;
    Sint64 sz = SDL_GetIOSize(src);
    if (sz >= 0) {
        const Sint64 cur = SDL_TellIO(src);
        if (cur > 0) {
            if (cur > sz) {
                SDL_SetError("Flight recording stream offset exceeds stream size");
                return NULL;
            }
            sz -= cur;
        }
        if ((Uint64)sz > SDLREC_MAX_TRACE_BYTES) {
            SDL_SetError("Flight recording exceeds maximum allowed size (%u bytes)", SDLREC_MAX_TRACE_BYTES);
            return NULL;
        }
        if ((Uint64)sz < SDLREC_HEADER_SIZE) {
            SDL_SetError("Flight recording is truncated (smaller than header)");
            return NULL;
        }
        Uint8 *buf = (Uint8 *)SDL_malloc((size_t)sz);
        if (!buf) {
            return NULL;
        }
        size_t total = 0;
        while (total < (size_t)sz) {
            const size_t got = SDL_ReadIO(src, buf + total, (size_t)sz - total);
            if (got == 0) {
                break;
            }
            total += got;
        }
        if (total != (size_t)sz) {
            SDL_free(buf);
            SDL_SetError("Unexpected EOF while reading flight recording");
            return NULL;
        }
        *out_len = total;
        return buf;
    }

    /* Non-seekable stream: grow safely up to SDLREC_MAX_TRACE_BYTES */
    size_t cap = 4096u;
    size_t len = 0;
    Uint8 *buf = (Uint8 *)SDL_malloc(cap);
    if (!buf) {
        return NULL;
    }
    for (;;) {
        if (len == cap) {
            if (cap >= SDLREC_MAX_TRACE_BYTES) {
                Uint8 extra = 0;
                const size_t probe = SDL_ReadIO(src, &extra, 1u);
                if (probe > 0) {
                    SDL_free(buf);
                    SDL_SetError("Flight recording stream exceeds maximum allowed size");
                    return NULL;
                }
                if (SDL_GetIOStatus(src) == SDL_IO_STATUS_ERROR) {
                    SDL_free(buf);
                    SDL_SetError("I/O error while reading flight recording");
                    return NULL;
                }
                break;
            }
            size_t next_cap = (cap > SDLREC_MAX_TRACE_BYTES / 2u) ? SDLREC_MAX_TRACE_BYTES : (cap * 2u);
            Uint8 *nb = (Uint8 *)SDL_realloc(buf, next_cap);
            if (!nb) {
                SDL_free(buf);
                return NULL;
            }
            buf = nb;
            cap = next_cap;
        }
        const size_t got = SDL_ReadIO(src, buf + len, cap - len);
        if (got == 0) {
            if (SDL_GetIOStatus(src) == SDL_IO_STATUS_ERROR) {
                SDL_free(buf);
                SDL_SetError("I/O error while reading flight recording");
                return NULL;
            }
            break;
        }
        len += got;
    }
    if (len < SDLREC_HEADER_SIZE) {
        SDL_free(buf);
        SDL_SetError("Flight recording is truncated (smaller than header)");
        return NULL;
    }
    *out_len = len;
    return buf;
}

static bool FR_ParseAndValidateBuffer(const Uint8 *data, size_t len, bool build_plan,
                                      SDL_FlightReplayPlan **out_plan,
                                      SDL_FlightRecorderStats *out_stats)
{
    if (out_plan) {
        *out_plan = NULL;
    }
    if (len < SDLREC_HEADER_SIZE) {
        return SDL_SetError("Flight recording truncated: missing header");
    }

    /* 1. Validate magic, version, header size, header CRC32 */
    if (SDL_memcmp(data, SDLREC_MAGIC, SDLREC_MAGIC_LEN) != 0) {
        return SDL_SetError("Invalid flight recording magic header");
    }
    const Uint32 version = ReadU32LE(data + 8);
    if (version != SDLREC_VERSION) {
        return SDL_SetError("Unsupported flight recording format version: %" SDL_PRIu32, version);
    }
    const Uint32 header_size = ReadU32LE(data + 12);
    if (header_size != SDLREC_HEADER_SIZE) {
        return SDL_SetError("Invalid flight recording header size: %" SDL_PRIu32, header_size);
    }
    const Uint32 expected_hdr_crc = ReadU32LE(data + 60);
    const Uint32 actual_hdr_crc = SDL_crc32(0, data, 60);
    if (expected_hdr_crc != actual_hdr_crc) {
        return SDL_SetError("Flight recording header CRC32 mismatch");
    }

    const SDL_FlightRecorderFlags capture_flags = ReadU32LE(data + 16);
    const Uint32 header_flags = ReadU32LE(data + 20);
    const Uint64 perf_freq = ReadU64LE(data + 24);
    const Uint64 init_ticks_ns = ReadU64LE(data + 32);
    const Uint64 init_perf = ReadU64LE(data + 40);
    const Uint64 init_seed = ReadU64LE(data + 48);
    const Uint32 app_name_len = ReadU32LE(data + 56);

    if (perf_freq == 0) {
        return SDL_SetError("Invalid flight recording performance frequency (0)");
    }
    if (app_name_len > SDLREC_MAX_APP_NAME_LEN) {
        return SDL_SetError("Invalid flight recording app_name_len (%" SDL_PRIu32 ")", app_name_len);
    }
    if ((size_t)header_size + (size_t)app_name_len > len) {
        return SDL_SetError("Flight recording truncated inside app name");
    }
    for (Uint32 i = 0; i < app_name_len; ++i) {
        if (data[header_size + i] == '\0') {
            return SDL_SetError("Flight recording app name contains embedded NUL");
        }
    }

    SDL_FlightReplayPlan *plan = NULL;
    if (build_plan) {
        plan = (SDL_FlightReplayPlan *)SDL_calloc(1, sizeof(*plan));
        if (!plan) {
            return false;
        }
        plan->trace_flags = capture_flags;
        plan->perf_frequency = perf_freq;
        plan->initial_ticks_ns = init_ticks_ns;
        plan->initial_perf_counter = init_perf;
        plan->initial_prng_seed = init_seed;
        plan->cur_ticks_ns = init_ticks_ns;
        plan->cur_perf_counter = init_perf;
        plan->total_bytes = len;
        plan->from_ringbuffer = ((header_flags & SDLREC_HDRFLAG_FROM_RINGBUFFER) != 0);
    }

    SDL_FlightRecorderStats stats;
    SDL_zero(stats);
    stats.mode = (header_flags & SDLREC_HDRFLAG_FROM_RINGBUFFER) ? SDL_FLIGHT_RECORDER_MODE_RINGBUFFER : SDL_FLIGHT_RECORDER_MODE_RECORD;
    stats.flags = capture_flags;
    stats.bytes_read = len;
    stats.recorded_perf_frequency = perf_freq;
    stats.initial_seed = init_seed;

    size_t pos = (size_t)header_size + (size_t)app_name_len;
    Uint64 record_count = 0;
    size_t batch_start = 0;
    bool seen_footer = false;

    while (pos < len) {
        if (seen_footer) {
            FR_DestroyReplayPlan(plan);
            return SDL_SetError("Unexpected trailing bytes after flight recording footer");
        }
        if (record_count >= SDLREC_MAX_RECORDS) {
            FR_DestroyReplayPlan(plan);
            return SDL_SetError("Flight recording exceeds maximum record count");
        }

        const size_t rec_start = pos;
        const Uint8 tag = data[pos++];
        Uint64 payload_len64 = 0;
        if (!ReadVarU64(data, len, &pos, &payload_len64)) {
            FR_DestroyReplayPlan(plan);
            return SDL_SetError("Malformed record length varint in flight recording");
        }
        if (payload_len64 > SDLREC_MAX_RECORD_PAYLOAD || payload_len64 > (Uint64)(len - pos)) {
            FR_DestroyReplayPlan(plan);
            return SDL_SetError("Truncated or oversized record payload in flight recording");
        }
        const size_t payload_end = pos + (size_t)payload_len64;

        switch (tag) {
        case SDLREC_TAG_FRAME_STEP: {
            Uint64 frame_idx = 0, dt_ns = 0;
            if (!ReadVarU64(data, payload_end, &pos, &frame_idx) ||
                !ReadVarU64(data, payload_end, &pos, &dt_ns) ||
                pos != payload_end) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed FRAME_STEP record in flight recording");
            }
            stats.frame_count++;
            if (plan) {
                plan->total_frames++;
                if (plan->num_events > batch_start) {
                    if (!FR_AppendBatch(plan, batch_start, plan->num_events - batch_start)) {
                        FR_DestroyReplayPlan(plan);
                        return false;
                    }
                    batch_start = plan->num_events;
                }
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_EVENT: {
            if (payload_end - pos < 4u) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Truncated EVENT header in flight recording");
            }
            const Uint32 ev_type = ReadU32LE(data + pos);
            pos += 4u;
            if (ev_type == SDL_EVENT_POLL_SENTINEL || ev_type > SDL_EVENT_LAST) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Invalid event type (0x%" SDL_PRIx32 ") in flight recording", ev_type);
            }
            Uint64 ev_ts = 0;
            Uint64 raw_len64 = 0;
            if (!ReadVarU64(data, payload_end, &pos, &ev_ts) ||
                !ReadVarU64(data, payload_end, &pos, &raw_len64)) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed EVENT metadata in flight recording");
            }
            if (raw_len64 > sizeof(SDL_Event) || raw_len64 > (Uint64)(payload_end - pos)) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Invalid EVENT body size (%llu) in flight recording", (unsigned long long)raw_len64);
            }

            SDL_Event ev;
            SDL_zero(ev);
            if (raw_len64 > 0) {
                SDL_memcpy(&ev, data + pos, (size_t)raw_len64);
                pos += (size_t)raw_len64;
            }
            ev.type = ev_type;
            ev.common.timestamp = ev_ts;
            FR_ZeroEventPointers(&ev);
            FR_SanitizeEventBools(&ev);

            if (pos >= payload_end) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Missing EVENT string-kind byte in flight recording");
            }
            const Uint8 str_kind = data[pos++];
            const Uint8 expected_kind = FR_GetEventStringKind(ev_type);
            if (str_kind != expected_kind) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Mismatched EVENT string-kind (%u vs %u)", (unsigned)str_kind, (unsigned)expected_kind);
            }

            char *str1 = NULL;
            char *str2 = NULL;
            char **str_arr = NULL;
            Sint32 str_arr_count = 0;
            bool str_ok = true;

            switch (str_kind) {
            case SDLREC_EVSTR_NONE:
                break;
            case SDLREC_EVSTR_TEXT_INPUT:
            case SDLREC_EVSTR_TEXT_EDITING:
            case SDLREC_EVSTR_NOTIFICATION:
                str_ok = FR_ReadBoundedString(data, payload_end, &pos, SDLREC_MAX_STRING_LEN, true, plan ? &str1 : NULL);
                break;
            case SDLREC_EVSTR_DROP:
                str_ok = FR_ReadBoundedString(data, payload_end, &pos, SDLREC_MAX_STRING_LEN, true, plan ? &str1 : NULL) &&
                         FR_ReadBoundedString(data, payload_end, &pos, SDLREC_MAX_STRING_LEN, true, plan ? &str2 : NULL);
                break;
            case SDLREC_EVSTR_EDIT_CANDIDATES:
            case SDLREC_EVSTR_CLIPBOARD:
                str_ok = FR_ReadBoundedStringArray(data, payload_end, &pos, plan ? &str_arr : NULL, plan ? &str_arr_count : NULL);
                break;
            default:
                str_ok = false;
                break;
            }

            if (!str_ok || pos != payload_end) {
                SDL_free(str1);
                SDL_free(str2);
                if (str_arr) {
                    for (Sint32 j = 0; j < str_arr_count; ++j) {
                        SDL_free(str_arr[j]);
                    }
                    SDL_free(str_arr);
                }
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed EVENT string payload in flight recording");
            }

            if (plan) {
                if (!FR_GrowArray((void **)&plan->events, &plan->cap_events, plan->num_events + 1u, sizeof(SDL_FlightReplayEvent))) {
                    SDL_free(str1);
                    SDL_free(str2);
                    if (str_arr) {
                        for (Sint32 j = 0; j < str_arr_count; ++j) {
                            SDL_free(str_arr[j]);
                        }
                        SDL_free(str_arr);
                    }
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                SDL_FlightReplayEvent *re = &plan->events[plan->num_events++];
                SDL_copyp(&re->event, &ev);
                re->str_kind = str_kind;
                re->str1 = str1;
                re->str2 = str2;
                re->str_array = str_arr;
                re->str_array_count = str_arr_count;
                if (str_kind == SDLREC_EVSTR_EDIT_CANDIDATES) {
                    re->event.edit_candidates.num_candidates = str_arr_count;
                } else if (str_kind == SDLREC_EVSTR_CLIPBOARD) {
                    re->event.clipboard.num_mime_types = str_arr_count;
                }
            }
            stats.event_count++;
            record_count++;
            break;
        }
        case SDLREC_TAG_CLOCK_TICKS_NS: {
            Uint64 zz = 0, rep = 0;
            if (!ReadVarU64(data, payload_end, &pos, &zz) ||
                !ReadVarU64(data, payload_end, &pos, &rep) ||
                pos != payload_end ||
                rep > SDL_MAX_UINT32) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed CLOCK_TICKS_NS record in flight recording");
            }
            const Uint64 count = rep + 1u;
            if (stats.clock_samples > SDL_MAX_UINT64 - count) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Clock sample count overflow in flight recording");
            }
            stats.clock_samples += count;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->ticks_entries, &plan->cap_ticks_entries, plan->num_ticks_entries + 1u, sizeof(SDL_FlightClockEntry))) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                plan->ticks_entries[plan->num_ticks_entries].delta = ZigZagDecode64(zz);
                plan->ticks_entries[plan->num_ticks_entries].repeat = rep;
                plan->num_ticks_entries++;
                plan->total_ticks_samples += count;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_CLOCK_PERF: {
            Uint64 zz = 0, rep = 0;
            if (!ReadVarU64(data, payload_end, &pos, &zz) ||
                !ReadVarU64(data, payload_end, &pos, &rep) ||
                pos != payload_end ||
                rep > SDL_MAX_UINT32) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed CLOCK_PERF record in flight recording");
            }
            const Uint64 count = rep + 1u;
            if (stats.clock_samples > SDL_MAX_UINT64 - count) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Clock sample count overflow in flight recording");
            }
            stats.clock_samples += count;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->perf_entries, &plan->cap_perf_entries, plan->num_perf_entries + 1u, sizeof(SDL_FlightClockEntry))) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                plan->perf_entries[plan->num_perf_entries].delta = ZigZagDecode64(zz);
                plan->perf_entries[plan->num_perf_entries].repeat = rep;
                plan->num_perf_entries++;
                plan->total_perf_samples += count;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_PRNG_SEED: {
            if (payload_end - pos != 8u) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed PRNG_SEED record in flight recording");
            }
            const Uint64 seed = ReadU64LE(data + pos);
            pos += 8u;
            stats.prng_reseeds++;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->prng_seeds, &plan->cap_prng_seeds, plan->num_prng_seeds + 1u, sizeof(Uint64))) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                plan->prng_seeds[plan->num_prng_seeds++] = seed;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_ASYNCIO_RESULT: {
            Uint64 seq_id = 0, offset = 0, req = 0, xfer = 0;
            if (!ReadVarU64(data, payload_end, &pos, &seq_id) ||
                (payload_end - pos) < 2u) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed ASYNCIO_RESULT record in flight recording");
            }
            const Uint8 task_type = data[pos++];
            const Uint8 result = data[pos++];
            if (task_type > (Uint8)SDL_ASYNCIO_TASK_CLOSE ||
                result > (Uint8)SDL_ASYNCIO_CANCELED ||
                !ReadVarU64(data, payload_end, &pos, &offset) ||
                !ReadVarU64(data, payload_end, &pos, &req) ||
                !ReadVarU64(data, payload_end, &pos, &xfer) ||
                pos != payload_end) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Invalid ASYNCIO_RESULT payload in flight recording");
            }
            stats.asyncio_completions++;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->asyncio_records, &plan->cap_asyncio_records, plan->num_asyncio_records + 1u, sizeof(SDL_FlightAsyncIORecord))) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                SDL_FlightAsyncIORecord *ar = &plan->asyncio_records[plan->num_asyncio_records++];
                ar->seq_id = seq_id;
                ar->task_type = task_type;
                ar->result = result;
                ar->offset = offset;
                ar->bytes_requested = req;
                ar->bytes_transferred = xfer;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_MARKER: {
            Uint64 frame_idx = 0;
            char *label = NULL;
            if (!ReadVarU64(data, payload_end, &pos, &frame_idx) ||
                !FR_ReadBoundedString(data, payload_end, &pos, SDLREC_MAX_MARKER_LEN, false, plan ? &label : NULL) ||
                pos != payload_end) {
                SDL_free(label);
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed MARKER record in flight recording");
            }
            stats.marker_count++;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->markers, &plan->cap_markers, plan->num_markers + 1u, sizeof(SDL_FlightMarkerRecord))) {
                    SDL_free(label);
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                plan->markers[plan->num_markers].frame_index = frame_idx;
                plan->markers[plan->num_markers].label = label;
                plan->num_markers++;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_STATE_HASH: {
            Uint64 cp_idx = 0, frame_idx = 0;
            if (!ReadVarU64(data, payload_end, &pos, &cp_idx) ||
                !ReadVarU64(data, payload_end, &pos, &frame_idx) ||
                (payload_end - pos) != 8u) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed STATE_HASH record in flight recording");
            }
            const Uint64 hash = ReadU64LE(data + pos);
            pos += 8u;
            stats.state_hash_count++;
            if (plan) {
                if (!FR_GrowArray((void **)&plan->state_hashes, &plan->cap_state_hashes, plan->num_state_hashes + 1u, sizeof(SDL_FlightStateHashRecord))) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                plan->state_hashes[plan->num_state_hashes].checkpoint_index = cp_idx;
                plan->state_hashes[plan->num_state_hashes].frame_index = frame_idx;
                plan->state_hashes[plan->num_state_hashes].hash = hash;
                plan->num_state_hashes++;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_PUMP_BARRIER: {
            Uint64 pump_idx = 0, ev_cnt = 0;
            if (!ReadVarU64(data, payload_end, &pos, &pump_idx) ||
                !ReadVarU64(data, payload_end, &pos, &ev_cnt) ||
                pos != payload_end) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed PUMP_BARRIER record in flight recording");
            }
            if (plan) {
                if (!FR_AppendBatch(plan, batch_start, plan->num_events - batch_start)) {
                    FR_DestroyReplayPlan(plan);
                    return false;
                }
                batch_start = plan->num_events;
            }
            record_count++;
            break;
        }
        case SDLREC_TAG_FOOTER: {
            if (payload_end - pos != SDLREC_FOOTER_PAYLOAD_SIZE) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Malformed FOOTER record size in flight recording");
            }
            const Uint64 f_records = ReadU64LE(data + pos + 0);
            const Uint64 f_frames = ReadU64LE(data + pos + 8);
            const Uint64 f_events = ReadU64LE(data + pos + 16);
            const Uint32 f_crc32 = ReadU32LE(data + pos + 24);
            const Uint32 f_magic = ReadU32LE(data + pos + 28);
            pos = payload_end;

            if (f_magic != SDLREC_FOOTER_MAGIC) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Invalid flight recording footer magic");
            }
            if (f_records != record_count || f_frames != stats.frame_count || f_events != stats.event_count) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Flight recording footer counters do not match stream contents");
            }
            const Uint32 actual_stream_crc = SDL_crc32(0, data, rec_start);
            if (f_crc32 != actual_stream_crc) {
                FR_DestroyReplayPlan(plan);
                return SDL_SetError("Flight recording stream CRC32 mismatch (corrupted trace)");
            }
            seen_footer = true;
            break;
        }
        default:
            FR_DestroyReplayPlan(plan);
            return SDL_SetError("Unknown record tag (0x%02x) in flight recording", (unsigned)tag);
        }
    }

    if ((header_flags & SDLREC_HDRFLAG_HAS_FOOTER) && !seen_footer) {
        FR_DestroyReplayPlan(plan);
        return SDL_SetError("Flight recording truncated: missing expected footer");
    }

    /* Flush any events recorded after the final pump barrier / frame step */
    if (plan && plan->num_events > batch_start) {
        if (!FR_AppendBatch(plan, batch_start, plan->num_events - batch_start)) {
            FR_DestroyReplayPlan(plan);
            return false;
        }
    }

    if (out_stats) {
        *out_stats = stats;
    }
    if (out_plan) {
        *out_plan = plan;
    }
    return true;
}

/* =========================================================================
 * Helper: Check Replay Completion Status
 * ========================================================================= */

static void FR_UpdateReplayFinishedLocked(void)
{
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_REPLAY || !g_fr.replay) {
        return;
    }
    const SDL_FlightReplayPlan *p = g_fr.replay;
    const bool events_done = !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS) || (p->cur_batch >= p->num_batches);
    const bool ticks_done = !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) || (p->cur_ticks_entry >= p->num_ticks_entries);
    const bool perf_done = !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) || (p->cur_perf_entry >= p->num_perf_entries);
    const bool seeds_done = !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) || (p->cur_prng_seed >= p->num_prng_seeds);
    const bool asyncio_done = !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_ASYNCIO) || (p->cur_asyncio >= p->num_asyncio_records);
    const bool hashes_done = (p->cur_state_hash >= p->num_state_hashes);
    g_fr.stats.replay_finished = (events_done && ticks_done && perf_done && seeds_done && asyncio_done && hashes_done);
}

/* =========================================================================
 * Helper: Reset & Init Common Recording Session State
 * ========================================================================= */

static void FR_ResetSessionStateLocked(void)
{
    g_fr.mode = SDL_FLIGHT_RECORDER_MODE_OFF;
    g_fr.flags = 0;
    g_fr.io_error = false;
    g_fr.io = NULL;
    g_fr.closeio = false;
    g_fr.stream_crc32 = 0;
    g_fr.total_records_written = 0;
    g_fr.app_name[0] = '\0';
    g_fr.perf_frequency = 0;
    g_fr.initial_ticks_ns = 0;
    g_fr.initial_perf_counter = 0;
    g_fr.initial_prng_seed = 0;
    g_fr.last_ticks_ns = 0;
    g_fr.last_perf_counter = 0;
    g_fr.last_frame_ticks_ns = 0;
    g_fr.events_since_barrier = 0;
    g_fr.pump_index = 0;
    g_fr.pending_ticks_rle = false;
    g_fr.pending_ticks_delta = 0;
    g_fr.pending_ticks_repeat = 0;
    g_fr.pending_perf_rle = false;
    g_fr.pending_perf_delta = 0;
    g_fr.pending_perf_repeat = 0;

    SDL_free(g_fr.ring_buf);
    g_fr.ring_buf = NULL;
    g_fr.ring_capacity = 0;
    g_fr.ring_head = 0;
    g_fr.ring_tail = 0;
    g_fr.ring_used = 0;
    g_fr.ring_base_ticks_ns = 0;
    g_fr.ring_base_perf_counter = 0;
    g_fr.ring_base_prng_seed = 0;
    g_fr.ring_record_count = 0;
    g_fr.ring_frame_count = 0;
    g_fr.ring_event_count = 0;

    SDL_free(g_fr.scratch_buf);
    g_fr.scratch_buf = NULL;
    g_fr.scratch_cap = 0;

    FR_DestroyReplayPlan(g_fr.replay);
    g_fr.replay = NULL;

    g_fr.asyncio_seq_counter = 0;
    FR_SetSessionThreadID(0);
    SDL_zero(g_fr.stats);
    FR_UpdateHookMaskLocked();
}

static void FR_CaptureCommonSessionBasesLocked(const SDL_FlightRecorderConfig *config)
{
    const SDL_FlightRecorderFlags flags = (config && config->flags != 0) ? config->flags : SDL_FLIGHT_RECORDER_FLAG_ALL;
    const char *app = (config && config->app_name) ? config->app_name : SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING);
    if (app) {
        const size_t slen = SDL_strnlen(app, SDLREC_MAX_APP_NAME_LEN);
        SDL_memcpy(g_fr.app_name, app, slen);
        g_fr.app_name[slen] = '\0';
    } else {
        g_fr.app_name[0] = '\0';
    }

    g_fr.flags = flags;
    g_fr.perf_frequency = SDL_SYS_GetPerformanceFrequency();
    if (g_fr.perf_frequency == 0) {
        g_fr.perf_frequency = SDL_NS_PER_SECOND;
    }
    g_fr.initial_ticks_ns = SDL_GetTicksNS_Raw();
    g_fr.initial_perf_counter = SDL_SYS_GetPerformanceCounter();
    g_fr.last_ticks_ns = g_fr.initial_ticks_ns;
    g_fr.last_perf_counter = g_fr.initial_perf_counter;
    g_fr.last_frame_ticks_ns = g_fr.initial_ticks_ns;
    g_fr.asyncio_seq_counter = 0;

    if (flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) {
        Uint64 seed = 0;
        if (config && config->initial_seed != 0) {
            seed = config->initial_seed;
            SDL_SetRandomState_Internal(seed, true);
        } else {
            bool rand_init = false;
            seed = SDL_GetRandomState_Internal(&rand_init);
            if (!rand_init) {
                seed = g_fr.initial_perf_counter;
                if (seed == 0) {
                    seed = 1u;
                }
                SDL_SetRandomState_Internal(seed, true);
            }
        }
        g_fr.initial_prng_seed = seed;
    } else {
        g_fr.initial_prng_seed = 0;
    }

    SDL_zero(g_fr.stats);
    g_fr.stats.flags = flags;
    g_fr.stats.recorded_perf_frequency = g_fr.perf_frequency;
    g_fr.stats.initial_seed = g_fr.initial_prng_seed;
}

/* =========================================================================
 * Public API Implementation
 * ========================================================================= */

bool SDL_StartFlightRecordingIO(SDL_IOStream *dst, bool closeio, const SDL_FlightRecorderConfig *config)
{
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        if (closeio) {
            SDL_CloseIO(dst);
        }
        return false;
    }

    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_OFF) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        if (closeio) {
            SDL_CloseIO(dst);
        }
        return SDL_SetError("Flight recorder is already active; call SDL_StopFlightRecorder() first");
    }

    FR_ResetSessionStateLocked();
    FR_CaptureCommonSessionBasesLocked(config);

    g_fr.mode = SDL_FLIGHT_RECORDER_MODE_RECORD;
    FR_SetSessionThreadID(SDL_GetCurrentThreadID());
    g_fr.stats.mode = SDL_FLIGHT_RECORDER_MODE_RECORD;
    g_fr.io = dst;
    g_fr.closeio = closeio;
    g_fr.stream_crc32 = 0;

    const Uint32 app_len = (Uint32)SDL_strlen(g_fr.app_name);
    Uint8 hdr[SDLREC_HEADER_SIZE];
    FR_BuildHeader(hdr, g_fr.flags, SDLREC_HDRFLAG_HAS_FOOTER,
                   g_fr.perf_frequency, g_fr.initial_ticks_ns,
                   g_fr.initial_perf_counter, g_fr.initial_prng_seed, app_len);

    bool ok = FR_WriteRawStreamLocked(hdr, SDLREC_HEADER_SIZE);
    if (ok && app_len > 0) {
        ok = FR_WriteRawStreamLocked(g_fr.app_name, app_len);
    }
    if (!ok) {
        SDL_IOStream *to_close = g_fr.closeio ? g_fr.io : NULL;
        FR_ResetSessionStateLocked();
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        if (to_close) {
            SDL_CloseIO(to_close);
        }
        return SDL_SetError("Failed to write flight recording header");
    }

    FR_UpdateHookMaskLocked();
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_StartFlightRecording(const char *path, const SDL_FlightRecorderConfig *config)
{
    const char *resolved = path ? path : SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    if (!resolved || !*resolved) {
        return SDL_SetError("No flight recording output path specified (pass path or set %s)", SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    }
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        return false;
    }
    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_OFF) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return SDL_SetError("Flight recorder is already active; call SDL_StopFlightRecorder() first");
    }
    SDL_IOStream *io = SDL_IOFromFile(resolved, "wb");
    if (!io) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return false;
    }
    const bool ok = SDL_StartFlightRecordingIO(io, true, config);
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return ok;
}

bool SDL_StartFlightRingBuffer(const SDL_FlightRecorderConfig *config)
{
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        return false;
    }

    size_t capacity = (config && config->ring_capacity > 0) ? config->ring_capacity : SDLREC_DEFAULT_RING_CAPACITY;
    if (capacity < SDLREC_MIN_RING_CAPACITY) {
        capacity = SDLREC_MIN_RING_CAPACITY;
    } else if (capacity > SDLREC_MAX_RING_CAPACITY) {
        capacity = SDLREC_MAX_RING_CAPACITY;
    }

    Uint8 *ring_mem = (Uint8 *)SDL_malloc(capacity);
    if (!ring_mem) {
        FR_ReleaseLockRef();
        return false;
    }
    Uint8 *scratch_mem = (Uint8 *)SDL_malloc(4096u);
    if (!scratch_mem) {
        SDL_free(ring_mem);
        FR_ReleaseLockRef();
        return false;
    }

    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_OFF) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        SDL_free(ring_mem);
        SDL_free(scratch_mem);
        return SDL_SetError("Flight recorder is already active; call SDL_StopFlightRecorder() first");
    }

    FR_ResetSessionStateLocked();
    FR_CaptureCommonSessionBasesLocked(config);

    g_fr.mode = SDL_FLIGHT_RECORDER_MODE_RINGBUFFER;
    FR_SetSessionThreadID(SDL_GetCurrentThreadID());
    g_fr.stats.mode = SDL_FLIGHT_RECORDER_MODE_RINGBUFFER;
    g_fr.ring_buf = ring_mem;
    g_fr.ring_capacity = capacity;
    g_fr.ring_base_ticks_ns = g_fr.initial_ticks_ns;
    g_fr.ring_base_perf_counter = g_fr.initial_perf_counter;
    g_fr.ring_base_prng_seed = g_fr.initial_prng_seed;
    g_fr.scratch_buf = scratch_mem;
    g_fr.scratch_cap = 4096u;

    FR_UpdateHookMaskLocked();
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_DumpFlightRecorderRingBufferIO(SDL_IOStream *dst, bool closeio)
{
    CHECK_PARAM(!dst) {
        return SDL_InvalidParamError("dst");
    }
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        if (closeio) {
            SDL_CloseIO(dst);
        }
        return false;
    }

    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_RINGBUFFER || !g_fr.ring_buf || g_fr.dumping_ring) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        if (closeio) {
            SDL_CloseIO(dst);
        }
        return SDL_SetError("Flight recorder is not in ring-buffer mode");
    }

    /* Flush any pending RLE clock deltas into the ring buffer before snapshotting */
    (void)FR_FlushPendingRLELocked();

    /* Suspend recorder hooks while writing to dst so custom SDL_IOStream write
     * callbacks cannot re-enter g_fr.lock and mutate scratch_buf or ring_buf. */
    g_fr.dumping_ring = true;
    SDL_SetAtomicInt(&SDL_flight_recorder_active_mask, 0);

    const Uint32 app_len = (Uint32)SDL_strlen(g_fr.app_name);
    Uint8 hdr[SDLREC_HEADER_SIZE];
    FR_BuildHeader(hdr, g_fr.flags, SDLREC_HDRFLAG_HAS_FOOTER | SDLREC_HDRFLAG_FROM_RINGBUFFER,
                   g_fr.perf_frequency, g_fr.ring_base_ticks_ns,
                   g_fr.ring_base_perf_counter, g_fr.ring_base_prng_seed, app_len);

    Uint32 crc = 0;
    bool ok = (SDL_WriteIO(dst, hdr, SDLREC_HEADER_SIZE) == SDLREC_HEADER_SIZE);
    if (ok) {
        crc = SDL_crc32(crc, hdr, SDLREC_HEADER_SIZE);
    }
    if (ok && app_len > 0) {
        ok = (SDL_WriteIO(dst, g_fr.app_name, app_len) == app_len);
        if (ok) {
            crc = SDL_crc32(crc, g_fr.app_name, app_len);
        }
    }

    /* Stream surviving framed records from oldest (ring_head) to newest */
    size_t remaining = g_fr.ring_used;
    size_t cursor = g_fr.ring_head;
    Uint64 dumped_records = 0;
    Uint64 dumped_frames = 0;
    Uint64 dumped_events = 0;

    while (ok && remaining >= 4u) {
        Uint8 len_le[4];
        FR_RingReadBytes(cursor, len_le, 4u);
        const Uint32 rec_len = ReadU32LE(len_le);
        const size_t entry_total = (size_t)rec_len + 4u;
        if (rec_len == 0 || entry_total > remaining) {
            ok = false;
            break;
        }
        if (!FR_EnsureScratchLocked(rec_len)) {
            ok = false;
            break;
        }
        FR_RingReadBytes((cursor + 4u) % g_fr.ring_capacity, g_fr.scratch_buf, rec_len);
        if (SDL_WriteIO(dst, g_fr.scratch_buf, rec_len) != rec_len) {
            ok = false;
            break;
        }
        crc = SDL_crc32(crc, g_fr.scratch_buf, rec_len);
        const Uint8 tag = g_fr.scratch_buf[0];
        dumped_records++;
        if (tag == SDLREC_TAG_FRAME_STEP) {
            dumped_frames++;
        } else if (tag == SDLREC_TAG_EVENT) {
            dumped_events++;
        }
        cursor = (cursor + entry_total) % g_fr.ring_capacity;
        remaining -= entry_total;
    }

    if (ok) {
        Uint8 footer_rec[2 + SDLREC_FOOTER_PAYLOAD_SIZE];
        footer_rec[0] = SDLREC_TAG_FOOTER;
        footer_rec[1] = SDLREC_FOOTER_PAYLOAD_SIZE;
        WriteU64LE(footer_rec + 2 + 0, dumped_records);
        WriteU64LE(footer_rec + 2 + 8, dumped_frames);
        WriteU64LE(footer_rec + 2 + 16, dumped_events);
        WriteU32LE(footer_rec + 2 + 24, crc);
        WriteU32LE(footer_rec + 2 + 28, SDLREC_FOOTER_MAGIC);
        ok = (SDL_WriteIO(dst, footer_rec, sizeof(footer_rec)) == sizeof(footer_rec));
    }

    g_fr.dumping_ring = false;
    FR_UpdateHookMaskLocked();
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    if (closeio) {
        if (!SDL_CloseIO(dst)) {
            ok = false;
        }
    }
    if (!ok) {
        return SDL_SetError("Failed to write flight recorder ring-buffer snapshot");
    }
    return true;
}

bool SDL_DumpFlightRecorderRingBuffer(const char *path)
{
    const char *resolved = path ? path : SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    if (!resolved || !*resolved) {
        return SDL_SetError("No dump path specified (pass path or set %s)", SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    }
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        return false;
    }
    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return SDL_SetError("Flight recorder is not in ring-buffer mode");
    }
    SDL_IOStream *io = SDL_IOFromFile(resolved, "wb");
    if (!io) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return false;
    }
    const bool ok = SDL_DumpFlightRecorderRingBufferIO(io, true);
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return ok;
}

bool SDL_StartFlightReplayIO(SDL_IOStream *src, bool closeio, const SDL_FlightRecorderConfig *config)
{
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        if (closeio) {
            SDL_CloseIO(src);
        }
        return false;
    }

    size_t raw_len = 0;
    Uint8 *raw_buf = FR_ReadAllBounded(src, &raw_len);
    if (closeio) {
        SDL_CloseIO(src);
    }
    if (!raw_buf) {
        FR_ReleaseLockRef();
        return false;
    }

    SDL_FlightReplayPlan *plan = NULL;
    SDL_FlightRecorderStats parsed_stats;
    const bool valid = FR_ParseAndValidateBuffer(raw_buf, raw_len, true, &plan, &parsed_stats);
    SDL_free(raw_buf);
    if (!valid || !plan) {
        FR_DestroyReplayPlan(plan);
        FR_ReleaseLockRef();
        return false;
    }

    SDL_LockMutex(m);
    if (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_OFF) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        FR_DestroyReplayPlan(plan);
        return SDL_SetError("Flight recorder is already active; call SDL_StopFlightRecorder() first");
    }

    FR_ResetSessionStateLocked();

    SDL_FlightRecorderFlags active_flags = plan->trace_flags;
    if (config && config->flags != 0) {
        const SDL_FlightRecorderFlags domain_mask = config->flags & SDL_FLIGHT_RECORDER_FLAG_ALL;
        if (domain_mask != 0) {
            active_flags = (plan->trace_flags & domain_mask) | (config->flags & ~SDL_FLIGHT_RECORDER_FLAG_ALL);
        } else {
            active_flags = plan->trace_flags | (config->flags & ~SDL_FLIGHT_RECORDER_FLAG_ALL);
        }
    }

    g_fr.mode = SDL_FLIGHT_RECORDER_MODE_REPLAY;
    FR_SetSessionThreadID(SDL_GetCurrentThreadID());
    g_fr.flags = active_flags;
    g_fr.replay = plan;
    g_fr.perf_frequency = plan->perf_frequency;
    g_fr.initial_ticks_ns = plan->initial_ticks_ns;
    g_fr.initial_perf_counter = plan->initial_perf_counter;
    g_fr.initial_prng_seed = plan->initial_prng_seed;
    g_fr.asyncio_seq_counter = 0;

    SDL_zero(g_fr.stats);
    g_fr.stats.mode = SDL_FLIGHT_RECORDER_MODE_REPLAY;
    g_fr.stats.flags = active_flags;
    g_fr.stats.bytes_read = plan->total_bytes;
    g_fr.stats.recorded_perf_frequency = plan->perf_frequency;
    g_fr.stats.initial_seed = plan->initial_prng_seed;

    /* Apply recorded initial PRNG state immediately so SDL_rand*() matches from call #1 */
    if (active_flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) {
        SDL_SetRandomState_Internal(plan->initial_prng_seed, true);
    }

    FR_UpdateReplayFinishedLocked();
    FR_UpdateHookMaskLocked();
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_StartFlightReplay(const char *path, const SDL_FlightRecorderConfig *config)
{
    const char *resolved = path ? path : SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    if (!resolved || !*resolved) {
        return SDL_SetError("No flight recording replay path specified (pass path or set %s)", SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    }
    SDL_IOStream *io = SDL_IOFromFile(resolved, "rb");
    if (!io) {
        return false;
    }
    return SDL_StartFlightReplayIO(io, true, config);
}

bool SDL_StopFlightRecorder(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return true;
    }

    bool ok = true;
    SDL_IOStream *to_close = NULL;

    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD) {
        /* Disable hooks first so closing I/O never recursively records */
        SDL_SetAtomicInt(&SDL_flight_recorder_active_mask, 0);

        if (!FR_FlushPendingRLELocked()) {
            ok = false;
        }
        if (ok && g_fr.io && !g_fr.io_error) {
            Uint8 footer_payload[SDLREC_FOOTER_PAYLOAD_SIZE];
            WriteU64LE(footer_payload + 0, g_fr.total_records_written);
            WriteU64LE(footer_payload + 8, g_fr.stats.frame_count);
            WriteU64LE(footer_payload + 16, g_fr.stats.event_count);
            WriteU32LE(footer_payload + 24, g_fr.stream_crc32);
            WriteU32LE(footer_payload + 28, SDLREC_FOOTER_MAGIC);
            if (!FR_EmitRecordLocked(SDLREC_TAG_FOOTER, footer_payload, sizeof(footer_payload))) {
                ok = false;
            }
            if (ok && !SDL_FlushIO(g_fr.io)) {
                ok = false;
            }
        } else {
            ok = false;
        }
        if (g_fr.closeio) {
            to_close = g_fr.io;
        }
    }

    FR_ResetSessionStateLocked();
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();

    if (to_close) {
        if (!SDL_CloseIO(to_close)) {
            ok = false;
        }
    }
    return ok;
}

SDL_FlightRecorderMode SDL_GetFlightRecorderMode(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return SDL_FLIGHT_RECORDER_MODE_OFF;
    }
    SDL_LockMutex(m);
    const SDL_FlightRecorderMode mode = g_fr.mode;
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return mode;
}

bool SDL_GetFlightRecorderStats(SDL_FlightRecorderStats *stats)
{
    CHECK_PARAM(!stats) {
        return SDL_InvalidParamError("stats");
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        SDL_zerop(stats);
        return true;
    }
    SDL_LockMutex(m);
    FR_UpdateReplayFinishedLocked();
    *stats = g_fr.stats;
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_StepFlightRecorderFrame(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return true;
    }

    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        const Uint64 now_ns = SDL_GetTicksNS_Raw();
        const Uint64 dt_ns = now_ns - g_fr.last_frame_ticks_ns;
        g_fr.last_frame_ticks_ns = now_ns;
        g_fr.stats.frame_count++;
        g_fr.events_since_barrier = 0;

        Uint8 payload[24];
        size_t pos = 0;
        pos += WriteVarU64(payload + pos, g_fr.stats.frame_count);
        pos += WriteVarU64(payload + pos, dt_ns);
        const bool ok = FR_EmitRecordLocked(SDLREC_TAG_FRAME_STEP, payload, pos);
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return ok;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY) {
        g_fr.stats.frame_count++;
        FR_UpdateReplayFinishedLocked();
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return true;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_AddFlightRecorderMarker(const char *label)
{
    CHECK_PARAM(!label) {
        return SDL_InvalidParamError("label");
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return true;
    }

    const size_t slen = SDL_strnlen(label, SDLREC_MAX_MARKER_LEN + 1u);
    if (slen > SDLREC_MAX_MARKER_LEN) {
        FR_ReleaseLockRef();
        return SDL_SetError("Flight recorder marker label exceeds maximum length (%u)", SDLREC_MAX_MARKER_LEN);
    }

    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        const size_t needed = 20u + slen;
        if (!FR_EnsureScratchLocked(needed)) {
            SDL_UnlockMutex(m);
            FR_ReleaseLockRef();
            return false;
        }
        size_t pos = 0;
        pos += WriteVarU64(g_fr.scratch_buf + pos, g_fr.stats.frame_count);
        pos += WriteVarU64(g_fr.scratch_buf + pos, (Uint64)slen);
        if (slen > 0) {
            SDL_memcpy(g_fr.scratch_buf + pos, label, slen);
            pos += slen;
        }
        const bool ok = FR_EmitRecordLocked(SDLREC_TAG_MARKER, g_fr.scratch_buf, pos);
        if (ok) {
            g_fr.stats.marker_count++;
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return ok;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay) {
        if (g_fr.replay->cur_marker < g_fr.replay->num_markers) {
            g_fr.replay->cur_marker++;
            g_fr.stats.marker_count++;
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return true;
    }

    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

bool SDL_AddFlightRecorderStateHash(Uint64 hash)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return true;
    }

    SDL_FlightRecorderDivergenceCallback cb = NULL;
    void *cb_userdata = NULL;
    SDL_FlightRecorderDivergence div_info;
    SDL_zero(div_info);
    bool diverged = false;

    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        const Uint64 cp_idx = g_fr.stats.state_hash_count;
        Uint8 payload[28];
        size_t pos = 0;
        pos += WriteVarU64(payload + pos, cp_idx);
        pos += WriteVarU64(payload + pos, g_fr.stats.frame_count);
        WriteU64LE(payload + pos, hash);
        pos += 8u;
        const bool ok = FR_EmitRecordLocked(SDLREC_TAG_STATE_HASH, payload, pos);
        if (ok) {
            g_fr.stats.state_hash_count++;
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return ok;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay) {
        SDL_FlightReplayPlan *p = g_fr.replay;
        const Uint64 cp_idx = g_fr.stats.state_hash_count;
        g_fr.stats.state_hash_count++;

        if (p->cur_state_hash >= p->num_state_hashes) {
            diverged = true;
            div_info.checkpoint_index = cp_idx;
            div_info.frame_index = g_fr.stats.frame_count;
            div_info.expected_hash = 0;
            div_info.actual_hash = hash;
            g_fr.stats.divergence_count++;
            g_fr.stats.last_divergence = div_info;
            cb = g_fr.divergence_cb;
            cb_userdata = g_fr.divergence_userdata;
        } else {
            const SDL_FlightStateHashRecord *rec = &p->state_hashes[p->cur_state_hash++];
            if (rec->hash != hash) {
                diverged = true;
                div_info.checkpoint_index = cp_idx;
                div_info.frame_index = g_fr.stats.frame_count;
                div_info.expected_hash = rec->hash;
                div_info.actual_hash = hash;
                g_fr.stats.divergence_count++;
                g_fr.stats.last_divergence = div_info;
                cb = g_fr.divergence_cb;
                cb_userdata = g_fr.divergence_userdata;
            }
        }
        FR_UpdateReplayFinishedLocked();
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();

        if (diverged) {
            if (cb) {
                cb(cb_userdata, &div_info);
            }
            return SDL_SetError("Flight recorder replay divergence at checkpoint %llu (frame %llu): expected 0x%016llx, got 0x%016llx",
                                (unsigned long long)div_info.checkpoint_index,
                                (unsigned long long)div_info.frame_index,
                                (unsigned long long)div_info.expected_hash,
                                (unsigned long long)div_info.actual_hash);
        }
        return true;
    }

    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return true;
}

void SDL_SetFlightRecorderDivergenceCallback(SDL_FlightRecorderDivergenceCallback callback, void *userdata)
{
    SDL_Mutex *m = FR_EnsureLockRef();
    if (!m) {
        return;
    }
    SDL_LockMutex(m);
    g_fr.divergence_cb = callback;
    g_fr.divergence_userdata = userdata;
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
}

bool SDL_ValidateFlightRecordingIO(SDL_IOStream *src, bool closeio, SDL_FlightRecorderStats *out_stats)
{
    CHECK_PARAM(!src) {
        return SDL_InvalidParamError("src");
    }
    size_t raw_len = 0;
    Uint8 *raw_buf = FR_ReadAllBounded(src, &raw_len);
    if (closeio) {
        SDL_CloseIO(src);
    }
    if (!raw_buf) {
        return false;
    }
    const bool ok = FR_ParseAndValidateBuffer(raw_buf, raw_len, false, NULL, out_stats);
    SDL_free(raw_buf);
    return ok;
}

bool SDL_ValidateFlightRecording(const char *path, SDL_FlightRecorderStats *out_stats)
{
    CHECK_PARAM(!path) {
        return SDL_InvalidParamError("path");
    }
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) {
        return false;
    }
    return SDL_ValidateFlightRecordingIO(io, true, out_stats);
}

/* =========================================================================
 * Internal Lifecycle & Hint Auto-Activation Hooks
 * ========================================================================= */

void SDL_InitFlightRecorderFromHints(void)
{
    const char *mode_str = SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_MODE);
    if (!mode_str || !*mode_str || SDL_strcasecmp(mode_str, "off") == 0 || SDL_strcmp(mode_str, "0") == 0) {
        return;
    }

    if (SDL_GetFlightRecorderMode() != SDL_FLIGHT_RECORDER_MODE_OFF) {
        return;
    }

    SDL_FlightRecorderConfig cfg;
    SDL_zero(cfg);
    cfg.flags = SDL_FLIGHT_RECORDER_FLAG_ALL;

    if (SDL_strcasecmp(mode_str, "record") == 0) {
        if (SDL_StartFlightRecording(NULL, &cfg)) {
            SDL_Mutex *m = FR_AcquireLockRef();
            if (m) {
                SDL_LockMutex(m);
                g_fr.started_from_hints = true;
                SDL_UnlockMutex(m);
                FR_ReleaseLockRef();
            }
        } else {
            SDL_LogWarn(SDL_LOG_CATEGORY_SYSTEM, "SDL_FlightRecorder auto-record failed: %s", SDL_GetError());
        }
    } else if (SDL_strcasecmp(mode_str, "replay") == 0) {
        if (SDL_StartFlightReplay(NULL, &cfg)) {
            SDL_Mutex *m = FR_AcquireLockRef();
            if (m) {
                SDL_LockMutex(m);
                g_fr.started_from_hints = true;
                SDL_UnlockMutex(m);
                FR_ReleaseLockRef();
            }
        } else {
            SDL_LogWarn(SDL_LOG_CATEGORY_SYSTEM, "SDL_FlightRecorder auto-replay failed: %s", SDL_GetError());
        }
    } else if (SDL_strcasecmp(mode_str, "ringbuffer") == 0) {
        cfg.flags |= SDL_FLIGHT_RECORDER_FLAG_DUMP_ON_ASSERT;
        const char *cap_str = SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_RING_CAPACITY);
        if (cap_str && *cap_str) {
            const Uint64 parsed_cap = SDL_strtoull(cap_str, NULL, 10);
            if (parsed_cap > 0 && parsed_cap <= (Uint64)SDLREC_MAX_RING_CAPACITY) {
                cfg.ring_capacity = (size_t)parsed_cap;
            }
        }
        if (SDL_StartFlightRingBuffer(&cfg)) {
            SDL_Mutex *m = FR_AcquireLockRef();
            if (m) {
                SDL_LockMutex(m);
                g_fr.started_from_hints = true;
                SDL_UnlockMutex(m);
                FR_ReleaseLockRef();
            }
        } else {
            SDL_LogWarn(SDL_LOG_CATEGORY_SYSTEM, "SDL_FlightRecorder auto-ringbuffer failed: %s", SDL_GetError());
        }
    }
}

void SDL_FlightRecorder_OnAssertion(void)
{
    if (!(SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_DUMP_ON_ASSERT)) {
        return;
    }
    const char *path = SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
    if (path && *path) {
        (void)SDL_DumpFlightRecorderRingBuffer(path);
    }
}

void SDL_QuitFlightRecorder(void)
{
    SDL_Mutex *m_check = FR_AcquireLockRef();
    if (!m_check) {
        return;
    }

    bool should_dump_ring = false;
    SDL_LockMutex(m_check);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER && g_fr.started_from_hints) {
        const char *path = SDL_GetHint(SDL_HINT_SZ_FLIGHT_RECORDER_PATH);
        if (path && *path) {
            should_dump_ring = true;
        }
    }
    SDL_UnlockMutex(m_check);
    FR_ReleaseLockRef();

    if (should_dump_ring) {
        (void)SDL_DumpFlightRecorderRingBuffer(NULL);
    }

    (void)SDL_StopFlightRecorder();

    SDL_LockSpinlock(&g_fr_init_spinlock);
    SDL_Mutex *m = (SDL_Mutex *)SDL_SetAtomicPointer(&g_fr.lock_ptr, NULL);
    if (m) {
        g_fr.started_from_hints = false;
        g_fr.divergence_cb = NULL;
        g_fr.divergence_userdata = NULL;
    }
    SDL_UnlockSpinlock(&g_fr_init_spinlock);

    if (m) {
        /* Wait for any concurrent hooks referencing the previous mutex to drain. */
        while (SDL_GetAtomicInt(&g_fr_in_flight) > 0) {
            SDL_CPUPauseInstruction();
        }
        SDL_DestroyMutex(m);
    }
}

/* =========================================================================
 * Internal Clock Hooks & Public SDL_GetPerformanceCounter/Frequency
 * ========================================================================= */

Uint64 SDL_FlightRecorder_OnGetTicksNS(Uint64 raw_ns)
{
    if (SDL_GetCurrentThreadID() != FR_GetSessionThreadID()) {
        return raw_ns ? raw_ns : SDL_GetTicksNS_Raw();
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return raw_ns ? raw_ns : SDL_GetTicksNS_Raw();
    }
    SDL_LockMutex(m);
    if (g_fr.dumping_ring) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return raw_ns ? raw_ns : SDL_GetTicksNS_Raw();
    }
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) {
            const Uint64 udiff = raw_ns - g_fr.last_ticks_ns;
            if (g_fr.pending_ticks_rle &&
                g_fr.pending_ticks_delta == udiff &&
                g_fr.pending_ticks_repeat < (Uint64)SDL_MAX_UINT32) {
                g_fr.pending_ticks_repeat++;
            } else {
                (void)FR_FlushTicksRLELocked();
                g_fr.pending_ticks_rle = true;
                g_fr.pending_ticks_delta = udiff;
                g_fr.pending_ticks_repeat = 0;
            }
            g_fr.last_ticks_ns = raw_ns;
            g_fr.stats.clock_samples++;
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return raw_ns;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
               (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK)) {
        SDL_FlightReplayPlan *p = g_fr.replay;
        if (p->cur_ticks_entry < p->num_ticks_entries) {
            const SDL_FlightClockEntry *ent = &p->ticks_entries[p->cur_ticks_entry];
            p->cur_ticks_ns += ent->delta;
            if (p->cur_ticks_repeat_used < ent->repeat) {
                p->cur_ticks_repeat_used++;
            } else {
                p->cur_ticks_entry++;
                p->cur_ticks_repeat_used = 0;
            }
            g_fr.stats.clock_samples++;
            FR_UpdateReplayFinishedLocked();
        }
        const Uint64 out_ns = p->cur_ticks_ns;
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return out_ns;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return raw_ns ? raw_ns : SDL_GetTicksNS_Raw();
}

Uint64 SDL_FlightRecorder_OnGetPerformanceCounter(Uint64 raw_counter)
{
    if (SDL_GetCurrentThreadID() != FR_GetSessionThreadID()) {
        return raw_counter ? raw_counter : SDL_SYS_GetPerformanceCounter();
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return raw_counter ? raw_counter : SDL_SYS_GetPerformanceCounter();
    }
    SDL_LockMutex(m);
    if (g_fr.dumping_ring) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return raw_counter ? raw_counter : SDL_SYS_GetPerformanceCounter();
    }
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK) {
            const Uint64 udiff = raw_counter - g_fr.last_perf_counter;
            if (g_fr.pending_perf_rle &&
                g_fr.pending_perf_delta == udiff &&
                g_fr.pending_perf_repeat < (Uint64)SDL_MAX_UINT32) {
                g_fr.pending_perf_repeat++;
            } else {
                (void)FR_FlushPerfRLELocked();
                g_fr.pending_perf_rle = true;
                g_fr.pending_perf_delta = udiff;
                g_fr.pending_perf_repeat = 0;
            }
            g_fr.last_perf_counter = raw_counter;
            g_fr.stats.clock_samples++;
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return raw_counter;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
               (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK)) {
        SDL_FlightReplayPlan *p = g_fr.replay;
        if (p->cur_perf_entry < p->num_perf_entries) {
            const SDL_FlightClockEntry *ent = &p->perf_entries[p->cur_perf_entry];
            p->cur_perf_counter += ent->delta;
            if (p->cur_perf_repeat_used < ent->repeat) {
                p->cur_perf_repeat_used++;
            } else {
                p->cur_perf_entry++;
                p->cur_perf_repeat_used = 0;
            }
            g_fr.stats.clock_samples++;
            FR_UpdateReplayFinishedLocked();
        }
        const Uint64 out_val = p->cur_perf_counter;
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return out_val;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return raw_counter ? raw_counter : SDL_SYS_GetPerformanceCounter();
}

Uint64 SDL_FlightRecorder_OnGetPerformanceFrequency(Uint64 raw_freq)
{
    if (SDL_GetCurrentThreadID() != FR_GetSessionThreadID()) {
        return raw_freq;
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return raw_freq;
    }
    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
        (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_CLOCK)) {
        const Uint64 freq = g_fr.replay->perf_frequency;
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return freq;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return raw_freq;
}

Uint64 SDL_GetPerformanceCounter(void)
{
    if (SDL_FlightRecorder_ClockHookActive()) {
        if (SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_CLOCK_REPLAY) {
            return SDL_FlightRecorder_OnGetPerformanceCounter(0);
        }
        return SDL_FlightRecorder_OnGetPerformanceCounter(SDL_SYS_GetPerformanceCounter());
    }
    return SDL_SYS_GetPerformanceCounter();
}

Uint64 SDL_GetPerformanceFrequency(void)
{
    if (SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_CLOCK_REPLAY) != 0)) {
        return SDL_FlightRecorder_OnGetPerformanceFrequency(SDL_SYS_GetPerformanceFrequency());
    }
    return SDL_SYS_GetPerformanceFrequency();
}

/* =========================================================================
 * Internal PRNG Hook
 * ========================================================================= */

Uint64 SDL_FlightRecorder_OnSrand(Uint64 requested_seed)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return requested_seed ? requested_seed : SDL_SYS_GetPerformanceCounter();
    }

    SDL_LockMutex(m);
    if (g_fr.dumping_ring) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return requested_seed ? requested_seed : SDL_SYS_GetPerformanceCounter();
    }
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
        g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) {
        Uint64 resolved = requested_seed ? requested_seed : SDL_SYS_GetPerformanceCounter();
        if (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM) {
            Uint8 payload[8];
            WriteU64LE(payload, resolved);
            if (FR_EmitRecordLocked(SDLREC_TAG_PRNG_SEED, payload, sizeof(payload))) {
                g_fr.stats.prng_reseeds++;
            }
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return resolved;
    } else if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
               (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_RANDOM)) {
        SDL_FlightReplayPlan *p = g_fr.replay;
        Uint64 out_seed = requested_seed ? requested_seed : p->initial_prng_seed;
        if (p->cur_prng_seed < p->num_prng_seeds) {
            out_seed = p->prng_seeds[p->cur_prng_seed++];
            g_fr.stats.prng_reseeds++;
            FR_UpdateReplayFinishedLocked();
        }
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return out_seed;
    }

    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return requested_seed ? requested_seed : SDL_SYS_GetPerformanceCounter();
}

/* =========================================================================
 * Internal Event Capture & Replay Injection Hooks
 * ========================================================================= */

static size_t FR_WriteOptionalString(Uint8 *dst, const char *s)
{
    if (!s) {
        dst[0] = 0;
        return 1u;
    }
    dst[0] = 1;
    const size_t slen = SDL_strnlen(s, SDLREC_MAX_STRING_LEN);
    const size_t vlen = WriteVarU64(dst + 1, (Uint64)slen);
    if (slen > 0) {
        SDL_memcpy(dst + 1 + vlen, s, slen);
    }
    return 1u + vlen + slen;
}

static size_t FR_CalcOptionalStringSize(const char *s)
{
    if (!s) {
        return 1u;
    }
    const size_t slen = SDL_strnlen(s, SDLREC_MAX_STRING_LEN);
    return 1u + 10u + slen;
}

bool SDL_FlightRecorder_IsInjectingEvent(void)
{
    return (SDL_GetAtomicInt(&g_fr_injecting_depth) > 0);
}

void SDL_FlightRecorder_OnEventAdded(const SDL_Event *event)
{
    if (!event || event->type == SDL_EVENT_POLL_SENTINEL) {
        return;
    }
    if (SDL_FlightRecorder_IsInjectingEvent()) {
        return;
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return;
    }

    SDL_LockMutex(m);
    if (g_fr.dumping_ring ||
        (g_fr.mode != SDL_FLIGHT_RECORDER_MODE_RECORD &&
         g_fr.mode != SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) ||
        !(g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS)) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return;
    }

    const size_t struct_size = SDL_min(FR_GetEventStructSize(event->type), sizeof(SDL_Event));
    SDL_Event clean;
    SDL_zero(clean);
    SDL_memcpy(&clean, event, struct_size);
    FR_ZeroEventPointers(&clean);

    /* Strip trailing zero bytes from fixed event payload for compact traces */
    size_t raw_len = struct_size;
    while (raw_len > 0 && ((const Uint8 *)&clean)[raw_len - 1u] == 0) {
        raw_len--;
    }

    const Uint8 str_kind = FR_GetEventStringKind(event->type);
    size_t extra_max = 32u + raw_len;
    Sint32 arr_count = 0;
    const char *const *arr_ptrs = NULL;

    switch (str_kind) {
    case SDLREC_EVSTR_TEXT_INPUT:
        extra_max += FR_CalcOptionalStringSize(event->text.text);
        break;
    case SDLREC_EVSTR_TEXT_EDITING:
        extra_max += FR_CalcOptionalStringSize(event->edit.text);
        break;
    case SDLREC_EVSTR_NOTIFICATION:
        extra_max += FR_CalcOptionalStringSize(event->notification.action_id);
        break;
    case SDLREC_EVSTR_DROP:
        extra_max += FR_CalcOptionalStringSize(event->drop.source);
        extra_max += FR_CalcOptionalStringSize(event->drop.data);
        break;
    case SDLREC_EVSTR_EDIT_CANDIDATES:
        if (event->edit_candidates.candidates && event->edit_candidates.num_candidates > 0) {
            arr_count = SDL_min(event->edit_candidates.num_candidates, (Sint32)SDLREC_MAX_STRING_ARRAY);
            arr_ptrs = event->edit_candidates.candidates;
        }
        extra_max += 10u;
        for (Sint32 i = 0; i < arr_count; ++i) {
            const char *s = arr_ptrs[i] ? arr_ptrs[i] : "";
            extra_max += 10u + SDL_strnlen(s, SDLREC_MAX_STRING_LEN);
        }
        break;
    case SDLREC_EVSTR_CLIPBOARD:
        if (event->clipboard.mime_types && event->clipboard.num_mime_types > 0) {
            arr_count = SDL_min(event->clipboard.num_mime_types, (Sint32)SDLREC_MAX_STRING_ARRAY);
            arr_ptrs = (const char *const *)event->clipboard.mime_types;
        }
        extra_max += 10u;
        for (Sint32 i = 0; i < arr_count; ++i) {
            const char *s = arr_ptrs[i] ? arr_ptrs[i] : "";
            extra_max += 10u + SDL_strnlen(s, SDLREC_MAX_STRING_LEN);
        }
        break;
    default:
        break;
    }

    if (!FR_EnsureScratchLocked(extra_max)) {
        SDL_UnlockMutex(m);
        FR_ReleaseLockRef();
        return;
    }

    Uint8 *buf = g_fr.scratch_buf;
    size_t pos = 0;
    WriteU32LE(buf + pos, event->type);
    pos += 4u;

    pos += WriteVarU64(buf + pos, event->common.timestamp);
    pos += WriteVarU64(buf + pos, (Uint64)raw_len);
    if (raw_len > 0) {
        SDL_memcpy(buf + pos, &clean, raw_len);
        pos += raw_len;
    }
    buf[pos++] = str_kind;

    switch (str_kind) {
    case SDLREC_EVSTR_TEXT_INPUT:
        pos += FR_WriteOptionalString(buf + pos, event->text.text);
        break;
    case SDLREC_EVSTR_TEXT_EDITING:
        pos += FR_WriteOptionalString(buf + pos, event->edit.text);
        break;
    case SDLREC_EVSTR_NOTIFICATION:
        pos += FR_WriteOptionalString(buf + pos, event->notification.action_id);
        break;
    case SDLREC_EVSTR_DROP:
        pos += FR_WriteOptionalString(buf + pos, event->drop.source);
        pos += FR_WriteOptionalString(buf + pos, event->drop.data);
        break;
    case SDLREC_EVSTR_EDIT_CANDIDATES:
    case SDLREC_EVSTR_CLIPBOARD:
        pos += WriteVarU64(buf + pos, (Uint64)arr_count);
        for (Sint32 i = 0; i < arr_count; ++i) {
            const char *s = arr_ptrs[i] ? arr_ptrs[i] : "";
            const size_t slen = SDL_strnlen(s, SDLREC_MAX_STRING_LEN);
            pos += WriteVarU64(buf + pos, (Uint64)slen);
            if (slen > 0) {
                SDL_memcpy(buf + pos, s, slen);
                pos += slen;
            }
        }
        break;
    default:
        break;
    }

    if (FR_EmitRecordLocked(SDLREC_TAG_EVENT, buf, pos)) {
        g_fr.stats.event_count++;
        g_fr.events_since_barrier++;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
}

void SDL_FlightRecorder_OnPumpBarrier(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return;
    }
    SDL_LockMutex(m);
    if (!g_fr.dumping_ring &&
        (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
         g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) &&
        (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS)) {
        Uint8 payload[24];
        size_t pos = 0;
        pos += WriteVarU64(payload + pos, g_fr.pump_index++);
        pos += WriteVarU64(payload + pos, g_fr.events_since_barrier);
        g_fr.events_since_barrier = 0;
        (void)FR_EmitRecordLocked(SDLREC_TAG_PUMP_BARRIER, payload, pos);
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
}

static const char **FR_AllocTemporaryStringArray(char **strings, Sint32 count)
{
    if (!strings || count <= 0) {
        return NULL;
    }
    size_t ptrs_size = ((size_t)count + 1u) * sizeof(const char *);
    size_t total_size = ptrs_size;
    for (Sint32 i = 0; i < count; ++i) {
        const size_t slen = strings[i] ? (SDL_strlen(strings[i]) + 1u) : 1u;
        if (slen > SDL_SIZE_MAX - total_size) {
            return NULL;
        }
        total_size += slen;
    }

    char **mem = (char **)SDL_AllocateTemporaryMemory(total_size);
    if (!mem) {
        return NULL;
    }
    char *str_dst = (char *)mem + ptrs_size;
    for (Sint32 i = 0; i < count; ++i) {
        const char *src = strings[i] ? strings[i] : "";
        const size_t slen = SDL_strlen(src) + 1u;
        SDL_memcpy(str_dst, src, slen);
        mem[i] = str_dst;
        str_dst += slen;
    }
    mem[count] = NULL;
    return (const char **)mem;
}

bool SDL_FlightRecorder_InjectNextEventBatch(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return false;
    }

    /* Snapshot the next batch metadata under lock, then unlock BEFORE calling
     * SDL_PushEvent() to preserve strict lock ordering (SDL_EventQ.lock -> g_fr.lock). */
    SDL_FlightReplayEvent *batch_copy = NULL;
    size_t batch_count = 0;
    bool has_more = false;

    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
        (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_EVENTS)) {
        SDL_FlightReplayPlan *p = g_fr.replay;
        if (p->cur_batch < p->num_batches) {
            const SDL_FlightEventBatch b = p->batches[p->cur_batch];
            batch_count = b.count;
            if (batch_count > 0) {
                if (batch_count > SDL_SIZE_MAX / sizeof(SDL_FlightReplayEvent)) {
                    SDL_UnlockMutex(m);
                    FR_ReleaseLockRef();
                    return false;
                }
                batch_copy = (SDL_FlightReplayEvent *)SDL_malloc(batch_count * sizeof(SDL_FlightReplayEvent));
                if (!batch_copy) {
                    /* Do not advance cur_batch or stats on OOM so caller/retry stays consistent */
                    SDL_UnlockMutex(m);
                    FR_ReleaseLockRef();
                    return false;
                }
                bool copy_ok = true;
                size_t copied = 0;
                for (size_t i = 0; i < batch_count; ++i) {
                    const SDL_FlightReplayEvent *src = &p->events[b.start_index + i];
                    batch_copy[i].event = src->event;
                    batch_copy[i].str_kind = src->str_kind;
                    batch_copy[i].str1 = NULL;
                    batch_copy[i].str2 = NULL;
                    batch_copy[i].str_array = NULL;
                    batch_copy[i].str_array_count = 0;
                    copied = i + 1;

                    if (src->str1) {
                        batch_copy[i].str1 = SDL_strdup(src->str1);
                        if (!batch_copy[i].str1) {
                            copy_ok = false;
                            break;
                        }
                    }
                    if (src->str2) {
                        batch_copy[i].str2 = SDL_strdup(src->str2);
                        if (!batch_copy[i].str2) {
                            copy_ok = false;
                            break;
                        }
                    }
                    if (src->str_array && src->str_array_count > 0) {
                        batch_copy[i].str_array = (char **)SDL_calloc((size_t)src->str_array_count, sizeof(char *));
                        if (!batch_copy[i].str_array) {
                            copy_ok = false;
                            break;
                        }
                        batch_copy[i].str_array_count = src->str_array_count;
                        for (Sint32 j = 0; j < src->str_array_count; ++j) {
                            if (src->str_array[j]) {
                                batch_copy[i].str_array[j] = SDL_strdup(src->str_array[j]);
                                if (!batch_copy[i].str_array[j]) {
                                    copy_ok = false;
                                    break;
                                }
                            }
                        }
                        if (!copy_ok) {
                            break;
                        }
                    }
                }
                if (!copy_ok) {
                    for (size_t i = 0; i < copied; ++i) {
                        SDL_free(batch_copy[i].str1);
                        SDL_free(batch_copy[i].str2);
                        if (batch_copy[i].str_array) {
                            for (Sint32 j = 0; j < batch_copy[i].str_array_count; ++j) {
                                SDL_free(batch_copy[i].str_array[j]);
                            }
                            SDL_free(batch_copy[i].str_array);
                        }
                    }
                    SDL_free(batch_copy);
                    SDL_UnlockMutex(m);
                    FR_ReleaseLockRef();
                    return false;
                }
            }
            p->cur_batch++;
            g_fr.stats.event_count += batch_count;
            has_more = (p->cur_batch < p->num_batches) || (batch_count > 0);
            FR_UpdateReplayFinishedLocked();
        }
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();

    if (batch_copy) {
        SDL_AddAtomicInt(&g_fr_injecting_depth, 1);
        for (size_t i = 0; i < batch_count; ++i) {
            SDL_Event ev = batch_copy[i].event;
            switch (batch_copy[i].str_kind) {
            case SDLREC_EVSTR_TEXT_INPUT:
                ev.text.text = batch_copy[i].str1 ? SDL_CreateTemporaryString(batch_copy[i].str1) : NULL;
                break;
            case SDLREC_EVSTR_TEXT_EDITING:
                ev.edit.text = batch_copy[i].str1 ? SDL_CreateTemporaryString(batch_copy[i].str1) : NULL;
                break;
            case SDLREC_EVSTR_NOTIFICATION:
                ev.notification.action_id = batch_copy[i].str1 ? SDL_CreateTemporaryString(batch_copy[i].str1) : NULL;
                break;
            case SDLREC_EVSTR_DROP:
                ev.drop.source = batch_copy[i].str1 ? SDL_CreateTemporaryString(batch_copy[i].str1) : NULL;
                ev.drop.data = batch_copy[i].str2 ? SDL_CreateTemporaryString(batch_copy[i].str2) : NULL;
                break;
            case SDLREC_EVSTR_EDIT_CANDIDATES:
                ev.edit_candidates.candidates = (const char *const *)FR_AllocTemporaryStringArray(batch_copy[i].str_array, batch_copy[i].str_array_count);
                ev.edit_candidates.num_candidates = ev.edit_candidates.candidates ? batch_copy[i].str_array_count : 0;
                break;
            case SDLREC_EVSTR_CLIPBOARD:
                ev.clipboard.mime_types = FR_AllocTemporaryStringArray(batch_copy[i].str_array, batch_copy[i].str_array_count);
                ev.clipboard.num_mime_types = ev.clipboard.mime_types ? batch_copy[i].str_array_count : 0;
                break;
            default:
                break;
            }
            (void)SDL_PushEvent(&ev);

            SDL_free(batch_copy[i].str1);
            SDL_free(batch_copy[i].str2);
            if (batch_copy[i].str_array) {
                for (Sint32 j = 0; j < batch_copy[i].str_array_count; ++j) {
                    SDL_free(batch_copy[i].str_array[j]);
                }
                SDL_free(batch_copy[i].str_array);
            }
        }
        SDL_AddAtomicInt(&g_fr_injecting_depth, -1);
        SDL_free(batch_copy);
    }

    return has_more;
}

/* =========================================================================
 * Internal AsyncIO Deterministic Completion Hooks
 * ========================================================================= */

Uint64 SDL_FlightRecorder_NextAsyncIOSeqID(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return 0;
    }
    SDL_LockMutex(m);
    const Uint64 id = ++g_fr.asyncio_seq_counter;
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return id;
}

void SDL_FlightRecorder_OnAsyncIOCompleted(Uint64 seq_id, const SDL_AsyncIOOutcome *outcome)
{
    if (!outcome || seq_id == 0) {
        return;
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return;
    }
    SDL_LockMutex(m);
    if (!g_fr.dumping_ring &&
        (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RECORD ||
         g_fr.mode == SDL_FLIGHT_RECORDER_MODE_RINGBUFFER) &&
        (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_ASYNCIO)) {
        Uint8 payload[48];
        size_t pos = 0;
        pos += WriteVarU64(payload + pos, seq_id);
        payload[pos++] = (Uint8)outcome->type;
        payload[pos++] = (Uint8)outcome->result;
        pos += WriteVarU64(payload + pos, outcome->offset);
        pos += WriteVarU64(payload + pos, outcome->bytes_requested);
        pos += WriteVarU64(payload + pos, outcome->bytes_transferred);
        if (FR_EmitRecordLocked(SDLREC_TAG_ASYNCIO_RESULT, payload, pos)) {
            g_fr.stats.asyncio_completions++;
        }
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
}

bool SDL_FlightRecorder_PeekExpectedAsyncIOSeqID(Uint64 *out_seq_id)
{
    if (!out_seq_id) {
        return false;
    }
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return false;
    }
    SDL_LockMutex(m);
    bool have = false;
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
        (g_fr.flags & SDL_FLIGHT_RECORDER_FLAG_ASYNCIO) &&
        g_fr.replay->cur_asyncio < g_fr.replay->num_asyncio_records) {
        *out_seq_id = g_fr.replay->asyncio_records[g_fr.replay->cur_asyncio].seq_id;
        have = true;
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
    return have;
}

void SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID(void)
{
    SDL_Mutex *m = FR_AcquireLockRef();
    if (!m) {
        return;
    }
    SDL_LockMutex(m);
    if (g_fr.mode == SDL_FLIGHT_RECORDER_MODE_REPLAY && g_fr.replay &&
        g_fr.replay->cur_asyncio < g_fr.replay->num_asyncio_records) {
        g_fr.replay->cur_asyncio++;
        g_fr.stats.asyncio_completions++;
        FR_UpdateReplayFinishedLocked();
    }
    SDL_UnlockMutex(m);
    FR_ReleaseLockRef();
}
