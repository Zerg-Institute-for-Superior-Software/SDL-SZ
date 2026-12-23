/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of GameController that SDL's joystick driver needs, see fake_gamecontroller.m */
#ifndef fake_GameController_h_
#define fake_GameController_h_

#include <Foundation/Foundation.h>

/* The version of the fake SDK */
#define __IPHONE_OS_VERSION_MAX_ALLOWED  180000
#define __APPLETV_OS_VERSION_MAX_ALLOWED 180000
#define __MAC_OS_X_VERSION_MAX_ALLOWED   150000

@class CHHapticEngine;

extern NSString *const GCControllerDidConnectNotification;
extern NSString *const GCControllerDidDisconnectNotification;

extern NSString *const GCInputButtonA;
extern NSString *const GCInputButtonB;
extern NSString *const GCInputButtonX;
extern NSString *const GCInputButtonY;
extern NSString *const GCInputDirectionPad;
extern NSString *const GCInputLeftThumbstick;
extern NSString *const GCInputRightThumbstick;
extern NSString *const GCInputLeftShoulder;
extern NSString *const GCInputRightShoulder;
extern NSString *const GCInputLeftTrigger;
extern NSString *const GCInputRightTrigger;
extern NSString *const GCInputButtonMenu;
extern NSString *const GCInputButtonOptions;
extern NSString *const GCInputLeftThumbstickButton;
extern NSString *const GCInputRightThumbstickButton;
extern NSString *const GCInputXboxPaddleOne;
extern NSString *const GCInputXboxPaddleTwo;
extern NSString *const GCInputXboxPaddleThree;
extern NSString *const GCInputXboxPaddleFour;
extern NSString *const GCInputDualShockTouchpadOne;
extern NSString *const GCInputDualShockTouchpadTwo;
extern NSString *const GCInputDualShockTouchpadButton;

typedef enum
{
    GCSystemGestureStateEnabled,
    GCSystemGestureStateAlwaysReceive,
    GCSystemGestureStateDisabled
} GCSystemGestureState;

@interface GCControllerElement : NSObject
@property(nonatomic, readonly, getter=isAnalog) BOOL analog;
@property(nonatomic, readonly, getter=isBoundToSystemGesture) BOOL boundToSystemGesture;
@property(nonatomic) GCSystemGestureState preferredSystemGestureState;
@property(nonatomic, strong) NSString *sfSymbolsName;
@end

@interface GCControllerAxisInput : GCControllerElement
@property(nonatomic, readonly) float value;
@end

@interface GCControllerButtonInput : GCControllerElement
@property(nonatomic, readonly) float value;
@property(nonatomic, readonly, getter=isPressed) BOOL pressed;
@end

@interface GCControllerDirectionPad : GCControllerElement
@property(nonatomic, readonly) GCControllerAxisInput *xAxis;
@property(nonatomic, readonly) GCControllerAxisInput *yAxis;
@property(nonatomic, readonly) GCControllerButtonInput *up;
@property(nonatomic, readonly) GCControllerButtonInput *down;
@property(nonatomic, readonly) GCControllerButtonInput *left;
@property(nonatomic, readonly) GCControllerButtonInput *right;
@end

@interface GCPhysicalInputProfile : NSObject
@property(nonatomic, readonly) NSDictionary<NSString *, GCControllerElement *> *elements;
@property(nonatomic, readonly) NSDictionary<NSString *, GCControllerButtonInput *> *buttons;
@property(nonatomic, readonly) NSDictionary<NSString *, GCControllerAxisInput *> *axes;
@property(nonatomic, readonly) NSDictionary<NSString *, GCControllerDirectionPad *> *dpads;
@end

/* The profiles of older systems, the fake controllers don't have them */
@interface GCExtendedGamepad : NSObject
@property(nonatomic, readonly) GCControllerButtonInput *buttonA;
@property(nonatomic, readonly) GCControllerButtonInput *buttonB;
@property(nonatomic, readonly) GCControllerButtonInput *buttonX;
@property(nonatomic, readonly) GCControllerButtonInput *buttonY;
@property(nonatomic, readonly) GCControllerButtonInput *buttonMenu;
@property(nonatomic, readonly) GCControllerButtonInput *buttonOptions;
@property(nonatomic, readonly) GCControllerButtonInput *leftShoulder;
@property(nonatomic, readonly) GCControllerButtonInput *rightShoulder;
@property(nonatomic, readonly) GCControllerButtonInput *leftTrigger;
@property(nonatomic, readonly) GCControllerButtonInput *rightTrigger;
@property(nonatomic, readonly) GCControllerButtonInput *leftThumbstickButton;
@property(nonatomic, readonly) GCControllerButtonInput *rightThumbstickButton;
@property(nonatomic, readonly) GCControllerDirectionPad *leftThumbstick;
@property(nonatomic, readonly) GCControllerDirectionPad *rightThumbstick;
@property(nonatomic, readonly) GCControllerDirectionPad *dpad;
@end

@interface GCMicroGamepad : NSObject
@property(nonatomic, readonly) GCControllerButtonInput *buttonA;
@property(nonatomic, readonly) GCControllerButtonInput *buttonX;
@property(nonatomic, readonly) GCControllerDirectionPad *dpad;
@property(nonatomic) BOOL allowsRotation;
@end

typedef struct
{
    double x;
    double y;
    double z;
} GCRotationRate;

typedef GCRotationRate GCAcceleration;

/* The fake controllers have no sensors, light or battery */
@interface GCMotion : NSObject
@property(nonatomic) BOOL sensorsActive;
@property(nonatomic, readonly) BOOL hasRotationRate;
@property(nonatomic, readonly) GCRotationRate rotationRate;
@property(nonatomic, readonly) GCAcceleration acceleration;
@end

@interface GCColor : NSObject
- (instancetype)initWithRed:(float)red green:(float)green blue:(float)blue;
@end

@interface GCDeviceLight : NSObject
@property(nonatomic, strong) GCColor *color;
@end

typedef enum
{
    GCDeviceBatteryStateUnknown = -1,
    GCDeviceBatteryStateDischarging,
    GCDeviceBatteryStateCharging,
    GCDeviceBatteryStateFull
} GCDeviceBatteryState;

@interface GCDeviceBattery : NSObject
@property(nonatomic, readonly) float batteryLevel;
@property(nonatomic, readonly) GCDeviceBatteryState batteryState;
@end

typedef NSString *GCHapticsLocality;
extern GCHapticsLocality const GCHapticsLocalityHandles;
extern GCHapticsLocality const GCHapticsLocalityLeftHandle;
extern GCHapticsLocality const GCHapticsLocalityRightHandle;
extern GCHapticsLocality const GCHapticsLocalityTriggers;
extern GCHapticsLocality const GCHapticsLocalityLeftTrigger;
extern GCHapticsLocality const GCHapticsLocalityRightTrigger;
#define GCHapticDurationInfinite 1e30f

@interface GCDeviceHaptics : NSObject
@property(nonatomic, readonly) NSArray<GCHapticsLocality> *supportedLocalities;
- (CHHapticEngine *)createEngineWithLocality:(GCHapticsLocality)locality;
@end

@interface GCController : NSObject
@property(class, nonatomic) BOOL shouldMonitorBackgroundEvents;
@property(nonatomic, readonly) NSString *vendorName;
@property(nonatomic, readonly) NSString *productCategory;
@property(nonatomic, readonly) GCPhysicalInputProfile *physicalInputProfile;
@property(nonatomic, readonly) GCExtendedGamepad *extendedGamepad;
@property(nonatomic, readonly) GCMicroGamepad *microGamepad;
@property(nonatomic, readonly) GCMotion *motion;
@property(nonatomic, readonly) GCDeviceLight *light;
@property(nonatomic, readonly) GCDeviceBattery *battery;
@property(nonatomic, readonly) GCDeviceHaptics *haptics;
@property(nonatomic) NSInteger playerIndex;
@property(nonatomic, copy) void (^controllerPausedHandler)(GCController *controller);
+ (NSArray<GCController *> *)controllers;
@end

#endif /* fake_GameController_h_ */
