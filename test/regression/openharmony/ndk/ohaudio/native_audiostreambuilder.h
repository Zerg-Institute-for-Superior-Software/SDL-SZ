/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The types of OHAudio that SDL uses. SDL loads the functions at runtime, SDL_ohaudiofuncs.h has them. */
#ifndef fake_native_audiostreambuilder_h_
#define fake_native_audiostreambuilder_h_

#include <stdint.h>

typedef struct OH_AudioStreamBuilderStruct OH_AudioStreamBuilder;
typedef struct OH_AudioRendererStruct OH_AudioRenderer;
typedef struct OH_AudioCapturerStruct OH_AudioCapturer;

typedef enum
{
    AUDIOSTREAM_SUCCESS,
    AUDIOSTREAM_ERROR_INVALID_PARAM,
    AUDIOSTREAM_ERROR_ILLEGAL_STATE,
    AUDIOSTREAM_ERROR_SYSTEM,
    AUDIOSTREAM_ERROR_UNSUPPORTED_FORMAT
} OH_AudioStream_Result;

typedef enum
{
    AUDIOSTREAM_TYPE_RENDERER = 1,
    AUDIOSTREAM_TYPE_CAPTURER = 2
} OH_AudioStream_Type;

typedef enum
{
    AUDIOSTREAM_SAMPLE_U8,
    AUDIOSTREAM_SAMPLE_S16LE,
    AUDIOSTREAM_SAMPLE_S24LE,
    AUDIOSTREAM_SAMPLE_S32LE,
    AUDIOSTREAM_SAMPLE_F32LE
} OH_AudioStream_SampleFormat;

typedef enum
{
    AUDIOSTREAM_LATENCY_MODE_NORMAL,
    AUDIOSTREAM_LATENCY_MODE_FAST
} OH_AudioStream_LatencyMode;

typedef enum
{
    AUDIOSTREAM_USAGE_VOICE_COMMUNICATION,
    AUDIOSTREAM_USAGE_MOVIE,
    AUDIOSTREAM_USAGE_GAME
} OH_AudioStream_Usage;

typedef enum
{
    AUDIOSTREAM_SOURCE_TYPE_CAMCORDER
} OH_AudioStream_SourceType;

typedef enum
{
    AUDIO_DATA_CALLBACK_RESULT_INVALID = -1,
    AUDIO_DATA_CALLBACK_RESULT_VALID = 0
} OH_AudioData_Callback_Result;

typedef enum
{
    CH_LAYOUT_MONO,
    CH_LAYOUT_STEREO,
    CH_LAYOUT_2POINT1,
    CH_LAYOUT_QUAD,
    CH_LAYOUT_4POINT1,
    CH_LAYOUT_5POINT1_BACK,
    CH_LAYOUT_6POINT1,
    CH_LAYOUT_7POINT1
} OH_AudioChannelLayout;

typedef OH_AudioData_Callback_Result (*OH_AudioRenderer_OnWriteDataCallback)(OH_AudioRenderer *renderer, void *userData, void *audioData, int32_t audioDataSize);
typedef void (*OH_AudioRenderer_OnErrorCallback)(OH_AudioRenderer *renderer, void *userData, OH_AudioStream_Result error);
typedef void (*OH_AudioCapturer_OnReadDataCallback)(OH_AudioCapturer *capturer, void *userData, void *audioData, int32_t audioDataSize);
typedef void (*OH_AudioCapturer_OnErrorCallback)(OH_AudioCapturer *capturer, void *userData, OH_AudioStream_Result error);

#endif /* fake_native_audiostreambuilder_h_ */
