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

#endif /* fakevita_h_ */
