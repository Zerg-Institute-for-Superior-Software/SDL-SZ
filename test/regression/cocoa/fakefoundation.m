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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *FakeObjC_CreateInstance(Class cls);
extern bool FakeObjC_IsKindOfClass(id object, Class cls);
extern bool FakeObjC_RespondsToSelector(id object, SEL selector);
extern void FakeObjC_SendMessage(id receiver, SEL selector, id argument);
extern void *objc_autorelease(void *object);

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

/* This doesn't look for overlong sequences */
static bool is_utf8(const unsigned char *bytes, NSUInteger length)
{
    NSUInteger i = 0;

    while (i < length) {
        const unsigned char c = bytes[i++];
        int more;

        if (c < 0x80) {
            more = 0;
        } else if (c >= 0xc2 && c < 0xe0) {
            more = 1;
        } else if (c >= 0xe0 && c < 0xf0) {
            more = 2;
        } else if (c >= 0xf0 && c < 0xf5) {
            more = 3;
        } else {
            return false;
        }
        for (; more > 0; --more, ++i) {
            if (i == length || (bytes[i] & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

- (instancetype)initWithBytes:(const void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding
{
    self = [super init];
    if (encoding != NSUTF8StringEncoding || !is_utf8((const unsigned char *)bytes, length)) {
        return nil;
    }
    text = strndup((const char *)bytes, length);
    return self;
}

/* In UTF-16 */
- (NSUInteger)length
{
    const char *c;
    NSUInteger length = 0;

    for (c = [self UTF8String]; *c; ++c) {
        if ((*c & 0xc0) != 0x80) {
            length += ((unsigned char)*c >= 0xf0) ? 2 : 1;
        }
    }
    return length;
}

- (NSUInteger)lengthOfBytesUsingEncoding:(NSStringEncoding)encoding
{
    if (encoding == NSUTF8StringEncoding) {
        return strlen([self UTF8String]);
    }
    if (encoding == NSUTF32StringEncoding) {
        const unsigned char *c = (const unsigned char *)[self UTF8String];
        NSUInteger codepoints = 0;
        for (; *c; ++c) {
            if ((*c & 0xc0) != 0x80) {
                ++codepoints;
            }
        }
        return codepoints * 4;
    }
    FakeFoundation_Raise("NotFaked", "only UTF-8 and UTF-32 are supported");
}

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

static size_t utf8_byte_offset_for_utf16_index(const char *s, NSUInteger utf16_idx, unichar *out_unit)
{
    const unsigned char *p = (const unsigned char *)s;
    NSUInteger cur = 0;

    while (*p) {
        uint32_t cp = 0;
        size_t adv = 1;
        if (*p < 0x80) {
            cp = *p;
            adv = 1;
        } else if ((*p & 0xe0) == 0xc0 && p[1]) {
            cp = ((uint32_t)(*p & 0x1f) << 6) | (p[1] & 0x3f);
            adv = 2;
        } else if ((*p & 0xf0) == 0xe0 && p[1] && p[2]) {
            cp = ((uint32_t)(*p & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
            adv = 3;
        } else if ((*p & 0xf8) == 0xf0 && p[1] && p[2] && p[3]) {
            cp = ((uint32_t)(*p & 0x07) << 18) | ((uint32_t)(p[1] & 0x3f) << 12) | ((uint32_t)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
            adv = 4;
        } else {
            cp = *p;
            adv = 1;
        }

        if (cp <= 0xFFFF) {
            if (cur == utf16_idx) {
                if (out_unit) {
                    *out_unit = (unichar)cp;
                }
                return (size_t)((const char *)p - s);
            }
            cur += 1;
        } else {
            uint32_t v = cp - 0x10000;
            if (cur == utf16_idx) {
                if (out_unit) {
                    *out_unit = (unichar)(0xD800 + (v >> 10));
                }
                return (size_t)((const char *)p - s);
            }
            if (cur + 1 == utf16_idx) {
                if (out_unit) {
                    *out_unit = (unichar)(0xDC00 + (v & 0x3FF));
                }
                return (size_t)((const char *)p - s);
            }
            cur += 2;
        }
        p += adv;
    }
    if (out_unit) {
        *out_unit = 0;
    }
    return (size_t)((const char *)p - s);
}

- (unichar)characterAtIndex:(NSUInteger)index
{
    unichar ch = 0;
    if (index >= [self length]) {
        FakeFoundation_Raise("NSRangeException", "characterAtIndex: out of bounds");
    }
    utf8_byte_offset_for_utf16_index([self UTF8String], index, &ch);
    return ch;
}

- (NSString *)substringFromIndex:(NSUInteger)from
{
    const NSUInteger len = [self length];
    if (from > len) {
        FakeFoundation_Raise("NSRangeException", "substringFromIndex: out of bounds");
    }
    return [self substringWithRange:NSMakeRange(from, len - from)];
}

- (NSString *)substringToIndex:(NSUInteger)to
{
    if (to > [self length]) {
        FakeFoundation_Raise("NSRangeException", "substringToIndex: out of bounds");
    }
    return [self substringWithRange:NSMakeRange(0, to)];
}

- (NSString *)substringWithRange:(NSRange)range
{
    const NSUInteger len = [self length];
    const char *s = [self UTF8String];
    size_t start_off, end_off;

    if (range.location > len || range.length > len - range.location) {
        FakeFoundation_Raise("NSRangeException", "substringWithRange: out of bounds");
    }
    start_off = utf8_byte_offset_for_utf16_index(s, range.location, NULL);
    end_off = utf8_byte_offset_for_utf16_index(s, range.location + range.length, NULL);
    return [[NSString alloc] initWithBytes:s + start_off length:end_off - start_off encoding:NSUTF8StringEncoding];
}

- (NSRange)rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)index
{
    const NSUInteger len = [self length];
    unichar ch;
    if (index >= len) {
        FakeFoundation_Raise("NSRangeException", "rangeOfComposedCharacterSequenceAtIndex: out of bounds");
    }
    ch = [self characterAtIndex:index];
    if (ch >= 0xDC00 && ch <= 0xDFFF && index > 0) {
        unichar prev = [self characterAtIndex:index - 1];
        if (prev >= 0xD800 && prev <= 0xDBFF) {
            return NSMakeRange(index - 1, 2);
        }
    }
    if (ch >= 0xD800 && ch <= 0xDBFF && index + 1 < len) {
        unichar next = [self characterAtIndex:index + 1];
        if (next >= 0xDC00 && next <= 0xDFFF) {
            return NSMakeRange(index, 2);
        }
    }
    return NSMakeRange(index, 1);
}

- (NSString *)stringByPaddingToLength:(NSUInteger)newLength withString:(NSString *)padString startingAtIndex:(NSUInteger)padIndex
{
    NSMutableString *out = [NSMutableString string];
    const char *base = [self UTF8String];
    const char *pad = [padString UTF8String];
    size_t pad_len = strlen(pad);
    [out appendString:[NSString stringWithUTF8String:base]];
    while ([out length] < newLength && pad_len > 0) {
        char ch[2] = { pad[padIndex % pad_len], '\0' };
        [out appendString:[NSString stringWithUTF8String:ch]];
        padIndex++;
    }
    if ([out length] > newLength) {
        return [out substringToIndex:newLength];
    }
    return out;
}

- (id)copy
{
    return [NSString stringWithUTF8String:[self UTF8String]];
}

@end

@implementation NSMutableString

+ (instancetype)string
{
    return [self stringWithUTF8String:""];
}

- (void)appendFormat:(NSString *)format, ...
{
    const char *c;
    va_list ap;

    va_start(ap, format);
    for (c = [format UTF8String]; *c; ++c) {
        char character[2] = { *c, '\0' };
        const char *add = character;
        char *joined;

        if (*c == '%') {
            if (*++c != '@') {
                FakeFoundation_Raise("NotFaked", "only %@ is supported");
            }
            add = [va_arg(ap, id) UTF8String];
        }
        if (asprintf(&joined, "%s%s", text ? text : "", add) < 0) {
            abort();
        }
        free(text);
        text = joined;
    }
    va_end(ap);
}

- (void)appendString:(NSString *)aString
{
    const char *add = aString ? [aString UTF8String] : "";
    char *joined;
    if (asprintf(&joined, "%s%s", text ? text : "", add) < 0) {
        abort();
    }
    free(text);
    text = joined;
}

- (void)setString:(NSString *)aString
{
    char *dup = strdup(aString ? [aString UTF8String] : "");
    if (!dup) {
        abort();
    }
    free(text);
    text = dup;
}

- (void)deleteCharactersInRange:(NSRange)range
{
    [self replaceCharactersInRange:range withString:@""];
}

- (void)replaceCharactersInRange:(NSRange)range withString:(NSString *)aString
{
    const NSUInteger len = [self length];
    const char *s = [self UTF8String];
    const char *rep = aString ? [aString UTF8String] : "";
    size_t start_off, end_off, tail_len, rep_len;
    char *buf;

    if (range.location > len || range.length > len - range.location) {
        FakeFoundation_Raise("NSRangeException", "replaceCharactersInRange: out of bounds");
    }
    start_off = utf8_byte_offset_for_utf16_index(s, range.location, NULL);
    end_off = utf8_byte_offset_for_utf16_index(s, range.location + range.length, NULL);
    tail_len = strlen(s + end_off);
    rep_len = strlen(rep);
    buf = (char *)malloc(start_off + rep_len + tail_len + 1);
    if (!buf) {
        abort();
    }
    memcpy(buf, s, start_off);
    memcpy(buf + start_off, rep, rep_len);
    memcpy(buf + start_off + rep_len, s + end_off, tail_len + 1);
    free(text);
    text = buf;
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

@implementation NSAttributedString

- (instancetype)initWithString:(NSString *)s
{
    self = [super init];
    str = [s copy];
    return self;
}

- (NSString *)string
{
    return str ? str : @"";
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

+ (instancetype)array
{
    return [self arrayWithObjects:NULL count:0];
}

+ (instancetype)arrayWithObject:(id)object
{
    return [self arrayWithObjects:&object count:1];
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

@implementation NSMutableArray

- (void)addObject:(id)object
{
    void *memory = realloc((void *)items, (num_items + 1) * sizeof(*items));

    if (!memory) {
        abort();
    }
    if (!object) {
        FakeFoundation_Raise("NSInvalidArgumentException", "*** -[NSMutableArray addObject:]: object cannot be nil");
    }
    items = (__strong id *)memory;
    memset((void *)&items[num_items], 0, sizeof(*items));
    items[num_items++] = object;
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

@implementation NSException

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

@implementation NSNumber

+ (NSNumber *)numberWithBool:(BOOL)value
{
    NSNumber *number = [[self alloc] init];

    number->number = value;
    return number;
}

@end

@implementation NSData

+ (instancetype)dataWithBytes:(const void *)bytes length:(NSUInteger)length
{
    NSData *data = [[self alloc] init];

    data->bytes = malloc(length + 1);
    if (!data->bytes) {
        abort();
    }
    memcpy(data->bytes, bytes, length);
    data->num_bytes = length;
    return data;
}

- (void)dealloc
{
    free(bytes);
}

- (NSUInteger)length
{
    return num_bytes;
}

- (void)getBytes:(void *)buffer length:(NSUInteger)length
{
    memcpy(buffer, bytes, length < num_bytes ? length : num_bytes);
}

@end

@implementation NSURL

+ (instancetype)URLWithString:(NSString *)string
{
    NSURL *url = [[self alloc] init];

    url->string = string;
    return url;
}

- (NSString *)absoluteString
{
    return string;
}

- (NSURL *)filePathURL
{
    return self;
}

- (BOOL)isFileURL
{
    return strncmp([string UTF8String], "file:", 5) == 0;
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

@implementation NSNotification

@end

@implementation NSNotificationCenter

+ (NSNotificationCenter *)defaultCenter
{
    static NSNotificationCenter *center;

    if (!center) {
        center = [[NSNotificationCenter alloc] init];
        center->names = [NSMutableArray new];
        center->observers = [NSMutableArray new];
    }
    return center;
}

- (void)addObserver:(id)observer selector:(SEL)selector name:(NSString *)name object:(id)object
{
    if ([names count] == sizeof(selectors) / sizeof(selectors[0])) {
        FakeFoundation_Raise("NotFaked", "too many observers");
    }
    selectors[[names count]] = selector;
    [names addObject:name];
    [observers addObject:observer];
}

- (void)removeObserver:(id)observer name:(NSString *)name object:(id)object
{
    NSUInteger i;

    for (i = 0; i < [names count]; ++i) {
        if ([observers objectAtIndex:i] == observer && [[names objectAtIndex:i] isEqualToString:name]) {
            selectors[i] = NULL;
        }
    }
}

- (void)postNotificationName:(NSString *)name object:(id)object
{
    NSNotification *notification = [[NSNotification alloc] init];
    NSUInteger i;

    notification.name = name;
    notification.object = object;
    for (i = 0; i < [names count]; ++i) {
        if (selectors[i] && [[names objectAtIndex:i] isEqualToString:name]) {
            FakeObjC_SendMessage([observers objectAtIndex:i], selectors[i], notification);
        }
    }
}

@end

@implementation NSDate

+ (NSDate *)distantFuture
{
    return [[NSDate alloc] init];
}

+ (NSDate *)distantPast
{
    return [[NSDate alloc] init];
}

@end

NSString *const NSDefaultRunLoopMode = @"kCFRunLoopDefaultMode";
NSString *const NSRunLoopCommonModes = @"kCFRunLoopCommonModes";

@implementation NSRunLoop

static void (^fake_event)(void);

+ (void)setFakeEvent:(void (^)(void))event
{
    fake_event = event;
}

+ (NSRunLoop *)currentRunLoop
{
    return [[NSRunLoop alloc] init];
}

- (BOOL)runMode:(NSString *)mode beforeDate:(NSDate *)date
{
    if (!fake_event) {
        FakeFoundation_Raise("NotFaked", "there are no events to wait for");
    }
    fake_event();
    return YES;
}

@end

@implementation NSProcessInfo

+ (NSProcessInfo *)processInfo
{
    static NSProcessInfo *info;
    if (!info) {
        info = [[NSProcessInfo alloc] init];
    }
    return info;
}

- (NSTimeInterval)systemUptime
{
    return 1.0;
}

@end

@implementation NSThread

+ (BOOL)isMainThread
{
    return YES;
}

@end

CFTypeRef CFRetain(CFTypeRef object)
{
    return (__bridge_retained CFTypeRef)(__bridge id)object;
}

void CFRelease(CFTypeRef object)
{
    if (!object) {
        FakeFoundation_Raise("crash", "CFRelease() was called with NULL");
    }
    (void)(__bridge_transfer id)object;
}

CFTypeRef CFAutorelease(CFTypeRef object)
{
    if (!object) {
        FakeFoundation_Raise("crash", "CFAutorelease() was called with NULL");
    }
    return objc_autorelease((void *)object);
}

CFStringRef CFStringCreateWithCString(void *allocator, const char *string, CFStringEncoding encoding)
{
    return (__bridge_retained CFStringRef)[NSString stringWithUTF8String:string];
}

CFComparisonResult CFStringCompare(CFStringRef a, CFStringRef b, int options)
{
    return (CFComparisonResult)strcmp([(__bridge NSString *)a UTF8String], [(__bridge NSString *)b UTF8String]);
}
