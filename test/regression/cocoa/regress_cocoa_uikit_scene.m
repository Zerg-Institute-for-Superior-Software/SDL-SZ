/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* iOS 18 UIWindowSceneDelegate window binding & SDL_MAIN_USE_CALLBACKS visibility (#42) */

#include "SDL_internal.h"

#define SDL_PLATFORM_IOS                1
#define SDL_VIDEO_DRIVER_UIKIT          1
#define __IPHONE_OS_VERSION_MAX_ALLOWED 180000

#undef SDL_SetiOSEventPump
#define SDL_SetiOSEventPump UIKit_FakeSetiOSEventPump
static void UIKit_FakeSetiOSEventPump(bool enabled) { (void)enabled; }

#include <UIKit/UIKit.h>

static NSString *const UIWindowSceneSessionRoleExternalDisplay = @"ExternalDisplay";
static NSString *const UIWindowSceneSessionRoleExternalDisplayNonInteractive = @"ExternalDisplayNonInteractive";

#define UIWindowLevelNormal ((UIWindowLevel)0.0)

typedef NSString *UIApplicationOpenURLOptionsKey;

typedef enum {
    UIUserInterfaceIdiomPhone = 0,
    UIUserInterfaceIdiomPad = 1
} UIUserInterfaceIdiom;

typedef enum {
    UIStatusBarStyleDefault = 0,
    UIStatusBarStyleLightContent = 1,
    UIStatusBarStyleDarkContent = 3
} UIStatusBarStyle;

typedef enum {
    UIImageOrientationUp = 0,
    UIImageOrientationLeft = 2,
    UIImageOrientationRight = 3
} UIImageOrientation;

typedef enum {
    UIInterfaceOrientationMaskPortrait = (1 << 1),
    UIInterfaceOrientationMaskPortraitUpsideDown = (1 << 2),
    UIInterfaceOrientationMaskLandscapeRight = (1 << 3),
    UIInterfaceOrientationMaskLandscapeLeft = (1 << 4),
    UIInterfaceOrientationMaskLandscape = (1 << 3) | (1 << 4),
    UIInterfaceOrientationMaskAll = (1 << 1) | (1 << 2) | (1 << 3) | (1 << 4)
} UIInterfaceOrientationMask;

static inline CGSize CGSizeFromString(NSString *s)
{
    (void)s;
    return CGSizeMake(0, 0);
}

#define UIViewAutoresizingFlexibleWidth  1
#define UIViewAutoresizingFlexibleHeight 2

@protocol UIApplicationDelegate
@end

@protocol UIWindowSceneDelegate
@end

@protocol UIUserActivityRestoring
@end

@interface NSUserActivity : NSObject
@property(strong) NSURL *webpageURL;
@end
@implementation NSUserActivity
@end

@interface UIOpenURLContext : NSObject
@property(strong) NSURL *URL;
@end
@implementation UIOpenURLContext
@end

@interface UISceneConnectionOptions : NSObject
@property(strong) NSArray<NSUserActivity *> *userActivities;
@property(strong) NSArray<UIOpenURLContext *> *URLContexts;
@end
@implementation UISceneConnectionOptions
@end

@interface UISceneConfiguration : NSObject
@property Class delegateClass;
- (instancetype)initWithName:(NSString *)name sessionRole:(NSString *)role;
@end
@implementation UISceneConfiguration
- (instancetype)initWithName:(NSString *)name sessionRole:(NSString *)role
{
    (void)name; (void)role;
    return [super init];
}
@end

@interface UIDevice : NSObject
+ (UIDevice *)currentDevice;
- (UIUserInterfaceIdiom)userInterfaceIdiom;
@end
@implementation UIDevice
+ (UIDevice *)currentDevice { return [[UIDevice alloc] init]; }
- (UIUserInterfaceIdiom)userInterfaceIdiom { return UIUserInterfaceIdiomPhone; }
@end

@interface UIImage : NSObject
+ (UIImage *)imageNamed:(NSString *)name;
- (instancetype)initWithCGImage:(void *)cgImage scale:(CGFloat)scale orientation:(UIImageOrientation)orientation;
- (void *)CGImage;
- (CGFloat)scale;
- (CGSize)size;
@end
@implementation UIImage
+ (UIImage *)imageNamed:(NSString *)name { (void)name; return nil; }
- (instancetype)initWithCGImage:(void *)cgImage scale:(CGFloat)scale orientation:(UIImageOrientation)orientation
{
    (void)cgImage; (void)scale; (void)orientation;
    return [super init];
}
- (void *)CGImage { return NULL; }
- (CGFloat)scale { return 1.0; }
- (CGSize)size { return CGSizeMake(0, 0); }
@end

@interface UIImageView : UIView
@property(strong) UIImage *image;
- (instancetype)initWithFrame:(CGRect)frame;
@end
@implementation UIImageView
- (instancetype)initWithFrame:(CGRect)frame { (void)frame; return [super init]; }
@end

@interface NSFileManager : NSObject
+ (NSFileManager *)defaultManager;
- (BOOL)changeCurrentDirectoryPath:(NSString *)path;
@end
@implementation NSFileManager
+ (NSFileManager *)defaultManager { return [[NSFileManager alloc] init]; }
- (BOOL)changeCurrentDirectoryPath:(NSString *)path { (void)path; return YES; }
@end

@interface NSBundle (SceneFake)
- (id)objectForInfoDictionaryKey:(NSString *)key;
- (NSArray *)loadNibNamed:(NSString *)name owner:(id)owner options:(NSDictionary *)options;
@end
@implementation NSBundle (SceneFake)
- (id)objectForInfoDictionaryKey:(NSString *)key { (void)key; return nil; }
- (NSArray *)loadNibNamed:(NSString *)name owner:(id)owner options:(NSDictionary *)options { (void)name; (void)owner; (void)options; return nil; }
- (NSString *)resourcePath { return @"/tmp"; }
@end

@interface NSDictionary (SceneSubscript)
- (id)objectForKeyedSubscript:(id)key;
@end
@implementation NSDictionary (SceneSubscript)
- (id)objectForKeyedSubscript:(id)key { return [self objectForKey:key]; }
@end

@interface NSString (SceneDoubleValue)
+ (instancetype)stringWithFormat:(NSString *)format, ...;
- (double)doubleValue;
@end
@implementation NSString (SceneDoubleValue)
+ (instancetype)stringWithFormat:(NSString *)format, ... { return format ? format : @""; }
- (double)doubleValue { return 0.0; }
@end

@interface NSArray (SceneSubscript)
- (id)objectAtIndexedSubscript:(NSUInteger)idx;
@end
@implementation NSArray (SceneSubscript)
- (id)objectAtIndexedSubscript:(NSUInteger)idx { return [self objectAtIndex:idx]; }
@end

@interface NSNumber (SceneBoolValue)
- (BOOL)boolValue;
@end
@implementation NSNumber (SceneBoolValue)
- (BOOL)boolValue { return NO; }
@end

@interface NSURL (ScenePath)
- (NSString *)path;
@end
@implementation NSURL (ScenePath)
- (NSString *)path { return [self absoluteString]; }
@end

@interface NSSet<ObjectType> : NSArray<ObjectType>
@end
@implementation NSSet
@end

@interface UIView (SceneFake)
@property CGFloat alpha;
@property NSUInteger autoresizingMask;
@property CGRect frame;
@property CGRect bounds;
- (void)addSubview:(UIView *)view;
+ (void)animateWithDuration:(NSTimeInterval)duration animations:(void (^)(void))animations completion:(void (^)(BOOL finished))completion;
@end
@implementation UIView (SceneFake)
- (CGFloat)alpha { return 1.0; }
- (void)setAlpha:(CGFloat)a { (void)a; }
- (NSUInteger)autoresizingMask { return 0; }
- (void)setAutoresizingMask:(NSUInteger)m { (void)m; }
- (CGRect)frame { return CGRectMake(0, 0, 390, 844); }
- (void)setFrame:(CGRect)f { (void)f; }
- (CGRect)bounds { return CGRectMake(0, 0, 390, 844); }
- (void)setBounds:(CGRect)b { (void)b; }
- (void)addSubview:(UIView *)view { (void)view; }
+ (void)animateWithDuration:(NSTimeInterval)duration animations:(void (^)(void))animations completion:(void (^)(BOOL finished))completion
{
    (void)duration;
    if (animations) { animations(); }
    if (completion) { completion(YES); }
}
@end

@interface UIViewController (SceneFake)
- (instancetype)initWithNibName:(NSString *)nib bundle:(NSBundle *)bundle;
- (UIView *)view;
- (void)setView:(UIView *)view;
- (void)viewDidLoad;
- (void)addChildViewController:(UIViewController *)vc;
- (void)didMoveToParentViewController:(UIViewController *)vc;
@end
@implementation UIViewController (SceneFake)
- (instancetype)initWithNibName:(NSString *)nib bundle:(NSBundle *)bundle { (void)nib; (void)bundle; return [self init]; }
- (UIView *)view { return nil; }
- (void)setView:(UIView *)view { (void)view; }
- (void)viewDidLoad {}
- (void)addChildViewController:(UIViewController *)vc { (void)vc; }
- (void)didMoveToParentViewController:(UIViewController *)vc { (void)vc; }
@end

@interface UIApplication (SceneFake)
@property(assign) id delegate;
@property UIStatusBarStyle statusBarStyle;
@end
static id g_app_delegate;
@implementation UIApplication (SceneFake)
- (id)delegate { return g_app_delegate; }
- (void)setDelegate:(id)d { g_app_delegate = d; }
- (UIStatusBarStyle)statusBarStyle { return UIStatusBarStyleDefault; }
- (void)setStatusBarStyle:(UIStatusBarStyle)s { (void)s; }
@end

@interface UIScene (SceneDelegateFake)
@property(assign) id delegate;
@end
static id g_scene_delegate;
@implementation UIScene (SceneDelegateFake)
- (id)delegate { return g_scene_delegate; }
- (void)setDelegate:(id)d { g_scene_delegate = d; }
@end

static int g_make_key_calls = 0;

@interface TrackingUIWindow : UIWindow
@property int keyCalls;
@end

@implementation TrackingUIWindow
- (void)makeKeyAndVisible
{
    [super makeKeyAndVisible];
    self.keyCalls++;
    g_make_key_calls++;
}
@end

static int UIApplicationMain(int argc, char *argv[], NSString *principalClassName, NSString *delegateClassName)
{
    (void)argc; (void)argv; (void)principalClassName; (void)delegateClassName;
    return 0;
}

#include "../../../src/video/uikit/SDL_uikitappdelegate.m"
#include "../regression.h"

@implementation SDL_UIKitWindowData
@end

UIInterfaceOrientation UIKit_GetInterfaceOrientation(void) { return UIInterfaceOrientationPortrait; }
bool UIKit_IsSystemVersionAtLeast(double version) { (void)version; return true; }
bool UIKit_HasExternalDisplayAccessory(void) { return false; }
SDL_VideoDisplay *UIKit_GetVideoDisplayForScreen(UIScreen *screen) { (void)screen; return NULL; }
bool UIKit_AddDisplay(UIScreen *uiscreen, bool send_event) { (void)uiscreen; (void)send_event; return true; }
void UIKit_ForceUpdateHomeIndicator(void) {}

/* Ensure SDLUIKitSceneDelegate exposes .window and binds/promotes windows created while
 * the scene is still ForegroundInactive on iOS 18 when sceneDidBecomeActive: fires (#42). */
static void test_scene_delegate_window_and_activation(void)
{
    SDL_Window *window;
    SDL_UIKitWindowData *wdata;
    TrackingUIWindow *uiwin;
    UIWindowScene *scene;
    UISceneSession *session;
    SDLUIKitSceneDelegate *delegate;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("ios18-callbacks", 390, 844, 0);
    REQUIRE(window != NULL);

    uiwin = [[TrackingUIWindow alloc] initWithFrame:CGRectMake(0, 0, 390, 844)];
    uiwin.hidden = YES;
    uiwin.windowScene = nil;

    wdata = [[SDL_UIKitWindowData alloc] init];
    wdata.uiwindow = uiwin;
    window->internal = (SDL_WindowData *)CFBridgingRetain(wdata);

    session = [[UISceneSession alloc] init];
    session.role = UIWindowSceneSessionRoleApplication;
    scene = [[UIWindowScene alloc] init];
    scene.session = session;

    delegate = [[SDLUIKitSceneDelegate alloc] init];

    /* 1) UIWindowSceneDelegate.window must return the SDL UIWindow */
    CHECK([delegate window] == uiwin);

    /* 2) sceneDidBecomeActive: must attach an unbound SDL UIWindow to the scene and make it key+visible */
    g_make_key_calls = 0;
    [delegate sceneDidBecomeActive:scene];
    CHECK(uiwin.windowScene == scene);
    CHECK(!uiwin.hidden);
    CHECK_INT(uiwin.keyCalls, 1);

    /* 3) Hidden SDL windows must NOT be force-shown on sceneDidBecomeActive: */
    window->flags |= SDL_WINDOW_HIDDEN;
    uiwin.hidden = YES;
    [delegate sceneDidBecomeActive:scene];
    CHECK(uiwin.hidden);
    CHECK_INT(uiwin.keyCalls, 1);

    /* Cleanup window->internal manually since dummy driver does not release ObjC data */
    CFRelease(window->internal);
    window->internal = NULL;
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "scene_delegate_window_and_activation", test_scene_delegate_window_and_activation },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
