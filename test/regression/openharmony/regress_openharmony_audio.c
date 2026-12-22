/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The OHAudio driver, with a fake libohaudio. It takes the place of the dummy driver. */

#include "SDL_internal.h"

static SDL_SharedObject *load_ohaudio(const char *name);
static SDL_FunctionPointer load_ohaudio_function(SDL_SharedObject *library, const char *name);
static void unload_ohaudio(SDL_SharedObject *library);

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#undef SDL_GetOpenHarmonySDKVersion
#define SDL_LoadObject(name) load_ohaudio(name)
#define SDL_LoadFunction(library, name) load_ohaudio_function(library, name)
#define SDL_UnloadObject(library) unload_ohaudio(library)
#define SDL_GetOpenHarmonySDKVersion() 17

#define SDL_AUDIO_DRIVER_OHAUDIO 1
#define OHAUDIO_bootstrap DUMMYAUDIO_bootstrap

#include "../../../src/audio/ohaudio/SDL_ohaudio.c"

#include "../regression.h"

#define TIMEOUT_MS 5000

struct OH_AudioStreamBuilderStruct
{
    int32_t rate;
    int32_t channels;
    int32_t frame_size;
    OH_AudioStream_SampleFormat format;
    OH_AudioRenderer_OnWriteDataCallback write_callback;
    void *write_userdata;
    OH_AudioRenderer_OnErrorCallback error_callback;
    void *error_userdata;
};

struct OH_AudioRendererStruct
{
    OH_AudioStreamBuilder settings;
    bool started;
    bool released;
};

static int the_library;
static SDL_Mutex *service_lock; /* SDL's audio thread uses the renderers too */
static OH_AudioRenderer renderers[4];
static int num_renderers;
static bool fail_start;

#define SDL_PROC(ret, func, params) static ret func params;
#include "../../../src/audio/ohaudio/SDL_ohaudiofuncs.h"

static SDL_SharedObject *load_ohaudio(const char *name)
{
    CHECK(SDL_strcmp(name, "libohaudio.so") == 0);
    return (SDL_SharedObject *)&the_library;
}

static void unload_ohaudio(SDL_SharedObject *library)
{
    CHECK(library == (SDL_SharedObject *)&the_library);
}

static SDL_FunctionPointer load_ohaudio_function(SDL_SharedObject *library, const char *name)
{
#define SDL_PROC(ret, func, params)       \
    if (SDL_strcmp(name, #func) == 0) {   \
        return (SDL_FunctionPointer)func; \
    }
#include "../../../src/audio/ohaudio/SDL_ohaudiofuncs.h"
    return NULL;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_Create(OH_AudioStreamBuilder **builder, OH_AudioStream_Type type)
{
    *builder = (OH_AudioStreamBuilder *)calloc(1, sizeof(**builder));
    return *builder ? AUDIOSTREAM_SUCCESS : AUDIOSTREAM_ERROR_SYSTEM;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_Destroy(OH_AudioStreamBuilder *builder)
{
    free(builder);
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetSamplingRate(OH_AudioStreamBuilder *builder, int32_t rate)
{
    builder->rate = rate;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetChannelCount(OH_AudioStreamBuilder *builder, int32_t channelCount)
{
    builder->channels = channelCount;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetSampleFormat(OH_AudioStreamBuilder *builder, OH_AudioStream_SampleFormat format)
{
    builder->format = format;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetLatencyMode(OH_AudioStreamBuilder *builder, OH_AudioStream_LatencyMode latencyMode)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetChannelLayout(OH_AudioStreamBuilder *builder, OH_AudioChannelLayout channelLayout)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererInfo(OH_AudioStreamBuilder *builder, OH_AudioStream_Usage usage)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerInfo(OH_AudioStreamBuilder *builder, OH_AudioStream_SourceType sourceType)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererWriteDataCallback(OH_AudioStreamBuilder *builder, OH_AudioRenderer_OnWriteDataCallback callback, void *userData)
{
    builder->write_callback = callback;
    builder->write_userdata = userData;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererErrorCallback(OH_AudioStreamBuilder *builder, OH_AudioRenderer_OnErrorCallback callback, void *userData)
{
    builder->error_callback = callback;
    builder->error_userdata = userData;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerReadDataCallback(OH_AudioStreamBuilder *builder, OH_AudioCapturer_OnReadDataCallback callback, void *userData)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerErrorCallback(OH_AudioStreamBuilder *builder, OH_AudioCapturer_OnErrorCallback callback, void *userData)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_SetFrameSizeInCallback(OH_AudioStreamBuilder *builder, int32_t frameSize)
{
    builder->frame_size = frameSize;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_GenerateRenderer(OH_AudioStreamBuilder *builder, OH_AudioRenderer **audioRenderer)
{
    OH_AudioRenderer *renderer;

    SDL_LockMutex(service_lock);
    REQUIRE(num_renderers < (int)SDL_arraysize(renderers));
    renderer = &renderers[num_renderers++];
    renderer->settings = *builder;
    *audioRenderer = renderer;
    SDL_UnlockMutex(service_lock);
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioStreamBuilder_GenerateCapturer(OH_AudioStreamBuilder *builder, OH_AudioCapturer **audioCapturer)
{
    return AUDIOSTREAM_ERROR_SYSTEM;
}

static OH_AudioStream_Result OH_AudioRenderer_Release(OH_AudioRenderer *renderer)
{
    SDL_LockMutex(service_lock);
    CHECK(!renderer->released);
    renderer->started = false;
    renderer->released = true;
    SDL_UnlockMutex(service_lock);
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioRenderer_Start(OH_AudioRenderer *renderer)
{
    OH_AudioStream_Result result = AUDIOSTREAM_ERROR_ILLEGAL_STATE;

    SDL_LockMutex(service_lock);
    CHECK(!renderer->released);
    if (!fail_start) {
        renderer->started = true;
        result = AUDIOSTREAM_SUCCESS;
    }
    SDL_UnlockMutex(service_lock);
    return result;
}

static OH_AudioStream_Result OH_AudioRenderer_Stop(OH_AudioRenderer *renderer)
{
    SDL_LockMutex(service_lock);
    CHECK(!renderer->released);
    renderer->started = false;
    SDL_UnlockMutex(service_lock);
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioRenderer_Pause(OH_AudioRenderer *renderer)
{
    return OH_AudioRenderer_Stop(renderer);
}

static OH_AudioStream_Result OH_AudioRenderer_GetSamplingRate(OH_AudioRenderer *renderer, int32_t *rate)
{
    *rate = renderer->settings.rate;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioRenderer_GetChannelCount(OH_AudioRenderer *renderer, int32_t *channelCount)
{
    *channelCount = renderer->settings.channels;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioRenderer_GetSampleFormat(OH_AudioRenderer *renderer, OH_AudioStream_SampleFormat *sampleFormat)
{
    *sampleFormat = renderer->settings.format;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioRenderer_GetFrameSizeInCallback(OH_AudioRenderer *renderer, int32_t *frameSize)
{
    *frameSize = renderer->settings.frame_size;
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioCapturer_Release(OH_AudioCapturer *capturer)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioCapturer_Start(OH_AudioCapturer *capturer)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioCapturer_Pause(OH_AudioCapturer *capturer)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioCapturer_Stop(OH_AudioCapturer *capturer)
{
    return AUDIOSTREAM_SUCCESS;
}

static OH_AudioStream_Result OH_AudioCapturer_GetSamplingRate(OH_AudioCapturer *capturer, int32_t *rate)
{
    return AUDIOSTREAM_ERROR_ILLEGAL_STATE;
}

static OH_AudioStream_Result OH_AudioCapturer_GetChannelCount(OH_AudioCapturer *capturer, int32_t *channelCount)
{
    return AUDIOSTREAM_ERROR_ILLEGAL_STATE;
}

static OH_AudioStream_Result OH_AudioCapturer_GetSampleFormat(OH_AudioCapturer *capturer, OH_AudioStream_SampleFormat *sampleFormat)
{
    return AUDIOSTREAM_ERROR_ILLEGAL_STATE;
}

static OH_AudioStream_Result OH_AudioCapturer_GetFrameSizeInCallback(OH_AudioCapturer *capturer, int32_t *frameSize)
{
    return AUDIOSTREAM_ERROR_ILLEGAL_STATE;
}

/* Asks the renderer for data if it is started, like the system does, until there was sound in some of the blocks. */
static bool play_blocks_with_sound(int index, int num_blocks)
{
    static Sint16 block[16384];
    OH_AudioRenderer *renderer = &renderers[index];
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;

    while (num_blocks > 0 && SDL_GetTicks() < deadline) {
        SDL_LockMutex(service_lock);
        if (renderer->started) {
            const OH_AudioStreamBuilder *settings = &renderer->settings;
            const int32_t size = settings->frame_size * settings->channels * (int32_t)sizeof(Sint16);

            REQUIRE(settings->format == AUDIOSTREAM_SAMPLE_S16LE && size <= (int32_t)sizeof(block));
            block[0] = 0;
            settings->write_callback(renderer, settings->write_userdata, block, size);
            if (block[0] != 0) {
                --num_blocks;
            }
        }
        SDL_UnlockMutex(service_lock);
        SDL_PumpEvents();
        SDL_Delay(1);
    }
    return num_blocks == 0;
}

static void report_error(int index)
{
    OH_AudioRenderer *renderer = &renderers[index];

    SDL_LockMutex(service_lock);
    renderer->started = false;
    renderer->settings.error_callback(renderer, renderer->settings.error_userdata, AUDIOSTREAM_ERROR_SYSTEM);
    SDL_UnlockMutex(service_lock);
}

static void SDLCALL make_sound(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    static const Sint16 samples[2] = { 1000, 1000 };

    while (additional_amount > 0) {
        SDL_PutAudioStreamData(stream, samples, sizeof(samples));
        additional_amount -= (int)sizeof(samples);
    }
}

static SDL_AudioStream *open_audio(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16LE, 2, 48000 };
    SDL_AudioStream *stream;

    service_lock = SDL_CreateMutex();
    REQUIRE(service_lock != NULL);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "OHAudio", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    REQUIRE(SDL_strcmp(SDL_GetCurrentAudioDriver(), "OHAudio") == 0);
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, make_sound, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    REQUIRE(play_blocks_with_sound(0, 10));
    CHECK_INT(num_renderers, 1);
    return stream;
}

static void close_audio(SDL_AudioStream *stream)
{
    int i;

    SDL_DestroyAudioStream(stream);
    SDL_Quit();
    for (i = 0; i < num_renderers; ++i) {
        CHECK(renderers[i].released);
    }
    SDL_DestroyMutex(service_lock);
}

/* The system stops a renderer after an error, for example if the audio service goes away. SDL replaces it. */
static void test_sound_after_error(void)
{
    SDL_AudioStream *stream = open_audio();

    report_error(0);
    CHECK(play_blocks_with_sound(1, 10));
    report_error(1);
    CHECK(play_blocks_with_sound(2, 10));
    CHECK_INT(num_renderers, 3);
    CHECK(!SDL_HasEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED));

    close_audio(stream);
}

/* The application has to know if there is no sound any more. */
static void test_failed_restart_after_error(void)
{
    SDL_AudioStream *stream = open_audio();
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;

    CHECK(!SDL_HasEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED));
    SDL_LockMutex(service_lock);
    fail_start = true;
    SDL_UnlockMutex(service_lock);
    report_error(0);
    while (!SDL_HasEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED) && SDL_GetTicks() < deadline) {
        SDL_Delay(1);
        SDL_PumpEvents();
    }
    CHECK(SDL_HasEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED));
    CHECK_INT(num_renderers, 2);

    close_audio(stream);
}

static const RegressionCase cases[] = {
    { "sound_after_error", test_sound_after_error },
    { "failed_restart_after_error", test_failed_restart_after_error },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
