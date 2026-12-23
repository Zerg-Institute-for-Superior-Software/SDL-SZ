/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of QuartzCore and CoreGraphics that SDL's GPU driver needs, see fake_metal.m */
#ifndef fake_CoreAnimation_h_
#define fake_CoreAnimation_h_

#include <Metal/Metal.h>

typedef double CGFloat;

typedef struct
{
    CGFloat width;
    CGFloat height;
} CGSize;

typedef const struct __CFString *CFStringRef;
typedef struct CGColorSpace *CGColorSpaceRef;
extern CFStringRef kCGColorSpaceSRGB;
extern CFStringRef kCGColorSpaceExtendedLinearSRGB;
extern CFStringRef kCGColorSpaceITUR_2100_PQ;
extern CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef name);
extern void CGColorSpaceRelease(CGColorSpaceRef space);

@protocol CAMetalDrawable <MTLDrawable>
@property(nonatomic, readonly) id<MTLTexture> texture;
@end

@interface CAMetalLayer : NSObject
@property(nonatomic, strong) id<MTLDevice> device;
@property(nonatomic) MTLPixelFormat pixelFormat;
@property(nonatomic) CGSize drawableSize;
@property(nonatomic) CGColorSpaceRef colorspace;
@property(nonatomic) BOOL framebufferOnly;
@property(nonatomic) BOOL displaySyncEnabled;
@property(nonatomic) BOOL wantsExtendedDynamicRangeContent;
@property(nonatomic) BOOL presentsWithTransaction;
- (id<CAMetalDrawable>)nextDrawable;
@end

#endif /* fake_CoreAnimation_h_ */
