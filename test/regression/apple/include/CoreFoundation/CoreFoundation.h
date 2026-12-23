/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of CoreFoundation that SDL's code for IOKit and CoreAudio needs. See fake_iokit.c, but some tests have
   functions of their own. */
#ifndef fake_CoreFoundation_h_
#define fake_CoreFoundation_h_

#include <stdint.h>

typedef uint8_t UInt8;
typedef int32_t SInt32;
typedef uint32_t UInt32;
typedef unsigned char Boolean;
typedef long CFIndex;
typedef unsigned long CFTypeID;
typedef unsigned long CFOptionFlags;

typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFArray *CFArrayRef;
typedef const struct __CFBoolean *CFBooleanRef;
typedef const struct __CFData *CFDataRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
typedef const struct __CFNumber *CFNumberRef;
typedef const struct __CFSet *CFSetRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFUUID *CFUUIDRef;

#define kCFAllocatorDefault ((CFAllocatorRef)0)

#ifndef FALSE
#define FALSE 0
#endif

typedef struct
{
    CFIndex location;
    CFIndex length;
} CFRange;

typedef enum
{
    kCFCompareLessThan = -1,
    kCFCompareEqualTo = 0,
    kCFCompareGreaterThan = 1
} CFComparisonResult;

extern const double kCFCoreFoundationVersionNumber;
extern const CFBooleanRef kCFBooleanTrue;
extern CFTypeID CFGetTypeID(CFTypeRef object);

struct __CFString
{
    const char *text;
};
#define CFSTR(string) (&(const struct __CFString){ string })

typedef UInt32 CFStringEncoding;
#define kCFStringEncodingASCII   0x0600
#define kCFStringEncodingUTF8    0x08000100
#define kCFStringEncodingUTF32LE 0x1c000100
extern CFTypeID CFStringGetTypeID(void);
extern CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator, const char *text, CFStringEncoding encoding);
extern CFIndex CFStringGetBytes(CFStringRef string, CFRange range, CFStringEncoding encoding, UInt8 loss_byte, Boolean external, UInt8 *buffer, CFIndex size, CFIndex *used_size);
extern CFComparisonResult CFStringCompare(CFStringRef a, CFStringRef b, CFOptionFlags options);
extern Boolean CFStringHasPrefix(CFStringRef string, CFStringRef prefix);
extern CFStringEncoding CFStringGetSystemEncoding(void);
extern CFIndex CFStringGetLength(CFStringRef string);
extern CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef string, char *buffer, CFIndex size, CFStringEncoding encoding);

typedef CFIndex CFNumberType;
#define kCFNumberSInt32Type 3
#define kCFNumberShortType  8
#define kCFNumberLongType   10
extern CFTypeID CFNumberGetTypeID(void);
extern CFNumberRef CFNumberCreate(CFAllocatorRef allocator, CFNumberType type, const void *value);
extern Boolean CFNumberGetValue(CFNumberRef number, CFNumberType type, void *value);

extern CFTypeID CFArrayGetTypeID(void);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern const void *CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index);

extern CFTypeID CFDataGetTypeID(void);
extern const UInt8 *CFDataGetBytePtr(CFDataRef data);
extern CFIndex CFDataGetLength(CFDataRef data);

typedef struct
{
    CFIndex version;
} CFDictionaryKeyCallBacks;
typedef CFDictionaryKeyCallBacks CFDictionaryValueCallBacks;
extern const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks;
extern const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks;
extern CFTypeID CFDictionaryGetTypeID(void);
extern CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef allocator, CFIndex capacity, const CFDictionaryKeyCallBacks *key_callbacks, const CFDictionaryValueCallBacks *value_callbacks);
extern void CFDictionarySetValue(CFMutableDictionaryRef dictionary, const void *key, const void *value);
extern Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef dictionary, const void *key, const void **value);
extern const void *CFDictionaryGetValue(CFDictionaryRef dictionary, const void *key);

extern CFIndex CFSetGetCount(CFSetRef set);
extern void CFSetGetValues(CFSetRef set, const void **values);

extern void CFRelease(CFTypeRef object);

typedef struct __CFRunLoop *CFRunLoopRef;
typedef struct __CFRunLoopSource *CFRunLoopSourceRef;
typedef struct
{
    CFIndex version;
    void *info;
    void (*perform)(void *info);
} CFRunLoopSourceContext;
enum
{
    kCFRunLoopRunFinished = 1,
    kCFRunLoopRunStopped = 2,
    kCFRunLoopRunTimedOut = 3,
    kCFRunLoopRunHandledSource = 4
};
typedef double CFTimeInterval;
#define kCFRunLoopDefaultMode CFSTR("default")
extern CFRunLoopRef CFRunLoopGetCurrent(void);
extern CFRunLoopRef CFRunLoopGetMain(void);
extern void CFRunLoopStop(CFRunLoopRef loop);
extern void CFRunLoopWakeUp(CFRunLoopRef loop);
extern void CFRunLoopAddSource(CFRunLoopRef loop, CFRunLoopSourceRef source, CFStringRef mode);
extern CFRunLoopSourceRef CFRunLoopSourceCreate(CFAllocatorRef allocator, CFIndex order, CFRunLoopSourceContext *context);
extern void CFRunLoopSourceSignal(CFRunLoopSourceRef source);
extern SInt32 CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds, Boolean return_after_source);

#endif /* fake_CoreFoundation_h_ */
