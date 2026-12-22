/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the Vita SDK that the tests need. Every test defines the functions that it uses. */
#ifndef fakevita_h_
#define fakevita_h_

#include <stdint.h>

typedef int SceUID;
typedef unsigned int SceUInt;
typedef int SceBool;
typedef float SceFloat;

#define SCE_FALSE 0
#define SCE_TRUE  1

/* The system settings */

typedef struct
{
    int unused;
} SceAppUtilInitParam;

typedef struct
{
    int unused;
} SceAppUtilBootParam;

typedef enum
{
    SCE_SYSTEM_PARAM_ID_LANG = 1,
    SCE_SYSTEM_PARAM_ID_ENTER_BUTTON,
    SCE_SYSTEM_PARAM_ID_USER_NAME,
    SCE_SYSTEM_PARAM_ID_DATE_FORMAT,
    SCE_SYSTEM_PARAM_ID_TIME_FORMAT
} SceSystemParamId;

typedef enum
{
    SCE_SYSTEM_PARAM_DATE_FORMAT_YYYYMMDD,
    SCE_SYSTEM_PARAM_DATE_FORMAT_DDMMYYYY,
    SCE_SYSTEM_PARAM_DATE_FORMAT_MMDDYYYY
} SceSystemParamDateFormat;

typedef enum
{
    SCE_SYSTEM_PARAM_TIME_FORMAT_12HR,
    SCE_SYSTEM_PARAM_TIME_FORMAT_24HR
} SceSystemParamTimeFormat;

extern int sceAppUtilInit(SceAppUtilInitParam *init_param, SceAppUtilBootParam *boot_param);
extern int sceAppUtilShutdown(void);
extern int sceAppUtilSystemParamGetInt(SceSystemParamId id, int *value);

/* The clock */

typedef struct
{
    uint64_t tick; /* since 0001-01-01 00:00:00 */
} SceRtcTick;

typedef struct
{
    unsigned short year;
    unsigned short month;
    unsigned short day;
    unsigned short hour;
    unsigned short minute;
    unsigned short second;
    unsigned int microsecond;
} SceDateTime;

extern unsigned int sceRtcGetTickResolution(void);
extern int sceRtcGetCurrentTick(SceRtcTick *tick);
extern int sceRtcSetTick(SceDateTime *time, const SceRtcTick *tick);
extern int sceRtcConvertUtcToLocalTime(const SceRtcTick *utc, SceRtcTick *local_time);

/* Audio */

typedef enum
{
    SCE_AUDIO_OUT_PORT_TYPE_MAIN,
    SCE_AUDIO_OUT_PORT_TYPE_BGM,
    SCE_AUDIO_OUT_PORT_TYPE_VOICE
} SceAudioOutPortType;

typedef enum
{
    SCE_AUDIO_OUT_MODE_MONO,
    SCE_AUDIO_OUT_MODE_STEREO
} SceAudioOutMode;

typedef enum
{
    SCE_AUDIO_VOLUME_FLAG_L_CH = 1,
    SCE_AUDIO_VOLUME_FLAG_R_CH = 2
} SceAudioOutChannelFlag;

typedef enum
{
    SCE_AUDIO_IN_PORT_TYPE_VOICE
} SceAudioInPortType;

typedef enum
{
    SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO
} SceAudioInParam;

extern int sceAudioOutOpenPort(SceAudioOutPortType type, int len, int freq, SceAudioOutMode mode);
extern int sceAudioOutReleasePort(int port);
extern int sceAudioOutSetVolume(int port, SceAudioOutChannelFlag channels, int *volumes);
extern int sceAudioOutGetRestSample(int port);
extern int sceAudioOutOutput(int port, const void *buffer); /* plays as many frames as the port was opened with */

extern int sceAudioInOpenPort(SceAudioInPortType type, int grain, int freq, SceAudioInParam param);
extern int sceAudioInReleasePort(int port);
extern int sceAudioInInput(int port, void *buffer);

/* The accelerometer and the gyroscope */

typedef struct
{
    float x, y, z;
} SceFVector3;

typedef struct
{
    SceFVector3 accelerometer; /* in g */
    SceFVector3 gyro;          /* in rad/s */
    unsigned int timestamp;    /* in microseconds */
    unsigned int counter;
} SceMotionSensorState;

extern int sceMotionReset(void);
extern int sceMotionStartSampling(void);
extern int sceMotionStopSampling(void);
extern int sceMotionSetAngleThreshold(SceFloat threshold);
extern int sceMotionSetDeadband(SceBool enabled);
extern int sceMotionSetTiltCorrection(SceBool enabled);
extern int sceMotionGetSensorState(SceMotionSensorState *states, int num_states);

/* Threads */

typedef struct
{
    unsigned int size;
    int currentPriority;
} SceKernelThreadInfo;

extern SceUID sceKernelGetThreadId(void);
extern int sceKernelGetThreadInfo(SceUID thread, SceKernelThreadInfo *info);
extern int sceKernelChangeThreadPriority(SceUID thread, int priority);

/* Semaphores */

typedef enum
{
    SCE_KERNEL_ERROR_SEMA_ZERO = 0x80028083,
    SCE_KERNEL_ERROR_WAIT_TIMEOUT = 0x80028005,
    SCE_KERNEL_ERROR_WAIT_DELETE = 0x80028007
} SceKernelErrorCode;

typedef struct
{
    int unused;
} SceKernelSemaOptParam;

typedef struct
{
    unsigned int size;
    int currentCount;
} SceKernelSemaInfo;

extern SceUID sceKernelCreateSema(const char *name, SceUInt attributes, int initial_count, int max_count, SceKernelSemaOptParam *options);
extern int sceKernelDeleteSema(SceUID id);
extern int sceKernelSignalSema(SceUID id, int signal);
extern int sceKernelPollSema(SceUID id, int signal);
extern int sceKernelWaitSema(SceUID id, int signal, SceUInt *timeout); /* The timeout is in microseconds */
extern int sceKernelGetSemaInfo(SceUID id, SceKernelSemaInfo *info);

#endif /* fakevita_h_ */
