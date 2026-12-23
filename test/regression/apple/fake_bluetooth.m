/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See fake_bluetooth.h */
#include "fake_bluetooth.h"

#include <mach/mach_time.h>

#include <stdio.h>
#include <stdlib.h>

NSString *const CBAdvertisementDataLocalNameKey = @"kCBAdvDataLocalName";

NSData *fake_bluetooth_written_value;
NSString *fake_bluetooth_written_uuid;

static NSMutableArray<CBPeripheral *> *peripherals;
static CBCentralManager *__unsafe_unretained central_manager;

@interface CBCharacteristic ()
@property(nonatomic, strong) CBUUID *UUID;
@property(nonatomic, strong) NSData *value;
@end

@interface CBService ()
@property(nonatomic, strong) CBUUID *UUID;
@property(nonatomic, strong) NSArray<CBCharacteristic *> *characteristics;
@end

@interface CBPeripheral ()
@property(nonatomic, strong) NSUUID *identifier;
@property(nonatomic, strong) NSString *name;
@property(nonatomic) CBPeripheralState state;
@property(nonatomic, strong) NSArray<CBService *> *services;
@end

@interface CBCentralManager ()
@property(nonatomic) CBManagerState state;
@property(nonatomic, weak) id<CBCentralManagerDelegate> delegate;
@end

@implementation CBUUID

+ (CBUUID *)UUIDWithString:(NSString *)string
{
    CBUUID *uuid = [self new];
    uuid->_UUIDString = string;
    return uuid;
}

- (BOOL)isEqual:(id)object
{
    return [object isKindOfClass:[CBUUID class]] && [_UUIDString isEqualToString:[(CBUUID *)object UUIDString]];
}

@end

@implementation CBDescriptor
@end

@implementation CBCharacteristic
@end

@implementation CBService
@end

@implementation CBPeripheral

- (void)discoverServices:(NSArray<CBUUID *> *)uuids
{
    [self.delegate peripheral:self didDiscoverServices:nil];
}

- (void)discoverCharacteristics:(NSArray<CBUUID *> *)uuids forService:(CBService *)service
{
    [self.delegate peripheral:self didDiscoverCharacteristicsForService:service error:nil];
}

- (void)discoverDescriptorsForCharacteristic:(CBCharacteristic *)characteristic
{
    [self.delegate peripheral:self didDiscoverDescriptorsForCharacteristic:characteristic error:nil];
}

- (void)readValueForCharacteristic:(CBCharacteristic *)characteristic
{
    [self.delegate peripheral:self didUpdateValueForCharacteristic:characteristic error:nil];
}

- (void)writeValue:(NSData *)data forCharacteristic:(CBCharacteristic *)characteristic type:(CBCharacteristicWriteType)type
{
    fake_bluetooth_written_value = data;
    fake_bluetooth_written_uuid = characteristic.UUID.UUIDString;
    [self.delegate peripheral:self didWriteValueForCharacteristic:characteristic error:nil];
}

- (void)setNotifyValue:(BOOL)enabled forCharacteristic:(CBCharacteristic *)characteristic
{
    [self.delegate peripheral:self didUpdateNotificationStateForCharacteristic:characteristic error:nil];
}

@end

@implementation CBCentralManager

- (instancetype)initWithDelegate:(id<CBCentralManagerDelegate>)delegate queue:(dispatch_queue_t)queue
{
    _delegate = delegate;
    _state = CBManagerStatePoweredOff;
    central_manager = self;
    return self;
}

- (NSArray<CBPeripheral *> *)retrieveConnectedPeripheralsWithServices:(NSArray<CBUUID *> *)uuids
{
    return peripherals;
}

- (void)connectPeripheral:(CBPeripheral *)peripheral options:(NSDictionary *)options
{
    peripheral.state = CBPeripheralStateConnected;
    [self.delegate centralManager:self didConnectPeripheral:peripheral];
}

- (void)cancelPeripheralConnection:(CBPeripheral *)peripheral
{
    peripheral.state = CBPeripheralStateDisconnected;
    [self.delegate centralManager:self didDisconnectPeripheral:peripheral error:nil];
}

- (void)scanForPeripheralsWithServices:(NSArray<CBUUID *> *)uuids options:(NSDictionary *)options
{
}

- (void)stopScan
{
}

@end

CBPeripheral *FakeBluetooth_AddPeripheral(NSString *name, NSString *service_uuid, NSArray<NSString *> *characteristic_uuids)
{
    NSMutableArray<CBCharacteristic *> *characteristics = [NSMutableArray new];
    CBService *service = [CBService new];
    CBPeripheral *peripheral = [CBPeripheral new];

    for (NSString *uuid in characteristic_uuids) {
        CBCharacteristic *characteristic = [CBCharacteristic new];
        characteristic.UUID = [CBUUID UUIDWithString:uuid];
        [characteristics addObject:characteristic];
    }
    service.UUID = [CBUUID UUIDWithString:service_uuid];
    service.characteristics = characteristics;
    peripheral.name = name;
    peripheral.identifier = [NSUUID new];
    peripheral.services = @[ service ];

    if (!peripherals) {
        peripherals = [NSMutableArray new];
    }
    [peripherals addObject:peripheral];
    return peripheral;
}

void FakeBluetooth_PowerOn(void)
{
    central_manager.state = CBManagerStatePoweredOn;
    [central_manager.delegate centralManagerDidUpdateState:central_manager];
}

void FakeBluetooth_Notify(CBPeripheral *peripheral, NSString *uuid, const void *data, size_t length)
{
    for (CBService *service in peripheral.services) {
        for (CBCharacteristic *characteristic in service.characteristics) {
            if ([characteristic.UUID.UUIDString isEqualToString:uuid]) {
                characteristic.value = [NSData dataWithBytes:data length:length];
                [peripheral.delegate peripheral:peripheral didUpdateValueForCharacteristic:characteristic error:nil];
                return;
            }
        }
    }
    fprintf(stderr, "fake_bluetooth: no characteristic %s\n", [uuid UTF8String]);
    abort();
}

int mach_timebase_info(mach_timebase_info_data_t *info)
{
    info->numer = 1;
    info->denom = 1;
    return 0;
}

/* Every look at the clock takes a second */
uint64_t mach_approximate_time(void)
{
    static uint64_t now = 3600 * NSEC_PER_SEC;

    now += NSEC_PER_SEC;
    return now;
}

CFRunLoopRunResult CFRunLoopRunInMode(const void *mode, double seconds, unsigned char return_after_source_handled)
{
    return kCFRunLoopRunTimedOut;
}
