/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The video driver of the PSP, with fake dialogs. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define SDL_VIDEO_DRIVER_PSP 1
#define PSP_bootstrap        DUMMY_bootstrap

#include "../../../src/video/psp/SDL_pspvideo.c"

#include "fake_psp.h"
#include "regression.h"

#ifdef SDL_INPUT_LINUXEV
/* This is in the same file as the dummy driver */
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

/* The other files of the driver */

bool PSP_EventInit(SDL_VideoDevice *_this)
{
    return true;
}

void PSP_EventQuit(SDL_VideoDevice *_this)
{
}

void PSP_PumpEvents(SDL_VideoDevice *_this)
{
}

bool PSP_GL_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    return false;
}

SDL_FunctionPointer PSP_GL_GetProcAddress(SDL_VideoDevice *_this, const char *proc)
{
    return NULL;
}

void PSP_GL_UnloadLibrary(SDL_VideoDevice *_this)
{
}

SDL_GLContext PSP_GL_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

bool PSP_GL_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    return false;
}

bool PSP_GL_SetSwapInterval(SDL_VideoDevice *_this, int interval)
{
    return false;
}

bool PSP_GL_GetSwapInterval(SDL_VideoDevice *_this, int *interval)
{
    return false;
}

bool PSP_GL_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    return false;
}

bool PSP_GL_DestroyContext(SDL_VideoDevice *_this, SDL_GLContext context)
{
    return false;
}

/* The dialogs */

static int dialog_state = PSP_UTILITY_DIALOG_NONE;
static int dialog_updates;
static int dialog_error = 0;
static pspUtilityMsgDialogParams *message_dialog;
static int message_options;
static pspUtilityMsgDialogPressed press_button;

int sceUtilityGetSystemParamInt(int id, int *value)
{
    *value = 1;
    return 0;
}

int sceUtilityMsgDialogInitStart(pspUtilityMsgDialogParams *params)
{
    CHECK_INT(dialog_state, PSP_UTILITY_DIALOG_NONE);
    CHECK_INT(params->base.size, sizeof(*params));
    CHECK_INT(params->mode, PSP_UTILITY_MSGDIALOG_MODE_TEXT);
    if (dialog_error) {
        return dialog_error;
    }
    message_dialog = params;
    message_options = params->options;
    dialog_state = PSP_UTILITY_DIALOG_INIT;
    dialog_updates = 0;
    return 0;
}

int sceUtilityMsgDialogGetStatus(void)
{
    const int result = dialog_state;

    if (dialog_state == PSP_UTILITY_DIALOG_INIT) {
        dialog_state = PSP_UTILITY_DIALOG_VISIBLE;
    } else if (dialog_state == PSP_UTILITY_DIALOG_FINISHED) {
        dialog_state = PSP_UTILITY_DIALOG_NONE;
    }
    return result;
}

void sceUtilityMsgDialogUpdate(int n)
{
    if (++dialog_updates == 3) {
        message_dialog->buttonPressed = press_button;
        dialog_state = PSP_UTILITY_DIALOG_QUIT;
    }
}

void sceUtilityMsgDialogShutdownStart(void)
{
    dialog_state = PSP_UTILITY_DIALOG_FINISHED;
}

/* This closes at once */
int sceUtilityOskInitStart(SceUtilityOskParams *params)
{
    return 0;
}

int sceUtilityOskGetStatus(void)
{
    return PSP_UTILITY_DIALOG_NONE;
}

int sceUtilityOskUpdate(int n)
{
    return 0;
}

int sceUtilityOskShutdownStart(void)
{
    return 0;
}

static const SDL_MessageBoxButtonData buttons[] = {
    { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 7, "First" },
    { 0, 8, "Second" },
    { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 9, "Third" }
};

static bool ShowMessageBox(int numbuttons, pspUtilityMsgDialogPressed button, int *buttonid)
{
    SDL_MessageBoxData data;

    SDL_zero(data);
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = numbuttons;
    data.buttons = (numbuttons > 0) ? buttons : NULL;
    press_button = button;
    *buttonid = 1234;
    return SDL_ShowMessageBox(&data, buttonid);
}

static void CheckMessageBoxes(void)
{
    int buttonid;

    CHECK(ShowMessageBox(1, PSP_UTILITY_MSGDIALOG_RESULT_YES, &buttonid));
    CHECK_INT(buttonid, 7);
    CHECK_INT(message_options & PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS, 0);
    CHECK(ShowMessageBox(2, PSP_UTILITY_MSGDIALOG_RESULT_YES, &buttonid));
    CHECK_INT(buttonid, 7);
    CHECK_INT(message_options & PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS, PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS);
    CHECK(ShowMessageBox(2, PSP_UTILITY_MSGDIALOG_RESULT_NO, &buttonid));
    CHECK_INT(buttonid, 8);

    /* The user can close these too, but there is no button that it could report */
    CHECK(ShowMessageBox(0, PSP_UTILITY_MSGDIALOG_RESULT_YES, &buttonid));
    CHECK_INT(buttonid, -1);
    CHECK_INT(message_options & PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS, 0);
    CHECK(ShowMessageBox(0, PSP_UTILITY_MSGDIALOG_RESULT_BACK, &buttonid));
    CHECK_INT(buttonid, -1);
    CHECK_INT(dialog_state, PSP_UTILITY_DIALOG_NONE);
}

static void message_box_buttons(void)
{
    REQUIRE(FakePSP_Init());
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "psp", SDL_HINT_OVERRIDE);
    CheckMessageBoxes();
    CHECK_INT(fake_psp_gu_contexts, 0);
    SDL_Quit();
}

/* The GU and its buffers are only used while a message box is visible */
static void message_box_errors(void)
{
    size_t memory;
    int buttonid;

    REQUIRE(FakePSP_Init());
    memory = vmemavail();
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "psp", SDL_HINT_OVERRIDE);

    /* Too many buttons */
    CHECK(!ShowMessageBox(3, PSP_UTILITY_MSGDIALOG_RESULT_YES, &buttonid));
    CHECK_INT(fake_psp_gu_contexts, 0);
    CHECK_INT(vmemavail(), memory);

    dialog_error = -1;
    CHECK(!ShowMessageBox(1, PSP_UTILITY_MSGDIALOG_RESULT_YES, &buttonid));
    dialog_error = 0;
    CHECK_INT(fake_psp_gu_contexts, 0);
    CHECK_INT(vmemavail(), memory);

    CheckMessageBoxes();
    CHECK_INT(fake_psp_gu_contexts, 0);
    CHECK_INT(vmemavail(), memory);
    SDL_Quit();
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = real_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_realloc(void *old_memory, size_t size)
{
    void *memory = real_realloc(old_memory, size);
    if (memory && !old_memory) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return memory;
}

static void SDLCALL counting_free(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&allocations, -1);
    }
    real_free(memory);
}

static void windows_free_memory(void)
{
    int before[3];
    int i;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    /* Some memory might only be allocated once */
    for (i = 0; i < (int)SDL_arraysize(before); ++i) {
        SDL_Window *window;

        before[i] = SDL_GetAtomicInt(&allocations);
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "psp", SDL_HINT_OVERRIDE);
        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        window = SDL_CreateWindow("", 480, 272, 0);
        REQUIRE(window != NULL);
        CHECK(SDL_GetKeyboardFocus() == window);

        /* The renderer of the window has already set up the GU */
        CheckMessageBoxes();
        CHECK_INT(fake_psp_gu_contexts, 0);

        SDL_DestroyWindow(window);
        SDL_Quit();
    }
    CHECK_INT(SDL_GetAtomicInt(&allocations), before[2]);
    CHECK_INT(before[2], before[1]);

    CHECK(SDL_SetMemoryFunctions(real_malloc, real_calloc, real_realloc, real_free));
}

static const RegressionCase cases[] = {
    { "message_box_buttons", message_box_buttons },
    { "message_box_errors", message_box_errors },
    { "windows_free_memory", windows_free_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
