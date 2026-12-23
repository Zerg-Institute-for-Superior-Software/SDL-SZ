/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakealsa.h"

#include <pthread.h>
#include <stdio.h>

struct snd_pcm_hw_params
{
    unsigned int channels;
    snd_pcm_uframes_t period_size;
    unsigned int periods;
};

struct snd_pcm_sw_params
{
    snd_pcm_uframes_t start_threshold;
};

struct snd_pcm
{
    struct snd_pcm *next;
    int card;
    snd_pcm_stream_t stream;
    snd_pcm_state_t state;
    struct snd_pcm_hw_params hw;
    float recorded[FAKEALSA_MAX_FRAMES * FAKEALSA_MAX_CHANNELS];
    snd_pcm_uframes_t num_recorded;
};

struct snd_ctl
{
    bool open;
    int card;
};

struct snd_ctl_card_info
{
    int card;
    char id[16];
    char name[32];
};

struct snd_pcm_info
{
    unsigned int device;
    unsigned int subdevice;
    unsigned int num_subdevices;
    snd_pcm_stream_t stream;
    char name[256]; /* the real one is large, too */
};

FakeALSA fakealsa;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static snd_pcm_t *pcms; /* the one that was opened last comes first */
static snd_ctl_t ctls[64];
static int next_ctl;
static float played_frame[FAKEALSA_MAX_CHANNELS];
static bool has_played_frame;

static bool IsFailing(FakeALSACall call)
{
    if (fakealsa.failing_call != call || fakealsa.num_calls_until_failure-- > 0) {
        return false;
    }
    fakealsa.failing_call = FAKEALSA_NONE;
    return true;
}

/* Returns NULL if the card was unplugged. */
static const FakeALSACard *GetCard(const snd_ctl_t *ctl, FakeALSACall call)
{
    if (!ctl->open) {
        fakealsa.num_errors++;
        return NULL;
    }
    if (ctl->card == fakealsa.failing_card && IsFailing(call)) {
        FakeALSA_Unplug(ctl->card);
    }
    return fakealsa.cards[ctl->card].id ? &fakealsa.cards[ctl->card] : NULL;
}

const char *snd_strerror(int errnum)
{
    return strerror(-errnum);
}

/* PCM devices */

int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t stream, int mode)
{
    const char *id = strstr(name, "CARD=");
    snd_pcm_t *result;
    int card = 0;

    (void)mode;
    if (id) {
        const size_t len = strcspn(id + 5, ",");
        for (card = 0; card < FAKEALSA_MAX_CARDS; card++) {
            const char *card_id = fakealsa.cards[card].id;
            if (card_id && strlen(card_id) == len && strncmp(card_id, id + 5, len) == 0) {
                break;
            }
        }
    }
    if (card == FAKEALSA_MAX_CARDS || !fakealsa.cards[card].id) {
        return -ENODEV;
    }

    result = (snd_pcm_t *)calloc(1, sizeof(*result));
    result->card = card;
    result->stream = stream;
    result->state = SND_PCM_STATE_OPEN;
    pthread_mutex_lock(&lock);
    result->next = pcms;
    pcms = result;
    fakealsa.num_open_pcms++;
    pthread_mutex_unlock(&lock);
    *pcm = result;
    return 0;
}

int snd_pcm_close(snd_pcm_t *pcm)
{
    snd_pcm_t **link;

    pthread_mutex_lock(&lock);
    for (link = &pcms; *link != pcm; link = &(*link)->next) {
    }
    *link = pcm->next;
    fakealsa.num_open_pcms--;
    pthread_mutex_unlock(&lock);
    free(pcm);
    return 0;
}

int snd_pcm_nonblock(snd_pcm_t *pcm, int nonblock)
{
    (void)pcm;
    (void)nonblock;
    return 0;
}

/* Returns 0 if the device can be used, or the error code for its state. Needs the lock. */
static int CheckState(const snd_pcm_t *pcm)
{
    switch (pcm->state) {
    case SND_PCM_STATE_PREPARED:
    case SND_PCM_STATE_RUNNING:
        return 0;
    case SND_PCM_STATE_XRUN:
        return -EPIPE;
    case SND_PCM_STATE_SUSPENDED:
        return -ESTRPIPE;
    case SND_PCM_STATE_DISCONNECTED:
        return -ENODEV;
    default:
        return -EBADFD;
    }
}

int snd_pcm_prepare(snd_pcm_t *pcm)
{
    int result = 0;

    pthread_mutex_lock(&lock);
    if (pcm->state == SND_PCM_STATE_DISCONNECTED) {
        result = -ENODEV;
    } else if (pcm->state == SND_PCM_STATE_OPEN) {
        result = -EBADFD;
    } else {
        pcm->state = SND_PCM_STATE_PREPARED;
        pcm->num_recorded = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int snd_pcm_reset(snd_pcm_t *pcm)
{
    int result;

    pthread_mutex_lock(&lock);
    result = CheckState(pcm);
    if (result == 0) {
        pcm->num_recorded = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int snd_pcm_start(snd_pcm_t *pcm)
{
    int result;

    pthread_mutex_lock(&lock);
    result = CheckState(pcm);
    if (result == 0) {
        if (pcm->state != SND_PCM_STATE_PREPARED) {
            result = -EBADFD;
        } else if (pcm->stream == SND_PCM_STREAM_PLAYBACK) {
            result = -EPIPE; /* there is nothing to play */
        } else {
            pcm->state = SND_PCM_STATE_RUNNING;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int snd_pcm_drain(snd_pcm_t *pcm)
{
    (void)pcm;
    return 0;
}

int snd_pcm_wait(snd_pcm_t *pcm, int timeout)
{
    (void)pcm;
    (void)timeout;
    return 1;
}

int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent)
{
    (void)silent;
    if (err == -EINTR) {
        return 0;
    } else if (err == -EPIPE) {
        return snd_pcm_prepare(pcm);
    } else if (err == -ESTRPIPE) {
        if (fakealsa.can_resume) {
            pthread_mutex_lock(&lock);
            pcm->state = SND_PCM_STATE_RUNNING;
            pthread_mutex_unlock(&lock);
            return 0;
        }
        return snd_pcm_prepare(pcm);
    }
    return err;
}

snd_pcm_state_t snd_pcm_state(snd_pcm_t *pcm)
{
    snd_pcm_state_t result;

    pthread_mutex_lock(&lock);
    result = pcm->state;
    pthread_mutex_unlock(&lock);
    return result;
}

snd_pcm_sframes_t snd_pcm_avail(snd_pcm_t *pcm)
{
    snd_pcm_sframes_t result;

    pthread_mutex_lock(&lock);
    result = CheckState(pcm);
    if (result == 0) {
        result = (snd_pcm_sframes_t)((pcm->stream == SND_PCM_STREAM_CAPTURE) ? pcm->num_recorded : pcm->hw.period_size * pcm->hw.periods);
    }
    pthread_mutex_unlock(&lock);
    return result;
}

snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *buffer, snd_pcm_uframes_t size)
{
    const float *data = (const float *)buffer;
    snd_pcm_sframes_t result;

    pthread_mutex_lock(&lock);
    result = CheckState(pcm);
    if (result == 0) {
        snd_pcm_uframes_t i;

        for (i = 0; i < size * pcm->hw.channels && !has_played_frame; i++) {
            if (data[i] != 0.0f) {
                memcpy(played_frame, &data[i - i % pcm->hw.channels], pcm->hw.channels * sizeof(float));
                has_played_frame = true;
            }
        }
        pcm->state = SND_PCM_STATE_RUNNING;
        result = (snd_pcm_sframes_t)size;
    }
    pthread_mutex_unlock(&lock);
    SDL_Delay(1);
    return result;
}

snd_pcm_sframes_t snd_pcm_readi(snd_pcm_t *pcm, void *buffer, snd_pcm_uframes_t size)
{
    snd_pcm_sframes_t result;

    pthread_mutex_lock(&lock);
    result = CheckState(pcm);
    if (result == 0) {
        const size_t frame_size = pcm->hw.channels * sizeof(float);

        pcm->state = SND_PCM_STATE_RUNNING;
        size = SDL_min(size, pcm->num_recorded);
        memcpy(buffer, pcm->recorded, size * frame_size);
        pcm->num_recorded -= size;
        memmove(pcm->recorded, (const Uint8 *)pcm->recorded + size * frame_size, pcm->num_recorded * frame_size);
        result = size ? (snd_pcm_sframes_t)size : -EAGAIN;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

/* Hardware parameters */

size_t snd_pcm_hw_params_sizeof(void)
{
    return sizeof(snd_pcm_hw_params_t);
}

void snd_pcm_hw_params_copy(snd_pcm_hw_params_t *dst, const snd_pcm_hw_params_t *src)
{
    *dst = *src;
}

int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *params)
{
    pthread_mutex_lock(&lock);
    pcm->hw = *params;
    pcm->state = SND_PCM_STATE_SETUP;
    pthread_mutex_unlock(&lock);
    return snd_pcm_prepare(pcm);
}

int snd_pcm_hw_free(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&lock);
    pcm->state = SND_PCM_STATE_OPEN;
    pthread_mutex_unlock(&lock);
    return 0;
}

int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *params)
{
    (void)pcm;
    memset(params, 0, sizeof(*params));
    return 0;
}

int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_access_t access)
{
    (void)pcm;
    (void)params;
    (void)access;
    return 0;
}

int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_format_t val)
{
    (void)pcm;
    (void)params;
    return (val == ((SDL_BYTEORDER == SDL_LIL_ENDIAN) ? SND_PCM_FORMAT_FLOAT_LE : SND_PCM_FORMAT_FLOAT_BE)) ? 0 : -EINVAL;
}

static bool SupportsChannels(int channels)
{
    return channels > 0 && channels < FAKEALSA_MAX_CHANNELS && (fakealsa.channel_counts & ((Uint32)1 << channels));
}

int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int val)
{
    (void)pcm;
    if (!SupportsChannels((int)val)) {
        return -EINVAL;
    }
    params->channels = val;
    return 0;
}

int snd_pcm_hw_params_set_channels_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val)
{
    const int target = (int)*val;
    int i;

    (void)pcm;
    for (i = 0; i < FAKEALSA_MAX_CHANNELS; i++) {
        if (SupportsChannels(target + i) || SupportsChannels(target - i)) {
            params->channels = *val = (unsigned int)(SupportsChannels(target + i) ? target + i : target - i);
            return 0;
        }
    }
    return -EINVAL;
}

int snd_pcm_hw_params_get_channels(const snd_pcm_hw_params_t *params, unsigned int *val)
{
    *val = params->channels;
    return 0;
}

int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir)
{
    (void)pcm;
    (void)params;
    (void)dir;
    *val = 48000;
    return 0;
}

int snd_pcm_hw_params_set_period_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val, int *dir)
{
    (void)pcm;
    (void)dir;
    params->period_size = *val;
    return 0;
}

int snd_pcm_hw_params_get_period_size(const snd_pcm_hw_params_t *params, snd_pcm_uframes_t *frames, int *dir)
{
    (void)dir;
    *frames = params->period_size;
    return 0;
}

int snd_pcm_hw_params_set_periods_min(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir)
{
    (void)pcm;
    (void)params;
    (void)val;
    (void)dir;
    return 0;
}

int snd_pcm_hw_params_set_periods_first(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, unsigned int *val, int *dir)
{
    (void)pcm;
    (void)dir;
    params->periods = *val;
    return 0;
}

int snd_pcm_hw_params_get_periods(const snd_pcm_hw_params_t *params, unsigned int *val, int *dir)
{
    (void)dir;
    *val = params->periods;
    return 0;
}

int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val)
{
    (void)pcm;
    (void)params;
    (void)val;
    return 0;
}

int snd_pcm_hw_params_get_buffer_size(const snd_pcm_hw_params_t *params, snd_pcm_uframes_t *val)
{
    *val = params->period_size * params->periods;
    return 0;
}

/* Software parameters */

size_t snd_pcm_sw_params_sizeof(void)
{
    return sizeof(snd_pcm_sw_params_t);
}

int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *params)
{
    (void)pcm;
    memset(params, 0, sizeof(*params));
    return 0;
}

int snd_pcm_sw_params(snd_pcm_t *pcm, snd_pcm_sw_params_t *params)
{
    (void)pcm;
    if (params->start_threshold != 1) {
        fakealsa.num_errors++; /* nothing else is implemented */
    }
    return 0;
}

int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *params, snd_pcm_uframes_t val)
{
    (void)pcm;
    params->start_threshold = val;
    return 0;
}

int snd_pcm_sw_params_set_avail_min(snd_pcm_t *pcm, snd_pcm_sw_params_t *params, snd_pcm_uframes_t val)
{
    (void)pcm;
    (void)params;
    (void)val;
    return 0;
}

/* Channel maps */

snd_pcm_chmap_query_t **snd_pcm_query_chmaps(snd_pcm_t *pcm)
{
    snd_pcm_chmap_query_t **result;
    int i;

    (void)pcm;
    if (!fakealsa.channel_maps[0]) {
        return NULL;
    }
    result = (snd_pcm_chmap_query_t **)calloc(SDL_arraysize(fakealsa.channel_maps), sizeof(*result));
    for (i = 0; fakealsa.channel_maps[i]; i++) {
        const FakeALSAChannelMap *map = fakealsa.channel_maps[i];
        const size_t size = map->channels * sizeof(map->pos[0]);

        result[i] = (snd_pcm_chmap_query_t *)malloc(sizeof(*result[i]) + size);
        result[i]->type = map->type;
        result[i]->map.channels = map->channels;
        memcpy(result[i] + 1, map->pos, size);
    }
    fakealsa.num_chmap_queries++;
    return result;
}

void snd_pcm_free_chmaps(snd_pcm_chmap_query_t **maps)
{
    int i;

    if (!maps) {
        return;
    }
    for (i = 0; maps[i]; i++) {
        free(maps[i]);
    }
    free(maps);
    fakealsa.num_chmap_queries--;
}

int snd_pcm_set_chmap(snd_pcm_t *pcm, const snd_pcm_chmap_t *map)
{
    (void)pcm;
    (void)map;
    return IsFailing(FAKEALSA_SET_CHMAP) ? -EBUSY : 0;
}

int snd_pcm_chmap_print(const snd_pcm_chmap_t *map, size_t maxlen, char *buf)
{
    return snprintf(buf, maxlen, "%u channels", map->channels);
}

/* Sound cards */

int snd_device_name_hint(int card, const char *iface, void ***hints)
{
    (void)card;
    (void)iface;
    (void)hints;
    return -ENOENT;
}

char *snd_device_name_get_hint(const void *hint, const char *id)
{
    (void)hint;
    (void)id;
    return NULL;
}

int snd_device_name_free_hint(void **hints)
{
    (void)hints;
    return 0;
}

int snd_card_next(int *card)
{
    int i;

    for (i = *card + 1; i < FAKEALSA_MAX_CARDS; i++) {
        if (fakealsa.cards[i].id) {
            *card = i;
            return 0;
        }
    }
    if (IsFailing(FAKEALSA_CARD_NEXT)) {
        return -EIO;
    }
    *card = -1;
    return 0;
}

int snd_ctl_open(snd_ctl_t **ctl, const char *name, int mode)
{
    snd_ctl_t *result;
    int card;

    (void)mode;
    if (sscanf(name, "hw:%d", &card) != 1 || card < 0 || card >= FAKEALSA_MAX_CARDS || !fakealsa.cards[card].id) {
        return -ENODEV;
    }
    /* It takes a while until one is used again, to notice if SDL uses one that it has closed. */
    result = &ctls[next_ctl++ % SDL_arraysize(ctls)];
    result->open = true;
    result->card = card;
    fakealsa.num_open_ctls++;
    *ctl = result;
    return 0;
}

int snd_ctl_close(snd_ctl_t *ctl)
{
    if (!ctl->open) {
        fakealsa.num_errors++;
        return -EINVAL;
    }
    ctl->open = false;
    fakealsa.num_open_ctls--;
    return 0;
}

int snd_ctl_card_info(snd_ctl_t *ctl, snd_ctl_card_info_t *info)
{
    const FakeALSACard *card = GetCard(ctl, FAKEALSA_CARD_INFO);

    if (!card) {
        return -ENODEV;
    }
    info->card = ctl->card;
    snprintf(info->id, sizeof(info->id), "%s", card->id);
    snprintf(info->name, sizeof(info->name), "%s", card->name);
    return 0;
}

int snd_ctl_pcm_next_device(snd_ctl_t *ctl, int *device)
{
    const FakeALSACard *card = GetCard(ctl, FAKEALSA_PCM_NEXT_DEVICE);

    if (!card) {
        return -ENODEV;
    }
    (*device)++;
    if (*device >= card->num_devices) {
        *device = -1;
    }
    return 0;
}

int snd_ctl_pcm_info(snd_ctl_t *ctl, snd_pcm_info_t *info)
{
    const FakeALSACard *card = GetCard(ctl, FAKEALSA_PCM_INFO);

    if (!card) {
        return -ENODEV;
    }
    if (info->device >= (unsigned int)card->num_devices) {
        return -ENXIO;
    }
    info->num_subdevices = (unsigned int)((info->stream == SND_PCM_STREAM_CAPTURE) ? card->num_recording_subdevices : card->num_playback_subdevices);
    if (info->num_subdevices == 0) {
        return -ENOENT;
    }
    if (info->subdevice >= info->num_subdevices) {
        return -ENXIO;
    }
    snprintf(info->name, sizeof(info->name), "PCM %u", info->device);
    return 0;
}

size_t snd_ctl_card_info_sizeof(void)
{
    return sizeof(snd_ctl_card_info_t);
}

void snd_ctl_card_info_clear(snd_ctl_card_info_t *obj)
{
    memset(obj, 0, sizeof(*obj));
}

int snd_ctl_card_info_get_card(const snd_ctl_card_info_t *obj)
{
    (void)obj;
    return -1; /* so that SDL doesn't look for the real card in sysfs */
}

const char *snd_ctl_card_info_get_id(const snd_ctl_card_info_t *obj)
{
    return obj->id;
}

const char *snd_ctl_card_info_get_name(const snd_ctl_card_info_t *obj)
{
    return obj->name;
}

size_t snd_pcm_info_sizeof(void)
{
    return sizeof(snd_pcm_info_t);
}

void snd_pcm_info_set_device(snd_pcm_info_t *obj, unsigned int val)
{
    obj->device = val;
}

void snd_pcm_info_set_subdevice(snd_pcm_info_t *obj, unsigned int val)
{
    obj->subdevice = val;
}

void snd_pcm_info_set_stream(snd_pcm_info_t *obj, snd_pcm_stream_t val)
{
    obj->stream = val;
}

const char *snd_pcm_info_get_name(const snd_pcm_info_t *obj)
{
    return obj->name;
}

const char *snd_pcm_info_get_subdevice_name(const snd_pcm_info_t *obj)
{
    (void)obj;
    return "subdevice";
}

unsigned int snd_pcm_info_get_subdevices_count(const snd_pcm_info_t *obj)
{
    return obj->num_subdevices;
}

/* The functions for the tests */

void FakeALSA_Unplug(int card)
{
    snd_pcm_t *pcm;

    fakealsa.cards[card].id = NULL;
    pthread_mutex_lock(&lock);
    for (pcm = pcms; pcm; pcm = pcm->next) {
        if (pcm->card == card) {
            pcm->state = SND_PCM_STATE_DISCONNECTED;
        }
    }
    pthread_mutex_unlock(&lock);
}

static void StopRunning(snd_pcm_state_t state)
{
    snd_pcm_t *pcm;

    pthread_mutex_lock(&lock);
    for (pcm = pcms; pcm; pcm = pcm->next) {
        if (pcm->state == SND_PCM_STATE_RUNNING) {
            pcm->state = state;
        }
    }
    pthread_mutex_unlock(&lock);
}

void FakeALSA_Suspend(void)
{
    StopRunning(SND_PCM_STATE_SUSPENDED);
}

void FakeALSA_Overrun(void)
{
    StopRunning(SND_PCM_STATE_XRUN);
}

snd_pcm_state_t FakeALSA_GetState(void)
{
    snd_pcm_state_t result;

    pthread_mutex_lock(&lock);
    result = pcms ? pcms->state : SND_PCM_STATE_OPEN;
    pthread_mutex_unlock(&lock);
    return result;
}

bool FakeALSA_Record(const float *data, int num_frames)
{
    bool result = false;

    pthread_mutex_lock(&lock);
    if (pcms && pcms->state == SND_PCM_STATE_RUNNING && pcms->num_recorded + num_frames <= FAKEALSA_MAX_FRAMES) {
        memcpy(pcms->recorded + pcms->num_recorded * pcms->hw.channels, data, num_frames * pcms->hw.channels * sizeof(float));
        pcms->num_recorded += num_frames;
        result = true;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

bool FakeALSA_GetPlayedFrame(float *frame, bool reset)
{
    bool result;

    pthread_mutex_lock(&lock);
    result = has_played_frame;
    if (result) {
        memcpy(frame, played_frame, sizeof(played_frame));
    }
    if (reset) {
        has_played_frame = false;
    }
    pthread_mutex_unlock(&lock);
    return result;
}
