/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The constants of the ForceFeedback framework that SDL needs */
#ifndef fake_ForceFeedbackConstants_h_
#define fake_ForceFeedbackConstants_h_

#include <CoreFoundation/CoreFoundation.h>

typedef SInt32 HRESULT;

#define FF_OK                       ((HRESULT)0)
#define FFERR_DEVICEFULL            ((HRESULT)0x80040201)
#define FFERR_MOREDATA              ((HRESULT)0x80040202)
#define FFERR_NOTDOWNLOADED         ((HRESULT)0x80040203)
#define FFERR_HASEFFECTS            ((HRESULT)0x80040204)
#define FFERR_INCOMPLETEEFFECT      ((HRESULT)0x80040206)
#define FFERR_EFFECTPLAYING         ((HRESULT)0x80040208)
#define FFERR_UNPLUGGED             ((HRESULT)0x80040209)
#define FFERR_INVALIDDOWNLOADID     ((HRESULT)0x80040300)
#define FFERR_DEVICEPAUSED          ((HRESULT)0x80040301)
#define FFERR_INTERNAL              ((HRESULT)0x80040302)
#define FFERR_EFFECTTYPEMISMATCH    ((HRESULT)0x80040303)
#define FFERR_UNSUPPORTEDAXIS       ((HRESULT)0x80040304)
#define FFERR_NOTINITIALIZED        ((HRESULT)0x80040305)
#define FFERR_EFFECTTYPENOTSUPPORTED ((HRESULT)0x80040306)
#define FFERR_DEVICERELEASED        ((HRESULT)0x80040307)
#define FFERR_UNSUPPORTED           ((HRESULT)0x80000001)
#define FFERR_OUTOFMEMORY           ((HRESULT)0x80000002)
#define FFERR_INVALIDPARAM          ((HRESULT)0x80000003)
#define FFERR_NOINTERFACE           ((HRESULT)0x80000004)
#define FFERR_GENERIC               ((HRESULT)0x80000008)

#define FF_INFINITE 0xFFFFFFFF

#define FFEP_DURATION              0x00000001
#define FFEP_TRIGGERBUTTON         0x00000008
#define FFEP_TRIGGERREPEATINTERVAL 0x00000010
#define FFEP_DIRECTION             0x00000040
#define FFEP_ENVELOPE              0x00000080
#define FFEP_TYPESPECIFICPARAMS    0x00000100
#define FFEP_STARTDELAY            0x00000200

#define FFEFF_OBJECTOFFSETS 0x00000002
#define FFEFF_CARTESIAN     0x00000010
#define FFEFF_POLAR         0x00000020
#define FFEFF_SPHERICAL     0x00000040

#define FFEB_NOTRIGGER   0xFFFFFFFF
#define FFJOFS_BUTTON(n) (48 + (n))

#define FFCAP_ET_CONSTANTFORCE (1 << 0)
#define FFCAP_ET_RAMPFORCE     (1 << 1)
#define FFCAP_ET_SQUARE        (1 << 2)
#define FFCAP_ET_SINE          (1 << 3)
#define FFCAP_ET_TRIANGLE      (1 << 4)
#define FFCAP_ET_SAWTOOTHUP    (1 << 5)
#define FFCAP_ET_SAWTOOTHDOWN  (1 << 6)
#define FFCAP_ET_SPRING        (1 << 7)
#define FFCAP_ET_DAMPER        (1 << 8)
#define FFCAP_ET_INERTIA       (1 << 9)
#define FFCAP_ET_FRICTION      (1 << 10)
#define FFCAP_ET_CUSTOMFORCE   (1 << 11)

#define FFPROP_FFGAIN     1
#define FFPROP_AUTOCENTER 3

#define FFSFFC_RESET          (1 << 0)
#define FFSFFC_STOPALL        (1 << 1)
#define FFSFFC_PAUSE          (1 << 2)
#define FFSFFC_CONTINUE       (1 << 3)
#define FFSFFC_SETACTUATORSON (1 << 4)

/* The fake only needs them to be different from NULL */
#define kFFEffectType_ConstantForce_ID ((CFUUIDRef)FFCAP_ET_CONSTANTFORCE)
#define kFFEffectType_RampForce_ID     ((CFUUIDRef)FFCAP_ET_RAMPFORCE)
#define kFFEffectType_Square_ID        ((CFUUIDRef)FFCAP_ET_SQUARE)
#define kFFEffectType_Sine_ID          ((CFUUIDRef)FFCAP_ET_SINE)
#define kFFEffectType_Triangle_ID      ((CFUUIDRef)FFCAP_ET_TRIANGLE)
#define kFFEffectType_SawtoothUp_ID    ((CFUUIDRef)FFCAP_ET_SAWTOOTHUP)
#define kFFEffectType_SawtoothDown_ID  ((CFUUIDRef)FFCAP_ET_SAWTOOTHDOWN)
#define kFFEffectType_Spring_ID        ((CFUUIDRef)FFCAP_ET_SPRING)
#define kFFEffectType_Damper_ID        ((CFUUIDRef)FFCAP_ET_DAMPER)
#define kFFEffectType_Inertia_ID       ((CFUUIDRef)FFCAP_ET_INERTIA)
#define kFFEffectType_Friction_ID      ((CFUUIDRef)FFCAP_ET_FRICTION)
#define kFFEffectType_CustomForce_ID   ((CFUUIDRef)FFCAP_ET_CUSTOMFORCE)

#endif /* fake_ForceFeedbackConstants_h_ */
