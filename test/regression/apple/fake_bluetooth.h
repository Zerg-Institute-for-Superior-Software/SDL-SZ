/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Bluetooth controllers that the system is already connected to. The delegate methods, which iOS calls on another
 * thread, are called at once by the function that they answer.
 */
#ifndef fake_bluetooth_h_
#define fake_bluetooth_h_

#include <CoreBluetooth/CoreBluetooth.h>

/* The controller has one service with these characteristics. Add them before the Bluetooth hardware is on. */
extern CBPeripheral *FakeBluetooth_AddPeripheral(NSString *name, NSString *service, NSArray<NSString *> *characteristics);

/* Turns the Bluetooth hardware on, the app must have a CBCentralManager */
extern void FakeBluetooth_PowerOn(void);

/* The controller changes the value of a characteristic, and SDL gets a notification */
extern void FakeBluetooth_Notify(CBPeripheral *peripheral, NSString *characteristic, const void *data, size_t length);

/* The last value that was written to a controller, and to which characteristic */
extern NSData *fake_bluetooth_written_value;
extern NSString *fake_bluetooth_written_uuid;

#endif /* fake_bluetooth_h_ */
