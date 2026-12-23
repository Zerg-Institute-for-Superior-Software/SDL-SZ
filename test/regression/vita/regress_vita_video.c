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

#ifdef SDL_VIDEO_VITA_PVR

/* The library to enter text. SDL starts with a text that has one character, and resets the text after every change. */

#define MAX_TEXT_LENGTH (SCE_IME_MAX_TEXT_LENGTH - 1)

static SceImeParam ime;

void sceImeParamInit(SceImeParam *param)
{
    SDL_zerop(param);
}

int sceImeOpen(SceImeParam *param)
{
    CHECK(!ime.handler);
    ime = *param;
    return 0;
}

int sceImeSetText(const SceWChar16 *text, SceUInt32 length)
{
    return 0;
}

int sceImeSetCaret(const SceImeCaret *caret)
{
    return 0;
}

int sceImeClose(void)
{
    SDL_zero(ime);
    return 0;
}

/* The user enters a text */
static void send_text(const SceWChar16 *text, int length)
{
    SceImeEventData event;

    REQUIRE(ime.handler != NULL);
    REQUIRE(1 + length <= (int)ime.maxTextLength);
    ime.inputTextBuffer[0] = ime.initialText[0];
    SDL_memcpy(&ime.inputTextBuffer[1], text, length * sizeof(*text));
    ime.inputTextBuffer[1 + length] = 0;

    SDL_zero(event);
    event.id = SCE_IME_EVENT_UPDATE_TEXT;
    event.param.text.caretIndex = 1 + length;
    ime.handler(ime.arg, &event);
}

#else

/* The dialog to enter text */

#define MAX_TEXT_LENGTH SCE_IME_DIALOG_MAX_TEXT_LENGTH

static SceImeDialogParam dialog;
static SceCommonDialogStatus dialog_status = SCE_COMMON_DIALOG_STATUS_NONE;

void sceImeDialogParamInit(SceImeDialogParam *param)
{
    SDL_zerop(param);
}

int sceImeDialogInit(const SceImeDialogParam *param)
{
    CHECK_INT(dialog_status, SCE_COMMON_DIALOG_STATUS_NONE);
    dialog = *param;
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

/* The user enters a text and confirms it */
static void send_text(const SceWChar16 *text, int length)
{
    REQUIRE(dialog_status == SCE_COMMON_DIALOG_STATUS_RUNNING);
    REQUIRE(length <= (int)dialog.maxTextLength);
    SDL_memcpy(dialog.inputTextBuffer, text, length * sizeof(*text));
    dialog.inputTextBuffer[length] = 0;
    dialog_status = SCE_COMMON_DIALOG_STATUS_FINISHED;
}

#endif /* SDL_VIDEO_VITA_PVR */

#if defined(SDL_VIDEO_VITA_PVR) || defined(SDL_VIDEO_VITA_PIB)

/* OpenGL ES, which these tests don't use */

bool VITA_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    return SDL_Unsupported();
}

SDL_GLContext VITA_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

bool VITA_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    return SDL_Unsupported();
}

bool VITA_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    return SDL_Unsupported();
}

#ifdef SDL_VIDEO_VITA_PIB

SDL_FunctionPointer VITA_GLES_GetProcAddress(SDL_VideoDevice *_this, const char *proc)
{
    return NULL;
}

void VITA_GLES_UnloadLibrary(SDL_VideoDevice *_this)
{
}

bool VITA_GLES_SetSwapInterval(SDL_VideoDevice *_this, int interval)
{
    return SDL_Unsupported();
}

bool VITA_GLES_GetSwapInterval(SDL_VideoDevice *_this, int *interval)
{
    return SDL_Unsupported();
}

bool VITA_GLES_DestroyContext(SDL_VideoDevice *_this, SDL_GLContext context)
{
    return SDL_Unsupported();
}

#endif /* SDL_VIDEO_VITA_PIB */

#endif /* SDL_VIDEO_VITA_PVR || SDL_VIDEO_VITA_PIB */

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

/* Returns whether the app gets this text from the system */
static bool enter_text(SDL_Window *window, const SceWChar16 *text, int length, const char *expected)
{
    bool result = false;
    SDL_Event event;

    CHECK(SDL_StartTextInput(window));
    send_text(text, length);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_TEXT_INPUT) {
            CHECK(!result);
            result = (SDL_strcmp(event.text.text, expected) == 0);
        }
    }
    CHECK(SDL_StopTextInput(window));
    return result;
}

/* The system has UTF-16 */
static void surrogate_pairs(void)
{
    static const Uint32 codepoints[] = {
        0x41, 0xE9, 0x7FF, 0x800, 0x20AC, 0xD7FF, 0xE000, 0xFFFD, /* one unit */
        0x10000, 0x103FF, 0x10400, 0x1F600, 0x20BB7, 0x3FFFF, 0x40000, 0xABCDE, 0xFFFFF, 0x100000, 0x10FFFF
    };
    SDL_Window *window;
    int i;

    init_video();
    window = create_window();

    for (i = 0; i < (int)SDL_arraysize(codepoints); ++i) {
        const Uint32 codepoint = codepoints[i];
        SceWChar16 text[4];
        char expected[8];
        char *end = expected;
        int length = 0;

        text[length++] = '<';
        if (codepoint < 0x10000) {
            text[length++] = (SceWChar16)codepoint;
        } else {
            text[length++] = (SceWChar16)(0xD800 | ((codepoint - 0x10000) >> 10));
            text[length++] = (SceWChar16)(0xDC00 | (codepoint & 0x3FF));
        }
        text[length++] = '>';

        *end++ = '<';
        end = SDL_UCS4ToUTF8(codepoint, end);
        *end++ = '>';
        *end = '\0';

        printf("U+%04X\n", (unsigned int)codepoint);
        CHECK(enter_text(window, text, length, expected));
    }

    SDL_Quit();
}

static void long_text(void)
{
    static const int lengths[] = { 1, 682, MAX_TEXT_LENGTH, MAX_TEXT_LENGTH - 1, 683, 1500 };
    static SceWChar16 text[MAX_TEXT_LENGTH];
    static char expected[MAX_TEXT_LENGTH * 3 + 1];
    SDL_Window *window;
    int i, j;

    init_video();
    window = create_window();

    for (i = 0; i < (int)SDL_arraysize(lengths); ++i) {
        char *end = expected;

        for (j = 0; j < lengths[i]; ++j) {
            const Uint32 codepoint = 0x3041 + j % 86; /* Hiragana, which have 3 bytes in UTF-8 */

            text[j] = (SceWChar16)codepoint;
            end = SDL_UCS4ToUTF8(codepoint, end);
        }
        *end = '\0';

        printf("%d characters\n", lengths[i]);
        CHECK(enter_text(window, text, lengths[i], expected));
    }

    SDL_Quit();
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

/* The memory in use */

static int num_blocks;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = malloc(size);
    num_blocks += (memory != NULL);
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = calloc(count, size);
    num_blocks += (memory != NULL);
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = realloc(memory, size);
    num_blocks += (!memory && result);
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    num_blocks -= (memory != NULL);
    free(memory);
}

static void leaks(void)
{
    int blocks_after_quit = 0;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    for (i = 0; i < 3; ++i) {
        init_video();
        SDL_DestroyWindow(create_window());
        SDL_Quit();
        if (i == 0) {
            blocks_after_quit = num_blocks;
        }
        CHECK_INT(num_blocks, blocks_after_quit);
    }
}

#ifdef SDL_VIDEO_VITA_PVR
static void resolution_hint(void)
{
    static const struct
    {
        const char *hint;
        int w, h;
    } resolutions[] = {
        { NULL, 960, 544 },
        { "544", 960, 544 },
        { "720", 1280, 725 },
        { "1080", 1920, 1088 },
        { "", 960, 544 },
        { "something else", 960, 544 }
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(resolutions); ++i) {
        const SDL_DisplayMode *mode;

        printf("resolution %s\n", resolutions[i].hint ? resolutions[i].hint : "not set");
        SDL_SetHint(SDL_HINT_VITA_RESOLUTION, resolutions[i].hint);
        init_video();
        mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        REQUIRE(mode != NULL);
        CHECK_INT(mode->w, resolutions[i].w);
        CHECK_INT(mode->h, resolutions[i].h);
        SDL_Quit();
    }
}
#endif

static const RegressionCase cases[] = {
    { "held_keys", held_keys },
    { "leaks", leaks },
    { "long_text", long_text },
    { "second_window", second_window },
    { "surrogate_pairs", surrogate_pairs },
#ifdef SDL_VIDEO_VITA_PVR
    { "resolution_hint", resolution_hint },
#endif
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
