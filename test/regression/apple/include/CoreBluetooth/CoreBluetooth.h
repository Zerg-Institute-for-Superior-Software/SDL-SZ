/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of CoreBluetooth that SDL's HID code for iOS needs, see fake_bluetooth.m */
#ifndef fake_CoreBluetooth_h_
#define fake_CoreBluetooth_h_

#include <Foundation/Foundation.h>

@class CBCentralManager, CBCharacteristic, CBPeripheral, CBService;

typedef enum
{
    CBManagerStateUnknown,
    CBManagerStateResetting,
    CBManagerStateUnsupported,
    CBManagerStateUnauthorized,
    CBManagerStatePoweredOff,
    CBManagerStatePoweredOn
} CBManagerState;

typedef enum
{
    CBPeripheralStateDisconnected,
    CBPeripheralStateConnecting,
    CBPeripheralStateConnected,
    CBPeripheralStateDisconnecting
} CBPeripheralState;

typedef enum
{
    CBCharacteristicWriteWithResponse,
    CBCharacteristicWriteWithoutResponse
} CBCharacteristicWriteType;

extern NSString *const CBAdvertisementDataLocalNameKey;

@protocol CBPeripheralDelegate <NSObject>
@optional
- (void)peripheral:(CBPeripheral *)peripheral didDiscoverServices:(NSError *)error;
- (void)peripheral:(CBPeripheral *)peripheral didDiscoverCharacteristicsForService:(CBService *)service error:(NSError *)error;
- (void)peripheral:(CBPeripheral *)peripheral didDiscoverDescriptorsForCharacteristic:(CBCharacteristic *)characteristic error:(NSError *)error;
- (void)peripheral:(CBPeripheral *)peripheral didUpdateValueForCharacteristic:(CBCharacteristic *)characteristic error:(NSError *)error;
- (void)peripheral:(CBPeripheral *)peripheral didWriteValueForCharacteristic:(CBCharacteristic *)characteristic error:(NSError *)error;
- (void)peripheral:(CBPeripheral *)peripheral didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)characteristic error:(NSError *)error;
@end

@protocol CBCentralManagerDelegate <NSObject>
- (void)centralManagerDidUpdateState:(CBCentralManager *)central;
@optional
- (void)centralManager:(CBCentralManager *)central didConnectPeripheral:(CBPeripheral *)peripheral;
- (void)centralManager:(CBCentralManager *)central didFailToConnectPeripheral:(CBPeripheral *)peripheral error:(NSError *)error;
- (void)centralManager:(CBCentralManager *)central didDiscoverPeripheral:(CBPeripheral *)peripheral advertisementData:(NSDictionary *)data RSSI:(NSNumber *)rssi;
- (void)centralManager:(CBCentralManager *)central didDisconnectPeripheral:(CBPeripheral *)peripheral error:(NSError *)error;
@end

@interface CBUUID : NSObject
+ (CBUUID *)UUIDWithString:(NSString *)string;
@property(nonatomic, readonly) NSString *UUIDString;
@end

@interface CBDescriptor : NSObject
@end

@interface CBCharacteristic : NSObject
@property(nonatomic, readonly) CBUUID *UUID;
@property(nonatomic, readonly) NSData *value;
@property(nonatomic, readonly) NSArray<CBDescriptor *> *descriptors;
@end

@interface CBService : NSObject
@property(nonatomic, readonly) CBUUID *UUID;
@property(nonatomic, readonly) NSArray<CBCharacteristic *> *characteristics;
@end

@interface CBPeripheral : NSObject
@property(nonatomic, readonly) NSUUID *identifier;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, weak) id<CBPeripheralDelegate> delegate;
@property(nonatomic, readonly) CBPeripheralState state;
@property(nonatomic, readonly) NSArray<CBService *> *services;
- (void)discoverServices:(NSArray<CBUUID *> *)uuids;
- (void)discoverCharacteristics:(NSArray<CBUUID *> *)uuids forService:(CBService *)service;
- (void)discoverDescriptorsForCharacteristic:(CBCharacteristic *)characteristic;
- (void)readValueForCharacteristic:(CBCharacteristic *)characteristic;
- (void)writeValue:(NSData *)data forCharacteristic:(CBCharacteristic *)characteristic type:(CBCharacteristicWriteType)type;
- (void)setNotifyValue:(BOOL)enabled forCharacteristic:(CBCharacteristic *)characteristic;
@end

@interface CBCentralManager : NSObject
@property(nonatomic, readonly) CBManagerState state;
- (instancetype)initWithDelegate:(id<CBCentralManagerDelegate>)delegate queue:(dispatch_queue_t)queue;
- (NSArray<CBPeripheral *> *)retrieveConnectedPeripheralsWithServices:(NSArray<CBUUID *> *)uuids;
- (void)connectPeripheral:(CBPeripheral *)peripheral options:(NSDictionary *)options;
- (void)cancelPeripheralConnection:(CBPeripheral *)peripheral;
- (void)scanForPeripheralsWithServices:(NSArray<CBUUID *> *)uuids options:(NSDictionary *)options;
- (void)stopScan;
@end

#endif /* fake_CoreBluetooth_h_ */
