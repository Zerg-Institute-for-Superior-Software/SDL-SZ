/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vita audio driver. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include "fakevita.h"

#include "../regression.h"

#define PORT_ID    3
#define FREQUENCY  48000
#define VOLUME     8000
#define TIMEOUT_MS 10000

/* The speakers. SDL's audio thread writes to them. */

static int port_channels;
static int port_frames;
static SDL_AtomicInt frames_heard;  /* frames that aren't silence */
static SDL_AtomicInt frames_uneven; /* those which differ between left and right */
static SDL_AtomicInt finished;      /* silence follows the sound */

int sceAudioOutOpenPort(SceAudioOutPortType type, int len, int freq, SceAudioOutMode mode)
{
    CHECK_INT(type, SCE_AUDIO_OUT_PORT_TYPE_MAIN);
    CHECK_INT(freq, FREQUENCY);
    CHECK(len >= 64 && len % 64 == 0);
    port_channels = (mode == SCE_AUDIO_OUT_MODE_MONO) ? 1 : 2;
    port_frames = len;
    return PORT_ID;
}

int sceAudioOutReleasePort(int port)
{
    CHECK_INT(port, PORT_ID);
    return 0;
}

int sceAudioOutSetVolume(int port, SceAudioOutChannelFlag channels, int *volumes)
{
    return 0;
}

int sceAudioOutGetRestSample(int port)
{
    return 0;
}

int sceAudioOutOutput(int port, const void *buffer)
{
    const Sint16 *samples = (const Sint16 *)buffer;
    bool silent = true;
    int i;

    for (i = 0; i < port_frames; ++i) {
        const int left = samples[i * port_channels];
        const int right = samples[i * port_channels + port_channels - 1];

        if (left != 0 || right != 0) {
            silent = false;
            SDL_AddAtomicInt(&frames_heard, 1);
            if (left != right) {
                SDL_AddAtomicInt(&frames_uneven, 1);
            }
        }
    }
    if (silent && SDL_GetAtomicInt(&frames_heard) > 0) {
        SDL_SetAtomicInt(&finished, 1);
    }
    SDL_Delay(1);
    return port_frames;
}

int sceAudioInOpenPort(SceAudioInPortType type, int grain, int freq, SceAudioInParam param)
{
    return -1;
}

int sceAudioInReleasePort(int port)
{
    return -1;
}

int sceAudioInInput(int port, void *buffer)
{
    return -1;
}

SceUID sceKernelGetThreadId(void)
{
    return -1;
}

int sceKernelGetThreadInfo(SceUID thread, SceKernelThreadInfo *info)
{
    return -1;
}

int sceKernelChangeThreadPriority(SceUID thread, int priority)
{
    return -1;
}

/* The ports only have one or two channels, SDL has to mix the others down */
static void surround_sound(void)
{
    static const int center_channel[] = { -1, 0, -1, -1, -1, -1, 2, 2, 2 };
    int channels, i;

    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "vita", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    for (channels = 1; channels <= 8; ++channels) {
        const SDL_AudioSpec spec = { SDL_AUDIO_S16LE, channels, FREQUENCY };
        const int center = center_channel[channels];
        const int num_frames = FREQUENCY / 4;
        const Uint64 timeout = SDL_GetTicks() + TIMEOUT_MS;
        SDL_AudioSpec device_spec;
        SDL_AudioStream *stream;
        Sint16 *sound;

        printf("%d channels\n", channels);
        port_channels = 0;
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        REQUIRE(stream != NULL);
        SDL_zero(device_spec);
        CHECK(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &device_spec, NULL));
        CHECK_INT(port_channels, (channels == 1) ? 1 : 2);
        CHECK_INT(device_spec.channels, port_channels);
        CHECK_INT(device_spec.freq, FREQUENCY);
        CHECK_INT(device_spec.format, SDL_AUDIO_S16LE);

        if (center >= 0) {
            sound = (Sint16 *)SDL_calloc(num_frames * channels, sizeof(*sound));
            REQUIRE(sound != NULL);
            for (i = 0; i < num_frames; ++i) {
                sound[i * channels + center] = VOLUME;
            }
            SDL_SetAtomicInt(&frames_heard, 0);
            SDL_SetAtomicInt(&frames_uneven, 0);
            SDL_SetAtomicInt(&finished, 0);
            CHECK(SDL_PutAudioStreamData(stream, sound, num_frames * channels * (int)sizeof(*sound)));
            CHECK(SDL_FlushAudioStream(stream));
            CHECK(SDL_ResumeAudioStreamDevice(stream));
            while (!SDL_GetAtomicInt(&finished) && SDL_GetTicks() < timeout) {
                SDL_Delay(1);
            }
            CHECK_INT(SDL_GetAtomicInt(&frames_heard), num_frames);
            CHECK_INT(SDL_GetAtomicInt(&frames_uneven), 0);
            SDL_free(sound);
        }
        SDL_DestroyAudioStream(stream);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "surround_sound", surround_sound },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
