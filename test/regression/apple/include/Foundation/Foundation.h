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
#define NS_RELEASES_ARGUMENT     __attribute__((cf_consumed))

typedef bool BOOL;
#define YES   __objc_yes
#define NO    __objc_no
#define TRUE  1
#define FALSE 0
#define nil   NULL

#define MIN(a, b) ((a) < (b) ? (a) : (b))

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

@protocol NSFastEnumeration
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained[])buffer count:(NSUInteger)length;
@end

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
+ (instancetype)stringWithFormat:(NSString *)format, ...; /* this is only used for messages, and returns the format */
- (instancetype)initWithBytes:(const void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding;
- (const char *)UTF8String NS_RETURNS_INNER_POINTER;
- (const char *)cStringUsingEncoding:(NSStringEncoding)encoding NS_RETURNS_INNER_POINTER;
- (BOOL)isEqualToString:(NSString *)string;
- (BOOL)hasPrefix:(NSString *)string;
@end

/* What @"" is */
@interface NSConstantString : NSString
@end

@interface NSError : NSObject
@property(readonly) NSString *description;
@end

@interface NSNumber : NSObject
+ (instancetype)numberWithInt:(int)value;
@property(nonatomic, readonly) int intValue;
@end

@interface NSData : NSObject
+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length;
@property(nonatomic, readonly) NSUInteger length;
@property(nonatomic, readonly) const void *bytes NS_RETURNS_INNER_POINTER; /* NULL if there are none */
@end

@interface NSUUID : NSObject
@property(nonatomic, readonly) NSString *UUIDString;
@end

@interface NSArray<__covariant ObjectType> : NSObject <NSFastEnumeration>
+ (instancetype)array;
+ (instancetype)arrayWithObjects:(const ObjectType[])list count:(NSUInteger)n; /* what @[] calls */
- (NSUInteger)count;
- (ObjectType)objectAtIndex:(NSUInteger)i;
- (ObjectType)objectAtIndexedSubscript:(NSUInteger)i;
@end

@interface NSMutableArray<ObjectType> : NSArray <ObjectType>
- (void)addObject:(ObjectType)object;
- (void)removeObject:(ObjectType)object;
@end

@interface NSDictionary<KeyType, __covariant ObjectType> : NSObject <NSFastEnumeration>
- (NSUInteger)count;
- (ObjectType)objectForKey:(KeyType)key;
@end

@interface NSMutableDictionary<KeyType, ObjectType> : NSDictionary <KeyType, ObjectType>
- (void)setObject:(ObjectType)object forKey:(KeyType)key;
- (void)removeObjectForKey:(KeyType)key;
- (void)removeAllObjects;
@end

@interface NSEnumerator<ObjectType> : NSObject <NSFastEnumeration>
@end

/* This one keeps its keys */
typedef enum
{
    NSMapTableStrongMemory = 0,
    NSMapTableWeakMemory = 5
} NSMapTableOptions;

@interface NSMapTable<KeyType, ObjectType> : NSMutableDictionary <KeyType, ObjectType>
- (instancetype)initWithKeyOptions:(NSMapTableOptions)key_options valueOptions:(NSMapTableOptions)value_options capacity:(NSUInteger)capacity;
- (NSEnumerator<ObjectType> *)objectEnumerator;
@end

@interface NSNotification : NSObject
@end

/* Doesn't call the observers */
@interface NSNotificationCenter : NSObject
+ (NSNotificationCenter *)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(NSString *)name object:(id)object;
@end

/* Prints only the format */
extern void NSLog(NSString *format, ...);

/* CoreFoundation */
typedef const void *CFTypeRef;

static inline CFTypeRef CFBridgingRetain(id object)
{
    return (__bridge_retained CFTypeRef)object;
}

static inline id CFBridgingRelease(CFTypeRef NS_RELEASES_ARGUMENT object)
{
    return (__bridge_transfer id)object;
}

/* libdispatch, but nothing runs later or on another thread */
typedef NSObject *dispatch_queue_t;
typedef NSObject *dispatch_data_t;
typedef long dispatch_once_t;
typedef uint64_t dispatch_time_t;
#define DISPATCH_DATA_DESTRUCTOR_DEFAULT NULL
#define DISPATCH_QUEUE_SERIAL            NULL
#define DISPATCH_QUEUE_PRIORITY_HIGH     2
#define DISPATCH_TIME_NOW                0
#define NSEC_PER_SEC                     1000000000ull
extern dispatch_queue_t dispatch_queue_create(const char *label, NSObject *attributes) NS_RETURNS_RETAINED;
extern dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags);
extern dispatch_queue_t dispatch_get_main_queue(void);
extern void dispatch_set_target_queue(NSObject *object, dispatch_queue_t queue);
extern void dispatch_once(dispatch_once_t *token, void (^block)(void));
extern dispatch_time_t dispatch_time(dispatch_time_t when, int64_t nanoseconds);
extern void dispatch_after(dispatch_time_t when, dispatch_queue_t queue, void (^block)(void));
extern dispatch_data_t dispatch_data_create(const void *data, size_t size, dispatch_queue_t queue, void (^destructor)(void));

#endif /* fake_Foundation_h_ */
