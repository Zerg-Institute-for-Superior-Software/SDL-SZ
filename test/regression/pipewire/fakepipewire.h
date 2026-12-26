/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A PipeWire daemon and client library in one, controlled by the tests. */

#ifndef fakepipewire_h_
#define fakepipewire_h_

#include <SDL3/SDL.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

/* A sink or a source */
typedef struct FakePipeWireNode
{
    uint32_t id; /* 0 if this entry is unused */
    const char *media_class;
    const char *name;
    const char *description;
    enum spa_audio_format format; /* 0 if it has none, like a suspended node */
    uint32_t rate;                /* active SPA_PARAM_Format rate (default 48000 if 0) */
    uint32_t enum_range_default;  /* if non-zero, also emit SPA_PARAM_EnumFormat Range with this default */
    uint32_t enum_choice_rate;    /* if non-zero, also emit SPA_PARAM_EnumFormat Enum with this default */
    const char *prop_audio_rate;  /* if non-NULL, emit PW_KEY_AUDIO_RATE in node props */
} FakePipeWireNode;

#define FAKEPIPEWIRE_MAX_NODES 8

typedef struct FakePipeWireServer
{
    /* What the client finds when it connects */
    FakePipeWireNode nodes[FAKEPIPEWIRE_MAX_NODES];
    const char *default_sink;   /* the JSON value of default.audio.sink */
    const char *default_source; /* the JSON value of default.audio.source */

    bool connection_lost; /* the daemon quits right after it has accepted the connection */
    bool manual_playback; /* if true, playback process() only runs via FakePipeWire_Play() */
    bool fail_set_control; /* if true, pw_stream_set_control returns -EINVAL */
    void (*context_hook)(void); /* called when the client creates a context */

    /* What the client did */
    struct spa_audio_info_raw stream_format; /* the format of the newest stream */
    uint32_t last_control_channels;
    float last_control_gain;
} FakePipeWireServer;

extern FakePipeWireServer fakepipewire;

/* Changes default.audio.sink. If started isn't NULL, it is signaled when the thread loop of the client
   holds its lock and is about to handle the change. */
extern void FakePipeWire_SetDefaultSink(const char *value, SDL_Semaphore *started);

/* Passes one buffer of up to 64 KB with recorded data to the recording stream of the client and lets it handle
   that. Returns false if the client hasn't given the buffer back. */
extern bool FakePipeWire_Record(const void *data, size_t size);

/* Triggers one playback process callback with a given requested frame count (0 = unspecified) and buffer maxsize
   (0 = default 64 KB). Optionally simulates NULL dequeue_buffer. Returns the queued chunk size, or -1 if not queued. */
extern int FakePipeWire_Play(uint64_t requested_frames, uint32_t maxsize, bool fail_dequeue, void *out_data, size_t out_cap);

/* Tells the client that a sink or source is gone. */
extern void FakePipeWire_RemoveNode(uint32_t id);

/* Updates stream channelVolumes control on the daemon thread and invokes control_info. */
extern bool FakePipeWire_SetStreamGain(bool recording, float gain);

#endif /* fakepipewire_h_ */
