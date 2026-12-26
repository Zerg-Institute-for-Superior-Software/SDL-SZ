/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef fake_CoreVideo_h_
#define fake_CoreVideo_h_

#include <stddef.h>
#include <stdint.h>

typedef uint32_t OSType;
typedef struct __IOSurface *IOSurfaceRef;
typedef struct __CVBuffer *CVPixelBufferRef;

enum
{
    kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange = 0x34323076u,
    kCVPixelFormatType_420YpCbCr8BiPlanarFullRange = 0x34323066u,
    kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange = 0x78343230u,
    kCVPixelFormatType_420YpCbCr10BiPlanarFullRange = 0x78663230u
};

extern IOSurfaceRef CVPixelBufferGetIOSurface(CVPixelBufferRef pixelBuffer);
extern OSType CVPixelBufferGetPixelFormatType(CVPixelBufferRef pixelBuffer);
extern size_t CVPixelBufferGetPlaneCount(CVPixelBufferRef pixelBuffer);

typedef int32_t CVReturn;
typedef uint64_t CVOptionFlags;
typedef struct CVTimeStamp
{
    uint32_t version;
} CVTimeStamp;

typedef struct __CVDisplayLink *CVDisplayLinkRef;

enum
{
    kCVReturnSuccess = 0,
    kCVReturnError = -6660
};

typedef CVReturn (*CVDisplayLinkOutputCallback)(
    CVDisplayLinkRef displayLink,
    const CVTimeStamp *inNow,
    const CVTimeStamp *inOutputTime,
    CVOptionFlags flagsIn,
    CVOptionFlags *flagsOut,
    void *displayLinkContext);

extern CVReturn CVDisplayLinkCreateWithActiveCGDisplays(CVDisplayLinkRef *displayLinkOut);
extern CVReturn CVDisplayLinkSetOutputCallback(CVDisplayLinkRef displayLink, CVDisplayLinkOutputCallback callback, void *userInfo);
extern CVReturn CVDisplayLinkStart(CVDisplayLinkRef displayLink);
extern CVReturn CVDisplayLinkStop(CVDisplayLinkRef displayLink);
extern unsigned char CVDisplayLinkIsRunning(CVDisplayLinkRef displayLink);
extern void CVDisplayLinkRelease(CVDisplayLinkRef displayLink);

#endif /* fake_CoreVideo_h_ */
