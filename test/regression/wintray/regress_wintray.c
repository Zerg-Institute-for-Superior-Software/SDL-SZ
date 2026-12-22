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

/* Compares the labels in the menu that Windows shows, and in the list from SDL */
static void check_order(SDL_TrayMenu *menu, const char *expected)
{
    char shown[256] = "";
    char listed[256] = "";
    const SDL_TrayEntry **entries;
    int count = 0;
    int i;

    for (i = 0; i < GetMenuItemCount(menu->hMenu); ++i) {
        char label[32] = "";
        GetMenuStringA(menu->hMenu, (UINT)i, label, sizeof(label), MF_BYPOSITION);
        SDL_strlcat(shown, label, sizeof(shown));
        SDL_strlcat(shown, " ", sizeof(shown));
    }

    entries = SDL_GetTrayEntries(menu, &count);
    for (i = 0; i < count; ++i) {
        SDL_strlcat(listed, SDL_GetTrayEntryLabel((SDL_TrayEntry *)entries[i]), sizeof(listed));
        SDL_strlcat(listed, " ", sizeof(listed));
    }

    CHECK(SDL_strcmp(shown, expected) == 0);
    CHECK(SDL_strcmp(listed, expected) == 0);
    if (SDL_strcmp(shown, expected) != 0 || SDL_strcmp(listed, expected) != 0) {
        printf("expected '%s', Windows shows '%s', SDL lists '%s'\n", expected, shown, listed);
    }
}

static void submenu_position(void)
{
    static const struct
    {
        int pos;
        const char *order;
    } tests[] = {
        { 0, "New A B C " },
        { 1, "A New B C " },
        { 2, "A B New C " },
        { 3, "A B C New " },
        { -1, "A B C New " }
    };
    static const SDL_TrayEntryFlags types[] = { SDL_TRAYENTRY_BUTTON, SDL_TRAYENTRY_SUBMENU, SDL_TRAYENTRY_SUBMENU | SDL_TRAYENTRY_DISABLED };
    SDL_Tray *tray = create_tray();
    int i, j;

    for (j = 0; j < (int)SDL_arraysize(types); ++j) {
        for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
            SDL_TrayEntry *parent = SDL_InsertTrayEntryAt(SDL_GetTrayMenu(tray), -1, "Parent", SDL_TRAYENTRY_SUBMENU);
            SDL_TrayMenu *menu = SDL_CreateTraySubmenu(parent);
            SDL_TrayEntry *entry;

            REQUIRE(menu != NULL);
            SDL_InsertTrayEntryAt(menu, -1, "A", SDL_TRAYENTRY_BUTTON);
            SDL_InsertTrayEntryAt(menu, -1, "B", SDL_TRAYENTRY_BUTTON);
            SDL_InsertTrayEntryAt(menu, -1, "C", SDL_TRAYENTRY_BUTTON);
            entry = SDL_InsertTrayEntryAt(menu, tests[i].pos, "New", types[j]);
            REQUIRE(entry != NULL);
            check_order(menu, tests[i].order);
            CHECK_INT(SDL_GetTrayEntryEnabled(entry), !(types[j] & SDL_TRAYENTRY_DISABLED));

            SDL_RemoveTrayEntry(entry);
            check_order(menu, "A B C ");
        }
    }
    destroy_tray(tray);
}

static const RegressionCase cases[] = {
    { "entry_enabled", entry_enabled },
    { "submenu_position", submenu_position },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
