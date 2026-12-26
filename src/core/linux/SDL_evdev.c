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

#ifdef SDL_INPUT_LINUXEV

// This is based on the linux joystick driver
/* References: https://www.kernel.org/doc/Documentation/input/input.txt
 *             https://www.kernel.org/doc/Documentation/input/event-codes.txt
 *             /usr/include/linux/input.h
 *             The evtest application is also useful to debug the protocol
 */

#include "SDL_evdev.h"
#include "SDL_evdev_kbd.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h> // For the definition of PATH_MAX
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <linux/input.h>

#include "../../events/SDL_events_c.h"
#include "../../events/SDL_latency_c.h"
#include "../../events/SDL_scancode_tables_c.h"
#include "../../core/linux/SDL_evdev_capabilities.h"
#include "../../core/linux/SDL_udev.h"

// These are not defined in older Linux kernel headers
#ifndef SYN_DROPPED
#define SYN_DROPPED 3
#endif
#ifndef ABS_MT_SLOT
#define ABS_MT_SLOT        0x2f
#define ABS_MT_POSITION_X  0x35
#define ABS_MT_POSITION_Y  0x36
#define ABS_MT_TRACKING_ID 0x39
#define ABS_MT_PRESSURE    0x3a
#endif
#ifndef REL_WHEEL_HI_RES
#define REL_WHEEL_HI_RES  0x0b
#define REL_HWHEEL_HI_RES 0x0c
#endif
#ifndef EVIOCSCLOCKID
#define EVIOCSCLOCKID _IOW('E', 0xa0, int)
#endif

// The field to look up in struct input_event for integer seconds
#ifndef input_event_sec
#define input_event_sec time.tv_sec
#endif

// The field to look up in struct input_event for fractional seconds
#ifndef input_event_usec
#define input_event_usec time.tv_usec
#endif

typedef struct SDL_evdevlist_item
{
    char *path;
    int fd;
    int udev_class;

    // TODO: use this for every device, not just touchscreen
    bool out_of_sync;

    /* TODO: expand on this to have data for every possible class (mouse,
       keyboard, touchpad, etc.). Also there's probably some things in here we
       can pull out to the SDL_evdevlist_item i.e. name */
    bool is_touchscreen;
    bool is_touchpad;
    bool touchpad_mouse_registered;
    struct
    {
        char *name;

        int min_x, max_x, range_x;
        int min_y, max_y, range_y;
        int min_pressure, max_pressure, range_pressure;

        int max_slots;
        int current_slot;
        int prev_active_fingers;
        struct
        {
            int tracking_id; // the contact in this slot, 0 if there is none
            int finger_id;   // the contact that was sent as a finger, 0 if there is none
            bool moved;
            bool has_prev;
            int x, y, pressure;
            int prev_x, prev_y;
        } *slots;

    } *touchscreen_data;

    // Mouse state
    bool high_res_wheel;
    bool high_res_hwheel;
    bool relative_mouse;
    int mouse_x, mouse_y;
    int mouse_wheel, mouse_hwheel;
    int min_x, max_x, range_x;
    int min_y, max_y, range_y;

    struct SDL_evdevlist_item *next;
} SDL_evdevlist_item;

typedef struct SDL_EVDEV_PrivateData
{
    int ref_count;
    int num_devices;
    int permission_denied;
    SDL_evdevlist_item *first;
    SDL_evdevlist_item *last;
    SDL_EVDEV_keyboard_state *kbd;
    bool using_udev;
} SDL_EVDEV_PrivateData;

static SDL_EVDEV_PrivateData *_this = NULL;

static SDL_Scancode SDL_EVDEV_translate_keycode(int keycode);
static void SDL_EVDEV_sync_device(SDL_evdevlist_item *item);
static bool SDL_EVDEV_device_removed(const char *dev_path);
static bool SDL_EVDEV_device_added(const char *dev_path, int udev_class);
#ifdef SDL_USE_LIBUDEV
static void SDL_EVDEV_udev_callback(SDL_UDEV_deviceevent udev_event, int udev_class, const char *dev_path);
#endif // SDL_USE_LIBUDEV

static Uint8 EVDEV_MouseButtons[] = {
    SDL_BUTTON_LEFT,   // BTN_LEFT        0x110
    SDL_BUTTON_RIGHT,  // BTN_RIGHT       0x111
    SDL_BUTTON_MIDDLE, // BTN_MIDDLE      0x112
    SDL_BUTTON_X1,     // BTN_SIDE        0x113
    SDL_BUTTON_X2,     // BTN_EXTRA       0x114
    SDL_BUTTON_X2 + 1, // BTN_FORWARD     0x115
    SDL_BUTTON_X2 + 2, // BTN_BACK        0x116
    SDL_BUTTON_X2 + 3  // BTN_TASK        0x117
};

static bool SDL_EVDEV_SetRelativeMouseMode(bool enabled)
{
    // Mice already send relative events through this interface
    return true;
}

static void SDL_EVDEV_UpdateKeyboardMute(void)
{
    if (SDL_EVDEV_GetDeviceCount(SDL_UDEV_DEVICE_KEYBOARD) > 0) {
        SDL_EVDEV_kbd_set_muted(_this->kbd, true);
    } else {
        SDL_EVDEV_kbd_set_muted(_this->kbd, false);
    }
}

static bool SDL_EVDEV_IsInputDeviceClass(int udev_class)
{
    if (!(udev_class & (SDL_UDEV_DEVICE_MOUSE | SDL_UDEV_DEVICE_HAS_KEYS | SDL_UDEV_DEVICE_TOUCHSCREEN | SDL_UDEV_DEVICE_TOUCHPAD))) {
        return false;
    }

    if (udev_class & SDL_UDEV_DEVICE_JOYSTICK) {
        return false;
    }

    return true;
}

static int SDL_EVDEV_FilterEventNodes(const struct dirent *entry)
{
    if (!SDL_startswith(entry->d_name, "event")) {
        return 0;
    }

    for (const char *p = entry->d_name + 5; *p; ++p) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
    }
    return 1;
}

static int SDLCALL SDL_EVDEV_SortEventNodes(const void *_a, const void *_b)
{
    const struct dirent **a = (const struct dirent **)_a;
    const struct dirent **b = (const struct dirent **)_b;
    return SDL_atoi((*a)->d_name + 5) - SDL_atoi((*b)->d_name + 5);
}

static void SDL_EVDEV_ScanDevices(void)
{
    // Allow the user to specify a list of devices explicitly of the form:
    //    deviceclass:path[,deviceclass:path[,...]]
    // where device class is an integer representing the SDL_UDEV_deviceclass
    // and path is the full path to the event device.
    const char *hint = SDL_GetHint(SDL_HINT_EVDEV_DEVICES);
    if (hint) {
        char *devices = SDL_strdup(hint);
        if (devices) {
            char *rest = devices;
            char *spec;
            while ((spec = SDL_strtok_r(rest, ",", &rest))) {
                char *endofcls = NULL;
                long cls = SDL_strtol(spec, &endofcls, 0);
                if (endofcls && *endofcls == ':') {
                    SDL_EVDEV_device_added(endofcls + 1, (int)cls);
                }
            }
            SDL_free(devices);
        }
    } else {
        char path[PATH_MAX];
        struct dirent **entries = NULL;

        int count = scandir("/dev/input", &entries, SDL_EVDEV_FilterEventNodes, NULL);
        if (count > 1) {
            SDL_qsort(entries, count, sizeof(*entries), SDL_EVDEV_SortEventNodes);
        }
        for (int i = 0; i < count; ++i) {
            int udev_class;

            (void)SDL_snprintf(path, sizeof(path), "/dev/input/%s", entries[i]->d_name);
            errno = 0;
            udev_class = SDL_EVDEV_GuessDeviceClassFromPath(path);
            if (SDL_EVDEV_IsInputDeviceClass(udev_class)) {
                SDL_EVDEV_device_added(path, udev_class);
            } else if (errno == EACCES || errno == EPERM) {
                ++_this->permission_denied;
                SDL_LogDebug(SDL_LOG_CATEGORY_INPUT, "Couldn't open %s: %s", path, strerror(errno));
            }
            free(entries[i]); // This should NOT be SDL_free()
        }
        free(entries); // This should NOT be SDL_free()
    }
}

bool SDL_EVDEV_Init(void)
{
    if (!_this) {
        _this = (SDL_EVDEV_PrivateData *)SDL_calloc(1, sizeof(*_this));
        if (!_this) {
            return false;
        }

#ifdef SDL_USE_LIBUDEV
        if (SDL_UDEV_Init()) {
            if (SDL_UDEV_AddCallback(SDL_EVDEV_udev_callback)) {
                _this->using_udev = true;
            } else {
                SDL_UDEV_Quit();
            }
        }

        if (_this->using_udev) {
            // Force a scan to build the initial device list
            SDL_UDEV_Scan();
        } else {
            SDL_EVDEV_ScanDevices();
        }
#else
        SDL_EVDEV_ScanDevices();
#endif // SDL_USE_LIBUDEV

        if (_this->num_devices == 0 && _this->permission_denied > 0) {
            SDL_LogWarn(SDL_LOG_CATEGORY_INPUT,
                        "Failed to open %d /dev/input/event* device(s) due to permission errors; check 'input' group membership, logind permissions, or sandbox/Landlock rules",
                        _this->permission_denied);
        }

        _this->kbd = SDL_EVDEV_kbd_init();

        SDL_EVDEV_UpdateKeyboardMute();
    }

    SDL_GetMouse()->SetRelativeMouseMode = SDL_EVDEV_SetRelativeMouseMode;

    _this->ref_count += 1;

    return true;
}

void SDL_EVDEV_Quit(void)
{
    if (!_this) {
        return;
    }

    _this->ref_count -= 1;

    if (_this->ref_count < 1) {
#ifdef SDL_USE_LIBUDEV
        if (_this->using_udev) {
            SDL_UDEV_DelCallback(SDL_EVDEV_udev_callback);
            SDL_UDEV_Quit();
        }
#endif // SDL_USE_LIBUDEV

        // Remove existing devices
        while (_this->first) {
            SDL_EVDEV_device_removed(_this->first->path);
        }

        SDL_EVDEV_kbd_quit(_this->kbd);

        SDL_assert(_this->first == NULL);
        SDL_assert(_this->last == NULL);
        SDL_assert(_this->num_devices == 0);

        SDL_free(_this);
        _this = NULL;
    }
}

#ifdef SDL_USE_LIBUDEV
static void SDL_EVDEV_udev_callback(SDL_UDEV_deviceevent udev_event, int udev_class,
                                    const char *dev_path)
{
    if (!dev_path) {
        return;
    }

    switch (udev_event) {
    case SDL_UDEV_DEVICEADDED:
        if (!SDL_EVDEV_IsInputDeviceClass(udev_class)) {
            return;
        }

        SDL_EVDEV_device_added(dev_path, udev_class);
        break;
    case SDL_UDEV_DEVICEREMOVED:
        SDL_EVDEV_device_removed(dev_path);
        break;
    default:
        break;
    }
}
#endif // SDL_USE_LIBUDEV

void SDL_EVDEV_SetVTSwitchCallbacks(void (*release_callback)(void *), void *release_callback_data,
                                    void (*acquire_callback)(void *), void *acquire_callback_data)
{
    SDL_EVDEV_kbd_set_vt_switch_callbacks(_this->kbd,
                                          release_callback, release_callback_data,
                                          acquire_callback, acquire_callback_data);
}

int SDL_EVDEV_GetDeviceCount(int device_class)
{
    SDL_evdevlist_item *item;
    int count = 0;

    for (item = _this->first; item; item = item->next) {
        if ((item->udev_class & device_class) == device_class) {
            ++count;
        }
    }
    return count;
}

static void SDL_EVDEV_send_touchpad(SDL_evdevlist_item *item, Uint64 timestamp)
{
    SDL_Mouse *mouse = SDL_GetMouse();
    SDL_Window *window = mouse->focus;
    int active_fingers = 0;

    for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
        if (item->touchscreen_data->slots[j].tracking_id == 0) {
            item->touchscreen_data->slots[j].finger_id = 0;
            item->touchscreen_data->slots[j].has_prev = false;
            item->touchscreen_data->slots[j].moved = false;
        } else {
            ++active_fingers;
            if (item->touchscreen_data->slots[j].finger_id != item->touchscreen_data->slots[j].tracking_id) {
                item->touchscreen_data->slots[j].finger_id = item->touchscreen_data->slots[j].tracking_id;
                item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                item->touchscreen_data->slots[j].has_prev = true;
                item->touchscreen_data->slots[j].moved = false;
            }
        }
    }

    if (active_fingers != item->touchscreen_data->prev_active_fingers) {
        // Avoid pointer jumps when transitioning between 1, 2, or more fingers.
        for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
            if (item->touchscreen_data->slots[j].tracking_id != 0) {
                item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                item->touchscreen_data->slots[j].has_prev = true;
            }
            item->touchscreen_data->slots[j].moved = false;
        }
        item->touchscreen_data->prev_active_fingers = active_fingers;
        return;
    }

    if (active_fingers == 0 ||
        item->touchscreen_data->range_x <= 0 ||
        item->touchscreen_data->range_y <= 0) {
        return;
    }

    int screen_w = 1280;
    int screen_h = 720;
    const SDL_DisplayMode *mode = NULL;
    if (window) {
        mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    }
    if (!mode) {
        mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    }
    if (mode && mode->w > 0 && mode->h > 0) {
        screen_w = mode->w;
        screen_h = mode->h;
    }

    if (active_fingers == 1) {
        for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
            if (item->touchscreen_data->slots[j].tracking_id != 0) {
                if (item->touchscreen_data->slots[j].moved && item->touchscreen_data->slots[j].has_prev) {
                    const float dx = (float)(item->touchscreen_data->slots[j].x - item->touchscreen_data->slots[j].prev_x) *
                                     (float)screen_w / (float)item->touchscreen_data->range_x;
                    const float dy = (float)(item->touchscreen_data->slots[j].y - item->touchscreen_data->slots[j].prev_y) *
                                     (float)screen_h / (float)item->touchscreen_data->range_y;
                    item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                    item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                    item->touchscreen_data->slots[j].moved = false;
                    if (dx != 0.0f || dy != 0.0f) {
                        SDL_LatencyPushRawMouseMotion(timestamp, (Uint32)item->fd, true, dx, dy, (int)dx, (int)dy);
                        SDL_SendMouseMotion(timestamp, window, (SDL_MouseID)item->fd, true, dx, dy);
                    }
                } else {
                    item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                    item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                    item->touchscreen_data->slots[j].has_prev = true;
                    item->touchscreen_data->slots[j].moved = false;
                }
                break;
            }
        }
    } else if (active_fingers == 2) {
        float sum_dx = 0.0f;
        float sum_dy = 0.0f;
        int moved_count = 0;

        for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
            if (item->touchscreen_data->slots[j].tracking_id != 0) {
                if (item->touchscreen_data->slots[j].moved && item->touchscreen_data->slots[j].has_prev) {
                    sum_dx += (float)(item->touchscreen_data->slots[j].x - item->touchscreen_data->slots[j].prev_x);
                    sum_dy += (float)(item->touchscreen_data->slots[j].y - item->touchscreen_data->slots[j].prev_y);
                    ++moved_count;
                }
                item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                item->touchscreen_data->slots[j].has_prev = true;
                item->touchscreen_data->slots[j].moved = false;
            }
        }

        if (moved_count > 0) {
            const float avg_dx = sum_dx / (float)moved_count;
            const float avg_dy = sum_dy / (float)moved_count;
            // Scale full touchpad travel to ~12 wheel notches; upward swipe scrolls up (positive Y).
            const float scroll_x = (avg_dx / (float)item->touchscreen_data->range_x) * 12.0f;
            const float scroll_y = -(avg_dy / (float)item->touchscreen_data->range_y) * 12.0f;
            if (scroll_x != 0.0f || scroll_y != 0.0f) {
                SDL_SendMouseWheel(timestamp, window, (SDL_MouseID)item->fd, scroll_x, scroll_y, SDL_MOUSEWHEEL_NORMAL);
            }
        }
    } else {
        for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
            if (item->touchscreen_data->slots[j].tracking_id != 0) {
                item->touchscreen_data->slots[j].prev_x = item->touchscreen_data->slots[j].x;
                item->touchscreen_data->slots[j].prev_y = item->touchscreen_data->slots[j].y;
                item->touchscreen_data->slots[j].has_prev = true;
            }
            item->touchscreen_data->slots[j].moved = false;
        }
    }
}

static void SDL_EVDEV_send_touches(SDL_evdevlist_item *item, Uint64 timestamp)
{
    if (item->is_touchpad) {
        SDL_EVDEV_send_touchpad(item, timestamp);
        return;
    }

    if (item->touchscreen_data->range_x <= 0 || item->touchscreen_data->range_y <= 0) {
        return;
    }

    SDL_Window *window = SDL_GetMouse()->focus;

    for (int j = 0; j < item->touchscreen_data->max_slots; j++) {
        const float norm_x = (float)(item->touchscreen_data->slots[j].x - item->touchscreen_data->min_x) /
                             (float)item->touchscreen_data->range_x;
        const float norm_y = (float)(item->touchscreen_data->slots[j].y - item->touchscreen_data->min_y) /
                             (float)item->touchscreen_data->range_y;
        float norm_pressure;

        if (item->touchscreen_data->range_pressure > 0) {
            norm_pressure = (float)(item->touchscreen_data->slots[j].pressure - item->touchscreen_data->min_pressure) /
                            (float)item->touchscreen_data->range_pressure;
        } else {
            // This touchscreen does not support pressure
            norm_pressure = 1.0f;
        }

        /* FIXME: the touch's window shouldn't be null, but
         * the coordinate space of touch positions needs to
         * be window-relative in that case. */
        if (item->touchscreen_data->slots[j].finger_id != 0 &&
            item->touchscreen_data->slots[j].finger_id != item->touchscreen_data->slots[j].tracking_id) {
            SDL_SendTouch(timestamp, item->fd, item->touchscreen_data->slots[j].finger_id, window, SDL_EVENT_FINGER_UP, norm_x, norm_y, norm_pressure);
            item->touchscreen_data->slots[j].finger_id = 0;
        }
        if (item->touchscreen_data->slots[j].finger_id != item->touchscreen_data->slots[j].tracking_id) {
            SDL_SendTouch(timestamp, item->fd, item->touchscreen_data->slots[j].tracking_id, window, SDL_EVENT_FINGER_DOWN, norm_x, norm_y, norm_pressure);
            item->touchscreen_data->slots[j].finger_id = item->touchscreen_data->slots[j].tracking_id;
        } else if (item->touchscreen_data->slots[j].finger_id != 0 && item->touchscreen_data->slots[j].moved) {
            SDL_SendTouchMotion(timestamp, item->fd, item->touchscreen_data->slots[j].finger_id, window, norm_x, norm_y, norm_pressure);
        }
        item->touchscreen_data->slots[j].moved = false;
    }
}

void SDL_EVDEV_Poll(void)
{
    struct input_event events[32];
    int i, len;
    SDL_evdevlist_item *item;
    SDL_Scancode scancode;
    int mouse_button;
    SDL_Mouse *mouse;

    if (!_this) {
        return;
    }

    SDL_EVDEV_kbd_update(_this->kbd);

    mouse = SDL_GetMouse();

    for (item = _this->first; item; item = item->next) {
        while ((len = read(item->fd, events, sizeof(events))) > 0) {
#ifdef SDL_INPUT_FBSDKBIO
            if (SDL_GetAtomicInt(&vt_current) == VT_THEIRS) {
                continue;
            }
#endif
            len /= sizeof(events[0]);
            for (i = 0; i < len; ++i) {
                struct input_event *event = &events[i];

                /* These events are older than the state that we'll get from the
                   device, and they may not be for the slot that is current then.
                   This is only done for touches, but it should eventually be used
                   for all devices */
                if (item->out_of_sync &&
                    (event->type == EV_ABS || (event->type == EV_KEY && event->code == BTN_TOUCH))) {
                    continue;
                }

                switch (event->type) {
                case EV_KEY:
                    if (event->code >= BTN_MOUSE && event->code < BTN_MOUSE + SDL_arraysize(EVDEV_MouseButtons)) {
                        Uint64 timestamp = SDL_EVDEV_GetEventTimestamp(event);
                        mouse_button = event->code - BTN_MOUSE;
                        SDL_LatencyPushRawMouseButton(timestamp, (Uint32)item->fd, EVDEV_MouseButtons[mouse_button], (event->value != 0));
                        SDL_SendMouseButton(timestamp, mouse->focus, (SDL_MouseID)item->fd, EVDEV_MouseButtons[mouse_button], (event->value != 0));
                        break;
                    }

                    /* BTN_TOUCH event value 1 indicates there is contact with
                       a touchscreen or trackpad (earliest finger's current
                       position is sent in EV_ABS ABS_X/ABS_Y, switching to
                       next finger after earliest is released) */
                    if (item->is_touchscreen && event->code == BTN_TOUCH) {
                        if (item->touchscreen_data->max_slots == 1) {
                            if (!event->value) {
                                item->touchscreen_data->slots[0].tracking_id = 0;
                            } else if (item->touchscreen_data->slots[0].tracking_id == 0) {
                                // This device has no tracking IDs
                                item->touchscreen_data->slots[0].tracking_id = 1;
                            }
                        }
                        break;
                    }

                    // Probably keyboard
                    {
                        Uint64 timestamp = SDL_EVDEV_GetEventTimestamp(event);
                        scancode = SDL_EVDEV_translate_keycode(event->code);
                        if (event->value == 0) {
                            SDL_LatencyPushRawKey(timestamp, (Uint32)item->fd, (Uint32)scancode, false);
                            SDL_SendKeyboardKey(timestamp, (SDL_KeyboardID)item->fd, event->code, scancode, false);
                        } else if (event->value == 1 || event->value == 2 /* key repeated */) {
                            SDL_LatencyPushRawKey(timestamp, (Uint32)item->fd, (Uint32)scancode, true);
                            SDL_SendKeyboardKey(timestamp, (SDL_KeyboardID)item->fd, event->code, scancode, true);
                        }
                        SDL_EVDEV_kbd_keycode(_this->kbd, event->code, event->value);
                    }
                    break;
                case EV_ABS:
                    switch (event->code) {
                    case ABS_MT_SLOT:
                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }
                        if (event->value >= 0 && event->value < item->touchscreen_data->max_slots) {
                            item->touchscreen_data->current_slot = event->value;
                        }
                        break;
                    case ABS_MT_TRACKING_ID:
                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].tracking_id = (event->value >= 0) ? (event->value + 1) : 0;
                        break;
                    case ABS_MT_POSITION_X:
                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].x = event->value;
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].moved = true;
                        break;
                    case ABS_MT_POSITION_Y:
                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].y = event->value;
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].moved = true;
                        break;
                    case ABS_MT_PRESSURE:
                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].pressure = event->value;
                        item->touchscreen_data->slots[item->touchscreen_data->current_slot].moved = true;
                        break;
                    case ABS_X:
                        if (item->is_touchscreen) {
                            if (item->touchscreen_data->max_slots != 1) {
                                break;
                            }
                            item->touchscreen_data->slots[0].x = event->value;
                            item->touchscreen_data->slots[0].moved = true;
                        } else if (!item->relative_mouse) {
                            item->mouse_x = event->value;
                        }
                        break;
                    case ABS_Y:
                        if (item->is_touchscreen) {
                            if (item->touchscreen_data->max_slots != 1) {
                                break;
                            }
                            item->touchscreen_data->slots[0].y = event->value;
                            item->touchscreen_data->slots[0].moved = true;
                        } else if (!item->relative_mouse) {
                            item->mouse_y = event->value;
                        }
                        break;
                    default:
                        break;
                    }
                    break;
                case EV_REL:
                    switch (event->code) {
                    case REL_X:
                        if (item->relative_mouse) {
                            item->mouse_x += event->value;
                        }
                        break;
                    case REL_Y:
                        if (item->relative_mouse) {
                            item->mouse_y += event->value;
                        }
                        break;
                    case REL_WHEEL:
                        if (!item->high_res_wheel) {
                            item->mouse_wheel += event->value;
                        }
                        break;
                    case REL_WHEEL_HI_RES:
                        SDL_assert(item->high_res_wheel);
                        item->mouse_wheel += event->value;
                        break;
                    case REL_HWHEEL:
                        if (!item->high_res_hwheel) {
                            item->mouse_hwheel += event->value;
                        }
                        break;
                    case REL_HWHEEL_HI_RES:
                        SDL_assert(item->high_res_hwheel);
                        item->mouse_hwheel += event->value;
                        break;
                    default:
                        break;
                    }
                    break;
                case EV_SYN:
                    switch (event->code) {
                    case SYN_REPORT:
                        // Send mouse axis changes together to ensure consistency and reduce event processing overhead
                        if (item->relative_mouse) {
                            if (item->mouse_x != 0 || item->mouse_y != 0) {
                                Uint64 timestamp = SDL_EVDEV_GetEventTimestamp(event);
                                SDL_LatencyPushRawMouseMotion(timestamp, (Uint32)item->fd, true, (float)item->mouse_x, (float)item->mouse_y, item->mouse_x, item->mouse_y);
                                SDL_SendMouseMotion(timestamp, mouse->focus, (SDL_MouseID)item->fd, item->relative_mouse, (float)item->mouse_x, (float)item->mouse_y);
                                item->mouse_x = item->mouse_y = 0;
                            }
                        } else if (item->range_x > 0 && item->range_y > 0) {
                            int screen_w = 0, screen_h = 0;
                            const SDL_DisplayMode *mode = NULL;

                            if (mouse->focus) {
                                mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(mouse->focus));
                            }
                            if (!mode) {
                                mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
                            }
                            if (mode) {
                                screen_w = mode->w;
                                screen_h = mode->h;
                            }
                            SDL_SendMouseMotion(SDL_EVDEV_GetEventTimestamp(event), mouse->focus, (SDL_MouseID)item->fd, item->relative_mouse,
                                (float)(item->mouse_x - item->min_x) * screen_w / item->range_x,
                                (float)(item->mouse_y - item->min_y) * screen_h / item->range_y);
                        }

                        if (item->mouse_wheel != 0 || item->mouse_hwheel != 0) {
                            Uint64 timestamp = SDL_EVDEV_GetEventTimestamp(event);
                            SDL_SendMouseWheel(timestamp,
                                               mouse->focus, (SDL_MouseID)item->fd,
                                               item->mouse_hwheel / (item->high_res_hwheel ? 120.0f : 1.0f),
                                               item->mouse_wheel / (item->high_res_wheel ? 120.0f : 1.0f),
                                               SDL_MOUSEWHEEL_NORMAL);
                            item->mouse_wheel = item->mouse_hwheel = 0;
                        }

                        if (!item->is_touchscreen) { // FIXME: temp hack
                            break;
                        }

                        if (!item->out_of_sync) {
                            SDL_EVDEV_send_touches(item, SDL_EVDEV_GetEventTimestamp(event));
                        }
                        break;
                    case SYN_DROPPED:
#ifdef EVIOCGMTSLOTS
                        if (item->is_touchscreen) {
                            item->out_of_sync = true;
                        }
#endif
                        break;
                    default:
                        break;
                    }
                    break;
                }
            }
        }

        if (item->out_of_sync) {
            // All queued events have been read
            SDL_EVDEV_sync_device(item);
            SDL_EVDEV_send_touches(item, SDL_GetTicksNS());
            item->out_of_sync = false;
        }
    }
}

static SDL_Scancode SDL_EVDEV_translate_keycode(int keycode)
{
    SDL_Scancode scancode = SDL_GetScancodeFromTable(SDL_SCANCODE_TABLE_LINUX, keycode);

#ifdef DEBUG_SCANCODES
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        /* BTN_TOUCH is handled elsewhere, but we might still end up here if
           you get an unexpected BTN_TOUCH from something SDL believes is not
           a touch device. In this case, we'd rather not get a misleading
           SDL_Log message about an unknown key. */
        if (keycode != BTN_TOUCH) {
            SDL_Log("The key you just pressed is not recognized by SDL. To help "
                    "get this fixed, please report this to the SDL forums/mailing list "
                    "<https://discourse.libsdl.org/> EVDEV KeyCode %d",
                    keycode);
        }
    }
#endif // DEBUG_SCANCODES

    return scancode;
}

static bool SDL_EVDEV_init_keyboard(SDL_evdevlist_item *item, int udev_class)
{
    char name[128];

    // The kernel doesn't terminate a name that is too long
    SDL_zeroa(name);
    ioctl(item->fd, EVIOCGNAME(sizeof(name) - 1), name);

    SDL_AddKeyboard((SDL_KeyboardID)item->fd, name);

    return true;
}

static void SDL_EVDEV_destroy_keyboard(SDL_evdevlist_item *item)
{
    SDL_RemoveKeyboard((SDL_KeyboardID)item->fd);
}

static bool SDL_EVDEV_init_mouse(SDL_evdevlist_item *item, int udev_class)
{
    char name[128];
    int ret;
    struct input_absinfo abs_info;

    // The kernel doesn't terminate a name that is too long
    SDL_zeroa(name);
    ioctl(item->fd, EVIOCGNAME(sizeof(name) - 1), name);

    SDL_AddMouse((SDL_MouseID)item->fd, name);

    ret = ioctl(item->fd, EVIOCGABS(ABS_X), &abs_info);
    if (ret < 0) {
        // no absolute mode info, continue
        return true;
    }
    item->min_x = abs_info.minimum;
    item->max_x = abs_info.maximum;
    item->range_x = abs_info.maximum - abs_info.minimum;

    ret = ioctl(item->fd, EVIOCGABS(ABS_Y), &abs_info);
    if (ret < 0) {
        // no absolute mode info, continue
        return true;
    }
    item->min_y = abs_info.minimum;
    item->max_y = abs_info.maximum;
    item->range_y = abs_info.maximum - abs_info.minimum;

    return true;
}

static void SDL_EVDEV_destroy_mouse(SDL_evdevlist_item *item)
{
    SDL_RemoveMouse((SDL_MouseID)item->fd);
}

static bool SDL_EVDEV_init_touchscreen(SDL_evdevlist_item *item, int udev_class)
{
    int i, ret;
    unsigned long xreq, yreq;
    int initial_x, initial_y, initial_pressure;
    char name[64];
    struct input_absinfo abs_info;

    if (!item->is_touchscreen) {
        return true;
    }

    item->touchscreen_data = SDL_calloc(1, sizeof(*item->touchscreen_data));
    if (!item->touchscreen_data) {
        return false;
    }

    // The kernel doesn't terminate a name that is too long
    SDL_zeroa(name);
    ioctl(item->fd, EVIOCGNAME(sizeof(name) - 1), name);

    item->touchscreen_data->name = SDL_strdup(name);
    if (!item->touchscreen_data->name) {
        SDL_free(item->touchscreen_data);
        return false;
    }

    ret = ioctl(item->fd, EVIOCGABS(ABS_MT_SLOT), &abs_info);
    if (ret < 0) {
        if (item->is_touchpad) {
            item->touchscreen_data->max_slots = 1;
            xreq = EVIOCGABS(ABS_X);
            yreq = EVIOCGABS(ABS_Y);
        } else {
            SDL_free(item->touchscreen_data->name);
            SDL_free(item->touchscreen_data);
            item->touchscreen_data = NULL;
            SDL_LogError(SDL_LOG_CATEGORY_INPUT, "Failed to get evdev touchscreen limits");
            return false;
        }
    } else if (abs_info.maximum == 0) {
        item->touchscreen_data->max_slots = 1;
        xreq = EVIOCGABS(ABS_X);
        yreq = EVIOCGABS(ABS_Y);
    } else {
        item->touchscreen_data->max_slots = abs_info.maximum + 1;
        xreq = EVIOCGABS(ABS_MT_POSITION_X);
        yreq = EVIOCGABS(ABS_MT_POSITION_Y);
    }

    ret = ioctl(item->fd, xreq, &abs_info);
    if (ret < 0) {
        SDL_free(item->touchscreen_data->name);
        SDL_free(item->touchscreen_data);
        item->touchscreen_data = NULL;
        SDL_LogError(SDL_LOG_CATEGORY_INPUT, "Failed to get evdev touchscreen limits");
        return false;
    }
    initial_x = abs_info.value;
    item->touchscreen_data->min_x = abs_info.minimum;
    item->touchscreen_data->max_x = abs_info.maximum;
    item->touchscreen_data->range_x = abs_info.maximum - abs_info.minimum;

    ret = ioctl(item->fd, yreq, &abs_info);
    if (ret < 0) {
        SDL_free(item->touchscreen_data->name);
        SDL_free(item->touchscreen_data);
        item->touchscreen_data = NULL;
        SDL_LogError(SDL_LOG_CATEGORY_INPUT, "Failed to get evdev touchscreen limits");
        return false;
    }
    initial_y = abs_info.value;
    item->touchscreen_data->min_y = abs_info.minimum;
    item->touchscreen_data->max_y = abs_info.maximum;
    item->touchscreen_data->range_y = abs_info.maximum - abs_info.minimum;

    ret = ioctl(item->fd, EVIOCGABS(ABS_MT_PRESSURE), &abs_info);
    if (ret < 0) {
        if (item->is_touchpad) {
            initial_pressure = 0;
            item->touchscreen_data->min_pressure = 0;
            item->touchscreen_data->max_pressure = 0;
            item->touchscreen_data->range_pressure = 0;
        } else {
            SDL_free(item->touchscreen_data->name);
            SDL_free(item->touchscreen_data);
            item->touchscreen_data = NULL;
            SDL_LogError(SDL_LOG_CATEGORY_INPUT, "Failed to get evdev touchscreen limits");
            return false;
        }
    } else {
        initial_pressure = abs_info.value;
        item->touchscreen_data->min_pressure = abs_info.minimum;
        item->touchscreen_data->max_pressure = abs_info.maximum;
        item->touchscreen_data->range_pressure = abs_info.maximum - abs_info.minimum;
    }

    item->touchscreen_data->slots = SDL_calloc(
        item->touchscreen_data->max_slots,
        sizeof(*item->touchscreen_data->slots));
    if (!item->touchscreen_data->slots) {
        SDL_free(item->touchscreen_data->name);
        SDL_free(item->touchscreen_data);
        item->touchscreen_data = NULL;
        return false;
    }

    for (i = 0; i < item->touchscreen_data->max_slots; i++) {
        item->touchscreen_data->slots[i].x = initial_x;
        item->touchscreen_data->slots[i].y = initial_y;
        item->touchscreen_data->slots[i].prev_x = initial_x;
        item->touchscreen_data->slots[i].prev_y = initial_y;
        item->touchscreen_data->slots[i].pressure = initial_pressure;
    }

    if (item->is_touchpad) {
        if (!(udev_class & SDL_UDEV_DEVICE_MOUSE)) {
            SDL_AddMouse((SDL_MouseID)item->fd, item->touchscreen_data->name);
            item->touchpad_mouse_registered = true;
        }
    } else {
        ret = SDL_AddTouch(item->fd, // I guess our fd is unique enough
                           SDL_TOUCH_DEVICE_DIRECT,
                           item->touchscreen_data->name);
        if (ret < 0) {
            SDL_free(item->touchscreen_data->slots);
            SDL_free(item->touchscreen_data->name);
            SDL_free(item->touchscreen_data);
            item->touchscreen_data = NULL;
            return false;
        }
    }

    return true;
}

static void SDL_EVDEV_destroy_touchscreen(SDL_evdevlist_item *item)
{
    if (!item->is_touchscreen) {
        return;
    }

    if (item->is_touchpad) {
        if (item->touchpad_mouse_registered) {
            SDL_RemoveMouse((SDL_MouseID)item->fd);
            item->touchpad_mouse_registered = false;
        }
    } else {
        SDL_DelTouch(item->fd);
    }
    SDL_free(item->touchscreen_data->slots);
    SDL_free(item->touchscreen_data->name);
    SDL_free(item->touchscreen_data);
    item->touchscreen_data = NULL;
}

#ifdef EVIOCGMTSLOTS
static void SDL_EVDEV_sync_single_touch(SDL_evdevlist_item *item)
{
    unsigned long keybit[NBITS(KEY_MAX)] = { 0 };
    struct input_absinfo abs_info;

    if (ioctl(item->fd, EVIOCGKEY(sizeof(keybit)), keybit) < 0) {
        return;
    }
    item->touchscreen_data->slots[0].tracking_id = test_bit(BTN_TOUCH, keybit) ? 1 : 0;

    if (ioctl(item->fd, EVIOCGABS(ABS_X), &abs_info) >= 0) {
        if (item->touchscreen_data->slots[0].x != abs_info.value) {
            item->touchscreen_data->slots[0].x = abs_info.value;
            if (item->touchscreen_data->slots[0].tracking_id != 0) {
                item->touchscreen_data->slots[0].moved = true;
            }
        }
    }
    if (ioctl(item->fd, EVIOCGABS(ABS_Y), &abs_info) >= 0) {
        if (item->touchscreen_data->slots[0].y != abs_info.value) {
            item->touchscreen_data->slots[0].y = abs_info.value;
            if (item->touchscreen_data->slots[0].tracking_id != 0) {
                item->touchscreen_data->slots[0].moved = true;
            }
        }
    }
}
#endif // EVIOCGMTSLOTS

static void SDL_EVDEV_sync_device(SDL_evdevlist_item *item)
{
#ifdef EVIOCGMTSLOTS
    int i, ret;
    struct input_absinfo abs_info;
    /*
     * struct input_mt_request_layout {
     *     __u32 code;
     *     __s32 values[num_slots];
     * };
     *
     * this is the structure we're trying to emulate
     */
    Uint32 *mt_req_code;
    Sint32 *mt_req_values;
    size_t mt_req_size;

    // TODO: sync devices other than touchscreen
    if (!item->is_touchscreen) {
        return;
    }

    mt_req_size = sizeof(*mt_req_code) +
                  sizeof(*mt_req_values) * item->touchscreen_data->max_slots;

    mt_req_code = SDL_calloc(1, mt_req_size);
    if (!mt_req_code) {
        return;
    }

    mt_req_values = (Sint32 *)mt_req_code + 1;

    *mt_req_code = ABS_MT_TRACKING_ID;
    ret = ioctl(item->fd, EVIOCGMTSLOTS(mt_req_size), mt_req_code);
    if (ret < 0) {
        SDL_free(mt_req_code);
        if (item->touchscreen_data->max_slots == 1) {
            // This device doesn't have slots
            SDL_EVDEV_sync_single_touch(item);
        }
        return;
    }
    for (i = 0; i < item->touchscreen_data->max_slots; i++) {
        // SDL_EVDEV_send_touches compares this with the finger that was sent for the slot
        item->touchscreen_data->slots[i].tracking_id = (mt_req_values[i] >= 0) ? (mt_req_values[i] + 1) : 0;
    }

    *mt_req_code = ABS_MT_POSITION_X;
    ret = ioctl(item->fd, EVIOCGMTSLOTS(mt_req_size), mt_req_code);
    if (ret < 0) {
        SDL_free(mt_req_code);
        return;
    }
    for (i = 0; i < item->touchscreen_data->max_slots; i++) {
        if (item->touchscreen_data->slots[i].x != mt_req_values[i]) {
            item->touchscreen_data->slots[i].x = mt_req_values[i];
            if (item->touchscreen_data->slots[i].tracking_id != 0) {
                item->touchscreen_data->slots[i].moved = true;
            }
        }
    }

    *mt_req_code = ABS_MT_POSITION_Y;
    ret = ioctl(item->fd, EVIOCGMTSLOTS(mt_req_size), mt_req_code);
    if (ret < 0) {
        SDL_free(mt_req_code);
        return;
    }
    for (i = 0; i < item->touchscreen_data->max_slots; i++) {
        if (item->touchscreen_data->slots[i].y != mt_req_values[i]) {
            item->touchscreen_data->slots[i].y = mt_req_values[i];
            if (item->touchscreen_data->slots[i].tracking_id != 0) {
                item->touchscreen_data->slots[i].moved = true;
            }
        }
    }

    *mt_req_code = ABS_MT_PRESSURE;
    ret = ioctl(item->fd, EVIOCGMTSLOTS(mt_req_size), mt_req_code);
    if (ret < 0) {
        SDL_free(mt_req_code);
        return;
    }
    for (i = 0; i < item->touchscreen_data->max_slots; i++) {
        if (item->touchscreen_data->slots[i].pressure != mt_req_values[i]) {
            item->touchscreen_data->slots[i].pressure = mt_req_values[i];
            if (item->touchscreen_data->slots[i].tracking_id != 0) {
                item->touchscreen_data->slots[i].moved = true;
            }
        }
    }

    ret = ioctl(item->fd, EVIOCGABS(ABS_MT_SLOT), &abs_info);
    if (ret < 0) {
        SDL_free(mt_req_code);
        return;
    }
    item->touchscreen_data->current_slot = abs_info.value;

    SDL_free(mt_req_code);

#endif // EVIOCGMTSLOTS
}

static bool SDL_EVDEV_device_added(const char *dev_path, int udev_class)
{
    SDL_evdevlist_item *item;
    unsigned long relbit[NBITS(REL_MAX)] = { 0 };

    // Check to make sure it's not already in list.
    for (item = _this->first; item; item = item->next) {
        if (SDL_strcmp(dev_path, item->path) == 0) {
            return false; // already have this one
        }
    }

    item = (SDL_evdevlist_item *)SDL_calloc(1, sizeof(SDL_evdevlist_item));
    if (!item) {
        return false;
    }

    item->fd = SDL_EVDEV_OpenInput(dev_path, O_RDONLY);
    if (item->fd < 0) {
        int err = errno;
        if (err == EACCES || err == EPERM) {
            ++_this->permission_denied;
        }
        SDL_LogError(SDL_LOG_CATEGORY_INPUT, "Couldn't open %s: %s", dev_path, strerror(err));
        SDL_free(item);
        return false;
    }

    item->path = SDL_strdup(dev_path);
    if (!item->path) {
        close(item->fd);
        SDL_free(item);
        return false;
    }

    item->udev_class = udev_class;

    if (ioctl(item->fd, EVIOCGBIT(EV_REL, sizeof(relbit)), relbit) >= 0) {
        item->relative_mouse = test_bit(REL_X, relbit) && test_bit(REL_Y, relbit);
        item->high_res_wheel = test_bit(REL_WHEEL_HI_RES, relbit);
        item->high_res_hwheel = test_bit(REL_HWHEEL_HI_RES, relbit);
    }

    if (udev_class & (SDL_UDEV_DEVICE_TOUCHSCREEN | SDL_UDEV_DEVICE_TOUCHPAD)) {
        item->is_touchscreen = true;
        item->is_touchpad = ((udev_class & SDL_UDEV_DEVICE_TOUCHPAD) != 0) &&
                            ((udev_class & SDL_UDEV_DEVICE_TOUCHSCREEN) == 0);
        if (!SDL_EVDEV_init_touchscreen(item, udev_class)) {
            close(item->fd);
            SDL_free(item->path);
            SDL_free(item);
            return false;
        }
    }

    if (udev_class & SDL_UDEV_DEVICE_MOUSE) {
        if (!SDL_EVDEV_init_mouse(item, udev_class)) {
            close(item->fd);
            SDL_free(item->path);
            SDL_free(item);
            return false;
        }
    }

    if (udev_class & SDL_UDEV_DEVICE_KEYBOARD) {
        if (!SDL_EVDEV_init_keyboard(item, udev_class)) {
            close(item->fd);
            SDL_free(item->path);
            SDL_free(item);
            return false;
        }
    }

    if (!_this->last) {
        _this->first = _this->last = item;
    } else {
        _this->last->next = item;
        _this->last = item;
    }

    SDL_EVDEV_sync_device(item);

    SDL_EVDEV_UpdateKeyboardMute();

    ++_this->num_devices;
    return true;
}

static bool SDL_EVDEV_device_removed(const char *dev_path)
{
    SDL_evdevlist_item *item;
    SDL_evdevlist_item *prev = NULL;

    for (item = _this->first; item; item = item->next) {
        // found it, remove it.
        if (SDL_strcmp(dev_path, item->path) == 0) {
            if (prev) {
                prev->next = item->next;
            } else {
                SDL_assert(_this->first == item);
                _this->first = item->next;
            }
            if (item == _this->last) {
                _this->last = prev;
            }

            if (item->is_touchscreen) {
                SDL_EVDEV_destroy_touchscreen(item);
            }
            if (item->udev_class & SDL_UDEV_DEVICE_MOUSE) {
                SDL_EVDEV_destroy_mouse(item);
            }
            if (item->udev_class & SDL_UDEV_DEVICE_KEYBOARD) {
                SDL_EVDEV_destroy_keyboard(item);
            }
            close(item->fd);
            SDL_free(item->path);
            SDL_free(item);
            SDL_EVDEV_UpdateKeyboardMute();
            _this->num_devices--;
            return true;
        }
        prev = item;
    }

    return false;
}

int SDL_EVDEV_OpenInput(const char *path, int mode)
{
    int fd = open(path, mode | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    // Set the input timestamp to CLOCK_MONOTONIC so it doesn't change with clock adjustments
    int clock_id = CLOCK_MONOTONIC;
    ioctl(fd, EVIOCSCLOCKID, &clock_id);

    return fd;
}

Uint64 SDL_EVDEV_GetEventTimestamp(struct input_event *event)
{
    Uint64 timestamp = SDL_GetTicksNS();

    // The event time is in CLOCK_MONOTONIC, so convert to SDL's time based on its age
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
        Uint64 current_time = (Uint64)now.tv_sec * SDL_NS_PER_SECOND + now.tv_nsec;
        Uint64 event_time = (Uint64)event->input_event_sec * SDL_NS_PER_SECOND + SDL_US_TO_NS(event->input_event_usec);
        if (event_time < current_time) {
            timestamp -= (current_time - event_time);
        }
    }
    return timestamp;
}

bool SDL_EVDEV_WriteEvent(int fd, const struct input_event *event)
{
    struct input_event events[2];

    // Add EV_SYN so it's delivered immediately and not mixed with other reports
    SDL_zeroa(events);
    events[0].type = event->type;
    events[0].code = event->code;
    events[0].value = event->value;
    events[1].type = EV_SYN;
    events[1].code = SYN_REPORT;
    events[1].value = 0;
    if (write(fd, events, sizeof(events)) < 0) {
        return false;
    }
    return true;
}

#endif // SDL_INPUT_LINUXEV
