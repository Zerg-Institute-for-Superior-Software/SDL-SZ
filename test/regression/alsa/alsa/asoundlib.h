/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A stand-in for <alsa/asoundlib.h> with only what SDL_alsa_audio.c uses, see fakealsa.c */

#ifndef fake_asoundlib_h_
#define fake_asoundlib_h_

#include <alloca.h>
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct snd_pcm snd_pcm_t;
typedef struct snd_ctl snd_ctl_t;
typedef struct snd_pcm_hw_params snd_pcm_hw_params_t;
typedef struct snd_pcm_sw_params snd_pcm_sw_params_t;
typedef struct snd_pcm_info snd_pcm_info_t;
typedef struct snd_ctl_card_info snd_ctl_card_info_t;
typedef unsigned long snd_pcm_uframes_t;
typedef long snd_pcm_sframes_t;

typedef enum
{
    SND_PCM_STREAM_PLAYBACK = 0,
    SND_PCM_STREAM_CAPTURE
} snd_pcm_stream_t;

#define SND_PCM_NONBLOCK 0x00000001

typedef enum
{
    SND_PCM_ACCESS_RW_INTERLEAVED = 3
} snd_pcm_access_t;

typedef enum
{
    SND_PCM_FORMAT_S8 = 0,
    SND_PCM_FORMAT_U8,
    SND_PCM_FORMAT_S16_LE,
    SND_PCM_FORMAT_S16_BE,
    SND_PCM_FORMAT_S32_LE = 10,
    SND_PCM_FORMAT_S32_BE,
    SND_PCM_FORMAT_FLOAT_LE = 14,
    SND_PCM_FORMAT_FLOAT_BE
} snd_pcm_format_t;

typedef enum
{
    SND_PCM_STATE_OPEN = 0,
    SND_PCM_STATE_SETUP,
    SND_PCM_STATE_PREPARED,
    SND_PCM_STATE_RUNNING,
    SND_PCM_STATE_XRUN,
    SND_PCM_STATE_DRAINING,
    SND_PCM_STATE_PAUSED,
    SND_PCM_STATE_SUSPENDED,
    SND_PCM_STATE_DISCONNECTED
} snd_pcm_state_t;

enum snd_pcm_chmap_type
{
    SND_CHMAP_TYPE_NONE = 0,
    SND_CHMAP_TYPE_FIXED,
    SND_CHMAP_TYPE_VAR,
    SND_CHMAP_TYPE_PAIRED
};

enum snd_pcm_chmap_position
{
    SND_CHMAP_UNKNOWN = 0,
    SND_CHMAP_NA,
    SND_CHMAP_MONO,
    SND_CHMAP_FL,
    SND_CHMAP_FR,
    SND_CHMAP_RL,
    SND_CHMAP_RR,
    SND_CHMAP_FC,
    SND_CHMAP_LFE,
    SND_CHMAP_SL,
    SND_CHMAP_SR,
    SND_CHMAP_RC,
    SND_CHMAP_FLC,
    SND_CHMAP_FRC
};

typedef struct snd_pcm_chmap
{
    unsigned int channels;
    unsigned int pos[0];
} snd_pcm_chmap_t;

typedef struct snd_pcm_chmap_query
{
    enum snd_pcm_chmap_type type;
    snd_pcm_chmap_t map;
} snd_pcm_chmap_query_t;

#define snd_pcm_hw_params_alloca(ptr)                                   \
    do {                                                                \
        *(ptr) = (snd_pcm_hw_params_t *)alloca(snd_pcm_hw_params_sizeof()); \
        memset(*(ptr), 0, snd_pcm_hw_params_sizeof());                  \
    } while (0)

#define snd_pcm_sw_params_alloca(ptr)                                   \
    do {                                                                \
        *(ptr) = (snd_pcm_sw_params_t *)alloca(snd_pcm_sw_params_sizeof()); \
        memset(*(ptr), 0, snd_pcm_sw_params_sizeof());                  \
    } while (0)

extern const char *snd_strerror(int errnum);

extern int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode);
extern int snd_pcm_close(snd_pcm_t *pcm);
extern int snd_pcm_nonblock(snd_pcm_t *pcm, int nonblock);
extern int snd_pcm_prepare(snd_pcm_t *pcm);
extern int snd_pcm_reset(snd_pcm_t *pcm);
extern int snd_pcm_start(snd_pcm_t *pcm);
extern int snd_pcm_drain(snd_pcm_t *pcm);
extern int snd_pcm_wait(snd_pcm_t *pcm, int timeout);
extern int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent);
extern snd_pcm_state_t snd_pcm_state(snd_pcm_t *pcm);
extern snd_pcm_sframes_t snd_pcm_avail(snd_pcm_t *pcm);
extern snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *buffer, snd_pcm_uframes_t size);
extern snd_pcm_sframes_t snd_pcm_readi(snd_pcm_t *pcm, void *buffer, snd_pcm_uframes_t size);

extern size_t snd_pcm_hw_params_sizeof(void);
extern void snd_pcm_hw_params_copy(snd_pcm_hw_params_t *dst, const snd_pcm_hw_params_t *src);
extern int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *params);
extern int snd_pcm_hw_free(snd_pcm_t *pcm);
extern int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *params);
extern int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_access_t access);
extern int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_format_t val);
extern int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int val);
extern int snd_pcm_hw_params_set_channels_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val);
extern int snd_pcm_hw_params_get_channels(const snd_pcm_hw_params_t *params, unsigned int *val);
extern int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir);
extern int snd_pcm_hw_params_set_period_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val, int *dir);
extern int snd_pcm_hw_params_get_period_size(const snd_pcm_hw_params_t *params, snd_pcm_uframes_t *frames, int *dir);
extern int snd_pcm_hw_params_set_periods_min(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir);
extern int snd_pcm_hw_params_set_periods_first(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir);
extern int snd_pcm_hw_params_get_periods(const snd_pcm_hw_params_t *params, unsigned int *val, int *dir);
extern int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val);
extern int snd_pcm_hw_params_get_buffer_size(const snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val);

extern size_t snd_pcm_sw_params_sizeof(void);
extern int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *params);
extern int snd_pcm_sw_params(snd_pcm_t *pcm, snd_pcm_sw_params_t *params);
extern int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *params, snd_pcm_uframes_t val);
extern int snd_pcm_sw_params_set_avail_min(snd_pcm_t *pcm, snd_pcm_sw_params_t *params, snd_pcm_uframes_t val);

extern snd_pcm_chmap_query_t **snd_pcm_query_chmaps(snd_pcm_t *pcm);
extern void snd_pcm_free_chmaps(snd_pcm_chmap_query_t **maps);
extern int snd_pcm_set_chmap(snd_pcm_t *pcm, const snd_pcm_chmap_t *map);
extern int snd_pcm_chmap_print(const snd_pcm_chmap_t *map, size_t maxlen, char *buf);

extern int snd_device_name_hint(int card, const char *iface, void ***hints);
extern char *snd_device_name_get_hint(const void *hint, const char *id);
extern int snd_device_name_free_hint(void **hints);

extern int snd_card_next(int *card);
extern int snd_ctl_open(snd_ctl_t **ctl, const char *name, int mode);
extern int snd_ctl_close(snd_ctl_t *ctl);
extern int snd_ctl_card_info(snd_ctl_t *ctl, snd_ctl_card_info_t *info);
extern int snd_ctl_pcm_next_device(snd_ctl_t *ctl, int *device);
extern int snd_ctl_pcm_info(snd_ctl_t *ctl, snd_pcm_info_t *info);

extern size_t snd_ctl_card_info_sizeof(void);
extern void snd_ctl_card_info_clear(snd_ctl_card_info_t *obj);
extern int snd_ctl_card_info_get_card(const snd_ctl_card_info_t *obj);
extern const char *snd_ctl_card_info_get_id(const snd_ctl_card_info_t *obj);
extern const char *snd_ctl_card_info_get_name(const snd_ctl_card_info_t *obj);

extern size_t snd_pcm_info_sizeof(void);
extern void snd_pcm_info_set_device(snd_pcm_info_t *obj, unsigned int val);
extern void snd_pcm_info_set_subdevice(snd_pcm_info_t *obj, unsigned int val);
extern void snd_pcm_info_set_stream(snd_pcm_info_t *obj, snd_pcm_stream_t val);
extern const char *snd_pcm_info_get_name(const snd_pcm_info_t *obj);
extern const char *snd_pcm_info_get_subdevice_name(const snd_pcm_info_t *obj);
extern unsigned int snd_pcm_info_get_subdevices_count(const snd_pcm_info_t *obj);

#endif /* fake_asoundlib_h_ */
