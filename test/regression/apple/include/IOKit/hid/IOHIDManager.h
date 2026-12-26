/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the HID manager that hidapi needs, see regress_apple_hid.c */
#ifndef fake_IOHIDManager_h_
#define fake_IOHIDManager_h_

#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hid/IOHIDLib.h>

typedef struct __IOHIDManager *IOHIDManagerRef;

typedef enum
{
    kIOHIDReportTypeInput,
    kIOHIDReportTypeOutput,
    kIOHIDReportTypeFeature
} IOHIDReportType;

#define kIOHIDOptionsTypeNone        0x00
#define kIOHIDOptionsTypeSeizeDevice 0x01

typedef void (*IOHIDCallback)(void *context, IOReturn result, void *sender);
typedef void (*IOHIDReportCallback)(void *context, IOReturn result, void *sender, IOHIDReportType type, uint32_t id, uint8_t *report, CFIndex length);

extern IOHIDManagerRef IOHIDManagerCreate(CFAllocatorRef allocator, IOOptionBits options);
extern IOReturn IOHIDManagerClose(IOHIDManagerRef manager, IOOptionBits options);
extern void IOHIDManagerSetDeviceMatching(IOHIDManagerRef manager, CFDictionaryRef matching);
extern void IOHIDManagerScheduleWithRunLoop(IOHIDManagerRef manager, CFRunLoopRef loop, CFStringRef mode);
extern void IOHIDManagerUnscheduleFromRunLoop(IOHIDManagerRef manager, CFRunLoopRef loop, CFStringRef mode);
extern CFSetRef IOHIDManagerCopyDevices(IOHIDManagerRef manager);

extern IOHIDDeviceRef IOHIDDeviceCreate(CFAllocatorRef allocator, io_service_t service);
extern io_service_t IOHIDDeviceGetService(IOHIDDeviceRef device);
extern CFTypeRef IOHIDDeviceGetProperty(IOHIDDeviceRef device, CFStringRef key);
extern IOReturn IOHIDDeviceOpen(IOHIDDeviceRef device, IOOptionBits options);
extern IOReturn IOHIDDeviceClose(IOHIDDeviceRef device, IOOptionBits options);
extern void IOHIDDeviceRegisterInputReportCallback(IOHIDDeviceRef device, uint8_t *report, CFIndex length, IOHIDReportCallback callback, void *context);
extern void IOHIDDeviceRegisterRemovalCallback(IOHIDDeviceRef device, IOHIDCallback callback, void *context);
extern void IOHIDDeviceScheduleWithRunLoop(IOHIDDeviceRef device, CFRunLoopRef loop, CFStringRef mode);
extern void IOHIDDeviceUnscheduleFromRunLoop(IOHIDDeviceRef device, CFRunLoopRef loop, CFStringRef mode);
extern IOReturn IOHIDDeviceSetReport(IOHIDDeviceRef device, IOHIDReportType type, CFIndex id, const uint8_t *report, CFIndex length);
extern IOReturn IOHIDDeviceGetReport(IOHIDDeviceRef device, IOHIDReportType type, CFIndex id, uint8_t *report, CFIndex *length);

#endif /* fake_IOHIDManager_h_ */
