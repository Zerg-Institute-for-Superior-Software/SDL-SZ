/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The N-Gage audio driver. It takes the place of the dummy driver. */

#include "../../../src/audio/ngage/SDL_ngageaudio.cpp"

#include "../regression.h"

/* Memory with guards, which is never used again */

#define GUARD_SIZE 4096
#define GUARD_BYTE 0xA5

typedef union BlockHeader
{
    struct
    {
        size_t size;
        SDL_AtomicInt freed;
        union BlockHeader *next;
    } info;
    Uint64 alignment[4];
} BlockHeader;

static BlockHeader *freed_blocks; /* for leak checkers, these blocks aren't lost */
static SDL_SpinLock freed_blocks_lock;
static SDL_AtomicInt overflows;
static SDL_AtomicInt double_frees;
static SDL_AtomicInt allocations_left; /* the last one of these fails, 0 for no limit */

static void *SDLCALL checked_calloc(size_t count, size_t size)
{
    BlockHeader *header;

    if (SDL_GetAtomicInt(&allocations_left) > 0 && SDL_AddAtomicInt(&allocations_left, -1) == 1) {
        return NULL;
    }
    header = (BlockHeader *)calloc(1, sizeof(*header) + count * size + GUARD_SIZE);
    if (!header) {
        return NULL;
    }
    header->info.size = count * size;
    memset((Uint8 *)(header + 1) + header->info.size, GUARD_BYTE, GUARD_SIZE);
    return header + 1;
}

static void *SDLCALL checked_malloc(size_t size)
{
    return checked_calloc(1, size);
}

static void SDLCALL checked_free(void *memory)
{
    if (memory) {
        BlockHeader *header = (BlockHeader *)memory - 1;
        const Uint8 *guard = (const Uint8 *)memory + header->info.size;
        int i;

        if (SDL_SetAtomicInt(&header->info.freed, 1)) {
            SDL_AddAtomicInt(&double_frees, 1);
            return;
        }
        for (i = 0; i < GUARD_SIZE; ++i) {
            if (guard[i] != GUARD_BYTE) {
                SDL_AddAtomicInt(&overflows, 1);
                break;
            }
        }
        memset(memory, 0, header->info.size);
        SDL_LockSpinlock(&freed_blocks_lock);
        header->info.next = freed_blocks;
        freed_blocks = header;
        SDL_UnlockSpinlock(&freed_blocks_lock);
    }
}

static void *SDLCALL checked_realloc(void *memory, size_t size)
{
    void *result = checked_malloc(size);
    if (result && memory) {
        const size_t old_size = ((BlockHeader *)memory - 1)->info.size;
        memcpy(result, memory, SDL_min(size, old_size));
        checked_free(memory);
    }
    return result;
}

/* The phone. The audio threads run for as long as the app does, see E32Main() and ShutdownApp(). */

static SDL_AtomicInt buffers_played;
static SDL_AtomicInt last_length;
static SDL_AtomicInt last_sample;

void FakePlayAudio(const TUint8 *data, TInt length)
{
    SDL_SetAtomicInt(&last_length, length);
    SDL_SetAtomicInt(&last_sample, (Sint16)SDL_Swap16LE(*(const Uint16 *)(data + (length / 4) * 2)));
    SDL_AddAtomicInt(&buffers_played, 1);
}

static void start_app(void)
{
    static TInt latency = 225;

    SDL_SetHint(SDL_HINT_AUDIO_NGAGE_PROCESS_TICK, "1");
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "N-Gage", SDL_HINT_OVERRIDE);
    InitAudio(&latency);
    while (!AudioIsReady()) {
        SDL_Delay(1);
    }
}

static void quit_app(void)
{
    DeinitAudio();
    SDL_Quit();
}

static bool wait_for_buffers(int count)
{
    const int end = SDL_GetAtomicInt(&buffers_played) + count;
    const Uint64 timeout = SDL_GetTicks() + 5000;

    while (SDL_GetAtomicInt(&buffers_played) < end) {
        if (SDL_GetTicks() > timeout) {
            return false;
        }
        SDL_Delay(1);
    }
    return true;
}

/* Plays a constant level, 0.5 of the maximum */
static SDL_AudioStream *open_stream(const SDL_AudioSpec *spec)
{
    static float samples[4096];
    const SDL_AudioSpec level_spec = { SDL_AUDIO_F32, 1, 8000 };
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, spec, NULL, NULL);
    int i;

    REQUIRE(stream != NULL);
    for (i = 0; i < (int)SDL_arraysize(samples); ++i) {
        samples[i] = 0.5f;
    }
    REQUIRE(SDL_SetAudioStreamFormat(stream, &level_spec, NULL));
    for (i = 0; i < 10; ++i) {
        REQUIRE(SDL_PutAudioStreamData(stream, samples, sizeof(samples)));
    }
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    return stream;
}

/* The device always plays 16-bit mono at 8000 Hz */
static void buffer_size(void)
{
    static const SDL_AudioSpec specs[] = {
        { SDL_AUDIO_U8, 1, 8000 },
        { SDL_AUDIO_S8, 1, 48000 },
        { SDL_AUDIO_S16, 1, 8000 },
        { SDL_AUDIO_S16, 2, 44100 },
        { SDL_AUDIO_F32, 2, 96000 },
    };
    int i;

    REQUIRE(SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free));
    for (i = 0; i < (int)SDL_arraysize(specs); ++i) {
        SDL_AudioSpec spec;
        int frames = 0;

        printf("%s, %d channels, %d Hz\n", SDL_GetAudioFormatName(specs[i].format), specs[i].channels, specs[i].freq);
        start_app();
        REQUIRE(SDL_Init(SDL_INIT_AUDIO));
        open_stream(&specs[i]);
        REQUIRE(wait_for_buffers(3));
        CHECK(SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &frames));
        CHECK_INT(spec.format, SDL_AUDIO_S16LE);
        CHECK_INT(spec.channels, 1);
        CHECK_INT(spec.freq, 8000);
        CHECK_INT(SDL_GetAtomicInt(&last_length), frames * 2);
        CHECK(SDL_abs(SDL_GetAtomicInt(&last_sample) - 0x4000) < 0x100);
        quit_app();
        CHECK_INT(SDL_SetAtomicInt(&overflows, 0), 0);
    }
}

static void out_of_memory(void)
{
    SDL_AudioDeviceID device = 0;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free));
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "N-Gage", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    for (i = 1; !device; ++i) {
        REQUIRE(i < 100);
        printf("allocation %d fails\n", i);
        SDL_ClearError();
        SDL_SetAtomicInt(&allocations_left, i);
        device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        if (SDL_SetAtomicInt(&allocations_left, 0) == 0) {
            CHECK(device == 0);
            CHECK(SDL_strcmp(SDL_GetError(), "Out of memory") == 0);
        } else {
            CHECK(device != 0);
        }
        CHECK_INT(SDL_SetAtomicInt(&double_frees, 0), 0);
    }
    CHECK(i > 4); /* the device, its data and two buffers */
    SDL_CloseAudioDevice(device);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&double_frees), 0);
}

static const RegressionCase cases[] = {
    { "buffer_size", buffer_size },
    { "out_of_memory", out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
