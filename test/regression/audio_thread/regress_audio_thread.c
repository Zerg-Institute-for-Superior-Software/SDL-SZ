/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the code of the audio device threads step by step on a fake backend, so
 * the tests know the data that the hardware delivers and see what it receives.
 * SDL_AUDIO_DRIVER_PRIVATE makes SDL_audio.c use PRIVATEAUDIO_bootstrap, which
 * is defined here.
 */
#include "../../../src/audio/SDL_audio.c"

#include "regression.h"

#define MAX_FRAMES 4096
#define GUARD_SIZE 65536
#define GUARD_BYTE 0xA5

struct SDL_PrivateAudioData
{
    Uint8 *buffer;  /* what the hardware plays, followed by GUARD_SIZE bytes that nothing may touch */
};

static SDL_AudioDevice *playback_devices[2];
static SDL_AudioDevice *recording_devices[2];

static int num_open_devices;
static int hardware_channels;  /* if not zero, the hardware can't do anything else */
static int hardware_sample_frames;  /* if not zero, OpenDevice reports this as a format change, like WASAPI */
static const int *hardware_map;  /* which of SDL's channels each channel of the hardware is, NULL if they are the same */

/* The hardware records the same buffer every time, with a different value in every channel */
static int RecordedSample(int frame, int channel)
{
    return (channel + 1) * 2000 + (frame % 500) * 4;
}

static bool FAKE_OpenDevice(SDL_AudioDevice *device)
{
    device->hidden = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*device->hidden));
    REQUIRE(device->hidden != NULL);
    num_open_devices++;
    if (hardware_channels) {
        device->spec.channels = hardware_channels;
        SDL_UpdatedAudioDeviceFormat(device);
    }
    if (hardware_sample_frames) {
        const SDL_AudioSpec spec = device->spec;
        REQUIRE(SDL_AudioDeviceFormatChangedAlreadyLocked(device, &spec, hardware_sample_frames));
    }
    SDL_free(device->chmap);
    device->chmap = SDL_ChannelMapDup(hardware_map, device->spec.channels);
    if (!device->recording) {
        device->hidden->buffer = (Uint8 *)SDL_malloc(device->buffer_size + GUARD_SIZE);
        REQUIRE(device->hidden->buffer != NULL);
        SDL_memset(device->hidden->buffer + device->buffer_size, GUARD_BYTE, GUARD_SIZE);
    }
    return true;
}

static void FAKE_CloseDevice(SDL_AudioDevice *device)
{
    if (device->hidden) {
        SDL_free(device->hidden->buffer);
        SDL_free(device->hidden);
        device->hidden = NULL;
        num_open_devices--;
    }
}

static Uint8 *FAKE_GetDeviceBuf(SDL_AudioDevice *device, int *buffer_size)
{
    return device->hidden->buffer;
}

static int FAKE_RecordDevice(SDL_AudioDevice *device, void *buffer, int buflen)
{
    const int channels = device->spec.channels;
    const int frames = buflen / SDL_AUDIO_FRAMESIZE(device->spec);
    int i, ch;

    for (i = 0; i < frames; i++) {
        for (ch = 0; ch < channels; ch++) {
            const int sample = RecordedSample(i, ch);
            if (device->spec.format == SDL_AUDIO_F32) {
                ((float *)buffer)[i * channels + ch] = sample / 32768.0f;
            } else {
                REQUIRE(device->spec.format == SDL_AUDIO_S16);
                ((Sint16 *)buffer)[i * channels + ch] = (Sint16)sample;
            }
        }
    }
    return buflen;
}

static void FAKE_DetectDevices(SDL_AudioDevice **default_playback, SDL_AudioDevice **default_recording)
{
    playback_devices[0] = SDL_AddAudioDevice(false, "Speakers", NULL, NULL, NULL, &playback_devices[0]);
    playback_devices[1] = SDL_AddAudioDevice(false, "Headphones", NULL, NULL, NULL, &playback_devices[1]);
    *default_playback = playback_devices[0];
    recording_devices[0] = SDL_AddAudioDevice(true, "Microphone", NULL, NULL, NULL, &recording_devices[0]);
    recording_devices[1] = SDL_AddAudioDevice(true, "Headset", NULL, NULL, NULL, &recording_devices[1]);
    *default_recording = recording_devices[0];
}

static bool FAKE_Init(SDL_AudioDriverImpl *impl)
{
    impl->DetectDevices = FAKE_DetectDevices;
    impl->OpenDevice = FAKE_OpenDevice;
    impl->CloseDevice = FAKE_CloseDevice;
    impl->GetDeviceBuf = FAKE_GetDeviceBuf;
    impl->RecordDevice = FAKE_RecordDevice;
    impl->ProvidesOwnCallbackThread = true;  /* the tests call the thread functions */
    impl->HasRecordingSupport = true;
    return true;
}

AudioBootStrap PRIVATEAUDIO_bootstrap = {
    "private", "Fake backend for regression tests", FAKE_Init, false, false
};

static void StartAudio(void)
{
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "private", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
}

/* Checks that the stream got one buffer from the hardware, and nothing else. `sources` has the channel of
   the hardware for each channel of the stream, or -1 for silence. */
static void CheckRecordingChannels(SDL_AudioStream *stream, const int *sources, int channels, float gain)
{
    static Sint16 data[MAX_FRAMES * SDL_MAX_CHANNELMAP_CHANNELS];
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, channels, 48000 };
    SDL_AudioSpec device_spec;
    int frames, len, i, ch;

    REQUIRE(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &device_spec, &frames));
    REQUIRE(frames > 0 && frames <= MAX_FRAMES);
    REQUIRE(SDL_SetAudioStreamFormat(stream, NULL, &spec));

    len = SDL_GetAudioStreamData(stream, data, sizeof(data));
    CHECK_INT(len, frames * SDL_AUDIO_FRAMESIZE(spec));
    for (i = 0; i < len / (int)SDL_AUDIO_FRAMESIZE(spec); i++) {
        for (ch = 0; ch < channels; ch++) {
            const int expected = (sources[ch] < 0) ? 0 : (int)(RecordedSample(i, sources[ch]) * gain);
            if (data[i * channels + ch] != expected) {
                printf("first difference in frame %d, channel %d\n", i, ch);
                CHECK_INT(data[i * channels + ch], expected);
                return;
            }
        }
    }
}

static void CheckRecording(SDL_AudioStream *stream, int channels, float gain)
{
    static const int sources[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    CheckRecordingChannels(stream, sources, channels, gain);
}

/* The sample that the hardware plays, as S16 */
static int PlayedSample(const SDL_AudioDevice *device, int index)
{
    if (device->spec.format == SDL_AUDIO_F32) {
        return (int)SDL_lroundf(((const float *)device->hidden->buffer)[index] * 32768.0f);
    }
    REQUIRE(device->spec.format == SDL_AUDIO_S16);
    return ((const Sint16 *)device->hidden->buffer)[index];
}

/* Checks that the hardware plays the same stereo frame during the whole buffer */
static void CheckPlayback(SDL_AudioDevice *device, int left, int right)
{
    int i;

    CHECK_INT(device->spec.channels, 2);
    for (i = 0; i < device->sample_frames; i++) {
        if (PlayedSample(device, i * 2) != left || PlayedSample(device, i * 2 + 1) != right) {
            printf("first difference in frame %d\n", i);
            CHECK_INT(PlayedSample(device, i * 2), left);
            CHECK_INT(PlayedSample(device, i * 2 + 1), right);
            break;
        }
    }
    for (i = 0; i < GUARD_SIZE; i++) {
        if (device->hidden->buffer[device->buffer_size + i] != GUARD_BYTE) {
            printf("byte %d after the end of the device buffer was overwritten\n", i);
            CHECK(!"buffer overflow");
            SDL_memset(device->hidden->buffer + device->buffer_size, GUARD_BYTE, GUARD_SIZE);
            break;
        }
    }
}

/* A sound that repeats one S16 stereo frame. It can run a function when the audio thread asks for data. */
typedef struct Sound
{
    Sint16 frame[2];
    SDL_AudioStream *stream;
    void (*on_next_request)(void);
} Sound;

static void SDLCALL FeedSound(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    Sound *sound = (Sound *)userdata;
    void (*callback)(void) = sound->on_next_request;

    if (callback) {
        sound->on_next_request = NULL;
        callback();
    }
    for (; additional_amount > 0; additional_amount -= sizeof(sound->frame)) {
        CHECK(SDL_PutAudioStreamData(stream, sound->frame, sizeof(sound->frame)));
    }
}

static void CreateSound(Sound *sound)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };

    sound->stream = SDL_CreateAudioStream(&spec, &spec);
    REQUIRE(sound->stream && SDL_SetAudioStreamGetCallback(sound->stream, FeedSound, sound));
}

static SDL_AudioDeviceID playback_id;
static SDL_AudioDeviceID second_id;
static Sound music = { { 1000, 3000 }, NULL, NULL };
static Sound effect = { { 200, -400 }, NULL, NULL };

static void SDLCALL HalveSamples(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    int i;
    for (i = 0; i < buflen / (int)sizeof(float); i++) {
        buffer[i] *= 0.5f;
    }
}

static void BindEffect(void)
{
    CHECK(SDL_BindAudioStream(playback_id, effect.stream));
}

static void UnbindEffect(void)
{
    SDL_UnbindAudioStream(effect.stream);
}

static void SetPostmix(void)
{
    CHECK(SDL_SetAudioPostmixCallback(playback_id, HalveSamples, NULL));
}

static void RemovePostmix(void)
{
    CHECK(SDL_SetAudioPostmixCallback(playback_id, NULL, NULL));
}

static void OpenSecondDevice(void)
{
    second_id = SDL_OpenAudioDevice(playback_id, NULL);
    CHECK(second_id != 0);
}

static void CloseSecondDevice(void)
{
    SDL_CloseAudioDevice(second_id);
}

/* A get callback may change what else is playing. The audio thread switches between S16
   and float for that, which must not affect the buffer that it is working on. */
static void playback_change_in_callback(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioDevice *device;

    StartAudio();
    device = playback_devices[0];
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    REQUIRE(playback_id);
    CreateSound(&music);
    CreateSound(&effect);
    REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
    SDL_PlaybackAudioThreadIterate(device);
    CheckPlayback(device, 1000, 3000);

    #define CHANGE_IN_CALLBACK(action, left_before, right_before, left_after, right_after) \
        printf("%s\n", #action);                             \
        music.on_next_request = action;                      \
        SDL_PlaybackAudioThreadIterate(device);              \
        CHECK(music.on_next_request == NULL);                \
        CheckPlayback(device, left_before, right_before);    \
        SDL_PlaybackAudioThreadIterate(device);              \
        CheckPlayback(device, left_after, right_after);

    CHANGE_IN_CALLBACK(SetPostmix, 1000, 3000, 500, 1500)
    CHANGE_IN_CALLBACK(RemovePostmix, 1000, 3000, 1000, 3000)
    CHANGE_IN_CALLBACK(OpenSecondDevice, 1000, 3000, 1000, 3000)
    CHANGE_IN_CALLBACK(CloseSecondDevice, 1000, 3000, 1000, 3000)
    CHANGE_IN_CALLBACK(BindEffect, 1000, 3000, 1200, 2600)

    /* streams are handled from the newest to the oldest, so make the effect the older one */
    SDL_UnbindAudioStream(music.stream);
    REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
    CHANGE_IN_CALLBACK(UnbindEffect, 1000, 3000, 1000, 3000)
    #undef CHANGE_IN_CALLBACK

    SDL_CloseAudioDevice(playback_id);
    SDL_DestroyAudioStream(music.stream);
    SDL_DestroyAudioStream(effect.stream);
    SDL_Quit();
}

static Sound voice = { { 30, 50 }, NULL, NULL };

static void RebindEffect(void)
{
    SDL_UnbindAudioStream(effect.stream);
    CHECK(SDL_BindAudioStream(playback_id, effect.stream));
}

static void MoveEffect(void)
{
    SDL_UnbindAudioStream(effect.stream);
    CHECK(SDL_BindAudioStream(second_id, effect.stream));
}

static void UnbindEverything(void)
{
    SDL_AudioStream *streams[3];

    streams[0] = music.stream;
    streams[1] = effect.stream;
    streams[2] = voice.stream;
    SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
}

static void DestroyVoice(void)
{
    SDL_DestroyAudioStream(voice.stream);
    voice.stream = NULL;
}

static void ClosePlayback(void)
{
    SDL_CloseAudioDevice(playback_id);
}

static void PausePlayback(void)
{
    CHECK(SDL_PauseAudioDevice(playback_id));
}

/* A get callback may also unbind its own stream. The other streams that are bound to the device must still
   be played, and only once. */
static void playback_unbind_own_stream(void)
{
    static const struct
    {
        const char *name;
        void (*action)(void);
        int second_device;  /* 0 for none, 1 for the same hardware, 2 for other hardware */
        int left_before, right_before;  /* what is played for the buffer with the callback */
        int left_after, right_after;
        int second_left, second_right;  /* what other hardware plays after that */
    } tests[] = {
        { "UnbindEffect", UnbindEffect, 0, 1230, 2650, 1030, 3050, 0, 0 },
        { "RebindEffect", RebindEffect, 0, 1230, 2650, 1230, 2650, 0, 0 },
        { "MoveEffect", MoveEffect, 1, 1230, 2650, 1230, 2650, 0, 0 },
        { "MoveEffect", MoveEffect, 2, 1230, 2650, 1030, 3050, 200, -400 },
        { "DestroyVoice", DestroyVoice, 0, 1200, 2600, 1200, 2600, 0, 0 },
        { "PausePlayback", PausePlayback, 0, 1230, 2650, 0, 0, 0, 0 },
        { "UnbindEverything", UnbindEverything, 0, 200, -400, 0, 0, 0, 0 },
        { "ClosePlayback", ClosePlayback, 1, 200, -400, 0, 0, 0, 0 },
        { "CloseSecondDevice", CloseSecondDevice, 1, 1230, 2650, 1230, 2650, 0, 0 }
    };
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 48000 };
    int i, position;

    /* the stream with the callback is the first, the second or the last one of the device */
    for (i = 0; i < SDL_arraysize(tests) * 3; i++) {
        SDL_AudioDevice *device;
        const bool stop_voice = (tests[i / 3].action == DestroyVoice);
        const bool stop_all = (tests[i / 3].action == UnbindEverything || tests[i / 3].action == ClosePlayback);
        int left = tests[i / 3].left_before;
        int right = tests[i / 3].right_before;

        position = i % 3;
        printf("%s, hardware %d, position %d\n", tests[i / 3].name, tests[i / 3].second_device, position);
        StartAudio();
        device = playback_devices[0];
        playback_id = SDL_OpenAudioDevice(device->instance_id, &spec);
        REQUIRE(playback_id);
        if (tests[i / 3].second_device) {
            SDL_AudioStream *silence = SDL_CreateAudioStream(&spec, &spec);
            second_id = SDL_OpenAudioDevice(playback_devices[tests[i / 3].second_device - 1]->instance_id, &spec);
            REQUIRE(second_id && silence && SDL_BindAudioStream(second_id, silence));
        }
        CreateSound(&music);
        CreateSound(&effect);
        CreateSound(&voice);

        /* the newest one is the first */
        if (position == 2) {
            REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
        }
        REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
        if (position == 1) {
            REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
        }
        REQUIRE(SDL_BindAudioStream(playback_id, voice.stream));
        if (position == 0) {
            REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
        }
        SDL_PlaybackAudioThreadIterate(device);
        CheckPlayback(device, 1230, 2650);

        /* these are played before the callback, so they are in its buffer */
        if (position >= 1 && (stop_voice || stop_all)) {
            left += voice.frame[0];
            right += voice.frame[1];
        }
        if (position == 2 && stop_all) {
            left += music.frame[0];
            right += music.frame[1];
        }
        effect.on_next_request = tests[i / 3].action;
        SDL_PlaybackAudioThreadIterate(device);
        CHECK(effect.on_next_request == NULL);
        CheckPlayback(device, left, right);
        SDL_PlaybackAudioThreadIterate(device);
        CheckPlayback(device, tests[i / 3].left_after, tests[i / 3].right_after);
        if (tests[i / 3].second_device == 2) {
            SDL_PlaybackAudioThreadIterate(playback_devices[1]);
            CheckPlayback(playback_devices[1], tests[i / 3].second_left, tests[i / 3].second_right);
        }

        SDL_DestroyAudioStream(music.stream);
        SDL_DestroyAudioStream(effect.stream);
        SDL_DestroyAudioStream(voice.stream);
        SDL_Quit();
    }
}

static void ReuseEffect(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S32, 1, 22050 };

    SDL_UnbindAudioStream(effect.stream);
    CHECK(SDL_SetAudioStreamFormat(effect.stream, NULL, &spec));
}

/* A get callback may move its stream to a device with another format, or use it for something else. The data
   in the new format must not be played on the old device. */
static void playback_format_change_in_callback(void)
{
    static const SDL_AudioSpec specs[] = {
        { SDL_AUDIO_S16, 2, 48000 },
        { SDL_AUDIO_F32, 2, 48000 },
        { SDL_AUDIO_F32, 2, 44100 }
    };
    int first, second, with_music;

    for (first = 0; first < 2; first++) {
        for (second = 0; second <= SDL_arraysize(specs); second++) {
            for (with_music = 0; with_music < 2; with_music++) {
                const bool move = (second < SDL_arraysize(specs));
                int left = with_music ? 1000 : 0;
                int right = with_music ? 3000 : 0;

                if (move && SDL_AudioSpecsEqual(&specs[first], &specs[second], NULL, NULL)) {
                    continue;
                }
                printf("from device %d to %d, %s\n", first, second, with_music ? "mixed with music" : "alone");
                StartAudio();
                playback_id = SDL_OpenAudioDevice(playback_devices[0]->instance_id, &specs[first]);
                second_id = SDL_OpenAudioDevice(playback_devices[1]->instance_id, move ? &specs[second] : NULL);
                REQUIRE(playback_id && second_id);
                CreateSound(&music);
                CreateSound(&effect);
                if (with_music) {
                    REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
                }
                REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
                SDL_PlaybackAudioThreadIterate(playback_devices[0]);
                CheckPlayback(playback_devices[0], left + 200, right - 400);

                effect.on_next_request = move ? MoveEffect : ReuseEffect;
                SDL_PlaybackAudioThreadIterate(playback_devices[0]);
                CHECK(effect.on_next_request == NULL);
                if (with_music && second == 1) {
                    left += 200;  /* this is what the old device uses for mixing, so it doesn't matter */
                    right -= 400;
                }
                CheckPlayback(playback_devices[0], left, right);
                if (move && specs[second].freq == 48000) {
                    SDL_PlaybackAudioThreadIterate(playback_devices[1]);
                    CheckPlayback(playback_devices[1], 200, -400);
                }

                SDL_DestroyAudioStream(music.stream);
                SDL_DestroyAudioStream(effect.stream);
                SDL_Quit();
            }
        }
    }
}

/* A postmix callback with its own userdata */
typedef struct Postmix
{
    SDL_AudioPostmixCallback callback;
    float gain;
    int calls;
} Postmix;

static void RunPostmix(void *userdata, SDL_AudioPostmixCallback callback, float *buffer, int buflen)
{
    Postmix *postmix = (Postmix *)userdata;
    int i;

    CHECK(postmix != NULL);
    if (postmix) {
        CHECK(postmix->callback == callback);
        for (i = 0; i < buflen / (int)sizeof(float); i++) {
            buffer[i] *= postmix->gain;
        }
        postmix->calls++;
    }
}

static void SDLCALL FirstPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    RunPostmix(userdata, FirstPostmix, buffer, buflen);
}

static void SDLCALL SecondPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    RunPostmix(userdata, SecondPostmix, buffer, buflen);
}

static Postmix first_postmix = { FirstPostmix, 0.5f, 0 };
static Postmix second_postmix = { SecondPostmix, 0.25f, 0 };

static void ReplacePostmix(void)
{
    CHECK(SDL_SetAudioPostmixCallback(playback_id, second_postmix.callback, &second_postmix));
}

/* SDL_SetAudioPostmixCallback() takes effect at once: after that the old callback isn't called anymore,
   and never with the userdata of the new one. */
static void playback_postmix_change_in_callback(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioDevice *device;

    StartAudio();
    device = playback_devices[0];
    playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    REQUIRE(playback_id);
    CreateSound(&music);
    REQUIRE(SDL_BindAudioStream(playback_id, music.stream));

    CHECK(SDL_SetAudioPostmixCallback(playback_id, first_postmix.callback, &first_postmix));
    SDL_PlaybackAudioThreadIterate(device);
    CheckPlayback(device, 500, 1500);
    CHECK_INT(first_postmix.calls, 1);
    CHECK_INT(second_postmix.calls, 0);

    music.on_next_request = ReplacePostmix;
    SDL_PlaybackAudioThreadIterate(device);
    CheckPlayback(device, 250, 750);
    CHECK_INT(first_postmix.calls, 1);
    CHECK_INT(second_postmix.calls, 1);

    music.on_next_request = RemovePostmix;
    SDL_PlaybackAudioThreadIterate(device);
    CheckPlayback(device, 1000, 3000);
    CHECK_INT(first_postmix.calls, 1);
    CHECK_INT(second_postmix.calls, 1);

    SDL_CloseAudioDevice(playback_id);
    SDL_DestroyAudioStream(music.stream);
    SDL_Quit();
}

/* Hardware with swapped channels must play a stream that has its own channel map the same way, no matter
   if the stream is alone or if it is mixed with another one */
static void playback_channel_map(void)
{
    static const int swapped[] = { 1, 0 };
    static const int maps[][2] = { { 0, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { 0, -1 } };
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    SDL_AudioDevice *device;
    size_t f, m;

    hardware_map = swapped;
    for (f = 0; f < SDL_arraysize(formats); f++) {
        const SDL_AudioSpec spec = { formats[f], 2, 48000 };

        StartAudio();
        device = playback_devices[0];
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        REQUIRE(playback_id);
        CreateSound(&music);
        CreateSound(&effect);
        REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
        SDL_PlaybackAudioThreadIterate(device);
        CheckPlayback(device, 3000, 1000);

        for (m = 0; m < SDL_arraysize(maps); m++) {
            const int left = (maps[m][0] < 0) ? 0 : music.frame[maps[m][0]];
            const int right = (maps[m][1] < 0) ? 0 : music.frame[maps[m][1]];

            printf("%s, map { %d, %d }\n", SDL_GetAudioFormatName(formats[f]), maps[m][0], maps[m][1]);
            CHECK(SDL_SetAudioStreamOutputChannelMap(music.stream, maps[m], 2));
            SDL_PlaybackAudioThreadIterate(device);
            CheckPlayback(device, right, left);

            REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
            CHECK(SDL_SetAudioStreamOutputChannelMap(music.stream, maps[m], 2));
            SDL_PlaybackAudioThreadIterate(device);
            CheckPlayback(device, right - 400, left + 200);
            SDL_UnbindAudioStream(effect.stream);
        }

        SDL_CloseAudioDevice(playback_id);
        SDL_DestroyAudioStream(music.stream);
        SDL_DestroyAudioStream(effect.stream);
        SDL_Quit();
    }
    hardware_map = NULL;
}

/* When the hardware changes its channel layout, streams must follow it, but keep a channel map that the app has set */
static void playback_channel_map_new_hardware(void)
{
    static const int swapped[] = { 1, 0 };
    static const int right_only[] = { 1, 1 };
    const SDL_AudioSpec s16 = { SDL_AUDIO_S16, 2, 48000 };
    const SDL_AudioSpec f32 = { SDL_AUDIO_F32, 2, 48000 };
    int with_map;

    for (with_map = 0; with_map < 2; with_map++) {
        const int left = with_map ? 3000 : 1000;
        const int right = 3000;

        printf("%s\n", with_map ? "map { 1, 1 }" : "no map");
        StartAudio();
        playback_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &s16);
        REQUIRE(playback_id);
        CreateSound(&music);
        REQUIRE(SDL_BindAudioStream(playback_id, music.stream));
        if (with_map) {
            CHECK(SDL_SetAudioStreamOutputChannelMap(music.stream, right_only, 2));
        }
        SDL_PlaybackAudioThreadIterate(playback_devices[0]);
        CheckPlayback(playback_devices[0], left, right);

        /* a better format is needed, and with that the hardware uses another layout */
        hardware_map = swapped;
        second_id = SDL_OpenAudioDevice(playback_devices[0]->instance_id, &f32);
        REQUIRE(second_id);
        CHECK_INT(playback_devices[0]->spec.format, SDL_AUDIO_F32);
        SDL_PlaybackAudioThreadIterate(playback_devices[0]);
        CheckPlayback(playback_devices[0], right, left);

        /* move to a new default device, which has the normal layout */
        hardware_map = NULL;
        SDL_DefaultAudioDeviceChanged(playback_devices[1]);
        SDL_PlaybackAudioThreadIterate(playback_devices[1]);
        CheckPlayback(playback_devices[1], left, right);

        SDL_CloseAudioDevice(second_id);
        SDL_CloseAudioDevice(playback_id);
        SDL_DestroyAudioStream(music.stream);
        SDL_Quit();
    }
}

/* SDL converts between at most 8 channels, but there is hardware with more */
static void device_channel_count(void)
{
    const SDL_AudioSpec stereo = { SDL_AUDIO_S16, 2, 48000 };
    const SDL_AudioSpec studio = { SDL_AUDIO_S16, 12, 48000 };
    static int studio_handle;
    SDL_AudioDevice *device;
    SDL_AudioDeviceID id;
    SDL_AudioSpec spec;

    StartAudio();

    /* hardware that insists on its number of channels */
    hardware_channels = 12;
    id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &stereo);
    CHECK_INT(id, 0);
    SDL_CloseAudioDevice(id);
    CHECK_INT(num_open_devices, 0);

    /* the failure leaves nothing behind */
    hardware_channels = 8;
    id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &stereo);
    CHECK(id != 0);
    CHECK_INT(num_open_devices, 1);
    CHECK(SDL_GetAudioDeviceFormat(id, &spec, NULL));
    CHECK_INT(spec.channels, 8);
    SDL_CloseAudioDevice(id);
    CHECK_INT(num_open_devices, 0);
    hardware_channels = 0;

    /* hardware that changes while it's open */
    device = playback_devices[0];
    id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &stereo);
    CreateSound(&music);
    REQUIRE(id && SDL_BindAudioStream(id, music.stream));
    CHECK(!SDL_AudioDeviceFormatChanged(device, &studio, device->sample_frames));
    SDL_PlaybackAudioThreadIterate(device);
    CheckPlayback(device, 1000, 3000);
    SDL_CloseAudioDevice(id);
    SDL_DestroyAudioStream(music.stream);

    /* hardware that prefers more channels, but takes what it gets */
    device = SDL_AddAudioDevice(false, "Studio interface", NULL, NULL, &studio, &studio_handle);
    REQUIRE(device);
    CHECK(SDL_GetAudioDeviceFormat(device->instance_id, &spec, NULL));
    CHECK_INT(spec.channels, 8);
    id = SDL_OpenAudioDevice(device->instance_id, NULL);
    CHECK(id != 0);
    CHECK(SDL_GetAudioDeviceFormat(id, &spec, NULL));
    CHECK_INT(spec.channels, 8);
    SDL_CloseAudioDevice(id);

    SDL_Quit();
}

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *mem = real_malloc(size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    void *mem = real_calloc(nmemb, size);
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void *SDLCALL CountingRealloc(void *old_mem, size_t size)
{
    void *mem = real_realloc(old_mem, size);
    if (mem && !old_mem) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return mem;
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    real_free(mem);
}

/* Opens and closes a device, and returns how many allocations there are after that */
static int CountAllocationsAfterOpening(bool recording, const SDL_AudioSpec *spec)
{
    SDL_AudioDevice *device = recording ? recording_devices[0] : playback_devices[0];
    SDL_AudioStream *stream;

    playback_id = SDL_OpenAudioDevice(device->instance_id, spec);
    REQUIRE(playback_id);
    CHECK_INT(device->sample_frames, hardware_sample_frames);
    if (recording) {
        CHECK(SDL_SetAudioDeviceGain(playback_id, 0.5f));
        stream = SDL_CreateAudioStream(spec, spec);
        REQUIRE(stream && SDL_BindAudioStream(playback_id, stream));
        SDL_RecordingAudioThreadIterate(device);
        CheckRecording(stream, 2, 0.5f);
    } else {
        CHECK(SDL_SetAudioPostmixCallback(playback_id, HalveSamples, NULL));  /* this needs mixing */
        CreateSound(&music);
        stream = music.stream;
        REQUIRE(SDL_BindAudioStream(playback_id, stream));
        SDL_PlaybackAudioThreadIterate(device);
        if (spec->format != SDL_AUDIO_S16) {
            /* if this changes to S16 now, SDL needs a buffer that it didn't need before */
            const SDL_AudioSpec s16 = { SDL_AUDIO_S16, 2, 48000 };
            CHECK(SDL_AudioDeviceFormatChanged(device, &s16, device->sample_frames));
            SDL_memset(device->hidden->buffer + device->buffer_size, GUARD_BYTE, GUARD_SIZE);
            SDL_PlaybackAudioThreadIterate(device);
        }
        CheckPlayback(device, 500, 1500);
    }
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(playback_id);

    SDL_PumpEvents();  /* this frees the pending events of the device */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return SDL_GetAtomicInt(&num_allocations);
}

/* WASAPI only knows the format and the buffer size of the hardware after it opened the device, and reports
   them as a format change. SDL allocates the buffers of the device after that. */
static void format_change_while_opening(void)
{
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    size_t i;
    int recording;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
    StartAudio();
    hardware_sample_frames = 480;

    for (i = 0; i < SDL_arraysize(formats); i++) {
        for (recording = 0; recording < 2; recording++) {
            const SDL_AudioSpec spec = { formats[i], 2, 48000 };
            int before;

            printf("%s %s\n", SDL_GetAudioFormatName(spec.format), recording ? "recording" : "playback");
            CountAllocationsAfterOpening(recording != 0, &spec);  /* the first time, SDL also allocates things that it keeps */
            before = SDL_GetAtomicInt(&num_allocations);
            CHECK_INT(CountAllocationsAfterOpening(recording != 0, &spec), before);
        }
    }

    hardware_sample_frames = 0;
    SDL_Quit();
    CHECK(SDL_SetMemoryFunctions(real_malloc, real_calloc, real_realloc, real_free));
}

static void recording_gain(void)
{
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    size_t i;

    for (i = 0; i < SDL_arraysize(formats); i++) {
        const SDL_AudioSpec spec = { formats[i], 2, 48000 };
        SDL_AudioDeviceID id;
        SDL_AudioStream *stream;

        StartAudio();
        id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        stream = SDL_CreateAudioStream(&spec, &spec);
        REQUIRE(id && stream && SDL_BindAudioStream(id, stream));

        SDL_RecordingAudioThreadIterate(recording_devices[0]);
        CheckRecording(stream, 2, 1.0f);

        CHECK(SDL_SetAudioDeviceGain(id, 0.5f));
        SDL_RecordingAudioThreadIterate(recording_devices[0]);
        CheckRecording(stream, 2, 0.5f);

        /* the logical device keeps its gain when it moves to a new default device */
        SDL_DefaultAudioDeviceChanged(recording_devices[1]);
        SDL_RecordingAudioThreadIterate(recording_devices[1]);
        CheckRecording(stream, 2, 0.5f);

        SDL_CloseAudioDevice(id);
        SDL_DestroyAudioStream(stream);
        SDL_Quit();
    }
}

static SDL_AudioDeviceID recording_id;
static void (*on_next_recording)(void);

static void SDLCALL RecordingArrived(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    void (*callback)(void) = on_next_recording;

    if (callback) {
        on_next_recording = NULL;
        callback();
    }
}

static void SetRecordingGain(void)
{
    CHECK(SDL_SetAudioDeviceGain(recording_id, 0.5f));
}

static void ResetRecordingGain(void)
{
    CHECK(SDL_SetAudioDeviceGain(recording_id, 1.0f));
}

static void SetRecordingPostmix(void)
{
    CHECK(SDL_SetAudioPostmixCallback(recording_id, HalveSamples, NULL));
}

static void RemoveRecordingPostmix(void)
{
    CHECK(SDL_SetAudioPostmixCallback(recording_id, NULL, NULL));
}

/* The recording thread switches between S16 and float when a put callback changes the gain or the postmix
   callback. All streams of the device must still get the same data. */
static void recording_change_in_callback(void)
{
    static const struct
    {
        const char *name;
        void (*action)(void);
        float gain_before;
        float gain_after;
    } changes[] = {
        { "SetRecordingGain", SetRecordingGain, 1.0f, 0.5f },
        { "ResetRecordingGain", ResetRecordingGain, 0.5f, 1.0f },
        { "SetRecordingPostmix", SetRecordingPostmix, 1.0f, 0.5f },
        { "RemoveRecordingPostmix", RemoveRecordingPostmix, 0.5f, 1.0f }
    };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *streams[3];
    SDL_AudioDevice *device;
    size_t c;
    int i;

    StartAudio();
    device = recording_devices[0];
    recording_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
    REQUIRE(recording_id);
    for (i = 0; i < 3; i++) {
        streams[i] = SDL_CreateAudioStream(&spec, &spec);
        REQUIRE(streams[i] && SDL_BindAudioStream(recording_id, streams[i]));
    }
    /* the thread handles the newest stream first */
    REQUIRE(SDL_SetAudioStreamPutCallback(streams[2], RecordingArrived, NULL));

    for (c = 0; c < SDL_arraysize(changes); c++) {
        printf("%s\n", changes[c].name);
        on_next_recording = changes[c].action;
        SDL_RecordingAudioThreadIterate(device);
        CHECK(on_next_recording == NULL);
        CHECK_INT(SDL_GetAtomicInt(&device->zombie), 0);
        for (i = 0; i < 3; i++) {
            CheckRecording(streams[i], 2, changes[c].gain_before);
        }
        SDL_RecordingAudioThreadIterate(device);
        for (i = 0; i < 3; i++) {
            CheckRecording(streams[i], 2, changes[c].gain_after);
        }
    }

    SDL_CloseAudioDevice(recording_id);
    for (i = 0; i < 3; i++) {
        SDL_DestroyAudioStream(streams[i]);
    }
    SDL_Quit();
}

static SDL_AudioStream *recording_streams[3];
static SDL_AudioDeviceID second_recording_id;

static void UnbindOwnRecording(void)
{
    SDL_UnbindAudioStream(recording_streams[1]);
}

static void RebindOwnRecording(void)
{
    SDL_UnbindAudioStream(recording_streams[1]);
    CHECK(SDL_BindAudioStream(recording_id, recording_streams[1]));
}

static void MoveOwnRecording(void)
{
    SDL_UnbindAudioStream(recording_streams[1]);
    CHECK(SDL_BindAudioStream(second_recording_id, recording_streams[1]));
}

static void UnbindNextRecording(void)
{
    SDL_UnbindAudioStream(recording_streams[0]);
}

static void UnbindAllRecordings(void)
{
    SDL_UnbindAudioStreams(recording_streams, SDL_arraysize(recording_streams));
}

static void PauseRecording(void)
{
    CHECK(SDL_PauseAudioDevice(recording_id));
}

/* If a put callback unbinds its own stream, the other streams must still get what the device recorded. */
static void recording_unbind_own_stream(void)
{
    /* The thread handles streams[2] first. The callback belongs to streams[1]. */
    static const struct
    {
        const char *name;
        void (*action)(void);
        int buffers[3];  /* how many each stream should get at once, and after the next buffer */
        int next_buffers[3];
    } tests[] = {
        { "UnbindOwnRecording", UnbindOwnRecording, { 1, 1, 1 }, { 2, 1, 2 } },
        { "RebindOwnRecording", RebindOwnRecording, { 1, 1, 1 }, { 2, 2, 2 } },
        { "MoveOwnRecording", MoveOwnRecording, { 1, 1, 1 }, { 2, 1, 2 } },
        { "UnbindNextRecording", UnbindNextRecording, { 0, 1, 1 }, { 0, 2, 2 } },
        { "UnbindAllRecordings", UnbindAllRecordings, { 0, 1, 1 }, { 0, 1, 1 } },
        { "PauseRecording", PauseRecording, { 1, 1, 1 }, { 1, 1, 1 } }
    };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    size_t t;
    int i;

    for (t = 0; t < SDL_arraysize(tests); t++) {
        SDL_AudioDevice *device;
        int buflen;

        printf("%s\n", tests[t].name);
        StartAudio();
        device = recording_devices[0];
        recording_id = SDL_OpenAudioDevice(device->instance_id, &spec);
        second_recording_id = SDL_OpenAudioDevice(recording_devices[1]->instance_id, &spec);
        REQUIRE(recording_id && second_recording_id);
        buflen = device->sample_frames * SDL_AUDIO_FRAMESIZE(spec);
        for (i = 0; i < 3; i++) {
            recording_streams[i] = SDL_CreateAudioStream(&spec, &spec);
            REQUIRE(recording_streams[i] && SDL_BindAudioStream(recording_id, recording_streams[i]));
        }
        REQUIRE(SDL_SetAudioStreamPutCallback(recording_streams[1], RecordingArrived, NULL));

        on_next_recording = tests[t].action;
        SDL_RecordingAudioThreadIterate(device);
        CHECK(on_next_recording == NULL);
        for (i = 0; i < 3; i++) {
            CHECK_INT(SDL_GetAudioStreamAvailable(recording_streams[i]), tests[t].buffers[i] * buflen);
        }
        SDL_RecordingAudioThreadIterate(device);
        for (i = 0; i < 3; i++) {
            CHECK_INT(SDL_GetAudioStreamAvailable(recording_streams[i]), tests[t].next_buffers[i] * buflen);
        }

        for (i = 0; i < 3; i++) {
            SDL_DestroyAudioStream(recording_streams[i]);
        }
        SDL_Quit();
    }
}

/* The audio thread handles the newest logical device first. If a callback moves a stream from there to an older
   one of the same hardware, the stream must not be used twice for the same buffer. */
static void stream_moves_to_older_device(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 48000 };
    SDL_AudioStream *stream;
    SDL_AudioDevice *device;
    int buflen, i;

    StartAudio();
    device = playback_devices[0];
    second_id = SDL_OpenAudioDevice(device->instance_id, &spec);
    playback_id = SDL_OpenAudioDevice(device->instance_id, &spec);
    REQUIRE(playback_id && second_id);
    CreateSound(&effect);
    CreateSound(&music);
    REQUIRE(SDL_BindAudioStream(second_id, music.stream));
    REQUIRE(SDL_BindAudioStream(playback_id, effect.stream));
    effect.on_next_request = MoveEffect;
    for (i = 0; i < 3; i++) {
        SDL_PlaybackAudioThreadIterate(device);
        CHECK(effect.on_next_request == NULL);
        CheckPlayback(device, 1200, 2600);
    }

    device = recording_devices[0];
    second_recording_id = SDL_OpenAudioDevice(device->instance_id, &spec);
    recording_id = SDL_OpenAudioDevice(device->instance_id, &spec);
    REQUIRE(recording_id && second_recording_id);
    stream = SDL_CreateAudioStream(&spec, &spec);
    recording_streams[1] = stream;
    REQUIRE(stream && SDL_BindAudioStream(recording_id, stream));
    REQUIRE(SDL_SetAudioStreamPutCallback(stream, RecordingArrived, NULL));
    on_next_recording = MoveOwnRecording;
    buflen = device->sample_frames * SDL_AUDIO_FRAMESIZE(spec);
    for (i = 1; i <= 3; i++) {
        SDL_RecordingAudioThreadIterate(device);
        CHECK(on_next_recording == NULL);
        CHECK_INT(SDL_GetAudioStreamAvailable(stream), i * buflen);
    }
    SDL_Quit();
}

static void recording_shared_device(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioDeviceID ids[3];
    SDL_AudioStream *streams[3];
    int i;

    StartAudio();
    for (i = 0; i < 3; i++) {
        ids[i] = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        streams[i] = SDL_CreateAudioStream(&spec, &spec);
        REQUIRE(ids[i] && streams[i] && SDL_BindAudioStream(ids[i], streams[i]));
    }

    /* the thread handles the newest device first */
    CHECK(SDL_SetAudioDeviceGain(ids[2], 0.5f));
    SDL_RecordingAudioThreadIterate(recording_devices[0]);
    CheckRecording(streams[2], 2, 0.5f);
    CheckRecording(streams[1], 2, 1.0f);
    CheckRecording(streams[0], 2, 1.0f);

    CHECK(SDL_SetAudioDeviceGain(ids[1], 0.25f));
    SDL_RecordingAudioThreadIterate(recording_devices[0]);
    CheckRecording(streams[2], 2, 0.5f);
    CheckRecording(streams[1], 2, 0.25f);
    CheckRecording(streams[0], 2, 1.0f);

    for (i = 0; i < 3; i++) {
        SDL_CloseAudioDevice(ids[i]);
        SDL_DestroyAudioStream(streams[i]);
    }
    SDL_Quit();
}

/* The channels of the hardware are put in SDL's order first, then the stream applies its own channel map */
static void recording_channel_map(void)
{
    static const int swapped[] = { 1, 0 };
    static const int maps[][2] = { { 0, 0 }, { 1, 1 }, { 0, 1 }, { 1, 0 }, { -1, 1 }, { 0, -1 } };
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    size_t i, m;
    int with_hardware_map, ch;

    for (with_hardware_map = 0; with_hardware_map < 2; with_hardware_map++) {
        hardware_map = with_hardware_map ? swapped : NULL;
        for (i = 0; i < SDL_arraysize(formats) * 2; i++) {
            const SDL_AudioFormat format = formats[i / 2];
            const float gain = (i % 2) ? 0.5f : 1.0f;
            const SDL_AudioSpec spec = { format, 2, 48000 };
            const SDL_AudioSpec other_spec = { (format == SDL_AUDIO_S16) ? SDL_AUDIO_F32 : SDL_AUDIO_S16, 2, 48000 };
            SDL_AudioDevice *device;
            SDL_AudioDeviceID id;
            SDL_AudioStream *stream;

            StartAudio();
            device = recording_devices[0];
            id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
            stream = SDL_CreateAudioStream(&spec, &spec);
            REQUIRE(id && stream && SDL_BindAudioStream(id, stream));
            CHECK(SDL_SetAudioDeviceGain(id, gain));
            SDL_RecordingAudioThreadIterate(device);
            CheckRecordingChannels(stream, with_hardware_map ? swapped : maps[2], 2, gain);

            for (m = 0; m < SDL_arraysize(maps); m++) {
                int sources[2];

                if (with_hardware_map && SDL_memcmp(maps[m], swapped, sizeof(swapped)) == 0) {
                    continue;  /* SDL sets this map by itself, so it doesn't ask for another swap */
                }
                for (ch = 0; ch < 2; ch++) {
                    const int channel = maps[m][ch];
                    sources[ch] = (channel < 0) ? -1 : with_hardware_map ? swapped[channel] : channel;
                }

                printf("%s, gain %g, hardware map %s, map { %d, %d }\n", SDL_GetAudioFormatName(format), gain,
                       with_hardware_map ? "{ 1, 0 }" : "none", maps[m][0], maps[m][1]);
                CHECK(SDL_SetAudioStreamInputChannelMap(stream, maps[m], 2));
                SDL_RecordingAudioThreadIterate(device);
                CheckRecordingChannels(stream, sources, 2, gain);

                /* the same after the hardware switched to another format, and back */
                CHECK(SDL_AudioDeviceFormatChanged(device, &other_spec, device->sample_frames));
                CHECK(SDL_SetAudioStreamInputChannelMap(stream, maps[m], 2));
                SDL_RecordingAudioThreadIterate(device);
                CheckRecordingChannels(stream, sources, 2, gain);
                CHECK(SDL_AudioDeviceFormatChanged(device, &spec, device->sample_frames));
            }

            SDL_CloseAudioDevice(id);
            SDL_DestroyAudioStream(stream);
            SDL_Quit();
        }
    }
    hardware_map = NULL;
}

static const RegressionCase cases[] = {
    { "playback_change_in_callback", playback_change_in_callback },
    { "playback_unbind_own_stream", playback_unbind_own_stream },
    { "playback_format_change_in_callback", playback_format_change_in_callback },
    { "playback_postmix_change_in_callback", playback_postmix_change_in_callback },
    { "playback_channel_map", playback_channel_map },
    { "playback_channel_map_new_hardware", playback_channel_map_new_hardware },
    { "device_channel_count", device_channel_count },
    { "format_change_while_opening", format_change_while_opening },
    { "recording_gain", recording_gain },
    { "recording_change_in_callback", recording_change_in_callback },
    { "recording_unbind_own_stream", recording_unbind_own_stream },
    { "stream_moves_to_older_device", stream_moves_to_older_device },
    { "recording_shared_device", recording_shared_device },
    { "recording_channel_map", recording_channel_map },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
