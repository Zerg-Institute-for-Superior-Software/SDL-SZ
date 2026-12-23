/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the OpenHarmony image API that SDL uses. The test has the functions. */
#ifndef fake_image_native_h_
#define fake_image_native_h_

#include <stddef.h>
#include <stdint.h>

typedef enum
{
    IMAGE_SUCCESS = 0,
    IMAGE_BAD_PARAMETER = 401,
    IMAGE_UNSUPPORTED_MIME_TYPE = 7600101,
    IMAGE_UNKNOWN_MIME_TYPE = 7600102,
    IMAGE_TOO_LARGE = 7600103,
    IMAGE_GET_IMAGE_DATA_FAILED = 7600104,
    IMAGE_DMA_NOT_EXIST = 7600173,
    IMAGE_DMA_OPERATION_FAILED = 7600174,
    IMAGE_UNSUPPORTED_OPERATION = 7600201,
    IMAGE_UNSUPPORTED_METADATA = 7600202,
    IMAGE_UNSUPPORTED_CONVERSION = 7600203,
    IMAGE_INVALID_REGION = 7600204,
    IMAGE_UNSUPPORTED_MEMORY_FORMAT = 7600205,
    IMAGE_INVALID_PARAMETER = 7600206,
    IMAGE_UNSUPPORTED_DATA_FORMAT = 7600207,
    IMAGE_ALLOC_FAILED = 7600301,
    IMAGE_COPY_FAILED = 7600302,
    IMAGE_LOCK_UNLOCK_FAILED = 7600303,
    IMAGE_INIT_FAILED = 7600304,
    IMAGE_CREATE_PIXELMAP_FAILED = 7600305,
    IMAGE_ALLOCATOR_MODE_UNSUPPORTED = 7600501,
    IMAGE_UNKNOWN_ERROR = 7600901,
    IMAGE_BAD_SOURCE = 7700101,
    IMAGE_SOURCE_UNSUPPORTED_MIME_TYPE = 7700102,
    IMAGE_SOURCE_TOO_LARGE = 7700103,
    IMAGE_SOURCE_UNSUPPORTED_ALLOCATOR_TYPE = 7700201,
    IMAGE_SOURCE_UNSUPPORTED_METADATA = 7700202,
    IMAGE_SOURCE_UNSUPPORTED_OPTIONS = 7700203,
    IMAGE_SOURCE_INVALID_PARAMETER = 7700204,
    IMAGE_DECODE_FAILED = 7700301,
    IMAGE_SOURCE_ALLOC_FAILED = 7700302,
    IMAGE_PACKER_INVALID_PARAMETER = 7800202,
    IMAGE_ENCODE_FAILED = 7800301,
    IMAGE_RECEIVER_INVALID_PARAMETER = 7900201
} Image_ErrorCode;

typedef struct Image_Size
{
    uint32_t width;
    uint32_t height;
} Image_Size;

typedef struct OH_ImageNative OH_ImageNative;
typedef struct OH_NativeBuffer OH_NativeBuffer;

Image_ErrorCode OH_ImageNative_GetImageSize(OH_ImageNative *image, Image_Size *size);
Image_ErrorCode OH_ImageNative_GetTimestamp(OH_ImageNative *image, int64_t *timestamp);
Image_ErrorCode OH_ImageNative_GetComponentTypes(OH_ImageNative *image, uint32_t **types, size_t *typeSize);
Image_ErrorCode OH_ImageNative_GetRowStride(OH_ImageNative *image, uint32_t componentType, int32_t *rowStride);
Image_ErrorCode OH_ImageNative_GetBufferSize(OH_ImageNative *image, uint32_t componentType, size_t *size);
Image_ErrorCode OH_ImageNative_GetByteBuffer(OH_ImageNative *image, uint32_t componentType, OH_NativeBuffer **nativeBuffer);
Image_ErrorCode OH_ImageNative_Release(OH_ImageNative *image);

/* native_buffer.h */
int32_t OH_NativeBuffer_Map(OH_NativeBuffer *buffer, void **virAddr);
int32_t OH_NativeBuffer_Unmap(OH_NativeBuffer *buffer);

#endif /* fake_image_native_h_ */
