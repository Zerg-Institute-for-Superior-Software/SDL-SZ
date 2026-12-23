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

/* The names of types, the one for "text/plain" is "fake.text/plain" */

extern CFStringRef kUTTagClassMIMEType;
extern CFStringRef UTTypeCreatePreferredIdentifierForTag(CFStringRef tag_class, CFStringRef tag, CFStringRef conforming);
extern CFStringRef UTTypeCopyPreferredTagWithClass(CFStringRef identifier, CFStringRef tag_class);

@interface UTType : NSObject
@end

@interface UTType (NotFaked)
+ (UTType *)typeWithIdentifier:(NSString *)identifier;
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
@end

@interface NSPasteboard (NotFaked)
- (BOOL)canReadItemWithDataConformingToTypes:(NSArray *)types;
- (BOOL)canReadObjectForClasses:(NSArray *)classes options:(NSDictionary *)options;
@end

/* Applications and events */

typedef enum
{
    NSEventTypeLeftMouseDown = 1,
    NSEventTypeLeftMouseUp = 2,
    NSEventTypeRightMouseDown = 3,
    NSEventTypeRightMouseUp = 4,
    NSEventTypeOtherMouseDown = 25,
    NSEventTypeOtherMouseUp = 26
} NSEventType;

typedef enum
{
    NSEventMaskLeftMouseUp = 1 << NSEventTypeLeftMouseUp,
    NSEventMaskRightMouseUp = 1 << NSEventTypeRightMouseUp,
    NSEventMaskOtherMouseUp = 1 << NSEventTypeOtherMouseUp
} NSEventMask;

@interface NSEvent : NSObject
+ (id)addLocalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(NSEvent *(^)(NSEvent *event))handler;
+ (void)removeMonitor:(id)monitor;
@end

@interface NSEvent (NotFaked)
@property(readonly) NSEventType type;
@property(readonly) NSInteger buttonNumber;
@property(readonly) NSPoint locationInWindow;
@property(readonly) NSWindow *window;
+ (NSPoint)mouseLocation;
@end

@interface NSNotification : NSObject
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

@interface NSApplication : NSResponder
+ (NSApplication *)sharedApplication;
- (void)activateIgnoringOtherApps:(BOOL)flag;
@end

@interface NSApplication (NotFaked)
- (NSEvent *)currentEvent;
@end

extern NSApplication *NSApp;

/* Views and windows */

@interface NSView : NSResponder
@end

@interface NSView (NotFaked)
@property(readonly) NSRect bounds;
@property(readonly) NSWindow *window;
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView *)view;
- (NSRect)convertRect:(NSRect)rect toView:(NSView *)view;
@end

@interface NSButton : NSView
@property(copy) NSString *toolTip;
@property(strong) NSImage *image;
@property(weak) id target;
@property SEL action;
- (NSInteger)sendActionOn:(NSEventMask)mask;
@end

@protocol NSWindowDelegate <NSObject>
@end

@interface NSWindow : NSResponder
@end

@interface NSWindow (NotFaked)
- (NSPoint)convertPointToScreen:(NSPoint)point;
- (NSRect)convertRectToScreen:(NSRect)rect;
@end

/* Menus */

@class NSMenu;

@protocol NSMenuDelegate <NSObject>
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
