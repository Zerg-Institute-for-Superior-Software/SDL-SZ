/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* iOS UIKit hardware keyboard cursor movement & text input regression (#29) */

#include "SDL_internal.h"
#include <stdlib.h>

#define SDL_PLATFORM_IOS                1
#define SDL_VIDEO_DRIVER_UIKIT          1
#define SDL_IPHONE_KEYBOARD             1
#define TARGET_OS_MACCATALYST           0
#define __IPHONE_OS_VERSION_MAX_ALLOWED 180000
#define kNilOptions                     0

#include <UIKit/UIKit.h>

typedef struct CGAffineTransform {
    CGFloat a, b, c, d, tx, ty;
} CGAffineTransform;

static inline CGPoint CGPointMake(CGFloat x, CGFloat y)
{
    CGPoint p = { x, y };
    return p;
}

static inline CGPoint CGPointApplyAffineTransform(CGPoint p, CGAffineTransform t)
{
    CGPoint out = { p.x * t.a + p.y * t.c + t.tx, p.x * t.b + p.y * t.d + t.ty };
    return out;
}

static const CGRect CGRectZero = { { 0.0, 0.0 }, { 0.0, 0.0 } };

typedef struct CAFrameRateRange {
    float minimum;
    float maximum;
    float preferred;
} CAFrameRateRange;

static inline CAFrameRateRange CAFrameRateRangeMake(float minr, float maxr, float prefr)
{
    CAFrameRateRange r = { minr, maxr, prefr };
    return r;
}

typedef enum {
    UIKeyboardTypeDefault = 0,
    UIKeyboardTypeEmailAddress = 1,
    UIKeyboardTypeDecimalPad = 2,
    UIKeyboardTypeNumberPad = 3
} UIKeyboardType;

typedef enum {
    UITextAutocapitalizationTypeNone = 0,
    UITextAutocapitalizationTypeWords = 1,
    UITextAutocapitalizationTypeSentences = 2,
    UITextAutocapitalizationTypeAllCharacters = 3
} UITextAutocapitalizationType;

typedef enum {
    UITextAutocorrectionTypeNo = 1,
    UITextAutocorrectionTypeYes = 2
} UITextAutocorrectionType;

typedef enum {
    UITextSpellCheckingTypeNo = 1,
    UITextSpellCheckingTypeYes = 2
} UITextSpellCheckingType;

#define UIRectEdgeNone 0
#define UIRectEdgeAll  15

typedef NSString *UITextContentType;
static UITextContentType const UITextContentTypeName = @"name";
static UITextContentType const UITextContentTypeEmailAddress = @"email";
static UITextContentType const UITextContentTypeUsername = @"username";
static UITextContentType const UITextContentTypePassword = @"password";
static UITextContentType const UITextContentTypeOneTimeCode = @"otp";

static NSString *const UIKeyboardWillShowNotification = @"UIKeyboardWillShow";
static NSString *const UIKeyboardDidShowNotification = @"UIKeyboardDidShow";
static NSString *const UIKeyboardWillHideNotification = @"UIKeyboardWillHide";
static NSString *const UIKeyboardDidHideNotification = @"UIKeyboardDidHide";
static NSString *const UITextFieldTextDidChangeNotification = @"UITextFieldTextDidChange";
static NSString *const UIKeyboardFrameEndUserInfoKey = @"UIKeyboardFrameEndUserInfoKey";

static NSString *const UIKeyInputUpArrow = @"UIKeyInputUpArrow";
static NSString *const UIKeyInputDownArrow = @"UIKeyInputDownArrow";
static NSString *const UIKeyInputLeftArrow = @"UIKeyInputLeftArrow";
static NSString *const UIKeyInputRightArrow = @"UIKeyInputRightArrow";
static NSString *const UIKeyInputEscape = @"UIKeyInputEscape";

@protocol UITextFieldDelegate
@end

@protocol UIApplicationDelegate
@end

@protocol UIWindowSceneDelegate
@end

@protocol UIViewControllerTransitionCoordinatorContext
@end

@protocol UIViewControllerTransitionCoordinator
- (BOOL)animateAlongsideTransition:(void (^)(id<UIViewControllerTransitionCoordinatorContext> context))animation
                        completion:(void (^)(id<UIViewControllerTransitionCoordinatorContext> context))completion;
@end

@interface CADisplayLink : NSObject
+ (CADisplayLink *)displayLinkWithTarget:(id)target selector:(SEL)sel;
@property(nonatomic) NSInteger preferredFramesPerSecond;
@property(nonatomic) CAFrameRateRange preferredFrameRateRange;
- (void)addToRunLoop:(NSRunLoop *)runloop forMode:(NSString *)mode;
- (void)invalidate;
@end

@implementation CADisplayLink
+ (CADisplayLink *)displayLinkWithTarget:(id)target selector:(SEL)sel
{
    (void)target; (void)sel;
    return [[CADisplayLink alloc] init];
}
- (void)addToRunLoop:(NSRunLoop *)runloop forMode:(NSString *)mode { (void)runloop; (void)mode; }
- (void)invalidate {}
@end

@interface UIKeyCommand : NSObject
@property(copy) NSString *input;
+ (instancetype)keyCommandWithInput:(NSString *)input modifierFlags:(NSUInteger)modifierFlags action:(SEL)action;
@end

@implementation UIKeyCommand
+ (instancetype)keyCommandWithInput:(NSString *)input modifierFlags:(NSUInteger)modifierFlags action:(SEL)action
{
    UIKeyCommand *cmd = [[UIKeyCommand alloc] init];
    (void)modifierFlags;
    (void)action;
    cmd.input = input;
    return cmd;
}
@end

@interface NSNotification (UserInfoFake)
- (NSDictionary *)userInfo;
@end

@implementation NSNotification (UserInfoFake)
- (NSDictionary *)userInfo { return nil; }
@end

@interface NSValue (CGRectFake)
- (CGRect)CGRectValue;
@end

@implementation NSValue (CGRectFake)
- (CGRect)CGRectValue { return CGRectZero; }
@end

@interface NSDictionary (SubscriptFake)
- (id)objectForKeyedSubscript:(id)key;
@end

@implementation NSDictionary (SubscriptFake)
- (id)objectForKeyedSubscript:(id)key { return [self objectForKey:key]; }
@end

@interface NSArray (ArrayWithArrayFake)
+ (instancetype)arrayWithArray:(NSArray *)array;
@end

@implementation NSArray (ArrayWithArrayFake)
+ (instancetype)arrayWithArray:(NSArray *)array { return array; }
@end

@interface UIView (KeyboardFake)
- (instancetype)initWithFrame:(CGRect)frame;
- (CGRect)bounds;
- (CGRect)frame;
- (void)setFrame:(CGRect)frame;
- (CGAffineTransform)transform;
- (UIWindow *)window;
- (UIView *)superview;
- (void)addSubview:(UIView *)view;
- (void)removeFromSuperview;
- (CGRect)convertRect:(CGRect)rect fromView:(UIView *)view;
- (BOOL)becomeFirstResponder;
- (BOOL)resignFirstResponder;
- (BOOL)canPerformAction:(SEL)action withSender:(id)sender;
@end

@implementation UIView (KeyboardFake)
- (instancetype)initWithFrame:(CGRect)frame { (void)frame; return [self init]; }
- (CGRect)bounds { return CGRectMake(0, 0, 390, 844); }
- (CGRect)frame { return CGRectMake(0, 0, 390, 844); }
- (void)setFrame:(CGRect)frame { (void)frame; }
- (CGAffineTransform)transform { CGAffineTransform t = { 1, 0, 0, 1, 0, 0 }; return t; }
- (UIWindow *)window { return nil; }
- (UIView *)superview { return nil; }
- (void)addSubview:(UIView *)view { (void)view; }
- (void)removeFromSuperview {}
- (CGRect)convertRect:(CGRect)rect fromView:(UIView *)view { (void)view; return rect; }
- (BOOL)becomeFirstResponder { return YES; }
- (BOOL)resignFirstResponder { return YES; }
- (BOOL)canPerformAction:(SEL)action withSender:(id)sender { (void)action; (void)sender; return YES; }
@end

static NSString *g_tf_text;
static id g_tf_delegate;
static id g_tf_marked;
static BOOL g_tf_hidden;

@interface UITextField (KeyboardFake)
@property(assign) id<UITextFieldDelegate> delegate;
@property(copy) NSString *text;
@property BOOL hidden;
@property(strong) id markedTextRange;
@property BOOL secureTextEntry;
@property UIKeyboardType keyboardType;
@property(copy) UITextContentType textContentType;
@property UITextAutocapitalizationType autocapitalizationType;
@property UITextAutocorrectionType autocorrectionType;
@property UITextSpellCheckingType spellCheckingType;
@property BOOL enablesReturnKeyAutomatically;
@end

@implementation UITextField (KeyboardFake)
- (id<UITextFieldDelegate>)delegate { return g_tf_delegate; }
- (void)setDelegate:(id<UITextFieldDelegate>)d { g_tf_delegate = d; }
- (NSString *)text { return g_tf_text ? g_tf_text : @""; }
- (void)setText:(NSString *)t { g_tf_text = t ? [t copy] : @""; }
- (BOOL)hidden { return g_tf_hidden; }
- (void)setHidden:(BOOL)h { g_tf_hidden = h; }
- (id)markedTextRange { return g_tf_marked; }
- (void)setMarkedTextRange:(id)m { g_tf_marked = m; }
- (BOOL)secureTextEntry { return NO; }
- (void)setSecureTextEntry:(BOOL)v { (void)v; }
- (UIKeyboardType)keyboardType { return UIKeyboardTypeDefault; }
- (void)setKeyboardType:(UIKeyboardType)v { (void)v; }
- (UITextContentType)textContentType { return nil; }
- (void)setTextContentType:(UITextContentType)v { (void)v; }
- (UITextAutocapitalizationType)autocapitalizationType { return UITextAutocapitalizationTypeNone; }
- (void)setAutocapitalizationType:(UITextAutocapitalizationType)v { (void)v; }
- (UITextAutocorrectionType)autocorrectionType { return UITextAutocorrectionTypeNo; }
- (void)setAutocorrectionType:(UITextAutocorrectionType)v { (void)v; }
- (UITextSpellCheckingType)spellCheckingType { return UITextSpellCheckingTypeNo; }
- (void)setSpellCheckingType:(UITextSpellCheckingType)v { (void)v; }
- (BOOL)enablesReturnKeyAutomatically { return NO; }
- (void)setEnablesReturnKeyAutomatically:(BOOL)v { (void)v; }
@end

@interface UIViewController (KeyboardFake)
- (instancetype)initWithNibName:(NSString *)nib bundle:(NSBundle *)bundle;
- (UIView *)view;
- (void)setView:(UIView *)view;
- (void)setNeedsUpdateOfHomeIndicatorAutoHidden;
- (void)setNeedsUpdateOfScreenEdgesDeferringSystemGestures;
- (void)setNeedsUpdateOfSupportedInterfaceOrientations;
+ (void)attemptRotationToDeviceOrientation;
- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator;
@end

@implementation UIViewController (KeyboardFake)
- (instancetype)initWithNibName:(NSString *)nib bundle:(NSBundle *)bundle { (void)nib; (void)bundle; return [self init]; }
- (UIView *)view { return [[UIView alloc] init]; }
- (void)setView:(UIView *)view { (void)view; }
- (void)setNeedsUpdateOfHomeIndicatorAutoHidden {}
- (void)setNeedsUpdateOfScreenEdgesDeferringSystemGestures {}
- (void)setNeedsUpdateOfSupportedInterfaceOrientations {}
+ (void)attemptRotationToDeviceOrientation {}
- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator { (void)size; (void)coordinator; }
@end

#include "../../../src/video/uikit/SDL_uikitviewcontroller.m"
#include "../regression.h"

@implementation SDL_UIKitWindowData
@end

/* Stubs required by SDL_uikitviewcontroller.m */
bool UIKit_ShowingMessageBox(void) { return false; }
void UIKit_GL_RestoreCurrentContext(void) {}
SDL_DisplayID UIKit_GetDisplayForWindow(SDL_VideoDevice *_this, SDL_Window *window) { (void)_this; (void)window; return 0; }
void UIKit_UpdateWindowSizeLock(SDL_Window *window) { (void)window; }
NSUInteger UIKit_GetSupportedOrientations(SDL_Window *window) { (void)window; return 0; }
bool SDL_GCMouseRelativeMode(void) { return false; }
void UIKit_SetViewGameControllerInteraction(UIView *view, bool enabled) { (void)view; (void)enabled; }
CGRect UIKit_ComputeViewFrame(SDL_Window *window, UIScreen *screen) { (void)window; (void)screen; return CGRectMake(0, 0, 390, 844); }
SDL_SystemTheme UIKit_GetSystemTheme(void) { return SDL_SYSTEM_THEME_UNKNOWN; }

static void simulate_edit(SDL_uikitviewcontroller *vc, NSRange range, NSString *replacement)
{
    UITextField *tf = [[UITextField alloc] init];
    NSMutableString *updated = [NSMutableString string];
    BOOL allowed = [vc textField:tf shouldChangeCharactersInRange:range replacementString:replacement];
    CHECK(allowed);
    [updated setString:tf.text];
    if (range.location <= [updated length] && range.length <= [updated length] - range.location) {
        [updated replaceCharactersInRange:range withString:replacement];
    }
    tf.text = updated;
    [[NSNotificationCenter defaultCenter] postNotificationName:UITextFieldTextDidChangeNotification object:tf];
}

static void collect_events(char *text_out, size_t text_cap, int *backspace_down_out, int *left_arrow_down_out)
{
    SDL_Event ev;
    size_t pos = 0;
    int backspaces = 0;
    int lefts = 0;
    text_out[0] = '\0';

    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_TEXT_INPUT) {
            size_t len = SDL_strlen(ev.text.text);
            if (pos + len < text_cap) {
                SDL_memcpy(text_out + pos, ev.text.text, len + 1);
                pos += len;
            }
        } else if (ev.type == SDL_EVENT_KEY_DOWN) {
            if (ev.key.scancode == SDL_SCANCODE_BACKSPACE) {
                backspaces++;
            } else if (ev.key.scancode == SDL_SCANCODE_LEFT) {
                lefts++;
            }
        }
    }
    if (backspace_down_out) {
        *backspace_down_out = backspaces;
    }
    if (left_arrow_down_out) {
        *left_arrow_down_out = lefts;
    }
}

/* Reproduces libsdl-org/SDL#15438: typing "123456789", moving cursor left 4 times,
 * then typing "a" on a hardware keyboard must emit ONLY "a" and zero synthetic backspaces. */
static void test_hardware_keyboard_mid_string_edit(void)
{
    SDL_Window *window;
    SDL_uikitviewcontroller *vc;
    char text[128];
    int backspaces = 0;
    int lefts = 0;
    NSUInteger base_len;
    UIKeyCommand *leftCmd;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("uikit-kbd", 390, 844, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);
    SDL_StartTextInput(window);

    /* Simulate attached iOS hardware keyboard (GCKeyboard registers an SDL keyboard) */
    SDL_AddKeyboard(101, "Magic Keyboard");
    REQUIRE(SDL_HasKeyboard());

    g_tf_marked = nil;
    vc = [[SDL_uikitviewcontroller alloc] initWithSDLWindow:window];
    REQUIRE(vc != nil);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* Type "123456789" at the end of obligateForBackspace (64 spaces) */
    base_len = [g_tf_text length];
    CHECK_INT((int)base_len, 64);
    for (int i = 0; i < 9; ++i) {
        char ch[2] = { (char)('1' + i), '\0' };
        simulate_edit(vc, NSMakeRange(base_len + (NSUInteger)i, 0), [NSString stringWithUTF8String:ch]);
    }
    collect_events(text, sizeof(text), &backspaces, &lefts);
    CHECK(SDL_strcmp(text, "123456789") == 0);
    CHECK_INT(backspaces, 0);

    /* Case 1: UITextField itself moves caret left 4 characters (index 64+5 = 69) and user types 'a' */
    simulate_edit(vc, NSMakeRange(base_len + 5, 0), @"a");
    collect_events(text, sizeof(text), &backspaces, &lefts);
    CHECK(SDL_strcmp(text, "a") == 0);
    CHECK_INT(backspaces, 0);

    /* Case 2: Hardware backspace must NOT synthesize duplicate SDL_SCANCODE_BACKSPACE events */
    simulate_edit(vc, NSMakeRange(base_len + 5, 1), @"");
    collect_events(text, sizeof(text), &backspaces, &lefts);
    CHECK(SDL_strcmp(text, "") == 0);
    CHECK_INT(backspaces, 0);

    /* Case 3: Arrow UIKeyCommand when hardware keyboard is attached must not double-send left arrow,
     * and resets the hidden UITextField state cleanly. */
    leftCmd = [UIKeyCommand keyCommandWithInput:UIKeyInputLeftArrow modifierFlags:0 action:NULL];
    [vc handleCommand:leftCmd];
    collect_events(text, sizeof(text), &backspaces, &lefts);
    CHECK_INT(lefts, 0);
    CHECK_INT((int)[g_tf_text length], 64);

    SDL_RemoveKeyboard(101);
    SDL_StopTextInput(window);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* Software keyboard autocorrect (no hardware keyboard) must still diff-replace trailing words. */
static void test_software_keyboard_autocorrect_preserved(void)
{
    SDL_Window *window;
    SDL_uikitviewcontroller *vc;
    char text[128];
    int backspaces = 0;
    NSUInteger base_len;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    window = SDL_CreateWindow("uikit-swkbd", 390, 844, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);
    SDL_StartTextInput(window);
    REQUIRE(!SDL_HasKeyboard());

    g_tf_marked = nil;
    vc = [[SDL_uikitviewcontroller alloc] initWithSDLWindow:window];
    REQUIRE(vc != nil);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    base_len = [g_tf_text length];
    simulate_edit(vc, NSMakeRange(base_len, 0), @"teh");
    collect_events(text, sizeof(text), &backspaces, NULL);
    CHECK(SDL_strcmp(text, "teh") == 0);
    CHECK_INT(backspaces, 0);

    /* Autocorrect replaces "teh" at end of string with "the": 2 backspaces + "he" */
    simulate_edit(vc, NSMakeRange(base_len, 3), @"the");
    collect_events(text, sizeof(text), &backspaces, NULL);
    CHECK(SDL_strcmp(text, "he") == 0);
    CHECK_INT(backspaces, 2);

    SDL_StopTextInput(window);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "hardware_keyboard_mid_string_edit", test_hardware_keyboard_mid_string_edit },
    { "software_keyboard_autocorrect_preserved", test_software_keyboard_autocorrect_preserved },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
