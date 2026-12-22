/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Sound Blaster driver, with a fake card. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#define SDL_AUDIO_DRIVER_DOS_SOUNDBLASTER 1
#define DOSSOUNDBLASTER_bootstrap         DUMMYAUDIO_bootstrap

#include "fakedos.h"

#include "../../../src/audio/dos/SDL_dosaudio_sb.c"

#include "../regression.h"

#define CARD_PORT 0x220

static struct
{
    int version;            /* Major version of the DSP */
    int irq;                /* The interrupt that the card really uses */
    Uint8 output[2];        /* Bytes that can be read from the DSP */
    int output_count;
    Uint8 command[4];       /* The current command and its parameters */
    int command_length;
    int sample_rate;        /* As set by command 0x41 */
    int time_constant;      /* As set by command 0x40 */
    int dma_writes[256];    /* The number of writes for the ports of the DMA controllers */
    int other_writes;       /* Writes to ports that don't belong to anything */
    bool playing;
} card;

unsigned char inportb(unsigned short port)
{
    Uint8 value;

    switch (port) {
    case CARD_PORT + 0xA:
        value = card.output[0];
        card.output[0] = card.output[1];
        if (card.output_count > 0) {
            --card.output_count;
        }
        return value;
    case CARD_PORT + 0xE:
        return card.output_count > 0 ? 0x80 : 0x00;
    default:
        return 0x00;
    }
}

static void write_dsp(Uint8 value)
{
    int parameters;

    card.command[card.command_length++] = value;
    switch (card.command[0]) {
    case 0x40:
        parameters = 1;
        break;
    case 0x41:
    case 0x48:
        parameters = 2;
        break;
    case 0xB6:
        parameters = 3;
        break;
    default:
        parameters = 0;
        break;
    }
    if (card.command_length <= parameters) {
        return;
    }

    switch (card.command[0]) {
    case 0x40:
        card.time_constant = card.command[1];
        break;
    case 0x41:
        card.sample_rate = (card.command[1] << 8) | card.command[2];
        break;
    case 0xB6:
    case 0x1C:
        card.playing = true;
        break;
    case 0xDA:
        card.playing = false;
        break;
    case 0xE1:
        card.output[0] = (Uint8)card.version;
        card.output[1] = 5;
        card.output_count = 2;
        break;
    default:
        break;
    }
    card.command_length = 0;
}

void outportb(unsigned short port, unsigned char data)
{
    switch (port) {
    case CARD_PORT + 0x6:
        if (data == 0) {
            card.output[0] = 0xAA;
            card.output_count = 1;
            card.command_length = 0;
        }
        break;
    case CARD_PORT + 0xC:
        write_dsp(data);
        break;
    case CARD_PORT + 0x4:
    case CARD_PORT + 0x5:
    case PIC1_COMMAND:
    case PIC1_DATA:
    case PIC2_COMMAND:
    case PIC2_DATA:
        break;
    default:
        if (port <= 0x0F || (port >= 0x80 && port <= 0x8F) || (port >= 0xC0 && port <= 0xDF)) {
            ++card.dma_writes[port];
        } else {
            ++card.other_writes;
        }
        break;
    }
}

static SDL_AtomicInt closing;

/* Only the audio thread calls this. The card is done with a buffer whenever it does. */
void DOS_Yield(void)
{
    static int yields_while_closing = 0;

    SDL_Delay(1);
    if (card.playing && fake_vector_hooked[DOS_IRQToVector(card.irq)]) {
        SoundBlasterIRQHandler();
    }
    if (SDL_GetAtomicInt(&closing) && ++yields_while_closing > 5000) {
        printf("the audio thread doesn't stop\n");
        fflush(stdout);
        _Exit(1);
    }
}

static void init_audio(int version, int irq, const char *blaster)
{
    SDL_zero(card);
    card.version = version;
    card.irq = irq;
    soundblaster_base_port = -1;
    soundblaster_irq = -1;
    soundblaster_dma_channel = -1;
    soundblaster_highdma_channel = -1;

    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "soundblaster", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "BLASTER", blaster, true));
}

static void close_without_interrupts(void)
{
    static const int card_irqs[] = { 7, 5 };
    int i;

    for (i = 0; i < SDL_arraysize(card_irqs); ++i) {
        SDL_AudioDeviceID device;

        init_audio(4, card_irqs[i], "A220 I7 D1 H5");
        REQUIRE(SDL_Init(SDL_INIT_AUDIO));
        device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        REQUIRE(device != 0);
        SDL_Delay(50);
        SDL_SetAtomicInt(&closing, 1);
        SDL_CloseAudioDevice(device);
        SDL_SetAtomicInt(&closing, 0);
        CHECK(!card.playing);
        SDL_Quit();
    }
}

/* Never reuses memory, to find blocks that are freed twice */
typedef union BlockHeader
{
    struct
    {
        size_t size;
        bool freed;
        union BlockHeader *next;
    } info;
    Uint64 alignment[4];
} BlockHeader;

static BlockHeader *freed_blocks; /* for leak checkers, these blocks aren't lost */
static SDL_SpinLock freed_blocks_lock;
static SDL_AtomicInt double_frees;

static void *SDLCALL checked_calloc(size_t count, size_t size)
{
    BlockHeader *header = (BlockHeader *)calloc(1, sizeof(*header) + count * size);
    if (!header) {
        return NULL;
    }
    header->info.size = count * size;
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
        SDL_LockSpinlock(&freed_blocks_lock);
        if (header->info.freed) {
            SDL_AddAtomicInt(&double_frees, 1);
        } else {
            header->info.freed = true;
            header->info.next = freed_blocks;
            freed_blocks = header;
            memset(memory, 0, header->info.size);
        }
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

static void missing_dma_channel(void)
{
    static const struct
    {
        int version;
        const char *blaster;
        const char *error;      /* NULL if the card can be opened */
    } tests[] = {
        { 4, "A220 I5 D1", "No high (16-bit) DMA channel configured in BLASTER environment variable" },
        { 3, "A220 I5 H5", "No low (8-bit) DMA channel configured in BLASTER environment variable" },
        { 4, "A220 I5 H5", NULL },
        { 3, "A220 I5 D1", NULL },
    };
    int i;

    REQUIRE(SDL_SetMemoryFunctions(checked_malloc, checked_calloc, checked_realloc, checked_free));
    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_AudioDeviceID device;

        printf("DSP %d, BLASTER=%s\n", tests[i].version, tests[i].blaster);
        init_audio(tests[i].version, 5, tests[i].blaster);
        REQUIRE(SDL_Init(SDL_INIT_AUDIO));
        device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        if (tests[i].error) {
            CHECK(device == 0);
            CHECK(SDL_strcmp(SDL_GetError(), tests[i].error) == 0);
        } else {
            CHECK(device != 0);
        }
        SDL_CloseAudioDevice(device);
        SDL_Quit();
        CHECK_INT(SDL_GetAtomicInt(&double_frees), 0);
        CHECK_INT(fake_dos_memory_blocks, 0);
    }
}

static void invalid_blaster_values(void)
{
    static const struct
    {
        int version;
        const char *blaster;
        int ports[7];           /* The DMA registers that must be used, none if this can't be opened */
    } tests[] = {
        /* 16-bit audio needs one of the DMA channels 5 to 7 */
        { 4, "A220 I5 D1 H9", { 0 } },
        { 4, "A220 I5 D1 H8", { 0 } },
        { 4, "A220 I5 D1 H4", { 0 } },
        { 4, "A220 I5 D1 H1", { 0 } },
        { 4, "A220 I5 D1 H5", { 0xD4, 0xD6, 0xD8, 0x8B, 0xC4, 0xC6 } },
        { 4, "A220 I5 D1 H6", { 0xD4, 0xD6, 0xD8, 0x89, 0xC8, 0xCA } },
        { 4, "A220 I5 D1 H7", { 0xD4, 0xD6, 0xD8, 0x8A, 0xCC, 0xCE } },
        /* 8-bit audio needs one of the DMA channels 0 to 3 */
        { 3, "A220 I5 D4 H5", { 0 } },
        { 3, "A220 I5 D5 H5", { 0 } },
        { 3, "A220 I5 D1 H5", { 0x0A, 0x0B, 0x0C, 0x83, 0x02, 0x03 } },
        { 3, "A220 I5 D3 H5", { 0x0A, 0x0B, 0x0C, 0x82, 0x06, 0x07 } },
        /* The interrupts are 0 to 15, and 0 is the timer */
        { 4, "A220 I16 D1 H5", { 0 } },
        { 4, "A220 I0 D1 H5", { 0 } },
        { 4, "A220 I15 D1 H5", { 0xD4, 0xD6, 0xD8, 0x8B, 0xC4, 0xC6 } },
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const bool valid = (tests[i].ports[0] != 0);
        SDL_AudioDeviceID device = 0;

        printf("DSP %d, BLASTER=%s\n", tests[i].version, tests[i].blaster);
        init_audio(tests[i].version, 5, tests[i].blaster);
        if (SDL_Init(SDL_INIT_AUDIO)) {
            device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
        }
        CHECK_INT(device != 0, valid);
        CHECK_INT(card.playing, valid);
        CHECK_INT(card.other_writes, 0);
        for (j = 0; j < SDL_arraysize(tests[i].ports) && tests[i].ports[j]; ++j) {
            CHECK(card.dma_writes[tests[i].ports[j]] > 0);
            card.dma_writes[tests[i].ports[j]] = 0;
        }
        for (j = 0; j < SDL_arraysize(card.dma_writes); ++j) {
            CHECK_INT(card.dma_writes[j], 0);
        }
        SDL_Quit();
    }
}

static void frequency(void)
{
    static const struct
    {
        int version;
        int requested;
        int expected;
    } tests[] = {
        /* The Sound Blaster 16 supports 5000 to 44100 Hz */
        { 4, 1000, 5000 },
        { 4, 5000, 5000 },
        { 4, 11025, 11025 },
        { 4, 44100, 44100 },
        { 4, 48000, 44100 },
        { 4, 96000, 44100 },
        { 4, 192000, 44100 },
        /* Sound Blaster Pro and 2.0, SDL uses at most 22050 Hz for them */
        { 3, 1000, 4000 },
        { 3, 4000, 4000 },
        { 3, 11025, 11025 },
        { 3, 96000, 22050 },
        { 2, 1000, 4000 },
        { 2, 4000, 4000 },
        { 2, 22050, 22050 },
        { 2, 44100, 22050 },
    };
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 0 };
        SDL_AudioDeviceID device;
        int programmed;

        printf("DSP %d, %d Hz\n", tests[i].version, tests[i].requested);
        init_audio(tests[i].version, 5, "A220 I5 D1 H5");
        REQUIRE(SDL_Init(SDL_INIT_AUDIO));
        spec.freq = tests[i].requested;
        device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        REQUIRE(device != 0);
        REQUIRE(SDL_GetAudioDeviceFormat(device, &spec, NULL));
        CHECK_INT(spec.freq, tests[i].expected);
        if (tests[i].version >= 4) {
            CHECK_INT(card.sample_rate, tests[i].expected);
        } else {
            /* The time constant is the length of a sample in microseconds, so this isn't exact */
            programmed = 1000000 / (256 - card.time_constant) / spec.channels;
            CHECK(SDL_abs(programmed - tests[i].expected) <= tests[i].expected / 25);
        }
        SDL_CloseAudioDevice(device);
        SDL_Quit();
    }
}

static const RegressionCase cases[] = {
    { "close_without_interrupts", close_without_interrupts },
    { "missing_dma_channel", missing_dma_channel },
    { "invalid_blaster_values", invalid_blaster_values },
    { "frequency", frequency },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
