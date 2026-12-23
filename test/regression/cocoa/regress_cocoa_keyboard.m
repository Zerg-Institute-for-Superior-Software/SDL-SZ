/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The keyboard on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1

#include "../../../src/video/cocoa/SDL_cocoakeyboard.m"

#include "../regression.h"

@implementation SDL_CocoaVideoData

@end

Uint64 Cocoa_GetEventTimestamp(NSTimeInterval timestamp)
{
    return 0;
}

/* There is no keyboard layout */

CFStringRef kTISPropertyUnicodeKeyLayoutData;

TISInputSourceRef TISCopyCurrentKeyboardLayoutInputSource(void)
{
    return NULL;
}

void *TISGetInputSourceProperty(TISInputSourceRef source, CFStringRef key)
{
    return NULL;
}

const unsigned char *CFDataGetBytePtr(CFDataRef data)
{
    return NULL;
}

UInt8 LMGetKbdType(void)
{
    return 0;
}

UInt32 KBGetLayoutType(UInt16 keyboard_type)
{
    return 0;
}

OSStatus UCKeyTranslate(const UCKeyboardLayout *layout, UInt16 key, UInt16 action, UInt32 modifiers, UInt32 keyboard_type, UInt32 options, UInt32 *dead_key_state, UniCharCount max_length, UniCharCount *length, UniChar *string)
{
    return -1;
}

uint64_t CGEventSourceFlagsState(int state)
{
    return 0;
}

/* The video driver follows the hint for the Option key while it is active. After that its data is gone. */
static void test_option_as_alt_hint(void)
{
    static SDL_VideoDevice device;
    SDL_CocoaVideoData *data = [[SDL_CocoaVideoData alloc] init];
    int i;

    device.internal = (__bridge SDL_VideoData *)data;

    for (i = 0; i < 2; ++i) {
        CHECK(SDL_SetHint(SDL_HINT_MAC_OPTION_AS_ALT, "only_left"));
        Cocoa_InitKeyboard(&device);
        CHECK_INT(data.option_as_alt, OptionAsAltOnlyLeft);
        CHECK(SDL_SetHint(SDL_HINT_MAC_OPTION_AS_ALT, "both"));
        CHECK_INT(data.option_as_alt, OptionAsAltBoth);

        Cocoa_QuitKeyboard(&device);
        CHECK(SDL_SetHint(SDL_HINT_MAC_OPTION_AS_ALT, "none"));
        CHECK_INT(data.option_as_alt, OptionAsAltBoth);
    }

    CHECK(SDL_ResetHint(SDL_HINT_MAC_OPTION_AS_ALT));
}

static const RegressionCase cases[] = {
    { "option_as_alt_hint", test_option_as_alt_hint },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
