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
    int unused;
};

struct fake_buffer
{
    int serial; /* Different for every buffer, unlike the address */
    int w, h;
    int stride;
    Uint8 *pixels;
};

struct fake_window
{
    int size[2];
    int position[2];
    int num_buffers;
    struct fake_buffer *buffers[2];
};

static struct fake_display the_display;
static struct fake_window *last_window;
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
    return 0;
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
        *value = 2;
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
    if (count != 2) {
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
    return 0;
}

int screen_create_window(screen_window_t *window, screen_context_t context)
{
    *window = (screen_window_t)calloc(1, sizeof(**window));
    last_window = *window;
    return *window ? 0 : -1;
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
        *value = 1;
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
        REQUIRE(buffer->pixels != NULL);
        window->buffers[window->num_buffers++] = buffer;
    }
    return 0;
}

int screen_destroy_window_buffers(screen_window_t window)
{
    while (window->num_buffers > 0) {
        struct fake_buffer *buffer = window->buffers[--window->num_buffers];
        free(buffer->pixels);
        free(buffer);
    }
    return 0;
}

int screen_post_window(screen_window_t window, screen_buffer_t buffer, int count, const int *rects, int flags)
{
    ++num_posts;
    return 0;
}

int screen_get_buffer_property_iv(screen_buffer_t buffer, int property, int *value)
{
    if (property != SCREEN_PROPERTY_STRIDE) {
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
    return 0;
}

int screen_get_event_property_iv(screen_event_t event, int property, int *value)
{
    if (property != SCREEN_PROPERTY_TYPE) {
        return -1;
    }
    *value = SCREEN_EVENT_NONE;
    return 0;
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

static const RegressionCase cases[] = {
    { "resize_window", test_resize_window },
    { "failed_resize", test_failed_resize },
    { "fullscreen_window", test_fullscreen_window },
    { "failed_fullscreen", test_failed_fullscreen },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
