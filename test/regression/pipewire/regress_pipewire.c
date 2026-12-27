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

static bool main_thread_is_faster;
static SDL_AtomicInt num_finished_callbacks;

/* If main_thread_is_faster is set, a queued function has run on the main thread before the calling thread goes
   on. This can always happen, but it's rare. */
static bool RunOnMainThread(SDL_MainThreadCallback callback, void *userdata, bool wait_complete)
{
    const bool result = SDL_RunOnMainThread(callback, userdata, wait_complete || main_thread_is_faster);
    SDL_AddAtomicInt(&num_finished_callbacks, 1);
    return result;
}

#undef SDL_RunOnMainThread
#define SDL_RunOnMainThread RunOnMainThread

#include "audio/SDL_audio.c"
#include "audio/pipewire/SDL_pipewire.c"

#undef SDL_RunOnMainThread

#include "fakepipewire.h"
#include "regression.h"

/* An allocator that can keep the freed blocks, to notice when something writes to them later */

typedef struct Block
{
    union
    {
        struct
        {
            size_t size;
            struct Block *next;
        } info;
        Uint8 alignment[32];
    } header;
} Block;

#define FREED_VALUE 0xDD

static bool keep_freed_blocks;
static SDL_SpinLock freed_blocks_lock;
static Block *freed_blocks;

static void *SDLCALL TestMalloc(size_t size)
{
    Block *block = (Block *)malloc(sizeof(*block) + size);

    if (!block) {
        return NULL;
    }
    block->header.info.size = size;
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
    Block *block;

    if (!mem) {
        return;
    }
    block = (Block *)mem - 1;
    if (keep_freed_blocks) {
        memset(mem, FREED_VALUE, block->header.info.size);
        SDL_LockSpinlock(&freed_blocks_lock);
        block->header.info.next = freed_blocks;
        freed_blocks = block;
        SDL_UnlockSpinlock(&freed_blocks_lock);
    } else {
        free(block);
    }
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    void *newmem = TestMalloc(size);

    if (newmem && mem) {
        memcpy(newmem, mem, SDL_min(((Block *)mem - 1)->header.info.size, size));
        TestFree(mem);
    }
    return newmem;
}

static int CountChangedFreedBlocks(void)
{
    int result = 0;
    const Block *block;

    for (block = freed_blocks; block; block = block->header.info.next) {
        const Uint8 *mem = (const Uint8 *)(block + 1);
        size_t i;
        for (i = 0; i < block->header.info.size; i++) {
            if (mem[i] != FREED_VALUE) {
                result++;
                break;
            }
        }
    }
    return result;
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

/* Fails the test if the function doesn't return, instead of blocking it. The data has to stay valid then. */
static void RunOnThread(SDL_ThreadFunction function, void *data)
{
    SDL_Thread *thread = SDL_CreateThread(function, "RunOnThread", data);

    REQUIRE(thread != NULL);
    WAIT_FOR(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    REQUIRE(SDL_GetThreadState(thread) == SDL_THREAD_COMPLETE);
    SDL_WaitThread(thread, NULL);
}

static int SDLCALL OpenDeviceThread(void *data)
{
    SDL_AudioDeviceID *devid = (SDL_AudioDeviceID *)data;

    *devid = SDL_OpenAudioDevice(*devid, NULL);
    return 0;
}

static SDL_AudioDeviceID OpenDevice(SDL_AudioDeviceID devid)
{
    static SDL_AudioDeviceID result;

    result = devid;
    RunOnThread(OpenDeviceThread, &result);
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

static int SDLCALL InitAudioThread(void *data)
{
    *(bool *)data = SDL_InitSubSystem(SDL_INIT_AUDIO);
    return 0;
}

static void daemon_quits_during_init(void)
{
    static bool result;

    SetupServer();
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "pipewire", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    fakepipewire.connection_lost = true;
    result = true;
    RunOnThread(InitAudioThread, &result);
    CHECK(!result);
    CHECK(SDL_GetCurrentAudioDriver() == NULL);

    fakepipewire.connection_lost = false;
    RunOnThread(InitAudioThread, &result);
    CHECK(result);
    CHECK(FindDevice(false, "Speakers") != 0);

    SDL_Quit();
}

static int SDLCALL PreferredInitThread(void *data)
{
    SDL_AudioDriverImpl impl;

    SDL_zero(impl);
    *(bool *)data = PIPEWIRE_PREFERRED_Init(&impl);
    return 0;
}

/* This is tried before PulseAudio. */
static void daemon_quits_during_preferred_init(void)
{
    static bool result;

    SetupServer();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));

    fakepipewire.connection_lost = true;
    result = true;
    RunOnThread(PreferredInitThread, &result);
    CHECK(!result);

    fakepipewire.connection_lost = false;
    RunOnThread(PreferredInitThread, &result);
    CHECK(result);

    PIPEWIRE_Deinitialize();
    SDL_Quit();
}

/* Any program can change the metadata, so anything can be in there. */
static void malformed_default_device(void)
{
    char long_name[300];

    SetupServer();
    InitAudio();

    FakePipeWire_SetDefaultSink("sink.headset", NULL);
    FakePipeWire_SetDefaultSink("{ }", NULL);
    FakePipeWire_SetDefaultSink("{ \"name\" }", NULL);
    SDL_snprintf(long_name, sizeof(long_name), "{ \"name\": \"%0270d\" }", 0);
    FakePipeWire_SetDefaultSink(long_name, NULL);

    FakePipeWire_SetDefaultSink("{ \"name\": \"sink.headset\" }", NULL);
    WAIT_FOR(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));
    CHECK(DefaultDeviceIs(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "Headset"));

    SDL_Quit();
}

static void removed_device_is_freed_quickly(void)
{
    SetupServer();
    InitAudio();
    REQUIRE(FindDevice(false, "Headset") != 0);

    keep_freed_blocks = true;
    main_thread_is_faster = true;
    SDL_SetAtomicInt(&num_finished_callbacks, 0);
    FakePipeWire_RemoveNode(HEADSET_ID);
    WAIT_FOR(SDL_GetAtomicInt(&num_finished_callbacks) > 0);
    REQUIRE(SDL_GetAtomicInt(&num_finished_callbacks) == 1);
    CHECK(FindDevice(false, "Headset") == 0);
    CHECK(FindDevice(false, "Speakers") != 0);

    main_thread_is_faster = false;
    SDL_Quit();
    CHECK(freed_blocks != NULL);
    CHECK_INT(CountChangedFreedBlocks(), 0);
}

/* Records a buffer with this many frames and checks that all of it arrives. */
static void CheckRecording(SDL_AudioStream *stream, int num_frames)
{
    static Sint16 next_sample;
    const int size = num_frames * (int)sizeof(Sint16);
    Sint16 *recorded = (Sint16 *)SDL_malloc(size);
    Sint16 *received = (Sint16 *)SDL_calloc(1, size);
    int i;

    REQUIRE(recorded && received);
    for (i = 0; i < num_frames; i++) {
        recorded[i] = next_sample++;
    }
    CHECK(FakePipeWire_Record(recorded, size));
    CHECK_INT(SDL_GetAudioStreamAvailable(stream), size);
    CHECK_INT(SDL_GetAudioStreamData(stream, received, size), size);
    CHECK(SDL_memcmp(received, recorded, size) == 0);
    SDL_ClearAudioStream(stream);
    SDL_free(recorded);
    SDL_free(received);
}

static void record_large_buffers(void)
{
    static const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, 48000 };
    SDL_AudioDeviceID devid;
    SDL_AudioStream *stream;
    SDL_AudioSpec device_spec;
    int num_frames;

    SetupServer();
    InitAudio();
    devid = SDL_OpenAudioDevice(FindDevice(true, "Microphone"), &spec);
    REQUIRE(devid != 0);
    stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_BindAudioStream(devid, stream));
    REQUIRE(SDL_GetAudioDeviceFormat(devid, &device_spec, &num_frames));

    /* The size of the buffers depends on the settings of the daemon. */
    CheckRecording(stream, num_frames);
    CheckRecording(stream, num_frames / 2);
    CheckRecording(stream, num_frames * 4);
    CheckRecording(stream, num_frames * 2 + 1);
    CheckRecording(stream, num_frames);

    /* Nothing reads the data after the device was unplugged. */
    SDL_SetAtomicInt(&num_finished_callbacks, 0);
    FakePipeWire_RemoveNode(MICROPHONE_ID);
    WAIT_FOR(SDL_GetAtomicInt(&num_finished_callbacks) > 0);
    FakePipeWire_Record(&device_spec, sizeof(device_spec));

    SDL_DestroyAudioStream(stream);
    SDL_Quit();
}

static void channel_order(void)
{
    /* This is the order that is documented in SDL_audio.h. */
    static const uint32_t order[8][8] = {
        { SPA_AUDIO_CHANNEL_MONO },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_LFE },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_RL, SPA_AUDIO_CHANNEL_RR },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_LFE, SPA_AUDIO_CHANNEL_RL, SPA_AUDIO_CHANNEL_RR },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE, SPA_AUDIO_CHANNEL_RL,
          SPA_AUDIO_CHANNEL_RR },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE, SPA_AUDIO_CHANNEL_RC,
          SPA_AUDIO_CHANNEL_SL, SPA_AUDIO_CHANNEL_SR },
        { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE, SPA_AUDIO_CHANNEL_RL,
          SPA_AUDIO_CHANNEL_RR, SPA_AUDIO_CHANNEL_SL, SPA_AUDIO_CHANNEL_SR }
    };
    int channels, i;

    SetupServer();
    InitAudio();
    for (channels = 1; channels <= 8; channels++) {
        const SDL_AudioSpec spec = { SDL_AUDIO_F32, channels, 48000 };
        const SDL_AudioDeviceID devid = SDL_OpenAudioDevice(FindDevice(false, "Speakers"), &spec);

        printf("%d channels\n", channels);
        REQUIRE(devid != 0);
        CHECK_INT(fakepipewire.stream_format.channels, channels);
        for (i = 0; i < channels; i++) {
            CHECK_INT(fakepipewire.stream_format.position[i], order[channels - 1][i]);
        }
        SDL_CloseAudioDevice(devid);
    }
    SDL_Quit();
}

static SDL_AudioFormat GetDeviceFormat(bool recording, const char *description)
{
    SDL_AudioSpec spec;

    SDL_zero(spec);
    CHECK(SDL_GetAudioDeviceFormat(FindDevice(recording, description), &spec, NULL));
    return spec.format;
}

static void default_format(void)
{
    SetupServer();
    fakepipewire.nodes[0].format = SPA_AUDIO_FORMAT_F32_LE;
    fakepipewire.nodes[1].format = SPA_AUDIO_FORMAT_UNKNOWN;
    fakepipewire.nodes[2].format = SPA_AUDIO_FORMAT_S32_BE;
    InitAudio();
    CHECK_INT(GetDeviceFormat(false, "Speakers"), SDL_AUDIO_F32LE);
    CHECK_INT(GetDeviceFormat(false, "Headset"), SDL_AUDIO_S16);
    CHECK_INT(GetDeviceFormat(true, "Microphone"), SDL_AUDIO_S32BE);
    SDL_Quit();

    /* SDL has no 24 bit formats. */
    fakepipewire.nodes[0].format = SPA_AUDIO_FORMAT_S24_LE;
    fakepipewire.nodes[1].format = SPA_AUDIO_FORMAT_U8;
    fakepipewire.nodes[2].format = SPA_AUDIO_FORMAT_S24_LE;
    InitAudio();
    CHECK_INT(GetDeviceFormat(false, "Speakers"), SDL_AUDIO_S16);
    CHECK_INT(GetDeviceFormat(false, "Headset"), SDL_AUDIO_U8);
    CHECK_INT(GetDeviceFormat(true, "Microphone"), SDL_AUDIO_S16);
    SDL_Quit();
}

static void sample_rate_negotiation(void)
{
    SDL_AudioSpec spec;

    SetupServer();
    /* Node 0: EnumFormat range defaults to 44100, but active SPA_PARAM_Format is 48000 Hz */
    fakepipewire.nodes[0].format = SPA_AUDIO_FORMAT_S16_LE;
    fakepipewire.nodes[0].rate = 48000;
    fakepipewire.nodes[0].enum_range_default = 44100;

    /* Node 1: Suspended (no SPA_PARAM_Format), EnumFormat offers SPA_CHOICE_Enum 96000 Hz */
    fakepipewire.nodes[1].format = SPA_AUDIO_FORMAT_UNKNOWN;
    fakepipewire.nodes[1].enum_choice_rate = 96000;

    /* Node 2: Suspended (no SPA_PARAM_Format or EnumFormat), PW_KEY_AUDIO_RATE prop gives 48000 Hz */
    fakepipewire.nodes[2].format = SPA_AUDIO_FORMAT_UNKNOWN;
    fakepipewire.nodes[2].prop_audio_rate = "48000";

    InitAudio();

    SDL_zero(spec);
    CHECK(SDL_GetAudioDeviceFormat(FindDevice(false, "Speakers"), &spec, NULL));
    CHECK_INT(spec.freq, 48000);

    SDL_zero(spec);
    CHECK(SDL_GetAudioDeviceFormat(FindDevice(false, "Headset"), &spec, NULL));
    CHECK_INT(spec.freq, 96000);

    SDL_zero(spec);
    CHECK(SDL_GetAudioDeviceFormat(FindDevice(true, "Microphone"), &spec, NULL));
    CHECK_INT(spec.freq, 48000);

    SDL_Quit();
}

static void playback_quantum_pacing(void)
{
    SDL_AudioSpec spec = { SDL_AUDIO_S16LE, 2, 48000 };
    SDL_AudioDeviceID dev;
    SDL_AudioStream *stream;
    Sint16 input[4096];
    Sint16 output[4096];
    int sample_frames = 0;
    int stride;
    int queued;

    SetupServer();
    fakepipewire.manual_playback = true;
    fakepipewire.nodes[0].format = SPA_AUDIO_FORMAT_S16_LE;
    fakepipewire.nodes[0].rate = 48000;
    InitAudio();

    dev = SDL_OpenAudioDevice(FindDevice(false, "Speakers"), &spec);
    REQUIRE(dev != 0);
    CHECK(SDL_GetAudioDeviceFormat(dev, &spec, &sample_frames));
    REQUIRE(sample_frames > 128);
    stride = SDL_AUDIO_FRAMESIZE(spec);

    stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(stream != NULL);
    CHECK(SDL_BindAudioStream(dev, stream));

    for (int i = 0; i < (int)SDL_arraysize(input); ++i) {
        input[i] = (Sint16)(i + 1);
    }
    CHECK(SDL_PutAudioStreamData(stream, input, sizeof(input)));

#if PW_CHECK_VERSION(0, 3, 49)
    /* Smaller graph quantum than sample_frames (e.g. 117 frames): must queue exact 117 * stride bytes */
    SDL_zeroa(output);
    queued = FakePipeWire_Play(117, 0, false, output, sizeof(output));
    CHECK_INT(queued, 117 * stride);
    CHECK_INT(output[0], input[0]);
    CHECK_INT(output[117 * 2 - 1], input[117 * 2 - 1]);

    /* Larger graph quantum than sample_frames (2x sample_frames): must fill all chunks without silence gaps */
    const int big_frames = SDL_min(sample_frames * 2, 1500);
    SDL_zeroa(output);
    queued = FakePipeWire_Play((uint64_t)big_frames, 0, false, output, sizeof(output));
    CHECK_INT(queued, big_frames * stride);
    CHECK_INT(output[0], input[117 * 2]);
    CHECK_INT(output[big_frames * 2 - 1], input[(117 + big_frames) * 2 - 1]);

#else
    /* Older PipeWire buffers have no requested field. Use the device quantum. */
    REQUIRE(sample_frames <= (int)(sizeof(output) / stride));
    SDL_zeroa(output);
    queued = FakePipeWire_Play(117, 0, false, output, sizeof(output));
    CHECK_INT(queued, sample_frames * stride);
    CHECK_INT(output[0], input[0]);
    CHECK_INT(output[sample_frames * 2 - 1], input[sample_frames * 2 - 1]);
#endif

    /* Buffer maxsize smaller than requested must clamp cleanly without overflow */
    queued = FakePipeWire_Play(512, (uint32_t)(64 * stride), false, output, sizeof(output));
    CHECK_INT(queued, 64 * stride);

    /* Huge requested_frames must not overflow Uint64 multiplication */
    queued = FakePipeWire_Play(UINT64_MAX / 2, (uint32_t)(64 * stride), false, output, sizeof(output));
    CHECK_INT(queued, 64 * stride);

    /* NULL dequeue must not crash or queue */
    queued = FakePipeWire_Play(128, 0, true, NULL, 0);
    CHECK_INT(queued, -1);

    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(dev);
    SDL_Quit();
}

static void stream_gain_control_and_event(void)
{
    SDL_AudioSpec spec = { SDL_AUDIO_S16LE, 2, 48000 };
    SDL_AudioDeviceID speakers_phys, mic_phys, play_dev, rec_dev;
    SDL_Event ev;
    int play_events = 0;
    int rec_events = 0;

    SetupServer();
    fakepipewire.manual_playback = true;
    fakepipewire.nodes[0].format = SPA_AUDIO_FORMAT_S16_LE;
    fakepipewire.nodes[0].rate = 48000;
    fakepipewire.nodes[2].format = SPA_AUDIO_FORMAT_S16_LE;
    fakepipewire.nodes[2].rate = 48000;
    InitAudio();
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));

    speakers_phys = FindDevice(false, "Speakers");
    mic_phys = FindDevice(true, "Microphone");
    REQUIRE(speakers_phys != 0);
    REQUIRE(mic_phys != 0);

    /* Unopened physical device cannot get/set PipeWire stream gain yet, must fail cleanly. */
    CHECK(SDL_GetAudioDeviceGain(speakers_phys) == -1.0f);
    CHECK(!SDL_SetAudioDeviceGain(speakers_phys, 0.5f));

    play_dev = SDL_OpenAudioDevice(speakers_phys, &spec);
    REQUIRE(play_dev != 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice(play_dev), speakers_phys);

    /* Initial daemon control_info sets baseline gain without emitting a spurious change event. */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    REQUIRE(FakePipeWire_SetStreamGain(false, 1.0f));
    SDL_PumpEvents();
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED) {
            play_events++;
        }
    }
    CHECK_INT(play_events, 0);
    CHECK(SDL_GetAudioDeviceGain(speakers_phys) == 1.0f);

    /* App-initiated physical gain change propagates to PipeWire stream control. */
    CHECK(SDL_SetAudioDeviceGain(speakers_phys, 0.5f));
    CHECK_INT((int)fakepipewire.last_control_channels, 2);
    CHECK(fakepipewire.last_control_gain == 0.5f);
    CHECK(SDL_GetAudioDeviceGain(speakers_phys) == 0.5f);

    /* External system volume change triggers SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED. */
    REQUIRE(FakePipeWire_SetStreamGain(false, 0.25f));
    SDL_PumpEvents();
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED && ev.adevice.which == speakers_phys && !ev.adevice.recording) {
            play_events++;
        }
    }
    CHECK_INT(play_events, 1);
    CHECK(SDL_GetAudioDeviceGain(speakers_phys) == 0.25f);

    /* Backend error on pw_stream_set_control propagates as false without corrupting cached gain. */
    fakepipewire.fail_set_control = true;
    CHECK(!SDL_SetAudioDeviceGain(speakers_phys, 0.8f));
    CHECK(SDL_GetAudioDeviceGain(speakers_phys) == 0.25f);
    fakepipewire.fail_set_control = false;

    /* Recording stream control_info also delivers SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED with recording=true. */
    rec_dev = SDL_OpenAudioDevice(mic_phys, &spec);
    REQUIRE(rec_dev != 0);
    CHECK_INT(SDL_GetPhysicalAudioDevice(rec_dev), mic_phys);
    REQUIRE(FakePipeWire_SetStreamGain(true, 0.9f));
    REQUIRE(FakePipeWire_SetStreamGain(true, 0.3f));
    SDL_PumpEvents();
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_AUDIO_DEVICE_GAIN_CHANGED && ev.adevice.which == mic_phys && ev.adevice.recording) {
            rec_events++;
        }
    }
    CHECK_INT(rec_events, 1);
    CHECK(SDL_GetAudioDeviceGain(mic_phys) == 0.3f);

    SDL_CloseAudioDevice(rec_dev);
    SDL_CloseAudioDevice(play_dev);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "default_changes_during_open", default_changes_during_open },
    { "daemon_quits_during_init", daemon_quits_during_init },
    { "daemon_quits_during_preferred_init", daemon_quits_during_preferred_init },
    { "malformed_default_device", malformed_default_device },
    { "removed_device_is_freed_quickly", removed_device_is_freed_quickly },
    { "record_large_buffers", record_large_buffers },
    { "channel_order", channel_order },
    { "default_format", default_format },
    { "sample_rate_negotiation", sample_rate_negotiation },
    { "playback_quantum_pacing", playback_quantum_pacing },
    { "stream_gain_control_and_event", stream_gain_control_and_event },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    return RunRegressionCases(argc, argv, cases);
}
