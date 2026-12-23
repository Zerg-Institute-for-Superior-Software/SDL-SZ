/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Message boxes on iOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_IOS        1
#define SDL_VIDEO_DRIVER_UIKIT  1

#include "../../../src/video/uikit/SDL_uikitmessagebox.m"

#include "../regression.h"

UIWindowScene *UIKit_GetActiveWindowScene(void)
{
    return nil;
}

void UIKit_ForceUpdateHomeIndicator(void)
{
}

static int show_message_box(SDL_MessageBoxFlags flags, const SDL_MessageBoxButtonData *buttons, int num_buttons, NSString *action)
{
    SDL_MessageBoxData data;
    int button = 12345;

    SDL_zero(data);
    data.flags = flags;
    data.title = "Title";
    data.message = "Message";
    data.numbuttons = num_buttons;
    data.buttons = buttons;
    [NSRunLoop setFakeEvent:^{
        CHECK(UIKit_ShowingMessageBox());
        REQUIRE([UIAlertController performFakeAction:action]);
    }];
    CHECK(UIKit_ShowMessageBox(&data, &button));
    CHECK(!UIKit_ShowingMessageBox());
    return button;
}

/* A message box can have no buttons, but it has to be possible to close it. */
static void test_no_buttons(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 10, "Yes" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 20, "No" },
        { 0, 30, "Help" },
    };
    const SDL_MessageBoxFlags right_to_left = SDL_MESSAGEBOX_WARNING | SDL_MESSAGEBOX_BUTTONS_RIGHT_TO_LEFT;

    [UIScreen setFakeScreens:@[ [[UIScreen alloc] init] ]];

    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 3, @"Yes"), 10);
    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 3, @"Help"), 30);
    CHECK_INT(show_message_box(right_to_left, buttons, 3, @"Yes"), 10);
    CHECK_INT(show_message_box(right_to_left, buttons, 3, @"Help"), 30);

    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, buttons, 0, @"OK"), -1);
    CHECK_INT(show_message_box(right_to_left, &buttons[1], 0, @"OK"), -1);
    CHECK_INT(show_message_box(SDL_MESSAGEBOX_ERROR, NULL, 0, @"OK"), -1);
}

static const RegressionCase cases[] = {
    { "no_buttons", test_no_buttons },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
