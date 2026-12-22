/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The C part of the Web Audio driver, which takes the place of the dummy driver */

#include "SDL_internal.h"

#include "audio/emscripten/SDL_emscriptenaudio.c"

#include <stdarg.h>

#include "../regression.h"

static int sample_rate = 48000;
static int processor_size;

int fake_em_asm(const char *code, ...)
{
    if (SDL_strstr(code, "return Module['SDL3'].audioContext.sampleRate;")) {
        return sample_rate;
    }
    if (SDL_strstr(code, "createScriptProcessor")) {
        va_list ap;
        va_start(ap, code);
        (void)va_arg(ap, int); /* the number of channels */
        processor_size = va_arg(ap, int);
        va_end(ap);
    }
    return 1; /* Everything is available */
}

static void check_buffer_size(const char *hint, int expected)
{
    static const SDL_AudioDeviceID defaults[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    int i;

    printf("hint %s at %d Hz\n", hint ? hint : "not set", sample_rate);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, hint, SDL_HINT_OVERRIDE);
    for (i = 0; i < (int)SDL_arraysize(defaults); ++i) {
        SDL_AudioDeviceID device;
        SDL_AudioSpec spec;
        int sample_frames = 0;

        processor_size = 0;
        device = SDL_OpenAudioDevice(defaults[i], NULL);
        CHECK(device != 0);
        CHECK_INT(processor_size, expected);
        CHECK(SDL_GetAudioDeviceFormat(device, &spec, &sample_frames));
        CHECK_INT(sample_frames, expected);
        SDL_CloseAudioDevice(device);
    }
}

/* createScriptProcessor() throws an exception unless the size is a power of two from 256 to 16384.
 * The driver doubles the size that was asked for.
 */
static void sample_frames_hint(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "emscripten", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));

    check_buffer_size(NULL, 2048);
    check_buffer_size("128", 256);
    check_buffer_size("512", 1024);
    check_buffer_size("1024", 2048);
    check_buffer_size("8192", 16384);

    check_buffer_size("441", 1024);
    check_buffer_size("480", 1024);
    check_buffer_size("513", 2048);
    check_buffer_size("1000", 2048);

    check_buffer_size("1", 256);
    check_buffer_size("64", 256);
    check_buffer_size("8193", 16384);
    check_buffer_size("16384", 16384);
    check_buffer_size("2147483647", 16384);

    sample_rate = 192000;
    check_buffer_size(NULL, 8192);

    SDL_Quit();
    SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
    SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
}

static const RegressionCase cases[] = {
    { "sample_frames_hint", sample_frames_hint },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
