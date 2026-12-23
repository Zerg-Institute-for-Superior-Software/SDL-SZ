/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The OpenHarmony camera backend, with a fake camera service. It takes the place of the dummy driver. */

#include "SDL_internal.h"

typedef void (SDLCALL *PermissionCallback)(void *userdata, const char *permission, bool granted);
static bool RequestPermission(const char *permission, PermissionCallback cb, void *userdata);
static SDL_DisplayOrientation GetOrientation(void);

/* Only declare what the backend uses */
#define SDL_openharmony_h
#undef SDL_RequestOpenHarmonyPermission
#define SDL_RequestOpenHarmonyPermission RequestPermission
#define SDL_GetOpenHarmonyDeviceCurrentOrientation GetOrientation

#define SDL_CAMERA_DRIVER_OPENHARMONY 1
#define OPENHARMONYCAMERA_bootstrap DUMMYCAMERA_bootstrap

#include "../../../src/camera/openharmony/SDL_camera_openharmony.c"

#include "../regression.h"

#define CAMERA_W 16
#define CAMERA_H 8
#define SURFACE_ID 12345

/* The service has one camera, and only one app can use it at a time */

struct Camera_Input
{
    CameraInput_Callbacks callbacks;
    bool open;
    bool lost;
};

struct OH_ImageReceiverNative
{
    OH_ImageReceiver_OnCallback callback;
};

static int the_object; /* stands for all objects that nobody looks into */
static char camera_id[] = "0";
static Camera_Device the_device = { camera_id, CAMERA_POSITION_BACK };
static CameraManager_Callbacks manager_callbacks;
static Camera_Input *user; /* our connection to the camera, if we use it */
static OH_ImageReceiverNative *receiver;
static int num_inputs;
static int num_receivers;

static void ReportStatus(Camera_Status status)
{
    if (manager_callbacks.onCameraStatus) {
        Camera_StatusInfo info;

        info.camera = &the_device;
        info.status = status;
        manager_callbacks.onCameraStatus((Camera_Manager *)&the_object, &info);
    }
}

static bool RequestPermission(const char *permission, PermissionCallback cb, void *userdata)
{
    CHECK(SDL_strcmp(permission, "ohos.permission.CAMERA") == 0);
    cb(userdata, permission, true);
    return true;
}

static SDL_DisplayOrientation GetOrientation(void)
{
    return SDL_ORIENTATION_PORTRAIT;
}

Camera_ErrorCode OH_Camera_GetCameraManager(Camera_Manager **manager)
{
    *manager = (Camera_Manager *)&the_object;
    return CAMERA_OK;
}

Camera_ErrorCode OH_Camera_DeleteCameraManager(Camera_Manager *manager)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_RegisterCallback(Camera_Manager *manager, CameraManager_Callbacks *callback)
{
    manager_callbacks = *callback;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_UnregisterCallback(Camera_Manager *manager, CameraManager_Callbacks *callback)
{
    SDL_zero(manager_callbacks);
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_GetSupportedCameras(Camera_Manager *manager, Camera_Device **cameras, uint32_t *size)
{
    *cameras = &the_device;
    *size = 1;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_DeleteSupportedCameras(Camera_Manager *manager, Camera_Device *cameras, uint32_t size)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_GetSupportedSceneModes(Camera_Device *camera, Camera_SceneMode **modes, uint32_t *size)
{
    static Camera_SceneMode result[] = { NORMAL_PHOTO, NORMAL_VIDEO };

    *modes = result;
    *size = SDL_arraysize(result);
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_DeleteSceneModes(Camera_Manager *manager, Camera_SceneMode *modes)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_GetSupportedCameraOutputCapabilityWithSceneMode(Camera_Manager *manager, const Camera_Device *camera, Camera_SceneMode mode, Camera_OutputCapability **capability)
{
    static Camera_Profile profile = { CAMERA_FORMAT_RGBA_8888, { CAMERA_W, CAMERA_H } };
    static Camera_Profile *profiles[] = { &profile };
    static Camera_OutputCapability result = { profiles, 1 };

    CHECK_INT(mode, NORMAL_VIDEO);
    *capability = &result;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_DeleteSupportedCameraOutputCapability(Camera_Manager *manager, Camera_OutputCapability *capability)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_CreateCameraInput(Camera_Manager *manager, const Camera_Device *camera, Camera_Input **input)
{
    CHECK(SDL_strcmp(camera->cameraId, camera_id) == 0);
    *input = (Camera_Input *)calloc(1, sizeof(**input));
    REQUIRE(*input != NULL);
    ++num_inputs;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_CreatePreviewOutput(Camera_Manager *manager, const Camera_Profile *profile, const char *surface, Camera_PreviewOutput **output)
{
    CHECK_INT(profile->format, CAMERA_FORMAT_RGBA_8888);
    CHECK_INT(profile->size.width, CAMERA_W);
    CHECK_INT(profile->size.height, CAMERA_H);
    CHECK_INT(SDL_atoi(surface), SURFACE_ID);
    *output = (Camera_PreviewOutput *)&the_object;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraManager_CreateCaptureSession(Camera_Manager *manager, Camera_CaptureSession **session)
{
    *session = (Camera_CaptureSession *)&the_object;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraDevice_GetCameraOrientation(Camera_Device *camera, uint32_t *orientation)
{
    *orientation = 90;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraInput_RegisterCallback(Camera_Input *input, CameraInput_Callbacks *callback)
{
    input->callbacks = *callback;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraInput_Open(Camera_Input *input)
{
    CHECK(user == NULL);
    user = input;
    input->open = true;
    ReportStatus(CAMERA_STATUS_UNAVAILABLE);
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraInput_Close(Camera_Input *input)
{
    if (input == user) {
        user = NULL;
    }
    if (input->open && !input->lost) {
        ReportStatus(CAMERA_STATUS_AVAILABLE);
    }
    input->open = false;
    return CAMERA_OK;
}

Camera_ErrorCode OH_CameraInput_Release(Camera_Input *input)
{
    --num_inputs;
    free(input);
    return CAMERA_OK;
}

Camera_ErrorCode OH_PreviewOutput_RegisterCallback(Camera_PreviewOutput *output, PreviewOutput_Callbacks *callback)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_PreviewOutput_Stop(Camera_PreviewOutput *output)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_PreviewOutput_Release(Camera_PreviewOutput *output)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_SetSessionMode(Camera_CaptureSession *session, Camera_SceneMode mode)
{
    CHECK_INT(mode, NORMAL_VIDEO);
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_BeginConfig(Camera_CaptureSession *session)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_AddInput(Camera_CaptureSession *session, Camera_Input *input)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_AddPreviewOutput(Camera_CaptureSession *session, Camera_PreviewOutput *output)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_CommitConfig(Camera_CaptureSession *session)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_Start(Camera_CaptureSession *session)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_Stop(Camera_CaptureSession *session)
{
    return CAMERA_OK;
}

Camera_ErrorCode OH_CaptureSession_Release(Camera_CaptureSession *session)
{
    return CAMERA_OK;
}

Image_ErrorCode OH_ImageReceiverOptions_Create(OH_ImageReceiverOptions **options)
{
    *options = (OH_ImageReceiverOptions *)&the_object;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverOptions_SetSize(OH_ImageReceiverOptions *options, Image_Size size)
{
    CHECK_INT(size.width, CAMERA_W);
    CHECK_INT(size.height, CAMERA_H);
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverOptions_SetCapacity(OH_ImageReceiverOptions *options, int32_t capacity)
{
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverOptions_Release(OH_ImageReceiverOptions *options)
{
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverNative_Create(OH_ImageReceiverOptions *options, OH_ImageReceiverNative **result)
{
    receiver = (OH_ImageReceiverNative *)calloc(1, sizeof(*receiver));
    REQUIRE(receiver != NULL);
    *result = receiver;
    ++num_receivers;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverNative_GetReceivingSurfaceId(OH_ImageReceiverNative *this_receiver, uint64_t *surface)
{
    *surface = SURFACE_ID;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverNative_ReadNextImage(OH_ImageReceiverNative *this_receiver, OH_ImageNative **image)
{
    *image = (OH_ImageNative *)&the_object;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverNative_On(OH_ImageReceiverNative *this_receiver, OH_ImageReceiver_OnCallback callback)
{
    this_receiver->callback = callback;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageReceiverNative_Release(OH_ImageReceiverNative *old_receiver)
{
    if (receiver == old_receiver) {
        receiver = NULL;
    }
    --num_receivers;
    free(old_receiver);
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetImageSize(OH_ImageNative *image, Image_Size *size)
{
    size->width = CAMERA_W;
    size->height = CAMERA_H;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetTimestamp(OH_ImageNative *image, int64_t *timestamp)
{
    *timestamp = 1000;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetComponentTypes(OH_ImageNative *image, uint32_t **types, size_t *size)
{
    REQUIRE(*size >= 1);
    (*types)[0] = 1;
    *size = 1;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetRowStride(OH_ImageNative *image, uint32_t component, int32_t *stride)
{
    *stride = CAMERA_W * 4;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetBufferSize(OH_ImageNative *image, uint32_t component, size_t *size)
{
    *size = CAMERA_W * CAMERA_H * 4;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_GetByteBuffer(OH_ImageNative *image, uint32_t component, OH_NativeBuffer **buffer)
{
    *buffer = (OH_NativeBuffer *)&the_object;
    return IMAGE_SUCCESS;
}

Image_ErrorCode OH_ImageNative_Release(OH_ImageNative *image)
{
    return IMAGE_SUCCESS;
}

int32_t OH_NativeBuffer_Map(OH_NativeBuffer *buffer, void **address)
{
    static uint8_t pixels[CAMERA_W * CAMERA_H * 4];

    SDL_memset(pixels, 0x50, sizeof(pixels));
    *address = pixels;
    return 0;
}

int32_t OH_NativeBuffer_Unmap(OH_NativeBuffer *buffer)
{
    return 0;
}

/* Another app with a higher priority takes the camera from us */
static void LoseCamera(void)
{
    Camera_Input *input = user;

    REQUIRE(input != NULL);
    input->lost = true;
    user = NULL;
    input->callbacks.onError(input, CAMERA_DEVICE_PREEMPTED);
}

/* Helpers */

static int CountEvents(Uint32 type)
{
    SDL_Event event;
    int result = 0;

    while (SDL_PollEvent(&event)) {
        if (event.type == type) {
            ++result;
        }
    }
    return result;
}

/* Returns the only camera besides this one, or 0 */
static SDL_CameraID GetOtherCamera(SDL_CameraID id)
{
    SDL_CameraID result = 0;
    int i, count = 0, others = 0;
    SDL_CameraID *ids = SDL_GetCameras(&count);

    REQUIRE(ids != NULL);
    for (i = 0; i < count; ++i) {
        if (ids[i] != id) {
            result = ids[i];
            ++others;
        }
    }
    SDL_free(ids);
    CHECK(others <= 1);
    return result;
}

static void CheckCapture(SDL_Camera *camera)
{
    SDL_Surface *frame;
    int i;

    REQUIRE(receiver != NULL && receiver->callback != NULL);
    for (i = 0; i < 2; ++i) { /* SDL drops the first one */
        receiver->callback(receiver);
    }
    frame = SDL_AcquireCameraFrame(camera, NULL);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->w, CAMERA_W);
    CHECK_INT(frame->h, CAMERA_H);
    CHECK_INT(*(const Uint8 *)frame->pixels, 0x50);
    SDL_ReleaseCameraFrame(camera, frame);
}

/* The tests */

/* The user goes to another app that uses the camera, and comes back. SDL has to report a new camera then, even if
   the app hasn't had the chance to close the lost one yet. */
static void available_while_open(void)
{
    SDL_CameraID id, new_id;
    SDL_Camera *camera, *new_camera;

    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "ohcamera", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
    id = GetOtherCamera(0);
    REQUIRE(id != 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    /* The camera stays the same if we use it and close it */
    camera = SDL_OpenCamera(id, NULL);
    REQUIRE(camera != NULL);
    CheckCapture(camera);
    SDL_CloseCamera(camera);
    CHECK(GetOtherCamera(0) == id);

    camera = SDL_OpenCamera(id, NULL);
    REQUIRE(camera != NULL);
    CheckCapture(camera);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 0);

    LoseCamera();
    CHECK(GetOtherCamera(id) == 0);
    ReportStatus(CAMERA_STATUS_AVAILABLE);
    CHECK(GetOtherCamera(id) != 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    /* The lost camera isn't confused with the new one */
    ReportStatus(CAMERA_STATUS_UNAVAILABLE);
    CHECK(GetOtherCamera(id) == 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 1);
    ReportStatus(CAMERA_STATUS_AVAILABLE);
    ReportStatus(CAMERA_STATUS_AVAILABLE);
    new_id = GetOtherCamera(id);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    SDL_CloseCamera(camera);
    REQUIRE(new_id != 0);
    CHECK(GetOtherCamera(0) == new_id);
    new_camera = SDL_OpenCamera(new_id, NULL);
    REQUIRE(new_camera != NULL);
    CheckCapture(new_camera);
    SDL_CloseCamera(new_camera);

    CHECK_INT(num_inputs, 0);
    CHECK_INT(num_receivers, 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "available_while_open", available_while_open },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
