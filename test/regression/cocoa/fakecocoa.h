/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Apple's Cocoa framework that SDL's code needs in the tests, see fakefoundation.h.
 *
 * Nothing gets on a screen, the objects only keep what they are told. */
#ifndef fakecocoa_h_
#define fakecocoa_h_

#include "fakefoundation.h"

@class NSEvent, NSStatusItem, NSWindow;

/* Core Graphics */

typedef uint32_t CGDirectDisplayID;

/* A test that needs these defines them */
extern CGRect CGDisplayBounds(CGDirectDisplayID display);
extern CGDirectDisplayID CGMainDisplayID(void);

typedef uint32_t IOPMAssertionID;

@interface NSImage : NSObject
@end

@interface NSImage (NotFaked)
- (void)setSize:(NSSize)size;
@end

typedef int32_t CGError;

/* Keyboard layouts, a test that needs the functions defines them */

typedef uint8_t UInt8;
typedef uint16_t UInt16;
typedef uint32_t UInt32;
typedef int32_t OSStatus;
typedef UInt16 UniChar;
typedef unsigned long UniCharCount;
typedef struct __TISInputSource *TISInputSourceRef;
typedef struct UCKeyboardLayout UCKeyboardLayout;

enum
{
    noErr = 0,
    kUCKeyActionDown = 0,
    kUCKeyTranslateNoDeadKeysMask = 1,
    shiftKey = 1 << 9,
    alphaLock = 1 << 10,
    optionKey = 1 << 11,
    kKeyboardISO = 0x49534f20,
    kCGEventSourceStateCombinedSessionState = 0
};

/* The modifier keys of events */
#define NX_DEVICELCTLKEYMASK   0x00000001
#define NX_DEVICELSHIFTKEYMASK 0x00000002
#define NX_DEVICERSHIFTKEYMASK 0x00000004
#define NX_DEVICELCMDKEYMASK   0x00000008
#define NX_DEVICERCMDKEYMASK   0x00000010
#define NX_DEVICELALTKEYMASK   0x00000020
#define NX_DEVICERALTKEYMASK   0x00000040
#define NX_DEVICERCTLKEYMASK   0x00002000
#define NX_SHIFTMASK           0x00020000
#define NX_CONTROLMASK         0x00040000
#define NX_ALTERNATEMASK       0x00080000
#define NX_COMMANDMASK         0x00100000

extern CFStringRef kTISPropertyUnicodeKeyLayoutData;
extern TISInputSourceRef TISCopyCurrentKeyboardLayoutInputSource(void);
extern void *TISGetInputSourceProperty(TISInputSourceRef source, CFStringRef key);
extern UInt8 LMGetKbdType(void);
extern UInt32 KBGetLayoutType(UInt16 keyboard_type);
extern OSStatus UCKeyTranslate(const UCKeyboardLayout *layout, UInt16 key, UInt16 action, UInt32 modifiers, UInt32 keyboard_type, UInt32 options, UInt32 *dead_key_state, UniCharCount max_length, UniCharCount *length, UniChar *string);
extern uint64_t CGEventSourceFlagsState(int state);

/* Launch Services, a test that needs these defines them */

extern CFURLRef CFURLCreateWithBytes(void *allocator, const UInt8 *bytes, CFIndex length, CFStringEncoding encoding, CFURLRef base);
extern OSStatus LSOpenCFURLRef(CFURLRef url, CFURLRef *launched_url);

/* The names of types, the one for "text/plain" is "fake.text/plain" */

extern CFStringRef kUTTagClassMIMEType;
extern CFStringRef UTTypeCreatePreferredIdentifierForTag(CFStringRef tag_class, CFStringRef tag, CFStringRef conforming);
extern CFStringRef UTTypeCopyPreferredTagWithClass(CFStringRef identifier, CFStringRef tag_class);

@interface UTType : NSObject
+ (UTType *)typeWithIdentifier:(NSString *)identifier; /* Always nil, the type is unknown */
@end

@interface UTType (NotFaked)
@property(readonly) NSString *preferredMIMEType;
@end

/* The clipboard */

typedef NSString *NSPasteboardType;
extern NSPasteboardType const NSPasteboardTypeString;
extern NSString *const NSPasteboardURLReadingFileURLsOnlyKey;

@class NSPasteboard, NSPasteboardItem;

@protocol NSPasteboardItemDataProvider <NSObject>
- (void)pasteboard:(NSPasteboard *)pasteboard item:(NSPasteboardItem *)item provideDataForType:(NSPasteboardType)type;
@end

@interface NSPasteboardItem : NSObject
{
    NSMutableArray *types;
    NSMutableArray *data;
    NSArray *provided_types;
    id<NSPasteboardItemDataProvider> provider;
}
- (NSArray *)types;
- (BOOL)setData:(NSData *)data forType:(NSPasteboardType)type;
- (BOOL)setDataProvider:(id<NSPasteboardItemDataProvider>)provider forTypes:(NSArray *)types;
- (NSData *)dataForType:(NSPasteboardType)type;
@end

@interface NSPasteboard : NSObject
{
    NSMutableArray *objects;
    NSInteger changes;
}
+ (NSPasteboard *)generalPasteboard;
- (NSInteger)changeCount;
- (NSInteger)clearContents;
- (NSInteger)declareTypes:(NSArray *)types owner:(id)owner;
- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type; /* Raises an exception for nil */
- (BOOL)writeObjects:(NSArray *)objects;
- (NSArray *)pasteboardItems;
- (NSString *)availableTypeFromArray:(NSArray *)types;
- (NSArray *)readObjectsForClasses:(NSArray *)classes options:(NSDictionary *)options;
- (BOOL)canReadObjectForClasses:(NSArray *)classes options:(NSDictionary *)options;
@end

@interface NSPasteboard (NotFaked)
- (BOOL)canReadItemWithDataConformingToTypes:(NSArray *)types;
@end

/* Applications and events */

typedef enum
{
    NSEventTypeLeftMouseDown = 1,
    NSEventTypeLeftMouseUp = 2,
    NSEventTypeRightMouseDown = 3,
    NSEventTypeRightMouseUp = 4,
    NSEventTypeMouseMoved = 5,
    NSEventTypeLeftMouseDragged = 6,
    NSEventTypeRightMouseDragged = 7,
    NSEventTypeMouseEntered = 8,
    NSEventTypeMouseExited = 9,
    NSEventTypeKeyDown = 10,
    NSEventTypeKeyUp = 11,
    NSEventTypeFlagsChanged = 12,
    NSEventTypeOtherMouseDown = 25,
    NSEventTypeOtherMouseUp = 26,
    NSEventTypeOtherMouseDragged = 27
} NSEventType;

typedef enum
{
    NSEventMaskLeftMouseUp = 1 << NSEventTypeLeftMouseUp,
    NSEventMaskRightMouseUp = 1 << NSEventTypeRightMouseUp,
    NSEventMaskOtherMouseUp = 1 << NSEventTypeOtherMouseUp
} NSEventMask;

typedef NSUInteger NSEventModifierFlags;
#define NSEventModifierFlagCapsLock (1 << 16)
#define NSEventModifierFlagCommand  (1 << 20)

@interface NSEvent : NSObject
+ (NSEventModifierFlags)modifierFlags;
+ (id)addLocalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(NSEvent *(^)(NSEvent *event))handler;
+ (void)removeMonitor:(id)monitor;
+ (NSEvent *)sendFakeEventToMonitor:(NSEvent *)event; /* The last monitor that was added gets the event */
@end

@interface NSEvent (NotFaked)
@property(readonly) NSEventType type;
@property(readonly) NSInteger buttonNumber;
@property(readonly) NSPoint locationInWindow;
@property(readonly) NSWindow *window;
@property(readonly) NSEventModifierFlags modifierFlags;
@property(readonly) NSTimeInterval timestamp;
@property(readonly) NSInteger windowNumber;
@property(readonly) NSString *charactersIgnoringModifiers;
@property(readonly, getter=isARepeat) BOOL ARepeat;
@property(readonly) unsigned short keyCode;
+ (NSPoint)mouseLocation;
+ (NSEvent *)keyEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSEventModifierFlags)flags timestamp:(NSTimeInterval)time windowNumber:(NSInteger)number context:(id)context characters:(NSString *)keys charactersIgnoringModifiers:(NSString *)unmodified_keys isARepeat:(BOOL)repeat keyCode:(unsigned short)code;
@end

@interface NSTimer : NSObject
@end

@interface NSCursor : NSObject
@end

typedef NSUInteger NSTouchPhase;
typedef NSUInteger NSApplicationPresentationOptions;
typedef void *NSModalSession;

@interface NSResponder : NSObject
@end

@interface NSResponder (NotFaked)
- (void)interpretKeyEvents:(NSArray<NSEvent *> *)events;
@end

@protocol NSTextInputClient
@end

@interface NSApplication : NSResponder
+ (NSApplication *)sharedApplication;
- (void)activateIgnoringOtherApps:(BOOL)flag;
@end

typedef NSInteger NSModalResponse;

@interface NSApplication (NotFaked)
- (NSModalResponse)runModalForWindow:(NSWindow *)window;
- (void)stopModalWithCode:(NSModalResponse)code;
- (NSEvent *)currentEvent;
@end

extern NSApplication *NSApp;

/* Views and windows */

@interface NSColor : NSObject
+ (NSColor *)clearColor;
@end

@interface NSColorSpace : NSObject
+ (NSColorSpace *)sRGBColorSpace;
@end

/* The screens are at the same places as in SDL, except that y starts at the bottom of the first screen and goes up */
@interface NSScreen : NSObject
{
    NSRect frame;
}
- (instancetype)initWithFakeFrame:(NSRect)frame;
+ (void)setFakeScreens:(NSArray<NSScreen *> *)screens;
+ (NSArray<NSScreen *> *)screens;
- (NSRect)frame;
@end

@interface CALayer : NSObject
@property CGFloat contentsScale;
@end

@interface NSTextInputContext : NSObject
- (BOOL)handleEvent:(NSEvent *)event;
@end

@interface NSView : NSResponder
- (instancetype)initWithFrame:(NSRect)frame;
- (NSTextInputContext *)inputContext;
@property BOOL wantsBestResolutionOpenGLSurface;
@property BOOL wantsLayer;
@property(strong) CALayer *layer;
@end

@interface NSView (NotFaked)
@property(readonly) NSView *superview;
- (void)addSubview:(NSView *)view;
- (void)removeFromSuperview;
@property(readonly) NSRect bounds;
@property(readonly) NSWindow *window;
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView *)view;
- (NSRect)convertRect:(NSRect)rect toView:(NSView *)view;
@end

@interface NSButton : NSView
@property(copy) NSString *title;
@property(copy) NSString *toolTip;
@property(strong) NSImage *image;
@property(weak) id target;
@property SEL action;
@property(copy) NSString *keyEquivalent;
- (NSInteger)sendActionOn:(NSEventMask)mask;
@end

@protocol NSWindowDelegate <NSObject>
@end

enum
{
    NSWindowStyleMaskBorderless = 0,
    NSWindowStyleMaskTitled = 1 << 0,
    NSWindowStyleMaskClosable = 1 << 1,
    NSWindowStyleMaskMiniaturizable = 1 << 2,
    NSWindowStyleMaskResizable = 1 << 3,
    NSBackingStoreBuffered = 2,
    NSFloatingWindowLevel = 3,
    NSWindowTabbingModeDisallowed = 2,
    NSWindowCollectionBehaviorFullScreenPrimary = 1 << 7,
    NSWindowCollectionBehaviorFullScreenNone = 1 << 9
};

/* The windows have no title bar */
@interface NSWindow : NSResponder
@property(nonatomic) BOOL orderedOut;
- (void)orderOut:(id)sender;
/* The position is relative to the screen, or to the main screen if that is nil */
- (instancetype)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style backing:(NSUInteger)backing defer:(BOOL)defer screen:(NSScreen *)screen;
- (NSRect)contentRectForFrameRect:(NSRect)frame;
@property(readonly, nonatomic) NSRect frame;
@property(readonly) NSUInteger styleMask;
@property(readonly) CGFloat backingScaleFactor;
@property(strong) NSView *contentView;
@property(strong) NSColorSpace *colorSpace;
@property(strong) NSColor *backgroundColor;
@property NSInteger tabbingMode;
@property NSUInteger collectionBehavior;
@property NSInteger level;
@property(getter=isOpaque) BOOL opaque;
@property BOOL hasShadow;
@end

@interface NSWindow (NotFaked)
- (BOOL)makeFirstResponder:(NSResponder *)responder;
- (NSPoint)convertPointToScreen:(NSPoint)point;
- (NSRect)convertRectToScreen:(NSRect)rect;
@end

static inline BOOL NSMouseInRect(NSPoint point, NSRect rect, BOOL flipped)
{
    (void)flipped;
    return NSPointInRect(point, rect);
}

typedef void *CGEventRef;
extern CGPoint CGEventGetLocation(CGEventRef event);

typedef enum
{
    NSWindowAbove = 1,
    NSWindowBelow = -1
} NSWindowOrderingMode;

/* Alerts */

typedef enum
{
    NSAlertStyleWarning = 0,
    NSAlertStyleInformational = 1,
    NSAlertStyleCritical = 2
} NSAlertStyle;

#define NSAlertFirstButtonReturn 1000

/* An alert has a button "OK" if none were added */
@interface NSAlert : NSObject
{
    NSMutableArray *buttons;
}
@property(nonatomic, strong) NSWindow *window;
+ (NSWindow *)lastAlertWindow;
+ (void)setFakeClickedButton:(NSString *)title; /* The button that the user is going to click */
@property NSAlertStyle alertStyle;
@property(copy) NSString *messageText;
@property(copy) NSString *informativeText;
- (NSButton *)addButtonWithTitle:(NSString *)title;
- (NSModalResponse)runModal;
@end

@interface NSAlert (NotFaked)
- (void)beginSheetModalForWindow:(NSWindow *)window completionHandler:(void (^)(NSModalResponse code))handler;
@end

/* Menus */

@class NSMenu;

@protocol NSMenuDelegate <NSObject>
@optional
- (void)menuWillOpen:(NSMenu *)menu;
- (void)menuDidClose:(NSMenu *)menu;
@end

typedef NSInteger NSControlStateValue;
#define NSControlStateValueOff 0
#define NSControlStateValueOn  1

@interface NSMenuItem : NSObject
+ (NSMenuItem *)separatorItem;
- (instancetype)initWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)key;
@property(copy) NSString *title;
@property SEL action;
@property(getter=isEnabled) BOOL enabled;
@property(readonly, getter=isSeparatorItem) BOOL separatorItem;
@property NSControlStateValue state;
@property(strong) id representedObject;
@property(strong) NSMenu *submenu;
@property(weak) id target;
@end

@interface NSMenu : NSObject
{
    __strong NSMenuItem *items[16];
    NSInteger num_items;
}
@property BOOL autoenablesItems;
@property(weak) id<NSMenuDelegate> delegate;
- (void)insertItem:(NSMenuItem *)item atIndex:(NSInteger)index;
- (void)removeItem:(NSMenuItem *)item;
- (NSMenuItem *)itemAtIndex:(NSInteger)index;
- (void)setSubmenu:(NSMenu *)menu forItem:(NSMenuItem *)item;
@end

@interface NSStatusBarButton : NSButton
@end

@interface NSStatusItem : NSObject
@property(readonly) NSStatusBarButton *button;
@property(strong) NSMenu *menu;
@property(getter=isVisible) BOOL visible;
@end

@interface NSStatusItem (NotFaked)
- (void)popUpStatusItemMenu:(NSMenu *)menu;
@end

#define NSVariableStatusItemLength (-1.0)

@interface NSStatusBar : NSObject
+ (NSStatusBar *)systemStatusBar;
- (NSStatusItem *)statusItemWithLength:(CGFloat)length;
- (void)removeStatusItem:(NSStatusItem *)item;
@end

#endif /* fakecocoa_h_ */
