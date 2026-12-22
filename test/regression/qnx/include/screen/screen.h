/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the QNX Screen library that SDL uses. The values of the constants are made up. */
#ifndef fake_screen_h_
#define fake_screen_h_

#include <stdint.h>

typedef struct fake_context *screen_context_t;
typedef struct fake_display *screen_display_t;
typedef struct fake_window *screen_window_t;
typedef struct fake_buffer *screen_buffer_t;
typedef struct fake_event *screen_event_t;
typedef struct fake_session *screen_session_t;

typedef struct
{
    uint32_t width;
    uint32_t height;
    uint32_t refresh;
    uint32_t interlaced;
    uint32_t aspect_ratio[2];
    uint32_t flags;
    uint32_t index;
    int format;
} screen_display_mode_t;

enum
{
    SCREEN_PROPERTY_ATTACHED, SCREEN_PROPERTY_BUFFERS, SCREEN_PROPERTY_BUFFER_COUNT,
    SCREEN_PROPERTY_BUTTONS, SCREEN_PROPERTY_CURSOR, SCREEN_PROPERTY_DISPLACEMENT,
    SCREEN_PROPERTY_DISPLAY, SCREEN_PROPERTY_DISPLAYS, SCREEN_PROPERTY_DISPLAY_COUNT,
    SCREEN_PROPERTY_FLAGS, SCREEN_PROPERTY_FOCUS, SCREEN_PROPERTY_FORMAT,
    SCREEN_PROPERTY_KEY_CAP, SCREEN_PROPERTY_MODE, SCREEN_PROPERTY_MODE_COUNT,
    SCREEN_PROPERTY_MOUSE_HORIZONTAL_WHEEL, SCREEN_PROPERTY_MOUSE_WHEEL,
    SCREEN_PROPERTY_POINTER, SCREEN_PROPERTY_POSITION, SCREEN_PROPERTY_SIZE,
    SCREEN_PROPERTY_SOURCE_SIZE, SCREEN_PROPERTY_STRIDE, SCREEN_PROPERTY_SYM,
    SCREEN_PROPERTY_TYPE, SCREEN_PROPERTY_USAGE, SCREEN_PROPERTY_VISIBLE,
    FAKE_SCREEN_PROPERTY_COUNT
};

enum
{
    SCREEN_EVENT_NONE, SCREEN_EVENT_KEYBOARD, SCREEN_EVENT_POINTER
};

enum
{
    SCREEN_FORMAT_BGRA8888 = 1, SCREEN_FORMAT_BGRX8888, SCREEN_FORMAT_NV12, SCREEN_FORMAT_P010,
    SCREEN_FORMAT_RGB565, SCREEN_FORMAT_RGB888, SCREEN_FORMAT_RGBA4444, SCREEN_FORMAT_RGBA5551,
    SCREEN_FORMAT_RGBA8888, SCREEN_FORMAT_RGBX4444, SCREEN_FORMAT_RGBX8888, SCREEN_FORMAT_UYVY,
    SCREEN_FORMAT_YUY2, SCREEN_FORMAT_YV12, SCREEN_FORMAT_YVYU
};

enum
{
    SCREEN_CURSOR_SHAPE_ARROW, SCREEN_CURSOR_SHAPE_CROSS, SCREEN_CURSOR_SHAPE_GRAB,
    SCREEN_CURSOR_SHAPE_GRABBING, SCREEN_CURSOR_SHAPE_HAND, SCREEN_CURSOR_SHAPE_IBEAM,
    SCREEN_CURSOR_SHAPE_MENU, SCREEN_CURSOR_SHAPE_MOVE, SCREEN_CURSOR_SHAPE_NONE,
    SCREEN_CURSOR_SHAPE_WAIT, SCREEN_CURSOR_SHAPE_ZOOM_IN, SCREEN_CURSOR_SHAPE_ZOOM_OUT
};

enum
{
    SCREEN_LEFT_MOUSE_BUTTON = 1 << 0,
    SCREEN_RIGHT_MOUSE_BUTTON = 1 << 1,
    SCREEN_MIDDLE_MOUSE_BUTTON = 1 << 2
};

enum
{
    SCREEN_USAGE_OPENGL_ES2 = 1 << 0,
    SCREEN_USAGE_OPENGL_ES3 = 1 << 1
};

enum
{
    SCREEN_DISPLAY_MODE_REFRESH_VALID = 1 << 0,
    SCREEN_DISPLAY_MODE_FORMAT_VALID = 1 << 1
};

#define SCREEN_DISPLAY_MODE_PREFERRED_INDEX (-1)

int screen_create_context(screen_context_t *context, int flags);
int screen_destroy_context(screen_context_t context);
int screen_flush_context(screen_context_t context, int flags);
int screen_get_context_property_iv(screen_context_t context, int property, int *value);
int screen_get_context_property_pv(screen_context_t context, int property, void **value);
int screen_get_display_property_iv(screen_display_t display, int property, int *value);
int screen_get_display_modes(screen_display_t display, int count, screen_display_mode_t *modes);
int screen_create_window(screen_window_t *window, screen_context_t context);
int screen_destroy_window(screen_window_t window);
int screen_set_window_property_iv(screen_window_t window, int property, const int *value);
int screen_get_window_property_iv(screen_window_t window, int property, int *value);
int screen_get_window_property_pv(screen_window_t window, int property, void **value);
int screen_create_window_buffers(screen_window_t window, int count);
int screen_destroy_window_buffers(screen_window_t window);
int screen_post_window(screen_window_t window, screen_buffer_t buffer, int count, const int *rects, int flags);
int screen_get_buffer_property_iv(screen_buffer_t buffer, int property, int *value);
int screen_get_buffer_property_pv(screen_buffer_t buffer, int property, void **value);
int screen_create_event(screen_event_t *event);
int screen_destroy_event(screen_event_t event);
int screen_get_event(screen_context_t context, screen_event_t event, uint64_t timeout);
int screen_get_event_property_iv(screen_event_t event, int property, int *value);
int screen_create_session_type(screen_session_t *session, screen_context_t context, int type);
int screen_destroy_session(screen_session_t session);
int screen_set_session_property_iv(screen_session_t session, int property, const int *value);

#endif /* fake_screen_h_ */
