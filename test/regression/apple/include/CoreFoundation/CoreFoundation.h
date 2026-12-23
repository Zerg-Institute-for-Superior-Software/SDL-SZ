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

typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
typedef const struct __CFNumber *CFNumberRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFUUID *CFUUIDRef;

#define kCFAllocatorDefault ((CFAllocatorRef)0)

struct __CFString
{
    const char *text;
};
#define CFSTR(string) (&(const struct __CFString){ string })

typedef UInt32 CFStringEncoding;
#define kCFStringEncodingUTF8 0x08000100
extern CFStringEncoding CFStringGetSystemEncoding(void);
extern CFIndex CFStringGetLength(CFStringRef string);
extern CFIndex CFStringGetMaximumSizeForEncoding(CFIndex length, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef string, char *buffer, CFIndex size, CFStringEncoding encoding);

typedef CFIndex CFNumberType;
#define kCFNumberLongType 10
extern Boolean CFNumberGetValue(CFNumberRef number, CFNumberType type, void *value);

extern const void *CFDictionaryGetValue(CFDictionaryRef dictionary, const void *key);
extern void CFRelease(CFTypeRef object);

typedef struct __CFRunLoop *CFRunLoopRef;
typedef double CFTimeInterval;
#define kCFRunLoopDefaultMode CFSTR("default")
extern CFRunLoopRef CFRunLoopGetCurrent(void);
extern SInt32 CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds, Boolean return_after_source);

#endif /* fake_CoreFoundation_h_ */
