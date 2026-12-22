/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The QNX audio driver, with a fake sound library. It takes the place of the dummy driver. */

#define SDL_ASSERT_LEVEL 2 /* Check the assertions of the driver in every build */

#include "SDL_internal.h"

#define _NTO_VERSION 700 /* The compiler for QNX sets this */
#define SDL_AUDIO_DRIVER_QNX 1
#define QSAAUDIO_bootstrap DUMMYAUDIO_bootstrap

#include "../../../src/audio/qnx/SDL_qsa_audio.c"

#include "../regression.h"

#define DEVICES_PER_CARD 2
#define FRAGMENT_SIZE    4096
#define TIMEOUT_MS       10000

struct snd_pcm
{
    int card;
    int device;
};

static const int card_numbers[] = { 0, 3 };
static int preferred_card = 3;
static int preferred_device = 1;

static SDL_Mutex *hardware_lock; /* SDL's audio thread writes to the device, and changes num_played */
static int ready_pipe[2];        /* SDL waits until it can write to this */
static struct snd_pcm *playing;
static size_t max_write_size;
static size_t busy_after; /* The device has no space left after this many bytes */
static bool busy;
static int num_busy_writes;
static Uint8 played[128 * 1024];
static size_t num_played;

int SchedGet(pid_t pid, int tid, struct sched_param *param)
{
    param->sched_priority = 10;
    param->sched_curpriority = 10;
    return 0;
}

int SchedSet(pid_t pid, int tid, int policy, const struct sched_param *param)
{
    CHECK_INT(param->sched_priority, 25);
    return 0;
}

const char *snd_strerror(int error)
{
    return strerror(-error);
}

int snd_cards_list(int *cards, int card_array_size, int *cards_over)
{
    const int num_cards = (int)SDL_arraysize(card_numbers);
    int i;

    for (i = 0; i < num_cards && i < card_array_size; ++i) {
        cards[i] = card_numbers[i];
    }
    *cards_over = num_cards - i;
    return i;
}

int snd_card_get_longname(int card, char *name, size_t size)
{
    SDL_snprintf(name, size, "Card %d", card);
    return EOK;
}

int snd_pcm_open(snd_pcm_t **handle, int card, int device, int mode)
{
    if (device >= DEVICES_PER_CARD) { /* All devices can play and record, like a headset */
        return -ENOENT;
    }
    *handle = (snd_pcm_t *)calloc(1, sizeof(**handle));
    REQUIRE(*handle != NULL);
    (*handle)->card = card;
    (*handle)->device = device;
    return EOK;
}

int snd_pcm_open_preferred(snd_pcm_t **handle, int *rcard, int *rdevice, int mode)
{
    *rcard = preferred_card;
    *rdevice = preferred_device;
    return snd_pcm_open(handle, preferred_card, preferred_device, mode);
}

int snd_pcm_close(snd_pcm_t *handle)
{
    if (playing == handle) {
        playing = NULL;
    }
    free(handle);
    return EOK;
}

int snd_pcm_file_descriptor(snd_pcm_t *handle, int channel)
{
    return ready_pipe[1];
}

int snd_pcm_plugin_params(snd_pcm_t *handle, snd_pcm_channel_params_t *params)
{
    CHECK_INT(params->format.format, SND_PCM_SFMT_S16_LE);
    CHECK_INT(params->format.rate, 48000);
    CHECK_INT(params->format.voices, 2);
    return EOK;
}

int snd_pcm_plugin_setup(snd_pcm_t *handle, snd_pcm_channel_setup_t *setup)
{
    setup->format.interleave = 1;
    setup->format.format = SND_PCM_SFMT_S16_LE;
    setup->format.rate = 48000;
    setup->format.voices = 2;
    setup->buf.block.frag_size = FRAGMENT_SIZE;
    return EOK;
}

int snd_pcm_plugin_status(snd_pcm_t *handle, snd_pcm_channel_status_t *status)
{
    status->status = SND_PCM_STATUS_RUNNING;
    return EOK;
}

int snd_pcm_plugin_prepare(snd_pcm_t *handle, int channel)
{
    playing = handle;
    return EOK;
}

int snd_pcm_plugin_flush(snd_pcm_t *handle, int channel)
{
    return EOK;
}

/* Fills the pipe or empties it, so that SDL can't write to it or can */
static void set_busy(bool value)
{
    char block[4096];

    memset(block, 0, sizeof(block));
    busy = value;
    if (busy) {
        while (write(ready_pipe[1], block, sizeof(block)) > 0) {
        }
    } else {
        while (read(ready_pipe[0], block, sizeof(block)) > 0) {
        }
    }
}

/* Returns the number of bytes that were written, with an error if there was no space for the rest */
ssize_t snd_pcm_plugin_write(snd_pcm_t *handle, const void *buffer, size_t size)
{
    size_t written = size;

    CHECK(handle == playing);
    if (num_played == sizeof(played) || (num_played == 0 && *(const Uint16 *)buffer == 0)) {
        SDL_Delay(1);
        return (ssize_t)size; /* Only keep the sound, and not the silence before it */
    }

    SDL_LockMutex(hardware_lock);
    if (max_write_size > 0) {
        written = SDL_min(written, max_write_size);
    }
    if (busy) {
        written = 0;
        ++num_busy_writes;
    }
    written = SDL_min(written, sizeof(played) - num_played);
    memcpy(&played[num_played], buffer, written);
    num_played += written;
    if (busy_after > 0 && num_played >= busy_after) {
        busy_after = 0;
        set_busy(true);
    }
    SDL_UnlockMutex(hardware_lock);
    if (written < size) {
        errno = EAGAIN;
    }
    return (ssize_t)written;
}

/* Every sample has the next higher value */
static void SDLCALL make_sound(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    static Uint16 next_sample = 1;

    while (additional_amount > 0) {
        const Uint16 samples[2] = { next_sample, (Uint16)(next_sample + 1) };
        SDL_PutAudioStreamData(stream, samples, sizeof(samples));
        next_sample += 2;
        additional_amount -= (int)sizeof(samples);
    }
}

static SDL_AudioStream *open_audio(void)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16LE, 2, 48000 };
    SDL_AudioStream *stream;

    hardware_lock = SDL_CreateMutex();
    REQUIRE(hardware_lock != NULL);
    REQUIRE(pipe2(ready_pipe, O_NONBLOCK) == 0);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "qsa", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    REQUIRE(SDL_strcmp(SDL_GetCurrentAudioDriver(), "qsa") == 0);
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, make_sound, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(playing != NULL);
    CHECK_INT(playing->card, preferred_card);
    CHECK_INT(playing->device, preferred_device);
    return stream;
}

static void close_audio(SDL_AudioStream *stream)
{
    SDL_DestroyAudioStream(stream);
    SDL_Quit();
    CHECK(playing == NULL);
    close(ready_pipe[0]);
    close(ready_pipe[1]);
    SDL_DestroyMutex(hardware_lock);
}

static size_t get_num_played(void)
{
    size_t result;

    SDL_LockMutex(hardware_lock);
    result = num_played;
    SDL_UnlockMutex(hardware_lock);
    return result;
}

/* Waits for enough data and checks that it is the whole sound. */
static void check_played_sound(void)
{
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;
    const Uint16 *samples = (const Uint16 *)(void *)played;
    const int num_samples = (int)(sizeof(played) / sizeof(*samples));
    int i;

    while (get_num_played() < sizeof(played) && SDL_GetTicks() < deadline) {
        SDL_Delay(1);
    }
    REQUIRE(get_num_played() == sizeof(played));

    CHECK_INT(samples[0], 1);
    for (i = 1; i < num_samples; ++i) {
        if (samples[i] != (Uint16)(samples[i - 1] + 1)) {
            printf("sample %d is %d after %d\n", i, samples[i], samples[i - 1]);
            CHECK(!"the sound has a gap");
            break;
        }
    }
}

/* If the device has space for a part of the data only, the rest follows later. */
static void test_partial_writes(void)
{
    SDL_AudioStream *stream;

    max_write_size = 1000;
    stream = open_audio();
    CHECK(SDL_ResumeAudioStreamDevice(stream));
    check_played_sound();
    close_audio(stream);
}

/* SDL waits for a device that has no space left, and plays all of the sound afterwards. */
static void test_busy_device(void)
{
    const Uint64 deadline = SDL_GetTicks() + TIMEOUT_MS;
    SDL_AudioStream *stream;
    bool was_busy = false;

    busy_after = sizeof(played) / 2;
    stream = open_audio();
    CHECK(SDL_ResumeAudioStreamDevice(stream));
    while (!was_busy && SDL_GetTicks() < deadline) {
        SDL_Delay(1);
        SDL_LockMutex(hardware_lock);
        was_busy = busy;
        SDL_UnlockMutex(hardware_lock);
    }
    REQUIRE(was_busy);
    SDL_Delay(100);
    SDL_LockMutex(hardware_lock);
    set_busy(false);
    CHECK_INT(num_busy_writes, 0);
    SDL_UnlockMutex(hardware_lock);
    check_played_sound();
    close_audio(stream);
}

static SDL_AssertState SDLCALL count_assertion(const SDL_AssertData *data, void *userdata)
{
    printf("assertion failed: %s\n", data->condition);
    ++*(int *)userdata;
    return SDL_ASSERTION_IGNORE;
}

/* The first device of the first card is a device like all others, and usually the only one. */
static void test_first_device(void)
{
    SDL_AudioStream *stream;
    int num_assertions = 0;

    SDL_SetAssertionHandler(count_assertion, &num_assertions);
    preferred_card = 0;
    preferred_device = 0;
    stream = open_audio();
    CHECK(SDL_ResumeAudioStreamDevice(stream));
    check_played_sound();
    close_audio(stream);
    CHECK_INT(num_assertions, 0);
    SDL_SetAssertionHandler(NULL, NULL);
}

/* An application that wants to record must not get the playback device with the same numbers. */
static void test_default_recording_device(void)
{
    SDL_AudioStream *stream = open_audio();
    const SDL_AudioDeviceID recording = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, NULL);

    CHECK(recording == 0 || !SDL_IsAudioDevicePlayback(recording));
    if (recording != 0) {
        SDL_CloseAudioDevice(recording);
    }
    close_audio(stream);
}

static const RegressionCase cases[] = {
    { "partial_writes", test_partial_writes },
    { "busy_device", test_busy_device },
    { "first_device", test_first_device },
    { "default_recording_device", test_default_recording_device },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
