/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of Metal that SDL's GPU driver needs, see fake_metal.m */
#ifndef fake_Metal_h_
#define fake_Metal_h_

#include <Foundation/Foundation.h>

typedef enum MTLPixelFormat : NSUInteger
{
    MTLPixelFormatInvalid = 0,
    MTLPixelFormatA8Unorm = 1,
    MTLPixelFormatR8Unorm = 10,
    MTLPixelFormatR8Snorm = 12,
    MTLPixelFormatR8Uint = 13,
    MTLPixelFormatR8Sint = 14,
    MTLPixelFormatR16Unorm = 20,
    MTLPixelFormatR16Snorm = 22,
    MTLPixelFormatR16Uint = 23,
    MTLPixelFormatR16Sint = 24,
    MTLPixelFormatR16Float = 25,
    MTLPixelFormatRG8Unorm = 30,
    MTLPixelFormatRG8Snorm = 32,
    MTLPixelFormatRG8Uint = 33,
    MTLPixelFormatRG8Sint = 34,
    MTLPixelFormatB5G6R5Unorm = 40,
    MTLPixelFormatABGR4Unorm = 42,
    MTLPixelFormatBGR5A1Unorm = 43,
    MTLPixelFormatR32Uint = 53,
    MTLPixelFormatR32Sint = 54,
    MTLPixelFormatR32Float = 55,
    MTLPixelFormatRG16Unorm = 60,
    MTLPixelFormatRG16Snorm = 62,
    MTLPixelFormatRG16Uint = 63,
    MTLPixelFormatRG16Sint = 64,
    MTLPixelFormatRG16Float = 65,
    MTLPixelFormatRGBA8Unorm = 70,
    MTLPixelFormatRGBA8Unorm_sRGB = 71,
    MTLPixelFormatRGBA8Snorm = 72,
    MTLPixelFormatRGBA8Uint = 73,
    MTLPixelFormatRGBA8Sint = 74,
    MTLPixelFormatBGRA8Unorm = 80,
    MTLPixelFormatBGRA8Unorm_sRGB = 81,
    MTLPixelFormatRGB10A2Unorm = 90,
    MTLPixelFormatRG11B10Float = 92,
    MTLPixelFormatRG32Uint = 103,
    MTLPixelFormatRG32Sint = 104,
    MTLPixelFormatRG32Float = 105,
    MTLPixelFormatRGBA16Unorm = 110,
    MTLPixelFormatRGBA16Snorm = 112,
    MTLPixelFormatRGBA16Uint = 113,
    MTLPixelFormatRGBA16Sint = 114,
    MTLPixelFormatRGBA16Float = 115,
    MTLPixelFormatRGBA32Uint = 123,
    MTLPixelFormatRGBA32Sint = 124,
    MTLPixelFormatRGBA32Float = 125,
    MTLPixelFormatBC1_RGBA = 130,
    MTLPixelFormatBC1_RGBA_sRGB = 131,
    MTLPixelFormatBC2_RGBA = 132,
    MTLPixelFormatBC2_RGBA_sRGB = 133,
    MTLPixelFormatBC3_RGBA = 134,
    MTLPixelFormatBC3_RGBA_sRGB = 135,
    MTLPixelFormatBC4_RUnorm = 140,
    MTLPixelFormatBC5_RGUnorm = 142,
    MTLPixelFormatBC6H_RGBFloat = 150,
    MTLPixelFormatBC6H_RGBUfloat = 151,
    MTLPixelFormatBC7_RGBAUnorm = 152,
    MTLPixelFormatBC7_RGBAUnorm_sRGB = 153,
    MTLPixelFormatASTC_4x4_sRGB = 186,
    MTLPixelFormatASTC_5x4_sRGB = 187,
    MTLPixelFormatASTC_5x5_sRGB = 188,
    MTLPixelFormatASTC_6x5_sRGB = 189,
    MTLPixelFormatASTC_6x6_sRGB = 190,
    MTLPixelFormatASTC_8x5_sRGB = 192,
    MTLPixelFormatASTC_8x6_sRGB = 193,
    MTLPixelFormatASTC_8x8_sRGB = 194,
    MTLPixelFormatASTC_10x5_sRGB = 195,
    MTLPixelFormatASTC_10x6_sRGB = 196,
    MTLPixelFormatASTC_10x8_sRGB = 197,
    MTLPixelFormatASTC_10x10_sRGB = 198,
    MTLPixelFormatASTC_12x10_sRGB = 199,
    MTLPixelFormatASTC_12x12_sRGB = 200,
    MTLPixelFormatASTC_4x4_LDR = 204,
    MTLPixelFormatASTC_5x4_LDR = 205,
    MTLPixelFormatASTC_5x5_LDR = 206,
    MTLPixelFormatASTC_6x5_LDR = 207,
    MTLPixelFormatASTC_6x6_LDR = 208,
    MTLPixelFormatASTC_8x5_LDR = 210,
    MTLPixelFormatASTC_8x6_LDR = 211,
    MTLPixelFormatASTC_8x8_LDR = 212,
    MTLPixelFormatASTC_10x5_LDR = 213,
    MTLPixelFormatASTC_10x6_LDR = 214,
    MTLPixelFormatASTC_10x8_LDR = 215,
    MTLPixelFormatASTC_10x10_LDR = 216,
    MTLPixelFormatASTC_12x10_LDR = 217,
    MTLPixelFormatASTC_12x12_LDR = 218,
    MTLPixelFormatASTC_4x4_HDR = 222,
    MTLPixelFormatASTC_5x4_HDR = 223,
    MTLPixelFormatASTC_5x5_HDR = 224,
    MTLPixelFormatASTC_6x5_HDR = 225,
    MTLPixelFormatASTC_6x6_HDR = 226,
    MTLPixelFormatASTC_8x5_HDR = 228,
    MTLPixelFormatASTC_8x6_HDR = 229,
    MTLPixelFormatASTC_8x8_HDR = 230,
    MTLPixelFormatASTC_10x5_HDR = 231,
    MTLPixelFormatASTC_10x6_HDR = 232,
    MTLPixelFormatASTC_10x8_HDR = 233,
    MTLPixelFormatASTC_10x10_HDR = 234,
    MTLPixelFormatASTC_12x10_HDR = 235,
    MTLPixelFormatASTC_12x12_HDR = 236,
    MTLPixelFormatDepth16Unorm = 250,
    MTLPixelFormatDepth32Float = 252,
    MTLPixelFormatDepth24Unorm_Stencil8 = 255,
    MTLPixelFormatDepth32Float_Stencil8 = 260
} MTLPixelFormat;

typedef enum MTLVertexFormat : NSUInteger
{
    MTLVertexFormatInvalid = 0,
    MTLVertexFormatUChar2 = 1,
    MTLVertexFormatUChar4 = 3,
    MTLVertexFormatChar2 = 4,
    MTLVertexFormatChar4 = 6,
    MTLVertexFormatUChar2Normalized = 7,
    MTLVertexFormatUChar4Normalized = 9,
    MTLVertexFormatChar2Normalized = 10,
    MTLVertexFormatChar4Normalized = 12,
    MTLVertexFormatUShort2 = 13,
    MTLVertexFormatUShort4 = 15,
    MTLVertexFormatShort2 = 16,
    MTLVertexFormatShort4 = 18,
    MTLVertexFormatUShort2Normalized = 19,
    MTLVertexFormatUShort4Normalized = 21,
    MTLVertexFormatShort2Normalized = 22,
    MTLVertexFormatShort4Normalized = 24,
    MTLVertexFormatHalf2 = 25,
    MTLVertexFormatHalf4 = 27,
    MTLVertexFormatFloat = 28,
    MTLVertexFormatFloat2 = 29,
    MTLVertexFormatFloat3 = 30,
    MTLVertexFormatFloat4 = 31,
    MTLVertexFormatInt = 32,
    MTLVertexFormatInt2 = 33,
    MTLVertexFormatInt3 = 34,
    MTLVertexFormatInt4 = 35,
    MTLVertexFormatUInt = 36,
    MTLVertexFormatUInt2 = 37,
    MTLVertexFormatUInt3 = 38,
    MTLVertexFormatUInt4 = 39,
    MTLVertexFormatUInt1010102Normalized = 41
} MTLVertexFormat;

typedef enum MTLVertexStepFunction : NSUInteger
{
    MTLVertexStepFunctionConstant = 0,
    MTLVertexStepFunctionPerVertex = 1,
    MTLVertexStepFunctionPerInstance = 2
} MTLVertexStepFunction;

typedef enum MTLBlendFactor : NSUInteger
{
    MTLBlendFactorZero,
    MTLBlendFactorOne,
    MTLBlendFactorSourceColor,
    MTLBlendFactorOneMinusSourceColor,
    MTLBlendFactorSourceAlpha,
    MTLBlendFactorOneMinusSourceAlpha,
    MTLBlendFactorDestinationColor,
    MTLBlendFactorOneMinusDestinationColor,
    MTLBlendFactorDestinationAlpha,
    MTLBlendFactorOneMinusDestinationAlpha,
    MTLBlendFactorSourceAlphaSaturated,
    MTLBlendFactorBlendColor,
    MTLBlendFactorOneMinusBlendColor,
    MTLBlendFactorSource1Color,
    MTLBlendFactorOneMinusSource1Color,
    MTLBlendFactorSource1Alpha,
    MTLBlendFactorOneMinusSource1Alpha
} MTLBlendFactor;

typedef enum MTLBlendOperation : NSUInteger
{
    MTLBlendOperationAdd,
    MTLBlendOperationSubtract,
    MTLBlendOperationReverseSubtract,
    MTLBlendOperationMin,
    MTLBlendOperationMax
} MTLBlendOperation;

typedef NSUInteger MTLColorWriteMask;
enum
{
    MTLColorWriteMaskAlpha = 0x1,
    MTLColorWriteMaskBlue = 0x2,
    MTLColorWriteMaskGreen = 0x4,
    MTLColorWriteMaskRed = 0x8
};

typedef enum MTLCompareFunction : NSUInteger
{
    MTLCompareFunctionNever,
    MTLCompareFunctionLess,
    MTLCompareFunctionEqual,
    MTLCompareFunctionLessEqual,
    MTLCompareFunctionGreater,
    MTLCompareFunctionNotEqual,
    MTLCompareFunctionGreaterEqual,
    MTLCompareFunctionAlways
} MTLCompareFunction;

typedef enum MTLStencilOperation : NSUInteger
{
    MTLStencilOperationKeep,
    MTLStencilOperationZero,
    MTLStencilOperationReplace,
    MTLStencilOperationIncrementClamp,
    MTLStencilOperationDecrementClamp,
    MTLStencilOperationInvert,
    MTLStencilOperationIncrementWrap,
    MTLStencilOperationDecrementWrap
} MTLStencilOperation;

typedef enum MTLCullMode : NSUInteger
{
    MTLCullModeNone,
    MTLCullModeFront,
    MTLCullModeBack
} MTLCullMode;

typedef enum MTLWinding : NSUInteger
{
    MTLWindingClockwise,
    MTLWindingCounterClockwise
} MTLWinding;

typedef enum MTLDepthClipMode : NSUInteger
{
    MTLDepthClipModeClip,
    MTLDepthClipModeClamp
} MTLDepthClipMode;

typedef enum MTLTriangleFillMode : NSUInteger
{
    MTLTriangleFillModeFill,
    MTLTriangleFillModeLines
} MTLTriangleFillMode;

typedef enum MTLPrimitiveType : NSUInteger
{
    MTLPrimitiveTypePoint,
    MTLPrimitiveTypeLine,
    MTLPrimitiveTypeLineStrip,
    MTLPrimitiveTypeTriangle,
    MTLPrimitiveTypeTriangleStrip
} MTLPrimitiveType;

typedef enum MTLIndexType : NSUInteger
{
    MTLIndexTypeUInt16,
    MTLIndexTypeUInt32
} MTLIndexType;

typedef enum MTLVisibilityResultMode : NSUInteger
{
    MTLVisibilityResultModeDisabled,
    MTLVisibilityResultModeBoolean,
    MTLVisibilityResultModeCounting
} MTLVisibilityResultMode;

typedef enum MTLLoadAction : NSUInteger
{
    MTLLoadActionDontCare,
    MTLLoadActionLoad,
    MTLLoadActionClear
} MTLLoadAction;

typedef enum MTLStoreAction : NSUInteger
{
    MTLStoreActionDontCare,
    MTLStoreActionStore,
    MTLStoreActionMultisampleResolve,
    MTLStoreActionStoreAndMultisampleResolve
} MTLStoreAction;

typedef enum MTLSamplerAddressMode : NSUInteger
{
    MTLSamplerAddressModeClampToEdge = 0,
    MTLSamplerAddressModeRepeat = 2,
    MTLSamplerAddressModeMirrorRepeat = 3
} MTLSamplerAddressMode;

typedef enum MTLSamplerMinMagFilter : NSUInteger
{
    MTLSamplerMinMagFilterNearest,
    MTLSamplerMinMagFilterLinear
} MTLSamplerMinMagFilter;

typedef enum MTLSamplerMipFilter : NSUInteger
{
    MTLSamplerMipFilterNearest = 1,
    MTLSamplerMipFilterLinear = 2
} MTLSamplerMipFilter;

typedef enum MTLTextureType : NSUInteger
{
    MTLTextureType2D = 2,
    MTLTextureType2DArray = 3,
    MTLTextureType2DMultisample = 4,
    MTLTextureTypeCube = 5,
    MTLTextureTypeCubeArray = 6,
    MTLTextureType3D = 7
} MTLTextureType;

typedef enum MTLTextureSwizzle : uint8_t
{
    MTLTextureSwizzleRed = 2,
    MTLTextureSwizzleGreen = 3,
    MTLTextureSwizzleBlue = 4,
    MTLTextureSwizzleAlpha = 5
} MTLTextureSwizzle;

typedef NSUInteger MTLTextureUsage;
enum
{
    MTLTextureUsageShaderRead = 0x1,
    MTLTextureUsageShaderWrite = 0x2,
    MTLTextureUsageRenderTarget = 0x4
};

typedef enum MTLStorageMode : NSUInteger
{
    MTLStorageModeShared,
    MTLStorageModeManaged,
    MTLStorageModePrivate,
    MTLStorageModeMemoryless
} MTLStorageMode;

typedef NSUInteger MTLResourceOptions;
enum
{
    MTLResourceCPUCacheModeDefaultCache = 0x0,
    MTLResourceCPUCacheModeWriteCombined = 0x1,
    MTLResourceStorageModePrivate = 0x20
};

typedef enum MTLCommandBufferStatus : NSUInteger
{
    MTLCommandBufferStatusNotEnqueued,
    MTLCommandBufferStatusEnqueued,
    MTLCommandBufferStatusCommitted,
    MTLCommandBufferStatusScheduled,
    MTLCommandBufferStatusCompleted,
    MTLCommandBufferStatusError
} MTLCommandBufferStatus;

typedef enum MTLGPUFamily : NSInteger
{
    MTLGPUFamilyApple1 = 1001,
    MTLGPUFamilyApple3 = 1003,
    MTLGPUFamilyApple4 = 1004,
    MTLGPUFamilyApple6 = 1006,
    MTLGPUFamilyApple7 = 1007,
    MTLGPUFamilyMac1 = 2001,
    MTLGPUFamilyMac2 = 2002,
    MTLGPUFamilyCommon2 = 3002
} MTLGPUFamily;

typedef enum MTLFeatureSet : NSUInteger
{
    MTLFeatureSet_macOS_GPUFamily1_v4 = 10004,
    MTLFeatureSet_macOS_GPUFamily2_v1 = 10005
} MTLFeatureSet;

typedef enum MTLCounterSamplingPoint : NSUInteger
{
    MTLCounterSamplingPointAtStageBoundary
} MTLCounterSamplingPoint;

typedef NSUInteger MTLPipelineOption;
enum
{
    MTLPipelineOptionNone = 0
};

typedef struct
{
    NSUInteger x, y, z;
} MTLOrigin;

typedef struct
{
    NSUInteger width, height, depth;
} MTLSize;

typedef struct
{
    double originX, originY, width, height, znear, zfar;
} MTLViewport;

typedef struct
{
    NSUInteger x, y, width, height;
} MTLScissorRect;

typedef struct
{
    double red, green, blue, alpha;
} MTLClearColor;

typedef struct
{
    MTLTextureSwizzle red, green, blue, alpha;
} MTLTextureSwizzleChannels;

static inline MTLOrigin MTLOriginMake(NSUInteger x, NSUInteger y, NSUInteger z)
{
    MTLOrigin origin = { x, y, z };
    return origin;
}

static inline MTLSize MTLSizeMake(NSUInteger width, NSUInteger height, NSUInteger depth)
{
    MTLSize size = { width, height, depth };
    return size;
}

static inline MTLClearColor MTLClearColorMake(double red, double green, double blue, double alpha)
{
    MTLClearColor color = { red, green, blue, alpha };
    return color;
}

static inline MTLTextureSwizzleChannels MTLTextureSwizzleChannelsMake(MTLTextureSwizzle red, MTLTextureSwizzle green, MTLTextureSwizzle blue, MTLTextureSwizzle alpha)
{
    MTLTextureSwizzleChannels channels = { red, green, blue, alpha };
    return channels;
}

typedef uint64_t MTLTimestamp;
typedef NSString *MTLCommonCounterSet;
typedef NSString *MTLCommonCounter;
extern MTLCommonCounterSet MTLCommonCounterSetTimestamp;
extern MTLCommonCounter MTLCommonCounterTimestamp;
#define MTLCounterDontSample ((NSUInteger)-1)

@protocol MTLSamplerState <NSObject>
@end

@protocol MTLDepthStencilState <NSObject>
@end

@protocol MTLRenderPipelineState <NSObject>
@end

@protocol MTLComputePipelineState <NSObject>
@property(readonly) NSUInteger maxTotalThreadsPerThreadgroup;
@end

@protocol MTLSharedEvent <NSObject>
@end

@protocol MTLFunction <NSObject>
@end

@protocol MTLLibrary <NSObject>
- (id<MTLFunction>)newFunctionWithName:(NSString *)name;
@end

@protocol MTLCounter <NSObject>
@property(readonly) NSString *name;
@end

@protocol MTLCounterSet <NSObject>
@property(readonly) NSString *name;
@property(readonly) NSArray<id<MTLCounter>> *counters;
@end

@protocol MTLCounterSampleBuffer <NSObject>
@end

@protocol MTLBuffer <NSObject>
@property(nonatomic, strong) NSString *label;
@property(readonly) NSUInteger length;
@property(readonly) MTLStorageMode storageMode;
- (void *)contents;
- (void)didModifyRange:(NSRange)range;
@end

@protocol MTLTexture <NSObject>
@property(nonatomic, strong) NSString *label;
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)format textureType:(MTLTextureType)type levels:(NSRange)levels slices:(NSRange)slices;
@end

/* What the colorAttachments of a descriptor are, for example. The elements exist from the start. */
@interface FakeMetalArray<ObjectType> : NSObject
- (instancetype)initWithClass:(Class)c;
- (ObjectType)objectAtIndexedSubscript:(NSUInteger)i;
@end

@interface MTLTextureDescriptor : NSObject
@property(nonatomic) MTLTextureType textureType;
@property(nonatomic) MTLPixelFormat pixelFormat;
@property(nonatomic) MTLTextureSwizzleChannels swizzle;
@property(nonatomic) NSUInteger width;
@property(nonatomic) NSUInteger height;
@property(nonatomic) NSUInteger depth;
@property(nonatomic) NSUInteger mipmapLevelCount;
@property(nonatomic) NSUInteger sampleCount;
@property(nonatomic) NSUInteger arrayLength;
@property(nonatomic) MTLStorageMode storageMode;
@property(nonatomic) MTLTextureUsage usage;
@end

@interface MTLSamplerDescriptor : NSObject
@property(nonatomic) MTLSamplerAddressMode sAddressMode;
@property(nonatomic) MTLSamplerAddressMode tAddressMode;
@property(nonatomic) MTLSamplerAddressMode rAddressMode;
@property(nonatomic) MTLSamplerMinMagFilter minFilter;
@property(nonatomic) MTLSamplerMinMagFilter magFilter;
@property(nonatomic) MTLSamplerMipFilter mipFilter;
@property(nonatomic) float lodMinClamp;
@property(nonatomic) float lodMaxClamp;
@property(nonatomic) NSUInteger maxAnisotropy;
@property(nonatomic) MTLCompareFunction compareFunction;
@property(nonatomic, strong) NSString *label;
@end

@interface MTLStencilDescriptor : NSObject
@property(nonatomic) MTLCompareFunction stencilCompareFunction;
@property(nonatomic) MTLStencilOperation stencilFailureOperation;
@property(nonatomic) MTLStencilOperation depthStencilPassOperation;
@property(nonatomic) MTLStencilOperation depthFailureOperation;
@property(nonatomic) uint32_t readMask;
@property(nonatomic) uint32_t writeMask;
@end

@interface MTLDepthStencilDescriptor : NSObject
@property(nonatomic) MTLCompareFunction depthCompareFunction;
@property(nonatomic, getter=isDepthWriteEnabled) BOOL depthWriteEnabled;
@property(nonatomic, strong) MTLStencilDescriptor *frontFaceStencil;
@property(nonatomic, strong) MTLStencilDescriptor *backFaceStencil;
@end

@interface MTLVertexAttributeDescriptor : NSObject
@property(nonatomic) MTLVertexFormat format;
@property(nonatomic) NSUInteger offset;
@property(nonatomic) NSUInteger bufferIndex;
@end

@interface MTLVertexBufferLayoutDescriptor : NSObject
@property(nonatomic) MTLVertexStepFunction stepFunction;
@property(nonatomic) NSUInteger stepRate;
@property(nonatomic) NSUInteger stride;
@end

@interface MTLVertexDescriptor : NSObject
+ (instancetype)vertexDescriptor;
@property(nonatomic, readonly) FakeMetalArray<MTLVertexAttributeDescriptor *> *attributes;
@property(nonatomic, readonly) FakeMetalArray<MTLVertexBufferLayoutDescriptor *> *layouts;
@end

@interface MTLRenderPipelineColorAttachmentDescriptor : NSObject
@property(nonatomic) MTLPixelFormat pixelFormat;
@property(nonatomic) MTLColorWriteMask writeMask;
@property(nonatomic, getter=isBlendingEnabled) BOOL blendingEnabled;
@property(nonatomic) MTLBlendOperation rgbBlendOperation;
@property(nonatomic) MTLBlendOperation alphaBlendOperation;
@property(nonatomic) MTLBlendFactor sourceRGBBlendFactor;
@property(nonatomic) MTLBlendFactor sourceAlphaBlendFactor;
@property(nonatomic) MTLBlendFactor destinationRGBBlendFactor;
@property(nonatomic) MTLBlendFactor destinationAlphaBlendFactor;
@end

@interface MTLRenderPipelineDescriptor : NSObject
@property(nonatomic, strong) NSString *label;
@property(nonatomic, strong) id<MTLFunction> vertexFunction;
@property(nonatomic, strong) id<MTLFunction> fragmentFunction;
@property(nonatomic, strong) MTLVertexDescriptor *vertexDescriptor;
@property(nonatomic, readonly) FakeMetalArray<MTLRenderPipelineColorAttachmentDescriptor *> *colorAttachments;
@property(nonatomic) MTLPixelFormat depthAttachmentPixelFormat;
@property(nonatomic) MTLPixelFormat stencilAttachmentPixelFormat;
@property(nonatomic) NSUInteger rasterSampleCount;
@property(nonatomic, getter=isAlphaToCoverageEnabled) BOOL alphaToCoverageEnabled;
@end

@interface MTLComputePipelineDescriptor : NSObject
@property(nonatomic, strong) NSString *label;
@property(nonatomic, strong) id<MTLFunction> computeFunction;
@end

@interface MTLCounterSampleBufferDescriptor : NSObject
@property(nonatomic, strong) id<MTLCounterSet> counterSet;
@property(nonatomic) MTLStorageMode storageMode;
@property(nonatomic) NSUInteger sampleCount;
@end

/* One class for all the kinds */
@interface FakeMetalPassAttachment : NSObject
@property(nonatomic, strong) id<MTLTexture> texture;
@property(nonatomic) NSUInteger level;
@property(nonatomic) NSUInteger slice;
@property(nonatomic) NSUInteger depthPlane;
@property(nonatomic, strong) id<MTLTexture> resolveTexture;
@property(nonatomic) NSUInteger resolveLevel;
@property(nonatomic) NSUInteger resolveSlice;
@property(nonatomic) MTLLoadAction loadAction;
@property(nonatomic) MTLStoreAction storeAction;
@property(nonatomic) MTLClearColor clearColor;
@property(nonatomic) double clearDepth;
@property(nonatomic) uint32_t clearStencil;
@end

@interface FakeMetalSampleBufferAttachment : NSObject
@property(nonatomic, strong) id<MTLCounterSampleBuffer> sampleBuffer;
@property(nonatomic) NSUInteger startOfVertexSampleIndex;
@property(nonatomic) NSUInteger endOfVertexSampleIndex;
@property(nonatomic) NSUInteger startOfFragmentSampleIndex;
@property(nonatomic) NSUInteger endOfFragmentSampleIndex;
@property(nonatomic) NSUInteger startOfEncoderSampleIndex;
@property(nonatomic) NSUInteger endOfEncoderSampleIndex;
@end

@interface MTLRenderPassDescriptor : NSObject
+ (instancetype)renderPassDescriptor;
@property(nonatomic, readonly) FakeMetalArray<FakeMetalPassAttachment *> *colorAttachments;
@property(nonatomic, readonly) FakeMetalPassAttachment *depthAttachment;
@property(nonatomic, readonly) FakeMetalPassAttachment *stencilAttachment;
@property(nonatomic, readonly) FakeMetalArray<FakeMetalSampleBufferAttachment *> *sampleBufferAttachments;
@property(nonatomic, strong) id<MTLBuffer> visibilityResultBuffer;
@end

@interface MTLBlitPassDescriptor : NSObject
+ (instancetype)blitPassDescriptor;
@property(nonatomic, readonly) FakeMetalArray<FakeMetalSampleBufferAttachment *> *sampleBufferAttachments;
@end

@interface MTLComputePassDescriptor : NSObject
+ (instancetype)computePassDescriptor;
@property(nonatomic, readonly) FakeMetalArray<FakeMetalSampleBufferAttachment *> *sampleBufferAttachments;
@end

@protocol MTLCommandEncoder <NSObject>
- (void)endEncoding;
- (void)insertDebugSignpost:(NSString *)string;
- (void)pushDebugGroup:(NSString *)string;
- (void)popDebugGroup;
@end

@protocol MTLRenderCommandEncoder <MTLCommandEncoder>
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)state;
- (void)setDepthStencilState:(id<MTLDepthStencilState>)state;
- (void)setViewport:(MTLViewport)viewport;
- (void)setScissorRect:(MTLScissorRect)rect;
- (void)setTriangleFillMode:(MTLTriangleFillMode)mode;
- (void)setCullMode:(MTLCullMode)mode;
- (void)setFrontFacingWinding:(MTLWinding)winding;
- (void)setDepthClipMode:(MTLDepthClipMode)mode;
- (void)setDepthBias:(float)bias slopeScale:(float)scale clamp:(float)clamp;
- (void)setBlendColorRed:(float)red green:(float)green blue:(float)blue alpha:(float)alpha;
- (void)setStencilReferenceValue:(uint32_t)value;
- (void)setVisibilityResultMode:(MTLVisibilityResultMode)mode offset:(NSUInteger)offset;
- (void)setVertexBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i;
- (void)setVertexBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range;
- (void)setVertexTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range;
- (void)setVertexSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range;
- (void)setFragmentBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i;
- (void)setFragmentBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range;
- (void)setFragmentTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range;
- (void)setFragmentSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range;
- (void)drawPrimitives:(MTLPrimitiveType)type vertexStart:(NSUInteger)start vertexCount:(NSUInteger)count instanceCount:(NSUInteger)instances baseInstance:(NSUInteger)base;
- (void)drawPrimitives:(MTLPrimitiveType)type indirectBuffer:(id<MTLBuffer>)buffer indirectBufferOffset:(NSUInteger)offset;
- (void)drawIndexedPrimitives:(MTLPrimitiveType)type indexCount:(NSUInteger)count indexType:(MTLIndexType)index_type indexBuffer:(id<MTLBuffer>)buffer indexBufferOffset:(NSUInteger)offset instanceCount:(NSUInteger)instances baseVertex:(NSInteger)vertex baseInstance:(NSUInteger)instance;
- (void)drawIndexedPrimitives:(MTLPrimitiveType)type indexType:(MTLIndexType)index_type indexBuffer:(id<MTLBuffer>)buffer indexBufferOffset:(NSUInteger)offset indirectBuffer:(id<MTLBuffer>)indirect indirectBufferOffset:(NSUInteger)indirect_offset;
@end

@protocol MTLBlitCommandEncoder <MTLCommandEncoder>
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)src_offset toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)dst_offset size:(NSUInteger)size;
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)offset sourceBytesPerRow:(NSUInteger)row sourceBytesPerImage:(NSUInteger)image sourceSize:(MTLSize)size toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)slice destinationLevel:(NSUInteger)level destinationOrigin:(MTLOrigin)origin;
- (void)copyFromTexture:(id<MTLTexture>)src sourceSlice:(NSUInteger)slice sourceLevel:(NSUInteger)level sourceOrigin:(MTLOrigin)origin sourceSize:(MTLSize)size toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)offset destinationBytesPerRow:(NSUInteger)row destinationBytesPerImage:(NSUInteger)image;
- (void)copyFromTexture:(id<MTLTexture>)src sourceSlice:(NSUInteger)src_slice sourceLevel:(NSUInteger)src_level sourceOrigin:(MTLOrigin)src_origin sourceSize:(MTLSize)size toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)dst_slice destinationLevel:(NSUInteger)dst_level destinationOrigin:(MTLOrigin)dst_origin;
- (void)generateMipmapsForTexture:(id<MTLTexture>)texture;
- (void)resolveCounters:(id<MTLCounterSampleBuffer>)counters inRange:(NSRange)range destinationBuffer:(id<MTLBuffer>)buffer destinationOffset:(NSUInteger)offset;
@end

@protocol MTLComputeCommandEncoder <MTLCommandEncoder>
- (void)setComputePipelineState:(id<MTLComputePipelineState>)state;
- (void)setBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)i;
- (void)setBuffers:(const id<MTLBuffer> __unsafe_unretained[])buffers offsets:(const NSUInteger[])offsets withRange:(NSRange)range;
- (void)setTextures:(const id<MTLTexture> __unsafe_unretained[])textures withRange:(NSRange)range;
- (void)setSamplerStates:(const id<MTLSamplerState> __unsafe_unretained[])samplers withRange:(NSRange)range;
- (void)dispatchThreadgroups:(MTLSize)groups threadsPerThreadgroup:(MTLSize)threads;
- (void)dispatchThreadgroupsWithIndirectBuffer:(id<MTLBuffer>)buffer indirectBufferOffset:(NSUInteger)offset threadsPerThreadgroup:(MTLSize)threads;
@end

@protocol MTLDrawable <NSObject>
- (void)present;
- (void)addPresentedHandler:(void (^)(id<MTLDrawable>))block;
@end

@protocol MTLCommandBuffer <NSObject>
@property(readonly) MTLCommandBufferStatus status;
- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)descriptor;
- (id<MTLBlitCommandEncoder>)blitCommandEncoder;
- (id<MTLBlitCommandEncoder>)blitCommandEncoderWithDescriptor:(MTLBlitPassDescriptor *)descriptor;
- (id<MTLComputeCommandEncoder>)computeCommandEncoder;
- (id<MTLComputeCommandEncoder>)computeCommandEncoderWithDescriptor:(MTLComputePassDescriptor *)descriptor;
- (void)encodeSignalEvent:(id<MTLSharedEvent>)event value:(uint64_t)value;
- (void)encodeWaitForEvent:(id<MTLSharedEvent>)event value:(uint64_t)value;
- (void)pushDebugGroup:(NSString *)string;
- (void)popDebugGroup;
- (void)addCompletedHandler:(void (^)(id<MTLCommandBuffer>))handler;
- (void)presentDrawable:(id<MTLDrawable>)drawable;
- (void)commit;
- (void)waitUntilScheduled;
- (void)waitUntilCompleted;
@end

@protocol MTLCommandQueue <NSObject>
- (id<MTLCommandBuffer>)commandBuffer;
@end

@protocol MTLDevice <NSObject>
@property(readonly) NSString *name;
@property(readonly, getter=isLowPower) BOOL lowPower;
@property(readonly, getter=isDepth24Stencil8PixelFormatSupported) BOOL depth24Stencil8PixelFormatSupported;
@property(readonly) BOOL supportsBCTextureCompression;
@property(readonly) NSArray<id<MTLCounterSet>> *counterSets;
- (BOOL)supportsFamily:(MTLGPUFamily)family;
- (BOOL)supportsFeatureSet:(MTLFeatureSet)set;
- (BOOL)supportsTextureSampleCount:(NSUInteger)count;
- (BOOL)supportsCounterSampling:(MTLCounterSamplingPoint)point;
- (void)sampleTimestamps:(MTLTimestamp *)cpu gpuTimestamp:(MTLTimestamp *)gpu;
- (id<MTLCommandQueue>)newCommandQueue;
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(MTLResourceOptions)options;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor iosurface:(void *)iosurface plane:(NSUInteger)plane;
- (id<MTLSamplerState>)newSamplerStateWithDescriptor:(MTLSamplerDescriptor *)descriptor;
- (id<MTLDepthStencilState>)newDepthStencilStateWithDescriptor:(MTLDepthStencilDescriptor *)descriptor;
- (id<MTLLibrary>)newLibraryWithSource:(NSString *)source options:(id)options error:(NSError **)error;
- (id<MTLLibrary>)newLibraryWithData:(dispatch_data_t)data error:(NSError **)error;
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor error:(NSError **)error;
- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)descriptor options:(MTLPipelineOption)options reflection:(id *)reflection error:(NSError **)error;
- (id<MTLCounterSampleBuffer>)newCounterSampleBufferWithDescriptor:(MTLCounterSampleBufferDescriptor *)descriptor error:(NSError **)error;
- (id<MTLSharedEvent>)newSharedEvent;
@end

extern id<MTLDevice> MTLCreateSystemDefaultDevice(void) NS_RETURNS_RETAINED;
extern NSArray<id<MTLDevice>> *MTLCopyAllDevices(void) NS_RETURNS_RETAINED;

#endif /* fake_Metal_h_ */
