/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the code of the audio device threads step by step on a fake backend, so
 * the tests know the data that the hardware delivers and see what it receives.
 * SDL_AUDIO_DRIVER_PRIVATE makes SDL_audio.c use PRIVATEAUDIO_bootstrap, which
 * is defined here.
 */
#include "../../../src/audio/SDL_audio.c"

#include "regression.h"

#define MAX_FRAMES 4096

static SDL_AudioDevice *recording_devices[2];

/* The hardware records the same buffer every time, with a different value in every channel */
static int RecordedSample(int frame, int channel)
{
    return (channel + 1) * 2000 + (frame % 500) * 4;
}

static bool FAKE_OpenDevice(SDL_AudioDevice *device)
{
    return true;
}

static int FAKE_RecordDevice(SDL_AudioDevice *device, void *buffer, int buflen)
{
    const int channels = device->spec.channels;
    const int frames = buflen / SDL_AUDIO_FRAMESIZE(device->spec);
    int i, ch;

    for (i = 0; i < frames; i++) {
        for (ch = 0; ch < channels; ch++) {
            const int sample = RecordedSample(i, ch);
            if (device->spec.format == SDL_AUDIO_F32) {
                ((float *)buffer)[i * channels + ch] = sample / 32768.0f;
            } else {
                REQUIRE(device->spec.format == SDL_AUDIO_S16);
                ((Sint16 *)buffer)[i * channels + ch] = (Sint16)sample;
            }
        }
    }
    return buflen;
}

static void FAKE_DetectDevices(SDL_AudioDevice **default_playback, SDL_AudioDevice **default_recording)
{
    recording_devices[0] = SDL_AddAudioDevice(true, "Microphone", NULL, NULL, NULL, &recording_devices[0]);
    recording_devices[1] = SDL_AddAudioDevice(true, "Headset", NULL, NULL, NULL, &recording_devices[1]);
    *default_recording = recording_devices[0];
}

static bool FAKE_Init(SDL_AudioDriverImpl *impl)
{
    impl->DetectDevices = FAKE_DetectDevices;
    impl->OpenDevice = FAKE_OpenDevice;
    impl->RecordDevice = FAKE_RecordDevice;
    impl->ProvidesOwnCallbackThread = true;  /* the tests call the thread functions */
    impl->HasRecordingSupport = true;
    return true;
}

AudioBootStrap PRIVATEAUDIO_bootstrap = {
    "private", "Fake backend for regression tests", FAKE_Init, false, false
};

static void StartAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "private", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
}

/* Checks that the stream got one buffer from the hardware, and nothing else */
static void CheckRecording(SDL_AudioStream *stream, int channels, float gain)
{
    static Sint16 data[MAX_FRAMES * SDL_MAX_CHANNELMAP_CHANNELS];
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, channels, 48000 };
    SDL_AudioSpec device_spec;
    int frames, len, i, ch;

    REQUIRE(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &device_spec, &frames));
    REQUIRE(frames > 0 && frames <= MAX_FRAMES);
    REQUIRE(SDL_SetAudioStreamFormat(stream, NULL, &spec));

    len = SDL_GetAudioStreamData(stream, data, sizeof(data));
    CHECK_INT(len, frames * SDL_AUDIO_FRAMESIZE(spec));
    for (i = 0; i < len / (int)SDL_AUDIO_FRAMESIZE(spec); i++) {
        for (ch = 0; ch < channels; ch++) {
            const int expected = (int)(RecordedSample(i, ch) * gain);
            if (data[i * channels + ch] != expected) {
                printf("first difference in frame %d, channel %d\n", i, ch);
                CHECK_INT(data[i * channels + ch], expected);
                return;
            }
        }
    }
}

static void recording_gain(void)
{
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    size_t i;

    for (i = 0; i < SDL_arraysize(formats); i++) {
        const SDL_AudioSpec spec = { formats[i], 2, 48000 };
        SDL_AudioDeviceID id;
        SDL_AudioStream *stream;

        StartAudio();
        id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        stream = SDL_CreateAudioStream(&spec, &spec);
        REQUIRE(id && stream && SDL_BindAudioStream(id, stream));

        SDL_RecordingAudioThreadIterate(recording_devices[0]);
        CheckRecording(stream, 2, 1.0f);

        CHECK(SDL_SetAudioDeviceGain(id, 0.5f));
        SDL_RecordingAudioThreadIterate(recording_devices[0]);
        CheckRecording(stream, 2, 0.5f);

        /* the logical device keeps its gain when it moves to a new default device */
        SDL_DefaultAudioDeviceChanged(recording_devices[1]);
        SDL_RecordingAudioThreadIterate(recording_devices[1]);
        CheckRecording(stream, 2, 0.5f);

        SDL_CloseAudioDevice(id);
        SDL_DestroyAudioStream(stream);
        SDL_Quit();
    }
}

static void recording_shared_device(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioDeviceID ids[3];
    SDL_AudioStream *streams[3];
    int i;

    StartAudio();
    for (i = 0; i < 3; i++) {
        ids[i] = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        streams[i] = SDL_CreateAudioStream(&spec, &spec);
        REQUIRE(ids[i] && streams[i] && SDL_BindAudioStream(ids[i], streams[i]));
    }

    /* the thread handles the newest device first */
    CHECK(SDL_SetAudioDeviceGain(ids[2], 0.5f));
    SDL_RecordingAudioThreadIterate(recording_devices[0]);
    CheckRecording(streams[2], 2, 0.5f);
    CheckRecording(streams[1], 2, 1.0f);
    CheckRecording(streams[0], 2, 1.0f);

    CHECK(SDL_SetAudioDeviceGain(ids[1], 0.25f));
    SDL_RecordingAudioThreadIterate(recording_devices[0]);
    CheckRecording(streams[2], 2, 0.5f);
    CheckRecording(streams[1], 2, 0.25f);
    CheckRecording(streams[0], 2, 1.0f);

    for (i = 0; i < 3; i++) {
        SDL_CloseAudioDevice(ids[i]);
        SDL_DestroyAudioStream(streams[i]);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "recording_gain", recording_gain },
    { "recording_shared_device", recording_shared_device },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
