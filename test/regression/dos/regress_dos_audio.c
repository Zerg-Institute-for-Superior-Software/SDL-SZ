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
    default:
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

static const RegressionCase cases[] = {
    { "close_without_interrupts", close_without_interrupts },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
