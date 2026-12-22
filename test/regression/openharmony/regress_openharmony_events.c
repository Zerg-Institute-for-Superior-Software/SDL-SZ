/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The input events of OpenHarmony, with a fake XComponent and a window of the dummy driver. */

#include "SDL_internal.h"

#define SDL_VIDEO_DRIVER_OPENHARMONY 1

#include "../../../src/video/openharmony/SDL_openharmonyevents.c"

#include "../regression.h"

SDL_Window *OPENHARMONY_Window; /* SDL_openharmonywindow.c sets this while there is a window */

static OH_NativeXComponent_TouchEvent touch;

int32_t OH_NativeXComponent_GetTouchEvent(OH_NativeXComponent *component, const void *window, OH_NativeXComponent_TouchEvent *event)
{
    *event = touch;
    return OH_NATIVEXCOMPONENT_RESULT_SUCCESS;
}

int32_t OH_NativeXComponent_GetTouchPointToolType(OH_NativeXComponent *component, uint32_t point, OH_NativeXComponent_TouchPointToolType *type)
{
    *type = OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER;
    return OH_NATIVEXCOMPONENT_RESULT_SUCCESS;
}

int32_t OH_NativeXComponent_GetMouseEvent(OH_NativeXComponent *component, const void *window, OH_NativeXComponent_MouseEvent *event)
{
    return OH_NATIVEXCOMPONENT_RESULT_FAILED;
}

int32_t OH_NativeXComponent_GetKeyEvent(OH_NativeXComponent *component, OH_NativeXComponent_KeyEvent **event)
{
    return OH_NATIVEXCOMPONENT_RESULT_FAILED;
}

int32_t OH_NativeXComponent_GetKeyEventAction(OH_NativeXComponent_KeyEvent *event, OH_NativeXComponent_KeyAction *action)
{
    return OH_NATIVEXCOMPONENT_RESULT_FAILED;
}

int32_t OH_NativeXComponent_GetKeyEventCode(OH_NativeXComponent_KeyEvent *event, OH_NativeXComponent_KeyCode *code)
{
    return OH_NATIVEXCOMPONENT_RESULT_FAILED;
}

int32_t OH_NativeXComponent_GetKeyEventTimestamp(OH_NativeXComponent_KeyEvent *event, int64_t *timestamp)
{
    return OH_NATIVEXCOMPONENT_RESULT_FAILED;
}

int32_t OH_ArkUI_UIInputEvent_GetSourceType(const ArkUI_UIInputEvent *event)
{
    return UI_INPUT_EVENT_SOURCE_TYPE_UNKNOWN;
}

int64_t OH_ArkUI_UIInputEvent_GetEventTime(const ArkUI_UIInputEvent *event)
{
    return 0;
}

double OH_ArkUI_AxisEvent_GetVerticalAxisValue(const ArkUI_UIInputEvent *event)
{
    return 0.0;
}

static void send_touch(OH_NativeXComponent_TouchEventType type, float x, float y)
{
    SDL_zero(touch);
    touch.id = 3;
    touch.x = x;
    touch.y = y;
    touch.type = type;
    touch.force = 1.0f;
    touch.deviceId = 7;
    touch.numPoints = 1;
    touch.touchPoints[0].id = 3;
    touch.touchPoints[0].x = x;
    touch.touchPoints[0].y = y;
    touch.touchPoints[0].type = type;
    SDL_OpenHarmonyDispatchTouchEvent(NULL, NULL);
}

static int count_finger_events(void)
{
    SDL_Event events[16];

    SDL_PumpEvents();
    return SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED);
}

/* The system sends touches for the XComponent of the application, which is there before and after the window. */
static void test_touch_without_window(void)
{
    SDL_Window *window;
    SDL_Event event;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    send_touch(OH_NATIVEXCOMPONENT_DOWN, 160.0f, 60.0f);
    send_touch(OH_NATIVEXCOMPONENT_UP, 160.0f, 60.0f);
    CHECK_INT(count_finger_events(), 0);

    window = SDL_CreateWindow("test", 640, 240, 0);
    REQUIRE(window != NULL);
    OPENHARMONY_Window = window;
    send_touch(OH_NATIVEXCOMPONENT_DOWN, 160.0f, 60.0f);
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED) == 1);
    CHECK_INT(event.type, SDL_EVENT_FINGER_DOWN);
    CHECK_INT(event.tfinger.windowID, SDL_GetWindowID(window));
    CHECK(event.tfinger.x == 0.25f);
    CHECK(event.tfinger.y == 0.25f);
    send_touch(OH_NATIVEXCOMPONENT_MOVE, 320.0f, 60.0f);
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED) == 1);
    CHECK_INT(event.type, SDL_EVENT_FINGER_MOTION);
    CHECK(event.tfinger.x == 0.5f);

    OPENHARMONY_Window = NULL;
    SDL_DestroyWindow(window);
    count_finger_events();
    send_touch(OH_NATIVEXCOMPONENT_MOVE, 480.0f, 60.0f);
    send_touch(OH_NATIVEXCOMPONENT_UP, 480.0f, 60.0f);
    CHECK_INT(count_finger_events(), 0);

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "touch_without_window", test_touch_without_window },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
