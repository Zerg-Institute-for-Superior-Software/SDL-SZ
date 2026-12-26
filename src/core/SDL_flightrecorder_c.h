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

#ifndef SDL_flightrecorder_c_h_
#define SDL_flightrecorder_c_h_

#include "SDL_internal.h"

/* Active domain/mode hook bits for single-load fast-path gating.
 * When SDL_flight_recorder_active_mask == 0 (default), all subsystem hooks
 * bypass immediately with zero locks and zero heap allocations. */
#define SDL_FR_HOOK_EVENTS_RECORD  (1 << 0)
#define SDL_FR_HOOK_EVENTS_REPLAY  (1 << 1)
#define SDL_FR_HOOK_CLOCK_RECORD   (1 << 2)
#define SDL_FR_HOOK_CLOCK_REPLAY   (1 << 3)
#define SDL_FR_HOOK_RANDOM_RECORD  (1 << 4)
#define SDL_FR_HOOK_RANDOM_REPLAY  (1 << 5)
#define SDL_FR_HOOK_ASYNCIO_RECORD (1 << 6)
#define SDL_FR_HOOK_ASYNCIO_REPLAY (1 << 7)
#define SDL_FR_HOOK_DUMP_ON_ASSERT (1 << 8)

extern SDL_AtomicInt SDL_flight_recorder_active_mask;

#if defined(__GNUC__) || defined(__clang__)
#define SDL_FR_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define SDL_FR_UNLIKELY(x) (x)
#endif

static SDL_FORCE_INLINE int SDL_FlightRecorder_GetHookMask(void)
{
    return SDL_AtomicLoadIntRelaxed(&SDL_flight_recorder_active_mask);
}

static SDL_INLINE bool SDL_FlightRecorder_EventsHookActive(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & (SDL_FR_HOOK_EVENTS_RECORD | SDL_FR_HOOK_EVENTS_REPLAY)) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_IsRecordingEvents(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_EVENTS_RECORD) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_IsReplayingEvents(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_EVENTS_REPLAY) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_ClockHookActive(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & (SDL_FR_HOOK_CLOCK_RECORD | SDL_FR_HOOK_CLOCK_REPLAY)) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_RandomHookActive(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & (SDL_FR_HOOK_RANDOM_RECORD | SDL_FR_HOOK_RANDOM_REPLAY)) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_AsyncIOHookActive(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & (SDL_FR_HOOK_ASYNCIO_RECORD | SDL_FR_HOOK_ASYNCIO_REPLAY)) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_IsRecordingAsyncIO(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_ASYNCIO_RECORD) != 0);
}

static SDL_INLINE bool SDL_FlightRecorder_IsReplayingAsyncIO(void)
{
    return SDL_FR_UNLIKELY((SDL_FlightRecorder_GetHookMask() & SDL_FR_HOOK_ASYNCIO_REPLAY) != 0);
}

/* Lifecycle hooks called from SDL.c and SDL_assert.c */
extern void SDL_InitFlightRecorderFromHints(void);
extern void SDL_QuitFlightRecorder(void);
extern void SDL_FlightRecorder_OnAssertion(void);

/* Clock hooks called from SDL_timer.c and SDL_GetPerformance* */
extern Uint64 SDL_FlightRecorder_OnGetTicksNS(Uint64 raw_ns);
extern Uint64 SDL_FlightRecorder_OnGetPerformanceCounter(Uint64 raw_counter);
extern Uint64 SDL_FlightRecorder_OnGetPerformanceFrequency(Uint64 raw_freq);

/* PRNG hooks called from SDL_random.c */
extern Uint64 SDL_FlightRecorder_OnSrand(Uint64 requested_seed);
extern Uint64 SDL_GetRandomState_Internal(bool *out_initialized);
extern void SDL_SetRandomState_Internal(Uint64 state, bool initialized);

/* Event hooks called from SDL_events.c */
extern void SDL_FlightRecorder_OnEventAdded(const SDL_Event *event);
extern void SDL_FlightRecorder_OnPumpBarrier(void);
extern bool SDL_FlightRecorder_InjectNextEventBatch(void);
extern bool SDL_FlightRecorder_IsInjectingEvent(void);

/* AsyncIO hooks called from SDL_asyncio.c */
extern Uint64 SDL_FlightRecorder_NextAsyncIOSeqID(void);
extern void SDL_FlightRecorder_OnAsyncIOCompleted(Uint64 seq_id, const SDL_AsyncIOOutcome *outcome);
extern bool SDL_FlightRecorder_PeekExpectedAsyncIOSeqID(Uint64 *out_seq_id);
extern void SDL_FlightRecorder_ConsumeExpectedAsyncIOSeqID(void);

#endif /* SDL_flightrecorder_c_h_ */
