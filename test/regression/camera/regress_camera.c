/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the camera subsystem on a fake backend, which is defined here in place of the dummy driver. */

#include "SDL_internal.h"
#include "thread/SDL_systhread.h"

#undef SDL_CAMERA_DRIVER_V4L2
#undef SDL_CAMERA_DRIVER_PIPEWIRE
#undef SDL_CAMERA_DRIVER_COREMEDIA
#undef SDL_CAMERA_DRIVER_ANDROID
#undef SDL_CAMERA_DRIVER_OPENHARMONY
#undef SDL_CAMERA_DRIVER_EMSCRIPTEN
#undef SDL_CAMERA_DRIVER_MEDIAFOUNDATION
#undef SDL_CAMERA_DRIVER_VITA
#undef SDL_CAMERA_DRIVER_DUMMY
#define SDL_CAMERA_DRIVER_DUMMY 1

/* What SDL_camera.c calls goes through these */

static bool no_threads; /* SDL_CreateThread() fails */

static SDL_Thread *TestCreateThread(SDL_ThreadFunction fn, const char *name, void *data)
{
    return no_threads ? NULL : SDL_CreateThread(fn, name, data);
}

#undef SDL_CreateThread
#define SDL_CreateThread TestCreateThread

#include "camera/SDL_camera.c"

#include "regression.h"

/* An allocator that can run out of memory */

static bool out_of_memory;

static void *SDLCALL TestMalloc(size_t size)
{
    return out_of_memory ? NULL : malloc(size);
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    return out_of_memory ? NULL : calloc(nmemb, size);
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    return out_of_memory ? NULL : realloc(mem, size);
}

static void SDLCALL TestFree(void *mem)
{
    free(mem);
}

/* The backend */

typedef enum FakeFailure
{
    FAILURE_NONE,
    FAILURE_BEFORE_OPEN,  /* OpenDevice fails before it has allocated anything */
    FAILURE_DURING_OPEN,  /* OpenDevice fails after that, CloseDevice has to clean up */
    FAILURE_OF_MEMORY,    /* there is no memory left after OpenDevice */
    FAILURE_OF_THREAD     /* the camera's thread can't be created after OpenDevice */
} FakeFailure;

typedef struct FakeCamera
{
    const char *name;
    SDL_CameraSpec spec;  /* the only one that it supports */
    Uint8 *pixels;        /* the picture that it takes */
    int pitch;

    FakeFailure failure;  /* what goes wrong when it is opened */
    SDL_AtomicInt lost;   /* somebody has pulled the plug */

    SDL_Camera *device;   /* NULL if SDL doesn't know it, or not any longer */
    int num_opened;
    int num_closed;
    int num_freed;
} FakeCamera;

struct SDL_PrivateCameraData
{
    FakeCamera *camera;
};

static bool FAKE_OpenDevice(SDL_Camera *device, SDL_CameraSpec *spec)
{
    FakeCamera *camera = (FakeCamera *)device->handle;

    if (camera->failure == FAILURE_BEFORE_OPEN) {
        return SDL_SetError("The camera is in use");
    }

    device->hidden = (struct SDL_PrivateCameraData *)SDL_calloc(1, sizeof(*device->hidden));
    REQUIRE(device->hidden != NULL);
    device->hidden->camera = camera;
    camera->num_opened++;

    if (camera->failure == FAILURE_DURING_OPEN) {
        return SDL_SetError("The camera is in use");
    }

    SDL_CameraPermissionOutcome(device, true);
    out_of_memory = (camera->failure == FAILURE_OF_MEMORY);
    no_threads = (camera->failure == FAILURE_OF_THREAD);
    return true;
}

static void FAKE_CloseDevice(SDL_Camera *device)
{
    if (device->hidden) {
        device->hidden->camera->num_closed++;
        SDL_free(device->hidden);
        device->hidden = NULL;
    }
}

static bool FAKE_WaitDevice(SDL_Camera *device)
{
    SDL_Delay(1);
    return true;
}

static SDL_CameraFrameResult FAKE_AcquireFrame(SDL_Camera *device, SDL_Surface *frame, Uint64 *timestampNS, float *rotation)
{
    FakeCamera *camera = device->hidden->camera;

    if (SDL_GetAtomicInt(&camera->lost)) {
        return SDL_CAMERA_FRAME_ERROR;
    }
    frame->pixels = camera->pixels;
    frame->pitch = camera->pitch;
    *timestampNS = SDL_GetTicksNS();
    return SDL_CAMERA_FRAME_READY;
}

static void FAKE_ReleaseFrame(SDL_Camera *device, SDL_Surface *frame)
{
}

static void FAKE_FreeDeviceHandle(SDL_Camera *device)
{
    FakeCamera *camera = (FakeCamera *)device->handle;

    camera->device = NULL;
    camera->num_freed++;
}

static void FAKE_DetectDevices(void)
{
}

static void FAKE_Deinitialize(void)
{
}

static bool FAKE_Init(SDL_CameraDriverImpl *impl)
{
    impl->DetectDevices = FAKE_DetectDevices;
    impl->OpenDevice = FAKE_OpenDevice;
    impl->CloseDevice = FAKE_CloseDevice;
    impl->WaitDevice = FAKE_WaitDevice;
    impl->AcquireFrame = FAKE_AcquireFrame;
    impl->ReleaseFrame = FAKE_ReleaseFrame;
    impl->FreeDeviceHandle = FAKE_FreeDeviceHandle;
    impl->Deinitialize = FAKE_Deinitialize;
    return true;
}

CameraBootStrap DUMMYCAMERA_bootstrap = {
    "fake", "Fake backend for regression tests", FAKE_Init, false
};

/* Helpers */

static void StartCameras(void)
{
    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "fake", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
}

static SDL_CameraID PlugCamera(FakeCamera *camera)
{
    size_t size, pitch;

    REQUIRE(SDL_CalculateSurfaceSize(camera->spec.format, camera->spec.width, camera->spec.height, &size, &pitch, false));
    if (!camera->pixels) {
        camera->pixels = (Uint8 *)SDL_malloc(size);
        REQUIRE(camera->pixels != NULL);
        SDL_memset(camera->pixels, 0x50, size);
        camera->pitch = (int)pitch;
    }
    camera->device = SDL_AddCamera(camera->name, SDL_CAMERA_POSITION_UNKNOWN, 1, &camera->spec, camera);
    REQUIRE(camera->device != NULL);
    return camera->device->instance_id;
}

/* Drops all events and returns how many of them had this type */
static int CountEvents(Uint32 type)
{
    SDL_Event event;
    int result = 0;

    while (SDL_PollEvent(&event)) {
        if (event.type == type) {
            result++;
        }
    }
    return result;
}

static bool IsCameraListed(SDL_CameraID id)
{
    bool result = false;
    int i, count = 0;
    SDL_CameraID *ids = SDL_GetCameras(&count);

    REQUIRE(ids != NULL);
    for (i = 0; i < count; i++) {
        if (ids[i] == id) {
            result = true;
        }
    }
    SDL_free(ids);
    return result;
}

static SDL_Surface *WaitForFrame(SDL_Camera *device)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    SDL_Surface *frame;

    while ((frame = SDL_AcquireCameraFrame(device, NULL)) == NULL && SDL_GetTicks() < end) {
        SDL_Delay(1);
    }
    return frame;
}

/* The tests */

static void CheckFailedOpen(FakeFailure failure)
{
    FakeCamera camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } };
    SDL_CameraID id;
    SDL_Camera *device;
    SDL_Surface *frame;

    StartCameras();
    id = PlugCamera(&camera);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_ADDED), 1);

    camera.failure = failure;
    device = SDL_OpenCamera(id, NULL);
    out_of_memory = false;
    no_threads = false;
    CHECK(device == NULL);
    CHECK_INT(camera.num_opened, (failure == FAILURE_BEFORE_OPEN) ? 0 : 1);
    CHECK_INT(camera.num_closed, camera.num_opened);

    /* it's still connected, so nothing has changed for the app */
    CHECK_INT(camera.num_freed, 0);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 0);
    REQUIRE(IsCameraListed(id));
    CHECK(SDL_strcmp(SDL_GetCameraName(id), "Camera") == 0);

    /* and it can be used when the problem is gone */
    camera.failure = FAILURE_NONE;
    device = SDL_OpenCamera(id, NULL);
    REQUIRE(device != NULL);
    frame = WaitForFrame(device);
    CHECK(frame != NULL);
    SDL_ReleaseCameraFrame(device, frame);
    SDL_CloseCamera(device);
    CHECK_INT(camera.num_closed, camera.num_opened);
    CHECK_INT(camera.num_freed, 0);
    CHECK(IsCameraListed(id));

    /* nothing holds it any longer after it was unplugged */
    SDL_CameraDisconnected(camera.device);
    CHECK_INT(camera.num_freed, 1);
    CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 1);
    CHECK(!IsCameraListed(id));

    SDL_Quit();
    CHECK_INT(camera.num_freed, 1);
    SDL_free(camera.pixels);
}

static void failed_open_before_backend(void)
{
    CheckFailedOpen(FAILURE_BEFORE_OPEN);
}

static void failed_open_in_backend(void)
{
    CheckFailedOpen(FAILURE_DURING_OPEN);
}

static void failed_open_without_surfaces(void)
{
    CheckFailedOpen(FAILURE_OF_MEMORY);
}

static void failed_open_without_thread(void)
{
    CheckFailedOpen(FAILURE_OF_THREAD);
}

static const RegressionCase cases[] = {
    { "failed_open_before_backend", failed_open_before_backend },
    { "failed_open_in_backend", failed_open_in_backend },
    { "failed_open_without_surfaces", failed_open_without_surfaces },
    { "failed_open_without_thread", failed_open_without_thread },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    return RunRegressionCases(argc, argv, cases);
}
