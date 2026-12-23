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

static void (*conversion_hook)(void); /* called when a frame is about to be converted, without the lock of the camera */

static bool TestConvertPixelsAndColorspace(int width, int height,
                                           SDL_PixelFormat src_format, SDL_Colorspace src_colorspace, SDL_PropertiesID src_properties, const void *src, int src_pitch,
                                           SDL_PixelFormat dst_format, SDL_Colorspace dst_colorspace, SDL_PropertiesID dst_properties, void *dst, int dst_pitch)
{
    if (conversion_hook) {
        conversion_hook();
    }
    return SDL_ConvertPixelsAndColorspace(width, height,
                                          src_format, src_colorspace, src_properties, src, src_pitch,
                                          dst_format, dst_colorspace, dst_properties, dst, dst_pitch);
}

#undef SDL_ConvertPixelsAndColorspace
#define SDL_ConvertPixelsAndColorspace TestConvertPixelsAndColorspace

/* What another thread does before the list of cameras is locked to change it, or after it was unlocked */
static void (*before_write_lock_hook)(void);
static void (*after_unlock_hook)(void);

static void RunHookOnce(void (**hook)(void))
{
    void (*function)(void) = *hook;

    *hook = NULL;
    if (function) {
        function();
    }
}

static void TestLockRWLockForWriting(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    RunHookOnce(&before_write_lock_hook);
    SDL_LockRWLockForWriting(rwlock);
}

static void TestUnlockRWLock(SDL_RWLock *rwlock) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    SDL_UnlockRWLock(rwlock);
    RunHookOnce(&after_unlock_hook);
}

/* Locking memory that isn't a mutex any longer can just fail, and nobody would notice */
static SDL_AtomicInt freed_mutex_uses;
static bool IsFreed(const void *mem);

static void TestLockMutex(SDL_Mutex *mutex) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    if (IsFreed(mutex)) {
        SDL_AddAtomicInt(&freed_mutex_uses, 1);
    } else {
        SDL_LockMutex(mutex);
    }
}

static void TestUnlockMutex(SDL_Mutex *mutex) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    if (IsFreed(mutex)) {
        SDL_AddAtomicInt(&freed_mutex_uses, 1);
    } else {
        SDL_UnlockMutex(mutex);
    }
}

#undef SDL_LockMutex
#define SDL_LockMutex TestLockMutex
#undef SDL_UnlockMutex
#define SDL_UnlockMutex TestUnlockMutex
#undef SDL_LockRWLockForWriting
#define SDL_LockRWLockForWriting TestLockRWLockForWriting
#undef SDL_UnlockRWLock
#define SDL_UnlockRWLock TestUnlockRWLock

#include "camera/SDL_camera.c"

#include "regression.h"

/* An allocator that can run out of memory, and shows what is written to freed memory even without a sanitizer */

#define FREED_VALUE 0xDD

typedef struct Block
{
    union
    {
        struct
        {
            size_t size;
            struct Block *next;
        } info;
        Uint64 alignment[4];
    } header;
} Block;

static bool out_of_memory;
static bool keep_freed_blocks;
static SDL_SpinLock freed_blocks_lock;
static Block *freed_blocks;
static SDL_AtomicInt num_blocks; /* that are allocated */
static void (*malloc_hook)(void);

static void *SDLCALL TestMalloc(size_t size)
{
    Block *block = out_of_memory ? NULL : (Block *)malloc(sizeof(*block) + size);

    if (malloc_hook) {
        RunHookOnce(&malloc_hook);
    }
    if (!block) {
        return NULL;
    }
    block->header.info.size = size;
    SDL_AddAtomicInt(&num_blocks, 1);
    return block + 1;
}

static void *SDLCALL TestCalloc(size_t nmemb, size_t size)
{
    void *mem = TestMalloc(nmemb * size);

    if (mem) {
        memset(mem, 0, nmemb * size);
    }
    return mem;
}

static void SDLCALL TestFree(void *mem)
{
    Block *block;

    if (!mem) {
        return;
    }
    SDL_AddAtomicInt(&num_blocks, -1);
    block = (Block *)mem - 1;
    if (keep_freed_blocks) {
        memset(mem, FREED_VALUE, block->header.info.size);
        SDL_LockSpinlock(&freed_blocks_lock);
        block->header.info.next = freed_blocks;
        freed_blocks = block;
        SDL_UnlockSpinlock(&freed_blocks_lock);
    } else {
        free(block);
    }
}

static void *SDLCALL TestRealloc(void *mem, size_t size)
{
    void *newmem = TestMalloc(size);

    if (newmem && mem) {
        memcpy(newmem, mem, SDL_min(((Block *)mem - 1)->header.info.size, size));
        TestFree(mem);
    }
    return newmem;
}

/* Only knows the blocks that were freed while keep_freed_blocks was set */
static bool IsFreed(const void *mem)
{
    const Block *block;

    SDL_LockSpinlock(&freed_blocks_lock);
    for (block = freed_blocks; block; block = block->header.info.next) {
        if (mem == block + 1) {
            break;
        }
    }
    SDL_UnlockSpinlock(&freed_blocks_lock);
    return block != NULL;
}

static int CountChangedFreedBlocks(void)
{
    int result = 0;
    const Block *block;

    for (block = freed_blocks; block; block = block->header.info.next) {
        const Uint8 *mem = (const Uint8 *)(block + 1);
        size_t i;
        for (i = 0; i < block->header.info.size; i++) {
            if (mem[i] != FREED_VALUE) {
                result++;
                break;
            }
        }
    }
    return result;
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
    SDL_AtomicInt paused; /* it's connected, but has no new frame */

    SDL_Thread *thread;   /* the thread of the platform, if the backend has one */
    SDL_AtomicInt stop;
    SDL_Semaphore *called;  /* the thread is about to call SDL */
    SDL_Semaphore *stopped; /* the thread won't call SDL again */

    SDL_Camera *device;   /* NULL if SDL doesn't know it, or not any longer */
    int num_opened;
    int num_closed;
    int num_freed;
} FakeCamera;

struct SDL_PrivateCameraData
{
    FakeCamera *camera;
};

/* The backends for Android and macOS, for example, get the frames on a thread of the platform. Set this before
   StartCameras() for a backend that works like that. */
static bool has_callback_thread;
static bool close_joins_thread; /* CloseDevice doesn't return before the last callback is done */
static void (*close_hook)(void); /* called by CloseDevice */
static void (*free_hook)(void); /* called by FreeDeviceHandle */
static void (*deinitialize_hook)(void); /* called by Deinitialize, where a backend stops its own threads */

static int SDLCALL CallbackThread(void *data)
{
    FakeCamera *camera = (FakeCamera *)data;

    while (!SDL_GetAtomicInt(&camera->stop)) {
        SDL_SignalSemaphore(camera->called);
        SDL_CameraThreadIterate(camera->device);
        SDL_Delay(1);
    }
    SDL_SignalSemaphore(camera->stopped);
    return 0;
}

static void StartCallbackThread(FakeCamera *camera)
{
    SDL_SetAtomicInt(&camera->stop, 0);
    camera->called = SDL_CreateSemaphore(0);
    camera->stopped = SDL_CreateSemaphore(0);
    camera->thread = SDL_CreateThread(CallbackThread, "platform", camera);
    REQUIRE(camera->thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(camera->called, 5000));
}

static void JoinCallbackThread(FakeCamera *camera)
{
    /* SDL must not block it, for example by waiting for CloseDevice with a lock that the callback needs */
    REQUIRE(SDL_WaitSemaphoreTimeout(camera->stopped, 3000));
    SDL_WaitThread(camera->thread, NULL);
    camera->thread = NULL;
    SDL_DestroySemaphore(camera->called);
    SDL_DestroySemaphore(camera->stopped);
}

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
    if (has_callback_thread) {
        StartCallbackThread(camera);
    }
    out_of_memory = (camera->failure == FAILURE_OF_MEMORY);
    no_threads = (camera->failure == FAILURE_OF_THREAD);
    return true;
}

static void FAKE_CloseDevice(SDL_Camera *device)
{
    if (device->hidden) {
        FakeCamera *camera = device->hidden->camera;
        if (close_hook) {
            close_hook();
        }
        SDL_SetAtomicInt(&camera->stop, 1);
        if (camera->thread && close_joins_thread) {
            JoinCallbackThread(camera);
        }
        camera->num_closed++;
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
    if (SDL_GetAtomicInt(&camera->paused)) {
        return SDL_CAMERA_FRAME_SKIP;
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

    RunHookOnce(&free_hook);
    camera->device = NULL;
    camera->num_freed++;
}

static void FAKE_DetectDevices(void)
{
}

static void FAKE_Deinitialize(void)
{
    RunHookOnce(&deinitialize_hook);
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
    impl->ProvidesOwnCallbackThread = has_callback_thread;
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

static void failed_open_with_callback_thread(void)
{
    has_callback_thread = true;
    close_joins_thread = true;
    CheckFailedOpen(FAILURE_OF_MEMORY);
}

static SDL_Semaphore *converting;
static SDL_Semaphore *closed;

static void CheckNotClosedDuringConversion(void)
{
    conversion_hook = NULL;
    SDL_SignalSemaphore(converting);
    REQUIRE(!SDL_WaitSemaphoreTimeout(closed, 300));
}

static void CheckCloseDuringConversion(void)
{
    FakeCamera camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } };
    const SDL_CameraSpec spec = { SDL_PIXELFORMAT_NV12, SDL_COLORSPACE_UNKNOWN, 16, 8, 30, 1 };
    SDL_Camera *device;
    SDL_Surface *frame;
    int i;

    converting = SDL_CreateSemaphore(0);
    closed = SDL_CreateSemaphore(0);
    has_callback_thread = true;
    StartCameras();
    PlugCamera(&camera);

    for (i = 0; i < 2; i++) {
        conversion_hook = CheckNotClosedDuringConversion;
        device = SDL_OpenCamera(camera.device->instance_id, &spec);
        REQUIRE(device != NULL);
        REQUIRE(SDL_WaitSemaphoreTimeout(converting, 5000));
        SDL_CloseCamera(device);
        SDL_SignalSemaphore(closed);
        if (!close_joins_thread) {
            JoinCallbackThread(&camera);
        }
        CHECK_INT(camera.num_closed, i + 1);
        SDL_WaitSemaphore(closed);
    }

    /* it still works */
    device = SDL_OpenCamera(camera.device->instance_id, &spec);
    REQUIRE(device != NULL);
    frame = WaitForFrame(device);
    CHECK(frame != NULL);
    SDL_ReleaseCameraFrame(device, frame);
    SDL_CloseCamera(device);
    if (!close_joins_thread) {
        JoinCallbackThread(&camera);
    }

    SDL_Quit();
    CHECK_INT(camera.num_freed, 1);
    SDL_free(camera.pixels);
    SDL_DestroySemaphore(converting);
    SDL_DestroySemaphore(closed);
}

static void close_during_callback(void)
{
    CheckCloseDuringConversion();
}

static void close_waits_for_callback_thread(void)
{
    close_joins_thread = true;
    CheckCloseDuringConversion();
}

static SDL_Thread *opening_thread;

static int SDLCALL OpenDuringCloseThread(void *data)
{
    FakeCamera *camera = (FakeCamera *)data;
    SDL_Camera *device = SDL_OpenCamera(camera->device->instance_id, NULL);
    SDL_Surface *frame;

    if (SDL_GetAtomicInt(&camera->lost)) {
        CHECK(device == NULL);
        return 0;
    }
    REQUIRE(device != NULL);
    CHECK_INT(camera->num_closed, 1);
    frame = WaitForFrame(device);
    CHECK(frame != NULL);
    SDL_ReleaseCameraFrame(device, frame);
    SDL_CloseCamera(device);
    return 0;
}

static FakeCamera reopened_camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } };

static bool lose_reopened_camera;

static void OpenDuringClose(void)
{
    close_hook = NULL;
    SDL_SetAtomicInt(&reopened_camera.lost, lose_reopened_camera);
    opening_thread = SDL_CreateThread(OpenDuringCloseThread, "open", &reopened_camera);
    REQUIRE(opening_thread != NULL);
    SDL_Delay(50);
    if (lose_reopened_camera) {
        SDL_CameraDisconnected(reopened_camera.device);
    }
}

static void CheckOpenDuringClose(bool lost)
{
    SDL_Camera *device;

    StartCameras();
    device = SDL_OpenCamera(PlugCamera(&reopened_camera), NULL);
    REQUIRE(device != NULL);
    REQUIRE(WaitForFrame(device) != NULL);
    close_hook = OpenDuringClose;
    lose_reopened_camera = lost;
    SDL_CloseCamera(device);
    SDL_WaitThread(opening_thread, NULL);
    CHECK_INT(reopened_camera.num_opened, lost ? 1 : 2);
    CHECK_INT(reopened_camera.num_closed, reopened_camera.num_opened);
    CHECK_INT(reopened_camera.num_freed, lost ? 1 : 0);

    SDL_Quit();
    CHECK_INT(reopened_camera.num_freed, 1);
    SDL_free(reopened_camera.pixels);
}

/* The other thread has to wait until the camera is closed */
static void open_during_close(void)
{
    CheckOpenDuringClose(false);
}

/* There is nothing left to open if it's unplugged at that time */
static void open_during_close_unplugged(void)
{
    CheckOpenDuringClose(true);
}

static FakeCamera wanted_camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } };
static SDL_CameraID wanted_camera_id;
static SDL_Camera *found_camera;

static void UnplugWantedCamera(void)
{
    SDL_CameraDisconnected(wanted_camera.device);
    REQUIRE(wanted_camera.num_freed == 0); /* the other thread is about to use it */
}

/* The camera is unplugged right after another thread has found it */
static void lookup_during_unplug(void)
{
    const char *name;

    StartCameras();
    wanted_camera_id = PlugCamera(&wanted_camera);
    after_unlock_hook = UnplugWantedCamera;
    name = SDL_GetCameraName(wanted_camera_id);
    CHECK(name && SDL_strcmp(name, "Camera") == 0);
    CHECK_INT(wanted_camera.num_freed, 1);
    CHECK(!IsCameraListed(wanted_camera_id));
    CHECK(SDL_GetCameraName(wanted_camera_id) == NULL);

    SDL_Quit();
    CHECK_INT(wanted_camera.num_freed, 1);
    SDL_free(wanted_camera.pixels);
}

static void FindWantedCamera(void)
{
    found_camera = ObtainPhysicalCamera(wanted_camera_id);
}

/* Another thread finds the camera when nothing holds it any longer, but before it is taken out of the list */
static void lookup_before_removal(void)
{
    StartCameras();
    wanted_camera_id = PlugCamera(&wanted_camera);
    before_write_lock_hook = FindWantedCamera;
    SDL_CameraDisconnected(wanted_camera.device);
    if (found_camera) {
        REQUIRE(wanted_camera.num_freed == 0);
        CHECK(SDL_strcmp(found_camera->name, "Camera") == 0);
        ReleaseCamera(found_camera);
    }
    CHECK_INT(wanted_camera.num_freed, 1);
    CHECK(!IsCameraListed(wanted_camera_id));

    SDL_Quit();
    CHECK_INT(wanted_camera.num_freed, 1);
    SDL_free(wanted_camera.pixels);
}

static void GetNameOfWantedCamera(void)
{
    SDL_GetCameraName(wanted_camera_id);
}

/* The same, but the other thread is also done with it before it is taken out of the list */
static void lookup_and_release_before_removal(void)
{
    StartCameras();
    wanted_camera_id = PlugCamera(&wanted_camera);
    before_write_lock_hook = GetNameOfWantedCamera;
    SDL_CameraDisconnected(wanted_camera.device);
    CHECK_INT(wanted_camera.num_freed, 1);
    CHECK(!IsCameraListed(wanted_camera_id));

    SDL_Quit();
    CHECK_INT(wanted_camera.num_freed, 1);
    SDL_free(wanted_camera.pixels);
}

static bool FindCameraByHandle(void *userdata, SDL_Camera *device)
{
    return device->handle == userdata;
}

/* The thread of the camera gets an error because the camera is gone, and then the app closes it */
static void LoseAndCloseWantedCamera(void)
{
    SDL_Camera *device = wanted_camera.device;
    const Uint64 end = SDL_GetTicks() + 5000;

    SDL_SetAtomicInt(&wanted_camera.lost, 1);
    while (!SDL_GetAtomicInt(&device->zombie) && SDL_GetTicks() < end) {
        SDL_Delay(1);
    }
    REQUIRE(SDL_GetAtomicInt(&device->zombie));
    SDL_CloseCamera(device);
    CHECK_INT(wanted_camera.num_freed, 1);
}

/* The backend gets the message that a camera was unplugged, and looks for it in the list. Before it can do anything with
   it, the camera is gone. */
static void unplug_reported_twice(void)
{
    int blocks = 0;
    int i;

    for (i = 0; i < 3; i++) {
        SDL_Camera *device;

        StartCameras();
        SDL_SetAtomicInt(&wanted_camera.lost, 0);
        wanted_camera.num_freed = 0;
        wanted_camera_id = PlugCamera(&wanted_camera);
        device = SDL_OpenCamera(wanted_camera_id, NULL);
        REQUIRE(device != NULL);
        keep_freed_blocks = true;
        after_unlock_hook = LoseAndCloseWantedCamera;
        SDL_CameraDisconnected(SDL_FindPhysicalCameraByCallback(FindCameraByHandle, &wanted_camera));
        CHECK_INT(CountChangedFreedBlocks(), 0);
        CHECK_INT(wanted_camera.num_freed, 1);
        CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 1);
        CHECK(!IsCameraListed(wanted_camera_id));

        /* It can be plugged in again */
        wanted_camera_id = PlugCamera(&wanted_camera);
        CHECK(IsCameraListed(wanted_camera_id));
        SDL_CameraDisconnected(SDL_FindPhysicalCameraByCallback(FindCameraByHandle, &wanted_camera));
        CHECK_INT(wanted_camera.num_freed, 2);
        CHECK_INT(CountEvents(SDL_EVENT_CAMERA_DEVICE_REMOVED), 1);
        CHECK(!IsCameraListed(wanted_camera_id));

        SDL_Quit();
        CHECK_INT(CountChangedFreedBlocks(), 0);
        if (i == 0) {
            blocks = SDL_GetAtomicInt(&num_blocks);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), blocks);
    }
    SDL_free(wanted_camera.pixels);
}

static void ReportFoundCamera(void)
{
    SDL_CameraDisconnected(found_camera);
}

static SDL_Semaphore *reporting;
static SDL_Semaphore *deinitializing;
static SDL_Thread *reporting_thread;

static void WaitForDeinitialize(void)
{
    SDL_SignalSemaphore(reporting);
    REQUIRE(SDL_WaitSemaphoreTimeout(deinitializing, 5000));
}

static int SDLCALL ReportFoundCameraThread(void *data)
{
    malloc_hook = WaitForDeinitialize; /* it allocates an event */
    SDL_CameraDisconnected(found_camera);
    return 0;
}

static void StartReport(void)
{
    reporting_thread = SDL_CreateThread(ReportFoundCameraThread, "report", NULL);
    REQUIRE(reporting_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(reporting, 5000));
}

static void FinishReport(void)
{
    SDL_SignalSemaphore(deinitializing);
    SDL_WaitThread(reporting_thread, NULL);
}

/* The backend finds a camera to report that it was unplugged, but SDL quits. The backend can use the camera until it is
   deinitialized, which happens after SDL has closed all cameras. */
static void unplug_reported_during_quit(void)
{
    int blocks = 0;
    int i;

    reporting = SDL_CreateSemaphore(0);
    deinitializing = SDL_CreateSemaphore(0);
    for (i = 0; i < 4; i++) {
        StartCameras();
        wanted_camera_id = PlugCamera(&wanted_camera);
        found_camera = SDL_FindPhysicalCameraByCallback(FindCameraByHandle, &wanted_camera);
        REQUIRE(found_camera == wanted_camera.device);
        if (i % 2 == 0) {
            /* it reports that when SDL has closed the camera already */
            deinitialize_hook = ReportFoundCamera;
        } else {
            /* it is about to report that while SDL closes the camera */
            free_hook = StartReport;
            deinitialize_hook = FinishReport;
        }
        keep_freed_blocks = true;
        SDL_Quit();
        keep_freed_blocks = false;
        CHECK(!free_hook && !malloc_hook && !deinitialize_hook);
        CHECK_INT(SDL_GetAtomicInt(&freed_mutex_uses), 0);
        CHECK_INT(wanted_camera.num_freed, i + 1);
        CHECK_INT(CountChangedFreedBlocks(), 0);
        if (i < 2) {
            blocks = SDL_GetAtomicInt(&num_blocks);
        }
        CHECK_INT(SDL_GetAtomicInt(&num_blocks), blocks);
    }
    SDL_free(wanted_camera.pixels);
    SDL_DestroySemaphore(reporting);
    SDL_DestroySemaphore(deinitializing);
}

static FakeCamera hub_cameras[2] = {
    { "Camera 1", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } },
    { "Camera 2", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } }
};

/* SDL_GetCameras() has the connected cameras, even if the app still has to close one that was unplugged */
static void unplugged_camera_is_not_listed(void)
{
    SDL_CameraID ids[2];
    SDL_CameraID *list;
    SDL_Camera *device;
    int count = -1;

    StartCameras();
    ids[0] = PlugCamera(&hub_cameras[0]);
    ids[1] = PlugCamera(&hub_cameras[1]);
    device = SDL_OpenCamera(ids[0], NULL);
    REQUIRE(device != NULL);
    CHECK(IsCameraListed(ids[0]) && IsCameraListed(ids[1]));

    SDL_CameraDisconnected(device);
    list = SDL_GetCameras(&count);
    REQUIRE(list != NULL);
    CHECK_INT(count, 1);
    CHECK_INT(list[0], ids[1]);
    CHECK_INT(list[1], 0);
    SDL_free(list);
    CHECK_INT(hub_cameras[0].num_freed, 0);
    CHECK_INT(SDL_GetCameraID(device), ids[0]); /* it can still be used until then */

    SDL_CloseCamera(device);
    CHECK_INT(hub_cameras[0].num_freed, 1);
    CHECK(!IsCameraListed(ids[0]) && IsCameraListed(ids[1]));
    SDL_CameraDisconnected(hub_cameras[1].device);
    list = SDL_GetCameras(&count);
    REQUIRE(list != NULL);
    CHECK_INT(count, 0);
    CHECK_INT(list[0], 0);
    SDL_free(list);

    SDL_Quit();
    SDL_free(hub_cameras[0].pixels);
    SDL_free(hub_cameras[1].pixels);
}

static void UnplugOtherCameraOnHub(void)
{
    /* the first one that is closed has stopped already */
    close_hook = NULL;
    SDL_CameraDisconnected(hub_cameras[hub_cameras[0].device->closing ? 1 : 0].device);
}

/* SDL still has events of the cameras when it quits, and one more is unplugged at that time */
static void unplug_during_quit(void)
{
    int blocks_after_quit[2];
    int i, j;

    for (i = 0; i < 2; i++) {
        StartCameras();
        for (j = 0; j < 2; j++) {
            SDL_Camera *device = SDL_OpenCamera(PlugCamera(&hub_cameras[j]), NULL);
            REQUIRE(device != NULL);
            REQUIRE(WaitForFrame(device) != NULL);
        }
        keep_freed_blocks = true;
        close_hook = UnplugOtherCameraOnHub;
        SDL_Quit();
        keep_freed_blocks = false;
        CHECK_INT(hub_cameras[0].num_freed, i + 1);
        CHECK_INT(hub_cameras[1].num_freed, i + 1);
        CHECK_INT(CountChangedFreedBlocks(), 0);
        blocks_after_quit[i] = SDL_GetAtomicInt(&num_blocks);
    }
    CHECK_INT(blocks_after_quit[1], blocks_after_quit[0]);

    SDL_free(hub_cameras[0].pixels);
    SDL_free(hub_cameras[1].pixels);
}

static void properties_after_reopen(void)
{
    FakeCamera camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 30, 1 } };
    int i;

    StartCameras();
    PlugCamera(&camera);
    for (i = 0; i < 2; i++) {
        SDL_Camera *device = SDL_OpenCamera(camera.device->instance_id, NULL);
        SDL_PropertiesID props;

        REQUIRE(device != NULL);
        props = SDL_GetCameraProperties(device);
        CHECK(props != 0);
        CHECK(!SDL_HasProperty(props, "test"));
        CHECK(SDL_SetNumberProperty(props, "test", 1));
        CHECK_INT(SDL_GetNumberProperty(SDL_GetCameraProperties(device), "test", 0), 1);
        SDL_CloseCamera(device);
    }
    SDL_Quit();
    SDL_free(camera.pixels);
}

/* Opens a camera, unplugs it and waits for a frame that is still delivered then */
static SDL_Surface *OpenAndUnplug(FakeCamera *camera, const SDL_CameraSpec *spec, SDL_Camera **device)
{
    SDL_Surface *frame;
    bool busy = true;

    StartCameras();
    *device = SDL_OpenCamera(PlugCamera(camera), spec);
    REQUIRE(*device != NULL);
    REQUIRE((frame = WaitForFrame(*device)) != NULL);
    SDL_ReleaseCameraFrame(*device, frame);

    /* get rid of all frames from before, also of one that is still being converted */
    SDL_SetAtomicInt(&camera->paused, 1);
    while (busy) {
        SDL_Delay(1);
        SDL_LockMutex((*device)->lock);
        busy = ((*device)->iterating != 0);
        SDL_UnlockMutex((*device)->lock);
    }
    while ((frame = SDL_AcquireCameraFrame(*device, NULL)) != NULL) {
        SDL_ReleaseCameraFrame(*device, frame);
    }

    SDL_CameraDisconnected(camera->device);
    return WaitForFrame(*device);
}

static void CloseUnplugged(FakeCamera *camera, SDL_Camera *device)
{
    SDL_CloseCamera(device);
    CHECK_INT(camera->num_freed, 1);
    SDL_Quit();
    SDL_free(camera->pixels);
}

static void CheckBlackSurface(SDL_Surface *surface)
{
    int x, y, num_wrong = 0;

    for (y = 0; y < surface->h; y++) {
        for (x = 0; x < surface->w; x++) {
            Uint8 r = 255, g = 255, b = 255, a = 0;
            if (!SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a) || r > 2 || g > 2 || b > 2 || a != 255) {
                num_wrong++;
            }
        }
    }
    CHECK_INT(num_wrong, 0);
}

static void CheckBlankFrame(SDL_PixelFormat format, int w, int h)
{
    FakeCamera camera = { "Camera" };
    SDL_Camera *device;
    SDL_Surface *frame;
    SDL_Surface *copy = NULL;
    SDL_Surface *converted;
    size_t pitch;

    camera.spec.format = format;
    camera.spec.colorspace = (format == SDL_PIXELFORMAT_P010) ? SDL_COLORSPACE_BT2020_FULL : SDL_GetDefaultColorspaceForFormat(format);
    camera.spec.width = w;
    camera.spec.height = h;
    camera.spec.framerate_numerator = 100;
    camera.spec.framerate_denominator = 1;
    frame = OpenAndUnplug(&camera, NULL, &device);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->format, format);
    CHECK_INT(frame->w, w);
    CHECK_INT(frame->h, h);

    REQUIRE(SDL_CalculateSurfaceSize(format, w, h, NULL, &pitch, true));
    if (frame->pitch != (int)pitch) {
        SDL_Log("%s", SDL_GetPixelFormatName(format));
    }
    CHECK_INT(frame->pitch, (int)pitch);

    /* it can be used like any other image */
    copy = SDL_CreateSurfaceFrom(w, h, format, frame->pixels, frame->pitch);
    CHECK(copy != NULL);
    if (copy) {
        SDL_SetSurfaceColorspace(copy, SDL_GetSurfaceColorspace(frame));
        converted = SDL_ConvertSurface(copy, (format == SDL_PIXELFORMAT_P010) ? SDL_PIXELFORMAT_XBGR2101010 : SDL_PIXELFORMAT_RGBA32);
        REQUIRE(converted != NULL);
        CheckBlackSurface(converted);
        SDL_DestroySurface(converted);
        SDL_DestroySurface(copy);
    }

    SDL_ReleaseCameraFrame(device, frame);
    CloseUnplugged(&camera, device);
}

static void blank_frames_packed_yuv(void)
{
    CheckBlankFrame(SDL_PIXELFORMAT_YUY2, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_UYVY, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_YVYU, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_YUY2, 33, 17);
}

static void blank_frames_p010(void)
{
    CheckBlankFrame(SDL_PIXELFORMAT_P010, 32, 16);
}

static void blank_frames_odd_size(void)
{
    CheckBlankFrame(SDL_PIXELFORMAT_NV12, 33, 17);
    CheckBlankFrame(SDL_PIXELFORMAT_IYUV, 33, 17);
}

static void blank_frames(void)
{
    CheckBlankFrame(SDL_PIXELFORMAT_NV12, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_NV21, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_IYUV, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_YV12, 32, 16);
    CheckBlankFrame(SDL_PIXELFORMAT_RGB24, 33, 17);
    CheckBlankFrame(SDL_PIXELFORMAT_XRGB8888, 33, 17);
}

/* The picture of a camera that sends MJPG: a grayscale image that is all gray */
static void TakeGrayJPEG(FakeCamera *camera)
{
    static const Uint8 header[] = {
        0xFF, 0xD8,
        0xFF, 0xC4, 0, 20, 0x00, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* a DC value like the last one is "0" */
        0xFF, 0xC4, 0, 20, 0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* the end of a block is "0" */
        0xFF, 0xC0, 0, 11, 8, 0, 0, 0, 0, 1, 1, 0x11, 0,
        0xFF, 0xDA, 0, 8, 1, 1, 0, 0, 63, 0
    };
    static const Uint8 quantizers[] = { 0xFF, 0xDB, 0, 67, 0 };
    static const Uint8 end[] = { 0xFF, 0xD9 };
    const int w = camera->spec.width;
    const int h = camera->spec.height;
    const int num_bits = 2 * ((w + 7) / 8) * ((h + 7) / 8);
    const int num_bytes = num_bits / 8 + 1;
    Uint8 *pixels = (Uint8 *)SDL_calloc(1, sizeof(header) + sizeof(quantizers) + 64 + num_bytes + sizeof(end));
    Uint8 *dst = pixels;

    REQUIRE(pixels != NULL);
    SDL_memcpy(dst, header, 2);
    dst += 2;
    SDL_memcpy(dst, quantizers, sizeof(quantizers));
    dst += sizeof(quantizers);
    SDL_memset(dst, 1, 64);
    dst += 64;
    SDL_memcpy(dst, header + 2, sizeof(header) - 2);
    dst += sizeof(header) - 2;
    dst[-18] = (Uint8)(h >> 8);
    dst[-17] = (Uint8)h;
    dst[-16] = (Uint8)(w >> 8);
    dst[-15] = (Uint8)w;
    dst += num_bytes;
    dst[-1] = (Uint8)(0xFF >> (num_bits % 8));
    if (dst[-1] == 0xFF) {
        dst--;
    }
    SDL_memcpy(dst, end, sizeof(end));
    dst += sizeof(end);

    camera->pixels = pixels;
    camera->pitch = (int)(dst - pixels);
}

static void CheckBlankFrameFromMJPG(int camera_w, int camera_h, SDL_PixelFormat format, int w, int h)
{
    FakeCamera camera = { "Camera", { SDL_PIXELFORMAT_MJPG, SDL_COLORSPACE_JPEG, 0, 0, 100, 1 } };
    SDL_CameraSpec spec = { SDL_PIXELFORMAT_UNKNOWN, SDL_COLORSPACE_UNKNOWN, 0, 0, 100, 1 };
    SDL_Camera *device;
    SDL_Surface *frame;
    SDL_Surface *converted;

    camera.spec.width = camera_w;
    camera.spec.height = camera_h;
    TakeGrayJPEG(&camera);
    spec.format = format;
    spec.width = w;
    spec.height = h;
    frame = OpenAndUnplug(&camera, &spec, &device);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->format, format);
    CHECK_INT(frame->w, w);
    CHECK_INT(frame->h, h);

    if (format == SDL_PIXELFORMAT_MJPG) {
        const Uint8 *jpeg = (const Uint8 *)frame->pixels;

        /* the pitch of these is the size of the file */
        REQUIRE(frame->pitch > 4);
        CHECK(jpeg[0] == 0xFF && jpeg[1] == 0xD8);
        CHECK(jpeg[frame->pitch - 2] == 0xFF && jpeg[frame->pitch - 1] == 0xD9);
    }
    converted = SDL_ConvertSurface(frame, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(converted != NULL);
    CheckBlackSurface(converted);
    SDL_DestroySurface(converted);

    SDL_ReleaseCameraFrame(device, frame);
    CloseUnplugged(&camera, device);
}

static void blank_frames_mjpg(void)
{
    CheckBlankFrameFromMJPG(48, 32, SDL_PIXELFORMAT_MJPG, 48, 32);
    CheckBlankFrameFromMJPG(41, 23, SDL_PIXELFORMAT_MJPG, 41, 23);
    CheckBlankFrameFromMJPG(1280, 720, SDL_PIXELFORMAT_MJPG, 1280, 720);
    CheckBlankFrameFromMJPG(1, 1, SDL_PIXELFORMAT_MJPG, 1, 1);
}

static void blank_frames_mjpg_converted(void)
{
    CheckBlankFrameFromMJPG(48, 32, SDL_PIXELFORMAT_RGBA32, 48, 32);
    CheckBlankFrameFromMJPG(41, 23, SDL_PIXELFORMAT_RGB24, 41, 23);
    CheckBlankFrameFromMJPG(48, 32, SDL_PIXELFORMAT_NV12, 48, 32);
    CheckBlankFrameFromMJPG(48, 32, SDL_PIXELFORMAT_IYUV, 48, 32);
    CheckBlankFrameFromMJPG(48, 32, SDL_PIXELFORMAT_RGBA32, 96, 64);
}

/* PipeWire uses this for cameras that have no fixed framerate, for example */
static void blank_frames_without_framerate(void)
{
    FakeCamera camera = { "Camera", { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 16, 8, 0, 1 } };
    SDL_Camera *device;
    SDL_Surface *frame = OpenAndUnplug(&camera, NULL, &device);
    Uint64 end;
    int count = 0;

    REQUIRE(frame != NULL);
    end = SDL_GetTicks() + 300;
    while (SDL_GetTicks() < end) {
        SDL_ReleaseCameraFrame(device, frame);
        SDL_Delay(1);
        frame = SDL_AcquireCameraFrame(device, NULL);
        if (frame) {
            count++;
        }
    }
    SDL_ReleaseCameraFrame(device, frame);
    if (count < 1 || count > 30) {
        SDL_Log("%d frames in 300 ms", count);
    }
    CHECK(count >= 1);
    CHECK(count <= 30);
    CloseUnplugged(&camera, device);
}

static const RegressionCase cases[] = {
    { "failed_open_before_backend", failed_open_before_backend },
    { "failed_open_in_backend", failed_open_in_backend },
    { "failed_open_without_surfaces", failed_open_without_surfaces },
    { "failed_open_without_thread", failed_open_without_thread },
    { "failed_open_with_callback_thread", failed_open_with_callback_thread },
    { "close_during_callback", close_during_callback },
    { "close_waits_for_callback_thread", close_waits_for_callback_thread },
    { "open_during_close", open_during_close },
    { "open_during_close_unplugged", open_during_close_unplugged },
    { "lookup_during_unplug", lookup_during_unplug },
    { "lookup_before_removal", lookup_before_removal },
    { "lookup_and_release_before_removal", lookup_and_release_before_removal },
    { "unplug_reported_twice", unplug_reported_twice },
    { "unplug_reported_during_quit", unplug_reported_during_quit },
    { "unplugged_camera_is_not_listed", unplugged_camera_is_not_listed },
    { "unplug_during_quit", unplug_during_quit },
    { "properties_after_reopen", properties_after_reopen },
    { "blank_frames", blank_frames },
    { "blank_frames_packed_yuv", blank_frames_packed_yuv },
    { "blank_frames_p010", blank_frames_p010 },
    { "blank_frames_odd_size", blank_frames_odd_size },
    { "blank_frames_mjpg", blank_frames_mjpg },
    { "blank_frames_mjpg_converted", blank_frames_mjpg_converted },
    { "blank_frames_without_framerate", blank_frames_without_framerate },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    SDL_SetMemoryFunctions(TestMalloc, TestCalloc, TestRealloc, TestFree);
    return RunRegressionCases(argc, argv, cases);
}
