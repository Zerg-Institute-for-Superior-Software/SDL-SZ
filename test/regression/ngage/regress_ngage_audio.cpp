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

extern "C" {
#include "SDL_internal.h"
#include "../../../src/audio/SDL_sysaudio.h"
#include "../../../src/audio/ngage/SDL_ngageaudio.h"
}

static bool IterateHook(SDL_AudioDevice *device);
static SDL_AudioDevice *GetDeviceHook(void);
#define SDL_PlaybackAudioThreadIterate IterateHook
#define NGAGE_GetAudioDeviceAddr       GetDeviceHook
#include "../../../src/audio/ngage/SDL_ngageaudio.cpp"
#undef SDL_PlaybackAudioThreadIterate
#undef NGAGE_GetAudioDeviceAddr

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

static bool is_freed(const void *memory)
{
    return SDL_GetAtomicInt(&((BlockHeader *)memory - 1)->info.freed) != 0;
}

/* The phone. The audio threads run for as long as the app does, see E32Main() and ShutdownApp(). */

static SDL_AtomicInt hold_mixer;    /* The threads wait for a while before they go on */
static SDL_AtomicInt hold_player;
static SDL_AtomicInt held;
static SDL_AtomicInt uses_after_free;
static SDL_AtomicInt buffers_played;
static SDL_AtomicInt last_length;
static SDL_AtomicInt last_sample;
static SDL_AtomicInt switch_threads_often; /* Often runs the mixer when the player gets the device */
static SDL_AtomicInt buffers_mixed;
static SDL_AtomicInt next_sample; /* If this isn't zero, the app plays 1, 2, 3... */
static SDL_AtomicInt wrong_buffers;

/* Returns false if the memory is or gets freed */
static bool can_use(const void *memory, SDL_AtomicInt *hold)
{
    int i;

    if (SDL_GetAtomicInt(hold)) {
        SDL_SetAtomicInt(&held, 1);
        for (i = 0; i < 200 && !is_freed(memory); ++i) {
            User::After(1000);
        }
    }
    if (is_freed(memory)) {
        SDL_AddAtomicInt(&uses_after_free, 1);
        return false;
    }
    return true;
}

static bool IterateHook(SDL_AudioDevice *device)
{
    bool result = can_use(device, &hold_mixer) && SDL_PlaybackAudioThreadIterate(device);
    SDL_AddAtomicInt(&buffers_mixed, 1);
    return result;
}

static SDL_AudioDevice *GetDeviceHook(void)
{
    static int calls;

    if (SDL_GetAtomicInt(&switch_threads_often) && fake_current_thread->iFunction == AudioThreadCB && ++calls % 3 != 0) {
        const int mixed = SDL_GetAtomicInt(&buffers_mixed);
        int i;

        for (i = 0; i < 20 && SDL_GetAtomicInt(&buffers_mixed) == mixed; ++i) {
            User::After(1000);
        }
    }
    return NGAGE_GetAudioDeviceAddr();
}

static int get_sample(const TUint8 *data, int index)
{
    return (Sint16)SDL_Swap16LE(((const Uint16 *)data)[index]);
}

void FakePlayAudio(const TUint8 *data, TInt length)
{
    if (!can_use(data, &hold_player)) {
        return;
    }
    SDL_SetAtomicInt(&last_length, length);
    SDL_SetAtomicInt(&last_sample, get_sample(data, length / 4));
    if (SDL_GetAtomicInt(&next_sample)) {
        const int expected = SDL_GetAtomicInt(&next_sample);
        const int first = get_sample(data, 0);

        if (first != expected && (first != 0 || expected != 1)) { /* It's silent until the stream starts */
            printf("a buffer starts with sample %d instead of %d\n", first, expected);
            SDL_AddAtomicInt(&wrong_buffers, 1);
        }
        SDL_SetAtomicInt(&next_sample, get_sample(data, length / 2 - 1) + 1);
    }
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

static void wait_until_held(SDL_AtomicInt *hold)
{
    const Uint64 timeout = SDL_GetTicks() + 5000;

    SDL_SetAtomicInt(&held, 0);
    SDL_SetAtomicInt(hold, 1);
    while (!SDL_GetAtomicInt(&held)) {
        REQUIRE(SDL_GetTicks() < timeout);
        SDL_Delay(1);
    }
}

/* The audio threads don't end when the app closes the device */
static void restart_subsystem(void)
{
    static const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, 8000 };
    static const struct
    {
        const char *name;
        SDL_AtomicInt *hold;
    } tests[] = {
        { "audio threads that wait", NULL },
        { "audio thread that is about to mix", &hold_mixer },
        { "audio thread that writes a buffer", &hold_player },
        { "audio threads that wait", NULL },
    };
    int i;

    REQUIRE(SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free));
    start_app();
    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        printf("%s\n", tests[i].name);
        REQUIRE(SDL_Init(SDL_INIT_AUDIO));
        SDL_SetAtomicInt(&last_sample, 0);
        open_stream(&spec);
        REQUIRE(wait_for_buffers(3));
        CHECK_INT(SDL_GetAtomicInt(&last_sample), 0x4000);
        if (tests[i].hold) {
            wait_until_held(tests[i].hold);
        }
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDL_SetAtomicInt(&hold_mixer, 0);
        SDL_SetAtomicInt(&hold_player, 0);
        SDL_Delay(50);
        CHECK_INT(SDL_SetAtomicInt(&uses_after_free, 0), 0);
    }

    printf("audio thread that is killed while it uses the device\n");
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    open_stream(&spec);
    REQUIRE(wait_for_buffers(3));
    wait_until_held(&hold_mixer);
    quit_app();
    CHECK_INT(SDL_GetAtomicInt(&uses_after_free), 0);
}

/* The audio threads run in every app, even if it doesn't play anything */
static void quit_without_device(void)
{
    static const Uint32 flags[] = { 0, SDL_INIT_AUDIO };
    int i;

    for (i = 0; i < (int)SDL_arraysize(flags); ++i) {
        printf("SDL_Init(0x%x)\n", (unsigned int)flags[i]);
        start_app();
        REQUIRE(SDL_Init(flags[i]));
        SDL_Delay(100); /* The threads wait for a device */
        quit_app();
        CHECK(!SDL_WasInit(0));
    }
}

/* The system can switch between the audio threads at any time. Every buffer has to be played once. */
static void switch_threads(void)
{
    static const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, 8000 };
    static Sint16 samples[32000];
    SDL_AudioStream *stream;
    int i;

    for (i = 0; i < (int)SDL_arraysize(samples); ++i) {
        samples[i] = (Sint16)(i + 1);
    }

    REQUIRE(SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free));
    start_app();
    REQUIRE(SDL_Init(SDL_INIT_AUDIO));
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    REQUIRE(stream != NULL);
    REQUIRE(SDL_PutAudioStreamData(stream, samples, sizeof(samples)));
    SDL_SetAtomicInt(&next_sample, 1);
    SDL_SetAtomicInt(&switch_threads_often, 1);
    REQUIRE(SDL_ResumeAudioStreamDevice(stream));
    REQUIRE(wait_for_buffers(10));
    CHECK(SDL_GetAtomicInt(&next_sample) > 1);
    CHECK_INT(SDL_GetAtomicInt(&wrong_buffers), 0);
    quit_app();
}

static const RegressionCase cases[] = {
    { "buffer_size", buffer_size },
    { "out_of_memory", out_of_memory },
    { "restart_subsystem", restart_subsystem },
    { "quit_without_device", quit_without_device },
    { "switch_threads", switch_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
