/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the common code of keyboards, mice, touch devices and pens, with
   the internal functions that the video drivers call. */

#include "SDL_internal.h"
#include "events/SDL_events_c.h"
#include "events/SDL_keymap_c.h"
#include "events/imKStoUCS.h"
#include "video/SDL_sysvideo.h"

#include "regression.h"
#include "../../testautomation_memory.h"

#if defined(__SANITIZE_ADDRESS__)
#define HAVE_ASAN
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_ASAN
#endif
#endif

#ifndef HAVE_ASAN
/* Memory functions that never use a block twice and fill freed blocks with a pattern that isn't a
   valid pointer, so using freed memory fails without AddressSanitizer too. */
#define POISON 0xDD

typedef union BlockHeader
{
    size_t size;
    char align[16];
} BlockHeader;

static void *SDLCALL poison_calloc(size_t count, size_t size)
{
    BlockHeader *block = (BlockHeader *)calloc(1, sizeof(*block) + count * size);
    if (!block) {
        return NULL;
    }
    block->size = count * size;
    return block + 1;
}

static void *SDLCALL poison_malloc(size_t size)
{
    return poison_calloc(1, size);
}

static void SDLCALL poison_free(void *mem)
{
    if (mem) {
        memset(mem, POISON, ((BlockHeader *)mem - 1)->size);
    }
}

static void *SDLCALL poison_realloc(void *mem, size_t size)
{
    void *result = poison_malloc(size);
    if (result && mem) {
        const size_t old_size = ((BlockHeader *)mem - 1)->size;
        memcpy(result, mem, (old_size < size) ? old_size : size);
        poison_free(mem);
    }
    return result;
}
#endif /* !HAVE_ASAN */

/* Has to be called before SDL allocates anything. */
static void PoisonFreedMemory(void)
{
#ifndef HAVE_ASAN
    REQUIRE(SDL_SetMemoryFunctions(poison_malloc, poison_calloc, poison_realloc, poison_free));
#endif
}

/* Counts the blocks of memory that are in use. */
static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static SDL_AtomicInt num_allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *mem = original_malloc(size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *mem = original_calloc(count, size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    void *result = original_realloc(mem, size);
    if (!mem && result) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL counting_free(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    original_free(mem);
}

static void CountAllocations(void)
{
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
}

static void InitVideo(void)
{
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("no dummy video driver");
    }
}

static SDL_Window *CreateFocusedWindow(int w, int h)
{
    SDL_Window *window = SDL_CreateWindow("input", w, h, 0);
    REQUIRE(window != NULL);
    SDL_SetMouseFocus(window);
    SDL_SetKeyboardFocus(window);
    REQUIRE(SDL_GetMouseFocus() == window);
    REQUIRE(SDL_GetKeyboardFocus() == window);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return window;
}

static void keysym_without_unicode(void)
{
#if defined(SDL_VIDEO_DRIVER_X11) || defined(SDL_VIDEO_DRIVER_WAYLAND)
    Uint32 keysym;

    /* The Arabic keysyms are between 0x590 and 0x5fe */
    CHECK_INT(SDL_KeySymToUcs4(0x590), 0x6f0);
    CHECK_INT(SDL_KeySymToUcs4(0x5c7), 0x627);
    CHECK_INT(SDL_KeySymToUcs4(0x5fe), 0x6c1);
    for (keysym = 0x500; keysym < 0x590; ++keysym) {
        CHECK_INT(SDL_KeySymToUcs4(keysym), 0);
    }
    for (keysym = 0x5ff; keysym < 0x600; ++keysym) {
        CHECK_INT(SDL_KeySymToUcs4(keysym), 0);
    }
#else
    SKIP("there are no keysyms without X11 and Wayland");
#endif
}

static void quit_with_animated_cursor(void)
{
    SDL_Surface *surface;
    SDL_CursorFrameInfo frames[3];
    SDL_Cursor *cursor;
    int i;

    PoisonFreedMemory();
    InitVideo();

    /* The animation is done by SDL, which has a cursor for each frame */
    REQUIRE(SDL_GetMouse()->CreateAnimatedCursor == NULL);
    surface = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
    REQUIRE(surface != NULL);
    for (i = 0; i < SDL_arraysize(frames); ++i) {
        frames[i].surface = surface;
        frames[i].duration = 10;
    }
    REQUIRE(SDL_CreateColorCursor(surface, 0, 0) != NULL);
    cursor = SDL_CreateAnimatedCursor(frames, SDL_arraysize(frames), 0, 0);
    REQUIRE(cursor != NULL);
    REQUIRE(SDL_CreateColorCursor(surface, 0, 0) != NULL);
    CHECK(SDL_SetCursor(cursor));
    SDL_DestroySurface(surface);

    /* The app leaves the cursors to SDL */
    SDL_Quit();
    CHECK(SDL_GetMouse()->cursors == NULL);
    CHECK(SDL_GetCursor() == NULL);
}

static void CheckUnknownTouch(void)
{
    int count = 5;

    SDL_ClearError();
    CHECK(SDL_GetTouchDeviceName(5) == NULL);
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(SDL_GetTouchDeviceType(5), SDL_TOUCH_DEVICE_INVALID);
    CHECK(SDL_GetTouchFingers(5, &count) == NULL);
    CHECK_INT(count, 0);
    CHECK(SDL_strcmp(SDL_GetMouseNameForID(SDL_TOUCH_MOUSEID), "Touch") == 0);
}

static void touch_queries_without_video(void)
{
    /* For example an app that logs its devices, or handles an old event after it has quit the video subsystem */
    CheckUnknownTouch();
    InitVideo();
    CheckUnknownTouch();
    SDL_AddTouch(5, SDL_TOUCH_DEVICE_DIRECT, "screen");
    CHECK(SDL_strcmp(SDL_GetTouchDeviceName(5), "screen") == 0);
    CHECK(SDL_strcmp(SDL_GetMouseNameForID(SDL_TOUCH_MOUSEID), "screen") == 0);
    SDL_Quit();
    CheckUnknownTouch();
}

static void MoveMouse(SDL_Window *window, bool relative, float x, float y)
{
    SDL_SendMouseMotion(0, window, SDL_DEFAULT_MOUSE_ID, relative, x, y);
}

/* Compares pixels times 100. */
#define CHECK_MOUSE_POSITION(expected_x, expected_y)   \
    do {                                               \
        float mouse_x, mouse_y;                        \
        SDL_GetMouseState(&mouse_x, &mouse_y);         \
        CHECK_INT(mouse_x * 100.0f, expected_x);       \
        CHECK_INT(mouse_y * 100.0f, expected_y);       \
    } while (0)

static void relative_motion_after_resize(void)
{
    const SDL_Rect rect = { 0, 0, 100, 80 };
    SDL_Window *window;

    InitVideo();
    window = CreateFocusedWindow(800, 600);
    MoveMouse(window, false, 700.0f, 500.0f);
    CHECK(SDL_SetWindowRelativeMouseMode(window, true));

    /* The mouse is outside of the smaller window, and the next motion takes it to the edge */
    CHECK(SDL_SetWindowSize(window, 640, 480));
    MoveMouse(window, true, -20.0f, -5.0f);
    CHECK_MOUSE_POSITION(63900, 47900);
    MoveMouse(window, true, -20.0f, -5.0f);
    CHECK_MOUSE_POSITION(61900, 47400);

    /* The same with a rectangle for the mouse, the dummy driver has no function to set it */
    window->mouse_rect = rect;
    MoveMouse(window, true, -20.0f, 0.0f);
    CHECK_MOUSE_POSITION(9900, 7900);
    MoveMouse(window, true, 20.0f, -20.0f);
    CHECK_MOUSE_POSITION(9900, 5900);
    SDL_zero(window->mouse_rect);

    /* A position in the last pixel can have a fraction, and it doesn't change at the edge */
    CHECK(SDL_SetWindowRelativeMouseMode(window, false));
    MoveMouse(window, false, 639.5f, 479.75f);
    CHECK(SDL_SetWindowRelativeMouseMode(window, true));
    MoveMouse(window, true, 5.0f, 5.0f);
    CHECK_MOUSE_POSITION(63950, 47975);
    MoveMouse(window, true, -1.0f, 0.0f);
    CHECK_MOUSE_POSITION(63850, 47975);

    SDL_Quit();
}

/* Removes the events of one type from the queue and returns their number. */
static int TakeEvents(Uint32 type, SDL_Event *last)
{
    SDL_Event event;
    int count = 0;

    if (last) {
        SDL_zerop(last);
    }
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) == 1) {
        if (last) {
            *last = event;
        }
        ++count;
    }
    return count;
}

static void PressMouse(SDL_Window *window, bool down)
{
    SDL_SendMouseButton(0, window, SDL_DEFAULT_MOUSE_ID, SDL_BUTTON_LEFT, down);
}

static void ReleaseMouseInDestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    PressMouse(window, false);
    CHECK(SDL_GetMouseFocus() == NULL);
    SDL_SetMouseFocus(window);
}

static void button_released_on_destroyed_window(void)
{
    SDL_Window *window;
    SDL_Event event;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    MoveMouse(window, false, 30.0f, 40.0f);
    PressMouse(window, true);
    CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_DOWN, NULL), 1);

    /* The driver sends the release late, like the Wayland one for a pen that touches the window */
    SDL_GetVideoDevice()->DestroyWindow = ReleaseMouseInDestroyWindow;
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_DestroyWindow(window);
    CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_UP, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_MOTION, NULL), 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    REQUIRE(SDL_GetMouseFocus() == NULL);

    /* A window that stays gets the focus when the button is released on it */
    SDL_GetVideoDevice()->DestroyWindow = NULL;
    window = SDL_CreateWindow("input", 640, 480, 0);
    REQUIRE(window != NULL);
    SDL_SetMouseFocus(NULL);
    PressMouse(NULL, true);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    PressMouse(window, false);
    CHECK_INT(TakeEvents(SDL_EVENT_WINDOW_MOUSE_ENTER, &event), 1);
    CHECK_INT(event.window.windowID, SDL_GetWindowID(window));
    CHECK(SDL_GetMouseFocus() == window);

    SDL_Quit();
}

#define TOUCHSCREEN 7
#define TOUCHPAD    8

static void AddTouchDevices(void)
{
    REQUIRE(SDL_AddTouch(TOUCHSCREEN, SDL_TOUCH_DEVICE_DIRECT, "touchscreen") >= 0);
    REQUIRE(SDL_AddTouch(TOUCHPAD, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, "touchpad") >= 0);
}

static void SendTouch(SDL_TouchID touch, SDL_FingerID finger, SDL_Window *window, SDL_EventType type, float x, float y)
{
    SDL_SendTouch(0, touch, finger, window, type, x, y, 1.0f);
}

static int CountFingers(SDL_TouchID touch)
{
    int count = -1;
    SDL_Finger **fingers = SDL_GetTouchFingers(touch, &count);

    SDL_free(fingers);
    return count;
}

/* Checks and removes the events for the fingers and the left button of the emulated mouse. */
#define CHECK_TOUCH_EVENTS(finger_down, finger_up, finger_canceled, button_down, button_up) \
    do {                                                                                    \
        CHECK_INT(TakeEvents(SDL_EVENT_FINGER_DOWN, NULL), finger_down);                    \
        CHECK_INT(TakeEvents(SDL_EVENT_FINGER_UP, NULL), finger_up);                        \
        CHECK_INT(TakeEvents(SDL_EVENT_FINGER_CANCELED, NULL), finger_canceled);            \
        CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_DOWN, NULL), button_down);              \
        CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_UP, NULL), button_up);                  \
    } while (0)

static void finger_down_twice(void)
{
    SDL_Window *window;
    SDL_Event event;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();

    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);

    /* The release of a second finger got lost, the mouse doesn't follow this one */
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_DOWN, 0.1f, 0.1f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 0, 0);
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_DOWN, 0.2f, 0.2f);
    CHECK_TOUCH_EVENTS(1, 0, 1, 0, 0);
    CHECK_MOUSE_POSITION(32000, 24000);

    /* The same for the first finger, which now touches another place */
    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_DOWN, 0.25f, 0.75f);
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP), 1);
    CHECK_INT(event.type, SDL_EVENT_MOUSE_BUTTON_UP);
    CHECK_TOUCH_EVENTS(1, 0, 1, 1, 1);
    CHECK_MOUSE_POSITION(16000, 36000);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK);

    /* The mouse still follows this finger */
    SDL_SendTouchMotion(0, TOUCHSCREEN, 1, window, 0.5f, 0.75f, 1.0f);
    CHECK_MOUSE_POSITION(32000, 36000);
    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_UP, 0.5f, 0.75f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    CHECK_INT(CountFingers(TOUCHSCREEN), 1);

    SDL_Quit();
}

static void finger_up_without_window(void)
{
    SDL_Window *window;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();

    /* The evdev driver sends touches to the window with the mouse focus, and here it loses it */
    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    SDL_SetMouseFocus(NULL);
    SendTouch(TOUCHSCREEN, 1, NULL, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);

    /* The next touch is a click again */
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);

    /* A touch that began without a window doesn't release the button of a real mouse */
    PressMouse(window, true);
    CHECK_TOUCH_EVENTS(0, 0, 0, 1, 0);
    SendTouch(TOUCHSCREEN, 3, NULL, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    SendTouch(TOUCHSCREEN, 3, window, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    SendTouch(TOUCHSCREEN, 4, NULL, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    SendTouch(TOUCHSCREEN, 4, NULL, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(2, 2, 0, 0, 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK);

    /* The same for a touch that began on a window that lets input through */
    window->flags |= SDL_WINDOW_MOUSE_PASSTHROUGH;
    SendTouch(TOUCHSCREEN, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    window->flags &= ~SDL_WINDOW_MOUSE_PASSTHROUGH;
    SendTouch(TOUCHSCREEN, 5, window, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK);
    PressMouse(window, false);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 1);

    SDL_Quit();
}

static void CheckTap(SDL_TouchID touch, SDL_Window *window)
{
    SendTouch(touch, 1, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK);
    SendTouch(touch, 1, window, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
}

static bool SDLCALL DisableTouchEmulation(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_FINGER_CANCELED) {
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    }
    return true;
}

static void remove_touch_device_with_finger(void)
{
    SDL_Window *window;
    SDL_Event event;
    SDL_TouchID *devices;
    int count = 0;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();

    /* Without fingers nothing happens */
    SDL_DelTouch(TOUCHPAD);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 0);

    /* The device is unplugged with two fingers on it */
    SDL_zero(event);
    SendTouch(TOUCHSCREEN, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    SendTouch(TOUCHSCREEN, 6, window, SDL_EVENT_FINGER_DOWN, 0.25f, 0.75f);
    CHECK_TOUCH_EVENTS(2, 0, 0, 1, 0);
    SDL_DelTouch(TOUCHSCREEN);
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED), 1);
    CHECK_INT(event.type, SDL_EVENT_FINGER_CANCELED);
    CHECK_INT(event.tfinger.touchID, TOUCHSCREEN);
    CHECK_INT(event.tfinger.fingerID, 6);
    CHECK_INT(event.tfinger.x * 100.0f, 25);
    CHECK_INT(event.tfinger.y * 100.0f, 75);
    CHECK_TOUCH_EVENTS(0, 0, 2, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);

    /* Touches of another device move the mouse */
    AddTouchDevices();
    CheckTap(TOUCHPAD, window);
    CheckTap(TOUCHSCREEN, window);

    /* The X11 driver removes and adds all devices if it gets an event of an unknown one */
    SendTouch(TOUCHPAD, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    SDL_QuitTouch();
    AddTouchDevices();
    CHECK_TOUCH_EVENTS(0, 0, 1, 0, 1);
    CheckTap(TOUCHPAD, window);

    /* This finger is on a window that lets input through, but the mouse isn't left waiting for it */
    window->flags |= SDL_WINDOW_MOUSE_PASSTHROUGH;
    SendTouch(TOUCHPAD, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    window->flags &= ~SDL_WINDOW_MOUSE_PASSTHROUGH;
    SDL_DelTouch(TOUCHPAD);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 0);
    CheckTap(TOUCHSCREEN, window);

    /* The finger of the emulated touch device is lifted too if an app turns that off while the button is pressed */
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    PressMouse(window, true);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK_INT(CountFingers(SDL_MOUSE_TOUCHID), 1);
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0"));
    CHECK_TOUCH_EVENTS(0, 0, 1, 0, 0);
    PressMouse(window, false);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 1);

    /* The app can remove the emulated device, which comes first in the list, when it gets the event for another one */
    SDL_DelTouch(TOUCHSCREEN);
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    AddTouchDevices();
    SendTouch(TOUCHPAD, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK(SDL_AddEventWatch(DisableTouchEmulation, NULL));
    SDL_DelTouch(TOUCHPAD);
    SDL_RemoveEventWatch(DisableTouchEmulation, NULL);
    devices = SDL_GetTouchDevices(&count);
    REQUIRE(devices != NULL);
    CHECK_INT(count, 1);
    CHECK_INT(devices[0], TOUCHSCREEN);
    SDL_free(devices);

    SDL_Quit();
}

static void quit_with_finger_down(void)
{
    SDL_Window *window;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();
    SendTouch(TOUCHSCREEN, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    SDL_Quit();

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();
    CheckTap(TOUCHSCREEN, window);
    SDL_Quit();
}

static void mouse_emulation_disabled_during_touch(void)
{
    SDL_Window *window;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();

    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK(SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0"));

    /* Another finger doesn't press or release the button */
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_DOWN, 0.1f, 0.1f);
    SendTouch(TOUCHSCREEN, 2, window, SDL_EVENT_FINGER_UP, 0.1f, 0.1f);
    CHECK_TOUCH_EVENTS(1, 1, 0, 0, 0);

    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_UP, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);

    /* New touches don't move or click the mouse, and don't release the button of a real one */
    PressMouse(window, true);
    CHECK_TOUCH_EVENTS(0, 0, 0, 1, 0);
    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_DOWN, 0.1f, 0.1f);
    SendTouch(TOUCHSCREEN, 1, window, SDL_EVENT_FINGER_UP, 0.1f, 0.1f);
    CHECK_TOUCH_EVENTS(1, 1, 0, 0, 0);
    CHECK_MOUSE_POSITION(32000, 24000);
    SDL_SendMouseButton(0, window, SDL_TOUCH_MOUSEID, SDL_BUTTON_LEFT, true);
    SDL_SendMouseButton(0, window, SDL_TOUCH_MOUSEID, SDL_BUTTON_LEFT, false);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 0);
    PressMouse(window, false);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 1);

    /* The emulation works again after it is enabled, also with another finger */
    CHECK(SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1"));
    SendTouch(TOUCHSCREEN, 3, window, SDL_EVENT_FINGER_DOWN, 0.25f, 0.25f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK_MOUSE_POSITION(16000, 12000);
    SendTouch(TOUCHSCREEN, 3, window, SDL_EVENT_FINGER_UP, 0.25f, 0.25f);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);

    SDL_Quit();
}

static int pen_handles[2];

static SDL_PenID AddPen(SDL_Window *window, int index)
{
    SDL_PenInfo info;
    SDL_PenID pen;

    SDL_zero(info);
    info.capabilities = SDL_PEN_CAPABILITY_PRESSURE;
    info.max_tilt = 90.0f;
    info.num_buttons = 2;
    info.subtype = SDL_PEN_TYPE_PEN;
    pen = SDL_AddPenDevice(0, "pen", window, &info, &pen_handles[index], true);
    REQUIRE(pen != 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return pen;
}

/* Checks and removes the events for the tip of the pen and any button of the emulated mouse. */
#define CHECK_PEN_EVENTS(pen_down, pen_up, button_down, button_up)             \
    do {                                                                       \
        CHECK_INT(TakeEvents(SDL_EVENT_PEN_DOWN, NULL), pen_down);             \
        CHECK_INT(TakeEvents(SDL_EVENT_PEN_UP, NULL), pen_up);                 \
        CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_DOWN, NULL), button_down); \
        CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_BUTTON_UP, NULL), button_up);     \
    } while (0)

static void mouse_emulation_disabled_during_pen_stroke(void)
{
    SDL_Window *window;
    SDL_PenID pen;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    pen = AddPen(window, 0);

    SDL_SendPenMotion(0, pen, window, 100.0f, 200.0f);
    SDL_SendPenTouch(0, pen, window, false, true);
    SDL_SendPenButton(0, pen, window, 1, true);
    CHECK_PEN_EVENTS(1, 0, 2, 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK | SDL_BUTTON_RMASK);
    CHECK(SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "0"));
    SDL_SendPenButton(0, pen, window, 1, false);
    CHECK_PEN_EVENTS(0, 0, 0, 1);
    SDL_SendPenTouch(0, pen, window, false, false);
    CHECK_PEN_EVENTS(0, 1, 0, 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);

    /* New strokes don't move or click the mouse, and don't release the button of a real one */
    PressMouse(window, true);
    CHECK_PEN_EVENTS(0, 0, 1, 0);
    SDL_SendPenMotion(0, pen, window, 300.0f, 300.0f);
    SDL_SendPenTouch(0, pen, window, false, true);
    SDL_SendPenTouch(0, pen, window, false, false);
    CHECK_PEN_EVENTS(1, 1, 0, 0);
    CHECK_MOUSE_POSITION(10000, 20000);
    PressMouse(window, false);
    CHECK_PEN_EVENTS(0, 0, 0, 1);

    /* The emulation works again after it is enabled */
    CHECK(SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "1"));
    SDL_SendPenTouch(0, pen, window, false, true);
    CHECK_PEN_EVENTS(1, 0, 1, 0);
    CHECK_MOUSE_POSITION(30000, 30000);
    SDL_SendPenTouch(0, pen, window, false, false);
    CHECK_PEN_EVENTS(0, 1, 0, 1);

    SDL_Quit();
}

/* Moves the mouse without and with a pressed button, which has to be the only touch. */
static void CheckTouchEmulation(SDL_Window *window)
{
    MoveMouse(window, false, 50.0f, 60.0f);
    MoveMouse(window, false, 60.0f, 60.0f);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, NULL), 0);
    CHECK_INT(CountFingers(SDL_MOUSE_TOUCHID), 0);

    PressMouse(window, true);
    MoveMouse(window, false, 70.0f, 60.0f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, NULL), 1);
    PressMouse(window, false);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
}

static void touch_emulation_disabled_during_click(void)
{
    SDL_Window *window;

    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    CheckTouchEmulation(window);

    PressMouse(window, true);
    CHECK_INT(CountFingers(SDL_MOUSE_TOUCHID), 1);
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0"));
    PressMouse(window, false);
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CheckTouchEmulation(window);

    SDL_Quit();
}

static void quit_during_click_with_touch_emulation(void)
{
    SDL_Window *window;

    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    PressMouse(window, true);
    CHECK_INT(CountFingers(SDL_MOUSE_TOUCHID), 1);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    CheckTouchEmulation(window);
    SDL_Quit();
}

/* Finds the event of a type, and returns its place in the queue or -1. */
static int FindEvent(Uint32 type, SDL_Event *event)
{
    static SDL_Event events[128];
    const int count = SDL_PeepEvents(events, SDL_arraysize(events), SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST);
    int i;

    for (i = 0; i < count; ++i) {
        if (events[i].type == type) {
            *event = events[i];
            return i;
        }
    }
    SDL_zerop(event);
    return -1;
}

static void PressPen(SDL_PenID pen, SDL_Window *window)
{
    SDL_SendPenMotion(0, pen, window, 100.0f, 200.0f);
    SDL_SendPenTouch(0, pen, window, false, true);
    SDL_SendPenButton(0, pen, window, 1, true);
    CHECK_INT(SDL_GetPenStatus(pen, NULL, 0), SDL_PEN_INPUT_IN_PROXIMITY | SDL_PEN_INPUT_DOWN | SDL_PEN_INPUT_BUTTON_1);
    CHECK_PEN_EVENTS(1, 0, 2, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_DOWN, NULL), 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK | SDL_BUTTON_RMASK);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

/* The pen isn't there anymore, so everything that it held is released first. */
static void CheckReleasedPen(SDL_PenID pen, SDL_WindowID window_id)
{
    SDL_Event event;
    int up, button_up, out;

    up = FindEvent(SDL_EVENT_PEN_UP, &event);
    CHECK_INT(event.ptouch.which, pen);
    CHECK_INT(event.ptouch.windowID, window_id);
    CHECK(!event.ptouch.down);
    CHECK(!event.ptouch.eraser);
    CHECK_INT(event.ptouch.pen_state, SDL_PEN_INPUT_IN_PROXIMITY | SDL_PEN_INPUT_BUTTON_1);
    CHECK_INT(event.ptouch.x, 100);
    CHECK_INT(event.ptouch.y, 200);
    button_up = FindEvent(SDL_EVENT_PEN_BUTTON_UP, &event);
    CHECK_INT(event.pbutton.which, pen);
    CHECK_INT(event.pbutton.pen_state, SDL_PEN_INPUT_IN_PROXIMITY);
    out = FindEvent(SDL_EVENT_PEN_PROXIMITY_OUT, &event);
    CHECK_INT(event.pproximity.which, pen);
    CHECK_INT(event.pproximity.pen_state, 0);
    CHECK(up >= 0 && up < button_up && button_up < out);

    CHECK_PEN_EVENTS(0, 1, 0, 2);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_UP, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_CANCELED, NULL), 0);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static SDL_PenID pen_on_window;

static void RemovePenInDestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_RemovePenDevice(0, window, pen_on_window);
}

static void remove_touching_pen(void)
{
    SDL_Window *window;
    SDL_PenID pen;

    InitVideo();
    window = CreateFocusedWindow(640, 480);

    pen = AddPen(window, 0);
    PressPen(pen, window);
    SDL_RemovePenDevice(0, window, pen);
    CheckReleasedPen(pen, SDL_GetWindowID(window));
    CHECK_INT(SDL_GetPenStatus(pen, NULL, 0), 0);

    /* Some drivers don't have a window for this, and another pen may still be there */
    AddPen(window, 1);
    pen = AddPen(window, 0);
    PressPen(pen, window);
    SDL_RemovePenDevice(0, NULL, pen);
    CheckReleasedPen(pen, 0);

    /* A new pen can press the mouse again. This one leaves with its window. */
    pen_on_window = AddPen(window, 0);
    PressPen(pen_on_window, window);
    SDL_GetVideoDevice()->DestroyWindow = RemovePenInDestroyWindow;
    SDL_DestroyWindow(window);
    CHECK_PEN_EVENTS(0, 1, 0, 2);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_UP, NULL), 1);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    CHECK(SDL_GetMouseFocus() == NULL);
    SDL_GetVideoDevice()->DestroyWindow = NULL;

    SDL_Quit();
}

static void touching_pen_leaves_proximity(void)
{
    SDL_Window *window;
    SDL_Event event;
    SDL_PenID pen;
    int i;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    pen = AddPen(window, 0);

    for (i = 0; i < 2; ++i) {
        /* The pen is lifted when it leaves, so it's pressed again when it comes back */
        PressPen(pen, window);
        SDL_SendPenProximity(0, pen, window, false, true);
        CheckReleasedPen(pen, SDL_GetWindowID(window));
        CHECK_INT(SDL_GetPenStatus(pen, NULL, 0), 0);
        SDL_SendPenProximity(0, pen, window, true, true);
        CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_IN, NULL), 1);
        SDL_SendPenMotion(0, pen, window, 10.0f, 20.0f);
    }

    /* The eraser is lifted as an eraser */
    SDL_SendPenTouch(0, pen, window, true, true);
    SDL_SendPenProximity(0, pen, window, false, true);
    CHECK(FindEvent(SDL_EVENT_PEN_UP, &event) >= 0);
    CHECK(event.ptouch.eraser);
    CHECK_PEN_EVENTS(1, 1, 1, 1);
    SDL_SendPenProximity(0, pen, window, true, true);
    SDL_SendPenTouch(0, pen, window, false, true);
    SDL_SendPenTouch(0, pen, window, false, false);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* Nothing is released if the pen comes back before the next events are pumped */
    PressPen(pen, window);
    SDL_SendPenProximity(0, pen, window, false, false);
    SDL_SendPenMotion(0, pen, window, 30.0f, 40.0f);
    SDL_PumpEvents();
    CHECK_PEN_EVENTS(0, 0, 0, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_OUT, NULL), 0);
    SDL_SendPenMotion(0, pen, window, 100.0f, 200.0f);
    SDL_SendPenProximity(0, pen, window, false, false);
    SDL_PumpEvents();
    CheckReleasedPen(pen, SDL_GetWindowID(window));

    SDL_Quit();
}

static void pen_leaves_with_destroyed_window(void)
{
    SDL_Window *window, *other;
    SDL_PenID pen;
    SDL_Event event;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    other = CreateFocusedWindow(640, 480);
    pen = AddPen(window, 0);

    /* The window is closed before the next events are pumped */
    SDL_SendPenProximity(0, pen, window, false, false);
    SDL_DestroyWindow(window);
    CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_OUT, NULL), 0);
    SDL_PumpEvents();
    CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_OUT, &event), 1);
    CHECK_INT(event.pproximity.which, pen);
    CHECK_INT(event.pproximity.windowID, 0);
    CHECK_INT(SDL_GetPenStatus(pen, NULL, 0), 0);

    /* The pen enters the other window, and leaves it while it's touching */
    SDL_SendPenProximity(0, pen, other, true, true);
    CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_IN, &event), 1);
    CHECK_INT(event.pproximity.windowID, SDL_GetWindowID(other));
    PressPen(pen, other);
    SDL_SendPenProximity(0, pen, other, false, false);
    SDL_DestroyWindow(other);
    SDL_PumpEvents();
    CheckReleasedPen(pen, 0);
    SDL_PumpEvents();
    CHECK_INT(TakeEvents(SDL_EVENT_PEN_PROXIMITY_OUT, NULL), 0);

    SDL_Quit();
}

static void SetPenEventsEnabled(bool enabled)
{
    Uint32 type;

    for (type = SDL_EVENT_PEN_PROXIMITY_IN; type <= SDL_EVENT_PEN_AXIS; ++type) {
        SDL_SetEventEnabled(type, enabled);
    }
}

static void CheckPenEmulation(SDL_PenID pen, SDL_Window *window, float x)
{
    SDL_Event event;

    /* Without a touch the pen moves the mouse */
    SDL_SendPenMotion(0, pen, window, x, 10.0f);
    CHECK_MOUSE_POSITION(x * 100.0f, 1000);
    CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_MOTION, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, NULL), 0);

    /* It drags with the left button */
    SDL_SendPenTouch(0, pen, window, false, true);
    SDL_SendPenMotion(0, pen, window, x, 240.0f);
    CHECK_MOUSE_POSITION(x * 100.0f, 24000);
    CHECK_INT(TakeEvents(SDL_EVENT_MOUSE_MOTION, &event), 1);
    CHECK_INT(event.motion.state, SDL_BUTTON_LMASK);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, &event), 1);
    CHECK_INT(event.tfinger.y * 100.0f, 50);

    /* The pressure is also in the touch events */
    SDL_SendPenAxis(0, pen, window, SDL_PEN_AXIS_PRESSURE, 0.75f);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, &event), 1);
    CHECK_INT(event.tfinger.pressure * 100.0f, 75);
    SDL_SendPenAxis(0, pen, window, SDL_PEN_AXIS_PRESSURE, 0.25f);
    CHECK_INT(TakeEvents(SDL_EVENT_FINGER_MOTION, &event), 1);
    CHECK_INT(event.tfinger.pressure * 100.0f, 25);

    SDL_SendPenButton(0, pen, window, 1, true);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK | SDL_BUTTON_RMASK);
    CHECK_TOUCH_EVENTS(0, 0, 0, 1, 0);
    SDL_SendPenButton(0, pen, window, 1, false);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_LMASK);
    CHECK_TOUCH_EVENTS(0, 0, 0, 0, 1);

    SDL_SendPenTouch(0, pen, window, false, false);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    CHECK_TOUCH_EVENTS(0, 1, 0, 0, 1);
}

static void pen_emulation_without_pen_events(void)
{
    SDL_Window *window;
    SDL_PenID pen;

    InitVideo();
    window = CreateFocusedWindow(640, 480);
    pen = AddPen(window, 0);
    CheckPenEmulation(pen, window, 100.0f);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* An app that only wants the mouse or touch events */
    SetPenEventsEnabled(false);
    CheckPenEmulation(pen, window, 200.0f);
    CHECK_INT(SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_PEN_PROXIMITY_IN, SDL_EVENT_PEN_AXIS), 0);
    SetPenEventsEnabled(true);

    /* An app that stops handling the pen buttons while one is pressed */
    SDL_SendPenButton(0, pen, window, 1, true);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), SDL_BUTTON_RMASK);
    SDL_SetEventEnabled(SDL_EVENT_PEN_BUTTON_UP, false);
    SDL_SendPenProximity(0, pen, window, false, true);
    CHECK_INT(SDL_GetMouseState(NULL, NULL), 0);
    CHECK_TOUCH_EVENTS(0, 0, 0, 1, 1);

    SDL_Quit();
}

/* Sends a key with a keycode like the Emscripten driver, and returns the keycode of the events. */
static SDL_Keycode TypeKeyWithKeycode(SDL_Scancode scancode, SDL_Keycode keycode)
{
    SDL_Event down, up;

    SDL_SendKeyboardKeyAndKeycode(0, SDL_DEFAULT_KEYBOARD_ID, 0, scancode, keycode, true);
    SDL_SendKeyboardKeyAndKeycode(0, SDL_DEFAULT_KEYBOARD_ID, 0, scancode, keycode, false);
    CHECK_INT(TakeEvents(SDL_EVENT_KEY_DOWN, &down), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_KEY_UP, &up), 1);
    CHECK_INT(down.key.scancode, scancode);
    CHECK_INT(up.key.key, down.key.key);
    return down.key.key;
}

static SDL_Keycode TypeShiftedKeyWithKeycode(SDL_Scancode scancode, SDL_Keycode keycode)
{
    SDL_Keycode result;

    SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_LSHIFT, true);
    SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP);
    result = TypeKeyWithKeycode(scancode, keycode);
    SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_LSHIFT, false);
    SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP);
    return result;
}

static void keycodes_from_key_events(void)
{
    InitVideo();
    CreateFocusedWindow(640, 480);

    /* A French keyboard */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_Q, 'a'), 'a');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_A, 'q'), 'q');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SEMICOLON, 'm'), 'm');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_M, ','), ',');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_D, 'd'), 'd');
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, true), 'a');
    CHECK_INT(SDL_GetScancodeFromKey('a', NULL), SDL_SCANCODE_Q);

    /* The events have the keycode without modifiers, also if we haven't seen that yet */
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_Q, 'A'), 'a');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_W, 'Z'), 'z');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_W, 'z'), 'z');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_LEFTBRACKET, 0xDC), 0xFC);
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_LEFTBRACKET, 0xFC), 0xFC);

    /* The numbers of a French keyboard need shift, but the events have them without it by default */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_1, '&'), '1');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_2, 0xE9), '2');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_0, 0xE0), '0');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_1, '1'), '1');
    CHECK(SDL_SetHint(SDL_HINT_KEYCODE_OPTIONS, "none"));
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_1, '&'), '&');
    CHECK(SDL_ResetHint(SDL_HINT_KEYCODE_OPTIONS));

    /* The names of the keys are still the capital letters */
    CHECK(SDL_strcmp(SDL_GetKeyName('a'), "A") == 0);
    CHECK(SDL_strcmp(SDL_GetKeyName('m'), "M") == 0);
    CHECK_INT(SDL_GetKeyFromName("A"), 'a');

    /* A Turkish keyboard */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_Q, 'q'), 'q');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_I, 0x131), 0x131);
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_I, 'I'), 0x131);
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_1, '1'), '1');

    SDL_Quit();
}

/* The option "latin_letters" is on by default */
static void non_latin_keycodes_from_key_events(void)
{
    InitVideo();
    CreateFocusedWindow(640, 480);

    /* A Russian keyboard, all its keys are used like those of an English one */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_A, 0x444), 'a');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_S, 0x42B), 's');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SEMICOLON, 0x436), ';');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_1, '1'), '1');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SLASH, '.'), '/');
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_A, SDL_KMOD_NONE, false), 0x444);

    /* The user switches to French and to Greek, where one of the letter keys has punctuation */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_Q, 'a'), 'a');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SEMICOLON, 'm'), 'm');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_A, 0x3B1), 'a');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_Q, ';'), 'q');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_S, 0x3C3), 's');

    CHECK(SDL_SetHint(SDL_HINT_KEYCODE_OPTIONS, "none"));
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_S, 0x3C3), 0x3C3);
    CHECK(SDL_ResetHint(SDL_HINT_KEYCODE_OPTIONS));

    /* A Hebrew keyboard has punctuation on some letter keys, and Latin letters with shift */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_A, 0x5E9), 'a');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_W, '\''), 'w');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_A, 'A'), 'a');
    CHECK_INT(TypeShiftedKeyWithKeycode(SDL_SCANCODE_W, 'W'), 'w');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_W, '\''), 'w');

    /* This is forgotten when the video subsystem quits */
    SDL_Quit();
    InitVideo();
    CreateFocusedWindow(640, 480);
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SEMICOLON, 'm'), 'm');

    /* On a Russian keyboard this key also has a letter, so it's enough to recognize the layout */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SEMICOLON, 0x436), ';');
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_SLASH, '.'), '/');

    /* The euro sign doesn't belong to a layout */
    CHECK_INT(TypeKeyWithKeycode(SDL_SCANCODE_Q, 'a'), 'a');
    TypeShiftedKeyWithKeycode(SDL_SCANCODE_4, 0x20AC);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, true), 'a');
    SDL_Quit();
}

/* Sends a character like the on-screen keyboard of iOS, and returns the keycode of the events. */
static SDL_Keycode TypeCharacter(Uint32 ch, SDL_Scancode *scancode)
{
    SDL_Event event;

    SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP);
    SDL_SendKeyboardUnicodeKey(0, ch);
    CHECK_INT(TakeEvents(SDL_EVENT_KEY_DOWN, &event), 1);
    if (scancode) {
        *scancode = event.key.scancode;
    }
    return event.key.key;
}

static void typed_characters(void)
{
    SDL_Scancode scancode;

    InitVideo();
    CreateFocusedWindow(640, 480);

    CHECK_INT(TypeCharacter('a', &scancode), 'a');
    CHECK_INT(scancode, SDL_SCANCODE_A);
    CHECK_INT(TypeCharacter('1', &scancode), '1');
    CHECK_INT(scancode, SDL_SCANCODE_1);
    CHECK_INT(TypeCharacter(0xE9, &scancode), 0xE9);
    CHECK_INT(scancode, SDL_SCANCODE_RESERVED);
    CHECK_INT(TypeCharacter(0x436, NULL), 0x436);
    CHECK_INT(TypeCharacter(0x4E00, NULL), 0x4E00);
    CHECK_INT(TypeCharacter(0x1F600, NULL), 0x1F600);
    CHECK_INT(TypeCharacter(0xE9, &scancode), 0xE9);
    CHECK_INT(scancode, SDL_SCANCODE_RESERVED);
    CHECK_INT(TypeCharacter('a', NULL), 'a');

    SDL_Quit();
}

static void more_typed_characters_than_scancodes(void)
{
    SDL_Scancode first_scancode, scancode;
    int i;

    InitVideo();
    CreateFocusedWindow(640, 480);

    /* SDL uses 100 scancodes in turn for the characters that aren't on the keyboard */
    CHECK_INT(TypeCharacter(0x4E00, &first_scancode), 0x4E00);
    for (i = 1; i < 100; ++i) {
        CHECK_INT(TypeCharacter(0x4E00 + i, &scancode), 0x4E00 + i);
        CHECK(scancode != first_scancode);
    }
    CHECK_INT(TypeCharacter(0x4E00, &scancode), 0x4E00);
    CHECK_INT(scancode, first_scancode);
    CHECK_INT(TypeCharacter(0x5000, &scancode), 0x5000);
    CHECK_INT(scancode, first_scancode);

    /* The first character has lost its scancode, and the second one still has it */
    CHECK_INT(SDL_GetScancodeFromKey(0x4E00, NULL), SDL_SCANCODE_UNKNOWN);
    CHECK_INT(SDL_GetScancodeFromKey(0x4E01, NULL), first_scancode + 1);
    CHECK_INT(TypeCharacter(0x4E01, NULL), 0x4E01);
    CHECK_INT(TypeCharacter(0x4E00, NULL), 0x4E00);
    CHECK_INT(TypeCharacter(0x5000, NULL), 0x5000);

    SDL_Quit();
}

static void replace_keymap_entries(void)
{
    SDL_Keymap *keymap = SDL_CreateKeymap(false);
    SDL_Keymod modstate = SDL_KMOD_NONE;

    REQUIRE(keymap != NULL);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_A, SDL_KMOD_NONE, 0x4E00);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_B, SDL_KMOD_SHIFT, 0x4E00);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_C, SDL_KMOD_NONE, 0x4E00);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E00, NULL), SDL_SCANCODE_A);

    /* Another entry can have the same keycode, and the one with the fewest modifiers is used */
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_A, SDL_KMOD_NONE, 0x4E01);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E01, NULL), SDL_SCANCODE_A);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E00, &modstate), SDL_SCANCODE_C);
    CHECK_INT(modstate, SDL_KMOD_NONE);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_C, SDL_KMOD_NONE, 0x4E02);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E00, &modstate), SDL_SCANCODE_B);
    CHECK_INT(modstate, SDL_KMOD_SHIFT);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_B, SDL_KMOD_SHIFT, 0x4E03);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E00, NULL), SDL_SCANCODE_UNKNOWN);
    CHECK_INT(SDL_GetKeymapKeycode(keymap, SDL_SCANCODE_A, SDL_KMOD_NONE), 0x4E01);
    CHECK_INT(SDL_GetKeymapKeycode(keymap, SDL_SCANCODE_B, SDL_KMOD_SHIFT), 0x4E03);
    CHECK_INT(SDL_GetKeymapKeycode(keymap, SDL_SCANCODE_C, SDL_KMOD_NONE), 0x4E02);

    /* Other entries don't change if a key that isn't the first one for a keycode is replaced */
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_D, SDL_KMOD_NONE, 0x4E01);
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_D, SDL_KMOD_NONE, 0x4E04);
    CHECK_INT(SDL_GetKeymapScancode(keymap, 0x4E01, NULL), SDL_SCANCODE_A);
    SDL_DestroyKeymap(keymap);

    /* The user of a browser switches from a French to an English keyboard */
    InitVideo();
    CreateFocusedWindow(640, 480);
    TypeKeyWithKeycode(SDL_SCANCODE_Q, 'a');
    CHECK_INT(SDL_GetScancodeFromKey('a', NULL), SDL_SCANCODE_Q);
    TypeKeyWithKeycode(SDL_SCANCODE_Q, 'q');
    TypeKeyWithKeycode(SDL_SCANCODE_A, 'a');
    CHECK_INT(SDL_GetScancodeFromKey('q', NULL), SDL_SCANCODE_Q);
    CHECK_INT(SDL_GetScancodeFromKey('a', NULL), SDL_SCANCODE_A);
    SDL_Quit();
}

static const SDL_Keycode french_number_row[] = { '&', 0xE9, '"', '\'', '(', '-', 0xE8, '_', 0xE7, 0xE0 };

/* Parts of an AZERTY layout, for a driver that provides a complete keymap. */
static SDL_Keymap *CreateFrenchKeymap(void)
{
    SDL_Keymap *keymap = SDL_CreateKeymap(false);
    int i;

    REQUIRE(keymap != NULL);
    for (i = 0; i < SDL_arraysize(french_number_row); ++i) {
        const SDL_Scancode scancode = (SDL_Scancode)(SDL_SCANCODE_1 + i);
        SDL_SetKeymapEntry(keymap, scancode, SDL_KMOD_NONE, french_number_row[i]);
        SDL_SetKeymapEntry(keymap, scancode, SDL_KMOD_SHIFT, '0' + (i + 1) % 10);
    }
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_Q, SDL_KMOD_NONE, 'a');
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_Q, SDL_KMOD_SHIFT, 'A');
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_A, SDL_KMOD_NONE, 'q');
    SDL_SetKeymapEntry(keymap, SDL_SCANCODE_A, SDL_KMOD_SHIFT, 'Q');
    return keymap;
}

/* The app stores a key by its name and compares it with the key events. */
static void CheckKeyOfName(SDL_Scancode scancode, SDL_Keycode expected)
{
    SDL_Event event;

    SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, scancode, true);
    SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, scancode, false);
    CHECK_INT(TakeEvents(SDL_EVENT_KEY_DOWN, &event), 1);
    CHECK_INT(event.key.key, expected);
    CHECK_INT(SDL_GetKeyFromName(SDL_GetKeyName(event.key.key)), expected);
}

static void key_names_on_french_keyboard(void)
{
    char name[2] = { 0, 0 };
    SDL_Keymap *keymap;
    int i;

    InitVideo();
    CreateFocusedWindow(640, 480);

    /* An English keyboard, where the name of a shifted symbol gives its key */
    CHECK_INT(SDL_GetKeyFromName("!"), '1');
    CHECK_INT(SDL_GetKeyFromName("1"), '1');
    CHECK_INT(SDL_GetKeyFromName("A"), 'a');

    keymap = CreateFrenchKeymap();
    SDL_SetKeymap(keymap, false);

    /* By default, the events contain the digits */
    for (i = 0; i < 10; ++i) {
        const char digit = (char)('0' + (i + 1) % 10);
        name[0] = digit;
        CHECK_INT(SDL_GetKeyFromName(name), digit);
        CheckKeyOfName((SDL_Scancode)(SDL_SCANCODE_1 + i), digit);
    }
    CheckKeyOfName(SDL_SCANCODE_Q, 'a');
    CheckKeyOfName(SDL_SCANCODE_A, 'q');

    /* Otherwise they contain the other symbols */
    CHECK(SDL_SetHint(SDL_HINT_KEYCODE_OPTIONS, "latin_letters"));
    CHECK_INT(SDL_GetKeyFromName("1"), '&');
    CheckKeyOfName(SDL_SCANCODE_1, '&');
    CheckKeyOfName(SDL_SCANCODE_Q, 'a');
    CHECK(SDL_ResetHint(SDL_HINT_KEYCODE_OPTIONS));

    SDL_DestroyKeymap(keymap);
    SDL_Quit();
}

static int CountAllocationsForKeyboard(void)
{
    const int before = SDL_GetAtomicInt(&num_allocations);

    SDL_AddKeyboard(5, "chatpad");
    CHECK(SDL_HasKeyboard());
    SDL_RemoveKeyboard(5);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return SDL_GetAtomicInt(&num_allocations) - before;
}

static void add_keyboard_without_video(void)
{
    CountAllocations();

    /* The HIDAPI driver for Xbox controllers adds a keyboard for a chatpad */
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CountAllocationsForKeyboard(); /* This allocates the list of keyboards and memory for events, which are used again */
    CHECK(SDL_GetAtomicInt(&num_allocations) > 0);
    CHECK_INT(CountAllocationsForKeyboard(), 0);
    CHECK_INT(CountAllocationsForKeyboard(), 0);

    InitVideo();
    SDL_AddKeyboard(6, "keyboard");
    CHECK(SDL_strcmp(SDL_GetKeyboardNameForID(6), "keyboard") == 0);
    SDL_Quit();
}

/* SDL owns the current keymap if it was created for that, otherwise the driver does. */
static void replace_keymap(void)
{
    SDL_Keymap *driver_keymap, *owned_keymap;
    int before;

    PoisonFreedMemory();
    CountAllocations();
    InitVideo();
    CreateFocusedWindow(640, 480);
    driver_keymap = CreateFrenchKeymap();

    /* This creates a keymap that SDL owns, and it's destroyed when the driver sets its own */
    before = SDL_GetAtomicInt(&num_allocations);
    TypeKeyWithKeycode(SDL_SCANCODE_Q, 'x');
    CHECK(SDL_GetAtomicInt(&num_allocations) > before);
    SDL_SetKeymap(driver_keymap, false);
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), before);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, false), 'a');

    /* The driver can use its keymap again after another one was set */
    owned_keymap = SDL_CreateKeymap(true);
    REQUIRE(owned_keymap != NULL);
    SDL_SetKeymapEntry(owned_keymap, SDL_SCANCODE_Q, SDL_KMOD_NONE, 'y');
    SDL_SetKeymap(owned_keymap, false);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, false), 'y');
    CHECK_INT(SDL_GetKeymapKeycode(driver_keymap, SDL_SCANCODE_Q, SDL_KMOD_NONE), 'a');
    SDL_SetKeymap(owned_keymap, false);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, false), 'y');
    SDL_SetKeymap(driver_keymap, false);
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), before);

    SDL_DestroyKeymap(driver_keymap);
    CHECK(SDL_GetCurrentKeymap(true) == NULL);
    SDL_Quit();
}

static void add_mouse_out_of_memory(void)
{
    bool failed = true;
    int i;

    CountAllocations();
    for (i = 0; failed; ++i) {
        SDL_MouseID mouseID;
        int before;

        InitVideo();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        for (mouseID = 1; mouseID <= 3; ++mouseID) {
            SDL_AddMouse(mouseID, "mouse");
        }
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        before = SDL_GetAtomicInt(&num_allocations);

        /* The table for the names has to grow for the fourth mouse */
        FailAllocation(i);
        SDL_AddMouse(4, "mouse");
        failed = RestoreAllocations();
        SDL_RemoveMouse(4);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        /* The names of removed mice are kept until the video subsystem quits */
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), before + (failed ? 0 : 1));
        CHECK(failed || SDL_strcmp(SDL_GetMouseNameForID(4), "mouse") == 0);
        SDL_Quit();
    }
    CHECK_INT(i, 4); /* The list of mice, the copy of the name, and the table */
}

static bool SDLCALL QuitVideoOnEventType(void *userdata, SDL_Event *event)
{
    const SDL_EventType trigger = *(const SDL_EventType *)userdata;
    if (event->type == trigger) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    return true;
}

static void remove_touch_device_watcher_changes_devices(void)
{
    SDL_Window *window;
    SDL_EventType trigger;
    int count = 0;
    SDL_TouchID *devices;

    PoisonFreedMemory();

    /* An event watcher disables mouse-to-touch emulation while SDL_QuitTouch() removes all devices */
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    CHECK(SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"));
    AddTouchDevices();
    SendTouch(TOUCHSCREEN, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    CHECK(SDL_AddEventWatch(DisableTouchEmulation, NULL));
    SDL_QuitTouch();
    SDL_RemoveEventWatch(DisableTouchEmulation, NULL);
    devices = SDL_GetTouchDevices(&count);
    REQUIRE(devices != NULL);
    CHECK_INT(count, 0);
    SDL_free(devices);
    SDL_Quit();

    /* An event watcher quits the video subsystem on SDL_EVENT_FINGER_CANCELED during SDL_DelTouch() */
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();
    SendTouch(TOUCHPAD, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    SendTouch(TOUCHPAD, 6, window, SDL_EVENT_FINGER_DOWN, 0.25f, 0.75f);
    CHECK_TOUCH_EVENTS(2, 0, 0, 1, 0);
    trigger = SDL_EVENT_FINGER_CANCELED;
    CHECK(SDL_AddEventWatch(QuitVideoOnEventType, &trigger));
    SDL_DelTouch(TOUCHPAD);
    SDL_RemoveEventWatch(QuitVideoOnEventType, &trigger);
    CHECK(!SDL_WasInit(SDL_INIT_VIDEO));
    SDL_Quit();

    /* An event watcher quits the video subsystem on the synthetic mouse release during SDL_DelTouch() */
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();
    SendTouch(TOUCHPAD, 5, window, SDL_EVENT_FINGER_DOWN, 0.5f, 0.5f);
    CHECK_TOUCH_EVENTS(1, 0, 0, 1, 0);
    trigger = SDL_EVENT_MOUSE_BUTTON_UP;
    CHECK(SDL_AddEventWatch(QuitVideoOnEventType, &trigger));
    SDL_DelTouch(TOUCHPAD);
    SDL_RemoveEventWatch(QuitVideoOnEventType, &trigger);
    CHECK(!SDL_WasInit(SDL_INIT_VIDEO));
    SDL_Quit();

    /* Touch and mouse emulation still work after re-initializing video */
    InitVideo();
    window = CreateFocusedWindow(640, 480);
    AddTouchDevices();
    CheckTap(TOUCHPAD, window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "keysym_without_unicode", keysym_without_unicode },
    { "quit_with_animated_cursor", quit_with_animated_cursor },
    { "touch_queries_without_video", touch_queries_without_video },
    { "relative_motion_after_resize", relative_motion_after_resize },
    { "button_released_on_destroyed_window", button_released_on_destroyed_window },
    { "finger_down_twice", finger_down_twice },
    { "finger_up_without_window", finger_up_without_window },
    { "remove_touch_device_with_finger", remove_touch_device_with_finger },
    { "quit_with_finger_down", quit_with_finger_down },
    { "mouse_emulation_disabled_during_touch", mouse_emulation_disabled_during_touch },
    { "mouse_emulation_disabled_during_pen_stroke", mouse_emulation_disabled_during_pen_stroke },
    { "touch_emulation_disabled_during_click", touch_emulation_disabled_during_click },
    { "quit_during_click_with_touch_emulation", quit_during_click_with_touch_emulation },
    { "remove_touching_pen", remove_touching_pen },
    { "touching_pen_leaves_proximity", touching_pen_leaves_proximity },
    { "pen_leaves_with_destroyed_window", pen_leaves_with_destroyed_window },
    { "pen_emulation_without_pen_events", pen_emulation_without_pen_events },
    { "keycodes_from_key_events", keycodes_from_key_events },
    { "non_latin_keycodes_from_key_events", non_latin_keycodes_from_key_events },
    { "typed_characters", typed_characters },
    { "more_typed_characters_than_scancodes", more_typed_characters_than_scancodes },
    { "replace_keymap_entries", replace_keymap_entries },
    { "key_names_on_french_keyboard", key_names_on_french_keyboard },
    { "add_keyboard_without_video", add_keyboard_without_video },
    { "replace_keymap", replace_keymap },
    { "add_mouse_out_of_memory", add_mouse_out_of_memory },
    { "remove_touch_device_watcher_changes_devices", remove_touch_device_watcher_changes_devices },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
