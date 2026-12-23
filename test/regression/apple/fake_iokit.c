/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fake_iokit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FakeIOKit fake_iokit;

/* The objects of the registry are just numbers. The devices start at 1, and have a parent and a grandparent. */
#define FIRST_DEVICE      0x001
#define FIRST_PARENT      0x101
#define FIRST_GRANDPARENT 0x201
#define ITERATOR          0x301

static int iterator_index;

static void ReportError(const char *message)
{
    fprintf(stderr, "fake_iokit: %s\n", message);
    ++fake_iokit.num_errors;
}

io_service_t FakeIOKit_GetService(int device_index)
{
    return (io_service_t)(FIRST_DEVICE + device_index);
}

/* CoreFoundation */

struct __CFNumber
{
    long value;
};

struct __CFDictionary
{
    int references;
    bool is_usb;
    struct __CFString product;
    struct __CFNumber usage_page;
    struct __CFNumber usage;
};

static CFMutableDictionaryRef CreateDictionary(void)
{
    CFMutableDictionaryRef dictionary = (CFMutableDictionaryRef)calloc(1, sizeof(*dictionary));

    if (!dictionary) {
        abort();
    }
    dictionary->references = 1;
    ++fake_iokit.num_dictionaries;
    return dictionary;
}

void CFRelease(CFTypeRef object)
{
    /* These are the only objects that SDL gets with a reference */
    CFMutableDictionaryRef dictionary = (CFMutableDictionaryRef)object;

    if (!dictionary || dictionary->references != 1) {
        ReportError("CFRelease() of something that is no dictionary");
        return;
    }
    dictionary->references = 0;
    --fake_iokit.num_dictionaries;
    free(dictionary);
}

const void *CFDictionaryGetValue(CFDictionaryRef dictionary, const void *key)
{
    const char *name = ((CFStringRef)key)->text;

    if (dictionary->references != 1) {
        ReportError("a released dictionary is used");
        return NULL;
    }
    if (strcmp(name, dictionary->is_usb ? "USB Product Name" : "Product") == 0) {
        return dictionary->product.text ? &dictionary->product : NULL;
    }
    if (!dictionary->is_usb && strcmp(name, "PrimaryUsagePage") == 0) {
        return &dictionary->usage_page;
    }
    if (!dictionary->is_usb && strcmp(name, "PrimaryUsage") == 0) {
        return &dictionary->usage;
    }
    return NULL;
}

CFStringEncoding CFStringGetSystemEncoding(void)
{
    return 0;
}

Boolean CFStringGetCString(CFStringRef string, char *buffer, CFIndex size, CFStringEncoding encoding)
{
    (void)encoding;
    if (fake_iokit.failure == FAKE_IOKIT_BAD_STRING || (CFIndex)strlen(string->text) >= size) {
        return 0;
    }
    strcpy(buffer, string->text);
    return 1;
}

Boolean CFNumberGetValue(CFNumberRef number, CFNumberType type, void *value)
{
    if (type != kCFNumberLongType) {
        ReportError("unknown type of number");
        return 0;
    }
    *(long *)value = number->value;
    return 1;
}

/* IOKit */

CFMutableDictionaryRef IOServiceMatching(const char *name)
{
    (void)name;
    return CreateDictionary();
}

kern_return_t IOServiceGetMatchingServices(mach_port_t port, CFDictionaryRef matching, io_iterator_t *existing)
{
    (void)port;
    CFRelease(matching);
    iterator_index = 0;
    *existing = ITERATOR;
    ++fake_iokit.num_references;
    return KERN_SUCCESS;
}

Boolean IOIteratorIsValid(io_iterator_t iterator)
{
    return iterator == ITERATOR;
}

io_object_t IOIteratorNext(io_iterator_t iterator)
{
    if (iterator != ITERATOR || iterator_index >= fake_iokit.num_devices) {
        return IO_OBJECT_NULL;
    }
    ++fake_iokit.num_references;
    return (io_object_t)(FIRST_DEVICE + iterator_index++);
}

kern_return_t IOObjectRetain(io_object_t object)
{
    if (object == IO_OBJECT_NULL) {
        ReportError("IOObjectRetain() of no object");
        return kIOReturnError;
    }
    ++fake_iokit.num_references;
    return KERN_SUCCESS;
}

kern_return_t IOObjectRelease(io_object_t object)
{
    if (object == IO_OBJECT_NULL) {
        ReportError("IOObjectRelease() of no object");
        return kIOReturnError;
    }
    --fake_iokit.num_references;
    return KERN_SUCCESS;
}

Boolean IOObjectIsEqualTo(io_object_t object, io_object_t other)
{
    return object == other;
}

kern_return_t IORegistryEntryCreateCFProperties(io_registry_entry_t entry, CFMutableDictionaryRef *properties, CFAllocatorRef allocator, IOOptionBits options)
{
    const bool is_usb = (entry >= FIRST_GRANDPARENT);
    const FakeHIDDevice *device = &fake_iokit.devices[entry - (is_usb ? FIRST_GRANDPARENT : FIRST_DEVICE)];
    CFMutableDictionaryRef dictionary;

    (void)allocator;
    (void)options;
    if (is_usb && fake_iokit.failure == FAKE_IOKIT_NO_USB_PROPERTIES) {
        return kIOReturnError;
    }
    if (is_usb && fake_iokit.failure == FAKE_IOKIT_NULL_USB_PROPERTIES) {
        *properties = NULL;
        return KERN_SUCCESS;
    }
    dictionary = CreateDictionary();
    dictionary->is_usb = is_usb;
    dictionary->product.text = is_usb ? device->usb_product : device->product;
    dictionary->usage_page.value = device->usage_page;
    dictionary->usage.value = device->usage;
    *properties = dictionary;
    return KERN_SUCCESS;
}

kern_return_t IORegistryEntryGetParentEntry(io_registry_entry_t entry, const char *plane, io_registry_entry_t *parent)
{
    const FakeIOKitFailure failure = (entry >= FIRST_PARENT) ? FAKE_IOKIT_NO_GRANDPARENT : FAKE_IOKIT_NO_PARENT;

    (void)plane;
    if (fake_iokit.failure == failure) {
        return kIOReturnNoDevice;
    }
    *parent = entry + (FIRST_PARENT - FIRST_DEVICE);
    ++fake_iokit.num_references;
    return KERN_SUCCESS;
}

/* ForceFeedback */

struct __FFDeviceObject
{
    int num_effects;
};

struct __FFEffectObject
{
    FFDeviceObjectReference device;
};

HRESULT FFIsForceFeedback(io_service_t device)
{
    (void)device;
    return FF_OK;
}

HRESULT FFCreateDevice(io_service_t device, FFDeviceObjectReference *reference)
{
    (void)device;
    *reference = (FFDeviceObjectReference)calloc(1, sizeof(**reference));
    if (!*reference) {
        return FFERR_OUTOFMEMORY;
    }
    ++fake_iokit.num_ff_devices;
    return FF_OK;
}

HRESULT FFReleaseDevice(FFDeviceObjectReference device)
{
    if (device->num_effects != 0) {
        ReportError("a device is released before its effects");
    }
    --fake_iokit.num_ff_devices;
    free(device);
    return FF_OK;
}

HRESULT FFDeviceGetForceFeedbackCapabilities(FFDeviceObjectReference device, FFCAPABILITIES *capabilities)
{
    (void)device;
    memset(capabilities, 0, sizeof(*capabilities));
    capabilities->supportedEffects = 0xFFF; /* all of them */
    capabilities->numFfAxes = 2;
    capabilities->ffAxes[0] = 0;
    capabilities->ffAxes[1] = 4;
    capabilities->storageCapacity = 4;
    capabilities->playbackCapacity = 4;
    return FF_OK;
}

HRESULT FFDeviceGetForceFeedbackProperty(FFDeviceObjectReference device, UInt32 property, void *value, UInt32 size)
{
    (void)device;
    (void)property;
    memset(value, 0, size);
    return FF_OK;
}

HRESULT FFDeviceSetForceFeedbackProperty(FFDeviceObjectReference device, UInt32 property, void *value)
{
    (void)device;
    (void)property;
    (void)value;
    return FF_OK;
}

HRESULT FFDeviceSendForceFeedbackCommand(FFDeviceObjectReference device, UInt32 flags)
{
    (void)device;
    (void)flags;
    return FF_OK;
}

HRESULT FFDeviceCreateEffect(FFDeviceObjectReference device, CFUUIDRef type, FFEFFECT *definition, FFEffectObjectReference *reference)
{
    (void)type;
    *reference = (FFEffectObjectReference)calloc(1, sizeof(**reference));
    if (!*reference) {
        return FFERR_OUTOFMEMORY;
    }
    (*reference)->device = device;
    ++device->num_effects;
    fake_iokit.last_effect = *definition;
    return FF_OK;
}

HRESULT FFDeviceReleaseEffect(FFDeviceObjectReference device, FFEffectObjectReference effect)
{
    if (effect->device != device) {
        ReportError("the effect belongs to another device");
        return FFERR_INVALIDPARAM;
    }
    --device->num_effects;
    free(effect);
    return FF_OK;
}

HRESULT FFEffectSetParameters(FFEffectObjectReference effect, FFEFFECT *definition, FFEffectParameterFlag flags)
{
    (void)effect;
    (void)flags;
    fake_iokit.last_effect = *definition;
    return FF_OK;
}

HRESULT FFEffectStart(FFEffectObjectReference effect, UInt32 iterations, UInt32 flags)
{
    (void)effect;
    (void)iterations;
    (void)flags;
    return FF_OK;
}

HRESULT FFEffectStop(FFEffectObjectReference effect)
{
    (void)effect;
    return FF_OK;
}

HRESULT FFEffectGetEffectStatus(FFEffectObjectReference effect, FFEffectStatusFlag *status)
{
    (void)effect;
    *status = 0;
    return FF_OK;
}
