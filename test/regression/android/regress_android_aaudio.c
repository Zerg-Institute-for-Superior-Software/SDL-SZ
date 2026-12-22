/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The AAudio driver, with a fake libaaudio. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define __ANDROID_API__ 34
#define SDL_AUDIO_DRIVER_AAUDIO 1
#define SDL_VIDEO_DISABLED 1
#define AAUDIO_bootstrap DUMMYAUDIO_bootstrap

/* SDL loads the fake library. The others are only available on Android. */
#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#undef SDL_GetAndroidSDKVersion
#undef SDL_RequestAndroidPermission
#define SDL_LoadObject               load_aaudio
#define SDL_LoadFunction             load_aaudio_function
#define SDL_UnloadObject             unload_aaudio
#define SDL_GetAndroidSDKVersion     get_sdk_version
#define SDL_RequestAndroidPermission request_permission

static SDL_SharedObject *load_aaudio(const char *name);
static SDL_FunctionPointer load_aaudio_function(SDL_SharedObject *library, const char *name);
static void unload_aaudio(SDL_SharedObject *library);
static int get_sdk_version(void);
static bool request_permission(const char *permission, void (SDLCALL *cb)(void *userdata, const char *permission, bool granted), void *userdata);

#include "../../../src/audio/aaudio/SDL_aaudio.c"

#include "../regression.h"

#define TIMEOUT_MS   5000
#define FREQUENCY    48000
#define BLOCK_FRAMES (FREQUENCY / 50)

struct AAudioStreamBuilderStruct
{
    int32_t rate;
    int32_t channels;
    int32_t frames_per_callback;
    aaudio_format_t format;
    AAudioStream_dataCallback data_callback;
    void *data_userdata;
    AAudioStream_errorCallback error_callback;
    void *error_userdata;
};

struct AAudioStreamStruct
{
    AAudioStreamBuilder settings;
    bool started;
    bool closed;
};

static int the_library;
static SDL_Mutex *service_lock; /* SDL's audio thread uses the streams too */
static AAudioStream streams[4];
static int num_streams;

#define SDL_PROC(ret, func, params) static ret func params;
#include "../../../src/audio/aaudio/SDL_aaudiofuncs.h"

static SDL_SharedObject *load_aaudio(const char *name)
{
    CHECK(SDL_strcmp(name, "libaaudio.so") == 0);
    return (SDL_SharedObject *)&the_library;
}

static void unload_aaudio(SDL_SharedObject *library)
{
    CHECK(library == (SDL_SharedObject *)&the_library);
}

static SDL_FunctionPointer load_aaudio_function(SDL_SharedObject *library, const char *name)
{
#define SDL_PROC(ret, func, params)       \
    if (SDL_strcmp(name, #func) == 0) {   \
        return (SDL_FunctionPointer)func; \
    }
#include "../../../src/audio/aaudio/SDL_aaudiofuncs.h"
    return NULL;
}

static int get_sdk_version(void)
{
    return 34;
}

static bool request_permission(const char *permission, void (SDLCALL *cb)(void *userdata, const char *permission, bool granted), void *userdata)
{
    cb(userdata, permission, true);
    return true;
}

void Android_StartAudioHotplug(SDL_AudioDevice **default_playback, SDL_AudioDevice **default_recording)
{
}

void Android_StopAudioHotplug(void)
{
}

void Android_AudioThreadInit(SDL_AudioDevice *device)
{
}

static const char *AAudio_convertResultToText(aaudio_result_t returnCode)
{
    return (returnCode == AAUDIO_ERROR_DISCONNECTED) ? "AAUDIO_ERROR_DISCONNECTED" : "AAUDIO_OK";
}

static const char *AAudio_convertStreamStateToText(aaudio_stream_state_t state)
{
    return "";
}

static aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **builder)
{
    *builder = (AAudioStreamBuilder *)calloc(1, sizeof(**builder));
    REQUIRE(*builder != NULL);
    return AAUDIO_OK;
}

static aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *builder)
{
    free(builder);
    return AAUDIO_OK;
}

static void AAudioStreamBuilder_setDeviceId(AAudioStreamBuilder *builder, int32_t deviceId)
{
}

static void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *builder, int32_t sampleRate)
{
    builder->rate = sampleRate;
}

static void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *builder, int32_t channelCount)
{
    builder->channels = channelCount;
}

static void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *builder, aaudio_format_t format)
{
    builder->format = format;
}

static void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *builder, aaudio_direction_t direction)
{
}

static void AAudioStreamBuilder_setBufferCapacityInFrames(AAudioStreamBuilder *builder, int32_t numFrames)
{
}

static void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder *builder, aaudio_performance_mode_t mode)
{
}

static void AAudioStreamBuilder_setUsage(AAudioStreamBuilder *builder, aaudio_usage_t usage)
{
}

static void AAudioStreamBuilder_setInputPreset(AAudioStreamBuilder *builder, aaudio_input_preset_t inputPreset)
{
}

static void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *builder, AAudioStream_dataCallback callback, void *userData)
{
    builder->data_callback = callback;
    builder->data_userdata = userData;
}

static void AAudioStreamBuilder_setFramesPerDataCallback(AAudioStreamBuilder *builder, int32_t numFrames)
{
    builder->frames_per_callback = numFrames;
}

static void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *builder, AAudioStream_errorCallback callback, void *userData)
{
    builder->error_callback = callback;
    builder->error_userdata = userData;
}

static aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *builder, AAudioStream **stream)
{
    SDL_LockMutex(service_lock);
    REQUIRE(num_streams < (int)SDL_arraysize(streams));
    *stream = &streams[num_streams++];
    (*stream)->settings = *builder;
    SDL_UnlockMutex(service_lock);
    return AAUDIO_OK;
}

static aaudio_result_t set_started(AAudioStream *stream, bool started)
{
    SDL_LockMutex(service_lock);
    CHECK(!stream->closed);
    stream->started = started;
    SDL_UnlockMutex(service_lock);
    return AAUDIO_OK;
}

static aaudio_result_t AAudioStream_close(AAudioStream *stream)
{
    set_started(stream, false);
    stream->closed = true;
    return AAUDIO_OK;
}

static aaudio_result_t AAudioStream_requestStart(AAudioStream *stream)
{
    return set_started(stream, true);
}

static aaudio_result_t AAudioStream_requestPause(AAudioStream *stream)
{
    return set_started(stream, false);
}

static aaudio_result_t AAudioStream_requestStop(AAudioStream *stream)
{
    return set_started(stream, false);
}

static aaudio_stream_state_t AAudioStream_getState(AAudioStream *stream)
{
    return 0;
}

static aaudio_result_t AAudioStream_setBufferSizeInFrames(AAudioStream *stream, int32_t numFrames)
{
    return numFrames;
}

static int32_t AAudioStream_getFramesPerBurst(AAudioStream *stream)
{
    return stream->settings.frames_per_callback;
}

static int32_t AAudioStream_getBufferCapacityInFrames(AAudioStream *stream)
{
    return 2 * stream->settings.frames_per_callback;
}

static int32_t AAudioStream_getFramesPerDataCallback(AAudioStream *stream)
{
    return stream->settings.frames_per_callback;
}

static int32_t AAudioStream_getSampleRate(AAudioStream *stream)
{
    return stream->settings.rate;
}

static int32_t AAudioStream_getChannelCount(AAudioStream *stream)
{
    return stream->settings.channels;
}

static aaudio_format_t AAudioStream_getFormat(AAudioStream *stream)
{
    return stream->settings.format;
}

static aaudio_result_t AAudioStream_getTimestamp(AAudioStream *stream, clockid_t clockid, int64_t *framePosition, int64_t *timeNanoseconds)
{
    return AAUDIO_ERROR_DISCONNECTED;
}

/* The microphone records a block in which every sample has the given value */
static void record_block(int index, Sint16 value)
{
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;
    AAudioStream *stream = &streams[index];
    Sint16 block[BLOCK_FRAMES];
    bool recorded = false;
    int i;

    for (i = 0; i < BLOCK_FRAMES; ++i) {
        block[i] = value;
    }
    while (!recorded && SDL_GetTicks() < deadline) {
        SDL_LockMutex(service_lock);
        if (stream->started) {
            const AAudioStreamBuilder *settings = &stream->settings;

            REQUIRE(settings->format == AAUDIO_FORMAT_PCM_I16 && settings->channels == 1);
            CHECK_INT(settings->frames_per_callback, BLOCK_FRAMES);
            settings->data_callback(stream, settings->data_userdata, block, BLOCK_FRAMES);
            recorded = true;
        }
        SDL_UnlockMutex(service_lock);
        SDL_Delay(1);
    }
    CHECK(recorded);
}

/* Returns the value of the next block that the app gets, or 0 if there is none */
static int read_block(SDL_AudioStream *audio)
{
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;
    Sint16 block[BLOCK_FRAMES];
    int i;

    while (SDL_GetAudioStreamAvailable(audio) < (int)sizeof(block)) {
        if (SDL_GetTicks() >= deadline) {
            return 0;
        }
        SDL_Delay(1);
    }
    CHECK_INT(SDL_GetAudioStreamData(audio, block, sizeof(block)), sizeof(block));
    for (i = 1; i < BLOCK_FRAMES; ++i) {
        if (block[i] != block[0]) {
            return -1;
        }
    }
    return block[0];
}

static void report_error(int index)
{
    AAudioStream *stream = &streams[index];

    SDL_LockMutex(service_lock);
    stream->started = false;
    stream->settings.error_callback(stream, stream->settings.error_userdata, AAUDIO_ERROR_DISCONNECTED);
    SDL_UnlockMutex(service_lock);
}

/* The system disconnects the stream when the user unplugs the microphone. SDL replaces it, and the new one starts empty. */
static void test_record_after_error(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, FREQUENCY };
    SDL_AudioStream *audio;
    Sint16 value = 0;
    int index;
    int i;

    service_lock = SDL_CreateMutex();
    REQUIRE(service_lock != NULL);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "AAudio", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    REQUIRE(SDL_strcmp(SDL_GetCurrentAudioDriver(), "AAudio") == 0);
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, NULL, NULL);
    REQUIRE(audio != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(audio));

    for (index = 0; index < 3; ++index) {
        if (index > 0) {
            report_error(index - 1);
        }
        for (i = 0; i < 7; ++i) {
            record_block(index, ++value);
            CHECK_INT(read_block(audio), value);
        }
    }
    CHECK_INT(num_streams, 3);
    CHECK_INT(SDL_GetAudioStreamAvailable(audio), 0);

    SDL_DestroyAudioStream(audio);
    SDL_Quit();
    for (i = 0; i < num_streams; ++i) {
        CHECK(streams[i].closed);
    }
    SDL_DestroyMutex(service_lock);
}

static const RegressionCase cases[] = {
    { "record_after_error", test_record_after_error },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
