/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* An EGL library that draws nothing, so that the test doesn't depend on a graphics driver.
 *
 * SDL loads it instead of the real one, for OpenGL too. A context or a surface is a pointer to an object without
 * content, and there is only one of each kind. */

#define EGL_NO_PLATFORM_SPECIFIC_TYPES
#include <EGL/egl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>
#include <wayland-client.h>

static int config, surface;
static int contexts[4];
static atomic_int next_context;
static atomic_int bad_swap_interval_calls;
static atomic_int bad_bind_api_calls;
static pthread_mutex_t surface_lock = PTHREAD_MUTEX_INITIALIZER;
static bool surface_bound;
static pthread_t surface_owner;
static _Thread_local EGLContext current_context = EGL_NO_CONTEXT;
static _Thread_local EGLSurface current_surface = EGL_NO_SURFACE;
static _Thread_local EGLint last_error = EGL_SUCCESS;

EGLint eglGetError(void)
{
    const EGLint err = last_error;
    last_error = EGL_SUCCESS;
    return err;
}

EGLDisplay eglGetPlatformDisplay(EGLenum platform, void *native_display, const EGLAttrib *attrib_list)
{
    return (EGLDisplay)native_display;
}

EGLDisplay eglGetDisplay(EGLNativeDisplayType display_id)
{
    return EGL_NO_DISPLAY;
}

/* Real drivers wait for the compositor here. That receives the events for the application too. */
EGLBoolean eglInitialize(EGLDisplay dpy, EGLint *major, EGLint *minor)
{
    struct wl_display *display = (struct wl_display *)dpy;
    struct wl_event_queue *queue = wl_display_create_queue(display);
    const int result = wl_display_roundtrip_queue(display, queue);

    wl_event_queue_destroy(queue);
    return (result >= 0) ? EGL_TRUE : EGL_FALSE;
}

EGLBoolean eglTerminate(EGLDisplay dpy)
{
    return EGL_TRUE;
}

const char *eglQueryString(EGLDisplay dpy, EGLint name)
{
    return (name == EGL_VERSION) ? "1.5" : "";
}

EGLBoolean eglBindAPI(EGLenum api)
{
    if (api == 0) {
        atomic_fetch_add(&bad_bind_api_calls, 1);
        last_error = EGL_BAD_PARAMETER;
        return EGL_FALSE;
    }
    return EGL_TRUE;
}

EGLBoolean eglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs, EGLint config_size, EGLint *num_config)
{
    configs[0] = (EGLConfig)&config;
    *num_config = 1;
    return EGL_TRUE;
}

EGLBoolean eglGetConfigAttrib(EGLDisplay dpy, EGLConfig cfg, EGLint attribute, EGLint *value)
{
    *value = (attribute == EGL_DEPTH_SIZE) ? 24 : 8;
    return EGL_TRUE;
}

EGLContext eglCreateContext(EGLDisplay dpy, EGLConfig cfg, EGLContext share_context, const EGLint *attrib_list)
{
    const int idx = atomic_fetch_add(&next_context, 1);
    return (EGLContext)&contexts[idx % 4];
}

EGLBoolean eglDestroyContext(EGLDisplay dpy, EGLContext ctx)
{
    return EGL_TRUE;
}

EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig cfg, EGLNativeWindowType win, const EGLint *attrib_list)
{
    return (EGLSurface)&surface;
}

EGLSurface eglCreatePbufferSurface(EGLDisplay dpy, EGLConfig cfg, const EGLint *attrib_list)
{
    return EGL_NO_SURFACE;
}

EGLBoolean eglDestroySurface(EGLDisplay dpy, EGLSurface surf)
{
    return EGL_TRUE;
}

EGLBoolean eglMakeCurrent(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx)
{
    const pthread_t self = pthread_self();

    pthread_mutex_lock(&surface_lock);
    if (draw != EGL_NO_SURFACE && surface_bound && !pthread_equal(surface_owner, self)) {
        pthread_mutex_unlock(&surface_lock);
        last_error = EGL_BAD_ACCESS;
        return EGL_FALSE;
    }
    if (current_surface != EGL_NO_SURFACE && draw == EGL_NO_SURFACE && surface_bound && pthread_equal(surface_owner, self)) {
        surface_bound = false;
    } else if (draw != EGL_NO_SURFACE) {
        surface_bound = true;
        surface_owner = self;
    }
    pthread_mutex_unlock(&surface_lock);

    current_context = ctx;
    current_surface = draw;
    last_error = EGL_SUCCESS;
    return EGL_TRUE;
}

EGLContext eglGetCurrentContext(void)
{
    return current_context;
}

EGLSurface eglGetCurrentSurface(EGLint readdraw)
{
    return current_surface;
}

EGLBoolean eglSurfaceAttrib(EGLDisplay dpy, EGLSurface surf, EGLint attribute, EGLint value)
{
    return EGL_TRUE;
}

EGLBoolean eglSwapInterval(EGLDisplay dpy, EGLint interval)
{
    if (current_surface == EGL_NO_SURFACE) {
        atomic_fetch_add(&bad_swap_interval_calls, 1);
        last_error = EGL_BAD_SURFACE;
        return EGL_FALSE;
    }
    return EGL_TRUE;
}

EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surf)
{
    return EGL_TRUE;
}

EGLBoolean eglQuerySurface(EGLDisplay dpy, EGLSurface surf, EGLint attribute, EGLint *value)
{
    if (surf == EGL_NO_SURFACE || !value) {
        return EGL_FALSE;
    }
    return EGL_FALSE;
}

EGLBoolean eglWaitNative(EGLint engine)
{
    return EGL_TRUE;
}

EGLBoolean eglWaitGL(void)
{
    return EGL_TRUE;
}

/* The only functions of OpenGL that SDL needs */
static const unsigned char *glGetString(unsigned int name)
{
    return (const unsigned char *)"";
}

/* SDL asks for the major version. Contexts don't need a surface from version 3 on. */
static void glGetIntegerv(unsigned int pname, int *data)
{
    *data = 3;
}

static int fake_egl_bad_swap_interval_calls(void)
{
    return atomic_load(&bad_swap_interval_calls);
}

static int fake_egl_bad_bind_api_calls(void)
{
    return atomic_load(&bad_bind_api_calls);
}

__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *procname)
{
    if (strcmp(procname, "glGetString") == 0) {
        return (__eglMustCastToProperFunctionPointerType)glGetString;
    } else if (strcmp(procname, "glGetIntegerv") == 0) {
        return (__eglMustCastToProperFunctionPointerType)glGetIntegerv;
    } else if (strcmp(procname, "fake_egl_bad_swap_interval_calls") == 0) {
        return (__eglMustCastToProperFunctionPointerType)fake_egl_bad_swap_interval_calls;
    } else if (strcmp(procname, "fake_egl_bad_bind_api_calls") == 0) {
        return (__eglMustCastToProperFunctionPointerType)fake_egl_bad_bind_api_calls;
    }
    return NULL;
}
