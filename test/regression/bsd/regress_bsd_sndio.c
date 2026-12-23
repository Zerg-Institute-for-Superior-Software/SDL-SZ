/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The audio driver for sndio, with a fake libsndio */

#include "SDL_internal.h"

#undef SDL_AUDIO_DRIVER_SNDIO
#undef SDL_AUDIO_DRIVER_SNDIO_DYNAMIC
#define SDL_AUDIO_DRIVER_SNDIO 1
#define SNDIO_bootstrap        unused_bootstrap

#include "../../../src/audio/sndio/SDL_sndioaudio.c"

#include "../regression.h"

/* This takes the place of the dummy driver. The name is not the one of the real sndio driver. */
AudioBootStrap DUMMYAUDIO_bootstrap = {
    "fake_sndio", "sndio with a fake server", SNDIO_Init, false, false
};

#define UNSET        0xffffffff
#define NUM_FRAMES   700
#define MAX_CHANNELS 4

struct sio_hdl
{
    unsigned int mode; /* 0 if it's not open */
    struct sio_par par;
};

static struct
{
    struct sio_hdl device;
    unsigned int only_channels; /* 0 if the client can choose the number of channels */
    SDL_AtomicInt frames_left;  /* Frames that can be recorded now */
} server;

struct sio_hdl *sio_open(const char *name, unsigned int mode, int nbio)
{
    REQUIRE(server.device.mode == 0);
    SDL_zero(server.device);
    server.device.mode = mode;
    /* These are the defaults of the server for everything that the client doesn't set */
    server.device.par.bits = 16;
    server.device.par.bps = 2;
    server.device.par.sig = 1;
    server.device.par.le = (SDL_BYTEORDER == SDL_LIL_ENDIAN);
    server.device.par.msb = 1;
    server.device.par.rchan = 2;
    server.device.par.pchan = 2;
    server.device.par.rate = 48000;
    server.device.par.round = 480;
    return &server.device;
}

void sio_close(struct sio_hdl *hdl)
{
    hdl->mode = 0;
}

void sio_initpar(struct sio_par *par)
{
    SDL_memset(par, 0xff, sizeof(*par));
}

int sio_setpar(struct sio_hdl *hdl, struct sio_par *par)
{
    if (par->bits != UNSET) {
        hdl->par.bits = par->bits;
        hdl->par.bps = SIO_BPS(par->bits);
    }
    if (par->sig != UNSET) {
        hdl->par.sig = par->sig;
    }
    if (par->le != UNSET) {
        hdl->par.le = par->le;
    }
    if (par->rate != UNSET) {
        hdl->par.rate = par->rate;
    }
    if (par->round != UNSET) {
        hdl->par.round = par->round;
    }
    if (server.only_channels) {
        hdl->par.rchan = hdl->par.pchan = server.only_channels;
    } else {
        /* The number of channels for the other direction is ignored */
        if ((hdl->mode & SIO_REC) && par->rchan != UNSET) {
            hdl->par.rchan = par->rchan;
        }
        if ((hdl->mode & SIO_PLAY) && par->pchan != UNSET) {
            hdl->par.pchan = par->pchan;
        }
    }
    return 1;
}

int sio_getpar(struct sio_hdl *hdl, struct sio_par *par)
{
    const struct sio_par old = *par;

    *par = hdl->par;
    if (!(hdl->mode & SIO_REC)) {
        par->rchan = old.rchan;
    }
    if (!(hdl->mode & SIO_PLAY)) {
        par->pchan = old.pchan;
    }
    return 1;
}

int sio_start(struct sio_hdl *hdl)
{
    return 1;
}

int sio_stop(struct sio_hdl *hdl)
{
    return 1;
}

static Sint16 recorded_sample(int frame, int channel)
{
    return (Sint16)((frame + 1) * MAX_CHANNELS + channel);
}

size_t sio_read(struct sio_hdl *hdl, void *addr, size_t nbytes)
{
    const int channels = (int)hdl->par.rchan;
    const int frames_left = SDL_GetAtomicInt(&server.frames_left);
    const int frames = SDL_min((int)(nbytes / (channels * sizeof(Sint16))), frames_left);
    Sint16 *samples = (Sint16 *)addr;
    int i, j;

    for (i = 0; i < frames; ++i) {
        for (j = 0; j < channels; ++j) {
            *samples++ = recorded_sample(NUM_FRAMES - frames_left + i, j);
        }
    }
    SDL_AddAtomicInt(&server.frames_left, -frames);
    return frames * channels * sizeof(Sint16);
}

size_t sio_write(struct sio_hdl *hdl, const void *addr, size_t nbytes)
{
    CHECK_INT(nbytes, hdl->par.round * hdl->par.pchan * hdl->par.bps);
    return nbytes;
}

int sio_nfds(struct sio_hdl *hdl)
{
    return 1;
}

int sio_pollfd(struct sio_hdl *hdl, struct pollfd *pfd, int events)
{
    pfd->fd = -1; /* poll() just waits until its timeout */
    pfd->events = 0;
    pfd->revents = 0;
    return 1;
}

int sio_revents(struct sio_hdl *hdl, struct pollfd *pfd)
{
    if (hdl->mode & SIO_REC) {
        return (SDL_GetAtomicInt(&server.frames_left) > 0) ? POLLIN : 0;
    }
    return POLLOUT;
}

int sio_eof(struct sio_hdl *hdl)
{
    return 0;
}

/* Records with this number of channels, 0 for the default of SDL */
static void check_recording(int channels, int expected_channels)
{
    static Sint16 samples[NUM_FRAMES * MAX_CHANNELS + 1];
    const Uint64 timeout = SDL_GetTicks() + 10000;
    SDL_AudioSpec spec;
    SDL_AudioDeviceID device;
    SDL_AudioStream *stream;
    int i, j;

    printf("recording, %d channels\n", channels);
    SDL_zeroa(samples);
    SDL_zero(spec);
    spec.format = SDL_AUDIO_S16;
    spec.channels = channels;
    spec.freq = 48000;
    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, channels ? &spec : NULL);
    REQUIRE(device != 0);
    REQUIRE(SDL_GetAudioDeviceFormat(device, &spec, NULL));
    CHECK_INT(spec.format, SDL_AUDIO_S16);
    CHECK_INT(spec.channels, server.device.par.rchan);
    CHECK_INT(spec.channels, expected_channels);

    stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_BindAudioStream(device, stream));
    SDL_SetAtomicInt(&server.frames_left, NUM_FRAMES);
    while (SDL_GetAtomicInt(&server.frames_left) > 0) {
        REQUIRE(SDL_GetTicks() < timeout);
        SDL_Delay(1);
    }
    SDL_UnbindAudioStream(stream); /* This waits until the last samples are in the stream */

    CHECK_INT(SDL_GetAudioStreamData(stream, samples, sizeof(samples)), NUM_FRAMES * SDL_AUDIO_FRAMESIZE(spec));
    for (i = 0; i < NUM_FRAMES; ++i) {
        for (j = 0; j < expected_channels; ++j) {
            REQUIRE(samples[i * expected_channels + j] == recorded_sample(i, j));
        }
    }
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(device);
}

static void check_playback(int channels, int expected_channels)
{
    SDL_AudioSpec spec;
    SDL_AudioDeviceID device;

    printf("playback, %d channels\n", channels);
    spec.format = SDL_AUDIO_S16;
    spec.channels = channels;
    spec.freq = 48000;
    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    REQUIRE(device != 0);
    REQUIRE(SDL_GetAudioDeviceFormat(device, &spec, NULL));
    CHECK_INT(spec.channels, server.device.par.pchan);
    CHECK_INT(spec.channels, expected_channels);
    SDL_CloseAudioDevice(device);
}

/* sndio has separate numbers of channels for playback and for recording */
static void channels(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "fake_sndio", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));

    check_playback(1, 1);
    check_playback(2, 2);
    check_playback(4, 4);
    check_recording(0, 1);
    check_recording(1, 1);
    check_recording(2, 2);
    check_recording(4, 4);

    server.only_channels = 2;
    check_playback(1, 2);
    check_playback(4, 2);
    check_recording(1, 2);
    check_recording(4, 2);
    server.only_channels = 1;
    check_recording(2, 1);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "channels", channels },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
