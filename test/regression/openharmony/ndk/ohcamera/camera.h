/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the OpenHarmony camera API that SDL uses. The test has the functions. */
#ifndef fake_ohcamera_camera_h_
#define fake_ohcamera_camera_h_

#include <stdint.h>

typedef enum Camera_ErrorCode
{
    CAMERA_OK = 0,
    CAMERA_INVALID_ARGUMENT = 7400101,
    CAMERA_OPERATION_NOT_ALLOWED = 7400102,
    CAMERA_SESSION_NOT_CONFIG = 7400103,
    CAMERA_SESSION_NOT_RUNNING = 7400104,
    CAMERA_SESSION_CONFIG_LOCKED = 7400105,
    CAMERA_DEVICE_SETTING_LOCKED = 7400106,
    CAMERA_CONFLICT_CAMERA = 7400107,
    CAMERA_DEVICE_DISABLED = 7400108,
    CAMERA_DEVICE_PREEMPTED = 7400109,
    CAMERA_UNRESOLVED_CONFLICTS_WITH_CURRENT_CONFIGURATIONS = 7400110,
    CAMERA_SERVICE_FATAL_ERROR = 7400201
} Camera_ErrorCode;

typedef enum Camera_Status
{
    CAMERA_STATUS_APPEAR = 0,
    CAMERA_STATUS_DISAPPEAR = 1,
    CAMERA_STATUS_AVAILABLE = 2,
    CAMERA_STATUS_UNAVAILABLE = 3
} Camera_Status;

typedef enum Camera_SceneMode
{
    NORMAL_PHOTO = 1,
    NORMAL_VIDEO = 2,
    SECURE_PHOTO = 12
} Camera_SceneMode;

typedef enum Camera_Position
{
    CAMERA_POSITION_UNSPECIFIED = 0,
    CAMERA_POSITION_BACK = 1,
    CAMERA_POSITION_FRONT = 2
} Camera_Position;

typedef enum Camera_Format
{
    CAMERA_FORMAT_RGBA_8888 = 3,
    CAMERA_FORMAT_YUV_420_SP = 1003,
    CAMERA_FORMAT_JPEG = 2000
} Camera_Format;

typedef struct Camera_Manager Camera_Manager;
typedef struct Camera_Input Camera_Input;
typedef struct Camera_CaptureSession Camera_CaptureSession;
typedef struct Camera_PreviewOutput Camera_PreviewOutput;

typedef struct Camera_Size
{
    uint32_t width;
    uint32_t height;
} Camera_Size;

typedef struct Camera_Profile
{
    Camera_Format format;
    Camera_Size size;
} Camera_Profile;

typedef struct Camera_OutputCapability
{
    Camera_Profile **previewProfiles;
    uint32_t previewProfilesSize;
} Camera_OutputCapability;

typedef struct Camera_Device
{
    char *cameraId;
    Camera_Position cameraPosition;
} Camera_Device;

typedef struct Camera_StatusInfo
{
    Camera_Device *camera;
    Camera_Status status;
} Camera_StatusInfo;

typedef void (*OH_CameraManager_StatusCallback)(Camera_Manager *cameraManager, Camera_StatusInfo *status);

typedef struct CameraManager_Callbacks
{
    OH_CameraManager_StatusCallback onCameraStatus;
} CameraManager_Callbacks;

typedef void (*OH_CameraInput_OnError)(const Camera_Input *cameraInput, Camera_ErrorCode errorCode);

typedef struct CameraInput_Callbacks
{
    OH_CameraInput_OnError onError;
} CameraInput_Callbacks;

typedef void (*OH_PreviewOutput_OnFrameStart)(Camera_PreviewOutput *previewOutput);
typedef void (*OH_PreviewOutput_OnFrameEnd)(Camera_PreviewOutput *previewOutput, int32_t frameCount);
typedef void (*OH_PreviewOutput_OnError)(Camera_PreviewOutput *previewOutput, Camera_ErrorCode errorCode);

typedef struct PreviewOutput_Callbacks
{
    OH_PreviewOutput_OnFrameStart onFrameStart;
    OH_PreviewOutput_OnFrameEnd onFrameEnd;
    OH_PreviewOutput_OnError onError;
} PreviewOutput_Callbacks;

Camera_ErrorCode OH_Camera_GetCameraManager(Camera_Manager **cameraManager);
Camera_ErrorCode OH_Camera_DeleteCameraManager(Camera_Manager *cameraManager);

Camera_ErrorCode OH_CameraManager_RegisterCallback(Camera_Manager *cameraManager, CameraManager_Callbacks *callback);
Camera_ErrorCode OH_CameraManager_UnregisterCallback(Camera_Manager *cameraManager, CameraManager_Callbacks *callback);
Camera_ErrorCode OH_CameraManager_GetSupportedCameras(Camera_Manager *cameraManager, Camera_Device **cameras, uint32_t *size);
Camera_ErrorCode OH_CameraManager_DeleteSupportedCameras(Camera_Manager *cameraManager, Camera_Device *cameras, uint32_t size);
Camera_ErrorCode OH_CameraManager_GetSupportedSceneModes(Camera_Device *camera, Camera_SceneMode **sceneModes, uint32_t *size);
Camera_ErrorCode OH_CameraManager_DeleteSceneModes(Camera_Manager *cameraManager, Camera_SceneMode *sceneModes);
Camera_ErrorCode OH_CameraManager_GetSupportedCameraOutputCapabilityWithSceneMode(Camera_Manager *cameraManager, const Camera_Device *camera, Camera_SceneMode sceneMode, Camera_OutputCapability **capability);
Camera_ErrorCode OH_CameraManager_DeleteSupportedCameraOutputCapability(Camera_Manager *cameraManager, Camera_OutputCapability *capability);
Camera_ErrorCode OH_CameraManager_CreateCameraInput(Camera_Manager *cameraManager, const Camera_Device *camera, Camera_Input **cameraInput);
Camera_ErrorCode OH_CameraManager_CreatePreviewOutput(Camera_Manager *cameraManager, const Camera_Profile *profile, const char *surfaceId, Camera_PreviewOutput **previewOutput);
Camera_ErrorCode OH_CameraManager_CreateCaptureSession(Camera_Manager *cameraManager, Camera_CaptureSession **captureSession);

Camera_ErrorCode OH_CameraDevice_GetCameraOrientation(Camera_Device *camera, uint32_t *orientation);

Camera_ErrorCode OH_CameraInput_RegisterCallback(Camera_Input *cameraInput, CameraInput_Callbacks *callback);
Camera_ErrorCode OH_CameraInput_Open(Camera_Input *cameraInput);
Camera_ErrorCode OH_CameraInput_Close(Camera_Input *cameraInput);
Camera_ErrorCode OH_CameraInput_Release(Camera_Input *cameraInput);

Camera_ErrorCode OH_PreviewOutput_RegisterCallback(Camera_PreviewOutput *previewOutput, PreviewOutput_Callbacks *callback);
Camera_ErrorCode OH_PreviewOutput_Stop(Camera_PreviewOutput *previewOutput);
Camera_ErrorCode OH_PreviewOutput_Release(Camera_PreviewOutput *previewOutput);

Camera_ErrorCode OH_CaptureSession_SetSessionMode(Camera_CaptureSession *session, Camera_SceneMode sceneMode);
Camera_ErrorCode OH_CaptureSession_BeginConfig(Camera_CaptureSession *session);
Camera_ErrorCode OH_CaptureSession_AddInput(Camera_CaptureSession *session, Camera_Input *cameraInput);
Camera_ErrorCode OH_CaptureSession_AddPreviewOutput(Camera_CaptureSession *session, Camera_PreviewOutput *previewOutput);
Camera_ErrorCode OH_CaptureSession_CommitConfig(Camera_CaptureSession *session);
Camera_ErrorCode OH_CaptureSession_Start(Camera_CaptureSession *session);
Camera_ErrorCode OH_CaptureSession_Stop(Camera_CaptureSession *session);
Camera_ErrorCode OH_CaptureSession_Release(Camera_CaptureSession *session);

#endif /* fake_ohcamera_camera_h_ */
