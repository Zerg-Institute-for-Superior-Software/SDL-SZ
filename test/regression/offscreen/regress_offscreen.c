/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the offscreen video driver and of SDL_egl.c, which are included to build them against the libraries
   in fakeegl.h. */

#include "SDL_internal.h"

#include "video/SDL_vulkan_internal.h" /* This has to come before SDL_vulkan.h */

#include "fakeegl.h"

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
#include "video/offscreen/SDL_offscreenevents.c"
#include "video/offscreen/SDL_offscreenframebuffer.c"
#include "video/offscreen/SDL_offscreenopengles.c"
#include "video/offscreen/SDL_offscreenvideo.c"
#include "video/offscreen/SDL_offscreenvulkan.c"
#include "video/offscreen/SDL_offscreenwindow.c"

static void Init(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
}

static SDL_Window *CreateOpenGLWindow(int w, int h, SDL_WindowFlags flags)
{
    SDL_Window *window = SDL_CreateWindow("regress_offscreen", w, h, SDL_WINDOW_OPENGL | flags);

    if (!window) {
        printf("SDL_CreateWindow() failed: %s\n", SDL_GetError());
    }
    REQUIRE(window != NULL);
    return window;
}

static SDL_GLContext CreateContext(SDL_Window *window)
{
    SDL_GLContext context = SDL_GL_CreateContext(window);

    if (!context) {
        printf("SDL_GL_CreateContext() failed: %s\n", SDL_GetError());
    }
    REQUIRE(context != NULL);
    return context;
}

/* Prints both strings if they aren't the same */
#define CHECK_STRING(actual, expected) CheckString(__LINE__, actual, expected)

static void CheckString(int line, const char *actual, const char *expected)
{
    if (SDL_strcmp(actual, expected) != 0) {
        ++regression_failures;
        printf("%s:%d: check failed: the text is \"%s\", expected \"%s\"\n", __FILE__, line, actual, expected);
        fflush(stdout);
    }
}

/* ---- Attribute callbacks ---- */

static SDL_EGLint *SDLCALL ReturnNothing(void *userdata, SDL_EGLDisplay display, SDL_EGLConfig config)
{
    return NULL;
}

static SDL_EGLint *SDLCALL ReturnTooManyAttributes(void *userdata, SDL_EGLDisplay display, SDL_EGLConfig config)
{
    const int count = 200;
    SDL_EGLint *attribs = (SDL_EGLint *)SDL_malloc((count + 1) * sizeof(*attribs));
    int i;

    REQUIRE(attribs != NULL);
    for (i = 0; i < count; ++i) {
        attribs[i] = (i % 2) ? 1 : EGL_CONTEXT_OPENGL_DEBUG;
    }
    attribs[count] = EGL_NONE;
    return attribs;
}

static void failed_attribute_callbacks(void)
{
    static const struct
    {
        SDL_EGLIntArrayCallback surface_callback;
        SDL_EGLIntArrayCallback context_callback;
        const char *error;
    } tests[] = {
        { NULL, ReturnNothing, "EGL context attribute callback returned NULL pointer" },
        { NULL, ReturnTooManyAttributes, "EGL context attribute callback returned too many attributes" },
        { ReturnNothing, NULL, "EGL surface attribute callback returned NULL pointer" },
        { ReturnTooManyAttributes, NULL, "EGL surface attribute callback returned too many attributes" }
    };
    SDL_Window *window;
    SDL_GLContext context;
    int i;

    Init();
    window = CreateOpenGLWindow(64, 64, 0);
    context = CreateContext(window);
    SDL_SetError("allocate the memory for errors");

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        SDL_Window *another;
        int allocations;

        printf("%s\n", tests[i].error);
        SDL_EGL_SetAttributeCallbacks(NULL, tests[i].surface_callback, tests[i].context_callback, NULL);
        allocations = SDL_GetNumAllocations();
        if (tests[i].context_callback) {
            CHECK(SDL_GL_CreateContext(window) == NULL);
        } else {
            /* This is what drivers with real windows do when they create one */
            CHECK(SDL_EGL_CreateSurface(SDL_GetVideoDevice(), window, (NativeWindowType)0) == EGL_NO_SURFACE);
        }
        CHECK_STRING(SDL_GetError(), tests[i].error);
        CHECK_INT(SDL_GetNumAllocations(), allocations);
        SDL_EGL_SetAttributeCallbacks(NULL, NULL, NULL, NULL);

        /* The library is still in use by the window */
        CHECK(SDL_GL_GetProcAddress("glGetString") != NULL);
        another = SDL_CreateWindow("regress_offscreen", 64, 64, SDL_WINDOW_OPENGL);
        CHECK(another != NULL);
        SDL_DestroyWindow(another);
        REQUIRE(SDL_GetVideoDevice()->egl_data != NULL);
        CHECK(SDL_GL_SwapWindow(window));
    }

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    CHECK_INT(fakeegl.initialized, false);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "failed_attribute_callbacks", failed_attribute_callbacks },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
