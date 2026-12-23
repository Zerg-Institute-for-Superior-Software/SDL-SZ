/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#include "fakefoundation.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *FakeObjC_CreateInstance(Class cls);
extern bool FakeObjC_IsKindOfClass(id object, Class cls);
extern bool FakeObjC_RespondsToSelector(id object, SEL selector);

void FakeFoundation_Raise(const char *exception, const char *reason)
{
    printf("Terminating app due to uncaught exception '%s', reason: '%s'\n", exception, reason);
    fflush(stdout);
    abort();
}

@implementation NSObject

+ (instancetype)alloc
{
    return (__bridge_transfer id)FakeObjC_CreateInstance(self);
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
    /* The runtime releases the instance variables and frees the memory after this */
}

- (BOOL)isKindOfClass:(Class)cls
{
    return FakeObjC_IsKindOfClass(self, cls);
}

- (BOOL)respondsToSelector:(SEL)selector
{
    return FakeObjC_RespondsToSelector(self, selector);
}

- (BOOL)isEqual:(id)object
{
    return self == object;
}

+ (void)cancelPreviousPerformRequestsWithTarget:(id)target selector:(SEL)selector object:(id)argument
{
}

@end

@implementation NSString

+ (instancetype)stringWithUTF8String:(const char *)string
{
    NSString *result;

    if (!string) {
        FakeFoundation_Raise("NSInvalidArgumentException", "*** +[NSString stringWithUTF8String:]: NULL cString");
    }
    result = [[self alloc] init];
    result->text = strdup(string);
    return result;
}

- (void)dealloc
{
    free(text);
}

- (const char *)UTF8String
{
    return text ? text : "";
}

- (const char *)fileSystemRepresentation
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

- (id)copy
{
    return self;
}

@end

@implementation NSConstantString

/* The compiler creates these objects */
struct ConstantString
{
    void *isa;
    const char *text;
    unsigned int length;
};

- (const char *)UTF8String
{
    return ((__bridge const struct ConstantString *)self)->text;
}

@end

@implementation NSArray

+ (instancetype)arrayWithObjects:(const id *)objects count:(NSUInteger)count
{
    NSArray *array = [[self alloc] init];
    NSUInteger i;

    array->items = (__strong id *)calloc(count + 1, sizeof(*array->items));
    if (!array->items) {
        abort();
    }
    for (i = 0; i < count; ++i) {
        if (!objects[i]) {
            FakeFoundation_Raise("NSInvalidArgumentException", "attempt to insert nil object into an array");
        }
        array->items[i] = objects[i];
    }
    array->num_items = count;
    return array;
}

- (void)dealloc
{
    NSUInteger i;

    for (i = 0; i < num_items; ++i) {
        items[i] = nil;
    }
    free(items);
}

- (NSUInteger)count
{
    return num_items;
}

- (id)objectAtIndex:(NSUInteger)index
{
    if (index >= num_items) {
        FakeFoundation_Raise("NSRangeException", "index beyond bounds");
    }
    return items[index];
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained *)buffer count:(NSUInteger)count
{
    if (state->state) {
        return 0;
    }
    state->state = 1;
    state->itemsPtr = (id __unsafe_unretained *)(void *)items;
    state->mutationsPtr = &num_items;
    return num_items;
}

@end

@implementation NSDictionary

+ (instancetype)dictionaryWithObjects:(const id *)objects forKeys:(const id<NSCopying> *)keys count:(NSUInteger)count
{
    NSDictionary *dictionary = [[self alloc] init];

    dictionary->keys = [NSArray arrayWithObjects:keys count:count];
    dictionary->values = [NSArray arrayWithObjects:objects count:count];
    return dictionary;
}

- (id)objectForKey:(id)key
{
    NSUInteger i;

    for (i = 0; i < [keys count]; ++i) {
        if ([[keys objectAtIndex:i] isEqual:key]) {
            return [values objectAtIndex:i];
        }
    }
    return nil;
}

@end

@implementation NSValue

+ (NSValue *)valueWithPointer:(const void *)pointer
{
    NSValue *value = [[self alloc] init];

    value->pointer = pointer;
    return value;
}

- (void *)pointerValue
{
    return (void *)pointer;
}

@end

@implementation NSBundle

+ (NSBundle *)mainBundle
{
    static NSBundle *bundle;

    if (!bundle) {
        bundle = [[NSBundle alloc] init];
    }
    return bundle;
}

@end

@implementation NSProcessInfo

@end
