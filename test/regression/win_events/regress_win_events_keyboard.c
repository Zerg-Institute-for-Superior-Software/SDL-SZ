/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Gives keys to the "windows" video driver, both ways that the system reports them. The windows are
   hidden, and no device is registered for raw input, so nothing depends on the real keyboard. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include "video/windows/SDL_windowsevents.c"

#include "regression.h"

/* The raw input thread gets a report, and the active window a message. A popup window is never active. */
static void SendKey(SDL_Window *toplevel, USHORT virtual_key, USHORT scancode, bool down)
{
    const DWORD flags = down ? 0 : (KF_REPEAT | KF_UP);
    RAWKEYBOARD raw;

    SDL_zero(raw);
    raw.MakeCode = scancode;
    raw.Flags = down ? RI_KEY_MAKE : RI_KEY_BREAK;
    raw.VKey = virtual_key;
    raw.Message = down ? WM_KEYDOWN : WM_KEYUP;
    WIN_HandleRawKeyboardInput(SDL_GetTicksNS(), toplevel->internal->videodata, NULL, &raw);

    SendMessage(toplevel->internal->hwnd, raw.Message, virtual_key, (LPARAM)(((flags | scancode) << 16) | 1));
}

/* Every key must be reported once, no matter which window has the focus and which ones want text */
static void CheckKeys(SDL_Window *toplevel, SDL_Window *focus)
{
    static const SDL_Scancode scancodes[] = { SDL_SCANCODE_A, SDL_SCANCODE_GRAVE };
    int i, j;

    for (i = 0; i < (int)SDL_arraysize(scancodes); ++i) {
        SDL_Event events[8];
        int count;

        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        if (scancodes[i] == SDL_SCANCODE_A) {
            SendKey(toplevel, 'A', 0x1E, true);
            SendKey(toplevel, 'A', 0x1E, false);
        } else {
            /* The Hankaku/Zenkaku key of a Japanese keyboard ends one mode and starts the other one */
            SendKey(toplevel, VK_OEM_AUTO, 0x29, false);
            SendKey(toplevel, VK_OEM_ENLW, 0x29, true);
        }

        count = SDL_PeepEvents(events, (int)SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP);
        CHECK_INT(count, 2);
        for (j = 0; j < SDL_min(count, 2); ++j) {
            CHECK_INT(events[j].type, (j == 0) ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP);
            CHECK_INT(events[j].key.scancode, scancodes[i]);
            CHECK_INT(events[j].key.windowID, focus ? SDL_GetWindowID(focus) : 0);
        }
    }
}

static void raw_keyboard_and_popup_menu(void)
{
    SDL_Window *parent, *menu;
    int i;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    parent = SDL_CreateWindow("win_events_keyboard", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(parent != NULL);
    menu = SDL_CreatePopupWindow(parent, 10, 10, 100, 100, SDL_WINDOW_HIDDEN | SDL_WINDOW_POPUP_MENU);
    REQUIRE(menu != NULL);

    for (i = 0; i < 16; ++i) {
        const bool raw_keyboard = (i & 1) != 0;
        SDL_Window *focus = (i & 2) ? menu : parent;
        const bool parent_text = (i & 4) != 0;
        const bool menu_text = (i & 8) != 0;

        printf("raw keyboard %d, focus on the %s, text input for the parent %d, for the menu %d\n",
               raw_keyboard, (focus == menu) ? "menu" : "parent", parent_text, menu_text);
        CHECK(parent_text ? SDL_StartTextInput(parent) : SDL_StopTextInput(parent));
        CHECK(menu_text ? SDL_StartTextInput(menu) : SDL_StopTextInput(menu));
        SDL_SetKeyboardFocus(focus);
        parent->internal->videodata->raw_keyboard_enabled = raw_keyboard;
        CheckKeys(parent, focus);
    }

    /* SDL doesn't know that a window has the focus if it's embedded in one of another toolkit */
    printf("raw keyboard, no focus, text input for the parent\n");
    SDL_SetKeyboardFocus(NULL);
    CheckKeys(parent, NULL);

    parent->internal->videodata->raw_keyboard_enabled = false;
    SDL_DestroyWindow(parent);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "raw_keyboard_and_popup_menu", raw_keyboard_and_popup_menu },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
