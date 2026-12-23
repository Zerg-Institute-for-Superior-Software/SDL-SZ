/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The video driver for web pages, which takes the place of the dummy driver */

#include "SDL_internal.h"

#undef SDL_VIDEO_WEBGPU

#include "video/emscripten/SDL_emscriptenvideo.c"

#include "../regression.h"

VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };

/* Parts of the driver and of Emscripten that the tests don't use */

void Emscripten_RegisterGlobalEventHandlers(SDL_VideoDevice *device) { }
void Emscripten_UnregisterGlobalEventHandlers(SDL_VideoDevice *device) { }
void Emscripten_RegisterEventHandlers(SDL_WindowData *data) { }
void Emscripten_UnregisterEventHandlers(SDL_WindowData *data) { }
EM_BOOL Emscripten_HandleCanvasResize(int eventType, const void *reserved, void *userData) { return false; }
void Emscripten_InitMouse(void) { }
void Emscripten_QuitMouse(void) { }
bool Emscripten_CreateWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window, SDL_PixelFormat *format, void **pixels, int *pitch) { return false; }
bool Emscripten_UpdateWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window, const SDL_Rect *rects, int numrects) { return false; }
void Emscripten_DestroyWindowFramebuffer(SDL_VideoDevice *_this, SDL_Window *window) { }
bool Emscripten_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path) { return false; }
void Emscripten_GLES_UnloadLibrary(SDL_VideoDevice *_this) { }
SDL_FunctionPointer Emscripten_GLES_GetProcAddress(SDL_VideoDevice *_this, const char *proc) { return NULL; }
bool Emscripten_GLES_SetSwapInterval(SDL_VideoDevice *_this, int interval) { return false; }
bool Emscripten_GLES_GetSwapInterval(SDL_VideoDevice *_this, int *interval) { return false; }
SDL_GLContext Emscripten_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window) { return NULL; }
bool Emscripten_GLES_DestroyContext(SDL_VideoDevice *_this, SDL_GLContext context) { return false; }
bool Emscripten_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window) { return false; }
bool Emscripten_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context) { return false; }
void emscripten_set_window_title(const char *title) { }
double emscripten_get_device_pixel_ratio(void) { return 1.0; }
EMSCRIPTEN_RESULT emscripten_set_element_css_size(const char *target, double width, double height) { return EMSCRIPTEN_RESULT_NOT_SUPPORTED; }

/* The canvas gets the size of the screen in fullscreen mode, and its old size afterwards */

#define SCREEN_W 1920
#define SCREEN_H 1080

static int canvas_w, canvas_h;
static int windowed_canvas_w, windowed_canvas_h;
static bool canvas_is_fullscreen;

EMSCRIPTEN_RESULT emscripten_get_screen_size(int *width, int *height)
{
    *width = SCREEN_W;
    *height = SCREEN_H;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_set_canvas_element_size(const char *target, int width, int height)
{
    canvas_w = width;
    canvas_h = height;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_get_element_css_size(const char *target, double *width, double *height)
{
    *width = canvas_w;
    *height = canvas_h;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_get_fullscreen_status(EmscriptenFullscreenChangeEvent *fullscreenStatus)
{
    fullscreenStatus->isFullscreen = canvas_is_fullscreen;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_request_fullscreen_strategy(const char *target, bool deferUntilInEventHandler, const EmscriptenFullscreenStrategy *fullscreenStrategy)
{
    windowed_canvas_w = canvas_w;
    windowed_canvas_h = canvas_h;
    canvas_w = SCREEN_W;
    canvas_h = SCREEN_H;
    canvas_is_fullscreen = true;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

EMSCRIPTEN_RESULT emscripten_exit_fullscreen(void)
{
    canvas_w = windowed_canvas_w;
    canvas_h = windowed_canvas_h;
    canvas_is_fullscreen = false;
    return EMSCRIPTEN_RESULT_SUCCESS;
}

static int asyncify;
static int pressed_button;
static int num_alerts;
static int num_dialogs;

int emscripten_has_asyncify(void)
{
    return asyncify;
}

void emscripten_sleep(unsigned int ms)
{
}

int fake_em_asm(const char *code, ...)
{
    if (SDL_strstr(code, "alert(")) {
        ++num_alerts;
    } else if (SDL_strstr(code, "showModal()")) {
        ++num_dialogs;
    } else if (SDL_strstr(code, "createElement(\"button\")")) {
        return 1;
    } else if (SDL_strstr(code, "dialog.returnValue")) {
        return pressed_button;
    }
    return 0; /* This also says that the dialog has been closed */
}

static int show_message_box(int numbuttons, int initial_id)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 5, "Yes" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 7, "No" },
    };
    SDL_MessageBoxData data;
    int id = initial_id;

    SDL_zero(data);
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = numbuttons;
    data.buttons = buttons;
    CHECK(SDL_ShowMessageBox(&data, &id));
    return id;
}

static void messagebox_button_id(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "emscripten", SDL_HINT_OVERRIDE);

    printf("dialog\n");
    asyncify = 1;
    pressed_button = 5;
    CHECK_INT(show_message_box(2, 1234), 5);
    pressed_button = 7;
    CHECK_INT(show_message_box(2, 1234), 7);
    CHECK_INT(num_dialogs, 2);
    CHECK_INT(num_alerts, 0);

    /* alert() has only one button, and doesn't tell how it was closed */
    printf("alert\n");
    asyncify = 0;
    CHECK_INT(show_message_box(2, 1234), -1);
    CHECK_INT(show_message_box(2, 7), -1);
    CHECK_INT(show_message_box(0, 1234), -1);
    CHECK_INT(show_message_box(1, 1234), 5);
    CHECK_INT(num_dialogs, 2);
    CHECK_INT(num_alerts, 4);

    CHECK(SDL_ShowSimpleMessageBox(0, "Title", "Message", NULL));
    CHECK_INT(num_alerts, 5);

    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

static void set_fullscreen(SDL_Window *window, bool fullscreen)
{
    CHECK(SDL_SetWindowFullscreen(window, fullscreen));
    CHECK(((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0) == fullscreen);
    /* The event handler for the end of the change does this */
    window->internal->fullscreen_change_in_progress = false;
}

static void check_size(SDL_Window *window, int expected_w, int expected_h)
{
    int w = 0, h = 0;

    CHECK(SDL_GetWindowSize(window, &w, &h));
    CHECK_INT(w, expected_w);
    CHECK_INT(h, expected_h);
    CHECK_INT(canvas_w, expected_w);
    CHECK_INT(canvas_h, expected_h);
}

static void resize_while_fullscreen(void)
{
    SDL_Window *window;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "emscripten", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("Title", 320, 240, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);
    check_size(window, 320, 240);
    CHECK(SDL_SetWindowSize(window, 500, 400));
    check_size(window, 500, 400);

    set_fullscreen(window, true);
    check_size(window, SCREEN_W, SCREEN_H);
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_EVENT_WINDOW_RESIZED);

    printf("resize\n");
    CHECK(SDL_SetWindowSize(window, 400, 300));
    check_size(window, SCREEN_W, SCREEN_H);

    /* This sets the size of the window again */
    printf("minimum size\n");
    CHECK(SDL_SetWindowMinimumSize(window, 100, 100));
    check_size(window, SCREEN_W, SCREEN_H);
    SDL_PumpEvents();
    CHECK(!SDL_HasEvent(SDL_EVENT_WINDOW_RESIZED));

    /* The size that had no effect must not be used later */
    printf("windowed\n");
    CHECK(SDL_SetWindowSize(window, 400, 300));
    set_fullscreen(window, false);
    CHECK(SDL_SetWindowMinimumSize(window, 200, 200));
    check_size(window, 500, 400);
    CHECK(SDL_SetWindowSize(window, 400, 300));
    check_size(window, 400, 300);

    SDL_DestroyWindow(window);
    SDL_Quit();
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

static const RegressionCase cases[] = {
    { "messagebox_button_id", messagebox_button_id },
    { "resize_while_fullscreen", resize_while_fullscreen },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
