/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Foundation and libdispatch that SDL's Apple code needs for the
 * regression tests. They are implemented in foundation.m.
 */
#ifndef fake_Foundation_h_
#define fake_Foundation_h_

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define API_AVAILABLE(...)
#define NS_RETURNS_INNER_POINTER __attribute__((objc_returns_inner_pointer))
#define NS_RETURNS_RETAINED      __attribute__((ns_returns_retained))

typedef bool BOOL;
#define YES __objc_yes
#define NO  __objc_no
#define nil NULL

typedef long NSInteger;
typedef unsigned long NSUInteger;

typedef struct
{
    NSUInteger location;
    NSUInteger length;
} NSRange;

static inline NSRange NSMakeRange(NSUInteger location, NSUInteger length)
{
    NSRange range = { location, length };
    return range;
}

extern const char *sel_getName(SEL selector);

typedef struct
{
    unsigned long state;
    id __unsafe_unretained *itemsPtr;
    unsigned long *mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;

@protocol NSObject
- (BOOL)isEqual:(id)object;
- (BOOL)isKindOfClass:(Class)c;
- (BOOL)respondsToSelector:(SEL)selector;
@end

__attribute__((objc_root_class))
@interface NSObject <NSObject> {
    Class isa;
}
+ (instancetype)alloc;
+ (instancetype)new;
+ (Class)class;
- (instancetype)init;
- (Class)class;
@end

enum
{
    NSUTF8StringEncoding = 4
};
typedef NSUInteger NSStringEncoding;

@interface NSString : NSObject
+ (NSStringEncoding)defaultCStringEncoding;
+ (instancetype)stringWithUTF8String:(const char *)string;
- (instancetype)initWithBytes:(const void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding;
- (const char *)UTF8String NS_RETURNS_INNER_POINTER;
- (const char *)cStringUsingEncoding:(NSStringEncoding)encoding NS_RETURNS_INNER_POINTER;
- (BOOL)isEqualToString:(NSString *)string;
@end

/* What @"" is */
@interface NSConstantString : NSString
@end

@interface NSError : NSObject
@property(readonly) NSString *description;
@end

@interface NSArray<__covariant ObjectType> : NSObject
+ (instancetype)array;
- (NSUInteger)count;
- (ObjectType)objectAtIndex:(NSUInteger)i;
- (ObjectType)objectAtIndexedSubscript:(NSUInteger)i;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained[])buffer count:(NSUInteger)length;
@end

@interface NSMutableArray<ObjectType> : NSArray <ObjectType>
- (void)addObject:(ObjectType)object;
- (void)removeObject:(ObjectType)object;
@end

/* libdispatch */
typedef NSObject *dispatch_queue_t;
typedef NSObject *dispatch_data_t;
#define DISPATCH_DATA_DESTRUCTOR_DEFAULT NULL
extern dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags);
extern dispatch_data_t dispatch_data_create(const void *data, size_t size, dispatch_queue_t queue, void (^destructor)(void));

#endif /* fake_Foundation_h_ */
