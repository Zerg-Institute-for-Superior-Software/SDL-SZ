/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A variable of an application that is linked to the static library, for the tests of the Vulkan loaders.
 *
 * A second definition would be an error for the linker. This one is weak, so the other one replaces
 * it, and the test can report that. */

extern const char *defaultPaths[];
extern const char *GetApplicationPath(void);

__attribute__((weak)) const char *defaultPaths[] = { "application" };

const char *GetApplicationPath(void)
{
    return defaultPaths[0];
}
