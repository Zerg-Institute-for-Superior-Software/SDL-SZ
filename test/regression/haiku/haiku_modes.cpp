/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The display modes of the Haiku driver, with a free() that spoils what it releases. */

#include "SDL_internal.h"

#include <InterfaceKit.h>
#include "../../../src/video/haiku/SDL_bmodes.h"
#include "../../../src/video/haiku/SDL_BWin.h"

#include "haiku_modes.h"

#define free(memory) FreeModeList(memory)
#include "../../../src/video/haiku/SDL_bmodes.cc"
