/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the WASAPI driver with the audio subsystem on top, against the devices in fakemmdevice.c. The driver
   is included to connect it to them, and to see what its management thread and its audio threads are doing. */

#include "SDL_internal.h"

#include "fakemmdevice.h"

#define CoCreateInstance FakeCoCreateInstance
#include "core/windows/SDL_immdevice.c"
#include "audio/wasapi/SDL_wasapi.c"
#undef CoCreateInstance

#include "regression.h"

/* Waits for something that other threads do. Usually this takes a few milliseconds. This doesn't pump events,
   because the audio threads must not depend on it. */
#define WAIT_FOR(cond)                                          \
    do {                                                        \
        int wait_i;                                             \
        for (wait_i = 0; wait_i < 1000 && !(cond); wait_i++) {  \
            SDL_Delay(5);                                       \
        }                                                       \
        REQUIRE(cond);                                          \
    } while (0)

static void InitAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "wasapi", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
}

/* Everything that was opened has to be released again, too */
static void QuitAudio(void)
{
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&fake_num_clients), 0);
}

typedef struct FindDeviceData
{
    const char *name;
    bool recording;
} FindDeviceData;

static bool FindDeviceCallback(void *userdata, SDL_AudioDevice *device)
{
    const FindDeviceData *data = (const FindDeviceData *)userdata;
    return device->recording == data->recording && SDL_strcmp(device->name, data->name) == 0;
}

static SDL_AudioDevice *FindDevice(const char *name, bool recording)
{
    FindDeviceData data;
    SDL_AudioDevice *device;

    data.name = name;
    data.recording = recording;
    device = SDL_FindPhysicalAudioDeviceByCallback(FindDeviceCallback, &data);
    REQUIRE(device != NULL);
    return device;
}

static bool DeviceIs(SDL_AudioDeviceID devid, const char *expected_name)
{
    const char *name = SDL_GetAudioDeviceName(devid);
    return name && SDL_strcmp(name, expected_name) == 0;
}

static bool IsLockedByOtherThread(SDL_AudioDevice *device)
{
    if (SDL_TryLockMutex(device->lock)) {
        SDL_UnlockMutex(device->lock);
        return false;
    }
    return true;
}

/* Whether a thread is waiting for the management thread to open a stream of this device */
static bool IsActivationPending(SDL_AudioDevice *device)
{
    const ManagementThreadPendingTask *task;
    bool result = false;

    SDL_LockMutex(ManagementThreadLock);
    for (task = ManagementThreadPendingTasks; task; task = task->next) {
        if (task->fn == mgmtthrtask_ActivateDevice && task->userdata == device) {
            result = true;
        }
    }
    SDL_UnlockMutex(ManagementThreadLock);
    return result;
}

/* A thread that opens a device */
typedef struct OpenRequest
{
    SDL_Thread *thread;
    SDL_AudioDeviceID physical;
    SDL_AudioDeviceID opened;
} OpenRequest;

static int SDLCALL OpenDeviceThread(void *userdata)
{
    OpenRequest *data = (OpenRequest *)userdata;
    data->opened = SDL_OpenAudioDevice(data->physical, NULL);
    return 0;
}

static void StartOpening(OpenRequest *data, const SDL_AudioDevice *device)
{
    data->physical = device->instance_id;
    data->opened = 0;
    data->thread = SDL_CreateThread(OpenDeviceThread, "OpenDevice", data);
    REQUIRE(data->thread != NULL);
}

static void FinishOpening(OpenRequest *data)
{
    WAIT_FOR(SDL_GetThreadState(data->thread) == SDL_THREAD_COMPLETE);
    SDL_WaitThread(data->thread, NULL);
    CHECK(data->opened != 0);
}

/* The application opens the default microphone while a headset becomes the new default device. The notification
   arrives first, but the management thread is still busy with opening another device. */

static FakeEndpoint *slow_endpoint;
static SDL_Semaphore *slow_endpoint_started;
static SDL_Semaphore *slow_endpoint_continue;

static void ActivateSlowEndpoint(FakeEndpoint *endpoint)
{
    if (endpoint == slow_endpoint) {
        SDL_SignalSemaphore(slow_endpoint_started);
        SDL_WaitSemaphore(slow_endpoint_continue);
    }
}

static void open_during_default_change(void)
{
    static OpenRequest open_monitor;
    static OpenRequest open_microphone;
    FakeEndpoint *headset;
    SDL_AudioDevice *microphone;

    FakeAddEndpoint(eRender, L"Speakers");
    slow_endpoint = FakeAddEndpoint(eRender, L"Monitor");
    FakeAddEndpoint(eCapture, L"Microphone");
    headset = FakeAddEndpoint(eCapture, L"Headset");
    slow_endpoint_started = SDL_CreateSemaphore(0);
    slow_endpoint_continue = SDL_CreateSemaphore(0);
    fake_hooks.activate = ActivateSlowEndpoint;
    InitAudio();
    microphone = FindDevice("Microphone", true);
    REQUIRE(DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, "Microphone"));

    StartOpening(&open_monitor, FindDevice("Monitor", false));
    REQUIRE(SDL_WaitSemaphoreTimeout(slow_endpoint_started, 5000));
    CHECK(FakeNotifyDefaultDevice(headset));
    StartOpening(&open_microphone, microphone);
    WAIT_FOR(IsLockedByOtherThread(microphone) || SDL_GetThreadState(open_microphone.thread) == SDL_THREAD_COMPLETE);
    SDL_SignalSemaphore(slow_endpoint_continue);

    FinishOpening(&open_monitor);
    FinishOpening(&open_microphone);
    CHECK(DeviceIs(open_microphone.opened, "Microphone"));
    WAIT_FOR(DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, "Headset"));

    QuitAudio();
    SDL_DestroySemaphore(slow_endpoint_started);
    SDL_DestroySemaphore(slow_endpoint_continue);
}

/* The speakers that the application uses are unplugged. SDL is already moving the sound to the headphones, the
   new default device, when the audio thread of the speakers sees the error and tries to open them again. */

static FakeEndpoint *unplugged_endpoint;
static SDL_AudioDevice *unplugged_device;

static void UnplugWhileActivating(FakeEndpoint *endpoint)
{
    if (endpoint != unplugged_endpoint && unplugged_device) {
        SDL_SetAtomicInt(&unplugged_endpoint->unplugged, 1);
        WAIT_FOR(IsActivationPending(unplugged_device));
    }
}

static void default_change_during_recovery(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    FakeEndpoint *headphones = FakeAddEndpoint(eRender, L"Headphones");
    SDL_AudioStream *stream;
    int i;

    unplugged_endpoint = speakers;
    fake_hooks.activate = UnplugWhileActivating;
    InitAudio();
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    CHECK(DeviceIs(SDL_GetAudioStreamDevice(stream), "Speakers"));
    WAIT_FOR(SDL_GetAtomicInt(&speakers->rendered) > 0);

    unplugged_device = FindDevice("Speakers", false);
    CHECK(FakeNotifyDefaultDevice(headphones));
    WAIT_FOR(SDL_GetAtomicInt(&headphones->rendered) > 0);
    CHECK(DeviceIs(SDL_GetAudioStreamDevice(stream), "Headphones"));

    CHECK(FakeNotifyDeviceState(speakers, DEVICE_STATE_NOTPRESENT));
    for (i = 0; i < 1000 && SDL_GetAtomicInt(&fake_num_clients) != 1; i++) {
        SDL_PumpEvents();
        SDL_Delay(5);
    }
    CHECK_INT(SDL_GetAtomicInt(&fake_num_clients), 1);

    QuitAudio();
}

static const RegressionCase cases[] = {
    { "open_during_default_change", open_during_default_change },
    { "default_change_during_recovery", default_change_during_recovery },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
