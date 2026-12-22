/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The message boxes of the Vita */

#include "SDL_internal.h"

#include "fakevita.h"
#include "../../../src/render/vitagxm/SDL_render_vita_gxm_tools.h"
#include "../../../src/video/vita/SDL_vitamessagebox.h"

#include "../regression.h"

#define ERROR_BUSY   ((int)SCE_COMMON_DIALOG_ERROR_BUSY)
#define ERROR_NO_GXM ((int)SCE_COMMON_DIALOG_ERROR_GXM_IS_UNINITIALIZED)

/* The button that the user presses, counted from 1 */
static int pressed_button;

/* The results of the next calls of sceMsgDialogInit() */
static int init_results[2];

static SceInt32 shown_type;
static bool dialog_open;
static int frames_left;

void sceMsgDialogParamInit(SceMsgDialogParam *param)
{
    SDL_zerop(param);
}

int sceMsgDialogInit(const SceMsgDialogParam *param)
{
    const int result = init_results[0];

    init_results[0] = init_results[1];
    if (result < 0) {
        return result;
    }

    CHECK_INT(param->mode, SCE_MSG_DIALOG_MODE_USER_MSG);
    shown_type = param->userMsgParam->buttonType;
    dialog_open = true;
    frames_left = 3;
    return 0;
}

SceCommonDialogStatus sceMsgDialogGetStatus(void)
{
    return !dialog_open ? SCE_COMMON_DIALOG_STATUS_NONE : (frames_left > 0) ? SCE_COMMON_DIALOG_STATUS_RUNNING : SCE_COMMON_DIALOG_STATUS_FINISHED;
}

int sceMsgDialogGetResult(SceMsgDialogResult *result)
{
    if (!dialog_open) {
        return (int)SCE_COMMON_DIALOG_ERROR_NOT_RUNNING;
    }
    result->buttonId = pressed_button;
    return 0;
}

int sceMsgDialogTerm(void)
{
    dialog_open = false;
    return 0;
}

/* The renderer has these. They need a GPU. */

static int num_init;
static int num_minimal_init;

void gxm_minimal_init_for_common_dialog(void)
{
    ++num_minimal_init;
}

void gxm_minimal_term_for_common_dialog(void)
{
    --num_minimal_init;
}

void gxm_init_for_common_dialog(void)
{
    ++num_init;
}

void gxm_swap_for_common_dialog(void)
{
    --frames_left;
}

void gxm_term_for_common_dialog(void)
{
    --num_init;
}

static bool show_message_box(int num_buttons, int *button_id)
{
    static const SDL_MessageBoxButtonData buttons[] = { { 0, 10, "Yes" }, { 0, 20, "No" }, { 0, 30, "Cancel" } };
    SDL_MessageBoxData data;

    SDL_zero(data);
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = num_buttons;
    data.buttons = num_buttons ? buttons : NULL;
    return VITA_ShowMessageBox(&data, button_id);
}

static void number_of_buttons(void)
{
    static const SceInt32 types[] = {
        SCE_MSG_DIALOG_BUTTON_TYPE_OK, /* there is no dialog without buttons */
        SCE_MSG_DIALOG_BUTTON_TYPE_OK,
        SCE_MSG_DIALOG_BUTTON_TYPE_YESNO,
        SCE_MSG_DIALOG_BUTTON_TYPE_3BUTTONS
    };
    int num_buttons;

    for (num_buttons = 0; num_buttons <= 3; ++num_buttons) {
        for (pressed_button = 1; pressed_button <= SDL_max(num_buttons, 1); ++pressed_button) {
            int button_id = 1234;

            printf("button %d of %d\n", pressed_button, num_buttons);
            CHECK(show_message_box(num_buttons, &button_id));
            CHECK_INT(shown_type, types[num_buttons]);
            CHECK_INT(button_id, num_buttons ? pressed_button * 10 : -1);
            CHECK(!dialog_open);
            CHECK_INT(num_init, 0);
            CHECK_INT(num_minimal_init, 0);
        }
    }
}

static void dialog_fails(void)
{
    static const struct
    {
        const char *name;
        int results[2];
        bool success;
    } tests[] = {
        { "GXM is initialized", { 0, 0 }, true },
        { "GXM isn't initialized", { ERROR_NO_GXM, 0 }, true },
        { "there is another dialog", { ERROR_BUSY, ERROR_BUSY }, false },
        { "there is another dialog and GXM isn't initialized", { ERROR_NO_GXM, ERROR_BUSY }, false }
    };
    int i;

    pressed_button = 1;
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        int button_id = 1234;

        printf("%s\n", tests[i].name);
        init_results[0] = tests[i].results[0];
        init_results[1] = tests[i].results[1];
        SDL_ClearError();
        CHECK_INT(show_message_box(1, &button_id), tests[i].success);
        CHECK_INT(button_id, tests[i].success ? 10 : 1234);
        CHECK_INT(*SDL_GetError() != '\0', !tests[i].success);
        CHECK(!dialog_open);
        CHECK_INT(num_init, 0);
        CHECK_INT(num_minimal_init, 0);
        num_init = num_minimal_init = 0;
    }
}

static const RegressionCase cases[] = {
    { "number_of_buttons", number_of_buttons },
    { "dialog_fails", dialog_fails },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
