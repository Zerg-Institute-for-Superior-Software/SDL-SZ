/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the PipeWire driver with the audio subsystem on top, against the daemon in fakepipewire.c.
   SDL_audio.c is included to get this build of the driver into the list of drivers. */

#include "SDL_internal.h"

#undef SDL_AUDIO_DRIVER_PIPEWIRE_DYNAMIC

#include "audio/SDL_audio.c"
#include "audio/pipewire/SDL_pipewire.c"

#include "fakepipewire.h"
#include "regression.h"

/* Waits for something that other threads do. Usually this takes a few milliseconds. */
#define WAIT_FOR(cond)                                          \
    do {                                                        \
        int wait_i;                                             \
        for (wait_i = 0; wait_i < 1000 && !(cond); wait_i++) {  \
            SDL_PumpEvents();                                   \
            SDL_Delay(5);                                       \
        }                                                       \
    } while (0)

#define SPEAKERS_ID   40
#define HEADSET_ID    41
#define MICROPHONE_ID 42

/* A daemon with two sinks and a source */
static void SetupServer(void)
{
    static const FakePipeWireNode nodes[] = {
        { SPEAKERS_ID, "Audio/Sink", "sink.speakers", "Speakers" },
        { HEADSET_ID, "Audio/Sink", "sink.headset", "Headset" },
        { MICROPHONE_ID, "Audio/Source", "source.microphone", "Microphone" }
    };

    SDL_zero(fakepipewire);
    SDL_memcpy(fakepipewire.nodes, nodes, sizeof(nodes));
    fakepipewire.default_sink = "{ \"name\": \"sink.speakers\" }";
    fakepipewire.default_source = "{ \"name\": \"source.microphone\" }";
}

static void InitAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "pipewire", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO | SDL_INIT_EVENTS));
}

static SDL_AudioDeviceID FindDevice(bool recording, const char *description)
{
    SDL_AudioDeviceID result = 0;
    SDL_AudioDeviceID *devices = recording ? SDL_GetAudioRecordingDevices(NULL) : SDL_GetAudioPlaybackDevices(NULL);
    int i;

    for (i = 0; devices && devices[i]; i++) {
        const char *name = SDL_GetAudioDeviceName(devices[i]);
        if (name && SDL_strcmp(name, description) == 0) {
            result = devices[i];
        }
    }
    SDL_free(devices);
    return result;
}

static bool DefaultDeviceIs(SDL_AudioDeviceID default_devid, const char *description)
{
    const char *name = SDL_GetAudioDeviceName(default_devid);
    return name && SDL_strcmp(name, description) == 0;
}

static int SDLCALL OpenDeviceThread(void *data)
{
    SDL_AudioDeviceID *devid = (SDL_AudioDeviceID *)data;

    *devid = SDL_OpenAudioDevice(*devid, NULL);
    return 0;
}

/* Fails the test if the device doesn't open, instead of blocking it. */
static SDL_AudioDeviceID OpenDevice(SDL_AudioDeviceID devid)
{
    static SDL_AudioDeviceID result; /* the thread may still use this when the test ends */
    SDL_Thread *thread;

    result = devid;
    thread = SDL_CreateThread(OpenDeviceThread, "OpenDevice", &result);
    REQUIRE(thread != NULL);
    WAIT_FOR(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    REQUIRE(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    SDL_WaitThread(thread, NULL);
    REQUIRE(result != 0);
    return result;
}

static SDL_Semaphore *default_change_started;

static void ChangeDefaultDuringOpen(void)
{
    fakepipewire.context_hook = NULL;
    FakePipeWire_SetDefaultSink("{ \"name\": \"sink.headset\" }", default_change_started);
    SDL_WaitSemaphore(default_change_started);
}

static void default_changes_during_open(void)
{
    SetupServer();
    InitAudio();
    CHECK(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Speakers"));

    /* The new default device can't be updated before it is open, and opening it mustn't wait for that. */
    default_change_started = SDL_CreateSemaphore(0);
    fakepipewire.context_hook = ChangeDefaultDuringOpen;
    OpenDevice(FindDevice(false, "Headset"));
    WAIT_FOR(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));
    CHECK(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));

    SDL_Quit();
    SDL_DestroySemaphore(default_change_started);
}

static const RegressionCase cases[] = {
    { "default_changes_during_open", default_changes_during_open },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
