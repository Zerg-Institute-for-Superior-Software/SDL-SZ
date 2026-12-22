/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The paths for the files of an application on macOS and iOS */

#include "SDL_internal.h"

#include <Foundation/Foundation.h>
#include <sys/stat.h>

/* The library already has these functions for this system */
#define SDL_SYS_GetBasePath   Cocoa_GetBasePath
#define SDL_SYS_GetExeName    Cocoa_GetExeName
#define SDL_SYS_GetPrefPath   Cocoa_GetPrefPath
#define SDL_SYS_GetCachePath  Cocoa_GetCachePath
#define SDL_SYS_GetUserFolder Cocoa_GetUserFolder

/* There is no such home directory, don't create anything */
#define mkdir(path, mode) 0

#define SDL_FILESYSTEM_COCOA 1
#include "../../../src/filesystem/cocoa/SDL_sysfilesystem.m"

#include "../regression.h"

NSArray *NSSearchPathForDirectoriesInDomains(NSSearchPathDirectory directory, NSSearchPathDomainMask domainMask, BOOL expandTilde)
{
    CHECK_INT(domainMask, NSUserDomainMask);
    CHECK(expandTilde);

    switch (directory) {
    case NSApplicationSupportDirectory:
        return @[ @"/Users/test/Library/Application Support" ];
    case NSCachesDirectory:
        return @[ @"/Users/test/Library/Caches" ];
    default:
        return @[];
    }
}

static void check_path(char *path, const char *expected)
{
    REQUIRE(path != NULL);
    if (SDL_strcmp(path, expected) != 0) {
        printf("the path is %s\n", path);
    }
    CHECK(SDL_strcmp(path, expected) == 0);
    SDL_free(path);
}

/* The system can delete cached files at any time, and so can the user, so they are not with the saved games. */
static void test_cache_path(void)
{
    check_path(Cocoa_GetCachePath("Company", "Game"), "/Users/test/Library/Caches/Company/Game/");
    check_path(Cocoa_GetCachePath("", "Game"), "/Users/test/Library/Caches/Game/");

    check_path(Cocoa_GetPrefPath("Company", "Game"), "/Users/test/Library/Application Support/Company/Game/");
    check_path(Cocoa_GetPrefPath("", "Game"), "/Users/test/Library/Application Support/Game/");
}

static const RegressionCase cases[] = {
    { "cache_path", test_cache_path },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
