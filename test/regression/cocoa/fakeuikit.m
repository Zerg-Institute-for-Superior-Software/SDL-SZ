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

@implementation UIViewController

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

@end
