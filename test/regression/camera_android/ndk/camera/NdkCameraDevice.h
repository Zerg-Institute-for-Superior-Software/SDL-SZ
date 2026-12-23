/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the Android camera API that SDL uses. SDL loads the functions at runtime. */
#ifndef fake_NdkCameraDevice_h_
#define fake_NdkCameraDevice_h_

#include <stdint.h>

typedef enum
{
    ACAMERA_OK = 0,
    ACAMERA_ERROR_UNKNOWN = -10000,
    ACAMERA_ERROR_INVALID_PARAMETER = -10001,
    ACAMERA_ERROR_CAMERA_DISCONNECTED = -10002,
    ACAMERA_ERROR_NOT_ENOUGH_MEMORY = -10003,
    ACAMERA_ERROR_METADATA_NOT_FOUND = -10004,
    ACAMERA_ERROR_CAMERA_DEVICE = -10005,
    ACAMERA_ERROR_CAMERA_SERVICE = -10006,
    ACAMERA_ERROR_SESSION_CLOSED = -10007,
    ACAMERA_ERROR_INVALID_OPERATION = -10008,
    ACAMERA_ERROR_STREAM_CONFIGURE_FAIL = -10009,
    ACAMERA_ERROR_CAMERA_IN_USE = -10010,
    ACAMERA_ERROR_MAX_CAMERA_IN_USE = -10011,
    ACAMERA_ERROR_CAMERA_DISABLED = -10012,
    ACAMERA_ERROR_PERMISSION_DENIED = -10013,
    ACAMERA_ERROR_UNSUPPORTED_OPERATION = -10014
} camera_status_t;

typedef struct ANativeWindow ANativeWindow;
typedef ANativeWindow ACameraWindowType;

/* NdkCameraMetadata.h */

typedef struct ACameraMetadata ACameraMetadata;

typedef struct ACameraMetadata_const_entry
{
    uint32_t tag;
    uint8_t type;
    uint32_t count;
    union
    {
        const uint8_t *u8;
        const int32_t *i32;
        const float *f;
        const int64_t *i64;
        const double *d;
    } data;
} ACameraMetadata_const_entry;

enum
{
    ACAMERA_LENS_FACING = 0x80005,
    ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS = 0xd000a,
    ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS = 0xd000b,
    ACAMERA_SENSOR_ORIENTATION = 0xe000e,
    ACAMERA_INFO_VERSION = 0x150001
};

enum
{
    ACAMERA_LENS_FACING_FRONT = 0,
    ACAMERA_LENS_FACING_BACK = 1
};

enum
{
    ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT = 0,
    ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_INPUT = 1
};

/* NdkCaptureRequest.h */

typedef struct ACameraOutputTarget ACameraOutputTarget;
typedef struct ACaptureRequest ACaptureRequest;

/* NdkCameraCaptureSession.h */

typedef struct ACameraCaptureSession ACameraCaptureSession;
typedef struct ACameraCaptureSession_captureCallbacks ACameraCaptureSession_captureCallbacks;

typedef void (*ACameraCaptureSession_stateCallback)(void *context, ACameraCaptureSession *session);

typedef struct ACameraCaptureSession_stateCallbacks
{
    void *context;
    ACameraCaptureSession_stateCallback onClosed;
    ACameraCaptureSession_stateCallback onReady;
    ACameraCaptureSession_stateCallback onActive;
} ACameraCaptureSession_stateCallbacks;

/* NdkCameraDevice.h */

typedef struct ACameraDevice ACameraDevice;
typedef struct ACaptureSessionOutput ACaptureSessionOutput;
typedef struct ACaptureSessionOutputContainer ACaptureSessionOutputContainer;

typedef void (*ACameraDevice_StateCallback)(void *context, ACameraDevice *device);
typedef void (*ACameraDevice_ErrorStateCallback)(void *context, ACameraDevice *device, int error);

typedef struct ACameraDevice_StateCallbacks
{
    void *context;
    ACameraDevice_StateCallback onDisconnected;
    ACameraDevice_ErrorStateCallback onError;
} ACameraDevice_StateCallbacks;

typedef enum
{
    TEMPLATE_PREVIEW = 1,
    TEMPLATE_STILL_CAPTURE = 2,
    TEMPLATE_RECORD = 3
} ACameraDevice_request_template;

#endif /* fake_NdkCameraDevice_h_ */
