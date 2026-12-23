/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the PSP SDK that the tests need. Every test defines the functions that it uses. */
#ifndef fakepsp_h_
#define fakepsp_h_

#include <stdint.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef int SceUID;
typedef unsigned int SceUInt;

/* The system settings */

#define PSP_SYSTEMPARAM_ID_INT_DATE_FORMAT 4
#define PSP_SYSTEMPARAM_ID_INT_TIME_FORMAT 5

#define PSP_SYSTEMPARAM_DATE_FORMAT_YYYYMMDD 0
#define PSP_SYSTEMPARAM_DATE_FORMAT_MMDDYYYY 1
#define PSP_SYSTEMPARAM_DATE_FORMAT_DDMMYYYY 2

#define PSP_SYSTEMPARAM_TIME_FORMAT_24HR 0
#define PSP_SYSTEMPARAM_TIME_FORMAT_12HR 1

extern int sceUtilityGetSystemParamInt(int id, int *value);

/* The clock. The ticks count from 0001-01-01 00:00:00. */

typedef struct
{
    unsigned short year;
    unsigned short month;
    unsigned short day;
    unsigned short hour;
    unsigned short minute;
    unsigned short second;
    unsigned int microsecond;
} ScePspDateTime;

extern u32 sceRtcGetTickResolution(void);
extern int sceRtcGetCurrentTick(u64 *tick);
extern int sceRtcSetTick(ScePspDateTime *time, const u64 *tick);
extern int sceRtcConvertUtcToLocalTime(const u64 *utc, u64 *local_time);

/* Threads */

#define PSP_THREAD_ATTR_VFPU 0x00004000

typedef unsigned int SceSize;
typedef int (*SceKernelThreadEntry)(SceSize size, void *arguments);

typedef struct
{
    SceSize size;
    char name[32];
    int currentPriority;
} SceKernelThreadInfo;

typedef struct
{
    int unused;
} SceKernelThreadOptParam;

extern SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, int stack_size, SceUInt attributes, SceKernelThreadOptParam *option);
extern int sceKernelStartThread(SceUID thread, SceSize size, void *arguments);
extern int sceKernelExitDeleteThread(int status);
extern int sceKernelDeleteThread(SceUID thread);
extern int sceKernelTerminateDeleteThread(SceUID thread);
extern int sceKernelWaitThreadEnd(SceUID thread, SceUInt *timeout);
extern SceUID sceKernelGetThreadId(void);
extern int sceKernelReferThreadStatus(SceUID thread, SceKernelThreadInfo *info);
extern int sceKernelChangeThreadPriority(SceUID thread, int priority);

/* Semaphores */

typedef enum
{
    SCE_KERNEL_ERROR_SEMA_ZERO = 0x800201AD,
    SCE_KERNEL_ERROR_WAIT_TIMEOUT = 0x800201A8,
    SCE_KERNEL_ERROR_WAIT_DELETE = 0x800201B5
} PspKernelErrorCodes;

typedef struct
{
    int unused;
} SceKernelSemaOptParam;

typedef struct
{
    int currentCount;
} SceKernelSemaInfo;

extern SceUID sceKernelCreateSema(const char *name, SceUInt attributes, int initial_count, int max_count, SceKernelSemaOptParam *options);
extern int sceKernelDeleteSema(SceUID id);
extern int sceKernelSignalSema(SceUID id, int signal);
extern int sceKernelPollSema(SceUID id, int signal);
extern int sceKernelWaitSema(SceUID id, int signal, SceUInt *timeout); /* The timeout is in microseconds */
extern int sceKernelReferSemaStatus(SceUID id, SceKernelSemaInfo *info);

#endif /* fakepsp_h_ */
