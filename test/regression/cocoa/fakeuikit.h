/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Apple's UIKit framework that SDL's code needs in the tests, see fakefoundation.h.
 *
 * Many properties that are read-only in UIKit can be set here. */
#ifndef fakeuikit_h_
#define fakeuikit_h_

#include "fakefoundation.h"

@class NSSet;

/* Screens */

@interface UIScreenMode : NSObject
@property(nonatomic) CGSize size;
@end

extern NSString *const UIScreenDidConnectNotification;
extern NSString *const UIScreenDidDisconnectNotification;

@interface UIScreen : NSObject
/* A screen that has one pixel per point */
- (instancetype)initWithFakeModes:(NSArray<UIScreenMode *> *)modes;
+ (void)setFakeScreens:(NSArray<UIScreen *> *)screens;
+ (NSArray<UIScreen *> *)screens;
+ (UIScreen *)mainScreen; /* The first one */
@property(strong) UIScreenMode *currentMode;
@property(strong) NSArray<UIScreenMode *> *availableModes;
@property(nonatomic) CGRect bounds;
@property(nonatomic) CGRect nativeBounds;
@property CGFloat scale;
@property CGFloat nativeScale;
@property CGFloat brightness;
@property CGFloat currentEDRHeadroom;
@property CGFloat potentialEDRHeadroom;
@property NSInteger maximumFramesPerSecond;
@end

/* Scenes */

extern NSString *const UIWindowSceneSessionRoleApplication;

@interface UISceneSession : NSObject
@property(copy) NSString *role;
@end

@interface UIScene : NSObject
@property(strong) UISceneSession *session;
@end

@interface UIWindowScene : UIScene
@property(strong) UIScreen *screen;
@end

@interface UIApplication : NSObject
+ (UIApplication *)sharedApplication;
@property(strong) NSArray<UIScene *> *connectedScenes; /* This is a set in UIKit */
@property BOOL statusBarHidden;
@end

typedef enum
{
    UIInterfaceOrientationUnknown = 0,
    UIInterfaceOrientationPortrait = 1,
    UIInterfaceOrientationPortraitUpsideDown = 2,
    UIInterfaceOrientationLandscapeRight = 3,
    UIInterfaceOrientationLandscapeLeft = 4
} UIInterfaceOrientation;

#define UIInterfaceOrientationIsLandscape(orientation) ((orientation) == UIInterfaceOrientationLandscapeLeft || (orientation) == UIInterfaceOrientationLandscapeRight)

/* Views and windows */

@class CADisplayLink, UIEvent, UIHoverGestureRecognizer, UIPinchGestureRecognizer, UIPointerInteraction, UIPointerRegion, UIPointerRegionRequest, UIPointerStyle, UITouch, UITraitCollection;

typedef NSUInteger UIRectEdge;

@protocol UIPointerInteractionDelegate
@end

@interface UIView : NSObject
@end

@interface UITextField : UIView
@end

@interface UIViewController : NSObject
- (void)presentViewController:(UIViewController *)controller animated:(BOOL)animated completion:(void (^)(void))completion;
@end

typedef CGFloat UIWindowLevel;
#define UIWindowLevelAlert ((UIWindowLevel)2000.0)

@interface UIWindow : UIView
@property(strong) UIViewController *rootViewController;
@property UIWindowLevel windowLevel;
@property BOOL hidden;
- (void)makeKeyAndVisible;
- (instancetype)initWithFrame:(CGRect)frame;
- (instancetype)initWithWindowScene:(UIWindowScene *)scene;
@property(strong) UIWindowScene *windowScene;
@property(nonatomic, readonly) UIScreen *screen;
@end

@interface UIWindow (NotFaked)
- (void)setScreen:(UIScreen *)screen;
@end

/* OpenGL ES */

typedef unsigned int GLuint;

typedef NSUInteger EAGLRenderingAPI;

@interface EAGLSharegroup : NSObject
@end

@interface EAGLContext : NSObject
- (instancetype)initWithAPI:(EAGLRenderingAPI)api sharegroup:(EAGLSharegroup *)sharegroup;
+ (BOOL)setCurrentContext:(EAGLContext *)context;
+ (EAGLContext *)currentContext;
@property(strong) EAGLSharegroup *sharegroup;
@end

/* Alerts */

typedef enum
{
    UIAlertActionStyleDefault = 0,
    UIAlertActionStyleCancel = 1
} UIAlertActionStyle;

typedef enum
{
    UIAlertControllerStyleAlert = 1
} UIAlertControllerStyle;

@interface UIAlertAction : NSObject
{
    void (^handler)(UIAlertAction *action);
}
+ (instancetype)actionWithTitle:(NSString *)title style:(UIAlertActionStyle)style handler:(void (^)(UIAlertAction *action))handler;
@property(copy) NSString *title;
@property UIAlertActionStyle style;
@end

@interface UIAlertController : UIViewController
{
    NSMutableArray<UIAlertAction *> *actions;
}
+ (instancetype)alertControllerWithTitle:(NSString *)title message:(NSString *)message preferredStyle:(UIAlertControllerStyle)style;
- (void)addAction:(UIAlertAction *)action;
@property(strong) UIAlertAction *preferredAction;
/* Closes the alert on the screen with one of its actions, returns NO if it doesn't have the action */
+ (BOOL)performFakeAction:(NSString *)title;
@end

#endif /* fakeuikit_h_ */
