/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakecocoa.h"

#include <string.h>

CFStringRef kUTTagClassMIMEType = CFSTR("public.mime-type");

CFStringRef UTTypeCreatePreferredIdentifierForTag(CFStringRef tag_class, CFStringRef tag, CFStringRef conforming)
{
    NSMutableString *identifier = [NSMutableString string];

    [identifier appendFormat:@"fake.%@", (__bridge NSString *)tag];
    return (__bridge_retained CFStringRef)identifier;
}

CFStringRef UTTypeCopyPreferredTagWithClass(CFStringRef identifier, CFStringRef tag_class)
{
    return CFStringCreateWithCString(NULL, [(__bridge NSString *)identifier UTF8String] + 5, kCFStringEncodingUTF8);
}

@implementation UTType

+ (UTType *)typeWithIdentifier:(NSString *)identifier
{
    return nil;
}

@end

NSPasteboardType const NSPasteboardTypeString = @"public.utf8-plain-text";
NSString *const NSPasteboardURLReadingFileURLsOnlyKey = @"NSPasteboardURLReadingFileURLsOnlyKey";

@implementation NSPasteboardItem

- (instancetype)init
{
    self = [super init];
    types = [NSMutableArray new];
    data = [NSMutableArray new];
    return self;
}

- (NSArray *)types
{
    return provided_types ? provided_types : types;
}

- (BOOL)setData:(NSData *)value forType:(NSPasteboardType)type
{
    [types addObject:type];
    [data addObject:value];
    return YES;
}

- (BOOL)setDataProvider:(id<NSPasteboardItemDataProvider>)value forTypes:(NSArray *)value_types
{
    provider = value;
    provided_types = value_types;
    return YES;
}

- (NSData *)dataForType:(NSPasteboardType)type
{
    NSData *result = nil;
    NSUInteger i;

    if (type && provider) {
        [provider pasteboard:nil item:self provideDataForType:type];
    }
    for (i = 0; i < [types count]; ++i) {
        if ([[types objectAtIndex:i] isEqual:type]) {
            result = [data objectAtIndex:i];
        }
    }
    return result;
}

@end

@implementation NSPasteboard

+ (NSPasteboard *)generalPasteboard
{
    static NSPasteboard *pasteboard;

    if (!pasteboard) {
        pasteboard = [[NSPasteboard alloc] init];
        [pasteboard clearContents];
    }
    return pasteboard;
}

- (NSInteger)changeCount
{
    return changes;
}

- (NSInteger)clearContents
{
    objects = [NSMutableArray new];
    return ++changes;
}

- (NSInteger)declareTypes:(NSArray *)types owner:(id)owner
{
    [self clearContents];
    [objects addObject:[[NSPasteboardItem alloc] init]];
    return changes;
}

- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type
{
    if (!string) {
        FakeFoundation_Raise("NSInvalidArgumentException", "-[NSPasteboard setString:forType:]: nil string");
    }
    return [[objects objectAtIndex:0] setData:[NSData dataWithBytes:[string UTF8String] length:strlen([string UTF8String])] forType:type];
}

- (BOOL)writeObjects:(NSArray *)added
{
    for (id object in added) {
        [objects addObject:object];
    }
    return YES;
}

- (NSArray *)pasteboardItems
{
    return [self readObjectsForClasses:@[ [NSPasteboardItem class] ] options:nil];
}

- (NSString *)availableTypeFromArray:(NSArray *)types
{
    for (NSString *type in types) {
        for (NSPasteboardItem *item in [self pasteboardItems]) {
            for (NSString *available in [item types]) {
                if ([available isEqualToString:type]) {
                    return type;
                }
            }
        }
    }
    return nil;
}

- (NSArray *)readObjectsForClasses:(NSArray *)classes options:(NSDictionary *)options
{
    NSMutableArray *found = [NSMutableArray new];

    for (id object in objects) {
        for (Class cls in classes) {
            if ([object isKindOfClass:cls]) {
                [found addObject:object];
            }
        }
    }
    return found;
}

- (BOOL)canReadObjectForClasses:(NSArray *)classes options:(NSDictionary *)options
{
    return [[self readObjectsForClasses:classes options:options] count] > 0;
}

@end

@implementation NSImage

@end

static NSEvent *(^event_monitor)(NSEvent *event);

@implementation NSEvent

+ (NSEventModifierFlags)modifierFlags
{
    return 0;
}

+ (id)addLocalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(NSEvent *(^)(NSEvent *event))handler
{
    event_monitor = handler;
    return [[NSObject alloc] init];
}

+ (void)removeMonitor:(id)monitor
{
    event_monitor = nil;
}

+ (NSEvent *)sendFakeEventToMonitor:(NSEvent *)event
{
    /* The handler can remove its monitor */
    __attribute__((objc_precise_lifetime)) NSEvent *(^handler)(NSEvent *event) = event_monitor;

    return handler ? handler(event) : event;
}

@end

@implementation NSResponder

@end

NSApplication *NSApp;

@implementation NSApplication

+ (NSApplication *)sharedApplication
{
    if (!NSApp) {
        NSApp = [[NSApplication alloc] init];
    }
    return NSApp;
}

- (void)activateIgnoringOtherApps:(BOOL)flag
{
}

@end

@implementation NSColor

+ (NSColor *)clearColor
{
    return [[NSColor alloc] init];
}

@end

@implementation NSColorSpace

+ (NSColorSpace *)sRGBColorSpace
{
    return [[NSColorSpace alloc] init];
}

@end

static NSArray<NSScreen *> *fake_screens;

@implementation NSScreen

- (instancetype)initWithFakeFrame:(NSRect)rect
{
    self = [super init];
    frame = rect;
    return self;
}

+ (void)setFakeScreens:(NSArray<NSScreen *> *)screens
{
    fake_screens = screens;
}

+ (NSArray<NSScreen *> *)screens
{
    return fake_screens;
}

- (NSRect)frame
{
    return frame;
}

@end

@implementation CALayer

@end

@implementation NSTextInputContext

- (BOOL)handleEvent:(NSEvent *)event
{
    (void)event;
    return NO;
}

@end

@implementation NSView

- (instancetype)initWithFrame:(NSRect)frame
{
    return [super init];
}

- (NSTextInputContext *)inputContext
{
    return nil;
}

@end

@implementation NSButton

- (NSInteger)sendActionOn:(NSEventMask)mask
{
    return 0;
}

@end

@implementation NSWindow

- (void)orderOut:(id)sender
{
    self.orderedOut = YES;
}

- (instancetype)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style backing:(NSUInteger)backing defer:(BOOL)defer screen:(NSScreen *)screen
{
    const NSRect screen_frame = [(screen ? screen : [[NSScreen screens] objectAtIndex:0]) frame];

    self = [super init];
    _frame = NSMakeRect(screen_frame.origin.x + rect.origin.x, screen_frame.origin.y + rect.origin.y, rect.size.width, rect.size.height);
    _styleMask = style;
    _backingScaleFactor = 1;
    self.opaque = YES;
    self.hasShadow = YES;
    return self;
}

- (NSRect)contentRectForFrameRect:(NSRect)frame
{
    return frame;
}

@end

static NSString *fake_clicked_button;

static NSWindow *last_alert_window;

@implementation NSAlert

+ (NSWindow *)lastAlertWindow
{
    return last_alert_window;
}

+ (void)setFakeClickedButton:(NSString *)title
{
    fake_clicked_button = title;
}

- (NSButton *)addButtonWithTitle:(NSString *)title
{
    NSButton *button = [[NSButton alloc] init];

    button.title = title;
    if (!buttons) {
        buttons = [NSMutableArray new];
    }
    [buttons addObject:button];
    return button;
}

- (NSModalResponse)runModal
{
    NSUInteger i;
    self.window = [NSWindow new];
    last_alert_window = self.window;

    if (!buttons) {
        [self addButtonWithTitle:@"OK"];
    }
    for (i = 0; i < [buttons count]; ++i) {
        if ([[[buttons objectAtIndex:i] title] isEqualToString:fake_clicked_button]) {
            return NSAlertFirstButtonReturn + i;
        }
    }
    FakeFoundation_Raise("NotFaked", "there is no such button in the alert");
}

@end

@implementation NSMenuItem

- (instancetype)initWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)key
{
    self = [super init];
    self.title = title;
    self.action = action;
    self.enabled = YES;
    return self;
}

/* The title isn't nil, but an empty string */
+ (NSMenuItem *)separatorItem
{
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"" action:NULL keyEquivalent:@""];

    item->_separatorItem = YES;
    item.enabled = NO;
    return item;
}

@end

@implementation NSMenu

- (instancetype)init
{
    self = [super init];
    self.autoenablesItems = YES;
    return self;
}

- (void)insertItem:(NSMenuItem *)item atIndex:(NSInteger)index
{
    NSInteger i;

    if (index < 0 || index > num_items || num_items == (NSInteger)(sizeof(items) / sizeof(items[0]))) {
        FakeFoundation_Raise("NSInvalidArgumentException", "-[NSMenu insertItem:atIndex:]");
    }
    for (i = num_items; i > index; --i) {
        items[i] = items[i - 1];
    }
    items[index] = item;
    ++num_items;
}

- (void)removeItem:(NSMenuItem *)item
{
    NSInteger i;

    for (i = 0; i < num_items && items[i] != item; ++i) {
    }
    if (i == num_items) {
        FakeFoundation_Raise("NSInternalInconsistencyException", "-[NSMenu removeItem:]");
    }
    for (--num_items; i < num_items; ++i) {
        items[i] = items[i + 1];
    }
    items[num_items] = nil;
}

- (NSMenuItem *)itemAtIndex:(NSInteger)index
{
    if (index < 0 || index >= num_items) {
        FakeFoundation_Raise("NSInvalidArgumentException", "-[NSMenu itemAtIndex:]");
    }
    return items[index];
}

- (void)setSubmenu:(NSMenu *)menu forItem:(NSMenuItem *)item
{
    item.submenu = menu;
}

@end

@implementation NSStatusBarButton

@end

@implementation NSStatusItem

- (instancetype)init
{
    self = [super init];
    _button = [[NSStatusBarButton alloc] init];
    self.visible = YES;
    return self;
}

@end

@implementation NSStatusBar

+ (NSStatusBar *)systemStatusBar
{
    static NSStatusBar *bar;

    if (!bar) {
        bar = [[NSStatusBar alloc] init];
    }
    return bar;
}

- (NSStatusItem *)statusItemWithLength:(CGFloat)length
{
    return [[NSStatusItem alloc] init];
}

- (void)removeStatusItem:(NSStatusItem *)item
{
}

@end
