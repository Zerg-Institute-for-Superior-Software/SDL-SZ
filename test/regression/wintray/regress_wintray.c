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

static void check_label(SDL_TrayEntry *entry, UINT pos, const char *expected)
{
    const char *label = SDL_GetTrayEntryLabel(entry);
    char shown[32] = "";

    CHECK(label && SDL_strcmp(label, expected) == 0);
    GetMenuStringA(entry->parent->hMenu, pos, shown, sizeof(shown), MF_BYPOSITION);
    CHECK(SDL_strcmp(shown, expected) == 0);
}

static void null_label(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *button = SDL_InsertTrayEntryAt(menu, -1, "Button", SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *submenu = SDL_InsertTrayEntryAt(menu, -1, "Submenu", SDL_TRAYENTRY_SUBMENU);

    REQUIRE(button != NULL && submenu != NULL);
    SDL_SetTrayEntryLabel(button, "New button");
    SDL_SetTrayEntryLabel(submenu, "New submenu");
    check_label(button, 0, "New button");
    check_label(submenu, 1, "New submenu");

    /* An ordinary entry can't become a separator, so this does nothing */
    SDL_SetTrayEntryLabel(button, NULL);
    SDL_SetTrayEntryLabel(submenu, NULL);
    check_label(button, 0, "New button");
    check_label(submenu, 1, "New submenu");

    destroy_tray(tray);
}

static void separator_label(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *separator = SDL_InsertTrayEntryAt(menu, -1, NULL, SDL_TRAYENTRY_BUTTON);
    SDL_TrayEntry *empty = SDL_InsertTrayEntryAt(menu, -1, "", SDL_TRAYENTRY_BUTTON);

    REQUIRE(separator != NULL && empty != NULL);
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    CHECK(GetMenuState(menu->hMenu, 0, MF_BYPOSITION) & MF_SEPARATOR);
    check_label(empty, 1, "");

    /* A separator can't become an ordinary entry, so this does nothing */
    SDL_SetTrayEntryLabel(separator, "Text");
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    CHECK(GetMenuState(menu->hMenu, 0, MF_BYPOSITION) & MF_SEPARATOR);
    CHECK_INT(GetMenuStringA(menu->hMenu, 0, NULL, 0, MF_BYPOSITION), 0);

    SDL_SetTrayEntryLabel(separator, NULL);
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);

    destroy_tray(tray);
}

static void SDLCALL count_selection(void *userdata, SDL_TrayEntry *entry)
{
    (void)entry;
    ++*(int *)userdata;
}

/* Sends the message that the window gets when the user selects an entry */
static void select_entry(SDL_Tray *tray, SDL_TrayMenu *menu, int pos)
{
    const UINT id = GetMenuItemID(menu->hMenu, pos);
    SendMessage(tray->hwnd, WM_COMMAND, MAKEWPARAM(LOWORD(id), 0), 0);
}

static void many_new_entries(void)
{
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *quit = SDL_InsertTrayEntryAt(menu, -1, "Quit", SDL_TRAYENTRY_BUTTON);
    SDL_TrayMenu *submenu = SDL_CreateTraySubmenu(SDL_InsertTrayEntryAt(menu, -1, "Submenu", SDL_TRAYENTRY_SUBMENU));
    int quit_selected = 0;
    int status_selected = 0;
    int expected = 0;
    int i;

    REQUIRE(quit != NULL && submenu != NULL);
    SDL_SetTrayEntryCallback(quit, count_selection, &quit_selected);

    /* Menu messages have 16 bits for the ID, so replace an entry more often than that */
    for (i = 0; i < 0x10000 + 100; ++i) {
        SDL_TrayEntry *status = SDL_InsertTrayEntryAt(submenu, -1, "Status", SDL_TRAYENTRY_BUTTON);

        REQUIRE(status != NULL);
        if (i < 10 || i > 0x10000 - 100) {
            SDL_SetTrayEntryCallback(status, count_selection, &status_selected);
            select_entry(tray, submenu, 0);
            select_entry(tray, menu, 0);
            ++expected;
        }
        SDL_RemoveTrayEntry(status);
    }
    CHECK_INT(quit_selected, expected);
    CHECK_INT(status_selected, expected);

    destroy_tray(tray);
}

static const RegressionCase cases[] = {
    { "entry_enabled", entry_enabled },
    { "submenu_position", submenu_position },
    { "null_label", null_label },
    { "separator_label", separator_label },
    { "many_new_entries", many_new_entries },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
