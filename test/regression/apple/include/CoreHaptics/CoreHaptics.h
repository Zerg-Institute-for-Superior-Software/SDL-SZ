/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of CoreHaptics that SDL's joystick driver needs, see fake_gamecontroller.m */
#ifndef fake_CoreHaptics_h_
#define fake_CoreHaptics_h_

#include <Foundation/Foundation.h>

typedef NSString *CHHapticEventParameterID;
typedef NSString *CHHapticDynamicParameterID;
typedef NSString *CHHapticEventType;
extern CHHapticEventParameterID const CHHapticEventParameterIDHapticIntensity;
extern CHHapticDynamicParameterID const CHHapticDynamicParameterIDHapticIntensityControl;
extern CHHapticEventType const CHHapticEventTypeHapticContinuous;

typedef NSInteger CHHapticEngineStoppedReason;

@interface CHHapticEventParameter : NSObject
- (instancetype)initWithParameterID:(CHHapticEventParameterID)parameter_id value:(float)value;
@end

@interface CHHapticDynamicParameter : NSObject
@property(nonatomic, readonly) CHHapticDynamicParameterID parameterID;
@property(nonatomic, readonly) float value;
- (instancetype)initWithParameterID:(CHHapticDynamicParameterID)parameter_id value:(float)value relativeTime:(NSTimeInterval)time;
@end

@interface CHHapticEvent : NSObject
- (instancetype)initWithEventType:(CHHapticEventType)type parameters:(NSArray<CHHapticEventParameter *> *)parameters relativeTime:(NSTimeInterval)time duration:(NSTimeInterval)duration;
@end

@interface CHHapticPattern : NSObject
- (instancetype)initWithEvents:(NSArray<CHHapticEvent *> *)events parameters:(NSArray<CHHapticDynamicParameter *> *)parameters error:(NSError **)error;
@end

@protocol CHHapticPatternPlayer <NSObject>
- (BOOL)startAtTime:(NSTimeInterval)time error:(NSError **)error;
- (BOOL)stopAtTime:(NSTimeInterval)time error:(NSError **)error;
- (BOOL)sendParameters:(NSArray<CHHapticDynamicParameter *> *)parameters atTime:(NSTimeInterval)time error:(NSError **)error;
- (BOOL)cancelAndReturnError:(NSError **)error;
@end

@interface CHHapticEngine : NSObject
@property(nonatomic, copy) void (^stoppedHandler)(CHHapticEngineStoppedReason reason);
@property(nonatomic, copy) void (^resetHandler)(void);
- (BOOL)startAndReturnError:(NSError **)error;
- (void)stopWithCompletionHandler:(void (^)(NSError *error))handler;
- (id<CHHapticPatternPlayer>)createPlayerWithPattern:(CHHapticPattern *)pattern error:(NSError **)error;
@end

#endif /* fake_CoreHaptics_h_ */
