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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
@end

@implementation NSNotificationCenter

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
