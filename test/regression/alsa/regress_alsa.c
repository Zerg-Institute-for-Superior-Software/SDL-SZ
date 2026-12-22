/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the ALSA driver with the audio subsystem on top, against the library in fakealsa.c.
   SDL_audio.c is included to get it into the list of drivers, whatever the library was built with. */

#include "SDL_internal.h"

#undef SDL_AUDIO_DRIVER_ALSA
#undef SDL_AUDIO_DRIVER_ALSA_DYNAMIC
#define SDL_AUDIO_DRIVER_ALSA 1

/* Nothing looks for new sound cards except the tests, see ScanCards(). */
#undef HAVE_LIBUDEV_H
#define SDL_ALSA_HOTPLUG_THREAD 0

#include "audio/SDL_audio.c"
#include "audio/alsa/SDL_alsa_audio.c"

#include "../testautomation_memory.h"
#include "checkedmemory.h"
#include "fakealsa.h"
#include "regression.h"

/* Waits for something that the audio thread does. Usually this takes a few milliseconds. */
#define WAIT_FOR(cond)                                          \
    do {                                                        \
        int wait_i;                                             \
        for (wait_i = 0; wait_i < 1000 && !(cond); wait_i++) {  \
            SDL_PumpEvents();                                   \
            SDL_Delay(5);                                       \
        }                                                       \
    } while (0)

/* A system with a sound card that can play and record in stereo */
static void SetupCards(void)
{
    static const FakeALSACard card = { "PCH", "Built-in", 1, 1, 1 };

    fakealsa.cards[0] = card;
    fakealsa.channel_counts = 1 << 2;
}

static void InitAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "alsa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO | SDL_INIT_EVENTS));
}

static void QuitAudio(void)
{
    SDL_Quit();
    CHECK_INT(fakealsa.num_open_pcms, 0);
    CHECK_INT(fakealsa.num_open_ctls, 0);
    CHECK_INT(fakealsa.num_chmap_queries, 0);
    CHECK_INT(fakealsa.num_errors, 0);
    CHECK_INT(checked_memory.num_double_frees, 0);
    CHECK_INT(checked_memory.num_overflows, 0);
    CHECK_INT(GetNumCheckedBlocks(), 0);
}

static void PlugInHeadset(void)
{
    static const FakeALSACard card = { "Headset", "USB Headset", 1, 1, 1 };

    fakealsa.cards[1] = card;
}

/* This is what the driver does when udev reports a change. */
static void ScanCards(void)
{
    ALSA_HotplugIteration(NULL, NULL);
    SDL_PumpEvents();
}

/* Finds the devices of a sound card. Returns how many there are, and the id of the last one. */
static int FindDevices(bool recording, const char *card_name, SDL_AudioDeviceID *devid)
{
    SDL_AudioDeviceID *devices = recording ? SDL_GetAudioRecordingDevices(NULL) : SDL_GetAudioPlaybackDevices(NULL);
    int result = 0;
    int i;

    for (i = 0; devices && devices[i]; i++) {
        const char *name = SDL_GetAudioDeviceName(devices[i]);
        if (name && SDL_strncmp(name, card_name, SDL_strlen(card_name)) == 0) {
            result++;
            if (devid) {
                *devid = devices[i];
            }
        }
    }
    SDL_free(devices);
    return result;
}

static int CountRemovedEvents(SDL_AudioDeviceID devid)
{
    SDL_Event events[32];
    const int num_events = SDL_PeepEvents(events, SDL_arraysize(events), SDL_PEEKEVENT, SDL_EVENT_AUDIO_DEVICE_REMOVED, SDL_EVENT_AUDIO_DEVICE_REMOVED);
    int result = 0;
    int i;

    for (i = 0; i < num_events; i++) {
        if (events[i].adevice.which == devid) {
            result++;
        }
    }
    return result;
}

static SDL_AudioStream *BindStream(SDL_AudioDeviceID devid, int channels)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, channels, 48000 };
    SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);

    REQUIRE(stream != NULL);
    REQUIRE(SDL_BindAudioStream(devid, stream));
    return stream;
}

/* Plays a buffer full of copies of one frame, and gets that frame as it arrives at the hardware. */
static bool PlayFrame(SDL_AudioDeviceID devid, SDL_AudioStream *stream, const float *frame, int channels, float *played)
{
    SDL_AudioSpec spec;
    int sample_frames, i;

    REQUIRE(SDL_GetAudioDeviceFormat(devid, &spec, &sample_frames));
    FakeALSA_GetPlayedFrame(played, true);
    for (i = 0; i < sample_frames; i++) {
        REQUIRE(SDL_PutAudioStreamData(stream, frame, channels * (int)sizeof(float)));
    }
    WAIT_FOR(FakeALSA_GetPlayedFrame(played, false));
    return FakeALSA_GetPlayedFrame(played, false);
}

/* The same for recording: `recorded` is the frame that the app gets if the hardware records `frame`. */
static bool RecordFrame(SDL_AudioDeviceID devid, SDL_AudioStream *stream, const float *frame, int channels, float *recorded)
{
    const int frame_size = channels * (int)sizeof(float);
    SDL_AudioSpec spec;
    int sample_frames, i;
    float *data;

    REQUIRE(SDL_GetAudioDeviceFormat(devid, &spec, &sample_frames));
    REQUIRE(spec.channels == channels);
    data = (float *)malloc(sample_frames * frame_size);
    REQUIRE(data != NULL);
    for (i = 0; i < sample_frames; i++) {
        memcpy(data + i * channels, frame, frame_size);
    }

    WAIT_FOR(FakeALSA_GetState() == SND_PCM_STATE_RUNNING);
    if (!FakeALSA_Record(data, sample_frames)) {
        free(data);
        return false; /* it isn't running */
    }
    free(data);
    WAIT_FOR(SDL_GetAudioStreamAvailable(stream) >= sample_frames * frame_size);
    CHECK_INT(SDL_GetAudioStreamAvailable(stream), sample_frames * frame_size);
    if (SDL_GetAudioStreamData(stream, recorded, frame_size) != frame_size) {
        return false;
    }
    SDL_ClearAudioStream(stream);
    return true;
}

static bool FramesEqual(const float *a, const float *b, int channels)
{
    int i;

    for (i = 0; i < channels; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

static void suspend(void)
{
    static const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 48000 };
    static const float frame[2] = { 0.25f, -0.5f };
    int i;

    SetupCards();
    InitAudio();

    /* The driver may be able to continue on its own. It is the same as with an overrun if it can't. */
    for (i = 0; i < 3; i++) {
        float result[FAKEALSA_MAX_CHANNELS] = { 0.0f };
        SDL_AudioDeviceID devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        SDL_AudioStream *stream;

        REQUIRE(devid != 0);
        stream = BindStream(devid, 2);
        REQUIRE(RecordFrame(devid, stream, frame, 2, result));
        CHECK(FramesEqual(result, frame, 2));

        printf("recording, %s\n", (i == 0) ? "overrun" : (i == 1) ? "suspend with resume" : "suspend without resume");
        fakealsa.can_resume = (i == 1);
        if (i == 0) {
            FakeALSA_Overrun();
        } else {
            FakeALSA_Suspend();
        }
        SDL_zeroa(result);
        CHECK(RecordFrame(devid, stream, frame, 2, result));
        CHECK(FramesEqual(result, frame, 2));

        SDL_DestroyAudioStream(stream);
        SDL_CloseAudioDevice(devid);
    }

    /* Playback starts again when there is something to play. */
    for (i = 0; i < 2; i++) {
        float result[FAKEALSA_MAX_CHANNELS] = { 0.0f };
        SDL_AudioDeviceID devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        SDL_AudioStream *stream;

        REQUIRE(devid != 0);
        stream = BindStream(devid, 2);
        REQUIRE(PlayFrame(devid, stream, frame, 2, result));
        CHECK(FramesEqual(result, frame, 2));

        printf("playback, suspend %s resume\n", i ? "with" : "without");
        fakealsa.can_resume = (i == 1);
        FakeALSA_Suspend();
        SDL_zeroa(result);
        CHECK(PlayFrame(devid, stream, frame, 2, result));
        CHECK(FramesEqual(result, frame, 2));

        SDL_DestroyAudioStream(stream);
        SDL_CloseAudioDevice(devid);
    }

    QuitAudio();
}

static void card_unplugged_during_scan(void)
{
    static const struct {
        FakeALSACall failing_call;
        int num_calls_until_failure;
    } tests[] = {
        { FAKEALSA_CARD_INFO, 0 },
        { FAKEALSA_PCM_NEXT_DEVICE, 0 },
        { FAKEALSA_PCM_INFO, 0 }, /* playback */
        { FAKEALSA_PCM_INFO, 1 }, /* recording */
        { FAKEALSA_PCM_NEXT_DEVICE, 1 }
    };
    static const FakeALSACard monitor_card = { "HDMI", "Monitor", 1, 1, 0 };
    static const float frame[2] = { 0.25f, -0.5f };
    SDL_AudioDeviceID playback = 0;
    SDL_AudioDeviceID recording = 0;
    SDL_AudioDeviceID monitor = 0;
    SDL_AudioDeviceID logical;
    SDL_AudioStream *stream;
    int i;

    /* The headset will be between these two. */
    SetupCards();
    fakealsa.cards[2] = monitor_card;
    InitAudio();
    REQUIRE(FindDevices(false, "Built-in", &playback) == 1);
    REQUIRE(FindDevices(true, "Built-in", &recording) == 1);
    REQUIRE(FindDevices(false, "Monitor", &monitor) == 1);
    logical = SDL_OpenAudioDevice(playback, NULL);
    REQUIRE(logical != 0);
    stream = BindStream(logical, 2);

    for (i = 0; i < SDL_arraysize(tests); i++) {
        SDL_AudioDeviceID usb_playback = 0;
        SDL_AudioDeviceID usb_recording = 0;
        float played[FAKEALSA_MAX_CHANNELS] = { 0.0f };

        printf("test %d\n", i);
        PlugInHeadset();
        ScanCards();
        REQUIRE(FindDevices(false, "USB Headset", &usb_playback) == 1);
        REQUIRE(FindDevices(true, "USB Headset", &usb_recording) == 1);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        fakealsa.failing_card = 1;
        fakealsa.failing_call = tests[i].failing_call;
        fakealsa.num_calls_until_failure = tests[i].num_calls_until_failure;
        ScanCards();
        REQUIRE(fakealsa.failing_call == FAKEALSA_NONE);
        CHECK_INT(fakealsa.num_open_ctls, 0);

        /* The kernel reports each part of the card, so there is another scan. */
        ScanCards();
        CHECK_INT(FindDevices(false, "USB Headset", NULL), 0);
        CHECK_INT(FindDevices(true, "USB Headset", NULL), 0);
        CHECK_INT(CountRemovedEvents(usb_playback), 1);
        CHECK_INT(CountRemovedEvents(usb_recording), 1);

        /* The other cards are still the same, and still play. */
        CHECK_INT(CountRemovedEvents(playback), 0);
        CHECK_INT(CountRemovedEvents(recording), 0);
        CHECK_INT(CountRemovedEvents(monitor), 0);
        REQUIRE(CountRemovedEvents(logical) == 0);
        CHECK_INT(FindDevices(false, "Built-in", NULL), 1);
        CHECK_INT(FindDevices(true, "Built-in", NULL), 1);
        CHECK_INT(FindDevices(false, "Monitor", NULL), 1);
        CHECK(PlayFrame(logical, stream, frame, 2, played));
        CHECK(FramesEqual(played, frame, 2));
    }

    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(logical);
    QuitAudio();
}

static void card_list_fails(void)
{
    SetupCards();
    InitAudio();

    /* There is nothing left to close for the cards that were scanned before. */
    fakealsa.failing_call = FAKEALSA_CARD_NEXT;
    ScanCards();
    REQUIRE(fakealsa.failing_call == FAKEALSA_NONE);
    CHECK_INT(fakealsa.num_open_ctls, 0);
    CHECK_INT(fakealsa.num_errors, 0);

    ScanCards();
    CHECK_INT(FindDevices(false, "Built-in", NULL), 1);
    CHECK_INT(FindDevices(true, "Built-in", NULL), 1);
    QuitAudio();
}

static void scan_without_memory(void)
{
    bool failed = true;
    int i;

    SetupCards();
    InitAudio();

    /* Every allocation of the scan that finds the headset fails once. The next scan makes up for it. */
    for (i = 0; failed; i++) {
        PlugInHeadset();
        FailAllocation(i);
        ScanCards();
        failed = RestoreAllocations();
        CHECK_INT(fakealsa.num_open_ctls, 0);

        ScanCards();
        CHECK_INT(FindDevices(false, "USB Headset", NULL), 1);
        CHECK_INT(FindDevices(true, "USB Headset", NULL), 1);
        CHECK_INT(FindDevices(false, "Built-in", NULL), 1);
        CHECK_INT(FindDevices(true, "Built-in", NULL), 1);

        FakeALSA_Unplug(1);
        ScanCards();
        CHECK_INT(FindDevices(false, "USB Headset", NULL), 0);
        CHECK_INT(FindDevices(true, "USB Headset", NULL), 0);
    }
    CHECK(i > 1);
    QuitAudio();
}

static void replug_while_open(void)
{
    SDL_AudioDeviceID logical[10];
    int i;

    SetupCards();
    InitAudio();

    /* The app doesn't close the lost devices, so SDL has to keep them. The devices for the next time are new
       ones, and must not be mistaken for the old ones, even if they get memory that was used for those. */
    for (i = 0; i < SDL_arraysize(logical); i++) {
        SDL_AudioDeviceID playback = 0;
        SDL_AudioDeviceID recording = 0;

        PlugInHeadset();
        ScanCards();
        REQUIRE(FindDevices(false, "USB Headset", &playback) == 1);
        REQUIRE(FindDevices(true, "USB Headset", &recording) == 1);
        logical[i] = SDL_OpenAudioDevice(playback, NULL);
        REQUIRE(logical[i] != 0);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        FakeALSA_Unplug(1);
        ScanCards();
        CHECK_INT(FindDevices(false, "USB Headset", NULL), 0);
        CHECK_INT(FindDevices(true, "USB Headset", NULL), 0);
        CHECK_INT(CountRemovedEvents(playback), 1);
        CHECK_INT(CountRemovedEvents(recording), 1);
        CHECK_INT(CountRemovedEvents(logical[i]), 1);
    }

    for (i = 0; i < SDL_arraysize(logical); i++) {
        SDL_CloseAudioDevice(logical[i]);
    }
    CHECK_INT(FindDevices(false, "Built-in", NULL), 1);
    CHECK_INT(FindDevices(true, "Built-in", NULL), 1);
    QuitAudio();
}

/* A device that can play several streams at once is still one device. */
static void subdevices(void)
{
    static const FakeALSACard mixer = { "Mixer", "Hardware Mixer", 2, 8, 2 };
    static const FakeALSACard microphone = { "Mic", "USB Microphone", 1, 0, 1 };
    SDL_AudioDeviceID playback[2] = { 0, 0 };
    int i;

    SetupCards();
    fakealsa.cards[1] = mixer;
    fakealsa.cards[2] = microphone;
    InitAudio();

    for (i = 0; i < 3; i++) {
        CHECK_INT(FindDevices(false, "Hardware Mixer:PCM 0", &playback[0]), 1);
        CHECK_INT(FindDevices(false, "Hardware Mixer:PCM 1", &playback[1]), 1);
        CHECK_INT(FindDevices(true, "Hardware Mixer:PCM 0", NULL), 1);
        CHECK_INT(FindDevices(true, "Hardware Mixer:PCM 1", NULL), 1);
        CHECK_INT(FindDevices(false, "Built-in", NULL), 1);
        CHECK_INT(FindDevices(true, "Built-in", NULL), 1);
        CHECK_INT(FindDevices(false, "USB Microphone", NULL), 0);
        CHECK_INT(FindDevices(true, "USB Microphone", NULL), 1);
        ScanCards();
    }

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    FakeALSA_Unplug(1);
    ScanCards();
    CHECK_INT(FindDevices(false, "Hardware Mixer", NULL), 0);
    CHECK_INT(FindDevices(true, "Hardware Mixer", NULL), 0);
    CHECK_INT(CountRemovedEvents(playback[0]), 1);
    CHECK_INT(CountRemovedEvents(playback[1]), 1);
    QuitAudio();
}

/* Opens a device and returns how many channels it has, or 0 if it doesn't work. */
static int GetOpenedChannels(SDL_AudioDeviceID devid, int channels)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, channels, 48000 };
    SDL_AudioDeviceID logical;
    SDL_AudioSpec opened_spec;

    SDL_zero(opened_spec);
    SDL_ClearError();
    logical = SDL_OpenAudioDevice(devid, &spec);
    if (logical) {
        CHECK(SDL_GetAudioDeviceFormat(logical, &opened_spec, NULL));
        SDL_CloseAudioDevice(logical);
    } else {
        CHECK(*SDL_GetError() != '\0');
    }
    CHECK_INT(fakealsa.num_open_pcms, 0);
    return opened_spec.channels;
}

static void unsupported_channel_count(void)
{
    SetupCards();
    InitAudio();

    /* This is near to 10, but SDL can only use the other one. */
    fakealsa.channel_counts = (1 << 2) | (1 << 10);
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 8), 2);
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, 8), 2);
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 2), 2);

    fakealsa.channel_counts = 1 << 10;
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 8), 0);
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 2), 0);

    fakealsa.channel_counts = 1 << 8;
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 2), 8);

    QuitAudio();
}

static void unsupported_channel_map(void)
{
    static const FakeALSAChannelMap stereo = { SND_CHMAP_TYPE_FIXED, 2, { SND_CHMAP_FL, SND_CHMAP_FR } };
    static const enum snd_pcm_chmap_type types[] = { SND_CHMAP_TYPE_FIXED, SND_CHMAP_TYPE_PAIRED, SND_CHMAP_TYPE_VAR };
    FakeALSAChannelMap map = { SND_CHMAP_TYPE_FIXED, 10, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RL, SND_CHMAP_RR,
                                                           SND_CHMAP_FLC, SND_CHMAP_FRC, SND_CHMAP_RC, SND_CHMAP_SL } };
    int i;

    SetupCards();
    InitAudio();

    for (i = 0; i < SDL_arraysize(types); i++) {
        map.type = types[i];
        fakealsa.channel_maps[0] = &map;

        fakealsa.channel_counts = 1 << 10;
        CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 2), 0);

        fakealsa.channel_counts = (1 << 2) | (1 << 10);
        fakealsa.channel_maps[1] = &stereo;
        CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 8), 2);
        fakealsa.channel_maps[1] = NULL;
    }

    QuitAudio();
}

static void channel_map_order(void)
{
    /* The order that SDL uses for 5.1 (the first 6) and 7.1 */
    static const unsigned int sdl_order[8] = { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_SL, SND_CHMAP_SR };
    static const float sdl_frame[8] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, -0.125f };
    static const FakeALSAChannelMap maps[] = {
        { SND_CHMAP_TYPE_FIXED, 8, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_SL, SND_CHMAP_SR } },
        /* This is SDL's order again if it is applied twice, so it's the same in both directions. */
        { SND_CHMAP_TYPE_FIXED, 6, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC, SND_CHMAP_LFE } },
        /* These aren't. */
        { SND_CHMAP_TYPE_FIXED, 8, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_SL, SND_CHMAP_SR, SND_CHMAP_FC, SND_CHMAP_LFE } },
        { SND_CHMAP_TYPE_PAIRED, 6, { SND_CHMAP_FC, SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_LFE } },
        /* SDL has no channel for the third speaker, and the driver doesn't know where the fourth one is. */
        { SND_CHMAP_TYPE_FIXED, 6, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RC, SND_CHMAP_UNKNOWN, SND_CHMAP_FC, SND_CHMAP_LFE } }
    };
    int i, j, k;

    SetupCards();
    InitAudio();

    for (i = 0; i < SDL_arraysize(maps); i++) {
        const int channels = (int)maps[i].channels;
        const SDL_AudioSpec spec = { SDL_AUDIO_F32, channels, 48000 };
        float alsa_frame[FAKEALSA_MAX_CHANNELS] = { 0.0f };
        float result[FAKEALSA_MAX_CHANNELS];
        SDL_AudioDeviceID devid;
        SDL_AudioStream *stream;

        for (j = 0; j < channels; j++) {
            for (k = 0; k < channels; k++) {
                if (maps[i].pos[j] == sdl_order[k]) {
                    alsa_frame[j] = sdl_frame[k];
                }
            }
        }
        fakealsa.channel_counts = 1 << channels;
        fakealsa.channel_maps[0] = &maps[i];

        printf("map %d, playback\n", i);
        devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        REQUIRE(devid != 0);
        stream = BindStream(devid, channels);
        SDL_zeroa(result);
        CHECK(PlayFrame(devid, stream, sdl_frame, channels, result));
        for (j = 0; j < channels; j++) {
            if (maps[i].pos[j] != SND_CHMAP_UNKNOWN) {
                CHECK(result[j] == alsa_frame[j]);
            }
        }
        SDL_DestroyAudioStream(stream);
        SDL_CloseAudioDevice(devid);

        printf("map %d, recording\n", i);
        devid = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        REQUIRE(devid != 0);
        stream = BindStream(devid, channels);
        SDL_zeroa(result);
        CHECK(RecordFrame(devid, stream, alsa_frame, channels, result));
        for (j = 0; j < channels; j++) {
            for (k = 0; k < channels; k++) {
                if (maps[i].pos[j] == sdl_order[k]) {
                    CHECK(result[k] == sdl_frame[k]);
                }
            }
        }
        SDL_DestroyAudioStream(stream);
        SDL_CloseAudioDevice(devid);
    }

    QuitAudio();
}

static void channel_map_rejected(void)
{
    static const FakeALSAChannelMap map = { SND_CHMAP_TYPE_VAR, 6, { SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC, SND_CHMAP_LFE } };

    SetupCards();
    fakealsa.channel_counts = 1 << 6;
    fakealsa.channel_maps[0] = &map;
    InitAudio();

    fakealsa.failing_call = FAKEALSA_SET_CHMAP;
    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 6), 0);
    REQUIRE(fakealsa.failing_call == FAKEALSA_NONE);
    CHECK_INT(fakealsa.num_chmap_queries, 0);

    CHECK_INT(GetOpenedChannels(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 6), 6);
    CHECK_INT(fakealsa.num_chmap_queries, 0);
    QuitAudio();
}

static SDL_AssertState SDLCALL AssertionFailed(const SDL_AssertData *data, void *userdata)
{
    printf("%s:%d: assertion failed: %s\n", data->filename, data->linenum, data->condition);
    fflush(stdout);
    ++regression_failures;
    return SDL_ASSERTION_IGNORE;
}

static const RegressionCase cases[] = {
    { "suspend", suspend },
    { "card_unplugged_during_scan", card_unplugged_during_scan },
    { "card_list_fails", card_list_fails },
    { "scan_without_memory", scan_without_memory },
    { "replug_while_open", replug_while_open },
    { "subdevices", subdevices },
    { "unsupported_channel_count", unsupported_channel_count },
    { "unsupported_channel_map", unsupported_channel_map },
    { "channel_map_order", channel_map_order },
    { "channel_map_rejected", channel_map_rejected },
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
