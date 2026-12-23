/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of UIKit that SDL's HID code for iOS needs */
#ifndef fake_UIKit_h_
#define fake_UIKit_h_

#include <Foundation/Foundation.h>

#define UIApplicationWillResignActiveNotification @"UIApplicationWillResignActiveNotification"
#define UIApplicationDidBecomeActiveNotification  @"UIApplicationDidBecomeActiveNotification"

#endif /* fake_UIKit_h_ */
