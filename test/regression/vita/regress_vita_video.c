/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vita video driver. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include "fakevita.h"

#include "../../../src/video/SDL_sysvideo.h"

#include "../regression.h"

VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };

/* The system */

int sceKernelPowerTick(int type)
{
    return 0;
}

int sceSysmoduleLoadModule(int id)
{
    return 0;
}

/* The touch screen and the touch pad on the back */

#define PANEL_W 1920
#define PANEL_H 1088

static SceTouchData touches[SCE_TOUCH_PORT_MAX_NUM];

int sceTouchSetSamplingState(SceUInt32 port, SceTouchSamplingState state)
{
    return 0;
}

int sceTouchEnableTouchForce(SceUInt32 port)
{
    return 0;
}

int sceTouchDisableTouchForce(SceUInt32 port)
{
    return 0;
}

int sceTouchGetPanelInfo(SceUInt32 port, SceTouchPanelInfo *info)
{
    info->minAaX = 0;
    info->minAaY = 0;
    info->maxAaX = PANEL_W;
    info->maxAaY = PANEL_H;
    info->minForce = 0;
    info->maxForce = 128;
    return 0;
}

int sceTouchPeek(SceUInt32 port, SceTouchData *data, SceUInt32 count)
{
    *data = touches[port];
    return 1;
}

/* A keyboard, and no mouse */

#define KEYBOARD_HANDLE 7

static bool has_keyboard;
static SceHidKeyboardReport queued_report;
static bool has_queued_report;

int sceHidKeyboardEnumerate(int *handles, int count)
{
    if (!has_keyboard) {
        return 0;
    }
    handles[0] = KEYBOARD_HANDLE;
    return 1;
}

int sceHidKeyboardRead(SceUInt32 handle, SceHidKeyboardReport *reports[], int num_reports)
{
    CHECK_INT(handle, KEYBOARD_HANDLE);
    if (!has_queued_report) {
        return 0;
    }
    has_queued_report = false;
    *(SceHidKeyboardReport *)reports = queued_report; /* This really is the address of an array of reports */
    return 1;
}

int sceHidMouseEnumerate(int *handles, int count)
{
    return 0;
}

int sceHidMouseRead(SceUInt32 handle, SceHidMouseReport *reports[], int num_reports)
{
    return -1;
}

/* The dialog to enter text */

static SceCommonDialogStatus dialog_status = SCE_COMMON_DIALOG_STATUS_NONE;

void sceImeDialogParamInit(SceImeDialogParam *param)
{
    SDL_zerop(param);
}

int sceImeDialogInit(const SceImeDialogParam *param)
{
    CHECK_INT(dialog_status, SCE_COMMON_DIALOG_STATUS_NONE);
    dialog_status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    return 0;
}

SceCommonDialogStatus sceImeDialogGetStatus(void)
{
    return dialog_status;
}

int sceImeDialogGetResult(SceImeDialogResult *result)
{
    result->button = SCE_IME_DIALOG_BUTTON_ENTER;
    return 0;
}

int sceImeDialogTerm(void)
{
    dialog_status = SCE_COMMON_DIALOG_STATUS_NONE;
    return 0;
}

static void init_video(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "vita", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

static SDL_Window *create_window(void)
{
    SDL_Window *window = SDL_CreateWindow("", 960, 544, 0);

    REQUIRE(window != NULL);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return window;
}

/* Sends a report with these keys, and expects key events like "+A -B" */
static void check_keys(SDL_Scancode key0, SDL_Scancode key1, SDL_Scancode key2, const char *expected)
{
    char events[128] = "";
    SDL_Event event;

    SDL_zero(queued_report);
    queued_report.keycodes[0] = (unsigned char)key0;
    queued_report.keycodes[1] = (unsigned char)key1;
    queued_report.keycodes[2] = (unsigned char)key2;
    has_queued_report = true;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            SDL_strlcat(events, events[0] ? " " : "", sizeof(events));
            SDL_strlcat(events, event.key.down ? "+" : "-", sizeof(events));
            SDL_strlcat(events, SDL_GetScancodeName(event.key.scancode), sizeof(events));
        }
    }
    CHECK(!has_queued_report);
    printf("keys %s %s %s: \"%s\", expected \"%s\"\n", SDL_GetScancodeName(key0), SDL_GetScancodeName(key1), SDL_GetScancodeName(key2), events, expected);
    CHECK(SDL_strcmp(events, expected) == 0);
}

static void check_touch(SDL_Window *window)
{
    SDL_Event event;

    touches[SCE_TOUCH_PORT_FRONT].reportNum = 1;
    touches[SCE_TOUCH_PORT_FRONT].report[0].id = 5;
    touches[SCE_TOUCH_PORT_FRONT].report[0].x = PANEL_W / 2;
    touches[SCE_TOUCH_PORT_FRONT].report[0].y = PANEL_H / 2;
    SDL_PumpEvents();
    CHECK(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_DOWN) == 1 && event.tfinger.windowID == SDL_GetWindowID(window));
    touches[SCE_TOUCH_PORT_FRONT].reportNum = 0;
    SDL_PumpEvents();
    CHECK(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_UP, SDL_EVENT_FINGER_UP) == 1);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

/* There can only be one window. The attempt to create another one must not break it. */
static void second_window(void)
{
    SDL_Window *window;
    int i;

    has_keyboard = true;
    init_video();
    window = create_window();
    check_keys(SDL_SCANCODE_A, 0, 0, "+A");
    check_keys(0, 0, 0, "-A");
    check_touch(window);

    for (i = 0; i < 2; ++i) {
        printf("another window\n");
        CHECK(SDL_CreateWindow("", 960, 544, 0) == NULL);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        CHECK(SDL_GetKeyboardFocus() == window);
        check_keys(SDL_SCANCODE_A, 0, 0, "+A");
        check_keys(0, 0, 0, "-A");
        check_touch(window);
    }

    printf("a new window after the first one\n");
    SDL_DestroyWindow(window);
    window = create_window();
    check_keys(SDL_SCANCODE_A, 0, 0, "+A");
    check_keys(0, 0, 0, "-A");
    check_touch(window);

    SDL_Quit();
}

/* The report has the keys that are down, without gaps */
static void held_keys(void)
{
    has_keyboard = true;
    init_video();
    create_window();

    check_keys(SDL_SCANCODE_A, 0, 0, "+A");
    check_keys(SDL_SCANCODE_A, SDL_SCANCODE_B, 0, "+B");
    check_keys(SDL_SCANCODE_A, SDL_SCANCODE_B, SDL_SCANCODE_C, "+C");
    check_keys(SDL_SCANCODE_A, SDL_SCANCODE_B, SDL_SCANCODE_C, "");
    check_keys(SDL_SCANCODE_B, SDL_SCANCODE_C, 0, "-A");
    check_keys(SDL_SCANCODE_C, SDL_SCANCODE_D, 0, "-B +D");
    check_keys(SDL_SCANCODE_D, SDL_SCANCODE_C, 0, "");
    check_keys(SDL_SCANCODE_E, SDL_SCANCODE_F, SDL_SCANCODE_D, "-C +E +F");
    check_keys(0, 0, 0, "-E -F -D");

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "held_keys", held_keys },
    { "second_window", second_window },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
