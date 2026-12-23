/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the ForceFeedback framework that SDL needs, see fake_iokit.c */
#ifndef fake_ForceFeedback_h_
#define fake_ForceFeedback_h_

#include <IOKit/IOKitLib.h>
#include <ForceFeedback/ForceFeedbackConstants.h>

typedef UInt32 DWORD;
typedef SInt32 LONG;

typedef struct __FFDeviceObject *FFDeviceObjectReference;
typedef struct __FFEffectObject *FFEffectObjectReference;
typedef UInt32 FFEffectParameterFlag;
typedef UInt32 FFEffectStatusFlag;

typedef struct FFENVELOPE
{
    DWORD dwSize;
    DWORD dwAttackLevel;
    DWORD dwAttackTime;
    DWORD dwFadeLevel;
    DWORD dwFadeTime;
} FFENVELOPE;

typedef struct FFCONSTANTFORCE
{
    LONG lMagnitude;
} FFCONSTANTFORCE;

typedef struct FFRAMPFORCE
{
    LONG lStart;
    LONG lEnd;
} FFRAMPFORCE;

typedef struct FFPERIODIC
{
    DWORD dwMagnitude;
    LONG lOffset;
    DWORD dwPhase;
    DWORD dwPeriod;
} FFPERIODIC;

typedef struct FFCONDITION
{
    LONG lOffset;
    LONG lPositiveCoefficient;
    LONG lNegativeCoefficient;
    DWORD dwPositiveSaturation;
    DWORD dwNegativeSaturation;
    LONG lDeadBand;
} FFCONDITION;

typedef struct FFCUSTOMFORCE
{
    DWORD cChannels;
    DWORD dwSamplePeriod;
    DWORD cSamples;
    LONG *rglForceData;
} FFCUSTOMFORCE;

typedef struct FFEFFECT
{
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwDuration;     /* in microseconds, like the other times */
    DWORD dwSamplePeriod;
    DWORD dwGain;
    DWORD dwTriggerButton;
    DWORD dwTriggerRepeatInterval;
    DWORD cAxes;
    DWORD *rgdwAxes;
    LONG *rglDirection;
    FFENVELOPE *lpEnvelope;
    DWORD cbTypeSpecificParams;
    void *lpvTypeSpecificParams;
    DWORD dwStartDelay;
} FFEFFECT;

typedef struct FFCAPABILITIES
{
    UInt32 supportedEffects;
    UInt32 emulatedEffects;
    UInt32 subType;
    UInt32 numFfAxes;
    UInt8 ffAxes[32];
    UInt32 storageCapacity;
    UInt32 playbackCapacity;
} FFCAPABILITIES;

extern HRESULT FFIsForceFeedback(io_service_t device);
extern HRESULT FFCreateDevice(io_service_t device, FFDeviceObjectReference *reference);
extern HRESULT FFReleaseDevice(FFDeviceObjectReference device);
extern HRESULT FFDeviceGetForceFeedbackCapabilities(FFDeviceObjectReference device, FFCAPABILITIES *capabilities);
extern HRESULT FFDeviceGetForceFeedbackProperty(FFDeviceObjectReference device, UInt32 property, void *value, UInt32 size);
extern HRESULT FFDeviceSetForceFeedbackProperty(FFDeviceObjectReference device, UInt32 property, void *value);
extern HRESULT FFDeviceSendForceFeedbackCommand(FFDeviceObjectReference device, UInt32 flags);
extern HRESULT FFDeviceCreateEffect(FFDeviceObjectReference device, CFUUIDRef type, FFEFFECT *definition, FFEffectObjectReference *reference);
extern HRESULT FFDeviceReleaseEffect(FFDeviceObjectReference device, FFEffectObjectReference effect);
extern HRESULT FFEffectSetParameters(FFEffectObjectReference effect, FFEFFECT *definition, FFEffectParameterFlag flags);
extern HRESULT FFEffectStart(FFEffectObjectReference effect, UInt32 iterations, UInt32 flags);
extern HRESULT FFEffectStop(FFEffectObjectReference effect);
extern HRESULT FFEffectGetEffectStatus(FFEffectObjectReference effect, FFEffectStatusFlag *status);

#endif /* fake_ForceFeedback_h_ */
