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

@implementation NSImage

@end

@implementation NSEvent

+ (id)addLocalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(NSEvent *(^)(NSEvent *event))handler
{
    return [[NSObject alloc] init];
}

+ (void)removeMonitor:(id)monitor
{
}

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

@implementation NSView

@end

@implementation NSButton

- (NSInteger)sendActionOn:(NSEventMask)mask
{
    return 0;
}

@end

@implementation NSWindow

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
