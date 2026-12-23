/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/
#ifndef driverclock_h_
#define driverclock_h_

/* Some drivers are built with this instead of SDL_GetTicks(). The test can put it forward, but it
 * also runs by itself, because the drivers wait for replies. */
extern Uint64 DriverClock_GetTicks(void);

#endif /* driverclock_h_ */
