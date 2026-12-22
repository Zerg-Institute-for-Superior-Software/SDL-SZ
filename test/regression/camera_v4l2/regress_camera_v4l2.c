/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the V4L2 camera backend with a fake kernel: this file replaces the system calls that the backend uses. */

#include "SDL_internal.h"

#undef SDL_CAMERA_DRIVER_PIPEWIRE
#undef SDL_CAMERA_DRIVER_DUMMY

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/videodev2.h>

#include "camera/SDL_camera.c"
#include "core/linux/SDL_evdev_capabilities.h"
#include "core/linux/SDL_udev.h"

#include "regression.h"

/* The cameras */

#define MAX_BUFFERS 8
#define MAX_DESCRIPTORS 2048

typedef struct FakeCamera
{
    const char *path;
    const char *bus_info;
    Uint32 capabilities;
    enum v4l2_memory memory; /* what it supports for streaming */
    Uint32 format;
    int w, h;                /* the only size that it supports */
    int bytesperline;
    int sizeimage;           /* that's how large buffers have to be */
    Uint8 *image;            /* the picture that it takes */
    int image_size;
    int lowest_fd;           /* open() returns this descriptor, or one after it */

    SDL_AtomicInt plugged;
    int pipe[2];             /* has a byte for each picture that was taken */
    Uint8 *mapped[MAX_BUFFERS];
    struct v4l2_buffer queue[MAX_BUFFERS];
    int num_queued;
} FakeCamera;

static FakeCamera cameras[2];
static FakeCamera *opened[MAX_DESCRIPTORS];

/* The system calls */

static int Fail(int error)
{
    errno = error;
    return -1;
}

static int FakeOpen(const char *path)
{
    int i;

    for (i = 0; i < SDL_arraysize(cameras); i++) {
        FakeCamera *camera = &cameras[i];
        if (camera->path && SDL_strcmp(camera->path, path) == 0 && SDL_GetAtomicInt(&camera->plugged)) {
            const int fd = fcntl(camera->pipe[0], F_DUPFD, camera->lowest_fd);
            REQUIRE(fd >= 0 && fd < MAX_DESCRIPTORS);
            opened[fd] = camera;
            return fd;
        }
    }
    return Fail(ENOENT);
}

static int FakeClose(int fd)
{
    REQUIRE(opened[fd] != NULL);
    opened[fd] = NULL;
    return close(fd);
}

static int FakeStat(int fd, struct stat *st)
{
    REQUIRE(opened[fd] != NULL);
    SDL_zerop(st);
    st->st_mode = S_IFCHR;
    return 0;
}

/* Returns false if there is no new picture. */
static bool TakePictureFromPipe(int fd)
{
    char byte;
    return read(fd, &byte, 1) == 1;
}

static ssize_t FakeRead(int fd, void *data, size_t size)
{
    FakeCamera *camera = opened[fd];

    if (!SDL_GetAtomicInt(&camera->plugged)) {
        return Fail(ENODEV);
    } else if (!TakePictureFromPipe(fd)) {
        return Fail(EAGAIN);
    }
    size = SDL_min(size, (size_t)camera->image_size);
    SDL_memcpy(data, camera->image, size);
    return (ssize_t)size;
}

static void *FakeMap(int fd, size_t length, size_t offset)
{
    FakeCamera *camera = opened[fd];

    REQUIRE(offset < MAX_BUFFERS);
    REQUIRE(length == (size_t)camera->sizeimage);
    camera->mapped[offset] = (Uint8 *)SDL_calloc(1, length);
    return camera->mapped[offset];
}

static int FakeUnmap(void *data)
{
    int i, j;

    for (i = 0; i < SDL_arraysize(cameras); i++) {
        for (j = 0; j < MAX_BUFFERS; j++) {
            if (data && cameras[i].mapped[j] == data) {
                SDL_free(data);
                cameras[i].mapped[j] = NULL;
                return 0;
            }
        }
    }
    return Fail(EINVAL);
}

static int FakeIoctl(int fd, unsigned int request, void *arg)
{
    FakeCamera *camera = opened[fd];

    REQUIRE(camera != NULL);
    if (!SDL_GetAtomicInt(&camera->plugged)) {
        return Fail(ENODEV);
    }

    switch (request) {
    case VIDIOC_QUERYCAP:
    {
        struct v4l2_capability *cap = (struct v4l2_capability *)arg;
        SDL_zerop(cap);
        SDL_strlcpy((char *)cap->card, "Fake camera", sizeof(cap->card));
        SDL_strlcpy((char *)cap->bus_info, camera->bus_info, sizeof(cap->bus_info));
        cap->device_caps = V4L2_CAP_VIDEO_CAPTURE | camera->capabilities;
        cap->capabilities = cap->device_caps | V4L2_CAP_DEVICE_CAPS;
        return 0;
    }
    case VIDIOC_ENUM_FMT:
    {
        struct v4l2_fmtdesc *desc = (struct v4l2_fmtdesc *)arg;
        if (desc->index > 0) {
            return Fail(EINVAL);
        }
        desc->pixelformat = camera->format;
        return 0;
    }
    case VIDIOC_ENUM_FRAMESIZES:
    {
        struct v4l2_frmsizeenum *size = (struct v4l2_frmsizeenum *)arg;
        if (size->index > 0) {
            return Fail(EINVAL);
        }
        size->type = V4L2_FRMSIZE_TYPE_DISCRETE;
        size->discrete.width = camera->w;
        size->discrete.height = camera->h;
        return 0;
    }
    case VIDIOC_ENUM_FRAMEINTERVALS:
    {
        struct v4l2_frmivalenum *interval = (struct v4l2_frmivalenum *)arg;
        if (interval->index > 0) {
            return Fail(EINVAL);
        }
        interval->type = V4L2_FRMIVAL_TYPE_DISCRETE;
        interval->discrete.numerator = 1;
        interval->discrete.denominator = 100;
        return 0;
    }
    case VIDIOC_TRY_FMT:
    case VIDIOC_S_FMT:
    case VIDIOC_G_FMT:
    {
        struct v4l2_format *format = (struct v4l2_format *)arg;
        format->fmt.pix.pixelformat = camera->format;
        format->fmt.pix.width = camera->w;
        format->fmt.pix.height = camera->h;
        format->fmt.pix.bytesperline = camera->bytesperline;
        format->fmt.pix.sizeimage = camera->sizeimage;
        return 0;
    }
    case VIDIOC_REQBUFS:
    {
        struct v4l2_requestbuffers *req = (struct v4l2_requestbuffers *)arg;
        if (!(camera->capabilities & V4L2_CAP_STREAMING) || req->memory != camera->memory) {
            return Fail(EINVAL);
        }
        req->count = SDL_min(req->count, MAX_BUFFERS);
        camera->num_queued = 0;
        return 0;
    }
    case VIDIOC_QUERYBUF:
    {
        struct v4l2_buffer *buffer = (struct v4l2_buffer *)arg;
        buffer->length = camera->sizeimage;
        buffer->m.offset = buffer->index;
        return 0;
    }
    case VIDIOC_QBUF:
    {
        const struct v4l2_buffer *buffer = (const struct v4l2_buffer *)arg;
        if (buffer->memory == V4L2_MEMORY_USERPTR && buffer->length < (Uint32)camera->sizeimage) {
            return Fail(EINVAL);
        }
        REQUIRE(camera->num_queued < MAX_BUFFERS);
        camera->queue[camera->num_queued++] = *buffer;
        return 0;
    }
    case VIDIOC_DQBUF:
    {
        struct v4l2_buffer *buffer = (struct v4l2_buffer *)arg;
        if (!TakePictureFromPipe(fd) || camera->num_queued == 0) {
            return Fail(EAGAIN);
        }
        *buffer = camera->queue[0];
        camera->num_queued--;
        SDL_memmove(&camera->queue[0], &camera->queue[1], camera->num_queued * sizeof(camera->queue[0]));
        buffer->bytesused = camera->image_size;
        buffer->timestamp.tv_sec = (time_t)(SDL_GetTicks() / 1000);
        SDL_memcpy((buffer->memory == V4L2_MEMORY_USERPTR) ? (void *)buffer->m.userptr : camera->mapped[buffer->index], camera->image, camera->image_size);
        return 0;
    }
    case VIDIOC_STREAMON:
        return 0;
    case VIDIOC_STREAMOFF:
        camera->num_queued = 0;
        return 0;
    default:
        return Fail(ENOTTY);
    }
}

/* udev */

#ifdef SDL_USE_LIBUDEV
static SDL_UDEV_Callback udev_callback;

static bool FakeUdevInit(void)
{
    return true;
}

static bool FakeUdevAddCallback(SDL_UDEV_Callback cb)
{
    udev_callback = cb;
    return true;
}

static void FakeUdevDelCallback(SDL_UDEV_Callback cb)
{
    udev_callback = NULL;
}

static void FakeUdevNothing(void)
{
}

#define SDL_UDEV_Init()          FakeUdevInit()
#define SDL_UDEV_Quit()          FakeUdevNothing()
#define SDL_UDEV_Scan()          FakeUdevNothing()
#define SDL_UDEV_AddCallback(cb) FakeUdevAddCallback(cb)
#define SDL_UDEV_DelCallback(cb) FakeUdevDelCallback(cb)
#endif

#undef open
#undef close
#undef read
#undef fstat
#undef mmap
#undef munmap
#undef ioctl
#undef select
#define open(path, flags, mode)                    FakeOpen(path)
#define close(fd)                                  FakeClose(fd)
#define read(fd, data, size)                       FakeRead(fd, data, size)
#define fstat(fd, st)                              FakeStat(fd, st)
#define mmap(addr, length, prot, flags, fd, offset) FakeMap(fd, length, offset)
#define munmap(addr, length)                       FakeUnmap(addr)
#define ioctl(fd, request, arg)                    FakeIoctl(fd, request, arg)
/* An fd_set has no room for larger descriptors */
#define select(nfds, readfds, writefds, exceptfds, timeout)            \
    (((nfds) <= FD_SETSIZE) ? select(nfds, readfds, writefds, exceptfds, timeout) \
                            : (printf("select() was called for descriptor %d\n", (nfds)-1), fflush(stdout), exit(1), -1))

#include "camera/v4l2/SDL_camera_v4l2.c"

#undef open
#undef close
#undef read
#undef fstat
#undef mmap
#undef munmap
#undef ioctl
#undef select

/* Helpers */

static void Plug(FakeCamera *camera)
{
    REQUIRE(pipe(camera->pipe) == 0);
    REQUIRE(fcntl(camera->pipe[0], F_SETFL, O_NONBLOCK) == 0);
    REQUIRE(fcntl(camera->pipe[1], F_SETFL, O_NONBLOCK) == 0);
    SDL_SetAtomicInt(&camera->plugged, 1);
#ifdef SDL_USE_LIBUDEV
    udev_callback(SDL_UDEV_DEVICEADDED, SDL_UDEV_DEVICE_VIDEO_CAPTURE, camera->path);
#else
    MaybeAddDevice(camera->path);
#endif
}

#ifdef SDL_USE_LIBUDEV
static void Unplug(FakeCamera *camera)
{
    SDL_SetAtomicInt(&camera->plugged, 0);
    udev_callback(SDL_UDEV_DEVICEREMOVED, SDL_UDEV_DEVICE_VIDEO_CAPTURE, camera->path);
}
#endif

/* The pipe has no byte before this. It only has a few, even if SDL doesn't read them. */
static void TakePicture(FakeCamera *camera)
{
    const ssize_t written = write(camera->pipe[1], "", 1);
    REQUIRE(written == 1 || errno == EAGAIN);
}

/* A camera with this picture: the upper half is black and the lower half is white. */
static void SetupYUYV(FakeCamera *camera, int w, int h, int bytesperline)
{
    int x, y;

    camera->path = "/dev/video-test0";
    camera->bus_info = "usb-test-1";
    camera->capabilities = V4L2_CAP_STREAMING;
    camera->memory = V4L2_MEMORY_MMAP;
    camera->format = V4L2_PIX_FMT_YUYV;
    camera->w = w;
    camera->h = h;
    camera->bytesperline = bytesperline;
    camera->sizeimage = bytesperline * h;
    camera->image_size = camera->sizeimage;
    camera->image = (Uint8 *)SDL_malloc(camera->image_size);
    REQUIRE(camera->image != NULL);
    SDL_memset(camera->image, 0x55, camera->image_size);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            camera->image[y * bytesperline + x * 2] = (y < h / 2) ? 16 : 235;
            camera->image[y * bytesperline + x * 2 + 1] = 128;
        }
    }
}

static void StartCameras(void)
{
    SDL_SetHintWithPriority(SDL_HINT_CAMERA_DRIVER, "v4l2", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
}

static void Cleanup(void)
{
    int i;

    SDL_Quit();
    for (i = 0; i < MAX_DESCRIPTORS; i++) {
        REQUIRE(opened[i] == NULL);
    }
    for (i = 0; i < SDL_arraysize(cameras); i++) {
        if (cameras[i].path) {
            SDL_free(cameras[i].image);
            close(cameras[i].pipe[0]);
            close(cameras[i].pipe[1]);
        }
    }
}

static SDL_CameraID GetOnlyCamera(void)
{
    int count = 0;
    SDL_CameraID result = 0;
    SDL_CameraID *ids = SDL_GetCameras(&count);

    REQUIRE(ids != NULL);
    if (count == 1) {
        result = ids[0];
    }
    SDL_free(ids);
    return result;
}

static SDL_Surface *WaitForFrame(FakeCamera *camera, SDL_Camera *device)
{
    const Uint64 end = SDL_GetTicks() + 5000;
    SDL_Surface *frame = NULL;

    while (!frame && SDL_GetTicks() < end) {
        TakePicture(camera);
        SDL_Delay(2);
        frame = SDL_AcquireCameraFrame(device, NULL);
    }
    return frame;
}

/* Checks the picture from SetupYUYV() */
static void CheckPicture(SDL_Surface *frame)
{
    const int columns[] = { 0, frame->w / 2, frame->w - 1 };
    const int rows[] = { 0, frame->h / 2 - 1, frame->h / 2, frame->h - 1 };
    int i, j;

    for (i = 0; i < SDL_arraysize(rows); i++) {
        for (j = 0; j < SDL_arraysize(columns); j++) {
            const int expected = (i < 2) ? 0 : 255;
            Uint8 r = 1, g = 1, b = 1, a = 1;
            CHECK(SDL_ReadSurfacePixel(frame, columns[j], rows[i], &r, &g, &b, &a));
            if (SDL_abs(r - expected) > 2 || SDL_abs(g - expected) > 2 || SDL_abs(b - expected) > 2) {
                printf("wrong color %d,%d,%d at %d,%d\n", r, g, b, columns[j], rows[i]);
                CHECK(!"the picture is wrong");
            }
        }
    }
}

/* The tests */

static void CheckCapture(void)
{
    const SDL_CameraSpec spec = { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, cameras[0].w, cameras[0].h, 100, 1 };
    SDL_Camera *device;
    SDL_Surface *frame;

    StartCameras();
    Plug(&cameras[0]);
    device = SDL_OpenCamera(GetOnlyCamera(), &spec);
    REQUIRE(device != NULL);
    frame = WaitForFrame(&cameras[0], device);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->w, cameras[0].w);
    CHECK_INT(frame->h, cameras[0].h);
    CheckPicture(frame);
    SDL_ReleaseCameraFrame(device, frame);
    SDL_CloseCamera(device);
    Cleanup();
}

static void capture(void)
{
    SetupYUYV(&cameras[0], 64, 48, 128);
    CheckCapture();
}

/* Programs with many open files get such a descriptor */
static void capture_large_descriptor(void)
{
    struct rlimit limit;

    REQUIRE(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < MAX_DESCRIPTORS) {
        if (limit.rlim_max != RLIM_INFINITY && limit.rlim_max < MAX_DESCRIPTORS) {
            SKIP("this process can't have that many files");
        }
        limit.rlim_cur = MAX_DESCRIPTORS;
        REQUIRE(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }

    SetupYUYV(&cameras[0], 64, 48, 128);
    cameras[0].lowest_fd = FD_SETSIZE + 64;
    CheckCapture();
}

/* The same picture with three planes, where the lines of U and V have half the padding too */
static void SetupYUV420(FakeCamera *camera, int w, int h, int bytesperline)
{
    const int luma_size = bytesperline * h;
    int x, y;

    SetupYUYV(camera, w, h, bytesperline);
    camera->format = V4L2_PIX_FMT_YUV420;
    camera->sizeimage = luma_size + 2 * ((bytesperline + 1) / 2) * ((h + 1) / 2);
    camera->image_size = camera->sizeimage;
    SDL_free(camera->image);
    camera->image = (Uint8 *)SDL_malloc(camera->image_size);
    REQUIRE(camera->image != NULL);
    SDL_memset(camera->image, 0x55, luma_size);
    SDL_memset(camera->image + luma_size, 128, camera->image_size - luma_size);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            camera->image[y * bytesperline + x] = (y < h / 2) ? 16 : 235;
        }
    }
}

/* The driver has some padding at the end of each line */
static void capture_padded(void)
{
    SetupYUYV(&cameras[0], 312, 48, 640);
    CheckCapture();
    SetupYUV420(&cameras[0], 312, 48, 640);
    CheckCapture();
}

/* The same, for a camera that only supports read() */
static void capture_padded_read(void)
{
    SetupYUYV(&cameras[0], 312, 48, 640);
    cameras[0].capabilities = V4L2_CAP_READWRITE;
    CheckCapture();
}

/* The same, for a camera that writes to memory of the application */
static void capture_padded_userptr(void)
{
    SetupYUYV(&cameras[0], 312, 48, 640);
    cameras[0].memory = V4L2_MEMORY_USERPTR;
    CheckCapture();
}

/* Not all old drivers report how large the image is */
static void capture_read_without_size(void)
{
    SetupYUYV(&cameras[0], 312, 48, 640);
    cameras[0].capabilities = V4L2_CAP_READWRITE;
    cameras[0].sizeimage = 0;
    CheckCapture();
    SetupYUV420(&cameras[0], 312, 48, 640);
    cameras[0].capabilities = V4L2_CAP_READWRITE;
    cameras[0].sizeimage = 0;
    CheckCapture();
}

/* Nobody knows in advance how large a compressed image will be */
static void capture_mjpg_read(void)
{
    SDL_Camera *device;
    SDL_Surface *frame;
    int i;

    SetupYUYV(&cameras[0], 320, 240, 640);
    cameras[0].capabilities = V4L2_CAP_READWRITE;
    cameras[0].format = V4L2_PIX_FMT_MJPEG;
    cameras[0].bytesperline = 0;
    cameras[0].image_size = 5000;
    for (i = 0; i < cameras[0].image_size; i++) {
        cameras[0].image[i] = (Uint8)(i * 7);
    }

    StartCameras();
    Plug(&cameras[0]);
    device = SDL_OpenCamera(GetOnlyCamera(), NULL);
    REQUIRE(device != NULL);
    frame = WaitForFrame(&cameras[0], device);
    REQUIRE(frame != NULL);
    CHECK_INT(frame->format, SDL_PIXELFORMAT_MJPG);
    CHECK_INT(frame->pitch, cameras[0].image_size);
    if (frame->pitch == cameras[0].image_size) {
        CHECK(SDL_memcmp(frame->pixels, cameras[0].image, cameras[0].image_size) == 0);
    }
    SDL_ReleaseCameraFrame(device, frame);
    SDL_CloseCamera(device);
    Cleanup();
}

#ifdef SDL_USE_LIBUDEV
/* Returns the camera of the only event of this type, and drops all events */
static SDL_CameraID GetCameraEvent(Uint32 type)
{
    SDL_CameraID result = 0;
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        if (event.type == type) {
            CHECK_INT(result, 0);
            result = event.cdevice.which;
        }
    }
    return result;
}

/* The camera is unplugged for a moment, and the app hasn't closed it when it's back */
static void CheckReplug(const char *new_path)
{
    const SDL_CameraSpec spec = { SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 64, 48, 100, 1 };
    SDL_Camera *device, *new_device;
    SDL_CameraID id, new_id;
    SDL_Surface *frame;
    int i;

    SetupYUYV(&cameras[0], 64, 48, 128);
    SetupYUYV(&cameras[1], 64, 48, 128);
    cameras[1].path = new_path;

    StartCameras();
    Plug(&cameras[0]);
    id = GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_ADDED);
    REQUIRE(id != 0);
    device = SDL_OpenCamera(id, &spec);
    REQUIRE(device != NULL);
    SDL_ReleaseCameraFrame(device, WaitForFrame(&cameras[0], device));

    Unplug(&cameras[0]);
    CHECK_INT(GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_REMOVED), id);
    Plug(&cameras[1]);
    new_id = GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_ADDED);
    CHECK(new_id != 0);
    CHECK(new_id != id);

    /* If the new one is unplugged, SDL mustn't take the old one for it either. Which of them it finds first depends on
       the IDs, so try that with a few of them. */
    for (i = 0; i < 8; i++) {
        Unplug(&cameras[1]);
        CHECK_INT(GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_REMOVED), new_id);
        close(cameras[1].pipe[0]);
        close(cameras[1].pipe[1]);
        Plug(&cameras[1]);
        new_id = GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_ADDED);
        CHECK(new_id != 0);
    }
    SDL_CloseCamera(device);
    REQUIRE(GetOnlyCamera() == new_id && new_id != 0);

    new_device = SDL_OpenCamera(new_id, &spec);
    REQUIRE(new_device != NULL);
    frame = WaitForFrame(&cameras[1], new_device);
    REQUIRE(frame != NULL);
    CheckPicture(frame);
    SDL_ReleaseCameraFrame(new_device, frame);
    Unplug(&cameras[1]);
    CHECK_INT(GetCameraEvent(SDL_EVENT_CAMERA_DEVICE_REMOVED), new_id);
    SDL_CloseCamera(new_device);
    CHECK_INT(GetOnlyCamera(), 0);
    Cleanup();
}

static void replug_while_open(void)
{
    CheckReplug("/dev/video-test1");
}

static void replug_while_open_same_path(void)
{
    CheckReplug("/dev/video-test0");
}
#else
static void replug_while_open(void)
{
    SKIP("SDL was built without udev");
}

static void replug_while_open_same_path(void)
{
    SKIP("SDL was built without udev");
}
#endif

static const RegressionCase cases[] = {
    { "capture", capture },
    { "capture_large_descriptor", capture_large_descriptor },
    { "capture_padded", capture_padded },
    { "capture_padded_read", capture_padded_read },
    { "capture_padded_userptr", capture_padded_userptr },
    { "capture_read_without_size", capture_read_without_size },
    { "capture_mjpg_read", capture_mjpg_read },
    { "replug_while_open", replug_while_open },
    { "replug_while_open_same_path", replug_while_open_same_path },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
