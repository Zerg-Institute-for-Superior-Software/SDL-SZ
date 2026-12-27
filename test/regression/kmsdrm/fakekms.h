/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* A graphics card with everything that the KMSDRM driver needs of it, controlled by the tests:
   the kernel driver behind libdrm, libgbm, EGL and a Vulkan driver. */

#ifndef fakekms_h_
#define fakekms_h_

#include <SDL3/SDL.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <gbm.h>

/* The fake provides this optional symbol even with older libdrm headers. */
extern const char *drmModeGetConnectorTypeName(uint32_t connector_type);

#define FAKEKMS_MAX_DISPLAYS 4
#define FAKEKMS_MAX_VULKAN_PLANES 4

/* The size of the text console, which is on every screen at the start */
#define FAKEKMS_CONSOLE_W 1920
#define FAKEKMS_CONSOLE_H 1080

/* What a display shows */
typedef struct FakeKMSScreen
{
    int w; /* the size of the video mode */
    int h;
    int picture_x; /* destination offset and size of the picture in the mode */
    int picture_y;
    int picture_w; /* the size of the picture in it */
    int picture_h;
    int src_w;     /* source framebuffer width/height sampled by primary plane */
    int src_h;
    int frame; /* the number of the frame, 0 for the text console and -1 if the screen is black */

    struct gbm_bo *cursor; /* NULL if the cursor is hidden */
    int cursor_x;
    int cursor_y;
} FakeKMSScreen;

typedef struct FakeKMSVulkanPlane
{
    int display; /* the display that uses this plane, or -1 */
    Uint32 supported_alpha;
} FakeKMSVulkanPlane;

typedef struct FakeKMS
{
    /* Set by the tests, to be changed while the video subsystem isn't running */
    int num_displays; /* called HDMI-A-1, HDMI-A-2... */
    bool atomic;
    bool native_fences;     /* EGL has EGL_ANDROID_native_fence_sync */
    int cursor_size;        /* the width and height of the hardware cursor */
    int panel_orientation;  /* an enum drm_panel_orientation */
    bool cannot_drop_master; /* a kernel before 5.8 */
    int num_displays_off;   /* so many displays aren't used by the text console. The other ones use the first CRTCs, and
                               the encoders work with all CRTCs. */
    bool one_crtc;          /* for all displays */
    bool shared_planes;     /* the primary planes work with all CRTCs, but only with one at a time */

    /* Set by the tests at any time, makes calls fail */
    int failing_commits;      /* the number of atomic commits and page flips that fail from now on */
    int failing_mode_changes; /* the same for drmModeSetCrtc() */
    int failing_framebuffers; /* for the creation of framebuffers */
    int failing_swaps;        /* for eglSwapBuffers() */
    bool lost_flips;          /* no more events come from page flips */
    bool no_plane;            /* no plane works with any CRTC */
    bool no_encoder;          /* for the last display */
    bool no_crtc;             /* that works with the encoder of the last display */
    Uint32 no_properties;     /* a DRM_MODE_OBJECT_* type, for the last object of this type */
    bool no_gbm_device;
    bool no_gbm_surface;
    bool no_egl_library;
    bool no_egl_display;

    /* The Vulkan driver */
    int num_vulkan_displays;
    int num_vulkan_planes;
    FakeKMSVulkanPlane vulkan_planes[FAKEKMS_MAX_VULKAN_PLANES];
    bool allow_custom_mode;
    int custom_mode_attempts;
    int vulkan_surface_mode;
    Uint32 max_plane_width;
    int num_vulkan_surfaces;
    int vulkan_surface_plane; /* the plane of the newest surface */
    int vulkan_surface_w;     /* its size, which can't change */
    int vulkan_surface_h;

    /* The state of the card */
    FakeKMSScreen screens[FAKEKMS_MAX_DISPLAYS];
    int num_frames;       /* how many frames have been drawn. The newest one has this number. */
    int num_drm_objects;  /* what libdrm has returned and hasn't been freed */
    int num_blobs;        /* property blobs in the kernel */
    int num_framebuffers; /* without the one of the text console */
    int num_gbm_devices;
    int num_cursor_bos;
    int num_gbm_surfaces;
    int num_egl_surfaces;
    int num_egl_syncs;
    int num_errors; /* calls that a real library doesn't have to survive, they are printed too */
} FakeKMS;

extern FakeKMS fakekms;

/* Replacements for the functions of the C library and SDL that lead to the card */
extern int FakeKMS_open(const char *path, int flags, ...);
extern SDL_SharedObject *FakeKMS_LoadObject(const char *name);
extern SDL_FunctionPointer FakeKMS_LoadFunction(SDL_SharedObject *handle, const char *name);
extern void FakeKMS_UnloadObject(SDL_SharedObject *handle);
extern void FakeKMS_SetVTSwitchCallbacks(void (*release_callback)(void *), void *release_callback_data,
                                         void (*acquire_callback)(void *), void *acquire_callback_data);

/* The text console uses the card, as it does after the computer has started. The first use of the card calls this. */
extern void FakeKMS_ShowConsole(void);

/* Whether this process controls the card */
extern bool FakeKMS_IsMaster(void);

/* The user switches to another virtual terminal, where another program uses the card, and back again. */
extern void FakeKMS_LeaveVT(void);
extern void FakeKMS_EnterVT(void);

/* Returns an ARGB8888 pixel of the cursor on a display, which must be visible. */
extern Uint32 FakeKMS_GetCursorPixel(int display, int x, int y);

#endif /* fakekms_h_ */
