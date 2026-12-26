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

/* Windows has a limited amount of memory for the menus of all applications */
static bool menu_is_full;

static BOOL WINAPI FakeInsertMenuW(HMENU menu, UINT position, UINT flags, UINT_PTR id, LPCWSTR text)
{
    if (menu_is_full) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    return InsertMenuW(menu, position, flags, id, text);
}
#undef InsertMenuW
#define InsertMenuW FakeInsertMenuW

#include "../../../src/tray/windows/SDL_tray.c"

#include "objecttable.h"
#include "regression.h"

/* An allocator that can fail, and that can keep freed blocks around with all bytes set to 0 */
typedef union BlockHeader
{
    size_t size;
    Uint8 padding[16];
} BlockHeader;

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int allocated_blocks;
static int allocations_until_failure = -1;
static bool keep_freed_blocks;
static BlockHeader *freed_blocks[64];
static int num_freed_blocks;

static void *SDLCALL test_malloc(size_t size)
{
    BlockHeader *block;

    if (allocations_until_failure >= 0 && allocations_until_failure-- == 0) {
        return NULL;
    }
    block = (BlockHeader *)original_malloc(sizeof(*block) + size);
    if (!block) {
        return NULL;
    }
    block->size = size;
    ++allocated_blocks;
    memset(block + 1, 0xA5, size);
    return block + 1;
}

static void *SDLCALL test_calloc(size_t nmemb, size_t size)
{
    void *mem = test_malloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL test_free(void *mem)
{
    BlockHeader *block;

    if (!mem) {
        return;
    }
    block = (BlockHeader *)mem - 1;
    --allocated_blocks;
    if (keep_freed_blocks && num_freed_blocks < (int)SDL_arraysize(freed_blocks)) {
        memset(mem, 0, block->size);
        freed_blocks[num_freed_blocks++] = block;
    } else {
        original_free(block);
    }
}

static void *SDLCALL test_realloc(void *mem, size_t size)
{
    void *new_mem = test_malloc(size);

    if (new_mem && mem) {
        memcpy(new_mem, mem, SDL_min(((BlockHeader *)mem - 1)->size, size));
        test_free(mem);
    }
    return new_mem;
}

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

static void check_shown_label(SDL_TrayEntry *entry, UINT pos, const char *expected)
{
    char shown[32] = "";

    GetMenuStringA(entry->parent->hMenu, pos, shown, sizeof(shown), MF_BYPOSITION);
    CHECK(SDL_strcmp(shown, expected) == 0);
    if (SDL_strcmp(shown, expected) != 0) {
        printf("expected '%s', Windows shows '%s'\n", expected, shown);
    }
}

static void check_label(SDL_TrayEntry *entry, UINT pos, const char *expected)
{
    const char *label = SDL_GetTrayEntryLabel(entry);

    CHECK(label && SDL_strcmp(label, expected) == 0);
    check_shown_label(entry, pos, expected);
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

/* The new label can be a part of the current one */
static void part_of_label(void)
{
    static char long_label[5000];
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    SDL_TrayEntry *entry = SDL_InsertTrayEntryAt(menu, -1, "* Unsaved & new", SDL_TRAYENTRY_BUTTON);
    const char *label;

    REQUIRE(entry != NULL);
    SDL_SetTrayEntryLabel(entry, SDL_GetTrayEntryLabel(entry) + 2);
    label = SDL_GetTrayEntryLabel(entry);
    CHECK(label && SDL_strcmp(label, "Unsaved & new") == 0);
    check_shown_label(entry, 0, "Unsaved && new");

    SDL_SetTrayEntryLabel(entry, SDL_GetTrayEntryLabel(entry));
    check_shown_label(entry, 0, "Unsaved && new");

    /* SDL only keeps the start of a long one */
    SDL_memset(long_label, 'x', sizeof(long_label) - 1);
    SDL_SetTrayEntryLabel(entry, long_label);
    label = SDL_GetTrayEntryLabel(entry);
    REQUIRE(label != NULL);
    CHECK_INT(SDL_strlen(label), 4095);
    SDL_SetTrayEntryLabel(entry, label + 4090);
    check_label(entry, 0, "xxxxx");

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

static void insert_out_of_memory(void)
{
    static const SDL_TrayEntryFlags types[] = { SDL_TRAYENTRY_BUTTON, SDL_TRAYENTRY_SUBMENU };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    int i, failures;

    REQUIRE(SDL_InsertTrayEntryAt(menu, -1, "First", SDL_TRAYENTRY_BUTTON) != NULL);

    /* The first error of a thread allocates memory that stays */
    SDL_SetError("Test");

    for (i = 0; i < (int)SDL_arraysize(types); ++i) {
        SDL_TrayEntry *entry = NULL;

        /* Let each allocation of the function fail once */
        for (failures = 0; failures < 100 && !entry; ++failures) {
            const int blocks_before = allocated_blocks;

            keep_freed_blocks = true;
            allocations_until_failure = failures;
            entry = SDL_InsertTrayEntryAt(menu, 0, "Second", types[i]);
            allocations_until_failure = -1;
            keep_freed_blocks = false;

            if (!entry) {
                CHECK_INT(allocated_blocks, blocks_before);
                check_order(menu, "First ");
            }
            while (num_freed_blocks > 0) {
                original_free(freed_blocks[--num_freed_blocks]);
            }
        }
        CHECK(failures > 3);
        REQUIRE(entry != NULL);
        check_order(menu, "Second First ");
        SDL_RemoveTrayEntry(entry);
    }
    destroy_tray(tray);
}

static void tooltip_out_of_memory(void)
{
    SDL_Tray *tray = create_tray();
    int i;

    /* The first error of a thread allocates memory that stays */
    SDL_SetError("Test");

    /* Let each allocation of the function fail once */
    for (i = 0; i < 100; ++i) {
        allocations_until_failure = i;
        SDL_SetTrayTooltip(tray, "New");
        allocations_until_failure = -1;
        if (SDL_wcscmp(tray->nid.szTip, L"New") == 0) {
            break;
        }
        CHECK(SDL_wcscmp(tray->nid.szTip, L"Test") == 0);
    }
    CHECK(i > 0 && i < 100);
    destroy_tray(tray);
}

/* An entry that isn't in the menu must not be in the list of SDL, either */
static void insert_into_full_menu(void)
{
    static const struct
    {
        const char *label;
        SDL_TrayEntryFlags flags;
    } entries[] = {
        { "Button", SDL_TRAYENTRY_BUTTON },
        { "Submenu", SDL_TRAYENTRY_SUBMENU },
        { NULL, SDL_TRAYENTRY_BUTTON }
    };
    SDL_Tray *tray = create_tray();
    SDL_TrayMenu *menu = SDL_GetTrayMenu(tray);
    const SDL_TrayEntry **list;
    int i, j;

    for (i = 0; i < 2; ++i) {
        const char *expected = (i == 0) ? "" : "First ";

        for (j = 0; j < (int)SDL_arraysize(entries); ++j) {
            SDL_TrayEntry *entry;
            int count = -1;

            SDL_ClearError();
            menu_is_full = true;
            entry = SDL_InsertTrayEntryAt(menu, 0, entries[j].label, entries[j].flags);
            menu_is_full = false;
            CHECK(entry == NULL);
            CHECK(*SDL_GetError() != '\0');

            list = SDL_GetTrayEntries(menu, &count);
            CHECK_INT(count, i);
            CHECK(list && list[i] == NULL);
            if (count == i) {
                check_order(menu, expected);
            }
        }
        if (i == 0) {
            CHECK(SDL_InsertTrayEntryAt(menu, 0, "First", SDL_TRAYENTRY_BUTTON) != NULL);
        }
    }

    destroy_tray(tray);
}

static void *create_test_tray(void)
{
    return SDL_CreateTray(NULL, "Test");
}

static BOOL CALLBACK count_tray_window(HWND hwnd, LPARAM lParam)
{
    TCHAR name[32];

    if (GetClassName(hwnd, name, SDL_arraysize(name)) && lstrcmp(name, TEXT("SDL_TRAY")) == 0) {
        ++*(int *)lParam;
    }
    return TRUE;
}

/* See ../objects */
static void create_with_full_object_table(void)
{
    SDL_Event event;
    int num_windows = 0;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    FillObjectTable(0);
    CheckCreateFails(create_test_tray);
    CHECK_INT(SDL_GetActiveTrayCount(), 0);
    EnumThreadWindows(GetCurrentThreadId(), count_tray_window, (LPARAM)&num_windows);
    CHECK_INT(num_windows, 0);
    EmptyObjectTable();

    /* The app has to quit when its last tray is gone, but these never existed */
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT), 0);

    destroy_tray(create_tray());
}

/* The hidden SDL_TRAY HWND must be WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE and non-visible
 * so Windows 11 taskbar / Task Manager never surfaces it or steals focus (#25). */
static void tray_window_exstyle_noactivate_toolwindow(void)
{
    SDL_Tray *tray = create_tray();
    LONG exstyle, style;

    REQUIRE(tray->hwnd != NULL);
    exstyle = GetWindowLong(tray->hwnd, GWL_EXSTYLE);
    style = GetWindowLong(tray->hwnd, GWL_STYLE);
    CHECK((exstyle & WS_EX_TOOLWINDOW) != 0);
    CHECK((exstyle & WS_EX_NOACTIVATE) != 0);
    CHECK((style & WS_VISIBLE) == 0);
    CHECK((style & WS_CAPTION) == 0);

    destroy_tray(tray);
}

static const RegressionCase cases[] = {
    { "entry_enabled", entry_enabled },
    { "submenu_position", submenu_position },
    { "null_label", null_label },
    { "part_of_label", part_of_label },
    { "separator_label", separator_label },
    { "many_new_entries", many_new_entries },
    { "insert_out_of_memory", insert_out_of_memory },
    { "insert_into_full_menu", insert_into_full_menu },
    { "tooltip_out_of_memory", tooltip_out_of_memory },
    { "create_with_full_object_table", create_with_full_object_table },
    { "tray_window_exstyle_noactivate_toolwindow", tray_window_exstyle_noactivate_toolwindow },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_GetOriginalMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    SDL_SetMemoryFunctions(test_malloc, test_calloc, test_realloc, test_free);

    return RunRegressionCases(argc, argv, cases);
}
