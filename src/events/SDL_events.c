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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

// General event handling code for SDL

#include "SDL_events_c.h"
#include "SDL_eventwatch_c.h"
#include "SDL_windowevents_c.h"
#include "../SDL_hints_c.h"
#include "../audio/SDL_audio_c.h"
#include "../camera/SDL_camera_c.h"
#include "../timer/SDL_timer_c.h"
#include "../core/SDL_flightrecorder_c.h"
#include "../core/SDL_xray_c.h"
#include "../core/SDL_automation_c.h"
#include "../core/linux/SDL_udev.h"
#ifndef SDL_JOYSTICK_DISABLED
#include "../joystick/SDL_joystick_c.h"
#endif
#ifndef SDL_SENSOR_DISABLED
#include "../sensor/SDL_sensor_c.h"
#endif
#ifdef HAVE_DBUS_DBUS_H
#include "core/linux/SDL_dbus.h"
#endif
#include "../video/SDL_sysvideo.h"

#ifdef SDL_PLATFORM_ANDROID
#include "../core/android/SDL_android.h"
#include "../video/android/SDL_androidevents.h"
#endif

#ifdef SDL_PLATFORM_UNIX
#include "../tray/SDL_tray_utils.h"
#endif

// An arbitrary limit so we don't have unbounded growth
#define SDL_MAX_QUEUED_EVENTS 65535

// Determines how often we pump events if joystick or sensor subsystems are active
#define ENUMERATION_POLL_INTERVAL_NS (3 * SDL_NS_PER_SECOND)

// Determines how often to pump events if joysticks or sensors are actively being read
#define EVENT_POLL_INTERVAL_NS SDL_MS_TO_NS(1)

// Determines how often to pump events if tray items are active
#define TRAY_POLL_INTERVAL_NS SDL_MS_TO_NS(50)

// Determines how often to pump events if DBus is active
#define DBUS_POLL_INTERVAL_NS (3 * SDL_NS_PER_SECOND)

// Make sure the type in the SDL_Event aligns properly across the union
SDL_COMPILE_TIME_ASSERT(SDL_Event_type, sizeof(Uint32) == sizeof(SDL_EventType));

#define SDL2_SYSWMEVENT 0x201

#ifdef SDL_VIDEO_DRIVER_WINDOWS
#include "../core/windows/SDL_windows.h"
#endif

#ifdef SDL_VIDEO_DRIVER_X11
#include <X11/Xlib.h>
#endif

typedef struct SDL2_version
{
    Uint8 major;
    Uint8 minor;
    Uint8 patch;
} SDL2_version;

typedef enum
{
  SDL2_SYSWM_UNKNOWN
} SDL2_SYSWM_TYPE;

typedef struct SDL2_SysWMmsg
{
    SDL2_version version;
    SDL2_SYSWM_TYPE subsystem;
    union
    {
#ifdef SDL_VIDEO_DRIVER_WINDOWS
        struct {
            HWND hwnd;                  /**< The window for the message */
            UINT msg;                   /**< The type of message */
            WPARAM wParam;              /**< WORD message parameter */
            LPARAM lParam;              /**< LONG message parameter */
        } win;
#endif
#ifdef SDL_VIDEO_DRIVER_X11
        struct {
            XEvent event;
        } x11;
#endif
        /* Can't have an empty union */
        int dummy;
    } msg;
} SDL2_SysWMmsg;

static SDL_EventWatchList SDL_event_watchers;
static SDL_AtomicInt SDL_sentinel_pending;

typedef struct
{
    SDL_AtomicU32 bits[8];
} SDL_DisabledEventBlock;

static SDL_DisabledEventBlock SDL_disabled_events[256];
static SDL_AtomicInt SDL_userevents;

typedef struct SDL_TemporaryMemory
{
    void *memory;
    Uint64 serial; // The order in which the entries were added to the list of a thread
    struct SDL_TemporaryMemory *prev;
    struct SDL_TemporaryMemory *next;
} SDL_TemporaryMemory;

typedef struct SDL_TemporaryMemoryState
{
    SDL_TemporaryMemory *head;
    SDL_TemporaryMemory *tail;
    Uint64 last_serial;
    Uint64 last_kept_serial; // Entries up to this one were there before the current event callback
} SDL_TemporaryMemoryState;

static SDL_TLSID SDL_temporary_memory;

typedef struct SDL_EventEntry
{
    SDL_Event event;
    Uint64 serial; // The order in which the entries were added to the queue, 0 if this isn't in the queue
    SDL_TemporaryMemory *memory;
    struct SDL_EventEntry *prev;
    struct SDL_EventEntry *next;
} SDL_EventEntry;

static struct
{
    SDL_Mutex *lock;
    bool active;
    int count;
    int max_events_seen;
    SDL_EventEntry *head;
    SDL_EventEntry *tail;
    SDL_EventEntry *free;
    SDL_AtomicInt app_calls; // Not 0 while the thread that has the lock is calling the application
    Uint64 last_serial;
    Uint64 last_freed_serial; // Entries up to this one were freed in SDL_StopEventLoop()
} SDL_EventQ = { NULL, false, 0, 0, NULL, NULL, NULL, { 0 }, 0, 0 };


SDL_Mutex *SDL_event_lock = NULL; // This needs to support recursive locks
SDL_Mutex *SDL_joystick_lock = NULL; // This needs to support recursive locks
static SDL_Mutex *SDL_main_callbacks_lock = NULL;

// Held while another thread uses the window that receives wakeup events, never while calling the application
static SDL_Mutex *SDL_wakeup_lock = NULL;

// The video device that has a wakeup window, only set while the main thread waits for events.
// Other threads can't use SDL_GetVideoDevice() instead, because the main thread may be freeing the device.
static void *SDL_wakeup_device = NULL;

// The number of callbacks for the main thread that are running, only used in this thread
static int SDL_main_callbacks_depth = 0;

// Set if SDL_QuitEvents() couldn't remove the event watches, because another thread was calling them
static SDL_AtomicInt SDL_event_watches_outdated;

// Non-zero when a filter or at least one event watcher is registered (updated under SDL_event_lock)
static SDL_AtomicInt SDL_event_watchers_active;

static SDL_INLINE void SDL_UpdateEventWatchersActive(void)
{
    const int active = (SDL_event_watchers.filter.callback != NULL || SDL_event_watchers.count > 0) ? 1 : 0;
    SDL_SetAtomicInt(&SDL_event_watchers_active, active);
}

// Call this with SDL_event_lock locked
static void SDL_RemoveOutdatedEventWatches(void)
{
    if (SDL_GetAtomicInt(&SDL_event_watches_outdated)) {
        if (SDL_event_watchers.dispatching > 0) {
            // This is called in an event watch, so the list is still in use
            for (int i = 0; i < SDL_event_watchers.count; ++i) {
                SDL_event_watchers.watchers[i].removed = true;
            }
            SDL_event_watchers.removed = true;
            SDL_zero(SDL_event_watchers.filter);
        } else {
            SDL_QuitEventWatchList(&SDL_event_watchers);
        }
        SDL_UpdateEventWatchersActive();
        SDL_SetAtomicInt(&SDL_event_watches_outdated, 0);
    }
}

void SDL_CreateEventLock(void)
{
    if (!SDL_event_lock) {
        SDL_event_lock = SDL_CreateMutex();
    }
    if (!SDL_joystick_lock) {
        SDL_joystick_lock = SDL_CreateMutex();
    }
    if (!SDL_main_callbacks_lock) {
        SDL_main_callbacks_lock = SDL_CreateMutex();
    }
    if (!SDL_wakeup_lock) {
        SDL_wakeup_lock = SDL_CreateMutex();
    }
}

void SDL_DestroyEventLock(void)
{
    if (SDL_event_lock) {
        if (!SDL_GetAtomicInt(&SDL_event_watches_outdated)) {
            SDL_DestroyMutex(SDL_event_lock);
            SDL_event_lock = NULL;
        } else if (SDL_TryLockMutex(SDL_event_lock)) {
            SDL_RemoveOutdatedEventWatches();
            SDL_UnlockMutex(SDL_event_lock);
            SDL_DestroyMutex(SDL_event_lock);
            SDL_event_lock = NULL;
        }
        // Otherwise an event watch is still running in another thread, keep the lock until the next time
    }
    if (SDL_joystick_lock) {
        SDL_DestroyMutex(SDL_joystick_lock);
        SDL_joystick_lock = NULL;
    }
    if (SDL_main_callbacks_lock) {
        SDL_DestroyMutex(SDL_main_callbacks_lock);
        SDL_main_callbacks_lock = NULL;
    }
    if (SDL_wakeup_lock) {
        SDL_DestroyMutex(SDL_wakeup_lock);
        SDL_wakeup_lock = NULL;
    }
    if (SDL_EventQ.lock) {
        SDL_DestroyMutex(SDL_EventQ.lock);
        SDL_EventQ.lock = NULL;
    }
}

static void SDL_CleanupTemporaryMemory(void *data)
{
    SDL_TemporaryMemoryState *state = (SDL_TemporaryMemoryState *)data;

    state->last_kept_serial = 0;
    SDL_FreeTemporaryMemory();
    SDL_free(state);
}

static SDL_TemporaryMemoryState *SDL_GetTemporaryMemoryState(bool create)
{
    SDL_TemporaryMemoryState *state;

    state = (SDL_TemporaryMemoryState *)SDL_GetTLS(&SDL_temporary_memory);
    if (!state) {
        if (!create) {
            return NULL;
        }

        state = (SDL_TemporaryMemoryState *)SDL_calloc(1, sizeof(*state));
        if (!state) {
            return NULL;
        }

        if (!SDL_SetTLS(&SDL_temporary_memory, state, SDL_CleanupTemporaryMemory)) {
            SDL_free(state);
            return NULL;
        }
    }
    return state;
}

static SDL_TemporaryMemory *SDL_GetTemporaryMemoryEntry(SDL_TemporaryMemoryState *state, const void *mem)
{
    SDL_TemporaryMemory *entry;

    // Start from the end, it's likely to have been recently allocated
    for (entry = state->tail; entry; entry = entry->prev) {
        if (mem == entry->memory) {
            return entry;
        }
    }
    return NULL;
}

static void SDL_LinkTemporaryMemoryEntry(SDL_TemporaryMemoryState *state, SDL_TemporaryMemory *entry)
{
    entry->serial = ++state->last_serial;
    entry->prev = state->tail;
    entry->next = NULL;

    if (state->tail) {
        state->tail->next = entry;
    } else {
        state->head = entry;
    }
    state->tail = entry;
}

static void SDL_UnlinkTemporaryMemoryEntry(SDL_TemporaryMemoryState *state, SDL_TemporaryMemory *entry)
{
    if (state->head == entry) {
        state->head = entry->next;
    }
    if (state->tail == entry) {
        state->tail = entry->prev;
    }

    if (entry->prev) {
        entry->prev->next = entry->next;
    }
    if (entry->next) {
        entry->next->prev = entry->prev;
    }

    entry->prev = NULL;
    entry->next = NULL;
}

static void SDL_FreeTemporaryMemoryEntry(SDL_TemporaryMemoryState *state, SDL_TemporaryMemory *entry, bool free_data)
{
    if (free_data) {
        SDL_free(entry->memory);
    }
    SDL_free(entry);
}

static void SDL_LinkTemporaryMemoryToEvent(SDL_EventEntry *event, const void *mem)
{
    SDL_TemporaryMemoryState *state;
    SDL_TemporaryMemory *entry;

    state = SDL_GetTemporaryMemoryState(false);
    if (!state) {
        return;
    }

    entry = SDL_GetTemporaryMemoryEntry(state, mem);
    if (entry) {
        SDL_UnlinkTemporaryMemoryEntry(state, entry);
        entry->next = event->memory;
        event->memory = entry;
    }
}

static void SDL_TransferSysWMMemoryToEvent(SDL_EventEntry *event)
{
    SDL2_SysWMmsg **wmmsg = (SDL2_SysWMmsg **)((&event->event.common)+1);
    SDL2_SysWMmsg *mem = SDL_AllocateTemporaryMemory(sizeof(*mem));
    if (mem) {
        SDL_copyp(mem, *wmmsg);
        *wmmsg = mem;
        SDL_LinkTemporaryMemoryToEvent(event, mem);
    }
}

// Transfer the event memory from the thread-local event memory list to the event
static void SDL_TransferTemporaryMemoryToEvent(SDL_EventEntry *event)
{
    switch (event->event.type) {
    case SDL_EVENT_TEXT_EDITING:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.edit.text);
        break;
    case SDL_EVENT_TEXT_EDITING_CANDIDATES:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.edit_candidates.candidates);
        break;
    case SDL_EVENT_TEXT_INPUT:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.text.text);
        break;
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_FILE:
    case SDL_EVENT_DROP_TEXT:
    case SDL_EVENT_DROP_COMPLETE:
    case SDL_EVENT_DROP_POSITION:
    case SDL_EVENT_DROP_WINDOW:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.drop.source);
        SDL_LinkTemporaryMemoryToEvent(event, event->event.drop.data);
        break;
    case SDL_EVENT_CLIPBOARD_UPDATE:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.clipboard.mime_types);
        break;
    case SDL_EVENT_NOTIFICATION_ACTION_INVOKED:
        SDL_LinkTemporaryMemoryToEvent(event, event->event.notification.action_id);
        break;
    case SDL_EVENT_PATH_MODIFIED:
    case SDL_EVENT_PATH_CREATED:
    case SDL_EVENT_PATH_REMOVED:
    case SDL_EVENT_PATH_REMOVED_SELF:
        if (event->event.path_watch.path) {
            SDL_LinkTemporaryMemoryToEvent(event, event->event.path_watch.path);
        }
        break;
    case SDL2_SYSWMEVENT:
        // We need to copy the stack pointer into temporary memory
        SDL_TransferSysWMMemoryToEvent(event);
        break;
    default:
        break;
    }
}

// Transfer the event memory from the event to the thread-local event memory list
static void SDL_TransferTemporaryMemoryFromEvent(SDL_EventEntry *event)
{
    SDL_TemporaryMemoryState *state;
    SDL_TemporaryMemory *entry, *next;

    if (!event->memory) {
        return;
    }

    state = SDL_GetTemporaryMemoryState(true);
    if (!state) {
        return;  // this is now a leak, but you probably have bigger problems if malloc failed.
    }

    for (entry = event->memory; entry; entry = next) {
        next = entry->next;
        SDL_LinkTemporaryMemoryEntry(state, entry);
    }
    event->memory = NULL;
}

static void *SDL_FreeLater(void *memory)
{
    SDL_TemporaryMemoryState *state;

    if (memory == NULL) {
        return NULL;
    }

    // Make sure we're not adding this to the list twice
    //SDL_assert(!SDL_ClaimTemporaryMemory(memory));

    state = SDL_GetTemporaryMemoryState(true);
    if (!state) {
        return memory;  // this is now a leak, but you probably have bigger problems if malloc failed.
    }

    SDL_TemporaryMemory *entry = (SDL_TemporaryMemory *)SDL_malloc(sizeof(*entry));
    if (!entry) {
        return memory;  // this is now a leak, but you probably have bigger problems if malloc failed. We could probably pool up and reuse entries, though.
    }

    entry->memory = memory;

    SDL_LinkTemporaryMemoryEntry(state, entry);

    return memory;
}

void *SDL_AllocateTemporaryMemory(size_t size)
{
    return SDL_FreeLater(SDL_malloc(size));
}

const char *SDL_CreateTemporaryString(const char *string)
{
    if (string) {
        return (const char *)SDL_FreeLater(SDL_strdup(string));
    }
    return NULL;
}

void *SDL_ClaimTemporaryMemory(const void *mem)
{
    SDL_TemporaryMemoryState *state;

    state = SDL_GetTemporaryMemoryState(false);
    if (state && mem) {
        SDL_TemporaryMemory *entry = SDL_GetTemporaryMemoryEntry(state, mem);
        if (entry) {
            SDL_UnlinkTemporaryMemoryEntry(state, entry);
            SDL_FreeTemporaryMemoryEntry(state, entry, false);
            return (void *)mem;
        }
    }
    return NULL;
}

void SDL_FreeTemporaryMemory(void)
{
    SDL_TemporaryMemoryState *state;

    state = SDL_GetTemporaryMemoryState(false);
    if (!state) {
        return;
    }

    // The callers of an event callback still use what was there before it was called
    while (state->tail && state->tail->serial > state->last_kept_serial) {
        SDL_TemporaryMemory *entry = state->tail;

        SDL_UnlinkTemporaryMemoryEntry(state, entry);
        SDL_FreeTemporaryMemoryEntry(state, entry, true);
    }
}

#ifdef SDL_JOYSTICK_DISABLED

void SDL_OnUpdateJoysticksChanged(void)
{
}

#else

static bool SDL_update_joysticks = true;

void SDL_OnUpdateJoysticksChanged(void)
{
    if (SDL_JoystickUpdateThreadRunning() && SDL_GetJoystickAsyncUpdateInterval() >= 0) {
        SDL_update_joysticks = false;
    } else {
        SDL_update_joysticks = SDL_GetHintBoolean(SDL_HINT_AUTO_UPDATE_JOYSTICKS, true);
    }
}

static void SDLCALL SDL_AutoUpdateJoysticksChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    SDL_OnUpdateJoysticksChanged();
}

#endif // !SDL_JOYSTICK_DISABLED

#ifndef SDL_SENSOR_DISABLED

static bool SDL_update_sensors = true;

static void SDLCALL SDL_AutoUpdateSensorsChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    SDL_update_sensors = SDL_GetStringBoolean(hint, true);
}

#endif // !SDL_SENSOR_DISABLED

static void SDLCALL SDL_PollSentinelChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    SDL_SetEventEnabled(SDL_EVENT_POLL_SENTINEL, SDL_GetStringBoolean(hint, true));
}

/**
 * Verbosity of logged events as defined in SDL_HINT_EVENT_LOGGING:
 *  - 0: (default) no logging
 *  - 1: logging of most events
 *  - 2: as above, plus mouse, pen, and finger motion
 */
static int SDL_EventLoggingVerbosity = 0;

static void SDLCALL SDL_EventLoggingChanged(void *userdata, const char *name, const char *oldValue, const char *hint)
{
    SDL_EventLoggingVerbosity = (hint && *hint) ? SDL_clamp(SDL_atoi(hint), 0, 3) : 0;
}

// Print the name and the details of an event, and return the length that is needed for all of it
static int SDL_AddDetail(char *buf, int buflen, const char *name, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(4);
static int SDL_AddDetail(char *buf, int buflen, const char *name, SDL_PRINTF_FORMAT_STRING const char *fmt, ...)
{
    const int name_length = SDL_snprintf(buf, buflen, "%s", name);
    int details_length;
    va_list ap;

    va_start(ap, fmt);
    if (name_length < buflen) {
        details_length = SDL_vsnprintf(buf + name_length, buflen - name_length, fmt, ap);
    } else {
        details_length = SDL_vsnprintf(NULL, 0, fmt, ap);
    }
    va_end(ap);

    return name_length + details_length;
}

int SDL_GetEventDescription(const SDL_Event *event, char *buf, int buflen)
{
    if (!buf) {
        buflen = 0;
    }

    if (!event) {
        return SDL_snprintf(buf, buflen, "(null)");
    }

    static const char *pen_axisnames[] = { "PRESSURE", "XTILT", "YTILT", "DISTANCE", "ROTATION", "SLIDER", "TANGENTIAL_PRESSURE" };
    SDL_COMPILE_TIME_ASSERT(pen_axisnames_array_matches, SDL_arraysize(pen_axisnames) == SDL_PEN_AXIS_COUNT);

    char name[64];
    int rc = 0;

// this is to make the SDL_AddDetail() calls cleaner.
#define uint unsigned int

    name[0] = '\0';

    // !!! FIXME: This code is kinda ugly, sorry.

    if ((event->type >= SDL_EVENT_USER) && (event->type <= SDL_EVENT_LAST)) {
        char plusstr[16];
        SDL_strlcpy(name, "SDL_EVENT_USER", sizeof(name));
        if (event->type > SDL_EVENT_USER) {
            (void)SDL_snprintf(plusstr, sizeof(plusstr), "+%u", ((uint)event->type) - SDL_EVENT_USER);
        } else {
            plusstr[0] = '\0';
        }
        rc = SDL_AddDetail(buf, buflen, name, "%s (timestamp=%" SDL_PRIu64 " windowid=%u code=%d data1=%p data2=%p)",
                           plusstr, event->user.timestamp, (uint)event->user.windowID,
                           (int)event->user.code, event->user.data1, event->user.data2);
    }

    switch (event->type) {
#define SDL_EVENT_CASE(x) \
    case x:               \
        SDL_strlcpy(name, #x, sizeof(name));
        SDL_EVENT_CASE(SDL_EVENT_FIRST)
        rc = SDL_AddDetail(buf, buflen, name, " (THIS IS PROBABLY A BUG!)");
        break;
        SDL_EVENT_CASE(SDL_EVENT_QUIT)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 ")", event->quit.timestamp);
        break;
        SDL_EVENT_CASE(SDL_EVENT_TERMINATING)
        break;
        SDL_EVENT_CASE(SDL_EVENT_LOW_MEMORY)
        break;
        SDL_EVENT_CASE(SDL_EVENT_WILL_ENTER_BACKGROUND)
        break;
        SDL_EVENT_CASE(SDL_EVENT_DID_ENTER_BACKGROUND)
        break;
        SDL_EVENT_CASE(SDL_EVENT_WILL_ENTER_FOREGROUND)
        break;
        SDL_EVENT_CASE(SDL_EVENT_DID_ENTER_FOREGROUND)
        break;
        SDL_EVENT_CASE(SDL_EVENT_LOCALE_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_SYSTEM_THEME_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_SYSTEM_PREFERENCE_CHANGED)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " pref=%d)",
                           event->pref.timestamp, (int)event->pref.pref);
        break;
        SDL_EVENT_CASE(SDL_EVENT_SYSTEM_TEXT_SCALE_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_SYSTEM_CURSOR_SCALE_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_SYSTEM_ACCENT_COLOR_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_KEYMAP_CHANGED)
        break;
        SDL_EVENT_CASE(SDL_EVENT_CLIPBOARD_UPDATE)
        break;

#define SDL_RENDEREVENT_CASE(x)                \
    case x:                                    \
        SDL_strlcpy(name, #x, sizeof(name));   \
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " event=%s windowid=%u)", \
                           event->display.timestamp, name, (uint)event->render.windowID); \
        break
        SDL_RENDEREVENT_CASE(SDL_EVENT_RENDER_TARGETS_RESET);
        SDL_RENDEREVENT_CASE(SDL_EVENT_RENDER_DEVICE_RESET);
        SDL_RENDEREVENT_CASE(SDL_EVENT_RENDER_DEVICE_LOST);

#define SDL_DISPLAYEVENT_CASE(x)               \
    case x:                                    \
        SDL_strlcpy(name, #x, sizeof(name));   \
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " display=%u event=%s data1=%d, data2=%d)", \
                           event->display.timestamp, (uint)event->display.displayID, name, (int)event->display.data1, (int)event->display.data2); \
        break
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_ORIENTATION);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_ADDED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_REMOVED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_MOVED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED);
        SDL_DISPLAYEVENT_CASE(SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED);
#undef SDL_DISPLAYEVENT_CASE

#define SDL_WINDOWEVENT_CASE(x)                \
    case x:                                    \
        SDL_strlcpy(name, #x, sizeof(name)); \
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u event=%s data1=%d data2=%d)", \
                           event->window.timestamp, (uint)event->window.windowID, name, (int)event->window.data1, (int)event->window.data2); \
        break
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_SHOWN);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_HIDDEN);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_EXPOSED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_MOVED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_RESIZED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_METAL_VIEW_RESIZED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_MINIMIZED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_MAXIMIZED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_RESTORED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_MOUSE_ENTER);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_MOUSE_LEAVE);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_FOCUS_GAINED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_FOCUS_LOST);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_HIT_TEST);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_ICCPROF_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_DISPLAY_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_SAFE_AREA_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_OCCLUDED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_LEAVE_FULLSCREEN);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_DESTROYED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_HDR_STATE_CHANGED);
        SDL_WINDOWEVENT_CASE(SDL_EVENT_WINDOW_SETTINGS_CHANGED);
#undef SDL_WINDOWEVENT_CASE

#define PRINT_KEYDEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%u)", event->kdevice.timestamp, (uint)event->kdevice.which)
        SDL_EVENT_CASE(SDL_EVENT_KEYBOARD_ADDED)
        PRINT_KEYDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_KEYBOARD_REMOVED)
        PRINT_KEYDEV_EVENT(event);
        break;
#undef PRINT_KEYDEV_EVENT

#define PRINT_KEY_EVENT(event)                                                                                                              \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u state=%s repeat=%s scancode=%u (%s) keycode=%u (%s) mod=0x%x)", \
                       event->key.timestamp, (uint)event->key.windowID, (uint)event->key.which,                                             \
                       event->key.down ? "pressed" : "released",                                                                            \
                       event->key.repeat ? "true" : "false",                                                                                \
                       (uint)event->key.scancode,                                                                                           \
                       SDL_GetScancodeName(event->key.scancode),                                                                            \
                       (uint)event->key.key,                                                                                                \
                       SDL_GetKeyName(event->key.key),                                                                                      \
                       (uint)event->key.mod)
        SDL_EVENT_CASE(SDL_EVENT_KEY_DOWN)
        PRINT_KEY_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_KEY_UP)
        PRINT_KEY_EVENT(event);
        break;
#undef PRINT_KEY_EVENT

        SDL_EVENT_CASE(SDL_EVENT_TEXT_EDITING)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u text='%s' start=%d length=%d)",
                           event->edit.timestamp, (uint)event->edit.windowID,
                           event->edit.text, (int)event->edit.start, (int)event->edit.length);
        break;

        SDL_EVENT_CASE(SDL_EVENT_TEXT_EDITING_CANDIDATES)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u num_candidates=%d selected_candidate=%d)",
                           event->edit_candidates.timestamp, (uint)event->edit_candidates.windowID,
                           (int)event->edit_candidates.num_candidates, (int)event->edit_candidates.selected_candidate);
        break;

        SDL_EVENT_CASE(SDL_EVENT_TEXT_INPUT)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u text='%s')", event->text.timestamp, (uint)event->text.windowID, event->text.text);
        break;
        SDL_EVENT_CASE(SDL_EVENT_SCREEN_KEYBOARD_SHOWN)
        break;
        SDL_EVENT_CASE(SDL_EVENT_SCREEN_KEYBOARD_HIDDEN)
        break;

#define PRINT_MOUSEDEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%u)", event->mdevice.timestamp, (uint)event->mdevice.which)
        SDL_EVENT_CASE(SDL_EVENT_MOUSE_ADDED)
        PRINT_MOUSEDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_MOUSE_REMOVED)
        PRINT_MOUSEDEV_EVENT(event);
        break;
#undef PRINT_MOUSEDEV_EVENT

        SDL_EVENT_CASE(SDL_EVENT_MOUSE_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u state=%u x=%g y=%g xrel=%g yrel=%g)",
                           event->motion.timestamp, (uint)event->motion.windowID,
                           (uint)event->motion.which, (uint)event->motion.state,
                           event->motion.x, event->motion.y,
                           event->motion.xrel, event->motion.yrel);
        break;

#define PRINT_MBUTTON_EVENT(event)                                                                                              \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u button=%u state=%s clicks=%u x=%g y=%g)", \
                       event->button.timestamp, (uint)event->button.windowID,                                             \
                       (uint)event->button.which, (uint)event->button.button,                                                   \
                       event->button.down ? "pressed" : "released",                                                             \
                       (uint)event->button.clicks, event->button.x, event->button.y)
        SDL_EVENT_CASE(SDL_EVENT_MOUSE_BUTTON_DOWN)
        PRINT_MBUTTON_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_MOUSE_BUTTON_UP)
        PRINT_MBUTTON_EVENT(event);
        break;
#undef PRINT_MBUTTON_EVENT

        SDL_EVENT_CASE(SDL_EVENT_MOUSE_WHEEL)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u x=%g y=%g integer_x=%d integer_y=%d direction=%s)",
                           event->wheel.timestamp, (uint)event->wheel.windowID,
                           (uint)event->wheel.which, event->wheel.x, event->wheel.y,
                           (int)event->wheel.integer_x, (int)event->wheel.integer_y,
                           event->wheel.direction == SDL_MOUSEWHEEL_NORMAL ? "normal" : "flipped");
        break;

        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_AXIS_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d axis=%u value=%d)",
                           event->jaxis.timestamp, (int)event->jaxis.which,
                           (uint)event->jaxis.axis, (int)event->jaxis.value);
        break;

        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_BALL_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d ball=%u xrel=%d yrel=%d)",
                           event->jball.timestamp, (int)event->jball.which,
                           (uint)event->jball.ball, (int)event->jball.xrel, (int)event->jball.yrel);
        break;

        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_HAT_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d hat=%u value=%u)",
                           event->jhat.timestamp, (int)event->jhat.which,
                           (uint)event->jhat.hat, (uint)event->jhat.value);
        break;

#define PRINT_JBUTTON_EVENT(event)                                                              \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d button=%u state=%s)", \
                       event->jbutton.timestamp, (int)event->jbutton.which,               \
                       (uint)event->jbutton.button, event->jbutton.down ? "pressed" : "released")
        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_BUTTON_DOWN)
        PRINT_JBUTTON_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_BUTTON_UP)
        PRINT_JBUTTON_EVENT(event);
        break;
#undef PRINT_JBUTTON_EVENT

        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_BATTERY_UPDATED)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d state=%d percent=%d)",
                           event->jbattery.timestamp, (int)event->jbattery.which,
                           (int)event->jbattery.state, event->jbattery.percent);
        break;

#define PRINT_JOYDEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d)", event->jdevice.timestamp, (int)event->jdevice.which)
        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_ADDED)
        PRINT_JOYDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_REMOVED)
        PRINT_JOYDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_JOYSTICK_UPDATE_COMPLETE)
        PRINT_JOYDEV_EVENT(event);
        break;
#undef PRINT_JOYDEV_EVENT

        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_AXIS_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d axis=%u value=%d)",
                           event->gaxis.timestamp, (int)event->gaxis.which,
                           (uint)event->gaxis.axis, (int)event->gaxis.value);
        break;

#define PRINT_CBUTTON_EVENT(event)                                                              \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d button=%u state=%s)", \
                       event->gbutton.timestamp, (int)event->gbutton.which,               \
                       (uint)event->gbutton.button, event->gbutton.down ? "pressed" : "released")
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        PRINT_CBUTTON_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_BUTTON_UP)
        PRINT_CBUTTON_EVENT(event);
        break;
#undef PRINT_CBUTTON_EVENT

#define PRINT_GAMEPADDEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d)", event->gdevice.timestamp, (int)event->gdevice.which)
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_ADDED)
        PRINT_GAMEPADDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_REMOVED)
        PRINT_GAMEPADDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_REMAPPED)
        PRINT_GAMEPADDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_UPDATE_COMPLETE)
        PRINT_GAMEPADDEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED)
        PRINT_GAMEPADDEV_EVENT(event);
        break;
#undef PRINT_GAMEPADDEV_EVENT

#define PRINT_CTOUCHPAD_EVENT(event)                                                                                     \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d touchpad=%d finger=%d x=%f y=%f pressure=%f)", \
                       event->gtouchpad.timestamp, (int)event->gtouchpad.which,                                    \
                       (int)event->gtouchpad.touchpad, (int)event->gtouchpad.finger,                                     \
                       event->gtouchpad.x, event->gtouchpad.y, event->gtouchpad.pressure)
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN)
        PRINT_CTOUCHPAD_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_TOUCHPAD_UP)
        PRINT_CTOUCHPAD_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION)
        PRINT_CTOUCHPAD_EVENT(event);
        break;
#undef PRINT_CTOUCHPAD_EVENT

        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_SENSOR_UPDATE)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d sensor=%d data[0]=%f data[1]=%f data[2]=%f)",
                           event->gsensor.timestamp, (int)event->gsensor.which, (int)event->gsensor.sensor,
                           event->gsensor.data[0], event->gsensor.data[1], event->gsensor.data[2]);
        break;

#define PRINT_CAPSENSE_EVENT(event)                                                                            \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d capsense=%u state=%s)", \
                       event->gcapsense.timestamp, (int)event->gcapsense.which,                                \
                       event->gcapsense.capsense, event->gcapsense.down ? "touch" : "release")
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_CAPSENSE_TOUCH)
        PRINT_CAPSENSE_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_GAMEPAD_CAPSENSE_RELEASE)
        PRINT_CAPSENSE_EVENT(event);
        break;
#undef PRINT_CAPSENSE_EVENT

#define PRINT_FINGER_EVENT(event)                                                                                                                      \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " touchid=%" SDL_PRIu64 " fingerid=%" SDL_PRIu64 " x=%f y=%f dx=%f dy=%f pressure=%f)", \
                       event->tfinger.timestamp, event->tfinger.touchID,                                                              \
                       event->tfinger.fingerID, event->tfinger.x, event->tfinger.y,                                                         \
                       event->tfinger.dx, event->tfinger.dy, event->tfinger.pressure)
        SDL_EVENT_CASE(SDL_EVENT_FINGER_DOWN)
        PRINT_FINGER_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_FINGER_UP)
        PRINT_FINGER_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_FINGER_CANCELED)
        PRINT_FINGER_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_FINGER_MOTION)
        PRINT_FINGER_EVENT(event);
        break;
#undef PRINT_FINGER_EVENT

#define PRINT_PINCH_EVENT(event)                                                                                                                      \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " scale=%f)", \
                       event->pinch.timestamp, event->pinch.scale)
        SDL_EVENT_CASE(SDL_EVENT_PINCH_BEGIN)
        PRINT_PINCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PINCH_UPDATE)
        PRINT_PINCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PINCH_END)
        PRINT_PINCH_EVENT(event);
        break;
#undef PRINT_PINCH_EVENT

#define PRINT_HOLD_EVENT(event)                                                                                                                      \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " fingers=%u)", \
                       event->hold.timestamp, (uint)event->hold.fingers)
        SDL_EVENT_CASE(SDL_EVENT_HOLD_BEGIN)
        PRINT_HOLD_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_HOLD_END)
        PRINT_HOLD_EVENT(event);
        break;
#undef PRINT_HOLD_EVENT

#define PRINT_PTOUCH_EVENT(event)                                                                             \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u pen_state=%u x=%g y=%g eraser=%s state=%s)", \
                       event->ptouch.timestamp, (uint)event->ptouch.windowID, (uint)event->ptouch.which, (uint)event->ptouch.pen_state, event->ptouch.x, event->ptouch.y, \
                       event->ptouch.eraser ? "yes" : "no", event->ptouch.down ? "down" : "up")
        SDL_EVENT_CASE(SDL_EVENT_PEN_DOWN)
        PRINT_PTOUCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PEN_UP)
        PRINT_PTOUCH_EVENT(event);
        break;
#undef PRINT_PTOUCH_EVENT

#define PRINT_PPROXIMITY_EVENT(event)                                                                             \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u)", \
                       event->pproximity.timestamp, (uint)event->pproximity.windowID, (uint)event->pproximity.which)
        SDL_EVENT_CASE(SDL_EVENT_PEN_PROXIMITY_IN)
        PRINT_PPROXIMITY_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PEN_PROXIMITY_OUT)
        PRINT_PPROXIMITY_EVENT(event);
        break;
#undef PRINT_PPROXIMITY_EVENT

        SDL_EVENT_CASE(SDL_EVENT_PEN_AXIS)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u pen_state=%u x=%g y=%g axis=%s value=%g)",
                           event->paxis.timestamp, (uint)event->paxis.windowID, (uint)event->paxis.which, (uint)event->paxis.pen_state, event->paxis.x, event->paxis.y,
                           ((((int) event->paxis.axis) >= 0) && (event->paxis.axis < SDL_arraysize(pen_axisnames))) ? pen_axisnames[event->paxis.axis] : "[UNKNOWN]", event->paxis.value);
        break;

        SDL_EVENT_CASE(SDL_EVENT_PEN_MOTION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u pen_state=%u x=%g y=%g)",
                           event->pmotion.timestamp, (uint)event->pmotion.windowID, (uint)event->pmotion.which, (uint)event->pmotion.pen_state, event->pmotion.x, event->pmotion.y);
        break;

#define PRINT_PBUTTON_EVENT(event)                                                                                                               \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%u which=%u pen_state=%u x=%g y=%g button=%u state=%s)", \
                       event->pbutton.timestamp, (uint)event->pbutton.windowID, (uint)event->pbutton.which, (uint)event->pbutton.pen_state, event->pbutton.x, event->pbutton.y, \
                       (uint)event->pbutton.button, event->pbutton.down ? "down" : "up")
        SDL_EVENT_CASE(SDL_EVENT_PEN_BUTTON_DOWN)
        PRINT_PBUTTON_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PEN_BUTTON_UP)
        PRINT_PBUTTON_EVENT(event);
        break;
#undef PRINT_PBUTTON_EVENT

#define PRINT_DROP_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (data='%s' timestamp=%" SDL_PRIu64 " windowid=%u x=%f y=%f)", event->drop.data, event->drop.timestamp, (uint)event->drop.windowID, event->drop.x, event->drop.y)
        SDL_EVENT_CASE(SDL_EVENT_DROP_FILE)
        PRINT_DROP_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_DROP_TEXT)
        PRINT_DROP_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_DROP_BEGIN)
        PRINT_DROP_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_DROP_COMPLETE)
        PRINT_DROP_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_DROP_POSITION)
        PRINT_DROP_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_DROP_WINDOW)
        PRINT_DROP_EVENT(event);
        break;
#undef PRINT_DROP_EVENT

#define PRINT_AUDIODEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%u recording=%s)", event->adevice.timestamp, (uint)event->adevice.which, event->adevice.recording ? "true" : "false")
        SDL_EVENT_CASE(SDL_EVENT_AUDIO_DEVICE_ADDED)
        PRINT_AUDIODEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_AUDIO_DEVICE_REMOVED)
        PRINT_AUDIODEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED)
        PRINT_AUDIODEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED)
        PRINT_AUDIODEV_EVENT(event);
        break;
#undef PRINT_AUDIODEV_EVENT

#define PRINT_CAMERADEV_EVENT(event) rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%u)", event->cdevice.timestamp, (uint)event->cdevice.which)
        SDL_EVENT_CASE(SDL_EVENT_CAMERA_DEVICE_ADDED)
        PRINT_CAMERADEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_CAMERA_DEVICE_REMOVED)
        PRINT_CAMERADEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_CAMERA_DEVICE_APPROVED)
        PRINT_CAMERADEV_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_CAMERA_DEVICE_DENIED)
        PRINT_CAMERADEV_EVENT(event);
        break;
#undef PRINT_CAMERADEV_EVENT

        SDL_EVENT_CASE(SDL_EVENT_NOTIFICATION_ACTION_INVOKED)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%" SDL_PRIu32 " button_id='%s')",
                           event->notification.timestamp, event->notification.which, event->notification.action_id);
        break;

#define PRINT_PATHWATCH_EVENT(event)                                                                \
    rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " path='%s')",                 \
                       event->path_watch.timestamp,                                                 \
                       event->path_watch.path ? event->path_watch.path : "")
        SDL_EVENT_CASE(SDL_EVENT_PATH_MODIFIED)
        PRINT_PATHWATCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PATH_CREATED)
        PRINT_PATHWATCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PATH_REMOVED)
        PRINT_PATHWATCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PATH_REMOVED_SELF)
        PRINT_PATHWATCH_EVENT(event);
        break;
        SDL_EVENT_CASE(SDL_EVENT_PATH_WATCH_ERROR)
        PRINT_PATHWATCH_EVENT(event);
        break;
#undef PRINT_PATHWATCH_EVENT

        SDL_EVENT_CASE(SDL_EVENT_MENU_BUTTON_CLICKED)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%" SDL_PRIu32 " user_event_type=%u)",
                           event->menu.timestamp, event->menu.windowID, (unsigned int)event->menu.user_event_type);
        break;
        SDL_EVENT_CASE(SDL_EVENT_MENU_CHECKABLE_CLICKED)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " windowid=%" SDL_PRIu32 " user_event_type=%u)",
                           event->menu.timestamp, event->menu.windowID, (unsigned int)event->menu.user_event_type);
        break;

        SDL_EVENT_CASE(SDL_EVENT_LOCATION)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " latitude=%g longitude=%g altitude=%g)",
                           event->location.timestamp, event->location.latitude, event->location.longitude, event->location.altitude);
        break;

        SDL_EVENT_CASE(SDL_EVENT_SENSOR_UPDATE)
        rc = SDL_AddDetail(buf, buflen, name, " (timestamp=%" SDL_PRIu64 " which=%d data[0]=%f data[1]=%f data[2]=%f data[3]=%f data[4]=%f data[5]=%f)",
                           event->sensor.timestamp, (int)event->sensor.which,
                           event->sensor.data[0], event->sensor.data[1], event->sensor.data[2],
                           event->sensor.data[3], event->sensor.data[4], event->sensor.data[5]);
        break;

#undef SDL_EVENT_CASE

    case SDL_EVENT_POLL_SENTINEL:
        // No logging necessary for this one
        break;

    default:
        if (!name[0]) {
            if (event->type >= SDL_EVENT_USER) {
                SDL_strlcpy(name, "USER", sizeof(name));
            } else {
                SDL_strlcpy(name, "UNKNOWN", sizeof(name));
            }
            rc = SDL_AddDetail(buf, buflen, name, " 0x%x", (uint)event->type);
        }
        break;
    }
#undef uint

    if (rc == 0) {
        // This event has no details, or not even a name
        rc = SDL_snprintf(buf, buflen, "%s", name);
    }
    return rc;
}

static void SDL_LogEvent(const SDL_Event *event)
{
    if (!event) {
        return;
    }

    // sensor/mouse/pen/finger/pinch motion are spammy, ignore these if they aren't demanded.
    if ((SDL_EventLoggingVerbosity < 2) &&
        ((event->type == SDL_EVENT_MOUSE_MOTION) ||
         (event->type == SDL_EVENT_FINGER_MOTION) ||
         (event->type == SDL_EVENT_PEN_AXIS) ||
         (event->type == SDL_EVENT_PEN_MOTION) ||
         (event->type == SDL_EVENT_PINCH_UPDATE) ||
         (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) ||
         (event->type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) ||
         (event->type == SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION) ||
         (event->type == SDL_EVENT_GAMEPAD_UPDATE_COMPLETE) ||
         (event->type == SDL_EVENT_JOYSTICK_AXIS_MOTION) ||
         (event->type == SDL_EVENT_JOYSTICK_UPDATE_COMPLETE) ||
         (event->type == SDL_EVENT_SENSOR_UPDATE))) {
        return;
    }

    char buf[256];
    SDL_GetEventDescription(event, buf, sizeof (buf));  // long texts and file names are cut off here.
    if (buf[0]) {
        SDL_Log("SDL EVENT: %s", buf);
    }
}

static void SDL_CancelRunningMainThreadCallbacks(void);

void SDL_StopEventLoop(void)
{
    const char *report = SDL_GetHint("SDL_EVENT_QUEUE_STATISTICS");
    int i;
    SDL_EventEntry *entry;

    if (!SDL_TryLockMutex(SDL_EventQ.lock)) {
        if (SDL_GetAtomicInt(&SDL_EventQ.app_calls) > 0) {
            // An event filter may wait for a callback that comes after the one that is quitting the events
            SDL_CancelRunningMainThreadCallbacks();
        }
        SDL_LockMutex(SDL_EventQ.lock);
    }

    SDL_EventQ.active = false;

    if (report && SDL_atoi(report)) {
        SDL_Log("SDL EVENT QUEUE: Maximum events in-flight: %d",
                SDL_EventQ.max_events_seen);
    }

    // Clean out EventQ
    for (entry = SDL_EventQ.head; entry;) {
        SDL_EventEntry *next = entry->next;
        SDL_TransferTemporaryMemoryFromEvent(entry);
        SDL_free(entry);
        entry = next;
    }
    for (entry = SDL_EventQ.free; entry;) {
        SDL_EventEntry *next = entry->next;
        SDL_free(entry);
        entry = next;
    }

    SDL_EventQ.count = 0;
    SDL_EventQ.max_events_seen = 0;
    SDL_EventQ.head = NULL;
    SDL_EventQ.tail = NULL;
    SDL_EventQ.free = NULL;
    SDL_EventQ.last_freed_serial = SDL_EventQ.last_serial;
    SDL_SetAtomicInt(&SDL_sentinel_pending, 0);

    // Clear disabled event state
    for (i = 0; i < SDL_arraysize(SDL_disabled_events); ++i) {
        for (int j = 0; j < SDL_arraysize(SDL_disabled_events[i].bits); ++j) {
            SDL_SetAtomicU32(&SDL_disabled_events[i].bits[j], 0);
        }
    }

    // Other threads may be waiting for the lock, so it's only destroyed in SDL_DestroyEventLock()
    SDL_UnlockMutex(SDL_EventQ.lock);
}

static void SDL_QuitEventWatches(void)
{
    // Another thread may be calling the event watches, this waits until it's done
    bool locked = true;
    if (SDL_main_callbacks_depth == 0) {
        SDL_LockMutex(SDL_event_lock);
    } else {
        // But if a callback is quitting the events, the event watch may be waiting for it or for one that comes after it
        locked = SDL_TryLockMutex(SDL_event_lock);
    }
    if (locked) {
        SDL_QuitEventWatchList(&SDL_event_watchers);
        SDL_UpdateEventWatchersActive();
    } else {
        SDL_SetAtomicInt(&SDL_event_watchers_active, 0);
    }
    SDL_SetAtomicInt(&SDL_event_watches_outdated, locked ? 0 : 1);
    SDL_QuitWindowEventWatch(); // Only the main thread uses these
    if (locked) {
        SDL_UnlockMutex(SDL_event_lock);
    }
}

// This function (and associated calls) may be called more than once
bool SDL_StartEventLoop(void)
{
    /* We'll leave the event queue alone, since we might have gotten
       some important events at launch (like SDL_EVENT_DROP_FILE)

       FIXME: Does this introduce any other bugs with events at startup?
     */

    // Create the lock and set ourselves active
#ifndef SDL_THREADS_DISABLED
    if (!SDL_EventQ.lock) {
        SDL_EventQ.lock = SDL_CreateMutex();
        if (SDL_EventQ.lock == NULL) {
            return false;
        }
    }
    SDL_LockMutex(SDL_EventQ.lock);

    if (!SDL_InitEventWatchList(&SDL_event_watchers)) {
        SDL_UnlockMutex(SDL_EventQ.lock);
        return false;
    }
#endif // !SDL_THREADS_DISABLED

    SDL_InitWindowEventWatch();

    SDL_EventQ.active = true;

#ifndef SDL_THREADS_DISABLED
    SDL_UnlockMutex(SDL_EventQ.lock);
#endif
    return true;
}

// Add an event to the event queue -- called with the queue locked
static int SDL_AddEvent(SDL_Event *event)
{
    SDL_EventEntry *entry;
    const int initial_count = SDL_EventQ.count;
    int final_count;

    if (initial_count >= SDL_MAX_QUEUED_EVENTS) {
        SDL_SetError("Event queue is full (%d events)", initial_count);
        return 0;
    }

    if (SDL_EventQ.free == NULL) {
        entry = (SDL_EventEntry *)SDL_malloc(sizeof(*entry));
        if (entry == NULL) {
            return 0;
        }
    } else {
        entry = SDL_EventQ.free;
        SDL_EventQ.free = entry->next;
    }

    SDL_copyp(&entry->event, event);
    if (event->type == SDL_EVENT_POLL_SENTINEL) {
        SDL_AddAtomicInt(&SDL_sentinel_pending, 1);
    }
    entry->memory = NULL;
    SDL_TransferTemporaryMemoryToEvent(entry);

    // The log output function may pump events, which frees the temporary memory of this thread
    if (SDL_EventLoggingVerbosity > 0) {
        SDL_AddAtomicInt(&SDL_EventQ.app_calls, 1);
        SDL_LogEvent(event);
        SDL_AddAtomicInt(&SDL_EventQ.app_calls, -1);
    }

    if (SDL_EventQ.tail) {
        SDL_EventQ.tail->next = entry;
        entry->prev = SDL_EventQ.tail;
        SDL_EventQ.tail = entry;
        entry->next = NULL;
    } else {
        SDL_assert(!SDL_EventQ.head);
        SDL_EventQ.head = entry;
        SDL_EventQ.tail = entry;
        entry->prev = NULL;
        entry->next = NULL;
    }
    entry->serial = ++SDL_EventQ.last_serial;

    final_count = ++SDL_EventQ.count;
    if (final_count > SDL_EventQ.max_events_seen) {
        SDL_EventQ.max_events_seen = final_count;
    }

    if (SDL_FlightRecorder_IsRecordingEvents() && event->type != SDL_EVENT_POLL_SENTINEL) {
        SDL_FlightRecorder_OnEventAdded(&entry->event);
    }

    return 1;
}

// Remove an event from the queue -- called with the queue locked
static void SDL_CutEvent(SDL_EventEntry *entry)
{
    if (entry->memory) {
        SDL_TransferTemporaryMemoryFromEvent(entry);
    }

    if (entry->prev) {
        entry->prev->next = entry->next;
    }
    if (entry->next) {
        entry->next->prev = entry->prev;
    }

    if (entry == SDL_EventQ.head) {
        SDL_assert(entry->prev == NULL);
        SDL_EventQ.head = entry->next;
    }
    if (entry == SDL_EventQ.tail) {
        SDL_assert(entry->next == NULL);
        SDL_EventQ.tail = entry->prev;
    }

    if (entry->event.type == SDL_EVENT_POLL_SENTINEL) {
        SDL_AddAtomicInt(&SDL_sentinel_pending, -1);
    }

    entry->serial = 0;
    entry->next = SDL_EventQ.free;
    SDL_EventQ.free = entry;
    SDL_assert(SDL_EventQ.count > 0);
    SDL_EventQ.count--;
}

// Cut all events not accepted by the filter -- called with the queue locked
static void SDL_FilterQueuedEvents(SDL_EventFilter filter, void *userdata)
{
    // Events that the filter adds aren't passed to it, a filter that replaces events would never be done
    const Uint64 last_serial = SDL_EventQ.last_serial;
    SDL_EventEntry *entry, *next;

    for (entry = SDL_EventQ.head; entry && entry->serial <= last_serial; entry = next) {
        const Uint64 serial = entry->serial;
        Uint64 next_serial;
        bool accepted;

        next = entry->next;
        next_serial = next ? next->serial : 0;

        accepted = filter(userdata, &entry->event);

        // The filter may have used the queue, so these entries may have been cut, added again or freed
        if (serial <= SDL_EventQ.last_freed_serial) {
            break;
        }
        if (entry->serial == serial) {
            next = entry->next;
            if (!accepted) {
                SDL_CutEvent(entry);
            }
        } else if (next && next->serial != next_serial) {
            for (next = SDL_EventQ.head; next && next->serial < serial; next = next->next) {
            }
        }
    }
}

static void SDL_SendWakeupEvent(void)
{
#ifdef SDL_PLATFORM_ANDROID
    Android_SendLifecycleEvent(SDL_ANDROID_LIFECYCLE_WAKE);
#else
    if (!SDL_AtomicLoadPtrRelaxed(&SDL_wakeup_device)) {
        return;
    }
    SDL_LockMutex(SDL_wakeup_lock);
    {
        SDL_VideoDevice *_this = (SDL_VideoDevice *)SDL_GetAtomicPointer(&SDL_wakeup_device);
        if (_this) {
            // We only want to do this once while waiting for an event, so set it to NULL here
            SDL_Window *wakeup_window = (SDL_Window *)SDL_SetAtomicPointer(&_this->wakeup_window, NULL);
            SDL_SetAtomicPointer(&SDL_wakeup_device, NULL);
            if (wakeup_window) {
                _this->SendWakeupEvent(_this, wakeup_window);
            }
        }
    }
    SDL_UnlockMutex(SDL_wakeup_lock);
#endif
}

// Call this before the window is destroyed. No other thread uses it for a wakeup event after this returns.
void SDL_ReleaseWakeupWindow(SDL_Window *window)
{
    SDL_LockMutex(SDL_wakeup_lock);
    {
        SDL_VideoDevice *_this = (SDL_VideoDevice *)SDL_GetAtomicPointer(&SDL_wakeup_device);
        if (_this && SDL_CompareAndSwapAtomicPointer(&_this->wakeup_window, window, NULL)) {
            SDL_SetAtomicPointer(&SDL_wakeup_device, NULL);
        }
    }
    SDL_UnlockMutex(SDL_wakeup_lock);
}

// Lock the event queue, take a peep at it, and unlock it
static int SDL_PeepEventsInternal(SDL_Event *events, int numevents, SDL_EventAction action,
                                  Uint32 minType, Uint32 maxType, bool include_sentinel)
{
    int i, used, sentinels_expected = 0;
    bool wakeup = false;

    // Lock the event queue
    used = 0;

    SDL_LockMutex(SDL_EventQ.lock);
    {
        // Don't look after we've quit
        if (!SDL_EventQ.active) {
            // We get a few spurious events at shutdown, so don't warn then
            if (action == SDL_GETEVENT) {
                SDL_SetError("The event system has been shut down");
            }
            SDL_UnlockMutex(SDL_EventQ.lock);
            return -1;
        }
        if (action == SDL_ADDEVENT) {
            CHECK_PARAM(!events) {
                SDL_UnlockMutex(SDL_EventQ.lock);
                SDL_InvalidParamError("events");
                return -1;
            }
            for (i = 0; i < numevents; ++i) {
                if (SDL_AddEvent(&events[i])) {
                    if (events[i].type != SDL_EVENT_POLL_SENTINEL) {
                        wakeup = true;
                    }
                    ++used;
                }
            }
        } else {
            SDL_EventEntry *entry, *next;
            Uint32 type;

            for (entry = SDL_EventQ.head; entry && (events == NULL || used < numevents); entry = next) {
                next = entry->next;
                type = entry->event.type;
                if (minType <= type && type <= maxType) {
                    if (events) {
                        SDL_copyp(&events[used], &entry->event);

                        if (action == SDL_GETEVENT) {
                            SDL_CutEvent(entry);
                        }
                    }
                    if (type == SDL_EVENT_POLL_SENTINEL) {
                        // Special handling for the sentinel event
                        if (!include_sentinel) {
                            // Skip it, we don't want to include it
                            continue;
                        }
                        if (events == NULL || action != SDL_GETEVENT) {
                            ++sentinels_expected;
                        }
                        if (SDL_AtomicLoadIntAcquire(&SDL_sentinel_pending) > sentinels_expected) {
                            // Skip it, there's another one pending
                            continue;
                        }
                    }
                    ++used;
                }
            }
        }
    }
    SDL_UnlockMutex(SDL_EventQ.lock);

    if (wakeup) {
        SDL_SendWakeupEvent();
    }

    return used;
}
int SDL_PeepEvents(SDL_Event *events, int numevents, SDL_EventAction action,
                   Uint32 minType, Uint32 maxType)
{
    return SDL_PeepEventsInternal(events, numevents, action, minType, maxType, false);
}

bool SDL_HasEvent(Uint32 type)
{
    return SDL_HasEvents(type, type);
}

bool SDL_HasEvents(Uint32 minType, Uint32 maxType)
{
    bool found = false;

    SDL_LockMutex(SDL_EventQ.lock);
    {
        if (SDL_EventQ.active) {
            for (SDL_EventEntry *entry = SDL_EventQ.head; entry; entry = entry->next) {
                const Uint32 type = entry->event.type;
                if (minType <= type && type <= maxType && type != SDL_EVENT_POLL_SENTINEL) {
                    found = true;
                    break;
                }
            }
        }
    }
    SDL_UnlockMutex(SDL_EventQ.lock);

    return found;
}

void SDL_FlushEvent(Uint32 type)
{
    SDL_FlushEvents(type, type);
}

void SDL_FlushEvents(Uint32 minType, Uint32 maxType)
{
    SDL_EventEntry *entry, *next;
    Uint32 type;

    // Make sure the events are current
#if 0
    /* Actually, we can't do this since we might be flushing while processing
       a resize event, and calling this might trigger further resize events.
    */
    SDL_PumpEvents();
#endif

    // Lock the event queue
    SDL_LockMutex(SDL_EventQ.lock);
    {
        // Don't look after we've quit
        if (!SDL_EventQ.active) {
            SDL_UnlockMutex(SDL_EventQ.lock);
            return;
        }
        for (entry = SDL_EventQ.head; entry; entry = next) {
            next = entry->next;
            type = entry->event.type;
            if (minType <= type && type <= maxType) {
                SDL_CutEvent(entry);
            }
        }
    }
    SDL_UnlockMutex(SDL_EventQ.lock);
}

typedef enum
{
    SDL_MAIN_CALLBACK_WAITING,
    SDL_MAIN_CALLBACK_COMPLETE,
    SDL_MAIN_CALLBACK_CANCELED,
} SDL_MainThreadCallbackState;

typedef struct SDL_MainThreadCallbackEntry
{
    SDL_MainThreadCallback callback;
    void *userdata;
    SDL_AtomicInt state;
    SDL_Semaphore *semaphore;
    Uint64 batch; // Set by SDL_RunMainThreadCallbacks(), higher for callbacks that were taken out of the queue later
    struct SDL_MainThreadCallbackEntry *next;
} SDL_MainThreadCallbackEntry;

// These are protected by SDL_main_callbacks_lock
static SDL_MainThreadCallbackEntry *SDL_main_callbacks_head;
static SDL_MainThreadCallbackEntry *SDL_main_callbacks_tail;
static SDL_MainThreadCallbackEntry *SDL_main_callbacks_running; // Taken out of the queue by SDL_RunMainThreadCallbacks(), but not called yet
static bool SDL_main_callbacks_canceled; // Set by SDL_QuitEvents() until the events are initialized again
static SDL_AtomicInt SDL_main_callbacks_pending; // Non-zero when head or running is non-NULL (updated under SDL_main_callbacks_lock)

static SDL_INLINE void SDL_UpdateMainCallbacksPending(void)
{
    SDL_SetAtomicInt(&SDL_main_callbacks_pending, (SDL_main_callbacks_head || SDL_main_callbacks_running) ? 1 : 0);
}

static SDL_MainThreadCallbackEntry *SDL_CreateMainThreadCallback(SDL_MainThreadCallback callback, void *userdata, bool wait_complete)
{
    SDL_MainThreadCallbackEntry *entry = (SDL_MainThreadCallbackEntry *)SDL_malloc(sizeof(*entry));
    if (!entry) {
        return NULL;
    }

    entry->callback = callback;
    entry->userdata = userdata;
    SDL_SetAtomicInt(&entry->state, SDL_MAIN_CALLBACK_WAITING);
    if (wait_complete) {
        entry->semaphore = SDL_CreateSemaphore(0);
        if (!entry->semaphore) {
            SDL_free(entry);
            return NULL;
        }
    } else {
        entry->semaphore = NULL;
    }
    entry->batch = 0;
    entry->next = NULL;

    return entry;
}

static void SDL_DestroyMainThreadCallback(SDL_MainThreadCallbackEntry *entry)
{
    if (entry->semaphore) {
        SDL_DestroySemaphore(entry->semaphore);
    }
    SDL_free(entry);
}

void SDL_InitMainThreadCallbacks(void)
{
    SDL_LockMutex(SDL_main_callbacks_lock);
    {
        SDL_assert(SDL_main_callbacks_head == NULL &&
                   SDL_main_callbacks_tail == NULL);
        SDL_main_callbacks_canceled = false;
        SDL_UpdateMainCallbacksPending();
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);
}

static void SDL_CancelMainThreadCallbacks(SDL_MainThreadCallbackEntry *entry)
{
    while (entry) {
        SDL_MainThreadCallbackEntry *next = entry->next;

        if (entry->semaphore) {
            // Let the waiting thread know this is canceled
            SDL_SetAtomicInt(&entry->state, SDL_MAIN_CALLBACK_CANCELED);
            SDL_SignalSemaphore(entry->semaphore);
        } else {
            // Nobody's waiting for this, clean it up
            SDL_DestroyMainThreadCallback(entry);
        }
        entry = next;
    }
}

static void SDL_QuitMainThreadCallbacks(void)
{
    SDL_MainThreadCallbackEntry *entry;

    SDL_LockMutex(SDL_main_callbacks_lock);
    {
        entry = SDL_main_callbacks_head;
        SDL_main_callbacks_head = NULL;
        SDL_main_callbacks_tail = NULL;
        SDL_main_callbacks_canceled = true;
        SDL_UpdateMainCallbacksPending();
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);

    SDL_CancelMainThreadCallbacks(entry);
}

// Cancels the callbacks that SDL_RunMainThreadCallbacks() hasn't called yet, if other threads are waiting for them
static void SDL_CancelRunningMainThreadCallbacks(void)
{
    SDL_MainThreadCallbackEntry *canceled = NULL;

    SDL_LockMutex(SDL_main_callbacks_lock);
    {
        SDL_MainThreadCallbackEntry **link = &SDL_main_callbacks_running;
        while (*link) {
            SDL_MainThreadCallbackEntry *entry = *link;
            if (entry->semaphore) {
                *link = entry->next;
                entry->next = canceled;
                canceled = entry;
            } else {
                link = &entry->next;
            }
        }
        SDL_UpdateMainCallbacksPending();
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);

    SDL_CancelMainThreadCallbacks(canceled);
}

static void SDL_RunMainThreadCallbacks(void)
{
    static Uint64 last_batch; // Protected by SDL_main_callbacks_lock
    SDL_MainThreadCallbackEntry *entry;
    Uint64 batch;

    if (!SDL_AtomicLoadIntAcquire(&SDL_main_callbacks_pending)) {
        return;
    }

    SDL_LockMutex(SDL_main_callbacks_lock);
    {
        batch = ++last_batch;
        for (entry = SDL_main_callbacks_head; entry; entry = entry->next) {
            entry->batch = batch;
        }
        if (SDL_main_callbacks_head) {
            // A callback may pump events, then the ones that come after it are still here
            SDL_main_callbacks_tail->next = SDL_main_callbacks_running;
            SDL_main_callbacks_running = SDL_main_callbacks_head;
            SDL_main_callbacks_head = NULL;
            SDL_main_callbacks_tail = NULL;
        }
        entry = SDL_main_callbacks_running;
        if (entry && entry->batch < batch) {
            entry = NULL;
        }
        if (entry) {
            SDL_main_callbacks_running = entry->next;
        }
        SDL_UpdateMainCallbacksPending();
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);

    while (entry) {
        ++SDL_main_callbacks_depth;
        entry->callback(entry->userdata);
        --SDL_main_callbacks_depth;

        if (entry->semaphore) {
            // Let the waiting thread know this is done
            SDL_SetAtomicInt(&entry->state, SDL_MAIN_CALLBACK_COMPLETE);
            SDL_SignalSemaphore(entry->semaphore);
        } else {
            // Nobody's waiting for this, clean it up
            SDL_DestroyMainThreadCallback(entry);
        }

        SDL_LockMutex(SDL_main_callbacks_lock);
        {
            entry = SDL_main_callbacks_running;
            if (entry && entry->batch < batch) {
                // This one comes after the callback that is pumping events
                entry = NULL;
            }
            if (entry) {
                SDL_main_callbacks_running = entry->next;
            }
            SDL_UpdateMainCallbacksPending();
        }
        SDL_UnlockMutex(SDL_main_callbacks_lock);
    }
}

bool SDL_RunOnMainThread(SDL_MainThreadCallback callback, void *userdata, bool wait_complete)
{
    if (SDL_IsMainThread() || !SDL_WasInit(SDL_INIT_EVENTS)) {
        // No need to queue the callback
        callback(userdata);
        return true;
    }

    SDL_MainThreadCallbackEntry *entry = SDL_CreateMainThreadCallback(callback, userdata, wait_complete);
    if (!entry) {
        return false;
    }

    bool canceled;
    SDL_LockMutex(SDL_main_callbacks_lock);
    {
        canceled = SDL_main_callbacks_canceled;
        if (canceled) {
            // The main thread doesn't run callbacks any more
        } else if (SDL_main_callbacks_tail) {
            SDL_main_callbacks_tail->next = entry;
            SDL_main_callbacks_tail = entry;
            SDL_SetAtomicInt(&SDL_main_callbacks_pending, 1);
        } else {
            SDL_main_callbacks_head = entry;
            SDL_main_callbacks_tail = entry;
            SDL_SetAtomicInt(&SDL_main_callbacks_pending, 1);
        }
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);

    if (canceled) {
        SDL_DestroyMainThreadCallback(entry);
        return SDL_SetError("Callback canceled");
    }

    // If the main thread is waiting for events, wake it up
    SDL_SendWakeupEvent();

    if (!wait_complete) {
        // Queued for execution, wait not requested
        return true;
    }

    SDL_WaitSemaphore(entry->semaphore);

    switch (SDL_GetAtomicInt(&entry->state)) {
    case SDL_MAIN_CALLBACK_COMPLETE:
        // Execution complete!
        SDL_DestroyMainThreadCallback(entry);
        return true;

    case SDL_MAIN_CALLBACK_CANCELED:
        // The callback was canceled on the main thread
        SDL_DestroyMainThreadCallback(entry);
        return SDL_SetError("Callback canceled");

    default:
        // Probably hit a deadlock in the callback
        // We can't destroy the entry as the semaphore will be signaled
        // if it ever comes back, just leak it here.
        return SDL_SetError("Callback timed out");
    }
}

void SDL_PumpEventMaintenance(void)
{
#ifdef SDL_USE_LIBUDEV
    SDL_UDEV_Poll();
#endif

#ifndef SDL_AUDIO_DISABLED
    SDL_UpdateAudio();
#endif

#ifndef SDL_CAMERA_DISABLED
    SDL_UpdateCamera();
#endif

#ifndef SDL_SENSOR_DISABLED
    // Check for sensor state change
    if (SDL_update_sensors) {
        SDL_UpdateSensors();
    }
#endif

#ifndef SDL_JOYSTICK_DISABLED
    // Check for joystick state change
    if (SDL_update_joysticks) {
        SDL_UpdateJoysticks();
    }
#endif

    SDL_SendPendingPenProximity();

    SDL_UpdateCursorAnimation();

    SDL_UpdateTrays();

    SDL_SendPendingSignalEvents(); // in case we had a signal handler fire, etc.
}

// Run the system dependent event loops
static void SDL_PumpEventsInternal(bool push_sentinel)
{
    // This should only be called on the main thread, check in debug builds
    SDL_assert(SDL_IsMainThread());
    const Uint64 xray_pump_tok = SDL_XRAY_TRACE_BEGIN_INTERNAL("events", "SDL_PumpEvents");

    // Free any temporary memory from old events
    SDL_FreeTemporaryMemory();

    // Release any keys held down from last frame
    SDL_ReleaseAutoReleaseKeys();

    // Run any pending main thread callbacks
    SDL_RunMainThreadCallbacks();
    SDL_AutomationPumpPendingIfNeeded();

    if (SDL_FlightRecorder_IsReplayingEvents()) {
        // Deterministic replay suppresses live OS input noise and injects the next recorded batch.
        SDL_FlightRecorder_InjectNextEventBatch();
    } else {
#ifdef SDL_USE_LIBDBUS
        // DBus event processing is independent of the video subsystem
        SDL_DBus_PumpEvents();
#endif

#ifdef SDL_PLATFORM_ANDROID
        // Android event processing is independent of the video subsystem
        Android_PumpEvents(0);
#else
        // Get events from the video subsystem
        SDL_VideoDevice *_this = SDL_GetVideoDevice();
        if (_this) {
            _this->PumpEvents(_this);
        }
#endif

        SDL_PumpEventMaintenance();

        if (SDL_FlightRecorder_IsRecordingEvents()) {
            SDL_FlightRecorder_OnPumpBarrier();
        }
    }

    if (push_sentinel && SDL_EventEnabled(SDL_EVENT_POLL_SENTINEL)) {
        SDL_Event sentinel;

        // Make sure we don't already have a sentinel in the queue, and add one to the end
        if (SDL_AtomicLoadIntRelaxed(&SDL_sentinel_pending) > 0) {
            SDL_PeepEventsInternal(&sentinel, 1, SDL_GETEVENT, SDL_EVENT_POLL_SENTINEL, SDL_EVENT_POLL_SENTINEL, true);
        }

        sentinel.type = SDL_EVENT_POLL_SENTINEL;
        sentinel.common.timestamp = 0;
        SDL_PushEvent(&sentinel);
    }
    SDL_XRAY_TRACE_END_INTERNAL(xray_pump_tok, "events", "SDL_PumpEvents");
}

void SDL_PumpEvents(void)
{
    SDL_PumpEventsInternal(false);
}

// Public functions

bool SDL_PollEvent(SDL_Event *event)
{
    if (event && SDL_AtomicLoadIntAcquire(&SDL_sentinel_pending) > 0) {
        bool got_event = false;
        SDL_LockMutex(SDL_EventQ.lock);
        if (!SDL_EventQ.active) {
            SDL_SetError("The event system has been shut down");
        } else {
            SDL_EventEntry *entry = SDL_EventQ.head;
            while (entry) {
                const Uint32 type = entry->event.type;
                if (type == SDL_EVENT_POLL_SENTINEL) {
                    SDL_EventEntry *next = entry->next;
                    SDL_CutEvent(entry);
                    if (SDL_AtomicLoadIntAcquire(&SDL_sentinel_pending) > 0) {
                        entry = next;
                        continue;
                    }
                    break;
                }
                SDL_copyp(event, &entry->event);
                SDL_CutEvent(entry);
                got_event = true;
                break;
            }
        }
        SDL_UnlockMutex(SDL_EventQ.lock);
        return got_event;
    }
    return SDL_WaitEventTimeoutNS(event, 0);
}

static Sint64 SDL_events_get_polling_interval(void)
{
    Sint64 poll_intervalNS = SDL_MAX_SINT64;

#ifndef SDL_JOYSTICK_DISABLED
    if (SDL_WasInit(SDL_INIT_JOYSTICK) && SDL_update_joysticks) {
        if (SDL_JoysticksOpened()) {
            // If we have joysticks open, we need to poll rapidly for events
            poll_intervalNS = SDL_min(poll_intervalNS, EVENT_POLL_INTERVAL_NS);
        } else {
            // If not, just poll every few seconds to enumerate new joysticks
            poll_intervalNS = SDL_min(poll_intervalNS, ENUMERATION_POLL_INTERVAL_NS);
        }
    }
#endif

#ifndef SDL_SENSOR_DISABLED
    if (SDL_WasInit(SDL_INIT_SENSOR) && SDL_update_sensors && SDL_SensorsOpened()) {
        // If we have sensors open, we need to poll rapidly for events
        poll_intervalNS = SDL_min(poll_intervalNS, EVENT_POLL_INTERVAL_NS);
    }
#endif

#ifdef SDL_PLATFORM_UNIX
    if (SDL_HasActiveTrays()) {
        // Tray events on *nix platforms run separately from window system events, and need periodic polling
        poll_intervalNS = SDL_min(poll_intervalNS, TRAY_POLL_INTERVAL_NS);
    }
#endif

#ifdef SDL_USE_LIBDBUS
    // Wake periodically to pump DBus events
    poll_intervalNS = SDL_min(poll_intervalNS, DBUS_POLL_INTERVAL_NS);
#endif
    return poll_intervalNS;
}

#ifndef SDL_PLATFORM_ANDROID

static bool SDL_HasMainThreadCallbacks(void)
{
    if (!SDL_AtomicLoadIntAcquire(&SDL_main_callbacks_pending)) {
        return false;
    }

    bool result = false;

    SDL_LockMutex(SDL_main_callbacks_lock);
    if (SDL_main_callbacks_head) {
        result = true;
    }
    SDL_UnlockMutex(SDL_main_callbacks_lock);

    return result;
}

static SDL_Window *SDL_find_active_window(SDL_VideoDevice *_this)
{
    SDL_Window *window;
    for (window = _this->windows; window; window = window->next) {
        if (!window->is_destroying) {
            return window;
        }
    }
    return NULL;
}

// If another thread is using the previous window for a wakeup event, this waits until it's done
static void SDL_SetWakeupWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_LockMutex(SDL_wakeup_lock);
    SDL_SetAtomicPointer(&_this->wakeup_window, window);
    SDL_SetAtomicPointer(&SDL_wakeup_device, window ? _this : NULL);
    SDL_UnlockMutex(SDL_wakeup_lock);
}

static int SDL_WaitEventTimeout_Device(SDL_Event *event, Uint64 start, Sint64 timeoutNS)
{
    Sint64 loop_timeoutNS = timeoutNS;
    Sint64 poll_intervalNS = SDL_events_get_polling_interval();

    for (;;) {
        int status;
        /* Pump events on entry and each time we wake to ensure:
           a) All pending events are batch processed after waking up from a wait
           b) Waiting can be completely skipped if events are already available to be pumped
           c) Periodic processing that takes place in some platform PumpEvents() functions happens
           d) Signals received in WaitEventTimeout() are turned into SDL events
        */
        SDL_PumpEventsInternal(true);

        status = SDL_PeepEvents(event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST);
        if (status < 0) {
            // Got an error: return
            break;
        }
        if (status > 0) {
            // There is an event, we can return.
            return 1;
        }
        // No events found in the queue, call WaitEventTimeout to wait for an event.
        if (timeoutNS > 0) {
            Sint64 elapsed = SDL_GetTicksNS_Raw() - start;
            if (elapsed >= timeoutNS) {
                return 0;
            }
            loop_timeoutNS = (timeoutNS - elapsed);
        }
        // Adjust the timeout for any polling requirements we currently have.
        if (poll_intervalNS != SDL_MAX_SINT64) {
            if (loop_timeoutNS >= 0) {
                loop_timeoutNS = SDL_min(loop_timeoutNS, poll_intervalNS);
            } else {
                loop_timeoutNS = poll_intervalNS;
            }
        }
        // Look if the driver can wait and if a window is available to send the wakeup event.
        // Pumping events runs callbacks, which may have shut down the video subsystem or destroyed
        // the window of the previous wait.
        SDL_VideoDevice *_this = SDL_GetVideoDevice();
        if (!_this || !_this->WaitEventTimeout || !_this->SendWakeupEvent) {
            return -1;
        }
        SDL_Window *wakeup_window = SDL_find_active_window(_this);
        if (!wakeup_window) {
            return -1;
        }
        SDL_SetWakeupWindow(_this, wakeup_window);
        // Check again before waiting: another thread might have added an event
        // or a main thread callback before wakeup_window was set
        if (SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) > 0 ||
            SDL_HasMainThreadCallbacks()) {
            SDL_SetWakeupWindow(_this, NULL);
            continue;
        }
        status = _this->WaitEventTimeout(_this, loop_timeoutNS);
        // Some drivers dispatch events while they wait, so the device may be gone here as well
        if (_this == SDL_GetVideoDevice()) {
            SDL_SetWakeupWindow(_this, NULL);
        }
        if (status == 0 && poll_intervalNS != SDL_MAX_SINT64 && loop_timeoutNS == poll_intervalNS) {
            // We may have woken up to poll. Try again
            continue;
        } else if (status <= 0) {
            // There is either an error or the timeout is elapsed: return
            return status;
        }
        /* An event was found and pumped into the SDL events queue. Continue the loop
          to let SDL_PeepEvents pick it up .*/
    }
    return 0;
}

#endif // !SDL_PLATFORM_ANDROID

bool SDL_WaitEvent(SDL_Event *event)
{
    return SDL_WaitEventTimeoutNS(event, -1);
}

bool SDL_WaitEventTimeout(SDL_Event *event, Sint32 timeoutMS)
{
    Sint64 timeoutNS;

    if (timeoutMS > 0) {
        timeoutNS = SDL_MS_TO_NS(timeoutMS);
    } else {
        timeoutNS = timeoutMS;
    }
    return SDL_WaitEventTimeoutNS(event, timeoutNS);
}

bool SDL_WaitEventTimeoutNS(SDL_Event *event, Sint64 timeoutNS)
{
    Uint64 start, expiration;
    bool include_sentinel = (timeoutNS == 0);
    int result;

    if (timeoutNS > 0) {
        start = SDL_GetTicksNS_Raw();
        expiration = start + timeoutNS;
    } else {
        start = 0;
        expiration = 0;
    }

    // If there isn't a poll sentinel event pending, pump events and add one
    if (SDL_AtomicLoadIntAcquire(&SDL_sentinel_pending) == 0) {
        SDL_PumpEventsInternal(true);
    }

    // First check for existing events
    result = SDL_PeepEventsInternal(event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST, include_sentinel);
    if (result < 0) {
        return false;
    }
    if (include_sentinel) {
        if (event) {
            if (event->type == SDL_EVENT_POLL_SENTINEL) {
                // Reached the end of a poll cycle, and not willing to wait
                return false;
            }
        } else {
            // Need to peek the next event to check for sentinel
            SDL_Event dummy;

            if (SDL_PeepEventsInternal(&dummy, 1, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST, true) &&
                dummy.type == SDL_EVENT_POLL_SENTINEL) {
                SDL_PeepEventsInternal(&dummy, 1, SDL_GETEVENT, SDL_EVENT_POLL_SENTINEL, SDL_EVENT_POLL_SENTINEL, true);
                // Reached the end of a poll cycle, and not willing to wait
                return false;
            }
        }
    }
    if (result == 0) {
        if (timeoutNS == 0) {
            // No events available, and not willing to wait
            return false;
        }
    } else {
        // Has existing events
        if (!event) {
            // The application expects callbacks to run even if events are pending
            SDL_RunMainThreadCallbacks();
        }
        return true;
    }
    // We should have completely handled timeoutNS == 0 above
    SDL_assert(timeoutNS != 0);

#ifdef SDL_PLATFORM_ANDROID
    for (;;) {
        SDL_PumpEventsInternal(true);

        if (SDL_PeepEvents(event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) > 0) {
            return true;
        }

        // Wake up periodically if joysticks or sensors need to be polled
        Sint64 delay = SDL_events_get_polling_interval();
        if (timeoutNS > 0) {
            Uint64 now = SDL_GetTicksNS_Raw();
            if (now >= expiration) {
                // Timeout expired and no events
                return false;
            }
            delay = SDL_min((Sint64)(expiration - now), delay);
        }
        if (delay == SDL_MAX_SINT64) {
            delay = -1;
        }
        Android_PumpEvents(delay);
    }
#else
    result = SDL_WaitEventTimeout_Device(event, start, timeoutNS);
    if (result > 0) {
        return true;
    } else if (result == 0) {
        return false;
    } else {
        /* There may be implementation-defined conditions where the backend cannot
         * reliably wait for the next event. If that happens, fall back to polling.
         */
    }

    for (;;) {
        SDL_PumpEventsInternal(true);

        if (SDL_PeepEvents(event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) > 0) {
            return true;
        }

        Uint64 delay = EVENT_POLL_INTERVAL_NS;
        if (timeoutNS > 0) {
            Uint64 now = SDL_GetTicksNS_Raw();
            if (now >= expiration) {
                // Timeout expired and no events
                return false;
            }
            delay = SDL_min((expiration - now), delay);
        }
        SDL_DelayNS(delay);
    }
#endif // SDL_PLATFORM_ANDROID
}

static bool SDL_CallEventWatchers(SDL_Event *event)
{
    SDL_TemporaryMemoryState *state;
    Uint64 last_kept_serial = 0;
    bool result;

    if (event->common.type == SDL_EVENT_POLL_SENTINEL) {
        return true;
    }
    if (SDL_AtomicLoadIntRelaxed(&SDL_event_watches_outdated) ||
        !SDL_AtomicLoadIntAcquire(&SDL_event_watchers_active)) {
        // Nothing active (or nothing was added since SDL_QuitEvents())
        return true;
    }

    // The callbacks may pump events, and that must not free the memory of this event
    state = SDL_GetTemporaryMemoryState(false);
    if (state) {
        last_kept_serial = state->last_kept_serial;
        state->last_kept_serial = state->last_serial;
    }

    result = SDL_DispatchEventWatchList(&SDL_event_watchers, event);

    // The callbacks may have created or freed the state
    state = SDL_GetTemporaryMemoryState(false);
    if (state) {
        state->last_kept_serial = last_kept_serial;
    }
    return result;
}

bool SDL_PushEvent(SDL_Event *event)
{
    if (!event->common.timestamp) {
        event->common.timestamp = SDL_GetTicksNS_Raw();
    }

    if (event->type == SDL_EVENT_KEY_DOWN) {
        SDL_XRAY_ON_KEY_EVENT(event->key.scancode, event->key.mod, true);
    }

    if (!SDL_CallEventWatchers(event)) {
        SDL_ClearError();
        return false;
    }

    bool added = false;
    SDL_LockMutex(SDL_EventQ.lock);
    if (SDL_EventQ.active) {
        added = (SDL_AddEvent(event) > 0);
    }
    SDL_UnlockMutex(SDL_EventQ.lock);

    if (!added) {
        return false;
    }
    if (event->type != SDL_EVENT_POLL_SENTINEL && SDL_AtomicLoadPtrRelaxed(&SDL_wakeup_device)) {
        SDL_SendWakeupEvent();
    }
    return true;
}

void SDL_SetEventFilter(SDL_EventFilter filter, void *userdata)
{
    SDL_LockMutex(SDL_event_lock);
    {
        SDL_RemoveOutdatedEventWatches();

        // Set filter and discard pending events
        SDL_event_watchers.filter.callback = filter;
        SDL_event_watchers.filter.userdata = userdata;
        SDL_UpdateEventWatchersActive();
        if (filter) {
            SDL_LockMutex(SDL_EventQ.lock);
            SDL_AddAtomicInt(&SDL_EventQ.app_calls, 1);
            {
                SDL_FilterQueuedEvents(filter, userdata);
            }
            SDL_AddAtomicInt(&SDL_EventQ.app_calls, -1);
            SDL_UnlockMutex(SDL_EventQ.lock);
        }
    }
    SDL_UnlockMutex(SDL_event_lock);
}

bool SDL_GetEventFilter(SDL_EventFilter *filter, void **userdata)
{
    SDL_EventWatcher event_ok;

    SDL_LockMutex(SDL_event_lock);
    {
        SDL_RemoveOutdatedEventWatches();
        event_ok = SDL_event_watchers.filter;
    }
    SDL_UnlockMutex(SDL_event_lock);

    if (filter) {
        *filter = event_ok.callback;
    }
    if (userdata) {
        *userdata = event_ok.userdata;
    }
    return event_ok.callback ? true : false;
}

bool SDL_AddEventWatch(SDL_EventFilter filter, void *userdata)
{
    bool result;

    SDL_LockMutex(SDL_event_lock);
    {
        SDL_RemoveOutdatedEventWatches();
        result = SDL_AddEventWatchList(&SDL_event_watchers, filter, userdata);
        SDL_UpdateEventWatchersActive();
    }
    SDL_UnlockMutex(SDL_event_lock);

    return result;
}

void SDL_RemoveEventWatch(SDL_EventFilter filter, void *userdata)
{
    SDL_LockMutex(SDL_event_lock);
    {
        SDL_RemoveOutdatedEventWatches();
        SDL_RemoveEventWatchList(&SDL_event_watchers, filter, userdata);
        SDL_UpdateEventWatchersActive();
    }
    SDL_UnlockMutex(SDL_event_lock);
}

void SDL_FilterEvents(SDL_EventFilter filter, void *userdata)
{
    SDL_LockMutex(SDL_EventQ.lock);
    SDL_AddAtomicInt(&SDL_EventQ.app_calls, 1);
    {
        SDL_FilterQueuedEvents(filter, userdata);
    }
    SDL_AddAtomicInt(&SDL_EventQ.app_calls, -1);
    SDL_UnlockMutex(SDL_EventQ.lock);
}

// Returns true if this changed the state. Other threads may be changing the state of other events.
static bool SDL_ChangeEventEnabled(Uint32 type, bool enabled)
{
    Uint8 hi = ((type >> 8) & 0xff);
    Uint8 lo = (type & 0xff);
    const Uint32 mask = (1U << (lo & 31));
    Uint32 old_bits, new_bits;
    SDL_DisabledEventBlock *block = &SDL_disabled_events[hi];

    do {
        old_bits = SDL_GetAtomicU32(&block->bits[lo / 32]);
        new_bits = enabled ? (old_bits & ~mask) : (old_bits | mask);
        if (new_bits == old_bits) {
            return false;
        }
    } while (!SDL_CompareAndSwapAtomicU32(&block->bits[lo / 32], old_bits, new_bits));

    return true;
}

void SDL_SetEventEnabled(Uint32 type, bool enabled)
{
    if (SDL_ChangeEventEnabled(type, enabled)) {
        if (enabled) {
            // Gamepad events depend on joystick events
            switch (type) {
            case SDL_EVENT_GAMEPAD_ADDED:
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_ADDED, true);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_REMOVED, true);
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_AXIS_MOTION, true);
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_HAT_MOTION, true);
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_BUTTON_DOWN, true);
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_BUTTON_UP, true);
                break;
            case SDL_EVENT_GAMEPAD_UPDATE_COMPLETE:
                SDL_SetEventEnabled(SDL_EVENT_JOYSTICK_UPDATE_COMPLETE, true);
                break;
            default:
                break;
            }
        } else {
            // Discard pending events
            SDL_FlushEvent(type);
        }

        /* turn off drag'n'drop support if we've disabled the events.
           This might change some UI details at the OS level. */
        if (type == SDL_EVENT_DROP_FILE || type == SDL_EVENT_DROP_TEXT || type == SDL_EVENT_DROP_WINDOW) {
            SDL_ToggleDragAndDropSupport();
        }
    }
}

bool SDL_EventEnabled(Uint32 type)
{
    Uint8 hi = ((type >> 8) & 0xff);
    Uint8 lo = (type & 0xff);

    return (SDL_AtomicLoadU32Relaxed(&SDL_disabled_events[hi].bits[lo / 32]) & (1U << (lo & 31))) == 0;
}

Uint32 SDL_RegisterEvents(int numevents)
{
    Uint32 event_base = 0;

    if (numevents > 0) {
        const int max_userevents = SDL_EVENT_LAST - SDL_EVENT_USER + 1;
        int value;

        do {
            value = SDL_GetAtomicInt(&SDL_userevents);
            if (numevents > max_userevents - value) {
                return 0;
            }
        } while (!SDL_CompareAndSwapAtomicInt(&SDL_userevents, value, value + numevents));

        event_base = (Uint32)(SDL_EVENT_USER + value);
    }
    return event_base;
}

void SDL_SendAppEvent(SDL_EventType eventType)
{
    if (SDL_EventEnabled(eventType)) {
        SDL_Event event;
        event.type = eventType;
        event.common.timestamp = 0;

        switch (eventType) {
        case SDL_EVENT_TERMINATING:
        case SDL_EVENT_LOW_MEMORY:
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
        case SDL_EVENT_WILL_ENTER_FOREGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            // We won't actually queue this event, it needs to be handled in this call stack by an event watcher
            if (SDL_EventLoggingVerbosity > 0) {
                SDL_LogEvent(&event);
            }
            SDL_CallEventWatchers(&event);
            break;
        default:
            SDL_PushEvent(&event);
            break;
        }
    }
}

void SDL_SendKeymapChangedEvent(void)
{
    SDL_SendAppEvent(SDL_EVENT_KEYMAP_CHANGED);
}

void SDL_SendLocaleChangedEvent(void)
{
    SDL_SendAppEvent(SDL_EVENT_LOCALE_CHANGED);
}

void SDL_SendSystemThemeChangedEvent(void)
{
    SDL_SendAppEvent(SDL_EVENT_SYSTEM_THEME_CHANGED);
}

void SDL_SendSystemPreferenceChangedEvent(SDL_SystemPreference preference)
{
    if (SDL_EventEnabled(SDL_EVENT_SYSTEM_PREFERENCE_CHANGED)) {
        SDL_Event event;
        SDL_zero(event);
        event.type = SDL_EVENT_SYSTEM_PREFERENCE_CHANGED;
        event.common.timestamp = 0;
        event.pref.pref = preference;
        SDL_PushEvent(&event);
    }
}

bool SDL_InitEvents(void)
{
#ifdef SDL_PLATFORM_ANDROID
    Android_InitEvents();
#endif
#ifndef SDL_JOYSTICK_DISABLED
    SDL_AddHintCallback(SDL_HINT_AUTO_UPDATE_JOYSTICKS, SDL_AutoUpdateJoysticksChanged, NULL);
#endif
#ifndef SDL_SENSOR_DISABLED
    SDL_AddHintCallback(SDL_HINT_AUTO_UPDATE_SENSORS, SDL_AutoUpdateSensorsChanged, NULL);
#endif
    SDL_AddHintCallback(SDL_HINT_EVENT_LOGGING, SDL_EventLoggingChanged, NULL);
    SDL_AddHintCallback(SDL_HINT_POLL_SENTINEL, SDL_PollSentinelChanged, NULL);
    if (!SDL_StartEventLoop()) {
        SDL_RemoveHintCallback(SDL_HINT_EVENT_LOGGING, SDL_EventLoggingChanged, NULL);
        return false;
    }

    SDL_InitQuit();

    return true;
}

void SDL_QuitEvents(void)
{
    SDL_QuitQuit();
    SDL_QuitMainThreadCallbacks(); // Before anything that waits for event filters and watches in other threads, because they may wait for a callback
    SDL_StopEventLoop();
    SDL_QuitEventWatches();
    SDL_RemoveHintCallback(SDL_HINT_POLL_SENTINEL, SDL_PollSentinelChanged, NULL);
    SDL_RemoveHintCallback(SDL_HINT_EVENT_LOGGING, SDL_EventLoggingChanged, NULL);
#ifndef SDL_JOYSTICK_DISABLED
    SDL_RemoveHintCallback(SDL_HINT_AUTO_UPDATE_JOYSTICKS, SDL_AutoUpdateJoysticksChanged, NULL);
#endif
#ifndef SDL_SENSOR_DISABLED
    SDL_RemoveHintCallback(SDL_HINT_AUTO_UPDATE_SENSORS, SDL_AutoUpdateSensorsChanged, NULL);
#endif
#ifdef SDL_PLATFORM_ANDROID
    Android_QuitEvents();
#endif
}
