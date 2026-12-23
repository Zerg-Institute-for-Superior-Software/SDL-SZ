/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See fake_gamecontroller.h */
#include "fake_gamecontroller.h"

float fake_motors[NUM_FAKE_MOTORS];
int fake_running_engines;

static NSMutableArray<GCController *> *controllers;

NSString *const GCControllerDidConnectNotification = @"GCControllerDidConnectNotification";
NSString *const GCControllerDidDisconnectNotification = @"GCControllerDidDisconnectNotification";

NSString *const GCInputButtonA = @"Button A";
NSString *const GCInputButtonB = @"Button B";
NSString *const GCInputButtonX = @"Button X";
NSString *const GCInputButtonY = @"Button Y";
NSString *const GCInputDirectionPad = @"Direction Pad";
NSString *const GCInputLeftThumbstick = @"Left Thumbstick";
NSString *const GCInputRightThumbstick = @"Right Thumbstick";
NSString *const GCInputLeftShoulder = @"Left Shoulder";
NSString *const GCInputRightShoulder = @"Right Shoulder";
NSString *const GCInputLeftTrigger = @"Left Trigger";
NSString *const GCInputRightTrigger = @"Right Trigger";
NSString *const GCInputButtonMenu = @"Button Menu";
NSString *const GCInputButtonOptions = @"Button Options";
NSString *const GCInputLeftThumbstickButton = @"Left Thumbstick Button";
NSString *const GCInputRightThumbstickButton = @"Right Thumbstick Button";
NSString *const GCInputXboxPaddleOne = @"Paddle 1";
NSString *const GCInputXboxPaddleTwo = @"Paddle 2";
NSString *const GCInputXboxPaddleThree = @"Paddle 3";
NSString *const GCInputXboxPaddleFour = @"Paddle 4";
NSString *const GCInputDualShockTouchpadOne = @"Touchpad 1";
NSString *const GCInputDualShockTouchpadTwo = @"Touchpad 2";
NSString *const GCInputDualShockTouchpadButton = @"Touchpad Button";

GCHapticsLocality const GCHapticsLocalityHandles = @"Handles";
GCHapticsLocality const GCHapticsLocalityLeftHandle = @"Left Handle";
GCHapticsLocality const GCHapticsLocalityRightHandle = @"Right Handle";
GCHapticsLocality const GCHapticsLocalityTriggers = @"Triggers";
GCHapticsLocality const GCHapticsLocalityLeftTrigger = @"Left Trigger";
GCHapticsLocality const GCHapticsLocalityRightTrigger = @"Right Trigger";

CHHapticEventParameterID const CHHapticEventParameterIDHapticIntensity = @"HapticIntensity";
CHHapticDynamicParameterID const CHHapticDynamicParameterIDHapticIntensityControl = @"HapticIntensityControl";
CHHapticEventType const CHHapticEventTypeHapticContinuous = @"HapticContinuous";

/* Haptics */

@implementation CHHapticEventParameter

- (instancetype)initWithParameterID:(CHHapticEventParameterID)parameter_id value:(float)value
{
    return self;
}

@end

@implementation CHHapticDynamicParameter

- (instancetype)initWithParameterID:(CHHapticDynamicParameterID)parameter_id value:(float)value relativeTime:(NSTimeInterval)time
{
    _parameterID = parameter_id;
    _value = value;
    return self;
}

@end

@implementation CHHapticEvent

- (instancetype)initWithEventType:(CHHapticEventType)type parameters:(NSArray<CHHapticEventParameter *> *)parameters relativeTime:(NSTimeInterval)time duration:(NSTimeInterval)duration
{
    return self;
}

@end

@implementation CHHapticPattern

- (instancetype)initWithEvents:(NSArray<CHHapticEvent *> *)events parameters:(NSArray<CHHapticDynamicParameter *> *)parameters error:(NSError **)error
{
    return self;
}

@end

@interface FakePlayer : NSObject <CHHapticPatternPlayer>
@property(nonatomic) FakeMotor motor;
@property(nonatomic) BOOL playing;
@property(nonatomic) float intensity;
@end

@implementation FakePlayer

- (BOOL)updateMotor
{
    fake_motors[self.motor] = self.playing ? self.intensity : 0.0f;
    return YES;
}

- (BOOL)startAtTime:(NSTimeInterval)time error:(NSError **)error
{
    self.playing = YES;
    return [self updateMotor];
}

- (BOOL)stopAtTime:(NSTimeInterval)time error:(NSError **)error
{
    self.playing = NO;
    return [self updateMotor];
}

- (BOOL)sendParameters:(NSArray<CHHapticDynamicParameter *> *)parameters atTime:(NSTimeInterval)time error:(NSError **)error
{
    for (CHHapticDynamicParameter *parameter in parameters) {
        if ([parameter.parameterID isEqualToString:CHHapticDynamicParameterIDHapticIntensityControl]) {
            self.intensity = parameter.value;
        }
    }
    return [self updateMotor];
}

- (BOOL)cancelAndReturnError:(NSError **)error
{
    return [self stopAtTime:0 error:error];
}

@end

@interface CHHapticEngine ()
@property(nonatomic) FakeMotor motor;
@property(nonatomic) BOOL running;
@end

@implementation CHHapticEngine

- (BOOL)startAndReturnError:(NSError **)error
{
    if (!self.running) {
        self.running = YES;
        ++fake_running_engines;
    }
    return YES;
}

- (void)stopWithCompletionHandler:(void (^)(NSError *error))handler
{
    if (self.running) {
        self.running = NO;
        --fake_running_engines;
    }
    fake_motors[self.motor] = 0.0f;
    if (handler) {
        handler(nil);
    }
}

- (id<CHHapticPatternPlayer>)createPlayerWithPattern:(CHHapticPattern *)pattern error:(NSError **)error
{
    FakePlayer *player = [FakePlayer new];
    player.motor = self.motor;
    player.intensity = 1.0f;
    return player;
}

@end

@interface GCDeviceHaptics ()
@property(nonatomic, strong) NSArray<GCHapticsLocality> *supportedLocalities;
@end

@implementation GCDeviceHaptics

- (CHHapticEngine *)createEngineWithLocality:(GCHapticsLocality)locality
{
    const NSUInteger motor = [@[ GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle, GCHapticsLocalityLeftTrigger, GCHapticsLocalityRightTrigger ] indexOfObject:locality];
    CHHapticEngine *engine;

    if (![self.supportedLocalities containsObject:locality]) {
        return nil;
    }
    engine = [CHHapticEngine new];
    engine.motor = (FakeMotor)motor;
    return engine;
}

@end

/* Controllers */

@interface GCControllerElement ()
@property(nonatomic, getter=isAnalog) BOOL analog;
@property(nonatomic, getter=isBoundToSystemGesture) BOOL boundToSystemGesture;
@end

@interface GCController ()
@property(nonatomic, strong) NSString *vendorName;
@property(nonatomic, strong) NSString *productCategory;
@property(nonatomic, strong) GCPhysicalInputProfile *physicalInputProfile;
@property(nonatomic, strong) GCDeviceHaptics *haptics;
@end

@implementation GCControllerElement
@end

@implementation GCControllerAxisInput
@end

@implementation GCControllerButtonInput
@end

@implementation GCControllerDirectionPad

- (instancetype)init
{
    _xAxis = [GCControllerAxisInput new];
    _yAxis = [GCControllerAxisInput new];
    _xAxis.analog = YES;
    _yAxis.analog = YES;
    _up = [GCControllerButtonInput new];
    _down = [GCControllerButtonInput new];
    _left = [GCControllerButtonInput new];
    _right = [GCControllerButtonInput new];
    return self;
}

@end

@implementation GCPhysicalInputProfile {
    NSMutableDictionary *all;
    NSMutableDictionary *all_buttons;
    NSMutableDictionary *all_axes;
    NSMutableDictionary *all_dpads;
}

- (instancetype)init
{
    all = [NSMutableDictionary new];
    all_buttons = [NSMutableDictionary new];
    all_axes = [NSMutableDictionary new];
    all_dpads = [NSMutableDictionary new];
    return self;
}

- (NSDictionary *)elements
{
    return all;
}

- (NSDictionary *)buttons
{
    return all_buttons;
}

- (NSDictionary *)axes
{
    return all_axes;
}

- (NSDictionary *)dpads
{
    return all_dpads;
}

- (GCControllerButtonInput *)addButton:(NSString *)name symbol:(NSString *)symbol
{
    GCControllerButtonInput *button = [GCControllerButtonInput new];
    button.sfSymbolsName = symbol;
    [all setObject:button forKey:name];
    [all_buttons setObject:button forKey:name];
    return button;
}

/* The parts of a directional pad or a thumbstick are also elements of the profile */
- (void)addDirectionPad:(NSString *)name symbol:(NSString *)symbol
        up:(NSString *)up down:(NSString *)down left:(NSString *)left right:(NSString *)right x:(NSString *)x y:(NSString *)y
{
    GCControllerDirectionPad *dpad = [GCControllerDirectionPad new];

    dpad.sfSymbolsName = symbol;
    [all setObject:dpad forKey:name];
    [all setObject:dpad.up forKey:up];
    [all setObject:dpad.down forKey:down];
    [all setObject:dpad.left forKey:left];
    [all setObject:dpad.right forKey:right];
    [all setObject:dpad.xAxis forKey:x];
    [all setObject:dpad.yAxis forKey:y];
    [all_dpads setObject:dpad forKey:name];
    [all_buttons setObject:dpad.up forKey:up];
    [all_buttons setObject:dpad.down forKey:down];
    [all_buttons setObject:dpad.left forKey:left];
    [all_buttons setObject:dpad.right forKey:right];
    [all_axes setObject:dpad.xAxis forKey:x];
    [all_axes setObject:dpad.yAxis forKey:y];
}

@end

@implementation GCExtendedGamepad
@end

@implementation GCMicroGamepad
@end

@implementation GCMotion
@end

@implementation GCColor

- (instancetype)initWithRed:(float)red green:(float)green blue:(float)blue
{
    return self;
}

@end

@implementation GCDeviceLight
@end

@implementation GCDeviceBattery
@end

@implementation GCController

static BOOL monitor_background_events;

+ (BOOL)shouldMonitorBackgroundEvents
{
    return monitor_background_events;
}

+ (void)setShouldMonitorBackgroundEvents:(BOOL)enabled
{
    monitor_background_events = enabled;
}

+ (NSArray<GCController *> *)controllers
{
    return [NSArray arrayWithArray:controllers];
}

@end

static void Connect(GCController *controller)
{
    if (!controllers) {
        controllers = [NSMutableArray new];
    }
    controller.playerIndex = -1;
    [controllers addObject:controller];
    [[NSNotificationCenter defaultCenter] postNotificationName:GCControllerDidConnectNotification object:controller];
}

GCController *FakeGC_ConnectGamepad(BOOL has_trigger_motors)
{
    GCController *controller = [GCController new];
    GCPhysicalInputProfile *profile = [GCPhysicalInputProfile new];
    NSArray *motors = @[ GCHapticsLocalityHandles, GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle ];

    [profile addButton:GCInputButtonA symbol:@"a.circle"];
    [profile addButton:GCInputButtonB symbol:@"b.circle"];
    [profile addButton:GCInputButtonX symbol:@"x.circle"];
    [profile addButton:GCInputButtonY symbol:@"y.circle"];
    [profile addButton:GCInputLeftShoulder symbol:@"lb.rectangle.roundedbottom"];
    [profile addButton:GCInputRightShoulder symbol:@"rb.rectangle.roundedbottom"];
    [profile addButton:GCInputLeftTrigger symbol:@"lt.rectangle.roundedtop"].analog = YES;
    [profile addButton:GCInputRightTrigger symbol:@"rt.rectangle.roundedtop"].analog = YES;
    [profile addButton:GCInputLeftThumbstickButton symbol:@"l.joystick.press.down"];
    [profile addButton:GCInputRightThumbstickButton symbol:@"r.joystick.press.down"];
    [profile addButton:GCInputButtonOptions symbol:@"rectangle.on.rectangle"];
    [profile addButton:GCInputButtonMenu symbol:@"line.3.horizontal"].boundToSystemGesture = YES;
    [profile addDirectionPad:GCInputDirectionPad symbol:@"dpad" up:@"Direction Pad Up" down:@"Direction Pad Down"
             left:@"Direction Pad Left" right:@"Direction Pad Right" x:@"Direction Pad X Axis" y:@"Direction Pad Y Axis"];
    [profile addDirectionPad:GCInputLeftThumbstick symbol:@"l.joystick" up:@"Left Thumbstick Up" down:@"Left Thumbstick Down"
             left:@"Left Thumbstick Left" right:@"Left Thumbstick Right" x:@"Left Thumbstick X Axis" y:@"Left Thumbstick Y Axis"];
    [profile addDirectionPad:GCInputRightThumbstick symbol:@"r.joystick" up:@"Right Thumbstick Up" down:@"Right Thumbstick Down"
             left:@"Right Thumbstick Left" right:@"Right Thumbstick Right" x:@"Right Thumbstick X Axis" y:@"Right Thumbstick Y Axis"];

    if (has_trigger_motors) {
        motors = @[ GCHapticsLocalityHandles, GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle,
                    GCHapticsLocalityTriggers, GCHapticsLocalityLeftTrigger, GCHapticsLocalityRightTrigger ];
    }
    controller.vendorName = @"Controller";
    controller.productCategory = @"Xbox One";
    controller.physicalInputProfile = profile;
    controller.haptics = [GCDeviceHaptics new];
    controller.haptics.supportedLocalities = motors;
    Connect(controller);
    return controller;
}

GCController *FakeGC_ConnectSiriRemote(void)
{
    GCController *controller = [GCController new];
    GCPhysicalInputProfile *profile = [GCPhysicalInputProfile new];

    [profile addButton:GCInputButtonA symbol:nil];
    [profile addButton:GCInputButtonX symbol:@"playpause"];
    [profile addButton:GCInputButtonMenu symbol:@"chevron.backward"].boundToSystemGesture = YES;
    [profile addDirectionPad:GCInputDirectionPad symbol:@"dpad" up:@"Direction Pad Up" down:@"Direction Pad Down"
             left:@"Direction Pad Left" right:@"Direction Pad Right" x:@"Direction Pad X Axis" y:@"Direction Pad Y Axis"];
    controller.vendorName = @"Siri Remote";
    controller.productCategory = @"Siri Remote (2nd Generation)";
    controller.physicalInputProfile = profile;
    Connect(controller);
    return controller;
}

void FakeGC_Disconnect(GCController *controller)
{
    [controllers removeObject:controller];
    [[NSNotificationCenter defaultCenter] postNotificationName:GCControllerDidDisconnectNotification object:controller];
}
