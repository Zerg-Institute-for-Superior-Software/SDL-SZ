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

#include "../testautomation_memory.h"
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

static void open_without_memory(void)
{
    static const SDL_AudioDeviceID devids[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    int i, j;

    SetupServer();
    InitAudio();

    for (i = 0; i < SDL_arraysize(devids); i++) {
        bool failed = true;

        for (j = 0; failed; j++) {
            SDL_AudioDeviceID devid;

            FailAllocation(j);
            devid = SDL_OpenAudioDevice(devids[i], NULL);
            failed = RestoreAllocations();
            if (devid) {
                CHECK_INT(FakeJack_Process(), 1);
                SDL_CloseAudioDevice(devid);
            } else {
                CHECK(failed);
            }
            CHECK_INT(fakejack.num_clients, 0);
            CHECK_INT(fakejack.num_ports, 0);
            CHECK_INT(fakejack.num_blocks, 0);
        }
        CHECK(j > 1);
    }

    SDL_Quit();
    CHECK_INT(GetNumCheckedBlocks(), 0);
    CHECK_INT(checked_memory.num_double_frees, 0);
    CHECK_INT(checked_memory.num_overflows, 0);
}

/* The data for a channel is a ramp of its own, with values that don't get rounded. */
static float GetSample(int channel, int frame)
{
    return (channel ? -1.0f : 1.0f) * (float)(frame + 1) / 65536.0f;
}

static SDL_AudioStream *BindStream(SDL_AudioDeviceID devid)
{
    static const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);

    REQUIRE(stream != NULL);
    REQUIRE(SDL_BindAudioStream(devid, stream));
    return stream;
}

static void PutRamp(SDL_AudioStream *stream, int num_frames)
{
    int i;

    for (i = 0; i < num_frames; i++) {
        const float frame[2] = { GetSample(0, i), GetSample(1, i) };
        REQUIRE(SDL_PutAudioStreamData(stream, frame, sizeof(frame)));
    }
}

/* Runs one cycle and returns how many frames of the ramp were played, starting with `first_frame`. */
static int PlayRamp(int first_frame)
{
    int i;

    SDL_zeroa(fakejack.played);
    REQUIRE(FakeJack_Process() == 1);
    for (i = 0; i < FAKEJACK_MAX_FRAMES; i++) {
        if (fakejack.played[0][i] != GetSample(0, first_frame + i) || fakejack.played[1][i] != GetSample(1, first_frame + i)) {
            break;
        }
    }
    return i;
}

/* Runs one cycle and returns how many frames of the ramp were recorded. */
static int RecordRamp(SDL_AudioStream *stream)
{
    float frame[2];
    int i;

    for (i = 0; i < FAKEJACK_MAX_FRAMES; i++) {
        fakejack.recorded[0][i] = GetSample(0, i);
        fakejack.recorded[1][i] = GetSample(1, i);
    }
    REQUIRE(FakeJack_Process() == 1);
    for (i = 0; SDL_GetAudioStreamData(stream, frame, sizeof(frame)) == sizeof(frame); i++) {
        if (frame[0] != GetSample(0, i) || frame[1] != GetSample(1, i)) {
            break;
        }
    }
    return i;
}

static void buffer_size_changes(void)
{
    static const jack_nframes_t sizes[] = { 128, 512, 64, 256, 1024 };
    SDL_AudioDeviceID devid;
    SDL_AudioStream *stream;
    int frame = 0;
    int i;

    SetupServer();
    InitAudio();

    devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    REQUIRE(devid != 0);
    stream = BindStream(devid);
    PutRamp(stream, 4096);
    for (i = 0; i < SDL_arraysize(sizes); i++) {
        FakeJack_SetBufferSize(sizes[i]);
        CHECK_INT(PlayRamp(frame), sizes[i]);
        frame += sizes[i];
        CHECK_INT(PlayRamp(frame), sizes[i]);
        frame += sizes[i];
    }
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(devid);
    CHECK_INT(checked_memory.num_overflows, 0);

    fakejack.buffer_size = sizes[0];
    devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL);
    REQUIRE(devid != 0);
    stream = BindStream(devid);
    for (i = 0; i < SDL_arraysize(sizes); i++) {
        FakeJack_SetBufferSize(sizes[i]);
        CHECK_INT(RecordRamp(stream), sizes[i]);
    }
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(devid);

    SDL_Quit();
    CHECK_INT(GetNumCheckedBlocks(), 0);
    CHECK_INT(checked_memory.num_overflows, 0);
}

static int GetNumPlaybackDevices(void)
{
    int count = 0;

    SDL_free(SDL_GetAudioPlaybackDevices(&count));
    return count;
}

static void buffer_size_changes_without_memory(void)
{
    bool failed = true;
    int num_lost = 0;
    int i;

    /* Every allocation for the new size fails once. Then the device either still works, or SDL gives it up. */
    for (i = 0; failed; i++) {
        SDL_AudioDeviceID devid;

        SetupServer();
        InitAudio();
        devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(devid != 0);
        PutRamp(BindStream(devid), 1024);
        CHECK_INT(PlayRamp(0), 128);

        FailAllocation(i);
        FakeJack_SetBufferSize(512);
        failed = RestoreAllocations();

        if (GetNumPlaybackDevices() == 1) {
            CHECK_INT(PlayRamp(128), 512);
        } else {
            CHECK(failed);
            num_lost++;
            CHECK_INT(FakeJack_Process(), 1);
            CHECK_INT(GetNumPlaybackDevices(), 0);
        }
        SDL_CloseAudioDevice(devid);
        SDL_Quit();
        CHECK_INT(GetNumCheckedBlocks(), 0);
        CHECK_INT(checked_memory.num_overflows, 0);
        checked_memory.num_overflows = 0;
    }
    CHECK(num_lost > 0);
}

static SDL_AssertState SDLCALL AssertionFailed(const SDL_AssertData *data, void *userdata)
{
    printf("%s:%d: assertion failed: %s\n", data->filename, data->linenum, data->condition);
    fflush(stdout);
    ++regression_failures;
    return SDL_ASSERTION_IGNORE;
}

static const RegressionCase cases[] = {
    { "open_fails", open_fails },
    { "open_without_memory", open_without_memory },
    { "buffer_size_changes", buffer_size_changes },
    { "buffer_size_changes_without_memory", buffer_size_changes_without_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    if (!InstallCheckedMemory()) {
        return 1;
    }
    SDL_SetAssertionHandler(AssertionFailed, NULL);
    return RunRegressionCases(argc, argv, cases);
}
