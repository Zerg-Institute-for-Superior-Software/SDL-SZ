/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests how audio devices are opened, closed and replaced, on a fake backend.
 * SDL_AUDIO_DRIVER_PRIVATE makes SDL_audio.c use PRIVATEAUDIO_bootstrap, which
 * is defined here. There are no audio threads, the tests do their work.
 *
 * Many of these bugs need two threads that do something in a certain order. To
 * get that order every time, SDL_audio.c is built with hooks in some functions.
 */
#include "SDL_internal.h"
#include <SDL3/SDL.h>
#include "SDL_hashtable.h"

static SDL_Mutex *watched_mutex;
static SDL_Semaphore *helper_waits;  /* gets a signal when another thread is about to lock that mutex, to wait for a condition, or done */

static SDL_Mutex *hooked_mutex;
static void (*on_next_lock)(void);  /* called once when something is about to lock that mutex, or to try it */

static void CallLockHook(SDL_Mutex *mutex)
{
    void (*callback)(void) = on_next_lock;

    if (callback && mutex == hooked_mutex) {
        on_next_lock = NULL;
        callback();
    }
}

static void SDL_NO_THREAD_SAFETY_ANALYSIS LockMutexWithHook(SDL_Mutex *mutex)
{
    CallLockHook(mutex);
    if (mutex && mutex == watched_mutex && !SDL_IsMainThread()) {
        SDL_SignalSemaphore(helper_waits);
    }
    SDL_LockMutex(mutex);
}

static bool SDL_NO_THREAD_SAFETY_ANALYSIS TryLockMutexWithHook(SDL_Mutex *mutex)
{
    CallLockHook(mutex);
    return SDL_TryLockMutex(mutex);
}

static SDL_Semaphore *late_wakeup;  /* the next thread that waits for a condition goes on when this gets a signal, so it can be later than others */

static void SDL_NO_THREAD_SAFETY_ANALYSIS WaitConditionWithHook(SDL_Condition *cond, SDL_Mutex *mutex)
{
    SDL_Semaphore *wakeup = late_wakeup;

    late_wakeup = NULL;
    if (helper_waits && !SDL_IsMainThread()) {
        SDL_SignalSemaphore(helper_waits);
    }
    if (wakeup) {
        SDL_UnlockMutex(mutex);
        SDL_WaitSemaphore(wakeup);
        SDL_LockMutex(mutex);
    } else {
        SDL_WaitCondition(cond, mutex);
    }
}

static bool hash_table_is_full;  /* there is no memory for another item */

static bool InsertIntoHashTableWithHook(SDL_HashTable *table, const void *key, const void *value, bool replace)
{
    if (hash_table_is_full) {
        return SDL_OutOfMemory();
    }
    return SDL_InsertIntoHashTable(table, key, value, replace);
}

static void (*before_write_lock)(void);  /* called whenever something is about to change the list of devices */

static void SDL_NO_THREAD_SAFETY_ANALYSIS LockRWLockForWritingWithHook(SDL_RWLock *rwlock)
{
    if (before_write_lock) {
        before_write_lock();
    }
    SDL_LockRWLockForWriting(rwlock);
}

static void (*after_next_rwlock_unlock)(void);  /* called once when something is done with the list of devices */

static void SDL_NO_THREAD_SAFETY_ANALYSIS UnlockRWLockWithHook(SDL_RWLock *rwlock)
{
    void (*callback)(void) = after_next_rwlock_unlock;

    SDL_UnlockRWLock(rwlock);
    if (callback) {
        after_next_rwlock_unlock = NULL;
        callback();
    }
}

static void (*on_next_strcmp)(void);  /* called once when something compares strings, like the names of audio drivers */

static int StrcmpWithHook(const char *str1, const char *str2)
{
    void (*callback)(void) = on_next_strcmp;

    if (callback) {
        on_next_strcmp = NULL;
        callback();
    }
    return SDL_strcmp(str1, str2);
}

static bool ShouldInitWithHook(SDL_InitState *state)
{
    if (helper_waits && !SDL_IsMainThread()) {
        SDL_SignalSemaphore(helper_waits);
    }
    return SDL_ShouldInit(state);
}

static void (*before_memcmp)(const void *data);  /* called whenever something compares memory, like channel maps */

static int MemcmpWithHook(const void *data1, const void *data2, size_t size)
{
    if (before_memcmp) {
        before_memcmp(data1);
    }
    return SDL_memcmp(data1, data2, size);
}

static bool cant_create_threads;

static SDL_Thread *CreateThreadWithHook(SDL_ThreadFunction function, const char *name, void *data)
{
    if (cant_create_threads) {
        SDL_SetError("There are too many threads");
        return NULL;
    }
    return SDL_CreateThread(function, name, data);
}

#undef SDL_CreateThread
#define SDL_CreateThread CreateThreadWithHook
#undef SDL_memcmp
#define SDL_memcmp MemcmpWithHook
#undef SDL_strcmp
#define SDL_strcmp StrcmpWithHook
#undef SDL_ShouldInit
#define SDL_ShouldInit ShouldInitWithHook
#undef SDL_LockMutex
#define SDL_LockMutex LockMutexWithHook
#undef SDL_TryLockMutex
#define SDL_TryLockMutex TryLockMutexWithHook
#undef SDL_WaitCondition
#define SDL_WaitCondition WaitConditionWithHook
#undef SDL_LockRWLockForWriting
#define SDL_LockRWLockForWriting LockRWLockForWritingWithHook
#undef SDL_UnlockRWLock
#define SDL_UnlockRWLock UnlockRWLockWithHook
#define SDL_InsertIntoHashTable InsertIntoHashTableWithHook

#include "../../../src/audio/SDL_audio.c"

#include "regression.h"

/* How long to wait for another thread that should be done at once */
#define TIMEOUT_MS 5000

struct SDL_PrivateAudioData
{
    Uint8 *buffer;
    SDL_Semaphore *wait_sem;
};

/* What the fake hardware does */
static struct
{
    int num_open;  /* the number of open devices */
    int num_started;  /* how many devices were opened completely, since the start of the test */
    int num_destroyed;  /* how many devices SDL doesn't know anymore, since the start of the test */
    int num_unblock_calls;
    int num_null_hidden_unblock_calls;
    bool use_audio_thread;
    bool open_fails;
    bool post_open_fails;
    bool has_backend_volume_control;
    bool set_gain_fails;
    float backend_gain;
    int failing_freq;  /* it doesn't start with this sample rate */
    const int *surround_map;  /* the order of the channels, if there are 6 */
    SDL_Semaphore *thread_waiting;
    void (*on_next_post_open)(void);  /* called once while a device is being started */
    void (*on_next_close)(void);  /* called once while a device is being closed */
} hardware;

static SDL_AudioDevice *speakers;  /* the default playback device */
static SDL_AudioDevice *headphones;
static SDL_AudioDevice *microphone;  /* the default recording device */

static bool FAKE_OpenDevice(SDL_AudioDevice *device)
{
    if (hardware.open_fails) {
        return SDL_SetError("The fake hardware refused to open");
    }
    device->hidden = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*device->hidden));
    REQUIRE(device->hidden != NULL);
    device->hidden->buffer = (Uint8 *)SDL_calloc(1, device->buffer_size);
    REQUIRE(device->hidden->buffer != NULL);
    if (hardware.use_audio_thread) {
        device->hidden->wait_sem = SDL_CreateSemaphore(0);
        REQUIRE(device->hidden->wait_sem != NULL);
    }
    if (hardware.surround_map && device->spec.channels == 6) {
        device->chmap = SDL_ChannelMapDup(hardware.surround_map, 6);
        REQUIRE(device->chmap != NULL);
    }
    hardware.num_open++;
    return true;
}

static bool FAKE_WaitDevice(SDL_AudioDevice *device)
{
    if (hardware.thread_waiting) {
        SDL_SignalSemaphore(hardware.thread_waiting);
    }
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        if (SDL_WaitSemaphoreTimeout(device->hidden->wait_sem, -1)) {
            return true;
        }
    }
    return true;
}

static void FAKE_UnblockWaitDevice(SDL_AudioDevice *device)
{
    hardware.num_unblock_calls++;
    if (!device->hidden) {
        hardware.num_null_hidden_unblock_calls++;
        return;
    }
    if (device->hidden->wait_sem) {
        SDL_SignalSemaphore(device->hidden->wait_sem);
    }
}

static bool FAKE_PostOpenDevice(SDL_AudioDevice *device)
{
    void (*callback)(void) = hardware.on_next_post_open;

    if (callback) {
        hardware.on_next_post_open = NULL;
        callback();
    }
    REQUIRE(device->hidden != NULL);  /* it must stay open until this is done */
    if (hardware.post_open_fails || device->spec.freq == hardware.failing_freq) {
        return SDL_SetError("The fake hardware doesn't start");
    }
    hardware.num_started++;
    return true;
}

static void FAKE_CloseDevice(SDL_AudioDevice *device)
{
    void (*callback)(void) = hardware.on_next_close;

    if (callback) {
        hardware.on_next_close = NULL;
        callback();
    }
    CHECK(!device->processing);  /* the audio thread needs it until the end of the buffer */
    if (device->hidden) {
        if (device->hidden->wait_sem) {
            SDL_DestroySemaphore(device->hidden->wait_sem);
        }
        SDL_free(device->hidden->buffer);
        SDL_free(device->hidden);
        device->hidden = NULL;
        hardware.num_open--;
    }
}

static void FAKE_FreeDeviceHandle(SDL_AudioDevice *device)
{
    hardware.num_destroyed++;
}

static Uint8 *FAKE_GetDeviceBuf(SDL_AudioDevice *device, int *buffer_size)
{
    return device->hidden->buffer;
}

static int FAKE_RecordDevice(SDL_AudioDevice *device, void *buffer, int buflen)
{
    SDL_memset(buffer, device->silence_value, buflen);
    return buflen;
}

static void FAKE_DetectDevices(SDL_AudioDevice **default_playback, SDL_AudioDevice **default_recording)
{
    speakers = SDL_AddAudioDevice(false, "Speakers", NULL, NULL, NULL, &speakers);
    headphones = SDL_AddAudioDevice(false, "Headphones", NULL, NULL, NULL, &headphones);
    microphone = SDL_AddAudioDevice(true, "Microphone", NULL, NULL, NULL, &microphone);
    *default_playback = speakers;
    *default_recording = microphone;
}

static bool FAKE_SetDeviceGain(SDL_AudioDevice *device, float gain)
{
    if (hardware.set_gain_fails) {
        return SDL_SetError("Fake hardware refused gain change");
    }
    hardware.backend_gain = gain;
    return true;
}

static float FAKE_GetDeviceGain(SDL_AudioDevice *device)
{
    return hardware.backend_gain;
}

static bool FAKE_Init(SDL_AudioDriverImpl *impl)
{
    impl->DetectDevices = FAKE_DetectDevices;
    impl->OpenDevice = FAKE_OpenDevice;
    impl->PostOpenDevice = FAKE_PostOpenDevice;
    impl->CloseDevice = FAKE_CloseDevice;
    impl->FreeDeviceHandle = FAKE_FreeDeviceHandle;
    impl->WaitDevice = FAKE_WaitDevice;
    impl->WaitRecordingDevice = FAKE_WaitDevice;
    impl->UnblockWaitDevice = FAKE_UnblockWaitDevice;
    impl->GetDeviceBuf = FAKE_GetDeviceBuf;
    impl->RecordDevice = FAKE_RecordDevice;
    if (hardware.has_backend_volume_control) {
        impl->SetDeviceGain = FAKE_SetDeviceGain;
        impl->GetDeviceGain = FAKE_GetDeviceGain;
        impl->HasBackendVolumeControl = true;
    }
    impl->ProvidesOwnCallbackThread = !hardware.use_audio_thread;  /* most tests call thread functions directly */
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

/* A thread that must finish in time */
typedef struct Helper
{
    void (*run)(void);
    SDL_Semaphore *done;
    SDL_Thread *thread;
} Helper;

static int SDLCALL RunHelper(void *userdata)
{
    Helper *helper = (Helper *)userdata;
    helper->run();
    if (helper_waits) {
        SDL_SignalSemaphore(helper_waits);
    }
    SDL_SignalSemaphore(helper->done);
    return 0;
}

static void StartHelper(Helper *helper, void (*run)(void))
{
    helper->run = run;
    helper->done = SDL_CreateSemaphore(0);
    REQUIRE(helper->done != NULL);
    helper->thread = SDL_CreateThread(RunHelper, "helper", helper);
    REQUIRE(helper->thread != NULL);
}

static void FinishHelper(Helper *helper)
{
    REQUIRE(SDL_WaitSemaphoreTimeout(helper->done, TIMEOUT_MS));  /* if this fails, the thread is stuck */
    SDL_WaitThread(helper->thread, NULL);
    SDL_DestroySemaphore(helper->done);
}

/* Lets a thread run until it waits for the mutex, which the main thread must have locked, or for a condition, or until it's done. */
static void StartHelperAndWait(Helper *helper, void (*run)(void), SDL_Mutex *mutex)
{
    helper_waits = SDL_CreateSemaphore(0);
    REQUIRE(helper_waits != NULL);
    watched_mutex = mutex;
    StartHelper(helper, run);
    REQUIRE(SDL_WaitSemaphoreTimeout(helper_waits, TIMEOUT_MS));
}

static void FinishWaitingHelper(Helper *helper)
{
    FinishHelper(helper);
    watched_mutex = NULL;
    SDL_DestroySemaphore(helper_waits);
    helper_waits = NULL;
}

static SDL_Mutex *mutex_to_lock;
static bool mutex_was_free;

static void SDL_NO_THREAD_SAFETY_ANALYSIS TryLock(void)
{
    mutex_was_free = SDL_TryLockMutex(mutex_to_lock);
    if (mutex_was_free) {
        SDL_UnlockMutex(mutex_to_lock);
    }
}

static bool IsMutexFree(SDL_Mutex *mutex)
{
    Helper helper;

    mutex_to_lock = mutex;
    StartHelper(&helper, TryLock);
    FinishHelper(&helper);
    return mutex_was_free;
}

/* Other threads can only use a device while nothing holds its lock */
static bool IsDeviceFree(SDL_AudioDevice *device)
{
    return IsMutexFree(device->lock);
}

/* Checks that the logical device plays or records on that hardware. */
static void CheckHardware(SDL_AudioDeviceID id, SDL_AudioDevice *device)
{
    const char *name = SDL_GetAudioDeviceName(id);

    if (!name || SDL_strcmp(name, device->name) != 0) {
        printf("the device is on '%s', expected '%s'\n", name ? name : "(null)", device->name);
        CHECK(!"wrong hardware");
    }
    CHECK(device->currently_opened && device->hidden != NULL);
}

/* If the new default device doesn't start, everything stays on the old one, and both can still be used. */
static void default_change_post_open_fails(void)
{
    SDL_AudioDeviceID id;

    StartAudio();
    id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(id);
    CheckHardware(id, speakers);

    hardware.post_open_fails = true;
    SDL_DefaultAudioDeviceChanged(headphones);
    CheckHardware(id, speakers);
    CHECK(headphones->hidden == NULL);
    CHECK_INT(hardware.num_open, 1);
    REQUIRE(IsDeviceFree(speakers));
    REQUIRE(IsDeviceFree(headphones));

    /* it works the next time */
    hardware.post_open_fails = false;
    SDL_DefaultAudioDeviceChanged(speakers);
    CheckHardware(id, speakers);
    SDL_DefaultAudioDeviceChanged(headphones);
    CheckHardware(id, headphones);
    CHECK(speakers->hidden == NULL);
    CHECK_INT(hardware.num_open, 1);
    REQUIRE(IsDeviceFree(speakers));
    REQUIRE(IsDeviceFree(headphones));

    SDL_CloseAudioDevice(id);
    CHECK_INT(hardware.num_open, 0);
    SDL_Quit();
}

static SDL_AudioDeviceID playback_id;
static SDL_AudioStream *effect;

static SDL_AudioStream *CreateStream(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);

    REQUIRE(stream != NULL);
    return stream;
}

static void UnbindEffect(void)
{
    SDL_UnbindAudioStream(effect);
}

static void DestroyEffect(void)
{
    SDL_DestroyAudioStream(effect);
    effect = NULL;
}

/* A stream is unbound or destroyed while another thread closes its device. */
static void unbind_during_close(void)
{
    static void (* const actions[])(void) = { UnbindEffect, DestroyEffect };
    Helper helper;
    int refcount;
    int i;

    StartAudio();
    refcount = SDL_GetAtomicInt(&speakers->refcount);

    for (i = 0; i < SDL_arraysize(actions); ++i) {
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        effect = CreateStream();
        REQUIRE(playback_id && SDL_BindAudioStream(playback_id, effect));

        SDL_LockMutex(speakers->lock);
        StartHelperAndWait(&helper, actions[i], speakers->lock);
        SDL_CloseAudioDevice(playback_id);
        SDL_UnlockMutex(speakers->lock);
        FinishWaitingHelper(&helper);

        if (effect) {
            CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
            DestroyEffect();
        }
        REQUIRE(IsDeviceFree(speakers));
        CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    }

    /* the stream is on another logical device when the thread gets the lock */
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    effect = CreateStream();
    REQUIRE(playback_id && SDL_BindAudioStream(playback_id, effect));
    SDL_LockMutex(speakers->lock);
    StartHelperAndWait(&helper, UnbindEffect, speakers->lock);
    SDL_CloseAudioDevice(playback_id);
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(playback_id && SDL_BindAudioStream(playback_id, effect));
    SDL_UnlockMutex(speakers->lock);
    FinishWaitingHelper(&helper);
    CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
    REQUIRE(IsDeviceFree(speakers));

    SDL_CloseAudioDevice(playback_id);
    CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    DestroyEffect();
    SDL_Quit();
}

/* A stream is unbound or destroyed while the default device changes, for example because headphones are plugged in. */
static void unbind_during_default_change(void)
{
    static void (* const actions[])(void) = { UnbindEffect, DestroyEffect };
    int i;

    for (i = 0; i < SDL_arraysize(actions); ++i) {
        SDL_AudioStream *music;
        Helper helper;

        StartAudio();
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        music = CreateStream();
        effect = CreateStream();
        REQUIRE(playback_id && SDL_BindAudioStream(playback_id, music) && SDL_BindAudioStream(playback_id, effect));

        SDL_LockMutex(speakers->lock);
        StartHelperAndWait(&helper, actions[i], speakers->lock);
        SDL_DefaultAudioDeviceChanged(headphones);
        SDL_UnlockMutex(speakers->lock);
        FinishWaitingHelper(&helper);

        CheckHardware(playback_id, headphones);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));
        if (effect) {
            CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
            DestroyEffect();
        }
        CHECK_INT(SDL_GetAudioStreamDevice(music), playback_id);

        SDL_CloseAudioDevice(playback_id);
        SDL_DestroyAudioStream(music);
        SDL_Quit();
    }
}

/* The streams that another thread unbinds in one call */
static SDL_AudioStream *streams_to_unbind[2];

static void UnbindStreams(void)
{
    SDL_UnbindAudioStreams(streams_to_unbind, SDL_arraysize(streams_to_unbind));
}

static SDL_AudioDeviceID recording_id;
static SDL_AudioStream *playback_streams[2];
static SDL_AudioStream *recording_streams[2];
static bool helper_waits_for_stream;
static Helper unbind_helper;

/* Runs in the callback of recording_streams[1]. The audio thread has locked the recording device and the stream now. */
static void SDLCALL UnbindInCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    SDL_AudioStream *streams[2];

    SDL_SetAudioStreamPutCallback(stream, NULL, NULL);

    streams_to_unbind[0] = playback_streams[0];
    streams_to_unbind[1] = helper_waits_for_stream ? stream : recording_streams[0];
    StartHelperAndWait(&unbind_helper, UnbindStreams, helper_waits_for_stream ? stream->lock : microphone->lock);

    /* the other thread can't have the playback device while it waits for something else, or this would never end */
    REQUIRE(IsDeviceFree(speakers));
    streams[0] = stream;
    streams[1] = playback_streams[1];
    SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
}

/* Two threads unbind streams from the same two devices, in a different order. */
static void unbind_two_devices(void)
{
    int i, j;

    StartAudio();
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    recording_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL);
    REQUIRE(playback_id && recording_id);

    for (i = 0; i < 2; ++i) {
        helper_waits_for_stream = (i == 1);
        for (j = 0; j < 2; ++j) {
            playback_streams[j] = CreateStream();
            recording_streams[j] = CreateStream();
            REQUIRE(SDL_BindAudioStream(playback_id, playback_streams[j]));
            REQUIRE(SDL_BindAudioStream(recording_id, recording_streams[j]));
        }
        REQUIRE(SDL_SetAudioStreamPutCallback(recording_streams[1], UnbindInCallback, NULL));

        SDL_RecordingAudioThreadIterate(microphone);
        FinishWaitingHelper(&unbind_helper);

        CHECK_INT(SDL_GetAudioStreamDevice(playback_streams[0]), 0);
        CHECK_INT(SDL_GetAudioStreamDevice(playback_streams[1]), 0);
        CHECK_INT(SDL_GetAudioStreamDevice(recording_streams[0]), helper_waits_for_stream ? recording_id : 0);
        CHECK_INT(SDL_GetAudioStreamDevice(recording_streams[1]), 0);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(microphone));
        for (j = 0; j < 2; ++j) {
            SDL_DestroyAudioStream(playback_streams[j]);
            SDL_DestroyAudioStream(recording_streams[j]);
        }
    }

    SDL_CloseAudioDevice(playback_id);
    SDL_CloseAudioDevice(recording_id);
    SDL_Quit();
}

/* Unbinding a stream that isn't bound does nothing, also if it was bound at the start of the same call. */
static void unbind_stream_twice(void)
{
    SDL_AudioStream *streams[6];
    SDL_AudioStream *music;
    SDL_AudioDeviceID second_id;
    int refcount;

    StartAudio();
    refcount = SDL_GetAtomicInt(&speakers->refcount);
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    second_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(playback_id && second_id);
    effect = CreateStream();
    music = CreateStream();
    streams[0] = effect;
    streams[1] = NULL;
    streams[2] = CreateStream();  /* never bound */
    streams[3] = effect;
    streams[4] = CreateStream();
    streams[5] = effect;
    REQUIRE(SDL_BindAudioStream(playback_id, effect));
    REQUIRE(SDL_BindAudioStream(playback_id, music));
    REQUIRE(SDL_BindAudioStream(second_id, streams[4]));

    SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
    CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
    CHECK_INT(SDL_GetAudioStreamDevice(streams[2]), 0);
    CHECK_INT(SDL_GetAudioStreamDevice(streams[4]), 0);
    CHECK_INT(SDL_GetAudioStreamDevice(music), playback_id);
    REQUIRE(IsDeviceFree(speakers));

    SDL_CloseAudioDevice(playback_id);
    SDL_CloseAudioDevice(second_id);
    CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    CHECK_INT(hardware.num_open, 0);
    SDL_DestroyAudioStream(effect);
    SDL_DestroyAudioStream(music);
    SDL_DestroyAudioStream(streams[2]);
    SDL_DestroyAudioStream(streams[4]);
    SDL_Quit();
}

/* If a device doesn't start, SDL_OpenAudioDevice() fails, closes it, and the next call tries it again. */
static void open_post_open_fails(void)
{
    int refcount;
    int i;

    StartAudio();
    refcount = SDL_GetAtomicInt(&speakers->refcount);

    hardware.post_open_fails = true;
    for (i = 0; i < 2; ++i) {
        SDL_ClearError();
        CHECK_INT(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL), 0);
        printf("error: %s\n", SDL_GetError());
        CHECK(SDL_strcmp(SDL_GetError(), "The fake hardware doesn't start") == 0);
        CHECK_INT(hardware.num_open, 0);
        CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    }

    hardware.post_open_fails = false;
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    CHECK(playback_id != 0);
    CHECK_INT(hardware.num_started, 1);
    CheckHardware(playback_id, speakers);
    SDL_CloseAudioDevice(playback_id);
    CHECK_INT(hardware.num_open, 0);
    CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    SDL_Quit();
}

/* The same if there is no memory for the new device ID. */
static void open_without_memory_for_id(void)
{
    SDL_AudioDeviceID second_id;
    int refcount;

    StartAudio();
    refcount = SDL_GetAtomicInt(&speakers->refcount);

    hash_table_is_full = true;
    CHECK_INT(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL), 0);
    CHECK_INT(hardware.num_open, 0);
    CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);

    hash_table_is_full = false;
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    CHECK(playback_id != 0);
    CheckHardware(playback_id, speakers);
    refcount = SDL_GetAtomicInt(&speakers->refcount);

    /* a device that is open already stays open */
    hash_table_is_full = true;
    second_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    CHECK_INT(second_id, 0);
    CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
    CheckHardware(playback_id, speakers);
    hash_table_is_full = false;

    SDL_CloseAudioDevice(playback_id);
    CHECK_INT(hardware.num_open, 0);
    SDL_Quit();
}

/* The result of a call with playback_id in another thread */
static bool call_succeeded;
static char call_error[64];

static void SetResult(bool result)
{
    call_succeeded = result;
    SDL_strlcpy(call_error, result ? "" : SDL_GetError(), sizeof(call_error));
}

static void SetGain(void)
{
    SDL_ClearError();
    SetResult(SDL_SetAudioDeviceGain(playback_id, 0.5f));
}

static void Pause(void)
{
    SDL_ClearError();
    SetResult(SDL_PauseAudioDevice(playback_id));
}

static void GetFormat(void)
{
    SDL_AudioSpec spec;
    SDL_ClearError();
    SetResult(SDL_GetAudioDeviceFormat(playback_id, &spec, NULL));
}

static void BindEffect(void)
{
    SDL_ClearError();
    SetResult(SDL_BindAudioStream(playback_id, effect));
}

static void CloseDevice(void)
{
    SDL_ClearError();
    SDL_CloseAudioDevice(playback_id);
    SetResult(*SDL_GetError() == '\0');
}

/* A logical device is used while another thread closes it or changes the default device. */
static void use_during_close(void)
{
    static void (* const actions[])(void) = { SetGain, Pause, GetFormat, BindEffect, CloseDevice };
    Helper helper;
    int num_open;
    int i;

    for (i = 0; i < SDL_arraysize(actions); ++i) {
        int refcount;

        printf("action #%d\n", i);
        StartAudio();
        num_open = hardware.num_open;
        refcount = SDL_GetAtomicInt(&speakers->refcount);
        effect = CreateStream();

        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(playback_id);
        SDL_LockMutex(speakers->lock);
        StartHelperAndWait(&helper, actions[i], speakers->lock);
        SDL_CloseAudioDevice(playback_id);
        SDL_UnlockMutex(speakers->lock);
        FinishWaitingHelper(&helper);

        CHECK(!call_succeeded);
        CHECK(SDL_strcmp(call_error, "Invalid audio device instance ID") == 0);
        CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
        REQUIRE(IsDeviceFree(speakers));
        CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), refcount);
        CHECK_INT(hardware.num_open, num_open);

        /* a device that only moved to other hardware can still be used */
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(playback_id);
        SDL_LockMutex(speakers->lock);
        StartHelperAndWait(&helper, actions[i], speakers->lock);
        SDL_DefaultAudioDeviceChanged(headphones);
        SDL_UnlockMutex(speakers->lock);
        FinishWaitingHelper(&helper);

        CHECK(call_succeeded);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));
        CHECK_INT(SDL_GetAudioStreamDevice(effect), (actions[i] == BindEffect) ? playback_id : 0);
        if (actions[i] == SetGain) {
            CHECK(SDL_GetAudioDeviceGain(playback_id) == 0.5f);
        } else if (actions[i] == Pause) {
            CHECK(SDL_AudioDevicePaused(playback_id));
        }
        if (actions[i] != CloseDevice) {
            CheckHardware(playback_id, headphones);
            SDL_CloseAudioDevice(playback_id);
        }
        CHECK_INT(hardware.num_open, num_open);
        DestroyEffect();
        SDL_Quit();
    }
}

static SDL_AudioDeviceID headphones_id;

static void UnplugHeadphones(void)
{
    SDL_AudioDeviceDisconnected(headphones);
    CHECK_INT(hardware.num_destroyed, 0);  /* the thread that has just found the device still uses it */
}

static void UnplugSpeakers(void)
{
    SDL_AudioDeviceDisconnected(speakers);
}

static bool GotRemovedEvent(SDL_AudioDeviceID id)
{
    SDL_Event event;
    bool result = false;

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_AUDIO_DEVICE_REMOVED && event.adevice.which == id) {
            result = true;
        }
    }
    return result;
}

static bool looked_up_headphones;

/* Looks the headphones up when nothing uses them anymore, but they are still in the list. */
static void LookUpUnusedHeadphones(void)
{
    if (!looked_up_headphones && SDL_GetAtomicInt(&headphones->refcount) == 0) {
        SDL_AudioSpec spec;

        looked_up_headphones = true;
        SDL_ClearError();
        CHECK(!SDL_GetAudioDeviceFormat(headphones_id, &spec, NULL));
        CHECK(SDL_strcmp(SDL_GetError(), "Invalid audio device instance ID") == 0);
        CHECK_INT(hardware.num_destroyed, 0);
    }
}

/* Hardware is unplugged while another thread looks it up. The hooks do what the other thread would do at that point. */
static void unplug_during_lookup(void)
{
    SDL_AudioSpec spec;

    StartAudio();
    headphones_id = headphones->instance_id;
    CHECK(SDL_GetAudioDeviceFormat(headphones_id, &spec, NULL));
    SDL_zero(spec);
    after_next_rwlock_unlock = UnplugHeadphones;
    CHECK(SDL_GetAudioDeviceFormat(headphones_id, &spec, NULL));
    CHECK(after_next_rwlock_unlock == NULL);
    CHECK_INT(spec.freq, DEFAULT_AUDIO_PLAYBACK_FREQUENCY);
    CHECK_INT(hardware.num_destroyed, 1);
    CHECK(!SDL_GetAudioDeviceFormat(headphones_id, &spec, NULL));
    SDL_Quit();

    hardware.num_destroyed = 0;
    StartAudio();
    headphones_id = headphones->instance_id;
    before_write_lock = LookUpUnusedHeadphones;
    SDL_AudioDeviceDisconnected(headphones);
    before_write_lock = NULL;
    CHECK(looked_up_headphones);
    CHECK_INT(hardware.num_destroyed, 1);
    CHECK(!SDL_GetAudioDeviceFormat(headphones_id, &spec, NULL));
    SDL_Quit();
}

static void DestroyHeadphones(void)
{
    SDL_AudioDeviceDisconnected(headphones);
    CHECK_INT(hardware.num_destroyed, 1);
}

/* A backend looks up a device to report something about it, and gets a pointer. But another thread destroys the device before
   the backend goes on, as it was unplugged. */
static void unplug_during_find(void)
{
    int i;

    for (i = 0; i < 4; ++i) {
        SDL_AudioDevice *device;

        printf("report #%d\n", i);
        hardware.num_destroyed = 0;
        StartAudio();
        headphones_id = headphones->instance_id;
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(playback_id);

        after_next_rwlock_unlock = DestroyHeadphones;
        device = SDL_FindPhysicalAudioDeviceByHandle(&headphones);
        CHECK(after_next_rwlock_unlock == NULL);
        if (device) {
            REQUIRE(device->instance_id == headphones_id);  /* it wasn't freed */
            if (i == 0) {
                SDL_DefaultAudioDeviceChanged(device);
            } else if (i == 1) {
                SDL_AudioDeviceDisconnected(device);
            } else if (i == 2) {
                /* some backends do this on another thread */
                RefPhysicalAudioDevice(device);
                SDL_DefaultAudioDeviceChanged(device);
                UnrefPhysicalAudioDevice(device);
            } else {
                RefPhysicalAudioDevice(device);
                RefPhysicalAudioDevice(device);
                UnrefPhysicalAudioDevice(device);
                SDL_AudioDeviceDisconnected(device);
                UnrefPhysicalAudioDevice(device);
                SDL_DefaultAudioDeviceChanged(device);
            }
        }
        CHECK_INT(hardware.num_destroyed, 1);
        CHECK_INT(current_audio.default_playback_device_id, speakers->instance_id);
        CheckHardware(playback_id, speakers);
        CHECK(!GotRemovedEvent(playback_id));

        /* a device that still exists can become the default */
        headphones = SDL_AddAudioDevice(false, "Headphones", NULL, NULL, NULL, &headphones);
        REQUIRE(headphones != NULL);
        device = SDL_FindPhysicalAudioDeviceByHandle(&headphones);
        CHECK(device == headphones);
        SDL_DefaultAudioDeviceChanged(device);
        CheckHardware(playback_id, headphones);
        SDL_CloseAudioDevice(playback_id);

        /* and it's destroyed when it's unplugged and not the default anymore */
        SDL_AudioDeviceDisconnected(headphones);
        CHECK_INT(hardware.num_destroyed, 1);
        SDL_DefaultAudioDeviceChanged(speakers);
        CHECK_INT(hardware.num_destroyed, 2);
        SDL_Quit();
    }
}

/* Streams can stay alive when the audio subsystem quits, and can be destroyed after it was started again. */
static void keep_streams_over_quit(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    int order;

    for (order = 0; order < 2; ++order) {
        SDL_AudioStream *kept[2];
        int i;

        StartAudio();
        kept[0] = CreateStream();
        CreateStream();  /* SDL destroys this one */
        kept[1] = CreateStream();
        for (i = 0; i < SDL_arraysize(kept); ++i) {
            CHECK(SDL_SetBooleanProperty(SDL_GetAudioStreamProperties(kept[i]), SDL_PROP_AUDIOSTREAM_AUTO_CLEANUP_BOOLEAN, false));
        }

        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        REQUIRE(SDL_InitSubSystem(SDL_INIT_AUDIO));
        CreateStream();
        for (i = 0; i < SDL_arraysize(kept); ++i) {
            SDL_AudioStream *stream = kept[(i + order) % SDL_arraysize(kept)];
            Uint8 frame[4];

            CHECK(SDL_SetAudioStreamFormat(stream, &spec, &spec));
            CHECK(SDL_PutAudioStreamData(stream, "data", sizeof(frame)));
            CHECK_INT(SDL_GetAudioStreamData(stream, frame, sizeof(frame)), sizeof(frame));
            CHECK(SDL_memcmp(frame, "data", sizeof(frame)) == 0);
            SDL_DestroyAudioStream(stream);
        }
        SDL_Quit();
    }
}

static Helper second_helper;

static void CloseDeviceInHelper(void)
{
    StartHelperAndWait(&second_helper, CloseDevice, NULL);
}

static void ChangeDefaultToHeadphones(void)
{
    SDL_DefaultAudioDeviceChanged(headphones);
}

static void ChangeDefaultInHelper(void)
{
    StartHelperAndWait(&second_helper, ChangeDefaultToHeadphones, NULL);
}

/* A device is closed and opened again, because the second user wants a better format. During that time, the first one
   closes its logical device, or moves to other hardware. So nothing uses the device for a moment, but it has to stay open. */
static void leave_device_during_reopen(void)
{
    const SDL_AudioSpec low = { SDL_AUDIO_S16, 2, 22050 };
    const SDL_AudioSpec high = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    for (i = 0; i < 2; ++i) {
        const bool change_default = (i == 1);
        static Uint8 data[256 * 1024];
        SDL_AudioDeviceID second_id;
        SDL_AudioSpec spec;

        StartAudio();
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &low);
        REQUIRE(playback_id);
        hardware.on_next_close = change_default ? ChangeDefaultInHelper : CloseDeviceInHelper;
        second_id = SDL_OpenAudioDevice(speakers->instance_id, &high);
        CHECK(second_id != 0);
        CHECK(hardware.on_next_close == NULL);
        FinishWaitingHelper(&second_helper);

        CheckHardware(second_id, speakers);
        CHECK_INT(hardware.num_open, change_default ? 2 : 1);
        SDL_zero(spec);
        CHECK(SDL_GetAudioDeviceFormat(second_id, &spec, NULL));
        CHECK_INT(spec.freq, 48000);
        if (change_default) {
            CheckHardware(playback_id, headphones);
        }

        if (speakers->hidden) {
            const int available = sizeof(data);
            SDL_AudioStream *music = CreateStream();
            CHECK(SDL_PutAudioStreamData(music, data, sizeof(data)));
            CHECK(SDL_BindAudioStream(second_id, music));
            SDL_PlaybackAudioThreadIterate(speakers);
            CHECK(SDL_GetAudioStreamAvailable(music) < available);
        }

        SDL_CloseAudioDevice(second_id);
        CHECK(speakers->hidden == NULL);
        SDL_Quit();
        CHECK_INT(hardware.num_open, 0);
    }
}

/* The default device changes while another thread waits for the old one to start. */
static void default_change_during_post_open(void)
{
    int i;

    for (i = 0; i < 2; ++i) {
        StartAudio();
        hardware.on_next_post_open = ChangeDefaultInHelper;
        hardware.post_open_fails = (i == 1);
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        CHECK(hardware.on_next_post_open == NULL);
        FinishWaitingHelper(&second_helper);

        if (hardware.post_open_fails) {
            CHECK_INT(playback_id, 0);
            CHECK(headphones->hidden == NULL);
            hardware.post_open_fails = false;
            playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        }
        CHECK(playback_id != 0);
        CheckHardware(playback_id, headphones);
        CHECK(speakers->hidden == NULL);
        CHECK_INT(hardware.num_open, 1);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));

        SDL_CloseAudioDevice(playback_id);
        CHECK_INT(hardware.num_open, 0);
        SDL_Quit();
    }
}

static SDL_AudioDevice *other_device;
static SDL_AudioDeviceID id_on_other_device;

static void SDLCALL UseOtherDeviceInCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    SDL_AudioDevice *device = (SDL_AudioDevice *)userdata;

    SDL_SetAudioStreamGetCallback(stream, NULL, NULL);
    StartHelperAndWait(&second_helper, ChangeDefaultToHeadphones, device->lock);
    REQUIRE(IsDeviceFree(other_device));  /* or the next line would wait forever */
    CHECK(SDL_PauseAudioDevice(id_on_other_device));
}

static void ChangeDefaultAndCheckOtherDevice(void)
{
    StartHelperAndWait(&second_helper, ChangeDefaultToHeadphones, NULL);
    REQUIRE(IsDeviceFree(other_device));
}

/* The default device changes while a callback of the old or the new one is running. The callback can use the other one of the two.
   So the thread that changes the default can't have that one while it waits for the callback, or for one of them to start. */
static void default_change_during_callback(void)
{
    int i;

    for (i = 0; i < 4; ++i) {
        const bool wait_for_new_device = (i % 2) != 0;
        SDL_AudioDevice *device;

        printf("test #%d\n", i);
        StartAudio();
        device = wait_for_new_device ? headphones : speakers;
        other_device = wait_for_new_device ? speakers : headphones;

        if (i < 2) {
            playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
            headphones_id = SDL_OpenAudioDevice(headphones->instance_id, NULL);
            id_on_other_device = wait_for_new_device ? playback_id : headphones_id;
            effect = CreateStream();
            REQUIRE(playback_id && headphones_id);
            REQUIRE(SDL_BindAudioStream(wait_for_new_device ? headphones_id : playback_id, effect));
            REQUIRE(SDL_SetAudioStreamGetCallback(effect, UseOtherDeviceInCallback, device));
            SDL_PlaybackAudioThreadIterate(device);
            FinishWaitingHelper(&second_helper);
            CHECK(SDL_AudioDevicePaused(id_on_other_device));
            CHECK_INT(SDL_GetAudioStreamDevice(effect), wait_for_new_device ? headphones_id : playback_id);
            DestroyEffect();
        } else {
            if (wait_for_new_device) {
                playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
                hardware.on_next_post_open = ChangeDefaultAndCheckOtherDevice;
                headphones_id = SDL_OpenAudioDevice(headphones->instance_id, NULL);
            } else {
                headphones_id = SDL_OpenAudioDevice(headphones->instance_id, NULL);
                hardware.on_next_post_open = ChangeDefaultAndCheckOtherDevice;
                playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
            }
            CHECK(hardware.on_next_post_open == NULL);
            FinishWaitingHelper(&second_helper);
            REQUIRE(playback_id && headphones_id);
        }

        CheckHardware(playback_id, headphones);
        CheckHardware(headphones_id, headphones);
        CHECK(speakers->hidden == NULL);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));
        CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), 1);
        CHECK_INT(SDL_GetAtomicInt(&headphones->refcount), 4);  /* it exists, is the default, and has two logical devices */
        SDL_Quit();
    }
}

static SDL_Semaphore *post_open_started;
static SDL_Semaphore *post_open_continues;

static void WaitInPostOpen(void)
{
    SDL_SignalSemaphore(post_open_started);
    SDL_WaitSemaphore(post_open_continues);
}

static void SDLCALL PauseDefaultInCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    REQUIRE(IsDeviceFree(speakers));  /* or the next line would wait forever */
    CHECK(SDL_PauseAudioDevice(playback_id));
    ++*(int *)userdata;
}

/* The default device changes, and the new one has to be opened, or opened again with a better format. While it starts, its callbacks
   can run already, and can use the old device. Other threads can use both. */
static void default_change_opens_device(void)
{
    const SDL_AudioSpec low = { SDL_AUDIO_S16, 1, 22050 };
    const SDL_AudioSpec high = { SDL_AUDIO_F32, 2, 48000 };
    int i;

    for (i = 0; i < 4; ++i) {
        const bool has_other_user = (i < 2);
        const bool close_old = (i == 1 || i == 3);
        SDL_AudioStream *music;
        int num_callbacks = 0;

        printf("test #%d\n", i);
        StartAudio();
        post_open_started = SDL_CreateSemaphore(0);
        post_open_continues = SDL_CreateSemaphore(0);
        helper_waits = SDL_CreateSemaphore(0);
        REQUIRE(post_open_started && post_open_continues && helper_waits);
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &high);
        music = SDL_CreateAudioStream(&high, &high);
        REQUIRE(playback_id && music && SDL_BindAudioStream(playback_id, music));
        if (has_other_user) {
            headphones_id = SDL_OpenAudioDevice(headphones->instance_id, &low);
            effect = CreateStream();
            REQUIRE(headphones_id && SDL_BindAudioStream(headphones_id, effect));
            REQUIRE(SDL_SetAudioStreamGetCallback(effect, PauseDefaultInCallback, &num_callbacks));
        }

        hardware.on_next_post_open = WaitInPostOpen;
        StartHelper(&second_helper, ChangeDefaultToHeadphones);
        REQUIRE(SDL_WaitSemaphoreTimeout(post_open_started, TIMEOUT_MS));
        REQUIRE(IsDeviceFree(speakers));

        if (close_old) {
            SDL_CloseAudioDevice(playback_id);  /* then there is nothing to move anymore */
            SDL_SignalSemaphore(post_open_continues);
        } else if (has_other_user) {
            SDL_PlaybackAudioThreadIterate(headphones);
            CHECK_INT(num_callbacks, 1);
            SDL_SignalSemaphore(post_open_continues);
        } else {
            /* the thread has to wait for the old device, and somebody else opens and closes the new one before it goes on */
            SDL_AudioDeviceID id;
            SDL_LockMutex(speakers->lock);
            while (SDL_TryWaitSemaphore(helper_waits)) {
                /* these signals are from before */
            }
            watched_mutex = speakers->lock;
            SDL_SignalSemaphore(post_open_continues);
            REQUIRE(SDL_WaitSemaphoreTimeout(helper_waits, TIMEOUT_MS));
            id = SDL_OpenAudioDevice(headphones->instance_id, NULL);
            REQUIRE(id != 0);
            SDL_CloseAudioDevice(id);
            CHECK(headphones->hidden == NULL);
            SDL_UnlockMutex(speakers->lock);
        }
        FinishWaitingHelper(&second_helper);

        CHECK(speakers->hidden == NULL);
        CHECK_INT(SDL_GetAudioStreamDevice(music), close_old ? 0 : playback_id);
        if (!close_old) {
            SDL_AudioSpec spec;
            CheckHardware(playback_id, headphones);
            CHECK(SDL_GetAudioDeviceFormat(playback_id, &spec, NULL));
            CHECK_INT(spec.format, SDL_AUDIO_F32);
            CHECK_INT(spec.freq, 48000);
            CHECK(SDL_AudioDevicePaused(playback_id) == has_other_user);  /* by the callback */
            SDL_CloseAudioDevice(playback_id);
        }
        if (has_other_user) {
            CheckHardware(headphones_id, headphones);
            SDL_CloseAudioDevice(headphones_id);
            DestroyEffect();
        }
        CHECK(headphones->hidden == NULL);
        CHECK_INT(hardware.num_open, 0);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));
        CHECK_INT(SDL_GetAtomicInt(&speakers->refcount), 1);
        CHECK_INT(SDL_GetAtomicInt(&headphones->refcount), 2);  /* it exists, and is the default */

        SDL_DestroyAudioStream(music);
        SDL_Quit();
        SDL_DestroySemaphore(post_open_started);
        SDL_DestroySemaphore(post_open_continues);
    }

    /* If the new device is lost already, it can't be opened. The app's device still moves there, and waits for the next change. */
    hardware.num_destroyed = 0;
    StartAudio();
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(playback_id);
    RefPhysicalAudioDevice(headphones);
    SDL_AudioDeviceDisconnected(headphones);
    StartHelper(&second_helper, ChangeDefaultToHeadphones);
    FinishHelper(&second_helper);
    UnrefPhysicalAudioDevice(headphones);
    CHECK_INT(hardware.num_destroyed, 0);
    CHECK_INT(hardware.num_open, 0);
    CHECK(SDL_strcmp(SDL_GetAudioDeviceName(playback_id), "Headphones") == 0);
    SDL_DefaultAudioDeviceChanged(speakers);
    CheckHardware(playback_id, speakers);
    CHECK_INT(hardware.num_destroyed, 1);
    SDL_Quit();
}

static Helper open_helper;
static SDL_Semaphore *open_helper_wakeup;
static SDL_AudioDeviceID id_to_open;
static SDL_AudioDeviceID opened_id;
static bool change_default;

static void OpenDevice(void)
{
    opened_id = SDL_OpenAudioDevice(id_to_open, NULL);
}

static void OpenAndChangeDefaultInHelpers(void)
{
    late_wakeup = open_helper_wakeup;
    StartHelperAndWait(&open_helper, OpenDevice, NULL);
    CHECK(late_wakeup == NULL);  /* it waits until the other thread is done */
    if (change_default) {
        SDL_DestroySemaphore(helper_waits);
        StartHelperAndWait(&second_helper, ChangeDefaultToHeadphones, NULL);
    }
}

/* A thread wants to open the default device, and has to wait because another thread is closing or starting it. Before it can go
   on, the default device changes. */
static void default_change_before_open(void)
{
    const SDL_AudioSpec low = { SDL_AUDIO_S16, 1, 22050 };
    const SDL_AudioSpec high = { SDL_AUDIO_F32, 2, 48000 };
    int i;

    for (i = 0; i < 5; ++i) {
        SDL_AudioDevice *expected;

        printf("test #%d\n", i);
        StartAudio();
        open_helper_wakeup = SDL_CreateSemaphore(0);
        REQUIRE(open_helper_wakeup != NULL);
        playback_id = 0;
        if (i < 4) {
            playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &low);
            REQUIRE(playback_id);
        }

        change_default = (i != 2);
        id_to_open = (i == 1) ? playback_id : (i == 3) ? speakers->instance_id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
        expected = (i < 2 || i == 4) ? headphones : speakers;

        if (i == 4) {
            hardware.on_next_post_open = OpenAndChangeDefaultInHelpers;
            playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &low);
            REQUIRE(playback_id);
            FinishHelper(&second_helper);
            CheckHardware(playback_id, headphones);
        } else {
            hardware.on_next_close = OpenAndChangeDefaultInHelpers;
        }
        if (i == 1) {
            /* it's closed because it needs a better format, so the other thread can still use this ID to open the same device */
            const SDL_AudioDeviceID second_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &high);
            REQUIRE(second_id);
            FinishHelper(&second_helper);
            CheckHardware(second_id, headphones);
            CheckHardware(playback_id, headphones);
        } else if (i != 4) {
            SDL_CloseAudioDevice(playback_id);
            if (change_default) {
                FinishHelper(&second_helper);
            }
        }
        CHECK(hardware.on_next_close == NULL && hardware.on_next_post_open == NULL);
        SDL_SignalSemaphore(open_helper_wakeup);
        FinishWaitingHelper(&open_helper);

        REQUIRE(opened_id != 0);
        CheckHardware(opened_id, expected);
        CHECK_INT(hardware.num_open, 1);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));

        /* it's like any other user of the default device, except if it wanted this one */
        SDL_DefaultAudioDeviceChanged(change_default ? speakers : headphones);
        CheckHardware(opened_id, (i == 2) ? headphones : speakers);
        SDL_CloseAudioDevice(opened_id);
        SDL_Quit();
        CHECK_INT(hardware.num_open, 0);
        SDL_DestroySemaphore(open_helper_wakeup);
    }
}

/* The hardware is unplugged while a thread waits for it to start. */
static void unplug_during_post_open(void)
{
    StartAudio();
    headphones_id = headphones->instance_id;
    hardware.on_next_post_open = UnplugHeadphones;
    CHECK_INT(SDL_OpenAudioDevice(headphones_id, NULL), 0);
    CHECK(SDL_strcmp(SDL_GetError(), "Device was already lost and can't accept new opens") == 0);
    CHECK(hardware.on_next_post_open == NULL);
    CHECK_INT(hardware.num_open, 0);
    CHECK_INT(hardware.num_destroyed, 1);
    SDL_Quit();

    /* the default device can be lost, then it waits for a new default */
    StartAudio();
    hardware.on_next_post_open = UnplugSpeakers;
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    CHECK(playback_id != 0);
    CHECK(hardware.on_next_post_open == NULL);
    SDL_DefaultAudioDeviceChanged(headphones);
    CheckHardware(playback_id, headphones);
    CHECK_INT(hardware.num_open, 1);
    SDL_CloseAudioDevice(playback_id);
    CHECK_INT(hardware.num_open, 0);
    SDL_Quit();
}

static bool close_in_callback;
static SDL_AudioDeviceID opened_in_callback;

static void SDLCALL UseSpeakersInCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    SDL_SetAudioStreamGetCallback(stream, NULL, NULL);
    if (close_in_callback) {
        SDL_CloseAudioDevice(playback_id);
    } else {
        opened_in_callback = SDL_OpenAudioDevice(speakers->instance_id, NULL);
    }
}

static void IterateSpeakers(void)
{
    SDL_PlaybackAudioThreadIterate(speakers);
}

static void IterateSpeakersInHelper(void)
{
    Helper helper;

    StartHelper(&helper, IterateSpeakers);
    FinishHelper(&helper);
}

/* A device is opened again with a better format. While a thread waits for it to start, the audio thread runs already, and its
   callbacks open and close logical devices. They can't wait for the other thread, because it might wait for them. */
static void use_in_callback_during_post_open(void)
{
    const SDL_AudioSpec low = { SDL_AUDIO_S16, 2, 22050 };
    const SDL_AudioSpec high = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_AudioDeviceID second_id;
        SDL_AudioSpec spec;

        close_in_callback = (i == 1);
        StartAudio();
        playback_id = SDL_OpenAudioDevice(speakers->instance_id, &low);
        effect = CreateStream();
        REQUIRE(playback_id && SDL_BindAudioStream(playback_id, effect));
        CHECK(SDL_SetAudioStreamGetCallback(effect, UseSpeakersInCallback, NULL));
        hardware.on_next_post_open = IterateSpeakersInHelper;
        second_id = SDL_OpenAudioDevice(speakers->instance_id, &high);
        CHECK(second_id != 0);
        CHECK(hardware.on_next_post_open == NULL);

        CheckHardware(second_id, speakers);
        CHECK_INT(hardware.num_open, 1);
        CHECK(SDL_GetAudioDeviceFormat(second_id, &spec, NULL));
        CHECK_INT(spec.freq, high.freq);
        if (close_in_callback) {
            CHECK(!SDL_AudioDevicePaused(playback_id) && !SDL_ResumeAudioDevice(playback_id));  /* it's gone */
            CHECK_INT(SDL_GetAudioStreamDevice(effect), 0);
        } else {
            CHECK(opened_in_callback != 0);
            CheckHardware(opened_in_callback, speakers);
            SDL_CloseAudioDevice(opened_in_callback);
            SDL_CloseAudioDevice(playback_id);
        }
        REQUIRE(IsDeviceFree(speakers));

        SDL_CloseAudioDevice(second_id);
        CHECK_INT(hardware.num_open, 0);
        SDL_Quit();
    }
}

/* A second user wants a better format, but the hardware doesn't start with it. Then it has to go on with the old one. If that
   fails too, the device is lost, and the first user has to know. */
static void reopen_post_open_fails(void)
{
    const SDL_AudioSpec low = { SDL_AUDIO_S16, 2, 22050 };
    const SDL_AudioSpec high = { SDL_AUDIO_S16, 2, 48000 };
    static Uint8 data[256 * 1024];
    const int available = sizeof(data);
    SDL_AudioDeviceID second_id;
    SDL_AudioStream *music;
    SDL_AudioSpec spec;

    StartAudio();
    headphones_id = headphones->instance_id;
    playback_id = SDL_OpenAudioDevice(headphones_id, &low);
    music = CreateStream();
    CHECK(SDL_PutAudioStreamData(music, data, sizeof(data)));
    REQUIRE(playback_id && SDL_BindAudioStream(playback_id, music));

    hardware.failing_freq = high.freq;
    second_id = SDL_OpenAudioDevice(headphones_id, &high);
    CHECK(second_id != 0);
    CHECK_INT(hardware.num_open, 1);
    CheckHardware(playback_id, headphones);
    CHECK(SDL_GetAudioDeviceFormat(playback_id, &spec, NULL));
    CHECK_INT(spec.freq, low.freq);
    CHECK(SDL_GetAudioStreamFormat(music, NULL, &spec));
    CHECK_INT(spec.freq, low.freq);
    SDL_PlaybackAudioThreadIterate(headphones);
    CHECK(SDL_GetAudioStreamAvailable(music) < available);
    CHECK(!GotRemovedEvent(playback_id));

    if (second_id) {
        CheckHardware(second_id, headphones);
        SDL_CloseAudioDevice(second_id);
    }
    CHECK_INT(hardware.num_open, 1);

    hardware.post_open_fails = true;
    CHECK_INT(SDL_OpenAudioDevice(headphones_id, &high), 0);
    CHECK(SDL_strcmp(SDL_GetError(), "The fake hardware doesn't start") == 0);
    CHECK(GotRemovedEvent(playback_id));
    CHECK_INT(SDL_OpenAudioDevice(headphones_id, NULL), 0);

    SDL_CloseAudioDevice(playback_id);
    CHECK_INT(hardware.num_open, 0);
    SDL_Quit();
}

/* It's an error, but no reason for a failed assertion, to bind a stream that is bound already. It must not matter if it's
   the first one in the list of the device, the last one, or between others. */
static void bind_bound_streams(void)
{
    SDL_AudioStream *streams[3];
    int num_bound;
    int i;

    StartAudio();
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(playback_id);
    for (i = 0; i < SDL_arraysize(streams); ++i) {
        streams[i] = CreateStream();
    }

    for (num_bound = 1; num_bound <= SDL_arraysize(streams); ++num_bound) {
        CHECK(SDL_BindAudioStream(playback_id, streams[num_bound - 1]));
        for (i = 0; i < num_bound; ++i) {
            SDL_ClearError();
            CHECK(!SDL_BindAudioStream(playback_id, streams[i]));
            CHECK(SDL_strcmp(SDL_GetError(), "Stream #0 is already bound to a device") == 0);
            CHECK_INT(SDL_GetAudioStreamDevice(streams[i]), playback_id);
        }
    }

    SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
    CHECK(SDL_BindAudioStreams(playback_id, streams, SDL_arraysize(streams)));
    SDL_Quit();
}

static SDL_AudioStream *streams_to_bind[3];
static int num_streams_to_bind;

static void BindStreams(void)
{
    SDL_ClearError();
    SetResult(SDL_BindAudioStreams(playback_id, streams_to_bind, num_streams_to_bind));
}

/* SDL_BindAudioStreams() binds all streams or none, also if a stream is there twice. */
static void bind_stream_twice(void)
{
    static const struct
    {
        const char *streams;  /* 'x' is bound already */
        const char *error;  /* NULL if it works */
    } tests[] = {
        { "aa", "Stream #1 is already bound to a device" },
        { "aba", "Stream #2 is already bound to a device" },
        { "abb", "Stream #2 is already bound to a device" },
        { "abx", "Stream #2 is already bound to a device" },
        { "ax", "Stream #1 is already bound to a device" },
        { "xx", "Stream #0 is already bound to a device" },
        { "ab-", "Stream #2 is NULL" },
        { "ab", NULL },
        { "bca", NULL }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_AudioStream *streams[4];
        Helper helper;

        printf("streams: %s\n", tests[i].streams);
        StartAudio();
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(playback_id);
        for (j = 0; j < SDL_arraysize(streams); ++j) {
            streams[j] = CreateStream();
        }
        CHECK(SDL_BindAudioStream(playback_id, streams[3]));

        num_streams_to_bind = (int)SDL_strlen(tests[i].streams);
        for (j = 0; j < num_streams_to_bind; ++j) {
            const char c = tests[i].streams[j];
            streams_to_bind[j] = (c == '-') ? NULL : streams[(c == 'x') ? 3 : (c - 'a')];
        }
        StartHelper(&helper, BindStreams);
        FinishHelper(&helper);
        CHECK(call_succeeded == !tests[i].error);
        CHECK(SDL_strcmp(call_error, tests[i].error ? tests[i].error : "") == 0);
        REQUIRE(IsDeviceFree(speakers));

        for (j = 0; j < 3; ++j) {
            const bool bound = !tests[i].error && SDL_strchr(tests[i].streams, 'a' + j);
            CHECK_INT(SDL_GetAudioStreamDevice(streams[j]), bound ? playback_id : 0);
        }
        CHECK_INT(SDL_GetAudioStreamDevice(streams[3]), playback_id);

        /* the streams can be used as if nothing had happened */
        SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
        SDL_memcpy(streams_to_bind, streams, sizeof(streams_to_bind));
        num_streams_to_bind = SDL_arraysize(streams_to_bind);
        StartHelper(&helper, BindStreams);
        FinishHelper(&helper);
        CHECK(call_succeeded);
        SDL_Quit();
    }
}

/* The same two streams, but not in the same order */
typedef struct BindCall
{
    SDL_AudioDeviceID id;
    SDL_AudioStream *streams[2];
    bool succeeded;
    char error[64];
} BindCall;

static BindCall first_call;
static BindCall second_call;
static int bytes_read;

static void Bind(BindCall *call)
{
    SDL_ClearError();
    call->succeeded = SDL_BindAudioStreams(call->id, call->streams, SDL_arraysize(call->streams));
    SDL_strlcpy(call->error, call->succeeded ? "" : SDL_GetError(), sizeof(call->error));
}

static void BindFirst(void)
{
    Bind(&first_call);
}

static void BindSecond(void)
{
    Bind(&second_call);
}

/* The thread that calls this has locked the first stream. The other thread wants the second one first. */
static void BindSecondInHelper(void)
{
    StartHelperAndWait(&second_helper, BindSecond, first_call.streams[0]->lock);
}

static void SDLCALL ReadSecondStreamInCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    Uint8 buffer[16];

    SDL_SetAudioStreamGetCallback(stream, NULL, NULL);
    BindSecondInHelper();
    bytes_read = SDL_GetAudioStreamData(first_call.streams[1], buffer, sizeof(buffer));

    /* keep the second stream when the first one is released */
    SDL_LockAudioStream(first_call.streams[1]);
    watched_mutex = first_call.streams[1]->lock;
}

static void ReadFirstStream(void)
{
    Uint8 buffer[16];

    SDL_GetAudioStreamData(first_call.streams[0], buffer, sizeof(buffer));

    /* the other thread needs both streams to bind them, so now it waits for the second one, without the first one */
    REQUIRE(SDL_WaitSemaphoreTimeout(helper_waits, TIMEOUT_MS));
    CHECK(IsMutexFree(first_call.streams[0]->lock));
    CHECK(first_call.streams[0]->bound_device == NULL);
    CHECK(first_call.streams[1]->bound_device == NULL);
    SDL_UnlockAudioStream(first_call.streams[1]);
}

/* A thread that binds streams must not wait for one of them while it has another one, because the thread that it waits for might want that one.
   That thread binds the same streams in a different order, or it reads one stream in a callback of another. */
static void bind_in_two_orders(void)
{
    static const Uint8 silence[64];
    int i;

    for (i = 0; i < 2; ++i) {
        const bool read_in_callback = (i == 1);
        SDL_AudioStream *a, *b;
        SDL_AudioDeviceID expected;
        Helper helper;

        printf("test #%d\n", i);
        StartAudio();
        SDL_zero(first_call);
        SDL_zero(second_call);
        first_call.id = SDL_OpenAudioDevice(speakers->instance_id, NULL);
        second_call.id = SDL_OpenAudioDevice(headphones->instance_id, NULL);
        REQUIRE(first_call.id && second_call.id);
        a = first_call.streams[0] = second_call.streams[1] = CreateStream();
        b = first_call.streams[1] = second_call.streams[0] = CreateStream();

        if (read_in_callback) {
            REQUIRE(SDL_PutAudioStreamData(b, silence, sizeof(silence)));
            REQUIRE(SDL_SetAudioStreamGetCallback(a, ReadSecondStreamInCallback, NULL));
            bytes_read = 0;
        } else {
            hooked_mutex = b->lock;
            on_next_lock = BindSecondInHelper;
        }
        StartHelper(&helper, read_in_callback ? ReadFirstStream : BindFirst);
        FinishHelper(&helper);
        FinishWaitingHelper(&second_helper);
        CHECK(on_next_lock == NULL);
        hooked_mutex = NULL;
        REQUIRE(IsMutexFree(a->lock));
        REQUIRE(IsMutexFree(b->lock));

        /* the second thread had to wait for the first one, and then it either binds both streams or none */
        if (read_in_callback) {
            CHECK_INT(bytes_read, 16);
            CHECK(second_call.succeeded);
            expected = second_call.id;
        } else {
            CHECK(first_call.succeeded);
            CHECK(!second_call.succeeded);
            CHECK(SDL_strcmp(second_call.error, "Stream #0 is already bound to a device") == 0);
            expected = first_call.id;
        }
        CHECK_INT(SDL_GetAudioStreamDevice(a), expected);
        CHECK_INT(SDL_GetAudioStreamDevice(b), expected);
        REQUIRE(IsDeviceFree(speakers));
        REQUIRE(IsDeviceFree(headphones));

        /* the streams can be used as if nothing had happened */
        SDL_UnbindAudioStreams(first_call.streams, SDL_arraysize(first_call.streams));
        StartHelper(&helper, BindSecond);
        FinishHelper(&helper);
        CHECK(second_call.succeeded);
        SDL_Quit();
    }
}

static SDL_AtomicInt num_allocations;  /* the number of blocks that weren't freed yet */

static void ChangeFormat(void)
{
    SDL_AudioSpec spec = speakers->spec;

    spec.freq /= 2;
    CHECK(SDL_AudioDeviceFormatChanged(speakers, &spec, speakers->sample_frames));
}

/* The hardware can still report changes while SDL_Quit() closes it. Nothing gets these events anymore. */
static void change_format_during_quit(void)
{
    int expected = 0;
    int i;

    for (i = 0; i < 4; ++i) {
        const bool change_before = (i & 1) != 0;
        const bool change_during = (i & 2) != 0;

        StartAudio();
        REQUIRE(SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL));
        SDL_PumpEvents();
        if (change_before) {
            ChangeFormat();
        }
        if (change_during) {
            hardware.on_next_close = ChangeFormat;
        }
        SDL_Quit();
        CHECK(hardware.on_next_close == NULL);
        CHECK_INT(hardware.num_open, 0);

        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static int num_drivers_in_helper;

static void CountDrivers(void)
{
    num_drivers_in_helper = SDL_GetNumAudioDrivers();
}

static void CountDriversInHelper(void)
{
    StartHelperAndWait(&second_helper, CountDrivers, NULL);
}

/* Two threads want to know the audio drivers for the first time, at the same time. */
static void count_drivers_in_two_threads(void)
{
    int num_drivers;
    int i, j;

    REQUIRE(SDL_Init(0));  /* now SDL knows which one is the main thread */
    on_next_strcmp = CountDriversInHelper;
    num_drivers = SDL_GetNumAudioDrivers();
    REQUIRE(on_next_strcmp == NULL);  /* this must be the first test that needs the drivers */
    FinishWaitingHelper(&second_helper);

    CHECK_INT(num_drivers_in_helper, num_drivers);
    CHECK_INT(SDL_GetNumAudioDrivers(), num_drivers);
    CHECK(num_drivers > 0);
    for (i = 0; i < num_drivers; ++i) {
        REQUIRE(SDL_GetAudioDriver(i) != NULL);
        for (j = 0; j < i; ++j) {
            CHECK(SDL_strcmp(SDL_GetAudioDriver(i), SDL_GetAudioDriver(j)) != 0);
        }
    }
    CHECK(SDL_GetAudioDriver(num_drivers) == NULL);
    SDL_Quit();
}

static SDL_AudioStream *mapped_streams[2];
static SDL_AudioStream *compared_stream;
static bool replaced_map;
static int num_compared_maps;

/* What SDL_SetAudioStreamOutputChannelMap() does, but this doesn't wait if the stream is in use */
static void ReplaceChannelMap(void)
{
    static const int left_only[] = { 0, -1 };

    if (SDL_TryLockMutex(compared_stream->lock)) {
        if (compared_stream->bound_device->physical_device->recording) {
            CHECK(SDL_SetAudioStreamInputChannelMap(compared_stream, left_only, 2));
        } else {
            CHECK(SDL_SetAudioStreamOutputChannelMap(compared_stream, left_only, 2));
        }
        SDL_UnlockMutex(compared_stream->lock);
        replaced_map = true;
    }
}

static void ReplaceComparedMap(const void *data)
{
    int i;

    for (i = 0; i < SDL_arraysize(mapped_streams); ++i) {
        SDL_AudioStream *stream = mapped_streams[i];

        if (stream && (data == stream->src_chmap || data == stream->dst_chmap)) {
            Helper helper;

            compared_stream = stream;
            StartHelper(&helper, ReplaceChannelMap);
            FinishHelper(&helper);
            ++num_compared_maps;
        }
    }
}

/* An app sets the channel map of a stream while the audio thread uses the old one. */
static void set_channel_map_during_iterate(void)
{
    static const int swapped[] = { 1, 0 };
    static Uint8 data[256 * 1024];
    int i, j;

    for (i = 0; i < 4; ++i) {
        const bool recording = (i & 1) != 0;
        const int num_streams = (i & 2) ? 2 : 1;
        SDL_AudioDevice *device;

        printf("%s, %d streams\n", recording ? "recording" : "playback", num_streams);
        StartAudio();
        device = recording ? microphone : speakers;
        device->chmap = (int *)SDL_malloc(sizeof(swapped));
        REQUIRE(device->chmap != NULL);
        SDL_memcpy(device->chmap, swapped, sizeof(swapped));
        device->default_spec.channels = 2;
        playback_id = SDL_OpenAudioDevice(device->instance_id, NULL);
        REQUIRE(playback_id);
        for (j = 0; j < num_streams; ++j) {
            mapped_streams[j] = CreateStream();
            CHECK(SDL_PutAudioStreamData(mapped_streams[j], data, sizeof(data)));
            CHECK(SDL_BindAudioStream(playback_id, mapped_streams[j]));
        }

        num_compared_maps = 0;
        replaced_map = false;
        before_memcmp = ReplaceComparedMap;
        CHECK(recording ? SDL_RecordingAudioThreadIterate(device) : SDL_PlaybackAudioThreadIterate(device));
        before_memcmp = NULL;
        CHECK(num_compared_maps >= num_streams);
        CHECK(!replaced_map);

        /* it can be set when the audio thread is done */
        for (j = 0; j < num_streams; ++j) {
            Helper helper;

            compared_stream = mapped_streams[j];
            replaced_map = false;
            StartHelper(&helper, ReplaceChannelMap);
            FinishHelper(&helper);
            CHECK(replaced_map);
            mapped_streams[j] = NULL;
        }
        CHECK(recording ? SDL_RecordingAudioThreadIterate(device) : SDL_PlaybackAudioThreadIterate(device));
        SDL_Quit();
    }
}

static void CheckDeviceMap(SDL_AudioDeviceID id, const int *expected, int expected_count)
{
    int count = -1;
    int *map = SDL_GetAudioDeviceChannelMap(id, &count);
    int i;

    CHECK_INT(count, expected_count);
    CHECK((map != NULL) == (expected != NULL));
    if (map && expected) {
        for (i = 0; i < expected_count; ++i) {
            CHECK_INT(map[i], expected[i]);
        }
    }
    SDL_free(map);
}

/* Some hardware has the channels in another order, but only if it's opened with that many channels. */
static void channel_map_of_closed_device(void)
{
    static const int map[6] = { 4, 5, 0, 1, 2, 3 };
    const SDL_AudioSpec surround = { SDL_AUDIO_F32, 6, 48000 };
    const SDL_AudioSpec stereo = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioDeviceID id;
    int allocations = 0;
    int i;

    StartAudio();
    hardware.surround_map = map;
    CheckDeviceMap(speakers->instance_id, NULL, 2);

    for (i = 0; i < 3; ++i) {
        id = SDL_OpenAudioDevice(speakers->instance_id, &surround);
        REQUIRE(id);
        CheckDeviceMap(id, map, 6);
        CheckDeviceMap(speakers->instance_id, map, 6);
        SDL_CloseAudioDevice(id);

        /* it has the default format and order again */
        CheckDeviceMap(speakers->instance_id, NULL, 2);
        CheckDeviceMap(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL, 2);
        if (i == 1) {
            allocations = SDL_GetAtomicInt(&num_allocations);
        }
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);

    id = SDL_OpenAudioDevice(speakers->instance_id, &stereo);
    REQUIRE(id);
    CheckDeviceMap(id, NULL, 2);

    /* this opens the device again, with a better format */
    REQUIRE(SDL_OpenAudioDevice(speakers->instance_id, &surround));
    CheckDeviceMap(id, map, 6);
    SDL_Quit();
}

static SDL_AudioDeviceID open_ids[3];  /* the audio thread uses the last one first */
static const char *ids_to_close;

static void CloseDevicesInCallback(void)
{
    while (*ids_to_close) {
        SDL_CloseAudioDevice(open_ids[*ids_to_close++ - '0']);
    }
}

static void SDLCALL CloseDevicesInStreamCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    CloseDevicesInCallback();
}

static void SDLCALL CloseDevicesInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    CloseDevicesInCallback();
}

static void SDLCALL CountPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    ++*(int *)userdata;
}

/* Callbacks can close logical devices, as long as another one still uses the hardware. */
static void close_device_in_callback(void)
{
    static const struct
    {
        int caller;  /* the callback belongs to this device */
        const char *close;
    } tests[] = {
        { 0, "" }, { 2, "2" }, { 1, "1" }, { 0, "0" }, { 2, "1" }, { 0, "2" }, { 2, "21" }, { 2, "12" }, { 1, "10" }, { 1, "12" }, { 0, "01" }
    };
    static Uint8 data[256 * 1024];
    int expected = 0;
    int i, j;

    for (i = 0; i < SDL_arraysize(tests) * 6; ++i) {
        const int caller = tests[i / 6].caller;
        const char *close = tests[i / 6].close;
        const bool recording = (i & 1) != 0;
        const bool close_in_postmix = (i % 6) / 2 == 1;
        const bool count_postmix = (i % 6) / 2 == 2;
        int available[SDL_arraysize(open_ids)];
        int num_postmix[SDL_arraysize(open_ids)] = { 0, 0, 0 };
        SDL_AudioStream *streams[SDL_arraysize(open_ids)];
        SDL_AudioDevice *device;

        printf("%s #%d of device %d closes '%s'\n", recording ? "recording" : "playback", (i % 6) / 2, caller, close);
        StartAudio();
        device = recording ? microphone : speakers;
        for (j = 0; j < SDL_arraysize(open_ids); ++j) {
            open_ids[j] = SDL_OpenAudioDevice(device->instance_id, NULL);
            REQUIRE(open_ids[j]);
            streams[j] = CreateStream();
            if (!recording) {
                CHECK(SDL_PutAudioStreamData(streams[j], data, sizeof(data)));
            }
            CHECK(SDL_BindAudioStream(open_ids[j], streams[j]));
            if (count_postmix) {
                CHECK(SDL_SetAudioPostmixCallback(open_ids[j], CountPostmix, &num_postmix[j]));
            }
        }
        if (close_in_postmix) {
            CHECK(SDL_SetAudioPostmixCallback(open_ids[caller], CloseDevicesInPostmix, NULL));
        } else if (recording) {
            CHECK(SDL_SetAudioStreamPutCallback(streams[caller], CloseDevicesInStreamCallback, NULL));
        } else {
            CHECK(SDL_SetAudioStreamGetCallback(streams[caller], CloseDevicesInStreamCallback, NULL));
        }

        for (j = 0; j < SDL_arraysize(open_ids); ++j) {
            available[j] = SDL_GetAudioStreamAvailable(streams[j]);
        }
        ids_to_close = close;
        CHECK(recording ? SDL_RecordingAudioThreadIterate(device) : SDL_PlaybackAudioThreadIterate(device));
        CHECK(*ids_to_close == '\0');
        for (j = 0; j < SDL_arraysize(open_ids); ++j) {
            const bool closed = SDL_strchr(close, '0' + j) != NULL;

            CHECK_INT(SDL_GetAudioStreamDevice(streams[j]), closed ? 0 : open_ids[j]);
            CHECK(SDL_ResumeAudioDevice(open_ids[j]) == !closed);
            if (!closed) {
                /* the others don't miss anything */
                CHECK(SDL_GetAudioStreamAvailable(streams[j]) != available[j]);
                CHECK_INT(num_postmix[j], count_postmix ? 1 : 0);
            } else if (j < caller) {
                /* it was closed before it was its turn */
                CHECK_INT(SDL_GetAudioStreamAvailable(streams[j]), available[j]);
                CHECK_INT(num_postmix[j], 0);
            } else if (j == caller && !recording) {
                /* the callback of the stream was before the postmix */
                CHECK_INT(num_postmix[j], 0);
            }
        }
        CHECK(recording ? SDL_RecordingAudioThreadIterate(device) : SDL_PlaybackAudioThreadIterate(device));
        SDL_Quit();
        CHECK_INT(hardware.num_open, 0);

        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static bool IsDeviceClosed(SDL_AudioDevice *device)
{
    bool result;

    SDL_LockMutex(device->lock);
    result = !device->work_buffer && !SDL_GetAtomicInt(&device->shutdown);
    SDL_UnlockMutex(device->lock);
    return result;
}

static bool IsDeviceDestroyed(SDL_AudioDevice *device)
{
    bool result = false;
    SDL_AudioDevice *i;

    SDL_LockRWLockForReading(current_audio.subsystem_rwlock);
    for (i = current_audio.destroyed_devices; i; i = i->next_destroyed) {
        result = result || (i == device);
    }
    SDL_UnlockRWLock(current_audio.subsystem_rwlock);
    return result;
}

/* An audio callback can't close the hardware, but another thread will do it soon. */
static void WaitForDevice(SDL_AudioDevice *device, bool (*condition)(SDL_AudioDevice *device))
{
    const Uint64 start = SDL_GetTicks();

    while (!condition(device)) {
        REQUIRE(SDL_GetTicks() - start < TIMEOUT_MS);
        SDL_Delay(1);
    }
}

static void WaitForRefcount(SDL_AudioDevice *device, int refcount)
{
    const Uint64 start = SDL_GetTicks();

    while (SDL_GetAtomicInt(&device->refcount) != refcount && SDL_GetTicks() - start < TIMEOUT_MS) {
        SDL_Delay(1);
    }
    CHECK_INT(SDL_GetAtomicInt(&device->refcount), refcount);
}

/* What happens around the callback that closes the last logical device */
typedef enum LastCloseTest
{
    LAST_CLOSE,
    LAST_CLOSE_AND_OPEN,
    LAST_CLOSE_OPEN_LATER,  /* another thread opens it, before the hardware could be closed */
    LAST_CLOSE_AFTER_UNPLUG,
    LAST_CLOSE_AND_UNPLUG,
    LAST_CLOSE_UNPLUG_LATER,
    LAST_CLOSE_QUIT_LATER,
    LAST_CLOSE_WITHOUT_THREADS,
    LAST_CLOSE_WITHOUT_THREADS_QUIT,
    NUM_LAST_CLOSE_TESTS
} LastCloseTest;

static LastCloseTest last_close_test;
static int num_last_closes;
static SDL_AudioDevice *last_close_device;
static SDL_AudioDeviceID last_close_id;
static SDL_AudioDeviceID reopened_id;

static void CloseLastDevice(void)
{
    ++num_last_closes;
    if (last_close_test == LAST_CLOSE_AFTER_UNPLUG) {
        SDL_AudioDeviceDisconnected(last_close_device);
    }

    SDL_CloseAudioDevice(last_close_id);
    CHECK(!SDL_ResumeAudioDevice(last_close_id));
    CHECK(SDL_strcmp(SDL_GetError(), "Invalid audio device instance ID") == 0);

    if (last_close_test == LAST_CLOSE_AND_UNPLUG) {
        SDL_AudioDeviceDisconnected(last_close_device);
    } else if (last_close_test == LAST_CLOSE_AND_OPEN) {
        reopened_id = SDL_OpenAudioDevice(last_close_device->instance_id, NULL);
        CHECK(reopened_id != 0);
    }

    /* the audio thread still uses it */
    CHECK_INT(hardware.num_open, 1);
    CHECK_INT(hardware.num_destroyed, 0);
}

static void SDLCALL CloseLastDeviceInStreamCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    CloseLastDevice();
}

static void SDLCALL CloseLastDeviceInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    CloseLastDevice();
}

static void SDLCALL CloseLastDeviceWhenComplete(void *userdata, const void *buf, int buflen)
{
    CloseLastDevice();
}

static bool Iterate(SDL_AudioDevice *device)
{
    return device->recording ? SDL_RecordingAudioThreadIterate(device) : SDL_PlaybackAudioThreadIterate(device);
}

/* A callback closes the only logical device. The hardware can't be closed before the audio thread is done with it. */
static void close_last_device_in_callback(void)
{
    static Uint8 data[256 * 1024];
    static int headset_handle;
    int expected = 0;
    int i;

    for (i = 0; i < NUM_LAST_CLOSE_TESTS * 5; ++i) {
        const int callback = (i % 5) / 2;  /* of the stream, postmix, or for data that isn't copied */
        const bool recording = (i % 5) % 2 != 0;
        SDL_AudioStream *stream = CreateStream();
        bool unplug, quit;
        int refcount;
        SDL_AudioDevice *device;

        last_close_test = (LastCloseTest)(i / 5);
        unplug = (last_close_test >= LAST_CLOSE_AFTER_UNPLUG && last_close_test <= LAST_CLOSE_UNPLUG_LATER);
        quit = (last_close_test == LAST_CLOSE_QUIT_LATER || last_close_test == LAST_CLOSE_WITHOUT_THREADS_QUIT);
        printf("test #%d, %s, callback #%d\n", (int)last_close_test, recording ? "recording" : "playback", callback);

        hardware.num_destroyed = 0;
        num_last_closes = 0;
        reopened_id = 0;
        StartAudio();
        device = recording ? SDL_AddAudioDevice(true, "Headset", NULL, NULL, NULL, &headset_handle) : headphones;
        REQUIRE(device != NULL);
        refcount = SDL_GetAtomicInt(&device->refcount);
        last_close_device = device;
        last_close_id = SDL_OpenAudioDevice(device->instance_id, NULL);
        REQUIRE(last_close_id != 0);
        if (callback == 0 && recording) {
            CHECK(SDL_SetAudioStreamPutCallback(stream, CloseLastDeviceInStreamCallback, NULL));
        } else if (callback == 0) {
            CHECK(SDL_SetAudioStreamGetCallback(stream, CloseLastDeviceInStreamCallback, NULL));
        } else if (callback == 1) {
            CHECK(SDL_SetAudioPostmixCallback(last_close_id, CloseLastDeviceInPostmix, NULL));
        } else {
            CHECK(SDL_PutAudioStreamDataNoCopy(stream, data, 64, CloseLastDeviceWhenComplete, NULL));
            CHECK(SDL_FlushAudioStream(stream));  /* so that nothing keeps the buffer after it was read */
        }
        CHECK(SDL_BindAudioStream(last_close_id, stream));

        SDL_LockMutex(device->lock);  /* so that nothing else happens before we want it */
        cant_create_threads = (last_close_test == LAST_CLOSE_WITHOUT_THREADS || last_close_test == LAST_CLOSE_WITHOUT_THREADS_QUIT);
        CHECK(Iterate(device));
        cant_create_threads = false;
        CHECK_INT(num_last_closes, 1);
        CHECK_INT(SDL_GetAudioStreamDevice(stream), 0);
        CHECK_INT(hardware.num_open, 1);
        CHECK_INT(hardware.num_destroyed, 0);
        if (last_close_test == LAST_CLOSE_OPEN_LATER) {
            reopened_id = SDL_OpenAudioDevice(device->instance_id, NULL);
        } else if (last_close_test == LAST_CLOSE_UNPLUG_LATER) {
            SDL_AudioDeviceDisconnected(device);
        }
        SDL_UnlockMutex(device->lock);

        if (reopened_id) {
            WaitForRefcount(device, refcount + 1);
            REQUIRE(IsDeviceFree(device));
            CheckHardware(reopened_id, device);
        } else if (!quit) {
            if (last_close_test == LAST_CLOSE_WITHOUT_THREADS) {
                REQUIRE(IsDeviceFree(device));
                CHECK_INT(hardware.num_open, 1);
                CHECK(Iterate(device));  /* it tries again */
            }
            WaitForDevice(device, unplug ? IsDeviceDestroyed : IsDeviceClosed);
            CHECK_INT(hardware.num_open, 0);
            CHECK_INT(hardware.num_destroyed, unplug ? 1 : 0);
            CHECK(SDL_FindPhysicalAudioDeviceByHandle(recording ? (void *)&headset_handle : (void *)&headphones) == (unplug ? NULL : device));
            if (!unplug) {
                WaitForRefcount(device, refcount);
                reopened_id = SDL_OpenAudioDevice(device->instance_id, NULL);
            }
        }

        if (reopened_id) {
            /* the new device works */
            int available;
            CHECK(SDL_SetAudioStreamPutCallback(stream, NULL, NULL));
            CHECK(SDL_SetAudioStreamGetCallback(stream, NULL, NULL));
            CHECK(SDL_PutAudioStreamData(stream, data, sizeof(data)));
            CHECK(SDL_BindAudioStream(reopened_id, stream));
            available = SDL_GetAudioStreamAvailable(stream);
            CHECK(Iterate(device));
            CHECK(SDL_GetAudioStreamAvailable(stream) != available);
            CHECK_INT(num_last_closes, 1);
            SDL_CloseAudioDevice(reopened_id);
            CHECK_INT(hardware.num_open, 0);
            CHECK_INT(SDL_GetAtomicInt(&device->refcount), refcount);
        }

        SDL_DestroyAudioStream(stream);
        SDL_Quit();
        CHECK_INT(hardware.num_open, 0);
        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static int num_unlocks_during_quit;

static void RunAudioThreadDuringQuit(void)
{
    if (SDL_GetAtomicInt(&current_audio.shutting_down) && ++num_unlocks_during_quit == 2) {
        CHECK(Iterate(last_close_device));
    } else {
        after_next_rwlock_unlock = RunAudioThreadDuringQuit;
    }
}

/* SDL_QuitAudio() has already waited for the threads that close devices, so there can't be a new one. */
static void close_last_device_during_quit(void)
{
    int expected = 0;
    int i;

    last_close_test = LAST_CLOSE;
    for (i = 0; i < 4; ++i) {
        StartAudio();
        hardware.num_destroyed = 0;
        num_last_closes = 0;
        last_close_device = (i % 2) ? microphone : headphones;
        last_close_id = SDL_OpenAudioDevice(last_close_device->instance_id, NULL);
        REQUIRE(last_close_id != 0);
        CHECK(SDL_SetAudioPostmixCallback(last_close_id, CloseLastDeviceInPostmix, NULL));

        num_unlocks_during_quit = 0;
        after_next_rwlock_unlock = RunAudioThreadDuringQuit;
        SDL_Quit();
        CHECK(after_next_rwlock_unlock == NULL);
        CHECK_INT(num_last_closes, 1);
        CHECK_INT(hardware.num_open, 0);
        CHECK_INT(hardware.num_destroyed, 3);
        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static const SDL_AudioSpec better_spec = { SDL_AUDIO_F32, 2, 48000 };
static SDL_AudioDevice *opened_device;
static SDL_AudioDeviceID better_id;
static int num_better_postmix;

static void OpenBetterDevice(void)
{
    if (!better_id) {
        better_id = SDL_OpenAudioDevice(opened_device->instance_id, &better_spec);
        CHECK(better_id != 0);
        CHECK(SDL_SetAudioPostmixCallback(better_id, CountPostmix, &num_better_postmix));
        CHECK(SDL_BindAudioStream(better_id, effect));
        CHECK_INT(hardware.num_started, 1);
    }
}

static void SDLCALL OpenBetterDeviceInStreamCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    OpenBetterDevice();
}

static void SDLCALL OpenBetterDeviceInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    OpenBetterDevice();
}

/* The hardware is opened again if somebody wants a better format, but not while the audio thread uses it. */
static void open_better_format_in_callback(void)
{
    static const SDL_AudioSpec low_spec = { SDL_AUDIO_S16, 1, 22050 };
    int expected = 0;
    int i;

    for (i = 0; i < 4; ++i) {
        const bool recording = (i % 2) != 0;
        SDL_AudioDeviceID low_id, id;
        SDL_AudioStream *stream;

        hardware.num_started = 0;
        num_better_postmix = 0;
        better_id = 0;
        StartAudio();
        opened_device = recording ? microphone : speakers;
        effect = CreateStream();
        stream = CreateStream();
        low_id = SDL_OpenAudioDevice(opened_device->instance_id, &low_spec);
        REQUIRE(low_id != 0);
        CHECK(SDL_AudioSpecsEqual(&opened_device->spec, &low_spec, NULL, NULL));
        if (i >= 2) {
            CHECK(SDL_SetAudioPostmixCallback(low_id, OpenBetterDeviceInPostmix, NULL));
        } else if (recording) {
            CHECK(SDL_SetAudioStreamPutCallback(stream, OpenBetterDeviceInStreamCallback, NULL));
        } else {
            CHECK(SDL_SetAudioStreamGetCallback(stream, OpenBetterDeviceInStreamCallback, NULL));
        }
        CHECK(SDL_BindAudioStream(low_id, stream));

        CHECK(Iterate(opened_device));
        CHECK(better_id != 0);
        num_better_postmix = 0;
        CHECK(Iterate(opened_device));
        CHECK_INT(num_better_postmix, 1);
        CHECK_INT(SDL_GetAudioStreamDevice(effect), better_id);
        CHECK_INT(hardware.num_started, 1);
        CHECK(SDL_AudioSpecsEqual(&opened_device->spec, &low_spec, NULL, NULL));

        /* it works everywhere else */
        id = SDL_OpenAudioDevice(opened_device->instance_id, &better_spec);
        CHECK(id != 0);
        CHECK_INT(hardware.num_started, 2);
        CHECK(SDL_AudioSpecsEqual(&opened_device->spec, &better_spec, NULL, NULL));
        CHECK(Iterate(opened_device));
        CHECK_INT(num_better_postmix, 2);

        SDL_CloseAudioDevice(id);
        SDL_CloseAudioDevice(low_id);
        CHECK_INT(hardware.num_open, 1);
        SDL_CloseAudioDevice(better_id);
        CHECK_INT(hardware.num_open, 0);
        SDL_Quit();
        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static SDL_AudioDevice *callback_device;
static SDL_AudioDevice *other_device;  /* the callback uses this one */
static SDL_AudioDeviceID other_id;
static SDL_Semaphore *callback_waits;
static SDL_Semaphore *quit_waits;

static void WaitForSemaphore(SDL_Semaphore *semaphore)
{
    REQUIRE(SDL_WaitSemaphoreTimeout(semaphore, TIMEOUT_MS));
}

static void QuitIsWaiting(void)
{
    SDL_SignalSemaphore(quit_waits);
}

/* The callback has found the other device, and is about to lock it. Let SDL_QuitAudio() do as much as it can before that. */
static void WaitForQuit(void)
{
    hooked_mutex = callback_device->lock;
    on_next_lock = QuitIsWaiting;
    SDL_SignalSemaphore(callback_waits);
    WaitForSemaphore(quit_waits);
    REQUIRE(!IsDeviceDestroyed(other_device));  /* its mutex would be gone, too */
}

static void SDLCALL UseOtherDeviceInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    hooked_mutex = other_device->lock;
    on_next_lock = WaitForQuit;
    SDL_SetAudioDeviceGain(other_id, 0.5f);
}

static void SDLCALL UseStreamsInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    hooked_mutex = callback_device->lock;
    on_next_lock = QuitIsWaiting;
    SDL_SignalSemaphore(callback_waits);
    WaitForSemaphore(quit_waits);
    DestroyEffect();
    CreateStream();  /* this belongs to the audio subsystem, too */
    CHECK_INT(SDL_OpenAudioDevice(other_device->instance_id, NULL), 0);
}

static void IterateCallbackDevice(void)
{
    CHECK(Iterate(callback_device));
}

/* Quits while the postmix callback of a device is running in another thread. */
static void QuitDuringPostmix(SDL_AudioDeviceID callback_id, SDL_AudioPostmixCallback postmix)
{
    Helper helper;

    callback_waits = SDL_CreateSemaphore(0);
    quit_waits = SDL_CreateSemaphore(0);
    REQUIRE(callback_waits && quit_waits);
    CHECK(SDL_SetAudioPostmixCallback(callback_id, postmix, NULL));
    hardware.num_destroyed = 0;

    StartHelper(&helper, IterateCallbackDevice);
    WaitForSemaphore(callback_waits);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    FinishHelper(&helper);
    CHECK(on_next_lock == NULL);
    CHECK_INT(hardware.num_open, 0);
    CHECK_INT(hardware.num_destroyed, 3);
    SDL_DestroySemaphore(callback_waits);
    SDL_DestroySemaphore(quit_waits);
    SDL_Quit();
}

/* SDL_QuitAudio() has to wait for an audio callback, before it destroys anything that the callback might use. */
static void use_other_device_during_quit(void)
{
    int expected = 0;
    int i;

    /* it handles the devices in any order, so try it both ways */
    for (i = 0; i < 4; ++i) {
        SDL_AudioDevice *playback;
        SDL_AudioDeviceID callback_id;

        StartAudio();
        playback = (i < 2) ? speakers : headphones;
        callback_device = (i % 2) ? microphone : playback;
        other_device = (i % 2) ? playback : microphone;
        callback_id = SDL_OpenAudioDevice(callback_device->instance_id, NULL);
        other_id = SDL_OpenAudioDevice(other_device->instance_id, NULL);
        REQUIRE(callback_id != 0 && other_id != 0);
        QuitDuringPostmix(callback_id, UseOtherDeviceInPostmix);
        if (i == 0) {
            expected = SDL_GetAtomicInt(&num_allocations);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

/* The same, but the callback destroys a stream that SDL_QuitAudio() wants to destroy, too, creates a new one, and tries to open a device. */
static void use_streams_during_quit(void)
{
    int expected;
    int i;

    StartAudio();
    SDL_Quit();
    expected = SDL_GetAtomicInt(&num_allocations);
    for (i = 0; i < 4; ++i) {
        SDL_AudioDeviceID callback_id;

        StartAudio();
        callback_device = (i % 2) ? headphones : speakers;
        other_device = (i % 2) ? speakers : headphones;
        callback_id = SDL_OpenAudioDevice(callback_device->instance_id, NULL);
        REQUIRE(callback_id != 0);
        /* the stream can also have its own device */
        effect = (i < 2) ? CreateStream() : SDL_OpenAudioDeviceStream(other_device->instance_id, NULL, NULL, NULL);
        REQUIRE(effect != NULL);
        CHECK(SDL_BindAudioStream(callback_id, CreateStream()));
        QuitDuringPostmix(callback_id, UseStreamsInPostmix);
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static int num_completed;

static void SDLCALL UseStreamsWhenComplete(void *userdata, const void *buf, int buflen)
{
    ++num_completed;
    DestroyEffect();
    CreateStream();  /* this belongs to the audio subsystem, too */
}

/* SDL_QuitAudio() destroys a stream with data, and the completion callback destroys a stream of the app, and creates another one. */
static void complete_data_during_quit(void)
{
    static const Uint8 data[64];
    int expected;
    int i;

    StartAudio();
    SDL_Quit();
    expected = SDL_GetAtomicInt(&num_allocations);
    for (i = 0; i < 2; ++i) {
        SDL_AudioStream *stream = NULL;

        StartAudio();
        CreateStream();
        /* SDL can get to either stream first */
        if (i == 0) {
            stream = CreateStream();
        }
        effect = CreateStream();
        CHECK(SDL_SetBooleanProperty(SDL_GetAudioStreamProperties(effect), SDL_PROP_AUDIOSTREAM_AUTO_CLEANUP_BOOLEAN, false));
        if (i == 1) {
            stream = CreateStream();
        }
        num_completed = 0;
        CHECK(SDL_PutAudioStreamDataNoCopy(stream, data, sizeof(data), UseStreamsWhenComplete, NULL));
        SDL_Quit();
        CHECK_INT(num_completed, 1);
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
}

static void SDLCALL DestroyEffectInPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    DestroyEffect();
}

static bool effect_destroyed_by_callback;

/* SDL is about to lock the stream to unbind it. Another thread destroys it now, and has to wait until SDL doesn't use it anymore. */
static void DestroyEffectInHelper(void)
{
    if (!callback_device) {
        StartHelperAndWait(&second_helper, DestroyEffect, other_device->lock);
    } else if (callback_device->logical_devices) {  /* SDL_Quit() can also close this one first */
        StartHelperAndWait(&second_helper, IterateCallbackDevice, other_device->lock);
        effect_destroyed_by_callback = true;
    }
}

/* The app closes a device, or quits, while another thread destroys the stream that this device was opened for. */
static void destroy_stream_during_close(void)
{
    int num_destroyed_by_callback = 0;
    int expected;
    int i;

    StartAudio();
    SDL_Quit();
    expected = SDL_GetAtomicInt(&num_allocations);
    for (i = 0; i < 18; ++i) {
        const bool quit = (i >= 2);
        SDL_AudioDeviceID id;

        StartAudio();
        hardware.num_destroyed = 0;
        effect_destroyed_by_callback = false;
        callback_device = !quit ? NULL : ((i % 2) ? headphones : speakers);
        other_device = (i % 2) ? speakers : headphones;
        effect = SDL_OpenAudioDeviceStream(other_device->instance_id, NULL, NULL, NULL);
        REQUIRE(effect != NULL);
        id = SDL_GetAudioStreamDevice(effect);
        REQUIRE(id != 0);
        if (quit) {
            const SDL_AudioDeviceID callback_id = SDL_OpenAudioDevice(callback_device->instance_id, NULL);
            REQUIRE(callback_id && SDL_SetAudioPostmixCallback(callback_id, DestroyEffectInPostmix, NULL));
        }

        hooked_mutex = effect->lock;
        on_next_lock = DestroyEffectInHelper;
        if (quit) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        } else {
            SDL_CloseAudioDevice(id);
        }
        CHECK(on_next_lock == NULL);
        hooked_mutex = NULL;
        if (!quit || effect_destroyed_by_callback) {
            FinishWaitingHelper(&second_helper);
            CHECK(effect == NULL);
        }
        num_destroyed_by_callback += effect_destroyed_by_callback;
        CHECK_INT(hardware.num_open, 0);
        SDL_Quit();
        CHECK_INT(hardware.num_destroyed, 3);
        CHECK_INT(SDL_GetAtomicInt(&num_allocations), expected);
    }
    CHECK(num_destroyed_by_callback > 0);
}

/* UnblockWaitDevice must only be called when an audio thread is running (never for unopened,
   failed-open, or already-closed physical devices where device->hidden may be NULL). */
static void unblock_wait_device_lifecycle(void)
{
    SDL_AudioDeviceID dev;

    SDL_zero(hardware);
    hardware.use_audio_thread = true;
    hardware.thread_waiting = SDL_CreateSemaphore(0);
    REQUIRE(hardware.thread_waiting != NULL);

    StartAudio();

    /* 1. Open and close a device with a blocking audio thread: UnblockWaitDevice runs once with non-NULL hidden. */
    dev = SDL_OpenAudioDevice(speakers->instance_id, NULL);
    REQUIRE(dev != 0);
    REQUIRE(SDL_WaitSemaphoreTimeout(hardware.thread_waiting, TIMEOUT_MS));
    SDL_CloseAudioDevice(dev);
    CHECK_INT(hardware.num_unblock_calls, 1);
    CHECK_INT(hardware.num_null_hidden_unblock_calls, 0);
    CHECK_INT(hardware.num_open, 0);

    /* 2. Failed OpenDevice (device->hidden == NULL): UnblockWaitDevice must NOT be called. */
    hardware.open_fails = true;
    CHECK_INT(SDL_OpenAudioDevice(headphones->instance_id, NULL), 0);
    hardware.open_fails = false;
    CHECK_INT(hardware.num_unblock_calls, 1);
    CHECK_INT(hardware.num_null_hidden_unblock_calls, 0);

    /* 3. Failed audio thread creation (device->hidden != NULL, device->thread == NULL): UnblockWaitDevice must NOT be called. */
    cant_create_threads = true;
    CHECK_INT(SDL_OpenAudioDevice(headphones->instance_id, NULL), 0);
    cant_create_threads = false;
    CHECK_INT(hardware.num_unblock_calls, 1);
    CHECK_INT(hardware.num_null_hidden_unblock_calls, 0);
    CHECK_INT(hardware.num_open, 0);

    /* 4. SDL_Quit() tearing down already-closed and never-opened devices must NOT call UnblockWaitDevice. */
    SDL_Quit();
    CHECK_INT(hardware.num_unblock_calls, 1);
    CHECK_INT(hardware.num_null_hidden_unblock_calls, 0);

    /* 5. SDL_Quit() while one device is still open alongside two unopened devices: UnblockWaitDevice called once. */
    StartAudio();
    dev = SDL_OpenAudioDevice(speakers->instance_id, NULL);
    REQUIRE(dev != 0);
    REQUIRE(SDL_WaitSemaphoreTimeout(hardware.thread_waiting, TIMEOUT_MS));
    SDL_Quit();
    CHECK_INT(hardware.num_unblock_calls, 2);
    CHECK_INT(hardware.num_null_hidden_unblock_calls, 0);
    CHECK_INT(hardware.num_open, 0);

    SDL_DestroySemaphore(hardware.thread_waiting);
    SDL_zero(hardware);
}

static SDL_AudioDevice *gain_notify_device;

static void NotifyGainFromWorker(void)
{
    SDL_AudioDeviceGainChanged(gain_notify_device);
}

static void physical_device_id_and_gain(void)
{
    const union
    {
        Uint32 bits;
        float value;
    } pos_nan = { 0x7FC00000 }, pos_inf = { 0x7F800000 };
    SDL_AudioDeviceID log_play, phys_play, phys_rec;
    SDL_Event ev;
    Helper helper;
    bool got_play_event = false;
    bool got_rec_event = false;

    /* Before audio init, queries must fail cleanly without crashing on NULL rwlock. */
    CHECK_INT(SDL_GetPhysicalAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK), 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice(0), 0);
    CHECK(SDL_GetAudioDeviceGain(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) == -1.0f);
    CHECK(!SDL_SetAudioDeviceGain(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 0.5f));

    SDL_zero(hardware);
    StartAudio();

    /* Invalid physical and logical IDs must NOT be returned verbatim. */
    CHECK_INT(SDL_GetPhysicalAudioDevice(0), 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice((SDL_AudioDeviceID)0x12345678u), 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice((SDL_AudioDeviceID)0x12345679u), 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice((SDL_AudioDeviceID)0x1234567Au), 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice((SDL_AudioDeviceID)0x1234567Bu), 0);

    /* Default, physical, and logical IDs resolve to the true physical instance ID. */
    phys_play = SDL_GetPhysicalAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    phys_rec = SDL_GetPhysicalAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
    CHECK_INT(phys_play, speakers->instance_id);
    CHECK_INT(phys_rec, microphone->instance_id);
    CHECK_INT(SDL_GetPhysicalAudioDevice(speakers->instance_id), speakers->instance_id);

    log_play = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(log_play != 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice(log_play), speakers->instance_id);

    /* Without backend volume control, physical device gain returns -1 / false with error set. */
    SDL_ClearError();
    CHECK(SDL_GetAudioDeviceGain(speakers->instance_id) == -1.0f);
    CHECK(SDL_GetError()[0] != '\0');
    SDL_ClearError();
    CHECK(!SDL_SetAudioDeviceGain(speakers->instance_id, 0.5f));
    CHECK(SDL_GetError()[0] != '\0');

    /* Closing logical device invalidates its mapping. */
    SDL_CloseAudioDevice(log_play);
    CHECK_INT(SDL_GetPhysicalAudioDevice(log_play), 0);
    SDL_Quit();

    /* Now test backend with HasBackendVolumeControl enabled. */
    SDL_zero(hardware);
    hardware.has_backend_volume_control = true;
    hardware.backend_gain = 1.0f;
    StartAudio();
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));

    CHECK(SDL_GetAudioDeviceGain(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) == 1.0f);
    CHECK(SDL_SetAudioDeviceGain(speakers->instance_id, 0.4f));
    CHECK(SDL_GetAudioDeviceGain(speakers->instance_id) == 0.4f);

    /* Invalid gains must be rejected without mutating backend state. */
    CHECK(!SDL_SetAudioDeviceGain(speakers->instance_id, -0.25f));
    CHECK(!SDL_SetAudioDeviceGain(speakers->instance_id, pos_nan.value));
    CHECK(!SDL_SetAudioDeviceGain(speakers->instance_id, pos_inf.value));
    CHECK(SDL_GetAudioDeviceGain(speakers->instance_id) == 0.4f);

    /* Backend failure propagates cleanly. */
    hardware.set_gain_fails = true;
    CHECK(!SDL_SetAudioDeviceGain(speakers->instance_id, 0.75f));
    CHECK(SDL_GetAudioDeviceGain(speakers->instance_id) == 0.4f);
    hardware.set_gain_fails = false;

    /* Worker-thread SDL_AudioDeviceGainChanged notifications deliver SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED. */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    gain_notify_device = speakers;
    StartHelper(&helper, NotifyGainFromWorker);
    FinishHelper(&helper);
    gain_notify_device = microphone;
    StartHelper(&helper, NotifyGainFromWorker);
    FinishHelper(&helper);

    SDL_PumpEvents();
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED) {
            if (ev.adevice.which == speakers->instance_id && !ev.adevice.recording) {
                got_play_event = true;
            } else if (ev.adevice.which == microphone->instance_id && ev.adevice.recording) {
                got_rec_event = true;
            }
        }
    }
    CHECK(got_play_event);
    CHECK(got_rec_event);

    /* Queue a gain notification from a worker thread right before SDL_Quit(): must not UAF or leak. */
    gain_notify_device = speakers;
    StartHelper(&helper, NotifyGainFromWorker);
    FinishHelper(&helper);
    SDL_Quit();
    SDL_PumpEvents();
    SDL_zero(hardware);
}

static const RegressionCase cases[] = {
    { "count_drivers_in_two_threads", count_drivers_in_two_threads },
    { "default_change_post_open_fails", default_change_post_open_fails },
    { "unbind_during_close", unbind_during_close },
    { "unbind_during_default_change", unbind_during_default_change },
    { "unbind_two_devices", unbind_two_devices },
    { "unbind_stream_twice", unbind_stream_twice },
    { "open_post_open_fails", open_post_open_fails },
    { "open_without_memory_for_id", open_without_memory_for_id },
    { "use_during_close", use_during_close },
    { "unplug_during_lookup", unplug_during_lookup },
    { "unplug_during_find", unplug_during_find },
    { "keep_streams_over_quit", keep_streams_over_quit },
    { "leave_device_during_reopen", leave_device_during_reopen },
    { "default_change_during_post_open", default_change_during_post_open },
    { "default_change_during_callback", default_change_during_callback },
    { "default_change_opens_device", default_change_opens_device },
    { "default_change_before_open", default_change_before_open },
    { "unplug_during_post_open", unplug_during_post_open },
    { "use_in_callback_during_post_open", use_in_callback_during_post_open },
    { "reopen_post_open_fails", reopen_post_open_fails },
    { "bind_bound_streams", bind_bound_streams },
    { "bind_stream_twice", bind_stream_twice },
    { "bind_in_two_orders", bind_in_two_orders },
    { "change_format_during_quit", change_format_during_quit },
    { "set_channel_map_during_iterate", set_channel_map_during_iterate },
    { "channel_map_of_closed_device", channel_map_of_closed_device },
    { "close_device_in_callback", close_device_in_callback },
    { "close_last_device_in_callback", close_last_device_in_callback },
    { "close_last_device_during_quit", close_last_device_during_quit },
    { "open_better_format_in_callback", open_better_format_in_callback },
    { "use_other_device_during_quit", use_other_device_during_quit },
    { "use_streams_during_quit", use_streams_during_quit },
    { "complete_data_during_quit", complete_data_during_quit },
    { "destroy_stream_during_close", destroy_stream_during_close },
    { "unblock_wait_device_lifecycle", unblock_wait_device_lifecycle },
    { "physical_device_id_and_gain", physical_device_id_and_gain },
    { NULL, NULL }
};

/* Freed memory is overwritten and never used again, so the tests fail without a sanitizer if something still needs or changes it. */
#define FREED_BYTE 0xDD

#if defined(__SANITIZE_ADDRESS__)
#define HAVE_ASAN
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_ASAN
#endif
#endif

typedef union MemoryBlock
{
    struct
    {
        size_t size;
        union MemoryBlock *next_freed;
    } info;
    Uint8 header[32];
} MemoryBlock;

static MemoryBlock *freed_memory;
#ifndef HAVE_ASAN
static SDL_SpinLock freed_memory_lock;
#endif

static void *SDLCALL TestMalloc(size_t size)
{
    MemoryBlock *block = (MemoryBlock *)malloc(sizeof(*block) + size);
    if (!block) {
        return NULL;
    }
    block->info.size = size;
    SDL_AddAtomicInt(&num_allocations, 1);
    return block + 1;
}

static void SDLCALL TestFree(void *ptr)
{
    if (ptr) {
        MemoryBlock *block = (MemoryBlock *)ptr - 1;
        SDL_AddAtomicInt(&num_allocations, -1);
        memset(ptr, FREED_BYTE, block->info.size);
#ifdef HAVE_ASAN  /* it needs to know about freed memory, and finds more */
        free(block);
#else
        SDL_LockSpinlock(&freed_memory_lock);
        block->info.next_freed = freed_memory;
        freed_memory = block;
        SDL_UnlockSpinlock(&freed_memory_lock);
#endif
    }
}

static void CheckFreedMemory(void)
{
    MemoryBlock *block = freed_memory;

    while (block) {
        MemoryBlock *next = block->info.next_freed;
        const Uint8 *bytes = (const Uint8 *)(block + 1);
        size_t i;

        for (i = 0; i < block->info.size && bytes[i] == FREED_BYTE; ++i) {
        }
        if (i < block->info.size) {
            printf("byte %d of a block of %d bytes was changed after it was freed\n", (int)i, (int)block->info.size);
            CHECK(!"use after free");
        }
        free(block);
        block = next;
    }
    freed_memory = NULL;
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    void *ptr = TestMalloc(nmemb * size);
    if (ptr) {
        memset(ptr, 0, nmemb * size);
    }
    return ptr;
}

static void *SDLCALL TestRealloc(void *ptr, size_t size)
{
    void *new_ptr = TestMalloc(size);
    if (ptr && new_ptr) {
        const size_t old_size = ((MemoryBlock *)ptr - 1)->info.size;
        memcpy(new_ptr, ptr, SDL_min(old_size, size));
        TestFree(ptr);
    }
    return new_ptr;
}

static SDL_AssertState SDLCALL HandleAssertion(const SDL_AssertData *data, void *userdata)
{
    printf("%s:%d: assertion failed: %s\n", data->filename, data->linenum, data->condition);
    CHECK(!"no assertion fails");
    return SDL_ASSERTION_IGNORE;
}

int main(int argc, char *argv[])
{
    int result;

    SDL_SetAssertionHandler(HandleAssertion, NULL);
    if (!SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree)) {
        return 1;
    }
    result = RunRegressionCases(argc, argv, cases);
    CheckFreedMemory();
    return regression_failures ? 1 : result;
}
