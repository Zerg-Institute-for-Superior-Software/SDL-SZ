/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the common code of keyboards, mice, touch devices and pens, with
   the internal functions that the video drivers call. */

#include "SDL_internal.h"
#include "events/imKStoUCS.h"

#include "regression.h"

static void keysym_without_unicode(void)
{
#if defined(SDL_VIDEO_DRIVER_X11) || defined(SDL_VIDEO_DRIVER_WAYLAND)
    Uint32 keysym;

    /* The Arabic keysyms are between 0x590 and 0x5fe */
    CHECK_INT(SDL_KeySymToUcs4(0x590), 0x6f0);
    CHECK_INT(SDL_KeySymToUcs4(0x5c7), 0x627);
    CHECK_INT(SDL_KeySymToUcs4(0x5fe), 0x6c1);
    for (keysym = 0x500; keysym < 0x590; ++keysym) {
        CHECK_INT(SDL_KeySymToUcs4(keysym), 0);
    }
    for (keysym = 0x5ff; keysym < 0x600; ++keysym) {
        CHECK_INT(SDL_KeySymToUcs4(keysym), 0);
    }
#else
    SKIP("there are no keysyms without X11 and Wayland");
#endif
}

static const RegressionCase cases[] = {
    { "keysym_without_unicode", keysym_without_unicode },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
