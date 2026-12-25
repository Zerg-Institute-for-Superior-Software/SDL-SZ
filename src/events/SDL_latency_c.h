/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_latency_c_h_
#define SDL_latency_c_h_

#include "SDL_internal.h"

extern void SDL_InitLatency(void);
extern void SDL_QuitLatency(void);
extern void SDL_LatencyOnWindowDestroyed(SDL_Window *window);

/* Ultra-fast atomic flag checked before constructing raw packets in platform input threads */
extern SDL_AtomicInt SDL_sz_raw_input_ring_enabled;

static SDL_INLINE bool SDL_LatencyRawInputActive(void)
{
    return SDL_GetAtomicInt(&SDL_sz_raw_input_ring_enabled) != 0;
}

/* Internal lock-free push helpers invoked directly by Win32 Raw Input / Linux evdev / macOS IOKit */
extern void SDL_LatencyPushRawMouseMotion(Uint64 timestamp_ns, Uint32 mouse_id, bool relative, float dx, float dy, Sint32 raw_x, Sint32 raw_y);
extern void SDL_LatencyPushRawMouseButton(Uint64 timestamp_ns, Uint32 mouse_id, Uint32 button, bool down);
extern void SDL_LatencyPushRawMouseWheel(Uint64 timestamp_ns, Uint32 mouse_id, float dx, float dy);
extern void SDL_LatencyPushRawKey(Uint64 timestamp_ns, Uint32 keyboard_id, Uint32 scancode, bool down);

/* Internal telemetry query used by SDL-SZ X-Ray HUD & Automation Bridge */
extern bool SDL_LatencyGetLatestGlobalStats(SDL_LatencyStats *stats);

/* Optional internal marker notification hook for SDL-SZ X-Ray trace exporter */
typedef void (*SDL_LatencyMarkerHook)(SDL_WindowID window_id, SDL_LatencyMarker marker, Uint64 frame_id, Uint64 timestamp_ns);
extern void SDL_LatencySetMarkerHook(SDL_LatencyMarkerHook hook);

#endif /* SDL_latency_c_h_ */
