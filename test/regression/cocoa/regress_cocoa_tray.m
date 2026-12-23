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

/* The user */

extern void FakeObjC_SendMessage(id receiver, SEL selector, id argument);

static NSEvent *current_event;
static NSWindow *status_window; /* The one that the button of the status item is in */
static id delayed_target;
static SEL delayed_selector;
static int num_popups;

/* A click with a button of the mouse, 0 is the left one */
@interface ClickEvent : NSEvent
{
    NSInteger button;
}
@end

@implementation ClickEvent

- (instancetype)initWithButton:(NSInteger)value
{
    self = [super init];
    button = value;
    return self;
}

- (NSEventType)type
{
    return (button == 0) ? NSEventTypeLeftMouseUp : (button == 1) ? NSEventTypeRightMouseUp : NSEventTypeOtherMouseUp;
}

- (NSInteger)buttonNumber
{
    return button;
}

- (NSPoint)locationInWindow
{
    return NSMakePoint(5, 5);
}

- (NSWindow *)window
{
    return status_window;
}

@end

@interface NSEvent (User)
@end

@implementation NSEvent (User)

+ (NSPoint)mouseLocation
{
    return NSMakePoint(5, 5);
}

@end

@interface NSWindow (User)
@end

@implementation NSWindow (User)

- (NSPoint)convertPointToScreen:(NSPoint)point
{
    return point;
}

@end

@interface NSStatusBarButton (User)
@end

@implementation NSStatusBarButton (User)

- (NSWindow *)window
{
    return status_window;
}

- (NSRect)bounds
{
    return NSMakeRect(0, 0, 22, 22);
}

- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView *)view
{
    return point;
}

@end

@interface NSApplication (User)
@end

@implementation NSApplication (User)

- (NSEvent *)currentEvent
{
    return current_event;
}

@end

@interface NSObject (User)
@end

@implementation NSObject (User)

/* This retains the object until the method was called */
- (void)performSelector:(SEL)selector withObject:(id)argument afterDelay:(NSTimeInterval)delay
{
    delayed_target = self;
    delayed_selector = selector;
}

@end

@interface NSStatusItem (User)
@end

@implementation NSStatusItem (User)

/* The user opens the menu, closes it, and has selected the first entry. The status item and the menu
 * have to exist until this returns. Cocoa isn't compiled with ARC, so nothing here retains them. */
- (void)popUpStatusItemMenu:(__unsafe_unretained NSMenu *)menu
{
    ++num_popups;
    @autoreleasepool {
        [menu.delegate menuWillOpen:menu];
    }
    REQUIRE(FakeObjC_CountObjects("NSStatusItem") == 1);
    REQUIRE(FakeObjC_CountObjects("NSMenu") == 1);
    @autoreleasepool {
        [menu.delegate menuDidClose:menu];
    }
    REQUIRE(FakeObjC_CountObjects("NSStatusItem") == 1);
    REQUIRE(FakeObjC_CountObjects("NSMenu") == 1);
    @autoreleasepool {
        NSMenuItem *item = [menu itemAtIndex:0];

        FakeObjC_SendMessage(item.target, item.action, item);
    }
    REQUIRE(FakeObjC_CountObjects("NSStatusItem") == 1);
    REQUIRE(FakeObjC_CountObjects("NSMenu") == 1);
}

@end

/* What Cocoa does with a click on the status item. The item has to exist until this is done. */
static void send_click(SDL_Tray *tray, NSInteger button)
{
    status_window = [[NSWindow alloc] init];
    @autoreleasepool {
        NSStatusBarButton *status_button = tray->statusItem.button;
        ClickEvent *event = [[ClickEvent alloc] initWithButton:button];

        if (button < 2) {
            current_event = event;
            FakeObjC_SendMessage(status_button.target, status_button.action, status_button);
            current_event = nil;
        } else {
            /* The button doesn't have an action for this one */
            CHECK([NSEvent sendFakeEventToMonitor:event] == event);
        }
        CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 1);
    }
    status_window = nil;
}

/* What Cocoa does in the event loop after SDL_ShowTrayMenu() */
static void send_delayed_message(void)
{
    @autoreleasepool {
        id target = delayed_target;

        delayed_target = nil;
        FakeObjC_SendMessage(target, delayed_selector, nil);
        CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 1);
    }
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

typedef enum
{
    DESTROY_NEVER,
    DESTROY_WHEN_OPENED,
    DESTROY_WHEN_CLOSED,
    DESTROY_WHEN_SELECTED
} DestroyTime;

typedef struct MenuTest
{
    SDL_Tray *tray;
    DestroyTime destroy_time;
    int num_opened;
    int num_closed;
    int num_selected;
} MenuTest;

static void destroy_tray_at(MenuTest *test, DestroyTime destroy_time)
{
    if (test->destroy_time == destroy_time) {
        /* A callback of an Objective-C application can have a pool of its own */
        @autoreleasepool {
            SDL_DestroyTray(test->tray);
        }
        CHECK_INT(SDL_GetActiveTrayCount(), 0);
    }
}

static void SDLCALL menu_test_opened(void *userdata, SDL_TrayMenu *menu, bool open)
{
    MenuTest *test = (MenuTest *)userdata;

    if (open) {
        ++test->num_opened;
        destroy_tray_at(test, DESTROY_WHEN_OPENED);
    } else {
        ++test->num_closed;
        destroy_tray_at(test, DESTROY_WHEN_CLOSED);
    }
}

static void SDLCALL menu_test_selected(void *userdata, SDL_TrayEntry *entry)
{
    MenuTest *test = (MenuTest *)userdata;

    ++test->num_selected;
    destroy_tray_at(test, DESTROY_WHEN_SELECTED);
}

/* Opens the menu once, and destroys the tray in one of the callbacks */
static void use_menu(DestroyTime destroy_time, bool delayed)
{
    MenuTest test;

    SDL_zero(test);
    test.destroy_time = destroy_time;
    num_popups = 0;

    @autoreleasepool {
        SDL_TrayMenu *menu;
        SDL_TrayEntry *entry;

        test.tray = SDL_CreateTray(NULL, "Test");
        REQUIRE(test.tray != NULL);
        menu = SDL_CreateTrayMenu(test.tray);
        REQUIRE(menu != NULL);
        entry = SDL_InsertTrayEntryAt(menu, -1, "Quit", SDL_TRAYENTRY_BUTTON);
        REQUIRE(entry != NULL);
        SDL_SetTrayEntryCallback(entry, menu_test_selected, &test);
        CHECK(SDL_SetTrayMenuOpenCallback(menu, menu_test_opened, &test));
    }

    if (delayed) {
        CHECK(SDL_ShowTrayMenu(test.tray, NULL));
        CHECK_INT(num_popups, 0);
        send_delayed_message();
    } else {
        send_click(test.tray, 0);
    }
    CHECK_INT(num_popups, 1);
    CHECK_INT(test.num_opened, 1);
    CHECK_INT(test.num_closed, destroy_time != DESTROY_WHEN_OPENED);
    CHECK_INT(test.num_selected, destroy_time == DESTROY_NEVER || destroy_time == DESTROY_WHEN_SELECTED);

    if (destroy_time == DESTROY_NEVER) {
        CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 1);
        CHECK_INT(FakeObjC_CountObjects("NSMenu"), 1);
        @autoreleasepool {
            SDL_DestroyTray(test.tray);
        }
    }
    CHECK_INT(SDL_GetActiveTrayCount(), 0);
    CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 0);
    CHECK_INT(FakeObjC_CountObjects("NSMenu"), 0);
    CHECK_INT(FakeObjC_CountObjects("NSMenuItem"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDLMenuDelegate"), 0);
}

/* A callback can destroy the tray while Cocoa works with the menu. After that no callback is called. */
static void test_destroy_with_open_menu(void)
{
    int delayed;

    for (delayed = 0; delayed < 2; ++delayed) {
        use_menu(DESTROY_NEVER, delayed != 0);
        use_menu(DESTROY_WHEN_SELECTED, delayed != 0);
        use_menu(DESTROY_WHEN_CLOSED, delayed != 0);
        use_menu(DESTROY_WHEN_OPENED, delayed != 0);
    }
}

/* The status item is gone after its tray was destroyed. */
static void test_status_item(void)
{
    SDL_Tray *trays[2];

    @autoreleasepool {
        trays[0] = SDL_CreateTray(NULL, "First");
        trays[1] = SDL_CreateTray(NULL, "Second");
        REQUIRE(trays[0] != NULL && trays[1] != NULL);
    }
    CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 2);
    CHECK_INT(FakeObjC_CountObjects("NSStatusBarButton"), 2);

    @autoreleasepool {
        SDL_DestroyTray(trays[0]);
    }
    CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 1);
    CHECK_INT(FakeObjC_CountObjects("NSStatusBarButton"), 1);
    CHECK(SDL_GetTrayVisible(trays[1]));

    @autoreleasepool {
        SDL_DestroyTray(trays[1]);
    }
    CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 0);
    CHECK_INT(FakeObjC_CountObjects("NSStatusBarButton"), 0);
    CHECK_INT(FakeObjC_CountObjects("SDLTrayCallbackHandler"), 0);
}

static int num_clicks;
static bool destroy_when_clicked;

static void SDLCALL tray_clicked(void *userdata, SDL_Tray *tray, const SDL_FPoint *position)
{
    ++num_clicks;
    CHECK_INT(position->x, 5);
    CHECK_INT(position->y, 895);
    if (destroy_when_clicked) {
        @autoreleasepool {
            SDL_DestroyTray(tray);
        }
    }
}

/* The callbacks for clicks can destroy the tray. The status item exists until Cocoa is done with the click. */
static void test_destroy_when_clicked(void)
{
    static const char *const callbacks[] = {
        SDL_PROP_TRAY_CREATE_ACTIVATE_CALLBACK_POINTER,
        SDL_PROP_TRAY_CREATE_CONTEXT_MENU_CALLBACK_POINTER,
        SDL_PROP_TRAY_CREATE_SECONDARY_ACTIVATE_CALLBACK_POINTER
    };
    int button;

    for (button = 0; button < (int)SDL_arraysize(callbacks); ++button) {
        SDL_Tray *tray;

        @autoreleasepool {
            SDL_PropertiesID props = SDL_CreateProperties();

            CHECK(SDL_SetPointerProperty(props, callbacks[button], (void *)tray_clicked));
            tray = SDL_CreateTrayWithProperties(props);
            REQUIRE(tray != NULL);
            SDL_DestroyProperties(props);
        }

        num_clicks = 0;
        destroy_when_clicked = false;
        send_click(tray, button);
        CHECK_INT(num_clicks, 1);
        CHECK_INT(SDL_GetActiveTrayCount(), 1);
        CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 1);

        destroy_when_clicked = true;
        send_click(tray, button);
        CHECK_INT(num_clicks, 2);
        CHECK_INT(SDL_GetActiveTrayCount(), 0);
        CHECK_INT(FakeObjC_CountObjects("NSStatusItem"), 0);
    }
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
    { "destroy_with_open_menu", test_destroy_with_open_menu },
    { "status_item", test_status_item },
    { "destroy_when_clicked", test_destroy_when_clicked },
    { "create_with_full_object_table", test_create_with_full_object_table },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
