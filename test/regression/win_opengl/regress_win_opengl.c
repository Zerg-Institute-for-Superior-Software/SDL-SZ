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

static int dummy_probe_windows_seen;
static DWORD last_dummy_probe_exstyle;
static DWORD last_dummy_probe_style;

static HWND WINAPI TrackedCreateWindowExW(DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName,
                                          DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                                          HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam)
{
    ++dummy_probe_windows_seen;
    last_dummy_probe_exstyle = dwExStyle;
    last_dummy_probe_style = dwStyle;
    return CreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
                           hWndParent, hMenu, hInstance, lpParam);
}

#undef SDL_LoadObject
#undef SDL_UnloadObject
#undef SDL_LoadFunction
#undef CreateWindowEx
#define SDL_LoadObject      FakeLoadObject
#define SDL_UnloadObject    FakeUnloadObject
#define SDL_LoadFunction    FakeLoadFunction
#define CreateWindowEx      TrackedCreateWindowExW
#define GetProcAddress      FakeGetProcAddress
#define DescribePixelFormat FakeDescribePixelFormat
#define ChoosePixelFormat   FakeChoosePixelFormat
#define SetPixelFormat      FakeSetPixelFormat
#include "video/windows/SDL_windowsopengl.c"
#undef CreateWindowEx

#endif /* SDL_VIDEO_OPENGL_WGL */

#include "regression.h"

#ifdef SDL_VIDEO_OPENGL_WGL

/* The contexts of the library. The current one is the state of the driver, and not what SDL thinks. */
static bool contexts[64];
static int num_contexts;
static HGLRC current_context;
static HDC current_dc;
static bool can_create_context = true;
static bool can_create_context_attribs = true;
static int failing_make_current; /* counts down to 1 */
static const char *fake_wgl_extensions;
static bool saw_srgb_attrib;
static int saw_srgb_value;
static bool saw_colorspace_attrib;
static int saw_colorspace_value;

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
    if (failing_make_current > 0 && --failing_make_current == 0) {
        /* This is documented: the old context isn't current anymore after an error */
        current_context = NULL;
        current_dc = NULL;
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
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
    if (name == GL_VERSION) {
        return (const GLubyte *)"2.1";
    }
    if (name == GL_EXTENSIONS && fake_wgl_extensions) {
        return (const GLubyte *)"GL_ARB_ES2_compatibility GL_ARB_ES3_compatibility";
    }
    return (const GLubyte *)"";
}

static HGLRC WINAPI fake_wglCreateContextAttribsARB(HDC hdc, HGLRC share_context, const int *attribs)
{
    CHECK(!share_context || IsContext(share_context));
    CHECK(attribs != NULL);
    if (!can_create_context_attribs) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return fake_wglCreateContext(hdc);
}

static const char *WINAPI fake_wglGetExtensionsStringARB(HDC hdc)
{
    (void)hdc;
    return fake_wgl_extensions;
}

static BOOL WINAPI fake_wglChoosePixelFormatARB(HDC hdc, const int *piAttribIList, const FLOAT *pfAttribFList, UINT nMaxFormats, int *piFormats, UINT *nNumFormats)
{
    const int *p = piAttribIList;
    (void)hdc;
    (void)pfAttribFList;
    saw_srgb_attrib = false;
    saw_srgb_value = -1;
    saw_colorspace_attrib = false;
    saw_colorspace_value = -1;
    if (p) {
        while (*p != 0) {
            if (p[0] == WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB) {
                saw_srgb_attrib = true;
                saw_srgb_value = p[1];
            } else if (p[0] == WGL_COLORSPACE_EXT) {
                saw_colorspace_attrib = true;
                saw_colorspace_value = p[1];
            }
            p += 2;
        }
    }
    if (nMaxFormats > 0 && piFormats) {
        piFormats[0] = 1;
    }
    if (nNumFormats) {
        *nNumFormats = 1;
    }
    return TRUE;
}

static BOOL WINAPI fake_wglGetPixelFormatAttribivARB(HDC hdc, int iPixelFormat, int iLayerPlane, UINT nAttributes, const int *piAttributes, int *piValues)
{
    UINT i;
    (void)hdc;
    (void)iPixelFormat;
    (void)iLayerPlane;
    for (i = 0; i < nAttributes; ++i) {
        if (piAttributes[i] == WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB) {
            piValues[i] = (saw_srgb_attrib && saw_srgb_value == GL_TRUE) ? 1 : 0;
        } else if (piAttributes[i] == WGL_COLORSPACE_EXT) {
            piValues[i] = (saw_colorspace_attrib && saw_colorspace_value == WGL_COLORSPACE_SRGB_EXT) ? WGL_COLORSPACE_SRGB_EXT : WGL_COLORSPACE_LINEAR_EXT;
        } else {
            piValues[i] = 0;
        }
    }
    return TRUE;
}

static PROC WINAPI fake_wglGetProcAddress(LPCSTR name)
{
    if (SDL_strcmp(name, "wglCreateContextAttribsARB") == 0) {
        return (PROC)(void *)fake_wglCreateContextAttribsARB;
    }
    if (SDL_strcmp(name, "wglGetExtensionsStringARB") == 0 && fake_wgl_extensions) {
        return (PROC)(void *)fake_wglGetExtensionsStringARB;
    }
    if (SDL_strcmp(name, "wglChoosePixelFormatARB") == 0 && fake_wgl_extensions) {
        return (PROC)(void *)fake_wglChoosePixelFormatARB;
    }
    if (SDL_strcmp(name, "wglGetPixelFormatAttribivARB") == 0 && fake_wgl_extensions) {
        return (PROC)(void *)fake_wglGetPixelFormatAttribivARB;
    }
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

static HDC GetDCFromWindow(SDL_Window *window)
{
    return (HDC)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HDC_POINTER, NULL);
}

static void failed_context_keeps_current(void)
{
    static const struct
    {
        const char *name;
        int major_version;
        bool can_create_context;
        bool can_create_context_attribs;
        int failing_make_current;
        const char *error; /* NULL if this works */
    } tests[] = {
        { "3.3", 3, true, true, 0, NULL },
        { "3.3, no temporary context", 3, false, true, 0, "Could not create GL context" },
        { "3.3, temporary context not current", 3, true, true, 1, "wglMakeCurrent()" },
        { "3.3, not supported", 3, true, false, 0, "Could not create GL context" },
        { "3.3, not current", 3, true, true, 2, "wglMakeCurrent()" },
        { "2.1", 2, true, true, 0, NULL },
        { "2.1, no context", 2, false, true, 0, "Could not create GL context" },
        { "2.1, not current", 2, true, true, 1, "wglMakeCurrent()" }
    };
    SDL_Window *window, *other_window;
    SDL_GLContext first, second;
    int i, j;

    InitVideo();
    window = SDL_CreateWindow("win_opengl", 320, 240, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    REQUIRE(window != NULL);
    other_window = SDL_CreateWindow("win_opengl 2", 320, 240, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    REQUIRE(other_window != NULL);
    REQUIRE(GetDCFromWindow(window) != GetDCFromWindow(other_window));

    /* With and without a current context */
    for (i = 0; i < 2; ++i) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        first = NULL;
        if (i == 0) {
            first = SDL_GL_CreateContext(window);
            REQUIRE(first != NULL);
        }

        for (j = 0; j < (int)SDL_arraysize(tests); ++j) {
            printf("%s, %s\n", first ? "current context" : "no current context", tests[j].name);
            CHECK((SDL_GLContext)current_context == first);

            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, tests[j].major_version);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, tests[j].major_version == 3 ? 3 : 1);
            can_create_context = tests[j].can_create_context;
            can_create_context_attribs = tests[j].can_create_context_attribs;
            failing_make_current = tests[j].failing_make_current;
            SDL_ClearError();
            second = SDL_GL_CreateContext(other_window);
            CHECK_INT(failing_make_current, 0);
            can_create_context = can_create_context_attribs = true;

            if (!tests[j].error) {
                CHECK(second != NULL);
                CHECK((SDL_GLContext)current_context == second);
                CHECK(current_dc == GetDCFromWindow(other_window));
                CHECK(SDL_GL_DestroyContext(second));
                CHECK(SDL_GL_MakeCurrent(first ? window : NULL, first));
            } else {
                CHECK(second == NULL);
                CHECK(SDL_strncmp(SDL_GetError(), tests[j].error, SDL_strlen(tests[j].error)) == 0);
            }

            /* The same for SDL and for the driver */
            CHECK(SDL_GL_GetCurrentContext() == first);
            CHECK(SDL_GL_GetCurrentWindow() == (first ? window : NULL));
            CHECK((SDL_GLContext)current_context == first);
            CHECK(current_dc == (first ? GetDCFromWindow(window) : NULL));
            CHECK_INT(CountContexts(), first ? 1 : 0);

            /* Only report a wrong context once */
            fake_wglMakeCurrent(GetDCFromWindow(window), (HGLRC)first);
        }

        if (first) {
            CHECK(SDL_GL_DestroyContext(first));
        }
    }

    SDL_DestroyWindow(other_window);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void srgb_pixel_format_attributes(void)
{
    static const struct
    {
        const char *name;
        int profile_mask;
        int srgb_attr;
        const char *hint;
        bool expect_srgb_attrib;
        int expect_srgb_value;
        bool expect_colorspace_attrib;
        int expect_colorspace_value;
    } tests[] = {
        { "desktop default (0)", 0, 0, NULL, false, -1, false, -1 },
        { "desktop don't-care (-1)", 0, -1, NULL, false, -1, false, -1 },
        { "desktop request sRGB (1)", 0, 1, NULL, true, GL_TRUE, false, -1 },
        { "desktop hint 0 overrides 1", 0, 1, "0", true, GL_FALSE, false, -1 },
        { "desktop hint 1 overrides -1", 0, -1, "1", true, GL_TRUE, false, -1 },
        { "desktop hint skip overrides 1", 0, 1, "skip", false, -1, false, -1 },
        { "GLES default (0)", SDL_GL_CONTEXT_PROFILE_ES, 0, NULL, false, -1, false, -1 },
        { "GLES don't-care (-1)", SDL_GL_CONTEXT_PROFILE_ES, -1, NULL, false, -1, false, -1 },
        { "GLES request sRGB (1)", SDL_GL_CONTEXT_PROFILE_ES, 1, NULL, true, GL_TRUE, true, WGL_COLORSPACE_SRGB_EXT },
        { "GLES hint 0 forces linear", SDL_GL_CONTEXT_PROFILE_ES, 1, "0", true, GL_FALSE, true, WGL_COLORSPACE_LINEAR_EXT },
        { "GLES hint 1 forces sRGB", SDL_GL_CONTEXT_PROFILE_ES, -1, "1", true, GL_TRUE, true, WGL_COLORSPACE_SRGB_EXT },
        { "GLES hint skip omits both", SDL_GL_CONTEXT_PROFILE_ES, 1, "skip", false, -1, false, -1 }
    };
    int i;

    fake_wgl_extensions = "WGL_ARB_pixel_format WGL_ARB_framebuffer_sRGB WGL_EXT_colorspace WGL_EXT_create_context_es2_profile";
    InitVideo();

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        SDL_Window *window;
        printf("%s\n", tests[i].name);
        SDL_GL_ResetAttributes();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, tests[i].profile_mask);
        if (tests[i].profile_mask == SDL_GL_CONTEXT_PROFILE_ES) {
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        }
        SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, tests[i].srgb_attr);
        SDL_SetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER, tests[i].hint);

        window = SDL_CreateWindow("win_opengl_srgb", 160, 120, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
        REQUIRE(window != NULL);
        CHECK_INT(saw_srgb_attrib, tests[i].expect_srgb_attrib);
        CHECK_INT(saw_srgb_value, tests[i].expect_srgb_value);
        CHECK_INT(saw_colorspace_attrib, tests[i].expect_colorspace_attrib);
        CHECK_INT(saw_colorspace_value, tests[i].expect_colorspace_value);
        SDL_DestroyWindow(window);
    }

    SDL_SetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER, NULL);
    SDL_Quit();
    fake_wgl_extensions = NULL;
}

/* Temporary WGL probe HWNDs must use WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE (#25). */
static void dummy_probe_window_exstyle(void)
{
    SDL_Window *window;

    dummy_probe_windows_seen = 0;
    last_dummy_probe_exstyle = 0;
    last_dummy_probe_style = 0;
    fake_wgl_extensions = "WGL_ARB_pixel_format";

    InitVideo();
    window = SDL_CreateWindow("win_opengl_probe", 160, 120, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    REQUIRE(window != NULL);
    CHECK(dummy_probe_windows_seen >= 2);
    CHECK((last_dummy_probe_exstyle & WS_EX_TOOLWINDOW) != 0);
    CHECK((last_dummy_probe_exstyle & WS_EX_NOACTIVATE) != 0);
    CHECK((last_dummy_probe_style & WS_DISABLED) != 0);
    CHECK((last_dummy_probe_style & WS_VISIBLE) == 0);

    SDL_DestroyWindow(window);
    SDL_Quit();
    fake_wgl_extensions = NULL;
}

#else

static void load_without_context(void)
{
    SKIP("SDL was built without WGL");
}

static void failed_context_keeps_current(void)
{
    SKIP("SDL was built without WGL");
}

static void srgb_pixel_format_attributes(void)
{
    SKIP("SDL was built without WGL");
}

static void dummy_probe_window_exstyle(void)
{
    SKIP("SDL was built without WGL");
}

#endif /* SDL_VIDEO_OPENGL_WGL */

static const RegressionCase cases[] = {
    { "load_without_context", load_without_context },
    { "failed_context_keeps_current", failed_context_keeps_current },
    { "srgb_pixel_format_attributes", srgb_pixel_format_attributes },
    { "dummy_probe_window_exstyle", dummy_probe_window_exstyle },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
