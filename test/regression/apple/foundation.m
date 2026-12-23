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

@implementation NSArray {
    @protected
    __strong id *objects;
    NSUInteger count;
}

+ (instancetype)array
{
    return [self new];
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

dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags)
{
    return nil;
}

dispatch_data_t dispatch_data_create(const void *data, size_t size, dispatch_queue_t queue, void (^destructor)(void))
{
    return [NSObject new];
}
