/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Apple's Foundation framework that SDL's code needs in the tests.
 *
 * Methods in a category called NotFaked only have a declaration. They let SDL's code compile, and
 * the runtime stops the test if something calls them. */
#ifndef fakefoundation_h_
#define fakefoundation_h_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define nil  ((id)0)
#define YES  ((BOOL)1)
#define NO   ((BOOL)0)

typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;

@class NSString;

typedef struct
{
    unsigned long state;
    id __unsafe_unretained *itemsPtr;
    unsigned long *mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;

@protocol NSObject
- (BOOL)isKindOfClass:(Class)cls;
- (BOOL)respondsToSelector:(SEL)selector;
@end

@protocol NSCopying
@end

__attribute__((objc_root_class))
@interface NSObject <NSObject>
{
    Class isa;
    long references;
}
+ (instancetype)alloc;
+ (instancetype)new;
+ (Class)class;
- (instancetype)init;
- (void)dealloc;
- (BOOL)isEqual:(id)object;
@end

@interface NSString : NSObject <NSCopying>
{
    char *text;
}
+ (instancetype)stringWithUTF8String:(const char *)string; /* Raises an exception for NULL */
- (const char *)UTF8String;
- (const char *)fileSystemRepresentation;
- (BOOL)isEqualToString:(NSString *)string;
- (id)copy;
@end

@interface NSString (NotFaked)
- (NSString *)stringByDeletingLastPathComponent;
@end

@interface NSConstantString : NSString
@end

@interface NSArray : NSObject
{
@protected
    __strong id *items;
    NSUInteger num_items;
}
+ (instancetype)arrayWithObjects:(const id *)objects count:(NSUInteger)count;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained *)buffer count:(NSUInteger)count;
@end

@interface NSDictionary : NSObject
{
    NSArray *keys;
    NSArray *values;
}
+ (instancetype)dictionaryWithObjects:(const id *)objects forKeys:(const id<NSCopying> *)keys count:(NSUInteger)count;
- (id)objectForKey:(id)key;
@end

@interface NSBundle : NSObject
+ (NSBundle *)mainBundle;
@end

@interface NSBundle (NotFaked)
- (NSDictionary *)infoDictionary;
- (NSString *)bundlePath;
- (NSString *)resourcePath;
@end

@interface NSProcessInfo : NSObject
@end

@interface NSProcessInfo (NotFaked)
+ (NSProcessInfo *)processInfo;
- (NSString *)processName;
@end

typedef enum
{
    NSDocumentDirectory = 9,
    NSDesktopDirectory = 12,
    NSCachesDirectory = 13,
    NSApplicationSupportDirectory = 14,
    NSDownloadsDirectory = 15,
    NSMoviesDirectory = 17,
    NSMusicDirectory = 18,
    NSPicturesDirectory = 19,
    NSSharedPublicDirectory = 21
} NSSearchPathDirectory;

typedef enum
{
    NSUserDomainMask = 1
} NSSearchPathDomainMask;

/* A test that needs it defines it */
extern NSArray *NSSearchPathForDirectoriesInDomains(NSSearchPathDirectory directory, NSSearchPathDomainMask domainMask, BOOL expandTilde);

/* Prints the exception and ends the program */
extern void FakeFoundation_Raise(const char *exception, const char *reason) __attribute__((noreturn));

#endif /* fakefoundation_h_ */
