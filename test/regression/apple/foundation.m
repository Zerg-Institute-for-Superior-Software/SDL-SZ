/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See include/Foundation/Foundation.h */
#include <Foundation/Foundation.h>

#include "objc_runtime.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

@implementation NSObject

+ (instancetype)alloc
{
    return (__bridge_transfer id)FakeObjC_Alloc((__bridge void *)self);
}

+ (instancetype)new
{
    return [[self alloc] init];
}

+ (Class)class
{
    return self;
}

- (instancetype)init
{
    return self;
}

- (void)dealloc
{
    FakeObjC_Dealloc((__bridge void *)self);
}

- (Class)class
{
    return (__bridge Class)FakeObjC_GetClass((__bridge void *)self);
}

- (BOOL)isEqual:(id)object
{
    return self == object;
}

- (BOOL)isKindOfClass:(Class)c
{
    return FakeObjC_IsKindOf((__bridge void *)self, (__bridge void *)c);
}

- (BOOL)respondsToSelector:(SEL)selector
{
    return FakeObjC_RespondsTo((__bridge void *)self, sel_getName(selector));
}

@end

@implementation NSString {
    char *utf8;
}

+ (NSStringEncoding)defaultCStringEncoding
{
    return NSUTF8StringEncoding;
}

+ (instancetype)stringWithUTF8String:(const char *)string
{
    return [[self alloc] initWithBytes:string length:strlen(string) encoding:NSUTF8StringEncoding];
}

+ (instancetype)stringWithFormat:(NSString *)format, ...
{
    return [self stringWithUTF8String:[format UTF8String]];
}

- (instancetype)initWithBytes:(const void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding
{
    utf8 = (char *)calloc(1, length + 1);
    memcpy(utf8, bytes, length);
    return self;
}

- (void)dealloc
{
    free(utf8);
}

- (const char *)UTF8String
{
    return utf8;
}

- (const char *)cStringUsingEncoding:(NSStringEncoding)encoding
{
    return [self UTF8String];
}

- (BOOL)isEqualToString:(NSString *)string
{
    return string && strcmp([self UTF8String], [string UTF8String]) == 0;
}

- (BOOL)isEqual:(id)object
{
    return [object isKindOfClass:[NSString class]] && [self isEqualToString:object];
}

- (BOOL)hasPrefix:(NSString *)string
{
    return strncmp([self UTF8String], [string UTF8String], strlen([string UTF8String])) == 0;
}

- (BOOL)containsString:(NSString *)string
{
    return strstr([self UTF8String], [string UTF8String]) != NULL;
}

- (NSComparisonResult)caseInsensitiveCompare:(NSString *)string
{
    const int result = strcasecmp([self UTF8String], [string UTF8String]);
    return (result < 0) ? NSOrderedAscending : (result > 0) ? NSOrderedDescending : NSOrderedSame;
}

- (BOOL)getCString:(char *)buffer maxLength:(NSUInteger)size encoding:(NSStringEncoding)encoding
{
    const size_t length = strlen([self UTF8String]) + 1;

    if (length > size) {
        return NO;
    }
    memcpy(buffer, [self UTF8String], length);
    return YES;
}

@end

@implementation NSConstantString

- (const char *)UTF8String
{
    /* This is how the compiler stores them */
    const struct
    {
        void *isa;
        const char *utf8;
        unsigned int length;
    } *constant = (__bridge const void *)self;

    return constant->utf8;
}

@end

@implementation NSError

- (NSString *)description
{
    return @"fake error";
}

- (NSString *)localizedDescription
{
    return @"fake error";
}

@end

@implementation NSNumber

+ (instancetype)numberWithInt:(int)value
{
    NSNumber *number = [self new];
    number->_intValue = value;
    return number;
}

- (BOOL)isEqual:(id)object
{
    return [object isKindOfClass:[NSNumber class]] && [(NSNumber *)object intValue] == _intValue;
}

@end

@implementation NSData

+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length
{
    NSData *data = [self new];

    if (length > 0) {
        void *copy = malloc(length);

        if (!copy) {
            abort();
        }
        memcpy(copy, bytes, length);
        data->_bytes = copy;
        data->_length = length;
    }
    return data;
}

- (void)dealloc
{
    free((void *)_bytes);
}

@end

@implementation NSUUID

- (instancetype)init
{
    static int count;
    char text[64];

    snprintf(text, sizeof(text), "00000000-0000-4000-8000-%012d", ++count);
    _UUIDString = [NSString stringWithUTF8String:text];
    return self;
}

@end

@implementation NSPredicate {
    @public
    BOOL (^function)(id object, NSDictionary *bindings);
}

+ (NSPredicate *)predicateWithBlock:(BOOL (^)(id object, NSDictionary *bindings))block
{
    NSPredicate *predicate = [self new];
    predicate->function = block;
    return predicate;
}

@end

@implementation NSArray {
    @protected
    __strong id *objects;
    NSUInteger count;
}

+ (instancetype)array
{
    return [self new];
}

+ (instancetype)arrayWithObjects:(const id[])list count:(NSUInteger)n
{
    NSMutableArray *array = [NSMutableArray new];
    NSUInteger i;

    for (i = 0; i < n; ++i) {
        [array addObject:list[i]];
    }
    return (id)array;
}

+ (instancetype)arrayWithObject:(id)object
{
    return [self arrayWithObjects:&object count:1];
}

+ (instancetype)arrayWithObjects:(id)first, ...
{
    NSMutableArray *array = [NSMutableArray new];
    id object = first;
    va_list args;

    va_start(args, first);
    while (object) {
        [array addObject:object];
        object = va_arg(args, id);
    }
    va_end(args);
    return (id)array;
}

+ (instancetype)arrayWithArray:(NSArray *)array
{
    return [array copy] ?: (id)[NSMutableArray new];
}

- (instancetype)copy
{
    NSMutableArray *array = [NSMutableArray new];

    for (id object in self) {
        [array addObject:object];
    }
    return (id)array;
}

- (void)dealloc
{
    NSUInteger i;

    for (i = 0; i < count; ++i) {
        objects[i] = nil;
    }
    free(objects);
}

- (NSUInteger)count
{
    return count;
}

- (id)objectAtIndex:(NSUInteger)i
{
    if (i >= count) {
        abort();
    }
    return objects[i];
}

- (id)objectAtIndexedSubscript:(NSUInteger)i
{
    return [self objectAtIndex:i];
}

- (NSUInteger)indexOfObject:(id)object
{
    NSUInteger i;

    for (i = 0; i < count; ++i) {
        if ([objects[i] isEqual:object]) {
            return i;
        }
    }
    return NSNotFound;
}

- (BOOL)containsObject:(id)object
{
    return [self indexOfObject:object] != NSNotFound;
}

- (NSArray *)sortedArrayUsingSelector:(SEL)selector
{
    NSArray *array = [self copy];
    NSUInteger i, j;

    if (strcmp(sel_getName(selector), "caseInsensitiveCompare:") != 0) {
        abort();
    }
    for (i = 1; i < count; ++i) {
        for (j = i; j > 0 && [array->objects[j] caseInsensitiveCompare:array->objects[j - 1]] == NSOrderedAscending; --j) {
            id object = array->objects[j];
            array->objects[j] = array->objects[j - 1];
            array->objects[j - 1] = object;
        }
    }
    return array;
}

- (NSArray *)filteredArrayUsingPredicate:(NSPredicate *)predicate
{
    NSMutableArray *array = [NSMutableArray new];

    for (id object in self) {
        if (predicate->function(object, nil)) {
            [array addObject:object];
        }
    }
    return array;
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained[])buffer count:(NSUInteger)length
{
    if (state->state) {
        return 0;
    }
    state->state = 1;
    state->itemsPtr = (id __unsafe_unretained *)(void *)objects;
    state->mutationsPtr = &state->extra[0];
    return count;
}

@end

@implementation NSMutableArray

- (void)addObject:(id)object
{
    objects = (__strong id *)realloc((void *)objects, (count + 1) * sizeof(*objects));
    memset((void *)&objects[count], 0, sizeof(*objects));
    objects[count++] = object;
}

- (void)removeObject:(id)object
{
    NSUInteger i, kept = 0;

    for (i = 0; i < count; ++i) {
        if (![objects[i] isEqual:object]) {
            objects[kept++] = objects[i];
        }
    }
    for (i = kept; i < count; ++i) {
        objects[i] = nil;
    }
    count = kept;
}

@end

@implementation NSDictionary {
    @protected
    NSMutableArray *keys;
    NSMutableArray *values;
}

- (instancetype)init
{
    keys = [NSMutableArray new];
    values = [NSMutableArray new];
    return self;
}

- (NSUInteger)count
{
    return [keys count];
}

- (NSArray *)allKeys
{
    return [keys copy];
}

- (id)objectForKeyedSubscript:(id)key
{
    return [self objectForKey:key];
}

- (id)objectForKey:(id)key
{
    NSUInteger i;

    for (i = 0; i < [keys count]; ++i) {
        if ([keys[i] isEqual:key]) {
            return values[i];
        }
    }
    return nil;
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained[])buffer count:(NSUInteger)length
{
    return [keys countByEnumeratingWithState:state objects:buffer count:length];
}

@end

@implementation NSMutableDictionary

- (void)setObject:(id)object forKey:(id)key
{
    [self removeObjectForKey:key];
    [keys addObject:key];
    [values addObject:object];
}

- (void)removeObjectForKey:(id)key
{
    NSMutableArray *new_keys = [NSMutableArray new];
    NSMutableArray *new_values = [NSMutableArray new];
    NSUInteger i;

    for (i = 0; i < [keys count]; ++i) {
        if (![keys[i] isEqual:key]) {
            [new_keys addObject:keys[i]];
            [new_values addObject:values[i]];
        }
    }
    keys = new_keys;
    values = new_values;
}

- (void)removeAllObjects
{
    keys = [NSMutableArray new];
    values = [NSMutableArray new];
}

@end

@implementation NSEnumerator {
    @public
    NSArray *objects;
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained[])buffer count:(NSUInteger)length
{
    return [objects countByEnumeratingWithState:state objects:buffer count:length];
}

@end

@implementation NSMapTable

- (instancetype)initWithKeyOptions:(NSMapTableOptions)key_options valueOptions:(NSMapTableOptions)value_options capacity:(NSUInteger)capacity
{
    return [self init];
}

- (NSEnumerator *)objectEnumerator
{
    NSEnumerator *enumerator = [NSEnumerator new];
    enumerator->objects = values;
    return enumerator;
}

@end

@implementation NSNotification

- (instancetype)initWithObject:(id)object
{
    _object = object;
    return self;
}

@end

@interface FakeObserver : NSObject
@property(nonatomic, strong) NSString *name;
@property(nonatomic, copy) void (^block)(NSNotification *notification);
@end

@implementation FakeObserver
@end

@implementation NSNotificationCenter {
    NSMutableArray<FakeObserver *> *observers;
}

- (instancetype)init
{
    observers = [NSMutableArray new];
    return self;
}

+ (NSNotificationCenter *)defaultCenter
{
    static NSNotificationCenter *center;

    if (!center) {
        center = [self new];
    }
    return center;
}

- (void)addObserver:(id)observer selector:(SEL)selector name:(NSString *)name object:(id)object
{
}

- (id)addObserverForName:(NSString *)name object:(id)object queue:(id)queue usingBlock:(void (^)(NSNotification *notification))block
{
    FakeObserver *observer = [FakeObserver new];
    observer.name = name;
    observer.block = block;
    [observers addObject:observer];
    return observer;
}

- (void)removeObserver:(id)observer name:(NSString *)name object:(id)object
{
    [observers removeObject:observer];
}

- (void)postNotificationName:(NSString *)name object:(id)object
{
    NSNotification *notification = [[NSNotification alloc] initWithObject:object];

    for (FakeObserver *observer in [observers copy]) {
        if ([observer.name isEqualToString:name]) {
            observer.block(notification);
        }
    }
}

@end

void NSLog(NSString *format, ...)
{
    printf("NSLog: %s\n", [format UTF8String]);
}

dispatch_queue_t dispatch_queue_create(const char *label, NSObject *attributes)
{
    return [NSObject new];
}

dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags)
{
    return nil;
}

dispatch_queue_t dispatch_get_main_queue(void)
{
    return nil;
}

void dispatch_set_target_queue(NSObject *object, dispatch_queue_t queue)
{
}

void dispatch_once(dispatch_once_t *token, void (^block)(void))
{
    if (!*token) {
        *token = 1;
        block();
    }
}

dispatch_time_t dispatch_time(dispatch_time_t when, int64_t nanoseconds)
{
    return when + nanoseconds;
}

void dispatch_after(dispatch_time_t when, dispatch_queue_t queue, void (^block)(void))
{
}

dispatch_data_t dispatch_data_create(const void *data, size_t size, dispatch_queue_t queue, void (^destructor)(void))
{
    return [NSObject new];
}
