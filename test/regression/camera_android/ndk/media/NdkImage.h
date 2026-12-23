/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the Android media API that SDL uses. SDL loads the functions at runtime. */
#ifndef fake_NdkImage_h_
#define fake_NdkImage_h_

#include <stdint.h>

typedef enum
{
    AMEDIA_OK = 0,
    AMEDIACODEC_ERROR_INSUFFICIENT_RESOURCE = 1100,
    AMEDIACODEC_ERROR_RECLAIMED = 1101,
    AMEDIA_ERROR_UNKNOWN = -10000,
    AMEDIA_ERROR_MALFORMED = -10001,
    AMEDIA_ERROR_UNSUPPORTED = -10002,
    AMEDIA_ERROR_INVALID_OBJECT = -10003,
    AMEDIA_ERROR_INVALID_PARAMETER = -10004,
    AMEDIA_ERROR_INVALID_OPERATION = -10005,
    AMEDIA_ERROR_END_OF_STREAM = -10006,
    AMEDIA_ERROR_IO = -10007,
    AMEDIA_ERROR_WOULD_BLOCK = -10008,
    AMEDIA_DRM_NOT_PROVISIONED = -20001,
    AMEDIA_DRM_RESOURCE_BUSY = -20002,
    AMEDIA_DRM_DEVICE_REVOKED = -20003,
    AMEDIA_DRM_SHORT_BUFFER = -20004,
    AMEDIA_DRM_SESSION_NOT_OPENED = -20005,
    AMEDIA_DRM_TAMPER_DETECTED = -20006,
    AMEDIA_DRM_VERIFY_FAILED = -20007,
    AMEDIA_DRM_NEED_KEY = -20008,
    AMEDIA_DRM_LICENSE_EXPIRED = -20009,
    AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE = -30001,
    AMEDIA_IMGREADER_MAX_IMAGES_ACQUIRED = -30002,
    AMEDIA_IMGREADER_CANNOT_LOCK_IMAGE = -30003,
    AMEDIA_IMGREADER_CANNOT_UNLOCK_IMAGE = -30004,
    AMEDIA_IMGREADER_IMAGE_NOT_LOCKED = -30005
} media_status_t;

enum
{
    AIMAGE_FORMAT_RGBA_8888 = 0x1,
    AIMAGE_FORMAT_RGBX_8888 = 0x2,
    AIMAGE_FORMAT_RGB_888 = 0x3,
    AIMAGE_FORMAT_RGB_565 = 0x4,
    AIMAGE_FORMAT_RGBA_FP16 = 0x16,
    AIMAGE_FORMAT_YUV_420_888 = 0x23
};

typedef struct AImage AImage;

#endif /* fake_NdkImage_h_ */
