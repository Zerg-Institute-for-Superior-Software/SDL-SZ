/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Emscripten's header that the tests need */

#ifndef fake_emscripten_html5_h_
#define fake_emscripten_html5_h_

#include <stdbool.h>

typedef int EMSCRIPTEN_RESULT;

#define EMSCRIPTEN_RESULT_SUCCESS       0
#define EMSCRIPTEN_RESULT_DEFERRED      1
#define EMSCRIPTEN_RESULT_NOT_SUPPORTED -1

/* The times are infinite if they are unknown or don't apply, and the level is between 0 and 1 */
typedef struct EmscriptenBatteryEvent
{
    double chargingTime;
    double dischargingTime;
    double level;
    bool charging;
} EmscriptenBatteryEvent;

EMSCRIPTEN_RESULT emscripten_get_battery_status(EmscriptenBatteryEvent *batteryState);

#define EM_BOOL bool

#define EMSCRIPTEN_EVENT_DEVICEMOTION 17

typedef struct EmscriptenDeviceMotionEvent
{
    double accelerationX;
    double accelerationY;
    double accelerationZ;
    double accelerationIncludingGravityX;
    double accelerationIncludingGravityY;
    double accelerationIncludingGravityZ;
    double rotationRateAlpha;
    double rotationRateBeta;
    double rotationRateGamma;
} EmscriptenDeviceMotionEvent;

typedef bool (*em_devicemotion_callback_func)(int eventType, const EmscriptenDeviceMotionEvent *deviceMotionEvent, void *userData);

EMSCRIPTEN_RESULT emscripten_set_devicemotion_callback(void *userData, bool useCapture, em_devicemotion_callback_func callback);

#define EMSCRIPTEN_FULLSCREEN_SCALE_STRETCH        1
#define EMSCRIPTEN_FULLSCREEN_SCALE_ASPECT         2
#define EMSCRIPTEN_FULLSCREEN_CANVAS_SCALE_NONE    0
#define EMSCRIPTEN_FULLSCREEN_CANVAS_SCALE_STDDEF  1
#define EMSCRIPTEN_FULLSCREEN_CANVAS_SCALE_HIDEF   2
#define EMSCRIPTEN_FULLSCREEN_FILTERING_DEFAULT    0

typedef struct EmscriptenFullscreenChangeEvent
{
    bool isFullscreen;
} EmscriptenFullscreenChangeEvent;

typedef bool (*em_canvasresized_callback_func)(int eventType, const void *reserved, void *userData);

typedef struct EmscriptenFullscreenStrategy
{
    int scaleMode;
    int canvasResolutionScaleMode;
    int filteringMode;
    em_canvasresized_callback_func canvasResizedCallback;
    void *canvasResizedCallbackUserData;
} EmscriptenFullscreenStrategy;

EMSCRIPTEN_RESULT emscripten_get_fullscreen_status(EmscriptenFullscreenChangeEvent *fullscreenStatus);
EMSCRIPTEN_RESULT emscripten_request_fullscreen_strategy(const char *target, bool deferUntilInEventHandler, const EmscriptenFullscreenStrategy *fullscreenStrategy);
EMSCRIPTEN_RESULT emscripten_exit_fullscreen(void);

double emscripten_get_device_pixel_ratio(void);
EMSCRIPTEN_RESULT emscripten_get_screen_size(int *width, int *height);
EMSCRIPTEN_RESULT emscripten_set_canvas_element_size(const char *target, int width, int height);
EMSCRIPTEN_RESULT emscripten_get_element_css_size(const char *target, double *width, double *height);
EMSCRIPTEN_RESULT emscripten_set_element_css_size(const char *target, double width, double height);

#endif /* fake_emscripten_html5_h_ */
