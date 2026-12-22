/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the WGL code of the "windows" video driver with hidden windows and an OpenGL library that only
   keeps track of its contexts, so this needs no OpenGL driver and can make every function fail. */
#include "SDL_internal.h"

#ifdef SDL_VIDEO_OPENGL_WGL

#include "video/windows/SDL_windowsvideo.h"

#define FAKE_LIBRARY ((SDL_SharedObject *)&fake_library)

static int fake_library;

static SDL_SharedObject *FakeLoadObject(const char *path)
{
    (void)path;
    return FAKE_LIBRARY;
}

static void FakeUnloadObject(SDL_SharedObject *handle)
{
    (void)handle;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name);

static FARPROC WINAPI FakeGetProcAddress(HMODULE module, LPCSTR name)
{
    (void)module;
    (void)name;
    return NULL;
}

/* One pixel format that is good for everything */
static int WINAPI FakeDescribePixelFormat(HDC hdc, int format, UINT size, LPPIXELFORMATDESCRIPTOR pfd)
{
    (void)hdc;
    (void)format;
    if (pfd) {
        SDL_memset(pfd, 0, size);
        pfd->nSize = (WORD)size;
        pfd->nVersion = 1;
        pfd->dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd->iPixelType = PFD_TYPE_RGBA;
        pfd->iLayerType = PFD_MAIN_PLANE;
        pfd->cColorBits = 32;
        pfd->cRedBits = pfd->cGreenBits = pfd->cBlueBits = pfd->cAlphaBits = 8;
        pfd->cDepthBits = 24;
        pfd->cStencilBits = 8;
    }
    return 1;
}

static int WINAPI FakeChoosePixelFormat(HDC hdc, const PIXELFORMATDESCRIPTOR *pfd)
{
    (void)hdc;
    (void)pfd;
    return 1;
}

static BOOL WINAPI FakeSetPixelFormat(HDC hdc, int format, const PIXELFORMATDESCRIPTOR *pfd)
{
    (void)hdc;
    (void)pfd;
    return (format == 1);
}

#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction
#define SDL_LoadObject      FakeLoadObject
#define SDL_UnloadObject    FakeUnloadObject
#define SDL_LoadFunction    FakeLoadFunction
#define GetProcAddress      FakeGetProcAddress
#define DescribePixelFormat FakeDescribePixelFormat
#define ChoosePixelFormat   FakeChoosePixelFormat
#define SetPixelFormat      FakeSetPixelFormat
#include "video/windows/SDL_windowsopengl.c"

#endif /* SDL_VIDEO_OPENGL_WGL */

#include "regression.h"

#ifdef SDL_VIDEO_OPENGL_WGL

/* The contexts of the library. The current one is the state of the driver, and not what SDL thinks. */
static bool contexts[64];
static int num_contexts;
static HGLRC current_context;
static HDC current_dc;
static bool can_create_context = true;

static bool IsContext(HGLRC context)
{
    const bool *entry = (const bool *)context;

    return (entry >= contexts && entry < contexts + num_contexts && *entry);
}

static int CountContexts(void)
{
    int i, count = 0;

    for (i = 0; i < num_contexts; ++i) {
        count += contexts[i];
    }
    return count;
}

static HGLRC WINAPI fake_wglCreateContext(HDC hdc)
{
    CHECK(hdc != NULL);
    if (!can_create_context) {
        SetLastError(ERROR_INVALID_PIXEL_FORMAT);
        return NULL;
    }
    REQUIRE(num_contexts < (int)SDL_arraysize(contexts));
    contexts[num_contexts] = true;
    return (HGLRC)&contexts[num_contexts++];
}

static BOOL WINAPI fake_wglDeleteContext(HGLRC context)
{
    CHECK(IsContext(context));
    *(bool *)context = false;
    if (context == current_context) {
        current_context = NULL;
        current_dc = NULL;
    }
    return TRUE;
}

static BOOL WINAPI fake_wglMakeCurrent(HDC hdc, HGLRC context)
{
    CHECK(!context || IsContext(context));
    current_context = context;
    current_dc = context ? hdc : NULL;
    return TRUE;
}

static BOOL WINAPI fake_wglShareLists(HGLRC context1, HGLRC context2)
{
    return (IsContext(context1) && IsContext(context2));
}

static const GLubyte *APIENTRY fake_glGetString(GLenum name)
{
    return (const GLubyte *)(name == GL_VERSION ? "2.1" : "");
}

static PROC WINAPI fake_wglGetProcAddress(LPCSTR name)
{
    if (SDL_strcmp(name, "glGetString") == 0) {
        return (PROC)(void *)fake_glGetString;
    }
    return NULL;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name)
{
    static const struct
    {
        const char *name;
        void *function;
    } functions[] = {
        { "wglGetProcAddress", (void *)fake_wglGetProcAddress },
        { "wglCreateContext", (void *)fake_wglCreateContext },
        { "wglDeleteContext", (void *)fake_wglDeleteContext },
        { "wglMakeCurrent", (void *)fake_wglMakeCurrent },
        { "wglShareLists", (void *)fake_wglShareLists }
    };
    int i;

    CHECK(handle == FAKE_LIBRARY);
    for (i = 0; i < (int)SDL_arraysize(functions); ++i) {
        if (SDL_strcmp(name, functions[i].name) == 0) {
            return (SDL_FunctionPointer)functions[i].function;
        }
    }
    return NULL;
}

static void InitVideo(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
}

static BOOL CALLBACK CountWindow(HWND hwnd, LPARAM param)
{
    WCHAR name[32];

    if (GetClassNameW(hwnd, name, SDL_arraysize(name)) && SDL_wcscmp(name, L"SDL_app") == 0) {
        ++*(int *)param;
    }
    return TRUE;
}

static int CountWindows(void)
{
    int count = 0;

    EnumThreadWindows(GetCurrentThreadId(), CountWindow, (LPARAM)&count);
    return count;
}

/* Like on a computer without an OpenGL driver */
static void load_without_context(void)
{
    SDL_Window *window;
    int i, num_windows;

    InitVideo();
    num_windows = CountWindows();
    for (i = 0; i < 4; ++i) {
        can_create_context = ((i & 1) == 0);
        CHECK(SDL_GL_LoadLibrary(NULL));
        CHECK_INT(CountWindows(), num_windows);
        SDL_GL_UnloadLibrary();
        CHECK_INT(CountContexts(), 0);
    }
    SDL_Quit();

    /* This registers the window class again */
    InitVideo();
    window = SDL_CreateWindow("win_opengl", 320, 240, SDL_WINDOW_HIDDEN);
    if (!window) {
        printf("SDL_CreateWindow: %s\n", SDL_GetError());
    }
    CHECK(window != NULL);
    CHECK_INT(CountWindows(), num_windows + 1);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

#else

static void load_without_context(void)
{
    SKIP("SDL was built without WGL");
}

#endif /* SDL_VIDEO_OPENGL_WGL */

static const RegressionCase cases[] = {
    { "load_without_context", load_without_context },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
