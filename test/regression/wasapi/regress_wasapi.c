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

/* Check the assertions of the driver, like a debug build */
#undef SDL_ASSERT_LEVEL
#define SDL_ASSERT_LEVEL 2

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

/* An allocator that overwrites freed blocks and doesn't use them again, to notice when something still reads them */

typedef union BlockHeader
{
    size_t size;
    Uint8 alignment[32];
} BlockHeader;

static void *SDLCALL TestMalloc(size_t size)
{
    BlockHeader *block = (BlockHeader *)malloc(sizeof(*block) + size);

    if (!block) {
        return NULL;
    }
    block->size = size;
    return block + 1;
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    void *mem = TestMalloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL TestFree(void *mem)
{
    if (mem) {
        memset(mem, 0xDD, ((BlockHeader *)mem - 1)->size);
    }
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    void *newmem = TestMalloc(size);

    if (newmem && mem) {
        memcpy(newmem, mem, SDL_min(((BlockHeader *)mem - 1)->size, size));
        TestFree(mem);
    }
    return newmem;
}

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

/* The user changes the format of a device, while the application uses a function that locks the device. Nothing may
   change the device until that function is done. */

static SDL_AtomicInt invalidate_stream;
static SDL_Semaphore *stream_invalidated;
static SDL_Semaphore *device_locked;

/* This runs on the audio thread, which never holds the lock of the device when it waits */
static void ChangeFormat(FakeEndpoint *endpoint)
{
    if (SDL_CompareAndSwapAtomicInt(&invalidate_stream, 1, 0)) {
        SDL_SetAtomicInt(&endpoint->channels, 6);
        SDL_AddAtomicInt(&endpoint->generation, 1);
        SDL_SignalSemaphore(stream_invalidated);
        SDL_WaitSemaphore(device_locked);
    }
}

static int GetDeviceChannels(SDL_AudioDeviceID devid)
{
    SDL_AudioSpec spec;
    return SDL_GetAudioDeviceFormat(devid, &spec, NULL) ? spec.channels : 0;
}

static void CheckFormatChange(FakeEndpoint *endpoint, SDL_AudioDevice *device)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, 48000 };
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(device->instance_id, &spec, NULL, NULL);
    SDL_AudioDeviceID logical;
    SDL_Event event;
    int physical_events = 0;
    int logical_events = 0;

    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    logical = SDL_GetAudioStreamDevice(stream);
    CHECK_INT(GetDeviceChannels(logical), 2);
    CHECK_INT(SDL_GetAtomicInt(&endpoint->started), 1);
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED);

    SDL_SetAtomicInt(&invalidate_stream, 1);
    REQUIRE(SDL_WaitSemaphoreTimeout(stream_invalidated, 5000));
    SDL_LockMutex(device->lock);
    SDL_SignalSemaphore(device_locked);
    WAIT_FOR(SDL_GetAtomicInt(&endpoint->started) == 2);
    SDL_Delay(50);
    CHECK_INT(device->spec.channels, 2);
    SDL_UnlockMutex(device->lock);
    WAIT_FOR(GetDeviceChannels(logical) == 6);

    /* The sound goes on in the new format */
    if (device->recording) {
        SDL_ClearAudioStream(stream);
        WAIT_FOR(SDL_GetAudioStreamAvailable(stream) > 0);
        CHECK_INT(SDL_GetAudioStreamAvailable(stream) % (480 * sizeof(float)), 0);
    } else {
        const int rendered = SDL_GetAtomicInt(&endpoint->rendered);
        WAIT_FOR(SDL_GetAtomicInt(&endpoint->rendered) > rendered + 1);
    }
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED) {
            physical_events += (event.adevice.which == device->instance_id);
            logical_events += (event.adevice.which == logical);
        }
    }
    CHECK_INT(physical_events, 1);
    CHECK_INT(logical_events, 1);
    SDL_DestroyAudioStream(stream);
}

static void format_change_of_locked_device(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    FakeEndpoint *microphone = FakeAddEndpoint(eCapture, L"Microphone");

    stream_invalidated = SDL_CreateSemaphore(0);
    device_locked = SDL_CreateSemaphore(0);
    fake_hooks.get_current_padding = ChangeFormat;
    InitAudio();

    CheckFormatChange(speakers, FindDevice("Speakers", false));
    CheckFormatChange(microphone, FindDevice("Microphone", true));

    QuitAudio();
    SDL_DestroySemaphore(stream_invalidated);
    SDL_DestroySemaphore(device_locked);
}

/* The headphones that the application uses are unplugged. Windows doesn't know them for a moment, so the management
   thread tries to open them again and again, and then they are back. For SDL that's another device. */

static FakeEndpoint *polled_endpoint;
static SDL_AtomicInt replugged;

static void ReplugWhilePolling(LPCWSTR id)
{
    if (SDL_GetAtomicInt(&polled_endpoint->not_found) && SDL_CompareAndSwapAtomicInt(&replugged, 0, 1)) {
        SDL_SetAtomicInt(&polled_endpoint->not_found, 0);
        CHECK(FakeNotifyDeviceState(polled_endpoint, DEVICE_STATE_NOTPRESENT));
        CHECK(FakeNotifyDeviceState(polled_endpoint, DEVICE_STATE_ACTIVE));
        CHECK(SDL_wcscmp(id, polled_endpoint->id) == 0);
    }
}

static bool DoNothing(void *userdata)
{
    return true;
}

static void replug_while_polling(void)
{
    SDL_AudioDeviceID *devices;
    SDL_AudioDeviceID old_physical, old_logical, new_logical;
    int rendered;
    int count = 0;
    bool result = false;

    REQUIRE(SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree));
    polled_endpoint = FakeAddEndpoint(eRender, L"Headphones");
    fake_hooks.get_device = ReplugWhilePolling;
    InitAudio();
    old_physical = FindDevice("Headphones", false)->instance_id;
    old_logical = SDL_OpenAudioDevice(old_physical, NULL);
    REQUIRE(old_logical != 0);
    WAIT_FOR(SDL_GetAtomicInt(&polled_endpoint->rendered) > 0);
    CHECK_INT(SDL_GetAtomicInt(&polled_endpoint->activated), 1);

    SDL_SetAtomicInt(&polled_endpoint->not_found, 1);
    SDL_SetAtomicInt(&polled_endpoint->unplugged, 1);
    WAIT_FOR(SDL_GetAtomicInt(&replugged));
    REQUIRE(WASAPI_ProxyToManagementThread(DoNothing, NULL, &result) && result);  /* after this, the polling has ended */
    CHECK_INT(SDL_GetAtomicInt(&fake_unknown_ids), 0);
    CHECK_INT(SDL_GetAtomicInt(&polled_endpoint->activated), 1);

    SDL_PumpEvents();
    devices = SDL_GetAudioPlaybackDevices(&count);
    REQUIRE(devices != NULL && count == 1);
    CHECK(devices[0] != old_physical);
    new_logical = SDL_OpenAudioDevice(devices[0], NULL);
    CHECK(new_logical != 0);
    CHECK_INT(SDL_GetAtomicInt(&polled_endpoint->activated), 2);
    rendered = SDL_GetAtomicInt(&polled_endpoint->rendered);
    WAIT_FOR(SDL_GetAtomicInt(&polled_endpoint->rendered) > rendered);
    SDL_free(devices);

    QuitAudio();
}

/* With SDL_HINT_AUDIO_INCLUDE_MONITORS, everything that plays sound is a playback device and a recording device */

static int CountDevices(bool recording, const char *name)
{
    SDL_AudioDeviceID *devices = recording ? SDL_GetAudioRecordingDevices(NULL) : SDL_GetAudioPlaybackDevices(NULL);
    int count = 0;
    int i;

    for (i = 0; devices && devices[i]; i++) {
        if (DeviceIs(devices[i], name)) {
            count++;
        }
    }
    SDL_free(devices);
    return count;
}

/* This ignores the events of the logical devices */
static void CheckDeviceEvents(SDL_EventType type, int num_playback, int num_recording)
{
    SDL_Event event;

    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) == 1) {
        if (SDL_IsAudioDevicePhysical(event.adevice.which)) {
            if (event.adevice.recording) {
                num_recording--;
            } else {
                num_playback--;
            }
        }
    }
    CHECK_INT(num_playback, 0);
    CHECK_INT(num_recording, 0);
}

static void CheckReplug(FakeEndpoint *endpoint, const char *name, int num_playback, int num_recording)
{
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_AUDIO_DEVICE_ADDED, SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED);
    CHECK_INT(CountDevices(false, name), num_playback);
    CHECK_INT(CountDevices(true, name), num_recording);

    CHECK(FakeNotifyDeviceState(endpoint, DEVICE_STATE_NOTPRESENT));
    SDL_PumpEvents();
    CHECK_INT(CountDevices(false, name), 0);
    CHECK_INT(CountDevices(true, name), 0);
    CheckDeviceEvents(SDL_EVENT_AUDIO_DEVICE_REMOVED, num_playback, num_recording);

    CHECK(FakeNotifyDeviceState(endpoint, DEVICE_STATE_ACTIVE));
    SDL_PumpEvents();
    CHECK_INT(CountDevices(false, name), num_playback);
    CHECK_INT(CountDevices(true, name), num_recording);
    CheckDeviceEvents(SDL_EVENT_AUDIO_DEVICE_ADDED, num_playback, num_recording);

    /* A device that is known already isn't added again */
    CHECK(FakeNotifyDeviceState(endpoint, DEVICE_STATE_ACTIVE));
    CHECK_INT(CountDevices(false, name), num_playback);
    CHECK_INT(CountDevices(true, name), num_recording);
}

/* The default playback device changes, and the default recording device doesn't */
static void CheckDefaultPlaybackChange(FakeEndpoint *endpoint, const char *name)
{
    CHECK(FakeNotifyDefaultDevice(endpoint));
    WAIT_FOR(DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, name) || DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, name));
    CHECK(DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, name));
    CHECK(DeviceIs(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, "Microphone"));
}

static void CheckMonitors(FakeEndpoint *headphones, FakeEndpoint *headset, FakeEndpoint *speakers, bool monitors, bool keep_open)
{
    SDL_AudioStream *playback;
    SDL_AudioStream *recording;
    int i;

    SDL_SetHintWithPriority(SDL_HINT_AUDIO_INCLUDE_MONITORS, monitors ? "1" : "0", SDL_HINT_OVERRIDE);
    CHECK(FakeNotifyDefaultDevice(speakers));
    InitAudio();
    playback = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL, NULL, NULL);
    recording = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL, NULL, NULL);
    REQUIRE(playback != NULL && recording != NULL);
    if (keep_open) {  /* then the old devices still exist when the new ones are added */
        CHECK(SDL_OpenAudioDevice(FindDevice("Headphones", false)->instance_id, NULL) != 0);
        CHECK(SDL_OpenAudioDevice(FindDevice("Headset", true)->instance_id, NULL) != 0);
        if (monitors) {
            CHECK(SDL_OpenAudioDevice(FindDevice("Headphones", true)->instance_id, NULL) != 0);
        }
    }

    CheckReplug(headphones, "Headphones", 1, monitors ? 1 : 0);
    CheckReplug(headset, "Headset", 0, 1);

    CheckDefaultPlaybackChange(headphones, "Headphones");
    WAIT_FOR(DeviceIs(SDL_GetAudioStreamDevice(playback), "Headphones"));
    CHECK(DeviceIs(SDL_GetAudioStreamDevice(recording), "Microphone"));
    SDL_DestroyAudioStream(playback);
    SDL_DestroyAudioStream(recording);
    CheckDefaultPlaybackChange(speakers, "Speakers");

    /* The devices get a new id every time, so they will be in any order in the list of devices */
    for (i = 0; i < 16; i++) {
        CheckReplug(headset, "Headset", 0, 1);
        CheckReplug(headphones, "Headphones", 1, monitors ? 1 : 0);
        CheckDefaultPlaybackChange(headphones, "Headphones");
        CheckDefaultPlaybackChange(speakers, "Speakers");
    }

    QuitAudio();
}

static void replug_with_monitors(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    FakeEndpoint *headphones = FakeAddEndpoint(eRender, L"Headphones");
    FakeEndpoint *headset;

    FakeAddEndpoint(eCapture, L"Microphone");
    headset = FakeAddEndpoint(eCapture, L"Headset");

    CheckMonitors(headphones, headset, speakers, false, false);
    CheckMonitors(headphones, headset, speakers, false, true);
    CheckMonitors(headphones, headset, speakers, true, false);
    CheckMonitors(headphones, headset, speakers, true, true);
}

/* A device fails for good, for example because the audio service of Windows was stopped */

static SDL_AtomicInt num_assertions;

static SDL_AssertState SDLCALL CountAssertion(const SDL_AssertData *data, void *userdata)
{
    printf("assertion failed: %s\n", data->condition);
    fflush(stdout);
    SDL_AddAtomicInt(&num_assertions, 1);
    return SDL_ASSERTION_IGNORE;
}

/* The audio thread stops calling the driver after it noticed that the device is lost */
static bool UsesDriver(SDL_AudioDevice *device)
{
    bool result;

    SDL_LockMutex(device->lock);
    result = (device->WaitDevice == WASAPI_WaitDevice);
    SDL_UnlockMutex(device->lock);
    return result;
}

static void CheckFatalError(FakeEndpoint *endpoint, const char *name)
{
    const bool recording = (endpoint->flow == eCapture);
    SDL_AudioDevice *device = FindDevice(name, recording);
    const SDL_AudioDeviceID devid = SDL_OpenAudioDevice(device->instance_id, NULL);

    REQUIRE(devid != 0);
    SDL_SetAtomicInt(&endpoint->error, (int)AUDCLNT_E_SERVICE_NOT_RUNNING);
    WAIT_FOR(!UsesDriver(device));
    CHECK_INT(SDL_GetAtomicInt(&num_assertions), 0);
    SDL_CloseAudioDevice(devid);
    CHECK_INT(SDL_GetAtomicInt(&endpoint->activated), 1);
    SDL_PumpEvents();
    CHECK_INT(CountDevices(recording, name), 0);
}

static void fatal_device_error(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    FakeEndpoint *microphone = FakeAddEndpoint(eCapture, L"Microphone");

    SDL_SetAssertionHandler(CountAssertion, NULL);
    InitAudio();
    CheckFatalError(speakers, "Speakers");
    CheckFatalError(microphone, "Microphone");
    QuitAudio();
}

/* The format of a device changes while the application quits. The audio thread tries to open the device again, but
   the management thread has just disconnected from the devices. */

static FakeEndpoint *quit_endpoint;
static SDL_AudioDevice *quit_device;

static void ChangeFormatWhileQuitting(void)
{
    SDL_AddAtomicInt(&quit_endpoint->generation, 1);
    WAIT_FOR(IsActivationPending(quit_device));
}

static void CheckQuitDuringRecovery(FakeEndpoint *endpoint, const char *name, SDL_AudioDeviceID devid)
{
    SDL_AudioStream *stream;

    InitAudio();
    quit_endpoint = endpoint;
    quit_device = FindDevice(name, endpoint->flow == eCapture);
    stream = SDL_OpenAudioDeviceStream(devid, NULL, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    CHECK(DeviceIs(SDL_GetAudioStreamDevice(stream), name));
    SDL_SetAtomicInt(&endpoint->activated, 0);
    QuitAudio();
    CHECK_INT(SDL_GetAtomicInt(&endpoint->activated), 0);
}

static void quit_during_recovery(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    FakeEndpoint *microphone = FakeAddEndpoint(eCapture, L"Microphone");

    fake_hooks.unregister = ChangeFormatWhileQuitting;
    CheckQuitDuringRecovery(speakers, "Speakers", SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    CheckQuitDuringRecovery(microphone, "Microphone", SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
}

/* The audio thread sees that there is recorded data, but then the device fails before it can get that. The thread
   holds the lock of the device at this point, so it has to give up for now. */

static SDL_AtomicInt lose_stream;
static SDL_AtomicInt break_device;

static void FailToGetBuffer(FakeEndpoint *endpoint)
{
    if (SDL_CompareAndSwapAtomicInt(&lose_stream, 1, 0)) {
        SDL_AddAtomicInt(&endpoint->generation, 1);
    } else if (SDL_CompareAndSwapAtomicInt(&break_device, 1, 0)) {
        SDL_SetAtomicInt(&endpoint->error, (int)AUDCLNT_E_SERVICE_NOT_RUNNING);
    }
}

static void recording_fails_after_wait(void)
{
    FakeEndpoint *microphone = FakeAddEndpoint(eCapture, L"Microphone");
    SDL_AudioDevice *device;
    SDL_AudioStream *stream;

    fake_hooks.get_capture_buffer = FailToGetBuffer;
    InitAudio();
    device = FindDevice("Microphone", true);
    stream = SDL_OpenAudioDeviceStream(device->instance_id, NULL, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    WAIT_FOR(SDL_GetAudioStreamAvailable(stream) > 0);
    CHECK_INT(SDL_GetAtomicInt(&microphone->started), 1);

    /* The format of the device was changed, so it can be opened again */
    SDL_SetAtomicInt(&lose_stream, 1);
    WAIT_FOR(SDL_GetAtomicInt(&microphone->started) == 2);
    SDL_ClearAudioStream(stream);
    WAIT_FOR(SDL_GetAudioStreamAvailable(stream) > 0);
    SDL_PumpEvents();
    CHECK_INT(CountDevices(true, "Microphone"), 1);

    /* The device fails for good */
    SDL_SetAtomicInt(&break_device, 1);
    WAIT_FOR(SDL_GetAtomicInt(&device->zombie));
    SDL_PumpEvents();
    CHECK_INT(CountDevices(true, "Microphone"), 0);
    CHECK_INT(SDL_GetAtomicInt(&microphone->started), 2);

    SDL_DestroyAudioStream(stream);
    QuitAudio();
}

static void playback_prefills_two_periods(void)
{
    FakeEndpoint *speakers = FakeAddEndpoint(eRender, L"Speakers");
    SDL_AudioStream *stream;

    /* Pause the fake hardware engine so no WASAPI event can fire yet.
       Before the fix, WASAPI_WaitDevice blocked in WaitForSingleObjectEx() before
       checking IAudioClient_GetCurrentPadding(), leaving 0 buffers queued until
       the first hardware tick (and only 1 buffer queued after it). With the fix,
       WASAPI_WaitDevice checks padding first and immediately prefills both periods
       (2 * 480 = 960 frames) before ever waiting on the event handle. */
    SDL_SetAtomicInt(&speakers->pause_engine, 1);
    InitAudio();
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));

    WAIT_FOR(SDL_GetAtomicInt(&speakers->rendered) >= 2);
    CHECK_INT(SDL_GetAtomicInt(&speakers->rendered), 2);
    CHECK_INT(SDL_GetAtomicInt(&speakers->max_padding), 960);

    /* Unpause the engine and verify steady double-buffered playback with zero underruns */
    SDL_SetAtomicInt(&speakers->pause_engine, 0);
    WAIT_FOR(SDL_GetAtomicInt(&speakers->rendered) >= 6);
    CHECK_INT(SDL_GetAtomicInt(&speakers->underruns), 0);

    SDL_DestroyAudioStream(stream);
    QuitAudio();
}

/* Windows microphone privacy revocation returns E_ACCESSDENIED on capture streams and IMMDevice::Activate().
   Keep the physical recording device enumerated instead of disconnecting it permanently, and resume capture
   automatically once permission is granted again. */
static void recording_permission_revoked_preserves_device(void)
{
    FakeEndpoint *microphone = FakeAddEndpoint(eCapture, L"Microphone");
    SDL_AudioDevice *device;
    SDL_AudioStream *stream;

    InitAudio();
    device = FindDevice("Microphone", true);
    stream = SDL_OpenAudioDeviceStream(device->instance_id, NULL, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    WAIT_FOR(SDL_GetAudioStreamAvailable(stream) > 0);
    CHECK_INT(SDL_GetAtomicInt(&microphone->started), 1);

    /* Revoke microphone privacy permission: active capture fails with E_ACCESSDENIED and
       subsequent IMMDevice::Activate() attempts also return E_ACCESSDENIED. */
    SDL_SetAtomicInt(&microphone->activate_error, (int)E_ACCESSDENIED);
    SDL_SetAtomicInt(&microphone->error, (int)E_ACCESSDENIED);

    /* Wait until the active WASAPI client has been torn down and recovery enters retry mode. */
    WAIT_FOR(SDL_GetAtomicInt(&fake_num_clients) == 0);
    SDL_Delay(120);
    SDL_PumpEvents();

    /* Physical recording device must stay alive, non-zombie, and enumerable. */
    CHECK_INT(SDL_GetAtomicInt(&device->zombie), 0);
    CHECK(UsesDriver(device));
    CHECK_INT(CountDevices(true, "Microphone"), 1);

    /* Re-grant microphone permission: WASAPI recovery must automatically reactivate and resume capture. */
    SDL_SetAtomicInt(&microphone->error, 0);
    SDL_SetAtomicInt(&microphone->activate_error, 0);
    WAIT_FOR(SDL_GetAtomicInt(&microphone->started) >= 2);
    CHECK(SDL_ClearAudioStream(stream));
    WAIT_FOR(SDL_GetAudioStreamAvailable(stream) > 0);
    SDL_PumpEvents();
    CHECK_INT(CountDevices(true, "Microphone"), 1);

    SDL_DestroyAudioStream(stream);
    QuitAudio();
}

static const RegressionCase cases[] = {
    { "open_during_default_change", open_during_default_change },
    { "default_change_during_recovery", default_change_during_recovery },
    { "format_change_of_locked_device", format_change_of_locked_device },
    { "replug_while_polling", replug_while_polling },
    { "replug_with_monitors", replug_with_monitors },
    { "fatal_device_error", fatal_device_error },
    { "quit_during_recovery", quit_during_recovery },
    { "recording_fails_after_wait", recording_fails_after_wait },
    { "playback_prefills_two_periods", playback_prefills_two_periods },
    { "recording_permission_revoked_preserves_device", recording_permission_revoked_preserves_device },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
