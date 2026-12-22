/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Emscripten's header that the tests need */

#ifndef fake_emscripten_html5_h_
#define fake_emscripten_html5_h_

#include <stdbool.h>

typedef int EMSCRIPTEN_RESULT;

#define EMSCRIPTEN_RESULT_SUCCESS       0
#define EMSCRIPTEN_RESULT_NOT_SUPPORTED -1

/* The times are infinite if they are unknown or don't apply, and the level is between 0 and 1 */
typedef struct EmscriptenBatteryEvent
{
    double chargingTime;
    double dischargingTime;
    double level;
    bool charging;
} EmscriptenBatteryEvent;

EMSCRIPTEN_RESULT emscripten_get_battery_status(EmscriptenBatteryEvent *batteryState);

#endif /* fake_emscripten_html5_h_ */
