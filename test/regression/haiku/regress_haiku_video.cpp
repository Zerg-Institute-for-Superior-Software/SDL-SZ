/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Haiku video driver, on a fake Haiku. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include <InterfaceKit.h>
#include "../../../src/core/haiku/SDL_BeApp.h"
#include "../../../src/video/haiku/SDL_bmessagebox.h"
#include "../../../src/video/haiku/SDL_bmodes.h"
#include "../../../src/video/haiku/SDL_BWin.h"
extern "C" {
#include "../../../src/video/haiku/SDL_bclipboard.h"
#include "../../../src/video/haiku/SDL_bwindow.h"
}

#include "haiku_modes.h"

#include "../regression.h"

FakeScreen fake_screen;
BApplication *be_app;
static BClipboard the_clipboard;
BClipboard *be_clipboard = &the_clipboard;
static BFont the_font;
const BFont *be_plain_font = &the_font;
const char *BAlert::clicked;
std::string BAlert::last_default;
const char *SDL_signature = "application/x-SDL-executable";

extern "C" {
SDL_BLooper *SDL_Looper;

SDL_Scancode HAIKU_GetScancodeFromBeKey(int32)
{
    return SDL_SCANCODE_UNKNOWN;
}
}

void SDL_BLooper::ClearID(SDL_BWin *bwin)
{
    _SetSDLWindow(NULL, bwin->GetID());
}

/* The lists stay allocated, so that nothing else can end up at their address */
static std::vector<void *> released_lists;

void FreeModeList(void *list)
{
    if (list) {
        std::vector<void *> &lists = fake_screen.mode_lists;
        std::vector<void *>::iterator i = lists.begin();

        while (i != lists.end() && *i != list) {
            ++i;
        }
        REQUIRE(i != lists.end());
        lists.erase(i);
        memset(list, 0xA5, fake_screen.modes.size() * sizeof(display_mode));
        released_lists.push_back(list);
    }
}

static bool Test_VideoInit(SDL_VideoDevice *_this)
{
    SDL_Looper = new SDL_BLooper("SDLLooper");
    return HAIKU_InitModes(_this);
}

static void Test_VideoQuit(SDL_VideoDevice *_this)
{
    HAIKU_QuitModes(_this);
    delete SDL_Looper;
    SDL_Looper = NULL;
}

static void Test_PumpEvents(SDL_VideoDevice *)
{
}

static void Test_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *Test_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));
    if (device) {
        device->VideoInit = Test_VideoInit;
        device->VideoQuit = Test_VideoQuit;
        device->GetDisplayBounds = HAIKU_GetDisplayBounds;
        device->GetDisplayModes = HAIKU_GetDisplayModes;
        device->SetDisplayMode = HAIKU_SetDisplayMode;
        device->PumpEvents = Test_PumpEvents;
        device->CreateSDLWindow = HAIKU_CreateWindow;
        device->SetWindowPosition = HAIKU_SetWindowPosition;
        device->SetWindowSize = HAIKU_SetWindowSize;
        device->SetWindowMinimumSize = HAIKU_SetWindowMinimumSize;
        device->SetWindowResizable = HAIKU_SetWindowResizable;
        device->SetWindowFullscreen = HAIKU_SetWindowFullscreen;
        device->ShowWindow = HAIKU_ShowWindow;
        device->HideWindow = HAIKU_HideWindow;
        device->DestroyWindow = HAIKU_DestroyWindow;
        device->SetClipboardText = HAIKU_SetClipboardText;
        device->GetClipboardText = HAIKU_GetClipboardText;
        device->HasClipboardText = HAIKU_HasClipboardText;
        device->free = Test_DeleteDevice;
    }
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    "haiku", "Haiku graphics",
    Test_CreateDevice,
    HAIKU_ShowMessageBox,
    false
};

#ifdef SDL_INPUT_LINUXEV
VideoBootStrap DUMMY_evdev_bootstrap = { "evdev", "unused", NULL, NULL, false };
#endif

static void add_mode(int w, int h, int pixel_clock, int h_total, int v_total)
{
    display_mode mode;

    memset(&mode, 0, sizeof(mode));
    mode.timing.pixel_clock = pixel_clock;
    mode.timing.h_display = w;
    mode.timing.h_total = h_total;
    mode.timing.v_display = h;
    mode.timing.v_total = v_total;
    mode.space = B_RGB32;
    mode.virtual_width = w;
    mode.virtual_height = h;
    fake_screen.modes.push_back(mode);
}

static void start_video(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "haiku", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    REQUIRE(SDL_strcmp(SDL_GetCurrentVideoDriver(), "haiku") == 0);
}

static void init_video(void)
{
    add_mode(1920, 1080, 148500, 2200, 1125);
    add_mode(1280, 720, 74250, 1650, 750);
    add_mode(640, 480, 25175, 800, 525);
    fake_screen.current = fake_screen.modes[0];
    start_video();
}

static void quit_video(void)
{
    SDL_Quit();
    for (size_t i = 0; i < released_lists.size(); ++i) {
        free(released_lists[i]);
    }
    released_lists.clear();
}

/* A fullscreen window sets the mode that the application chose, and then the desktop mode again. */
static void test_exclusive_fullscreen(void)
{
    SDL_DisplayMode mode;
    SDL_Window *window;

    init_video();
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 1280, 720, 0.0f, false, &mode));
    CHECK_INT(mode.w, 1280);
    CHECK_INT(mode.h, 720);
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));

    CHECK(SDL_SetWindowFullscreen(window, true));
    REQUIRE(fake_screen.set_modes.size() == 1);
    CHECK_INT(fake_screen.set_modes[0].virtual_width, 1280);
    CHECK_INT(fake_screen.set_modes[0].virtual_height, 720);
    CHECK_INT(fake_screen.current.virtual_width, 1280);

    CHECK(SDL_SetWindowFullscreen(window, false));
    REQUIRE(fake_screen.set_modes.size() == 2);
    CHECK_INT(fake_screen.set_modes[1].virtual_width, 1920);
    CHECK_INT(fake_screen.set_modes[1].virtual_height, 1080);
    CHECK_INT(fake_screen.current.virtual_width, 1920);

    SDL_DestroyWindow(window);
    quit_video();
}

/* Setting a mode works without the list of the system, and releases the list if it fails. */
static void test_mode_errors(void)
{
    SDL_DisplayMode mode;
    SDL_Window *window;

    init_video();
    REQUIRE(SDL_GetClosestFullscreenDisplayMode(SDL_GetPrimaryDisplay(), 1280, 720, 0.0f, false, &mode));
    window = SDL_CreateWindow("test", 320, 240, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_SetWindowFullscreenMode(window, &mode));
    CHECK_INT(fake_screen.mode_lists.size(), 0);

    fake_screen.fail_set_mode = true;
    CHECK(!SDL_SetWindowFullscreen(window, true));
    CHECK(!fake_screen.set_modes.empty());
    CHECK_INT(fake_screen.current.virtual_width, 1920);
    CHECK_INT(fake_screen.mode_lists.size(), 0);
    fake_screen.fail_set_mode = false;

    fake_screen.fail_get_mode_list = true;
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_INT(fake_screen.current.virtual_width, 1280);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_INT(fake_screen.current.virtual_width, 1920);
    CHECK_INT(fake_screen.mode_lists.size(), 0);

    SDL_DestroyWindow(window);
    quit_video();
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory = real_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = real_realloc(memory, size);
    if (result && !memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    real_free(memory);
}

/* SDL lists a mode once if the system has it several times, and doesn't leak the others. */
static void test_duplicate_modes(void)
{
    int i, allocations = 0;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    init_video();
    add_mode(1280, 720, 74250, 1650, 750);
    add_mode(1280, 720, 74250, 1650, 750);
    for (i = 0; i < 4; ++i) {
        SDL_DisplayMode **modes;
        int num_modes = 0;

        modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &num_modes);
        REQUIRE(modes != NULL);
        CHECK_INT(num_modes, 3);
        SDL_free(modes);
        quit_video();
        if (i == 1) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
        start_video();
    }
    quit_video();
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
}

static void check_clipboard(const char *expected)
{
    char *text = SDL_GetClipboardText();

    REQUIRE(text != NULL);
    CHECK(SDL_strcmp(text, expected) == 0);
    SDL_free(text);
    CHECK_INT(SDL_HasClipboardText(), *expected != '\0');
}

/* The text in the clipboard has a length, but no null character at the end. */
static void test_clipboard_text(void)
{
    static const char other_text[] = "text of another application";
    char *long_text;

    init_video();
    check_clipboard("");
    CHECK(SDL_SetClipboardText("text"));
    check_clipboard("text");

    long_text = (char *)SDL_malloc(10000);
    REQUIRE(long_text != NULL);
    SDL_memset(long_text, 'x', 9999);
    long_text[9999] = '\0';
    CHECK(SDL_SetClipboardText(long_text));
    check_clipboard(long_text);
    SDL_free(long_text);

    REQUIRE(be_clipboard->Lock());
    be_clipboard->Clear();
    be_clipboard->Data()->AddData("text/plain", B_MIME_TYPE, other_text, sizeof(other_text) - 1);
    be_clipboard->Commit();
    be_clipboard->Unlock();
    check_clipboard(other_text);

    CHECK(SDL_SetClipboardText(""));
    check_clipboard("");
    quit_video();
}

/* Resizes the window like the user does, by its border, and checks the size that it gets. */
static void check_user_resize(SDL_Window *window, int w, int h, int expected_w, int expected_h)
{
    SDL_BWin *bwin = (SDL_BWin *)window->internal;
    int window_w = 0, window_h = 0;

    bwin->ResizeTo(w - 1.0f, h - 1.0f);
    SDL_PumpEvents();
    SDL_GetWindowSize(window, &window_w, &window_h);
    CHECK_INT(window_w, expected_w);
    CHECK_INT(window_h, expected_h);
}

/* The minimum size is the one that the application sets, and not the current size. */
static void test_minimum_size(void)
{
    SDL_Window *window;

    init_video();
    window = SDL_CreateWindow("test", 640, 480, SDL_WINDOW_RESIZABLE);
    REQUIRE(window != NULL);

    CHECK(SDL_SetWindowMinimumSize(window, 200, 100));
    check_user_resize(window, 640, 480, 640, 480);
    check_user_resize(window, 300, 200, 300, 200);
    check_user_resize(window, 200, 100, 200, 100);
    check_user_resize(window, 50, 50, 200, 100);

    /* The window grows if it is smaller than the new minimum size */
    CHECK(SDL_SetWindowMinimumSize(window, 320, 240));
    check_user_resize(window, 50, 50, 320, 240);

    /* No minimum size */
    CHECK(SDL_SetWindowMinimumSize(window, 0, 0));
    check_user_resize(window, 50, 40, 50, 40);
    check_user_resize(window, 1, 1, 1, 1);

    SDL_DestroyWindow(window);
    quit_video();
}

static int click_message_box(const SDL_MessageBoxButtonData *buttons, int num_buttons, const char *label)
{
    SDL_MessageBoxData data;
    int id = -100;

    SDL_zero(data);
    data.title = "title";
    data.message = "message";
    data.buttons = buttons;
    data.numbuttons = num_buttons;
    BAlert::clicked = label;
    CHECK(SDL_ShowMessageBox(&data, &id));
    return id;
}

/* The application gets the ID that it gave to the button, in whatever order the buttons are. */
static void test_message_box_buttons(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 30, "Save" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 10, "Cancel" },
        { 0, 20, "Discard" },
    };
    static const SDL_MessageBoxButtonData no_escape_button[] = {
        { 0, 1, "One" },
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 2, "Two" },
    };

    init_video();
    CHECK_INT(click_message_box(buttons, 3, "Save"), 30);
    CHECK_INT(click_message_box(buttons, 3, "Cancel"), 10);
    CHECK_INT(click_message_box(buttons, 3, "Discard"), 20);
    CHECK(BAlert::last_default == "Save");
    CHECK_INT(click_message_box(buttons, 3, NULL), 10); /* Closing the alert is like the Escape key */

    CHECK_INT(click_message_box(no_escape_button, 2, "One"), 1);
    CHECK_INT(click_message_box(no_escape_button, 2, "Two"), 2);
    CHECK(BAlert::last_default == "Two");
    CHECK_INT(click_message_box(no_escape_button, 2, NULL), -1);

    CHECK_INT(click_message_box(NULL, 0, "OK"), 0);
    quit_video();
}

static const RegressionCase cases[] = {
    { "exclusive_fullscreen", test_exclusive_fullscreen },
    { "mode_errors", test_mode_errors },
    { "duplicate_modes", test_duplicate_modes },
    { "clipboard_text", test_clipboard_text },
    { "minimum_size", test_minimum_size },
    { "message_box_buttons", test_message_box_buttons },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
