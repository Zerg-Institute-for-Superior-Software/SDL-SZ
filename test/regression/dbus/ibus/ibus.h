/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The constants of ibustypes.h that SDL uses */
#ifndef fake_ibus_h_
#define fake_ibus_h_

#include <limits.h> /* included by GLib in the real header */

enum
{
    IBUS_SHIFT_MASK = 1 << 0,
    IBUS_LOCK_MASK = 1 << 1,
    IBUS_CONTROL_MASK = 1 << 2,
    IBUS_MOD1_MASK = 1 << 3,
    IBUS_MOD2_MASK = 1 << 4,
    IBUS_MOD5_MASK = 1 << 7,
    IBUS_SUPER_MASK = 1 << 26,
    IBUS_META_MASK = 1 << 28
};

enum
{
    IBUS_CAP_PREEDIT_TEXT = 1 << 0,
    IBUS_CAP_FOCUS = 1 << 3
};

#endif /* fake_ibus_h_ */
