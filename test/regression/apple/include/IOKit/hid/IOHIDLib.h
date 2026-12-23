/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The types of the HID manager in SDL_iokitjoystick_c.h */
#ifndef fake_IOHIDLib_h_
#define fake_IOHIDLib_h_

#include <IOKit/IOKitLib.h>

typedef struct __IOHIDDevice *IOHIDDeviceRef;
typedef struct __IOHIDElement *IOHIDElementRef;
typedef uint32_t IOHIDElementCookie;

#endif /* fake_IOHIDLib_h_ */
