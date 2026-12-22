/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the JACK driver with the audio subsystem on top, against the server in fakejack.c.
   SDL_audio.c is included to get it into the list of drivers, whatever the library was built with. */

#include "SDL_internal.h"

#undef SDL_AUDIO_DRIVER_JACK
#undef SDL_AUDIO_DRIVER_JACK_DYNAMIC
#define SDL_AUDIO_DRIVER_JACK 1

#include "audio/SDL_audio.c"
#include "audio/jack/SDL_jackaudio.c"

#include "checkedmemory.h"
#include "fakejack.h"
#include "regression.h"

/* A server with a stereo sound card */
static void SetupServer(void)
{
    fakejack.num_channels = 2;
    fakejack.buffer_size = 128;
}

static void InitAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "jack", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
}

/* Opens a device that is expected to fail, and checks that nothing is left of it. */
static void OpenBrokenDevice(SDL_AudioDeviceID devid)
{
    checked_memory.num_double_frees = 0;
    SDL_ClearError();
    CHECK(SDL_OpenAudioDevice(devid, NULL) == 0);
    CHECK(*SDL_GetError() != '\0');
    CHECK_INT(checked_memory.num_double_frees, 0);
    CHECK_INT(fakejack.num_clients, 0);
    CHECK_INT(fakejack.num_ports, 0);
    CHECK_INT(fakejack.num_blocks, 0);
}

static void open_fails(void)
{
    static const SDL_AudioDeviceID devids[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    int i, call;

    SetupServer();
    InitAudio();

    for (i = 0; i < SDL_arraysize(devids); i++) {
        SDL_AudioDeviceID devid;

        for (call = FAKEJACK_PORT_REGISTER; call <= FAKEJACK_CONNECT; call++) {
            printf("device %d, failing call %d\n", i, call);
            fakejack.failing_call = (FakeJackCall)call;
            OpenBrokenDevice(devids[i]);
        }
        fakejack.failing_call = FAKEJACK_NONE;

        printf("device %d, no audio ports\n", i);
        fakejack.has_midi = true;
        fakejack.num_channels = 0;
        OpenBrokenDevice(devids[i]);
        fakejack.num_channels = 2;

        /* The next one works. */
        devid = SDL_OpenAudioDevice(devids[i], NULL);
        CHECK(devid != 0);
        CHECK_INT(FakeJack_Process(), 1);
        SDL_CloseAudioDevice(devid);
        CHECK_INT(fakejack.num_clients, 0);
        CHECK_INT(fakejack.num_blocks, 0);
        fakejack.has_midi = false;
    }

    SDL_Quit();
    CHECK_INT(GetNumCheckedBlocks(), 0);
    CHECK_INT(checked_memory.num_double_frees, 0);
    CHECK_INT(checked_memory.num_overflows, 0);
}

static const RegressionCase cases[] = {
    { "open_fails", open_fails },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!InstallCheckedMemory()) {
        return 1;
    }
    return RunRegressionCases(argc, argv, cases);
}
