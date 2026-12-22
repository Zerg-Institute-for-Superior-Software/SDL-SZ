/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The menus of these trays are real, but the icons are not added to the taskbar and no menu is opened. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include <windowsx.h>
#include <shellapi.h>

static BOOL WINAPI FakeShell_NotifyIconW(DWORD message, NOTIFYICONDATAW *data)
{
    (void)message;
    (void)data;
    return TRUE;
}
#undef Shell_NotifyIconW
#define Shell_NotifyIconW FakeShell_NotifyIconW

#include "../../../src/tray/windows/SDL_tray.c"

#include "regression.h"

static SDL_Tray *create_tray(void)
{
    SDL_Tray *tray;

    REQUIRE(SDL_Init(0));
    tray = SDL_CreateTray(NULL, "Test");
    REQUIRE(tray != NULL);
    REQUIRE(SDL_CreateTrayMenu(tray) != NULL);
    return tray;
}

static void destroy_tray(SDL_Tray *tray)
{
    SDL_DestroyTray(tray);
    SDL_Quit();
}

static void entry_enabled(void)
{
    static const SDL_TrayEntryFlags types[] = { SDL_TRAYENTRY_BUTTON, SDL_TRAYENTRY_CHECKBOX, SDL_TRAYENTRY_SUBMENU };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    int i;

    for (i = 0; i < (int)SDL_arraysize(types); ++i) {
        SDL_TrayEntry *enabled = SDL_InsertTrayEntryAt(menu, -1, "Enabled", types[i]);
        SDL_TrayEntry *disabled = SDL_InsertTrayEntryAt(menu, -1, "Disabled", types[i] | SDL_TRAYENTRY_DISABLED);

        REQUIRE(enabled != NULL && disabled != NULL);
        CHECK_INT(SDL_GetTrayEntryEnabled(enabled), true);
        CHECK_INT(SDL_GetTrayEntryEnabled(disabled), false);

        SDL_SetTrayEntryEnabled(enabled, false);
        SDL_SetTrayEntryEnabled(disabled, true);
        CHECK_INT(SDL_GetTrayEntryEnabled(enabled), false);
        CHECK_INT(SDL_GetTrayEntryEnabled(disabled), true);

        SDL_SetTrayEntryEnabled(enabled, true);
        CHECK_INT(SDL_GetTrayEntryEnabled(enabled), true);
    }

    /* Being checked is independent of that */
    {
        SDL_TrayEntry *checked = SDL_InsertTrayEntryAt(menu, -1, "Checked", SDL_TRAYENTRY_CHECKBOX | SDL_TRAYENTRY_CHECKED);
        REQUIRE(checked != NULL);
        CHECK_INT(SDL_GetTrayEntryEnabled(checked), true);
        SDL_SetTrayEntryEnabled(checked, false);
        CHECK_INT(SDL_GetTrayEntryEnabled(checked), false);
        CHECK_INT(SDL_GetTrayEntryChecked(checked), true);
    }
    destroy_tray(tray);
}

static const RegressionCase cases[] = {
    { "entry_enabled", entry_enabled },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
