/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A PulseAudio server and client library in one, controlled by the tests. */

#ifndef fakepulse_h_
#define fakepulse_h_

#include <SDL3/SDL.h>
#include <pulse/pulseaudio.h>

/* A sink or a source. The two have separate index spaces, as on a real server. */
typedef struct FakePulseDevice
{
    const char *name; /* NULL if this entry is unused */
    const char *description;
    uint32_t index;
} FakePulseDevice;

#define FAKEPULSE_MAX_DEVICES 8

typedef struct FakePulseServer
{
    FakePulseDevice sinks[FAKEPULSE_MAX_DEVICES];
    FakePulseDevice sources[FAKEPULSE_MAX_DEVICES];
    const char *default_sink;   /* NULL if there is none */
    const char *default_source; /* NULL if there is none */
    bool server_info_error; /* answer with an error when the client asks for the defaults */
    uint32_t tlength_factor;       /* grant a larger playback buffer than requested if this isn't 0 */
    bool kill_stream_before_write; /* a playback stream fails when the client is about to write to it */
    bool suspended; /* sinks and sources don't transfer data, like after "pactl suspend-sink" */
} FakePulseServer;

/* Hold the lock to change this once SDL is initialized. */
extern FakePulseServer fakepulse;

extern void FakePulse_Lock(void);
extern void FakePulse_Unlock(void);

/* Tells the clients about a change, for example PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_NEW */
extern void FakePulse_SendEvent(pa_subscription_event_type_t type, uint32_t index);

/* The number of threads that wait for a signal of the main loop and won't return before they get one */
extern int FakePulse_GetNumWaitingThreads(void);

/* The number of streams that the client has connected to a sink or source */
extern int FakePulse_GetNumStreams(void);

#endif /* fakepulse_h_ */
