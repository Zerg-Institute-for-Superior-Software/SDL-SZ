/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the PulseAudio driver with the audio subsystem on top, against the server in fakepulse.c.
   SDL_audio.c is included to get it into the list of drivers, whatever the library was built with. */

#include "SDL_internal.h"

#undef SDL_AUDIO_DRIVER_PULSEAUDIO
#undef SDL_AUDIO_DRIVER_PULSEAUDIO_DYNAMIC
#define SDL_AUDIO_DRIVER_PULSEAUDIO 1

#include "audio/SDL_audio.c"

static void (*before_default_change)(const SDL_AudioDevice *device); /* called when the driver has found the new default device */

static void DefaultAudioDeviceChangedWithHook(SDL_AudioDevice *device)
{
    if (before_default_change) {
        before_default_change(device);
    }
    SDL_DefaultAudioDeviceChanged(device);
}

#define SDL_DefaultAudioDeviceChanged DefaultAudioDeviceChangedWithHook

#include "audio/pulseaudio/SDL_pulseaudio.c"

#undef SDL_DefaultAudioDeviceChanged

#include "fakepulse.h"
#include "regression.h"

/* An allocator that puts a guard zone behind every block, to notice when something writes into it. It also overwrites freed blocks. */

#define BLOCK_HEADER_SIZE 16
#define BLOCK_GUARD_SIZE  65536
#define BLOCK_GUARD_VALUE 0xFD
#define BLOCK_FREED_VALUE 0xDD

static SDL_AtomicInt num_overflows;
static SDL_AtomicInt live_allocs;

static void *SDLCALL GuardedMalloc(size_t size)
{
    Uint8 *block = (Uint8 *)malloc(BLOCK_HEADER_SIZE + size + BLOCK_GUARD_SIZE);

    if (!block) {
        return NULL;
    }
    memcpy(block, &size, sizeof(size));
    memset(block + BLOCK_HEADER_SIZE + size, BLOCK_GUARD_VALUE, BLOCK_GUARD_SIZE);
    SDL_AddAtomicInt(&live_allocs, 1);
    return block + BLOCK_HEADER_SIZE;
}

static void *SDLCALL GuardedCalloc(size_t nmemb, size_t size)
{
    void *mem = GuardedMalloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL GuardedFree(void *mem)
{
    if (mem) {
        Uint8 *block = (Uint8 *)mem - BLOCK_HEADER_SIZE;
        const Uint8 *guard;
        size_t size;
        int i;

        memcpy(&size, block, sizeof(size));
        guard = block + BLOCK_HEADER_SIZE + size;
        for (i = 0; i < BLOCK_GUARD_SIZE; i++) {
            if (guard[i] != BLOCK_GUARD_VALUE) {
                SDL_AddAtomicInt(&num_overflows, 1);
                break;
            }
        }
        memset(mem, BLOCK_FREED_VALUE, size);
        free(block);
        SDL_AddAtomicInt(&live_allocs, -1);
    }
}

static void *SDLCALL GuardedRealloc(void *mem, size_t size)
{
    void *newmem = GuardedMalloc(size);

    if (newmem && mem) {
        size_t oldsize;

        memcpy(&oldsize, (Uint8 *)mem - BLOCK_HEADER_SIZE, sizeof(oldsize));
        memcpy(newmem, mem, SDL_min(oldsize, size));
        GuardedFree(mem);
    }
    return newmem;
}

/* Waits for something that other threads do. Usually this takes a few milliseconds. */
#define WAIT_FOR(cond)                                          \
    do {                                                        \
        int wait_i;                                             \
        for (wait_i = 0; wait_i < 1000 && !(cond); wait_i++) {  \
            SDL_PumpEvents();                                   \
            SDL_Delay(5);                                       \
        }                                                       \
    } while (0)

static void AddFakeDevice(FakePulseDevice *devices, const char *name, const char *description, uint32_t index)
{
    int i;

    for (i = 0; devices[i].name; i++) {
        REQUIRE(i < FAKEPULSE_MAX_DEVICES - 1);
    }
    devices[i].name = name;
    devices[i].description = description;
    devices[i].index = index;
}

/* A server with a sink and a source that are the defaults */
static void SetupServer(void)
{
    AddFakeDevice(fakepulse.sinks, "sink.builtin", "Speakers", 0);
    AddFakeDevice(fakepulse.sources, "source.builtin", "Microphone", 0);
    fakepulse.default_sink = "sink.builtin";
    fakepulse.default_source = "source.builtin";
}

static void InitAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "pulseaudio", SDL_HINT_OVERRIDE);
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

static void remove_source_with_index_of_sink(void)
{
    static const char *sink_names[] = { "sink.1", "sink.2", "sink.3" };
    static const char *source_names[] = { "source.1", "source.2", "source.3" };
    int i;

    SetupServer();
    for (i = 0; i < SDL_arraysize(sink_names); i++) {
        AddFakeDevice(fakepulse.sinks, sink_names[i], sink_names[i], i + 1);
        AddFakeDevice(fakepulse.sources, source_names[i], source_names[i], i + 1);
    }
    InitAudio();

    for (i = 0; i < SDL_arraysize(sink_names); i++) {
        REQUIRE(FindDevice(false, sink_names[i]) != 0);
        REQUIRE(FindDevice(true, source_names[i]) != 0);

        FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SOURCE | PA_SUBSCRIPTION_EVENT_REMOVE, i + 1);
        WAIT_FOR(!FindDevice(true, source_names[i]) || !FindDevice(false, sink_names[i]));
        CHECK(FindDevice(true, source_names[i]) == 0);
        CHECK(FindDevice(false, sink_names[i]) != 0);
    }

    for (i = 0; i < SDL_arraysize(sink_names); i++) {
        FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_REMOVE, i + 1);
        WAIT_FOR(!FindDevice(false, sink_names[i]));
        CHECK(FindDevice(false, sink_names[i]) == 0);
    }

    CHECK(FindDevice(false, "Speakers") != 0);
    CHECK(FindDevice(true, "Microphone") != 0);
    SDL_Quit();
}

static int SDLCALL CloseDeviceThread(void *data)
{
    SDL_CloseAudioDevice((SDL_AudioDeviceID)(uintptr_t)data);
    return 0;
}

/* Returns false if the device doesn't close, instead of blocking the test. */
static bool CloseDevice(SDL_AudioDeviceID devid)
{
    SDL_Thread *thread = SDL_CreateThread(CloseDeviceThread, "CloseDevice", (void *)(uintptr_t)devid);

    REQUIRE(thread != NULL);
    WAIT_FOR(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    if (SDL_GetThreadState(thread) != SDL_THREAD_COMPLETE) {
        return false;
    }
    SDL_WaitThread(thread, NULL);
    return true;
}

static void CloseSuspendedDevice(SDL_AudioDeviceID default_devid)
{
    SDL_AudioDeviceID devid;

    SetupServer();
    InitAudio();

    /* while the audio is running */
    devid = SDL_OpenAudioDevice(default_devid, NULL);
    REQUIRE(devid != 0);
    REQUIRE(CloseDevice(devid));

    devid = SDL_OpenAudioDevice(default_devid, NULL);
    REQUIRE(devid != 0);
    FakePulse_Lock();
    fakepulse.suspended = true;
    FakePulse_Unlock();
    WAIT_FOR(FakePulse_GetNumWaitingThreads() == 2); /* the device's thread and the hotplug thread */
    REQUIRE(FakePulse_GetNumWaitingThreads() == 2);
    REQUIRE(CloseDevice(devid));

    SDL_Quit();
}

static void close_suspended_sink(void)
{
    CloseSuspendedDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
}

static void close_suspended_source(void)
{
    CloseSuspendedDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
}

static bool DefaultDeviceIs(SDL_AudioDeviceID default_devid, const char *description)
{
    const char *name = SDL_GetAudioDeviceName(default_devid);
    return name && SDL_strcmp(name, description) == 0;
}

/* Opens the default playback device and checks that this connects a stream to the server. */
static void OpenDefaultDevice(void)
{
    const int num_streams = FakePulse_GetNumStreams();

    REQUIRE(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL) != 0);
    CHECK_INT(FakePulse_GetNumStreams(), num_streams + 1);
}

static void replugged_device_becomes_default(void)
{
    SetupServer();
    AddFakeDevice(fakepulse.sinks, "sink.usb", "Headset", 1);
    InitAudio();

    /* The app keeps the device open, so SDL can't forget about it when it is unplugged. */
    REQUIRE(SDL_OpenAudioDevice(FindDevice(false, "Headset"), NULL) != 0);
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_REMOVE, 1);
    WAIT_FOR(!FindDevice(false, "Headset"));
    REQUIRE(!FindDevice(false, "Headset"));

    FakePulse_Lock();
    fakepulse.sinks[1].index = 2;
    FakePulse_Unlock();
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_NEW, 2);
    WAIT_FOR(FindDevice(false, "Headset"));
    REQUIRE(FindDevice(false, "Headset"));

    FakePulse_Lock();
    fakepulse.default_sink = "sink.usb";
    FakePulse_Unlock();
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SERVER | PA_SUBSCRIPTION_EVENT_CHANGE, 0);
    WAIT_FOR(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));
    REQUIRE(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));
    OpenDefaultDevice();

    SDL_Quit();
}

static void SetDefaultSink(const char *name)
{
    FakePulse_Lock();
    fakepulse.default_sink = name;
    FakePulse_Unlock();
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SERVER | PA_SUBSCRIPTION_EVENT_CHANGE, 0);
}

static SDL_Semaphore *default_found;
static SDL_Semaphore *resume_change;

static void PauseHeadsetChange(const SDL_AudioDevice *device)
{
    const SDL_AudioDeviceID devid = device->instance_id;

    if (SDL_strcmp(device->name, "Headset") != 0) {
        return; /* the first default device */
    }
    SDL_SignalSemaphore(default_found);
    SDL_WaitSemaphore(resume_change);
    REQUIRE(device->instance_id == devid); /* the driver is about to use it, so it mustn't be freed yet */
}

static void PauseDefaultSwitch(SDL_AudioDeviceID *speakers, SDL_AudioDeviceID *headset)
{
    SetupServer();
    AddFakeDevice(fakepulse.sinks, "sink.usb", "Headset", 1);
    InitAudio();
    *speakers = FindDevice(false, "Speakers");
    *headset = FindDevice(false, "Headset");
    REQUIRE(*speakers != 0 && *headset != 0);
    default_found = SDL_CreateSemaphore(0);
    resume_change = SDL_CreateSemaphore(0);
    REQUIRE(default_found && resume_change);

    WAIT_FOR(FakePulse_GetNumWaitingThreads() == 1); /* wait until the hotplug thread has subscribed */
    REQUIRE(FakePulse_GetNumWaitingThreads() == 1);
    before_default_change = PauseHeadsetChange;
    SetDefaultSink("sink.usb");
    REQUIRE(SDL_WaitSemaphoreTimeout(default_found, 5000));
}

static void FinishDefaultSwitch(void)
{
    SDL_Quit();
    before_default_change = NULL;
    SDL_DestroySemaphore(default_found);
    SDL_DestroySemaphore(resume_change);
}

/* A new default device is unplugged again, and the main thread is faster than the thread that changes the default. */
static void unplugged_device_becomes_default(void)
{
    SDL_AudioDeviceID speakers, headset;

    PauseDefaultSwitch(&speakers, &headset);
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_REMOVE, 1);
    WAIT_FOR(!SDL_GetAudioDeviceName(headset));
    REQUIRE(!SDL_GetAudioDeviceName(headset));
    SDL_SignalSemaphore(resume_change);
    WAIT_FOR(FakePulse_GetNumWaitingThreads() == 1); /* the hotplug thread is done with it */
    REQUIRE(FakePulse_GetNumWaitingThreads() == 1);

    CHECK_INT(current_audio.default_playback_device_id, speakers);
    CHECK(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Speakers"));
    OpenDefaultDevice();

    FinishDefaultSwitch();
}

static bool PendingSpeakerChange(void)
{
    bool pending;
    FakePulse_Lock();
    pending = default_sink_changed && default_sink_path && SDL_strcmp(default_sink_path, "sink.builtin") == 0;
    FakePulse_Unlock();
    return pending;
}

/* The second notification arrives while the hotplug thread is applying the first one. */
static void overlapping_default_changes(void)
{
    SDL_AudioDeviceID speakers, headset;

    PauseDefaultSwitch(&speakers, &headset);
    SetDefaultSink("sink.builtin");
    WAIT_FOR(PendingSpeakerChange());
    REQUIRE(PendingSpeakerChange());
    SDL_SignalSemaphore(resume_change);
    WAIT_FOR(FakePulse_GetNumWaitingThreads() == 1);
    REQUIRE(FakePulse_GetNumWaitingThreads() == 1);
    CHECK_INT(current_audio.default_playback_device_id, speakers);
    FinishDefaultSwitch();
}

static void server_without_defaults(void)
{
    uint32_t i;

    /* no devices, so there are no defaults */
    InitAudio();
    CHECK(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL) == 0);
    CHECK(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL) == 0);

    /* A device is plugged in and becomes the default, both the first and the second time. */
    AddFakeDevice(fakepulse.sinks, "sink.usb", "Headset", PA_INVALID_INDEX);
    for (i = 1; i <= 2; i++) {
        FakePulse_Lock();
        fakepulse.sinks[0].index = i;
        FakePulse_Unlock();
        FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_NEW, i);
        SetDefaultSink("sink.usb");
        WAIT_FOR(FindDevice(false, "Headset") && current_audio.default_playback_device_id == FindDevice(false, "Headset"));
        REQUIRE(FindDevice(false, "Headset") != 0);
        CHECK_INT(current_audio.default_playback_device_id, FindDevice(false, "Headset"));

        FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_REMOVE, i);
        SetDefaultSink(NULL);
        WAIT_FOR(!FindDevice(false, "Headset") && !default_sink_path);
        REQUIRE(FindDevice(false, "Headset") == 0);
    }
    SDL_Quit();
}

static void server_info_error(void)
{
    SetupServer();
    fakepulse.server_info_error = true;
    InitAudio();
    CHECK(FindDevice(false, "Speakers") != 0);
    CHECK(FindDevice(true, "Microphone") != 0);
    OpenDefaultDevice();
    SDL_Quit();
}

static void stream_fails_with_larger_buffer(void)
{
    SetupServer();
    fakepulse.tlength_factor = 4;
    fakepulse.kill_stream_before_write = true;
    InitAudio();

    REQUIRE(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL) != 0);
    WAIT_FOR(!FindDevice(false, "Speakers"));
    CHECK(FindDevice(false, "Speakers") == 0);

    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_overflows), 0);
}

static SDL_AtomicInt num_wrong_requests;

/* When the lock is free, a new request can come in at any time. If the driver has yet to update its own count
   then, one of the two changes can get lost. */
static void CheckBytesRequested(void)
{
    void *userdata;
    size_t nbytes;

    if (FakePulse_GetStreamRequest(&userdata, &nbytes)) {
        const struct SDL_PrivateAudioData *h = (const struct SDL_PrivateAudioData *)userdata;
        if (h->bytes_requested != (int)nbytes) {
            SDL_AddAtomicInt(&num_wrong_requests, 1);
        }
    }
}

static int GetNumWrites(void)
{
    int result;

    FakePulse_Lock();
    result = fakepulse.num_writes;
    FakePulse_Unlock();
    return result;
}

static void playback_uses_mainloop_lock(void)
{
    SetupServer();
    fakepulse.unlock_hook = CheckBytesRequested;
    InitAudio();

    REQUIRE(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL) != 0);
    WAIT_FOR(GetNumWrites() >= 20);
    CHECK(GetNumWrites() >= 20);

    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_wrong_requests), 0);
    CHECK_INT(SDL_GetAtomicInt(&fakepulse.num_unlocked_calls), 0);
}

static SDL_TLSID tls_test_key;
static SDL_AtomicInt mainloop_tls_destroyed;
static SDL_AtomicInt main_tls_destroyed;
static SDL_AtomicInt mainloop_tls_remaining_at_exit;

static void SDLCALL MainloopTLSDestructor(void *value)
{
    (void)value;
    SDL_AddAtomicInt(&mainloop_tls_destroyed, 1);
}

static void SDLCALL MainTLSDestructor(void *value)
{
    (void)value;
    SDL_AddAtomicInt(&main_tls_destroyed, 1);
}

static void SetTLSInSinkCallback(void)
{
    /* Simulate SDL_SetError() and TLS usage on libpulse's own mainloop thread. */
    SDL_SetError("simulated pulseaudio callback error");
    SDL_SetTLS(&tls_test_key, (void *)(uintptr_t)0xCAFE, MainloopTLSDestructor);
}

static void CheckMainloopTLSAtExit(void)
{
    /* On real libpulse, this thread is not an SDL_Thread, so SDL_CleanupTLS()
       must already have run via the defer event before the thread exits. */
    if (SDL_GetTLS(&tls_test_key) != NULL) {
        SDL_AddAtomicInt(&mainloop_tls_remaining_at_exit, 1);
    }
}

static void mainloop_thread_cleans_up_tls(void)
{
    void *sentinel = (void *)(uintptr_t)0x1234;

    SDL_SetAtomicInt(&mainloop_tls_destroyed, 0);
    SDL_SetAtomicInt(&main_tls_destroyed, 0);
    SDL_SetAtomicInt(&mainloop_tls_remaining_at_exit, 0);

    SetupServer();
    fakepulse.sink_info_hook = SetTLSInSinkCallback;
    fakepulse.mainloop_exit_hook = CheckMainloopTLSAtExit;

    /* Preserve an existing TLS entry on the caller's thread (like an active OpenGL context). */
    REQUIRE(SDL_SetTLS(&tls_test_key, sentinel, MainTLSDestructor));

    InitAudio();
    CHECK(FindDevice(false, "Speakers") != 0);
    CHECK(SDL_GetTLS(&tls_test_key) == sentinel);
    CHECK_INT(SDL_GetAtomicInt(&main_tls_destroyed), 0);

    /* Open and close a device, then quit only the audio subsystem. */
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(dev != 0);
    SDL_CloseAudioDevice(dev);

    SDL_QuitSubSystem(SDL_INIT_AUDIO);

    /* PulseAudio's mainloop thread TLS must have been cleaned up before thread exit,
       while the caller thread's TLS must remain completely untouched. */
    CHECK(SDL_GetAtomicInt(&mainloop_tls_destroyed) >= 1);
    CHECK_INT(SDL_GetAtomicInt(&mainloop_tls_remaining_at_exit), 0);
    CHECK(SDL_GetTLS(&tls_test_key) == sentinel);
    CHECK_INT(SDL_GetAtomicInt(&main_tls_destroyed), 0);

    SDL_Quit();
}

static SDL_AtomicInt sink_info_calls;

static void CountSinkInfoCallback(void)
{
    SDL_AddAtomicInt(&sink_info_calls, 1);
}

static void failed_add_device_frees_handle(void)
{
    int before_allocs;
    int expected_calls;

    SDL_SetAtomicInt(&sink_info_calls, 0);
    SetupServer();
    fakepulse.sink_info_hook = CountSinkInfoCallback;
    InitAudio();

    expected_calls = SDL_GetAtomicInt(&sink_info_calls) + 1;
    before_allocs = SDL_GetAtomicInt(&live_allocs);

    /* Mark the audio subsystem as shutting down so SDL_AddAudioDevice() rejects
       the hotplugged sink and returns NULL; AddPulseAudioDevice() must free
       its PulseDeviceHandle without leaking. */
    SDL_SetAtomicInt(&current_audio.shutting_down, 1);
    FakePulse_Lock();
    AddFakeDevice(fakepulse.sinks, "late-sink", "Late Sink", 99);
    FakePulse_Unlock();
    FakePulse_SendEvent(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_NEW, 99);

    WAIT_FOR(SDL_GetAtomicInt(&sink_info_calls) >= expected_calls);
    CHECK(SDL_GetAtomicInt(&sink_info_calls) >= expected_calls);
    SDL_SetAtomicInt(&current_audio.shutting_down, 0);

    /* Wait briefly for AddPulseAudioDevice to finish cleanup and verify zero leaked handle allocations. */
    WAIT_FOR(SDL_GetAtomicInt(&live_allocs) <= before_allocs);
    CHECK(SDL_GetAtomicInt(&live_allocs) <= before_allocs);

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "remove_source_with_index_of_sink", remove_source_with_index_of_sink },
    { "close_suspended_sink", close_suspended_sink },
    { "close_suspended_source", close_suspended_source },
    { "replugged_device_becomes_default", replugged_device_becomes_default },
    { "unplugged_device_becomes_default", unplugged_device_becomes_default },
    { "overlapping_default_changes", overlapping_default_changes },
    { "server_without_defaults", server_without_defaults },
    { "server_info_error", server_info_error },
    { "stream_fails_with_larger_buffer", stream_fails_with_larger_buffer },
    { "playback_uses_mainloop_lock", playback_uses_mainloop_lock },
    { "mainloop_thread_cleans_up_tls", mainloop_thread_cleans_up_tls },
    { "failed_add_device_frees_handle", failed_add_device_frees_handle },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_SetMemoryFunctions(GuardedMalloc, GuardedCalloc, GuardedRealloc, GuardedFree);
    return RunRegressionCases(argc, argv, cases);
}
