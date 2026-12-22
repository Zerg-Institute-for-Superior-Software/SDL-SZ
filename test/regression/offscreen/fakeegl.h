/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* EGL and OpenGL libraries that draw nothing, but know which context and surface are current on each thread
 * and check the rules of the EGL specification for them.
 *
 * Include this from one source file, before the SDL sources that load the libraries. Threads must not call it
 * at the same time.
 */
#ifndef fakeegl_h_
#define fakeegl_h_

#include "video/SDL_egl_c.h"
#include <SDL3/SDL_opengl.h>

#define FAKE_EGL_DEVICES     2
#define FAKE_EGL_MAX_OBJECTS 32
#define FAKE_EGL_MAX_THREADS 8

typedef struct FakeEGLConfig
{
    EGLint depth_size;
} FakeEGLConfig;

typedef struct FakeEGLContext
{
    bool exists;
    const FakeEGLConfig *config;
} FakeEGLContext;

typedef struct FakeEGLSurface
{
    bool exists;
    const FakeEGLConfig *config;
    int w, h; /* 0 for the surface of a native window */
} FakeEGLSurface;

typedef struct FakeEGLThread
{
    SDL_ThreadID id;
    FakeEGLContext *context;
    FakeEGLSurface *surface;
} FakeEGLThread;

static struct
{
    void *devices[FAKE_EGL_DEVICES]; /* a device is a pointer to one of these */
    void *display_device;            /* the device that was used for the display */
    int unknown_devices;             /* calls with a device that doesn't exist */
    bool fail_surfaces;              /* set this to let the creation of surfaces fail */
    bool initialized;
    EGLint error;
    int num_surfaces;
    FakeEGLContext contexts[FAKE_EGL_MAX_OBJECTS];
    FakeEGLSurface surfaces[FAKE_EGL_MAX_OBJECTS];
    FakeEGLThread threads[FAKE_EGL_MAX_THREADS];
} fakeegl;

static const FakeEGLConfig fake_egl_configs[] = { { 16 }, { 24 } };

/* The context and the surface that are current on this thread */
static FakeEGLThread *FakeEGL_GetThread(void)
{
    const SDL_ThreadID id = SDL_GetCurrentThreadID();
    int i;

    for (i = 0; i < FAKE_EGL_MAX_THREADS; ++i) {
        if (fakeegl.threads[i].id == id || !fakeegl.threads[i].id) {
            fakeegl.threads[i].id = id;
            return &fakeegl.threads[i];
        }
    }
    printf("fakeegl.h: too many threads\n");
    exit(1);
}

static EGLBoolean FakeEGL_Result(EGLint error)
{
    fakeegl.error = error;
    return (error == EGL_SUCCESS) ? EGL_TRUE : EGL_FALSE;
}

static EGLint EGLAPIENTRY fake_eglGetError(void)
{
    const EGLint error = fakeegl.error;

    fakeegl.error = EGL_SUCCESS;
    return error;
}

static EGLBoolean EGLAPIENTRY fake_eglQueryDevicesEXT(EGLint max_devices, EGLDeviceEXT *devices, EGLint *num_devices)
{
    int i;

    *num_devices = SDL_min(max_devices, FAKE_EGL_DEVICES);
    for (i = 0; i < *num_devices; ++i) {
        devices[i] = &fakeegl.devices[i];
    }
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLDisplay EGLAPIENTRY fake_eglGetPlatformDisplayEXT(EGLenum platform, void *native_display, const EGLint *attribs)
{
    int i;

    for (i = 0; i < FAKE_EGL_DEVICES; ++i) {
        if (native_display == &fakeegl.devices[i]) {
            fakeegl.display_device = native_display;
            return (EGLDisplay)&fakeegl;
        }
    }
    ++fakeegl.unknown_devices;
    FakeEGL_Result(EGL_BAD_PARAMETER);
    return EGL_NO_DISPLAY;
}

static EGLDisplay EGLAPIENTRY fake_eglGetDisplay(EGLNativeDisplayType native_display)
{
    return (EGLDisplay)&fakeegl;
}

static EGLBoolean EGLAPIENTRY fake_eglInitialize(EGLDisplay display, EGLint *major, EGLint *minor)
{
    fakeegl.initialized = true;
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglTerminate(EGLDisplay display)
{
    fakeegl.initialized = false;
    return FakeEGL_Result(EGL_SUCCESS);
}

static const char *EGLAPIENTRY fake_eglQueryString(EGLDisplay display, EGLint name)
{
    switch (name) {
    case EGL_VERSION:
        return "1.5";
    case EGL_EXTENSIONS:
        return (display == EGL_NO_DISPLAY) ? "EGL_EXT_platform_base EGL_EXT_platform_device" : "EGL_KHR_create_context";
    default:
        FakeEGL_Result(EGL_BAD_PARAMETER);
        return NULL;
    }
}

static EGLBoolean EGLAPIENTRY fake_eglBindAPI(EGLenum api)
{
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglChooseConfig(EGLDisplay display, const EGLint *attribs, EGLConfig *configs, EGLint config_size, EGLint *num_config)
{
    EGLint depth_size = 0;
    int i;

    for (; *attribs != EGL_NONE; attribs += 2) {
        if (attribs[0] == EGL_DEPTH_SIZE) {
            depth_size = attribs[1];
        }
    }

    *num_config = 0;
    for (i = 0; i < (int)SDL_arraysize(fake_egl_configs) && *num_config < config_size; ++i) {
        if (fake_egl_configs[i].depth_size >= depth_size) {
            configs[(*num_config)++] = (EGLConfig)&fake_egl_configs[i];
        }
    }
    return FakeEGL_Result(EGL_SUCCESS);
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
        *value = ((const FakeEGLConfig *)config)->depth_size;
        break;
    default:
        *value = 0;
        break;
    }
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLContext EGLAPIENTRY fake_eglCreateContext(EGLDisplay display, EGLConfig config, EGLContext share_context, const EGLint *attribs)
{
    int i;

    for (i = 0; i < FAKE_EGL_MAX_OBJECTS; ++i) {
        if (!fakeegl.contexts[i].config) { /* The handles aren't used again, so that old ones are noticed */
            fakeegl.contexts[i].exists = true;
            fakeegl.contexts[i].config = (const FakeEGLConfig *)config;
            FakeEGL_Result(EGL_SUCCESS);
            return (EGLContext)&fakeegl.contexts[i];
        }
    }
    FakeEGL_Result(EGL_BAD_ALLOC);
    return EGL_NO_CONTEXT;
}

static EGLBoolean EGLAPIENTRY fake_eglDestroyContext(EGLDisplay display, EGLContext handle)
{
    FakeEGLContext *context = (FakeEGLContext *)handle;

    if (!context->exists) {
        return FakeEGL_Result(EGL_BAD_CONTEXT);
    }
    context->exists = false;
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLSurface FakeEGL_CreateSurface(EGLConfig config, int w, int h)
{
    int i;

    for (i = 0; i < FAKE_EGL_MAX_OBJECTS && !fakeegl.fail_surfaces; ++i) {
        if (!fakeegl.surfaces[i].config) {
            fakeegl.surfaces[i].exists = true;
            fakeegl.surfaces[i].config = (const FakeEGLConfig *)config;
            fakeegl.surfaces[i].w = w;
            fakeegl.surfaces[i].h = h;
            ++fakeegl.num_surfaces;
            FakeEGL_Result(EGL_SUCCESS);
            return (EGLSurface)&fakeegl.surfaces[i];
        }
    }
    FakeEGL_Result(EGL_BAD_ALLOC);
    return EGL_NO_SURFACE;
}

static EGLSurface EGLAPIENTRY fake_eglCreateWindowSurface(EGLDisplay display, EGLConfig config, EGLNativeWindowType window, const EGLint *attribs)
{
    return FakeEGL_CreateSurface(config, 0, 0);
}

static EGLSurface EGLAPIENTRY fake_eglCreatePbufferSurface(EGLDisplay display, EGLConfig config, const EGLint *attribs)
{
    int w = 0, h = 0;

    for (; *attribs != EGL_NONE; attribs += 2) {
        if (attribs[0] == EGL_WIDTH) {
            w = attribs[1];
        } else if (attribs[0] == EGL_HEIGHT) {
            h = attribs[1];
        }
    }
    return FakeEGL_CreateSurface(config, w, h);
}

static EGLBoolean EGLAPIENTRY fake_eglDestroySurface(EGLDisplay display, EGLSurface handle)
{
    FakeEGLSurface *surface = (FakeEGLSurface *)handle;

    if (!surface->exists) {
        return FakeEGL_Result(EGL_BAD_SURFACE);
    }
    surface->exists = false; /* A thread can go on using it while it is current there */
    --fakeegl.num_surfaces;
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext handle)
{
    FakeEGLThread *thread = FakeEGL_GetThread();
    FakeEGLContext *context = (FakeEGLContext *)handle;
    FakeEGLSurface *surface = (FakeEGLSurface *)draw;
    int i;

    if (draw != read || (surface && !context) || (surface && surface->config != context->config)) {
        return FakeEGL_Result(EGL_BAD_MATCH);
    }
    if (context && !context->exists) {
        return FakeEGL_Result(EGL_BAD_CONTEXT);
    }
    if (surface && !surface->exists) {
        return FakeEGL_Result(EGL_BAD_SURFACE);
    }
    for (i = 0; i < FAKE_EGL_MAX_THREADS; ++i) {
        const FakeEGLThread *other = &fakeegl.threads[i];
        if (other != thread && ((context && other->context == context) || (surface && other->surface == surface))) {
            return FakeEGL_Result(EGL_BAD_ACCESS);
        }
    }
    thread->context = context;
    thread->surface = surface;
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLSurface EGLAPIENTRY fake_eglGetCurrentSurface(EGLint readdraw)
{
    return (EGLSurface)FakeEGL_GetThread()->surface;
}

static EGLBoolean EGLAPIENTRY fake_eglSwapBuffers(EGLDisplay display, EGLSurface surface)
{
    return FakeEGL_Result((surface && surface == (EGLSurface)FakeEGL_GetThread()->surface) ? EGL_SUCCESS : EGL_BAD_SURFACE);
}

static EGLBoolean EGLAPIENTRY fake_eglSwapInterval(EGLDisplay display, EGLint interval)
{
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglSurfaceAttrib(EGLDisplay display, EGLSurface surface, EGLint attribute, EGLint value)
{
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglWaitNative(EGLint engine)
{
    return FakeEGL_Result(EGL_SUCCESS);
}

static EGLBoolean EGLAPIENTRY fake_eglWaitGL(void)
{
    return FakeEGL_Result(EGL_SUCCESS);
}

/* OpenGL functions do nothing if no context is current */

static const GLubyte *APIENTRY fake_glGetString(GLenum name)
{
    return (FakeEGL_GetThread()->context && name == GL_VERSION) ? (const GLubyte *)"3.0" : NULL;
}

static void APIENTRY fake_glGetIntegerv(GLenum name, GLint *value)
{
    if (FakeEGL_GetThread()->context && name == GL_MAJOR_VERSION) {
        *value = 3;
    }
}

static __eglMustCastToProperFunctionPointerType EGLAPIENTRY fake_eglGetProcAddress(const char *name);

static const struct
{
    const char *name;
    __eglMustCastToProperFunctionPointerType function;
} fake_egl_functions[] = {
#define FAKE_EGL_FUNCTION(name) { #name, (__eglMustCastToProperFunctionPointerType)fake_##name }
    FAKE_EGL_FUNCTION(eglBindAPI),
    FAKE_EGL_FUNCTION(eglChooseConfig),
    FAKE_EGL_FUNCTION(eglCreateContext),
    FAKE_EGL_FUNCTION(eglCreatePbufferSurface),
    FAKE_EGL_FUNCTION(eglCreateWindowSurface),
    FAKE_EGL_FUNCTION(eglDestroyContext),
    FAKE_EGL_FUNCTION(eglDestroySurface),
    FAKE_EGL_FUNCTION(eglGetConfigAttrib),
    FAKE_EGL_FUNCTION(eglGetCurrentSurface),
    FAKE_EGL_FUNCTION(eglGetDisplay),
    FAKE_EGL_FUNCTION(eglGetError),
    FAKE_EGL_FUNCTION(eglGetPlatformDisplayEXT),
    FAKE_EGL_FUNCTION(eglGetProcAddress),
    FAKE_EGL_FUNCTION(eglInitialize),
    FAKE_EGL_FUNCTION(eglMakeCurrent),
    FAKE_EGL_FUNCTION(eglQueryDevicesEXT),
    FAKE_EGL_FUNCTION(eglQueryString),
    FAKE_EGL_FUNCTION(eglSurfaceAttrib),
    FAKE_EGL_FUNCTION(eglSwapBuffers),
    FAKE_EGL_FUNCTION(eglSwapInterval),
    FAKE_EGL_FUNCTION(eglTerminate),
    FAKE_EGL_FUNCTION(eglWaitGL),
    FAKE_EGL_FUNCTION(eglWaitNative),
    FAKE_EGL_FUNCTION(glGetIntegerv),
    FAKE_EGL_FUNCTION(glGetString),
#undef FAKE_EGL_FUNCTION
};

static __eglMustCastToProperFunctionPointerType EGLAPIENTRY fake_eglGetProcAddress(const char *name)
{
    int i;

    for (i = 0; i < (int)SDL_arraysize(fake_egl_functions); ++i) {
        if (SDL_strcmp(fake_egl_functions[i].name, name) == 0) {
            return fake_egl_functions[i].function;
        }
    }
    return NULL;
}

#endif /* fakeegl_h_ */
