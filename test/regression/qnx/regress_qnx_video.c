/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The QNX video driver, with a fake Screen library. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include <screen/screen.h>
#include <sys/keycodes.h>

#include "../../../src/video/SDL_sysvideo.h"

#include "../regression.h"

#define DISPLAY_W 1280
#define DISPLAY_H 720

#define SMALL_MODE_W 640
#define SMALL_MODE_H 360

struct fake_context
{
    int unused;
};

struct fake_display
{
    int unused;
};

struct fake_session
{
    int unused;
};

struct fake_event
{
    int type;
    int flags;
    int sym;
    int cap;
};

struct fake_buffer
{
    int serial; /* Different for every buffer, unlike the address */
    int w, h;
    int stride;
    Uint8 *pixels;
    Uint8 *shown; /* The pixels that are on the screen */
};

struct fake_window
{
    int size[2];
    int position[2];
    bool has_focus;
    int num_buffers;
    struct fake_buffer *buffers[2];
};

static struct fake_display the_display;
static struct fake_event queued_events[8];
static int num_queued_events;
static struct fake_window *last_window;
static bool focus_new_windows = true;
static bool fail_get_buffers;
static bool fail_get_stride;
static bool fail_post;
static bool fail_flush;
static bool repeat_mode; /* The display lists its last mode twice */
static int last_serial;
static int num_posts;
static int max_buffer_width; /* There is no memory for buffers that are wider than this, 0 for no limit */

#ifdef SDL_INPUT_LINUXEV
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

int screen_create_context(screen_context_t *context, int flags)
{
    *context = (screen_context_t)calloc(1, sizeof(**context));
    return *context ? 0 : -1;
}

int screen_destroy_context(screen_context_t context)
{
    free(context);
    return 0;
}

int screen_flush_context(screen_context_t context, int flags)
{
    return fail_flush ? -1 : 0;
}

int screen_get_context_property_iv(screen_context_t context, int property, int *value)
{
    if (property != SCREEN_PROPERTY_DISPLAY_COUNT) {
        return -1;
    }
    *value = 1;
    return 0;
}

int screen_get_context_property_pv(screen_context_t context, int property, void **value)
{
    if (property != SCREEN_PROPERTY_DISPLAYS) {
        return -1;
    }
    *value = &the_display;
    return 0;
}

int screen_get_display_property_iv(screen_display_t display, int property, int *value)
{
    switch (property) {
    case SCREEN_PROPERTY_ATTACHED:
        *value = 1;
        return 0;
    case SCREEN_PROPERTY_MODE_COUNT:
        *value = repeat_mode ? 3 : 2;
        return 0;
    case SCREEN_PROPERTY_SIZE:
        value[0] = DISPLAY_W;
        value[1] = DISPLAY_H;
        return 0;
    default:
        return -1;
    }
}

int screen_get_display_modes(screen_display_t display, int count, screen_display_mode_t *modes)
{
    if (count != (repeat_mode ? 3 : 2)) {
        return -1;
    }
    memset(modes, 0, count * sizeof(*modes));
    modes[0].width = DISPLAY_W;
    modes[0].height = DISPLAY_H;
    modes[0].refresh = 60;
    modes[0].flags = SCREEN_DISPLAY_MODE_REFRESH_VALID;
    modes[1] = modes[0];
    modes[1].width = SMALL_MODE_W;
    modes[1].height = SMALL_MODE_H;
    modes[1].index = 1;
    if (repeat_mode) {
        modes[2] = modes[1];
        modes[2].index = 2;
    }
    return 0;
}

int screen_create_window(screen_window_t *window, screen_context_t context)
{
    *window = (screen_window_t)calloc(1, sizeof(**window));
    if (!*window) {
        return -1;
    }
    (*window)->has_focus = focus_new_windows;
    last_window = *window;
    return 0;
}

int screen_destroy_window(screen_window_t window)
{
    screen_destroy_window_buffers(window);
    free(window);
    return 0;
}

int screen_set_window_property_iv(screen_window_t window, int property, const int *value)
{
    if (property == SCREEN_PROPERTY_SIZE) {
        window->size[0] = value[0];
        window->size[1] = value[1];
    } else if (property == SCREEN_PROPERTY_POSITION) {
        window->position[0] = value[0];
        window->position[1] = value[1];
    }
    return 0;
}

int screen_get_window_property_iv(screen_window_t window, int property, int *value)
{
    switch (property) {
    case SCREEN_PROPERTY_BUFFER_COUNT:
        *value = window->num_buffers;
        return 0;
    case SCREEN_PROPERTY_FORMAT:
        *value = SCREEN_FORMAT_RGBX8888;
        return 0;
    case SCREEN_PROPERTY_FOCUS:
        *value = window->has_focus;
        return 0;
    default:
        return -1;
    }
}

int screen_get_window_property_pv(screen_window_t window, int property, void **value)
{
    int i;

    switch (property) {
    case SCREEN_PROPERTY_DISPLAY:
        *value = &the_display;
        return 0;
    case SCREEN_PROPERTY_BUFFERS:
        if (fail_get_buffers) {
            return -1;
        }
        for (i = 0; i < window->num_buffers; ++i) {
            value[i] = window->buffers[i];
        }
        return 0;
    default:
        return -1;
    }
}

/* The buffers get the current size of the window, and keep it */
int screen_create_window_buffers(screen_window_t window, int count)
{
    if (window->num_buffers > 0) {
        return -1;
    }
    if (max_buffer_width > 0 && window->size[0] > max_buffer_width) {
        return -1;
    }
    while (window->num_buffers < count) {
        struct fake_buffer *buffer = (struct fake_buffer *)calloc(1, sizeof(*buffer));
        REQUIRE(buffer != NULL);
        buffer->serial = ++last_serial;
        buffer->w = window->size[0];
        buffer->h = window->size[1];
        buffer->stride = (buffer->w * 4 + 63) & ~63;
        buffer->pixels = (Uint8 *)calloc(buffer->h, buffer->stride);
        buffer->shown = (Uint8 *)calloc(buffer->h, buffer->stride);
        REQUIRE(buffer->pixels != NULL && buffer->shown != NULL);
        window->buffers[window->num_buffers++] = buffer;
    }
    return 0;
}

int screen_destroy_window_buffers(screen_window_t window)
{
    while (window->num_buffers > 0) {
        struct fake_buffer *buffer = window->buffers[--window->num_buffers];
        free(buffer->pixels);
        free(buffer->shown);
        free(buffer);
    }
    return 0;
}

/* The documentation only promises to show the areas in rects, which has x1, y1, x2 and y2 for each of them */
int screen_post_window(screen_window_t window, screen_buffer_t buffer, int count, const int *rects, int flags)
{
    int i, y;

    if (fail_post) {
        return -1;
    }
    for (i = 0; i < count; ++i, rects += 4) {
        const int x1 = SDL_max(rects[0], 0), x2 = SDL_min(rects[2], buffer->w);
        for (y = SDL_max(rects[1], 0); y < SDL_min(rects[3], buffer->h) && x1 < x2; ++y) {
            const size_t offset = (size_t)y * buffer->stride + x1 * 4;
            memcpy(buffer->shown + offset, buffer->pixels + offset, (x2 - x1) * 4);
        }
    }
    ++num_posts;
    return 0;
}

int screen_get_buffer_property_iv(screen_buffer_t buffer, int property, int *value)
{
    if (property != SCREEN_PROPERTY_STRIDE || fail_get_stride) {
        return -1;
    }
    *value = buffer->stride;
    return 0;
}

int screen_get_buffer_property_pv(screen_buffer_t buffer, int property, void **value)
{
    if (property != SCREEN_PROPERTY_POINTER) {
        return -1;
    }
    *value = buffer->pixels;
    return 0;
}

int screen_create_event(screen_event_t *event)
{
    *event = (screen_event_t)calloc(1, sizeof(**event));
    return *event ? 0 : -1;
}

int screen_destroy_event(screen_event_t event)
{
    free(event);
    return 0;
}

int screen_get_event(screen_context_t context, screen_event_t event, uint64_t timeout)
{
    memset(event, 0, sizeof(*event));
    event->type = SCREEN_EVENT_NONE;
    if (num_queued_events > 0) {
        *event = queued_events[0];
        --num_queued_events;
        memmove(&queued_events[0], &queued_events[1], num_queued_events * sizeof(queued_events[0]));
    }
    return 0;
}

int screen_get_event_property_iv(screen_event_t event, int property, int *value)
{
    switch (property) {
    case SCREEN_PROPERTY_TYPE:
        *value = event->type;
        return 0;
    case SCREEN_PROPERTY_FLAGS:
        *value = event->flags;
        return 0;
    case SCREEN_PROPERTY_SYM:
        *value = event->sym;
        return 0;
    case SCREEN_PROPERTY_KEY_CAP:
        *value = event->cap;
        return 0;
    default:
        return -1;
    }
}

int screen_create_session_type(screen_session_t *session, screen_context_t context, int type)
{
    *session = (screen_session_t)calloc(1, sizeof(**session));
    return *session ? 0 : -1;
}

int screen_destroy_session(screen_session_t session)
{
    free(session);
    return 0;
}

int screen_set_session_property_iv(screen_session_t session, int property, const int *value)
{
    return 0;
}

static void init_video(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "qnx", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    REQUIRE(SDL_strcmp(SDL_GetCurrentVideoDriver(), "qnx") == 0);
}

/* The surface has to be the whole buffer that the window shows. */
static void check_window_surface(SDL_Window *window, int w, int h)
{
    SDL_Surface *surface = SDL_GetWindowSurface(window);
    int window_w = 0, window_h = 0;

    REQUIRE(surface != NULL);
    REQUIRE(last_window->num_buffers == 1);
    SDL_GetWindowSize(window, &window_w, &window_h);
    CHECK_INT(window_w, w);
    CHECK_INT(window_h, h);
    CHECK_INT(last_window->size[0], w);
    CHECK_INT(last_window->size[1], h);
    CHECK_INT(last_window->buffers[0]->w, w);
    CHECK_INT(last_window->buffers[0]->h, h);
    CHECK_INT(surface->w, w);
    CHECK_INT(surface->h, h);
    CHECK_INT(surface->pitch, last_window->buffers[0]->stride);
    REQUIRE(surface->pixels == last_window->buffers[0]->pixels);
    if (surface->w == last_window->buffers[0]->w && surface->h == last_window->buffers[0]->h) {
        const int posts = num_posts;
        CHECK(SDL_FillSurfaceRect(surface, NULL, 0xFFFFFFFF));
        CHECK(SDL_UpdateWindowSurface(window));
        CHECK_INT(num_posts, posts + 1);
    }
}

/* A window with another size has other buffers, so the application needs a new surface. */
static void test_resize_window(void)
{
    SDL_Window *window;
    SDL_Event event;
    int serial;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    check_window_surface(window, 320, 240);

    SDL_FlushEvent(SDL_EVENT_WINDOW_RESIZED);
    SDL_zero(event);
    CHECK(SDL_SetWindowSize(window, 640, 480));
    CHECK(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_WINDOW_RESIZED, SDL_EVENT_WINDOW_RESIZED) == 1);
    CHECK_INT(event.window.data1, 640);
    CHECK_INT(event.window.data2, 480);
    check_window_surface(window, 640, 480);

    CHECK(SDL_SetWindowSize(window, 100, 50));
    check_window_surface(window, 100, 50);

    /* Nothing tells the application to get a new surface if the size stays the same */
    serial = last_window->buffers[0]->serial;
    CHECK(SDL_SetWindowSize(window, 100, 50));
    CHECK(SDL_SetWindowMinimumSize(window, 10, 10));
    CHECK_INT(last_window->buffers[0]->serial, serial);
    check_window_surface(window, 100, 50);

    CHECK(SDL_SetWindowMinimumSize(window, 200, 20));
    check_window_surface(window, 200, 50);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* If there is no memory for a bigger window it stays as it is, and can still be used and resized. */
static void test_failed_resize(void)
{
    SDL_Window *window;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    check_window_surface(window, 320, 240);

    max_buffer_width = 500;
    SDL_FlushEvent(SDL_EVENT_WINDOW_RESIZED);
    SDL_SetWindowSize(window, 640, 480);
    CHECK(!SDL_HasEvent(SDL_EVENT_WINDOW_RESIZED));
    check_window_surface(window, 320, 240);
    CHECK(SDL_SetWindowSize(window, 400, 300));
    check_window_surface(window, 400, 300);

    max_buffer_width = 0;
    CHECK(SDL_SetWindowSize(window, 640, 480));
    check_window_surface(window, 640, 480);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void check_window_position(SDL_Window *window, int x, int y)
{
    int window_x = -1, window_y = -1;

    SDL_GetWindowPosition(window, &window_x, &window_y);
    CHECK_INT(window_x, x);
    CHECK_INT(window_y, y);
    CHECK_INT(last_window->position[0], x);
    CHECK_INT(last_window->position[1], y);
}

/* A fullscreen window covers the display, and goes back to its old size and position afterwards. */
static void test_fullscreen_window(void)
{
    SDL_Window *window;
    SDL_DisplayMode mode;
    int x = 0, y = 0;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    SDL_GetWindowPosition(window, &x, &y);
    CHECK(x > 0 && y > 0);
    check_window_position(window, x, y);
    check_window_surface(window, 320, 240);

    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0);
    check_window_position(window, 0, 0);
    check_window_surface(window, DISPLAY_W, DISPLAY_H);

    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
    check_window_position(window, x, y);
    check_window_surface(window, 320, 240);

    /* A mode that is smaller than the display is emulated with a window of that size */
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), SMALL_MODE_W, SMALL_MODE_H, 0.0f, false, &mode));
    CHECK_INT(mode.w, SMALL_MODE_W);
    CHECK(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK(SDL_SetWindowFullscreen(window, true));
    check_window_surface(window, SMALL_MODE_W, SMALL_MODE_H);
    CHECK(SDL_SetWindowFullscreen(window, false));
    check_window_position(window, x, y);
    check_window_surface(window, 320, 240);
    SDL_DestroyWindow(window);

    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_FULLSCREEN);
    REQUIRE(window != NULL);
    check_window_surface(window, DISPLAY_W, DISPLAY_H);
    CHECK(SDL_SetWindowFullscreen(window, false));
    check_window_position(window, x, y);
    check_window_surface(window, 320, 240);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* A window stays as it is if there is no memory for a fullscreen one. */
static void test_failed_fullscreen(void)
{
    SDL_Window *window;
    int x = 0, y = 0;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    SDL_GetWindowPosition(window, &x, &y);
    check_window_surface(window, 320, 240);

    max_buffer_width = 500;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
    check_window_position(window, x, y);
    check_window_surface(window, 320, 240);

    max_buffer_width = 0;
    CHECK(SDL_SetWindowFullscreen(window, true));
    check_window_surface(window, DISPLAY_W, DISPLAY_H);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static SDL_Event window_events[64];
static int num_window_events;

static void pump_window_events(void)
{
    SDL_PumpEvents();
    num_window_events = SDL_PeepEvents(window_events, SDL_arraysize(window_events), SDL_GETEVENT, SDL_EVENT_WINDOW_FIRST, SDL_EVENT_WINDOW_LAST);
}

static int count_window_events(SDL_Window *window, SDL_EventType type)
{
    int i, count = 0;

    for (i = 0; i < num_window_events; ++i) {
        if (window_events[i].type == (Uint32)type && window_events[i].window.windowID == SDL_GetWindowID(window)) {
            ++count;
        }
    }
    return count;
}

/* Lets SDL look at the focus twice, and checks that it only reports the changes, once. */
static void check_focus_change(SDL_Window *window, int gained, int lost)
{
    pump_window_events();
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_FOCUS_GAINED), gained);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_MOUSE_ENTER), gained);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_FOCUS_LOST), lost);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_MOUSE_LEAVE), lost);
    pump_window_events();
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_FOCUS_GAINED), 0);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_MOUSE_ENTER), 0);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_FOCUS_LOST), 0);
    CHECK_INT(count_window_events(window, SDL_EVENT_WINDOW_MOUSE_LEAVE), 0);
}

static void check_focused_window(SDL_Window *window)
{
    CHECK(SDL_GetKeyboardFocus() == window);
    CHECK(SDL_GetMouseFocus() == window);
}

static bool has_focus_flags(SDL_Window *window)
{
    const SDL_WindowFlags focus_flags = (SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
    const SDL_WindowFlags flags = (SDL_GetWindowFlags(window) & focus_flags);

    CHECK(flags == 0 || flags == focus_flags);
    return flags != 0;
}

/* The window gets the focus, loses it and gets it back. */
static void test_focus_changes(void)
{
    SDL_Window *window;
    int i;

    init_video();
    focus_new_windows = false;
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    check_focus_change(window, 0, 0);
    check_focused_window(NULL);
    CHECK(!has_focus_flags(window));

    for (i = 0; i < 2; ++i) {
        last_window->has_focus = true;
        check_focus_change(window, 1, 0);
        check_focused_window(window);
        CHECK(has_focus_flags(window));

        last_window->has_focus = false;
        check_focus_change(window, 0, 1);
        check_focused_window(NULL);
        CHECK(!has_focus_flags(window));
    }

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* The application has to hear about the focus that the window got when it was created. */
static void test_focus_of_new_window(void)
{
    SDL_Window *window;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    check_focus_change(window, 1, 0);
    check_focused_window(window);
    CHECK(has_focus_flags(window));

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* The focus moves from one window to another one, which SDL looks at in a fixed order. */
static void test_focus_between_windows(void)
{
    SDL_Window *windows[2];
    struct fake_window *native[2];
    int i;

    init_video();
    for (i = 0; i < 2; ++i) {
        focus_new_windows = (i == 0);
        windows[i] = SDL_CreateWindow("test", 320, 240, 0);
        REQUIRE(windows[i] != NULL);
        native[i] = last_window;
    }
    check_focus_change(windows[0], 1, 0);
    check_focused_window(windows[0]);

    for (i = 1; i < 5; ++i) {
        const int now = i % 2;

        native[!now]->has_focus = false;
        native[now]->has_focus = true;
        pump_window_events();
        CHECK_INT(count_window_events(windows[now], SDL_EVENT_WINDOW_FOCUS_GAINED), 1);
        CHECK_INT(count_window_events(windows[now], SDL_EVENT_WINDOW_FOCUS_LOST), 0);
        CHECK_INT(count_window_events(windows[!now], SDL_EVENT_WINDOW_FOCUS_GAINED), 0);
        CHECK_INT(count_window_events(windows[!now], SDL_EVENT_WINDOW_FOCUS_LOST), 1);
        check_focused_window(windows[now]);
        CHECK(has_focus_flags(windows[now]));
        CHECK(!has_focus_flags(windows[!now]));
    }

    SDL_DestroyWindow(windows[1]);
    SDL_DestroyWindow(windows[0]);
    SDL_Quit();
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = real_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = real_realloc(memory, size);
    if (result && !memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    real_free(memory);
}

/* SDL_GetNumAllocations() only works if SDL was built for it */
static void count_allocations(void)
{
    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
}

/* Showing the surface doesn't use up memory, whether it works or not. */
static void test_update_leak(void)
{
    const SDL_Rect rects[2] = { { 0, 0, 10, 10 }, { 20, 20, 10, 10 } };
    SDL_Window *window;
    int i, allocations = 0;

    count_allocations();
    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_GetWindowSurface(window) != NULL);

    for (i = 0; i < 20; ++i) {
        if (i == 10) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK(SDL_UpdateWindowSurface(window));
        CHECK(SDL_UpdateWindowSurfaceRects(window, rects, 2));
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    CHECK_INT(num_posts, 40);

    for (i = 0; i < 20; ++i) {
        if (i == 10) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
        fail_post = true;
        CHECK(!SDL_UpdateWindowSurface(window));
        fail_post = false;
        fail_flush = true;
        CHECK(!SDL_UpdateWindowSurface(window));
        fail_flush = false;
        fail_get_buffers = true;
        CHECK(!SDL_UpdateWindowSurface(window));
        fail_get_buffers = false;
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* All of the areas that the application updates get on the screen, and nothing else has to. */
static void test_update_rects(void)
{
    const SDL_Rect rects[3] = { { 100, 120, 50, 40 }, { 30, 10, 200, 5 }, { 0, 0, 20, 20 } };
    const int num_pixels = 50 * 40 + 200 * 5 + 20 * 20;
    const SDL_Rect huge_rect = { 250, 200, SDL_MAX_SINT32, SDL_MAX_SINT32 };
    SDL_Window *window;
    SDL_Surface *surface;
    struct fake_buffer *buffer;
    int i, x, y, num_shown = 0;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    surface = SDL_GetWindowSurface(window);
    REQUIRE(surface != NULL);

    CHECK(SDL_FillSurfaceRect(surface, NULL, 0xFFFFFFFF));
    CHECK(SDL_UpdateWindowSurfaceRects(window, rects, 1));
    CHECK(SDL_UpdateWindowSurfaceRects(window, &rects[1], 2));

    buffer = last_window->buffers[0];
    for (y = 0; y < buffer->h; ++y) {
        for (x = 0; x < buffer->w; ++x) {
            const SDL_Point point = { x, y };
            const Uint32 pixel = ((const Uint32 *)(buffer->shown + y * buffer->stride))[x];

            if (pixel == 0xFFFFFFFF) {
                for (i = 0; i < 3 && !SDL_PointInRect(&point, &rects[i]); ++i) {
                }
                CHECK(i < 3);
                ++num_shown;
            }
        }
    }
    CHECK_INT(num_shown, num_pixels);

    /* From this point to the end of the window */
    num_shown = 0;
    memset(buffer->shown, 0, (size_t)buffer->h * buffer->stride);
    CHECK(SDL_UpdateWindowSurfaceRects(window, &huge_rect, 1));
    for (y = huge_rect.y; y < buffer->h; ++y) {
        for (x = huge_rect.x; x < buffer->w; ++x) {
            num_shown += (((const Uint32 *)(buffer->shown + y * buffer->stride))[x] == 0xFFFFFFFF) ? 1 : 0;
        }
    }
    CHECK_INT(num_shown, 70 * 40);

    CHECK(SDL_UpdateWindowSurface(window));
    CHECK(memcmp(buffer->shown, buffer->pixels, (size_t)buffer->h * buffer->stride) == 0);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Neither do windows and their surfaces. */
static void test_window_leak(void)
{
    SDL_Window *window;
    int i, allocations = 0;

    count_allocations();
    init_video();
    for (i = 0; i < 20; ++i) {
        if (i == 10) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
        window = SDL_CreateWindow("test", 320, 240, 0);
        REQUIRE(window != NULL);
        fail_get_buffers = true;
        CHECK(SDL_GetWindowSurface(window) == NULL);
        fail_get_buffers = false;
        fail_get_stride = true;
        CHECK(SDL_GetWindowSurface(window) == NULL);
        fail_get_stride = false;
        check_window_surface(window, 320, 240);
        SDL_DestroyWindow(window);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    SDL_Quit();
}

/* A display can list modes that are the same for SDL, and only the first one is used. */
static void test_mode_leak(void)
{
    int i, allocations = 0;

    count_allocations();
    repeat_mode = true;
    for (i = 0; i < 6; ++i) {
        SDL_DisplayMode **modes;
        int num_modes = 0;

        init_video();
        modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &num_modes);
        CHECK_INT(num_modes, 2);
        SDL_free(modes);
        SDL_Quit();
        if (i == 2) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
}

static void press_key(int sym, int cap, bool down)
{
    struct fake_event *event = &queued_events[num_queued_events++];

    REQUIRE(num_queued_events <= (int)SDL_arraysize(queued_events));
    event->type = SCREEN_EVENT_KEYBOARD;
    event->flags = KEY_SYM_VALID | KEY_CAP_VALID | (down ? KEY_DOWN : 0);
    event->sym = sym;
    event->cap = cap;
}

/* Presses and releases a key, checks the events for it, and returns its raw code. */
static int check_key(int sym, int cap, SDL_Scancode scancode, const char *text)
{
    SDL_Event events[8];
    int i, count, raw = -1, num_down = 0, num_up = 0, num_text = 0;

    press_key(sym, cap, true);
    press_key(sym, cap, false);
    SDL_PumpEvents();
    count = SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT);
    for (i = 0; i < count; ++i) {
        switch (events[i].type) {
        case SDL_EVENT_KEY_DOWN:
            ++num_down;
            CHECK_INT(events[i].key.scancode, scancode);
            raw = events[i].key.raw;
            break;
        case SDL_EVENT_KEY_UP:
            ++num_up;
            CHECK_INT(events[i].key.scancode, scancode);
            CHECK_INT(events[i].key.raw, raw);
            break;
        case SDL_EVENT_TEXT_INPUT:
            ++num_text;
            CHECK(text && SDL_strcmp(events[i].text.text, text) == 0);
            break;
        default:
            break;
        }
    }
    CHECK_INT(num_down, 1);
    CHECK_INT(num_up, 1);
    CHECK_INT(num_text, text ? 1 : 0);
    return raw;
}

/* The raw code tells the keys apart, and doesn't depend on whether the key is pressed. */
static void test_key_events(void)
{
    SDL_Window *window;

    init_video();
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    SDL_PumpEvents();
    CHECK(SDL_StartTextInput(window));

    CHECK_INT(check_key(KEYCODE_A, KEYCODE_A, SDL_SCANCODE_A, "a"), KEYCODE_A);
    CHECK_INT(check_key(KEYCODE_B, KEYCODE_B, SDL_SCANCODE_B, "b"), KEYCODE_B);
    CHECK_INT(check_key(KEYCODE_SPACE, KEYCODE_SPACE, SDL_SCANCODE_SPACE, " "), KEYCODE_SPACE);

    /* These have no text */
    CHECK_INT(check_key(KEYCODE_UP, KEYCODE_UP, SDL_SCANCODE_UP, NULL), KEYCODE_UP);
    CHECK_INT(check_key(KEYCODE_F1, KEYCODE_F1, SDL_SCANCODE_F1, NULL), KEYCODE_F1);
    CHECK_INT(check_key(KEYCODE_LEFT_SHIFT, KEYCODE_LEFT_SHIFT, SDL_SCANCODE_LSHIFT, NULL), KEYCODE_LEFT_SHIFT);
    CHECK_INT(check_key(KEYCODE_MUTE, KEYCODE_MUTE, SDL_SCANCODE_MUTE, NULL), KEYCODE_MUTE);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "resize_window", test_resize_window },
    { "failed_resize", test_failed_resize },
    { "fullscreen_window", test_fullscreen_window },
    { "failed_fullscreen", test_failed_fullscreen },
    { "focus_changes", test_focus_changes },
    { "focus_of_new_window", test_focus_of_new_window },
    { "focus_between_windows", test_focus_between_windows },
    { "update_leak", test_update_leak },
    { "update_rects", test_update_rects },
    { "window_leak", test_window_leak },
    { "key_events", test_key_events },
    { "mode_leak", test_mode_leak },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
