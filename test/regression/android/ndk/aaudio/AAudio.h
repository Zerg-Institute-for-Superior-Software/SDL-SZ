/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The types of the NDK's AAudio API that SDL uses. SDL loads the functions from libaaudio.so. */
#ifndef fake_aaudio_h_
#define fake_aaudio_h_

#include <stdint.h>
#include <time.h>

#define AAUDIO_UNSPECIFIED 0

typedef int32_t aaudio_result_t;
typedef int32_t aaudio_format_t;
typedef int32_t aaudio_direction_t;
typedef int32_t aaudio_performance_mode_t;
typedef int32_t aaudio_stream_state_t;
typedef int32_t aaudio_usage_t;
typedef int32_t aaudio_input_preset_t;
typedef int32_t aaudio_data_callback_result_t;

enum
{
    AAUDIO_OK = 0,
    AAUDIO_ERROR_DISCONNECTED = -899
};

enum
{
    AAUDIO_FORMAT_PCM_I16 = 1,
    AAUDIO_FORMAT_PCM_FLOAT = 2,
    AAUDIO_FORMAT_PCM_I32 = 4
};

enum
{
    AAUDIO_DIRECTION_OUTPUT = 0,
    AAUDIO_DIRECTION_INPUT = 1
};

enum
{
    AAUDIO_PERFORMANCE_MODE_LOW_LATENCY = 12
};

enum
{
    AAUDIO_USAGE_MEDIA = 1,
    AAUDIO_USAGE_VOICE_COMMUNICATION = 2,
    AAUDIO_USAGE_GAME = 14
};

enum
{
    AAUDIO_CALLBACK_RESULT_CONTINUE = 0
};

typedef struct AAudioStreamStruct AAudioStream;
typedef struct AAudioStreamBuilderStruct AAudioStreamBuilder;

typedef aaudio_data_callback_result_t (*AAudioStream_dataCallback)(AAudioStream *stream, void *userData, void *audioData, int32_t numFrames);
typedef void (*AAudioStream_errorCallback)(AAudioStream *stream, void *userData, aaudio_result_t error);

#endif /* fake_aaudio_h_ */
