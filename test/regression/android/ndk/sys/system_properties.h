/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of Android's C library that SDL uses. The tests define the function. */
#ifndef fake_system_properties_h_
#define fake_system_properties_h_

#define PROP_VALUE_MAX 92

int __system_property_get(const char *name, char *value);

#endif /* fake_system_properties_h_ */
