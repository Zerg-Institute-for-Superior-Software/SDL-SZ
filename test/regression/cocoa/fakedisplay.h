/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* What SDL_cocoamodes.m needs from Core Graphics, Core Video, IOKit and Core Foundation. The test that uses
 * it, regress_cocoa_modes.m, has the functions. */
#ifndef fakedisplay_h_
#define fakedisplay_h_

#include "fakecocoa.h"

/* Core Foundation */

typedef const struct __CFArray *CFArrayRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef const struct __CFBoolean *CFBooleanRef;

typedef struct
{
    int unused;
} CFCallBacks;

enum
{
    kCFCompareCaseInsensitive = 1
};

extern const CFCallBacks kCFTypeArrayCallBacks; /* An array with this retains its values */
extern const CFCallBacks kCFCopyStringDictionaryKeyCallBacks;
extern const CFCallBacks kCFTypeDictionaryValueCallBacks;
extern const CFBooleanRef kCFBooleanTrue;

extern BOOL CFEqual(CFTypeRef a, CFTypeRef b);
extern CFMutableArrayRef CFArrayCreateMutable(void *allocator, CFIndex capacity, const CFCallBacks *callbacks);
extern void CFArrayAppendValue(CFMutableArrayRef array, const void *value);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern const void *CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index);
extern void CFArrayExchangeValuesAtIndices(CFMutableArrayRef array, CFIndex a, CFIndex b);
extern CFDictionaryRef CFDictionaryCreate(void *allocator, const void **keys, const void **values, CFIndex count, const CFCallBacks *key_callbacks, const CFCallBacks *value_callbacks);

/* Displays */

typedef CGError CGDisplayErr;
typedef uint32_t CGDisplayCount;
typedef uint32_t CGDisplayChangeSummaryFlags;
typedef struct CGDisplayMode *CGDisplayModeRef;
typedef void (*CGDisplayReconfigurationCallBack)(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags, void *data);

enum
{
    kCGErrorSuccess = 0,
    kCGErrorFailure = 1000,
    kCGErrorIllegalArgument = 1001,
    kCGErrorInvalidConnection = 1002,
    kCGErrorInvalidContext = 1003,
    kCGErrorCannotComplete = 1004,
    kCGErrorNotImplemented = 1006,
    kCGErrorRangeCheck = 1007,
    kCGErrorTypeCheck = 1008,
    kCGErrorInvalidOperation = 1010,
    kCGErrorNoneAvailable = 1011
};

enum
{
    kCGDisplayBeginConfigurationFlag = 1 << 0,
    kCGDisplayMovedFlag = 1 << 1,
    kCGDisplaySetMainFlag = 1 << 2,
    kCGDisplaySetModeFlag = 1 << 3,
    kCGDisplayAddFlag = 1 << 4,
    kCGDisplayRemoveFlag = 1 << 5,
    kCGDisplayEnabledFlag = 1 << 8,
    kCGDisplayDisabledFlag = 1 << 9,
    kCGDisplayMirrorFlag = 1 << 10,
    kCGDisplayUnMirrorFlag = 1 << 11,
    kCGDisplayDesktopShapeChangedFlag = 1 << 12
};

#define kCGNullDirectDisplay ((CGDirectDisplayID)0)
#define kCGDirectMainDisplay CGMainDisplayID()

extern CFStringRef kCGDisplayShowDuplicateLowResolutionModes;

extern CGError CGGetOnlineDisplayList(uint32_t max, CGDirectDisplayID *displays, uint32_t *count);
extern BOOL CGDisplayIsMain(CGDirectDisplayID display);
extern CGDirectDisplayID CGDisplayMirrorsDisplay(CGDirectDisplayID display);
extern size_t CGDisplayPixelsWide(CGDirectDisplayID display);
extern size_t CGDisplayPixelsHigh(CGDirectDisplayID display);
extern CGError CGDisplayRegisterReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *data);
extern CGError CGDisplayRemoveReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *data);

extern CGDisplayModeRef CGDisplayCopyDisplayMode(CGDirectDisplayID display);
extern CFArrayRef CGDisplayCopyAllDisplayModes(CGDirectDisplayID display, CFDictionaryRef options);
extern CGError CGDisplaySetDisplayMode(CGDirectDisplayID display, CGDisplayModeRef mode, CFDictionaryRef options);
extern void CGDisplayModeRelease(CGDisplayModeRef mode);
extern size_t CGDisplayModeGetWidth(CGDisplayModeRef mode);
extern size_t CGDisplayModeGetHeight(CGDisplayModeRef mode);
extern size_t CGDisplayModeGetPixelWidth(CGDisplayModeRef mode);
extern size_t CGDisplayModeGetPixelHeight(CGDisplayModeRef mode);
extern double CGDisplayModeGetRefreshRate(CGDisplayModeRef mode);
extern uint32_t CGDisplayModeGetIOFlags(CGDisplayModeRef mode);
extern BOOL CGDisplayModeIsUsableForDesktopGUI(CGDisplayModeRef mode);
extern CFStringRef CGDisplayModeCopyPixelEncoding(CGDisplayModeRef mode);

/* Fading a display */

typedef uint32_t CGDisplayFadeReservationToken;

#define kCGDisplayFadeReservationInvalidToken 0
#define kCGDisplayBlendNormal                 0.0f
#define kCGDisplayBlendSolidColor             1.0f

extern CGError CGAcquireDisplayFadeReservation(float seconds, CGDisplayFadeReservationToken *token);
extern CGError CGReleaseDisplayFadeReservation(CGDisplayFadeReservationToken token);
extern CGError CGDisplayFade(CGDisplayFadeReservationToken token, float duration, float start, float end, float red, float green, float blue, BOOL synchronous);

/* Core Video */

typedef struct
{
    int64_t timeValue;
    int32_t timeScale;
    int32_t flags;
} CVTime;

#define kCVTimeIsIndefinite (1 << 0)

typedef struct __CVDisplayLink *CVDisplayLinkRef;

extern int32_t CVDisplayLinkCreateWithCGDisplay(CGDirectDisplayID display, CVDisplayLinkRef *link);
extern void CVDisplayLinkRelease(CVDisplayLinkRef link);
extern CVTime CVDisplayLinkGetNominalOutputVideoRefreshPeriod(CVDisplayLinkRef link);

/* IOKit */

#define IOGRAPHICSTYPES_REV 63

enum
{
    kDisplayModeValidFlag = 0x00000001,
    kDisplayModeSafeFlag = 0x00000002,
    kDisplayModeInterlacedFlag = 0x00000040,
    kDisplayModeNeverShowFlag = 0x00000080,
    kDisplayModeNotGraphicsQualityFlag = 0x00001000
};

#define IO32BitDirectPixels  "--------RRRRRRRRGGGGGGGGBBBBBBBB"
#define IO16BitDirectPixels  "-RRRRRGGGGGBBBBB"
#define kIO30BitDirectPixels "--RRRRRRRRRRGGGGGGGGGGBBBBBBBBBB"
#define kDisplayProductName  "DisplayProductName"

enum
{
    kIODisplayOnlyPreferredName = 0x00000200
};

typedef uint32_t io_service_t;

extern io_service_t CGDisplayIOServicePort(CGDirectDisplayID display);
extern CFDictionaryRef IODisplayCreateInfoDictionary(io_service_t service, uint32_t options);

/* The screens and names of the displays */

@interface NSScreen (NotFakedForDisplays)
@property(readonly) NSDictionary *deviceDescription;
@property(readonly, copy) NSString *localizedName;
@property(readonly) NSRect visibleFrame;
@property(readonly) CGFloat maximumExtendedDynamicRangeColorComponentValue;
@property(readonly) CGFloat maximumPotentialExtendedDynamicRangeColorComponentValue;
@end

@interface NSNumber (NotFakedForDisplays)
@property(readonly) unsigned int unsignedIntValue;
@end

@interface NSDictionary (NotFakedForDisplays)
- (NSUInteger)count;
- (NSArray *)allKeys;
@end

#endif /* fakedisplay_h_ */
