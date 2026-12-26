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

#define nil  ((void *)0)
#define YES  ((BOOL)1)
#define NO   ((BOOL)0)

#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif

#define API_AVAILABLE(...)

typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef double NSTimeInterval;

typedef double CGFloat;

typedef struct CGPoint
{
    CGFloat x, y;
} CGPoint;

typedef struct CGSize
{
    CGFloat width, height;
} CGSize;

typedef struct CGRect
{
    CGPoint origin;
    CGSize size;
} CGRect;

typedef CGPoint NSPoint;
typedef CGSize NSSize;
typedef CGRect NSRect;

static inline NSPoint NSMakePoint(CGFloat x, CGFloat y)
{
    const NSPoint point = { x, y };
    return point;
}

static inline NSSize NSMakeSize(CGFloat w, CGFloat h)
{
    const NSSize size = { w, h };
    return size;
}

#define CGSizeMake NSMakeSize
#define CGRectMake NSMakeRect

static inline NSRect NSMakeRect(CGFloat x, CGFloat y, CGFloat w, CGFloat h)
{
    const NSRect rect = { { x, y }, { w, h } };
    return rect;
}

static inline CGFloat NSMinX(NSRect rect) { return rect.origin.x; }
static inline CGFloat NSMinY(NSRect rect) { return rect.origin.y; }
static inline CGFloat NSMidX(NSRect rect) { return rect.origin.x + rect.size.width / 2; }
static inline CGFloat NSMidY(NSRect rect) { return rect.origin.y + rect.size.height / 2; }
static inline CGFloat NSMaxX(NSRect rect) { return rect.origin.x + rect.size.width; }
static inline CGFloat NSMaxY(NSRect rect) { return rect.origin.y + rect.size.height; }

static inline BOOL NSPointInRect(NSPoint point, NSRect rect)
{
    return point.x >= NSMinX(rect) && point.x < NSMaxX(rect) && point.y >= NSMinY(rect) && point.y < NSMaxY(rect);
}

typedef struct
{
    NSUInteger location, length;
} NSRange;

typedef NSRange *NSRangePointer;

#define NSNotFound ((NSInteger)0x7fffffffffffffff)

static inline NSRange NSMakeRange(NSUInteger location, NSUInteger length)
{
    const NSRange range = { location, length };
    return range;
}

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
+ (void)cancelPreviousPerformRequestsWithTarget:(id)target selector:(SEL)selector object:(id)argument; /* Nothing is delayed here */
@end

@interface NSObject (NotFaked)
- (void)performSelector:(SEL)selector withObject:(id)argument afterDelay:(NSTimeInterval)delay;
@end

typedef NSUInteger NSStringEncoding;
typedef unsigned short unichar;
#define NSUTF8StringEncoding  4
#define NSUTF32StringEncoding 0x8c000100

@interface NSString : NSObject <NSCopying>
{
    char *text;
}
+ (instancetype)stringWithUTF8String:(const char *)string; /* Raises an exception for NULL */
- (instancetype)initWithBytes:(const void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding; /* Returns nil if this isn't valid */
- (NSUInteger)length;
- (NSUInteger)lengthOfBytesUsingEncoding:(NSStringEncoding)encoding;
- (const char *)UTF8String;
- (const char *)fileSystemRepresentation;
- (BOOL)isEqualToString:(NSString *)string;
- (unichar)characterAtIndex:(NSUInteger)index;
- (NSString *)substringFromIndex:(NSUInteger)from;
- (NSString *)substringToIndex:(NSUInteger)to;
- (NSString *)substringWithRange:(NSRange)range;
- (NSRange)rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)index;
- (NSString *)stringByPaddingToLength:(NSUInteger)newLength withString:(NSString *)padString startingAtIndex:(NSUInteger)padIndex;
- (id)copy;
@end

@interface NSString (NotFaked)
- (NSString *)stringByDeletingLastPathComponent;
@end

@interface NSConstantString : NSString
@end

@interface NSAttributedString : NSObject
{
    NSString *str;
}
- (instancetype)initWithString:(NSString *)str;
- (NSString *)string;
@end

@interface NSMutableString : NSString
+ (instancetype)string;
- (void)appendFormat:(NSString *)format, ...; /* This only knows %@ */
- (void)appendString:(NSString *)aString;
- (void)setString:(NSString *)aString;
- (void)deleteCharactersInRange:(NSRange)range;
- (void)replaceCharactersInRange:(NSRange)range withString:(NSString *)aString;
@end

@interface NSArray<ObjectType> : NSObject
{
    __strong id *items;
    NSUInteger num_items;
}
+ (instancetype)arrayWithObjects:(const id *)objects count:(NSUInteger)count;
- (NSUInteger)count;
- (ObjectType)objectAtIndex:(NSUInteger)index;
+ (instancetype)array;
+ (instancetype)arrayWithObject:(ObjectType)object;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained *)buffer count:(NSUInteger)count;
@end

@interface NSMutableArray<ObjectType> : NSArray<ObjectType>
- (void)addObject:(ObjectType)object;
@end

@interface NSDictionary<KeyType, ObjectType> : NSObject
{
    NSArray *keys;
    NSArray *values;
}
+ (instancetype)dictionaryWithObjects:(const id *)objects forKeys:(const id<NSCopying> *)keys count:(NSUInteger)count;
- (id)objectForKey:(id)key;
@end

@interface NSException : NSObject
@end

@interface NSException (NotFaked)
- (NSString *)reason;
@end

@interface NSValue : NSObject
{
    const void *pointer;
}
+ (NSValue *)valueWithPointer:(const void *)pointer;
- (void *)pointerValue;
@end

@interface NSNumber : NSValue
{
    BOOL number;
}
+ (NSNumber *)numberWithBool:(BOOL)value;
@end

@interface NSData : NSObject
{
    void *bytes;
    NSUInteger num_bytes;
}
+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length;
- (NSUInteger)length;
- (void)getBytes:(void *)buffer length:(NSUInteger)length;
@end

@interface NSURL : NSObject
{
    NSString *string;
}
+ (instancetype)URLWithString:(NSString *)string;
- (NSString *)absoluteString;
- (NSURL *)filePathURL;
- (BOOL)isFileURL;
@end

@interface NSBundle : NSObject
+ (NSBundle *)mainBundle;
@end

@interface NSBundle (NotFaked)
- (NSDictionary *)infoDictionary;
- (NSString *)bundlePath;
- (NSString *)resourcePath;
@end

@interface NSNotification : NSObject
@property(copy) NSString *name;
@property(strong) id object;
@end

/* This only supports observers that are classes */
@interface NSNotificationCenter : NSObject
{
    NSMutableArray *names;
    NSMutableArray *observers;
    SEL selectors[16];
}
+ (NSNotificationCenter *)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(NSString *)name object:(id)object;
- (void)removeObserver:(id)observer name:(NSString *)name object:(id)object;
- (void)postNotificationName:(NSString *)name object:(id)object;
@end

@interface NSDate : NSObject
+ (NSDate *)distantFuture;
+ (NSDate *)distantPast;
@end

extern NSString *const NSDefaultRunLoopMode;
extern NSString *const NSRunLoopCommonModes;

/* The only events are the calls of a block, which can be set here */
@interface NSRunLoop : NSObject
+ (void)setFakeEvent:(void (^)(void))event;
+ (NSRunLoop *)currentRunLoop;
- (BOOL)runMode:(NSString *)mode beforeDate:(NSDate *)date;
@end

@interface NSProcessInfo : NSObject
+ (NSProcessInfo *)processInfo;
- (NSTimeInterval)systemUptime;
@end

/* The runtime only works on one thread */
@interface NSThread : NSObject
+ (BOOL)isMainThread;
@end

typedef struct FakeQueue *dispatch_queue_t;
static inline dispatch_queue_t dispatch_get_main_queue(void) { return NULL; }
static inline void dispatch_sync(dispatch_queue_t queue, void (^block)(void)) { block(); }

@interface NSProcessInfo (NotFaked)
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

/* Core Foundation, its strings are NSString objects */

typedef const void *CFTypeRef;
typedef const struct __CFString *CFStringRef;
typedef struct __CFArray *CFMutableArrayRef;
typedef const struct __CFData *CFDataRef;
typedef const struct __CFURL *CFURLRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef enum
{
    kCFCompareEqualTo = 0
} CFComparisonResult;

#define kCFStringEncodingUTF8 0x08000100
#define CFSTR(string) ((__bridge CFStringRef)@"" string)

static inline CFTypeRef CFBridgingRetain(id object)
{
    return (__bridge_retained CFTypeRef)object;
}

static inline id CFBridgingRelease(CFTypeRef object)
{
    return (__bridge_transfer id)object;
}

extern CFTypeRef CFRetain(CFTypeRef object);
extern void CFRelease(CFTypeRef object); /* Ends the program for NULL */
extern CFTypeRef CFAutorelease(CFTypeRef object); /* Ends the program for NULL */
extern CFStringRef CFStringCreateWithCString(void *allocator, const char *string, CFStringEncoding encoding);
extern CFComparisonResult CFStringCompare(CFStringRef a, CFStringRef b, int options);
extern const unsigned char *CFDataGetBytePtr(CFDataRef data); /* A test that needs it defines it */

/* The number of objects of a class that were created and not deallocated */
extern int FakeObjC_CountObjects(const char *class_name);

/* Prints the exception and ends the program */
extern void FakeFoundation_Raise(const char *exception, const char *reason) __attribute__((noreturn));

#endif /* fakefoundation_h_ */
