/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A stand-in for <jack/jack.h> with only what SDL_jackaudio.c uses, see fakejack.c */

#ifndef fake_jack_h_
#define fake_jack_h_

#include <stdint.h>

#define JACK_DEFAULT_AUDIO_TYPE "32 bit float mono audio"
#define JACK_DEFAULT_MIDI_TYPE  "8 bit raw midi"

typedef struct _jack_client jack_client_t;
typedef struct _jack_port jack_port_t;
typedef uint32_t jack_nframes_t;

typedef enum JackOptions
{
    JackNullOption = 0x00,
    JackNoStartServer = 0x01
} jack_options_t;

typedef enum JackStatus
{
    JackFailure = 0x01,
    JackServerFailed = 0x10
} jack_status_t;

enum JackPortFlags
{
    JackPortIsInput = 0x1,
    JackPortIsOutput = 0x2,
    JackPortIsPhysical = 0x4
};

typedef int (*JackProcessCallback)(jack_nframes_t nframes, void *arg);
typedef int (*JackSampleRateCallback)(jack_nframes_t nframes, void *arg);
typedef int (*JackBufferSizeCallback)(jack_nframes_t nframes, void *arg);
typedef void (*JackShutdownCallback)(void *arg);

extern jack_client_t *jack_client_open(const char *client_name, jack_options_t options, jack_status_t *status, ...);
extern int jack_client_close(jack_client_t *client);
extern void jack_on_shutdown(jack_client_t *client, JackShutdownCallback callback, void *arg);
extern int jack_activate(jack_client_t *client);
extern int jack_deactivate(jack_client_t *client);
extern void *jack_port_get_buffer(jack_port_t *port, jack_nframes_t nframes);
extern int jack_port_unregister(jack_client_t *client, jack_port_t *port);
extern void jack_free(void *ptr);
extern const char **jack_get_ports(jack_client_t *client, const char *port_name_pattern, const char *type_name_pattern, unsigned long flags);
extern jack_nframes_t jack_get_sample_rate(jack_client_t *client);
extern jack_nframes_t jack_get_buffer_size(jack_client_t *client);
extern jack_port_t *jack_port_register(jack_client_t *client, const char *port_name, const char *port_type, unsigned long flags, unsigned long buffer_size);
extern jack_port_t *jack_port_by_name(jack_client_t *client, const char *port_name);
extern const char *jack_port_name(const jack_port_t *port);
extern const char *jack_port_type(const jack_port_t *port);
extern int jack_connect(jack_client_t *client, const char *source_port, const char *destination_port);
extern int jack_set_process_callback(jack_client_t *client, JackProcessCallback callback, void *arg);
extern int jack_set_sample_rate_callback(jack_client_t *client, JackSampleRateCallback callback, void *arg);
extern int jack_set_buffer_size_callback(jack_client_t *client, JackBufferSizeCallback callback, void *arg);

#endif /* fake_jack_h_ */
