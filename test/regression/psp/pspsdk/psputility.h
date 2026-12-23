/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The system dialogs of the PSP. The functions are in regress_psp_video.c. */
#ifndef fake_psputility_h_
#define fake_psputility_h_

#define PSP_SYSTEMPARAM_ID_INT_LANGUAGE 8
#define PSP_SYSTEMPARAM_ID_INT_UNKNOWN  9

typedef enum
{
    PSP_UTILITY_DIALOG_NONE,
    PSP_UTILITY_DIALOG_INIT,
    PSP_UTILITY_DIALOG_VISIBLE,
    PSP_UTILITY_DIALOG_QUIT,
    PSP_UTILITY_DIALOG_FINISHED
} pspUtilityDialogState;

typedef struct
{
    unsigned int size;
    int language;
    int buttonSwap;
    int graphicsThread;
    int accessThread;
    int fontThread;
    int soundThread;
    int result;
    int reserved[4];
} pspUtilityDialogCommon;

int sceUtilityGetSystemParamInt(int id, int *value);

/* Messages */
#define PSP_UTILITY_MSGDIALOG_MODE_TEXT            1
#define PSP_UTILITY_MSGDIALOG_OPTION_TEXT          0x001
#define PSP_UTILITY_MSGDIALOG_OPTION_YESNO_BUTTONS 0x010
#define PSP_UTILITY_MSGDIALOG_OPTION_DEFAULT_NO    0x100

typedef enum
{
    PSP_UTILITY_MSGDIALOG_RESULT_YES = 1,
    PSP_UTILITY_MSGDIALOG_RESULT_NO,
    PSP_UTILITY_MSGDIALOG_RESULT_BACK
} pspUtilityMsgDialogPressed;

typedef struct
{
    pspUtilityDialogCommon base;
    int unknown;
    int mode;
    unsigned int errorValue;
    char message[512];
    int options;
    pspUtilityMsgDialogPressed buttonPressed;
} pspUtilityMsgDialogParams;

int sceUtilityMsgDialogInitStart(pspUtilityMsgDialogParams *params);
int sceUtilityMsgDialogGetStatus(void);
void sceUtilityMsgDialogUpdate(int n);
void sceUtilityMsgDialogShutdownStart(void);

/* The keyboard */
enum { PSP_UTILITY_OSK_LANGUAGE_DEFAULT };
enum { PSP_UTILITY_OSK_INPUTTYPE_ALL, PSP_UTILITY_OSK_INPUTTYPE_LATIN_DIGIT };

typedef struct
{
    int unk_24;
    int language;
    int inputtype;
    int lines;
    unsigned short *desc;
    unsigned short *intext;
    int outtextlength;
    unsigned short *outtext;
    int outtextlimit;
} SceUtilityOskData;

typedef struct
{
    pspUtilityDialogCommon base;
    int datacount;
    SceUtilityOskData *data;
} SceUtilityOskParams;

int sceUtilityOskInitStart(SceUtilityOskParams *params);
int sceUtilityOskGetStatus(void);
int sceUtilityOskUpdate(int n);
int sceUtilityOskShutdownStart(void);

#endif /* fake_psputility_h_ */
