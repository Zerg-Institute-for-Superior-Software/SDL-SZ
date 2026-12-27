/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Message boxes on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoamessagebox.m"

#include "../regression.h"

@implementation SDL_CocoaWindowData
@end

static NSModalResponse modal_response;
static NSWindow *sheet_parent;

@implementation NSApplication (SheetTest)
- (NSModalResponse)runModalForWindow:(NSWindow *)window
{
    return modal_response;
}
- (void)stopModalWithCode:(NSModalResponse)code
{
    modal_response = code;
}
@end

@implementation NSAlert (SheetTest)
- (void)beginSheetModalForWindow:(NSWindow *)window completionHandler:(void (^)(NSModalResponse code))handler
{
    sheet_parent = window;
    handler([self runModal]);
}
@end

static void test_sheet(void)
{
    SDL_Window parent;
    SDL_CocoaWindowData *data = [SDL_CocoaWindowData new];
    data.nswindow = [NSWindow new];
    SDL_zero(parent);
    parent.internal = (__bridge SDL_WindowData *)data;
    [NSApplication sharedApplication];
    [NSAlert setFakeClickedButton:@"OK"];
    SDL3MessageBoxPresenter *presenter = [[SDL3MessageBoxPresenter alloc] initWithParentWindow:&parent];
    NSAlert *alert = [NSAlert new];
    [presenter showAlert:alert];
    CHECK(sheet_parent == data.nswindow);
    CHECK(!data.nswindow.orderedOut);
    CHECK(alert.window.orderedOut);
    CHECK_INT(presenter->clicked, NSAlertFirstButtonReturn);
}

void Cocoa_RegisterApp(void)
{
}

static int show_message_box(SDL_MessageBoxFlags flags, const SDL_MessageBoxButtonData *buttons, int num_buttons, NSString *click)
{
    SDL_MessageBoxData data;
    int button = 12345;

    SDL_zero(data);
    data.flags = flags;
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = num_buttons;
    data.buttons = buttons;
    [NSAlert setFakeClickedButton:click];
    CHECK(Cocoa_ShowMessageBox(&data, &button));
    CHECK([NSAlert lastAlertWindow].orderedOut);
    return button;
}

/* A message box can have no buttons, then there is no button that was hit. */
static void test_no_buttons(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 10, "Yes" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 20, "No" },
        { 0, 30, "Help" },
    };
    const SDL_MessageBoxFlags right_to_left = SDL_MESSAGEBOX_WARNING | SDL_MESSAGEBOX_BUTTONS_RIGHT_TO_LEFT;

    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 3, @"Yes"), 10);
    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 3, @"Help"), 30);
    CHECK_INT(show_message_box(right_to_left, buttons, 3, @"Yes"), 10);
    CHECK_INT(show_message_box(right_to_left, buttons, 3, @"Help"), 30);

    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 0, @"OK"), -1);
    CHECK_INT(show_message_box(right_to_left, &buttons[1], 0, @"OK"), -1);
    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, NULL, 0, @"OK"), -1);
}

static const RegressionCase cases[] = {
    { "sheet", test_sheet },
    { "no_buttons", test_no_buttons },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
