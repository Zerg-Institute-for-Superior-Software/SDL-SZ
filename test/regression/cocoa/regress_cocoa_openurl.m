/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Opening URLs on macOS */

#include "SDL_internal.h"

#define SDL_PLATFORM_MACOS 1

/* This takes the place of the function for the host */
#include "../../../src/misc/macos/SDL_sysurl.m"

#include "../regression.h"

static char opened_url[64];
static OSStatus open_status;

/* There is no URL without any text, or if the bytes are no text in this encoding */
CFURLRef CFURLCreateWithBytes(void *allocator, const UInt8 *bytes, CFIndex length, CFStringEncoding encoding, CFURLRef base)
{
    NSString *string;

    CHECK_INT(encoding, kCFStringEncodingUTF8);
    CHECK(base == NULL);
    string = [[NSString alloc] initWithBytes:bytes length:length encoding:NSUTF8StringEncoding];
    if ([string length] == 0) {
        return NULL;
    }
    return (__bridge_retained CFURLRef)[NSURL URLWithString:string];
}

OSStatus LSOpenCFURLRef(CFURLRef url, CFURLRef *launched_url)
{
    if (!url) {
        return -50; /* paramErr */
    }
    SDL_strlcpy(opened_url, [[(__bridge NSURL *)url absoluteString] UTF8String], sizeof(opened_url));
    return open_status;
}

static void check_url(const char *url, bool result)
{
    SDL_zeroa(opened_url);
    SDL_ClearError();
    CHECK(SDL_OpenURL(url) == result);
    CHECK((*SDL_GetError() == '\0') == result);
    CHECK_INT(FakeObjC_CountObjects("NSURL"), 0);
}

/* A URL can come from anywhere, like a file or another user. */
static void test_invalid_url(void)
{
    check_url("https://www.libsdl.org/", true);
    CHECK(SDL_strcmp(opened_url, "https://www.libsdl.org/") == 0);

    open_status = -10814; /* kLSApplicationNotFoundErr */
    check_url("unknown://test", false);
    open_status = noErr;

    check_url("", false);
    check_url("https://www.libsdl.org/\xff\xfe", false);
    CHECK(opened_url[0] == '\0');
}

static const RegressionCase cases[] = {
    { "invalid_url", test_invalid_url },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
