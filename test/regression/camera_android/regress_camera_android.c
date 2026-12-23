/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Android camera backend, with a fake camera service. It takes the place of the dummy driver. */

#include "SDL_internal.h"

#include <dlfcn.h>

static void *load_ndk_library(const char *name);
static void *load_ndk_function(void *library, const char *name);
static int unload_ndk_library(void *library);

#define dlopen(name, mode) load_ndk_library(name)
#define dlsym(library, name) load_ndk_function(library, name)
#define dlclose(library) unload_ndk_library(library)

/* SDL_android.h needs JNI, so only declare what the backend uses */
#define SDL_android_h
typedef void (SDLCALL *PermissionCallback)(void *userdata, const char *permission, bool granted);
static bool RequestPermission(const char *permission, PermissionCallback cb, void *userdata);
static SDL_DisplayOrientation GetOrientation(void);

#undef SDL_RequestAndroidPermission
#define SDL_RequestAndroidPermission RequestPermission
#define Android_JNI_GetDisplayCurrentOrientation GetOrientation

#define __ANDROID_API__ 21
#define SDL_CAMERA_DRIVER_ANDROID 1
#define ANDROIDCAMERA_bootstrap DUMMYCAMERA_bootstrap

#include "../../../src/camera/android/SDL_camera_android.c"

#include "../regression.h"

#define CAMERA_W 16
#define CAMERA_H 8

/* The service has one camera, and only one app can use it at a time */

struct ACameraDevice
{
    ACameraDevice_StateCallbacks callbacks;
    bool lost;
};

struct AImageReader
{
    AImageReader_ImageListener listener;
};

static int the_library;
static int the_object; /* stands for all objects that nobody looks into */
static ACameraManager_AvailabilityCallbacks availability;
static ACameraDevice *user;  /* our connection to the camera, if we use it */
static AImageReader *reader;
static int num_open_devices;
static int num_readers;

static bool RequestPermission(const char *permission, PermissionCallback cb, void *userdata)
{
    CHECK(SDL_strcmp(permission, "android.permission.CAMERA") == 0);
    cb(userdata, permission, true);
    return true;
}

static SDL_DisplayOrientation GetOrientation(void)
{
    return SDL_ORIENTATION_PORTRAIT;
}

static ACameraManager *ACameraManager_create(void)
{
    return (ACameraManager *)&the_object;
}

static void ACameraManager_delete(ACameraManager *manager)
{
}

static camera_status_t ACameraManager_registerAvailabilityCallback(ACameraManager *manager, const ACameraManager_AvailabilityCallbacks *callback)
{
    availability = *callback;
    /* This also reports the cameras that are there already */
    availability.onCameraAvailable(availability.context, "0");
    return ACAMERA_OK;
}

static camera_status_t ACameraManager_unregisterAvailabilityCallback(ACameraManager *manager, const ACameraManager_AvailabilityCallbacks *callback)
{
    SDL_zero(availability);
    return ACAMERA_OK;
}

static camera_status_t ACameraManager_getCameraIdList(ACameraManager *manager, ACameraIdList **list)
{
    static const char *ids[] = { "0" };
    static ACameraIdList result = { 1, ids };

    *list = &result;
    return ACAMERA_OK;
}

static void ACameraManager_deleteCameraIdList(ACameraIdList *list)
{
}

static camera_status_t ACameraManager_getCameraCharacteristics(ACameraManager *manager, const char *id, ACameraMetadata **metadata)
{
    CHECK(SDL_strcmp(id, "0") == 0);
    *metadata = (ACameraMetadata *)&the_object;
    return ACAMERA_OK;
}

static void ACameraMetadata_free(ACameraMetadata *metadata)
{
}

static camera_status_t ACameraMetadata_getConstEntry(const ACameraMetadata *metadata, uint32_t tag, ACameraMetadata_const_entry *entry)
{
    /* The metadata of a camera is one block of memory, so other values follow */
    static const int32_t configurations[64] = {
        AIMAGE_FORMAT_RGBA_8888, CAMERA_W, CAMERA_H, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT,
        AIMAGE_FORMAT_RGBA_8888, 32, 24, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_INPUT,
        AIMAGE_FORMAT_RGB_565, 8, 4, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT,
        3, 7, 5, 0
    };
    static const int num_configurations = 3;
    static const int64_t durations[] = { AIMAGE_FORMAT_RGBA_8888, CAMERA_W, CAMERA_H, 33333333 };
    static const int32_t orientation = 90;
    static const uint8_t facing = ACAMERA_LENS_FACING_BACK;

    SDL_zerop(entry);
    entry->tag = tag;
    switch (tag) {
    case ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS:
        entry->count = 4 * num_configurations; /* the number of integers */
        entry->data.i32 = configurations;
        break;
    case ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS:
        entry->count = SDL_arraysize(durations);
        entry->data.i64 = durations;
        break;
    case ACAMERA_SENSOR_ORIENTATION:
        entry->count = 1;
        entry->data.i32 = &orientation;
        break;
    case ACAMERA_LENS_FACING:
        entry->count = 1;
        entry->data.u8 = &facing;
        break;
    default:
        return ACAMERA_ERROR_METADATA_NOT_FOUND;
    }
    return ACAMERA_OK;
}

static camera_status_t ACameraManager_openCamera(ACameraManager *manager, const char *id, ACameraDevice_StateCallbacks *callbacks, ACameraDevice **device)
{
    CHECK(SDL_strcmp(id, "0") == 0);
    CHECK(user == NULL);
    user = (ACameraDevice *)calloc(1, sizeof(*user));
    REQUIRE(user != NULL);
    user->callbacks = *callbacks;
    *device = user;
    ++num_open_devices;
    availability.onCameraUnavailable(availability.context, id);
    return ACAMERA_OK;
}

static camera_status_t ACameraDevice_close(ACameraDevice *device)
{
    --num_open_devices;
    if (device == user) {
        user = NULL;
    }
    if (!device->lost && availability.onCameraAvailable) {
        availability.onCameraAvailable(availability.context, "0");
    }
    free(device);
    return ACAMERA_OK;
}

static camera_status_t ACameraDevice_createCaptureRequest(const ACameraDevice *device, ACameraDevice_request_template id, ACaptureRequest **request)
{
    *request = (ACaptureRequest *)&the_object;
    return ACAMERA_OK;
}

static camera_status_t ACameraDevice_createCaptureSession(ACameraDevice *device, const ACaptureSessionOutputContainer *outputs, const ACameraCaptureSession_stateCallbacks *callbacks, ACameraCaptureSession **session)
{
    *session = (ACameraCaptureSession *)&the_object;
    return ACAMERA_OK;
}

static camera_status_t ACameraCaptureSession_setRepeatingRequest(ACameraCaptureSession *session, ACameraCaptureSession_captureCallbacks *callbacks, int num_requests, ACaptureRequest **requests, int *id)
{
    return ACAMERA_OK;
}

static void ACameraCaptureSession_close(ACameraCaptureSession *session)
{
}

static void ACaptureRequest_free(ACaptureRequest *request)
{
}

static camera_status_t ACaptureRequest_addTarget(ACaptureRequest *request, const ACameraOutputTarget *output)
{
    return ACAMERA_OK;
}

static camera_status_t ACameraOutputTarget_create(ACameraWindowType *window, ACameraOutputTarget **output)
{
    *output = (ACameraOutputTarget *)&the_object;
    return ACAMERA_OK;
}

static void ACameraOutputTarget_free(ACameraOutputTarget *output)
{
}

static camera_status_t ACaptureSessionOutputContainer_create(ACaptureSessionOutputContainer **container)
{
    *container = (ACaptureSessionOutputContainer *)&the_object;
    return ACAMERA_OK;
}

static void ACaptureSessionOutputContainer_free(ACaptureSessionOutputContainer *container)
{
}

static camera_status_t ACaptureSessionOutputContainer_add(ACaptureSessionOutputContainer *container, const ACaptureSessionOutput *output)
{
    return ACAMERA_OK;
}

static camera_status_t ACaptureSessionOutput_create(ACameraWindowType *window, ACaptureSessionOutput **output)
{
    *output = (ACaptureSessionOutput *)&the_object;
    return ACAMERA_OK;
}

static void ACaptureSessionOutput_free(ACaptureSessionOutput *output)
{
}

static media_status_t AImageReader_new(int32_t width, int32_t height, int32_t format, int32_t max_images, AImageReader **result)
{
    CHECK_INT(width, CAMERA_W);
    CHECK_INT(height, CAMERA_H);
    CHECK_INT(format, AIMAGE_FORMAT_RGBA_8888);
    reader = (AImageReader *)calloc(1, sizeof(*reader));
    REQUIRE(reader != NULL);
    *result = reader;
    ++num_readers;
    return AMEDIA_OK;
}

static void AImageReader_delete(AImageReader *old_reader)
{
    if (reader == old_reader) {
        reader = NULL;
    }
    --num_readers;
    free(old_reader);
}

static media_status_t AImageReader_setImageListener(AImageReader *this_reader, AImageReader_ImageListener *listener)
{
    if (listener) {
        this_reader->listener = *listener;
    } else {
        SDL_zero(this_reader->listener);
    }
    return AMEDIA_OK;
}

static media_status_t AImageReader_getWindow(AImageReader *this_reader, ANativeWindow **window)
{
    *window = (ANativeWindow *)&the_object;
    return AMEDIA_OK;
}

static media_status_t AImageReader_acquireNextImage(AImageReader *this_reader, AImage **image)
{
    *image = (AImage *)&the_object;
    return AMEDIA_OK;
}

static void AImage_delete(AImage *image)
{
}

static media_status_t AImage_getTimestamp(const AImage *image, int64_t *timestamp)
{
    *timestamp = 1000;
    return AMEDIA_OK;
}

static media_status_t AImage_getNumberOfPlanes(const AImage *image, int32_t *num_planes)
{
    *num_planes = 1;
    return AMEDIA_OK;
}

static media_status_t AImage_getPlaneRowStride(const AImage *image, int plane, int32_t *stride)
{
    *stride = CAMERA_W * 4;
    return AMEDIA_OK;
}

static media_status_t AImage_getPlaneData(const AImage *image, int plane, uint8_t **data, int *length)
{
    static uint8_t pixels[CAMERA_W * CAMERA_H * 4];

    SDL_memset(pixels, 0x50, sizeof(pixels));
    *data = pixels;
    *length = sizeof(pixels);
    return AMEDIA_OK;
}

static media_status_t AImage_getWidth(const AImage *image, int32_t *width)
{
    *width = CAMERA_W;
    return AMEDIA_OK;
}

static media_status_t AImage_getHeight(const AImage *image, int32_t *height)
{
    *height = CAMERA_H;
    return AMEDIA_OK;
}

static void *load_ndk_library(const char *name)
{
    CHECK(SDL_strcmp(name, "libcamera2ndk.so") == 0 || SDL_strcmp(name, "libmediandk.so") == 0);
    return &the_library;
}

static int unload_ndk_library(void *library)
{
    CHECK(library == &the_library);
    return 0;
}

static void *load_ndk_function(void *library, const char *name)
{
#define FUNCTION(func)                    \
    if (SDL_strcmp(name, #func) == 0) {   \
        return (void *)(uintptr_t)func;   \
    }
    FUNCTION(ACameraManager_create)
    FUNCTION(ACameraManager_registerAvailabilityCallback)
    FUNCTION(ACameraManager_unregisterAvailabilityCallback)
    FUNCTION(ACameraManager_getCameraIdList)
    FUNCTION(ACameraManager_deleteCameraIdList)
    FUNCTION(ACameraCaptureSession_close)
    FUNCTION(ACaptureRequest_free)
    FUNCTION(ACameraOutputTarget_free)
    FUNCTION(ACameraDevice_close)
    FUNCTION(ACameraManager_delete)
    FUNCTION(ACaptureSessionOutputContainer_free)
    FUNCTION(ACaptureSessionOutput_free)
    FUNCTION(ACameraManager_openCamera)
    FUNCTION(ACameraDevice_createCaptureRequest)
    FUNCTION(ACameraDevice_createCaptureSession)
    FUNCTION(ACameraManager_getCameraCharacteristics)
    FUNCTION(ACameraMetadata_free)
    FUNCTION(ACameraMetadata_getConstEntry)
    FUNCTION(ACameraCaptureSession_setRepeatingRequest)
    FUNCTION(ACameraOutputTarget_create)
    FUNCTION(ACaptureRequest_addTarget)
    FUNCTION(ACaptureSessionOutputContainer_add)
    FUNCTION(ACaptureSessionOutputContainer_create)
    FUNCTION(ACaptureSessionOutput_create)
    FUNCTION(AImage_delete)
    FUNCTION(AImage_getTimestamp)
    FUNCTION(AImage_getNumberOfPlanes)
    FUNCTION(AImage_getPlaneRowStride)
    FUNCTION(AImage_getPlaneData)
    FUNCTION(AImageReader_acquireNextImage)
    FUNCTION(AImageReader_delete)
    FUNCTION(AImageReader_setImageListener)
    FUNCTION(AImageReader_getWindow)
    FUNCTION(AImageReader_new)
    FUNCTION(AImage_getWidth)
    FUNCTION(AImage_getHeight)
#undef FUNCTION
    return NULL;
}

/* Another app with a higher priority takes the camera from us */
static void LoseCamera(void)
{
    ACameraDevice *device = user;

    REQUIRE(device != NULL);
    device->lost = true;
    user = NULL;
    device->callbacks.onDisconnected(device->callbacks.context, device);
}

/* Another app opens or closes the camera while we don't use it */
static void OtherAppOpensCamera(void)
{
    availability.onCameraUnavailable(availability.context, "0");
}

static void OtherAppClosesCamera(void)
{
    availability.onCameraAvailable(availability.context, "0");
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

    REQUIRE(reader != NULL && reader->listener.onImageAvailable != NULL);
    for (i = 0; i < 2; ++i) { /* SDL drops the first one */
        reader->listener.onImageAvailable(reader->listener.context, reader);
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

    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "android", SDL_HINT_OVERRIDE);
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
    OtherAppClosesCamera();
    CHECK(GetOtherCamera(id) != 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    /* The lost camera isn't confused with the new one */
    OtherAppOpensCamera();
    CHECK(GetOtherCamera(id) == 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 1);
    OtherAppClosesCamera();
    OtherAppClosesCamera();
    new_id = GetOtherCamera(id);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    SDL_CloseCamera(camera);
    REQUIRE(new_id != 0);
    CHECK(GetOtherCamera(0) == new_id);
    new_camera = SDL_OpenCamera(new_id, NULL);
    REQUIRE(new_camera != NULL);
    CheckCapture(new_camera);
    SDL_CloseCamera(new_camera);

    CHECK_INT(num_open_devices, 0);
    CHECK_INT(num_readers, 0);
    SDL_Quit();
}

/* These are the ones in the camera's metadata, and nothing that comes after them in the memory */
static void supported_formats(void)
{
    SDL_CameraSpec **specs;
    int count = 0;

    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "android", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
    specs = SDL_GetCameraSupportedFormats(GetOtherCamera(0), &count);
    REQUIRE(specs != NULL);
    CHECK_INT(count, 2);
    REQUIRE(count >= 2);
    CHECK_INT(specs[0]->format, SDL_PIXELFORMAT_RGBA32);
    CHECK_INT(specs[0]->width, CAMERA_W);
    CHECK_INT(specs[0]->height, CAMERA_H);
    CHECK_INT(specs[1]->format, SDL_PIXELFORMAT_RGB565);
    CHECK_INT(specs[1]->width, 8);
    CHECK_INT(specs[1]->height, 4);
    SDL_free(specs);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "available_while_open", available_while_open },
    { "supported_formats", supported_formats },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
