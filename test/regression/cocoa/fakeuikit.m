/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakeuikit.h"

@implementation UIScreenMode

@end

NSString *const UIScreenDidConnectNotification = @"UIScreenDidConnectNotification";
NSString *const UIScreenDidDisconnectNotification = @"UIScreenDidDisconnectNotification";

static NSArray<UIScreen *> *fake_screens;

@implementation UIScreen

- (instancetype)initWithFakeModes:(NSArray<UIScreenMode *> *)modes
{
    self = [super init];
    self.availableModes = modes;
    self.currentMode = [modes objectAtIndex:0];
    self.bounds = CGRectMake(0, 0, self.currentMode.size.width, self.currentMode.size.height);
    self.nativeBounds = self.bounds;
    self.scale = 1.0;
    self.nativeScale = 1.0;
    self.brightness = 0.5;
    self.currentEDRHeadroom = 1.0;
    self.potentialEDRHeadroom = 1.0;
    self.maximumFramesPerSecond = 60;
    return self;
}

+ (void)setFakeScreens:(NSArray<UIScreen *> *)screens
{
    fake_screens = screens;
}

+ (NSArray<UIScreen *> *)screens
{
    return fake_screens;
}

+ (UIScreen *)mainScreen
{
    return [fake_screens objectAtIndex:0];
}

@end

NSString *const UIWindowSceneSessionRoleApplication = @"UIWindowSceneSessionRoleApplication";

@implementation UISceneSession

@end

@implementation UIScene

@end

@implementation UIWindowScene

@end

@implementation UIApplication

+ (UIApplication *)sharedApplication
{
    static UIApplication *application;

    if (!application) {
        application = [[UIApplication alloc] init];
    }
    return application;
}

@end

@implementation UIView

@end

@implementation UITextField

@end

static UIViewController *fake_presented_controller;

@implementation UIViewController

- (void)presentViewController:(UIViewController *)controller animated:(BOOL)animated completion:(void (^)(void))completion
{
    fake_presented_controller = controller;
}

@end

@implementation UIWindow

- (instancetype)initWithFrame:(CGRect)frame
{
    return [super init];
}

- (instancetype)initWithWindowScene:(UIWindowScene *)scene
{
    self = [super init];
    self.windowScene = scene;
    return self;
}

- (UIScreen *)screen
{
    return self.windowScene ? self.windowScene.screen : [UIScreen mainScreen];
}

- (void)makeKeyAndVisible
{
    self.hidden = NO;
}

@end

@implementation EAGLSharegroup

@end

static EAGLContext *fake_current_context;

@implementation EAGLContext

- (instancetype)initWithAPI:(EAGLRenderingAPI)api sharegroup:(EAGLSharegroup *)sharegroup
{
    self = [super init];
    self.sharegroup = sharegroup ? sharegroup : [[EAGLSharegroup alloc] init];
    return self;
}

+ (BOOL)setCurrentContext:(EAGLContext *)context
{
    fake_current_context = context;
    return YES;
}

+ (EAGLContext *)currentContext
{
    return fake_current_context;
}

@end

@implementation UIAlertAction

+ (instancetype)actionWithTitle:(NSString *)title style:(UIAlertActionStyle)style handler:(void (^)(UIAlertAction *action))handler
{
    UIAlertAction *action = [[UIAlertAction alloc] init];

    action.title = title;
    action.style = style;
    action->handler = handler;
    return action;
}

- (void)performFakeAction
{
    handler(self);
}

@end

@implementation UIAlertController

+ (instancetype)alertControllerWithTitle:(NSString *)title message:(NSString *)message preferredStyle:(UIAlertControllerStyle)style
{
    UIAlertController *alert = [[UIAlertController alloc] init];

    alert->actions = [NSMutableArray new];
    return alert;
}

- (void)addAction:(UIAlertAction *)action
{
    [actions addObject:action];
}

+ (BOOL)performFakeAction:(NSString *)title
{
    if ([fake_presented_controller isKindOfClass:[UIAlertController class]]) {
        UIAlertController *alert = (UIAlertController *)fake_presented_controller;

        for (UIAlertAction *action in alert->actions) {
            if ([action.title isEqualToString:title]) {
                fake_presented_controller = nil;
                [action performFakeAction];
                return YES;
            }
        }
    }
    return NO;
}

@end
