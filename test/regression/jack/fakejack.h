/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A JACK server and client library in one, controlled by the tests. It has no threads: the callbacks of
   the client run when the test calls a FakeJack function. */

#ifndef fakejack_h_
#define fakejack_h_

#include <SDL3/SDL.h>
#include <jack/jack.h>

#define FAKEJACK_MAX_CHANNELS 8
#define FAKEJACK_MAX_FRAMES   4096

typedef enum FakeJackCall
{
    FAKEJACK_NONE,
    FAKEJACK_PORT_REGISTER,
    FAKEJACK_SET_BUFFER_SIZE_CALLBACK,
    FAKEJACK_SET_SAMPLE_RATE_CALLBACK,
    FAKEJACK_SET_PROCESS_CALLBACK,
    FAKEJACK_ACTIVATE,
    FAKEJACK_CONNECT
} FakeJackCall;

typedef struct FakeJackServer
{
    int num_channels;         /* the sound card has this many audio ports to play on, and as many to record from */
    bool has_midi;            /* it has a MIDI port in each direction */
    jack_nframes_t buffer_size;
    FakeJackCall failing_call; /* this function fails. If the client calls it for each port, it only fails for the last one. */

    float played[FAKEJACK_MAX_CHANNELS][FAKEJACK_MAX_FRAMES];   /* what the client wrote for each physical port in the last cycle */
    float recorded[FAKEJACK_MAX_CHANNELS][FAKEJACK_MAX_FRAMES]; /* what the client gets from each physical port */

    /* What the client has in use */
    int num_clients;
    int num_ports;
    int num_blocks; /* memory from the library that needs jack_free() */
} FakeJackServer;

extern FakeJackServer fakejack;

/* Runs one cycle with all active clients. Returns the number of clients. */
extern int FakeJack_Process(void);

/* Changes the buffer size, as "jack_bufsize" does it. */
extern void FakeJack_SetBufferSize(jack_nframes_t nframes);

#endif /* fakejack_h_ */
