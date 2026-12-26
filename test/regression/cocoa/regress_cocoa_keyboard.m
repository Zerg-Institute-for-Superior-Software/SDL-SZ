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

/* Committed text tracking, IME substring queries, and modifier-clean replacement for CJK reconversion (#109). */
static void test_ime_cjk_reconversion(void)
{
    SDL_Window *window;
    SDL3TranslatorResponder *responder;
    NSAttributedString *sub;
    NSRange actual;
    SDL_Event ev;
    int backspaces = 0;
    int saw_backspace_with_alt = 0;
    int saw_editing_hanja = 0;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("ime", 100, 100, 0);
    REQUIRE(window != NULL);
    REQUIRE(SDL_StartTextInput(window));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    responder = [[SDL3TranslatorResponder alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
    REQUIRE(responder != nil);

    /* 1) Commit Hangul text and verify IME can query the trailing syllable back */
    [responder insertText:@"한글" replacementRange:NSMakeRange(NSNotFound, 0)];
    CHECK_INT((int)[responder selectedRange].location, 2);
    CHECK_INT((int)[responder selectedRange].length, 0);

    actual = NSMakeRange(NSNotFound, 0);
    sub = [responder attributedSubstringForProposedRange:NSMakeRange(1, 1) actualRange:&actual];
    REQUIRE(sub != nil);
    CHECK(SDL_strcmp([[sub string] UTF8String], "글") == 0);
    CHECK_INT((int)actual.location, 1);
    CHECK_INT((int)actual.length, 1);

    /* 2) Reconversion replaces the last syllable while Option (LALT) is held:
     * synthetic backspace must clear modifiers and restore LALT afterwards. */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_SetModState(SDL_KMOD_LALT);
    [responder setMarkedText:@"漢字" selectedRange:NSMakeRange(0, 2) replacementRange:NSMakeRange(1, 1)];
    CHECK_INT((int)SDL_GetModState(), (int)SDL_KMOD_LALT);

    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_BACKSPACE) {
            ++backspaces;
            if (ev.key.mod & SDL_KMOD_ALT) {
                ++saw_backspace_with_alt;
            }
        } else if (ev.type == SDL_EVENT_TEXT_EDITING) {
            if (SDL_strcmp(ev.edit.text, "漢字") == 0) {
                ++saw_editing_hanja;
            }
        }
    }
    CHECK_INT(backspaces, 1);
    CHECK_INT(saw_backspace_with_alt, 0);
    CHECK_INT(saw_editing_hanja, 1);
    SDL_SetModState(SDL_KMOD_NONE);

    /* Only "한" remains in committed text while "漢字" is marked */
    sub = [responder attributedSubstringForProposedRange:NSMakeRange(0, 10) actualRange:&actual];
    REQUIRE(sub != nil);
    CHECK(SDL_strcmp([[sub string] UTF8String], "한") == 0);
    CHECK_INT((int)actual.location, 0);
    CHECK_INT((int)actual.length, 1);

    /* 3) Commit replacement, then deleteBackward: trims last character, and newline resets buffer */
    [responder insertText:@"漢" replacementRange:NSMakeRange(NSNotFound, 0)];
    CHECK_INT((int)[responder selectedRange].location, 2);

    [responder doCommandBySelector:@selector(deleteBackward:)];
    CHECK_INT((int)[responder selectedRange].location, 1);
    sub = [responder attributedSubstringForProposedRange:NSMakeRange(0, 10) actualRange:&actual];
    REQUIRE(sub != nil);
    CHECK(SDL_strcmp([[sub string] UTF8String], "한") == 0);

    [responder doCommandBySelector:@selector(insertNewline:)];
    CHECK_INT((int)[responder selectedRange].location, 0);
    CHECK([responder attributedSubstringForProposedRange:NSMakeRange(0, 1) actualRange:&actual] == nil);

    /* 4) Out-of-bounds / overflowing ranges and long streams are handled safely */
    [responder insertText:@"abc" replacementRange:NSMakeRange(NSNotFound, 0)];
    [responder setMarkedText:@"x" selectedRange:NSMakeRange(100, 50) replacementRange:NSMakeRange(99, 5)];
    [responder unmarkText];
    CHECK([responder attributedSubstringForProposedRange:NSMakeRange(NSNotFound, 1) actualRange:&actual] == nil);

    for (int i = 0; i < 600; ++i) {
        [responder insertText:@"0123456789" replacementRange:NSMakeRange(NSNotFound, 0)];
    }
    CHECK([responder selectedRange].location <= SDL_COCOA_MAX_COMMITTED_TEXT_UNITS);

    SDL_StopTextInput(window);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "option_as_alt_hint", test_option_as_alt_hint },
    { "ime_cjk_reconversion", test_ime_cjk_reconversion },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
