/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of OpenHarmony's XComponent API that SDL's event code uses. The values of the key codes are made up. */
#ifndef fake_native_interface_xcomponent_h_
#define fake_native_interface_xcomponent_h_

#include <stdint.h>

enum
{
    OH_NATIVEXCOMPONENT_RESULT_SUCCESS = 0,
    OH_NATIVEXCOMPONENT_RESULT_FAILED = -1,
    OH_MAX_TOUCH_POINTS_NUMBER = 10
};

typedef struct OH_NativeXComponent OH_NativeXComponent;
typedef struct OH_NativeXComponent_KeyEvent OH_NativeXComponent_KeyEvent;
typedef struct ArkUI_UIInputEvent ArkUI_UIInputEvent;

typedef enum
{
    OH_NATIVEXCOMPONENT_DOWN,
    OH_NATIVEXCOMPONENT_UP,
    OH_NATIVEXCOMPONENT_MOVE,
    OH_NATIVEXCOMPONENT_CANCEL,
    OH_NATIVEXCOMPONENT_UNKNOWN
} OH_NativeXComponent_TouchEventType;

typedef enum
{
    OH_NATIVEXCOMPONENT_TOOL_TYPE_UNKNOWN,
    OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER,
    OH_NATIVEXCOMPONENT_TOOL_TYPE_PEN
} OH_NativeXComponent_TouchPointToolType;

typedef struct
{
    int32_t id;
    float screenX;
    float screenY;
    float x;
    float y;
    OH_NativeXComponent_TouchEventType type;
    double size;
    float force;
    int64_t timeStamp;
    bool isPressed;
} OH_NativeXComponent_TouchPoint;

typedef struct
{
    int32_t id;
    float screenX;
    float screenY;
    float x;
    float y;
    OH_NativeXComponent_TouchEventType type;
    double size;
    float force;
    int64_t deviceId;
    int64_t timeStamp;
    OH_NativeXComponent_TouchPoint touchPoints[OH_MAX_TOUCH_POINTS_NUMBER];
    uint32_t numPoints;
} OH_NativeXComponent_TouchEvent;

typedef enum
{
    OH_NATIVEXCOMPONENT_MOUSE_NONE,
    OH_NATIVEXCOMPONENT_MOUSE_PRESS,
    OH_NATIVEXCOMPONENT_MOUSE_RELEASE,
    OH_NATIVEXCOMPONENT_MOUSE_MOVE
} OH_NativeXComponent_MouseEventAction;

typedef enum
{
    OH_NATIVEXCOMPONENT_NONE_BUTTON = 0,
    OH_NATIVEXCOMPONENT_LEFT_BUTTON = 0x01,
    OH_NATIVEXCOMPONENT_RIGHT_BUTTON = 0x02,
    OH_NATIVEXCOMPONENT_MIDDLE_BUTTON = 0x04,
    OH_NATIVEXCOMPONENT_BACK_BUTTON = 0x08,
    OH_NATIVEXCOMPONENT_FORWARD_BUTTON = 0x10
} OH_NativeXComponent_MouseEventButton;

typedef struct
{
    float x;
    float y;
    float screenX;
    float screenY;
    int64_t timestamp;
    OH_NativeXComponent_MouseEventAction action;
    OH_NativeXComponent_MouseEventButton button;
} OH_NativeXComponent_MouseEvent;

typedef enum
{
    OH_NATIVEXCOMPONENT_KEY_ACTION_UNKNOWN = -1,
    OH_NATIVEXCOMPONENT_KEY_ACTION_DOWN,
    OH_NATIVEXCOMPONENT_KEY_ACTION_UP
} OH_NativeXComponent_KeyAction;

typedef enum
{
    KEY_UNKNOWN, KEY_HOME, KEY_BACK, KEY_MEDIA_PLAY_PAUSE, KEY_MEDIA_STOP, KEY_MEDIA_NEXT,
    KEY_MEDIA_PREVIOUS, KEY_MEDIA_REWIND, KEY_MEDIA_FAST_FORWARD, KEY_VOLUME_UP,
    KEY_VOLUME_DOWN, KEY_POWER, KEY_VOLUME_MUTE, KEY_MUTE, KEY_0, KEY_1, KEY_2, KEY_3, KEY_4,
    KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_DPAD_UP, KEY_DPAD_DOWN, KEY_DPAD_LEFT,
    KEY_DPAD_RIGHT, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K,
    KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X,
    KEY_Y, KEY_Z, KEY_COMMA, KEY_PERIOD, KEY_ALT_LEFT, KEY_ALT_RIGHT, KEY_SHIFT_LEFT,
    KEY_SHIFT_RIGHT, KEY_TAB, KEY_SPACE, KEY_ENTER, KEY_DEL, KEY_GRAVE, KEY_MINUS, KEY_EQUALS,
    KEY_LEFT_BRACKET, KEY_RIGHT_BRACKET, KEY_BACKSLASH, KEY_SEMICOLON, KEY_APOSTROPHE,
    KEY_SLASH, KEY_AT, KEY_PLUS, KEY_MENU, KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_ESCAPE,
    KEY_CTRL_LEFT, KEY_CTRL_RIGHT, KEY_CAPS_LOCK, KEY_SCROLL_LOCK, KEY_META_LEFT,
    KEY_META_RIGHT, KEY_SYSRQ, KEY_MOVE_HOME, KEY_MOVE_END, KEY_INSERT, KEY_FORWARD,
    KEY_MEDIA_PLAY, KEY_MEDIA_PAUSE, KEY_MEDIA_EJECT, KEY_MEDIA_RECORD, KEY_F1, KEY_F2, KEY_F3,
    KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12, KEY_NUM_LOCK,
    KEY_NUMPAD_0, KEY_NUMPAD_1, KEY_NUMPAD_2, KEY_NUMPAD_3, KEY_NUMPAD_4, KEY_NUMPAD_5,
    KEY_NUMPAD_6, KEY_NUMPAD_7, KEY_NUMPAD_8, KEY_NUMPAD_9, KEY_NUMPAD_DIVIDE,
    KEY_NUMPAD_MULTIPLY, KEY_NUMPAD_SUBTRACT, KEY_NUMPAD_ADD, KEY_NUMPAD_DOT, KEY_NUMPAD_ENTER,
    KEY_NUMPAD_LEFT_PAREN, KEY_NUMPAD_RIGHT_PAREN, KEY_SLEEP, KEY_ZENKAKU_HANKAKU, KEY_KATAKANA,
    KEY_HIRAGANA, KEY_NUMPAD_PLUSMINUS, KEY_STOP, KEY_AGAIN, KEY_PROPS, KEY_UNDO, KEY_COPY,
    KEY_OPEN, KEY_PASTE, KEY_FIND, KEY_CUT, KEY_HELP, KEY_BOOKMARKS, KEY_NEXT, KEY_PLAYPAUSE,
    KEY_PREVIOUS, KEY_STOPCD, KEY_REFRESH, KEY_EXIT, KEY_NEW, KEY_REDO, KEY_CLOSE, KEY_PLAY,
    KEY_PRINT, KEY_CANCEL, KEY_SAVE, KEY_F13, KEY_F14, KEY_F15, KEY_F16, KEY_F17, KEY_F18,
    KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24
} OH_NativeXComponent_KeyCode;

typedef enum
{
    ARKUI_UIINPUTEVENT_TYPE_UNKNOWN,
    ARKUI_UIINPUTEVENT_TYPE_TOUCH,
    ARKUI_UIINPUTEVENT_TYPE_AXIS
} ArkUI_UIInputEvent_Type;

enum
{
    UI_INPUT_EVENT_SOURCE_TYPE_UNKNOWN,
    UI_INPUT_EVENT_SOURCE_TYPE_MOUSE
};

int32_t OH_NativeXComponent_GetTouchEvent(OH_NativeXComponent *component, const void *window, OH_NativeXComponent_TouchEvent *event);
int32_t OH_NativeXComponent_GetTouchPointToolType(OH_NativeXComponent *component, uint32_t point, OH_NativeXComponent_TouchPointToolType *type);
int32_t OH_NativeXComponent_GetMouseEvent(OH_NativeXComponent *component, const void *window, OH_NativeXComponent_MouseEvent *event);
int32_t OH_NativeXComponent_GetKeyEvent(OH_NativeXComponent *component, OH_NativeXComponent_KeyEvent **event);
int32_t OH_NativeXComponent_GetKeyEventAction(OH_NativeXComponent_KeyEvent *event, OH_NativeXComponent_KeyAction *action);
int32_t OH_NativeXComponent_GetKeyEventCode(OH_NativeXComponent_KeyEvent *event, OH_NativeXComponent_KeyCode *code);
int32_t OH_NativeXComponent_GetKeyEventTimestamp(OH_NativeXComponent_KeyEvent *event, int64_t *timestamp);
int32_t OH_ArkUI_UIInputEvent_GetSourceType(const ArkUI_UIInputEvent *event);
int64_t OH_ArkUI_UIInputEvent_GetEventTime(const ArkUI_UIInputEvent *event);
double OH_ArkUI_AxisEvent_GetVerticalAxisValue(const ArkUI_UIInputEvent *event);

#endif /* fake_native_interface_xcomponent_h_ */
