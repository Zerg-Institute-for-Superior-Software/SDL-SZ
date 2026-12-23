/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A fake IOKit registry with force feedback devices, for the regression tests */
#ifndef fake_iokit_h_
#define fake_iokit_h_

#include <stdbool.h>

#include <ForceFeedback/ForceFeedback.h>

typedef struct FakeHIDDevice
{
    const char *product;     /* the name in the properties of the HID device, NULL if there is none */
    const char *usb_product; /* the name in the properties of its USB device */
    long usage_page;
    long usage;
} FakeHIDDevice;

/* What can go wrong while SDL looks for the USB device */
typedef enum FakeIOKitFailure
{
    FAKE_IOKIT_OK,
    FAKE_IOKIT_NO_PARENT,
    FAKE_IOKIT_NO_GRANDPARENT,
    FAKE_IOKIT_NO_USB_PROPERTIES,
    FAKE_IOKIT_NULL_USB_PROPERTIES,
    FAKE_IOKIT_BAD_STRING
} FakeIOKitFailure;

typedef struct FakeIOKit
{
    /* What the test can change */
    const FakeHIDDevice *devices;
    int num_devices;
    FakeIOKitFailure failure;

    /* What SDL did */
    int num_dictionaries;    /* dictionaries that are still alive */
    int num_references;      /* references to objects of the registry */
    int num_ff_devices;      /* open force feedback devices */
    int num_errors;          /* things that IOKit doesn't allow */
    FFEFFECT last_effect;    /* the parameters of the last effect, the pointers in it may be dangling */
} FakeIOKit;

extern FakeIOKit fake_iokit;

/* The service of the device with this index */
extern io_service_t FakeIOKit_GetService(int device_index);

#endif /* fake_iokit_h_ */
