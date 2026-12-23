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
typedef int32_t SceInt32;
typedef uint32_t SceUInt32;
typedef int SceBool;
typedef float SceFloat;
typedef uint16_t SceWChar16;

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

#define SCE_SYSMODULE_IME 0x16

extern int sceSysmoduleLoadModule(int id);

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

/* Keyboards and mice */

#define SCE_HID_MAX_REPORT 16

typedef struct
{
    unsigned char modifiers[2]; /* [1] has the state of the LEDs */
    unsigned char keycodes[6];
    uint64_t timestamp;
} SceHidKeyboardReport;

typedef struct
{
    unsigned char buttons;
    int16_t rel_x;
    int16_t rel_y;
    int8_t wheel;
    int8_t tilt;
    uint64_t timestamp;
} SceHidMouseReport;

extern int sceHidKeyboardEnumerate(int *handles, int count);
extern int sceHidKeyboardRead(SceUInt32 handle, SceHidKeyboardReport *reports[], int num_reports);
extern int sceHidMouseEnumerate(int *handles, int count);
extern int sceHidMouseRead(SceUInt32 handle, SceHidMouseReport *reports[], int num_reports);

/* Touch */

enum
{
    SCE_TOUCH_PORT_FRONT,
    SCE_TOUCH_PORT_BACK,
    SCE_TOUCH_PORT_MAX_NUM
};

typedef enum
{
    SCE_TOUCH_SAMPLING_STATE_STOP,
    SCE_TOUCH_SAMPLING_STATE_START
} SceTouchSamplingState;

typedef struct
{
    int16_t minAaX, minAaY;
    int16_t maxAaX, maxAaY;
    uint8_t minForce, maxForce;
} SceTouchPanelInfo;

typedef struct
{
    uint8_t id;
    uint8_t force;
    int16_t x, y;
} SceTouchReport;

typedef struct
{
    SceUInt32 reportNum;
    SceTouchReport report[8];
} SceTouchData;

extern int sceTouchSetSamplingState(SceUInt32 port, SceTouchSamplingState state);
extern int sceTouchEnableTouchForce(SceUInt32 port);
extern int sceTouchDisableTouchForce(SceUInt32 port);
extern int sceTouchGetPanelInfo(SceUInt32 port, SceTouchPanelInfo *info);
extern int sceTouchPeek(SceUInt32 port, SceTouchData *data, SceUInt32 count);

/* The dialog to enter text */

typedef enum
{
    SCE_COMMON_DIALOG_STATUS_NONE,
    SCE_COMMON_DIALOG_STATUS_RUNNING,
    SCE_COMMON_DIALOG_STATUS_FINISHED
} SceCommonDialogStatus;

#define SCE_IME_TYPE_DEFAULT                   0
#define SCE_IME_DIALOG_MAX_TEXT_LENGTH         2048
#define SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR 1
#define SCE_IME_DIALOG_BUTTON_ENTER            2

typedef struct
{
    SceUInt32 supportedLanguages;
    SceBool languagesForced;
    SceUInt32 type;
    SceUInt32 option;
    SceUInt32 textBoxMode;
    const SceWChar16 *title;
    SceUInt32 maxTextLength; /* without the terminator */
    SceWChar16 *initialText;
    SceWChar16 *inputTextBuffer;
} SceImeDialogParam;

typedef struct
{
    SceInt32 button;
} SceImeDialogResult;

extern void sceImeDialogParamInit(SceImeDialogParam *param);
extern int sceImeDialogInit(const SceImeDialogParam *param);
extern SceCommonDialogStatus sceImeDialogGetStatus(void);
extern int sceImeDialogGetResult(SceImeDialogResult *result);
extern int sceImeDialogTerm(void);

/* The message box */

typedef unsigned char SceChar8;

/* This is an unsigned type because of the values, like in the SDK */
typedef enum
{
    SCE_COMMON_DIALOG_ERROR_BUSY = 0x80020401,
    SCE_COMMON_DIALOG_ERROR_NOT_RUNNING = 0x80020404,
    SCE_COMMON_DIALOG_ERROR_GXM_IS_UNINITIALIZED = 0x80020412
} SceCommonDialogErrorCode;

#define SCE_MSG_DIALOG_MODE_USER_MSG        1
#define SCE_MSG_DIALOG_BUTTON_TYPE_OK       0
#define SCE_MSG_DIALOG_BUTTON_TYPE_YESNO    1
#define SCE_MSG_DIALOG_BUTTON_TYPE_3BUTTONS 5
#define SCE_MSG_DIALOG_BUTTON_ID_OK         1
#define SCE_MSG_DIALOG_BUTTON_ID_YES        1
#define SCE_MSG_DIALOG_BUTTON_ID_NO         2
#define SCE_MSG_DIALOG_BUTTON_ID_BUTTON1    1
#define SCE_MSG_DIALOG_BUTTON_ID_BUTTON2    2
#define SCE_MSG_DIALOG_BUTTON_ID_BUTTON3    3

typedef struct
{
    const char *msg1;
    const char *msg2;
    const char *msg3;
} SceMsgDialogButtonsParam;

typedef struct
{
    SceInt32 buttonType;
    const SceChar8 *msg;
    SceMsgDialogButtonsParam *buttonParam;
} SceMsgDialogUserMessageParam;

typedef struct
{
    SceInt32 mode;
    SceMsgDialogUserMessageParam *userMsgParam;
} SceMsgDialogParam;

typedef struct
{
    SceInt32 buttonId;
} SceMsgDialogResult;

extern void sceMsgDialogParamInit(SceMsgDialogParam *param);
extern int sceMsgDialogInit(const SceMsgDialogParam *param);
extern SceCommonDialogStatus sceMsgDialogGetStatus(void);
extern int sceMsgDialogGetResult(SceMsgDialogResult *result);
extern int sceMsgDialogTerm(void);

/* The library to enter text without a dialog */

#define SCE_IME_LANGUAGE_ENGLISH   4
#define SCE_IME_TYPE_NUMBER        2
#define SCE_IME_TYPE_MAIL          5
#define SCE_IME_MAX_PREEDIT_LENGTH 30
#define SCE_IME_MAX_TEXT_LENGTH    2048
#define SCE_IME_WORK_BUFFER_SIZE   (20 * 1024)

#define SCE_IME_OPTION_MULTILINE              1
#define SCE_IME_OPTION_NO_AUTO_CAPITALIZATION 2
#define SCE_IME_OPTION_NO_ASSISTANCE          4

#define SCE_IME_EVENT_UPDATE_TEXT 1
#define SCE_IME_EVENT_PRESS_CLOSE 4
#define SCE_IME_EVENT_PRESS_ENTER 5

typedef struct
{
    SceUInt32 id;
    union
    {
        struct
        {
            SceUInt32 caretIndex;
        } text;
    } param;
} SceImeEventData;

typedef struct
{
    SceUInt32 index;
} SceImeCaret;

typedef struct
{
    SceUInt32 supportedLanguages;
    SceBool languagesForced;
    SceUInt32 type;
    SceUInt32 option;
    void *work;
    void *arg;
    void (*handler)(void *arg, const SceImeEventData *event);
    void *filter;
    SceWChar16 *initialText;
    SceUInt32 maxTextLength; /* without the terminator */
    SceWChar16 *inputTextBuffer;
} SceImeParam;

extern void sceImeParamInit(SceImeParam *param);
extern int sceImeOpen(SceImeParam *param);
extern int sceImeSetText(const SceWChar16 *text, SceUInt32 length);
extern int sceImeSetCaret(const SceImeCaret *caret);
extern int sceImeUpdate(void);
extern int sceImeClose(void);

/* The windows of the PowerVR driver */

typedef enum
{
    PSP2_DRAWABLE_TYPE_WINDOW = 1
} Psp2DrawableType;

typedef enum
{
    PSP2_WINDOW_960X544 = 1,
    PSP2_WINDOW_1280X725,
    PSP2_WINDOW_1920X1088
} Psp2WindowSize;

typedef struct
{
    Psp2DrawableType type;
    Psp2WindowSize windowSize;
    SceUInt32 numFlipBuffers;
    SceUInt32 flipChainThrdAffinity;
} Psp2NativeWindow;

/* The modules of the PowerVR driver */

typedef struct
{
    char szGLES1[256];
    char szGLES2[256];
    char szWindowSystem[256];
} PVRSRV_PSP2_APPHINT;

extern int PVRSRVInitializeAppHint(PVRSRV_PSP2_APPHINT *hint);
extern int PVRSRVCreateVirtualAppHint(PVRSRV_PSP2_APPHINT *hint);
extern SceUID sceKernelLoadStartModule(const char *path, SceUInt args, const void *argp, int flags, void *options, int *status);

/* Power saving */

#define SCE_KERNEL_POWER_TICK_DEFAULT 0

extern int sceKernelPowerTick(int type);

/* Threads */

typedef unsigned int SceSize;
typedef int (*SceKernelThreadEntry)(SceSize size, void *arguments);

typedef struct
{
    unsigned int size;
    char name[32];
    int currentPriority;
} SceKernelThreadInfo;

typedef struct
{
    int unused;
} SceKernelThreadOptParam;

extern SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack_size, SceUInt attributes, int cpu_mask, const SceKernelThreadOptParam *option);
extern int sceKernelStartThread(SceUID thread, SceSize size, void *arguments);
extern int sceKernelExitDeleteThread(int status);
extern int sceKernelDeleteThread(SceUID thread);
extern int sceKernelWaitThreadEnd(SceUID thread, int *status, SceUInt *timeout);
extern SceUID sceKernelGetThreadId(void);
extern int sceKernelGetThreadInfo(SceUID thread, SceKernelThreadInfo *info);
extern int sceKernelChangeThreadPriority(SceUID thread, int priority);

/* Files. The result is an error code if it's negative. */

typedef int SceMode;

extern int sceIoMkdir(const char *path, SceMode mode);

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
