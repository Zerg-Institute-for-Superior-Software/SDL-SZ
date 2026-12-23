/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakejack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A port of the client, or a physical port */
struct _jack_port
{
    char name[64];
    const char *type;
    unsigned long flags;
    int channel;           /* the index of a physical port */
    struct _jack_port *connected; /* the physical port that a port of the client is connected to */
    float buffer[FAKEJACK_MAX_FRAMES];
};

struct _jack_client
{
    bool active;
    jack_port_t *ports[FAKEJACK_MAX_CHANNELS];
    JackProcessCallback process;
    void *process_arg;
    JackBufferSizeCallback set_buffer_size;
    void *set_buffer_size_arg;
};

#define MAX_CLIENTS 4

FakeJackServer fakejack;

static jack_client_t *clients[MAX_CLIENTS];
static jack_port_t physical_ports[2 * (FAKEJACK_MAX_CHANNELS + 1)];
static int num_physical_ports;

static void UpdatePhysicalPorts(void)
{
    int direction, i;

    num_physical_ports = 0;
    for (direction = 0; direction < 2; direction++) {
        for (i = 0; i < fakejack.num_channels + (fakejack.has_midi ? 1 : 0); i++) {
            jack_port_t *port = &physical_ports[num_physical_ports++];
            const bool midi = (i == fakejack.num_channels);

            snprintf(port->name, sizeof(port->name), "system:%s%s_%d", midi ? "midi_" : "", direction ? "capture" : "playback", midi ? 1 : i + 1);
            port->type = midi ? JACK_DEFAULT_MIDI_TYPE : JACK_DEFAULT_AUDIO_TYPE;
            port->flags = JackPortIsPhysical | (direction ? JackPortIsOutput : JackPortIsInput);
            port->channel = i;
        }
    }
}

jack_client_t *jack_client_open(const char *client_name, jack_options_t options, jack_status_t *status, ...)
{
    int i;

    (void)client_name;
    (void)options;
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (!clients[i]) {
            clients[i] = (jack_client_t *)calloc(1, sizeof(*clients[i]));
            fakejack.num_clients++;
            *status = (jack_status_t)0;
            return clients[i];
        }
    }
    *status = JackFailure;
    return NULL;
}

int jack_client_close(jack_client_t *client)
{
    int i;

    for (i = 0; i < FAKEJACK_MAX_CHANNELS; i++) {
        jack_port_unregister(client, client->ports[i]);
    }
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i] == client) {
            clients[i] = NULL;
        }
    }
    fakejack.num_clients--;
    free(client);
    return 0;
}

void jack_on_shutdown(jack_client_t *client, JackShutdownCallback callback, void *arg)
{
    (void)client;
    (void)callback;
    (void)arg;
}

int jack_activate(jack_client_t *client)
{
    if (fakejack.failing_call == FAKEJACK_ACTIVATE) {
        return 1;
    }
    client->active = true;
    return 0;
}

int jack_deactivate(jack_client_t *client)
{
    client->active = false;
    return 0;
}

void *jack_port_get_buffer(jack_port_t *port, jack_nframes_t nframes)
{
    return (nframes <= fakejack.buffer_size) ? port->buffer : NULL;
}

int jack_port_unregister(jack_client_t *client, jack_port_t *port)
{
    int i;

    for (i = 0; i < FAKEJACK_MAX_CHANNELS; i++) {
        if (port && client->ports[i] == port) {
            client->ports[i] = NULL;
            fakejack.num_ports--;
            free(port);
            return 0;
        }
    }
    return -1;
}

void jack_free(void *ptr)
{
    if (ptr) {
        fakejack.num_blocks--;
        free(ptr);
    }
}

const char **jack_get_ports(jack_client_t *client, const char *port_name_pattern, const char *type_name_pattern, unsigned long flags)
{
    const char **result = (const char **)calloc(SDL_arraysize(physical_ports) + 1, sizeof(*result));
    int count = 0;
    int i;

    (void)client;
    (void)port_name_pattern;
    (void)type_name_pattern;
    UpdatePhysicalPorts();
    for (i = 0; i < num_physical_ports; i++) {
        if ((physical_ports[i].flags & flags) == flags) {
            result[count++] = physical_ports[i].name;
        }
    }
    if (!count) {
        free(result);
        return NULL;
    }
    fakejack.num_blocks++;
    return result;
}

jack_nframes_t jack_get_sample_rate(jack_client_t *client)
{
    (void)client;
    return 48000;
}

jack_nframes_t jack_get_buffer_size(jack_client_t *client)
{
    (void)client;
    return fakejack.buffer_size;
}

jack_port_t *jack_port_register(jack_client_t *client, const char *port_name, const char *port_type, unsigned long flags, unsigned long buffer_size)
{
    int i;

    (void)buffer_size;
    for (i = 0; i < FAKEJACK_MAX_CHANNELS; i++) {
        if (!client->ports[i]) {
            jack_port_t *port;

            if (fakejack.failing_call == FAKEJACK_PORT_REGISTER && i == fakejack.num_channels - 1) {
                return NULL;
            }
            port = (jack_port_t *)calloc(1, sizeof(*port));
            snprintf(port->name, sizeof(port->name), "client:%s", port_name);
            port->type = port_type;
            port->flags = flags;
            client->ports[i] = port;
            fakejack.num_ports++;
            return port;
        }
    }
    return NULL;
}

jack_port_t *jack_port_by_name(jack_client_t *client, const char *port_name)
{
    int i;

    for (i = 0; i < num_physical_ports; i++) {
        if (strcmp(physical_ports[i].name, port_name) == 0) {
            return &physical_ports[i];
        }
    }
    for (i = 0; i < FAKEJACK_MAX_CHANNELS; i++) {
        if (client->ports[i] && strcmp(client->ports[i]->name, port_name) == 0) {
            return client->ports[i];
        }
    }
    return NULL;
}

const char *jack_port_name(const jack_port_t *port)
{
    return port->name;
}

const char *jack_port_type(const jack_port_t *port)
{
    return port->type;
}

int jack_connect(jack_client_t *client, const char *source_port, const char *destination_port)
{
    jack_port_t *source = jack_port_by_name(client, source_port);
    jack_port_t *destination = jack_port_by_name(client, destination_port);
    jack_port_t *port;
    jack_port_t *physical;

    if (!client->active || !source || !destination || !(source->flags & JackPortIsOutput) || !(destination->flags & JackPortIsInput)) {
        return -1;
    }
    port = (source->flags & JackPortIsPhysical) ? destination : source;
    physical = (source->flags & JackPortIsPhysical) ? source : destination;
    if (fakejack.failing_call == FAKEJACK_CONNECT && physical->channel == fakejack.num_channels - 1) {
        return -1;
    }
    port->connected = physical;
    return 0;
}

int jack_set_process_callback(jack_client_t *client, JackProcessCallback callback, void *arg)
{
    if (fakejack.failing_call == FAKEJACK_SET_PROCESS_CALLBACK) {
        return 1;
    }
    client->process = callback;
    client->process_arg = arg;
    return 0;
}

int jack_set_sample_rate_callback(jack_client_t *client, JackSampleRateCallback callback, void *arg)
{
    (void)client;
    (void)callback;
    (void)arg;
    return (fakejack.failing_call == FAKEJACK_SET_SAMPLE_RATE_CALLBACK) ? 1 : 0;
}

int jack_set_buffer_size_callback(jack_client_t *client, JackBufferSizeCallback callback, void *arg)
{
    if (fakejack.failing_call == FAKEJACK_SET_BUFFER_SIZE_CALLBACK) {
        return 1;
    }
    client->set_buffer_size = callback;
    client->set_buffer_size_arg = arg;
    return 0;
}

int FakeJack_Process(void)
{
    const size_t size = fakejack.buffer_size * sizeof(float);
    int result = 0;
    int i, j;

    for (i = 0; i < MAX_CLIENTS; i++) {
        jack_client_t *client = clients[i];

        if (!client || !client->active) {
            continue;
        }
        for (j = 0; j < FAKEJACK_MAX_CHANNELS; j++) {
            jack_port_t *port = client->ports[j];
            if (port && port->connected && (port->flags & JackPortIsInput)) {
                memcpy(port->buffer, fakejack.recorded[port->connected->channel], size);
            }
        }
        client->process(fakejack.buffer_size, client->process_arg);
        for (j = 0; j < FAKEJACK_MAX_CHANNELS; j++) {
            jack_port_t *port = client->ports[j];
            if (port && port->connected && (port->flags & JackPortIsOutput)) {
                memcpy(fakejack.played[port->connected->channel], port->buffer, size);
            }
        }
        result++;
    }
    return result;
}

void FakeJack_SetBufferSize(jack_nframes_t nframes)
{
    int i;

    fakejack.buffer_size = nframes;
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i] && clients[i]->active && clients[i]->set_buffer_size) {
            clients[i]->set_buffer_size(nframes, clients[i]->set_buffer_size_arg);
        }
    }
}
