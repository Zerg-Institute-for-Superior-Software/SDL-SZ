/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A libasound with sound cards that are controlled by the tests.

   A PCM device goes through the states that the documentation of ALSA describes, but it has no clock.
   What is written to a playback device is played at once, and a recording device gets data when the test
   calls FakeALSA_Record(). The sample format is always native float, and the rate is 48000 Hz. */

#ifndef fakealsa_h_
#define fakealsa_h_

#include <SDL3/SDL.h>
#include <alsa/asoundlib.h>

#define FAKEALSA_MAX_CARDS    3
#define FAKEALSA_MAX_CHANNELS 32
#define FAKEALSA_MAX_FRAMES   4096

typedef struct FakeALSACard
{
    const char *id;    /* NULL if there is no such card */
    const char *name;
    int num_devices;
    int num_playback_subdevices;  /* of each device, 0 if it can't play */
    int num_recording_subdevices; /* of each device, 0 if it can't record */
} FakeALSACard;

typedef struct FakeALSAChannelMap
{
    enum snd_pcm_chmap_type type;
    unsigned int channels;
    unsigned int pos[FAKEALSA_MAX_CHANNELS];
} FakeALSAChannelMap;

typedef enum FakeALSACall
{
    FAKEALSA_NONE,
    FAKEALSA_CARD_INFO,
    FAKEALSA_PCM_NEXT_DEVICE,
    FAKEALSA_PCM_INFO,
    FAKEALSA_CARD_NEXT,
    FAKEALSA_SET_CHMAP
} FakeALSACall;

typedef struct FakeALSA
{
    FakeALSACard cards[FAKEALSA_MAX_CARDS];

    /* The PCM devices, they are all the same */
    Uint32 channel_counts; /* bit n is set if they support n channels */
    const FakeALSAChannelMap *channel_maps[4]; /* NULL terminated. If there are none, the driver doesn't know its channel map. */
    bool can_resume; /* the driver can continue after the system was suspended, without snd_pcm_prepare() */

    /* This function fails the next time. If it is about a sound card, the reason is that failing_card has just
       been unplugged, and calls for other cards don't count. */
    FakeALSACall failing_call;
    int failing_card;
    int num_calls_until_failure; /* this many calls still work */

    /* What the library was used for */
    int num_open_ctls;
    int num_open_pcms;
    int num_chmap_queries; /* results of snd_pcm_query_chmaps() that weren't freed */
    int num_errors;        /* wrong uses of the library */
} FakeALSA;

extern FakeALSA fakealsa;

/* A card that is unplugged breaks the PCM devices that are open on it. */
extern void FakeALSA_Unplug(int card);

/* Suspends and resumes the system. All running PCM devices stop. */
extern void FakeALSA_Suspend(void);

/* Stops all running PCM devices, as if SDL was too slow. */
extern void FakeALSA_Overrun(void);

/* The state of the PCM device that was opened last, or SND_PCM_STATE_OPEN if there is none */
extern snd_pcm_state_t FakeALSA_GetState(void);

/* Hands data to the recording device that was opened last. Returns false if it isn't running. */
extern bool FakeALSA_Record(const float *data, int num_frames);

/* Gets the first frame that was played and wasn't silent, since the last call with `reset` */
extern bool FakeALSA_GetPlayedFrame(float *frame, bool reset);

#endif /* fakealsa_h_ */
