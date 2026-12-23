/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Lets another thread run at the assertions of SDL_audiocvt.c, to see what
 * happens if the thread that uses a stream is interrupted there.
 */
#include "SDL_internal.h"

static void InterruptAtAssertion(void);

#undef SDL_assert
#define SDL_assert(condition) ((void)(InterruptAtAssertion(), (condition)))

#include "../../../src/audio/SDL_audiocvt.c"

#include "regression.h"

static SDL_AudioStream *interrupted_stream;
static SDL_AudioDeviceID device_to_close;

static int SDLCALL CloseDeviceThread(void *data)
{
    SDL_AudioStream *stream = (SDL_AudioStream *)data;

    /* Closing the device needs the lock of the stream. If the interrupted thread has it, it goes on first. */
    if (SDL_TryLockMutex(stream->lock)) {
        SDL_UnlockMutex(stream->lock);
        SDL_CloseAudioDevice(device_to_close);
    }
    return 0;
}

static void InterruptAtAssertion(void)
{
    if (interrupted_stream) {
        SDL_Thread *thread = SDL_CreateThread(CloseDeviceThread, "CloseDevice", interrupted_stream);
        REQUIRE(thread != NULL);
        interrupted_stream = NULL;
        SDL_WaitThread(thread, NULL);
    }
}

static void close_device_while_destroying(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioSpec device_spec;
    int i;

    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_AUDIO)) {
        SKIP("the dummy audio driver isn't available");
    }

    /* without and with another thread that closes the device */
    for (i = 0; i < 2; ++i) {
        SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        REQUIRE(stream != NULL);
        device_to_close = SDL_GetAudioStreamDevice(stream);
        REQUIRE(device_to_close != 0);
        CHECK(SDL_GetAudioDeviceFormat(device_to_close, &device_spec, NULL));

        interrupted_stream = (i == 1) ? stream : NULL;
        SDL_DestroyAudioStream(stream);
        CHECK(!SDL_GetAudioDeviceFormat(device_to_close, &device_spec, NULL));
    }

    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "close_device_while_destroying", close_device_while_destroying },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
