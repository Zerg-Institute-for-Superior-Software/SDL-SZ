/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The OpenGL functions of video drivers that can't run on the host, with the EGL library in fakeegl.h. The rest of
   the video driver is the dummy driver. CMakeLists.txt defines the driver to test. */

#include "SDL_internal.h"

#include "../offscreen/fakeegl.h"

#include "regression.h"

static SDL_SharedObject *FakeLoadObject(const char *name)
{
    return (SDL_SharedObject *)&fakeegl;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name)
{
    return (SDL_FunctionPointer)fake_eglGetProcAddress(name);
}

static void FakeUnloadObject(SDL_SharedObject *handle)
{
}

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define SDL_LoadObject   FakeLoadObject
#define SDL_LoadFunction FakeLoadFunction
#define SDL_UnloadObject FakeUnloadObject

#include "video/SDL_egl.c"

#if defined(TEST_ANDROID)

#define SDL_VIDEO_DRIVER_ANDROID 1
#include "video/android/SDL_androidgl.c"

#define DRIVER_FUNCTION(name) Android_GLES_##name

bool Android_WaitActiveAndLockActivity(void)
{
    return true;
}

void Android_LockActivityMutex(void)
{
}

void Android_UnlockActivityMutex(void)
{
}

#elif defined(TEST_OPENHARMONY)

#define SDL_VIDEO_DRIVER_OPENHARMONY 1
#include "video/openharmony/SDL_openharmonyopengl.c"

#define DRIVER_FUNCTION(name) OPENHARMONY_GLES_##name

#elif defined(TEST_VITA)

#define SDL_VIDEO_DRIVER_VITA 1
#define SDL_VIDEO_VITA_PVR    1
#include "video/vita/SDL_vitagles_pvr.c"

#define DRIVER_FUNCTION(name) VITA_GLES_##name

/* VITA_GLES_SwapWindow() looks here if the user is typing text */
static SDL_VideoData driver_data;

SceUID sceKernelLoadStartModule(const char *path, SceUInt args, const void *argp, int flags, void *options, int *status)
{
    return 1;
}

int PVRSRVInitializeAppHint(PVRSRV_PSP2_APPHINT *hint)
{
    SDL_zerop(hint);
    return 1;
}

int PVRSRVCreateVirtualAppHint(PVRSRV_PSP2_APPHINT *hint)
{
    return 1;
}

int sceImeUpdate(void)
{
    return 0;
}

#endif

static bool CreateDriverWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    window->internal = (SDL_WindowData *)SDL_calloc(1, sizeof(*window->internal));
    REQUIRE(window->internal != NULL);
    window->internal->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)1);
    return window->internal->egl_surface != EGL_NO_SURFACE;
}

static void DestroyDriverWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (window->internal) {
        SDL_EGL_DestroySurface(_this, window->internal->egl_surface);
        SDL_free(window->internal);
        window->internal = NULL;
    }
}

static void context_without_window(void)
{
    SDL_VideoDevice *device;
    SDL_Window *window;
    SDL_GLContext context;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));

    device = SDL_GetVideoDevice();
    device->CreateSDLWindow = CreateDriverWindow;
    device->DestroyWindow = DestroyDriverWindow;
    device->GL_LoadLibrary = DRIVER_FUNCTION(LoadLibrary);
    device->GL_CreateContext = DRIVER_FUNCTION(CreateContext);
    device->GL_MakeCurrent = DRIVER_FUNCTION(MakeCurrent);
    device->GL_SwapWindow = DRIVER_FUNCTION(SwapWindow);
    device->GL_GetProcAddress = SDL_EGL_GetProcAddressInternal;
    device->GL_UnloadLibrary = SDL_EGL_UnloadLibrary;
    device->GL_SetSwapInterval = SDL_EGL_SetSwapInterval;
    device->GL_GetSwapInterval = SDL_EGL_GetSwapInterval;
    device->GL_DestroyContext = SDL_EGL_DestroyContext;
#ifdef TEST_VITA
    device->internal = &driver_data;
#endif

    window = SDL_CreateWindow("regress_egl_drivers", 64, 48, SDL_WINDOW_OPENGL);
    REQUIRE(window != NULL);
    context = SDL_GL_CreateContext(window);
    REQUIRE(context != NULL);
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK(FakeEGL_GetThread()->surface == (FakeEGLSurface *)window->internal->egl_surface);

    CHECK(SDL_GL_MakeCurrent(NULL, context));
    CHECK(SDL_GL_GetCurrentContext() == context);
    CHECK(SDL_GL_GetCurrentWindow() == NULL);
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK(FakeEGL_GetThread()->surface == NULL);

    CHECK(SDL_GL_MakeCurrent(window, context));
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK(FakeEGL_GetThread()->surface == (FakeEGLSurface *)window->internal->egl_surface);
    CHECK(SDL_GL_SwapWindow(window));

    CHECK(SDL_GL_MakeCurrent(window, NULL));
    CHECK(SDL_GL_GetCurrentContext() == NULL);
    CHECK(FakeEGL_GetThread()->context == NULL);
    CHECK(FakeEGL_GetThread()->surface == NULL);

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "context_without_window", context_without_window },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
