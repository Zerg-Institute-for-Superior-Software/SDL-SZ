/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The tray on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS 1

/* This has all functions of the tray, so the library's file for this system isn't linked */
#include "../../../src/tray/cocoa/SDL_tray.m"

#include "../objecttable.h"
#include "../regression.h"

NSImage *MAC_CreateImage(SDL_Surface *surface)
{
    return nil;
}

CGRect CGDisplayBounds(CGDirectDisplayID display)
{
    return NSMakeRect(0, 0, 1440, 900);
}

CGDirectDisplayID CGMainDisplayID(void)
{
    return 1;
}

static void check_enabled(SDL_TrayMenu *menu, SDL_TrayEntryFlags flags)
{
    SDL_TrayEntry *enabled = SDL_InsertTrayEntryAt(menu, -1, "Enabled", flags);
    SDL_TrayEntry *disabled = SDL_InsertTrayEntryAt(menu, -1, "Disabled", flags | SDL_TRAYENTRY_DISABLED);

    REQUIRE(enabled != NULL);
    REQUIRE(disabled != NULL);
    CHECK_INT(SDL_GetTrayEntryEnabled(enabled), true);
    CHECK_INT(SDL_GetTrayEntryEnabled(disabled), false);

    SDL_SetTrayEntryEnabled(enabled, false);
    SDL_SetTrayEntryEnabled(disabled, true);
    CHECK_INT(SDL_GetTrayEntryEnabled(enabled), false);
    CHECK_INT(SDL_GetTrayEntryEnabled(disabled), true);
    CHECK_INT(enabled->nsitem.enabled, NO);
    CHECK_INT(disabled->nsitem.enabled, YES);

    SDL_SetTrayEntryEnabled(enabled, true);
    CHECK_INT(SDL_GetTrayEntryEnabled(enabled), true);
    CHECK_INT(enabled->nsitem.enabled, YES);
}

/* Every kind of entry can be disabled, not just checkboxes. */
static void test_entry_enabled(void)
{
    SDL_Tray *tray = SDL_CreateTray(NULL, "Test");
    SDL_TrayMenu *menu;

    REQUIRE(tray != NULL);
    menu = SDL_CreateTrayMenu(tray);
    REQUIRE(menu != NULL);

    check_enabled(menu, SDL_TRAYENTRY_CHECKBOX);
    check_enabled(menu, SDL_TRAYENTRY_BUTTON);
    check_enabled(menu, SDL_TRAYENTRY_SUBMENU);

    SDL_DestroyTray(tray);
}

/* Only checkboxes have a check mark. */
static void test_entry_checked(void)
{
    SDL_Tray *tray = SDL_CreateTray(NULL, "Test");
    SDL_TrayMenu *menu;
    SDL_TrayEntry *checkbox, *button;

    REQUIRE(tray != NULL);
    menu = SDL_CreateTrayMenu(tray);
    REQUIRE(menu != NULL);
    checkbox = SDL_InsertTrayEntryAt(menu, -1, "Checkbox", SDL_TRAYENTRY_CHECKBOX);
    button = SDL_InsertTrayEntryAt(menu, -1, "Button", SDL_TRAYENTRY_BUTTON);
    REQUIRE(checkbox != NULL);
    REQUIRE(button != NULL);

    SDL_SetTrayEntryChecked(checkbox, true);
    CHECK_INT(SDL_GetTrayEntryChecked(checkbox), true);
    CHECK_INT(checkbox->nsitem.state, NSControlStateValueOn);
    SDL_ClickTrayEntry(checkbox);
    CHECK_INT(SDL_GetTrayEntryChecked(checkbox), false);
    CHECK_INT(checkbox->nsitem.state, NSControlStateValueOff);

    SDL_SetTrayEntryChecked(button, true);
    CHECK_INT(SDL_GetTrayEntryChecked(button), false);
    CHECK_INT(button->nsitem.state, NSControlStateValueOff);

    /* This flag is only valid for checkboxes */
    button = SDL_InsertTrayEntryAt(menu, -1, "Button", SDL_TRAYENTRY_BUTTON | SDL_TRAYENTRY_CHECKED);
    REQUIRE(button != NULL);
    CHECK_INT(SDL_GetTrayEntryChecked(button), false);

    SDL_DestroyTray(tray);
}

/* An entry can't lose its label, that would make it a separator. */
static void test_null_label(void)
{
    SDL_Tray *tray = SDL_CreateTray(NULL, "Test");
    SDL_TrayMenu *menu;
    SDL_TrayEntry *entry;

    REQUIRE(tray != NULL);
    menu = SDL_CreateTrayMenu(tray);
    REQUIRE(menu != NULL);
    entry = SDL_InsertTrayEntryAt(menu, -1, "Play", SDL_TRAYENTRY_BUTTON);
    REQUIRE(entry != NULL);

    SDL_SetTrayEntryLabel(entry, "Pause");
    CHECK(SDL_strcmp(SDL_GetTrayEntryLabel(entry), "Pause") == 0);
    SDL_SetTrayEntryLabel(entry, NULL);
    REQUIRE(SDL_GetTrayEntryLabel(entry) != NULL);
    CHECK(SDL_strcmp(SDL_GetTrayEntryLabel(entry), "Pause") == 0);
    SDL_SetTrayEntryLabel(entry, "");
    REQUIRE(SDL_GetTrayEntryLabel(entry) != NULL);
    CHECK(SDL_strcmp(SDL_GetTrayEntryLabel(entry), "") == 0);

    SDL_DestroyTray(tray);
}

/* A separator has no label, that is how an application can recognize it, and it can't get one. */
static void test_separator_label(void)
{
    SDL_Tray *tray = SDL_CreateTray(NULL, "Test");
    SDL_TrayMenu *menu;
    SDL_TrayEntry *separator;

    REQUIRE(tray != NULL);
    menu = SDL_CreateTrayMenu(tray);
    REQUIRE(menu != NULL);
    separator = SDL_InsertTrayEntryAt(menu, -1, NULL, 0);
    REQUIRE(separator != NULL);

    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    SDL_SetTrayEntryLabel(separator, "Label");
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);
    CHECK([separator->nsitem.title isEqualToString:@""]);
    SDL_SetTrayEntryLabel(separator, NULL);
    CHECK(SDL_GetTrayEntryLabel(separator) == NULL);

    SDL_DestroyTray(tray);
}

static void SDLCALL menu_opened(void *userdata, SDL_TrayMenu *menu, bool open)
{
}

/* The menus and their entries are gone after they were removed. */
static void test_menu_objects(void)
{
    SDL_Tray *tray = NULL;

    @autoreleasepool {
        SDL_TrayMenu *menu, *submenu;
        SDL_TrayEntry *entry;

        tray = SDL_CreateTray(NULL, "Test");
        REQUIRE(tray != NULL);
        menu = SDL_CreateTrayMenu(tray);
        REQUIRE(menu != NULL);
        CHECK(SDL_SetTrayMenuOpenCallback(menu, menu_opened, NULL));
        CHECK(SDL_InsertTrayEntryAt(menu, -1, "First", SDL_TRAYENTRY_BUTTON) != NULL);
        CHECK(SDL_InsertTrayEntryAt(menu, -1, NULL, 0) != NULL);
        entry = SDL_InsertTrayEntryAt(menu, -1, "More", SDL_TRAYENTRY_SUBMENU);
        REQUIRE(entry != NULL);
        submenu = SDL_CreateTraySubmenu(entry);
        REQUIRE(submenu != NULL);
        CHECK(SDL_SetTrayMenuOpenCallback(submenu, menu_opened, NULL));
        CHECK(SDL_InsertTrayEntryAt(submenu, -1, "Second", SDL_TRAYENTRY_BUTTON) != NULL);
    }
    CHECK_INT(FakeObjC_CountObjects("NSMenuItem"), 4);
    CHECK_INT(FakeObjC_CountObjects("NSMenu"), 2);
    CHECK_INT(FakeObjC_CountObjects("SDLMenuDelegate"), 2);

    @autoreleasepool {
        SDL_RemoveTrayEntry((SDL_TrayEntry *)SDL_GetTrayEntries(SDL_GetTrayMenu(tray), NULL)[2]);
    }
    CHECK_INT(FakeObjC_CountObjects("NSMenuItem"), 2);
    CHECK_INT(FakeObjC_CountObjects("NSMenu"), 1);
    CHECK_INT(FakeObjC_CountObjects("SDLMenuDelegate"), 1);

    @autoreleasepool {
        SDL_DestroyTray(tray);
    }
    CHECK_INT(FakeObjC_CountObjects("NSMenuItem"), 0);
    CHECK_INT(FakeObjC_CountObjects("NSMenu"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDLMenuDelegate"), 0);
}

static void *create_test_tray(void)
{
    return SDL_CreateTray(NULL, "Test");
}

/* See ../objects */
static void test_create_with_full_object_table(void)
{
    SDL_Tray *tray;

    @autoreleasepool {
        FillObjectTable(0);
        CheckCreateFails(create_test_tray);
        EmptyObjectTable();
    }
    CHECK_INT(SDL_GetActiveTrayCount(), 0);
    CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDLTrayCallbackHandler"), 0);

    tray = SDL_CreateTray(NULL, "Test");
    REQUIRE(tray != NULL);
    CHECK_INT(SDL_GetActiveTrayCount(), 1);
    SDL_DestroyTray(tray);
}

static const RegressionCase cases[] = {
    { "entry_enabled", test_entry_enabled },
    { "entry_checked", test_entry_checked },
    { "null_label", test_null_label },
    { "separator_label", test_separator_label },
    { "menu_objects", test_menu_objects },
    { "create_with_full_object_table", test_create_with_full_object_table },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
