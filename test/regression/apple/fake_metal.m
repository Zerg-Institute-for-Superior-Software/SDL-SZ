/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See fake_metal.h */
#include "fake_metal.h"

#include "objc_runtime.h"

#include <QuartzCore/CoreAnimation.h>
#include <CoreVideo/CoreVideo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FakeMetal fake_metal = { ULONG_MAX };

/* Follows the memory of every buffer */
#define GUARD_SIZE 16384
#define GUARD_BYTE 0xA5

static MTLRenderPassDescriptor *last_render_pass;

MTLCommonCounterSet MTLCommonCounterSetTimestamp = @"timestamp";
MTLCommonCounter MTLCommonCounterTimestamp = @"GPUTimestamp";

CFStringRef kCGColorSpaceSRGB;
CFStringRef kCGColorSpaceExtendedLinearSRGB;
CFStringRef kCGColorSpaceITUR_2100_PQ;

CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef name)
{
    return NULL;
}

void CGColorSpaceRelease(CGColorSpaceRef space)
{
}

IOSurfaceRef CVPixelBufferGetIOSurface(CVPixelBufferRef pixelBuffer)
{
    return (IOSurfaceRef)pixelBuffer;
}

OSType CVPixelBufferGetPixelFormatType(CVPixelBufferRef pixelBuffer)
{
    (void)pixelBuffer;
    return 0;
}

size_t CVPixelBufferGetPlaneCount(CVPixelBufferRef pixelBuffer)
{
    (void)pixelBuffer;
    return 0;
}

static void ReportError(const char *message)
{
    fprintf(stderr, "fake_metal: %s\n", message);
    ++fake_metal.num_errors;
}

/* Descriptors */

@implementation FakeMetalArray {
    id elements[32];
}

- (instancetype)initWithClass:(Class)c
{
    size_t i;

    for (i = 0; i < sizeof(elements) / sizeof(elements[0]); ++i) {
        elements[i] = [c new];
    }
    return self;
}

- (id)objectAtIndexedSubscript:(NSUInteger)i
{
    return elements[i];
}

@end

@implementation MTLTextureDescriptor
@end

@implementation MTLSamplerDescriptor
@end

@implementation MTLStencilDescriptor
@end

@implementation MTLDepthStencilDescriptor
@end

@implementation MTLVertexAttributeDescriptor
@end

@implementation MTLVertexBufferLayoutDescriptor
@end

@implementation MTLVertexDescriptor

- (instancetype)init
{
    _attributes = [[FakeMetalArray alloc] initWithClass:[MTLVertexAttributeDescriptor class]];
    _layouts = [[FakeMetalArray alloc] initWithClass:[MTLVertexBufferLayoutDescriptor class]];
    return self;
}

+ (instancetype)vertexDescriptor
{
    return [self new];
}

@end

@implementation MTLRenderPipelineColorAttachmentDescriptor
@end

@implementation MTLRenderPipelineDescriptor

- (instancetype)init
{
    _colorAttachments = [[FakeMetalArray alloc] initWithClass:[MTLRenderPipelineColorAttachmentDescriptor class]];
    return self;
}

@end

@implementation MTLComputePipelineDescriptor
@end

@implementation MTLCounterSampleBufferDescriptor
@end

@implementation FakeMetalPassAttachment
@end

@implementation FakeMetalSampleBufferAttachment
@end

@implementation MTLRenderPassDescriptor

- (instancetype)init
{
    _colorAttachments = [[FakeMetalArray alloc] initWithClass:[FakeMetalPassAttachment class]];
    _depthAttachment = [FakeMetalPassAttachment new];
    _stencilAttachment = [FakeMetalPassAttachment new];
    _sampleBufferAttachments = [[FakeMetalArray alloc] initWithClass:[FakeMetalSampleBufferAttachment class]];
    return self;
}

+ (instancetype)renderPassDescriptor
{
    return [self new];
}

@end

@implementation MTLBlitPassDescriptor

- (instancetype)init
{
    _sampleBufferAttachments = [[FakeMetalArray alloc] initWithClass:[FakeMetalSampleBufferAttachment class]];
    return self;
}

+ (instancetype)blitPassDescriptor
{
    return [self new];
}

@end

@implementation MTLComputePassDescriptor

- (instancetype)init
{
    _sampleBufferAttachments = [[FakeMetalArray alloc] initWithClass:[FakeMetalSampleBufferAttachment class]];
    return self;
}

+ (instancetype)computePassDescriptor
{
    return [self new];
}

@end

/* Objects without functions */

@interface FakeMetalObject : NSObject <MTLSamplerState, MTLDepthStencilState, MTLRenderPipelineState, MTLComputePipelineState, MTLSharedEvent, MTLFunction, MTLCounterSampleBuffer>
@end

@implementation FakeMetalObject

- (NSUInteger)maxTotalThreadsPerThreadgroup
{
    return 1024;
}

@end

@interface FakeMetalLibrary : NSObject <MTLLibrary>
@end

@implementation FakeMetalLibrary

- (id<MTLFunction>)newFunctionWithName:(NSString *)name
{
    return [FakeMetalObject new];
}

@end

@interface FakeMetalCounter : NSObject <MTLCounter>
@end

@implementation FakeMetalCounter

- (NSString *)name
{
    return MTLCommonCounterTimestamp;
}

@end

@interface FakeMetalCounterSet : NSObject <MTLCounterSet>
@end

@implementation FakeMetalCounterSet

- (NSString *)name
{
    return MTLCommonCounterSetTimestamp;
}

- (NSArray<id<MTLCounter>> *)counters
{
    NSMutableArray<id<MTLCounter>> *counters = [NSMutableArray array];
    [counters addObject:[FakeMetalCounter new]];
    return counters;
}

@end

/* Buffers and textures */

@interface FakeMetalBuffer : NSObject <MTLBuffer>
- (instancetype)initWithLength:(NSUInteger)size;
@end

@implementation FakeMetalBuffer {
    uint8_t *memory;
}

@synthesize label;
@synthesize length;

- (instancetype)initWithLength:(NSUInteger)size
{
    length = size;
    memory = (uint8_t *)calloc(1, size + GUARD_SIZE);
    if (!memory) {
        abort();
    }
    memset(memory + size, GUARD_BYTE, GUARD_SIZE);
    return self;
}

- (void)dealloc
{
    size_t i;

    for (i = 0; i < GUARD_SIZE; ++i) {
        if (memory[length + i] != GUARD_BYTE) {
            ReportError("something was written behind a buffer");
            break;
        }
    }
    free(memory);
}

- (MTLStorageMode)storageMode
{
    return MTLStorageModeShared;
}

- (void *)contents
{
    return memory;
}

- (void)didModifyRange:(NSRange)range
{
}

@end

@interface FakeMetalTexture : NSObject <MTLTexture>
@property(nonatomic) MTLPixelFormat pixelFormat;
@end

@implementation FakeMetalTexture

@synthesize label;

- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)format textureType:(MTLTextureType)type levels:(NSRange)levels slices:(NSRange)slices
{
    FakeMetalTexture *view = [FakeMetalTexture new];
    view.pixelFormat = format;
    return view;
}

@end

uint8_t FakeMetal_GetTexel(NSUInteger x, NSUInteger y, NSUInteger z)
{
    return (uint8_t)(1 + x + 16 * y + 64 * z);
}

static void GetBlockSize(MTLPixelFormat format, NSUInteger *texels, NSUInteger *bytes)
{
    switch (format) {
    case MTLPixelFormatRGBA8Unorm:
        *texels = 1;
        *bytes = 4;
        break;
    case MTLPixelFormatBC1_RGBA:
        *texels = 4;
        *bytes = 8;
        break;
    default:
        fprintf(stderr, "fake_metal: unknown size of the pixel format %d\n", (int)format);
        abort();
    }
}

/* Command encoders */

@interface FakeMetalEncoder : NSObject <MTLCommandEncoder>
@end

@implementation FakeMetalEncoder {
    BOOL ended;
}

- (void)endEncoding
{
    if (ended) {
        ReportError("the encoding has already ended");
    }
    ended = YES;
}

- (void)insertDebugSignpost:(NSString *)string
{
}

- (void)pushDebugGroup:(NSString *)string
{
}

- (void)popDebugGroup
{
}

@end

@interface FakeMetalBlitEncoder : FakeMetalEncoder <MTLBlitCommandEncoder>
@end

@implementation FakeMetalBlitEncoder

- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)src_offset toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)dst_offset size:(NSUInteger)size
{
    if (src_offset + size > src.length || dst_offset + size > dst.length) {
        ReportError("copy between buffers is out of bounds");
        return;
    }
    memmove((uint8_t *)[dst contents] + dst_offset, (uint8_t *)[src contents] + src_offset, size);
}

- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)offset sourceBytesPerRow:(NSUInteger)row sourceBytesPerImage:(NSUInteger)image sourceSize:(MTLSize)size toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)slice destinationLevel:(NSUInteger)level destinationOrigin:(MTLOrigin)origin
{
}

- (void)copyFromTexture:(id<MTLTexture>)src sourceSlice:(NSUInteger)slice sourceLevel:(NSUInteger)level sourceOrigin:(MTLOrigin)origin sourceSize:(MTLSize)size toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)offset destinationBytesPerRow:(NSUInteger)row destinationBytesPerImage:(NSUInteger)image
{
    uint8_t *memory = (uint8_t *)[dst contents] + offset;
    NSUInteger texels, bytes, width, height, x, y, z;

    GetBlockSize(((FakeMetalTexture *)src).pixelFormat, &texels, &bytes);
    width = (size.width + texels - 1) / texels;
    height = (size.height + texels - 1) / texels;
    if (row < width * bytes || (size.depth > 1 && image < height * row)) {
        ReportError("the rows or the images of a copy from a texture overlap");
        return;
    }
    if (offset + (size.depth - 1) * image + (height - 1) * row + width * bytes > dst.length) {
        ReportError("copy from a texture is out of bounds");
        return;
    }
    for (z = 0; z < size.depth; ++z) {
        for (y = 0; y < height; ++y) {
            for (x = 0; x < width; ++x) {
                memset(memory + z * image + y * row + x * bytes, FakeMetal_GetTexel(x, y, z), bytes);
            }
        }
    }
}

- (void)copyFromTexture:(id<MTLTexture>)src sourceSlice:(NSUInteger)src_slice sourceLevel:(NSUInteger)src_level sourceOrigin:(MTLOrigin)src_origin sourceSize:(MTLSize)size toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)dst_slice destinationLevel:(NSUInteger)dst_level destinationOrigin:(MTLOrigin)dst_origin
{
}

- (void)generateMipmapsForTexture:(id<MTLTexture>)texture
{
}

- (void)resolveCounters:(id<MTLCounterSampleBuffer>)counters inRange:(NSRange)range destinationBuffer:(id<MTLBuffer>)buffer destinationOffset:(NSUInteger)offset
{
}

@end

@interface FakeMetalRenderEncoder : FakeMetalEncoder <MTLRenderCommandEncoder>
@end

@implementation FakeMetalRenderEncoder

- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)state
{
}

- (void)setDepthStencilState:(id<MTLDepthStencilState>)state
{
}

- (void)setViewport:(MTLViewport)viewport
{
}

- (void)setScissorRect:(MTLScissorRect)rect
{
}

- (void)setTriangleFillMode:(MTLTriangleFillMode)mode
{
}

- (void)setCullMode:(MTLCullMode)mode
{
}

- (void)setFrontFacingWinding:(MTLWinding)winding
{
}

- (void)setDepthClipMode:(MTLDepthClipMode)mode
{
}

- (void)setDepthBias:(float)bias slopeScale:(float)scale clamp:(float)clamp
{
}

- (void)setBlendColorRed:(float)red green:(float)green blue:(float)blue alpha:(float)alpha
{
}

- (void)setStencilReferenceValue:(uint32_t)value
{
}

- (void)setVisibilityResultMode:(MTLVisibilityResultMode)mode offset:(NSUInteger)offset
{
}

- (void)setVertexBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i
{
}

- (void)setVertexBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range
{
}

- (void)setVertexTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range
{
}

- (void)setVertexSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range
{
}

- (void)setFragmentBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i
{
}

- (void)setFragmentBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range
{
}

- (void)setFragmentTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range
{
}

- (void)setFragmentSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range
{
}

- (void)drawPrimitives:(MTLPrimitiveType)type vertexStart:(NSUInteger)start vertexCount:(NSUInteger)count instanceCount:(NSUInteger)instances baseInstance:(NSUInteger)base
{
    ++fake_metal.num_draws;
}

- (void)drawPrimitives:(MTLPrimitiveType)type indirectBuffer:(id<MTLBuffer>)buffer indirectBufferOffset:(NSUInteger)offset
{
    ++fake_metal.num_draws;
}

- (void)drawIndexedPrimitives:(MTLPrimitiveType)type indexCount:(NSUInteger)count indexType:(MTLIndexType)index_type indexBuffer:(id<MTLBuffer>)buffer indexBufferOffset:(NSUInteger)offset instanceCount:(NSUInteger)instances baseVertex:(NSInteger)vertex baseInstance:(NSUInteger)instance
{
    ++fake_metal.num_draws;
}

- (void)drawIndexedPrimitives:(MTLPrimitiveType)type indexType:(MTLIndexType)index_type indexBuffer:(id<MTLBuffer>)buffer indexBufferOffset:(NSUInteger)offset indirectBuffer:(id<MTLBuffer>)indirect indirectBufferOffset:(NSUInteger)indirect_offset
{
    ++fake_metal.num_draws;
}

@end

@interface FakeMetalComputeEncoder : FakeMetalEncoder <MTLComputeCommandEncoder>
@end

@implementation FakeMetalComputeEncoder {
    const uint8_t *buffer_table[31];
}

- (void)setComputePipelineState:(id<MTLComputePipelineState>)state
{
}

- (void)setBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i
{
    buffer_table[i] = (const uint8_t *)[buffer contents] + offset;
}

- (void)setBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range
{
}

- (void)setTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range
{
}

- (void)setSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range
{
}

- (void)dispatchThreadgroups:(MTLSize)groups threadsPerThreadgroup:(MTLSize)threads
{
    ++fake_metal.num_dispatches;
    memcpy(fake_metal.compute_buffers, buffer_table, sizeof(buffer_table));
}

- (void)dispatchThreadgroupsWithIndirectBuffer:(id<MTLBuffer>)buffer indirectBufferOffset:(NSUInteger)offset threadsPerThreadgroup:(MTLSize)threads
{
    ++fake_metal.num_dispatches;
}

@end

MTLRenderPassDescriptor *FakeMetal_GetRenderPass(void)
{
    return last_render_pass;
}

/* Command buffers */

@interface FakeMetalCommandBuffer : NSObject <MTLCommandBuffer>
@end

@implementation FakeMetalCommandBuffer {
    NSUInteger current_status; /* atomic */
    void (^completed_handler)(id<MTLCommandBuffer>);
}

- (MTLCommandBufferStatus)status
{
    return (MTLCommandBufferStatus)__atomic_load_n(&current_status, __ATOMIC_SEQ_CST);
}

- (void)commit
{
    if (self.status != MTLCommandBufferStatusNotEnqueued) {
        ReportError("the command buffer was already committed");
    }
    __atomic_store_n(&current_status, MTLCommandBufferStatusCommitted, __ATOMIC_SEQ_CST);
}

- (void)waitUntilScheduled
{
}

- (void)waitUntilCompleted
{
    if (self.status == MTLCommandBufferStatusNotEnqueued) {
        ReportError("waiting for a command buffer that was not committed");
    }
    __atomic_store_n(&current_status, MTLCommandBufferStatusCompleted, __ATOMIC_SEQ_CST);
    if (completed_handler) {
        completed_handler(self);
        completed_handler = nil;
    }
    if (fake_metal.wait_hook) {
        fake_metal.wait_hook();
    }
}

- (void)addCompletedHandler:(void (^)(id<MTLCommandBuffer>))handler
{
    completed_handler = handler;
}

- (void)presentDrawable:(id<MTLDrawable>)drawable
{
}

- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)descriptor
{
    last_render_pass = descriptor;
    return [FakeMetalRenderEncoder new];
}

- (id<MTLBlitCommandEncoder>)blitCommandEncoder
{
    return [FakeMetalBlitEncoder new];
}

- (id<MTLBlitCommandEncoder>)blitCommandEncoderWithDescriptor:(MTLBlitPassDescriptor *)descriptor
{
    return [FakeMetalBlitEncoder new];
}

- (id<MTLComputeCommandEncoder>)computeCommandEncoder
{
    return [FakeMetalComputeEncoder new];
}

- (id<MTLComputeCommandEncoder>)computeCommandEncoderWithDescriptor:(MTLComputePassDescriptor *)descriptor
{
    return [FakeMetalComputeEncoder new];
}

- (void)encodeSignalEvent:(id<MTLSharedEvent>)event value:(uint64_t)value
{
}

- (void)encodeWaitForEvent:(id<MTLSharedEvent>)event value:(uint64_t)value
{
}

- (void)pushDebugGroup:(NSString *)string
{
}

- (void)popDebugGroup
{
}

@end

@interface FakeMetalCommandQueue : NSObject <MTLCommandQueue>
@end

@implementation FakeMetalCommandQueue

- (id<MTLCommandBuffer>)commandBuffer
{
    return [FakeMetalCommandBuffer new];
}

@end

/* The device */

@interface FakeMetalDevice : NSObject <MTLDevice>
@end

@implementation FakeMetalDevice

- (NSString *)name
{
    return @"Fake";
}

- (BOOL)isLowPower
{
    return NO;
}

- (BOOL)isDepth24Stencil8PixelFormatSupported
{
    return NO;
}

- (BOOL)supportsBCTextureCompression
{
    return YES;
}

- (NSArray<id<MTLCounterSet>> *)counterSets
{
    NSMutableArray<id<MTLCounterSet>> *sets = nil;

    if (fake_metal.has_timestamps) {
        sets = [NSMutableArray array];
        [sets addObject:[FakeMetalCounterSet new]];
    }
    return sets;
}

- (BOOL)supportsFamily:(MTLGPUFamily)family
{
    if (fake_metal.apple_gpu_family && family == MTLGPUFamilyApple1) {
        return YES;
    }
    return family == MTLGPUFamilyMac1 || family == MTLGPUFamilyMac2 || family == MTLGPUFamilyCommon2;
}

- (BOOL)supportsFeatureSet:(MTLFeatureSet)set
{
    return YES;
}

- (BOOL)supportsTextureSampleCount:(NSUInteger)count
{
    return count == 1 || count == 2 || count == 4 || count == 8;
}

- (BOOL)supportsCounterSampling:(MTLCounterSamplingPoint)point
{
    return fake_metal.has_timestamps;
}

- (void)sampleTimestamps:(MTLTimestamp *)cpu gpuTimestamp:(MTLTimestamp *)gpu
{
    static MTLTimestamp now;

    now += 1000;
    *cpu = 2 * now;
    *gpu = now;
}

- (id<MTLCommandQueue>)newCommandQueue
{
    return [FakeMetalCommandQueue new];
}

- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(MTLResourceOptions)options
{
    if (length == 0 || length > fake_metal.max_buffer_length) {
        return nil;
    }
    return [[FakeMetalBuffer alloc] initWithLength:length];
}

- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor
{
    FakeMetalTexture *texture = nil;

    fake_metal.last_texture_storage_mode = descriptor.storageMode;
    if (!fake_metal.fail_textures) {
        texture = [FakeMetalTexture new];
        texture.pixelFormat = descriptor.pixelFormat;
    }
    return texture;
}

- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor iosurface:(void *)iosurface plane:(NSUInteger)plane
{
    (void)iosurface;
    (void)plane;
    return [self newTextureWithDescriptor:descriptor];
}

- (id<MTLSamplerState>)newSamplerStateWithDescriptor:(MTLSamplerDescriptor *)descriptor
{
    return [FakeMetalObject new];
}

- (id<MTLDepthStencilState>)newDepthStencilStateWithDescriptor:(MTLDepthStencilDescriptor *)descriptor
{
    return [FakeMetalObject new];
}

- (id<MTLLibrary>)newLibraryWithSource:(NSString *)source options:(id)options error:(NSError **)error
{
    return [FakeMetalLibrary new];
}

- (id<MTLLibrary>)newLibraryWithData:(dispatch_data_t)data error:(NSError **)error
{
    return [FakeMetalLibrary new];
}

- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor error:(NSError **)error
{
    if (descriptor.vertexDescriptor) {
        for (int i = 0; i < 2; ++i) {
            NSUInteger binding = descriptor.vertexDescriptor.attributes[i].bufferIndex;
            MTLVertexBufferLayoutDescriptor *layout = descriptor.vertexDescriptor.layouts[binding];
            fake_metal.vertex_step[i] = layout.stepFunction;
            fake_metal.vertex_rate[i] = layout.stepRate;
            fake_metal.vertex_stride[i] = layout.stride;
        }
    }
    return [FakeMetalObject new];
}

- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)descriptor options:(MTLPipelineOption)options reflection:(id *)reflection error:(NSError **)error
{
    return [FakeMetalObject new];
}

- (id<MTLCounterSampleBuffer>)newCounterSampleBufferWithDescriptor:(MTLCounterSampleBufferDescriptor *)descriptor error:(NSError **)error
{
    return [FakeMetalObject new];
}

- (id<MTLSharedEvent>)newSharedEvent
{
    return [FakeMetalObject new];
}

@end

id<MTLDevice> MTLCreateSystemDefaultDevice(void)
{
    return [FakeMetalDevice new];
}

NSArray<id<MTLDevice>> *MTLCopyAllDevices(void)
{
    NSMutableArray<id<MTLDevice>> *devices = [NSMutableArray new];
    [devices addObject:[FakeMetalDevice new]];
    return devices;
}

/* Layers */

struct __CVDisplayLink
{
    CVDisplayLinkOutputCallback callback;
    void *userdata;
    BOOL running;
};

static struct __CVDisplayLink *active_display_link;
static int num_live_display_links;

CVReturn CVDisplayLinkCreateWithActiveCGDisplays(CVDisplayLinkRef *displayLinkOut)
{
    struct __CVDisplayLink *link = (struct __CVDisplayLink *)calloc(1, sizeof(*link));
    if (!link) {
        return kCVReturnError;
    }
    ++num_live_display_links;
    active_display_link = link;
    *displayLinkOut = link;
    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkSetOutputCallback(CVDisplayLinkRef displayLink, CVDisplayLinkOutputCallback callback, void *userInfo)
{
    if (!displayLink) {
        return kCVReturnError;
    }
    displayLink->callback = callback;
    displayLink->userdata = userInfo;
    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkStart(CVDisplayLinkRef displayLink)
{
    if (!displayLink) {
        return kCVReturnError;
    }
    displayLink->running = YES;
    return kCVReturnSuccess;
}

CVReturn CVDisplayLinkStop(CVDisplayLinkRef displayLink)
{
    if (!displayLink) {
        return kCVReturnError;
    }
    displayLink->running = NO;
    return kCVReturnSuccess;
}

unsigned char CVDisplayLinkIsRunning(CVDisplayLinkRef displayLink)
{
    return (displayLink && displayLink->running) ? 1 : 0;
}

void CVDisplayLinkRelease(CVDisplayLinkRef displayLink)
{
    if (displayLink) {
        if (active_display_link == displayLink) {
            active_display_link = NULL;
        }
        --num_live_display_links;
        free(displayLink);
    }
}

void FakeMetal_TickDisplayLink(void)
{
    if (active_display_link && active_display_link->running && active_display_link->callback) {
        CVTimeStamp ts = { 0 };
        CVOptionFlags flagsOut = 0;
        active_display_link->callback(active_display_link, &ts, &ts, 0, &flagsOut, active_display_link->userdata);
    }
}

void FakeMetal_StopActiveDisplayLink(void)
{
    if (active_display_link) {
        active_display_link->running = NO;
    }
}

int FakeMetal_CountDisplayLinks(void)
{
    return num_live_display_links;
}

static void (^pending_presented_handlers[16])(id<MTLDrawable>);
static int num_pending_presented_handlers;

int FakeMetal_CountPendingPresentedHandlers(void)
{
    return num_pending_presented_handlers;
}

void FakeMetal_CompletePresentedHandlers(void)
{
    int i;
    int count = num_pending_presented_handlers;
    void (^handlers[16])(id<MTLDrawable>);

    for (i = 0; i < count; ++i) {
        handlers[i] = pending_presented_handlers[i];
        pending_presented_handlers[i] = nil;
    }
    num_pending_presented_handlers = 0;

    for (i = 0; i < count; ++i) {
        if (handlers[i]) {
            handlers[i](nil);
            handlers[i] = nil;
        }
    }
}

@interface FakeMetalDrawable : NSObject <CAMetalDrawable>
@end

@implementation FakeMetalDrawable

@synthesize texture;

- (instancetype)init
{
    texture = [FakeMetalTexture new];
    return self;
}

- (void)present
{
}

- (void)addPresentedHandler:(void (^)(id<MTLDrawable>))block
{
    if (block && num_pending_presented_handlers < (int)(sizeof(pending_presented_handlers) / sizeof(pending_presented_handlers[0]))) {
        pending_presented_handlers[num_pending_presented_handlers++] = block;
    }
}

@end

@implementation CAMetalLayer

- (id<CAMetalDrawable>)nextDrawable
{
    return [FakeMetalDrawable new];
}

@end

int FakeMetal_CountObjects(void)
{
    static const char *const names[] = {
        "FakeMetalObject", "FakeMetalLibrary", "FakeMetalCounter", "FakeMetalCounterSet", "FakeMetalBuffer", "FakeMetalTexture",
        "FakeMetalBlitEncoder", "FakeMetalRenderEncoder", "FakeMetalComputeEncoder", "FakeMetalCommandBuffer", "FakeMetalCommandQueue",
        "FakeMetalDevice", "FakeMetalDrawable", "CAMetalLayer"
    };
    int count = 0;
    size_t i;

    last_render_pass = nil;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        count += FakeObjC_CountObjects(names[i]);
    }
    return count;
}
