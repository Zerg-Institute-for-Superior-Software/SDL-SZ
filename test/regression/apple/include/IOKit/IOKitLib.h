/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of IOKit that SDL's haptic code and hidapi need, see fake_iokit.c and regress_apple_hid.c */
#ifndef fake_IOKitLib_h_
#define fake_IOKitLib_h_

#include <CoreFoundation/CoreFoundation.h>

typedef int kern_return_t;
#define KERN_SUCCESS          0
#define KERN_INVALID_ARGUMENT 4
typedef kern_return_t IOReturn;
#define kIOReturnSuccess  KERN_SUCCESS
#define kIOReturnError    ((IOReturn)0xe00002bc)
#define kIOReturnNoDevice ((IOReturn)0xe00002c0)
#define kIOReturnInvalid  ((IOReturn)0xe0000001)

typedef unsigned int mach_port_t;
#define MACH_PORT_NULL ((mach_port_t)0)
typedef mach_port_t io_object_t;
typedef io_object_t io_iterator_t;
typedef io_object_t io_registry_entry_t;
typedef io_object_t io_service_t;
#define IO_OBJECT_NULL ((io_object_t)0)

typedef UInt32 IOOptionBits;
#define kNilOptions        0
#define kIOMainPortDefault ((mach_port_t)0)
#define kIOServicePlane    "IOService"

extern CFMutableDictionaryRef IOServiceMatching(const char *name);
extern kern_return_t IOServiceGetMatchingServices(mach_port_t port, CFDictionaryRef matching, io_iterator_t *existing);
extern io_service_t IOServiceGetMatchingService(mach_port_t port, CFDictionaryRef matching);
extern Boolean IOIteratorIsValid(io_iterator_t iterator);
extern io_object_t IOIteratorNext(io_iterator_t iterator);

extern kern_return_t IOObjectRetain(io_object_t object);
extern kern_return_t IOObjectRelease(io_object_t object);
extern Boolean IOObjectIsEqualTo(io_object_t object, io_object_t other);

extern kern_return_t IORegistryEntryCreateCFProperties(io_registry_entry_t entry, CFMutableDictionaryRef *properties, CFAllocatorRef allocator, IOOptionBits options);
extern CFTypeRef IORegistryEntryCreateCFProperty(io_registry_entry_t entry, CFStringRef key, CFAllocatorRef allocator, IOOptionBits options);
extern io_registry_entry_t IORegistryEntryFromPath(mach_port_t port, const char *path);
extern kern_return_t IORegistryEntryGetRegistryEntryID(io_registry_entry_t entry, uint64_t *id);
extern CFMutableDictionaryRef IORegistryEntryIDMatching(uint64_t id);
extern kern_return_t IORegistryEntryGetParentEntry(io_registry_entry_t entry, const char *plane, io_registry_entry_t *parent);

#endif /* fake_IOKitLib_h_ */
