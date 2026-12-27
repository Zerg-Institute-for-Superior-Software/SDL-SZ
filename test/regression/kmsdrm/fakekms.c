/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The kernel follows the rules of drivers/gpu/drm, for example that an object is only found by its ID if the type is
   right too, and EGL and GBM those of Mesa. Whatever takes time in reality, like a page flip, is done at once. */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fakekms.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>

#define VK_NO_PROTOTYPES
#include "video/khronos/vulkan/vulkan.h"

#ifndef EGL_SYNC_NATIVE_FENCE_ANDROID
#define EGL_SYNC_NATIVE_FENCE_ANDROID    0x3144
#define EGL_SYNC_NATIVE_FENCE_FD_ANDROID 0x3145
#endif

FakeKMS fakekms = {
    .num_displays = 1,
    .atomic = true,
    .cursor_size = 64,
    .num_vulkan_displays = 1,
    .num_vulkan_planes = 1,
    .vulkan_planes = { { -1, VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR } },
    .vulkan_surface_plane = -1
};

static void ReportError(const char *message)
{
    ++fakekms.num_errors;
    printf("fakekms: %s\n", message);
    fflush(stdout);
}

/* The IDs of the objects of the first display, the next one has the next number */
#define ENCODER_ID       20
#define CONNECTOR_ID     30
#define CRTC_ID          40
#define PRIMARY_PLANE_ID 50
#define CURSOR_PLANE_ID  60

#define CONSOLE_FB_ID 7

enum
{
    PLANE_TYPE = 100,
    PLANE_FB_ID,
    PLANE_CRTC_ID,
    PLANE_SRC_X,
    PLANE_SRC_Y,
    PLANE_SRC_W,
    PLANE_SRC_H,
    PLANE_CRTC_X,
    PLANE_CRTC_Y,
    PLANE_CRTC_W,
    PLANE_CRTC_H,
    PLANE_IN_FENCE_FD,
    CRTC_ACTIVE,
    CRTC_MODE_ID,
    CRTC_OUT_FENCE_PTR,
    CRTC_VRR_ENABLED,
    CONNECTOR_CRTC_ID,
    CONNECTOR_PANEL_ORIENTATION,
    CONNECTOR_VRR_CAPABLE
};

static const struct
{
    uint32_t id;
    const char *name;
    uint32_t object_type;
} properties[] = {
    { PLANE_TYPE, "type", DRM_MODE_OBJECT_PLANE },
    { PLANE_FB_ID, "FB_ID", DRM_MODE_OBJECT_PLANE },
    { PLANE_CRTC_ID, "CRTC_ID", DRM_MODE_OBJECT_PLANE },
    { PLANE_SRC_X, "SRC_X", DRM_MODE_OBJECT_PLANE },
    { PLANE_SRC_Y, "SRC_Y", DRM_MODE_OBJECT_PLANE },
    { PLANE_SRC_W, "SRC_W", DRM_MODE_OBJECT_PLANE },
    { PLANE_SRC_H, "SRC_H", DRM_MODE_OBJECT_PLANE },
    { PLANE_CRTC_X, "CRTC_X", DRM_MODE_OBJECT_PLANE },
    { PLANE_CRTC_Y, "CRTC_Y", DRM_MODE_OBJECT_PLANE },
    { PLANE_CRTC_W, "CRTC_W", DRM_MODE_OBJECT_PLANE },
    { PLANE_CRTC_H, "CRTC_H", DRM_MODE_OBJECT_PLANE },
    { PLANE_IN_FENCE_FD, "IN_FENCE_FD", DRM_MODE_OBJECT_PLANE },
    { CRTC_ACTIVE, "ACTIVE", DRM_MODE_OBJECT_CRTC },
    { CRTC_MODE_ID, "MODE_ID", DRM_MODE_OBJECT_CRTC },
    { CRTC_OUT_FENCE_PTR, "OUT_FENCE_PTR", DRM_MODE_OBJECT_CRTC },
    { CRTC_VRR_ENABLED, "VRR_ENABLED", DRM_MODE_OBJECT_CRTC },
    { CONNECTOR_CRTC_ID, "CRTC_ID", DRM_MODE_OBJECT_CONNECTOR },
    { CONNECTOR_PANEL_ORIENTATION, "panel orientation", DRM_MODE_OBJECT_CONNECTOR },
    { CONNECTOR_VRR_CAPABLE, "vrr_capable", DRM_MODE_OBJECT_CONNECTOR }
};

static const char *const plane_types[] = { "Overlay", "Primary", "Cursor" };
static const char *const panel_orientations[] = { "Normal", "Upside Down", "Left Side Up", "Right Side Up" };

static const struct
{
    uint16_t w;
    uint16_t h;
} mode_sizes[] = { { FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H }, { 1280, 720 }, { 640, 480 } };

struct gbm_device
{
    int fd;
    int num_users;
};

struct gbm_bo
{
    struct gbm_device *device;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    uint32_t handle;
    uint8_t *pixels;
    void *user_data;
    void (*destroy_user_data)(struct gbm_bo *, void *);

    /* For cursors */
    int num_screens;
    bool destroyed; /* it lives on while it is on a screen */

    /* For the buffers of a surface */
    bool locked;
    int frame;
};

#define BUFFERS_PER_SURFACE 4

struct gbm_surface
{
    struct gbm_device *device;
    struct gbm_bo *buffers[BUFFERS_PER_SURFACE];
    struct gbm_bo *front; /* set by eglSwapBuffers() until it is locked */
    int num_egl_surfaces;
};

typedef struct Framebuffer
{
    uint32_t id; /* 0 if this entry is unused */
    uint32_t width;
    uint32_t height;
    uint32_t handle;
} Framebuffer;

typedef struct Blob
{
    bool used;
    drmModeModeInfo mode;
} Blob;

typedef struct CRTC
{
    drmModeModeInfo mode;
    uint32_t fb_id; /* 0 if the primary plane is off */
} CRTC;

typedef struct FlipEvent
{
    void *user_data;
    uint32_t crtc_id;
} FlipEvent;

/* The events of the device can be read from its file, which is one end of a pipe */
static int device_fd = -1;
static int event_fd = -1;
static bool is_master;
static bool other_is_master;

static CRTC crtcs[FAKEKMS_MAX_DISPLAYS];
static int crtc_displays[FAKEKMS_MAX_DISPLAYS]; /* the display that shows the picture of a CRTC, or -1 */
static Framebuffer framebuffers[64];
static uint32_t next_fb_id = 1000;
static Blob blobs[64];
static struct gbm_bo *buffer_objects[256]; /* the index is the handle */

static void InitMode(drmModeModeInfo *mode, int index)
{
    memset(mode, 0, sizeof(*mode));
    mode->hdisplay = mode_sizes[index].w;
    mode->vdisplay = mode_sizes[index].h;
    mode->htotal = (uint16_t)(mode->hdisplay + 160);
    mode->vtotal = (uint16_t)(mode->vdisplay + 40);
    mode->vrefresh = 60;
    mode->clock = (uint32_t)mode->htotal * mode->vtotal * mode->vrefresh / 1000;
    mode->type = (index == 0) ? DRM_MODE_TYPE_PREFERRED : 0;
    snprintf(mode->name, sizeof(mode->name), "%dx%d", mode->hdisplay, mode->vdisplay);
}

static bool IsDevice(int fd)
{
    if (fd < 0 || fd != device_fd || fcntl(fd, F_GETFD) < 0) {
        errno = EBADF;
        return false;
    }
    return true;
}

static uint32_t GetObjectType(uint32_t id)
{
    const uint32_t n = (uint32_t)fakekms.num_displays;

    if (id >= ENCODER_ID && id < ENCODER_ID + n) {
        return DRM_MODE_OBJECT_ENCODER;
    }
    if (id >= CONNECTOR_ID && id < CONNECTOR_ID + n) {
        return DRM_MODE_OBJECT_CONNECTOR;
    }
    if (id >= CRTC_ID && id < CRTC_ID + n) {
        return DRM_MODE_OBJECT_CRTC;
    }
    if ((id >= PRIMARY_PLANE_ID && id < PRIMARY_PLANE_ID + n) || (id >= CURSOR_PLANE_ID && id < CURSOR_PLANE_ID + n)) {
        return DRM_MODE_OBJECT_PLANE;
    }
    return 0;
}

static Framebuffer *FindFramebuffer(uint32_t id)
{
    static Framebuffer console = { CONSOLE_FB_ID, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H, 0 };
    size_t i;

    if (id == CONSOLE_FB_ID) {
        return &console;
    }
    for (i = 0; id != 0 && i < SDL_arraysize(framebuffers); ++i) {
        if (framebuffers[i].id == id) {
            return &framebuffers[i];
        }
    }
    return NULL;
}

static int GetNumCRTCs(void)
{
    return fakekms.one_crtc ? 1 : fakekms.num_displays;
}

/* Returns the ID of the CRTC that a display uses, or 0. */
static uint32_t GetCRTCOfDisplay(int display)
{
    int i;

    for (i = 0; i < GetNumCRTCs(); ++i) {
        if (crtc_displays[i] == display) {
            return CRTC_ID + (uint32_t)i;
        }
    }
    return 0;
}

static void UpdateScreen(int crtc_index)
{
    const CRTC *crtc = &crtcs[crtc_index];
    const Framebuffer *fb = FindFramebuffer(crtc->fb_id);
    FakeKMSScreen *screen;

    if (crtc_displays[crtc_index] < 0) {
        return;
    }
    screen = &fakekms.screens[crtc_displays[crtc_index]];
    screen->w = crtc->mode.hdisplay;
    screen->h = crtc->mode.vdisplay;
    if (!fb) {
        screen->frame = -1;
    } else if (fb->id == CONSOLE_FB_ID) {
        screen->frame = 0;
    } else {
        screen->frame = buffer_objects[fb->handle] ? buffer_objects[fb->handle]->frame : -1;
    }
}

static void ShowFramebuffer(int crtc_index, uint32_t fb_id, int w, int h)
{
    const int display = crtc_displays[crtc_index];

    crtcs[crtc_index].fb_id = fb_id;
    if (display >= 0) {
        fakekms.screens[display].picture_x = 0;
        fakekms.screens[display].picture_y = 0;
        fakekms.screens[display].picture_w = w;
        fakekms.screens[display].picture_h = h;
        fakekms.screens[display].src_w = w;
        fakekms.screens[display].src_h = h;
    }
    UpdateScreen(crtc_index);
}

/* Connects a display to a CRTC. It is disconnected from the one that it has used, like the display that has used this CRTC. */
static void ConnectDisplay(int crtc_index, int display)
{
    int i;

    if (crtc_displays[crtc_index] == display) {
        return;
    }
    for (i = 0; i < FAKEKMS_MAX_DISPLAYS; ++i) {
        if (crtc_displays[i] == display || i == crtc_index) {
            ShowFramebuffer(i, 0, 0, 0);
            crtc_displays[i] = -1;
        }
    }
    crtc_displays[crtc_index] = display;
}

void FakeKMS_ShowConsole(void)
{
    int i;

    for (i = 0; i < FAKEKMS_MAX_DISPLAYS; ++i) {
        crtc_displays[i] = i;
        ShowFramebuffer(i, 0, 0, 0);
    }
    for (i = 0; i < FAKEKMS_MAX_DISPLAYS; ++i) {
        const int display = i + fakekms.num_displays_off;

        if (fakekms.num_displays_off == 0 || display < fakekms.num_displays) {
            crtc_displays[i] = display;
            InitMode(&crtcs[i].mode, 0);
            ShowFramebuffer(i, CONSOLE_FB_ID, FAKEKMS_CONSOLE_W, FAKEKMS_CONSOLE_H);
        } else {
            crtc_displays[i] = -1;
            memset(&crtcs[i], 0, sizeof(crtcs[i]));
        }
    }
}

static bool Fails(int *count)
{
    if (*count > 0) {
        --*count;
        return true;
    }
    return false;
}

int FakeKMS_open(const char *path, int flags, ...)
{
    int fds[2];

    if (strcmp(path, "/dev/dri/card0") != 0) {
        errno = ENOENT;
        return -1;
    }

    if (event_fd >= 0) {
        close(event_fd);
    } else {
        FakeKMS_ShowConsole();
    }
    if (pipe(fds) < 0) {
        event_fd = -1;
        return -1;
    }
    device_fd = fds[0];
    event_fd = fds[1];
    is_master = !other_is_master;
    return device_fd;
}

bool FakeKMS_IsMaster(void)
{
    return is_master && IsDevice(device_fd);
}

/* ---- libdrm ---- */

static void *AllocObject(size_t size)
{
    void *object = calloc(1, size);

    if (!object) {
        abort();
    }
    ++fakekms.num_drm_objects;
    return object;
}

static void FreeObject(void *object)
{
    --fakekms.num_drm_objects;
    free(object);
}

static void *AllocArray(size_t count, size_t size)
{
    void *array = calloc(count + 1, size);

    if (!array) {
        abort();
    }
    return array;
}

int drmIoctl(int fd, unsigned long request, void *arg)
{
    errno = EINVAL;
    return -1;
}

int drmGetCap(int fd, uint64_t capability, uint64_t *value)
{
    if (!IsDevice(fd)) {
        return -errno;
    }
    switch (capability) {
    case DRM_CAP_CURSOR_WIDTH:
    case DRM_CAP_CURSOR_HEIGHT:
        *value = (uint64_t)fakekms.cursor_size;
        return 0;
    case DRM_CAP_ASYNC_PAGE_FLIP:
        *value = 1;
        return 0;
    default:
        errno = EINVAL;
        return -errno;
    }
}

int drmSetClientCap(int fd, uint64_t capability, uint64_t value)
{
    if (!IsDevice(fd)) {
        return -errno;
    }
    if (capability == DRM_CLIENT_CAP_ATOMIC && !fakekms.atomic) {
        errno = EOPNOTSUPP;
        return -errno;
    }
    return 0;
}

int drmSetMaster(int fd)
{
    if (!IsDevice(fd)) {
        return -1;
    }
    if (other_is_master) {
        errno = EBUSY;
        return -1;
    }
    is_master = true;
    return 0;
}

int drmDropMaster(int fd)
{
    if (!IsDevice(fd)) {
        return -1;
    }
    if (!is_master) {
        errno = EINVAL;
        return -1;
    }
    if (fakekms.cannot_drop_master) {
        errno = EACCES;
        return -1;
    }
    is_master = false;
    return 0;
}

int drmAuthMagic(int fd, drm_magic_t magic)
{
    if (IsDevice(fd)) {
        errno = is_master ? EINVAL : EACCES;
    }
    return -errno;
}

drmModeResPtr drmModeGetResources(int fd)
{
    const int n = fakekms.num_displays;
    drmModeResPtr res;
    int i;

    if (!IsDevice(fd)) {
        return NULL;
    }
    res = (drmModeResPtr)AllocObject(sizeof(*res));
    res->count_crtcs = GetNumCRTCs();
    res->count_connectors = res->count_encoders = n;
    res->crtcs = (uint32_t *)AllocArray(n, sizeof(uint32_t));
    res->connectors = (uint32_t *)AllocArray(n, sizeof(uint32_t));
    res->encoders = (uint32_t *)AllocArray(n, sizeof(uint32_t));
    for (i = 0; i < n; ++i) {
        res->crtcs[i] = CRTC_ID + i;
        res->connectors[i] = CONNECTOR_ID + i;
        res->encoders[i] = ENCODER_ID + i;
    }
    res->max_width = res->max_height = 16384;
    return res;
}

void drmModeFreeResources(drmModeResPtr ptr)
{
    if (ptr) {
        free(ptr->crtcs);
        free(ptr->connectors);
        free(ptr->encoders);
        FreeObject(ptr);
    }
}

static uint32_t GetPossibleCRTCsOfDisplay(int display)
{
    return fakekms.num_displays_off ? (1u << GetNumCRTCs()) - 1 : 1u << display;
}

drmModeConnectorPtr drmModeGetConnector(int fd, uint32_t connector_id)
{
    drmModeConnectorPtr conn;
    int i;

    if (!IsDevice(fd) || GetObjectType(connector_id) != DRM_MODE_OBJECT_CONNECTOR) {
        return NULL;
    }
    conn = (drmModeConnectorPtr)AllocObject(sizeof(*conn));
    conn->connector_id = connector_id;
    conn->encoder_id = ENCODER_ID + (connector_id - CONNECTOR_ID);
    conn->connector_type = DRM_MODE_CONNECTOR_HDMIA;
    conn->connector_type_id = 1 + (connector_id - CONNECTOR_ID);
    conn->connection = DRM_MODE_CONNECTED;
    conn->count_modes = SDL_arraysize(mode_sizes);
    conn->modes = (drmModeModeInfoPtr)AllocArray(SDL_arraysize(mode_sizes), sizeof(*conn->modes));
    for (i = 0; i < conn->count_modes; ++i) {
        InitMode(&conn->modes[i], i);
    }
    conn->count_encoders = 1;
    conn->encoders = (uint32_t *)AllocArray(1, sizeof(uint32_t));
    conn->encoders[0] = conn->encoder_id;
    if (!GetCRTCOfDisplay((int)(connector_id - CONNECTOR_ID))) {
        conn->encoder_id = 0;
    }
    if (fakekms.no_encoder && connector_id == CONNECTOR_ID + (uint32_t)fakekms.num_displays - 1) {
        conn->encoder_id = 0;
        conn->count_encoders = 0;
    }
    return conn;
}

void drmModeFreeConnector(drmModeConnectorPtr ptr)
{
    if (ptr) {
        free(ptr->modes);
        free(ptr->encoders);
        FreeObject(ptr);
    }
}

const char *drmModeGetConnectorTypeName(uint32_t connector_type)
{
    return (connector_type == DRM_MODE_CONNECTOR_HDMIA) ? "HDMI-A" : NULL;
}

drmModeEncoderPtr drmModeGetEncoder(int fd, uint32_t encoder_id)
{
    drmModeEncoderPtr encoder;

    if (!IsDevice(fd) || GetObjectType(encoder_id) != DRM_MODE_OBJECT_ENCODER) {
        return NULL;
    }
    encoder = (drmModeEncoderPtr)AllocObject(sizeof(*encoder));
    encoder->encoder_id = encoder_id;
    encoder->crtc_id = GetCRTCOfDisplay((int)(encoder_id - ENCODER_ID));
    encoder->possible_crtcs = GetPossibleCRTCsOfDisplay((int)(encoder_id - ENCODER_ID));
    if (fakekms.no_crtc && encoder_id == ENCODER_ID + (uint32_t)fakekms.num_displays - 1) {
        encoder->crtc_id = 0;
        encoder->possible_crtcs = 0;
    }
    return encoder;
}

void drmModeFreeEncoder(drmModeEncoderPtr ptr)
{
    if (ptr) {
        FreeObject(ptr);
    }
}

drmModeCrtcPtr drmModeGetCrtc(int fd, uint32_t crtc_id)
{
    drmModeCrtcPtr crtc;

    if (!IsDevice(fd) || GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC) {
        return NULL;
    }
    crtc = (drmModeCrtcPtr)AllocObject(sizeof(*crtc));
    crtc->crtc_id = crtc_id;
    crtc->buffer_id = crtcs[crtc_id - CRTC_ID].fb_id;
    crtc->mode = crtcs[crtc_id - CRTC_ID].mode;
    crtc->mode_valid = (crtc->mode.hdisplay != 0);
    crtc->width = crtc->mode.hdisplay;
    crtc->height = crtc->mode.vdisplay;
    return crtc;
}

void drmModeFreeCrtc(drmModeCrtcPtr ptr)
{
    if (ptr) {
        FreeObject(ptr);
    }
}

int drmModeSetCrtc(int fd, uint32_t crtc_id, uint32_t fb_id, uint32_t x, uint32_t y, uint32_t *connectors, int count,
                   drmModeModeInfoPtr mode)
{
    const uint32_t crtc_index = crtc_id - CRTC_ID;
    const Framebuffer *fb;
    int display;

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!is_master) {
        return -EACCES;
    }
    if (Fails(&fakekms.failing_mode_changes)) {
        return -EBUSY;
    }
    if (GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC) {
        return -ENOENT;
    }
    if (count != 1 || GetObjectType(connectors[0]) != DRM_MODE_OBJECT_CONNECTOR || !mode) {
        return -EINVAL;
    }
    display = (int)(connectors[0] - CONNECTOR_ID);
    if (!(GetPossibleCRTCsOfDisplay(display) & (1u << crtc_index))) {
        return -EINVAL;
    }
    fb = FindFramebuffer(fb_id);
    if (!fb) {
        return -ENOENT;
    }
    if (x + mode->hdisplay > fb->width || y + mode->vdisplay > fb->height) {
        return -ENOSPC;
    }
    ConnectDisplay((int)crtc_index, display);
    crtcs[crtc_index].mode = *mode;
    ShowFramebuffer((int)crtc_index, fb_id, mode->hdisplay, mode->vdisplay);
    return 0;
}

static int AddFramebuffer(uint32_t width, uint32_t height, uint32_t handle, uint32_t *fb_id)
{
    size_t i;

    if (Fails(&fakekms.failing_framebuffers)) {
        return -ENOMEM;
    }
    if (handle >= SDL_arraysize(buffer_objects) || !buffer_objects[handle]) {
        return -ENOENT;
    }
    for (i = 0; i < SDL_arraysize(framebuffers); ++i) {
        if (!framebuffers[i].id) {
            framebuffers[i].id = next_fb_id++;
            framebuffers[i].width = width;
            framebuffers[i].height = height;
            framebuffers[i].handle = handle;
            *fb_id = framebuffers[i].id;
            ++fakekms.num_framebuffers;
            return 0;
        }
    }
    return -ENOMEM;
}

int drmModeAddFB(int fd, uint32_t width, uint32_t height, uint8_t depth, uint8_t bpp, uint32_t pitch, uint32_t bo_handle,
                 uint32_t *buf_id)
{
    return IsDevice(fd) ? AddFramebuffer(width, height, bo_handle, buf_id) : -errno;
}

int drmModeAddFB2(int fd, uint32_t width, uint32_t height, uint32_t pixel_format, const uint32_t bo_handles[4],
                  const uint32_t pitches[4], const uint32_t offsets[4], uint32_t *buf_id, uint32_t flags)
{
    return IsDevice(fd) ? AddFramebuffer(width, height, bo_handles[0], buf_id) : -errno;
}

int drmModeAddFB2WithModifiers(int fd, uint32_t width, uint32_t height, uint32_t pixel_format, const uint32_t bo_handles[4],
                               const uint32_t pitches[4], const uint32_t offsets[4], const uint64_t modifier[4],
                               uint32_t *buf_id, uint32_t flags)
{
    return -EINVAL; /* the driver has no modifiers */
}

int drmModeRmFB(int fd, uint32_t fb_id)
{
    Framebuffer *fb = FindFramebuffer(fb_id);
    int i;

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!fb || fb_id == CONSOLE_FB_ID) {
        return -ENOENT;
    }
    /* The planes that show it are turned off */
    for (i = 0; i < fakekms.num_displays; ++i) {
        if (crtcs[i].fb_id == fb_id) {
            ShowFramebuffer(i, 0, 0, 0);
        }
    }
    fb->id = 0;
    --fakekms.num_framebuffers;
    return 0;
}

drmModeFBPtr drmModeGetFB(int fd, uint32_t fb_id)
{
    return NULL;
}

void drmModeFreeFB(drmModeFBPtr ptr)
{
}

static void FreeCursor(struct gbm_bo *bo)
{
    if (bo->destroyed && bo->num_screens == 0) {
        free(bo->pixels);
        free(bo);
    }
}

static void HideCursor(int display)
{
    struct gbm_bo *cursor = fakekms.screens[display].cursor;

    if (cursor) {
        --cursor->num_screens;
        FreeCursor(cursor);
        fakekms.screens[display].cursor = NULL;
    }
}

static int SetCursor(int fd, uint32_t crtc_id, uint32_t bo_handle)
{

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!is_master) {
        return -EACCES;
    }
    if (GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC) {
        return -ENOENT;
    }
    if (bo_handle && (bo_handle >= SDL_arraysize(buffer_objects) || !buffer_objects[bo_handle])) {
        return -ENOENT;
    }
    HideCursor((int)(crtc_id - CRTC_ID));
    if (bo_handle) {
        fakekms.screens[crtc_id - CRTC_ID].cursor = buffer_objects[bo_handle];
        ++buffer_objects[bo_handle]->num_screens;
    }
    return 0;
}

int drmModeSetCursor(int fd, uint32_t crtc_id, uint32_t bo_handle, uint32_t width, uint32_t height)
{
    return SetCursor(fd, crtc_id, bo_handle);
}

int drmModeSetCursor2(int fd, uint32_t crtc_id, uint32_t bo_handle, uint32_t width, uint32_t height, int32_t hot_x, int32_t hot_y)
{
    return SetCursor(fd, crtc_id, bo_handle);
}

int drmModeMoveCursor(int fd, uint32_t crtc_id, int x, int y)
{
    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!is_master) {
        return -EACCES;
    }
    if (GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC) {
        return -ENOENT;
    }
    fakekms.screens[crtc_id - CRTC_ID].cursor_x = x;
    fakekms.screens[crtc_id - CRTC_ID].cursor_y = y;
    return 0;
}

Uint32 FakeKMS_GetCursorPixel(int display, int x, int y)
{
    const struct gbm_bo *bo = fakekms.screens[display].cursor;
    Uint32 pixel;

    memcpy(&pixel, bo->pixels + (size_t)y * bo->stride + (size_t)x * 4, sizeof(pixel));
    return pixel;
}

int drmModePageFlip(int fd, uint32_t crtc_id, uint32_t fb_id, uint32_t flags, void *user_data)
{
    const uint32_t display = crtc_id - CRTC_ID;
    const Framebuffer *fb = FindFramebuffer(fb_id);

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!is_master) {
        return -EACCES;
    }
    if (GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC || !fb) {
        return -ENOENT;
    }
    if (!crtcs[display].fb_id) {
        return -EBUSY; /* "The framebuffer is currently unbound, presumably due to a hotplug event" */
    }
    if (crtcs[display].mode.hdisplay > fb->width || crtcs[display].mode.vdisplay > fb->height) {
        return -ENOSPC;
    }
    if (crtcs[display].fb_id == CONSOLE_FB_ID) {
        return -EINVAL; /* "Page flip is not allowed to change frame buffer format", the console has no alpha channel */
    }
    if (Fails(&fakekms.failing_commits)) {
        return -EBUSY;
    }
    ShowFramebuffer((int)display, fb_id, crtcs[display].mode.hdisplay, crtcs[display].mode.vdisplay);
    if ((flags & DRM_MODE_PAGE_FLIP_EVENT) && !fakekms.lost_flips) {
        FlipEvent event;
        SDL_zero(event);
        event.user_data = user_data;
        event.crtc_id = crtc_id;
        if (write(event_fd, &event, sizeof(event)) != sizeof(event)) {
            abort();
        }
    }
    return 0;
}

int drmHandleEvent(int fd, drmEventContextPtr evctx)
{
    FlipEvent events[16];
    ssize_t size;
    size_t i;

    size = read(fd, events, sizeof(events));
    if (size < 0) {
        return -1;
    }
    for (i = 0; i < (size_t)size / sizeof(events[0]); ++i) {
        if (evctx->version >= 3 && evctx->page_flip_handler2) {
            evctx->page_flip_handler2(fd, 0, 0, 0, events[i].crtc_id, events[i].user_data);
        } else if (evctx->version >= 2 && evctx->page_flip_handler) {
            evctx->page_flip_handler(fd, 0, 0, 0, events[i].user_data);
        }
    }
    return 0;
}

drmModePlaneResPtr drmModeGetPlaneResources(int fd)
{
    drmModePlaneResPtr res;
    int i;

    if (!IsDevice(fd)) {
        return NULL;
    }
    res = (drmModePlaneResPtr)AllocObject(sizeof(*res));
    res->count_planes = (uint32_t)(2 * fakekms.num_displays);
    res->planes = (uint32_t *)AllocArray(res->count_planes, sizeof(uint32_t));
    for (i = 0; i < fakekms.num_displays; ++i) {
        res->planes[2 * i] = CURSOR_PLANE_ID + i;
        res->planes[2 * i + 1] = PRIMARY_PLANE_ID + i;
    }
    return res;
}

void drmModeFreePlaneResources(drmModePlaneResPtr ptr)
{
    if (ptr) {
        free(ptr->planes);
        FreeObject(ptr);
    }
}

static uint32_t GetPossibleCRTCs(uint32_t plane_id)
{
    if (fakekms.no_plane) {
        return 0;
    }
    if (fakekms.shared_planes && plane_id < CURSOR_PLANE_ID) {
        return (1u << fakekms.num_displays) - 1;
    }
    return 1u << (plane_id - ((plane_id >= CURSOR_PLANE_ID) ? CURSOR_PLANE_ID : PRIMARY_PLANE_ID));
}

drmModePlanePtr drmModeGetPlane(int fd, uint32_t plane_id)
{
    drmModePlanePtr plane;

    if (!IsDevice(fd) || GetObjectType(plane_id) != DRM_MODE_OBJECT_PLANE) {
        return NULL;
    }
    plane = (drmModePlanePtr)AllocObject(sizeof(*plane));
    plane->plane_id = plane_id;
    plane->possible_crtcs = GetPossibleCRTCs(plane_id);
    if (plane_id < CURSOR_PLANE_ID) {
        plane->crtc_id = CRTC_ID + (plane_id - PRIMARY_PLANE_ID);
    }
    plane->count_formats = 2;
    plane->formats = (uint32_t *)AllocArray(plane->count_formats, sizeof(uint32_t));
    plane->formats[0] = GBM_FORMAT_XRGB8888;
    plane->formats[1] = GBM_FORMAT_ARGB8888;
    return plane;
}

void drmModeFreePlane(drmModePlanePtr ptr)
{
    if (ptr) {
        free(ptr->formats);
        FreeObject(ptr);
    }
}

int drmModeSetPlane(int fd, uint32_t plane_id, uint32_t crtc_id, uint32_t fb_id, uint32_t flags, int32_t crtc_x, int32_t crtc_y,
                    uint32_t crtc_w, uint32_t crtc_h, uint32_t src_x, uint32_t src_y, uint32_t src_w, uint32_t src_h)
{
    return -EINVAL;
}

static uint64_t GetPropertyValue(uint32_t object_id, uint32_t property_id)
{
    switch (property_id) {
    case PLANE_TYPE:
        return (object_id >= CURSOR_PLANE_ID) ? DRM_PLANE_TYPE_CURSOR : DRM_PLANE_TYPE_PRIMARY;
    case PLANE_FB_ID:
        return (object_id >= CURSOR_PLANE_ID) ? 0 : crtcs[object_id - PRIMARY_PLANE_ID].fb_id;
    case CRTC_ACTIVE:
        return 1;
    case CONNECTOR_CRTC_ID:
        return GetCRTCOfDisplay((int)(object_id - CONNECTOR_ID));
    case CONNECTOR_PANEL_ORIENTATION:
        return (uint64_t)fakekms.panel_orientation;
    default:
        return 0;
    }
}

drmModeObjectPropertiesPtr drmModeObjectGetProperties(int fd, uint32_t object_id, uint32_t object_type)
{
    drmModeObjectPropertiesPtr props;
    size_t i;

    if (!IsDevice(fd)) {
        return NULL;
    }
    if (GetObjectType(object_id) != object_type) {
        errno = ENOENT;
        return NULL;
    }
    if (object_type == fakekms.no_properties && GetObjectType(object_id + 1) != object_type) {
        errno = ENOENT; /* it was removed */
        return NULL;
    }
    props = (drmModeObjectPropertiesPtr)AllocObject(sizeof(*props));
    props->props = (uint32_t *)AllocArray(SDL_arraysize(properties), sizeof(uint32_t));
    props->prop_values = (uint64_t *)AllocArray(SDL_arraysize(properties), sizeof(uint64_t));
    for (i = 0; i < SDL_arraysize(properties); ++i) {
        if (properties[i].object_type == object_type) {
            props->props[props->count_props] = properties[i].id;
            props->prop_values[props->count_props] = GetPropertyValue(object_id, properties[i].id);
            ++props->count_props;
        }
    }
    return props;
}

void drmModeFreeObjectProperties(drmModeObjectPropertiesPtr ptr)
{
    if (ptr) {
        free(ptr->props);
        free(ptr->prop_values);
        FreeObject(ptr);
    }
}

int drmModeObjectSetProperty(int fd, uint32_t object_id, uint32_t object_type, uint32_t property_id, uint64_t value)
{
    if (!IsDevice(fd)) {
        return -errno;
    }
    return is_master ? 0 : -EACCES;
}

static void SetEnumValues(drmModePropertyPtr prop, const char *const *names, int count)
{
    int i;

    prop->flags = DRM_MODE_PROP_ENUM | DRM_MODE_PROP_IMMUTABLE;
    prop->count_values = count;
    prop->values = (uint64_t *)AllocArray(count, sizeof(uint64_t));
    prop->count_enums = count;
    prop->enums = (struct drm_mode_property_enum *)AllocArray(count, sizeof(*prop->enums));
    for (i = 0; i < count; ++i) {
        prop->values[i] = (uint64_t)i;
        prop->enums[i].value = (uint64_t)i;
        SDL_strlcpy(prop->enums[i].name, names[i], sizeof(prop->enums[i].name));
    }
}

drmModePropertyPtr drmModeGetProperty(int fd, uint32_t property_id)
{
    drmModePropertyPtr prop;
    size_t i;

    if (!IsDevice(fd)) {
        return NULL;
    }
    for (i = 0; i < SDL_arraysize(properties); ++i) {
        if (properties[i].id == property_id) {
            prop = (drmModePropertyPtr)AllocObject(sizeof(*prop));
            prop->prop_id = property_id;
            SDL_strlcpy(prop->name, properties[i].name, sizeof(prop->name));
            if (property_id == PLANE_TYPE) {
                SetEnumValues(prop, plane_types, SDL_arraysize(plane_types));
            } else if (property_id == CONNECTOR_PANEL_ORIENTATION) {
                SetEnumValues(prop, panel_orientations, SDL_arraysize(panel_orientations));
            }
            return prop;
        }
    }
    return NULL;
}

void drmModeFreeProperty(drmModePropertyPtr ptr)
{
    if (ptr) {
        free(ptr->values);
        free(ptr->enums);
        FreeObject(ptr);
    }
}

struct _drmModeAtomicReq
{
    int count;
    struct
    {
        uint32_t object_id;
        uint32_t property_id;
        uint64_t value;
    } items[64];
};

drmModeAtomicReqPtr drmModeAtomicAlloc(void)
{
    return (drmModeAtomicReqPtr)AllocObject(sizeof(struct _drmModeAtomicReq));
}

void drmModeAtomicFree(drmModeAtomicReqPtr req)
{
    if (req) {
        FreeObject(req);
    }
}

int drmModeAtomicAddProperty(drmModeAtomicReqPtr req, uint32_t object_id, uint32_t property_id, uint64_t value)
{
    if (!req) {
        return -EINVAL;
    }
    if (req->count == SDL_arraysize(req->items)) {
        return -ENOMEM;
    }
    req->items[req->count].object_id = object_id;
    req->items[req->count].property_id = property_id;
    req->items[req->count].value = value;
    return ++req->count;
}

int drmModeAtomicCommit(int fd, const drmModeAtomicReqPtr req, uint32_t flags, void *user_data)
{
    const drmModeModeInfo *mode = NULL;
    int32_t *out_fence = NULL;
    uint32_t plane_id = 0;
    uint32_t crtc_id = 0;
    uint32_t fb_id = 0;
    uint64_t src_w = 0;
    uint64_t src_h = 0;
    int crtc_x = 0;
    int crtc_y = 0;
    int crtc_w = 0;
    int crtc_h = 0;
    int i;

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (!is_master) {
        return -EACCES;
    }

    for (i = 0; i < req->count; ++i) {
        const uint32_t property_id = req->items[i].property_id;
        const uint64_t value = req->items[i].value;
        size_t j;

        for (j = 0; j < SDL_arraysize(properties); ++j) {
            if (properties[j].id == property_id && properties[j].object_type == GetObjectType(req->items[i].object_id)) {
                break;
            }
        }
        if (j == SDL_arraysize(properties)) {
            return -ENOENT;
        }

        if (properties[j].object_type == DRM_MODE_OBJECT_PLANE) {
            plane_id = req->items[i].object_id;
        }
        switch (property_id) {
        case PLANE_FB_ID:
            fb_id = (uint32_t)value;
            break;
        case PLANE_CRTC_ID:
            crtc_id = (uint32_t)value;
            break;
        case PLANE_SRC_W:
            src_w = value;
            break;
        case PLANE_SRC_H:
            src_h = value;
            break;
        case PLANE_CRTC_X:
            crtc_x = (int)(int64_t)value;
            break;
        case PLANE_CRTC_Y:
            crtc_y = (int)(int64_t)value;
            break;
        case PLANE_CRTC_W:
            crtc_w = (int)value;
            break;
        case PLANE_CRTC_H:
            crtc_h = (int)value;
            break;
        case PLANE_IN_FENCE_FD:
            if (fcntl((int)value, F_GETFD) < 0) {
                return -EINVAL;
            }
            break;
        case CRTC_MODE_ID:
            if (value >= SDL_arraysize(blobs) || !blobs[value].used || !(flags & DRM_MODE_ATOMIC_ALLOW_MODESET)) {
                return -EINVAL;
            }
            mode = &blobs[value].mode;
            break;
        case CRTC_OUT_FENCE_PTR:
            out_fence = (int32_t *)(uintptr_t)value;
            *out_fence = -1;
            break;
        default:
            break;
        }
    }

    if (Fails(&fakekms.failing_commits)) {
        return -EBUSY;
    }

    /* SDL always sets one plane */
    {
        const Framebuffer *fb = FindFramebuffer(fb_id);
        const uint32_t display = crtc_id - CRTC_ID;

        if (GetObjectType(crtc_id) != DRM_MODE_OBJECT_CRTC || !fb || !(GetPossibleCRTCs(plane_id) & (1u << display))) {
            return -EINVAL;
        }
        if (plane_id != PRIMARY_PLANE_ID + display) {
            return -EINVAL; /* a plane can't switch directly from one CRTC to another */
        }
        if (src_w > ((uint64_t)fb->width << 16) || src_h > ((uint64_t)fb->height << 16)) {
            return -ENOSPC;
        }
        if (mode) {
            crtcs[display].mode = *mode;
        }
        ShowFramebuffer((int)display, fb_id, crtc_w, crtc_h);
        if (display < FAKEKMS_MAX_DISPLAYS) {
            fakekms.screens[display].picture_x = crtc_x;
            fakekms.screens[display].picture_y = crtc_y;
            fakekms.screens[display].src_w = (int)(src_w >> 16);
            fakekms.screens[display].src_h = (int)(src_h >> 16);
        }
    }

    if (out_fence) {
        *out_fence = open("/dev/null", O_RDONLY | O_CLOEXEC);
    }
    return 0;
}

int drmModeCreatePropertyBlob(int fd, const void *data, size_t size, uint32_t *id)
{
    uint32_t i;

    if (!IsDevice(fd)) {
        return -errno;
    }
    if (size != sizeof(drmModeModeInfo)) {
        return -EINVAL;
    }
    for (i = 1; i < SDL_arraysize(blobs); ++i) {
        if (!blobs[i].used) {
            blobs[i].used = true;
            memcpy(&blobs[i].mode, data, size);
            ++fakekms.num_blobs;
            *id = i;
            return 0;
        }
    }
    return -ENOMEM;
}

int drmModeDestroyPropertyBlob(int fd, uint32_t id)
{
    if (!IsDevice(fd)) {
        return -errno;
    }
    if (id >= SDL_arraysize(blobs) || !blobs[id].used) {
        return -ENOENT;
    }
    blobs[id].used = false;
    --fakekms.num_blobs;
    return 0;
}

/* ---- libgbm ---- */

struct gbm_device *gbm_create_device(int fd)
{
    struct gbm_device *device;

    if (!IsDevice(fd) || fakekms.no_gbm_device) {
        return NULL;
    }
    device = (struct gbm_device *)AllocArray(1, sizeof(*device));
    device->fd = fd;
    ++fakekms.num_gbm_devices;
    return device;
}

void gbm_device_destroy(struct gbm_device *gbm)
{
    if (gbm->num_users) {
        ReportError("a GBM device is destroyed before its buffers and surfaces");
    }
    --fakekms.num_gbm_devices;
    free(gbm);
}

int gbm_device_is_format_supported(struct gbm_device *gbm, uint32_t format, uint32_t flags)
{
    return format == GBM_FORMAT_ARGB8888 || format == GBM_FORMAT_XRGB8888;
}

static struct gbm_bo *CreateBuffer(struct gbm_device *gbm, uint32_t width, uint32_t height, uint32_t format)
{
    uint32_t i;

    for (i = 1; i < SDL_arraysize(buffer_objects); ++i) {
        if (!buffer_objects[i]) {
            struct gbm_bo *bo = (struct gbm_bo *)AllocArray(1, sizeof(*bo));
            bo->device = gbm;
            bo->width = width;
            bo->height = height;
            bo->stride = width * 4 + 64;
            bo->format = format;
            bo->handle = i;
            buffer_objects[i] = bo;
            return bo;
        }
    }
    errno = ENOMEM;
    return NULL;
}

static void DestroyBuffer(struct gbm_bo *bo)
{
    if (bo->destroy_user_data) {
        bo->destroy_user_data(bo, bo->user_data);
    }
    buffer_objects[bo->handle] = NULL;
    free(bo);
}

/* SDL creates only the cursors with this */
struct gbm_bo *gbm_bo_create(struct gbm_device *gbm, uint32_t width, uint32_t height, uint32_t format, uint32_t flags)
{
    struct gbm_bo *bo = CreateBuffer(gbm, width, height, format);

    if (bo) {
        bo->pixels = (uint8_t *)AllocArray(height, bo->stride);
        ++gbm->num_users;
        ++fakekms.num_cursor_bos;
    }
    return bo;
}

void gbm_bo_destroy(struct gbm_bo *bo)
{
    --bo->device->num_users;
    --fakekms.num_cursor_bos;
    buffer_objects[bo->handle] = NULL;
    bo->destroyed = true;
    FreeCursor(bo);
}

int gbm_bo_write(struct gbm_bo *bo, const void *buf, size_t count)
{
    if (count > (size_t)bo->stride * bo->height) {
        ReportError("gbm_bo_write() with more data than the buffer can hold");
        errno = EINVAL;
        return -1;
    }
    memcpy(bo->pixels, buf, count);
    return 0;
}

uint32_t gbm_bo_get_width(struct gbm_bo *bo)
{
    return bo->width;
}

uint32_t gbm_bo_get_height(struct gbm_bo *bo)
{
    return bo->height;
}

uint32_t gbm_bo_get_stride(struct gbm_bo *bo)
{
    return bo->stride;
}

uint32_t gbm_bo_get_stride_for_plane(struct gbm_bo *bo, int plane)
{
    return bo->stride;
}

uint32_t gbm_bo_get_format(struct gbm_bo *bo)
{
    return bo->format;
}

uint32_t gbm_bo_get_offset(struct gbm_bo *bo, int plane)
{
    return 0;
}

struct gbm_device *gbm_bo_get_device(struct gbm_bo *bo)
{
    return bo->device;
}

union gbm_bo_handle gbm_bo_get_handle(struct gbm_bo *bo)
{
    union gbm_bo_handle handle;

    SDL_zero(handle);
    handle.u32 = bo->handle;
    return handle;
}

union gbm_bo_handle gbm_bo_get_handle_for_plane(struct gbm_bo *bo, int plane)
{
    return gbm_bo_get_handle(bo);
}

uint64_t gbm_bo_get_modifier(struct gbm_bo *bo)
{
    return 0x00ffffffffffffffULL; /* DRM_FORMAT_MOD_INVALID */
}

int gbm_bo_get_plane_count(struct gbm_bo *bo)
{
    return 1;
}

void gbm_bo_set_user_data(struct gbm_bo *bo, void *data, void (*destroy_user_data)(struct gbm_bo *, void *))
{
    bo->user_data = data;
    bo->destroy_user_data = destroy_user_data;
}

void *gbm_bo_get_user_data(struct gbm_bo *bo)
{
    return bo->user_data;
}

struct gbm_surface *gbm_surface_create(struct gbm_device *gbm, uint32_t width, uint32_t height, uint32_t format, uint32_t flags)
{
    struct gbm_surface *surface;
    int i;

    if (fakekms.no_gbm_surface) {
        errno = EINVAL;
        return NULL;
    }
    surface = (struct gbm_surface *)AllocArray(1, sizeof(*surface));
    surface->device = gbm;
    for (i = 0; i < BUFFERS_PER_SURFACE; ++i) {
        surface->buffers[i] = CreateBuffer(gbm, width, height, format);
        if (!surface->buffers[i]) {
            abort();
        }
    }
    ++gbm->num_users;
    ++fakekms.num_gbm_surfaces;
    return surface;
}

void gbm_surface_destroy(struct gbm_surface *surface)
{
    int i;

    if (surface->num_egl_surfaces) {
        ReportError("a GBM surface is destroyed before its EGL surface");
    }
    for (i = 0; i < BUFFERS_PER_SURFACE; ++i) {
        DestroyBuffer(surface->buffers[i]);
    }
    --surface->device->num_users;
    --fakekms.num_gbm_surfaces;
    free(surface);
}

struct gbm_bo *gbm_surface_lock_front_buffer(struct gbm_surface *surface)
{
    struct gbm_bo *bo = surface->front;

    if (bo) {
        bo->locked = true;
        surface->front = NULL;
    }
    return bo;
}

void gbm_surface_release_buffer(struct gbm_surface *surface, struct gbm_bo *bo)
{
    if (!bo->locked) {
        ReportError("a buffer is released that isn't locked");
    }
    bo->locked = false;
}

/* ---- EGL ---- */

typedef struct EGLSurfaceImpl
{
    struct gbm_surface *gbm;
    bool destroyed; /* it lives on while it is current */
} EGLSurfaceImpl;

typedef struct EGLSyncImpl
{
    int fd;
} EGLSyncImpl;

static EGLint egl_error = EGL_SUCCESS;
static int egl_display;
static int egl_config;
static bool egl_contexts[32]; /* a context is a pointer to one of these, true while it exists */
static bool *current_context;
static EGLSurfaceImpl *current_surface;

static EGLBoolean EGLResult(EGLint error)
{
    egl_error = error;
    return (error == EGL_SUCCESS) ? EGL_TRUE : EGL_FALSE;
}

static void FreeEGLSurface(EGLSurfaceImpl *surface)
{
    --surface->gbm->num_egl_surfaces;
    --fakekms.num_egl_surfaces;
    free(surface);
}

static EGLint EGLAPIENTRY fake_eglGetError(void)
{
    const EGLint error = egl_error;

    egl_error = EGL_SUCCESS;
    return error;
}

static EGLDisplay EGLAPIENTRY fake_eglGetDisplay(EGLNativeDisplayType native_display)
{
    return fakekms.no_egl_display ? EGL_NO_DISPLAY : (EGLDisplay)&egl_display;
}

static EGLDisplay EGLAPIENTRY fake_eglGetPlatformDisplay(EGLenum platform, void *native_display, const EGLAttrib *attribs)
{
    return fakekms.no_egl_display ? EGL_NO_DISPLAY : (EGLDisplay)&egl_display;
}

static EGLBoolean EGLAPIENTRY fake_eglInitialize(EGLDisplay display, EGLint *major, EGLint *minor)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglTerminate(EGLDisplay display)
{
    SDL_zeroa(egl_contexts);
    return EGLResult(EGL_SUCCESS);
}

static const char *EGLAPIENTRY fake_eglQueryString(EGLDisplay display, EGLint name)
{
    if (display == EGL_NO_DISPLAY && name != EGL_EXTENSIONS) {
        EGLResult(EGL_BAD_DISPLAY);
        return NULL;
    }
    switch (name) {
    case EGL_VERSION:
        return "1.5";
    case EGL_EXTENSIONS:
        if (display == EGL_NO_DISPLAY) {
            return "EGL_EXT_platform_base";
        }
        return fakekms.native_fences ? "EGL_KHR_fence_sync EGL_ANDROID_native_fence_sync" : "EGL_KHR_fence_sync";
    default:
        return "";
    }
}

static EGLBoolean EGLAPIENTRY fake_eglBindAPI(EGLenum api)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglChooseConfig(EGLDisplay display, const EGLint *attribs, EGLConfig *configs, EGLint config_size, EGLint *num_config)
{
    configs[0] = (EGLConfig)&egl_config;
    *num_config = 1;
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglGetConfigAttrib(EGLDisplay display, EGLConfig config, EGLint attribute, EGLint *value)
{
    switch (attribute) {
    case EGL_RED_SIZE:
    case EGL_GREEN_SIZE:
    case EGL_BLUE_SIZE:
    case EGL_ALPHA_SIZE:
        *value = 8;
        break;
    case EGL_DEPTH_SIZE:
        *value = 24;
        break;
    case EGL_NATIVE_VISUAL_ID:
        *value = (EGLint)GBM_FORMAT_ARGB8888;
        break;
    default:
        *value = 0;
        break;
    }
    return EGLResult(EGL_SUCCESS);
}

static EGLContext EGLAPIENTRY fake_eglCreateContext(EGLDisplay display, EGLConfig config, EGLContext share_context, const EGLint *attribs)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(egl_contexts); ++i) {
        if (!egl_contexts[i]) {
            egl_contexts[i] = true;
            EGLResult(EGL_SUCCESS);
            return (EGLContext)&egl_contexts[i];
        }
    }
    EGLResult(EGL_BAD_ALLOC);
    return EGL_NO_CONTEXT;
}

static EGLBoolean EGLAPIENTRY fake_eglDestroyContext(EGLDisplay display, EGLContext context)
{
    if (!*(bool *)context) {
        return EGLResult(EGL_BAD_CONTEXT);
    }
    *(bool *)context = false;
    return EGLResult(EGL_SUCCESS);
}

static EGLSurface EGLAPIENTRY fake_eglCreateWindowSurface(EGLDisplay display, EGLConfig config, EGLNativeWindowType window, const EGLint *attribs)
{
    EGLSurfaceImpl *surface = (EGLSurfaceImpl *)AllocArray(1, sizeof(*surface));

    surface->gbm = (struct gbm_surface *)(uintptr_t)window;
    ++surface->gbm->num_egl_surfaces;
    ++fakekms.num_egl_surfaces;
    EGLResult(EGL_SUCCESS);
    return (EGLSurface)surface;
}

static EGLSurface EGLAPIENTRY fake_eglCreatePbufferSurface(EGLDisplay display, EGLConfig config, const EGLint *attribs)
{
    EGLResult(EGL_BAD_MATCH);
    return EGL_NO_SURFACE;
}

static EGLBoolean EGLAPIENTRY fake_eglDestroySurface(EGLDisplay display, EGLSurface handle)
{
    EGLSurfaceImpl *surface = (EGLSurfaceImpl *)handle;

    if (surface == current_surface) {
        surface->destroyed = true;
    } else {
        FreeEGLSurface(surface);
    }
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
{
    EGLSurfaceImpl *previous = current_surface;

    if (draw != read || (draw != EGL_NO_SURFACE && context == EGL_NO_CONTEXT)) {
        return EGLResult(EGL_BAD_MATCH);
    }
    if (context != EGL_NO_CONTEXT && !*(bool *)context) {
        return EGLResult(EGL_BAD_CONTEXT);
    }
    current_surface = (EGLSurfaceImpl *)draw;
    current_context = (bool *)context;
    if (previous && previous != current_surface && previous->destroyed) {
        FreeEGLSurface(previous);
    }
    return EGLResult(EGL_SUCCESS);
}

static EGLSurface EGLAPIENTRY fake_eglGetCurrentSurface(EGLint readdraw)
{
    return (EGLSurface)current_surface;
}

static EGLBoolean EGLAPIENTRY fake_eglSurfaceAttrib(EGLDisplay display, EGLSurface surface, EGLint attribute, EGLint value)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglSwapInterval(EGLDisplay display, EGLint interval)
{
    return EGLResult(EGL_SUCCESS);
}

static bool IsOnScreen(const struct gbm_bo *bo)
{
    int i;

    for (i = 0; i < fakekms.num_displays; ++i) {
        const Framebuffer *fb = FindFramebuffer(crtcs[i].fb_id);
        if (fb && fb->handle == bo->handle) {
            return true;
        }
    }
    return false;
}

static EGLBoolean EGLAPIENTRY fake_eglSwapBuffers(EGLDisplay display, EGLSurface handle)
{
    EGLSurfaceImpl *surface = (EGLSurfaceImpl *)handle;
    struct gbm_bo *back = NULL;
    int i;

    if (!surface || surface != current_surface || !current_context) {
        return EGLResult(EGL_BAD_SURFACE);
    }
    if (Fails(&fakekms.failing_swaps)) {
        return EGLResult(EGL_BAD_ALLOC);
    }
    for (i = 0; i < BUFFERS_PER_SURFACE; ++i) {
        struct gbm_bo *bo = surface->gbm->buffers[i];
        if (!bo->locked && (!back || bo->frame < back->frame)) {
            back = bo;
        }
    }
    if (!back) {
        return EGLResult(EGL_BAD_ALLOC);
    }
    if (IsOnScreen(back)) {
        ReportError("a buffer is drawn to while it is on the screen");
    }
    back->frame = ++fakekms.num_frames;
    surface->gbm->front = back;
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglWaitNative(EGLint engine)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglWaitGL(void)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLSyncKHR EGLAPIENTRY fake_eglCreateSyncKHR(EGLDisplay display, EGLenum type, const EGLint *attribs)
{
    EGLSyncImpl *sync;

    if (!current_context) {
        EGLResult(EGL_BAD_MATCH);
        return EGL_NO_SYNC_KHR;
    }
    if (type != EGL_SYNC_NATIVE_FENCE_ANDROID || attribs[0] != EGL_SYNC_NATIVE_FENCE_FD_ANDROID) {
        EGLResult(EGL_BAD_ATTRIBUTE);
        return EGL_NO_SYNC_KHR;
    }
    sync = (EGLSyncImpl *)AllocArray(1, sizeof(*sync));
    sync->fd = attribs[1]; /* EGL owns the file from now on */
    ++fakekms.num_egl_syncs;
    EGLResult(EGL_SUCCESS);
    return (EGLSyncKHR)sync;
}

static EGLBoolean EGLAPIENTRY fake_eglDestroySyncKHR(EGLDisplay display, EGLSyncKHR handle)
{
    EGLSyncImpl *sync = (EGLSyncImpl *)handle;

    if (sync->fd >= 0) {
        close(sync->fd);
    }
    free(sync);
    --fakekms.num_egl_syncs;
    return EGLResult(EGL_SUCCESS);
}

static EGLint EGLAPIENTRY fake_eglDupNativeFenceFDANDROID(EGLDisplay display, EGLSyncKHR sync)
{
    EGLResult(EGL_SUCCESS);
    return open("/dev/null", O_RDONLY | O_CLOEXEC);
}

static EGLint EGLAPIENTRY fake_eglWaitSyncKHR(EGLDisplay display, EGLSyncKHR sync, EGLint flags)
{
    return EGLResult(EGL_SUCCESS);
}

static EGLint EGLAPIENTRY fake_eglClientWaitSyncKHR(EGLDisplay display, EGLSyncKHR sync, EGLint flags, EGLTimeKHR timeout)
{
    EGLResult(EGL_SUCCESS);
    return EGL_CONDITION_SATISFIED_KHR;
}

static __eglMustCastToProperFunctionPointerType EGLAPIENTRY fake_eglGetProcAddress(const char *name);

/* OpenGL 3.0 or later, so a context can be current without a surface */
static void EGLAPIENTRY fake_glGetIntegerv(unsigned int name, int *value)
{
    *value = 3;
}

/* ---- Vulkan ---- */

#define VULKAN_DISPLAY(i) ((VkDisplayKHR)(uintptr_t)(0x1000 + (i)))
#define VULKAN_MODE(i)    ((VkDisplayModeKHR)(uintptr_t)(0x2000 + (i)))

/* Copies as many elements as the caller has room for, like the vkEnumerate and vkGet functions do */
#define VULKAN_RETURN_ARRAY(available, count, array, element)    \
    do {                                                         \
        uint32_t i_;                                             \
        if (array) {                                             \
            for (i_ = 0; i_ < (available) && i_ < *(count); ++i_) { \
                const uint32_t i = i_;                           \
                (array)[i] = element;                            \
            }                                                    \
            *(count) = i_;                                       \
        } else {                                                 \
            *(count) = (available);                              \
        }                                                        \
    } while (0)

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *extensions)
{
    static const VkExtensionProperties available[] = {
        { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_SURFACE_SPEC_VERSION },
        { VK_KHR_DISPLAY_EXTENSION_NAME, VK_KHR_DISPLAY_SPEC_VERSION }
    };
    VULKAN_RETURN_ARRAY(SDL_arraysize(available), count, extensions, available[i]);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumeratePhysicalDevices(VkInstance instance, uint32_t *count, VkPhysicalDevice *devices)
{
    static int gpu;
    VULKAN_RETURN_ARRAY(1, count, devices, ((void)i, (VkPhysicalDevice)&gpu));
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkGetPhysicalDeviceProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties *props)
{
    SDL_zerop(props);
    props->apiVersion = VK_API_VERSION_1_0;
    props->deviceType = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceDisplayPropertiesKHR(VkPhysicalDevice device, uint32_t *count, VkDisplayPropertiesKHR *displays)
{
    VkDisplayPropertiesKHR props;

    SDL_zero(props);
    props.displayName = "monitor";
    VULKAN_RETURN_ARRAY((uint32_t)fakekms.num_vulkan_displays, count, displays, (props.display = VULKAN_DISPLAY(i), props));
    return VK_SUCCESS;
}

static bool IsVulkanDisplay(VkDisplayKHR display)
{
    int i;

    for (i = 0; i < fakekms.num_vulkan_displays; ++i) {
        if (display == VULKAN_DISPLAY(i)) {
            return true;
        }
    }
    ReportError("a Vulkan call for a display that doesn't exist");
    return false;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetDisplayModePropertiesKHR(VkPhysicalDevice device, VkDisplayKHR display, uint32_t *count, VkDisplayModePropertiesKHR *modes)
{
    const VkDisplayModePropertiesKHR available[] = {
        { VULKAN_MODE(0), { { mode_sizes[0].w, mode_sizes[0].h }, 60000 } },
        { VULKAN_MODE(1), { { mode_sizes[1].w, mode_sizes[1].h }, 60000 } },
        { VULKAN_MODE(2), { { mode_sizes[2].w, mode_sizes[2].h }, 60000 } }
    };

    if (!IsVulkanDisplay(display)) {
        *count = 0;
        return VK_ERROR_UNKNOWN;
    }
    VULKAN_RETURN_ARRAY(SDL_arraysize(available), count, modes, available[i]);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateDisplayModeKHR(VkPhysicalDevice device, VkDisplayKHR display, const VkDisplayModeCreateInfoKHR *info, const VkAllocationCallbacks *allocator, VkDisplayModeKHR *mode)
{
    ++fakekms.custom_mode_attempts;
    if (fakekms.allow_custom_mode) {
        *mode = VULKAN_MODE(3);
        return VK_SUCCESS;
    }
    return VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetPhysicalDeviceDisplayPlanePropertiesKHR(VkPhysicalDevice device, uint32_t *count, VkDisplayPlanePropertiesKHR *planes)
{
    VkDisplayPlanePropertiesKHR props;

    VULKAN_RETURN_ARRAY((uint32_t)fakekms.num_vulkan_planes, count, planes,
                        (props.currentDisplay = (fakekms.vulkan_planes[i].display >= 0) ? VULKAN_DISPLAY(fakekms.vulkan_planes[i].display) : VK_NULL_HANDLE,
                         props.currentStackIndex = i, props));
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetDisplayPlaneSupportedDisplaysKHR(VkPhysicalDevice device, uint32_t plane, uint32_t *count, VkDisplayKHR *displays)
{
    VULKAN_RETURN_ARRAY((uint32_t)fakekms.num_vulkan_displays, count, displays, VULKAN_DISPLAY(i));
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkGetDisplayPlaneCapabilitiesKHR(VkPhysicalDevice device, VkDisplayModeKHR mode, uint32_t plane, VkDisplayPlaneCapabilitiesKHR *caps)
{
    SDL_zerop(caps);
    caps->maxSrcExtent.width = fakekms.max_plane_width ? fakekms.max_plane_width : 4096;
    caps->maxSrcExtent.height = 4096;
    caps->maxDstExtent = caps->maxSrcExtent;
    caps->supportedAlpha = fakekms.vulkan_planes[plane].supported_alpha;
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkCreateDisplayPlaneSurfaceKHR(VkInstance instance, const VkDisplaySurfaceCreateInfoKHR *info, const VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    if (!(fakekms.vulkan_planes[info->planeIndex].supported_alpha & info->alphaMode)) {
        ReportError("a Vulkan surface with an alpha mode that its plane doesn't support");
    }
    fakekms.vulkan_surface_plane = (int)info->planeIndex;
    fakekms.vulkan_surface_mode = (int)((uintptr_t)info->displayMode - (uintptr_t)VULKAN_MODE(0));
    fakekms.vulkan_surface_w = (int)info->imageExtent.width;
    fakekms.vulkan_surface_h = (int)info->imageExtent.height;
    ++fakekms.num_vulkan_surfaces;
    *surface = (VkSurfaceKHR)(uintptr_t)0x3000;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_vkDestroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks *allocator)
{
    --fakekms.num_vulkan_surfaces;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_vkGetInstanceProcAddr(VkInstance instance, const char *name);

/* ---- The libraries ---- */

#define FUNCTION(name) { #name, (SDL_FunctionPointer)fake_##name }

static const struct
{
    const char *name;
    SDL_FunctionPointer function;
} functions[] = {
    FUNCTION(eglGetError),
    FUNCTION(eglGetDisplay),
    FUNCTION(eglGetPlatformDisplay),
    FUNCTION(eglInitialize),
    FUNCTION(eglTerminate),
    FUNCTION(eglQueryString),
    FUNCTION(eglBindAPI),
    FUNCTION(eglChooseConfig),
    FUNCTION(eglGetConfigAttrib),
    FUNCTION(eglCreateContext),
    FUNCTION(eglDestroyContext),
    FUNCTION(eglCreateWindowSurface),
    FUNCTION(eglCreatePbufferSurface),
    FUNCTION(eglDestroySurface),
    FUNCTION(eglMakeCurrent),
    FUNCTION(eglGetCurrentSurface),
    FUNCTION(eglSurfaceAttrib),
    FUNCTION(eglSwapInterval),
    FUNCTION(eglSwapBuffers),
    FUNCTION(eglWaitNative),
    FUNCTION(eglWaitGL),
    FUNCTION(eglCreateSyncKHR),
    FUNCTION(eglDestroySyncKHR),
    FUNCTION(eglDupNativeFenceFDANDROID),
    FUNCTION(eglWaitSyncKHR),
    FUNCTION(eglClientWaitSyncKHR),
    FUNCTION(eglGetProcAddress),
    FUNCTION(glGetIntegerv),
    FUNCTION(vkGetInstanceProcAddr),
    FUNCTION(vkEnumerateInstanceExtensionProperties),
    FUNCTION(vkEnumeratePhysicalDevices),
    FUNCTION(vkGetPhysicalDeviceProperties),
    FUNCTION(vkGetPhysicalDeviceDisplayPropertiesKHR),
    FUNCTION(vkGetDisplayModePropertiesKHR),
    FUNCTION(vkCreateDisplayModeKHR),
    FUNCTION(vkGetPhysicalDeviceDisplayPlanePropertiesKHR),
    FUNCTION(vkGetDisplayPlaneSupportedDisplaysKHR),
    FUNCTION(vkGetDisplayPlaneCapabilitiesKHR),
    FUNCTION(vkCreateDisplayPlaneSurfaceKHR),
    FUNCTION(vkDestroySurfaceKHR)
};

static SDL_FunctionPointer FindFunction(const char *name)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        if (strcmp(functions[i].name, name) == 0) {
            return functions[i].function;
        }
    }
    return NULL;
}

static __eglMustCastToProperFunctionPointerType EGLAPIENTRY fake_eglGetProcAddress(const char *name)
{
    return (__eglMustCastToProperFunctionPointerType)FindFunction(name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    return (PFN_vkVoidFunction)FindFunction(name);
}

SDL_SharedObject *FakeKMS_LoadObject(const char *name)
{
    static int library;

    if (fakekms.no_egl_library && strstr(name, "EGL")) {
        SDL_SetError("%s: cannot open shared object file", name);
        return NULL;
    }
    return (SDL_SharedObject *)&library;
}

SDL_FunctionPointer FakeKMS_LoadFunction(SDL_SharedObject *handle, const char *name)
{
    SDL_FunctionPointer function = FindFunction(name);

    if (!function) {
        SDL_SetError("undefined symbol: %s", name);
    }
    return function;
}

void FakeKMS_UnloadObject(SDL_SharedObject *handle)
{
}

/* ---- Virtual terminals ---- */

static void (*vt_release_callback)(void *);
static void *vt_release_callback_data;
static void (*vt_acquire_callback)(void *);
static void *vt_acquire_callback_data;

void FakeKMS_SetVTSwitchCallbacks(void (*release_callback)(void *), void *release_callback_data,
                                  void (*acquire_callback)(void *), void *acquire_callback_data)
{
    vt_release_callback = release_callback;
    vt_release_callback_data = release_callback_data;
    vt_acquire_callback = acquire_callback;
    vt_acquire_callback_data = acquire_callback_data;
}

void FakeKMS_LeaveVT(void)
{
    int i;

    vt_release_callback(vt_release_callback_data);
    if (FakeKMS_IsMaster()) {
        ReportError("the card isn't free for the program on the other terminal");
        is_master = false;
    }
    other_is_master = true;
    FakeKMS_ShowConsole();
    /* The console turns all planes off that it doesn't need */
    for (i = 0; i < FAKEKMS_MAX_DISPLAYS; ++i) {
        HideCursor(i);
    }
}

void FakeKMS_EnterVT(void)
{
    other_is_master = false;
    vt_acquire_callback(vt_acquire_callback_data);
}
