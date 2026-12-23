/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The property names of HID devices that SDL's haptic code and hidapi need */
#ifndef fake_IOHIDKeys_h_
#define fake_IOHIDKeys_h_

#define kIOHIDDeviceKey             "IOHIDDevice"
#define kIOHIDTransportKey          "Transport"
#define kIOHIDVendorIDKey           "VendorID"
#define kIOHIDProductIDKey          "ProductID"
#define kIOHIDVersionNumberKey      "VersionNumber"
#define kIOHIDManufacturerKey       "Manufacturer"
#define kIOHIDProductKey            "Product"
#define kIOHIDSerialNumberKey       "SerialNumber"
#define kIOHIDLocationIDKey         "LocationID"
#define kIOHIDDeviceUsageKey        "DeviceUsage"
#define kIOHIDDeviceUsagePageKey    "DeviceUsagePage"
#define kIOHIDDeviceUsagePairsKey   "DeviceUsagePairs"
#define kIOHIDPrimaryUsageKey       "PrimaryUsage"
#define kIOHIDPrimaryUsagePageKey   "PrimaryUsagePage"
#define kIOHIDMaxInputReportSizeKey "MaxInputReportSize"
#define kIOHIDReportDescriptorKey   "ReportDescriptor"
#define kIOHIDVirtualHIDevice       "HIDVirtualDevice"

#define kIOHIDTransportUSBValue       "USB"
#define kIOHIDTransportBluetoothValue "Bluetooth"
#define kIOHIDTransportI2CValue       "I2C"
#define kIOHIDTransportSPIValue       "SPI"

#endif /* fake_IOHIDKeys_h_ */
