/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the QNX Sound Architecture that SDL uses. The values of the constants are made up. */
#ifndef fake_asoundlib_h_
#define fake_asoundlib_h_

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct snd_pcm snd_pcm_t;

enum
{
    SND_PCM_CHANNEL_PLAYBACK,
    SND_PCM_CHANNEL_CAPTURE
};

enum
{
    SND_PCM_OPEN_PLAYBACK = 1,
    SND_PCM_OPEN_CAPTURE
};

enum
{
    SND_PCM_MODE_STREAM = 1,
    SND_PCM_MODE_BLOCK
};

enum
{
    SND_PCM_START_DATA = 1,
    SND_PCM_START_FULL
};

enum
{
    SND_PCM_STOP_STOP = 1,
    SND_PCM_STOP_ROLLOVER
};

enum
{
    SND_PCM_STATUS_READY = 1,
    SND_PCM_STATUS_PREPARED,
    SND_PCM_STATUS_RUNNING,
    SND_PCM_STATUS_UNDERRUN
};

enum
{
    SND_PCM_SFMT_S8,
    SND_PCM_SFMT_U8,
    SND_PCM_SFMT_S16_LE,
    SND_PCM_SFMT_S16_BE,
    SND_PCM_SFMT_S32_LE,
    SND_PCM_SFMT_S32_BE,
    SND_PCM_SFMT_FLOAT_LE,
    SND_PCM_SFMT_FLOAT_BE
};

typedef struct
{
    int32_t interleave;
    int32_t format;
    int32_t rate;
    int32_t voices;
} snd_pcm_format_t;

typedef struct
{
    int32_t channel;
    int32_t mode;
    snd_pcm_format_t format;
    int32_t start_mode;
    int32_t stop_mode;
    union
    {
        struct
        {
            int32_t frag_size;
            int32_t frags_min;
            int32_t frags_max;
        } block;
    } buf;
} snd_pcm_channel_params_t;

typedef struct
{
    int32_t channel;
    int32_t mode;
    snd_pcm_format_t format;
    union
    {
        struct
        {
            int32_t frag_size;
            int32_t frags;
        } block;
    } buf;
} snd_pcm_channel_setup_t;

typedef struct
{
    int32_t channel;
    int32_t mode;
    int32_t status;
} snd_pcm_channel_status_t;

const char *snd_strerror(int error);
int snd_cards_list(int *cards, int card_array_size, int *cards_over);
int snd_card_get_longname(int card, char *name, size_t size);
int snd_pcm_open(snd_pcm_t **handle, int card, int device, int mode);
int snd_pcm_open_preferred(snd_pcm_t **handle, int *rcard, int *rdevice, int mode);
int snd_pcm_close(snd_pcm_t *handle);
int snd_pcm_file_descriptor(snd_pcm_t *handle, int channel);
int snd_pcm_plugin_params(snd_pcm_t *handle, snd_pcm_channel_params_t *params);
int snd_pcm_plugin_setup(snd_pcm_t *handle, snd_pcm_channel_setup_t *setup);
int snd_pcm_plugin_status(snd_pcm_t *handle, snd_pcm_channel_status_t *status);
int snd_pcm_plugin_prepare(snd_pcm_t *handle, int channel);
int snd_pcm_plugin_flush(snd_pcm_t *handle, int channel);
ssize_t snd_pcm_plugin_write(snd_pcm_t *handle, const void *buffer, size_t size);

#endif /* fake_asoundlib_h_ */
