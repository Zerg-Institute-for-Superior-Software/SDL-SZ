/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The CoreAudio driver for macOS, with a fake device for playback and one for recording. The driver takes the place of
   the dummy driver, see CMakeLists.txt. */

#include "SDL_internal.h"

/* Lets the test select the version of macOS. The result is the same as "@available(...)" with a real SDK. */
static bool has_new_system;
#define available(...) encode(int)[0] == (has_new_system ? 'i' : 0)

#include "../../../src/audio/coreaudio/SDL_coreaudio.m"

#include "../../testautomation_memory.h"
#include "../regression.h"

#define FREQUENCY       48000
#define PLAYBACK_DEVICE 10
#define RECORD_DEVICE   20
#define MAX_CHANNELS    8

static int device_channels;
static bool combo_device_mode;
static int fail_start_66681_count;
static int stop_calls;
static Boolean last_stop_immediate;
static int dispose_calls;
static Boolean last_dispose_immediate;
static int flush_calls;
static AudioObjectPropertyListenerProc alive_listener;
static void *alive_listener_data;
static AudioObjectPropertyListenerProc devlist_listener;
static UInt32 record_device_alive = 1;

/* Strings */

static const struct __CFString device_name = { "device" };
static SDL_AtomicInt num_strings; /* that SDL has to release */

CFIndex CFStringGetLength(CFStringRef string)
{
    return (CFIndex)SDL_strlen(string->text);
}

CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding)
{
    return length * 3;
}

Boolean CFStringGetCString(CFStringRef string, char *buffer, CFIndex size, CFStringEncoding encoding)
{
    return SDL_strlcpy(buffer, string->text, size) < (size_t)size;
}

void CFRelease(CFTypeRef object)
{
    CHECK(object == &device_name);
    SDL_AddAtomicInt(&num_strings, -1);
}

/* The properties of the devices */

static UInt32 GetProperty(AudioObjectID object, const AudioObjectPropertyAddress *address, void *data)
{
    static const AudioDeviceID devices[] = { PLAYBACK_DEVICE, RECORD_DEVICE };
    static const AudioDeviceID combo_devices[] = { PLAYBACK_DEVICE };
    static const AudioDeviceID playback_device = PLAYBACK_DEVICE;
    static const AudioDeviceID recording_device = RECORD_DEVICE;
    static const UInt32 alive = 1;
    static const pid_t pid = -1;
    static const Float64 frequency = FREQUENCY;
    static const CFStringRef name = &device_name;
    AudioBufferList buffers;

#define RETURN_PROPERTY(value) if (data) SDL_memcpy(data, &(value), sizeof(value)); return (UInt32)sizeof(value)
    switch (address->mSelector) {
    case kAudioHardwarePropertyDevices:
        if (combo_device_mode) {
            RETURN_PROPERTY(combo_devices);
        }
        RETURN_PROPERTY(devices);
    case kAudioHardwarePropertyDefaultOutputDevice:
        RETURN_PROPERTY(playback_device);
    case kAudioHardwarePropertyDefaultInputDevice:
        if (combo_device_mode) {
            RETURN_PROPERTY(playback_device);
        }
        RETURN_PROPERTY(recording_device);
    case kAudioDevicePropertyDeviceIsAlive:
        if (object == RECORD_DEVICE) {
            RETURN_PROPERTY(record_device_alive);
        }
        RETURN_PROPERTY(alive);
    case kAudioDevicePropertyStreamConfiguration:
        SDL_zero(buffers);
        buffers.mNumberBuffers = 1;
        if (combo_device_mode && object == PLAYBACK_DEVICE) {
            buffers.mBuffers[0].mNumberChannels = device_channels;
        } else if (object == ((address->mScope == kAudioDevicePropertyScopeInput) ? RECORD_DEVICE : PLAYBACK_DEVICE)) {
            buffers.mBuffers[0].mNumberChannels = device_channels;
        }
        RETURN_PROPERTY(buffers);
    case kAudioDevicePropertyNominalSampleRate:
        RETURN_PROPERTY(frequency);
    case kAudioDevicePropertyHogMode:
        RETURN_PROPERTY(pid);
    case kAudioObjectPropertyName:
    case kAudioDevicePropertyDeviceUID:
        if (data) {
            SDL_AddAtomicInt(&num_strings, 1);
        }
        RETURN_PROPERTY(name);
    default:
        return 0;
    }
#undef RETURN_PROPERTY
}

OSStatus AudioObjectGetPropertyDataSize(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 *size)
{
    *size = GetProperty(object, address, NULL);
    return *size ? noErr : kAudioHardwareUnknownPropertyError;
}

OSStatus AudioObjectGetPropertyData(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 *size, void *data)
{
    const UInt32 actual_size = GetProperty(object, address, NULL);

    if (!actual_size) {
        return kAudioHardwareUnknownPropertyError;
    }
    REQUIRE(*size >= actual_size);
    *size = GetProperty(object, address, data);
    return noErr;
}

OSStatus AudioObjectAddPropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address, AudioObjectPropertyListenerProc callback, void *userdata)
{
    if (address->mSelector == kAudioDevicePropertyDeviceIsAlive && object == RECORD_DEVICE) {
        alive_listener = callback;
        alive_listener_data = userdata;
    } else if (address->mSelector == kAudioHardwarePropertyDevices) {
        devlist_listener = callback;
    }
    return noErr;
}

OSStatus AudioObjectRemovePropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address, AudioObjectPropertyListenerProc callback, void *userdata)
{
    if (address->mSelector == kAudioDevicePropertyDeviceIsAlive && object == RECORD_DEVICE && alive_listener_data == userdata) {
        alive_listener = NULL;
        alive_listener_data = NULL;
    } else if (address->mSelector == kAudioHardwarePropertyDevices && devlist_listener == callback) {
        devlist_listener = NULL;
    }
    return noErr;
}

/* An audio queue, which calls the callbacks from the run loop of the thread that made it */

struct FakeAudioQueue
{
    AudioStreamBasicDescription format;
    AudioQueueOutputCallback output_callback;
    AudioQueueInputCallback input_callback;
    void *userdata;
    UInt32 layout;
    AudioQueueBuffer buffers[16];
    int num_buffers;
    AudioQueueBufferRef queued[16]; /* the first one is played or recorded next */
    int num_queued;
    bool started;
    SDL_Mutex *lock; /* SDL stops the queue from another thread */
};

/* There is only one at a time. SDL still uses it for a moment after it has been disposed, so it's freed by the test. */
static struct FakeAudioQueue audio_queue;

/* What the user hears or says. The first frame of the sound that isn't silent is saved here. */
static float played_frame[MAX_CHANNELS];
static SDL_Semaphore *played;

CFRunLoopRef CFRunLoopGetCurrent(void)
{
    return (CFRunLoopRef)&audio_queue;
}

SInt32 CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds, Boolean return_after_source)
{
    AudioQueueBufferRef buffer = NULL;

    SDL_LockMutex(audio_queue.lock);
    if (audio_queue.started && audio_queue.num_queued > 0) {
        buffer = audio_queue.queued[0];
        --audio_queue.num_queued;
        SDL_memmove(&audio_queue.queued[0], &audio_queue.queued[1], audio_queue.num_queued * sizeof(audio_queue.queued[0]));
    }
    SDL_UnlockMutex(audio_queue.lock);

    if (buffer) {
        const int channels = (int)audio_queue.format.mChannelsPerFrame;
        const int num_samples = (int)(buffer->mAudioDataBytesCapacity / sizeof(float));
        float *samples = (float *)buffer->mAudioData;
        int i;

        if (audio_queue.input_callback) {
            /* The value of a sample is the position of its channel in the frame */
            for (i = 0; i < num_samples; ++i) {
                samples[i] = (float)(1 + i % channels) / 16.0f;
            }
            buffer->mAudioDataByteSize = buffer->mAudioDataBytesCapacity;
            audio_queue.input_callback(audio_queue.userdata, &audio_queue, buffer, NULL, 0, NULL);
        } else {
            const int last_frame = num_samples - channels;

            if (samples[last_frame] != 0.0f && played_frame[0] == 0.0f) {
                SDL_memcpy(played_frame, &samples[last_frame], channels * sizeof(float));
                SDL_SignalSemaphore(played);
            }
            audio_queue.output_callback(audio_queue.userdata, &audio_queue, buffer);
        }
    }
    SDL_Delay(1);
    return 0;
}

static OSStatus NewAudioQueue(const AudioStreamBasicDescription *format, void *userdata, AudioQueueRef *queue)
{
    REQUIRE(audio_queue.lock == NULL);
    CHECK_INT(format->mBitsPerChannel, 32);
    CHECK_INT(format->mFormatFlags, kLinearPCMFormatFlagIsPacked | kLinearPCMFormatFlagIsFloat);
    CHECK_INT(format->mBytesPerFrame, format->mChannelsPerFrame * (int)sizeof(float));
    audio_queue.format = *format;
    audio_queue.userdata = userdata;
    audio_queue.lock = SDL_CreateMutex();
    *queue = &audio_queue;
    return noErr;
}

OSStatus AudioQueueNewOutput(const AudioStreamBasicDescription *format, AudioQueueOutputCallback callback, void *userdata, CFRunLoopRef loop, CFStringRef mode, UInt32 flags, AudioQueueRef *queue)
{
    audio_queue.output_callback = callback;
    return NewAudioQueue(format, userdata, queue);
}

OSStatus AudioQueueNewInput(const AudioStreamBasicDescription *format, AudioQueueInputCallback callback, void *userdata, CFRunLoopRef loop, CFStringRef mode, UInt32 flags, AudioQueueRef *queue)
{
    audio_queue.input_callback = callback;
    return NewAudioQueue(format, userdata, queue);
}

OSStatus AudioQueueSetProperty(AudioQueueRef queue, UInt32 property, const void *data, UInt32 size)
{
    if (property == kAudioQueueProperty_ChannelLayout) {
        queue->layout = ((const AudioChannelLayout *)data)->mChannelLayoutTag;
    }
    return noErr;
}

OSStatus AudioQueueAllocateBuffer(AudioQueueRef queue, UInt32 size, AudioQueueBufferRef *buffer)
{
    REQUIRE(queue->num_buffers < (int)SDL_arraysize(queue->buffers));
    *buffer = &queue->buffers[queue->num_buffers++];
    (*buffer)->mAudioData = SDL_calloc(1, size);
    (*buffer)->mAudioDataBytesCapacity = size;
    return noErr;
}

OSStatus AudioQueueEnqueueBuffer(AudioQueueRef queue, AudioQueueBufferRef buffer, UInt32 num_packets, const AudioStreamPacketDescription *packets)
{
    if (!queue) {
        return kAudioHardwareUnknownPropertyError;
    }
    SDL_LockMutex(queue->lock);
    REQUIRE(queue->num_queued < (int)SDL_arraysize(queue->queued));
    queue->queued[queue->num_queued++] = buffer;
    SDL_UnlockMutex(queue->lock);
    return noErr;
}

static bool retry_dispose_frees_queue;

OSStatus AudioQueueStart(AudioQueueRef queue, const AudioTimeStamp *start_time)
{
    if (fail_start_66681_count > 0) {
        --fail_start_66681_count;
        retry_dispose_frees_queue = true;
        return -66681;
    }
    SDL_LockMutex(queue->lock);
    queue->started = true;
    SDL_UnlockMutex(queue->lock);
    return noErr;
}

OSStatus AudioQueueFlush(AudioQueueRef queue)
{
    ++flush_calls;
    return noErr;
}

OSStatus AudioQueueStop(AudioQueueRef queue, Boolean immediate)
{
    ++stop_calls;
    last_stop_immediate = immediate;
    SDL_LockMutex(queue->lock);
    queue->started = false;
    SDL_UnlockMutex(queue->lock);
    return noErr;
}

static void FreeAudioQueue(void);

OSStatus AudioQueueDispose(AudioQueueRef queue, Boolean immediate)
{
    ++dispose_calls;
    last_dispose_immediate = immediate;
    if (retry_dispose_frees_queue) {
        retry_dispose_frees_queue = false;
        FreeAudioQueue();
    }
    return noErr;
}

static void FreeAudioQueue(void)
{
    int i;

    for (i = 0; i < audio_queue.num_buffers; ++i) {
        SDL_free(audio_queue.buffers[i].mAudioData);
    }
    if (audio_queue.lock) {
        SDL_DestroyMutex(audio_queue.lock);
    }
    SDL_zero(audio_queue);
}

/* The order of the channels, see SDL_audio.h and the descriptions in CoreAudio.h */

static const char *GetChannelOrder(int channels)
{
    return (channels == 7) ? "L R C LFE Cs Ls Rs" : "L R C LFE Rls Rrs Ls Rs";
}

static const char *GetLayoutOrder(UInt32 layout)
{
    switch (layout) {
    case kAudioChannelLayoutTag_MPEG_6_1_A:
        return "L R C LFE Ls Rs Cs";
    case kAudioChannelLayoutTag_WAVE_6_1:
        return "L R C LFE Cs Ls Rs";
    case kAudioChannelLayoutTag_MPEG_7_1_C:
        return "L R C LFE Ls Rs Rls Rrs";
    case kAudioChannelLayoutTag_WAVE_7_1:
        return "L R C LFE Rls Rrs Ls Rs";
    default:
        return "";
    }
}

/* Checks that a sample is the same channel for the sender and the receiver. The value of a sample is the position of
   the channel for the sender. */
static void CheckFrame(const float *frame, const char *sender_order, const char *receiver_order, int channels)
{
    char *sender = SDL_strdup(sender_order);
    char *receiver = SDL_strdup(receiver_order);
    char *names[MAX_CHANNELS];
    char *state = NULL;
    char *name;
    int i;

    name = SDL_strtok_r(sender, " ", &state);
    for (i = 0; i < channels; ++i) {
        REQUIRE(name != NULL);
        names[i] = name;
        name = SDL_strtok_r(NULL, " ", &state);
    }

    state = NULL;
    name = SDL_strtok_r(receiver, " ", &state);
    for (i = 0; i < channels; ++i) {
        const int position = (int)(frame[i] * 16.0f + 0.5f) - 1;

        REQUIRE(name != NULL);
        REQUIRE(position >= 0 && position < channels);
        if (SDL_strcmp(names[position], name) != 0) {
            printf("%s is sent to %s\n", names[position], name);
            CHECK(!"channel at the wrong position");
        }
        name = SDL_strtok_r(NULL, " ", &state);
    }

    SDL_free(receiver);
    SDL_free(sender);
}

static void RunChannelOrder(bool recording)
{
    int new_system, i;

    for (new_system = 0; new_system <= 1; ++new_system) {
        for (device_channels = 7; device_channels <= 8; ++device_channels) {
            const SDL_AudioSpec spec = { SDL_AUDIO_F32, device_channels, FREQUENCY };
            SDL_AudioStream *stream;

            printf("%d channels on %s system\n", device_channels, new_system ? "a new" : "an old");
            has_new_system = (new_system != 0);
            SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "coreaudio", SDL_HINT_OVERRIDE);
            REQUIRE(SDL_Init(SDL_INIT_AUDIO));
            stream = SDL_OpenAudioDeviceStream(recording ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
            REQUIRE(stream != NULL);
            CHECK_INT(audio_queue.format.mChannelsPerFrame, device_channels);

            if (recording) {
                float frame[MAX_CHANNELS];
                const int size = device_channels * (int)sizeof(float);
                const Uint64 end = SDL_GetTicks() + 10000;

                CHECK(SDL_ResumeAudioStreamDevice(stream));
                while (SDL_GetAudioStreamAvailable(stream) < size && SDL_GetTicks() < end) {
                    SDL_Delay(1);
                }
                REQUIRE(SDL_GetAudioStreamData(stream, frame, size) == size);
                CheckFrame(frame, GetLayoutOrder(audio_queue.layout), GetChannelOrder(device_channels), device_channels);
            } else {
                float *sound = (float *)SDL_malloc(FREQUENCY * device_channels * sizeof(float));

                REQUIRE(sound != NULL);
                for (i = 0; i < FREQUENCY * device_channels; ++i) {
                    sound[i] = (float)(1 + i % device_channels) / 16.0f;
                }
                SDL_zeroa(played_frame);
                played = SDL_CreateSemaphore(0);
                CHECK(SDL_PutAudioStreamData(stream, sound, FREQUENCY * device_channels * (int)sizeof(float)));
                CHECK(SDL_ResumeAudioStreamDevice(stream));
                REQUIRE(SDL_WaitSemaphoreTimeout(played, 10000));
                CheckFrame(played_frame, GetChannelOrder(device_channels), GetLayoutOrder(audio_queue.layout), device_channels);
                SDL_free(sound);
            }

            SDL_DestroyAudioStream(stream);
            SDL_Quit();
            FreeAudioQueue();
            SDL_DestroySemaphore(played);
            played = NULL;
            CHECK_INT(SDL_GetAtomicInt(&num_strings), 0);
        }
    }
}

static void channel_order_playback(void)
{
    RunChannelOrder(false);
}

static void channel_order_recording(void)
{
    RunChannelOrder(true);
}

/* The strings of CoreAudio are released, even if there is no memory for a copy. */
static void device_name_without_memory(void)
{
    const AudioObjectPropertyAddress address = {
        kAudioObjectPropertyName,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain
    };
    char *name;

    name = GetAudioDeviceStringProperty(PLAYBACK_DEVICE, &address);
    REQUIRE(name != NULL);
    CHECK(SDL_strcmp(name, device_name.text) == 0);
    SDL_free(name);
    CHECK_INT(SDL_GetAtomicInt(&num_strings), 0);

    FailAllocation(0);
    name = GetAudioDeviceStringProperty(PLAYBACK_DEVICE, &address);
    CHECK(RestoreAllocations());
    CHECK(name == NULL);
    CHECK_INT(SDL_GetAtomicInt(&num_strings), 0);
}

/* Recording teardown uses immediate stop/dispose and replug recovers from transient -66681 (#60). */
static void replug_recording_recovers_from_66681(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, FREQUENCY };
    SDL_AudioStream *stream;
    float frame[2];
    const int size = 2 * (int)sizeof(float);
    Uint64 end;

    device_channels = 2;
    combo_device_mode = false;
    record_device_alive = 1;
    fail_start_66681_count = 0;
    stop_calls = 0;
    dispose_calls = 0;
    flush_calls = 0;
    has_new_system = true;

    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "coreaudio", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));

    /* Open recording device, then simulate disconnect + close */
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(alive_listener != NULL);

    record_device_alive = 0;
    alive_listener(RECORD_DEVICE, 1, &alive_address, alive_listener_data);

    SDL_DestroyAudioStream(stream);
    CHECK(stop_calls > 0);
    CHECK(last_stop_immediate != 0);
    CHECK(dispose_calls > 0);
    CHECK(last_dispose_immediate != 0);
    CHECK_INT(flush_calls, 0);
    FreeAudioQueue();

    /* Replug device and simulate two transient -66681 AudioQueueStart errors before succeeding */
    record_device_alive = 1;
    if (devlist_listener) {
        devlist_listener(kAudioObjectSystemObject, 1, &devlist_address, NULL);
    }
    SDL_PumpEvents();
    fail_start_66681_count = 2;

    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, NULL, NULL);
    REQUIRE(stream != NULL);
    CHECK_INT(fail_start_66681_count, 0);

    CHECK(SDL_ResumeAudioStreamDevice(stream));
    end = SDL_GetTicks() + 5000;
    while (SDL_GetAudioStreamAvailable(stream) < size && SDL_GetTicks() < end) {
        SDL_Delay(1);
    }
    CHECK_INT(SDL_GetAudioStreamData(stream, frame, size), size);

    SDL_DestroyAudioStream(stream);
    SDL_Quit();
    FreeAudioQueue();
    CHECK_INT(SDL_GetAtomicInt(&num_strings), 0);
}

/* Combo playback+recording device registers both directions independently on refresh (#60). */
static void combo_device_readds_recording_independently(void)
{
    int playback_count = 0;
    int recording_count = 0;
    SDL_AudioDeviceID *playback_devs;
    SDL_AudioDeviceID *recording_devs;

    device_channels = 2;
    combo_device_mode = true;
    record_device_alive = 1;
    fail_start_66681_count = 0;
    has_new_system = true;

    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "coreaudio", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));

    playback_devs = SDL_GetAudioPlaybackDevices(&playback_count);
    recording_devs = SDL_GetAudioRecordingDevices(&recording_count);
    CHECK_INT(playback_count, 1);
    CHECK_INT(recording_count, 1);
    SDL_free(playback_devs);
    SDL_free(recording_devs);

    SDL_Quit();
    combo_device_mode = false;
    CHECK_INT(SDL_GetAtomicInt(&num_strings), 0);
}

static const RegressionCase cases[] = {
    { "channel_order_playback", channel_order_playback },
    { "channel_order_recording", channel_order_recording },
    { "device_name_without_memory", device_name_without_memory },
    { "replug_recording_recovers_from_66681", replug_recording_recovers_from_66681 },
    { "combo_device_readds_recording_independently", combo_device_readds_recording_independently },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
